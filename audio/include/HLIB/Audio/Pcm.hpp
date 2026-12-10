// HLIB.Audio: the portable PCM work of a timeline mixer. No codecs and no devices; the host decodes and plays.
// The mix format is 48 kHz, stereo, interleaved.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace HLIB::Audio {

inline constexpr int kMixRate = 48000;
inline constexpr int kMixChannels = 2;

// Converts 16-bit PCM of any rate and channel count to the mix format, one block at a time (linear interpolation).
// Mono is copied to both sides; with more than two channels the first two are used.
class Resampler {
public:
    Resampler(int sampleRate, int channels);

    // Appends the converted samples of `frames` input frames to `out`.
    void process(const std::int16_t* in, std::size_t frames, std::vector<std::int16_t>& out);

private:
    double step_;
    int channels_;
    double position_ = 0.0;  // in input frames, relative to the previous block's last frame
    std::int16_t last_[2] = {0, 0};
    bool started_ = false;
};

// Adds `count` samples of `src`, scaled by `gain`, onto the mix bus (full scale is 1.0).
void mixAdd(float* bus, const std::int16_t* src, std::size_t count, float gain);

// Converts the bus to 16-bit. Peaks above 0.9 are bent smoothly below full scale instead of clipping.
void limit(const float* bus, std::int16_t* out, std::size_t count);

// Largest absolute sample as 0..1, for drawing waveforms.
float peak(const std::int16_t* src, std::size_t count);

}  // namespace HLIB::Audio
