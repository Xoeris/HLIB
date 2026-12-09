// Native HScene-backed scene, camera, physical atmosphere, and cloud noise host for HRENDER (E3 + E4 + E5).
// Eliminates the runtime dependency on the legacy HENGINEViewport shared library.
#include "HRender/EditorViewport.h"
#include "edit_mesh.h"
#include "ModeOverlay.h"

#include "HLIB/Engine/Core/Math.hpp"
#include "HLIB/Engine/Shaders/Shaders.hpp"
#include "HLIB/Engine/Scene/Scene.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

using HLIB::Engine::Core::Mat4;
using HLIB::Engine::Core::Quat;
using HLIB::Engine::Core::Vec3;

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDeg = kPi / 180.0f;

static Mat4 RotAxis(int axis, float deg) {
    float r = deg * kDeg, c = std::cos(r), s = std::sin(r);
    Mat4 m;
    if (axis == 0) { m.m[5] = c; m.m[6] = s; m.m[9] = -s; m.m[10] = c; }
    else if (axis == 1) { m.m[0] = c; m.m[2] = -s; m.m[8] = s; m.m[10] = c; }
    else { m.m[0] = c; m.m[1] = s; m.m[4] = -s; m.m[5] = c; }
    return m;
}

static Mat4 ModelMat(Vec3 pos, Vec3 rotDeg, Vec3 scl) {
    Mat4 T = Mat4::TRS(pos, {}, {1, 1, 1});
    Mat4 S = Mat4::TRS({0, 0, 0}, {}, scl);
    return T * (RotAxis(2, rotDeg.z) * (RotAxis(1, rotDeg.y) * (RotAxis(0, rotDeg.x) * S)));
}

static Mat4 OrthoMat(float l, float r, float b, float t, float n, float f) {
    Mat4 m;
    m.m[0] = 2.0f / (r - l);
    m.m[5] = 2.0f / (t - b);
    m.m[10] = -2.0f / (f - n);
    m.m[12] = -(r + l) / (r - l);
    m.m[13] = -(t + b) / (t - b);
    m.m[14] = -(f + n) / (f - n);
    return m;
}

static std::vector<float> MakeCubeDrawData(float hx = 0.5f, float hy = 0.5f, float hz = 0.5f) {
    // 6 faces * 2 tris * 3 verts * 8 floats (pos, normal, uv)
    struct Face { float n[3]; float p[4][3]; };
    const Face faces[6] = {
        {{0, 0, 1},  {{-hx, -hy, hz}, {hx, -hy, hz}, {hx, hy, hz}, {-hx, hy, hz}}},
        {{0, 0, -1}, {{hx, -hy, -hz}, {-hx, -hy, -hz}, {-hx, hy, -hz}, {hx, hy, -hz}}},
        {{1, 0, 0},  {{hx, -hy, hz}, {hx, -hy, -hz}, {hx, hy, -hz}, {hx, hy, hz}}},
        {{-1, 0, 0}, {{-hx, -hy, -hz}, {-hx, -hy, hz}, {-hx, hy, hz}, {-hx, hy, -hz}}},
        {{0, 1, 0},  {{-hx, hy, hz}, {hx, hy, hz}, {hx, hy, -hz}, {-hx, hy, -hz}}},
        {{0, -1, 0}, {{-hx, -hy, -hz}, {hx, -hy, -hz}, {hx, -hy, hz}, {-hx, -hy, hz}}},
    };
    const float uvs[4][2] = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
    const int idx[6] = {0, 1, 2, 0, 2, 3};
    std::vector<float> out;
    out.reserve(6 * 6 * 8);
    for (const auto& f : faces) {
        for (int k : idx) {
            out.insert(out.end(), {f.p[k][0], f.p[k][1], f.p[k][2], f.n[0], f.n[1], f.n[2], uvs[k][0], uvs[k][1]});
        }
    }
    return out;
}

// ── CPU atmosphere (double precision, matching viewport_sky.inc) ──
namespace nat_sky {
struct D3 { double x, y, z; };
static D3 d3(double x, double y, double z) { return {x, y, z}; }
static D3 add(D3 a, D3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
static D3 mul(D3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
static D3 mulv(D3 a, D3 b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
static D3 expv(D3 a) { return {std::exp(a.x), std::exp(a.y), std::exp(a.z)}; }
static double dotd(D3 a, D3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static const double Re = 6360.0, Ra = 6460.0, PI = 3.14159265358979;
static const D3 BR = {5.802e-3, 13.558e-3, 33.1e-3}, BO = {0.650e-3, 1.881e-3, 0.085e-3};
static const double BM = 3.996e-3, BMX = 4.40e-3;
static const float kSkyLookGain = 4.0f;

static bool RaySphere(D3 ro, D3 rd, double r, double& t0, double& t1) {
    double b = dotd(ro, rd), c = dotd(ro, ro) - r * r, d = b * b - c;
    if (d < 0) return false;
    d = std::sqrt(d);
    t0 = -b - d; t1 = -b + d;
    return true;
}
static D3 Ext(double h) {
    double r = std::exp(-h / 8.0), m = std::exp(-h / 1.2), o = std::max(0.0, 1.0 - std::fabs(h - 25.0) / 15.0);
    return add(add(mul(BR, r), d3(BMX * m, BMX * m, BMX * m)), mul(BO, o));
}
static D3 SunT(D3 p, D3 s) {
    double t0 = 0.0, t1 = 0.0;
    if (RaySphere(p, s, Re, t0, t1) && t0 > 0) return d3(0, 0, 0);
    RaySphere(p, s, Ra, t0, t1);
    double dt = t1 / 12.0;
    D3 od = d3(0, 0, 0);
    for (int i = 0; i < 12; ++i) {
        D3 q = add(p, mul(s, dt * (i + 0.5)));
        od = add(od, Ext(std::sqrt(dotd(q, q)) - Re));
    }
    return expv(mul(od, -dt));
}
static double HG(double mu, double g) { double g2 = g * g; return (1.0 - g2) / (4.0 * PI * std::pow(1.0 + g2 - 2.0 * g * mu, 1.5)); }
static D3 Atmos(D3 ro, D3 rd, D3 s) {
    double t0 = 0.0, L = 0.0;
    RaySphere(ro, rd, Ra, t0, L);
    double mu = dotd(rd, s), pr = 3.0 / (16.0 * PI) * (1.0 + mu * mu), pm = HG(mu, 0.8);
    D3 T = d3(1, 1, 1), acc = d3(0, 0, 0);
    double prev = 0;
    for (int i = 0; i < 24; ++i) {
        double f = (i + 1) / 24.0, t1 = L * f * f, dt = t1 - prev, tm = prev + dt * 0.5;
        prev = t1;
        D3 q = add(ro, mul(rd, tm));
        double h = std::max(0.0, std::sqrt(dotd(q, q)) - Re);
        D3 e = Ext(h), st = expv(mul(e, -dt)), Ts = SunT(q, s);
        double r = std::exp(-h / 8.0) * pr, m = BM * std::exp(-h / 1.2) * pm;
        D3 scat = add(mul(BR, r), d3(m, m, m));
        D3 k = {(1.0 - st.x) / std::max(e.x, 1e-9), (1.0 - st.y) / std::max(e.y, 1e-9), (1.0 - st.z) / std::max(e.z, 1e-9)};
        acc = add(acc, mulv(mulv(mulv(T, Ts), scat), k));
        T = mulv(T, st);
    }
    return acc;
}
static Vec3 ToV3(D3 d) { return {(float)d.x, (float)d.y, (float)d.z}; }
static float Lum(Vec3 c) { return 0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z; }

// ── 128^3 tiling Perlin-Worley cloud noise baker ──
static const int kNoiseN = 128;
static std::vector<uint8_t> g_noiseRgba;
static std::atomic<bool> g_noiseBaked{false};
static std::atomic<bool> g_noiseStarted{false};

static float SkyHash(int x, int y, int z, uint32_t seed) {
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + (uint32_t)z * 2246822519u + seed * 3266489917u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (h & 0xFFFFFF) / 16777215.0f;
}
static int Wrap(int i, int p) { return ((i % p) + p) % p; }
static float PerlinT(float x, float y, float z, int P, uint32_t seed) {
    int xi = (int)std::floor(x), yi = (int)std::floor(y), zi = (int)std::floor(z);
    float fx = x - xi, fy = y - yi, fz = z - zi;
    auto sm = [](float t) { return t * t * t * (t * (t * 6 - 15) + 10); };
    auto G = [&](int a, int b, int c) {
        int wx = Wrap(xi + a, P), wy = Wrap(yi + b, P), wz = Wrap(zi + c, P);
        float gx = SkyHash(wx, wy, wz, seed) * 2 - 1, gy = SkyHash(wx, wy, wz, seed + 1) * 2 - 1, gz = SkyHash(wx, wy, wz, seed + 2) * 2 - 1;
        float l = std::sqrt(gx * gx + gy * gy + gz * gz) + 1e-6f;
        return (gx * (fx - a) + gy * (fy - b) + gz * (fz - c)) / l;
    };
    auto L = [](float a, float b, float t) { return a + (b - a) * t; };
    float u = sm(fx), v = sm(fy), w = sm(fz);
    float n = L(L(L(G(0, 0, 0), G(1, 0, 0), u), L(G(0, 1, 0), G(1, 1, 0), u), v),
                L(L(G(0, 0, 1), G(1, 0, 1), u), L(G(0, 1, 1), G(1, 1, 1), u), v), w);
    return n * 0.8f + 0.5f;
}
static float WorleyT(float x, float y, float z, int P, uint32_t seed) {
    int xi = (int)std::floor(x), yi = (int)std::floor(y), zi = (int)std::floor(z);
    float best = 9;
    for (int a = -1; a <= 1; ++a)
        for (int b = -1; b <= 1; ++b)
            for (int c = -1; c <= 1; ++c) {
                int cx = xi + a, cy = yi + b, cz = zi + c;
                int wx = Wrap(cx, P), wy = Wrap(cy, P), wz = Wrap(cz, P);
                float px = cx + SkyHash(wx, wy, wz, seed), py = cy + SkyHash(wx, wy, wz, seed + 1), pz = cz + SkyHash(wx, wy, wz, seed + 2);
                float d = (px - x) * (px - x) + (py - y) * (py - y) + (pz - z) * (pz - z);
                best = std::min(best, d);
            }
    return std::min(1.0f, std::sqrt(best));
}
static void StartBakeOnce() {
    if (g_noiseStarted.exchange(true)) return;
    std::thread([] {
        const int N = kNoiseN;
        std::vector<uint8_t> out((size_t)N * N * N * 4);
        auto slab = [&](int k0, int k1) {
            for (int k = k0; k < k1; ++k)
                for (int j = 0; j < N; ++j)
                    for (int i = 0; i < N; ++i) {
                        float u = (i + 0.5f) / N, v = (j + 0.5f) / N, w = (k + 0.5f) / N;
                        float per = (0.55f * PerlinT(u * 4, v * 4, w * 4, 4, 11) + 0.3f * PerlinT(u * 8, v * 8, w * 8, 8, 14) +
                                     0.15f * PerlinT(u * 16, v * 16, w * 16, 16, 17));
                        float wor = 1.0f - (0.625f * WorleyT(u * 4, v * 4, w * 4, 4, 21) + 0.25f * WorleyT(u * 8, v * 8, w * 8, 8, 24) +
                                            0.125f * WorleyT(u * 16, v * 16, w * 16, 16, 27));
                        float pw = std::clamp((per - (wor - 1.0f)) / (2.0f - wor), 0.0f, 1.0f);
                        pw = std::clamp((pw - 0.5f) * 1.5f + 0.5f, 0.0f, 1.0f);
                        float det = 1.0f - (0.625f * WorleyT(u * 8, v * 8, w * 8, 8, 31) + 0.25f * WorleyT(u * 16, v * 16, w * 16, 16, 34) +
                                            0.125f * WorleyT(u * 32, v * 32, w * 32, 32, 37));
                        size_t o = ((size_t)k * N * N + (size_t)j * N + i) * 4;
                        out[o + 0] = (uint8_t)std::lround(pw * 255.0f);
                        out[o + 1] = (uint8_t)std::lround(std::clamp(det, 0.0f, 1.0f) * 255.0f);
                        out[o + 2] = 0;
                        out[o + 3] = 255;
                    }
        };
        unsigned hw = std::max(2u, std::min(8u, std::thread::hardware_concurrency()));
        std::vector<std::thread> ts;
        for (unsigned t = 0; t < hw; ++t) ts.emplace_back(slab, (int)(N * t / hw), (int)(N * (t + 1) / hw));
        for (auto& t : ts) t.join();
        g_noiseRgba = std::move(out);
        g_noiseBaked = true;
    }).detach();
}
}  // namespace nat_sky

struct CamParams {
    float focal = 50.0f, sensor = 36.0f, clipStart = 0.05f, clipEnd = 1000.0f;
    bool dof = false;
    float fstop = 2.8f, focusDist = 10.0f;
    int resX = 1920, resY = 1080;
};

struct NativeEntity {
    std::string id;
    std::string parentId;
    HLIB::Engine::ECS::Entity handle;
    Vec3 pos{0, 0, 0}, rot{0, 0, 0}, scl{1, 1, 1};
    float color[4] = {0.8f, 0.8f, 0.8f, 1.0f};
    bool hidden = false, isCamera = false, emissive = false, iconHidden = false, renderHidden = false;
    int lightType = 0;
    float lcol[3] = {1.0f, 1.0f, 1.0f};
    float lpower = 1000.0f, lradius = 0.1f, lspot = 45.0f, lblend = 0.15f;
    int iconKind = -1;
    CamParams camp;
    std::vector<float> drawData;
    std::vector<float> positions;  // local mesh from SetEntityMesh (3 floats / vertex, 3 indices / triangle)
    std::vector<int> faces;
    hzedit::PolyMesh poly;
    bool hasPoly = false;
    std::vector<float> mask;       // per-vertex sculpt mask / weight paint channel
    std::vector<int> skinIdx;
    std::vector<float> skinW;
    std::vector<float> skinRest;
    bool skinOn = false;
    std::vector<float> boneSegs;
    int activeBone = -1;
    uint32_t rev = 1;
    std::vector<uint8_t> texRgba;
    int texW = 0, texH = 0;
    uint32_t texRev = 0;
    struct PTMat {
        bool set = false;
        float base[3] = {0.8f, 0.8f, 0.8f}, metallic = 0.0f, roughness = 0.5f;
        float emit[3] = {0, 0, 0};
        int texSlot = -1;
        float transmission = 0.0f, ior = 1.45f;
    } ptMat;
};

struct SkyCache {
    Vec3 sun{0, 1, 0}, keySun{0, 0, 0}, sunCol, skyUp, skyDown, fogCol, fogSun;
    float lightI = -1, altKm = -1, E = 20.0f, exposure = 1.0f;
    bool night = false;
};

struct NativeState {
    std::mutex mutex;
    HLIB::Engine::Scene::Scene scene;
    std::vector<NativeEntity> entities;
    int width = 1400, height = 900;
    Vec3 target{0, 0.4f, 0};
    float yaw = 35.0f, pitch = 22.0f, dist = 6.5f, fov = 45.0f, lensMm = 0.0f;
    float clipStart = 0.01f, clipEnd = 1000.0f;
    int renderMode = 1;  // 1 shaded, 2 material, 3 unshaded
    bool showGrid = true, skyEnabled = true, cloudAnimate = false;
    bool orbitSel = false, xray = false, uvChecker = false;
    bool sculptMode = false, weightViz = false, cursorVisible = false;
    Vec3 cursorPos{0, 0, 0}, cursorNormal{0, 1, 0};
    float cursorRadius = 0.25f;
    float renderScale = 0.75f;
    float lightIntensity = 3.0f;
    float cloudCoverage = 0.5f, cloudDensity = 1.2f, cloudSpeed = 1.0f, cloudHeight = 1.5f;
    float cloudClock = 0.0f, cloudLastT = 0.0f;
    double sceneTime = 0.0;
    float fogDensity = 0.0f;
    float fogColor[3] = {0.5f, 0.6f, 0.7f};
    struct MoonState {
        bool on = true;
        float intensity = 1.0f;
        float col[3] = {0.55f, 0.68f, 1.0f};
        float size = 1.0f, phase = 0.35f, glow = 1.0f, stars = 1.0f;
    } moon;
    std::string selected;               // the active object
    std::vector<std::string> selExtra;  // the rest of a multi-selection
    int gizmoMode = 0, gizmoAxis = -1;
    enum class PivotMode { Median = 0, Active = 1, Individual = 2, Cursor = 3 } pivotMode = PivotMode::Median;
    Vec3 cursor3D{0, 0, 0};
    bool objBoxOn = false;
    float objBox[4] = {0, 0, 0, 0};
    std::string activeCam = "CameraNode";
    CamParams cam;
    bool camView = false, camLock = false, camMoved = false;
    struct SavedView { Vec3 target{0, 0.4f, 0}; float yaw = 35.0f, pitch = 22.0f, dist = 6.5f, fov = 45.0f; } saved;
    struct Fly {
        bool on = false, rot = false, fovAnim = false, endCam = false;
        Vec3 t0{0, 0, 0}, t1{0, 0, 0};
        float d0 = 0, d1 = 0, yaw0 = 0, yaw1 = 0, pitch0 = 0, pitch1 = 0, fov0 = 45, fov1 = 45;
        double start = 0, dur = 0.2;
    } fly;
    struct Icon { std::vector<uint8_t> rgba; int w = 0, h = 0; };
    Icon icons[24];
    uint32_t iconRev = 0;
    SkyCache sky;
    struct EditState {
        bool on = false, box = false, hasNumeric = false, individual = false, prop = false, knifeOn = false;
        std::string id;
        int mode = 0, modal = 0, axis = -1, lcA = -1, lcB = -1, lcCuts = 1;
        char tf = 0;
        float mx0 = 0, my0 = 0, bx0 = 0, by0 = 0, bx1 = 0, by1 = 0, numeric = 0, amount = 0, propR = 1.0f, kcx = 0, kcy = 0;
        Vec3 pivotW{0, 0, 0}, customAxis{0, 0, 0};
        hzedit::PolyMesh backup;
        std::vector<int> triFace;
        std::vector<float> propW, knife;
        uint32_t version = 1;
    } edit;

    NativeState() { InitDefault(); }

    float MaxDist() const { return std::max(clipEnd * 0.8f, 100.0f); }

    void InitDefault() {
        scene = HLIB::Engine::Scene::Scene{};
        entities.clear();
        auto addEnt = [&](const std::string& id, const std::string& name, Vec3 pos, Vec3 rot, const float col[4]) -> NativeEntity& {
            NativeEntity e;
            e.id = id;
            e.handle = scene.Create(name);
            scene.Add<HLIB::Engine::Components::EntityId>(e.handle, {id});
            scene.Add<HLIB::Engine::Components::Transform>(e.handle, {pos, {}, {1, 1, 1}});
            e.pos = pos; e.rot = rot;
            std::memcpy(e.color, col, 16);
            entities.push_back(std::move(e));
            return entities.back();
        };
        const float cubeCol[4] = {0.42f, 0.28f, 0.13f, 1.0f};
        auto& cube = addEnt("CubeNode", "Cube", {0, 0.5f, 0}, {0, 0, 0}, cubeCol);
        cube.positions = {-0.5f,-0.5f, 0.5f,  0.5f,-0.5f, 0.5f,  0.5f, 0.5f, 0.5f, -0.5f, 0.5f, 0.5f,
                          -0.5f,-0.5f,-0.5f,  0.5f,-0.5f,-0.5f,  0.5f, 0.5f,-0.5f, -0.5f, 0.5f,-0.5f};
        cube.faces = {0,1,2, 0,2,3,  5,4,7, 5,7,6,  1,5,6, 1,6,2,  4,0,3, 4,3,7,  3,2,6, 3,6,7,  4,5,1, 4,1,0};
        cube.drawData = MakeCubeDrawData(0.5f, 0.5f, 0.5f);
        scene.Add<HLIB::Engine::Components::MeshRenderer>(cube.handle, {"cube", "", {cubeCol[0], cubeCol[1], cubeCol[2], 1}});

        const float camCol[4] = {0.2f, 0.2f, 0.22f, 1.0f};
        auto& cam = addEnt("CameraNode", "Camera", {3.7f, 2.5f, 3.5f}, {-21.4f, 46.6f, 0}, camCol);
        cam.isCamera = true;
        {
            float tanH = (cam.camp.sensor * 0.5f) / cam.camp.focal;
            float aspect = (float)cam.camp.resX / (float)cam.camp.resY;
            float tanV = tanH / aspect;
            float hw = 0.35f, d = std::min(hw / tanH, 2.5f);
            hw = tanH * d; float hh = tanV * d;
            float ty = hh * 1.15f, tw = hw * 0.6f, th = hw * 0.5f;
            cam.positions = {0, 0, 0, -hw, -hh, -d, hw, -hh, -d, hw, hh, -d, -hw, hh, -d, -tw, ty, -d, tw, ty, -d, 0, ty + th, -d};
            cam.faces = {0, 2, 1, 0, 3, 2, 0, 4, 3, 0, 1, 4, 1, 2, 3, 1, 3, 4, 5, 6, 7};
            for (size_t t = 0; t + 2 < cam.faces.size(); t += 3) {
                for (int k = 0; k < 3; ++k) {
                    int vi = cam.faces[t + (size_t)k] * 3;
                    cam.drawData.insert(cam.drawData.end(), {cam.positions[(size_t)vi], cam.positions[(size_t)vi + 1], cam.positions[(size_t)vi + 2], 0, 0, 1, 0, 0});
                }
            }
        }
        scene.Add<HLIB::Engine::Components::Camera>(cam.handle, {0.9f, 0.05f, 1000.0f, true});

        const float lightCol[4] = {1.0f, 0.96f, 0.82f, 1.0f};
        auto& sun = addEnt("LightNode", "Directional Light", {2.0f, 3.0f, -0.5f}, {0, 0, 0}, lightCol);
        sun.emissive = true;
        sun.iconKind = 0;
        scene.Add<HLIB::Engine::Components::Light>(sun.handle, {HLIB::Engine::Components::Light::Kind::Directional, {1, 0.96f, 0.82f}, 3.0f, 100.0f});

        const float skyCol[4] = {0.75f, 0.85f, 1.0f, 1.0f};
        auto& skyE = addEnt("SkyNode", "Sky Atmosphere", {-2.0f, 3.0f, -0.5f}, {0, 0, 0}, skyCol);
        skyE.emissive = true;
        skyE.iconKind = 5;

        const float moonCol[4] = {0.8f, 0.86f, 1.0f, 1.0f};
        auto& moon = addEnt("MoonNode", "Moon", {-4.0f, 4.0f, 2.0f}, {0, 0, 0}, moonCol);
        moon.emissive = true;
        moon.hidden = true;
        moon.iconKind = 15;
    }

    NativeEntity* Find(const std::string& id) {
        for (auto& e : entities) if (e.id == id) return &e;
        return nullptr;
    }

    Vec3 Eye() const {
        float y = yaw * kDeg, p = pitch * kDeg;
        return {target.x + dist * std::cos(p) * std::sin(y), target.y + dist * std::sin(p), target.z + dist * std::cos(p) * std::cos(y)};
    }
    void CameraBasis(Vec3& r, Vec3& u, Vec3& f) const {
        f = HLIB::Engine::Core::Normalize(target - Eye());
        r = {std::cos(yaw * kDeg), 0.0f, -std::sin(yaw * kDeg)};
        u = HLIB::Engine::Core::Cross(r, f);
    }
    float NearClip() const { return std::max(clipStart, dist * 2.0e-4f); }
    float FarClip() const { return std::max(clipEnd, dist * 4.0f); }
    Mat4 View() const {
        Vec3 r, u, f;
        CameraBasis(r, u, f);
        Vec3 e = Eye();
        Mat4 m;
        m.m[0] = r.x; m.m[4] = r.y; m.m[8] = r.z;   m.m[12] = -HLIB::Engine::Core::Dot(r, e);
        m.m[1] = u.x; m.m[5] = u.y; m.m[9] = u.z;   m.m[13] = -HLIB::Engine::Core::Dot(u, e);
        m.m[2] = -f.x; m.m[6] = -f.y; m.m[10] = -f.z; m.m[14] = HLIB::Engine::Core::Dot(f, e);
        return m;
    }
    Mat4 Proj() const {
        float aspect = height > 0 ? (float)width / (float)height : 1.0f;
        return Mat4::Perspective(fov * kDeg, aspect, NearClip(), FarClip());
    }

    const SkyCache& UpdateSky() {
        NativeEntity* light = Find("LightNode");
        Vec3 sun = light ? HLIB::Engine::Core::Normalize(light->pos) : HLIB::Engine::Core::Normalize({0.4f, 0.8f, -0.5f});
        float altKm = std::max(0.002f, Eye().y / 1000.0f);
        bool night = lightIntensity < 0.001f;
        if (night) sun = HLIB::Engine::Core::Normalize({sun.x, -0.55f, sun.z});
        if (HLIB::Engine::Core::Length(sun - sky.keySun) < 1e-4f && std::fabs(lightIntensity - sky.lightI) < 1e-4f && std::fabs(altKm - sky.altKm) < 5e-4f)
            return sky;
        using namespace nat_sky;
        sky.sun = sun; sky.keySun = sun; sky.lightI = lightIntensity; sky.altKm = altKm; sky.night = night;
        D3 s = d3(sun.x, sun.y, sun.z), ro = d3(0, Re + altKm, 0);
        Vec3 sunE = ToV3(SunT(ro, s)) * sky.E;
        D3 up = d3(0, 0, 0);
        const int NE = 4, NA = 8;
        for (int ie = 0; ie < NE; ++ie)
            for (int ia = 0; ia < NA; ++ia) {
                double el = (ie + 0.5) * (PI / 2.0) / NE, az = (ia + 0.5) * 2.0 * PI / NA;
                D3 d = d3(std::cos(el) * std::cos(az), std::sin(el), std::cos(el) * std::sin(az));
                double wgt = std::sin(el) * std::cos(el) * (PI / 2.0 / NE) * (2.0 * PI / NA) / PI;
                up = add(up, mul(Atmos(ro, d, s), wgt));
            }
        Vec3 skyUp = ToV3(up) * sky.E;
        D3 fog = d3(0, 0, 0);
        const double el0 = 0.6 * PI / 180.0;
        for (int ia = 0; ia < NA; ++ia) {
            double az = (ia + 0.5) * 2.0 * PI / NA;
            fog = add(fog, mul(Atmos(ro, d3(std::cos(el0) * std::cos(az), std::sin(el0), std::cos(el0) * std::sin(az)), s), 1.0 / NA));
        }
        Vec3 fogCol = ToV3(fog) * sky.E;
        double hs = std::sqrt(s.x * s.x + s.z * s.z);
        D3 toSun = hs > 1e-6 ? d3(std::cos(el0) * s.x / hs, std::sin(el0), std::cos(el0) * s.z / hs) : d3(std::cos(el0), std::sin(el0), 0);
        Vec3 sunward = ToV3(Atmos(ro, toSun, s)) * sky.E;
        sky.fogSun = {std::max(0.0f, sunward.x - fogCol.x) * kSkyLookGain, std::max(0.0f, sunward.y - fogCol.y) * kSkyLookGain,
                      std::max(0.0f, sunward.z - fogCol.z) * kSkyLookGain};
        sky.fogCol = fogCol * kSkyLookGain;
        sky.skyUp = skyUp;
        float sy = std::max(sun.y, 0.0f);
        sky.skyDown = skyUp * 0.75f + sunE * (sy / 3.14159265f) * 0.25f;
        float key = Lum((sunE * (sy / 3.14159265f) + skyUp) * 0.18f);
        sky.exposure = std::clamp(0.16f / std::max(key, 1e-5f), 0.05f, 40.0f);
        sky.sunCol = sunE * lightIntensity;
        if (sky.night) {
            sky.sun = HLIB::Engine::Core::Normalize({-sun.x, std::fabs(sun.y) * 0.9f + 0.2f, -sun.z});
            sky.sunCol = {0.55f * 0.028f, 0.68f * 0.028f, 1.0f * 0.028f};
            sky.skyUp = {0.00045f, 0.00055f, 0.00085f};
            sky.skyDown = sky.skyUp * 0.3f;
            sky.fogCol = {0.00030f, 0.00038f, 0.00055f};
            sky.fogSun = {0, 0, 0};
            sky.exposure = 40.0f;
        }
        return sky;
    }
};

static NativeState g_nat;
static void BuildModeOverlay(ModeFrame& frame);  // NativeModeOverlay.inc
static void CopyOut(const std::string& s, char* out, int cap);
static std::string SelectionLocked();
static std::vector<float> BuildDrawData(const std::vector<float>& pos, const std::vector<int>& f);
namespace nat_fx { static void FillSkyStormTornadoLocked(float* out64); }

static double NowSeconds() {
    static const auto t0 = std::chrono::steady_clock::now();
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

static void AppendSphere(std::vector<float>& verts, std::vector<int>& faces, float r, int segs) {
    int base = (int)verts.size() / 3;
    int rings = std::max(4, segs / 2);
    for (int i = 0; i <= rings; ++i) {
        float v = (float)i / rings * kPi;
        float sy = std::cos(v), sr = std::sin(v);
        for (int j = 0; j < segs; ++j) {
            float u = (float)j / segs * 2.0f * kPi;
            verts.insert(verts.end(), {r * sr * std::cos(u), r * sy, r * sr * std::sin(u)});
        }
    }
    for (int i = 0; i < rings; ++i)
        for (int j = 0; j < segs; ++j) {
            int jn = (j + 1) % segs;
            int a = base + i * segs + j, b = base + i * segs + jn;
            int c = base + (i + 1) * segs + j, d = base + (i + 1) * segs + jn;
            if (i > 0) faces.insert(faces.end(), {a, b, d});
            if (i < rings - 1) faces.insert(faces.end(), {a, d, c});
        }
}

// ── Scene camera & smooth view helpers (matching viewport_camera.inc / hengine_viewport.cpp) ──
static const double kSmoothViewSeconds = 0.2;

static NativeEntity* SceneCameraLocked() {
    NativeEntity* e = g_nat.Find(g_nat.activeCam);
    if (e && e->isCamera && !e->hidden) return e;
    NativeEntity* d = g_nat.Find("CameraNode");
    return d && !d->hidden ? d : nullptr;
}
static float OutputAspect(const CamParams& c) { return (float)std::max(c.resX, 1) / (float)std::max(c.resY, 1); }
static void CameraTangents(const CamParams& c, float aspect, float& tanH, float& tanV) {
    float t = (c.sensor * 0.5f) / std::max(c.focal, 0.1f);
    if (aspect >= 1.0f) { tanH = t; tanV = t / aspect; }
    else { tanV = t; tanH = t * aspect; }
}
static void CameraShape(const CamParams& c, float& hw, float& hh, float& d) {
    float tanH, tanV;
    CameraTangents(c, OutputAspect(c), tanH, tanV);
    hw = 0.35f;
    d = std::min(hw / tanH, 2.5f);
    hw = tanH * d;
    hh = tanV * d;
}
static void RebuildCameraMeshLocked(NativeEntity& e) {
    float hw, hh, d;
    CameraShape(e.camp, hw, hh, d);
    float ty = hh * 1.15f, tw = hw * 0.6f, th = hw * 0.5f;
    std::vector<float> v = {0, 0, 0, -hw, -hh, -d, hw, -hh, -d, hw, hh, -d, -hw, hh, -d,
                            -tw, ty, -d, tw, ty, -d, 0, ty + th, -d};
    std::vector<int> f = {0, 2, 1, 0, 3, 2, 0, 4, 3, 0, 1, 4, 1, 2, 3, 1, 3, 4, 5, 6, 7};
    e.positions = std::move(v);
    e.faces = std::move(f);
    e.drawData = BuildDrawData(e.positions, e.faces);
    ++e.rev;
}
static void CameraBasisOf(const NativeEntity& e, Vec3& right, Vec3& up, Vec3& fwd) {
    Mat4 R = RotAxis(2, e.rot.z) * (RotAxis(1, e.rot.y) * RotAxis(0, e.rot.x));
    right = HLIB::Engine::Core::Normalize(R.TransformPoint({1, 0, 0}));
    up = HLIB::Engine::Core::Normalize(R.TransformPoint({0, 1, 0}));
    fwd = HLIB::Engine::Core::Normalize(R.TransformPoint({0, 0, -1}));
}
static void CameraViewTangents(float& tanH, float& tanV, float& vpTan) {
    CameraTangents(g_nat.cam, OutputAspect(g_nat.cam), tanH, tanV);
    float va = g_nat.height > 0 ? (float)g_nat.width / (float)g_nat.height : 1.0f;
    vpTan = std::max(tanV, tanH / va) / 0.88f;
}
static void CancelFlyLocked() {
    auto& f = g_nat.fly;
    if (f.on && f.fovAnim) g_nat.fov = g_nat.saved.fov;
    f.on = false; f.rot = false; f.fovAnim = false; f.endCam = false;
}
static bool CameraViewPendingLocked() { return g_nat.fly.on && g_nat.fly.endCam; }
static void SyncCameraViewLocked() {
    if (!g_nat.camView) return;
    NativeEntity* e = SceneCameraLocked();
    if (!e) { g_nat.camView = false; return; }
    Vec3 r, u, f;
    CameraBasisOf(*e, r, u, f);
    g_nat.pitch = std::clamp(std::asin(std::clamp(-f.y, -1.0f, 1.0f)) / kDeg, -89.9f, 89.9f);
    g_nat.yaw = std::atan2(-f.x, -f.z) / kDeg;
    g_nat.target = e->pos + f * g_nat.dist;
    float tanH, tanV, vpTan;
    CameraViewTangents(tanH, tanV, vpTan);
    g_nat.fov = 2.0f * std::atan(vpTan) / kDeg;
}
static void WriteCameraFromViewLocked() {
    NativeEntity* e = SceneCameraLocked();
    if (!e) return;
    Vec3 eye = g_nat.Eye(), f = HLIB::Engine::Core::Normalize(g_nat.target - eye);
    e->pos = eye;
    e->rot = {std::asin(std::clamp(f.y, -1.0f, 1.0f)) / kDeg, std::atan2(-f.x, -f.z) / kDeg, 0.0f};
    if (auto* tr = g_nat.scene.Get<HLIB::Engine::Components::Transform>(e->handle)) tr->position = e->pos;
    g_nat.camMoved = true;
}
static void EnterCameraViewLocked() {
    if (g_nat.camView || !SceneCameraLocked()) return;
    CancelFlyLocked();
    g_nat.saved = {g_nat.target, g_nat.yaw, g_nat.pitch, g_nat.dist, g_nat.fov};
    g_nat.dist = std::clamp(g_nat.cam.focusDist, 1.0f, 20.0f);
    g_nat.camView = true;
    SyncCameraViewLocked();
}
static void LeaveCameraViewLocked() {
    if (!g_nat.camView) { if (g_nat.fly.on && g_nat.fly.endCam) CancelFlyLocked(); return; }
    g_nat.camView = false;
    g_nat.fov = g_nat.saved.fov;
}
static void SmoothEnterCameraViewLocked() {
    if (g_nat.camView || !SceneCameraLocked()) return;
    Vec3 t0 = g_nat.target; float y0 = g_nat.yaw, p0 = g_nat.pitch, d0 = g_nat.dist, fv0 = g_nat.fov;
    EnterCameraViewLocked();
    if (!g_nat.camView) return;
    Vec3 t1 = g_nat.target; float y1 = g_nat.yaw, p1 = g_nat.pitch, d1 = g_nat.dist, fv1 = g_nat.fov;
    g_nat.camView = false;
    g_nat.target = t0; g_nat.yaw = y0; g_nat.pitch = p0; g_nat.dist = d0; g_nat.fov = fv0;
    auto& f = g_nat.fly;
    f.t0 = t0; f.t1 = t1; f.d0 = d0; f.d1 = d1;
    f.yaw0 = y0; f.yaw1 = y0 + std::remainder(y1 - y0, 360.0f);
    f.pitch0 = p0; f.pitch1 = p1;
    f.fov0 = fv0; f.fov1 = fv1;
    f.rot = true; f.fovAnim = true; f.endCam = true;
    f.start = NowSeconds(); f.dur = kSmoothViewSeconds; f.on = true;
}
static void SmoothLeaveCameraViewLocked() {
    if (CameraViewPendingLocked()) { CancelFlyLocked(); return; }
    if (!g_nat.camView) return;
    float fv0 = g_nat.fov;
    LeaveCameraViewLocked();
    float fv1 = g_nat.fov;
    g_nat.fov = fv0;
    auto& f = g_nat.fly;
    f.t0 = f.t1 = g_nat.target; f.d0 = f.d1 = g_nat.dist;
    f.fov0 = fv0; f.fov1 = fv1;
    f.rot = false; f.fovAnim = true; f.endCam = false;
    f.start = NowSeconds(); f.dur = kSmoothViewSeconds; f.on = true;
}
static bool CameraNavLocked() {
    if (!g_nat.camView) return false;
    if (g_nat.camLock) return true;
    LeaveCameraViewLocked();
    return false;
}
static void SmoothViewToLocked(float yaw, float pitch) {
    auto& f = g_nat.fly;
    CancelFlyLocked();
    f.t0 = f.t1 = g_nat.target;
    f.d0 = f.d1 = g_nat.dist;
    f.yaw0 = g_nat.yaw;
    f.yaw1 = f.yaw0 + std::remainder(yaw - f.yaw0, 360.0f);
    f.pitch0 = g_nat.pitch; f.pitch1 = pitch;
    f.rot = true; f.fovAnim = false; f.endCam = false;
    f.start = NowSeconds(); f.dur = kSmoothViewSeconds; f.on = true;
}
static void StepFlyLocked() {
    auto& f = g_nat.fly;
    if (!f.on) return;
    float t = (float)std::clamp((NowSeconds() - f.start) / std::max(f.dur, 1e-4), 0.0, 1.0);
    float e = t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
    g_nat.target = f.t0 + (f.t1 - f.t0) * e;
    g_nat.dist = f.d0 + (f.d1 - f.d0) * e;
    if (f.rot) {
        g_nat.yaw = f.yaw0 + (f.yaw1 - f.yaw0) * e;
        g_nat.pitch = f.pitch0 + (f.pitch1 - f.pitch0) * e;
        if (t >= 1.0f) { g_nat.yaw = std::remainder(f.yaw1, 360.0f); g_nat.pitch = f.pitch1; }
    }
    if (f.fovAnim) g_nat.fov = f.fov0 + (f.fov1 - f.fov0) * e;
    if (t >= 1.0f) {
        bool enter = f.endCam;
        f.on = false; f.rot = false; f.fovAnim = false; f.endCam = false;
        if (enter) { g_nat.camView = true; SyncCameraViewLocked(); }
    }
}
static Vec3 RotateAbout(Vec3 v, Vec3 axis, float deg) {
    float r = deg * kDeg, c = std::cos(r), s = std::sin(r);
    return v * c + HLIB::Engine::Core::Cross(axis, v) * s + axis * (HLIB::Engine::Core::Dot(axis, v) * (1.0f - c));
}
static bool SelectionCenterLocked(Vec3& out) {
    Vec3 sum{0, 0, 0};
    int n = 0;
    if (const NativeEntity* a = g_nat.Find(g_nat.selected)) { sum = sum + a->pos; ++n; }
    for (const auto& id : g_nat.selExtra)
        if (const NativeEntity* o = g_nat.Find(id)) { sum = sum + o->pos; ++n; }
    if (!n) return false;
    out = sum * (1.0f / (float)n);
    return true;
}

// ── HR_SceneSource callbacks backed by NativeState (HScene) ──
static int Nat_GetEntityCount() {
    std::lock_guard<std::mutex> lock(g_nat.mutex);
    return (int)g_nat.entities.size();
}
static int Nat_GetEntityId(int idx, char* outId, int maxLen) {
    std::lock_guard<std::mutex> lock(g_nat.mutex);
    if (idx < 0 || idx >= (int)g_nat.entities.size() || !outId || maxLen <= 0) return 0;
    const std::string& id = g_nat.entities[(size_t)idx].id;
    size_t n = std::min(id.size(), (size_t)maxLen - 1);
    std::memcpy(outId, id.data(), n);
    outId[n] = 0;
    return 1;
}
static int Nat_GetEntityState(const char* id, float* out24) {
    std::lock_guard<std::mutex> lock(g_nat.mutex);
    NativeEntity* e = g_nat.Find(id ? id : "");
    if (!e || !out24) return 0;
    Mat4 M = ModelMat(e->pos, e->rot, e->scl);
    std::memcpy(out24, M.m.data(), 64);
    std::memcpy(out24 + 16, e->color, 16);
    bool hideCam = g_nat.camView && e->isCamera && SceneCameraLocked() == e;
    int flags = ((e->hidden || hideCam) ? 1 : 0) | (e->isCamera ? 2 : 0) | (e->lightType ? 4 : 0) | (e->emissive ? 8 : 0) | (e->iconHidden ? 16 : 0);
    out24[20] = (float)flags;
    out24[21] = (float)(e->rev & 0xFFFFFF);
    out24[22] = (float)e->drawData.size();
    out24[23] = (float)e->lightType;
    return 1;
}
static int Nat_GetEntityDrawData(const char* id, float* out, int cap) {
    std::lock_guard<std::mutex> lock(g_nat.mutex);
    NativeEntity* e = g_nat.Find(id ? id : "");
    if (!e) return 0;
    int n = (int)e->drawData.size();
    if (out && cap >= n && n > 0) std::memcpy(out, e->drawData.data(), (size_t)n * sizeof(float));
    return n;
}
static void Nat_GetViewState(float* out48) {
    std::lock_guard<std::mutex> lock(g_nat.mutex);
    if (!out48) return;
    StepFlyLocked();
    if (g_nat.camView) SyncCameraViewLocked();
    std::memset(out48, 0, 48 * sizeof(float));
    if (!g_nat.camView && g_nat.lensMm > 0 && g_nat.width > 0 && g_nat.height > 0)
        g_nat.fov = std::clamp(2.0f * std::atan(36.0f / g_nat.lensMm * g_nat.height / g_nat.width) / kDeg, 1.0f, 170.0f);
    Mat4 V = g_nat.View(), P = g_nat.Proj();
    std::memcpy(out48, V.m.data(), 64);
    std::memcpy(out48 + 16, P.m.data(), 64);
    Vec3 eye = g_nat.Eye();
    out48[32] = eye.x; out48[33] = eye.y; out48[34] = eye.z;
    out48[35] = (float)g_nat.renderMode;
    out48[36] = g_nat.showGrid ? 1.0f : 0.0f;
    out48[37] = g_nat.dist;
    out48[38] = g_nat.FarClip();
    NativeEntity* light = g_nat.Find("LightNode");
    Vec3 sunDir = light ? HLIB::Engine::Core::Normalize(light->pos) : HLIB::Engine::Core::Normalize({0.4f, 0.8f, -0.5f});
    Vec3 ld = sunDir * g_nat.lightIntensity;
    out48[39] = ld.x; out48[40] = ld.y; out48[41] = ld.z;
    out48[42] = g_nat.skyEnabled ? 1.0f : 0.0f;
    out48[43] = 0.0f;
    out48[44] = 0.0f;
    out48[45] = (float)g_nat.width;
    out48[46] = (float)g_nat.height;
    out48[47] = g_nat.NearClip();
}
static int Nat_GetSelection(char* out, int cap) {
    std::lock_guard<std::mutex> lock(g_nat.mutex);
    std::string s = SelectionLocked();
    if (out && cap > 0) CopyOut(s, out, cap);
    return (int)s.size();
}
static int Nat_GetEntityExtra(const char* id, float* out16) {
    std::lock_guard<std::mutex> lock(g_nat.mutex);
    NativeEntity* e = g_nat.Find(id ? id : "");
    if (!e || !out16) return 0;
    std::memset(out16, 0, 16 * sizeof(float));
    int ik = e->iconKind;
    if (ik < 0 && e->lightType > 0) ik = std::clamp(e->lightType, 1, 4);
    out16[0] = (float)ik;
    out16[1] = (ik >= 0 && ik < 24 && g_nat.icons[ik].w > 0) ? 1.0f : 0.0f;
    if (e->isCamera) {
        float hw, hh, d;
        CameraShape(e->camp, hw, hh, d);
        out16[2] = hw; out16[3] = hh; out16[4] = d;
        out16[5] = (e == SceneCameraLocked()) ? 1.0f : 0.0f;
    }
    out16[6] = e->lspot;
    out16[7] = e->lradius;
    // no selection outline while a mode draws its own visuals
    out16[8] = g_nat.edit.on || g_nat.sculptMode ? 0.0f
               : g_nat.selected == e->id ? 1.0f
               : (std::find(g_nat.selExtra.begin(), g_nat.selExtra.end(), e->id) != g_nat.selExtra.end() ? 2.0f : 0.0f);
    Mat4 R = RotAxis(2, e->rot.z) * (RotAxis(1, e->rot.y) * RotAxis(0, e->rot.x));
    Vec3 f = HLIB::Engine::Core::Normalize(R.TransformPoint({0, 0, -1})), r = HLIB::Engine::Core::Normalize(R.TransformPoint({1, 0, 0}));
    out16[9] = f.x; out16[10] = f.y; out16[11] = f.z;
    out16[12] = r.x; out16[13] = r.y; out16[14] = r.z;
    out16[15] = (!e->texRgba.empty() && e->texW > 0 && e->texH > 0) ? (float)((e->texRev & 0xFFFFFF) | 1u) : 0.0f;
    return 1;
}
static int Nat_GetLightIcon(int kind, unsigned char* rgba, int cap, int* w, int* h) {
    std::lock_guard<std::mutex> lock(g_nat.mutex);
    if (kind < 0 || kind >= 24) return 0;
    const auto& ic = g_nat.icons[kind];
    if (w) *w = ic.w;
    if (h) *h = ic.h;
    int n = (int)ic.rgba.size();
    if (rgba && cap >= n && n > 0) std::memcpy(rgba, ic.rgba.data(), (size_t)n);
    return n;
}
static void Nat_GetOverlayState(float* out24) {
    std::lock_guard<std::mutex> lock(g_nat.mutex);
    if (!out24) return;
    std::memset(out24, 0, 24 * sizeof(float));
    out24[0] = (float)g_nat.gizmoMode;
    out24[1] = (float)g_nat.gizmoAxis;
    NativeEntity* sel = g_nat.Find(g_nat.selected);
    if (sel && !sel->isCamera && sel->iconKind < 0 && g_nat.gizmoMode != 0 && !g_nat.edit.on && !g_nat.sculptMode) {
        out24[2] = sel->pos.x; out24[3] = sel->pos.y; out24[4] = sel->pos.z;
        out24[5] = 1.0f;
    }
    out24[6] = g_nat.cursor3D.x; out24[7] = g_nat.cursor3D.y; out24[8] = g_nat.cursor3D.z;
    out24[9] = (g_nat.cursor3D.x != 0 || g_nat.cursor3D.y != 0 || g_nat.cursor3D.z != 0) ? 1.0f : 0.0f;
    out24[10] = (float)(g_nat.iconRev & 0xFFFFFF);
    out24[11] = g_nat.fov;
    out24[12] = (float)g_nat.height;
}
static void Nat_GetSkyState(float* out64) {
    std::lock_guard<std::mutex> lock(g_nat.mutex);
    if (!out64) return;
    nat_sky::StartBakeOnce();
    std::memset(out64, 0, 64 * sizeof(float));
    const SkyCache& F = g_nat.UpdateSky();
    float timeSec = (float)NowSeconds();
    float dtc = timeSec - g_nat.cloudLastT;
    g_nat.cloudLastT = timeSec;
    if (g_nat.cloudAnimate && dtc > 0.0f && dtc < 0.5f) g_nat.cloudClock += dtc * 15.0f;

    auto put3 = [&](int idx, Vec3 v) { out64[idx] = v.x; out64[idx + 1] = v.y; out64[idx + 2] = v.z; };
    put3(0, F.sun); put3(3, F.sunCol); put3(6, F.skyUp); put3(9, F.skyDown); put3(12, F.fogCol); put3(15, F.fogSun);
    out64[18] = F.exposure;
    out64[19] = F.altKm;
    out64[20] = F.night ? 0.0015f : F.E * F.lightI;
    out64[21] = F.night ? 1.0f : 0.0f;
    out64[22] = F.night ? 1.0f : nat_sky::kSkyLookGain;
    out64[23] = g_nat.cloudClock * g_nat.cloudSpeed;
    out64[24] = nat_sky::g_noiseBaked.load() ? g_nat.cloudCoverage : 0.0f;
    out64[25] = g_nat.cloudDensity;
    float cb = std::max(g_nat.cloudHeight, 0.05f);
    out64[26] = cb; out64[27] = cb + 3.0f;
    out64[28] = g_nat.moon.on ? 1.0f : 0.0f;
    out64[29] = g_nat.moon.size;
    out64[30] = g_nat.moon.glow;
    out64[31] = g_nat.moon.stars;
    out64[32] = std::acos(std::clamp(2.0f * g_nat.moon.phase - 1.0f, -1.0f, 1.0f));
    out64[33] = g_nat.moon.col[0]; out64[34] = g_nat.moon.col[1]; out64[35] = g_nat.moon.col[2];
    nat_fx::FillSkyStormTornadoLocked(out64);
    Vec3 r, u, f;
    g_nat.CameraBasis(r, u, f);
    put3(51, r); put3(54, u); put3(57, f);
    out64[60] = std::tan(g_nat.fov * kDeg * 0.5f);
    out64[61] = g_nat.height > 0 ? (float)g_nat.width / (float)g_nat.height : 1.0f;
    out64[62] = nat_sky::g_noiseBaked.load() ? 1.0f : 0.0f;
    out64[63] = 0.0f;
}
static int Nat_GetSkyNoise(unsigned char* rgba, int cap, int* dim) {
    nat_sky::StartBakeOnce();
    if (!nat_sky::g_noiseBaked.load() || nat_sky::g_noiseRgba.empty()) {
        if (dim) *dim = 0;
        return 0;
    }
    if (dim) *dim = nat_sky::kNoiseN;
    int total = (int)nat_sky::g_noiseRgba.size();
    if (rgba && cap >= total) std::memcpy(rgba, nat_sky::g_noiseRgba.data(), (size_t)total);
    return total;
}
static void Nat_GetShadowState(float* out20) {
    std::lock_guard<std::mutex> lock(g_nat.mutex);
    if (!out20) return;
    std::memset(out20, 0, 20 * sizeof(float));
    const SkyCache& F = g_nat.UpdateSky();
    if (F.sun.y <= 0.0f) return;
    float R = 8.0f;
    Vec3 c = g_nat.target;
    Vec3 up = std::fabs(F.sun.y) > 0.95f ? Vec3{0, 0, 1} : Vec3{0, 1, 0};
    Mat4 lv = Mat4::LookAt(c + F.sun * (R * 3.0f), c, up);
    Mat4 lp = OrthoMat(-R, R, -R, R, 0.1f, R * 6.0f);
    Mat4 lvp = lp * lv;
    std::memcpy(out20, lvp.m.data(), 64);
    out20[16] = R;
    out20[17] = 1.0f;
}
static int Nat_GetEntityTexture(const char* id, int slot, unsigned char* rgba, int cap, int* w, int* h, unsigned int* rev) {
    std::lock_guard<std::mutex> lock(g_nat.mutex);
    NativeEntity* e = g_nat.Find(id ? id : "");
    if (!e || slot != 0) return 0;
    if (w) *w = e->texW;
    if (h) *h = e->texH;
    if (rev) *rev = e->texRev;
    int n = (int)e->texRgba.size();
    if (n <= 0) return 0;
    if (rgba && cap >= n) std::memcpy(rgba, e->texRgba.data(), (size_t)n);
    return n;
}

// ── E5 editing: HENGINEViewport's semantics (hengine_viewport.cpp) on the native scene. HENGINECore binds the HR_Vp_*
// exports below into its g_vp table, so its IPC handlers drive the native scene exactly as they drive the legacy one. ──
static void CopyOut(const std::string& s, char* out, int cap) {
    if (!out || cap <= 0) return;
    size_t n = std::min(s.size(), (size_t)cap - 1);
    std::memcpy(out, s.data(), n);
    out[n] = 0;
}
static std::string SelectionLocked() {
    std::string s = g_nat.selected;
    for (const auto& id : g_nat.selExtra) s += "\n" + id;
    return s;
}
static bool IsBuiltin(const std::string& s) {
    static const char* k[] = {"CameraNode", "LightNode", "SkyNode", "RainNode", "SnowNode", "LightningNode", "FogNode", "WindNode",
                              "MoonNode", "GravityNode", "TornadoNode", "StormNode", "TimeNode"};
    for (const char* b : k) if (s == b) return true;
    return false;
}

// Entity::SetMesh: normals smoothed across faces within 40 degrees, box-projected UVs (8 floats per triangle corner)
static std::vector<float> BuildDrawData(const std::vector<float>& pos, const std::vector<int>& f) {
    static const float kCreaseCos = std::cos(40.0f * kDeg);
    size_t vc = pos.size() / 3, fc = f.size() / 3;
    auto P = [&](int i) { return Vec3{pos[(size_t)i * 3], pos[(size_t)i * 3 + 1], pos[(size_t)i * 3 + 2]}; };
    std::vector<Vec3> area(fc), unit(fc);
    std::vector<std::vector<int>> vertFaces(vc);
    for (size_t t = 0; t < fc; ++t) {
        Vec3 p0 = P(f[t * 3]), p1 = P(f[t * 3 + 1]), p2 = P(f[t * 3 + 2]);
        area[t] = HLIB::Engine::Core::Cross(p1 - p0, p2 - p0);
        float l = HLIB::Engine::Core::Length(area[t]);
        unit[t] = l > 1e-12f ? area[t] * (1.0f / l) : Vec3{0, 1, 0};
        for (int k = 0; k < 3; ++k) vertFaces[(size_t)f[t * 3 + k]].push_back((int)t);
    }
    std::vector<float> out;
    out.reserve(fc * 24);
    for (size_t t = 0; t < fc; ++t) {
        Vec3 an = unit[t];
        int ax = std::fabs(an.x) > std::fabs(an.y) ? (std::fabs(an.x) > std::fabs(an.z) ? 0 : 2) : (std::fabs(an.y) > std::fabs(an.z) ? 1 : 2);
        for (int k = 0; k < 3; ++k) {
            int i = f[t * 3 + k];
            Vec3 n{0, 0, 0};
            for (int o : vertFaces[(size_t)i])
                if (HLIB::Engine::Core::Dot(unit[(size_t)o], unit[t]) >= kCreaseCos) n = n + area[(size_t)o];
            n = HLIB::Engine::Core::Length(n) > 1e-12f ? HLIB::Engine::Core::Normalize(n) : unit[t];
            Vec3 p = P(i);
            float u = ax == 0 ? p.z + 0.5f : p.x + 0.5f, v = ax == 1 ? p.z + 0.5f : p.y + 0.5f;
            out.insert(out.end(), {p.x, p.y, p.z, n.x, n.y, n.z, u, v});
        }
    }
    return out;
}

static void RayLocked(float px, float py, Vec3& o, Vec3& d) {
    Vec3 r, u, f;
    g_nat.CameraBasis(r, u, f);
    float t = std::tan(g_nat.fov * kDeg * 0.5f);
    float aspect = g_nat.height > 0 ? (float)g_nat.width / (float)g_nat.height : 1.0f;
    float nx = (2.0f * px / (float)std::max(g_nat.width, 1) - 1.0f) * t * aspect;
    float ny = (1.0f - 2.0f * py / (float)std::max(g_nat.height, 1)) * t;
    o = g_nat.Eye();
    d = HLIB::Engine::Core::Normalize(f + r * nx + u * ny);
}

static bool ProjectLocked(Vec3 p, float& sx, float& sy) {
    Mat4 vp = g_nat.Proj() * g_nat.View();
    const float* m = vp.m.data();
    float x = m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12];
    float y = m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13];
    float w = m[3] * p.x + m[7] * p.y + m[11] * p.z + m[15];
    if (w <= 1e-6f) return false;
    sx = (x / w * 0.5f + 0.5f) * (float)g_nat.width;
    sy = (1.0f - (y / w * 0.5f + 0.5f)) * (float)g_nat.height;  // window y grows downward
    return true;
}

static float DistToSegment(float px, float py, float ax, float ay, float bx, float by) {
    float dx = bx - ax, dy = by - ay, l2 = dx * dx + dy * dy;
    float t = l2 > 0 ? std::clamp(((px - ax) * dx + (py - ay) * dy) / l2, 0.0f, 1.0f) : 0.0f;
    float cx = ax + t * dx - px, cy = ay + t * dy - py;
    return std::sqrt(cx * cx + cy * cy);
}
static int AxisFromString(const char* s) {
    if (!s || !*s) return -1;
    switch (s[0]) {
        case 'x': case 'X': return 0;
        case 'y': case 'Y': return 1;
        case 'z': case 'Z': return 2;
        default: return -1;  // "VIEW" or unknown -> free transform
    }
}

// gizmo drag (all under g_nat.mutex)
struct DragStart { std::string id; Vec3 pos, rot, scl; };
struct Drag {
    bool on = false;
    float x0 = 0, y0 = 0, effX = 0, effY = 0, lastX = 0, lastY = 0;
    Vec3 pos{0, 0, 0}, rot{0, 0, 0}, scl{1, 1, 1};
    Vec3 pivotW{0, 0, 0};
    std::vector<DragStart> extra;
} g_drag;
struct { bool active = false; float move = 1.0f, rotDeg = 15.0f, scale = 0.1f; } g_snap;
bool g_precision = false;
static float SnapTo(float v, float step) { return std::round(v / step) * step; }

static Vec3 ComputePivotLocked(const NativeEntity& act) {
    switch (g_nat.pivotMode) {
        case NativeState::PivotMode::Active:
        case NativeState::PivotMode::Individual:
            return act.pos;
        case NativeState::PivotMode::Cursor:
            return g_nat.cursor3D;
        case NativeState::PivotMode::Median:
        default: {
            Vec3 sum = act.pos;
            int n = 1;
            for (const auto& id : g_nat.selExtra)
                if (const NativeEntity* o = g_nat.Find(id)) { sum = sum + o->pos; ++n; }
            return sum * (1.0f / (float)n);
        }
    }
}

static void BeginDragLocked(const NativeEntity& e, float x, float y) {
    g_drag.on = true;
    g_drag.x0 = x; g_drag.y0 = y;
    g_drag.effX = g_drag.lastX = x;
    g_drag.effY = g_drag.lastY = y;
    g_drag.pos = e.pos; g_drag.rot = e.rot; g_drag.scl = e.scl;
    g_drag.extra.clear();
    for (const auto& id : g_nat.selExtra)
        if (const NativeEntity* o = g_nat.Find(id); o && id != e.id) g_drag.extra.push_back({id, o->pos, o->rot, o->scl});
    // Add child descendants for parenting (with cycle guard via drag.extra uniqueness)
    std::function<void(const std::string&)> addChildren = [&](const std::string& pid) {
        for (const auto& o : g_nat.entities) {
            if (o.parentId == pid && o.id != e.id) {
                if (std::none_of(g_drag.extra.begin(), g_drag.extra.end(), [&](const DragStart& d) { return d.id == o.id; })) {
                    g_drag.extra.push_back({o.id, o.pos, o.rot, o.scl});
                    addChildren(o.id);
                }
            }
        }
    };
    addChildren(e.id);
    for (const auto& id : g_nat.selExtra) addChildren(id);
    g_drag.pivotW = ComputePivotLocked(e);
}

static void ApplyDragToExtrasLocked(NativeEntity& act) {
    Vec3 dp = act.pos - g_drag.pos, dr = act.rot - g_drag.rot;
    auto ratio = [](float a, float b) { return std::fabs(b) > 1e-8f ? a / b : 1.0f; };
    Vec3 k{ratio(act.scl.x, g_drag.scl.x), ratio(act.scl.y, g_drag.scl.y), ratio(act.scl.z, g_drag.scl.z)};

    auto rotAxis = [](Vec3 v, int ax, float deg) -> Vec3 {
        float c = std::cos(deg * kDeg), sn = std::sin(deg * kDeg);
        if (ax == 0) return {v.x, v.y * c - v.z * sn, v.y * sn + v.z * c};
        if (ax == 1) return {v.x * c + v.z * sn, v.y, -v.x * sn + v.z * c};
        return {v.x * c - v.y * sn, v.x * sn + v.y * c, v.z};
    };

    if (g_nat.pivotMode == NativeState::PivotMode::Individual) {
        for (const auto& s : g_drag.extra) {
            NativeEntity* o = g_nat.Find(s.id);
            if (!o) continue;
            if (g_nat.gizmoMode == 1) o->pos = s.pos + dp;
            else if (g_nat.gizmoMode == 2) { o->pos = s.pos; o->rot = s.rot + dr; }
            else if (g_nat.gizmoMode == 3) { o->pos = s.pos; o->scl = {s.scl.x * k.x, s.scl.y * k.y, s.scl.z * k.z}; }
        }
        return;
    }

    Vec3 pivot = g_drag.pivotW;
    if (g_nat.pivotMode == NativeState::PivotMode::Median || g_nat.pivotMode == NativeState::PivotMode::Cursor) {
        if (g_nat.gizmoMode == 2) {
            Vec3 off = g_drag.pos - pivot;
            off = rotAxis(rotAxis(rotAxis(off, 0, dr.x), 1, dr.y), 2, dr.z);
            act.pos = pivot + off;
        } else if (g_nat.gizmoMode == 3) {
            Vec3 off = g_drag.pos - pivot;
            act.pos = pivot + Vec3{off.x * k.x, off.y * k.y, off.z * k.z};
        }
    }

    for (const auto& s : g_drag.extra) {
        NativeEntity* o = g_nat.Find(s.id);
        if (!o) continue;
        if (g_nat.gizmoMode == 1) {
            o->pos = s.pos + dp;
        } else if (g_nat.gizmoMode == 2) {
            Vec3 off = s.pos - pivot;
            off = rotAxis(rotAxis(rotAxis(off, 0, dr.x), 1, dr.y), 2, dr.z);
            o->pos = pivot + off;
            o->rot = s.rot + dr;
        } else if (g_nat.gizmoMode == 3) {
            Vec3 off = s.pos - pivot;
            o->pos = pivot + Vec3{off.x * k.x, off.y * k.y, off.z * k.z};
            o->scl = {s.scl.x * k.x, s.scl.y * k.y, s.scl.z * k.z};
        }
    }
}
static void SyncSceneTransform(NativeEntity& e) {
    if (auto* tr = g_nat.scene.Get<HLIB::Engine::Components::Transform>(e.handle)) { tr->position = e.pos; tr->scale = e.scl; }
}

}  // namespace

extern "C" {

HR_API HR_Viewport* HR_NativeCreate(char* err, int errCap) {
    HR_SceneSource src{
        HR_ABI_VERSION,
        Nat_GetEntityCount,
        Nat_GetEntityId,
        Nat_GetEntityState,
        Nat_GetEntityDrawData,
        Nat_GetViewState,
        Nat_GetSelection,
        Nat_GetEntityExtra,
        Nat_GetLightIcon,
        Nat_GetOverlayState,
        Nat_GetSkyState,
        Nat_GetSkyNoise,
        Nat_GetShadowState,
        Nat_GetEntityTexture,
    };
    HR_Viewport* vp = HR_Create(&src, err, errCap);
    HR_SetModeOverlay(vp, BuildModeOverlay);
    return vp;
}

HR_API void HR_NativeSetSize(int w, int h) {
    std::lock_guard<std::mutex> lock(g_nat.mutex);
    g_nat.width = std::max(1, w);
    g_nat.height = std::max(1, h);
}

HR_API void HR_NativeSetLightIcon(int kind, const unsigned char* rgba, int w, int h) {
    std::lock_guard<std::mutex> lock(g_nat.mutex);
    if (kind < 0 || kind >= 24 || !rgba || w <= 0 || h <= 0) return;
    g_nat.icons[kind].rgba.assign(rgba, rgba + (size_t)w * h * 4);
    g_nat.icons[kind].w = w;
    g_nat.icons[kind].h = h;
    ++g_nat.iconRev;
}

HR_API void HR_NativeSetShowGrid(int on) {
    std::lock_guard<std::mutex> lock(g_nat.mutex);
    g_nat.showGrid = on != 0;
}

HR_API void HR_NativeSetRenderMode(int mode) {
    std::lock_guard<std::mutex> lock(g_nat.mutex);
    g_nat.renderMode = mode;
}

HR_API void HR_NativeSetView(const float* cam7, float fov, float lightIntensity, float lensMm, float clipStart, float clipEnd) {
    std::lock_guard<std::mutex> lock(g_nat.mutex);
    if (cam7) {
        g_nat.target = {cam7[0], cam7[1], cam7[2]};
        g_nat.yaw = cam7[3];
        g_nat.pitch = cam7[4];
        g_nat.dist = std::max(0.05f, cam7[5]);
        if (cam7[6] > 0.0f) g_nat.fov = cam7[6];
    }
    if (fov > 0.0f) { g_nat.fov = fov; g_nat.lensMm = 0.0f; }
    if (lightIntensity >= 0.0f) g_nat.lightIntensity = std::clamp(lightIntensity * 3.0f, 0.0f, 30.0f);
    if (lensMm > 0.0f) {
        g_nat.lensMm = lensMm;
        if (clipStart > 0.0f) g_nat.clipStart = clipStart;
        if (clipEnd > clipStart) g_nat.clipEnd = clipEnd;
    }
}

// ── HR_Vp_*: same names and signatures as HENGINEViewport's Aetheris_Viewport_* exports (hz_viewport_api.h) ──
#define VP_LOCK std::lock_guard<std::mutex> lock(g_nat.mutex)

HR_API void HR_Vp_GetViewportSize(int* width, int* height) {
    VP_LOCK;
    if (width) *width = g_nat.width;
    if (height) *height = g_nat.height;
}

HR_API void HR_Vp_PanCamera(float dx, float dy) {
    VP_LOCK;
    CancelFlyLocked();
    bool follow = CameraNavLocked();
    Vec3 r, u, f;
    g_nat.CameraBasis(r, u, f);
    float k = g_nat.dist * 0.5f;
    g_nat.target = g_nat.target - r * (dx * k) - u * (dy * k);
    if (follow) WriteCameraFromViewLocked();
}
HR_API void HR_Vp_OrbitCamera(float dyaw, float dpitch) {
    VP_LOCK;
    CancelFlyLocked();
    bool follow = CameraNavLocked();
    Vec3 pivot{0, 0, 0};
    bool around = g_nat.orbitSel && !follow && SelectionCenterLocked(pivot);
    Vec3 eye0 = g_nat.Eye();
    float pitch0 = g_nat.pitch;
    float reverse = (!follow && std::cos(g_nat.pitch * kDeg) < 0.0f) ? -1.0f : 1.0f;
    dyaw *= reverse;
    g_nat.yaw += dyaw;
    g_nat.pitch = follow ? std::clamp(g_nat.pitch - dpitch, -89.0f, 89.0f) : std::remainder(g_nat.pitch - dpitch, 360.0f);
    if (around) {
        float dP = std::remainder(g_nat.pitch - pitch0, 360.0f);
        Vec3 o = RotateAbout(eye0 - pivot, {0, 1, 0}, dyaw);
        float cy = std::cos(g_nat.yaw * kDeg), sy = std::sin(g_nat.yaw * kDeg);
        o = RotateAbout(o, {cy, 0, -sy}, -dP);
        Vec3 eye1 = pivot + o;
        float cp = std::cos(g_nat.pitch * kDeg), sp = std::sin(g_nat.pitch * kDeg);
        g_nat.target = eye1 - Vec3{g_nat.dist * cp * sy, g_nat.dist * sp, g_nat.dist * cp * cy};
    }
    if (follow) WriteCameraFromViewLocked();
}
HR_API void HR_Vp_ZoomCamera(float amount) {
    VP_LOCK;
    CancelFlyLocked();
    bool follow = CameraNavLocked();
    float want = g_nat.dist - amount * std::max(g_nat.dist * 0.12f, 0.25f);
    if (want < 0.05f) {
        Vec3 r, u, f;
        g_nat.CameraBasis(r, u, f);
        g_nat.target = g_nat.target + f * (0.05f - want);
        want = 0.05f;
    }
    g_nat.dist = std::min(want, g_nat.MaxDist());
    if (follow) WriteCameraFromViewLocked();
}
// Orbit camera as 8 floats: target x/y/z, yaw, pitch (degrees), distance, vertical fov (degrees), unused.
HR_API void HR_Vp_GetCamera(float* out8) {
    VP_LOCK;
    if (!out8) return;
    float v[8] = {g_nat.target.x, g_nat.target.y, g_nat.target.z, g_nat.yaw, g_nat.pitch, g_nat.dist, g_nat.fov, 0};
    std::memcpy(out8, v, sizeof v);
}
HR_API void HR_Vp_SetCamera(const float* in8) {
    VP_LOCK;
    if (!in8) return;
    for (int i = 0; i < 7; ++i) if (!std::isfinite(in8[i])) return;
    CancelFlyLocked();
    LeaveCameraViewLocked();
    g_nat.target = {in8[0], in8[1], in8[2]};
    g_nat.yaw = in8[3];
    g_nat.pitch = std::remainder(in8[4], 360.0f);
    g_nat.dist = std::clamp(in8[5], 0.05f, g_nat.MaxDist());
    g_nat.fov = std::clamp(in8[6], 10.0f, 120.0f);
}
HR_API void HR_Vp_SetFov(float degrees) {
    VP_LOCK;
    if (std::isfinite(degrees)) (g_nat.camView ? g_nat.saved.fov : g_nat.fov) = std::clamp(degrees, 10.0f, 120.0f);
    g_nat.lensMm = 0.0f;
}
HR_API void HR_Vp_SetLightIntensity(float k) {
    VP_LOCK;
    if (std::isfinite(k)) g_nat.lightIntensity = std::clamp(k * 3.0f, 0.0f, 30.0f);
}
HR_API void HR_Vp_SetViewLens(float focalMm, float clipStart, float clipEnd) {
    VP_LOCK;
    if (!std::isfinite(focalMm) || !std::isfinite(clipStart) || !std::isfinite(clipEnd)) return;
    g_nat.lensMm = focalMm > 0 ? std::clamp(focalMm, 1.0f, 5000.0f) : 0.0f;
    g_nat.clipStart = std::clamp(clipStart, 0.0001f, 100.0f);
    g_nat.clipEnd = std::clamp(clipEnd, g_nat.clipStart * 10.0f, 1.0e6f);
    g_nat.dist = std::min(g_nat.dist, g_nat.MaxDist());
}
HR_API void HR_Vp_SetRenderMode(int mode) {
    VP_LOCK;
    if (mode >= 1 && mode <= 4) g_nat.renderMode = mode;
}
HR_API void HR_Vp_SetRenderScale(float scale) {
    VP_LOCK;
    if (std::isfinite(scale)) g_nat.renderScale = std::clamp(scale, 0.25f, 2.0f);
}
HR_API void HR_Vp_SetUVChecker(int on) { VP_LOCK; g_nat.uvChecker = on != 0; }
HR_API void HR_Vp_SetOrbitAroundSelection(int on) { VP_LOCK; g_nat.orbitSel = on != 0; }
HR_API void HR_Vp_SetShowGrid(bool enabled) { VP_LOCK; g_nat.showGrid = enabled; }
HR_API void HR_Vp_SetCloudAnimation(bool enabled) { VP_LOCK; g_nat.cloudAnimate = enabled; }
HR_API void HR_Vp_SetXRay(bool enabled) { VP_LOCK; g_nat.xray = enabled; }

HR_API void HR_Vp_SetViewPreset(int preset) {
    VP_LOCK;
    static const float k[7][2] = {{0, 0}, {0, 0}, {180, 0}, {0, 89}, {0, -89}, {90, 0}, {-90, 0}};
    if (preset < 1 || preset > 6) return;
    LeaveCameraViewLocked();
    SmoothViewToLocked(k[preset][0], k[preset][1]);
}
HR_API int HR_Vp_FocusEntity(const char* id) {
    VP_LOCK;
    NativeEntity* e = g_nat.Find(id ? id : "");
    if (!e) return 0;
    LeaveCameraViewLocked();
    Mat4 M = ModelMat(e->pos, e->rot, e->scl);
    Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (size_t i = 0; i + 7 < e->drawData.size(); i += 8) {
        Vec3 p = M.TransformPoint({e->drawData[i], e->drawData[i + 1], e->drawData[i + 2]});
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    }
    if (e->drawData.empty()) { lo = e->pos - Vec3{0.5f, 0.5f, 0.5f}; hi = e->pos + Vec3{0.5f, 0.5f, 0.5f}; }
    Vec3 center = (lo + hi) * 0.5f;
    float radius = std::max(HLIB::Engine::Core::Length(hi - lo) * 0.5f, 0.05f);
    float fit = radius / std::sin(g_nat.fov * kDeg * 0.5f) * 1.25f;
    auto& f = g_nat.fly;
    CancelFlyLocked();
    f.t0 = g_nat.target; f.d0 = g_nat.dist;
    f.t1 = center; f.d1 = std::clamp(fit, 0.5f, 200.0f);
    f.rot = false; f.fovAnim = false; f.endCam = false;
    f.start = NowSeconds();
    f.dur = std::clamp(0.3 + 0.08 * std::log1p((double)HLIB::Engine::Core::Length(f.t1 - f.t0) + std::fabs(f.d1 - f.d0)), 0.3, 0.8);
    f.on = true;
    return 1;
}

// ── Scene camera ──
HR_API void HR_Vp_SetCameraParamsFor(const char* id, float focal, float sensor, float clipStart, float clipEnd, int dof,
                                     float fstop, float focusDist, int resX, int resY) {
    VP_LOCK;
    if (!id || !*id) return;
    NativeEntity* e = g_nat.Find(id);
    if (!e) {
        NativeEntity n;
        n.id = id;
        n.isCamera = true;
        n.handle = g_nat.scene.Create(id);
        g_nat.scene.Add<HLIB::Engine::Components::EntityId>(n.handle, {id});
        g_nat.scene.Add<HLIB::Engine::Components::Transform>(n.handle, {n.pos, {}, {1, 1, 1}});
        g_nat.scene.Add<HLIB::Engine::Components::Camera>(n.handle, {0.9f, 0.05f, 1000.0f, false});
        float col[4] = {0.2f, 0.2f, 0.22f, 1.0f};
        std::memcpy(n.color, col, 16);
        g_nat.entities.push_back(std::move(n));
        e = &g_nat.entities.back();
    }
    e->isCamera = true;
    auto& c = e->camp;
    c.focal = std::clamp(focal, 1.0f, 5000.0f);
    c.sensor = std::clamp(sensor, 1.0f, 200.0f);
    c.clipStart = std::clamp(clipStart, 0.001f, 100.0f);
    c.clipEnd = std::clamp(clipEnd, c.clipStart + 0.01f, 100000.0f);
    c.dof = dof != 0;
    c.fstop = std::clamp(fstop, 0.1f, 128.0f);
    c.focusDist = std::clamp(focusDist, 0.01f, 10000.0f);
    c.resX = std::clamp(resX, 4, 16384);
    c.resY = std::clamp(resY, 4, 16384);
    RebuildCameraMeshLocked(*e);
    if (SceneCameraLocked() == e) g_nat.cam = c;
}
HR_API void HR_Vp_SetCameraParams(float focal, float sensor, float clipStart, float clipEnd, int dof,
                                  float fstop, float focusDist, int resX, int resY) {
    HR_Vp_SetCameraParamsFor("CameraNode", focal, sensor, clipStart, clipEnd, dof, fstop, focusDist, resX, resY);
}
HR_API void HR_Vp_SetActiveCamera(const char* id) {
    VP_LOCK;
    NativeEntity* e = id ? g_nat.Find(id) : nullptr;
    g_nat.activeCam = (e && e->isCamera) ? std::string(id) : "CameraNode";
    if (NativeEntity* a = SceneCameraLocked()) g_nat.cam = a->camp;
}
HR_API int HR_Vp_SetCameraView(int mode) {
    VP_LOCK;
    bool cur = g_nat.camView || CameraViewPendingLocked();
    bool on = mode == 2 ? !cur : mode != 0;
    if (on) { if (!cur) SmoothEnterCameraViewLocked(); } else SmoothLeaveCameraViewLocked();
    return (g_nat.camView || CameraViewPendingLocked()) ? 1 : 0;
}
HR_API int HR_Vp_GetCameraView() { VP_LOCK; return g_nat.camView ? 1 : 0; }
HR_API void HR_Vp_SetCameraLock(int on) { VP_LOCK; g_nat.camLock = on != 0; }
HR_API void HR_Vp_CameraToView() {
    VP_LOCK;
    if (g_nat.camView || CameraViewPendingLocked()) return;
    float fov = g_nat.fov;
    WriteCameraFromViewLocked();
    SmoothEnterCameraViewLocked();
    g_nat.saved.fov = fov;
}
HR_API int HR_Vp_ConsumeCameraMoved() {
    VP_LOCK;
    int r = g_nat.camMoved ? 1 : 0;
    g_nat.camMoved = false;
    return r;
}

// ── Box select & orientation triad ──
HR_API void HR_Vp_ObjectBoxSet(float x0, float y0, float x1, float y1, int on) {
    VP_LOCK;
    g_nat.objBoxOn = on != 0;
    g_nat.objBox[0] = x0; g_nat.objBox[1] = y0; g_nat.objBox[2] = x1; g_nat.objBox[3] = y1;
}
HR_API int HR_Vp_ObjectBoxEnd(char* out, int cap) {
    VP_LOCK;
    g_nat.objBoxOn = false;
    float x0 = std::min(g_nat.objBox[0], g_nat.objBox[2]), x1 = std::max(g_nat.objBox[0], g_nat.objBox[2]);
    float y0 = std::min(g_nat.objBox[1], g_nat.objBox[3]), y1 = std::max(g_nat.objBox[1], g_nat.objBox[3]);
    float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f;
    std::vector<std::pair<float, std::string>> hits;
    for (const auto& e : g_nat.entities) {
        if (e.hidden || e.id.empty()) continue;
        if (g_nat.camView && e.isCamera && SceneCameraLocked() == &e) continue;
        float sx, sy;
        if (!ProjectLocked(e.pos, sx, sy)) continue;
        if (sx < x0 || sx > x1 || sy < y0 || sy > y1) continue;
        hits.push_back({(sx - cx) * (sx - cx) + (sy - cy) * (sy - cy), e.id});
    }
    std::sort(hits.begin(), hits.end());
    std::string list;
    for (const auto& h : hits) { if (!list.empty()) list += '\n'; list += h.second; }
    CopyOut(list, out, cap);
    return (int)hits.size();
}
HR_API bool HR_Vp_CheckOrientationGizmoHit(float x, float y) {
    VP_LOCK;
    const int w = g_nat.width, h = g_nat.height;
    const int sz = std::max(60, std::min(w, h) / 8);
    const float x0 = (float)(w - sz - 8), y0 = 8.0f;
    if (x < x0 || x > x0 + sz || y < y0 || y > y0 + sz) return false;
    Mat4 rot = g_nat.View();
    rot.m[12] = rot.m[13] = rot.m[14] = 0.0f;
    Mat4 mvp = Mat4::Perspective(40.0f * kDeg, 1.0f, 0.1f, 10.0f) * (Mat4::TRS({0, 0, -3.0f}, {}, {1, 1, 1}) * rot);
    auto projTriad = [&](Vec3 p, float& sx, float& sy) {
        const float* m = mvp.m.data();
        float px = m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12];
        float py = m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13];
        float pw = m[3] * p.x + m[7] * p.y + m[11] * p.z + m[15];
        if (pw <= 1e-6f) return false;
        sx = (px / pw * 0.5f + 0.5f) * (float)sz;
        sy = (1.0f - (py / pw * 0.5f + 0.5f)) * (float)sz;
        return true;
    };
    const float radius = std::max(8.0f, sz * 0.15f);
    int best = -1;
    float bestD = radius * radius;
    for (int a = 0; a < 3; ++a) {
        float sx, sy;
        if (!projTriad({a == 0 ? 1.0f : 0.0f, a == 1 ? 1.0f : 0.0f, a == 2 ? 1.0f : 0.0f}, sx, sy)) continue;
        float dx = x0 + sx - x, dy = y0 + sy - y;
        if (dx * dx + dy * dy < bestD) { bestD = dx * dx + dy * dy; best = a; }
    }
    if (best < 0) return false;
    static const float kPos[3][2] = {{90, 0}, {0, 89}, {0, 0}}, kNeg[3][2] = {{-90, 0}, {0, -89}, {180, 0}};
    const float* pos = kPos[best];
    LeaveCameraViewLocked();
    bool atPos = std::fabs(std::remainder(g_nat.yaw - pos[0], 360.0f)) < 1.0f && std::fabs(g_nat.pitch - pos[1]) < 1.0f;
    const float* t = atPos ? kNeg[best] : pos;
    SmoothViewToLocked(t[0], t[1]);
    return true;
}

// ── Lights, sky, moon, fog, time, parenting, world ──
HR_API void HR_Vp_SetParent(const char* childId, const char* parentId) {
    VP_LOCK;
    if (!childId) return;
    if (NativeEntity* c = g_nat.Find(childId)) c->parentId = parentId ? parentId : "";
}
HR_API int HR_Vp_SetEntityRenderHidden(const char* id, int hidden) {
    VP_LOCK;
    NativeEntity* e = g_nat.Find(id ? id : "");
    if (!e) return 0;
    e->renderHidden = hidden != 0;
    return 1;
}
HR_API void HR_Vp_SetLight(const char* id, int type, float r, float g, float b, float power, float radius, float spotDeg, float blend) {
    VP_LOCK;
    if (!id || !*id) return;
    NativeEntity* e = g_nat.Find(id);
    if (!e) {
        NativeEntity n;
        n.id = id;
        n.pos = {0, 2, 0};
        n.handle = g_nat.scene.Create(id);
        g_nat.scene.Add<HLIB::Engine::Components::EntityId>(n.handle, {id});
        g_nat.scene.Add<HLIB::Engine::Components::Transform>(n.handle, {n.pos, {}, {1, 1, 1}});
        g_nat.scene.Add<HLIB::Engine::Components::Light>(n.handle, {HLIB::Engine::Components::Light::Kind::Point, {1, 1, 1}, power, radius});
        AppendSphere(n.positions, n.faces, 0.12f, 10);
        n.drawData = BuildDrawData(n.positions, n.faces);
        g_nat.entities.push_back(std::move(n));
        e = &g_nat.entities.back();
    }
    e->emissive = true;
    e->lightType = std::clamp(type, 1, 4);
    e->iconKind = (e->id == "LightNode") ? 0 : e->lightType;
    e->lcol[0] = std::clamp(r, 0.0f, 1.0f); e->lcol[1] = std::clamp(g, 0.0f, 1.0f); e->lcol[2] = std::clamp(b, 0.0f, 1.0f);
    e->lpower = std::max(power, 0.0f);
    e->lradius = std::clamp(radius, 0.0f, 50.0f);
    e->lspot = std::clamp(spotDeg, 1.0f, 180.0f);
    e->lblend = std::clamp(blend, 0.0f, 1.0f);
    float bright = std::max({e->lcol[0], e->lcol[1], e->lcol[2], 0.001f});
    e->color[0] = e->lcol[0] / bright; e->color[1] = e->lcol[1] / bright; e->color[2] = e->lcol[2] / bright;
    if (auto* l = g_nat.scene.Get<HLIB::Engine::Components::Light>(e->handle)) {
        l->kind = e->lightType == 3 ? HLIB::Engine::Components::Light::Kind::Directional : HLIB::Engine::Components::Light::Kind::Point;
        l->color = {e->lcol[0], e->lcol[1], e->lcol[2]};
        l->intensity = e->lpower;
        l->range = e->lradius;
    }
}
HR_API void HR_Vp_SetLightIcon(int kind, const unsigned char* rgba, int w, int h) {
    HR_NativeSetLightIcon(kind, rgba, w, h);
}
HR_API void HR_Vp_SetSkyParams(float coverage, float density, float speed, int enabled) {
    VP_LOCK;
    if (std::isfinite(coverage)) g_nat.cloudCoverage = std::clamp(coverage, 0.0f, 1.0f);
    if (std::isfinite(density)) g_nat.cloudDensity = std::clamp(density, 0.0f, 5.0f);
    if (std::isfinite(speed)) g_nat.cloudSpeed = std::clamp(speed, 0.0f, 50.0f);
    g_nat.skyEnabled = enabled != 0;
}
HR_API void HR_Vp_SetCloudHeight(float heightKm) {
    VP_LOCK;
    if (std::isfinite(heightKm)) g_nat.cloudHeight = std::clamp(heightKm, 0.05f, 50.0f);
}
HR_API void HR_Vp_SetMoon(int on, float intensity, float r, float g, float b, float size, float phase, float glow, float stars) {
    VP_LOCK;
    auto fin = [](float v, float lo, float hi, float def) { return std::isfinite(v) ? std::clamp(v, lo, hi) : def; };
    g_nat.moon.on = on != 0;
    g_nat.moon.intensity = fin(intensity, 0.0f, 5.0f, 1.0f);
    g_nat.moon.col[0] = fin(r, 0.0f, 1.0f, 0.55f); g_nat.moon.col[1] = fin(g, 0.0f, 1.0f, 0.68f); g_nat.moon.col[2] = fin(b, 0.0f, 1.0f, 1.0f);
    g_nat.moon.size = fin(size, 0.2f, 5.0f, 1.0f);
    g_nat.moon.phase = fin(phase, 0.0f, 1.0f, 0.35f);
    g_nat.moon.glow = fin(glow, 0.0f, 3.0f, 1.0f);
    g_nat.moon.stars = fin(stars, 0.0f, 3.0f, 1.0f);
}
HR_API void HR_Vp_SetFog(float density, float* rgb) {
    VP_LOCK;
    if (std::isfinite(density)) g_nat.fogDensity = std::max(0.0f, density);
    if (rgb) { g_nat.fogColor[0] = rgb[0]; g_nat.fogColor[1] = rgb[1]; g_nat.fogColor[2] = rgb[2]; }
}
HR_API void HR_Vp_SetSceneTime(double seconds) {
    VP_LOCK;
    if (std::isfinite(seconds)) g_nat.sceneTime = seconds;
}
HR_API void HR_Vp_ResetScene() {
    VP_LOCK;
    CancelFlyLocked();
    g_nat.camView = false;
    g_nat.camMoved = false;
    g_nat.selected.clear();
    g_nat.selExtra.clear();
    g_drag.on = false;
    g_nat.sceneTime = 0.0;
    g_nat.InitDefault();
}
HR_API int HR_Vp_GetRenderDevice(char* out, int cap) {
    CopyOut("HRENDER (RHI)", out, cap);
    return 13;
}

// Writes the id of the nearest visible entity under the pixel ("" when nothing is hit).
HR_API void HR_Vp_PickEntity(float x, float y, char* outId, int maxLen) {
    VP_LOCK;
    if (!outId || maxLen <= 0) return;
    outId[0] = 0;
    Vec3 o, d;
    RayLocked(x, y, o, d);
    float best = 1e30f;
    const NativeEntity* hit = nullptr;
    for (const auto& e : g_nat.entities) {
        if (e.hidden || e.iconHidden) continue;
        Mat4 M = ModelMat(e.pos, e.rot, e.scl);
        const auto& dd = e.drawData;
        for (size_t t = 0; t + 23 < dd.size(); t += 24) {
            Vec3 p0 = M.TransformPoint({dd[t], dd[t + 1], dd[t + 2]});
            Vec3 p1 = M.TransformPoint({dd[t + 8], dd[t + 9], dd[t + 10]});
            Vec3 p2 = M.TransformPoint({dd[t + 16], dd[t + 17], dd[t + 18]});
            // Moller-Trumbore
            Vec3 e1 = p1 - p0, e2 = p2 - p0, pv = HLIB::Engine::Core::Cross(d, e2);
            float det = HLIB::Engine::Core::Dot(e1, pv);
            if (std::fabs(det) < 1e-9f) continue;
            float inv = 1.0f / det;
            Vec3 tv = o - p0;
            float u = HLIB::Engine::Core::Dot(tv, pv) * inv;
            if (u < 0 || u > 1) continue;
            Vec3 qv = HLIB::Engine::Core::Cross(tv, e1);
            float v = HLIB::Engine::Core::Dot(d, qv) * inv;
            if (v < 0 || u + v > 1) continue;
            float dist = HLIB::Engine::Core::Dot(e2, qv) * inv;
            if (dist > 1e-4f && dist < best) { best = dist; hit = &e; }
        }
    }
    if (hit) CopyOut(hit->id, outId, maxLen);
}
HR_API void HR_Vp_SelectEntity(const char* id) {
    VP_LOCK;
    g_nat.selected = id ? id : "";
    g_nat.selExtra.clear();
    g_drag.on = false;
}
// newline-separated ids, the first one is the active object ("" clears everything); unknown ids are skipped
HR_API void HR_Vp_SetSelection(const char* ids) {
    VP_LOCK;
    g_nat.selected.clear();
    g_nat.selExtra.clear();
    g_drag.on = false;
    std::string all = ids ? ids : "", cur;
    auto push = [&](const std::string& id) {
        if (id.empty() || !g_nat.Find(id)) return;
        if (g_nat.selected.empty()) { g_nat.selected = id; return; }
        if (id != g_nat.selected && std::find(g_nat.selExtra.begin(), g_nat.selExtra.end(), id) == g_nat.selExtra.end()) g_nat.selExtra.push_back(id);
    };
    for (char c : all) { if (c == '\n') { push(cur); cur.clear(); } else cur += c; }
    push(cur);
}
// the selection (active first, newline-separated) into out; returns how many objects are selected
HR_API int HR_Vp_GetSelection(char* out, int cap) {
    VP_LOCK;
    CopyOut(SelectionLocked(), out, cap);
    return g_nat.selected.empty() ? 0 : 1 + (int)g_nat.selExtra.size();
}

HR_API void HR_Vp_GetTransform(const char* id, float* px, float* py, float* pz, float* rx, float* ry, float* rz, float* sx, float* sy, float* sz) {
    VP_LOCK;
    const NativeEntity* e = g_nat.Find(id ? id : "");
    Vec3 p = e ? e->pos : Vec3{0, 0, 0}, r = e ? e->rot : Vec3{0, 0, 0}, s = e ? e->scl : Vec3{1, 1, 1};
    float* outs[9] = {px, py, pz, rx, ry, rz, sx, sy, sz};
    const float vals[9] = {p.x, p.y, p.z, r.x, r.y, r.z, s.x, s.y, s.z};
    for (int i = 0; i < 9; ++i)
        if (outs[i]) *outs[i] = vals[i];
}
HR_API void HR_Vp_SetTransform(const char* id, float px, float py, float pz, float rx, float ry, float rz, float sx, float sy, float sz) {
    VP_LOCK;
    if (NativeEntity* e = g_nat.Find(id ? id : "")) {
        e->pos = {px, py, pz}; e->rot = {rx, ry, rz}; e->scl = {sx, sy, sz};
        SyncSceneTransform(*e);
    }
}

// gizmo: 0 none, 1 move, 2 rotate, 3 scale (GizmoMode in HENGINEViewport; the overlay state carries the same number)
HR_API void HR_Vp_SetGizmoMode(const char* mode) {
    VP_LOCK;
    std::string m = mode ? mode : "";
    g_nat.gizmoMode = m == "move" ? 1 : m == "rotate" ? 2 : m == "scale" ? 3 : 0;
    if (g_nat.gizmoMode == 0) { g_drag.on = false; g_nat.gizmoAxis = -1; }
}
HR_API void HR_Vp_SetGizmoAxis(const char* axis) {
    VP_LOCK;
    g_nat.gizmoAxis = AxisFromString(axis);
}
// hit test against the drawn gizmo handles (12 px); a hit selects that axis and starts a drag
HR_API bool HR_Vp_CheckGizmoHit(float x, float y) {
    VP_LOCK;
    NativeEntity* e = g_nat.Find(g_nat.selected);
    if (!e || g_nat.gizmoMode == 0) return false;
    float gl = std::max(0.9f, 0.18f * HLIB::Engine::Core::Length(g_nat.Eye() - e->pos));
    float ox, oy;
    if (!ProjectLocked(e->pos, ox, oy)) return false;
    int bestAxis = -1;
    float bestD = 12.0f;
    for (int a = 0; a < 3; ++a) {
        float ex, ey;
        if (!ProjectLocked(e->pos + Vec3{a == 0 ? gl : 0.0f, a == 1 ? gl : 0.0f, a == 2 ? gl : 0.0f}, ex, ey)) continue;
        float dd = DistToSegment(x, y, ox, oy, ex, ey);
        if (dd < bestD) { bestD = dd; bestAxis = a; }
    }
    if (bestAxis < 0) return false;
    g_nat.gizmoAxis = bestAxis;
    BeginDragLocked(*e, x, y);
    return true;
}
// G / R / S: begins a drag from the mouse position; "X"/"Y"/"Z" locks an axis, "VIEW" is free
HR_API void HR_Vp_StartKeyboardTransform(const char* axis, float x, float y) {
    VP_LOCK;
    NativeEntity* e = g_nat.Find(g_nat.selected);
    if (!e) return;
    if (!g_drag.on) BeginDragLocked(*e, x, y);
    g_nat.gizmoAxis = AxisFromString(axis);
}
HR_API void HR_Vp_SetSnap(int active, float move, float rotDeg, float scale) {
    VP_LOCK;
    g_snap.active = active != 0;
    if (std::isfinite(move) && move > 1e-4f) g_snap.move = move;
    if (std::isfinite(rotDeg) && rotDeg > 1e-3f) g_snap.rotDeg = rotDeg;
    if (std::isfinite(scale) && scale > 1e-4f) g_snap.scale = scale;
}
HR_API void HR_Vp_SetPrecision(int active) {
    VP_LOCK;
    g_precision = active != 0;
}
HR_API void HR_Vp_DragGizmo(float x, float y) {
    VP_LOCK;
    NativeEntity* e = g_nat.Find(g_nat.selected);
    if (!e || !g_drag.on || g_nat.gizmoMode == 0) return;
    const float k = g_precision ? 0.1f : 1.0f;  // Shift: a tenth of the movement, continuing from where the value is
    g_drag.effX += (x - g_drag.lastX) * k;
    g_drag.effY += (y - g_drag.lastY) * k;
    g_drag.lastX = x; g_drag.lastY = y;
    float dx = g_drag.effX - g_drag.x0, dy = g_drag.effY - g_drag.y0;
    int a = g_nat.gizmoAxis;
    if (g_nat.gizmoMode == 1) {
        if (a < 0) {
            // world units per pixel at the object's depth
            float upp = 2.0f * std::tan(g_nat.fov * kDeg * 0.5f) * HLIB::Engine::Core::Length(g_nat.Eye() - g_drag.pos) / (float)std::max(g_nat.height, 1);
            Vec3 r, u, f;
            g_nat.CameraBasis(r, u, f);
            e->pos = g_drag.pos + r * (dx * upp) - u * (dy * upp);
            if (g_snap.active) e->pos = {SnapTo(e->pos.x, g_snap.move), SnapTo(e->pos.y, g_snap.move), SnapTo(e->pos.z, g_snap.move)};
        } else {
            // along the axis by the mouse delta projected onto the axis' screen direction
            Vec3 axis{a == 0 ? 1.0f : 0.0f, a == 1 ? 1.0f : 0.0f, a == 2 ? 1.0f : 0.0f};
            float ox, oy, ex, ey;
            if (!ProjectLocked(g_drag.pos, ox, oy) || !ProjectLocked(g_drag.pos + axis, ex, ey)) return;
            float sx = ex - ox, sy = ey - oy, ppu = std::sqrt(sx * sx + sy * sy);
            if (ppu < 1e-3f) return;
            float t = (dx * sx + dy * sy) / (ppu * ppu);
            if (g_snap.active) t = SnapTo(t, g_snap.move);
            e->pos = g_drag.pos + axis * t;
        }
    } else if (g_nat.gizmoMode == 2) {
        float deg = dx * 0.5f;
        if (g_snap.active) deg = SnapTo(deg, g_snap.rotDeg);
        e->rot = g_drag.rot;
        if (a == 0) e->rot.x += deg; else if (a == 2) e->rot.z += deg; else e->rot.y += deg;
    } else if (g_nat.gizmoMode == 3) {
        float s = std::max(0.01f, 1.0f + dx * 0.01f);
        if (g_snap.active) s = std::max(g_snap.scale, SnapTo(s, g_snap.scale));
        e->scl = g_drag.scl;
        if (a == 0) e->scl.x *= s; else if (a == 1) e->scl.y *= s; else if (a == 2) e->scl.z *= s; else e->scl = e->scl * s;
    }
    ApplyDragToExtrasLocked(*e);
    SyncSceneTransform(*e);
}
HR_API void HR_Vp_ReleaseGizmo() { VP_LOCK; g_drag.on = false; }
HR_API void HR_Vp_ConfirmGizmo() { VP_LOCK; g_drag.on = false; }
HR_API void HR_Vp_CancelGizmo() {
    VP_LOCK;
    if (NativeEntity* e = g_nat.Find(g_nat.selected); e && g_drag.on) {
        e->pos = g_drag.pos; e->rot = g_drag.rot; e->scl = g_drag.scl;
        SyncSceneTransform(*e);
        for (const auto& s : g_drag.extra)
            if (NativeEntity* o = g_nat.Find(s.id)) { o->pos = s.pos; o->rot = s.rot; o->scl = s.scl; }
    }
    g_drag.on = false;
}

// ── entities ──
HR_API int HR_Vp_GetEntityCount() { return Nat_GetEntityCount(); }
HR_API int HR_Vp_GetEntityId(int index, char* outId, int maxLen) { return Nat_GetEntityId(index, outId, maxLen); }

// Replaces an entity's triangle mesh (local space); an unknown id creates a mesh entity. 0 on bad input.
HR_API int HR_Vp_SetEntityMesh(const char* id, const float* verts, int vcount, const int* faces, int fcount) {
    if (!id || !*id || !verts || !faces || vcount <= 0 || fcount <= 0) return 0;
    for (int i = 0; i < fcount * 3; ++i)
        if (faces[i] < 0 || faces[i] >= vcount) return 0;
    VP_LOCK;
    NativeEntity* e = g_nat.Find(id);
    if (!e) {
        NativeEntity n;
        n.id = id;
        n.handle = g_nat.scene.Create(id);
        g_nat.scene.Add<HLIB::Engine::Components::EntityId>(n.handle, {id});
        g_nat.scene.Add<HLIB::Engine::Components::Transform>(n.handle, {n.pos, {}, n.scl});
        g_nat.scene.Add<HLIB::Engine::Components::MeshRenderer>(n.handle, {id, "", {n.color[0], n.color[1], n.color[2], n.color[3]}});
        g_nat.entities.push_back(std::move(n));
        e = &g_nat.entities.back();
    }
    e->positions.assign(verts, verts + (size_t)vcount * 3);
    e->faces.assign(faces, faces + (size_t)fcount * 3);
    e->hasPoly = false;
    e->drawData = BuildDrawData(e->positions, e->faces);
    ++e->rev;
    return 1;
}
// 2 floats per triangle corner patched into the draw data; anything else returns to box projection
HR_API int HR_Vp_SetEntityUVs(const char* id, const float* uv, int count) {
    VP_LOCK;
    NativeEntity* e = g_nat.Find(id ? id : "");
    if (!e) return 0;
    size_t corners = e->drawData.size() / 8;
    bool ok = uv && count > 0 && (size_t)count == corners * 2;
    if (ok) for (size_t c = 0; c < corners; ++c) { e->drawData[c * 8 + 6] = uv[c * 2]; e->drawData[c * 8 + 7] = uv[c * 2 + 1]; }
    else if (!e->faces.empty()) e->drawData = BuildDrawData(e->positions, e->faces);
    ++e->rev;
    return ok || count == 0 ? 1 : 0;
}
// RGBA8 image for slot 0 (albedo); w or h = 0 clears it. Slots 1..3 are accepted and not drawn yet.
HR_API int HR_Vp_SetEntityTexture(const char* id, int slot, int w, int h, const unsigned char* rgba) {
    VP_LOCK;
    NativeEntity* e = g_nat.Find(id ? id : "");
    if (!e || slot < 0 || slot > 3 || w < 0 || h < 0 || w > 16384 || h > 16384) return 0;
    if (slot != 0) return 1;
    if (w > 0 && h > 0 && rgba) { e->texRgba.assign(rgba, rgba + (size_t)w * h * 4); e->texW = w; e->texH = h; }
    else { e->texRgba.clear(); e->texW = e->texH = 0; }
    ++e->texRev;
    return 1;
}
HR_API int HR_Vp_GetEntityMesh(const char* id, float* verts, int maxVerts, int* faces, int maxFaces, int* vcount, int* fcount) {
    VP_LOCK;
    const NativeEntity* e = g_nat.Find(id ? id : "");
    if (!e) return 0;
    int vc = (int)e->positions.size() / 3, fc = (int)e->faces.size() / 3;
    if (vcount) *vcount = vc;
    if (fcount) *fcount = fc;
    if (!verts && !faces) return 1;
    if (!verts || !faces || maxVerts < vc || maxFaces < fc) return 0;
    std::memcpy(verts, e->positions.data(), e->positions.size() * sizeof(float));
    std::memcpy(faces, e->faces.data(), e->faces.size() * sizeof(int));
    return 1;
}
// mesh objects only: the camera, the light and the other built-in nodes stay
HR_API int HR_Vp_RemoveEntity(const char* id) {
    if (!id || !*id || IsBuiltin(id)) return 0;
    VP_LOCK;
    std::string s(id);
    auto it = std::find_if(g_nat.entities.begin(), g_nat.entities.end(), [&](const NativeEntity& e) { return e.id == s; });
    if (it == g_nat.entities.end()) return 0;
    g_nat.scene.Destroy(it->handle);
    g_nat.entities.erase(it);
    g_nat.selExtra.erase(std::remove(g_nat.selExtra.begin(), g_nat.selExtra.end(), s), g_nat.selExtra.end());
    if (g_nat.selected == s) { g_nat.selected.clear(); g_drag.on = false; }
    return 1;
}
HR_API int HR_Vp_SetEntityColor(const char* id, float r, float g, float b) {
    VP_LOCK;
    NativeEntity* e = g_nat.Find(id ? id : "");
    if (!e) return 0;
    float c[3] = {r, g, b};
    for (int i = 0; i < 3; ++i) e->color[i] = std::isfinite(c[i]) ? std::clamp(c[i], 0.0f, 1.0f) : e->color[i];
    if (auto* mr = g_nat.scene.Get<HLIB::Engine::Components::MeshRenderer>(e->handle)) for (int i = 0; i < 3; ++i) mr->color[(size_t)i] = e->color[i];
    return 1;
}
HR_API int HR_Vp_SetEntityHidden(const char* id, int hidden) {
    VP_LOCK;
    NativeEntity* e = g_nat.Find(id ? id : "");
    if (!e) return 0;
    e->hidden = hidden != 0;
    return 1;
}
HR_API int HR_Vp_SetEntityIconHidden(const char* id, int hidden) {
    VP_LOCK;
    NativeEntity* e = g_nat.Find(id ? id : "");
    if (!e) return 0;
    e->iconHidden = hidden != 0;
    return 1;
}

}  // extern "C"

#include "NativeEdit.inc"
#include "NativeSculptRig.inc"
#include "NativeOffline.inc"
#include "NativeWorldFx.inc"
#include "NativeFxOverlay.inc"
#include "NativeOfflineFx.inc"
#include "NativeModeOverlay.inc"

extern "C" {
#undef VP_LOCK

HR_API int HR_NativeLoadHzProj(const char* path, char* err, int errCap) {
    auto res = HLIB::Engine::Scene::Scene::LoadHzProj(path ? path : "");
    if (!res) {
        if (err && errCap > 0) {
            std::string m = res.Err().ToString();
            size_t n = std::min(m.size(), (size_t)errCap - 1);
            std::memcpy(err, m.data(), n);
            err[n] = 0;
        }
        return 0;
    }
    std::lock_guard<std::mutex> lock(g_nat.mutex);
    g_nat.scene = std::move(res.Value());
    g_nat.entities.clear();
    g_nat.scene.Each<HLIB::Engine::Components::EntityId>([&](HLIB::Engine::ECS::Entity h, HLIB::Engine::Components::EntityId& eid) {
        NativeEntity ne;
        ne.id = eid.value;
        ne.handle = h;
        if (auto* tr = g_nat.scene.Get<HLIB::Engine::Components::Transform>(h)) {
            ne.pos = tr->position;
            ne.scl = tr->scale;
        }
        if (auto* mr = g_nat.scene.Get<HLIB::Engine::Components::MeshRenderer>(h)) {
            std::memcpy(ne.color, mr->color.data(), 16);
            ne.drawData = MakeCubeDrawData(0.5f, 0.5f, 0.5f);
        }
        if (g_nat.scene.Has<HLIB::Engine::Components::Camera>(h)) ne.isCamera = true;
        if (g_nat.scene.Has<HLIB::Engine::Components::Light>(h)) { ne.emissive = true; ne.iconKind = 0; }
        g_nat.entities.push_back(std::move(ne));
    });
    return 1;
}

HR_API int HR_NativeCompileHsl(const char* hslSrc, char* err, int errCap) {
    HLIB::Engine::Shaders::CompileOptions opt;
    opt.spirv = HLIB::Engine::Shaders::SpirvAvailable();
    auto r = HLIB::Engine::Shaders::Compile(hslSrc ? hslSrc : "", opt);
    if (!r.ok && err && errCap > 0) {
        std::string m = r.DiagnosticsText();
        size_t n = std::min(m.size(), (size_t)errCap - 1);
        std::memcpy(err, m.data(), n);
        err[n] = 0;
    }
    return r.ok ? 1 : 0;
}

}  // extern "C"
