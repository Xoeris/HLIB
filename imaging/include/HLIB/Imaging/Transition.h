/* HLIB.Imaging.Transition: video and layer transitions. One shader and one timeline for every platform. */
#ifndef HLIB_TRANSITION_H
#define HLIB_TRANSITION_H

#ifdef _WIN32
#define HLIB_TRANSITION_API __declspec(dllexport)
#else
#define HLIB_TRANSITION_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

enum {
    HLIB_FX_NONE = 0,
    HLIB_FX_FADE = 1,
    HLIB_FX_SLIDE = 2,
    HLIB_FX_BLUR = 3,
    HLIB_FX_ZOOM = 4,
    HLIB_FX_BLACKHOLE = 5
};

/* Which of an item's three effects is running. */
enum {
    HLIB_ROLE_NONE = 0,
    HLIB_ROLE_BETWEEN = 1, /* from the item before this one */
    HLIB_ROLE_IN = 2,      /* from nothing */
    HLIB_ROLE_OUT = 3      /* to nothing */
};

#define HLIB_FX_UNIFORMS 10

/* GLSL ES 1.00 fragment shader. Textures uFrom and uTo are premultiplied, the varying is vUv (origin bottom left). */
HLIB_TRANSITION_API const char *hlib_transition_glsl(void);
/* The same effect for SkSL and AGSL. Children uFrom and uTo are premultiplied, in canvas pixels. */
HLIB_TRANSITION_API const char *hlib_transition_sksl(void);
/* One effect only. Skia's CPU backend runs every branch, so desktop compiles one shader per effect. */
HLIB_TRANSITION_API const char *hlib_transition_sksl_for(int effect);

/* Default length in milliseconds. */
HLIB_TRANSITION_API int hlib_transition_default_ms(int effect);

/*
 * Shader values at progress 0..1 on a width x height canvas:
 * [0] uEffect, [1] uProgress, [2..5] uHole, [6] uTime, [7..9] uTint.
 */
HLIB_TRANSITION_API void hlib_transition_uniforms(int effect, float progress, float width, float height,
                                                  float out[HLIB_FX_UNIFORMS]);

/*
 * The effect running offset_ms into an item of length_ms. A transition from the previous item replaces the In effect.
 * Returns the role; writes the effect and its progress.
 */
HLIB_TRANSITION_API int hlib_transition_at(long long offset_ms, long long length_ms,
                                           int between, int between_ms, int in, int in_ms, int out, int out_ms,
                                           int *effect, float *progress);

#ifdef __cplusplus
}
#endif
#endif
