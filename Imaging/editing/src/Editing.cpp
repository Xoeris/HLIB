#include "HLIB/Imaging/Editing.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace {
int step_of(int step) { return std::min(HLIB_EXPORT_STEPS - 1, std::max(0, step)); }
}

extern "C" {

void hlib_trim(int left, long long delta_ms, long long source_ms, double speed, int ripple, long long io[3]) {
    long long &start = io[0], &duration = io[1], &source_in = io[2];
    if (speed <= 0) speed = 1;
    const long long shortest = std::min<long long>(HLIB_TRIM_MIN_MS, duration);
    if (left) {
        // Rightwards cuts into the item; leftwards brings back what was cut, as far as the media goes.
        long long most_out = source_ms > 0 ? static_cast<long long>(source_in / speed)
                                           : std::numeric_limits<long long>::max() / 4;
        if (!ripple) most_out = std::min(most_out, start);
        const long long delta = std::max(-most_out, std::min(delta_ms, duration - shortest));
        duration -= delta;
        if (!ripple) start += delta;
        if (source_ms > 0) source_in = std::max<long long>(0, source_in + std::llround(delta * speed));
    } else {
        long long longest = std::numeric_limits<long long>::max() / 4;
        if (source_ms > 0) longest = std::max(shortest, static_cast<long long>((source_ms - source_in) / speed));
        duration = std::max(shortest, std::min(duration + delta_ms, longest));
    }
}

int hlib_export_resolution(int step) {
    static const int values[] = {480, 720, 1080, 1440, 2160};
    return values[step_of(step)];
}

int hlib_export_frame_rate(int step) {
    static const int values[] = {24, 25, 30, 50, 60};
    return values[step_of(step)];
}

int hlib_export_mbps(int step) {
    static const int values[] = {5, 10, 20, 50, 100};
    return values[step_of(step)];
}

void hlib_export_size(int short_side, int portrait, int size[2]) {
    const int long_side = (short_side * 16 / 9 + 1) / 2 * 2;
    size[0] = portrait ? short_side : long_side;
    size[1] = portrait ? long_side : short_side;
}

namespace {
struct Aspect { const char *name; float ratio; };
const Aspect kAspects[] = {{"Original", 0}, {"9:16", 9.f / 16}, {"16:9", 16.f / 9}, {"1:1", 1}, {"4:3", 4.f / 3},
                           {"3:4", 3.f / 4}, {"21:9", 21.f / 9}, {"2:1", 2}, {"2.35:1", 2.35f}, {"1.85:1", 1.85f}};
}

int hlib_aspect_count(void) { return static_cast<int>(sizeof(kAspects) / sizeof(kAspects[0])); }
const char *hlib_aspect_name(int i) { return kAspects[i < 0 || i >= hlib_aspect_count() ? 0 : i].name; }
float hlib_aspect_ratio(int i) { return kAspects[i < 0 || i >= hlib_aspect_count() ? 0 : i].ratio; }

void hlib_export_size_ratio(int short_side, float ratio, int size[2]) {
    if (ratio <= 0) ratio = 16.f / 9;
    const int long_side = static_cast<int>(short_side * (ratio >= 1 ? ratio : 1 / ratio) + 1) / 2 * 2;
    size[0] = ratio >= 1 ? long_side : short_side;
    size[1] = ratio >= 1 ? short_side : long_side;
}

int hlib_export_recommended_mbps_step(int short_side, int frame_rate) {
    const int step = short_side <= 480 ? 0 : short_side <= 720 ? 1 : short_side <= 1440 ? 2 : 3;
    return step_of(step + (frame_rate > 30 || short_side == 1440 ? 1 : 0));
}

long long hlib_export_bytes(long long duration_ms, int mbps) {
    return std::max<long long>(0, duration_ms) * (mbps * 1000000LL + 192000) / 8000;
}

const char *hlib_scale_glsl(void) {
    return R"(
vec4 sharpAt(vec2 uv, vec2 texel) {
    vec2 pos = uv / texel;
    vec2 centre = floor(pos - 0.5) + 0.5;
    vec2 f = pos - centre;
    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    vec2 w3 = f * f * (-0.5 + 0.5 * f);
    vec2 w12 = w1 + w2;
    vec2 a = (centre - 1.0) * texel;
    vec2 b = (centre + w2 / w12) * texel;
    vec2 c = (centre + 2.0) * texel;
    vec4 sum = sourceAt(vec2(a.x, a.y)) * w0.x * w0.y + sourceAt(vec2(b.x, a.y)) * w12.x * w0.y
        + sourceAt(vec2(c.x, a.y)) * w3.x * w0.y + sourceAt(vec2(a.x, b.y)) * w0.x * w12.y
        + sourceAt(vec2(b.x, b.y)) * w12.x * w12.y + sourceAt(vec2(c.x, b.y)) * w3.x * w12.y
        + sourceAt(vec2(a.x, c.y)) * w0.x * w3.y + sourceAt(vec2(b.x, c.y)) * w12.x * w3.y
        + sourceAt(vec2(c.x, c.y)) * w3.x * w3.y;
    return clamp(sum, 0.0, 1.0);
}
)";
}

} // extern "C"
