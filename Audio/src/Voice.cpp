#include "HLIB/Audio/Voice.hpp"

#include <algorithm>
#include <cmath>

namespace HLIB::Audio {

static const char *kNames[] = {"None", "Reduce noise", "Enhance voice", "Loudness", "Isolate voice"};

int voiceCount() { return 5; }

const char *voiceName(int mode) { return kNames[std::min(4, std::max(0, mode))]; }

namespace {
constexpr float kRate = 48000.f;
float coeff(float hz) { return 1.f - std::exp(-6.2831853f * hz / kRate); }
}  // namespace

/*
 * State layout: [0,1] high-pass low-pass memory per channel, [2,3] low-pass memory for the voice band,
 * [4,5] presence band memory, [6] envelope, [7] gate gain, [8] loudness gain.
 */
void voiceProcess(int mode, float *st, std::int16_t *x, std::size_t count) {
    if (mode <= 0 || !st) return;
    const float hp = coeff(mode == 4 ? 140.f : 90.f);
    const float lp = coeff(4200.f);
    const float presence = coeff(1800.f);
    const float attack = coeff(60.f), release = coeff(6.f);
    const float gateOpen = mode == 4 ? 0.02f : mode == 1 ? 0.012f : 0.008f;
    if (st[8] == 0.f) st[8] = 1.f;
    for (std::size_t i = 0; i + 1 < count; i += 2) {
        float peak = 0.f;
        float v[2];
        for (int c = 0; c < 2; c++) {
            float s = x[i + c] / 32768.f;
            st[c] += hp * (s - st[c]);          // low rumble
            s -= st[c];
            if (mode == 4 || mode == 1) { st[2 + c] += lp * (s - st[2 + c]); s = st[2 + c]; }
            if (mode == 2) {
                st[4 + c] += presence * (s - st[4 + c]);
                s += 0.9f * (s - st[4 + c]);     // lift everything above the presence corner
            }
            v[c] = s;
            peak = std::max(peak, std::fabs(s));
        }
        const float k = peak > st[6] ? attack : release;
        st[6] += k * (peak - st[6]);
        float gain = 1.f;
        if (mode != 3) {
            const float want = st[6] >= gateOpen ? 1.f : std::pow(st[6] / gateOpen, 2.f);
            st[7] += coeff(want > st[7] ? 80.f : 12.f) * (want - st[7]);
            gain = st[7];
        } else {
            const float target = 0.14f / std::max(st[6], 0.003f);
            st[8] += coeff(1.5f) * (std::min(8.f, std::max(0.5f, target)) - st[8]);
            gain = st[8];
        }
        for (int c = 0; c < 2; c++) {
            const float o = std::tanh(v[c] * gain * (mode == 2 ? 1.2f : 1.f)) * 32767.f;
            x[i + c] = static_cast<std::int16_t>(o);
        }
    }
}

}  // namespace HLIB::Audio
