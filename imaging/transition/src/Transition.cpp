#include "HLIB/Imaging/Transition.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <string>

namespace {

// Written in the subset that GLSL ES 1.00 and SkSL/AGSL share. fromAt/toAt take a position in 0..1, origin top left.
// The Blackhole is Voltrix's Mode-System blackhole shader (Compositor/src/gpu_blur.rs), without the lightning strike.
const char *const BODY = R"(
uniform vec2 uSize;
uniform float uEffect;
uniform float uProgress;
uniform vec4 uHole;   // horizon radius in pixels, inner fade, swirl in radians, ring intensity
uniform float uTime;
uniform vec3 uTint;

float inside(vec2 uv) {
    return step(0.0, uv.x) * step(uv.x, 1.0) * step(0.0, uv.y) * step(uv.y, 1.0);
}

vec4 blurFrom(vec2 uv, float radius) {
    vec4 sum = fromAt(uv);
    for (int i = 1; i < 32; i++) {
        float f = float(i);
        float r = sqrt(f / 32.0) * radius;
        sum += fromAt(clamp(uv + vec2(cos(f * 2.39996), sin(f * 2.39996)) * r / uSize, 0.0, 1.0));
    }
    return sum / 32.0;
}

vec4 blurTo(vec2 uv, float radius) {
    vec4 sum = toAt(uv);
    for (int i = 1; i < 32; i++) {
        float f = float(i);
        float r = sqrt(f / 32.0) * radius;
        sum += toAt(clamp(uv + vec2(cos(f * 2.39996), sin(f * 2.39996)) * r / uSize, 0.0, 1.0));
    }
    return sum / 32.0;
}

float edgeFade(vec2 raw, float w) {
    return smoothstep(-w, 0.0, min(min(raw.x, 1.0 - raw.x), min(raw.y, 1.0 - raw.y)));
}

vec4 blackhole(vec2 p) {
    float horizon_r = uHole.x;
    float mode2_fade = clamp(uHole.y, 0.0, 1.0);
    float twist = uHole.z;
    float ring_alpha = uHole.w;
    vec2 center = uSize * 0.5;
    vec2 d = p - center;
    float r = max(length(d), 0.001);
    vec2 dir = d / r;
    float ang = atan(d.y, d.x);
    float diag = max(length(uSize), 1.0);
    float overscan = 1.0 - 0.12 * clamp(abs(twist) / 1.85, 0.0, 1.0);
    vec2 mid = center / uSize;
    float grad_w = mix(0.0023, 0.0175, clamp(ring_alpha, 0.0, 1.0));

    // Pass 1: the incoming picture inside the growing blackhole.
    float inner_r = max(horizon_r, 1.0);
    float rim_env = exp(-max(inner_r - r, 0.0) / max(inner_r * 0.42, 28.0)) * ring_alpha * (1.0 - 0.35 * mode2_fade);
    float spin1 = -twist * 0.38 * rim_env;
    float bend1 = min(inner_r * 0.22, diag * 0.055) * rim_env;
    mat2 rot1 = mat2(cos(spin1), sin(spin1), -sin(spin1), cos(spin1));
    vec2 rawR = mid + ((center + rot1 * dir * (r + bend1 * 1.08)) / uSize - mid) * overscan;
    vec2 rawG = mid + ((center + rot1 * dir * (r + bend1 * 1.00)) / uSize - mid) * overscan;
    vec2 rawB = mid + ((center + rot1 * dir * (r + bend1 * 0.92)) / uSize - mid) * overscan;
    float edge1 = min(edgeFade(rawR, grad_w), min(edgeFade(rawG, grad_w), edgeFade(rawB, grad_w)));
    vec4 g1 = toAt(clamp(rawG, 0.0, 1.0));
    vec3 new_scene = vec3(toAt(clamp(rawR, 0.0, 1.0)).r, g1.g, toAt(clamp(rawB, 0.0, 1.0)).b) * edge1;
    vec4 pass1 = vec4(clamp(new_scene, 0.0, 1.0), g1.a);

    // Pass 2: the outgoing picture outside, with the event horizon and photon ring.
    float swirl_ang = ang - uTime * 5.2 + 2.6 * exp(-abs(r - horizon_r) / max(diag * 0.08, 12.0));
    float turb = 0.65
        + 0.22 * sin(swirl_ang * 5.0 + uTime * 7.0)
        + 0.14 * sin(swirl_ang * 11.0 - uTime * 11.0)
        + 0.09 * sin(swirl_ang * 19.0 + uTime * 17.0);
    vec3 white_hot = mix(uTint, vec3(1.0, 0.99, 0.96), 0.78);
    float dist_out = max(r - horizon_r, 0.0);
    float pull_env = exp(-dist_out / max(horizon_r * 0.65, diag * 0.12));
    float bend = min(horizon_r * 0.52, diag * 0.16) * pull_env;
    float spin = twist * pull_env * (0.45 + 0.55 * exp(-dist_out / max(horizon_r * 0.32, 24.0)));
    mat2 rot = mat2(cos(spin), sin(spin), -sin(spin), cos(spin));
    rawR = mid + ((center + rot * dir * max(r - bend * 1.12, 0.0)) / uSize - mid) * overscan;
    rawG = mid + ((center + rot * dir * max(r - bend * 1.00, 0.0)) / uSize - mid) * overscan;
    rawB = mid + ((center + rot * dir * max(r - bend * 0.88, 0.0)) / uSize - mid) * overscan;
    float edge2 = min(edgeFade(rawR, grad_w), min(edgeFade(rawG, grad_w), edgeFade(rawB, grad_w)));
    vec4 g2 = fromAt(clamp(rawG, 0.0, 1.0));
    vec3 old_scene = vec3(fromAt(clamp(rawR, 0.0, 1.0)).r, g2.g, fromAt(clamp(rawB, 0.0, 1.0)).b) * edge2;
    float glow = dist_out / max(horizon_r * 0.22, 16.0);
    old_scene *= 1.0 + 0.75 * exp(-glow * glow) * ring_alpha;
    float outside_mask = smoothstep(horizon_r - max(diag * 0.010, 5.0), horizon_r + max(diag * 0.008, 4.0), r);
    float radial_t = clamp(r / max(horizon_r, 1.0), 0.0, 1.0);
    float disk_fade = pow(1.0 - mode2_fade, 2.2) * mix(0.25, 0.82, radial_t);
    float rim_w = max(diag * 0.014, 10.0);
    float core_w = max(diag * 0.0045, 3.5);
    float a = (r - horizon_r * 1.01) / (rim_w * 2.6);
    float b = (r - horizon_r) / rim_w;
    float c = (r - horizon_r) / core_w;
    float corona = exp(-a * a) * turb;
    float photon = exp(-b * b) * (0.75 + 0.45 * turb);
    float hot_edge = exp(-c * c);
    vec3 ring_glow = (uTint * (corona * 0.85 + photon * 1.35) + white_hot * (hot_edge * 1.45)) * ring_alpha;
    vec3 out_rgb = clamp(old_scene * outside_mask + ring_glow, 0.0, 1.0);
    float out_a = clamp(outside_mask * g2.a + (1.0 - outside_mask) * disk_fade, 0.0, 1.0);
    return vec4(out_rgb, out_a) + pass1 * (1.0 - out_a);
}

@SLICER@
vec4 shade(vec2 p) {
    vec2 uv = p / uSize;
    float k = uProgress;
    if (uEffect < 1.5) {
        return mix(fromAt(uv), toAt(uv), k);
    }
    if (uEffect < 2.5) {
        vec2 a = uv + vec2(k, 0.0);
        vec2 b = uv - vec2(1.0 - k, 0.0);
        return fromAt(clamp(a, 0.0, 1.0)) * inside(a) + toAt(clamp(b, 0.0, 1.0)) * inside(b);
    }
    if (uEffect < 3.5) {
        float radius = length(uSize) * 0.045;
        return mix(blurFrom(uv, radius * k), blurTo(uv, radius * (1.0 - k)), k);
    }
    if (uEffect < 4.5) {
        vec2 a = (uv - 0.5) / (1.0 + 0.6 * k) + 0.5;
        vec2 b = (uv - 0.5) / (0.4 + 0.6 * k) + 0.5;
        return fromAt(a) * (1.0 - k) + toAt(clamp(b, 0.0, 1.0)) * inside(b) * k;
    }
    if (uEffect < 5.5) {
        return blackhole(p);
    }
    return slicer(p);
}
)";

const char *const SLICER =
#include "Slicer.inc"
    ;

std::string body() {
    std::string source = BODY;
    const std::string marker = "@SLICER@";
    source.replace(source.find(marker), marker.size(), SLICER);
    return source;
}

float smooth01(float t) { return t * t * (3.0f - 2.0f * t); }
float clamp01(float t) { return std::min(1.0f, std::max(0.0f, t)); }

} // namespace

extern "C" {

const char *hlib_transition_glsl(void) {
    static const std::string source = std::string(
        "precision highp float;\n"
        "varying vec2 vUv;\n"
        "uniform sampler2D uFrom;\n"
        "uniform sampler2D uTo;\n"
        "vec4 fromAt(vec2 uv) { return texture2D(uFrom, vec2(uv.x, 1.0 - uv.y)); }\n"
        "vec4 toAt(vec2 uv) { return texture2D(uTo, vec2(uv.x, 1.0 - uv.y)); }\n")
        + body() + "void main() { gl_FragColor = shade(vec2(vUv.x, 1.0 - vUv.y) * uSize); }\n";
    return source.c_str();
}

const char *hlib_transition_sksl(void) {
    // fromAt/toAt use uSize, so they go right after BODY's uniforms.
    static const std::string source = [] {
        std::string text = body();
        const std::string marker = "uniform vec3 uTint;\n";
        text.insert(text.find(marker) + marker.size(),
                    "uniform shader uFrom;\n"
                    "uniform shader uTo;\n"
                    "vec4 fromAt(vec2 uv) { return vec4(uFrom.eval(uv * uSize)); }\n"
                    "vec4 toAt(vec2 uv) { return vec4(uTo.eval(uv * uSize)); }\n");
        return text + "half4 main(float2 coord) { return half4(shade(coord)); }\n";
    }();
    return source.c_str();
}

const char *hlib_transition_sksl_for(int effect) {
    static const auto sources = [] {
        const std::string all = hlib_transition_sksl();
        const std::string head = all.substr(0, all.find("vec4 shade(vec2 p) {"));
        const char *const calls[] = {
            "    return mix(fromAt(p / uSize), toAt(p / uSize), uProgress);\n",
            "    vec2 uv = p / uSize;\n"
            "    vec2 a = uv + vec2(uProgress, 0.0);\n"
            "    vec2 b = uv - vec2(1.0 - uProgress, 0.0);\n"
            "    return fromAt(clamp(a, 0.0, 1.0)) * inside(a) + toAt(clamp(b, 0.0, 1.0)) * inside(b);\n",
            "    vec2 uv = p / uSize;\n"
            "    float radius = length(uSize) * 0.045;\n"
            "    return mix(blurFrom(uv, radius * uProgress), blurTo(uv, radius * (1.0 - uProgress)), uProgress);\n",
            "    vec2 uv = p / uSize;\n"
            "    vec2 a = (uv - 0.5) / (1.0 + 0.6 * uProgress) + 0.5;\n"
            "    vec2 b = (uv - 0.5) / (0.4 + 0.6 * uProgress) + 0.5;\n"
            "    return fromAt(a) * (1.0 - uProgress) + toAt(clamp(b, 0.0, 1.0)) * inside(b) * uProgress;\n",
            "    return blackhole(p);\n",
            "    return slicer(p);\n"};
        std::array<std::string, HLIB_FX_SLICER> result;
        for (int i = 0; i < HLIB_FX_SLICER; i++) {
            result[i] = head + "vec4 shade(vec2 p) {\n" + calls[i] + "}\n"
                        "half4 main(float2 coord) { return half4(shade(coord)); }\n";
        }
        return result;
    }();
    return sources[std::min<int>(HLIB_FX_SLICER, std::max<int>(HLIB_FX_FADE, effect)) - 1].c_str();
}

int hlib_transition_default_ms(int effect) {
    // Voltrix: the blackhole grows from 0.077 s to 1.36 s, and the slicer lasts 64 frames at 60 fps.
    return effect == HLIB_FX_SLICER ? 1067 : effect == HLIB_FX_BLACKHOLE ? 1283 : effect == HLIB_FX_NONE ? 0 : 700;
}

void hlib_transition_uniforms(int effect, float progress, float width, float height, float out[HLIB_FX_UNIFORMS]) {
    const float u = clamp01(progress);
    const float t = u * 1.283f; // seconds into Voltrix's growth
    const float half_diag = std::sqrt(width * width + height * height) * 0.5f;
    // Timeline from Voltrix Launcher/ModeTransitionVfx.cs.
    const float radius = 0.024f + 1.42f * smooth01(u);
    const float settle = 1.0f - smooth01(clamp01((u - 0.55f) / 0.45f));
    const float twist = (1.85f * std::sin(std::min(1.0f, u * 1.15f) * 3.14159265f * 0.85f) + 0.45f * (1.0f - u)) * settle;
    const float inner = clamp01((t - 0.016f) / 0.22f);
    const float phase = t < 0.016f ? 0.0f : 1.0f - std::pow(1.0f - inner, 2.2f);
    out[0] = static_cast<float>(effect);
    out[1] = effect == HLIB_FX_SLICER ? u : smooth01(u); // the slicer has its own keyframes
    out[2] = radius * half_diag;
    out[3] = phase;
    out[4] = twist;
    out[5] = settle;
    out[6] = 0.077f + t;
    out[7] = 1.0f; // Voltrix mode yellow, #FFE600
    out[8] = 230.0f / 255.0f;
    out[9] = 0.0f;
}

int hlib_transition_at(long long offset_ms, long long length_ms, int between, long long prev_length_ms, int in,
                       int in_ms, int out, int out_ms, int next, long long next_length_ms, int *effect,
                       float *progress) {
    *effect = HLIB_FX_NONE;
    *progress = 0.0f;
    if (offset_ms < 0 || offset_ms >= length_ms) return HLIB_ROLE_NONE;
    // Both sides of a cut work out the same half length, so the progress meets in the middle.
    // The slicer keeps Voltrix's speed.
    const auto half = [length_ms](int fx, long long other) {
        const long long full = fx == HLIB_FX_SLICER ? hlib_transition_default_ms(fx) / 2 : HLIB_BETWEEN_HALF_MS;
        return std::max<long long>(1, std::min({full, length_ms / 2, other / 2}));
    };
    const auto run = [&](int role, int fx, float p) {
        *effect = fx;
        *progress = p;
        return role;
    };
    if (between != HLIB_FX_NONE) {
        const long long h = half(between, prev_length_ms);
        if (offset_ms < h) return run(HLIB_ROLE_BETWEEN, between, 0.5f + 0.5f * offset_ms / h);
    }
    if (next != HLIB_FX_NONE) {
        const long long h = half(next, next_length_ms);
        if (offset_ms >= length_ms - h) {
            return run(HLIB_ROLE_BETWEEN_NEXT, next, 0.5f * (offset_ms - (length_ms - h)) / h);
        }
    }
    const long long first_ms = std::min<long long>(in_ms, length_ms);
    if (between == HLIB_FX_NONE && in != HLIB_FX_NONE && offset_ms < first_ms) {
        return run(HLIB_ROLE_IN, in, static_cast<float>(offset_ms) / first_ms);
    }
    const long long last_ms = std::min<long long>(out_ms, length_ms);
    if (next == HLIB_FX_NONE && out != HLIB_FX_NONE && last_ms > 0 && offset_ms >= length_ms - last_ms) {
        return run(HLIB_ROLE_OUT, out, static_cast<float>(offset_ms - (length_ms - last_ms)) / last_ms);
    }
    return HLIB_ROLE_NONE;
}

const char *hlib_transition_icon(int effect, int filled) {
    switch (effect) {
    case HLIB_FX_FADE: // a circle, half solid
        return filled ? "M12 4 A8 8 0 0 1 12 20 Z" : "M12 4 A8 8 0 1 0 12 20 A8 8 0 1 0 12 4 Z";
    case HLIB_FX_SLIDE: // a frame pushed in by an arrow
        return filled ? "" : "M14 5 H20 V19 H14 M3 12 H13 M9 8 L13 12 L9 16";
    case HLIB_FX_BLUR: // a drop of focus breaking into dots
        return filled ? "M12 8.5 A3.5 3.5 0 1 0 12 15.5 A3.5 3.5 0 1 0 12 8.5 Z"
                      : "M12 3.5 V3.6 M12 20.4 V20.5 M3.5 12 H3.6 M20.4 12 H20.5 M6 6 H6.1 M18 6 H18.1 M6 18 H6.1 M18 18 H18.1";
    case HLIB_FX_ZOOM: // corners opening outward around a frame
        return filled ? "" : "M4 9 V4 H9 M15 4 H20 V9 M20 15 V20 H15 M9 20 H4 V15 M9 9 H15 V15 H9 Z";
    case HLIB_FX_BLACKHOLE: // the event horizon with its tilted accretion ring
        return filled ? "M12 7.8 A4.2 4.2 0 1 0 12 16.2 A4.2 4.2 0 1 0 12 7.8 Z"
                      : "M6.2 9.2 C3.6 10.8 2.2 12.600 2.8 13.800 C3.800 16 9 15.800 14.300 13.400 C19.600 11 22.700 7.600 21.700 5.800 C21.100 4.600 19 4.500 16.500 5.200 M12 3.5 A8.500 8.500 0 0 0 4.200 8.500 M12 20.500 A8.500 8.500 0 0 0 19.800 15.500";
    case HLIB_FX_SLICER: // two crossing slashes with a flare and sparks
        return filled ? "M12 8.5 L13.4 10.6 L15.5 12 L13.4 13.4 L12 15.5 L10.6 13.4 L8.5 12 L10.6 10.6 Z"
                      : "M3 7.5 L21 16.5 M5 20 L19 4 M10.5 4 V4.1 M20.5 10 V10.1 M3.5 14.5 V14.6 M14 20 V20.1";
    default: // two pictures meeting
        return filled ? "M4 6 L11 12 L4 18 Z" : "M20 6 L13 12 L20 18 Z M12 4 V20";
    }
}

} // extern "C"
