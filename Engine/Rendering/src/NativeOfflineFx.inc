// Grease Pencil and VFX over the F12 render (included by NativeScene.cpp after NativeFxOverlay.inc). Both are captured
// when the render starts and laid over the tonemapped image: strokes like CompositeGPRender (viewport_gpencil.inc),
// VFX like VfxRenderTickLocked + CompositeVfxRender (viewport_vfx.inc), rasterised on the CPU because the native F12
// path has no GPU pass. Objects and the ground plane hide what is behind them.
// shortcut: VFX triangles that cross the camera plane are dropped instead of clipped.

namespace {

namespace nat_offline {

struct RenderFx {
    std::vector<nat_fx::GPStroke> strokes;
    std::vector<ModeBatch> vfx;
    float viewHeight = 1;
};

// world -> pixel for the render camera (its vectors are scaled and shifted for a region render); z is the depth along the
// pixel ray eye + z * (f + r * x * tanHalf * aspect + u * y * tanHalf)
struct RenderProjection {
    Vec3 eye, a, b, c, ia, ib, ic;
    int w, h;
    RenderProjection(const OfflineCam& cam, int w_, int h_) : eye(cam.eye), w(w_), h(h_) {
        a = cam.r * (cam.tanHalf * cam.aspect);
        b = cam.u * cam.tanHalf;
        c = cam.f;
        float det = HLIB::Engine::Core::Dot(a, HLIB::Engine::Core::Cross(b, c));
        if (std::fabs(det) < 1e-12f) det = 1e-12f;
        ia = HLIB::Engine::Core::Cross(b, c) * (1.0f / det);
        ib = HLIB::Engine::Core::Cross(c, a) * (1.0f / det);
        ic = HLIB::Engine::Core::Cross(a, b) * (1.0f / det);
    }
    bool Project(Vec3 p, float& sx, float& sy, float& z) const {
        Vec3 v = p - eye;
        z = HLIB::Engine::Core::Dot(ic, v);
        if (z <= 0.05f) return false;
        sx = (HLIB::Engine::Core::Dot(ia, v) / z * 0.5f + 0.5f) * (float)w;
        sy = (0.5f - HLIB::Engine::Core::Dot(ib, v) / z * 0.5f) * (float)h;
        return true;
    }
};

static void SnapshotRenderFxLocked(RenderJob& job) {
    auto fx = std::make_shared<RenderFx>();
    for (const auto& s : nat_fx::g_gp)
        if (s.id >= 0) fx->strokes.push_back(s);  // not the onion-skin ghosts
    fx->viewHeight = (float)std::max(g_nat.height, 1);
    if (!nat_fx::g_vfx.empty()) {
        Vec3 r = HLIB::Engine::Core::Normalize(job.cam.r), u = HLIB::Engine::Core::Normalize(job.cam.u), f = HLIB::Engine::Core::Normalize(job.cam.f);
        nat_fx::VfxLocked(fx->vfx, nat_fx::g_vfxClockNow, 1.0f, job.cam.eye, r, u, f);
    }
    if (!fx->strokes.empty() || !fx->vfx.empty()) job.fx = std::move(fx);
}

static void CompositeStrokes(const RenderJob& job, const RenderProjection& P, uint8_t* rgba) {
    const RenderFx& fx = *job.fx;
    const int w = job.w, h = job.h;
    // |u| is the render region's height share, so strokes keep their full-frame width
    const float scale = (float)h / std::max(HLIB::Engine::Core::Length(job.cam.u), 1e-4f) / fx.viewHeight;
    std::vector<float> cov((size_t)w * h);
    for (const auto& s : fx.strokes) {
        struct P2 { float x, y; bool vis; };
        std::vector<P2> pts;
        for (Vec3 p : s.pts) {
            float sx = 0, sy = 0, z = 0;
            bool vis = P.Project(p, sx, sy, z);
            if (vis) {  // a point behind scene geometry breaks the stroke
                Vec3 v = p - P.eye;
                float dist = HLIB::Engine::Core::Length(v), t = 0, tu = 0, tv = 0;
                int tri = -1;
                if (job.scene.Intersect(P.eye, v * (1.0f / dist), t, tri, tu, tv) && t < dist * 0.995f) vis = false;
            }
            pts.push_back({sx, sy, vis});
        }
        const float half = std::max(0.5f * s.thickness * scale, 0.5f);
        std::fill(cov.begin(), cov.end(), 0.0f);
        auto capsule = [&](P2 a, P2 b) {
            int x0 = std::max(0, (int)std::floor(std::min(a.x, b.x) - half - 1)), x1 = std::min(w - 1, (int)std::ceil(std::max(a.x, b.x) + half + 1));
            int y0 = std::max(0, (int)std::floor(std::min(a.y, b.y) - half - 1)), y1 = std::min(h - 1, (int)std::ceil(std::max(a.y, b.y) + half + 1));
            float dx = b.x - a.x, dy = b.y - a.y, l2 = dx * dx + dy * dy;
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) {
                    float px = x + 0.5f - a.x, py = y + 0.5f - a.y;
                    float t = l2 > 1e-8f ? std::clamp((px * dx + py * dy) / l2, 0.0f, 1.0f) : 0.0f;
                    float ex = px - dx * t, ey = py - dy * t;
                    float& d = cov[(size_t)y * w + x];  // max, so overlapping segments don't double up
                    d = std::max(d, std::clamp(half - std::sqrt(ex * ex + ey * ey) + 0.5f, 0.0f, 1.0f));
                }
        };
        for (size_t i = 0; i < pts.size(); ++i) {
            if (!pts[i].vis) continue;
            capsule(pts[i], i + 1 < pts.size() && pts[i + 1].vis ? pts[i + 1] : pts[i]);
        }
        for (size_t i = 0; i < cov.size(); ++i) {
            const float k = cov[i] * std::clamp(s.col[3], 0.0f, 1.0f);
            if (k <= 0) continue;
            for (int c = 0; c < 3; ++c) {
                float v = (float)rgba[i * 4 + c];
                rgba[i * 4 + c] = (uint8_t)std::lround(v + (std::clamp(s.col[c], 0.0f, 1.0f) * 255.0f - v) * k);
            }
        }
    }
}

// the sprite fragment shader (kSpriteHsl / the flat fill) for the shapes VFX use; false = discarded
static bool ShadeSprite(const ModeBatch& m, float cx, float cy, float col[3], float& a) {
    const float q = cx * cx + cy * cy;
    if (m.sprite == 3) { a *= std::exp(-cx * cx * cy); return true; }
    if (q > 1.0f) return false;
    if (m.sprite == 4) a *= std::exp(-q * 5.0f) * (1.0f - q);
    else if (m.sprite == 7) {  // water droplet
        const float z = std::sqrt(1.0f - q), rim = (1.0f - z) * (1.0f - z);
        const Vec3 n = HLIB::Engine::Core::Normalize({cx, cy, z}), l = HLIB::Engine::Core::Normalize({-0.4f, 0.5f, 0.8f});
        const float spec = std::pow(std::max(HLIB::Engine::Core::Dot(n, l), 0.0f), 24.0f);
        const float tint[3] = {0.8f, 0.9f, 1.0f};
        for (int i = 0; i < 3; ++i) col[i] = col[i] * (0.35f + 0.5f * z) + tint[i] * rim * 0.6f + spec * 1.2f;
        a *= 0.55f + 0.45f * rim + spec;
    } else {
        const float g = m.sprite == 6 ? std::exp(-cx * cx * 4.0f) : std::exp(-q * 4.0f) * (1.0f - q);
        if (m.additive) { for (int i = 0; i < 3; ++i) col[i] *= a * g; a = 1.0f; }
        else a *= g;
    }
    return true;
}

static void CompositeVfx(const RenderJob& job, const RenderProjection& P, uint8_t* rgba) {
    const int w = job.w, h = job.h;
    std::vector<float> acc((size_t)w * h * 4, 0.0f), depth((size_t)w * h, -1.0f);  // acc: light rgb + coverage
    auto sceneDepth = [&](int x, int y) {  // found on first use: most pixels have no effect over them
        float& d = depth[(size_t)y * w + x];
        if (d >= 0) return d;
        const float nx = 2.0f * (x + 0.5f) / w - 1.0f, ny = 1.0f - 2.0f * (y + 0.5f) / h;
        const Vec3 ray = P.c + P.a * nx + P.b * ny;
        const float len = HLIB::Engine::Core::Length(ray);
        const Vec3 dir = ray * (1.0f / len);
        float t = 0, u = 0, v = 0, best = 1e30f;
        int tri = -1;
        if (job.scene.Intersect(P.eye, dir, t, tri, u, v)) best = t;
        if (dir.y < -1e-6f && P.eye.y > 0) best = std::min(best, -P.eye.y / dir.y);
        return d = best / len;
    };
    for (const ModeBatch& m : job.fx->vfx) {
        if (m.sprite < 0) continue;
        for (size_t t = 0; t + 26 < m.xyz.size(); t += 27) {
            float sx[3], sy[3], z[3];
            bool ok = true;
            for (int k = 0; k < 3 && ok; ++k) {
                const float* v = &m.xyz[t + (size_t)k * 9];
                ok = P.Project({v[0], v[1], v[2]}, sx[k], sy[k], z[k]);
            }
            if (!ok) continue;
            const float area = (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sx[2] - sx[0]) * (sy[1] - sy[0]);
            if (std::fabs(area) < 1e-6f) continue;
            const int x0 = (int)std::max(0.0f, std::floor(std::min({sx[0], sx[1], sx[2]})));
            const int x1 = (int)std::min((float)(w - 1), std::ceil(std::max({sx[0], sx[1], sx[2]})));
            const int y0 = (int)std::max(0.0f, std::floor(std::min({sy[0], sy[1], sy[2]})));
            const int y1 = (int)std::min((float)(h - 1), std::ceil(std::max({sy[0], sy[1], sy[2]})));
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) {
                    const float px = x + 0.5f, py = y + 0.5f;
                    float bar[3] = {((sx[1] - px) * (sy[2] - py) - (sx[2] - px) * (sy[1] - py)) / area,
                                    ((sx[2] - px) * (sy[0] - py) - (sx[0] - px) * (sy[2] - py)) / area, 0};
                    bar[2] = 1.0f - bar[0] - bar[1];
                    // half-open on one edge so the diagonal of a sprite quad is not blended twice
                    if (bar[0] < -1e-5f || bar[1] <= 1e-5f || bar[2] < -1e-5f) continue;
                    float iz = 0;
                    for (int k = 0; k < 3; ++k) { bar[k] /= z[k]; iz += bar[k]; }
                    const float zp = 1.0f / iz;
                    if (m.depth && zp > sceneDepth(x, y)) continue;
                    float in[6] = {0, 0, 0, 0, 0, 0};  // corner, rgba (perspective-correct)
                    for (int k = 0; k < 3; ++k)
                        for (int i = 0; i < 6; ++i) in[i] += m.xyz[t + (size_t)k * 9 + 3 + (size_t)i] * bar[k] * zp;
                    float col[3] = {in[2], in[3], in[4]}, a = in[5];
                    if (!ShadeSprite(m, in[0], in[1], col, a)) continue;
                    a = std::clamp(a, 0.0f, 1.0f);
                    float* d = &acc[((size_t)y * w + x) * 4];
                    if (m.additive) for (int i = 0; i < 3; ++i) d[i] += col[i] * a;  // light adds, covers nothing
                    else {
                        for (int i = 0; i < 3; ++i) d[i] = d[i] * (1.0f - a) + col[i] * a;
                        d[3] = a + d[3] * (1.0f - a);
                    }
                }
        }
    }
    for (size_t i = 0; i < (size_t)w * h; ++i) {
        const float* s = &acc[i * 4];
        if (s[3] <= 0.0f && s[0] <= 0.0f && s[1] <= 0.0f && s[2] <= 0.0f) continue;
        for (int c = 0; c < 3; ++c) {
            float v = rgba[i * 4 + c] / 255.0f * (1.0f - std::clamp(s[3], 0.0f, 1.0f)) + std::max(s[c], 0.0f);
            rgba[i * 4 + c] = (uint8_t)std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f);
        }
    }
}

static void CompositeRenderFx(const RenderJob& job, uint8_t* rgba) {
    if (!job.fx) return;
    const RenderProjection P(job.cam, job.w, job.h);
    CompositeStrokes(job, P, rgba);
    CompositeVfx(job, P, rgba);
}

}  // namespace nat_offline

}  // namespace
