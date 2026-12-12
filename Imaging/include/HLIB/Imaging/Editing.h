/* HLIB.Imaging.Editing: trimming clips on a timeline, and what an export setting means. */
#ifndef HLIB_IMAGING_EDITING_H
#define HLIB_IMAGING_EDITING_H

#if defined(_WIN32)
#define HLIB_EDITING_API __declspec(dllexport)
#else
#define HLIB_EDITING_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* An item is never trimmed shorter than this. */
#define HLIB_TRIM_MIN_MS 200

/*
 * Drags one end of an item by delta_ms of timeline time (positive is to the right). `left` picks the end.
 * `source_ms` is the length of the media behind it, or 0 for a title or picture, which can be any length.
 * `speed` is source time per timeline time. A `ripple` item is one of a gapless track: trimming its left end keeps its
 * start. io = {start_ms, duration_ms, source_in_ms}, updated in place.
 */
HLIB_EDITING_API void hlib_trim(int left, long long delta_ms, long long source_ms, double speed, int ripple,
                                long long io[3]);

/* The export resolutions, as the short side of the picture: 480, 720, 1080, 1440, 2160. */
HLIB_EDITING_API int hlib_export_resolution(int step);
/* 24, 25, 30, 50, 60. */
HLIB_EDITING_API int hlib_export_frame_rate(int step);
/* 5, 10, 20, 50, 100 Mbps. */
HLIB_EDITING_API int hlib_export_mbps(int step);
#define HLIB_EXPORT_STEPS 5

/* The 16:9 frame (9:16 when portrait) with that short side; both sides even. size = {width, height}. */
HLIB_EDITING_API void hlib_export_size(int short_side, int portrait, int size[2]);
/* The bitrate step that suits a resolution and frame rate. */
HLIB_EDITING_API int hlib_export_recommended_mbps_step(int short_side, int frame_rate);
/* Expected file size with 192 kbit/s sound. */
HLIB_EDITING_API long long hlib_export_bytes(long long duration_ms, int mbps);

/*
 * GLSL ES 1.00 function `vec4 sharpAt(vec2 uv, vec2 texel)`: Catmull-Rom resampling in nine bilinear taps, which keeps
 * edges crisp when a picture is enlarged. The caller defines `vec4 sourceAt(vec2 uv)` above it. texel = 1 / size.
 */
HLIB_EDITING_API const char *hlib_scale_glsl(void);

#ifdef __cplusplus
}
#endif
#endif
