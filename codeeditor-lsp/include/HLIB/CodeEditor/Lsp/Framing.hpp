#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace HLIB::CodeEditor::Lsp {

// Frames a UTF-8 JSON-RPC payload with an LSP Content-Length header.
std::string EncodeMessage(std::string_view jsonPayload);

// Builds minimal JSON-RPC 2.0 request payloads.
std::string BuildInitializeRequest(int32_t id, std::string_view rootUri);
std::string BuildCompletionRequest(int32_t id, std::string_view uri, int32_t line, int32_t character);

// Incremental stream decoder supporting arbitrary chunk splits across pipes/sockets.
class MessageDecoder {
public:
    void Feed(std::string_view bytes);
    std::optional<std::string> TryPop();
    size_t BufferedBytes() const { return m_buf.size(); }

private:
    std::string m_buf;
};

}  // namespace HLIB::CodeEditor::Lsp
