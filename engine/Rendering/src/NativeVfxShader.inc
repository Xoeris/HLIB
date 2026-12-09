// Generated from kVfxVS of editor/app/Bridge/viewport/viewport_vfx.inc (the GLSL body, run on the CPU through the shim
// below). Included by NativeVfx.inc inside namespace nat_fx.
namespace vfxsl {
struct vec2 { float x, y; vec2(float a, float b) : x(a), y(b) {} };
struct vec3 {
    float x = 0, y = 0, z = 0;
    vec3() = default;
    explicit vec3(float a) : x(a), y(a), z(a) {}
    vec3(float a, float b, float c) : x(a), y(b), z(c) {}
};
struct vec4 { float x = 0, y = 0, z = 0, w = 0; vec3 xyz() const { return {x, y, z}; } };
inline vec3 operator+(vec3 a, vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline vec3 operator-(vec3 a, vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline vec3 operator*(vec3 a, vec3 b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
inline vec3 operator*(vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline vec3 operator*(float s, vec3 a) { return a * s; }
inline vec3 operator/(vec3 a, float s) { return a * (1.0f / s); }
inline vec3& operator+=(vec3& a, vec3 b) { a = a + b; return a; }
inline float min(float a, float b) { return a < b ? a : b; }
inline float max(float a, float b) { return a > b ? a : b; }
inline float clamp(float v, float lo, float hi) { return min(max(v, lo), hi); }
inline float fract(float v) { return v - std::floor(v); }
inline float mod(float a, float b) { return a - b * std::floor(a / b); }
inline float mix(float a, float b, float t) { return a + (b - a) * t; }
inline vec3 mix(vec3 a, vec3 b, float t) { return a + (b - a) * t; }
inline float smoothstep(float a, float b, float v) { float t = clamp((v - a) / (b - a), 0.0f, 1.0f); return t * t * (3.0f - 2.0f * t); }
inline float sin(float v) { return std::sin(v); }
inline float cos(float v) { return std::cos(v); }
inline float exp(float v) { return std::exp(v); }
inline float sqrt(float v) { return std::sqrt(v); }
inline float pow(float a, float b) { return std::pow(a, b); }
inline float dot(vec3 a, vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float length(vec3 a) { return std::sqrt(dot(a, a)); }
inline vec3 normalize(vec3 a) { float l = length(a); return l > 1e-20f ? a * (1.0f / l) : a; }
inline vec3 cross(vec3 a, vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float abs(float v) { return std::fabs(v); }

struct Uniforms {
    vec3 uCam, uCamR, uCamU, uSrc, uThrowEnd, uCenter, uColor, uFwd, uWindV;
    float uTime = 0, uSpeed = 1, uSize = 1, uIntensity = 1, uRadius = 0.5f, uHeight = 1, uBase = 0, uAge = -1, uTravel = 0;
    int uKind = 1, uMode = 1, uLayer = 0, uHistN = 0, uChannel = 0;
    vec4 uHist[16];  // xyz + clock, newest first
};
struct Out {
    vec3 pos; vec2 uv{0, 0}; float col[4] = {0, 0, 0, 0}; int shape = 0;
    void setCol(vec3 c, float a) { col[0] = c.x; col[1] = c.y; col[2] = c.z; col[3] = a; }
};

struct Program : Uniforms {
    static float h(float n) { return fract(sin(n * 12.9898f + 78.233f) * 43758.5453f); }
    static vec3 sph(float a, float b) { float z = 2.0f * a - 1.0f, r = sqrt(max(1.0f - z * z, 0.0f)), t = 6.2832f * b; return vec3(r * cos(t), z, r * sin(t)); }
    vec3 histAt(float ts) const {  // where the target was at clock time ts
        if (uHistN <= 1) return uCenter;
        for (int i = 0; i < 15; ++i) {
            if (i + 1 >= uHistN) break;
            vec4 a = uHist[i], b = uHist[i + 1];
            if (ts >= b.w) return mix(b.xyz(), a.xyz(), clamp((ts - b.w) / max(a.w - b.w, 1e-4f), 0.0f, 1.0f));
        }
        return uHist[uHistN - 1].xyz();
    }
    bool Vertex(int vid, Out& o) const {
    int ck = vid % 6;
    vec2 c = vec2((ck == 1 || ck == 2 || ck == 4) ? 1.0f : -1.0f, (ck == 2 || ck == 4 || ck == 5) ? 1.0f : -1.0f);
    float id = float(vid / 6) + float(uLayer) * 7919.0f;
    float r1 = h(id), r2 = h(id + 1.7f), r3 = h(id + 3.1f), r4 = h(id + 4.3f), r5 = h(id + 5.9f), r6 = h(id + 7.7f);
    o.uv = c; o.shape = 0;
    float T = uTime * uSpeed;
    bool strike = uMode == 0 || uMode == 4, statical = uMode == 3, dynamic = uMode == 2;
    vec3 up = vec3(0.0f, 1.0f, 0.0f);
    float R = max(uRadius, 0.15f), H = max(uHeight, 0.3f);
    float s0 = statical ? uSize : max(R * 0.55f, 0.25f) * uSize;   // the effect's scale
    vec3 p = uCenter, vel = vec3(0.0f);
    float size = 0.1f, alpha = 0.0f;
    vec3 col = uColor;
    float ground = uBase;
    float drift = 0.0f;   // seconds this particle has been carried by the wind

    if (uChannel == 1) {   // ── channelling: a continuous stream from the Player (uSrc) into the target ──
        if (uKind == 1) return false;   // lightning channels with arcs (CPU)
        vec3 dir = uCenter - uSrc;
        float L = max(length(dir), 1e-3f);
        vec3 d0 = dir / L, sd = normalize(cross(d0, abs(d0.y) > 0.95f ? vec3(1.0f, 0.0f, 0.0f) : up)), su = cross(sd, d0);
        float a = fract(T * (1.2f + 0.6f * r6) * 18.0f / max(L, 2.0f) + r1);   // flow speed ~ 20 m/s whatever the distance
        float ang = r2 * 6.2832f + a * L * (uKind == 3 ? 2.5f : 1.2f);          // a spiralling stream
        float spread = max(s0, 0.25f) * (0.12f + 0.35f * a) * sqrt(r3);       // fans out toward the target
        vec3 P = uSrc + d0 * (a * L) + (sd * cos(ang) + su * sin(ang)) * spread;
        float fadeIn = smoothstep(0.0f, 0.06f, a), fadeOut = 1.0f - smoothstep(0.85f, 1.0f, a);
        if (uKind == 2) {          // flamethrower: white-hot at the hand, orange, smoke at the far end
            bool smoke = uLayer == 1;
            p = P + up * a * a * 0.4f * max(s0, 0.3f);
            size = max(s0, 0.3f) * (smoke ? 0.35f + 0.5f * a : 0.12f + 0.3f * a) * (0.6f + 0.6f * r5);
            col = smoke ? vec3(0.1f) : mix(vec3(1.0f, 0.95f, 0.8f), uColor, smoothstep(0.0f, 0.5f, a));
            alpha = (smoke ? 0.18f * a : 0.85f * (1.0f - a * 0.6f)) * fadeIn * fadeOut;
            o.shape = 0;
        } else if (uKind == 3) {   // water stream: dense droplets
            if (uLayer == 1) return false;
            p = P;
            size = 0.06f * max(s0, 0.3f) * (0.5f + r5);
            alpha = 0.9f * fadeIn * fadeOut; o.shape = 1;
        } else {                   // wind jet: streaks along the stream
            vec3 p0 = P, p1 = P - d0 * (0.5f + 0.6f * r4) * max(s0, 0.4f);
            if (uLayer == 1) { p = mix(p0, p1, r6); size = 0.025f * max(s0, 0.3f); col = vec3(0.6f, 0.55f, 0.45f); alpha = 0.35f * fadeIn * fadeOut; o.shape = 0; }
            else {
                vec3 view = 0.5f * (p0 + p1) - uCam;
                vec3 side = normalize(cross(p0 - p1, view) + vec3(1e-6f));
                o.pos = (c.y > 0.0f ? p0 : p1) + side * c.x * 0.02f * max(s0, 0.4f);
                o.setCol(mix(uColor, vec3(1.0f), 0.35f), 0.6f * fadeIn * fadeOut * uIntensity);
                o.shape = 2;
                return true;
            }
        }
        if (alpha <= 0.001f) return false;
        p.y = max(p.y + uWindV.y * a * 0.15f, 0.01f) - uWindV.y * a * 0.15f;   // the ground is solid
        o.pos = p + uWindV * a * 0.15f + (uCamR * c.x + uCamU * c.y) * size;
        o.setCol(col, clamp(alpha * uIntensity, 0.0f, 4.0f));
        return true;
    }
    if (strike && uAge >= 0.0f && uAge < uTravel && uKind != 1) {   // ── the throw: player -> target ──
        float u = uAge / max(uTravel, 1e-3f);
        float lag = r1 * r1 * 0.35f;                                  // the trail: particles a little behind the head
        float uu = clamp(u - lag, 0.0f, 1.0f);
        vec3 dir = uThrowEnd - uSrc;
        float L = length(dir);
        vec3 P = mix(uSrc, uThrowEnd, uu) + up * sin(uu * 3.1416f) * L * 0.06f;   // a slight arc
        float head = 1.0f - lag / 0.35f;                               // 1 at the head, 0 at the tail
        float rad = max(s0, 0.25f) * 0.35f * (0.3f + 0.7f * head);
        p = P + sph(r2, r3) * rad * pow(r4, 0.5f);
        if (uKind == 2) {          // fireball: white-hot core, orange flames, smoke at the tail
            bool smoke = uLayer == 1;
            size = (smoke ? 0.5f : 0.35f) * max(s0, 0.3f) * (0.4f + 0.6f * head) * (0.6f + 0.6f * r5);
            col = smoke ? vec3(0.1f) : mix(uColor, vec3(1.0f, 0.96f, 0.8f), head * head);
            alpha = smoke ? 0.25f * (1.0f - head) : 0.6f + 0.4f * head;
            o.shape = 0;
        } else if (uKind == 3) {   // water bolt: droplets streaming behind a dense head
            if (uLayer == 1) return false;
            size = 0.08f * max(s0, 0.3f) * (0.5f + r5) * (0.5f + head);
            alpha = 0.95f; o.shape = 1;
        } else {                   // wind: a gust of streaks
            vec3 d0 = normalize(dir + vec3(1e-4f));
            vec3 p0 = p, p1 = p - d0 * (0.6f + 0.8f * head) * max(s0, 0.4f);
            if (uLayer == 1) { p = mix(p0, p1, r6); size = 0.03f * max(s0, 0.3f); col = vec3(0.6f, 0.55f, 0.45f); alpha = 0.4f * head; o.shape = 0; }
            else {
                vec3 view = 0.5f * (p0 + p1) - uCam;
                vec3 side = normalize(cross(p0 - p1, view) + vec3(1e-6f));
                o.pos = (c.y > 0.0f ? p0 : p1) + side * c.x * 0.025f * max(s0, 0.4f);
                o.setCol(mix(uColor, vec3(1.0f), 0.35f), 0.7f * head * uIntensity);
                o.shape = 2;
                return true;
            }
        }
        p.y = max(p.y, 0.01f);   // the ground is solid
        vec3 qq = p + (uCamR * c.x + uCamU * c.y) * size;
        o.pos = qq;
        o.setCol(col, clamp(alpha * uIntensity, 0.0f, 4.0f));
        return true;
    }
    if (uKind == 2) {   // ── FIRE ──
        bool smoke = uLayer == 1;
        if (strike) {
            float s = uAge - uTravel, dur = smoke ? 2.4f : 1.3f;
            if (s < 0.0f || s > dur) return false;
            float u = s / dur;
            vec3 d = sph(r1, r2);
            if (!smoke && fract(id / 8.0f) < 0.125f) {   // the shockwave ring along the ground
                float rr = R * (0.6f + 9.0f * s * uSpeed) * uSize;
                float a = r1 * 6.2832f;
                p = vec3(uCenter.x + cos(a) * rr, ground + 0.05f, uCenter.z + sin(a) * rr);
                size = 0.18f * s0; col = mix(vec3(1.0f, 0.9f, 0.6f), uColor, 0.5f); alpha = (1.0f - smoothstep(0.0f, 0.5f, s)) * 0.8f;
            } else {
                float dist = R * uSize * 2.4f * (1.0f - exp(-s * 7.0f * uSpeed * (0.4f + r3))) * (0.5f + 0.5f * r4);
                p = uCenter + d * dist + up * (s * s * (smoke ? 2.2f : 1.2f) * uSize);
                drift = s * (smoke ? 0.8f : 0.25f);
                size = s0 * (smoke ? (0.5f + 1.6f * u) : (1.3f * (1.0f - u) + 0.15f)) * (0.6f + 0.6f * r5);
                if (smoke) { col = vec3(0.10f, 0.09f, 0.085f); alpha = 0.35f * smoothstep(0.05f, 0.25f, u) * (1.0f - u); }
                else {
                    col = mix(mix(vec3(1.0f, 0.97f, 0.85f), uColor, smoothstep(0.0f, 0.25f, u)), vec3(0.55f, 0.06f, 0.02f), smoothstep(0.35f, 0.9f, u));
                    alpha = (1.0f - u * u);
                }
            }
        } else {
            float L = (smoke ? 2.6f : 0.85f) * (0.75f + 0.5f * r6);
            float a = fract(T / L + r1);
            vec3 S;
            float rise;
            if (statical) {
                float ang = r2 * 6.2832f, rr = sqrt(r3) * 0.35f * uSize;
                S = uCenter + vec3(cos(ang) * rr, 0.0f, sin(ang) * rr);
                rise = 1.5f * uSize;
            } else if (dynamic) {
                float ts = uTime - a * L / max(uSpeed, 0.05f);
                S = histAt(ts) + sph(r2, r3) * R * 0.55f * uSize;
                rise = (0.6f + H * 0.4f) * uSize;
            } else {
                float ang = r2 * 6.2832f;
                S = vec3(uCenter.x + cos(ang) * R * 0.85f, uBase + r3 * H * 0.75f, uCenter.z + sin(ang) * R * 0.85f);
                rise = (H * 0.55f + 0.5f) * uSize;
            }
            float ri = smoke ? rise * 1.9f : rise;
            vec3 wob = vec3(sin(T * 3.1f + r4 * 31.0f + a * 6.0f), 0.0f, cos(T * 2.7f + r5 * 29.0f + a * 5.0f)) * 0.18f * a * s0;
            p = S + up * (a * 0.75f + a * a * 0.35f) * ri + wob;
            drift = a * L * (smoke ? 0.9f : 0.35f) / max(uSpeed, 0.05f);
            if (!statical && !dynamic) { p.x = mix(p.x, uCenter.x + (p.x - uCenter.x) * 0.82f, a); p.z = mix(p.z, uCenter.z + (p.z - uCenter.z) * 0.82f, a); }   // flames lean in over the top
            if (smoke) {
                size = s0 * (0.35f + 1.1f * a) * (0.6f + 0.5f * r5);
                col = vec3(0.09f, 0.085f, 0.08f); alpha = 0.22f * sin(3.1416f * a) * smoothstep(0.0f, 0.2f, a);
            } else {
                size = s0 * (0.42f * (1.0f - a) * (0.55f + 0.7f * r5) + 0.04f);
                col = mix(mix(vec3(1.0f, 0.96f, 0.75f), uColor, smoothstep(0.05f, 0.4f, a)), vec3(0.6f, 0.07f, 0.02f), smoothstep(0.45f, 1.0f, a));
                alpha = pow(1.0f - a, 1.3f) * smoothstep(0.0f, 0.06f, a);
                if (r6 > 0.94f) { size *= 0.18f; col = vec3(1.0f, 0.7f, 0.3f); alpha = 1.0f - a; p += up * a * ri * 0.8f; }   // embers
            }
        }
        o.shape = 0;
    } else if (uKind == 3) {   // ── WATER ──
        if (uLayer == 1) return false;
        float g = -9.81f * clamp(uSize, 0.3f, 3.0f);
        o.shape = 1;
        size = s0 * 0.09f * (0.5f + r5);
        alpha = 0.95f;
        if (strike) {
            float s = (uAge - uTravel) * uSpeed;
            if (s < 0.0f || s > 2.0f) return false;
            vec3 base = vec3(uCenter.x, ground, uCenter.z);
            if (fract(id / 4.0f) < 0.25f) {   // the column
                float v0 = (6.0f + 4.0f * r3) * sqrt(uSize);
                p = base + vec3((r1 - 0.5f) * 0.4f, 0.0f, (r2 - 0.5f) * 0.4f) * R + up * (v0 * s + 0.5f * g * s * s);
                size *= 1.4f;
            } else {                       // the crown
                float ang = r1 * 6.2832f;
                vec3 v = vec3(cos(ang), 0.0f, sin(ang)) * (2.0f + 3.5f * r3) * sqrt(uSize) + up * (2.5f + 4.0f * r4) * sqrt(uSize);
                p = base + vec3(cos(ang), 0.0f, sin(ang)) * R * 0.8f + v * s + 0.5f * vec3(0.0f, g, 0.0f) * s * s;
            }
            if (p.y < ground - 0.01f) return false;
            drift = s * 0.25f;
            alpha *= 1.0f - smoothstep(1.4f, 2.0f, s);
            vel = vec3(0.0f, 1.0f, 0.0f);
        } else if (statical) {   // fountain
            float L = 1.7f;
            float a = fract(T / L + r1), t = a * L;
            float ang = r2 * 6.2832f, spread = 0.18f + 0.25f * r3;
            vec3 v0 = (vec3(cos(ang) * spread, 1.0f, sin(ang) * spread) * (5.0f + 1.5f * r4)) * sqrt(uSize);
            p = uCenter + v0 * t + 0.5f * vec3(0.0f, g, 0.0f) * t * t;
            if (p.y < uCenter.y - 0.02f) return false;
            drift = t * 0.3f;
        } else if (dynamic) {   // spray left behind
            float L = 1.1f;
            float a = fract(T / L + r1), t = a * L;
            vec3 S = histAt(uTime - t / max(uSpeed, 0.05f)) + sph(r2, r3) * R * 0.6f * uSize;
            vec3 v0 = sph(r4, r5) * 1.6f + up * 1.2f;
            p = S + v0 * t + 0.5f * vec3(0.0f, g, 0.0f) * t * t;
            if (p.y < ground) return false;
            drift = t * 0.3f;
            alpha *= 1.0f - a;
        } else {   // surround: orbiting rings + a rising spiral
            if (r4 < 0.75f) {
                float k = floor(r5 * 3.0f);
                float dirn = mod(k, 2.0f) < 0.5f ? 1.0f : -1.0f;
                float th = r1 * 6.2832f + T * (1.6f + 0.4f * k) * dirn;
                float y = uBase + H * (0.25f + 0.28f * k) + sin(th * 2.0f + T + k) * 0.12f * H;
                float rr = R * (1.12f + 0.05f * sin(th * 3.0f + T * 2.0f)) * uSize;
                p = vec3(uCenter.x + cos(th) * rr, y, uCenter.z + sin(th) * rr);
                size *= 0.8f + 0.6f * smoothstep(0.6f, 1.0f, sin(th * 5.0f + T * 3.0f));
            } else {
                float a = fract(T * 0.45f + r1);
                float th = r2 * 6.2832f + a * 9.0f;
                float rr = R * (1.25f - 0.3f * a) * uSize;
                p = vec3(uCenter.x + cos(th) * rr, uBase + a * H * 1.3f, uCenter.z + sin(th) * rr);
                alpha *= sin(3.1416f * a);
            }
        }
    } else if (uKind == 4) {   // ── WIND ──
        bool dust = uLayer == 1;
        vec3 p0, p1;   // a streak from p1 (behind) to p0
        float a = 0.0f;
        if (strike) {
            float s = (uAge - uTravel) * uSpeed;
            if (s < 0.0f || s > 1.1f) return false;
            float ang = r1 * 6.2832f;
            vec3 d = normalize(vec3(cos(ang), (r2 - 0.4f) * 0.5f, sin(ang)));
            float rr = R * uSize * (0.6f + 9.0f * s * (0.6f + 0.6f * r3));
            float yy = uBase + r4 * H;
            p0 = vec3(uCenter.x, yy, uCenter.z) + d * rr;
            p1 = vec3(uCenter.x, yy, uCenter.z) + d * rr * 0.72f;
            a = s / 1.1f;
            alpha = (1.0f - a) * 0.7f;
        } else if (statical) {   // wind zone along the object's -Z
            vec3 fwd = normalize(uFwd), side = normalize(cross(fwd, up));
            float Lz = 7.0f * uSize, W = 2.5f * uSize, Hh = 1.8f * uSize;
            a = fract(T * 0.55f / max(uSize, 0.2f) + r1);
            float lat = (r2 - 0.5f) * W, yy = r3 * Hh + sin(T * 2.0f + r4 * 20.0f) * 0.08f * uSize;
            vec3 b = uCenter + side * lat + up * yy - fwd * (Lz * 0.5f);
            p0 = b + fwd * (a * Lz) + side * sin(a * 9.0f + r5 * 10.0f) * 0.1f * uSize;
            p1 = b + fwd * (max(a - 0.09f, 0.0f) * Lz) + side * sin((a - 0.09f) * 9.0f + r5 * 10.0f) * 0.1f * uSize;
            alpha = sin(3.1416f * a) * 0.55f;
        } else {   // vortex (Surround) / following swirl (Dynamic)
            a = fract(T * 0.55f + r1);
            vec3 C = dynamic ? histAt(uTime - a * 1.5f / max(uSpeed, 0.05f)) : uCenter;
            float bottom = dynamic ? C.y - H * 0.5f : uBase;
            float w = T * 4.5f * (1.25f - a * 0.5f);
            float th0 = r2 * 6.2832f + w, th1 = th0 - 0.32f;
            float rr = R * uSize * (0.95f + 0.6f * a + 0.12f * sin(T * 2.0f + r3 * 10.0f)) * (dynamic ? 0.8f + a : 1.0f);
            float y0 = bottom - 0.05f + a * (H * 1.4f + 0.5f), y1 = y0 - 0.06f * H;
            p0 = vec3(C.x + cos(th0) * rr, y0, C.z + sin(th0) * rr);
            p1 = vec3(C.x + cos(th1) * rr, y1, C.z + sin(th1) * rr);
            alpha = sin(3.1416f * a) * 0.6f;
        }
        vec3 carry = uWindV * (a * 1.2f);   // gusts carry the streaks
        p0 += carry; p1 += carry * 0.9f;
        p0.y = max(p0.y, 0.01f); p1.y = max(p1.y, 0.01f);   // the ground is solid
        if (dust) {
            p = mix(p0, p1, r6);
            size = s0 * 0.035f * (0.5f + r5);
            col = vec3(0.55f, 0.5f, 0.42f); alpha *= 0.55f;
            o.shape = 0;
        } else {
            o.shape = 2;
            vec3 axis = p0 - p1, view = 0.5f * (p0 + p1) - uCam;
            vec3 side = normalize(cross(axis, view) + vec3(1e-6f));
            float wdt = 0.025f * s0 * (0.6f + 0.8f * r5);
            vec3 q = (c.y > 0.0f ? p0 : p1) + side * c.x * wdt;
            o.pos = q;
            o.setCol(mix(uColor, vec3(1.0f), 0.35f), alpha * uIntensity * 0.6f);
            return true;
        }
    } else {   // ── LIGHTNING sparks (the arcs are ribbons drawn on the CPU side) ──
        if (uLayer == 1) return false;
        float L = 0.45f;
        float a, t;
        vec3 S;
        if (strike) {
            float s = uAge - uTravel;
            if (s < 0.0f || s > 0.9f) return false;
            a = s / 0.9f; t = s;
            S = vec3(uCenter.x, uBase + H, uCenter.z);
        } else {
            a = fract(T / L + r1); t = a * L;
            if (statical) S = uCenter;
            else if (dynamic) S = histAt(uTime - t) + sph(r2, r3) * R * 0.8f;
            else S = uCenter + sph(r2, r3) * vec3(R, H * 0.5f, R);
        }
        vec3 v0 = sph(r4, r5) * (2.5f + 3.0f * r6) * sqrt(uSize) + up * 1.5f;
        p = S + v0 * t + 0.5f * vec3(0.0f, -9.81f, 0.0f) * t * t;
        drift = t * 0.2f;
        size = 0.03f * max(s0, 0.4f);
        col = mix(vec3(1.0f), uColor, 0.4f);
        alpha = (1.0f - a);
        o.shape = 0;
    }
    if (alpha <= 0.001f) return false;
    p += uWindV * drift;
    p.y = max(p.y, 0.01f);   // the ground is solid: nothing sinks through it
    vec3 q = p + (uCamR * c.x + uCamU * c.y) * size;
    o.pos = q;
    o.setCol(col, clamp(alpha * uIntensity, 0.0f, 4.0f));
    return true;
    }
};
}  // namespace vfxsl
