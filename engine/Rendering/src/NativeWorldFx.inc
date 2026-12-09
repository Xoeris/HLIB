// Weather, Storm, Tornado, VFX, World, Time, Particles, Grease Pencil & Material exports for native HRENDER.
// Included by NativeScene.cpp to achieve 100% HZ_VIEWPORT_EXPORTS coverage.

namespace {

namespace nat_fx {

struct StormState {
    bool on = false;
    int type = 0;
    float size = 12.0f, eye = 0.25f, intensity = 0.8f, spin = 1.0f, dark = 0.5f, x = 0.0f, z = 0.0f;
};
struct TornadoState {
    bool on = false, follow = false;
    float radius = 1.2f, height = 18.0f, speed = 2.0f, debris = 0.6f, intensity = 1.0f;
    float travel = 0.0f, power = 1.0f, cr = 0.55f, cg = 0.56f, cb = 0.58f, windX = 0.0f, windZ = 0.0f;
    float posX = 0.0f, posZ = 0.0f;
};
struct WeatherState {
    bool rain = false, rainReal = false, snow = false, lightning = false, wind = false, fog = false;
    float rainI = 0.5f, rainSpeed = 12.0f, rainWind = 0.2f, rainLen = 0.4f, rainAlpha = 0.5f;
    float snowI = 0.5f, snowSpeed = 2.0f, snowWind = 0.2f, snowSize = 0.04f, snowTurb = 0.3f;
    float ltRate = 0.3f, ltBright = 1.0f, ltRadius = 20.0f, ltGlow = 1.0f, ltOuter = 1.0f;
    int ltStyle = 0;
    float ltCol[3] = {0.8f, 0.88f, 1.0f};
    float windSpeed = 5.0f, windDir = 0.0f, windGust = 0.3f, windTurb = 0.2f;
    float fogDensity = 0.02f, fogHeight = 20.0f, fogNoise = 0.3f, fogWind = 1.0f, fogScatter = 0.5f;
};
struct TimeState {
    bool on = false, paused = false, reverse = false, loop = true;
    float scale = 1.0f, duration = 10.0f;
    std::vector<float> pts;
};
struct Particle {
    Vec3 pos{0, 0, 0}, vel{0, 0, 0};
    float age = 0, life = 1.0f;
};
struct Cloud {
    std::vector<float> data;  // 8 floats per particle: x y z size r g b a
    bool additive = false;
};
struct EmitterState {
    bool enabled = false, playing = false, additive = false, collide = true;
    float rate = 40.0f, speed = 3.0f, spread = 0.4f, gravity = -9.8f, lifetime = 2.0f, size = 0.15f;
    float colStart[4] = {1, 0.9f, 0.7f, 1}, colEnd[4] = {1, 0.2f, 0.0f, 0};
    Vec3 pos{0, 0.5f, 0};
    float spawnAcc = 0.0f;
    uint32_t rng = 1234567u;
    std::vector<Particle> pts;
    std::map<int, Cloud> clouds;
};
struct GPStroke { int id = 0; float col[4] = {0, 0, 0, 1}, thickness = 2; std::vector<Vec3> pts; };
struct VfxState {
    int kind = 1, mode = 1;
    std::string target;
    std::string source;     // Strand: the Player slot - where the power is thrown from (entity id / "@camera")
    bool aura = false;      // Strand: the Player wears a Surround aura of the same power while throwing it
    float col[3] = {0.55f, 0.75f, 1.0f};
    float intensity = 1, size = 1, speed = 1, rate = 12, innerGlow = 1, outerGlow = 1;
    bool playing = true;
    double manualStrike = -1e9;                       // last Strike Now / script strike (clock seconds)
    std::vector<std::pair<Vec3, double>> hist;        // target positions, newest last (Dynamic trails)
};
struct WorldTile {
    int kind = 0, seed = 0, count = 0, blend = 0;
    bool visible = true;
    float seaLevel = 0.0f;
    float params[16] = {};
};

static StormState g_storm;
static TornadoState g_tornado;
static WeatherState g_weather;
static TimeState g_time;
static EmitterState g_emitter;
static std::vector<GPStroke> g_gp;
static std::map<std::string, VfxState> g_vfx;
static double g_vfxClockNow = 0.0;  // the clock of the last drawn frame, for VfxStrike
static std::map<std::string, WorldTile> g_worlds;
static std::map<std::string, std::string> g_matSrc;
static std::map<std::string, std::string> g_matErr;

static float RandF(uint32_t& s) {
    s ^= s << 13; s ^= s >> 17; s ^= s << 5;
    return (s & 0xFFFFFFu) / 16777216.0f;
}

static void FillSkyStormTornadoLocked(float* out64) {
    NativeEntity* se = g_nat.Find("StormNode");
    bool stormOn = g_storm.on && se && !se->hidden;
    out64[36] = stormOn ? 1.0f : 0.0f;
    out64[37] = std::max(g_storm.size, 1.0f);
    out64[38] = g_storm.eye;
    out64[39] = g_storm.spin;
    out64[40] = g_storm.dark;
    out64[41] = g_storm.x + (se ? se->pos.x / 1000.0f : 0.0f);
    out64[42] = g_storm.z + (se ? se->pos.z / 1000.0f : 0.0f);
    NativeEntity* te = g_nat.Find("TornadoNode");
    if (g_tornado.on && te && !te->hidden) {
        out64[43] = te->pos.x + g_tornado.posX;
        out64[44] = te->pos.y;
        out64[45] = te->pos.z + g_tornado.posZ;
        out64[46] = g_tornado.radius;
        out64[47] = g_tornado.height;
        out64[48] = g_tornado.speed;
        out64[49] = g_tornado.intensity;
        out64[50] = 1.0f;
    }
}

}  // namespace nat_fx

}  // namespace

extern "C" {

// ── Materials ──
HR_API int HR_Vp_SetEntityMaterial(const char* id, const char* glsl) {
    VP_LOCK;
    if (!id || !*id) return 0;
    if (!glsl || !*glsl) { nat_fx::g_matSrc.erase(id); nat_fx::g_matErr.erase(id); return 1; }
    nat_fx::g_matSrc[id] = glsl;
    nat_fx::g_matErr[id] = "";
    return 1;
}

HR_API int HR_Vp_GetMaterialStatus(const char* id, char* errBuf, int errLen) {
    VP_LOCK;
    if (!id || !*id) return 0;
    auto it = nat_fx::g_matErr.find(id);
    if (it == nat_fx::g_matErr.end()) { CopyOut("", errBuf, errLen); return 0; }
    CopyOut(it->second, errBuf, errLen);
    return it->second.empty() ? 1 : -1;
}

// ── Weather, Lightning, Wind, Storm, Tornado, Time ──
HR_API void HR_Vp_SetWeather(int rain, float rainI, float rainSpeed, float rainWind, float rainLen, float rainAlpha, int rainReal,
                             int snow, float snowI, float snowSpeed, float snowWind, float snowSize, float snowTurb,
                             int lightning, float ltRate, float ltBright, float ltRadius) {
    VP_LOCK;
    auto& w = nat_fx::g_weather;
    w.rain = rain != 0; w.rainI = rainI; w.rainSpeed = rainSpeed; w.rainWind = rainWind;
    w.rainLen = rainLen; w.rainAlpha = rainAlpha; w.rainReal = rainReal != 0;
    w.snow = snow != 0; w.snowI = snowI; w.snowSpeed = snowSpeed; w.snowWind = snowWind;
    w.snowSize = snowSize; w.snowTurb = snowTurb;
    w.lightning = lightning != 0; w.ltRate = ltRate; w.ltBright = ltBright; w.ltRadius = ltRadius;
}
HR_API void HR_Vp_SetLightningStyle(int style) { VP_LOCK; nat_fx::g_weather.ltStyle = style; }
HR_API void HR_Vp_SetLightningGlow(float glow, float outer) { VP_LOCK; nat_fx::g_weather.ltGlow = glow; nat_fx::g_weather.ltOuter = outer; }
HR_API void HR_Vp_SetLightningColor(float r, float g, float b) {
    VP_LOCK;
    nat_fx::g_weather.ltCol[0] = r; nat_fx::g_weather.ltCol[1] = g; nat_fx::g_weather.ltCol[2] = b;
}
HR_API void HR_Vp_SetWeatherWind(int on, float speed, float dirDeg, float gust, float turb) {
    VP_LOCK;
    auto& w = nat_fx::g_weather;
    w.wind = on != 0; w.windSpeed = speed; w.windDir = dirDeg; w.windGust = gust; w.windTurb = turb;
}
HR_API void HR_Vp_SetWeatherFog(int on, float density, float height, float noise, float wind, float scatter) {
    VP_LOCK;
    auto& w = nat_fx::g_weather;
    w.fog = on != 0; w.fogDensity = density; w.fogHeight = height; w.fogNoise = noise; w.fogWind = wind; w.fogScatter = scatter;
}
HR_API void HR_Vp_SetTornado(int on, float radius, float height, float speed, float debris, float intensity) {
    VP_LOCK;
    auto& t = nat_fx::g_tornado;
    t.on = on != 0; t.radius = radius; t.height = height; t.speed = speed; t.debris = debris; t.intensity = intensity;
}
HR_API void HR_Vp_SetTornadoExt(int follow, float travel, float power, float cr, float cg, float cb, float windX, float windZ) {
    VP_LOCK;
    auto& t = nat_fx::g_tornado;
    t.follow = follow != 0; t.travel = travel; t.power = power; t.cr = cr; t.cg = cg; t.cb = cb; t.windX = windX; t.windZ = windZ;
}
HR_API void HR_Vp_ResetTornado() {
    VP_LOCK;
    nat_fx::g_tornado.posX = 0.0f; nat_fx::g_tornado.posZ = 0.0f;
}
HR_API void HR_Vp_SetStorm(int on, int type, float size, float eye, float intensity, float spin, float dark, float x, float z) {
    VP_LOCK;
    auto& s = nat_fx::g_storm;
    s.on = on != 0; s.type = type; s.size = size; s.eye = eye; s.intensity = intensity;
    s.spin = spin; s.dark = dark; s.x = x; s.z = z;
}
HR_API void HR_Vp_SetTime(int on, float scale, int paused, int reverse, int loop, float duration, const float* pts, int n) {
    VP_LOCK;
    auto& t = nat_fx::g_time;
    t.on = on != 0; t.scale = std::clamp(scale, 0.0f, 100.0f); t.paused = paused != 0;
    t.reverse = reverse != 0; t.loop = loop != 0; t.duration = std::max(0.01f, duration);
    if (pts && n > 0) t.pts.assign(pts, pts + (size_t)n * 2); else t.pts.clear();
}

// ── VFX & World ──
HR_API void HR_Vp_SetVfx(const char* id, int kind, int mode, const char* target, float r, float g, float b, float intensity,
                         float size, float speed, float rate, int playing, const char* source, int aura, float innerGlow, float outerGlow) {
    VP_LOCK;
    if (!id || !*id) return;
    NativeEntity* e = g_nat.Find(id);
    if (!e) {
        NativeEntity n;
        n.id = id;
        n.pos = {0, 1, 0};
        n.handle = g_nat.scene.Create(id);
        g_nat.scene.Add<HLIB::Engine::Components::EntityId>(n.handle, {id});
        g_nat.scene.Add<HLIB::Engine::Components::Transform>(n.handle, {n.pos, {}, {1, 1, 1}});
        AppendSphere(n.positions, n.faces, 0.15f, 10);
        n.drawData = BuildDrawData(n.positions, n.faces);
        g_nat.entities.push_back(std::move(n));
        e = &g_nat.entities.back();
    }
    auto fin = [](float x, float lo, float hi, float def) { return std::isfinite(x) ? std::clamp(x, lo, hi) : def; };
    e->emissive = true;
    nat_fx::VfxState& v = nat_fx::g_vfx[id];
    v.kind = std::clamp(kind, 1, 4);
    e->iconKind = kind >= 5 ? 14 + kind : 9 + v.kind;
    v.mode = std::clamp(mode, 0, 4);
    v.target = target ? target : "";
    v.source = source ? source : "";
    v.aura = aura != 0;
    v.col[0] = fin(r, 0, 1, 1); v.col[1] = fin(g, 0, 1, 1); v.col[2] = fin(b, 0, 1, 1);
    v.intensity = fin(intensity, 0, 3, 1); v.size = fin(size, 0.05f, 10, 1); v.speed = fin(speed, 0.05f, 6, 1); v.rate = fin(rate, 0, 240, 12);
    v.innerGlow = fin(innerGlow, 0, 3, 1); v.outerGlow = fin(outerGlow, 0, 3, 1);
    v.playing = playing != 0;
    float bright = std::max({v.col[0], v.col[1], v.col[2], 0.001f});
    e->color[0] = v.col[0] / bright; e->color[1] = v.col[1] / bright; e->color[2] = v.col[2] / bright;
}
HR_API void HR_Vp_VfxStrike(const char* id) {
    VP_LOCK;
    auto it = nat_fx::g_vfx.find(id ? id : "");
    if (it != nat_fx::g_vfx.end()) it->second.manualStrike = nat_fx::g_vfxClockNow;
}

HR_API void HR_Vp_SetWorld(const char* id, int kind, int seed, int count, int blend, int visible, const float* params) {
    VP_LOCK;
    if (!id || !*id) return;
    auto& w = nat_fx::g_worlds[id];
    w.kind = kind; w.seed = seed; w.count = count; w.blend = blend; w.visible = visible != 0;
    if (params) std::memcpy(w.params, params, sizeof(w.params));
    NativeEntity* e = g_nat.Find(id);
    if (!e) {
        NativeEntity n;
        n.id = id;
        n.handle = g_nat.scene.Create(id);
        g_nat.scene.Add<HLIB::Engine::Components::EntityId>(n.handle, {id});
        g_nat.scene.Add<HLIB::Engine::Components::Transform>(n.handle, {n.pos, {}, {1, 1, 1}});
        g_nat.entities.push_back(std::move(n));
        e = &g_nat.entities.back();
    }
    e->hidden = !w.visible;
    e->iconKind = 18 + std::clamp(kind, 1, 3);
}

// ── Particles ──
HR_API void HR_Vp_SetEmitterParams(float rate, float speed, float spread, float gravity, float lifetime, float size,
                                   const float* colorStart, const float* colorEnd, int additive, int collide) {
    VP_LOCK;
    auto& em = nat_fx::g_emitter;
    em.rate = std::max(0.0f, rate); em.speed = speed; em.spread = spread; em.gravity = gravity;
    em.lifetime = std::max(0.05f, lifetime); em.size = std::max(0.005f, size);
    if (colorStart) std::memcpy(em.colStart, colorStart, 16);
    if (colorEnd) std::memcpy(em.colEnd, colorEnd, 16);
    em.additive = additive != 0; em.collide = collide != 0;
}
HR_API void HR_Vp_SetEmitterPosition(float x, float y, float z) { VP_LOCK; nat_fx::g_emitter.pos = {x, y, z}; }
HR_API void HR_Vp_SetEmitterState(int enabled, int playing) {
    VP_LOCK;
    nat_fx::g_emitter.enabled = enabled != 0;
    nat_fx::g_emitter.playing = playing != 0;
}
HR_API void HR_Vp_ResetParticles() { VP_LOCK; nat_fx::g_emitter.pts.clear(); nat_fx::g_emitter.spawnAcc = 0.0f; }
HR_API int HR_Vp_GetParticleStats(float* minXYZ, float* maxXYZ) {
    VP_LOCK;
    int n = (int)nat_fx::g_emitter.pts.size();
    if (n > 0 && (minXYZ || maxXYZ)) {
        Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
        for (const auto& p : nat_fx::g_emitter.pts) {
            lo = {std::min(lo.x, p.pos.x), std::min(lo.y, p.pos.y), std::min(lo.z, p.pos.z)};
            hi = {std::max(hi.x, p.pos.x), std::max(hi.y, p.pos.y), std::max(hi.z, p.pos.z)};
        }
        if (minXYZ) { minXYZ[0] = lo.x; minXYZ[1] = lo.y; minXYZ[2] = lo.z; }
        if (maxXYZ) { maxXYZ[0] = hi.x; maxXYZ[1] = hi.y; maxXYZ[2] = hi.z; }
    }
    return n;
}
HR_API void HR_Vp_SetParticleCloud(int slot, const float* data, int count, int additive) {
    VP_LOCK;
    if (!data || count <= 0) { nat_fx::g_emitter.clouds.erase(slot); return; }
    nat_fx::g_emitter.clouds[slot] = {{data, data + (size_t)count * 8}, additive != 0};
}

// ── Grease Pencil ──
// Mouse (pixels) -> point on a drawing plane. plane: 0 view (through the orbit centre, facing the camera),
// 1 floor (Y = 0), 2 front (Z = 0), 3 side (X = 0). Returns 0 when the ray misses the plane.
HR_API int HR_Vp_GPPoint(float x, float y, int plane, float* out3) {
    VP_LOCK;
    Vec3 o, d;
    RayLocked(x, y, o, d);
    Vec3 n, p0{0, 0, 0};
    switch (plane) {
        case 1: n = {0, 1, 0}; break;
        case 2: n = {0, 0, 1}; break;
        case 3: n = {1, 0, 0}; break;
        default: { Vec3 r, u, f; g_nat.CameraBasis(r, u, f); n = f; p0 = g_nat.target; break; }
    }
    float den = HLIB::Engine::Core::Dot(d, n);
    if (std::fabs(den) < 1e-6f) return 0;
    float t = HLIB::Engine::Core::Dot(p0 - o, n) / den;
    if (t <= 0.0f) return 0;
    Vec3 p = o + d * t;
    if (out3) { out3[0] = p.x; out3[1] = p.y; out3[2] = p.z; }
    return 1;
}
// The id of the stroke passing within `radius` pixels of the mouse (topmost-drawn wins), or -1.
HR_API int HR_Vp_GPHit(float x, float y, float radius) {
    VP_LOCK;
    int best = -1;
    float bd = radius;
    for (const auto& s : nat_fx::g_gp) {
        if (s.id < 0) continue;  // onion-skin ghosts can't be erased
        float px = 0, py = 0;
        bool prev = false;
        for (const auto& p : s.pts) {
            float sx = 0, sy = 0;
            if (!ProjectLocked(p, sx, sy)) { prev = false; continue; }
            float d = std::sqrt((sx - x) * (sx - x) + (sy - y) * (sy - y));
            if (prev) d = std::min(d, DistToSegment(x, y, px, py, sx, sy));
            if (d < bd) { bd = d; best = s.id; }
            px = sx; py = sy; prev = true;
        }
    }
    return best;
}
// data: for each stroke [id, r, g, b, a, thickness(px), n, x0 y0 z0 ...]; count = number of floats
HR_API void HR_Vp_SetGPStrokes(const float* data, int count) {
    VP_LOCK;
    nat_fx::g_gp.clear();
    int i = 0;
    while (data && i + 7 <= count) {
        nat_fx::GPStroke s;
        s.id = (int)data[i];
        for (int k = 0; k < 4; ++k) s.col[k] = data[i + 1 + k];
        s.thickness = data[i + 5];
        int n = (int)data[i + 6];
        i += 7;
        if (n < 0 || n > (count - i) / 3) break;
        for (int k = 0; k < n; ++k) s.pts.push_back({data[i + k * 3], data[i + k * 3 + 1], data[i + k * 3 + 2]});
        i += n * 3;
        nat_fx::g_gp.push_back(std::move(s));
    }
}

// ── Game physics queries (water, tornado, time speed) ──
HR_API int HR_Vp_QueryWater(float x, float z, float* surfaceY) {
    (void)x; (void)z;
    VP_LOCK;
    for (const auto& kv : nat_fx::g_worlds) {
        if (kv.second.kind == 1 && kv.second.visible) {
            if (surfaceY) *surfaceY = kv.second.seaLevel;
            return 1;
        }
    }
    return 0;
}
HR_API int HR_Vp_GetTornado(float* out8) {
    VP_LOCK;
    if (!nat_fx::g_tornado.on) return 0;
    NativeEntity* te = g_nat.Find("TornadoNode");
    if (out8) {
        out8[0] = (te ? te->pos.x : 0.0f) + nat_fx::g_tornado.posX;
        out8[1] = te ? te->pos.y : 0.0f;
        out8[2] = (te ? te->pos.z : 0.0f) + nat_fx::g_tornado.posZ;
        out8[3] = nat_fx::g_tornado.radius;
        out8[4] = nat_fx::g_tornado.height;
        out8[5] = nat_fx::g_tornado.speed;
        out8[6] = nat_fx::g_tornado.power;
        out8[7] = nat_fx::g_tornado.intensity;
    }
    return 1;
}
HR_API float HR_Vp_GetTimeSpeed() {
    VP_LOCK;
    if (!nat_fx::g_time.on) return 1.0f;
    if (nat_fx::g_time.paused) return 0.0f;
    return nat_fx::g_time.reverse ? -nat_fx::g_time.scale : nat_fx::g_time.scale;
}

}  // extern "C"
