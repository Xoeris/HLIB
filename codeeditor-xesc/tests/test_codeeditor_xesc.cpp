#include <cstdio>
#include "HLIB/CodeEditor/Xesc/XescEngine.hpp"

int main() {
    auto model = HLIB::CodeEditor::Xesc::CreateXescModel();
    if (!model) {
        std::fprintf(stderr, "FAIL: CreateXescModel returned null\n");
        return 1;
    }
    if (model->LoadFromMemory(nullptr, 0)) {
        std::fprintf(stderr, "FAIL: empty buffer should not load\n");
        return 1;
    }
    std::printf("CodeEditorXesc smoke test passed.\n");
    return 0;
}
