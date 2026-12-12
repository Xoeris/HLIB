#include "HLIB/Imaging/Editing.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

using Matrix = float[5][5];

void identity(Matrix m) {
    std::memset(m, 0, sizeof(Matrix));
    for (int i = 0; i < 5; i++) m[i][i] = 1;
}

/* out = a * b: b is applied first. */
void multiply(Matrix out, const Matrix a, const Matrix b) {
    Matrix r;
    for (int i = 0; i < 5; i++)
        for (int j = 0; j < 5; j++) {
            float sum = 0;
            for (int k = 0; k < 5; k++) sum += a[i][k] * b[k][j];
            r[i][j] = sum;
        }
    std::memcpy(out, r, sizeof(Matrix));
}

const float kRed = 0.2126f, kGreen = 0.7152f, kBlue = 0.0722f;

struct Range { const char *name; float low, high; };
const Range kRanges[HLIB_ADJUST_COUNT] = {
    {"Brightness", -1, 1}, {"Contrast", -1, 1}, {"Saturation", -1, 1}, {"Temperature", -1, 1},
    {"Tint", -1, 1}, {"Hue", -1, 1}, {"Fade", 0, 1}, {"Sepia", 0, 1},
};

struct Look { const char *name; float values[HLIB_ADJUST_COUNT]; };
/* brightness, contrast, saturation, temperature, tint, hue, fade, sepia */
const Look kLooks[] = {
    {"Original", {0, 0, 0, 0, 0, 0, 0, 0}},
    {"Vivid", {0.03f, 0.15f, 0.45f, 0.05f, 0, 0, 0, 0}},
    {"Warm", {0.03f, 0.05f, 0.1f, 0.4f, 0.05f, 0, 0, 0}},
    {"Cool", {0, 0.05f, 0.05f, -0.4f, 0, 0, 0, 0}},
    {"Cinema", {-0.04f, 0.3f, -0.1f, 0.15f, -0.2f, 0, 0.08f, 0}},
    {"Teal", {0, 0.2f, 0.15f, -0.2f, 0.25f, 0, 0.05f, 0}},
    {"Matte", {0.05f, -0.1f, -0.15f, 0, 0, 0, 0.45f, 0}},
    {"Fade", {0.08f, -0.2f, -0.3f, 0.05f, 0, 0, 0.7f, 0}},
    {"Retro", {0.02f, 0.1f, -0.25f, 0.3f, 0.1f, 0, 0.3f, 0.35f}},
    {"Sepia", {0, 0.05f, 0, 0, 0, 0, 0, 1}},
    {"Mono", {0, 0.1f, -1, 0, 0, 0, 0, 0}},
    {"Noir", {-0.05f, 0.55f, -1, 0, 0, 0, 0, 0}},
    {"Dream", {0.1f, -0.15f, 0.25f, 0.1f, -0.15f, 0, 0.35f, 0}},
    {"Pop", {0.02f, 0.35f, 0.7f, 0, 0, 0, 0, 0}},
};
const int kLookCount = static_cast<int>(sizeof(kLooks) / sizeof(kLooks[0]));

} // namespace

extern "C" {

const char *hlib_adjust_name(int which) {
    return kRanges[std::min(HLIB_ADJUST_COUNT - 1, std::max(0, which))].name;
}

void hlib_adjust_range(int which, float range[2]) {
    const Range &r = kRanges[std::min(HLIB_ADJUST_COUNT - 1, std::max(0, which))];
    range[0] = r.low;
    range[1] = r.high;
}

void hlib_adjust_matrix(const float v[HLIB_ADJUST_COUNT], float out[20]) {
    auto at = [&](int i) { return std::min(kRanges[i].high, std::max(kRanges[i].low, v[i])); };
    Matrix total;
    identity(total);

    {   // Saturation: 0 is grey, 1 is as shot, 2 is twice as vivid.
        const float s = 1 + at(HLIB_ADJUST_SATURATION);
        Matrix m;
        identity(m);
        const float lum[3] = {kRed, kGreen, kBlue};
        for (int row = 0; row < 3; row++)
            for (int col = 0; col < 3; col++) m[row][col] = lum[col] * (1 - s) + (row == col ? s : 0);
        multiply(total, m, total);
    }
    {   // Hue: a turn about the grey axis, up to half a turn either way.
        const float a = at(HLIB_ADJUST_HUE) * 3.14159265f;
        const float c = std::cos(a), s = std::sin(a);
        Matrix m;
        identity(m);
        m[0][0] = kRed + c * (1 - kRed) + s * -kRed;
        m[0][1] = kGreen + c * -kGreen + s * -kGreen;
        m[0][2] = kBlue + c * -kBlue + s * (1 - kBlue);
        m[1][0] = kRed + c * -kRed + s * 0.143f;
        m[1][1] = kGreen + c * (1 - kGreen) + s * 0.140f;
        m[1][2] = kBlue + c * -kBlue + s * -0.283f;
        m[2][0] = kRed + c * -kRed + s * -(1 - kRed);
        m[2][1] = kGreen + c * -kGreen + s * kGreen;
        m[2][2] = kBlue + c * (1 - kBlue) + s * kBlue;
        multiply(total, m, total);
    }
    {   // Temperature warms red and cools blue; tint moves green against magenta.
        const float t = at(HLIB_ADJUST_TEMPERATURE), n = at(HLIB_ADJUST_TINT);
        Matrix m;
        identity(m);
        m[0][0] = (1 + 0.2f * t) * (1 + 0.05f * n);
        m[1][1] = 1 - 0.15f * n;
        m[2][2] = (1 - 0.2f * t) * (1 + 0.05f * n);
        multiply(total, m, total);
    }
    {   // Sepia: a share of the classic brown tone.
        const float q = at(HLIB_ADJUST_SEPIA);
        const float sepia[3][3] = {{0.393f, 0.769f, 0.189f}, {0.349f, 0.686f, 0.168f}, {0.272f, 0.534f, 0.131f}};
        Matrix m;
        identity(m);
        for (int row = 0; row < 3; row++)
            for (int col = 0; col < 3; col++) m[row][col] = sepia[row][col] * q + (row == col ? 1 - q : 0);
        multiply(total, m, total);
    }
    {   // Contrast about middle grey, then brightness as an offset.
        const float k = 1 + at(HLIB_ADJUST_CONTRAST);
        Matrix m;
        identity(m);
        const float offset = 0.5f * (1 - k) + 0.4f * at(HLIB_ADJUST_BRIGHTNESS);
        for (int i = 0; i < 3; i++) {
            m[i][i] = k;
            m[i][4] = offset;
        }
        multiply(total, m, total);
    }
    {   // Fade lifts the blacks and softens the whites.
        const float f = at(HLIB_ADJUST_FADE);
        Matrix m;
        identity(m);
        for (int i = 0; i < 3; i++) {
            m[i][i] = 1 - 0.25f * f;
            m[i][4] = 0.2f * f;
        }
        multiply(total, m, total);
    }
    for (int row = 0; row < 4; row++)
        for (int col = 0; col < 5; col++) out[row * 5 + col] = total[row][col];
}

int hlib_filter_count(void) { return kLookCount; }

const char *hlib_filter_name(int filter) { return kLooks[std::min(kLookCount - 1, std::max(0, filter))].name; }

void hlib_filter_values(int filter, float strength, float values[HLIB_ADJUST_COUNT]) {
    const Look &look = kLooks[std::min(kLookCount - 1, std::max(0, filter))];
    const float s = std::min(1.f, std::max(0.f, strength));
    for (int i = 0; i < HLIB_ADJUST_COUNT; i++) values[i] = look.values[i] * s;
}

} // extern "C"
