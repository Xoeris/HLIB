#include "HLIB/Imaging/Editing.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

float hlib_video_mean_luma(const unsigned char *f, int w, int h) {
    long long sum = 0;
    long long n = 0;
    for (int y = 0; y < h; y += 2)
        for (int x = 0; x < w; x += 2, n++) sum += f[y * w + x];
    return n ? static_cast<float>(sum) / static_cast<float>(n) : 0.f;
}

static void shrink(const unsigned char *f, int w, int h, std::vector<unsigned char> &out, int &sw, int &sh) {
    sw = w / 4;
    sh = h / 4;
    out.resize(static_cast<size_t>(sw) * sh);
    for (int y = 0; y < sh; y++)
        for (int x = 0; x < sw; x++) {
            int s = 0;
            for (int j = 0; j < 4; j++)
                for (int i = 0; i < 4; i++) s += f[(y * 4 + j) * w + x * 4 + i];
            out[static_cast<size_t>(y) * sw + x] = static_cast<unsigned char>(s / 16);
        }
}

void hlib_video_motion(const unsigned char *prev, const unsigned char *cur, int w, int h, float out[2]) {
    out[0] = out[1] = 0.f;
    if (w < 64 || h < 64) return;
    std::vector<unsigned char> a, b;
    int sw, sh;
    shrink(prev, w, h, a, sw, sh);
    shrink(cur, w, h, b, sw, sh);
    const int range = 8, margin = range + 2;
    long long best = -1;
    int bx = 0, by = 0;
    for (int dy = -range; dy <= range; dy++)
        for (int dx = -range; dx <= range; dx++) {
            long long sad = 0;
            for (int y = margin; y < sh - margin; y += 2)
                for (int x = margin; x < sw - margin; x += 2)
                    sad += std::abs(static_cast<int>(b[static_cast<size_t>(y) * sw + x]) -
                                    static_cast<int>(a[static_cast<size_t>(y - dy) * sw + x - dx]));
            // A small bias toward no movement keeps flat scenes still.
            sad += static_cast<long long>(std::abs(dx) + std::abs(dy)) * 8;
            if (best < 0 || sad < best) { best = sad; bx = dx; by = dy; }
        }
    out[0] = static_cast<float>(bx * 4);
    out[1] = static_cast<float>(by * 4);
}

static void warpPlane(const unsigned char *s, unsigned char *d, int w, int h, float dx, float dy, float zoom, float gain,
                      bool luma) {
    const float cx = (w - 1) * 0.5f, cy = (h - 1) * 0.5f;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            float sx = (x - cx) / zoom + cx - dx;
            float sy = (y - cy) / zoom + cy - dy;
            sx = std::min(std::max(sx, 0.f), static_cast<float>(w - 1));
            sy = std::min(std::max(sy, 0.f), static_cast<float>(h - 1));
            const int x0 = static_cast<int>(sx), y0 = static_cast<int>(sy);
            const int x1 = std::min(x0 + 1, w - 1), y1 = std::min(y0 + 1, h - 1);
            const float fx = sx - x0, fy = sy - y0;
            const float top = s[y0 * w + x0] * (1 - fx) + s[y0 * w + x1] * fx;
            const float bot = s[y1 * w + x0] * (1 - fx) + s[y1 * w + x1] * fx;
            float v = top * (1 - fy) + bot * fy;
            if (luma) v = std::min(235.f, std::max(16.f, (v - 16.f) * gain + 16.f));
            d[y * w + x] = static_cast<unsigned char>(v + 0.5f);
        }
}

void hlib_video_transform(const unsigned char *src, unsigned char *dst, int w, int h, float dx, float dy, float zoom,
                          float gain) {
    zoom = std::max(1.f, zoom);
    warpPlane(src, dst, w, h, dx, dy, zoom, gain, true);
    const size_t luma = static_cast<size_t>(w) * h;
    const size_t chroma = static_cast<size_t>(w / 2) * (h / 2);
    for (int p = 0; p < 2; p++)
        warpPlane(src + luma + p * chroma, dst + luma + p * chroma, w / 2, h / 2, dx / 2, dy / 2, zoom, 1.f, false);
}
