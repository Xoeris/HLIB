#include "HLIB/Imaging/Editing.h"

#include <cmath>
#include <cstdio>

#define CHECK(x) do { if (!(x)) { std::printf("failed line %d: %s\n", __LINE__, #x); return 1; } } while (0)

int main() {
    // A clip of 4 s starting 2 s into 10 s of media.
    long long c[3] = {0, 4000, 2000};
    hlib_trim(1, 1000, 10000, 1.0, 1, c);                 // cut a second off the front
    CHECK(c[0] == 0 && c[1] == 3000 && c[2] == 3000);
    hlib_trim(1, -9000, 10000, 1.0, 1, c);                // pull back: only to the start of the media
    CHECK(c[1] == 6000 && c[2] == 0);
    hlib_trim(0, 99999, 10000, 1.0, 1, c);                // extend: only to its end
    CHECK(c[1] == 10000);
    hlib_trim(0, -99999, 10000, 1.0, 1, c);
    CHECK(c[1] == HLIB_TRIM_MIN_MS);
    long long slow[3] = {0, 4000, 0};
    hlib_trim(0, 99999, 3000, 0.5, 1, slow);              // half speed doubles what the media covers
    CHECK(slow[1] == 6000);
    long long title[3] = {500, 3000, 0};
    hlib_trim(1, -2000, 0, 1.0, 0, title);                // a title stops at the start of the timeline
    CHECK(title[0] == 0 && title[1] == 3500 && title[2] == 0);

    int size[2];
    hlib_export_size(1080, 0, size);
    CHECK(size[0] == 1920 && size[1] == 1080);
    hlib_export_size(480, 1, size);
    CHECK(size[0] == 480 && size[1] == 854);
    hlib_export_size(2160, 0, size);
    CHECK(size[0] == 3840 && size[1] == 2160);
    CHECK(hlib_export_mbps(hlib_export_recommended_mbps_step(720, 30)) == 10);
    CHECK(hlib_export_mbps(hlib_export_recommended_mbps_step(1080, 60)) == 50);
    CHECK(hlib_export_bytes(80000, 10) == 101920000);
    // Adjusting.
    float none[HLIB_ADJUST_COUNT] = {0}, m[20];
    hlib_adjust_matrix(none, m);
    for (int row = 0; row < 4; row++)
        for (int col = 0; col < 5; col++) CHECK(std::fabs(m[row * 5 + col] - (row == col ? 1.f : 0.f)) < 1e-5f);
    float grey[HLIB_ADJUST_COUNT] = {0};
    grey[HLIB_ADJUST_SATURATION] = -1;
    hlib_adjust_matrix(grey, m);
    // Pure red comes out as equal red, green and blue.
    CHECK(std::fabs(m[0] - m[5]) < 1e-5f && std::fabs(m[5] - m[10]) < 1e-5f);
    float bright[HLIB_ADJUST_COUNT] = {0};
    bright[HLIB_ADJUST_BRIGHTNESS] = 1;
    hlib_adjust_matrix(bright, m);
    CHECK(m[4] > 0.3f);
    float warm[HLIB_ADJUST_COUNT] = {0};
    warm[HLIB_ADJUST_TEMPERATURE] = 1;
    hlib_adjust_matrix(warm, m);
    CHECK(m[0] > 1 && m[12] < 1);
    float turned[HLIB_ADJUST_COUNT] = {0};
    turned[HLIB_ADJUST_HUE] = 1;           // half a turn: grey stays grey
    hlib_adjust_matrix(turned, m);
    CHECK(std::fabs(m[0] + m[1] + m[2] - 1) < 1e-4f && std::fabs(m[5] + m[6] + m[7] - 1) < 1e-4f);
    CHECK(hlib_filter_count() >= 10);
    float look[HLIB_ADJUST_COUNT];
    hlib_filter_values(0, 1, look);
    for (float v : look) CHECK(v == 0);
    hlib_filter_values(10, 0.5f, look);
    CHECK(std::fabs(look[HLIB_ADJUST_SATURATION] + 0.5f) < 1e-6f);
    float combo[5];
    hlib_combo_at(0, 1234, combo);
    CHECK(combo[0] == 0 && combo[2] == 1 && combo[4] == 1);
    hlib_combo_at(1, 1000, combo);
    CHECK(std::fabs(combo[3] - 90.f) < 1e-3f);
    CHECK(hlib_combo_count() >= 6 && hlib_mask_count() == 6);
    std::printf("editing tests passed\n");
    return 0;
}
