/* HLIB.Imaging C ABI. Opaque handles, fixed-width error codes, no STL or exceptions. Usable from C11 and C++. */
#ifndef HLIB_IMAGING_H
#define HLIB_IMAGING_H

#include <stdint.h>
#include "HLIB/hlib.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct hlib_imaging_comp hlib_imaging_comp;

#define HLIB_TRACK_VIDEO 0u
#define HLIB_TRACK_AUDIO 1u
#define HLIB_TRACK_TEXT 2u
#define HLIB_TRACK_EFFECT 3u
#define HLIB_TRACK_ADJUSTMENT 4u

#define HLIB_EASING_LINEAR 0u
#define HLIB_EASING_EASE_IN 1u
#define HLIB_EASING_EASE_OUT 2u
#define HLIB_EASING_EASE_IN_OUT 3u
#define HLIB_EASING_BEZIER 4u

typedef struct hlib_imaging_grade {
    float exposure;
    float contrast;
    float saturation;
    float temperature;
    float lift_r, lift_g, lift_b;
    float gamma_r, gamma_g, gamma_b;
    float gain_r, gain_g, gain_b;
    float vignette;
} hlib_imaging_grade;

HLIB_API hlib_status HLIB_CALL hlib_imaging_create(
    uint32_t abi_version,
    int32_t width,
    int32_t height,
    double fps,
    hlib_imaging_comp** out_comp) HLIB_NOEXCEPT;

HLIB_API void HLIB_CALL hlib_imaging_destroy(hlib_imaging_comp* comp) HLIB_NOEXCEPT;

HLIB_API double HLIB_CALL hlib_imaging_duration(const hlib_imaging_comp* comp) HLIB_NOEXCEPT;

HLIB_API int32_t HLIB_CALL hlib_imaging_add_track(
    hlib_imaging_comp* comp,
    const char* name,
    uint8_t track_kind) HLIB_NOEXCEPT;

HLIB_API int32_t HLIB_CALL hlib_imaging_add_clip(
    hlib_imaging_comp* comp,
    int32_t track_id,
    const char* name,
    const char* source_uri,
    double start_sec,
    double duration_sec,
    uint32_t accent_rgba) HLIB_NOEXCEPT;

HLIB_API int32_t HLIB_CALL hlib_imaging_split_clip(
    hlib_imaging_comp* comp,
    int32_t track_id,
    int32_t clip_id,
    double time_sec) HLIB_NOEXCEPT;

HLIB_API hlib_status HLIB_CALL hlib_imaging_set_keyframe(
    hlib_imaging_comp* comp,
    int32_t track_id,
    int32_t clip_id,
    const char* property,
    double time_sec,
    float value,
    uint8_t easing_kind) HLIB_NOEXCEPT;

HLIB_API float HLIB_CALL hlib_imaging_eval_property(
    const hlib_imaging_comp* comp,
    int32_t track_id,
    int32_t clip_id,
    const char* property,
    double time_sec,
    float fallback) HLIB_NOEXCEPT;

HLIB_API hlib_status HLIB_CALL hlib_imaging_set_grade(
    hlib_imaging_comp* comp,
    int32_t track_id,
    int32_t clip_id,
    const hlib_imaging_grade* grade) HLIB_NOEXCEPT;

HLIB_API hlib_status HLIB_CALL hlib_imaging_set_track_muted(
    hlib_imaging_comp* comp,
    int32_t track_id,
    int32_t muted) HLIB_NOEXCEPT;

HLIB_API hlib_status HLIB_CALL hlib_imaging_render_frame(
    const hlib_imaging_comp* comp,
    double time_sec,
    int32_t out_width,
    int32_t out_height,
    uint8_t* out_rgba) HLIB_NOEXCEPT;

HLIB_API hlib_status HLIB_CALL hlib_imaging_export_json(
    const hlib_imaging_comp* comp,
    char* out_buf,
    int32_t capacity,
    int32_t* out_length) HLIB_NOEXCEPT;

#ifdef __cplusplus
}
#endif
#endif
