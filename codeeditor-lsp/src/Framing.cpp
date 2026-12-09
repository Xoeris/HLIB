#include "HLIB/CodeEditor/Lsp/Framing.hpp"

#include <charconv>
#include <cctype>

namespace HLIB::CodeEditor::Lsp {

namespace {

std::string EscapeJson(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '"' || c == '\\') out.push_back('\\');
        out.push_back(c);
    }
    return out;
}

}  // namespace

std::string EncodeMessage(std::string_view jsonPayload) {
    std::string out = "Content-Length: " + std::to_string(jsonPayload.size()) + "\r\n\r\n";
    out.append(jsonPayload.data(), jsonPayload.size());
    return out;
}

std::string BuildInitializeRequest(int32_t id, std::string_view rootUri) {
    return "{\"jsonrpc\":\"2.0\",\"id\":" + std::to_string(id) +
           ",\"method\":\"initialize\",\"params\":{\"processId\":null,\"rootUri\":\"" +
           EscapeJson(rootUri) + "\",\"capabilities\":{}}}";
}

std::string BuildCompletionRequest(int32_t id, std::string_view uri, int32_t line, int32_t character) {
    return "{\"jsonrpc\":\"2.0\",\"id\":" + std::to_string(id) +
           ",\"method\":\"textDocument/completion\",\"params\":{\"textDocument\":{\"uri\":\"" +
           EscapeJson(uri) + "\"},\"position\":{\"line\":" + std::to_string(line) +
           ",\"character\":" + std::to_string(character) + "}}}";
}

void MessageDecoder::Feed(std::string_view bytes) {
    m_buf.append(bytes.data(), bytes.size());
}

std::optional<std::string> MessageDecoder::TryPop() {
    const size_t sep = m_buf.find("\r\n\r\n");
    if (sep == std::string::npos) return std::nullopt;

    const std::string_view headers(m_buf.data(), sep);
    size_t contentLen = 0;
    bool foundLen = false;

    size_t pos = 0;
    while (pos < headers.size()) {
        size_t eol = headers.find("\r\n", pos);
        if (eol == std::string_view::npos) eol = headers.size();
        const auto line = headers.substr(pos, eol - pos);
        const size_t colon = line.find(':');
        if (colon != std::string_view::npos) {
            std::string key(line.substr(0, colon));
            for (char& ch : key) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (key == "content-length") {
                size_t vpos = colon + 1;
                while (vpos < line.size() && (line[vpos] == ' ' || line[vpos] == '\t')) ++vpos;
                size_t val = 0;
                const auto res = std::from_chars(line.data() + vpos, line.data() + line.size(), val);
                if (res.ec == std::errc()) {
                    contentLen = val;
                    foundLen = true;
                }
            }
        }
        pos = eol + 2;
    }

    if (!foundLen) return std::nullopt;
    const size_t bodyStart = sep + 4;
    if (m_buf.size() < bodyStart + contentLen) return std::nullopt;

    std::string payload = m_buf.substr(bodyStart, contentLen);
    m_buf.erase(0, bodyStart + contentLen);
    return payload;
}

}  // namespace HLIB::CodeEditor::Lsp
