// HLIB.Audio: changes how fast sound plays without changing its pitch (WSOLA), for sped-up and slow-motion clips.
// Works on the mix format (48 kHz, stereo, interleaved).
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace HLIB::Audio {

class TimeStretcher {
public:
    // `speed` 2 plays twice as fast (half as long); it is kept within 0.1..8.
    explicit TimeStretcher(double speed);

    // Takes `frames` more input frames and appends whatever output is now ready to `out`.
    void process(const std::int16_t* in, std::size_t frames, std::vector<std::int16_t>& out);

private:
    double speed_;
    std::vector<std::int16_t> input_;  // not yet used up
    double nominal_ = 0.0;             // where the next piece should come from, in frames of input_
    long continuation_ = 0;            // where the previous piece would carry on
};

}  // namespace HLIB::Audio
