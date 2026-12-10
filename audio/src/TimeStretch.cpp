#include "HLIB/Audio/TimeStretch.hpp"

#include <algorithm>
#include <cmath>

namespace HLIB::Audio {
namespace {
constexpr long kHop = 1024;    // output frames per piece, about 21 ms
constexpr long kSearch = 512;  // how far a piece may move to line its waveform up

// How alike the input at `a` and at `b` is, over one piece (normalised cross-correlation of the mono sum).
double similarity(const std::vector<std::int16_t>& in, long a, long b) {
    double dot = 0.0, energy = 1.0;
    for (long i = 0; i < kHop; i += 4) {
        const double x = in[(a + i) * 2] + in[(a + i) * 2 + 1];
        const double y = in[(b + i) * 2] + in[(b + i) * 2 + 1];
        dot += x * y;
        energy += y * y;
    }
    return dot / std::sqrt(energy);
}
}  // namespace

TimeStretcher::TimeStretcher(double speed) : speed_(std::clamp(speed, 0.1, 8.0)) {}

void TimeStretcher::process(const std::int16_t* in, std::size_t frames, std::vector<std::int16_t>& out) {
    input_.insert(input_.end(), in, in + frames * 2);
    for (;;) {
        const long available = static_cast<long>(input_.size() / 2);
        const long nominal = std::lround(nominal_);
        if (continuation_ + kHop > available || nominal + kSearch + kHop > available) break;

        long best = std::max(0L, nominal);
        if (best != continuation_) {
            double score = -1e300;
            for (long at = std::max(0L, nominal - kSearch); at <= nominal + kSearch; at += 2) {
                const double s = similarity(input_, continuation_, at);
                if (s > score) {
                    score = s;
                    best = at;
                }
            }
        }
        // Fade from where the last piece was heading into the new one.
        for (long i = 0; i < kHop; ++i) {
            const float w = static_cast<float>(i) / kHop;
            for (int c = 0; c < 2; ++c) {
                const float from = input_[(continuation_ + i) * 2 + c];
                const float to = input_[(best + i) * 2 + c];
                out.push_back(static_cast<std::int16_t>(std::lround(from + (to - from) * w)));
            }
        }
        continuation_ = best + kHop;
        nominal_ += kHop * speed_;

        // Drop input that no later piece can reach.
        const long drop = std::min(continuation_, std::lround(nominal_) - kSearch);
        if (drop > 0 && drop <= static_cast<long>(input_.size() / 2)) {
            input_.erase(input_.begin(), input_.begin() + drop * 2);
            continuation_ -= drop;
            nominal_ -= static_cast<double>(drop);
        }
    }
}

}  // namespace HLIB::Audio
