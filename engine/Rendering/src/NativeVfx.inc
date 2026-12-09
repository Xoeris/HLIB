// VFX objects and Grease Pencil strokes (included by NativeFxOverlay.inc inside namespace nat_fx). Ports
// viewport_vfx.inc (targets, particles, lightning arcs, glows) and DrawGPLocked of viewport_gpencil.inc.
// shortcut: VFX lightning has no screen-space bloom, and neither effect is composited into the F12 render yet.

#include "NativeVfxShader.inc"

static bool VfxTargetLocked(const VfxState& v, const NativeEntity* self, Vec3& center, float& radius, float& height, float& base) {
    if (v.mode == 3 || v.target.empty()) {  // Statical (or no target yet): where the VFX object stands
        if (!self) return false;
        center = self->pos; radius = 0.5f; height = 1.0f; base = self->pos.y;
        return true;
    }
    if (v.target == "@camera") {  // the player's view: just in front of and below the eye
        Vec3 r, u, f;
        g_nat.CameraBasis(r, u, f);
        center = g_nat.Eye() + f * 1.4f - u * 0.35f; radius = 0.35f; height = 0.7f; base = center.y - 0.35f;
        return true;
    }
    const NativeEntity* e = g_nat.Find(v.target);
    if (!e || e->hidden) return false;
    Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (size_t i = 0; i + 7 < e->drawData.size(); i += 8) {
        lo = {std::min(lo.x, e->drawData[i]), std::min(lo.y, e->drawData[i + 1]), std::min(lo.z, e->drawData[i + 2])};
        hi = {std::max(hi.x, e->drawData[i]), std::max(hi.y, e->drawData[i + 1]), std::max(hi.z, e->drawData[i + 2])};
    }
    if (lo.x > hi.x) { lo = {-0.5f, -0.5f, -0.5f}; hi = {0.5f, 0.5f, 0.5f}; }
    const Mat4 M = ModelMat(e->pos, e->rot, e->scl);
    Vec3 wl{1e30f, 1e30f, 1e30f}, wh{-1e30f, -1e30f, -1e30f};
    for (int k = 0; k < 8; ++k) {
        Vec3 q = M.TransformPoint({k & 1 ? hi.x : lo.x, k & 2 ? hi.y : lo.y, k & 4 ? hi.z : lo.z});
        wl = {std::min(wl.x, q.x), std::min(wl.y, q.y), std::min(wl.z, q.z)};
        wh = {std::max(wh.x, q.x), std::max(wh.y, q.y), std::max(wh.z, q.z)};
    }
    center = (wl + wh) * 0.5f;
    radius = std::max(0.5f * std::max(wh.x - wl.x, wh.z - wl.z), 0.15f);
    height = std::max(wh.y - wl.y, 0.2f);
    base = wl.y;
    return true;
}

static void Glow(std::vector<ModeBatch>& out, Vec3 c, Vec3 camR, Vec3 camU, float size, float r, float g, float b, float a, bool depth) {
    ModeBatch m;
    m.sprite = 4; m.additive = true; m.depth = depth;
    const float corner[6][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, -1}, {1, 1}, {-1, 1}};
    for (auto& v : corner) Sprite(m, c + (camR * v[0] + camU * v[1]) * size, v[0], v[1], r, g, b, a);
    out.push_back(std::move(m));
}

static void VfxJag(std::vector<Vec3>& out, Vec3 a, Vec3 b, float disp, int depth, WxRng& rng, float decay = 0.92f) {
    if (depth == 0) { out.push_back(b); return; }
    Vec3 m = (a + b) * 0.5f, d = b - a;
    float L = HLIB::Engine::Core::Length(d);
    float x = rng.U() - 0.5f, y = rng.U() - 0.5f, z = rng.U() - 0.5f;
    Vec3 rnd{x, y, z};
    m = m + (rnd - d * (HLIB::Engine::Core::Dot(rnd, d) / std::max(L * L, 1e-6f))) * (L * disp);  // sideways only
    VfxJag(out, a, m, disp * decay, depth - 1, rng, decay);
    VfxJag(out, m, b, disp * decay, depth - 1, rng, decay);
}

static Vec3 Rand3(WxRng& rng) {  // centred on zero, drawn x, y, z in that order
    float x = rng.U() - 0.5f, y = rng.U() - 0.5f, z = rng.U() - 0.5f;
    return {x, y, z};
}

static void VfxLightningLocked(std::vector<ModeBatch>& out, const VfxState& v, Vec3 eye, Vec3 camR, Vec3 camU, Vec3 C, float R, float H, float base,
                               double now, float speedK, float strikeAge, Vec3 src) {
    WxRng rng((unsigned long long)(std::floor(now * 16.0 * std::max(v.speed, 0.1f))) * 2654435761ull + std::hash<std::string>{}(v.target) + v.mode * 97);
    float I = std::clamp(v.intensity, 0.0f, 3.0f), S = std::max(v.size, 0.1f);
    const float lk = speedK;
    const float r = v.col[0], g = v.col[1], b = v.col[2];
    const float oG = std::clamp(v.outerGlow, 0.0f, 3.0f), iG = std::clamp(v.innerGlow, 0.0f, 3.0f);
    auto gw = [](float k) { return 0.4f + 0.6f * std::sqrt(k); };
    // the two widest legacy layers belong to its screen-space bloom; these are the inner glow, tight glow, body and core
    const WxLayer layers[4] = {{1.3f * S * gw(iG), 5.0f, 0.8f + r * 0.15f, 0.88f + g * 0.1f, 1.0f, 0.5f * iG},
                               {0.55f * S * gw(iG), 4.5f, 0.7f + r * 0.2f, 0.82f + g * 0.15f, 1.0f, std::min(0.85f * iG, 1.0f)},
                               {0.19f * S, 4.0f, 0.9f + r * 0.1f, 0.92f + g * 0.08f, 1.0f, 1.0f},
                               {0.07f * S, 3.0f, 1.0f, 1.0f, 1.0f, 1.0f}};
    struct Path { std::vector<Vec3> p; std::vector<float> w, br; };
    std::vector<Path> paths;
    auto arc = [&](Vec3 a, Vec3 e, float disp, int depth, WxRng& g2, float width, float bright) {
        Path p;
        p.p = {a};
        VfxJag(p.p, a, e, disp, depth, g2);
        for (Vec3& q : p.p) q.y = std::max(q.y, 0.03f);  // the ground is solid
        for (size_t i = 0; i < p.p.size(); ++i) {
            float t = p.p.size() > 1 ? (float)i / (p.p.size() - 1) : 0;
            p.w.push_back(width * (1.0f - 0.55f * t));
            p.br.push_back(bright * (0.75f + 0.25f * std::sin(t * 9.0f + g2.U() * 6.0f)));
        }
        paths.push_back(std::move(p));
    };
    float flick = 0.75f + 0.25f * rng.U();
    float alpha = 0.0f, glowSize = 0.0f;
    Vec3 glowAt = C;
    if (v.mode == 0 || v.mode == 4) {  // Strike: a bolt from the sky onto the target; Strand: from the Player into the target
        const float summon = 0.3f;
        const bool summoned = v.mode == 0 && !v.source.empty();
        if (summoned && strikeAge >= 0.0f && strikeAge < summon + 0.1f) {  // the hand's arc up into the clouds
            WxRng srng((unsigned long long)(v.manualStrike * 1000.0) + 7919ull + (unsigned long long)std::floor(now * 16.0));
            float k = std::clamp(strikeAge / summon, 0.0f, 1.0f);
            float sx = (srng.U() - 0.5f) * 6.0f, sz = (srng.U() - 0.5f) * 6.0f;
            arc(src, src + Vec3{sx, 40.0f * (0.3f + 0.7f * k), sz}, 0.22f, 6, srng, 1.0f, 1.2f);
            glowAt = src; glowSize = 0.6f * S;
            alpha = std::min(1.0f, I);
        }
        if (summoned) strikeAge -= summon;
        if ((strikeAge < 0.0f || strikeAge > 1.1f) && alpha <= 0.0f) return;
        const bool strand = v.mode == 4;
        Vec3 hit = strand ? C : Vec3{C.x, base + H, C.z};
        hit.y = std::max(hit.y, 0.05f);
        src.y = std::max(src.y, 0.05f);
        WxRng brng((unsigned long long)(v.manualStrike * 1000.0) + std::hash<std::string>{}(v.target) + (unsigned long long)std::floor((now - strikeAge) * 10.0));
        Vec3 top = src;
        if (!strand) { float tx = (brng.U() - 0.5f) * 14.0f, ty = 45.0f + 15.0f * brng.U(), tz = (brng.U() - 0.5f) * 14.0f; top = hit + Vec3{tx, ty, tz}; }
        float env = strikeAge < 0.0f || strikeAge > 1.1f ? 0.0f : std::exp(-strikeAge * 7.0f * lk);
        if (strikeAge > 0.12f && strikeAge <= 1.1f) env = std::max(env, 0.7f * std::exp(-(strikeAge - 0.12f) * 9.0f * lk));
        if (env > 0.02f) {
            Path main;
            main.p = {top};
            VfxJag(main.p, top, hit, strand ? 0.18f : 0.32f, 7, brng, 0.62f);
            for (Vec3& q : main.p) q.y = std::max(q.y, 0.03f);
            main.w.assign(main.p.size(), 1.6f);
            main.br.assign(main.p.size(), 1.4f);
            const std::vector<Vec3> mp = main.p;
            paths.push_back(std::move(main));
            for (int k = 0; k < 3; ++k) {  // branches peeling off the upper part
                size_t i = (size_t)(brng.U() * mp.size() * 0.6f);
                Vec3 a = mp[std::min(i, mp.size() - 1)], e;
                if (strand) {
                    float bl = HLIB::Engine::Core::Length(hit - top) * (0.15f + 0.15f * brng.U());
                    float jx = brng.S(), jy = brng.S(), jz = brng.S();
                    e = a + HLIB::Engine::Core::Normalize(hit - a + Vec3{jx, jy, jz} * (HLIB::Engine::Core::Length(hit - a) * 0.6f)) * bl;
                } else {
                    float ex = (brng.U() - 0.5f) * 16.0f, ey = -(6.0f + 10.0f * brng.U()), ez = (brng.U() - 0.5f) * 16.0f;
                    e = a + Vec3{ex, ey, ez};
                }
                arc(a, e, 0.35f, 5, brng, 0.8f, 0.8f);
            }
        }
        if (strikeAge >= 0.0f && strikeAge < 1.0f)  // the target crackles once hit
            for (int k = 0; k < 4; ++k) {
                Vec3 o1 = Rand3(rng), o2 = Rand3(rng);
                arc(C + Vec3{o1.x * 2 * R, o1.y * H, o1.z * 2 * R}, C + Vec3{o2.x * 2 * R, o2.y * H, o2.z * 2 * R}, 0.3f, 4, rng, 0.45f, 0.9f);
            }
        if (strikeAge >= 0.0f) {
            alpha = std::max(alpha, std::min(1.0f, I) * std::max(env, strikeAge < 1.0f ? 0.5f * std::max(1.0f - strikeAge * lk, 0.0f) : 0.0f) * flick);
            glowAt = hit; glowSize = (strand ? 1.2f + 2.5f * env : 2.5f + 4.0f * env) * S;
        }
        if (strand && env > 0.05f) Glow(out, src, camR, camU, 0.35f * S, 0.8f + 0.2f * r, 0.8f + 0.2f * g, 1.0f, std::min(1.0f, env * I), false);
    } else {
        const int n = 3 + (int)(4.0f * I);
        if (!v.source.empty())  // channelled by the Player: arcs from the hand into the target
            for (int k = 0; k < 2 + (int)I; ++k) {
                Vec3 o = Rand3(rng);
                arc(src, C + Vec3{o.x * R, o.y * H * 0.6f, o.z * R}, 0.2f, 6, rng, 0.7f, 1.1f);
            }
        auto onBody = [&](Vec3 c) {
            Vec3 dir = HLIB::Engine::Core::Normalize(Rand3(rng));
            return c + Vec3{dir.x * R, dir.y * H * 0.5f, dir.z * R} * (0.9f + 0.2f * rng.U());
        };
        for (int k = 0; k < n; ++k) {
            Vec3 a, e;
            if (v.mode == 3) {  // tesla point: arcs lashing out to the ground and the air around it
                a = C;
                float ang = rng.U() * 6.2832f, rr = (1.0f + 2.5f * rng.U()) * S;
                if (rng.U() < 0.6f) e = {C.x + std::cos(ang) * rr, base, C.z + std::sin(ang) * rr};
                else { float x = rng.U() - 0.5f, y = rng.U() * 0.8f, z = rng.U() - 0.5f; e = C + HLIB::Engine::Core::Normalize(Vec3{x, y, z}) * rr; }
                arc(a, e, 0.3f, 5, rng, 0.7f, 1.0f);
                continue;
            }
            a = onBody(C);
            if (rng.U() < 0.3f) e = a + HLIB::Engine::Core::Normalize(a - C + Vec3{0, 0.3f, 0}) * (R * (0.8f + rng.U()) * S);
            else e = onBody(C);
            arc(a, e, 0.28f, 4, rng, 0.45f, 0.95f);
        }
        if (v.mode == 2 && v.hist.size() > 2)  // Dynamic: a crackling wake between recent positions
            for (size_t i = v.hist.size() - 1; i > 0 && i + 6 > v.hist.size(); --i)
                arc(v.hist[i].first, v.hist[i - 1].first, 0.35f, 3, rng, 0.35f, 0.7f * (float)(i + 6 - v.hist.size()) / 6.0f);
        alpha = std::min(1.0f, I) * flick;
        glowAt = C; glowSize = (v.mode == 3 ? 1.2f : R * 1.4f) * S * (0.8f + 0.4f * rng.U());
    }
    if (alpha <= 0.01f) return;
    const float ribMax = v.mode == 0 || v.mode == 4 ? 1.0e9f : 15.0f;
    for (int li = 0; li < 4; ++li) {
        ModeBatch m;
        m.sprite = 3; m.additive = li >= 2;
        for (const Path& p : paths) Ribbon(m, p.p, p.w, p.br, eye, layers[li], std::min(1.0f, layers[li].a * alpha), ribMax);
        if (!m.xyz.empty()) out.push_back(std::move(m));
    }
    if (glowSize > 0) Glow(out, glowAt, camR, camU, glowSize, r, g, b, std::min(0.5f, 0.35f * alpha * I * std::min(oG, 1.5f)), false);
}

// the particles of one VFX layer, built by the transliterated vertex shader
static void VfxParticles(std::vector<ModeBatch>& out, const vfxsl::Program& prog, int particles, bool additive) {
    ModeBatch byShape[3];
    for (int i = 0; i < 3; ++i) { byShape[i].sprite = i == 0 ? 5 : i == 1 ? 7 : 6; byShape[i].additive = additive; }
    for (int vid = 0; vid < particles * 6; ++vid) {
        vfxsl::Out o;
        if (!prog.Vertex(vid, o)) continue;
        Sprite(byShape[o.shape], {o.pos.x, o.pos.y, o.pos.z}, o.uv.x, o.uv.y, o.col[0], o.col[1], o.col[2], o.col[3]);
    }
    for (auto& m : byShape) if (!m.xyz.empty()) out.push_back(std::move(m));
}

static void VfxLocked(std::vector<ModeBatch>& out, double now, float timeSpeed, Vec3 eye, Vec3 camR, Vec3 camU, Vec3) {
    g_vfxClockNow = now;
    const float t = (float)std::fmod(now, 3600.0);
    const float lk = 1.0f / std::sqrt(std::clamp(std::fabs(timeSpeed), 0.05f, 1.0f));  // faster glow fall-off in slow motion
    auto V = [](Vec3 a) { return vfxsl::vec3(a.x, a.y, a.z); };
    for (auto it = g_vfx.begin(); it != g_vfx.end();) {
        const NativeEntity* self = g_nat.Find(it->first);
        if (!self) { it = g_vfx.erase(it); continue; }  // the object was deleted
        VfxState& v = it->second;
        ++it;
        if (self->hidden || !v.playing) continue;
        Vec3 C; float R, H, base;
        if (!VfxTargetLocked(v, self, C, R, H, base)) continue;
        if (v.hist.empty() || HLIB::Engine::Core::Length(v.hist.back().first - C) > 0.02f || now - v.hist.back().second > 0.1) v.hist.push_back({C, now});
        while (v.hist.size() > 16 || (!v.hist.empty() && now - v.hist.front().second > 1.6)) v.hist.erase(v.hist.begin());
        float strikeAge = -1.0f;  // the latest strike, automatic (Rate / minute) or fired by hand
        if (v.mode == 0 || v.mode == 4) {
            double last = v.manualStrike;
            if (v.rate > 0.01f) { double period = 60.0 / v.rate; last = std::max(last, std::floor(now / period) * period); }
            strikeAge = (float)(now - last);
        }
        Vec3 src = C + Vec3{0, 30.0f, 0};
        float travel = 0.0f;
        const bool channel = v.mode >= 1 && v.mode <= 3 && !v.source.empty(), summoned = v.mode == 0 && !v.source.empty();
        if (v.mode == 4 || channel || summoned) {
            if (v.source == "@camera" || v.source.empty()) src = eye + camR * 0.35f - camU * 0.3f + HLIB::Engine::Core::Normalize(C - eye + Vec3{0, 1e-4f, 0}) * 0.6f;
            else {
                VfxState probe; probe.mode = 1; probe.target = v.source;
                Vec3 sc; float sr, sh, sb;
                if (VfxTargetLocked(probe, self, sc, sr, sh, sb)) src = sc + HLIB::Engine::Core::Normalize(C - sc + Vec3{0, 1e-4f, 0}) * sr;
            }
            if (v.kind != 1 && v.mode == 4) travel = std::clamp(HLIB::Engine::Core::Length(C - src) / (30.0f * std::max(v.speed, 0.05f)), 0.12f, 1.5f);
            if (summoned) travel = v.kind == 1 ? 0.3f : 0.45f / std::max(v.speed, 0.05f);
        }
        const Vec3 throwEnd = summoned ? src + Vec3{0, 25.0f, 0} : C;
        if (v.kind == 1) VfxLightningLocked(out, v, eye, camR, camU, C, R, H, base, now, lk, strikeAge, src);

        vfxsl::Program p;
        p.uCam = V(eye); p.uCamR = V(camR); p.uCamU = V(camU); p.uTime = t; p.uSpeed = std::max(v.speed, 0.05f); p.uSize = std::max(v.size, 0.05f);
        p.uIntensity = v.intensity; p.uRadius = R; p.uHeight = H; p.uBase = base; p.uAge = strikeAge; p.uTravel = travel;
        p.uSrc = V(src); p.uThrowEnd = V(throwEnd); p.uKind = v.kind; p.uMode = v.mode; p.uCenter = V(C); p.uColor = {v.col[0], v.col[1], v.col[2]};
        const Mat4 Rm = ModelMat({0, 0, 0}, self->rot, {1, 1, 1});
        p.uFwd = V(HLIB::Engine::Core::Normalize(Rm.TransformPoint({0, 0, -1})));
        p.uWindV = V(GlobalWind(now));
        p.uHistN = (int)std::min<size_t>(v.hist.size(), 16);
        for (int i = 0; i < p.uHistN; ++i) {
            const auto& hp = v.hist[v.hist.size() - 1 - (size_t)i];
            p.uHist[i] = {hp.first.x, hp.first.y, hp.first.z, (float)std::fmod(hp.second, 3600.0)};
        }
        const float I = std::clamp(v.intensity, 0.0f, 3.0f);
        const int count = (int)((v.kind == 2 ? 900 : v.kind == 3 ? 1100 : v.kind == 4 ? 520 : 220) * std::max(I, 0.25f));
        const bool additive = v.kind != 3;  // fire, sparks and wind light up; water is a solid liquid
        // the second layer (smoke / dust) blends normally, under the glowing first layer
        auto layers = [&](int smokeCount, int glowCount) {
            if (v.kind == 2 || v.kind == 4) { p.uLayer = 1; VfxParticles(out, p, smokeCount, false); }
            p.uLayer = 0;
            VfxParticles(out, p, glowCount, additive);
        };
        layers(v.kind == 2 ? count / 2 : count / 3, count);
        if (channel && v.kind != 1) {  // the stream from the Player
            const int sc = (int)((v.kind == 3 ? 700 : 500) * std::max(I, 0.25f));
            p.uChannel = 1;
            layers(sc / 3, sc);
            p.uChannel = 0;
        }
        if (v.mode == 4 && v.aura) {  // the thrower wears the power as a Surround aura, flaring before each throw
            VfxState pa = v;
            pa.mode = 1; pa.target = v.source.empty() ? "@camera" : v.source; pa.source.clear();
            Vec3 PC; float PR, PH, PB;
            if (VfxTargetLocked(pa, self, PC, PR, PH, PB)) {
                if (pa.target == "@camera") { PC = src; PR = 0.25f; PH = 0.45f; PB = src.y - 0.22f; }
                const float flare = strikeAge >= 0.0f && strikeAge < 0.4f ? 1.0f + 1.5f * (1.0f - strikeAge / 0.4f) : 1.0f;
                pa.intensity = std::min(v.intensity * 0.7f * flare, 3.0f);
                if (v.kind == 1) VfxLightningLocked(out, pa, eye, camR, camU, PC, PR, PH, PB, now, lk, -1.0f, PC);
                vfxsl::Program a = p;
                a.uMode = 1; a.uCenter = V(PC); a.uRadius = PR; a.uHeight = PH; a.uBase = PB; a.uIntensity = pa.intensity; a.uAge = -1.0f;
                const int ac = count * 2 / 3;
                if (v.kind == 2 || v.kind == 4) { a.uLayer = 1; VfxParticles(out, a, ac / 3, false); }
                a.uLayer = 0;
                VfxParticles(out, a, ac, additive);
            }
        }
        if (v.kind == 2) {  // fire lights the scene around it a little
            const float fl = 0.85f + 0.15f * std::sin(t * 17.0f) * std::sin(t * 7.3f);
            const bool oneShot = v.mode == 0 || v.mode == 4;
            const float a = (oneShot ? (strikeAge >= travel ? std::max(0.0f, 1.0f - (strikeAge - travel) / 1.2f) : 0.0f) : 0.35f) * fl * std::min(I, 1.5f);
            if (a > 0.01f)
                Glow(out, v.mode == 3 ? C + Vec3{0, 0.5f * v.size, 0} : C, camR, camU, (v.mode == 3 ? 2.0f * v.size : R * 3.0f * v.size) * (oneShot ? 1.5f : 1.0f),
                     v.col[0], v.col[1] * 0.8f, v.col[2] * 0.5f, std::min(1.0f, a * 0.4f), true);
        }
    }
}

// camera-facing ribbons a constant number of pixels wide, with round joints; depth tested against the scene
static void GreasePencilLocked(std::vector<ModeBatch>& out, Vec3 eye, Vec3 r, Vec3 u, float tanHalf) {
    const float pixWorld = 2.0f * tanHalf / (float)std::max(g_nat.height, 1);  // world size of a pixel at distance 1
    for (const GPStroke& s : g_gp) {
        if (s.pts.empty()) continue;
        ModeBatch m;
        std::memcpy(m.color, s.col, sizeof m.color);
        auto put = [&](Vec3 a) { m.xyz.insert(m.xyz.end(), {a.x, a.y, a.z}); };
        auto halfAt = [&](Vec3 p) { return 0.5f * s.thickness * pixWorld * std::max(HLIB::Engine::Core::Length(p - eye), 0.05f); };
        auto fan = [&](Vec3 p, int n) {
            const float h = halfAt(p);
            for (int k = 0; k < n; ++k) {
                float a0 = k / (float)n * 2.0f * kPi, a1 = (k + 1) / (float)n * 2.0f * kPi;
                put(p);
                put(p + r * (std::cos(a0) * h) + u * (std::sin(a0) * h));
                put(p + r * (std::cos(a1) * h) + u * (std::sin(a1) * h));
            }
        };
        if (s.pts.size() == 1) fan(s.pts[0], 12);
        for (size_t i = 0; i + 1 < s.pts.size(); ++i) {
            Vec3 a = s.pts[i], b = s.pts[i + 1], seg = b - a;
            if (HLIB::Engine::Core::Length(seg) < 1e-7f) continue;
            Vec3 side = HLIB::Engine::Core::Cross(seg, HLIB::Engine::Core::Normalize(eye - a));
            if (HLIB::Engine::Core::Length(side) < 1e-9f) continue;
            side = HLIB::Engine::Core::Normalize(side);
            Vec3 oa = side * halfAt(a), ob = side * halfAt(b);
            put(a - oa); put(a + oa); put(b + ob);
            put(a - oa); put(b + ob); put(b - ob);
            fan(b, 8);  // round joint
        }
        if (!m.xyz.empty()) out.push_back(std::move(m));
    }
}
