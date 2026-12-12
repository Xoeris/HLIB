#pragma once
#include <cstddef>
#include <cstdint>

namespace HLIB::Audio {

enum class VoiceMode { None = 0, ReduceNoise = 1, Enhance = 2, Loudness = 3, Isolate = 4 };

constexpr std::size_t kVoiceStateSize = 16;

const char *voiceName(int mode);
int voiceCount();

/** Processes interleaved stereo 16-bit samples in place. `state` (kVoiceStateSize floats, zeroed first) carries filters. */
void voiceProcess(int mode, float *state, std::int16_t *samples, std::size_t count);

}  // namespace HLIB::Audio
