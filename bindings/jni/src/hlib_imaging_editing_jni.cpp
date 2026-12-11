#include <jni.h>

#include "HLIB/Imaging/Editing.h"

extern "C" {

JNIEXPORT void JNICALL Java_hlib_imaging_Editing_trim(JNIEnv *env, jclass, jboolean left, jlong delta, jlong source,
                                                      jdouble speed, jboolean ripple, jlongArray io) {
    jlong values[3];
    env->GetLongArrayRegion(io, 0, 3, values);
    long long item[3] = {values[0], values[1], values[2]};
    hlib_trim(left, delta, source, speed, ripple, item);
    for (int i = 0; i < 3; i++) values[i] = item[i];
    env->SetLongArrayRegion(io, 0, 3, values);
}

JNIEXPORT jint JNICALL Java_hlib_imaging_Editing_resolution(JNIEnv *, jclass, jint step) { return hlib_export_resolution(step); }
JNIEXPORT jint JNICALL Java_hlib_imaging_Editing_frameRate(JNIEnv *, jclass, jint step) { return hlib_export_frame_rate(step); }
JNIEXPORT jint JNICALL Java_hlib_imaging_Editing_mbps(JNIEnv *, jclass, jint step) { return hlib_export_mbps(step); }

JNIEXPORT jintArray JNICALL Java_hlib_imaging_Editing_size(JNIEnv *env, jclass, jint shortSide, jboolean portrait) {
    int size[2];
    hlib_export_size(shortSide, portrait, size);
    const jint values[2] = {size[0], size[1]};
    jintArray result = env->NewIntArray(2);
    env->SetIntArrayRegion(result, 0, 2, values);
    return result;
}

JNIEXPORT jint JNICALL Java_hlib_imaging_Editing_recommendedMbpsStep(JNIEnv *, jclass, jint shortSide, jint frameRate) {
    return hlib_export_recommended_mbps_step(shortSide, frameRate);
}

JNIEXPORT jlong JNICALL Java_hlib_imaging_Editing_bytes(JNIEnv *, jclass, jlong durationMs, jint mbps) {
    return hlib_export_bytes(durationMs, mbps);
}

JNIEXPORT jstring JNICALL Java_hlib_imaging_Editing_scaleGlsl(JNIEnv *env, jclass) {
    return env->NewStringUTF(hlib_scale_glsl());
}

}
