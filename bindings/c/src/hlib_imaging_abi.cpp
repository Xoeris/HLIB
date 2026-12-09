#include "HLIB/hlib_imaging.h"

#include <cstring>
#include <new>
#include <string>

#include "HLIB/Imaging/Timeline.hpp"

struct hlib_imaging_comp {
    HLIB::Imaging::Composition comp;
    hlib_imaging_comp(int32_t w, int32_t h, double fps) : comp(w, h, fps) {}
};

extern "C" {

hlib_status HLIB_CALL hlib_imaging_create(uint32_t abi_version, int32_t width, int32_t height, double fps,
                                          hlib_imaging_comp** out_comp) noexcept {
    if (!out_comp) return HLIB_ERROR_INVALID_ARGUMENT;
    *out_comp = nullptr;
    const uint32_t major = abi_version >> 16;
    const uint32_t minor = abi_version & 0xFFFFu;
    if (major != HLIB_ABI_VERSION_MAJOR || minor > HLIB_ABI_VERSION_MINOR) {
        return HLIB_ERROR_ABI_MISMATCH;
    }
    try {
        *out_comp = new hlib_imaging_comp(width, height, fps);
        return HLIB_OK;
    } catch (const std::bad_alloc&) {
        return HLIB_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return HLIB_ERROR_BACKEND;
    }
}

void HLIB_CALL hlib_imaging_destroy(hlib_imaging_comp* comp) noexcept {
    delete comp;
}

double HLIB_CALL hlib_imaging_duration(const hlib_imaging_comp* comp) noexcept {
    return comp ? comp->comp.DurationSec() : 0.0;
}

int32_t HLIB_CALL hlib_imaging_add_track(hlib_imaging_comp* comp, const char* name, uint8_t track_kind) noexcept {
    if (!comp || !name) return 0;
    try {
        return comp->comp.AddTrack(name, static_cast<HLIB::Imaging::TrackKind>(track_kind));
    } catch (...) {
        return 0;
    }
}

int32_t HLIB_CALL hlib_imaging_add_clip(hlib_imaging_comp* comp, int32_t track_id, const char* name,
                                        const char* source_uri, double start_sec, double duration_sec,
                                        uint32_t accent_rgba) noexcept {
    if (!comp || !name) return 0;
    try {
        return comp->comp.AddClip(track_id, name, source_uri ? source_uri : "", start_sec, duration_sec, accent_rgba);
    } catch (...) {
        return 0;
    }
}

int32_t HLIB_CALL hlib_imaging_split_clip(hlib_imaging_comp* comp, int32_t track_id, int32_t clip_id,
                                          double time_sec) noexcept {
    if (!comp) return 0;
    try {
        return comp->comp.SplitClip(track_id, clip_id, time_sec);
    } catch (...) {
        return 0;
    }
}

hlib_status HLIB_CALL hlib_imaging_set_keyframe(hlib_imaging_comp* comp, int32_t track_id, int32_t clip_id,
                                                const char* property, double time_sec, float value,
                                                uint8_t easing_kind) noexcept {
    if (!comp || !property) return HLIB_ERROR_INVALID_ARGUMENT;
    try {
        HLIB::Imaging::Keyframe kf;
        kf.timeSec = time_sec;
        kf.value = value;
        kf.easing = static_cast<HLIB::Imaging::EasingKind>(easing_kind);
        return comp->comp.SetKeyframe(track_id, clip_id, property, kf) ? HLIB_OK : HLIB_ERROR_INVALID_ARGUMENT;
    } catch (...) {
        return HLIB_ERROR_OUT_OF_MEMORY;
    }
}

float HLIB_CALL hlib_imaging_eval_property(const hlib_imaging_comp* comp, int32_t track_id, int32_t clip_id,
                                           const char* property, double time_sec, float fallback) noexcept {
    if (!comp || !property) return fallback;
    return comp->comp.EvaluateProperty(track_id, clip_id, property, time_sec, fallback);
}

hlib_status HLIB_CALL hlib_imaging_set_grade(hlib_imaging_comp* comp, int32_t track_id, int32_t clip_id,
                                             const hlib_imaging_grade* grade) noexcept {
    if (!comp || !grade) return HLIB_ERROR_INVALID_ARGUMENT;
    HLIB::Imaging::ColorGrade g;
    g.exposure = grade->exposure;
    g.contrast = grade->contrast;
    g.saturation = grade->saturation;
    g.temperature = grade->temperature;
    g.liftR = grade->lift_r; g.liftG = grade->lift_g; g.liftB = grade->lift_b;
    g.gammaR = grade->gamma_r; g.gammaG = grade->gamma_g; g.gammaB = grade->gamma_b;
    g.gainR = grade->gain_r; g.gainG = grade->gain_g; g.gainB = grade->gain_b;
    g.vignette = grade->vignette;
    return comp->comp.SetClipGrade(track_id, clip_id, g) ? HLIB_OK : HLIB_ERROR_INVALID_ARGUMENT;
}

hlib_status HLIB_CALL hlib_imaging_set_track_muted(hlib_imaging_comp* comp, int32_t track_id, int32_t muted) noexcept {
    if (!comp) return HLIB_ERROR_INVALID_ARGUMENT;
    return comp->comp.SetTrackMuted(track_id, muted != 0) ? HLIB_OK : HLIB_ERROR_INVALID_ARGUMENT;
}

hlib_status HLIB_CALL hlib_imaging_render_frame(const hlib_imaging_comp* comp, double time_sec,
                                                int32_t out_width, int32_t out_height, uint8_t* out_rgba) noexcept {
    if (!comp || !out_rgba || out_width <= 0 || out_height <= 0) return HLIB_ERROR_INVALID_ARGUMENT;
    try {
        HLIB::Imaging::RenderPreviewFrame(comp->comp, time_sec, out_width, out_height, out_rgba);
        return HLIB_OK;
    } catch (...) {
        return HLIB_ERROR_BACKEND;
    }
}

hlib_status HLIB_CALL hlib_imaging_export_json(const hlib_imaging_comp* comp, char* out_buf,
                                               int32_t capacity, int32_t* out_length) noexcept {
    if (!comp) return HLIB_ERROR_INVALID_ARGUMENT;
    try {
        const std::string json = comp->comp.ExportJson();
        const int32_t len = static_cast<int32_t>(json.size());
        if (out_length) *out_length = len;
        if (out_buf && capacity > 0) {
            const int32_t copyLen = (len < capacity - 1) ? len : (capacity - 1);
            if (copyLen > 0) std::memcpy(out_buf, json.data(), static_cast<size_t>(copyLen));
            out_buf[copyLen] = '\0';
        }
        return HLIB_OK;
    } catch (...) {
        return HLIB_ERROR_OUT_OF_MEMORY;
    }
}

}  // extern "C"
