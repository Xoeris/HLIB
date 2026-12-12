// Weather lightning (included by NativeFxOverlay.inc inside namespace nat_fx): strike timing, the bolt builder
// (WxJag / WxBranchFrom / WxBuildBoltLocked), the leader and return stroke, contact glow and sky flash of
// viewport_weather.inc, with the camera-facing ribbons built on the CPU.

struct WxRng {
    unsigned long long s;
    explicit WxRng(unsigned long long seed) : s(seed * 0x9E3779B97F4A7C15ull + 0x632BE59BD9B4E019ull) { if (!s) s = 1; }
    float U() { s ^= s >> 12; s ^= s << 25; s ^= s >> 27; return (float)((s * 0x2545F4914F6CDD1Dull) >> 40) / 16777216.0f; }
    float S() { return U() * 2.0f - 1.0f; }
    float G() { return (U() + U() + U() - 1.5f) * 2.0f; }  // roughly normal, sd 1
};
static double WxHashD(double x) { double s = std::sin(x * 12.9898) * 43758.5453; return s - std::floor(s); }

// fractal midpoint displacement from a to b
static void WxJag(std::vector<Vec3>& out, Vec3 a, Vec3 b, int levels, float rough, WxRng& rng, float roughBig = -1.0f) {
    std::vector<Vec3> pts = {a, b}, nx;
    for (int l = 0; l < levels; ++l) {
        nx.clear();
        for (size_t i = 0; i + 1 < pts.size(); ++i) {
            Vec3 p = pts[i], q = pts[i + 1], d = q - p;
            float L = HLIB::Engine::Core::Length(d);
            Vec3 dn = d * (1.0f / std::max(L, 1e-6f));
            float gx = rng.G(), gy = rng.G(), gz = rng.G();
            Vec3 rv{gx, gy, gz};
            rv = rv - dn * HLIB::Engine::Core::Dot(rv, dn);  // sideways only
            nx.push_back(p);
            nx.push_back((p + q) * 0.5f + rv * (L * (l < 3 && roughBig >= 0.0f ? roughBig : rough)));
        }
        nx.push_back(pts.back());
        pts.swap(nx);
    }
    out = pts;
}

struct WxLayer { float width, k, r, g, b, a; };
struct WxBoltStyle {
    int levels; float roughBig, rough;
    float branchProb; int maxDepth; float branchLen, branchRough, branchCurl;
    int forks;
    WxLayer layers[4];
};
static const WxBoltStyle kWxBoltStyles[5] = {
    // Classic, Crackle, Braided, Branching, Plasma
    {8, 0.05f, 0.14f, 0.004f, 1, 0.05f, 0.16f, 0.0f, 3,
     {{2.6f, 2.0f, 0.15f, 0.5f, 0.8f, 0.05f}, {0.8f, 3.0f, 0.3f, 0.75f, 1.0f, 0.22f}, {0.28f, 4.0f, 0.6f, 0.9f, 1.0f, 0.7f}, {0.09f, 3.0f, 0.95f, 1.0f, 1.0f, 1.0f}}},
    {9, 0.04f, 0.2f, 0.0f, 1, 0.0f, 0.2f, 0.0f, 0,
     {{1.6f, 2.0f, 0.2f, 0.6f, 0.9f, 0.05f}, {0.6f, 3.0f, 0.35f, 0.8f, 1.0f, 0.3f}, {0.34f, 4.0f, 0.75f, 0.95f, 1.0f, 0.85f}, {0.12f, 3.0f, 1.0f, 1.0f, 1.0f, 1.0f}}},
    {8, 0.05f, 0.12f, 0.0f, 1, 0.0f, 0.15f, 0.0f, 0,
     {{1.8f, 2.0f, 0.12f, 0.35f, 0.6f, 0.04f}, {0.6f, 3.0f, 0.2f, 0.5f, 0.8f, 0.18f}, {0.2f, 4.0f, 0.35f, 0.65f, 0.9f, 0.6f}, {0.07f, 3.0f, 0.6f, 0.85f, 1.0f, 0.8f}}},
    {8, 0.06f, 0.15f, 0.012f, 2, 0.08f, 0.18f, 0.5f, 0,
     {{2.2f, 2.0f, 0.12f, 0.4f, 0.75f, 0.05f}, {0.7f, 3.0f, 0.25f, 0.6f, 0.95f, 0.2f}, {0.24f, 4.0f, 0.5f, 0.8f, 1.0f, 0.65f}, {0.08f, 3.0f, 0.85f, 0.95f, 1.0f, 1.0f}}},
    {6, 0.05f, 0.08f, 0.0f, 1, 0.0f, 0.1f, 0.0f, 0,
     {{4.0f, 1.5f, 0.15f, 0.35f, 0.6f, 0.06f}, {1.4f, 2.0f, 0.22f, 0.5f, 0.75f, 0.2f}, {0.45f, 3.0f, 0.35f, 0.62f, 0.85f, 0.45f}, {0.14f, 3.0f, 0.55f, 0.8f, 0.95f, 0.5f}}},
};

struct WxBoltPath { std::vector<Vec3> p; std::vector<float> s; float w0 = 1.0f, w1 = 1.0f, bright = 1.0f; int depth = 0; };
struct WxBolt { long long idx = -1; int style = -1; Vec3 bottom{0, 0, 0}; std::vector<WxBoltPath> paths; float mainLen = 1.0f; };
static WxBolt g_bolt;

static void WxArcLength(WxBoltPath& P, float s0) {
    P.s.resize(P.p.size());
    float acc = s0;
    for (size_t i = 0; i < P.p.size(); ++i) { if (i) acc += HLIB::Engine::Core::Length(P.p[i] - P.p[i - 1]); P.s[i] = acc; }
}

static void WxBranchFrom(const WxBoltStyle& sty, size_t parent, WxRng& rng, float groundY) {
    WxBolt& g = g_bolt;
    const int depth = g.paths[parent].depth + 1;
    if (depth > sty.maxDepth || sty.branchProb <= 0.0f || g.paths.size() >= 60) return;
    const std::vector<Vec3> pp = g.paths[parent].p;  // copies: push_back below may move the parent
    const std::vector<float> ps = g.paths[parent].s;
    const float pw0 = g.paths[parent].w0, pw1 = g.paths[parent].w1, pb = g.paths[parent].bright;
    const int n = (int)pp.size();
    const float plen = ps.back() - ps.front();
    const float prob = sty.branchProb * (depth == 1 ? 1.0f : 0.6f);
    const int i0 = std::max(2, n / 25), i1 = (int)(n * (depth == 1 ? 0.85f : 0.7f));
    for (int i = i0; i < i1; ++i) {
        float tt = (float)i / (float)(n - 1);
        if (rng.U() > prob * (1.0f + sty.branchCurl * (1.0f - tt) * 2.0f)) continue;
        Vec3 start = pp[(size_t)i];
        Vec3 along = HLIB::Engine::Core::Normalize(pp[(size_t)std::min(i + 3, n - 1)] - pp[(size_t)std::max(i - 3, 0)]);
        float ox = rng.G(), oy = 0.25f * rng.G(), oz = rng.G();
        Vec3 dir = HLIB::Engine::Core::Normalize(along * 0.75f + HLIB::Engine::Core::Normalize(Vec3{ox, oy, oz}) * 0.9f + Vec3{0.0f, -0.3f, 0.0f});
        float L = plen * sty.branchLen * (0.4f + 0.8f * rng.U());
        Vec3 end = start + dir * L;
        float floorY = groundY + 3.0f + std::max(start.y - groundY, 0.0f) * 0.1f * rng.U();
        if (end.y < floorY) end.y = floorY;  // branches die out in the air
        if (HLIB::Engine::Core::Length(end - start) < 1.0f) continue;
        WxBoltPath b;
        WxJag(b.p, start, end, depth == 1 ? 6 : 5, sty.branchRough, rng, sty.branchRough * (1.0f + sty.branchCurl));
        for (Vec3& q : b.p) q.y = std::max(q.y, groundY + 1.0f);
        WxArcLength(b, ps[(size_t)i]);
        b.w0 = (pw0 + (pw1 - pw0) * tt) * 0.5f; b.w1 = b.w0 * 0.2f;
        b.bright = pb * (sty.branchCurl > 0.0f ? 0.45f : 0.6f); b.depth = depth;
        g.paths.push_back(std::move(b));
        WxBranchFrom(sty, g.paths.size() - 1, rng, groundY);
        if (g.paths.size() >= 60) return;
    }
}

// a polyline as camera-facing ribbon sprites (two triangles per segment), width and brightness per point; the width on
// screen stays constant up to maxDist
static void Ribbon(ModeBatch& m, const std::vector<Vec3>& pts, const std::vector<float>& ws, const std::vector<float>& bs, Vec3 eye,
                   const WxLayer& L, float alpha, float maxDist) {
    for (size_t i = 0; i + 1 < pts.size(); ++i) {
        Vec3 end[2][2];
        for (int j = 0; j < 2; ++j) {
            const size_t k = i + (size_t)j;
            Vec3 tan = pts[std::min(k + 1, pts.size() - 1)] - pts[k > 0 ? k - 1 : 0];
            Vec3 view = pts[k] - eye;
            Vec3 perp = HLIB::Engine::Core::Normalize(HLIB::Engine::Core::Cross(tan, view) + Vec3{1e-6f, 1e-6f, 1e-6f});
            Vec3 off = perp * (L.width * std::clamp(HLIB::Engine::Core::Length(view), 2.0f, std::max(maxDist, 2.0f)) * 0.01f * ws[k]);
            end[j][0] = pts[k] - off;
            end[j][1] = pts[k] + off;
        }
        for (auto [j, side] : {std::pair{0, 0}, {0, 1}, {1, 0}, {0, 1}, {1, 1}, {1, 0}}) {
            const float b = bs[i + (size_t)j];
            Sprite(m, end[j][side], side ? 1.0f : -1.0f, L.k, L.r * b, L.g * b, L.b * b, alpha);
        }
    }
}

// where strike `idx` lands (the highest point of an object in range, or open ground) and the bolt down to it
static void WxBuildBoltLocked(long long idx, int style, Vec3 center, float R, float height) {
    WxBolt& g = g_bolt;
    g.idx = idx; g.style = style; g.paths.clear();
    std::vector<const NativeEntity*> cands;
    for (const auto& e : g_nat.entities) {
        if (e.hidden || e.isCamera || e.lightType || e.emissive || e.positions.empty()) continue;
        float dx = e.pos.x - center.x, dz = e.pos.z - center.z;
        if (dx * dx + dz * dz <= R * R) cands.push_back(&e);
    }
    float groundY = 0.0f;
    if (!cands.empty() && WxHashD(idx * 6.1) < 0.7) {
        const NativeEntity* e = cands[(size_t)(WxHashD(idx * 3.7) * cands.size()) % cands.size()];
        Mat4 M = ModelMat(e->pos, e->rot, e->scl);
        Vec3 best{0, -1e30f, 0};
        size_t n = e->positions.size() / 3, step = std::max<size_t>(1, n / 20000);
        for (size_t i = 0; i < n; i += step) {
            Vec3 w = M.TransformPoint({e->positions[i * 3], e->positions[i * 3 + 1], e->positions[i * 3 + 2]});
            if (w.y > best.y) best = w;
            groundY = std::min(groundY, w.y);
        }
        g.bottom = best;
    } else {
        float ang = (float)(WxHashD(idx * 1.7) * 6.2831853), rad = R * (0.25f + 0.75f * std::sqrt((float)WxHashD(idx * 2.9)));
        g.bottom = {center.x + std::cos(ang) * rad, 0.0f, center.z + std::sin(ang) * rad};
    }
    const Vec3 bottom = g.bottom;
    groundY = std::min(groundY, bottom.y);
    const WxBoltStyle& sty = kWxBoltStyles[style];
    WxRng rng((unsigned long long)(idx + 1000003) * 2654435761ull);
    float topY = std::max(height, bottom.y + 30.0f), H = std::max(topY - bottom.y, 10.0f);
    float lx = rng.S(), lz = rng.S();
    Vec3 top{bottom.x + lx * 0.05f * H, topY, bottom.z + lz * 0.05f * H};
    WxBoltPath m;
    WxJag(m.p, top, bottom + Vec3{0, 0.02f, 0}, sty.levels, sty.rough, rng, sty.roughBig);
    for (size_t i = 0; i + 1 < m.p.size(); ++i) m.p[i].y = std::max(m.p[i].y, bottom.y + 0.15f);
    WxArcLength(m, 0.0f);
    m.w0 = 0.85f; m.w1 = 1.1f;
    g.paths.push_back(std::move(m));
    WxBranchFrom(sty, 0, rng, groundY);
    g.mainLen = std::max(g.paths[0].s.back(), 1.0f);
    for (int k = 0; k < sty.forks; ++k) {  // Classic: strands that reach the ground beside the strike point
        const size_t n = g.paths[0].p.size();
        const size_t i = (size_t)((0.8f + 0.12f * rng.U()) * (n - 1));
        Vec3 start = g.paths[0].p[i];
        float drop = std::max(start.y - groundY, 1.0f);
        float fx = rng.S(), fz = rng.S();
        WxBoltPath f;
        WxJag(f.p, start, {bottom.x + fx * drop * 0.25f, groundY + 0.02f, bottom.z + fz * drop * 0.25f}, 5, sty.rough, rng);
        for (size_t j = 0; j + 1 < f.p.size(); ++j) f.p[j].y = std::max(f.p[j].y, groundY + 0.1f);
        WxArcLength(f, g.paths[0].s[i]);
        f.w0 = 0.6f; f.w1 = 0.45f; f.bright = 0.75f; f.depth = 1;
        g.paths.push_back(std::move(f));
    }
}

static void LightningLocked(std::vector<ModeBatch>& out, double now, float speed, Vec3 eye, Vec3 camF, Vec3 camR, Vec3 camU) {
    const WeatherState& w = g_weather;
    const double period = 60.0 / std::clamp(w.ltRate, 0.2f, 120.0f);
    const long long idx = (long long)std::floor(now / period);
    const double dt = now - (double)idx * period - WxHashD((double)idx) * period * 0.6;  // seconds since this strike began
    const double Tl = 0.075, ds = dt - Tl;  // the stepped leader's descent, then seconds since the return stroke
    const float bright = std::clamp(w.ltBright, 0.0f, 2.0f);
    if (dt < 0.0 || ds >= 1.4 || bright <= 0.0f) return;
    const double lk = 1.0 / std::sqrt(std::clamp(std::fabs(speed), 0.05f, 1.0f));
    float env = 0.0f;  // the return stroke and two re-strikes down the same channel
    if (ds >= 0.0) {
        env = (float)std::exp(-ds * 14.0 * lk);
        if (ds > 0.11) env = std::max(env, (float)(0.75 * std::exp(-(ds - 0.11) * 9.0 * lk)));
        if (ds > 0.24) env = std::max(env, (float)(0.45 * std::exp(-(ds - 0.24) * 12.0 * lk)));
    }
    const int style = std::clamp(w.ltStyle, 0, 4);
    const float height = std::min(g_nat.cloudHeight * 1000.0f, g_nat.FarClip() * 0.55f);  // from the cloud base
    if (g_bolt.idx != idx || g_bolt.style != style) {
        NativeEntity* le = g_nat.Find("LightningNode");
        WxBuildBoltLocked(idx, style, le ? le->pos : Vec3{0, 0, 0}, std::clamp(w.ltRadius, 5.0f, 2000.0f), height);
    }
    // the default colour keeps the original blue-white look; another one shifts the glow, the core stays white-hot
    const float lcMax = std::max({w.ltCol[0], w.ltCol[1], w.ltCol[2], 0.001f});
    const float lcD[3] = {w.ltCol[0] / lcMax - 0.55f, w.ltCol[1] / lcMax - 0.75f, w.ltCol[2] / lcMax - 1.0f};
    auto tint = [&](float& r, float& g, float& b, float white) {
        float k = 1.0f - std::clamp(white, 0.0f, 1.0f);
        r = std::clamp(r + lcD[0] * k, 0.0f, 1.0f); g = std::clamp(g + lcD[1] * k, 0.0f, 1.0f); b = std::clamp(b + lcD[2] * k, 0.0f, 1.0f);
    };
    auto sprites = [](int shape, bool additive, bool depth) {
        ModeBatch m;
        m.sprite = shape; m.additive = additive; m.depth = depth;
        return m;
    };

    if (ds < 0.45) {
        const bool leader = ds < 0.0;
        const float front = leader ? (float)(dt / Tl) * g_bolt.mainLen : 1e30f;
        const float tipLen = 0.015f * g_bolt.mainLen;
        const float branchB = leader ? 1.0f : (float)std::exp(-ds * 9.0 * lk);
        const float flick = ds < 0.12 ? 1.0f : 0.65f + 0.35f * (float)std::sin(ds * 95.0);
        const float alpha = leader ? std::min(1.0f, 0.6f * bright) : std::min(1.0f, env * bright) * flick;
        for (int li = 1; li < 4; ++li) {  // the widest layer is the legacy bloom's job
            WxLayer L = g_bolt.paths.empty() ? WxLayer{} : kWxBoltStyles[style].layers[li];
            tint(L.r, L.g, L.b, kWxBoltStyles[style].layers[li].r);
            L.width *= 0.4f + 0.6f * std::sqrt(li < 3 ? w.ltGlow : 1.0f);
            L.a *= li < 3 ? w.ltGlow : 1.0f;
            if (li == 1) {  // the wide layer is blended as a pale tint: additive light vanishes against a bright day
                L.a = std::min(1.0f, L.a * 2.5f);
                L.r = 0.74f + 0.2f * L.r; L.g = 0.84f + 0.12f * L.g; L.b = 1.0f;
                tint(L.r, L.g, L.b, 0.5f);
            }
            const float a = std::min(1.0f, L.a * alpha);
            ModeBatch m = sprites(3, li > 1, true);
            for (const WxBoltPath& P : g_bolt.paths) {
                const float pathB = P.depth == 0 ? 1.0f : P.bright * branchB;
                if (pathB <= 0.01f) continue;
                std::vector<Vec3> pts;
                std::vector<float> ws, bs;
                const size_t n = P.p.size();
                for (size_t i = 0; i < n; ++i) {  // revealed up to `front` metres; the leader's tips glow hot
                    float t = n > 1 ? (float)i / (float)(n - 1) : 0.0f, s = P.s[i];
                    Vec3 q = P.p[i];
                    const bool cut = s > front;
                    if (cut) {
                        if (i == 0) break;
                        q = P.p[i - 1] + (P.p[i] - P.p[i - 1]) * ((front - P.s[i - 1]) / std::max(s - P.s[i - 1], 1e-4f));
                        s = front;
                    }
                    pts.push_back(q);
                    ws.push_back(P.w0 + (P.w1 - P.w0) * t);
                    bs.push_back(leader ? pathB * 0.35f + 1.6f * std::exp(-(front - s) / tipLen) : pathB);
                    if (cut) break;
                }
                Ribbon(m, pts, ws, bs, eye, L, a, 1.0e9f);
            }
            if (!m.xyz.empty()) out.push_back(std::move(m));
        }
    }

    // the contact glow: a blue halo and a small white-hot core (light, so the struck object does not hide it)
    const float impEnv = ds < 0.0 ? 0.0f : std::exp(-(float)ds * 3.2f * (float)lk);
    if (impEnv > 0.01f) {
        ModeBatch m = sprites(4, true, false);
        const float corner[6][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, -1}, {1, 1}, {-1, 1}};
        const Vec3 c = g_bolt.bottom + Vec3{0, 0.15f, 0};
        auto quad = [&](float size, float r, float g, float b, float a) {
            for (auto& v : corner) Sprite(m, c + (camR * v[0] + camU * v[1]) * size, v[0], v[1], r, g, b, a);
        };
        float r = 0.45f, g = 0.6f, b = 1.0f;
        tint(r, g, b, 0.2f);
        quad((1.2f + 1.8f * std::exp(-(float)ds * 6.0f)) * (0.4f + 0.6f * std::sqrt(w.ltOuter)), r, g, b, std::min(1.0f, 0.45f * impEnv * bright * w.ltOuter));
        quad(0.25f + 0.5f * std::exp(-(float)ds * 10.0f), 1, 1, 1, std::min(1.0f, impEnv * bright));
        out.push_back(std::move(m));
    }

    // the sky flash: strongest looking toward the strike, weaker the farther away it is
    const float flashEnv = ds < 0.0 ? 0.08f * (float)(dt / Tl) : env;
    if (flashEnv > 0.01f) {
        Vec3 toBolt{g_bolt.bottom.x - eye.x, std::min(height * 0.3f, 100.0f) - eye.y, g_bolt.bottom.z - eye.z};
        const float dist = std::max(HLIB::Engine::Core::Length(toBolt), 1.0f);
        const float facing = std::max(0.0f, HLIB::Engine::Core::Dot(HLIB::Engine::Core::Normalize(toBolt), camF));
        const float flash = flashEnv * bright * (0.12f + 0.5f * facing) * (0.4f + 0.6f / (1.0f + dist / 300.0f));
        float r = 0.72f, g = 0.8f, b = 1.0f;
        tint(r, g, b, 0.4f);
        ModeBatch m = sprites(3, true, false);
        m.screen = true;
        for (Vec3 p : {Vec3{-1, -1, 0}, Vec3{3, -1, 0}, Vec3{-1, 3, 0}}) Sprite(m, p, 0, 0, r, g, b, std::min(0.6f, flash * 0.55f));
        out.push_back(std::move(m));
    }
}
