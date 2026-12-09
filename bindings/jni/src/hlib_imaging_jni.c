#include <jni.h>
#include <stdint.h>
#include "HLIB/hlib_imaging.h"

JNIEXPORT jlong JNICALL Java_hlib_imaging_HlibImaging_nativeCreate(JNIEnv* env, jclass cls, jint width, jint height, jdouble fps) {
    (void)env; (void)cls;
    hlib_imaging_comp* comp = NULL;
    if (hlib_imaging_create(HLIB_ABI_VERSION, width, height, fps, &comp) != HLIB_OK || !comp) return 0;
    return (jlong)(uintptr_t)comp;
}

JNIEXPORT void JNICALL Java_hlib_imaging_HlibImaging_nativeDestroy(JNIEnv* env, jclass cls, jlong handle) {
    (void)env; (void)cls;
    hlib_imaging_destroy((hlib_imaging_comp*)(uintptr_t)handle);
}

JNIEXPORT jint JNICALL Java_hlib_imaging_HlibImaging_nativeAddTrack(JNIEnv* env, jclass cls, jlong handle, jstring name, jint kind) {
    (void)cls;
    if (!handle || !name) return 0;
    const char* utf = (*env)->GetStringUTFChars(env, name, NULL);
    int32_t id = hlib_imaging_add_track((hlib_imaging_comp*)(uintptr_t)handle, utf, (uint8_t)kind);
    (*env)->ReleaseStringUTFChars(env, name, utf);
    return id;
}

JNIEXPORT jint JNICALL Java_hlib_imaging_HlibImaging_nativeAddClip(JNIEnv* env, jclass cls, jlong handle, jint trackId,
                                                                   jstring name, jstring uri, jdouble startSec, jdouble durSec, jint accentRgba) {
    (void)cls;
    if (!handle || !name) return 0;
    const char* n = (*env)->GetStringUTFChars(env, name, NULL);
    const char* u = uri ? (*env)->GetStringUTFChars(env, uri, NULL) : "";
    int32_t id = hlib_imaging_add_clip((hlib_imaging_comp*)(uintptr_t)handle, trackId, n, u, startSec, durSec, (uint32_t)accentRgba);
    (*env)->ReleaseStringUTFChars(env, name, n);
    if (uri) (*env)->ReleaseStringUTFChars(env, uri, u);
    return id;
}

JNIEXPORT jint JNICALL Java_hlib_imaging_HlibImaging_nativeSplitClip(JNIEnv* env, jclass cls, jlong handle, jint trackId, jint clipId, jdouble timeSec) {
    (void)env; (void)cls;
    return hlib_imaging_split_clip((hlib_imaging_comp*)(uintptr_t)handle, trackId, clipId, timeSec);
}

JNIEXPORT jint JNICALL Java_hlib_imaging_HlibImaging_nativeRenderFrame(JNIEnv* env, jclass cls, jlong handle, jdouble timeSec,
                                                                       jint w, jint h, jbyteArray rgbaOut) {
    (void)cls;
    if (!handle || !rgbaOut) return HLIB_ERROR_INVALID_ARGUMENT;
    jbyte* ptr = (*env)->GetByteArrayElements(env, rgbaOut, NULL);
    if (!ptr) return HLIB_ERROR_OUT_OF_MEMORY;
    hlib_status st = hlib_imaging_render_frame((const hlib_imaging_comp*)(uintptr_t)handle, timeSec, w, h, (uint8_t*)ptr);
    (*env)->ReleaseByteArrayElements(env, rgbaOut, ptr, 0);
    return st;
}
