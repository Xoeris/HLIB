#include <cmath>
#include <cstdio>
#include <vector>

#include "HLIB/Imaging/Timeline.hpp"

using namespace HLIB::Imaging;

int main() {
    Composition comp(1920, 1080, 60.0);
    const int32_t vTrack = comp.AddTrack("Main Video", TrackKind::Video);
    const int32_t aTrack = comp.AddTrack("Audio 1", TrackKind::Audio);
    const int32_t c1 = comp.AddClip(vTrack, "Intro Shot", "media/intro.mp4", 0.0, 6.0, 0xFFFFC94Au);
    comp.AddClip(aTrack, "Score", "media/score.wav", 0.0, 6.0);

    // Split clip at 2.5s
    const int32_t c2 = comp.SplitClip(vTrack, c1, 2.5);
    if (c2 == 0 || comp.FindTrack(vTrack)->clips.size() != 2) {
        std::fprintf(stderr, "FAIL: SplitClip failed\n");
        return 1;
    }

    // Keyframe interpolation (EaseInOut from 1.0 -> 2.0 over 0..2s)
    comp.SetKeyframe(vTrack, c1, "scale", { 0.0, 1.0f, EasingKind::EaseInOut });
    comp.SetKeyframe(vTrack, c1, "scale", { 2.0, 2.0f, EasingKind::EaseInOut });
    const float mid = comp.EvaluateProperty(vTrack, c1, "scale", 1.0, 0.0f);
    if (std::abs(mid - 1.5f) > 0.01f) {
        std::fprintf(stderr, "FAIL: expected midpoint 1.5, got %.3f\n", mid);
        return 1;
    }

    // Color grade + RGBA8 preview frame render
    ColorGrade gr;
    gr.exposure = 0.25f;
    gr.contrast = 1.15f;
    gr.vignette = 0.35f;
    comp.SetClipGrade(vTrack, c1, gr);

    std::vector<uint8_t> rgba(160 * 90 * 4, 0);
    RenderPreviewFrame(comp, 1.0, 160, 90, rgba.data());
    if (rgba[(45 * 160 + 80) * 4 + 3] != 255) {
        std::fprintf(stderr, "FAIL: rendered center pixel alpha != 255\n");
        return 1;
    }

    const std::string json = comp.ExportJson();
    if (json.find("Intro Shot") == std::string::npos || json.find("Part 2") == std::string::npos) {
        std::fprintf(stderr, "FAIL: ExportJson missing clips\n");
        return 1;
    }

    std::printf("ImagingCore tests passed (duration=%.1fs).\n", comp.DurationSec());
    return 0;
}
