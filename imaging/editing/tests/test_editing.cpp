#include "HLIB/Imaging/Editing.h"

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
    std::printf("editing tests passed\n");
    return 0;
}
