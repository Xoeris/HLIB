#include <jni.h>

#include <cstdint>
#include <vector>

#include "HLIB/Audio/Pcm.hpp"
#include "HLIB/Audio/TimeStretch.hpp"
#include "HLIB/Audio/Voice.hpp"

namespace {
struct Handle {
    HLIB::Audio::Resampler resampler;
    int channels;
    std::vector<std::int16_t> in;
    std::vector<std::int16_t> out;
};

struct Stretch {
    HLIB::Audio::TimeStretcher stretcher;
    std::vector<std::int16_t> in;
    std::vector<std::int16_t> out;
};

bool inRange(JNIEnv* env, jarray array, jint offset, jint count) {
    return array && offset >= 0 && count >= 0 && offset <= env->GetArrayLength(array) - count;
}
}  // namespace

extern "C" {

JNIEXPORT jlong JNICALL Java_hlib_audio_HlibAudio_nativeResamplerCreate(JNIEnv*, jclass, jint rate, jint channels) {
    const int safe = channels > 0 ? channels : 1;
    return reinterpret_cast<jlong>(new Handle{HLIB::Audio::Resampler(rate, safe), safe, {}, {}});
}

JNIEXPORT void JNICALL Java_hlib_audio_HlibAudio_nativeResamplerDestroy(JNIEnv*, jclass, jlong handle) {
    delete reinterpret_cast<Handle*>(handle);
}

JNIEXPORT jshortArray JNICALL Java_hlib_audio_HlibAudio_nativeResamplerProcess(JNIEnv* env, jclass, jlong handle,
                                                                               jshortArray in, jint samples) {
    auto* h = reinterpret_cast<Handle*>(handle);
    if (!h || !inRange(env, in, 0, samples)) return env->NewShortArray(0);
    h->in.resize(static_cast<std::size_t>(samples));
    env->GetShortArrayRegion(in, 0, samples, reinterpret_cast<jshort*>(h->in.data()));
    h->out.clear();
    h->resampler.process(h->in.data(), static_cast<std::size_t>(samples / h->channels), h->out);
    const auto size = static_cast<jsize>(h->out.size());
    jshortArray result = env->NewShortArray(size);
    if (result) env->SetShortArrayRegion(result, 0, size, reinterpret_cast<const jshort*>(h->out.data()));
    return result;
}

JNIEXPORT jlong JNICALL Java_hlib_audio_HlibAudio_nativeStretcherCreate(JNIEnv*, jclass, jfloat speed) {
    return reinterpret_cast<jlong>(new Stretch{HLIB::Audio::TimeStretcher(speed), {}, {}});
}

JNIEXPORT void JNICALL Java_hlib_audio_HlibAudio_nativeStretcherDestroy(JNIEnv*, jclass, jlong handle) {
    delete reinterpret_cast<Stretch*>(handle);
}

JNIEXPORT jshortArray JNICALL Java_hlib_audio_HlibAudio_nativeStretcherProcess(JNIEnv* env, jclass, jlong handle,
                                                                               jshortArray in, jint samples) {
    auto* h = reinterpret_cast<Stretch*>(handle);
    if (!h || !inRange(env, in, 0, samples)) return env->NewShortArray(0);
    h->in.resize(static_cast<std::size_t>(samples));
    env->GetShortArrayRegion(in, 0, samples, reinterpret_cast<jshort*>(h->in.data()));
    h->out.clear();
    h->stretcher.process(h->in.data(), static_cast<std::size_t>(samples / 2), h->out);
    const auto size = static_cast<jsize>(h->out.size());
    jshortArray result = env->NewShortArray(size);
    if (result) env->SetShortArrayRegion(result, 0, size, reinterpret_cast<const jshort*>(h->out.data()));
    return result;
}

JNIEXPORT void JNICALL Java_hlib_audio_HlibAudio_nativeMixAdd(JNIEnv* env, jclass, jfloatArray bus, jint busOffset,
                                                              jshortArray src, jint srcOffset, jint count, jfloat gain) {
    if (!inRange(env, bus, busOffset, count) || !inRange(env, src, srcOffset, count)) return;
    auto* b = static_cast<jfloat*>(env->GetPrimitiveArrayCritical(bus, nullptr));
    auto* s = static_cast<jshort*>(env->GetPrimitiveArrayCritical(src, nullptr));
    if (b && s)
        HLIB::Audio::mixAdd(b + busOffset, reinterpret_cast<const std::int16_t*>(s + srcOffset),
                            static_cast<std::size_t>(count), gain);
    if (s) env->ReleasePrimitiveArrayCritical(src, s, JNI_ABORT);
    if (b) env->ReleasePrimitiveArrayCritical(bus, b, 0);
}

JNIEXPORT void JNICALL Java_hlib_audio_HlibAudio_nativeVoice(JNIEnv* env, jclass, jint mode, jfloatArray state,
                                                             jshortArray pcm, jint count) {
    if (!inRange(env, pcm, 0, count) || env->GetArrayLength(state) < static_cast<jsize>(HLIB::Audio::kVoiceStateSize))
        return;
    auto* st = static_cast<jfloat*>(env->GetPrimitiveArrayCritical(state, nullptr));
    auto* s = static_cast<jshort*>(env->GetPrimitiveArrayCritical(pcm, nullptr));
    if (st && s) HLIB::Audio::voiceProcess(mode, st, reinterpret_cast<std::int16_t*>(s), static_cast<std::size_t>(count));
    if (s) env->ReleasePrimitiveArrayCritical(pcm, s, 0);
    if (st) env->ReleasePrimitiveArrayCritical(state, st, 0);
}

JNIEXPORT jint JNICALL Java_hlib_audio_HlibAudio_nativeVoiceCount(JNIEnv*, jclass) { return HLIB::Audio::voiceCount(); }

JNIEXPORT jstring JNICALL Java_hlib_audio_HlibAudio_nativeVoiceName(JNIEnv* env, jclass, jint mode) {
    return env->NewStringUTF(HLIB::Audio::voiceName(mode));
}

JNIEXPORT void JNICALL Java_hlib_audio_HlibAudio_nativeLimit(JNIEnv* env, jclass, jfloatArray bus, jshortArray out,
                                                             jint count) {
    if (!inRange(env, bus, 0, count) || !inRange(env, out, 0, count)) return;
    auto* b = static_cast<jfloat*>(env->GetPrimitiveArrayCritical(bus, nullptr));
    auto* o = static_cast<jshort*>(env->GetPrimitiveArrayCritical(out, nullptr));
    if (b && o) HLIB::Audio::limit(b, reinterpret_cast<std::int16_t*>(o), static_cast<std::size_t>(count));
    if (o) env->ReleasePrimitiveArrayCritical(out, o, 0);
    if (b) env->ReleasePrimitiveArrayCritical(bus, b, JNI_ABORT);
}

JNIEXPORT jfloat JNICALL Java_hlib_audio_HlibAudio_nativePeak(JNIEnv* env, jclass, jshortArray src, jint offset,
                                                              jint count) {
    if (!inRange(env, src, offset, count)) return 0.0f;
    auto* s = static_cast<jshort*>(env->GetPrimitiveArrayCritical(src, nullptr));
    if (!s) return 0.0f;
    const float value = HLIB::Audio::peak(reinterpret_cast<const std::int16_t*>(s + offset), static_cast<std::size_t>(count));
    env->ReleasePrimitiveArrayCritical(src, s, JNI_ABORT);
    return value;
}

}  // extern "C"
