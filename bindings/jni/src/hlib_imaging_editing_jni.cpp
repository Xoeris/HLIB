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

JNIEXPORT jint JNICALL Java_hlib_imaging_Editing_comboCount(JNIEnv *, jclass) { return hlib_combo_count(); }

JNIEXPORT jstring JNICALL Java_hlib_imaging_Editing_comboName(JNIEnv *env, jclass, jint kind) {
    return env->NewStringUTF(hlib_combo_name(kind));
}

JNIEXPORT jfloatArray JNICALL Java_hlib_imaging_Editing_comboAt(JNIEnv *env, jclass, jint kind, jlong ms) {
    float out[5];
    hlib_combo_at(kind, ms, out);
    jfloatArray result = env->NewFloatArray(5);
    env->SetFloatArrayRegion(result, 0, 5, out);
    return result;
}

JNIEXPORT jstring JNICALL Java_hlib_imaging_Editing_lookGlsl(JNIEnv *env, jclass) {
    return env->NewStringUTF(hlib_look_glsl());
}

JNIEXPORT jint JNICALL Java_hlib_imaging_Editing_maskCount(JNIEnv *, jclass) { return hlib_mask_count(); }

JNIEXPORT jstring JNICALL Java_hlib_imaging_Editing_maskName(JNIEnv *env, jclass, jint kind) {
    return env->NewStringUTF(hlib_mask_name(kind));
}

JNIEXPORT jint JNICALL Java_hlib_imaging_Editing_aspectCount(JNIEnv *, jclass) { return hlib_aspect_count(); }

JNIEXPORT jstring JNICALL Java_hlib_imaging_Editing_aspectName(JNIEnv *env, jclass, jint i) {
    return env->NewStringUTF(hlib_aspect_name(i));
}

JNIEXPORT jfloat JNICALL Java_hlib_imaging_Editing_aspectRatio(JNIEnv *, jclass, jint i) { return hlib_aspect_ratio(i); }

JNIEXPORT jintArray JNICALL Java_hlib_imaging_Editing_sizeFor(JNIEnv *env, jclass, jint shortSide, jfloat ratio) {
    int size[2];
    hlib_export_size_ratio(shortSide, ratio, size);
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

JNIEXPORT jstring JNICALL Java_hlib_imaging_Editing_adjustName(JNIEnv *env, jclass, jint which) {
    return env->NewStringUTF(hlib_adjust_name(which));
}

JNIEXPORT jfloatArray JNICALL Java_hlib_imaging_Editing_adjustRange(JNIEnv *env, jclass, jint which) {
    float range[2];
    hlib_adjust_range(which, range);
    jfloatArray result = env->NewFloatArray(2);
    env->SetFloatArrayRegion(result, 0, 2, range);
    return result;
}

JNIEXPORT jfloatArray JNICALL Java_hlib_imaging_Editing_adjustMatrix(JNIEnv *env, jclass, jfloatArray values) {
    float v[HLIB_ADJUST_COUNT], m[20];
    env->GetFloatArrayRegion(values, 0, HLIB_ADJUST_COUNT, v);
    hlib_adjust_matrix(v, m);
    jfloatArray result = env->NewFloatArray(20);
    env->SetFloatArrayRegion(result, 0, 20, m);
    return result;
}

JNIEXPORT jint JNICALL Java_hlib_imaging_Editing_filterCount(JNIEnv *, jclass) { return hlib_filter_count(); }

JNIEXPORT jstring JNICALL Java_hlib_imaging_Editing_filterName(JNIEnv *env, jclass, jint filter) {
    return env->NewStringUTF(hlib_filter_name(filter));
}

JNIEXPORT jfloatArray JNICALL Java_hlib_imaging_Editing_filterValues(JNIEnv *env, jclass, jint filter, jfloat strength) {
    float v[HLIB_ADJUST_COUNT];
    hlib_filter_values(filter, strength, v);
    jfloatArray result = env->NewFloatArray(HLIB_ADJUST_COUNT);
    env->SetFloatArrayRegion(result, 0, HLIB_ADJUST_COUNT, v);
    return result;
}

JNIEXPORT jfloat JNICALL Java_hlib_imaging_Editing_videoMean(JNIEnv *env, jclass, jbyteArray frame, jint w, jint h) {
    auto *f = static_cast<unsigned char *>(env->GetPrimitiveArrayCritical(frame, nullptr));
    float m = f ? hlib_video_mean_luma(f, w, h) : 0.f;
    if (f) env->ReleasePrimitiveArrayCritical(frame, f, JNI_ABORT);
    return m;
}

JNIEXPORT jfloatArray JNICALL Java_hlib_imaging_Editing_videoMotion(JNIEnv *env, jclass, jbyteArray prev, jbyteArray cur,
                                                                    jint w, jint h) {
    float out[2] = {0, 0};
    auto *a = static_cast<unsigned char *>(env->GetPrimitiveArrayCritical(prev, nullptr));
    auto *b = static_cast<unsigned char *>(env->GetPrimitiveArrayCritical(cur, nullptr));
    if (a && b) hlib_video_motion(a, b, w, h, out);
    if (b) env->ReleasePrimitiveArrayCritical(cur, b, JNI_ABORT);
    if (a) env->ReleasePrimitiveArrayCritical(prev, a, JNI_ABORT);
    jfloatArray result = env->NewFloatArray(2);
    env->SetFloatArrayRegion(result, 0, 2, out);
    return result;
}

JNIEXPORT void JNICALL Java_hlib_imaging_Editing_videoTransform(JNIEnv *env, jclass, jbyteArray src, jbyteArray dst,
                                                                jint w, jint h, jfloat dx, jfloat dy, jfloat zoom,
                                                                jfloat gain) {
    auto *s = static_cast<unsigned char *>(env->GetPrimitiveArrayCritical(src, nullptr));
    auto *d = static_cast<unsigned char *>(env->GetPrimitiveArrayCritical(dst, nullptr));
    if (s && d) hlib_video_transform(s, d, w, h, dx, dy, zoom, gain);
    if (d) env->ReleasePrimitiveArrayCritical(dst, d, 0);
    if (s) env->ReleasePrimitiveArrayCritical(src, s, JNI_ABORT);
}

JNIEXPORT jstring JNICALL Java_hlib_imaging_Editing_scaleGlsl(JNIEnv *env, jclass) {
    return env->NewStringUTF(hlib_scale_glsl());
}

}
