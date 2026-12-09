#include <stdio.h>
#include <string.h>
#include "HLIB/hlib_imaging.h"

int main(void) {
    hlib_imaging_comp* comp = NULL;
    if (hlib_imaging_create(HLIB_ABI_VERSION, 1920, 1080, 60.0, &comp) != HLIB_OK || !comp) {
        fprintf(stderr, "FAIL: hlib_imaging_create\n");
        return 1;
    }

    int32_t tr = hlib_imaging_add_track(comp, "Video 1", HLIB_TRACK_VIDEO);
    int32_t cl = hlib_imaging_add_clip(comp, tr, "Hero Clip", "media/hero.mp4", 0.0, 8.0, 0xFF00D4E0u);
    int32_t cl2 = hlib_imaging_split_clip(comp, tr, cl, 3.0);
    if (cl <= 0 || cl2 <= 0) {
        fprintf(stderr, "FAIL: add/split clip\n");
        hlib_imaging_destroy(comp);
        return 1;
    }

    hlib_imaging_set_keyframe(comp, tr, cl, "opacity", 0.0, 0.2f, HLIB_EASING_LINEAR);
    hlib_imaging_set_keyframe(comp, tr, cl, "opacity", 2.0, 1.0f, HLIB_EASING_LINEAR);
    float op = hlib_imaging_eval_property(comp, tr, cl, "opacity", 1.0, 0.0f);
    if (op < 0.59f || op > 0.61f) {
        fprintf(stderr, "FAIL: eval opacity=%.3f\n", op);
        hlib_imaging_destroy(comp);
        return 1;
    }

    uint8_t rgba[64 * 36 * 4];
    memset(rgba, 0, sizeof(rgba));
    if (hlib_imaging_render_frame(comp, 1.0, 64, 36, rgba) != HLIB_OK || rgba[(18 * 64 + 32) * 4 + 3] != 255) {
        fprintf(stderr, "FAIL: render_frame\n");
        hlib_imaging_destroy(comp);
        return 1;
    }

    hlib_imaging_destroy(comp);
    printf("HLIB Imaging C ABI test passed.\n");
    return 0;
}
