#include "HLIB/Audio/Pcm.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace HLIB::Audio {

Resampler::Resampler(int sampleRate, int channels)
    : step_(static_cast<double>(std::max(sampleRate, 1)) / kMixRate), channels_(std::max(channels, 1)) {}

void Resampler::process(const std::int16_t* in, std::size_t frames, std::vector<std::int16_t>& out) {
    if (frames == 0) return;
    const int right = channels_ > 1 ? 1 : 0;
    if (!started_) {
        last_[0] = in[0];
        last_[1] = in[right];
        started_ = true;
        position_ = 1.0;  // index 0 is `last_`, index 1 the first frame of this block
    }
    auto sample = [&](std::size_t index, int side) -> double {
        if (index == 0) return last_[side];
        return in[(index - 1) * static_cast<std::size_t>(channels_) + (side ? right : 0)];
    };
    while (position_ <= static_cast<double>(frames)) {
        const auto base = static_cast<std::size_t>(position_);
        const double t = position_ - static_cast<double>(base);
        const std::size_t next = std::min(base + 1, frames);
        for (int side = 0; side < kMixChannels; ++side) {
            const double a = sample(base, side);
            const double b = sample(next, side);
            out.push_back(static_cast<std::int16_t>(std::lround(a + (b - a) * t)));
        }
        position_ += step_;
    }
    position_ -= static_cast<double>(frames);
    last_[0] = in[(frames - 1) * static_cast<std::size_t>(channels_)];
    last_[1] = in[(frames - 1) * static_cast<std::size_t>(channels_) + right];
}

void mixAdd(float* bus, const std::int16_t* src, std::size_t count, float gain) {
    const float scale = gain / 32768.0f;
    for (std::size_t i = 0; i < count; ++i) bus[i] += static_cast<float>(src[i]) * scale;
}

void limit(const float* bus, std::int16_t* out, std::size_t count) {
    constexpr float knee = 0.9f;
    constexpr float room = 1.0f - knee;
    for (std::size_t i = 0; i < count; ++i) {
        float v = bus[i];
        const float magnitude = std::fabs(v);
        if (magnitude > knee) v = std::copysign(knee + room * std::tanh((magnitude - knee) / room), v);
        out[i] = static_cast<std::int16_t>(std::lround(std::clamp(v, -1.0f, 1.0f) * 32767.0f));
    }
}

float peak(const std::int16_t* src, std::size_t count) {
    int top = 0;
    for (std::size_t i = 0; i < count; ++i) top = std::max(top, std::abs(static_cast<int>(src[i])));
    return static_cast<float>(top) / 32768.0f;
}

}  // namespace HLIB::Audio
