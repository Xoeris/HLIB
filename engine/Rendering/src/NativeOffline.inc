// Native HOFFLINE CPU path tracer for F12 offline render (included by NativeScene.cpp).
// Implements HR_Vp_RenderStart / RenderProgress / RenderCancel / RenderResult / RenderResultLinear
// plus HR_Vp_SetEntityPTMaterial / SetEntityPTMaterialEx.

namespace {

namespace nat_offline {

struct Tri {
    Vec3 p0, p1, p2;
    Vec3 n0, n1, n2;
    Vec3 baseCol;
    Vec3 emit;
    float metallic = 0.0f, roughness = 0.5f;
    Vec3 bmin, bmax, cen;
};

struct BvhNode {
    Vec3 bmin, bmax;
    int left = -1, right = -1, start = 0, count = 0;
};

struct OfflineScene {
    std::vector<Tri> tris;
    std::vector<int> order;
    std::vector<BvhNode> nodes;
    Vec3 sunDir{0.4f, 0.8f, -0.5f}, sunCol{1, 1, 1}, skyUp{0.3f, 0.5f, 0.8f}, skyDown{0.15f, 0.14f, 0.13f};
    float exposure = 1.0f;
    bool skyEnabled = true;

    void BuildBvh() {
        order.resize(tris.size());
        for (size_t i = 0; i < tris.size(); ++i) order[i] = (int)i;
        nodes.clear();
        if (tris.empty()) return;
        nodes.reserve(tris.size() * 2);
        BuildNode(0, (int)tris.size());
    }

    int BuildNode(int start, int count) {
        int id = (int)nodes.size();
        nodes.push_back({});
        Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
        Vec3 clo{1e30f, 1e30f, 1e30f}, chi{-1e30f, -1e30f, -1e30f};
        for (int i = 0; i < count; ++i) {
            const Tri& t = tris[(size_t)order[(size_t)(start + i)]];
            lo = {std::min(lo.x, t.bmin.x), std::min(lo.y, t.bmin.y), std::min(lo.z, t.bmin.z)};
            hi = {std::max(hi.x, t.bmax.x), std::max(hi.y, t.bmax.y), std::max(hi.z, t.bmax.z)};
            clo = {std::min(clo.x, t.cen.x), std::min(clo.y, t.cen.y), std::min(clo.z, t.cen.z)};
            chi = {std::max(chi.x, t.cen.x), std::max(chi.y, t.cen.y), std::max(chi.z, t.cen.z)};
        }
        nodes[(size_t)id].bmin = lo;
        nodes[(size_t)id].bmax = hi;
        if (count <= 4) {
            nodes[(size_t)id].start = start;
            nodes[(size_t)id].count = count;
            return id;
        }
        Vec3 ext = chi - clo;
        int ax = ext.x >= ext.y && ext.x >= ext.z ? 0 : (ext.y >= ext.z ? 1 : 2);
        float mid = ax == 0 ? (clo.x + chi.x) * 0.5f : ax == 1 ? (clo.y + chi.y) * 0.5f : (clo.z + chi.z) * 0.5f;
        auto it = std::partition(order.begin() + start, order.begin() + start + count, [&](int ti) {
            const Vec3& c = tris[(size_t)ti].cen;
            return (ax == 0 ? c.x : ax == 1 ? c.y : c.z) < mid;
        });
        int leftCount = (int)(it - (order.begin() + start));
        if (leftCount == 0 || leftCount == count) leftCount = count / 2;
        int L = BuildNode(start, leftCount);
        int R = BuildNode(start + leftCount, count - leftCount);
        nodes[(size_t)id].left = L;
        nodes[(size_t)id].right = R;
        return id;
    }

    static bool HitBox(Vec3 bmin, Vec3 bmax, Vec3 o, Vec3 invD, float tmax) {
        float t0 = 0.0f, t1 = tmax;
        auto slab = [&](float lo, float hi, float oo, float id) {
            float a = (lo - oo) * id, b = (hi - oo) * id;
            if (a > b) std::swap(a, b);
            t0 = std::max(t0, a); t1 = std::min(t1, b);
        };
        slab(bmin.x, bmax.x, o.x, invD.x);
        slab(bmin.y, bmax.y, o.y, invD.y);
        slab(bmin.z, bmax.z, o.z, invD.z);
        return t1 >= t0;
    }

    bool Intersect(Vec3 o, Vec3 d, float& bestT, int& bestTri, float& bestU, float& bestV) const {
        if (nodes.empty()) return false;
        Vec3 invD{std::fabs(d.x) > 1e-12f ? 1.0f / d.x : 1e12f,
                  std::fabs(d.y) > 1e-12f ? 1.0f / d.y : 1e12f,
                  std::fabs(d.z) > 1e-12f ? 1.0f / d.z : 1e12f};
        bestT = 1e30f;
        bestTri = -1;
        int stack[64], sp = 0;
        stack[sp++] = 0;
        while (sp > 0) {
            const BvhNode& n = nodes[(size_t)stack[--sp]];
            if (!HitBox(n.bmin, n.bmax, o, invD, bestT)) continue;
            if (n.count > 0) {
                for (int i = 0; i < n.count; ++i) {
                    int ti = order[(size_t)(n.start + i)];
                    const Tri& t = tris[(size_t)ti];
                    Vec3 e1 = t.p1 - t.p0, e2 = t.p2 - t.p0, pv = HLIB::Engine::Core::Cross(d, e2);
                    float det = HLIB::Engine::Core::Dot(e1, pv);
                    if (std::fabs(det) < 1e-9f) continue;
                    float inv = 1.0f / det;
                    Vec3 tv = o - t.p0;
                    float u = HLIB::Engine::Core::Dot(tv, pv) * inv;
                    if (u < 0.0f || u > 1.0f) continue;
                    Vec3 qv = HLIB::Engine::Core::Cross(tv, e1);
                    float v = HLIB::Engine::Core::Dot(d, qv) * inv;
                    if (v < 0.0f || u + v > 1.0f) continue;
                    float dist = HLIB::Engine::Core::Dot(e2, qv) * inv;
                    if (dist > 1e-4f && dist < bestT) { bestT = dist; bestTri = ti; bestU = u; bestV = v; }
                }
            } else {
                if (n.left >= 0) stack[sp++] = n.left;
                if (n.right >= 0) stack[sp++] = n.right;
            }
        }
        return bestTri >= 0;
    }

    Vec3 Env(Vec3 d) const {
        if (!skyEnabled) return {0.14f, 0.14f, 0.15f};
        if (d.y >= 0.0f) {
            float t = std::pow(1.0f - std::clamp(d.y, 0.0f, 1.0f), 2.5f);
            Vec3 c = skyUp * (1.0f - t) + (skyUp * 1.4f + sunCol * 0.04f) * t;
            float sd = std::max(0.0f, HLIB::Engine::Core::Dot(d, sunDir));
            if (sd > 0.9994f) c = c + sunCol * 2.0f;
            return c;
        }
        return skyDown * (0.4f + 0.6f * std::exp(d.y * 4.0f));
    }
};

struct OfflineCam {
    Vec3 eye{0, 0, 0}, r{1, 0, 0}, u{0, 1, 0}, f{0, 0, -1};
    float tanHalf = 0.4f, aspect = 1.777f;
};

static uint32_t XorShift(uint32_t& s) {
    s ^= s << 13; s ^= s >> 17; s ^= s << 5;
    return s;
}
static float Rand01(uint32_t& s) { return (XorShift(s) & 0xFFFFFFu) / 16777216.0f; }

static Vec3 SampleCosHemi(Vec3 n, uint32_t& rng) {
    float r1 = Rand01(rng), r2 = Rand01(rng);
    float phi = 2.0f * kPi * r1;
    float r = std::sqrt(r2), z = std::sqrt(std::max(0.0f, 1.0f - r2));
    Vec3 t = HLIB::Engine::Core::Normalize(HLIB::Engine::Core::Cross(std::fabs(n.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0}, n));
    Vec3 b = HLIB::Engine::Core::Cross(n, t);
    return HLIB::Engine::Core::Normalize(t * (r * std::cos(phi)) + b * (r * std::sin(phi)) + n * z);
}

static Vec3 TraceRay(const OfflineScene& sc, Vec3 o, Vec3 d, int maxBounces, uint32_t& rng) {
    Vec3 rad{0, 0, 0}, thru{1, 1, 1};
    for (int bounce = 0; bounce <= maxBounces; ++bounce) {
        float t = 0, u = 0, v = 0;
        int ti = -1;
        if (!sc.Intersect(o, d, t, ti, u, v)) {
            Vec3 e = sc.Env(d);
            rad = rad + Vec3{thru.x * e.x, thru.y * e.y, thru.z * e.z};
            break;
        }
        const Tri& tri = sc.tris[(size_t)ti];
        Vec3 p = o + d * t;
        Vec3 n = HLIB::Engine::Core::Normalize(tri.n0 * (1.0f - u - v) + tri.n1 * u + tri.n2 * v);
        if (HLIB::Engine::Core::Dot(n, d) > 0.0f) n = n * -1.0f;
        rad = rad + Vec3{thru.x * tri.emit.x, thru.y * tri.emit.y, thru.z * tri.emit.z};

        // Direct sun lighting with shadow ray
        float ndl = HLIB::Engine::Core::Dot(n, sc.sunDir);
        if (ndl > 0.0f) {
            float st = 0, su = 0, sv = 0; int sti = -1;
            if (!sc.Intersect(p + n * 1e-3f, sc.sunDir, st, sti, su, sv)) {
                float k = ndl / kPi;
                rad = rad + Vec3{thru.x * tri.baseCol.x * sc.sunCol.x * k,
                                 thru.y * tri.baseCol.y * sc.sunCol.y * k,
                                 thru.z * tri.baseCol.z * sc.sunCol.z * k};
            }
        }
        if (bounce == maxBounces) break;
        Vec3 nextD = SampleCosHemi(n, rng);
        if (tri.metallic > 0.2f && Rand01(rng) < tri.metallic) {
            Vec3 refl = d - n * (2.0f * HLIB::Engine::Core::Dot(d, n));
            nextD = HLIB::Engine::Core::Normalize(refl + SampleCosHemi(n, rng) * (tri.roughness * tri.roughness));
        }
        thru = {thru.x * tri.baseCol.x, thru.y * tri.baseCol.y, thru.z * tri.baseCol.z};
        o = p + n * 1e-3f;
        d = nextD;
    }
    return rad;
}

static uint8_t AcesByte(float v) {
    v = std::max(0.0f, v);
    float m = (v * (2.51f * v + 0.03f)) / (v * (2.43f * v + 0.59f) + 0.14f);
    float s = std::pow(std::clamp(m, 0.0f, 1.0f), 1.0f / 2.2f);
    return (uint8_t)std::lround(s * 255.0f);
}

struct RenderFx;  // Grease Pencil and VFX captured for this render (NativeOfflineFx.inc)
struct RenderJob {
    std::shared_ptr<RenderFx> fx;
    int w = 0, h = 0, samples = 1, bounces = 4;
    OfflineScene scene;
    OfflineCam cam;
    std::atomic<int> passes{0};
    std::atomic<bool> stop{false};
    std::mutex outMutex;
    std::vector<float> accum;
    std::vector<float> display;
    std::thread worker;

    ~RenderJob() {
        stop = true;
        if (worker.joinable()) worker.join();
    }
};

static void SnapshotRenderFxLocked(RenderJob& job);
static void CompositeRenderFx(const RenderJob& job, uint8_t* rgba);

static std::mutex g_jobMutex;
static std::unique_ptr<RenderJob> g_job;

}  // namespace nat_offline

}  // namespace

extern "C" {

HR_API void HR_Vp_SetEntityPTMaterial(const char* id, int set, float r, float g, float b, float metal, float rough,
                                      float er, float eg, float eb, int texSlot, float transmission, float ior) {
    VP_LOCK;
    NativeEntity* e = g_nat.Find(id ? id : "");
    if (!e) return;
    e->ptMat.set = set != 0;
    e->ptMat.base[0] = std::clamp(r, 0.0f, 1.0f);
    e->ptMat.base[1] = std::clamp(g, 0.0f, 1.0f);
    e->ptMat.base[2] = std::clamp(b, 0.0f, 1.0f);
    e->ptMat.metallic = std::clamp(metal, 0.0f, 1.0f);
    e->ptMat.roughness = std::clamp(rough, 0.02f, 1.0f);
    e->ptMat.emit[0] = std::max(0.0f, er);
    e->ptMat.emit[1] = std::max(0.0f, eg);
    e->ptMat.emit[2] = std::max(0.0f, eb);
    e->ptMat.texSlot = texSlot;
    e->ptMat.transmission = std::clamp(transmission, 0.0f, 1.0f);
    e->ptMat.ior = std::clamp(ior, 1.0f, 3.0f);
}

HR_API void HR_Vp_SetEntityPTMaterialEx(const char* id, float, float, float, float, float, float, float, float, float, int) {
    (void)id;
}

HR_API int HR_Vp_RenderStart(int w, int h, int samples, int bounces, float rx, float ry, float rw, float rh) {
    using namespace nat_offline;
    if (w < 16 || h < 16 || w > 8192 || h > 8192 || samples < 1) return 0;
    auto job = std::make_unique<RenderJob>();
    job->samples = std::clamp(samples, 1, 4096);
    job->bounces = std::clamp(bounces, 0, 16);
    {
        VP_LOCK;
        const SkyCache& F = g_nat.UpdateSky();
        job->scene.sunDir = F.sun;
        job->scene.sunCol = F.sunCol;
        job->scene.skyUp = F.skyUp;
        job->scene.skyDown = F.skyDown;
        job->scene.exposure = F.exposure;
        job->scene.skyEnabled = g_nat.skyEnabled;

        for (const auto& e : g_nat.entities) {
            if (e.hidden || e.renderHidden || e.isCamera || e.iconKind >= 0 || e.drawData.empty()) continue;
            Mat4 M = ModelMat(e.pos, e.rot, e.scl);
            Mat4 R = RotAxis(2, e.rot.z) * (RotAxis(1, e.rot.y) * RotAxis(0, e.rot.x));
            Vec3 base = e.ptMat.set ? Vec3{e.ptMat.base[0], e.ptMat.base[1], e.ptMat.base[2]}
                                    : Vec3{std::pow(e.color[0], 2.2f), std::pow(e.color[1], 2.2f), std::pow(e.color[2], 2.2f)};
            Vec3 emit = e.ptMat.set ? Vec3{e.ptMat.emit[0], e.ptMat.emit[1], e.ptMat.emit[2]}
                                    : (e.emissive ? base * 4.0f : Vec3{0, 0, 0});
            float met = e.ptMat.set ? e.ptMat.metallic : 0.0f;
            float rgh = e.ptMat.set ? e.ptMat.roughness : 0.5f;
            const auto& dd = e.drawData;
            for (size_t t = 0; t + 23 < dd.size(); t += 24) {
                Tri tri;
                tri.p0 = M.TransformPoint({dd[t], dd[t + 1], dd[t + 2]});
                tri.p1 = M.TransformPoint({dd[t + 8], dd[t + 9], dd[t + 10]});
                tri.p2 = M.TransformPoint({dd[t + 16], dd[t + 17], dd[t + 18]});
                tri.n0 = HLIB::Engine::Core::Normalize(R.TransformPoint({dd[t + 3], dd[t + 4], dd[t + 5]}));
                tri.n1 = HLIB::Engine::Core::Normalize(R.TransformPoint({dd[t + 11], dd[t + 12], dd[t + 13]}));
                tri.n2 = HLIB::Engine::Core::Normalize(R.TransformPoint({dd[t + 19], dd[t + 20], dd[t + 21]}));
                tri.baseCol = base; tri.emit = emit; tri.metallic = met; tri.roughness = rgh;
                tri.bmin = {std::min({tri.p0.x, tri.p1.x, tri.p2.x}), std::min({tri.p0.y, tri.p1.y, tri.p2.y}), std::min({tri.p0.z, tri.p1.z, tri.p2.z})};
                tri.bmax = {std::max({tri.p0.x, tri.p1.x, tri.p2.x}), std::max({tri.p0.y, tri.p1.y, tri.p2.y}), std::max({tri.p0.z, tri.p1.z, tri.p2.z})};
                tri.cen = (tri.p0 + tri.p1 + tri.p2) * (1.0f / 3.0f);
                job->scene.tris.push_back(tri);
            }
        }
        float aspect = (float)w / (float)h;
        if (NativeEntity* ce = SceneCameraLocked()) {
            CameraBasisOf(*ce, job->cam.r, job->cam.u, job->cam.f);
            job->cam.eye = ce->pos;
            float tanH = 0, tanV = 0;
            CameraTangents(ce->camp, aspect, tanH, tanV);
            job->cam.tanHalf = tanV;
            job->cam.aspect = aspect;
        } else {
            g_nat.CameraBasis(job->cam.r, job->cam.u, job->cam.f);
            job->cam.eye = g_nat.Eye();
            job->cam.tanHalf = std::tan(g_nat.fov * kDeg * 0.5f);
            job->cam.aspect = aspect;
        }
        if (rw < 1.0f || rh < 1.0f) {
            float cx = rx + rw * 0.5f, cy = ry + rh * 0.5f;
            job->cam.f = job->cam.f + job->cam.r * (2.0f * cx - 1.0f) * job->cam.tanHalf * job->cam.aspect
                         + job->cam.u * (1.0f - 2.0f * cy) * job->cam.tanHalf;
            job->cam.r = job->cam.r * rw;
            job->cam.u = job->cam.u * rh;
            w = std::max(1, (int)(w * rw));
            h = std::max(1, (int)(h * rh));
        }
        SnapshotRenderFxLocked(*job);
    }
    job->w = w; job->h = h;
    job->accum.assign((size_t)w * h * 3, 0.0f);
    job->display.assign((size_t)w * h * 3, 0.0f);
    job->scene.BuildBvh();

    RenderJob* J = job.get();
    J->worker = std::thread([J] {
        unsigned hw = std::max(1u, std::min(8u, std::thread::hardware_concurrency()));
        for (int pass = 1; pass <= J->samples && !J->stop.load(); ++pass) {
            std::vector<std::thread> ts;
            auto rows = [&](int y0, int y1) {
                for (int y = y0; y < y1 && !J->stop.load(); ++y) {
                    uint32_t rng = (uint32_t)(y * 1973 + pass * 9277 + 26699) | 1u;
                    for (int x = 0; x < J->w; ++x) {
                        float jx = (x + Rand01(rng)) / (float)J->w;
                        float jy = (y + Rand01(rng)) / (float)J->h;
                        float nx = (2.0f * jx - 1.0f) * J->cam.tanHalf * J->cam.aspect;
                        float ny = (1.0f - 2.0f * jy) * J->cam.tanHalf;
                        Vec3 d = HLIB::Engine::Core::Normalize(J->cam.f + J->cam.r * nx + J->cam.u * ny);
                        Vec3 c = TraceRay(J->scene, J->cam.eye, d, J->bounces, rng);
                        size_t o = ((size_t)y * (size_t)J->w + (size_t)x) * 3;
                        J->accum[o + 0] += c.x; J->accum[o + 1] += c.y; J->accum[o + 2] += c.z;
                    }
                }
            };
            for (unsigned t = 0; t < hw; ++t) ts.emplace_back(rows, (int)(J->h * t / hw), (int)(J->h * (t + 1) / hw));
            for (auto& t : ts) t.join();
            if (J->stop.load()) break;
            float inv = 1.0f / (float)pass;
            {
                std::lock_guard<std::mutex> lk(J->outMutex);
                for (size_t i = 0; i < J->accum.size(); ++i) J->display[i] = J->accum[i] * inv;
            }
            J->passes.store(pass);
        }
    });

    std::lock_guard<std::mutex> lk(g_jobMutex);
    g_job = std::move(job);
    return 1;
}

HR_API int HR_Vp_RenderProgress() {
    using namespace nat_offline;
    std::lock_guard<std::mutex> lk(g_jobMutex);
    return g_job ? g_job->passes.load() : -1;
}

HR_API void HR_Vp_RenderCancel() {
    using namespace nat_offline;
    std::lock_guard<std::mutex> lk(g_jobMutex);
    if (g_job) g_job->stop = true;
}

HR_API int HR_Vp_RenderResult(void* rgbaOut, int w, int h) {
    using namespace nat_offline;
    if (!rgbaOut) return 0;
    std::lock_guard<std::mutex> lk(g_jobMutex);
    if (!g_job || g_job->w != w || g_job->h != h) return 0;
    std::lock_guard<std::mutex> olk(g_job->outMutex);
    if (g_job->display.size() != (size_t)w * h * 3) return 0;
    auto* dst = static_cast<uint8_t*>(rgbaOut);
    float ex = g_job->scene.exposure;
    for (int i = 0; i < w * h; ++i) {
        dst[i * 4 + 0] = AcesByte(g_job->display[(size_t)i * 3 + 0] * ex);
        dst[i * 4 + 1] = AcesByte(g_job->display[(size_t)i * 3 + 1] * ex);
        dst[i * 4 + 2] = AcesByte(g_job->display[(size_t)i * 3 + 2] * ex);
        dst[i * 4 + 3] = 255;
    }
    CompositeRenderFx(*g_job, dst);
    return 1;
}

HR_API int HR_Vp_RenderResultLinear(void* rgbfOut, int w, int h) {
    using namespace nat_offline;
    if (!rgbfOut) return 0;
    std::lock_guard<std::mutex> lk(g_jobMutex);
    if (!g_job || g_job->w != w || g_job->h != h) return 0;
    std::lock_guard<std::mutex> olk(g_job->outMutex);
    if (g_job->display.size() != (size_t)w * h * 3) return 0;
    auto* dst = static_cast<float*>(rgbfOut);
    float ex = g_job->scene.exposure;
    for (size_t i = 0; i < g_job->display.size(); ++i) dst[i] = g_job->display[i] * ex;
    return 1;
}

}  // extern "C"
