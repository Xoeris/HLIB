// Visuals that only the native scene knows about (Edit Mode, weight paint, sculpt, particles, weather): it builds
// primitives and fog settings, the editor viewport draws them. Internal to libHENGINERender (not part of the C ABI).
#pragma once
#include <vector>

struct HR_Viewport;

struct ModeBatch {
    bool lines = false;   // line list, otherwise triangle list
    bool depth = true;    // depth-tested against the scene
    bool screen = false;  // xyz is already NDC
    float width = 1.0f;
    int sprite = -1;        // >= 0: soft triangles with their own colours: 0 particle disc, 1 rain streak, 2 snow flake,
                            // 3 gaussian across corner.x with sharpness corner.y (ribbons; 0 = flat), 4 glow,
                            // 5 VFX particle, 6 VFX streak, 7 water droplet
    bool additive = false;  // sprites only; an additive sprite batch may also turn the depth test off
    float color[4] = {1, 1, 1, 1};
    std::vector<float> xyz;  // 3 floats per vertex; sprites 9: position, corner (-1..1), rgba
};

struct ModeFog {  // weather fog: exponential height fog, drawn as a full-screen pass over the scene depth
    bool on = false;
    float density = 0, height = 12, noise = 0, time = 0, wind = 0, windDir[2] = {1, 0.4f};
    float sun[3] = {0, 1, 0}, amb[3] = {0.5f, 0.5f, 0.5f}, sunI = 1, scatter = 0;
};

struct ModeFrame {
    std::vector<ModeBatch> batches;
    ModeFog fog;
};

using ModeOverlayFn = void (*)(ModeFrame&);
void HR_SetModeOverlay(HR_Viewport* vp, ModeOverlayFn fn);
