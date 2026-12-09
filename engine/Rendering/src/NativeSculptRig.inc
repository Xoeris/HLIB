// Sculpt Mode, Weight Paint, and Rigging / Skinning API for HRENDER's native scene (included by NativeScene.cpp).
// Mirrors editor/app/Bridge/viewport/viewport_sculpt.inc and viewport_rig.inc.

namespace {

namespace nat_sculpt {
enum Brush {
    Draw = 0, DrawSharp, Clay, ClayStrips, Layer, Inflate, Blob, Crease, Smooth, Flatten, Fill, Scrape, Pinch,
    Grab, SnakeHook, Mask, BrushCount
};
enum Falloff { FSmooth = 0, FSphere, FRoot, FSharp, FLinear, FConstant };

struct Params {
    int brush = Draw;
    float radius = 0.25f;
    float strength = 0.5f;
    int falloff = FSmooth;
    int symmetry = 0;
    float autosmooth = 0.0f;
    bool frontOnly = true;
};

struct Stroke {
    bool active = false;
    std::string id;
    bool invert = false, smoothOverride = false;
    std::vector<std::vector<int>> nbr;
    std::vector<std::vector<int>> vfaces;
    std::vector<float> origPos;
    std::vector<Vec3> origN;
    std::vector<float> layerDone;
    struct Capture { std::vector<int> idx; std::vector<float> w; int mirror = 0; };
    std::vector<Capture> grab;
    Vec3 anchorWorld{0, 0, 0};
    float lastX = 0, lastY = 0;
    bool moved = false;
};

static Params g_params;
static Stroke g_stroke;

static float FalloffW(float r, int f) {
    r = std::clamp(r, 0.0f, 1.0f);
    switch (f) {
        case FSphere: return std::sqrt(std::max(0.0f, 1.0f - r * r));
        case FRoot: return 1.0f - std::sqrt(r);
        case FSharp: return (1.0f - r) * (1.0f - r);
        case FLinear: return 1.0f - r;
        case FConstant: return 1.0f;
        default: { float t = 1.0f - r; return t * t * (3.0f - 2.0f * t); }
    }
}

static Vec3 MirrorV(Vec3 v, int m) { return {m & 1 ? -v.x : v.x, m & 2 ? -v.y : v.y, m & 4 ? -v.z : v.z}; }
}  // namespace nat_sculpt

static Vec3 VecToLocal(const NativeEntity& e, Vec3 worldVec) {
    Mat4 Mi = InverseModel(e);
    return Mi.TransformPoint(worldVec) - Mi.TransformPoint({0, 0, 0});
}

static float LocalRadius(const NativeEntity& e, float worldR) {
    float s = std::max({std::fabs(e.scl.x), std::fabs(e.scl.y), std::fabs(e.scl.z), 1e-4f});
    return worldR / s;
}

static Vec3 LocalHit(const NativeEntity& e, int tri, float u, float v) {
    auto P = [&](int k) {
        int j = e.faces[(size_t)tri * 3 + (size_t)k];
        return Vec3{e.positions[(size_t)j * 3], e.positions[(size_t)j * 3 + 1], e.positions[(size_t)j * 3 + 2]};
    };
    Vec3 a = P(0), b = P(1), c = P(2);
    return a * (1.0f - u - v) + b * u + c * v;
}

static void SculptBuildTopology(const NativeEntity& e) {
    using namespace nat_sculpt;
    int vc = (int)e.positions.size() / 3, fc = (int)e.faces.size() / 3;
    g_stroke.nbr.assign((size_t)vc, {});
    g_stroke.vfaces.assign((size_t)vc, {});
    for (int t = 0; t < fc; ++t)
        for (int k = 0; k < 3; ++k) {
            int a = e.faces[(size_t)t * 3 + (size_t)k], b = e.faces[(size_t)t * 3 + (size_t)((k + 1) % 3)];
            g_stroke.vfaces[(size_t)a].push_back(t);
            g_stroke.nbr[(size_t)a].push_back(b);
            g_stroke.nbr[(size_t)b].push_back(a);
        }
    for (auto& n : g_stroke.nbr) { std::sort(n.begin(), n.end()); n.erase(std::unique(n.begin(), n.end()), n.end()); }
}

static Vec3 SculptVertNormal(const std::vector<float>& P, const std::vector<int>& F, int i) {
    Vec3 n{0, 0, 0};
    for (int t : nat_sculpt::g_stroke.vfaces[(size_t)i]) {
        auto p = [&](int k) {
            int j = F[(size_t)t * 3 + (size_t)k];
            return Vec3{P[(size_t)j * 3], P[(size_t)j * 3 + 1], P[(size_t)j * 3 + 2]};
        };
        n = n + HLIB::Engine::Core::Cross(p(1) - p(0), p(2) - p(0));
    }
    return HLIB::Engine::Core::Length(n) > 1e-12f ? HLIB::Engine::Core::Normalize(n) : Vec3{0, 1, 0};
}

static void SculptGather(const NativeEntity& e, const std::vector<float>& P, Vec3 c, float R, Vec3 viewLocal,
                         std::vector<int>& idx, std::vector<float>& w, bool useMask = true) {
    using namespace nat_sculpt;
    idx.clear(); w.clear();
    int vc = (int)P.size() / 3;
    bool hasMask = useMask && (int)e.mask.size() == vc;
    for (int i = 0; i < vc; ++i) {
        Vec3 p{P[(size_t)i * 3], P[(size_t)i * 3 + 1], P[(size_t)i * 3 + 2]};
        float d = HLIB::Engine::Core::Length(p - c);
        if (d >= R) continue;
        float wt = FalloffW(d / R, g_params.falloff);
        if (hasMask) wt *= 1.0f - std::clamp(e.mask[(size_t)i], 0.0f, 1.0f);
        if (g_params.frontOnly && HLIB::Engine::Core::Dot(SculptVertNormal(P, e.faces, i), viewLocal) > 0.05f) continue;
        if (wt <= 0.0f) continue;
        idx.push_back(i); w.push_back(wt);
    }
}

static void SculptSmoothVerts(std::vector<float>& P, const std::vector<int>& idx, const std::vector<float>& w, float s) {
    std::vector<Vec3> target(idx.size());
    for (size_t k = 0; k < idx.size(); ++k) {
        int i = idx[k];
        const auto& nb = nat_sculpt::g_stroke.nbr[(size_t)i];
        if (nb.empty()) { target[k] = {P[(size_t)i * 3], P[(size_t)i * 3 + 1], P[(size_t)i * 3 + 2]}; continue; }
        Vec3 c{0, 0, 0};
        for (int j : nb) c = c + Vec3{P[(size_t)j * 3], P[(size_t)j * 3 + 1], P[(size_t)j * 3 + 2]};
        target[k] = c * (1.0f / (float)nb.size());
    }
    for (size_t k = 0; k < idx.size(); ++k) {
        int i = idx[k];
        float t = std::clamp(s * w[k], 0.0f, 1.0f);
        P[(size_t)i * 3 + 0] += (target[k].x - P[(size_t)i * 3 + 0]) * t;
        P[(size_t)i * 3 + 1] += (target[k].y - P[(size_t)i * 3 + 1]) * t;
        P[(size_t)i * 3 + 2] += (target[k].z - P[(size_t)i * 3 + 2]) * t;
    }
}

static void SculptDabAt(NativeEntity& e, std::vector<float>& P, Vec3 c, Vec3 viewLocal, float R) {
    using namespace nat_sculpt;
    std::vector<int> idx; std::vector<float> w;
    int brush = g_stroke.smoothOverride ? Smooth : g_params.brush;
    SculptGather(e, P, c, R, viewLocal, idx, w, brush != Mask);
    if (idx.empty()) return;
    float sgn = g_stroke.invert ? -1.0f : 1.0f;
    float S = std::clamp(g_params.strength, 0.0f, 1.0f);

    Vec3 an{0, 0, 0}, pc{0, 0, 0};
    float ws = 0.0f;
    for (size_t k = 0; k < idx.size(); ++k) {
        int i = idx[k];
        an = an + SculptVertNormal(P, e.faces, i) * w[k];
        pc = pc + Vec3{P[(size_t)i * 3], P[(size_t)i * 3 + 1], P[(size_t)i * 3 + 2]} * w[k];
        ws += w[k];
    }
    an = HLIB::Engine::Core::Length(an) > 1e-12f ? HLIB::Engine::Core::Normalize(an) : Vec3{0, 1, 0};
    pc = pc * (1.0f / std::max(ws, 1e-6f));
    auto P3 = [&](int i) { return Vec3{P[(size_t)i * 3], P[(size_t)i * 3 + 1], P[(size_t)i * 3 + 2]}; };
    auto Add = [&](int i, Vec3 d) { P[(size_t)i * 3] += d.x; P[(size_t)i * 3 + 1] += d.y; P[(size_t)i * 3 + 2] += d.z; };
    const float step = S * R * 0.1f;

    switch (brush) {
        case Draw:
            for (size_t k = 0; k < idx.size(); ++k) Add(idx[k], an * (sgn * step * w[k]));
            break;
        case DrawSharp:
            for (size_t k = 0; k < idx.size(); ++k) Add(idx[k], an * (sgn * step * w[k] * w[k] * w[k] * 1.5f));
            break;
        case Clay: case ClayStrips: {
            Vec3 planeP = pc + an * (sgn * R * 0.25f * S);
            Vec3 t1 = HLIB::Engine::Core::Normalize(HLIB::Engine::Core::Cross(an, std::fabs(an.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0}));
            Vec3 t2 = HLIB::Engine::Core::Cross(an, t1);
            for (size_t k = 0; k < idx.size(); ++k) {
                int i = idx[k];
                Vec3 p = P3(i);
                float wk = w[k];
                if (brush == ClayStrips) {
                    Vec3 o = p - c;
                    float sq = std::max(std::fabs(HLIB::Engine::Core::Dot(o, t1)), std::fabs(HLIB::Engine::Core::Dot(o, t2))) / R;
                    if (sq >= 1.0f) continue;
                    wk = FalloffW(sq, g_params.falloff) * (1.0f - ((int)e.mask.size() * 3 == (int)P.size() ? std::clamp(e.mask[(size_t)i], 0.0f, 1.0f) : 0.0f));
                }
                float h = HLIB::Engine::Core::Dot(planeP - p, an);
                if (sgn * h <= 0.0f) continue;
                Add(i, an * (h * std::min(1.0f, S * 0.6f) * wk));
            }
            break;
        }
        case Layer: {
            float H = sgn * R * 0.3f * S;
            int vc = (int)P.size() / 3;
            if ((int)g_stroke.layerDone.size() != vc) g_stroke.layerDone.assign((size_t)vc, 0.0f);
            for (size_t k = 0; k < idx.size(); ++k) {
                int i = idx[k];
                float target = std::max(g_stroke.layerDone[(size_t)i], w[k]);
                float delta = target - g_stroke.layerDone[(size_t)i];
                if (delta <= 0.0f) continue;
                g_stroke.layerDone[(size_t)i] = target;
                Vec3 n = g_stroke.origN.size() > (size_t)i ? g_stroke.origN[(size_t)i] : an;
                Add(i, n * (H * delta));
            }
            break;
        }
        case Inflate:
            for (size_t k = 0; k < idx.size(); ++k) Add(idx[k], SculptVertNormal(P, e.faces, idx[k]) * (sgn * step * w[k]));
            break;
        case Blob: {
            Vec3 core = c - an * R;
            for (size_t k = 0; k < idx.size(); ++k) Add(idx[k], HLIB::Engine::Core::Normalize(P3(idx[k]) - core) * (sgn * step * w[k]));
            break;
        }
        case Crease:
            for (size_t k = 0; k < idx.size(); ++k) {
                int i = idx[k];
                Vec3 p = P3(i), toC = c - p;
                toC = toC - an * HLIB::Engine::Core::Dot(toC, an);
                Add(i, an * (-sgn * step * w[k]) + toC * (0.25f * S * w[k]));
            }
            break;
        case Smooth:
            SculptSmoothVerts(P, idx, w, std::max(S, g_stroke.smoothOverride ? 0.5f : 0.0f));
            break;
        case Flatten: case Fill: case Scrape:
            for (size_t k = 0; k < idx.size(); ++k) {
                int i = idx[k];
                float h = HLIB::Engine::Core::Dot(P3(i) - pc, an);
                if (brush == Fill && h * sgn >= 0.0f) continue;
                if (brush == Scrape && h * sgn <= 0.0f) continue;
                Add(i, an * (-h * S * 0.5f * w[k]));
            }
            break;
        case Pinch:
            for (size_t k = 0; k < idx.size(); ++k) {
                int i = idx[k];
                Vec3 toC = c - P3(i);
                toC = toC - an * HLIB::Engine::Core::Dot(toC, an);
                Add(i, toC * (sgn * 0.3f * S * w[k]));
            }
            break;
        case Mask: {
            int vc = (int)P.size() / 3;
            if ((int)e.mask.size() != vc) e.mask.assign((size_t)vc, 0.0f);
            for (size_t k = 0; k < idx.size(); ++k)
                e.mask[(size_t)idx[k]] = std::clamp(e.mask[(size_t)idx[k]] + sgn * S * w[k], 0.0f, 1.0f);
            break;
        }
        default: break;
    }
    if (g_params.autosmooth > 0.0f && brush != Smooth && brush != Mask && brush != Grab && brush != SnakeHook)
        SculptSmoothVerts(P, idx, w, g_params.autosmooth * 0.5f);
}

static void CommitSculptLocked(NativeEntity& e, std::vector<float>& P) {
    int vc = (int)P.size() / 3;
    e.positions = P;
    e.drawData = BuildDrawData(e.positions, e.faces);
    ++e.rev;
    if (e.hasPoly && (int)e.poly.v.size() == vc)
        for (int i = 0; i < vc; ++i) e.poly.v[(size_t)i] = {P[(size_t)i * 3], P[(size_t)i * 3 + 1], P[(size_t)i * 3 + 2]};
}

static bool SculptHitLocked(const NativeEntity& e, float x, float y, Vec3& hitLocal, Vec3& viewLocal, Vec3& hitWorld) {
    Vec3 o, d;
    RayLocked(x, y, o, d);
    int tri = 0; float u = 0, v = 0, dist = 0;
    if (!RaycastEntityLocked(e, o, d, tri, u, v, dist)) return false;
    hitLocal = LocalHit(e, tri, u, v);
    hitWorld = o + d * dist;
    Vec3 vl = VecToLocal(e, d);
    viewLocal = HLIB::Engine::Core::Length(vl) > 1e-12f ? HLIB::Engine::Core::Normalize(vl) : Vec3{0, 0, -1};
    return true;
}

static Vec3 ScreenDeltaToLocal(const NativeEntity& e, float dx, float dy, Vec3 atWorld) {
    Vec3 r, u, f;
    g_nat.CameraBasis(r, u, f);
    float upp = UnitsPerPixel(atWorld);
    return VecToLocal(e, r * (dx * upp) - u * (dy * upp));
}

}  // namespace

extern "C" {

// ── Sculpt ──
HR_API void HR_Vp_SetSculptMode(int on) {
    VP_LOCK;
    g_nat.sculptMode = on != 0;
    if (!g_nat.sculptMode) g_nat.cursorVisible = false;
}

HR_API int HR_Vp_SetBrushCursor(float x, float y, float radius) {
    VP_LOCK;
    const NativeEntity* e = g_nat.Find(g_nat.selected);
    g_nat.cursorVisible = false;
    if (!e) return 0;
    Vec3 o, d;
    RayLocked(x, y, o, d);
    int tri = 0; float u = 0, v = 0, dist = 0;
    if (!RaycastEntityLocked(*e, o, d, tri, u, v, dist)) return 0;
    Mat4 M = ModelMat(e->pos, e->rot, e->scl);
    auto P = [&](int k) {
        int j = e->faces[(size_t)tri * 3 + (size_t)k];
        return M.TransformPoint({e->positions[(size_t)j * 3], e->positions[(size_t)j * 3 + 1], e->positions[(size_t)j * 3 + 2]});
    };
    Vec3 a = P(0), b = P(1), c = P(2);
    g_nat.cursorPos = o + d * dist;
    g_nat.cursorNormal = HLIB::Engine::Core::Normalize(HLIB::Engine::Core::Cross(b - a, c - a));
    g_nat.cursorRadius = radius;
    g_nat.cursorVisible = true;
    return 1;
}

HR_API void HR_Vp_SetSculptParams(int brush, float radius, float strength, int falloff,
                                  int symmetry, float autosmooth, int frontOnly) {
    using namespace nat_sculpt;
    VP_LOCK;
    if (brush >= 0 && brush < BrushCount) g_params.brush = brush;
    if (std::isfinite(radius) && radius > 0.0f) g_params.radius = radius;
    if (std::isfinite(strength)) g_params.strength = std::clamp(strength, 0.0f, 1.0f);
    g_params.falloff = std::clamp(falloff, 0, 5);
    g_params.symmetry = symmetry & 7;
    if (std::isfinite(autosmooth)) g_params.autosmooth = std::clamp(autosmooth, 0.0f, 1.0f);
    g_params.frontOnly = frontOnly != 0;
}

HR_API int HR_Vp_SculptStroke(int phase, float x, float y, int invert, int smooth) {
    using namespace nat_sculpt;
    VP_LOCK;
    NativeEntity* e = g_nat.Find(phase == 0 ? g_nat.selected : g_stroke.id);
    if (phase == 2) { g_stroke.active = false; g_stroke.grab.clear(); g_stroke.layerDone.clear(); return e ? 1 : 0; }
    if (!e || e->faces.empty()) return 0;
    const float R = LocalRadius(*e, g_params.radius);

    if (phase == 0) {
        Vec3 c, view, hw;
        if (!SculptHitLocked(*e, x, y, c, view, hw)) return 0;
        g_stroke = Stroke{};
        g_stroke.active = true;
        g_stroke.id = e->id;
        g_stroke.invert = invert != 0;
        g_stroke.smoothOverride = smooth != 0;
        g_stroke.lastX = x; g_stroke.lastY = y;
        g_stroke.anchorWorld = hw;
        SculptBuildTopology(*e);
        g_stroke.origPos = e->positions;
        int vc = (int)e->positions.size() / 3;
        g_stroke.origN.resize((size_t)vc);
        for (int i = 0; i < vc; ++i) g_stroke.origN[(size_t)i] = SculptVertNormal(e->positions, e->faces, i);
        if ((int)e->mask.size() != vc) e->mask.assign((size_t)vc, 0.0f);

        if (g_params.brush == Grab && !g_stroke.smoothOverride) {
            for (int m = 0; m < 8; ++m) {
                if ((m & ~g_params.symmetry) != 0) continue;
                Stroke::Capture cap;
                cap.mirror = m;
                SculptGather(*e, e->positions, MirrorV(c, m), R, MirrorV(view, m), cap.idx, cap.w);
                g_stroke.grab.push_back(std::move(cap));
            }
            return 1;
        }
    }
    if (!g_stroke.active) return 0;

    std::vector<float> P = e->positions;
    int brush = g_stroke.smoothOverride ? Smooth : g_params.brush;

    if (brush == Grab) {
        Vec3 d = ScreenDeltaToLocal(*e, x - g_stroke.lastX, y - g_stroke.lastY, g_stroke.anchorWorld);
        for (auto& cap : g_stroke.grab)
            for (size_t k = 0; k < cap.idx.size(); ++k) {
                int i = cap.idx[k];
                Vec3 md = MirrorV(d, cap.mirror) * cap.w[k];
                P[(size_t)i * 3] += md.x; P[(size_t)i * 3 + 1] += md.y; P[(size_t)i * 3 + 2] += md.z;
            }
        g_stroke.lastX = x; g_stroke.lastY = y;
        CommitSculptLocked(*e, P);
        g_stroke.moved = true;
        return 1;
    }
    if (brush == SnakeHook && phase == 1) {
        Vec3 c, view, hw;
        Vec3 d = ScreenDeltaToLocal(*e, x - g_stroke.lastX, y - g_stroke.lastY, g_stroke.anchorWorld);
        float lx = g_stroke.lastX, ly = g_stroke.lastY;
        if (!SculptHitLocked(*e, lx, ly, c, view, hw)) { g_stroke.lastX = x; g_stroke.lastY = y; return 0; }
        for (int m = 0; m < 8; ++m) {
            if ((m & ~g_params.symmetry) != 0) continue;
            std::vector<int> idx; std::vector<float> w;
            SculptGather(*e, P, MirrorV(c, m), R, MirrorV(view, m), idx, w);
            Vec3 md = MirrorV(d, m);
            float s = g_stroke.invert ? 0.5f : 1.0f;
            for (size_t k = 0; k < idx.size(); ++k) {
                int i = idx[k];
                P[(size_t)i * 3] += md.x * w[k] * s; P[(size_t)i * 3 + 1] += md.y * w[k] * s; P[(size_t)i * 3 + 2] += md.z * w[k] * s;
            }
        }
        g_stroke.anchorWorld = ModelMat(e->pos, e->rot, e->scl).TransformPoint(c + d);
        g_stroke.lastX = x; g_stroke.lastY = y;
        CommitSculptLocked(*e, P);
        return 1;
    }
    if (brush == SnakeHook) return 1;

    Vec3 c, view, hw;
    if (!SculptHitLocked(*e, x, y, c, view, hw)) { g_stroke.lastX = x; g_stroke.lastY = y; return 0; }
    for (int m = 0; m < 8; ++m) {
        if ((m & ~g_params.symmetry) != 0) continue;
        SculptDabAt(*e, P, MirrorV(c, m), MirrorV(view, m), R);
    }
    g_stroke.lastX = x; g_stroke.lastY = y;
    if (brush != Mask) CommitSculptLocked(*e, P);
    return 1;
}

HR_API int HR_Vp_SculptMaskOp(int op) {
    VP_LOCK;
    NativeEntity* e = g_nat.Find(g_nat.selected);
    if (!e) return 0;
    int vc = (int)e->positions.size() / 3;
    if ((int)e->mask.size() != vc) e->mask.assign((size_t)vc, 0.0f);
    if (op == 0) std::fill(e->mask.begin(), e->mask.end(), 0.0f);
    else if (op == 1) for (auto& m : e->mask) m = 1.0f - m;
    else if (op == 2) std::fill(e->mask.begin(), e->mask.end(), 1.0f);
    else if (op == 3) {
        SculptBuildTopology(*e);
        std::vector<float> nm = e->mask;
        for (int i = 0; i < vc; ++i) {
            const auto& nb = nat_sculpt::g_stroke.nbr[(size_t)i];
            if (nb.empty()) continue;
            float s = 0.0f;
            for (int j : nb) s += e->mask[(size_t)j];
            nm[(size_t)i] = (e->mask[(size_t)i] + s / (float)nb.size()) * 0.5f;
        }
        e->mask = std::move(nm);
    }
    return 1;
}

// ── Weight Paint & Rigging / Skinning ──
HR_API int HR_Vp_SetEntityMask(const char* id, const float* values, int count) {
    VP_LOCK;
    NativeEntity* e = g_nat.Find(id ? id : "");
    if (!e || !values || count < 0 || (size_t)count * 3 != e->positions.size()) return 0;
    e->mask.assign(values, values + count);
    return 1;
}

HR_API int HR_Vp_GetEntityMask(const char* id, float* out, int cap) {
    VP_LOCK;
    NativeEntity* e = g_nat.Find(id ? id : "");
    if (!e) return -1;
    int vc = (int)e->positions.size() / 3;
    if (!out) return vc;
    if (cap < vc) return -1;
    for (int i = 0; i < vc; ++i) out[i] = i < (int)e->mask.size() ? e->mask[(size_t)i] : 0.0f;
    return vc;
}

HR_API void HR_Vp_SetWeightViz(int on) {
    VP_LOCK;
    g_nat.weightViz = on != 0;
}

HR_API int HR_Vp_SetEntitySkin(const char* id, const int* idx4, const float* w4, int vcount) {
    VP_LOCK;
    NativeEntity* e = g_nat.Find(id ? id : "");
    if (!e) return 0;
    if (!idx4 || !w4 || vcount <= 0 || (size_t)vcount * 3 != e->positions.size()) {
        e->skinIdx.clear(); e->skinW.clear(); e->skinRest.clear(); e->skinOn = false;
        return 0;
    }
    e->skinIdx.assign(idx4, idx4 + (size_t)vcount * 4);
    e->skinW.assign(w4, w4 + (size_t)vcount * 4);
    e->skinRest = e->positions;
    e->skinOn = true;
    return 1;
}

HR_API void HR_Vp_ClearEntitySkin(const char* id) {
    VP_LOCK;
    NativeEntity* e = g_nat.Find(id ? id : "");
    if (!e || !e->skinOn) return;
    if (e->skinRest.size() == e->positions.size()) {
        e->positions = e->skinRest;
        e->drawData = BuildDrawData(e->positions, e->faces);
        ++e->rev;
    }
    e->skinOn = false;
    e->skinIdx.clear(); e->skinW.clear(); e->skinRest.clear();
}

HR_API int HR_Vp_SetEntityPose(const char* id, const float* mats, int bones) {
    VP_LOCK;
    NativeEntity* e = g_nat.Find(id ? id : "");
    if (!e || !e->skinOn || !mats || bones <= 0) return 0;
    size_t vc = e->skinRest.size() / 3;
    if (e->skinIdx.size() != vc * 4 || e->positions.size() != vc * 3) return 0;
    std::vector<float> P(vc * 3, 0.0f);
    for (size_t v = 0; v < vc; ++v) {
        float x = e->skinRest[v * 3], y = e->skinRest[v * 3 + 1], z = e->skinRest[v * 3 + 2];
        float ox = 0, oy = 0, oz = 0, wsum = 0;
        for (int k = 0; k < 4; ++k) {
            int b = e->skinIdx[v * 4 + (size_t)k];
            float w = e->skinW[v * 4 + (size_t)k];
            if (b < 0 || b >= bones || w <= 0.0f) continue;
            const float* M = mats + (size_t)b * 16;
            ox += w * (x * M[0] + y * M[4] + z * M[8] + M[12]);
            oy += w * (x * M[1] + y * M[5] + z * M[9] + M[13]);
            oz += w * (x * M[2] + y * M[6] + z * M[10] + M[14]);
            wsum += w;
        }
        if (wsum < 1e-6f) { P[v * 3] = x; P[v * 3 + 1] = y; P[v * 3 + 2] = z; continue; }
        float inv = 1.0f / wsum;
        P[v * 3] = ox * inv; P[v * 3 + 1] = oy * inv; P[v * 3 + 2] = oz * inv;
    }
    e->positions = std::move(P);
    e->drawData = BuildDrawData(e->positions, e->faces);
    ++e->rev;
    return 1;
}

HR_API void HR_Vp_SetEntityBones(const char* id, const float* segs, int count, int active) {
    VP_LOCK;
    NativeEntity* e = g_nat.Find(id ? id : "");
    if (!e) return;
    if (!segs || count <= 0) { e->boneSegs.clear(); return; }
    e->boneSegs.assign(segs, segs + (size_t)count * 6);
    e->activeBone = active;
}

}  // extern "C"
