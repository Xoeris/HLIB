#include "HLIB/Imaging/Transition.h"

#include <cmath>
#include <cstdio>
#include <cstring>

static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); failures++; } } while (0)

int main() {
    float v[HLIB_FX_UNIFORMS];
    // Start and end of the Voltrix blackhole on a 300x400 canvas (half diagonal 250).
    hlib_transition_uniforms(HLIB_FX_BLACKHOLE, 0.0f, 300, 400, v);
    CHECK(std::fabs(v[2] - 0.024f * 250) < 0.01f);
    CHECK(std::fabs(v[4] - 0.45f) < 0.001f);
    CHECK(v[3] == 0.0f && v[5] == 1.0f);
    hlib_transition_uniforms(HLIB_FX_BLACKHOLE, 1.0f, 300, 400, v);
    CHECK(std::fabs(v[2] - 1.444f * 250) < 0.01f);
    CHECK(v[4] == 0.0f && v[5] == 0.0f && std::fabs(v[3] - 1.0f) < 0.001f);

    int fx = 0;
    float p = 0;
    CHECK(hlib_transition_at(0, 4000, 0, 0, HLIB_FX_FADE, 1000, HLIB_FX_ZOOM, 1000, 0, 0, &fx, &p) == HLIB_ROLE_IN);
    CHECK(fx == HLIB_FX_FADE && p == 0.0f);
    CHECK(hlib_transition_at(2000, 4000, 0, 0, HLIB_FX_FADE, 1000, HLIB_FX_ZOOM, 1000, 0, 0, &fx, &p) == HLIB_ROLE_NONE);
    CHECK(hlib_transition_at(3500, 4000, 0, 0, HLIB_FX_FADE, 1000, HLIB_FX_ZOOM, 1000, 0, 0, &fx, &p) == HLIB_ROLE_OUT);
    CHECK(fx == HLIB_FX_ZOOM && std::fabs(p - 0.5f) < 0.001f);
    // One second before the cut and one second after it, meeting at one half.
    CHECK(hlib_transition_at(2999, 4000, 0, 0, 0, 0, 0, 0, HLIB_FX_BLUR, 5000, &fx, &p) == HLIB_ROLE_NONE);
    CHECK(hlib_transition_at(3000, 4000, 0, 0, 0, 0, 0, 0, HLIB_FX_BLUR, 5000, &fx, &p) == HLIB_ROLE_BETWEEN_NEXT);
    CHECK(fx == HLIB_FX_BLUR && p == 0.0f);
    CHECK(hlib_transition_at(0, 5000, HLIB_FX_BLUR, 4000, HLIB_FX_FADE, 700, 0, 0, 0, 0, &fx, &p) == HLIB_ROLE_BETWEEN);
    CHECK(fx == HLIB_FX_BLUR && std::fabs(p - 0.5f) < 0.001f);
    CHECK(hlib_transition_at(1000, 5000, HLIB_FX_BLUR, 4000, 0, 0, 0, 0, 0, 0, &fx, &p) == HLIB_ROLE_NONE);
    // A short neighbour shortens both halves.
    CHECK(hlib_transition_at(400, 5000, HLIB_FX_BLUR, 1000, 0, 0, 0, 0, 0, 0, &fx, &p) == HLIB_ROLE_BETWEEN);
    CHECK(std::fabs(p - 0.9f) < 0.001f);

    CHECK(std::strstr(hlib_transition_glsl(), "void main") != nullptr);
    CHECK(std::strstr(hlib_transition_sksl(), "uniform shader uTo") != nullptr);
    if (!failures) std::printf("transition tests passed\n");
    return failures ? 1 : 0;
}
