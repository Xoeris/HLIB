#include <cstdio>
#include <string>

#include "HLIB/CodeEditor/Lsp/Framing.hpp"

using namespace HLIB::CodeEditor::Lsp;

int main() {
    const std::string req1 = BuildInitializeRequest(1, "file:///workspace");
    const std::string req2 = BuildCompletionRequest(2, "file:///workspace/main.cpp", 10, 4);

    const std::string wire = EncodeMessage(req1) + EncodeMessage(req2);

    // Feed in fragmented 7-byte chunks to verify streaming reassembly
    MessageDecoder decoder;
    std::string got1, got2;
    for (size_t i = 0; i < wire.size(); i += 7) {
        const size_t n = (i + 7 <= wire.size()) ? 7 : (wire.size() - i);
        decoder.Feed(std::string_view(wire.data() + i, n));
        while (auto msg = decoder.TryPop()) {
            if (got1.empty()) got1 = *msg;
            else got2 = *msg;
        }
    }

    if (got1 != req1 || got2 != req2 || decoder.BufferedBytes() != 0) {
        std::fprintf(stderr, "FAIL: LSP message round-trip mismatch\n");
        return 1;
    }

    std::printf("CodeEditorLsp round-trip tests passed.\n");
    return 0;
}
