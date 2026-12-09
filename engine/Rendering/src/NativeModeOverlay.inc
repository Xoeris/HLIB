// Edit Mode, weight paint and sculpt visuals of the native scene (included by NativeScene.cpp, after NativeFxOverlay.inc). Colours, sizes and
// order mirror DrawEditOverlayLocked, DrawWeightHeatLocked, DrawSculptMaskLocked and the brush ring of
// editor/app/Bridge/viewport.

namespace {

static void BuildModeOverlay(ModeFrame& frame) {
    VP_LOCK;
    nat_fx::BuildFxLocked(frame);
    std::vector<ModeBatch>& out = frame.batches;
    const Vec3 eye = g_nat.Eye();
    Vec3 camR, camU, camF;
    g_nat.CameraBasis(camR, camU, camF);
    auto batch = [&](bool lines, bool depth, float width, float r, float g, float b, float a) {
        ModeBatch m;
        m.lines = lines; m.depth = depth; m.width = width;
        m.color[0] = r; m.color[1] = g; m.color[2] = b; m.color[3] = a;
        return m;
    };
    auto put = [](ModeBatch& m, Vec3 p) { m.xyz.insert(m.xyz.end(), {p.x, p.y, p.z}); };
    auto emit = [&](ModeBatch& m) { if (!m.xyz.empty()) out.push_back(std::move(m)); };
    // pulled toward the eye so it wins the depth test against the surface it sits on
    auto pull = [&](Vec3 w, float k) { return w + HLIB::Engine::Core::Normalize(eye - w) * (k * HLIB::Engine::Core::Length(eye - w)); };

    auto& st = g_nat.edit;
    if (NativeEntity* e = EditEntityLocked()) {
        const auto& P = e->poly;
        const Mat4 M = ModelMat(e->pos, e->rot, e->scl);
        const bool depth = !g_nat.xray;
        std::vector<Vec3> W(P.v.size());
        for (size_t i = 0; i < P.v.size(); ++i) W[i] = pull(M.TransformPoint(ToV3(P.v[i])), 0.0025f);

        ModeBatch tint = batch(false, depth, 1, 1.0f, 0.55f, 0.1f, 0.22f);
        for (size_t t = 0; t < st.triFace.size() && t * 3 + 2 < e->faces.size(); ++t) {
            int fi = st.triFace[t];
            if (fi >= (int)P.fsel.size() || !P.fsel[(size_t)fi]) continue;
            for (int k = 0; k < 3; ++k) put(tint, W[(size_t)e->faces[t * 3 + (size_t)k]]);
        }
        emit(tint);

        ModeBatch plain = batch(true, depth, 1.2f, 0.04f, 0.04f, 0.06f, 0.85f);
        ModeBatch picked = batch(true, depth, 2.0f, 1.0f, 0.62f, 0.16f, 1.0f);
        for (auto ed : P.Edges()) {
            ModeBatch& b = P.esel.count(ed) ? picked : plain;
            put(b, W[(size_t)ed.first]); put(b, W[(size_t)ed.second]);
        }
        emit(plain);
        emit(picked);

        // vertex / face dots: screen-facing squares of a fixed pixel size
        auto dot = [&](ModeBatch& b, Vec3 p, float px) {
            float h = 0.5f * px * UnitsPerPixel(p);
            Vec3 r = camR * h, u = camU * h;
            for (Vec3 q : {p - r - u, p + r - u, p + r + u, p - r - u, p + r + u, p - r + u}) put(b, q);
        };
        const bool verts = st.mode == hzedit::SelVert;
        ModeBatch dots = batch(false, depth, 1, 0.02f, 0.02f, 0.03f, 1.0f);
        ModeBatch selDots = batch(false, depth, 1, 1.0f, 0.62f, 0.16f, 1.0f);
        if (verts) {
            for (size_t i = 0; i < W.size(); ++i) {
                bool s = i < P.vsel.size() && P.vsel[i];
                dot(s ? selDots : dots, W[i], s ? 6.0f : 5.0f);
            }
        } else if (st.mode == hzedit::SelFace) {
            for (size_t fi = 0; fi < P.f.size(); ++fi) {
                bool s = fi < P.fsel.size() && P.fsel[fi];
                dot(s ? selDots : dots, pull(M.TransformPoint(ToV3(P.FaceCenter((int)fi))), 0.0025f), s ? 5.0f : 4.0f);
            }
        }
        emit(dots);
        emit(selDots);
    } else if (NativeEntity* s = g_nat.Find(g_nat.selected); s && (g_nat.weightViz || g_nat.sculptMode)) {
        const size_t vc = s->positions.size() / 3;
        std::vector<float> mask = s->mask;
        if (mask.size() != vc) mask.assign(vc, 0.0f);
        const Mat4 M = ModelMat(s->pos, s->rot, s->scl);
        const int buckets = g_nat.weightViz ? 10 : 4;
        std::vector<ModeBatch> b;
        for (int i = 0; i < buckets; ++i) {
            if (g_nat.weightViz) {  // blue (0) -> cyan -> green (0.5) -> yellow -> red (1)
                static const float stops[5][3] = {{0, 0, 1}, {0, 1, 1}, {0, 1, 0}, {1, 1, 0}, {1, 0, 0}};
                float t = (i + 0.5f) / buckets * 4;
                int k = std::min(3, (int)t);
                float f = t - k;
                auto mixAt = [&](int c) { return stops[k][c] + (stops[k + 1][c] - stops[k][c]) * f; };
                b.push_back(batch(false, true, 1, mixAt(0), mixAt(1), mixAt(2), 0.78f));
            } else {
                b.push_back(batch(false, true, 1, 0.02f, 0.02f, 0.03f, 0.2f + 0.17f * i));
            }
        }
        for (size_t t = 0; t + 2 < s->faces.size(); t += 3) {
            float m = (mask[(size_t)s->faces[t]] + mask[(size_t)s->faces[t + 1]] + mask[(size_t)s->faces[t + 2]]) / 3.0f;
            if (!g_nat.weightViz && m <= 0.05f) continue;
            ModeBatch& to = b[(size_t)std::clamp((int)(m * buckets), 0, buckets - 1)];
            for (size_t k = 0; k < 3; ++k) {
                size_t v = (size_t)s->faces[t + k] * 3;
                put(to, pull(M.TransformPoint({s->positions[v], s->positions[v + 1], s->positions[v + 2]}), 0.001f));
            }
        }
        for (ModeBatch& m : b) emit(m);
    }

    // screen space: knife polyline with its rubber band, edit and object box select
    auto ndc = [&](float x, float y) {
        return Vec3{2 * x / (float)std::max(g_nat.width, 1) - 1, 1 - 2 * y / (float)std::max(g_nat.height, 1), 0};
    };
    auto rect = [&](float x0, float y0, float x1, float y1) {
        ModeBatch m = batch(true, false, 1, 1, 1, 1, 0.9f);
        m.screen = true;
        Vec3 c[4] = {ndc(x0, y0), ndc(x1, y0), ndc(x1, y1), ndc(x0, y1)};
        for (int i = 0; i < 4; ++i) { put(m, c[i]); put(m, c[(i + 1) % 4]); }
        emit(m);
    };
    if (st.on && st.knifeOn) {
        ModeBatch ln = batch(true, false, 2.0f, 0.3f, 1.0f, 0.4f, 1.0f), pt = batch(false, false, 1, 0.3f, 1.0f, 0.4f, 1.0f);
        ln.screen = pt.screen = true;
        const size_t np = st.knife.size() / 2;
        for (size_t i = 0; i < np; ++i) {
            float x = st.knife[i * 2], y = st.knife[i * 2 + 1];
            for (auto [dx, dy] : {std::pair{-1, -1}, {1, -1}, {1, 1}, {-1, -1}, {1, 1}, {-1, 1}}) put(pt, ndc(x + 3.5f * dx, y + 3.5f * dy));
            bool last = i + 1 == np;
            put(ln, ndc(x, y));
            put(ln, last ? ndc(st.kcx, st.kcy) : ndc(st.knife[i * 2 + 2], st.knife[i * 2 + 3]));
        }
        emit(ln);
        emit(pt);
    }
    if (st.on && st.box) rect(st.bx0, st.by0, st.bx1, st.by1);
    if (g_nat.objBoxOn) rect(g_nat.objBox[0], g_nat.objBox[1], g_nat.objBox[2], g_nat.objBox[3]);

    if (g_nat.sculptMode && g_nat.cursorVisible) {
        Vec3 n = HLIB::Engine::Core::Normalize(g_nat.cursorNormal);
        Vec3 t = HLIB::Engine::Core::Normalize(HLIB::Engine::Core::Cross(n, std::fabs(n.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0}));
        Vec3 bt = HLIB::Engine::Core::Cross(n, t);
        ModeBatch ring = batch(true, false, 1.5f, 1, 1, 1, 0.9f);
        const int seg = 48;
        for (int i = 0; i < seg; ++i)
            for (int k : {i, i + 1}) {
                float a = 2 * 3.14159265f * k / seg;
                put(ring, g_nat.cursorPos + n * 0.004f + (t * std::cos(a) + bt * std::sin(a)) * g_nat.cursorRadius);
            }
        emit(ring);
    }
}

}  // namespace
