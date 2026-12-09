#include <jni.h>
#include <stdint.h>
#include <stdlib.h>
#include "HLIB/hlib_editor.h"

JNIEXPORT jlong JNICALL Java_hlib_codeeditor_HlibEditor_nativeCreate(JNIEnv* env, jclass cls) {
    (void)env; (void)cls;
    hlib_editor* ed = NULL;
    if (hlib_editor_create(HLIB_ABI_VERSION, &ed) != HLIB_OK || !ed) return 0;
    return (jlong)(uintptr_t)ed;
}

JNIEXPORT void JNICALL Java_hlib_codeeditor_HlibEditor_nativeDestroy(JNIEnv* env, jclass cls, jlong handle) {
    (void)env; (void)cls;
    hlib_editor_destroy((hlib_editor*)(uintptr_t)handle);
}

JNIEXPORT jint JNICALL Java_hlib_codeeditor_HlibEditor_nativeSetText(JNIEnv* env, jclass cls, jlong handle, jstring text) {
    (void)cls;
    if (!handle || !text) return HLIB_ERROR_INVALID_ARGUMENT;
    const char* utf = (*env)->GetStringUTFChars(env, text, NULL);
    if (!utf) return HLIB_ERROR_OUT_OF_MEMORY;
    hlib_status st = hlib_editor_set_text((hlib_editor*)(uintptr_t)handle, utf, -1);
    (*env)->ReleaseStringUTFChars(env, text, utf);
    return st;
}

JNIEXPORT jstring JNICALL Java_hlib_codeeditor_HlibEditor_nativeGetText(JNIEnv* env, jclass cls, jlong handle) {
    (void)cls;
    hlib_editor* ed = (hlib_editor*)(uintptr_t)handle;
    if (!ed) return (*env)->NewStringUTF(env, "");
    int32_t len = 0;
    hlib_editor_get_text(ed, NULL, 0, &len);
    char* buf = (char*)malloc((size_t)len + 1);
    if (!buf) return (*env)->NewStringUTF(env, "");
    hlib_editor_get_text(ed, buf, len + 1, &len);
    jstring result = (*env)->NewStringUTF(env, buf);
    free(buf);
    return result;
}

JNIEXPORT jint JNICALL Java_hlib_codeeditor_HlibEditor_nativeLineCount(JNIEnv* env, jclass cls, jlong handle) {
    (void)env; (void)cls;
    return hlib_editor_get_line_count((const hlib_editor*)(uintptr_t)handle);
}
