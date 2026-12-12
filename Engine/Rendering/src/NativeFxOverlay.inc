// Particles, rain and snow of the native scene (included by NativeScene.cpp). Ports Emitter and the particle drawing of
// hengine_viewport.cpp, and the rain / snow vertex shaders and haze of viewport_weather.inc, to CPU-built sprites.
// Lightning and weather fog port DrawWeatherLocked, the bolt builder and the fog shader settings.
// shortcut: no collision map (rain and snow stop at the ground, not on roofs), no splashes, ripples, wet ground, mist or
// lens drops; lightning has no discharge tree, sparks, upward streamers, braid strands or bloom; native stays opt-in
// until those are drawn.

namespace {

namespace nat_fx {

static void StepEmitterLocked(float dt) {
    EmitterState& e = g_emitter;
    if (dt <= 0.0f) return;
    size_t n = 0;
    for (auto& q : e.pts) {
        q.age += dt;
        if (q.age >= q.life) continue;
        q.vel.y += e.gravity * dt;
        q.pos = q.pos + q.vel * dt;
        if (e.collide && q.pos.y < 0.0f) { q.pos.y = 0.0f; q.vel.y = -q.vel.y * 0.35f; q.vel.x *= 0.8f; q.vel.z *= 0.8f; }
        e.pts[n++] = q;
    }
    e.pts.resize(n);
    e.spawnAcc += e.rate * dt;
    const float cosMax = std::cos(std::clamp(e.spread, 0.0f, 180.0f) * kDeg);
    while (e.spawnAcc >= 1.0f) {
        e.spawnAcc -= 1.0f;
        if (e.pts.size() >= 20000) continue;
        float ct = 1.0f - RandF(e.rng) * (1.0f - cosMax), st = std::sqrt(std::max(0.0f, 1.0f - ct * ct));
        float ph = RandF(e.rng) * 2.0f * kPi;
        Vec3 dir{st * std::cos(ph), ct, st * std::sin(ph)};
        float sp = e.speed * (0.8f + 0.4f * RandF(e.rng));
        float life = e.lifetime * (0.8f + 0.4f * RandF(e.rng));
        float back = RandF(e.rng) * dt;  // spread the spawn time over the step
        e.pts.push_back({e.pos + dir * (sp * back), dir * sp, back, life});
    }
}

// the weather shaders' integer hash (PCG over the float's bits) and value noise
static float WxHashF(float n) {
    uint32_t x;
    std::memcpy(&x, &n, 4);
    x = x * 747796405u + 2891336453u;
    x = ((x >> ((x >> 28u) + 4u)) ^ x) * 277803737u;
    x = (x >> 22u) ^ x;
    return (float)(x >> 8u) / 16777216.0f;
}
static float WxSmooth(float a, float b, float x) { float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f); return t * t * (3.0f - 2.0f * t); }
static float WxMod(float x, float y) { return x - y * std::floor(x / y); }
static float WxNoise(float px, float py) {
    float ix = std::floor(px), iy = std::floor(py), fx = px - ix, fy = py - iy;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    float a = WxHashF(ix * 57 + iy * 131), b = WxHashF((ix + 1) * 57 + iy * 131);
    float c = WxHashF(ix * 57 + (iy + 1) * 131), d = WxHashF((ix + 1) * 57 + (iy + 1) * 131);
    float ab = a + (b - a) * fx, cd = c + (d - c) * fx;
    return ab + (cd - ab) * fy;
}
// where a drop is horizontally at time t: wind plus gusts, wrapped around the camera
static void WxXZ(float rx, float rz, float t, Vec3 cam, float box, float wx, float wz, float& x, float& z) {
    float bx = rx * box, bz = rz * box;
    float gx = WxNoise(bx * 0.05f + t * 0.3f, bz * 0.05f) - 0.5f, gz = WxNoise(bx * 0.05f + 17.0f, bz * 0.05f + t * 0.3f) - 0.5f;
    float gust = 1.5f + 0.8f * std::sqrt(wx * wx + wz * wz);
    x = cam.x + (WxMod(bx + wx * t + gx * gust - cam.x, box) - box * 0.5f);
    z = cam.z + (WxMod(bz + wz * t + gz * gust - cam.z, box) - box * 0.5f);
}

static void Sprite(ModeBatch& b, Vec3 p, float cu, float cv, float r, float g, float bl, float a) {
    b.xyz.insert(b.xyz.end(), {p.x, p.y, p.z, cu, cv, r, g, bl, a});
}

#include "NativeLightning.inc"

// the scene clock (real time scaled by the Time object) and the Wind object's gusting wind
static double g_fxClock = 0.0;
static Vec3 GlobalWind(double now) {
    const WeatherState& w = g_weather;
    if (!w.wind) return {0, 0, 0};
    float a = w.windDir * kDeg;
    float g = 1.0f + w.windGust * (0.5f * (float)std::sin(now * 0.7) + 0.3f * (float)std::sin(now * 1.9 + 1.0) + 0.2f * (float)std::sin(now * 4.3 + 2.0));
    return Vec3{std::cos(a), 0.0f, std::sin(a)} * (w.windSpeed * std::max(g, 0.0f));
}
#include "NativeVfx.inc"

static void BuildFxLocked(ModeFrame& frame) {
    std::vector<ModeBatch>& out = frame.batches;
    // scene clock: real time scaled by the Time object
    static double last = NowSeconds();
    double& clock = g_fxClock;
    double real = NowSeconds();
    float dt = (float)std::clamp(real - last, 0.0, 0.2);
    last = real;
    float speed = !g_time.on ? 1.0f : g_time.paused ? 0.0f : g_time.reverse ? -g_time.scale : g_time.scale;
    clock += dt * speed;

    const Vec3 eye = g_nat.Eye();
    Vec3 R, U, F;
    g_nat.CameraBasis(R, U, F);
    const float tanH = std::tan(g_nat.fov * kDeg * 0.5f);
    const float aspect = (float)std::max(g_nat.width, 1) / (float)std::max(g_nat.height, 1);
    auto emit = [&](ModeBatch& m) { if (!m.xyz.empty()) out.push_back(std::move(m)); };
    auto sprites = [](int shape, bool additive) {
        ModeBatch m;
        m.sprite = shape;
        m.additive = additive;
        return m;
    };

    // ── rain and snow: a volume around the camera ──
    const WeatherState& w = g_weather;
    if (w.rain || w.snow || w.fog || w.lightning) {
        float t = (float)WxMod((float)std::fmod(clock, 3600.0), 3600.0f);
        float pix = (float)g_nat.height / std::max(2.0f * tanH, 1e-3f);
        NativeEntity* sunE = g_nat.Find("LightNode");
        Vec3 sun = HLIB::Engine::Core::Normalize(sunE ? sunE->pos : Vec3{0.4f, 0.8f, -0.5f});
        float sunI = std::clamp(g_nat.lightIntensity, 0.0f, 9.0f);
        float gws = 0, wdx = 1.0f, wdz = 0.4f;
        if (w.wind) {
            Vec3 gw = GlobalWind(clock);
            gws = HLIB::Engine::Core::Length(gw);
            if (gws > 1e-3f) { wdx = gw.x / gws; wdz = gw.z / gws; }
        }
        float cloudBase = g_nat.cloudHeight * 1000.0f, camY = eye.y;
        float fade = 1.0f - WxSmooth(cloudBase, cloudBase + 300.0f, camY);
        float H = std::clamp(60.0f + 0.3f * camY, 60.0f, 500.0f);
        float box = std::clamp(40.0f + 0.25f * camY, 40.0f, 260.0f);
        float lo = std::clamp(camY - H * 0.5f, 0.0f, std::max(cloudBase - H, 0.0f));
        float density = std::clamp((box / 40.0f) * (box / 40.0f) * (H / 60.0f), 1.0f, 6.0f);
        auto offScreen = [&](Vec3 p, float margin) {
            Vec3 v = p - eye;
            float z = HLIB::Engine::Core::Dot(v, F);
            return z < -margin || std::fabs(HLIB::Engine::Core::Dot(v, R)) > z * tanH * aspect + margin || std::fabs(HLIB::Engine::Core::Dot(v, U)) > z * tanH + margin;
        };
        auto haze = [&](float r, float g, float b, float a) {  // the view dims a little, like real weather
            if (a <= 0.002f) return;
            ModeBatch m;
            m.depth = false;
            m.screen = true;
            m.color[0] = r; m.color[1] = g; m.color[2] = b; m.color[3] = a;
            m.xyz = {-1, -1, 0, 3, -1, 0, -1, 3, 0};
            out.push_back(std::move(m));
        };
        const float corner[6][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, -1}, {1, 1}, {-1, 1}};

        if (w.fog && w.fogDensity > 0.0f) {
            ModeFog& fg = frame.fog;
            fg.on = true;
            float dn = std::clamp(w.fogDensity, 0.0f, 1.0f);
            fg.density = dn * dn * 0.15f + dn * 0.03f;
            fg.height = w.fogHeight; fg.noise = w.fogNoise; fg.time = t; fg.wind = w.fogWind + gws;
            fg.windDir[0] = wdx; fg.windDir[1] = wdz;
            fg.sun[0] = sun.x; fg.sun[1] = sun.y; fg.sun[2] = sun.z;
            float amb = 0.32f + 0.5f * std::min(sunI, 1.2f) * std::clamp(sun.y + 0.15f, 0.0f, 1.0f);
            fg.amb[0] = 0.74f * amb; fg.amb[1] = 0.78f * amb; fg.amb[2] = 0.84f * amb;
            fg.sunI = sunI; fg.scatter = w.fogScatter;
        }

        if (w.rain && fade > 0.01f) {
            haze(0.34f, 0.38f, 0.44f, 0.16f * std::clamp(w.rainI, 0.0f, 1.0f) * fade);
            int drops = (int)std::min(std::clamp(w.rainI, 0.0f, 1.0f) * 14000.0f * density, 40000.0f);
            float wind = w.rainWind + gws, wx = wind * wdx, wz = wind * wdz;
            float uLen = w.rainLen * std::clamp(1.0f + camY * 0.01f, 1.0f, 5.0f);
            Vec3 dir = HLIB::Engine::Core::Normalize(Vec3{wx, -std::max(w.rainSpeed, 1.0f), wz});
            ModeBatch m = sprites(1, false);
            for (int i = 0; i < drops; ++i) {
                float id = (float)i;
                float rx = WxHashF(id), ry = WxHashF(id + 17.3f), rz = WxHashF(id + 41.9f);
                float dmm = std::clamp(-std::log(1.0f - 0.999f * WxHashF(id + 3.7f)) * 0.9f, 0.35f, 5.0f);
                float vt = std::max((9.65f - 10.3f * std::exp(-0.6f * dmm)) * w.rainSpeed / 9.0f, 1.0f);
                float y = lo + H - WxMod(t * vt + ry * H, H);
                if (y <= 0.0f) continue;
                float x, z;
                WxXZ(rx, rz, t, eye, box, wx, wz, x, z);
                Vec3 head{x, y, z};
                if (offScreen(head, 2.0f + uLen * 1.5f)) continue;
                float len = uLen * (0.55f + 0.9f * WxHashF(id + 3.3f)) * std::clamp(vt / std::max(w.rainSpeed, 1.0f), 0.5f, 1.3f);
                Vec3 tail = head - dir * len;
                tail.y = std::max(tail.y, 0.0f);
                float flick = 0.4f + 0.6f * WxHashF(id + 9.9f);
                Vec3 p[2][2];
                float va[2], sunlit = 0;
                for (int a = 0; a < 2; ++a) {
                    Vec3 mid = a ? tail : head, view = mid - eye;
                    float d = HLIB::Engine::Core::Length(view);
                    Vec3 perp = HLIB::Engine::Core::Normalize(HLIB::Engine::Core::Cross(dir, view) + Vec3{1e-6f, 1e-6f, 1e-6f});
                    float hw = std::max(0.005f, d * 0.55f / pix);
                    p[a][0] = mid - perp * hw;
                    p[a][1] = mid + perp * hw;
                    sunlit = std::pow(std::max(HLIB::Engine::Core::Dot(view * (1.0f / std::max(d, 1e-3f)), sun), 0.0f), 4.0f);
                    float lit = 0.45f + 1.2f * sunlit * std::min(sunI, 1.5f);
                    va[a] = (1.0f - WxSmooth(box * 0.25f, box * 0.5f, d)) * WxSmooth(0.3f, 1.5f, d) * (0.3f + 0.7f * WxSmooth(1.5f, 5.0f, d)) *
                            (a ? 0.08f : 1.0f) * flick * lit * fade;
                }
                float k = sunlit * 0.6f, cr = 0.74f + (1.0f - 0.74f) * k, cg = 0.8f + (0.95f - 0.8f) * k, cb = 0.92f + (0.85f - 0.92f) * k;
                for (auto [a, s] : {std::pair{0, 0}, {0, 1}, {1, 1}, {0, 0}, {1, 1}, {1, 0}})
                    Sprite(m, p[a][s], s ? 1.0f : -1.0f, 0.0f, cr, cg, cb, w.rainAlpha * va[a]);
            }
            emit(m);
        }

        if (w.snow && fade > 0.01f) {
            haze(0.86f, 0.9f, 0.97f, 0.07f * std::clamp(w.snowI, 0.0f, 1.0f) * fade);
            int flakes = (int)std::min(std::clamp(w.snowI, 0.0f, 1.0f) * 30000.0f * density, 120000.0f);
            float wind = w.snowWind + gws, wx = wind * wdx, wz = wind * wdz;
            float turb = w.snowTurb + (w.wind ? w.windTurb : 0.0f);
            ModeBatch m = sprites(2, false);
            for (int i = 0; i < flakes; ++i) {
                float id = (float)i;
                float rx = WxHashF(id), ry = WxHashF(id + 17.3f), rz = WxHashF(id + 41.9f);
                float sz = 0.6f + 0.8f * WxHashF(id + 3.3f);
                float y = lo + H - WxMod(t * w.snowSpeed * (0.55f + 0.5f * sz) + ry * H, H);
                if (y <= 0.0f) continue;
                float x, z;
                WxXZ(rx, rz, t, eye, box, wx, wz, x, z);
                Vec3 p{x + turb * std::sin(t * 0.9f + id * 1.7f), y, z + turb * std::cos(t * 0.7f + id * 2.3f)};
                if (offScreen(p, 0.5f)) continue;
                float d = HLIB::Engine::Core::Length(p - eye);
                float size = std::clamp(w.snowSize * sz, d * 3.0f / pix, d * 14.0f / pix) * 0.5f;
                float a = (1.0f - WxSmooth(box * 0.3f, box * 0.5f, d)) * WxSmooth(0.3f, 1.2f, d) * fade * WxSmooth(0.0f, 0.15f, y);
                for (auto& c : corner) Sprite(m, p + (R * c[0] + U * c[1]) * size, c[0], c[1], 0.97f, 0.98f, 1.0f, a);
            }
            emit(m);
        }
    }

    if (w.lightning) LightningLocked(out, clock, speed, eye, F, R, U);
    VfxLocked(out, clock, speed, eye, R, U, F);
    GreasePencilLocked(out, eye, R, U, tanH);

    // ── particles: camera-facing discs, the emitter first, then the editor's particle systems ──
    const float cu[6][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, -1}, {1, 1}, {-1, 1}};
    EmitterState& em = g_emitter;
    if (em.enabled) {
        if (em.playing) StepEmitterLocked(std::min(dt, 0.05f));
        ModeBatch m = sprites(0, em.additive);
        for (const auto& q : em.pts) {
            float k = std::clamp(q.age / q.life, 0.0f, 1.0f), c[4];
            for (int i = 0; i < 4; ++i) c[i] = em.colStart[i] + (em.colEnd[i] - em.colStart[i]) * k;
            for (auto& v : cu) Sprite(m, q.pos + (R * v[0] + U * v[1]) * em.size, v[0], v[1], c[0], c[1], c[2], c[3]);
        }
        emit(m);
        ModeBatch mark;  // emitter marker: small octahedron outline
        mark.lines = true;
        mark.color[0] = 0.3f; mark.color[1] = 0.85f; mark.color[2] = 1.0f; mark.color[3] = 0.9f;
        const float s = 0.12f;
        Vec3 c = em.pos, X{s, 0, 0}, Y{0, s, 0}, Z{0, 0, s};
        Vec3 ring[4] = {c + X, c + Z, c - X, c - Z};
        auto seg = [&](Vec3 a, Vec3 b) { mark.xyz.insert(mark.xyz.end(), {a.x, a.y, a.z, b.x, b.y, b.z}); };
        for (int i = 0; i < 4; ++i) { seg(ring[i], ring[(i + 1) % 4]); seg(ring[i], c + Y); seg(ring[i], c - Y); }
        emit(mark);
    }
    for (const auto& [slot, cl] : em.clouds) {
        ModeBatch m = sprites(0, cl.additive);
        for (size_t i = 0; i + 7 < cl.data.size(); i += 8) {
            const float* q = &cl.data[i];
            for (auto& v : cu) Sprite(m, Vec3{q[0], q[1], q[2]} + (R * v[0] + U * v[1]) * q[3], v[0], v[1], q[4], q[5], q[6], q[7]);
        }
        emit(m);
    }
}

}  // namespace nat_fx

}  // namespace
