#include "HLIB/Audio/Pcm.hpp"

#include <cstdio>
#include <cstdlib>
#include <vector>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

int main() {
    using namespace HLIB::Audio;

    // One second of 44.1 kHz mono becomes one second of 48 kHz stereo, whatever the block size.
    for (std::size_t block : {441u, 1000u, 44100u}) {
        Resampler r(44100, 1);
        std::vector<std::int16_t> in(44100, 1000), out;
        for (std::size_t at = 0; at < in.size(); at += block)
            r.process(in.data() + at, std::min(block, in.size() - at), out);
        CHECK(std::abs(static_cast<long>(out.size() / 2) - 48000) <= 2);
        for (auto s : out) CHECK(s == 1000);
    }

    // Same rate stereo passes through unchanged.
    {
        Resampler r(48000, 2);
        const std::int16_t in[] = {1, -1, 2, -2, 3, -3};
        std::vector<std::int16_t> out;
        r.process(in, 3, out);
        CHECK((out == std::vector<std::int16_t>{1, -1, 2, -2, 3, -3}));
    }

    // Mixing adds, gain scales, and loud sums stay inside 16 bits.
    {
        const std::int16_t src[] = {16384, -16384};
        float bus[2] = {0.0f, 0.0f};
        mixAdd(bus, src, 2, 0.5f);
        std::int16_t out[2];
        limit(bus, out, 2);
        CHECK(std::abs(out[0] - 8192) <= 1 && std::abs(out[1] + 8192) <= 1);
        for (int i = 0; i < 8; ++i) mixAdd(bus, src, 2, 1.0f);
        limit(bus, out, 2);
        CHECK(out[0] > 32000 && out[1] < -32000);
        CHECK(peak(src, 2) == 0.5f);
    }
    std::puts("audio ok");
    return 0;
}
