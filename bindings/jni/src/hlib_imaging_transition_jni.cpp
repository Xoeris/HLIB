#include <jni.h>

#include "HLIB/Imaging/Transition.h"

extern "C" {

JNIEXPORT jstring JNICALL Java_hlib_imaging_Transition_glsl(JNIEnv *env, jclass) {
    return env->NewStringUTF(hlib_transition_glsl());
}

JNIEXPORT jstring JNICALL Java_hlib_imaging_Transition_agsl(JNIEnv *env, jclass) {
    return env->NewStringUTF(hlib_transition_sksl());
}

JNIEXPORT jint JNICALL Java_hlib_imaging_Transition_defaultMs(JNIEnv *, jclass, jint effect) {
    return hlib_transition_default_ms(effect);
}

JNIEXPORT void JNICALL Java_hlib_imaging_Transition_uniforms(JNIEnv *env, jclass, jint effect, jfloat progress,
                                                                jfloat width, jfloat height, jfloatArray out) {
    if (env->GetArrayLength(out) < HLIB_FX_UNIFORMS) return;
    float values[HLIB_FX_UNIFORMS];
    hlib_transition_uniforms(effect, progress, width, height, values);
    env->SetFloatArrayRegion(out, 0, HLIB_FX_UNIFORMS, values);
}

JNIEXPORT jint JNICALL Java_hlib_imaging_Transition_at(JNIEnv *env, jclass, jlong offset, jlong length,
                                                       jint between, jlong prevLength, jint in, jint inMs,
                                                       jint out, jint outMs, jint next, jlong nextLength,
                                                       jfloatArray result) {
    int effect = 0;
    float progress = 0;
    const int role = hlib_transition_at(offset, length, between, prevLength, in, inMs, out, outMs, next, nextLength,
                                        &effect, &progress);
    const float values[2] = {static_cast<float>(effect), progress};
    env->SetFloatArrayRegion(result, 0, 2, values);
    return role;
}

JNIEXPORT jstring JNICALL Java_hlib_imaging_Transition_icon(JNIEnv *env, jclass, jint effect, jboolean filled) {
    return env->NewStringUTF(hlib_transition_icon(effect, filled ? 1 : 0));
}

}
