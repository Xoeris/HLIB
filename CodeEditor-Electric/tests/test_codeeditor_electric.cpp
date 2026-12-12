#include <cstdio>
#include <vector>
#include "HLIB/CodeEditor/Electric/Electric.h"

int main() {
    HideElectricHandle h = HideElectric_Create(320.0f, 36.0f, 1337u);
    if (!h) {
        std::fprintf(stderr, "FAIL: HideElectric_Create returned null\n");
        return 1;
    }
    const int count = HideElectric_GetCount(h);
    if (count <= 0) {
        std::fprintf(stderr, "FAIL: expected positive pixel count, got %d\n", count);
        HideElectric_Destroy(h);
        return 1;
    }
    std::vector<unsigned int> argb(static_cast<size_t>(count), 0);
    HideElectric_Step(h, 0.016f, argb.data(), count);
    float energy = -1.0f, centerT = -1.0f;
    HideElectric_GetGlow(h, &energy, &centerT);
    HideElectric_Destroy(h);
    if (energy < 0.0f || centerT < 0.0f) {
        std::fprintf(stderr, "FAIL: invalid glow values\n");
        return 1;
    }
    std::printf("CodeEditorElectric smoke test passed (pixels=%d, energy=%.3f).\n", count, energy);
    return 0;
}
