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
/* Canvas shapes: index 0 is "Original" (ratio 0, meaning that of the first clip). ratio is width / height. */
HLIB_EDITING_API int hlib_aspect_count(void);
HLIB_EDITING_API const char *hlib_aspect_name(int index);
HLIB_EDITING_API float hlib_aspect_ratio(int index);
/* Even pixel size for any width / height ratio: the shorter side is short_side. */
HLIB_EDITING_API void hlib_export_size_ratio(int short_side, float ratio, int size[2]);
/* The bitrate step that suits a resolution and frame rate. */
HLIB_EDITING_API int hlib_export_recommended_mbps_step(int short_side, int frame_rate);
/* Expected file size with 192 kbit/s sound. */
HLIB_EDITING_API long long hlib_export_bytes(long long duration_ms, int mbps);

/*
 * GLSL ES 1.00 function `vec4 sharpAt(vec2 uv, vec2 texel)`: Catmull-Rom resampling in nine bilinear taps, which keeps
 * edges crisp when a picture is enlarged. The caller defines `vec4 sourceAt(vec2 uv)` above it. texel = 1 / size.
 */
HLIB_EDITING_API const char *hlib_scale_glsl(void);

/*
 * Colour adjustment. An adjustment is HLIB_ADJUST_COUNT numbers, each from the range below; 0 changes nothing (fade and
 * sepia start at 0 too). The result is one 4x5 colour matrix, rows being red, green, blue and alpha, columns red, green,
 * blue, alpha and an offset, all in 0..1 units: a view takes it as a ColorMatrix (offset times 255), a shader as a
 * mat3 and a vec3.
 */
#define HLIB_ADJUST_COUNT 8
enum { HLIB_ADJUST_BRIGHTNESS, HLIB_ADJUST_CONTRAST, HLIB_ADJUST_SATURATION, HLIB_ADJUST_TEMPERATURE,
       HLIB_ADJUST_TINT, HLIB_ADJUST_HUE, HLIB_ADJUST_FADE, HLIB_ADJUST_SEPIA };

HLIB_EDITING_API const char *hlib_adjust_name(int which);
/* range = {lowest, highest}. */
HLIB_EDITING_API void hlib_adjust_range(int which, float range[2]);
HLIB_EDITING_API void hlib_adjust_matrix(const float values[HLIB_ADJUST_COUNT], float matrix[20]);

/* Looks: filter 0 is "Original". Strength 0..1 blends from no change to the full look. */
HLIB_EDITING_API int hlib_filter_count(void);
HLIB_EDITING_API const char *hlib_filter_name(int filter);
HLIB_EDITING_API void hlib_filter_values(int filter, float strength, float values[HLIB_ADJUST_COUNT]);

/*
 * The look shader: masks, sharpen, denoise, motion blur and the colour matrix in one function, `vec4 lookApply(vec2 d)`,
 * shared by the GPU exporter and the preview so both show the same picture. See Look.cpp for what the host defines.
 * A look is HLIB_LOOK_COUNT numbers: mask kind, feather 0..1, invert 0/1, size 0..1, mask x, mask y (0..1 across the
 * frame), turn (0..1 of a full turn), sharpen 0..1, denoise 0..1, motion blur 0..1.
 */
#define HLIB_LOOK_COUNT 10
HLIB_EDITING_API const char *hlib_look_glsl(void);
HLIB_EDITING_API int hlib_mask_count(void);
HLIB_EDITING_API const char *hlib_mask_name(int kind);

/*
 * Video repair on packed I420 frames (w*h luma, then w/2*h/2 U and V; w and h even).
 * mean_luma: average luma 0..255.
 * motion: where `cur` sits relative to `prev` as {dx, dy} in pixels, by block matching on a quarter-size copy.
 * transform: dst(p) = src(zoom about the centre, moved by -dx,-dy); luma is multiplied by gain. Edges clamp.
 */
HLIB_EDITING_API float hlib_video_mean_luma(const unsigned char *frame, int w, int h);
HLIB_EDITING_API void hlib_video_motion(const unsigned char *prev, const unsigned char *cur, int w, int h, float out[2]);
HLIB_EDITING_API void hlib_video_transform(const unsigned char *src, unsigned char *dst, int w, int h, float dx, float dy,
                                           float zoom, float gain);

/*
 * Combo animations: a movement that loops for as long as a clip is on screen. out = {dx, dy, scale multiplier,
 * extra clockwise degrees, opacity multiplier}; dx and dy are fractions of the canvas. Kind 0 changes nothing.
 */
HLIB_EDITING_API int hlib_combo_count(void);
HLIB_EDITING_API const char *hlib_combo_name(int kind);
HLIB_EDITING_API void hlib_combo_at(int kind, long long ms, float out[5]);

#ifdef __cplusplus
}
#endif
#endif
