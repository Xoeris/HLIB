#include "HLIB/Imaging/Editing.h"

#include <algorithm>
#include <cmath>

namespace {

const char *kMasks[] = {"None", "Linear", "Mirror", "Circle", "Rectangle", "Heart"};

/*
 * One body for the GPU exporter (GLSL ES 1.00) and the preview (Android AGSL). The host defines, above it:
 *   vec4 frameAt(vec2 d)   the picture at d, 0..1 across the visible frame, y up
 * and these uniforms:
 *   vec4 uLook0 = (mask kind, feather, invert, size)
 *   vec4 uLook1 = (mask x, mask y, mask turn in turns, sharpen)
 *   vec4 uLook2 = (denoise, motion blur, frame aspect w/h, 0)
 *   vec2 uTap       one pixel of the visible frame in d units
 *   vec4 uG0, uG1, uG2 and float uGraded   the colour matrix rows from hlib_adjust_matrix
 * lookApply returns the colour with the mask in alpha (not premultiplied).
 */
const char *kLook = R"GLSL(
float lookMask(vec2 d) {
  float kind = uLook0.x;
  if (kind < 0.5) return 1.0;
  float f = max(uLook0.y * 0.25, 0.002);
  float size = max(uLook0.w, 0.02);
  float aspect = uLook2.z;
  vec2 p = (d - vec2(uLook1.x, uLook1.y)) * vec2(aspect, 1.0);
  float a = uLook1.z * 6.2831853;
  float cs = cos(a);
  float sn = sin(a);
  p = vec2(p.x * cs + p.y * sn, -p.x * sn + p.y * cs);
  float m = 1.0;
  if (kind < 1.5) {
    m = smoothstep(-f, f, p.x);
  } else if (kind < 2.5) {
    m = 1.0 - smoothstep(size * 0.5 - f, size * 0.5 + f, abs(p.x));
  } else if (kind < 3.5) {
    m = 1.0 - smoothstep(size * 0.75 - f, size * 0.75 + f, length(p));
  } else if (kind < 4.5) {
    vec2 q = abs(p) - vec2(size * 0.5 * aspect, size * 0.5);
    float edge = max(q.x, q.y);
    m = 1.0 - smoothstep(-f, f, edge);
  } else {
    vec2 q = p / (size * 0.62);
    q.y = q.y + 0.1;
    float v = pow(q.x * q.x + q.y * q.y - 1.0, 3.0) - q.x * q.x * q.y * q.y * q.y;
    m = 1.0 - smoothstep(-f * 4.0, f * 4.0 + 0.0001, v);
  }
  return uLook0.z > 0.5 ? 1.0 - m : m;
}

vec4 lookApply(vec2 d) {
  vec4 c = frameAt(d);
  float blur = uLook2.y;
  if (blur > 0.001) {
    // Zoom blur: smear along the line from the centre of the frame.
    vec4 sum = c;
    for (int i = 1; i < 7; i++) {
      float k = float(i) / 6.0;
      sum += frameAt(mix(d, vec2(0.5, 0.5), blur * 0.12 * k));
    }
    c = sum / 7.0;
  }
  float denoise = uLook2.x;
  if (denoise > 0.001) {
    // Neighbours count less the further their colour is from this pixel, so edges stay sharp.
    vec3 acc = c.rgb;
    float total = 1.0;
    float spread = 1.0 + denoise * 2.0;
    for (int i = 0; i < 8; i++) {
      float t = float(i) * 0.78539816;
      vec3 n = frameAt(d + vec2(cos(t), sin(t)) * uTap * spread).rgb;
      vec3 diff = n - c.rgb;
      float w = exp(-dot(diff, diff) * (60.0 - denoise * 40.0));
      acc += n * w;
      total += w;
    }
    c = vec4(mix(c.rgb, acc / total, min(1.0, denoise * 1.6)), c.a);
  }
  float sharp = uLook1.w;
  if (sharp > 0.001) {
    vec3 around = (frameAt(d + vec2(uTap.x, 0.0)).rgb + frameAt(d - vec2(uTap.x, 0.0)).rgb
                 + frameAt(d + vec2(0.0, uTap.y)).rgb + frameAt(d - vec2(0.0, uTap.y)).rgb) * 0.25;
    c = vec4(clamp(c.rgb + (c.rgb - around) * sharp * 2.5, 0.0, 1.0), c.a);
  }
  if (uGraded > 0.5) {
    c = vec4(clamp(vec3(dot(uG0.xyz, c.rgb) + uG0.w, dot(uG1.xyz, c.rgb) + uG1.w, dot(uG2.xyz, c.rgb) + uG2.w), 0.0, 1.0), c.a);
  }
  return vec4(c.rgb, lookMask(d));
}
)GLSL";

} // namespace

extern "C" {

static const char *kCombos[] = {"None", "Spin loop", "Pulse", "Shake", "Swing", "Float", "Heartbeat", "Flicker"};

int hlib_combo_count(void) { return static_cast<int>(sizeof(kCombos) / sizeof(kCombos[0])); }

const char *hlib_combo_name(int kind) { return kCombos[std::min(hlib_combo_count() - 1, std::max(0, kind))]; }

void hlib_combo_at(int kind, long long ms, float out[5]) {
    out[0] = 0; out[1] = 0; out[2] = 1; out[3] = 0; out[4] = 1;
    const double s = static_cast<double>(ms) / 1000.0;
    const double tau = 6.283185307179586;
    switch (kind) {
    case 1: out[3] = static_cast<float>(std::fmod(s * 90.0, 360.0)); break;           // a quarter turn a second
    case 2: out[2] = 1.f + 0.06f * static_cast<float>(std::sin(s * tau * 0.8)); break;
    case 3:
        out[0] = 0.012f * static_cast<float>(std::sin(s * tau * 9.0));
        out[1] = 0.012f * static_cast<float>(std::sin(s * tau * 11.0 + 1.3));
        break;
    case 4: out[3] = 8.f * static_cast<float>(std::sin(s * tau * 0.6)); break;
    case 5: out[1] = 0.02f * static_cast<float>(std::sin(s * tau * 0.5)); break;
    case 6: {                                                                          // two quick beats, then a rest
        const double p = std::fmod(s * 1.1, 1.0);
        const double beat = std::exp(-std::pow((p - 0.1) * 14, 2)) + 0.7 * std::exp(-std::pow((p - 0.32) * 14, 2));
        out[2] = 1.f + 0.08f * static_cast<float>(beat);
        break;
    }
    case 7: out[4] = 0.8f + 0.2f * static_cast<float>(std::sin(s * tau * 6.0)); break;
    default: break;
    }
}

const char *hlib_look_glsl(void) { return kLook; }

int hlib_mask_count(void) { return static_cast<int>(sizeof(kMasks) / sizeof(kMasks[0])); }

const char *hlib_mask_name(int kind) {
    return kMasks[std::min(hlib_mask_count() - 1, std::max(0, kind))];
}

} // extern "C"
