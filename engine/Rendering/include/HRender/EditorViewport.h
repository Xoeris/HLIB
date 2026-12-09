/* HRENDER editor viewport (ARCHITECTURE §26.9 E2): draws the Editor's viewport with Shaders + RHI from the scene state
 * HENGINECore already maintains. Flat C ABI (HAPI-C conventions) so HENGINECore can load it at run time.
 *
 * The scene is read through the callbacks below (the legacy viewport library's read-only exports). HR_Render returns 0
 * when the current view needs a feature this renderer does not draw yet, so the caller renders that frame the old way. */
#ifndef HRENDER_EDITOR_VIEWPORT_H
#define HRENDER_EDITOR_VIEWPORT_H

#if defined(_WIN32)
#define HR_API __declspec(dllexport)
#else
#define HR_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define HR_ABI_VERSION 4

typedef struct HR_SceneSource {
    int abiVersion; /* HR_ABI_VERSION */
    int (*GetEntityCount)(void);
    int (*GetEntityId)(int index, char* outId, int maxLen);
    int (*GetEntityState)(const char* id, float* out24);
    int (*GetEntityDrawData)(const char* id, float* out, int cap);
    void (*GetViewState)(float* out48);
    int (*GetSelection)(char* out, int cap);
    /* v2: overlays (gizmo, 3D cursor, cameras, lights, icons) */
    int (*GetEntityExtra)(const char* id, float* out16);
    int (*GetLightIcon)(int kind, unsigned char* rgba, int cap, int* w, int* h);
    void (*GetOverlayState)(float* out24);
    /* v3: physical sky state and 3D cloud noise volume */
    void (*GetSkyState)(float* out64);
    int (*GetSkyNoise)(unsigned char* rgba, int cap, int* dim);
    /* v4: sun shadow map + entity textures */
    void (*GetShadowState)(float* out20);
    int (*GetEntityTexture)(const char* id, int slot, unsigned char* rgba, int cap, int* w, int* h, unsigned int* rev);
} HR_SceneSource;

typedef struct HR_Viewport HR_Viewport;

/* NULL on failure, with the reason in err. Call HR_Render / HR_Destroy from the thread that created it. */
HR_API HR_Viewport* HR_Create(const HR_SceneSource* source, char* err, int errCap);
/* 1: the frame (RGBA8, top row first, width*height*4 bytes) was drawn into rgba. 0: render this frame another way. */
HR_API int HR_Render(HR_Viewport* vp, unsigned char* rgba, int width, int height);
HR_API const char* HR_DeviceName(HR_Viewport* vp);
HR_API const char* HR_LastError(HR_Viewport* vp);
HR_API void HR_Destroy(HR_Viewport* vp);

/* E3 + E4 + E5: Native HScene-backed viewport host (no legacy HENGINEViewport library loaded). */
HR_API HR_Viewport* HR_NativeCreate(char* err, int errCap);
HR_API void HR_NativeSetSize(int w, int h);
HR_API void HR_NativeSetLightIcon(int kind, const unsigned char* rgba, int w, int h);
HR_API void HR_NativeSetShowGrid(int on);
HR_API void HR_NativeSetRenderMode(int mode);
HR_API void HR_NativeSetView(const float* cam7, float fov, float lightIntensity, float lensMm, float clipStart, float clipEnd);
/* E5 editing: HR_Vp_<name> has the name and signature of HENGINEViewport's Aetheris_Viewport_<name> (HENGINECore's
   hz_viewport_api.h) and acts on the native scene; HENGINECore binds them into its viewport table in native mode. */
HR_API int HR_NativeLoadHzProj(const char* path, char* err, int errCap);
HR_API int HR_NativeCompileHsl(const char* hslSrc, char* err, int errCap);

#ifdef __cplusplus
}
#endif
#endif
