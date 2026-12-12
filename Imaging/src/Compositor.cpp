#include "HLIB/Imaging/Timeline.hpp"

#include <algorithm>
#include <cmath>

namespace HLIB::Imaging {

namespace {

inline float Clamp01(float v) {
    return std::clamp(v, 0.0f, 1.0f);
}

inline void ApplyColorGrade(float& r, float& g, float& b, const ColorGrade& gr, float nx, float ny) {
    // Exposure (stops)
    const float expMult = std::pow(2.0f, gr.exposure);
    r *= expMult; g *= expMult; b *= expMult;

    // Temperature shift
    r += gr.temperature * 0.14f;
    b -= gr.temperature * 0.14f;

    // DaVinci Lift / Gain / Gamma
    r = std::pow(Clamp01(r * gr.gainR + gr.liftR), 1.0f / std::max(0.15f, gr.gammaR));
    g = std::pow(Clamp01(g * gr.gainG + gr.liftG), 1.0f / std::max(0.15f, gr.gammaG));
    b = std::pow(Clamp01(b * gr.gainB + gr.liftB), 1.0f / std::max(0.15f, gr.gammaB));

    // Contrast around 0.5 pivot
    r = Clamp01((r - 0.5f) * gr.contrast + 0.5f);
    g = Clamp01((g - 0.5f) * gr.contrast + 0.5f);
    b = Clamp01((b - 0.5f) * gr.contrast + 0.5f);

    // Saturation
    const float luma = 0.299f * r + 0.587f * g + 0.114f * b;
    r = Clamp01(luma + (r - luma) * gr.saturation);
    g = Clamp01(luma + (g - luma) * gr.saturation);
    b = Clamp01(luma + (b - luma) * gr.saturation);

    // Vignette
    if (gr.vignette > 0.001f) {
        const float dx = nx - 0.5f;
        const float dy = ny - 0.5f;
        const float dist = std::sqrt(dx * dx + dy * dy) * 1.414f;
        const float vig = Clamp01(1.0f - gr.vignette * dist * dist);
        r *= vig; g *= vig; b *= vig;
    }
}

}  // namespace

void RenderPreviewFrame(const Composition& comp, double timeSec, int32_t outWidth, int32_t outHeight, uint8_t* outRgba) {
    if (!outRgba || outWidth <= 0 || outHeight <= 0) return;

    // Clear to obsidian studio canvas
    for (int32_t y = 0; y < outHeight; ++y) {
        const float ny = static_cast<float>(y) / static_cast<float>(std::max(1, outHeight - 1));
        for (int32_t x = 0; x < outWidth; ++x) {
            const float nx = static_cast<float>(x) / static_cast<float>(std::max(1, outWidth - 1));
            const float grad = 0.05f + 0.04f * (1.0f - ny) + 0.02f * std::sin((nx + static_cast<float>(timeSec) * 0.15f) * 3.14159f);
            const size_t idx = static_cast<size_t>((y * outWidth + x) * 4);
            outRgba[idx + 0] = static_cast<uint8_t>(Clamp01(grad * 0.9f) * 255.0f);
            outRgba[idx + 1] = static_cast<uint8_t>(Clamp01(grad * 0.95f) * 255.0f);
            outRgba[idx + 2] = static_cast<uint8_t>(Clamp01(grad * 1.25f) * 255.0f);
            outRgba[idx + 3] = 255;
        }
    }

    // Composite active video/text/effect clips
    for (const auto& tr : comp.Tracks()) {
        if (!tr.visible || tr.muted || tr.kind == TrackKind::Audio) continue;
        for (const auto& cl : tr.clips) {
            if (timeSec < cl.startSec || timeSec > cl.startSec + cl.durationSec) continue;

            const double localT = timeSec - cl.startSec;
            const float opacity = Clamp01(comp.EvaluateProperty(tr.id, cl.id, "opacity", localT, cl.opacity));
            const float scale = std::max(0.1f, comp.EvaluateProperty(tr.id, cl.id, "scale", localT, cl.scaleX));
            const float posX = comp.EvaluateProperty(tr.id, cl.id, "posX", localT, cl.posX);
            const float posY = comp.EvaluateProperty(tr.id, cl.id, "posY", localT, cl.posY);

            const float cr = static_cast<float>((cl.accentRgba >> 16) & 0xFFu) / 255.0f;
            const float cg = static_cast<float>((cl.accentRgba >> 8) & 0xFFu) / 255.0f;
            const float cb = static_cast<float>(cl.accentRgba & 0xFFu) / 255.0f;

            const float halfW = 0.36f * scale;
            const float halfH = (tr.kind == TrackKind::Text ? 0.10f : 0.34f) * scale;
            const float cx = 0.5f + posX * 0.0005f;
            const float cy = 0.5f + posY * 0.0005f;

            for (int32_t y = 0; y < outHeight; ++y) {
                const float ny = static_cast<float>(y) / static_cast<float>(std::max(1, outHeight - 1));
                if (std::abs(ny - cy) > halfH) continue;
                for (int32_t x = 0; x < outWidth; ++x) {
                    const float nx = static_cast<float>(x) / static_cast<float>(std::max(1, outWidth - 1));
                    if (std::abs(nx - cx) > halfW) continue;

                    const float lx = (nx - (cx - halfW)) / (2.0f * halfW);
                    const float ly = (ny - (cy - halfH)) / (2.0f * halfH);
                    const float wave = 0.55f + 0.45f * std::sin((lx * 4.5f + ly * 2.5f + static_cast<float>(localT) * 2.2f));

                    float r = cr * wave;
                    float g = cg * (0.4f + 0.6f * (1.0f - ly)) * wave;
                    float b = cb * (0.35f + 0.65f * lx);
                    ApplyColorGrade(r, g, b, cl.grade, nx, ny);

                    const size_t idx = static_cast<size_t>((y * outWidth + x) * 4);
                    const float br = outRgba[idx + 0] / 255.0f;
                    const float bg = outRgba[idx + 1] / 255.0f;
                    const float bb = outRgba[idx + 2] / 255.0f;

                    outRgba[idx + 0] = static_cast<uint8_t>(Clamp01(br * (1.0f - opacity) + r * opacity) * 255.0f);
                    outRgba[idx + 1] = static_cast<uint8_t>(Clamp01(bg * (1.0f - opacity) + g * opacity) * 255.0f);
                    outRgba[idx + 2] = static_cast<uint8_t>(Clamp01(bb * (1.0f - opacity) + b * opacity) * 255.0f);
                }
            }
        }
    }
}

}  // namespace HLIB::Imaging
