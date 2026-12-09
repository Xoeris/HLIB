#include "HLIB/hlib_editor.h"

#include <cstring>
#include <new>
#include <string>
#include <string_view>

#include "HLIB/CodeEditor/View.hpp"

struct hlib_editor {
    HLIB::CodeEditor::EditorView view;
};

namespace {

class CallbackRenderer final : public HLIB::CodeEditor::IRenderer {
public:
    explicit CallbackRenderer(const hlib_editor_renderer& cb) : m_cb(cb) {}

    void DrawRect(float x, float y, float w, float h, uint32_t rgba) override {
        if (m_cb.draw_rect) m_cb.draw_rect(m_cb.user_data, x, y, w, h, rgba);
    }

    void DrawRun(float x, float y, std::string_view utf8Text, HLIB::CodeEditor::TokenKind kind) override {
        if (m_cb.draw_run) {
            m_cb.draw_run(m_cb.user_data, x, y, utf8Text.data(), static_cast<int32_t>(utf8Text.size()),
                          static_cast<uint8_t>(kind));
        }
    }

    float MeasureText(std::string_view utf8Text) override {
        if (m_cb.measure_text) {
            return m_cb.measure_text(m_cb.user_data, utf8Text.data(), static_cast<int32_t>(utf8Text.size()));
        }
        return static_cast<float>(utf8Text.size()) * 8.0f;
    }

private:
    hlib_editor_renderer m_cb;
};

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

extern "C" {

hlib_status HLIB_CALL hlib_editor_create(uint32_t abi_version, hlib_editor** out_editor) noexcept {
    if (!out_editor) return HLIB_ERROR_INVALID_ARGUMENT;
    *out_editor = nullptr;
    const uint32_t major = abi_version >> 16;
    const uint32_t minor = abi_version & 0xFFFFu;
    if (major != HLIB_ABI_VERSION_MAJOR || minor > HLIB_ABI_VERSION_MINOR) {
        return HLIB_ERROR_ABI_MISMATCH;
    }
    try {
        *out_editor = new hlib_editor();
        return HLIB_OK;
    } catch (const std::bad_alloc&) {
        return HLIB_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return HLIB_ERROR_BACKEND;
    }
}

void HLIB_CALL hlib_editor_destroy(hlib_editor* editor) noexcept {
    delete editor;
}

hlib_status HLIB_CALL hlib_editor_set_language(hlib_editor* editor, const char* language_id) noexcept {
    if (!editor || !language_id) return HLIB_ERROR_INVALID_ARGUMENT;
    try {
        editor->view.SetLanguage(language_id);
        return HLIB_OK;
    } catch (...) {
        return HLIB_ERROR_OUT_OF_MEMORY;
    }
}

hlib_status HLIB_CALL hlib_editor_set_text(hlib_editor* editor, const char* utf8_text, int32_t length) noexcept {
    if (!editor || (!utf8_text && length != 0)) return HLIB_ERROR_INVALID_ARGUMENT;
    try {
        const size_t n = (length < 0) ? std::strlen(utf8_text) : static_cast<size_t>(length);
        editor->view.GetDocument().SetText(std::string_view(utf8_text ? utf8_text : "", n));
        return HLIB_OK;
    } catch (...) {
        return HLIB_ERROR_OUT_OF_MEMORY;
    }
}

hlib_status HLIB_CALL hlib_editor_get_text(const hlib_editor* editor, char* out_buf, int32_t capacity, int32_t* out_length) noexcept {
    if (!editor) return HLIB_ERROR_INVALID_ARGUMENT;
    const std::string& text = editor->view.GetDocument().GetText();
    const int32_t len = static_cast<int32_t>(text.size());
    if (out_length) *out_length = len;
    if (out_buf && capacity > 0) {
        const int32_t copyLen = (len < capacity - 1) ? len : (capacity - 1);
        if (copyLen > 0) std::memcpy(out_buf, text.data(), static_cast<size_t>(copyLen));
        out_buf[copyLen] = '\0';
    }
    return HLIB_OK;
}

int32_t HLIB_CALL hlib_editor_get_line_count(const hlib_editor* editor) noexcept {
    return editor ? editor->view.GetDocument().GetLineCount() : 0;
}

hlib_status HLIB_CALL hlib_editor_set_selection(hlib_editor* editor, int32_t start, int32_t end) noexcept {
    if (!editor) return HLIB_ERROR_INVALID_ARGUMENT;
    editor->view.GetDocument().SetCaret(0, start, end);
    return HLIB_OK;
}

hlib_status HLIB_CALL hlib_editor_insert(hlib_editor* editor, const char* utf8_text, int32_t length) noexcept {
    if (!editor || (!utf8_text && length != 0)) return HLIB_ERROR_INVALID_ARGUMENT;
    try {
        const size_t n = (length < 0) ? std::strlen(utf8_text) : static_cast<size_t>(length);
        editor->view.GetDocument().Insert(std::string_view(utf8_text ? utf8_text : "", n));
        return HLIB_OK;
    } catch (...) {
        return HLIB_ERROR_OUT_OF_MEMORY;
    }
}

hlib_status HLIB_CALL hlib_editor_undo(hlib_editor* editor) noexcept {
    if (!editor) return HLIB_ERROR_INVALID_ARGUMENT;
    try {
        editor->view.GetDocument().Undo();
        return HLIB_OK;
    } catch (...) {
        return HLIB_ERROR_OUT_OF_MEMORY;
    }
}

hlib_status HLIB_CALL hlib_editor_redo(hlib_editor* editor) noexcept {
    if (!editor) return HLIB_ERROR_INVALID_ARGUMENT;
    try {
        editor->view.GetDocument().Redo();
        return HLIB_OK;
    } catch (...) {
        return HLIB_ERROR_OUT_OF_MEMORY;
    }
}

hlib_status HLIB_CALL hlib_editor_tokenize_line(
    const hlib_editor* editor,
    int32_t line,
    hlib_editor_token* out_tokens,
    int32_t capacity,
    int32_t* out_count) noexcept {
    if (!editor) return HLIB_ERROR_INVALID_ARGUMENT;
    try {
        const auto view = editor->view.GetDocument().GetLineView(line);
        const auto toks = HLIB::CodeEditor::TokenizeLine(view, editor->view.GetLanguage());
        if (out_count) *out_count = static_cast<int32_t>(toks.size());
        if (out_tokens && capacity > 0) {
            const int32_t n = std::min<int32_t>(capacity, static_cast<int32_t>(toks.size()));
            for (int32_t i = 0; i < n; ++i) {
                out_tokens[i].start = toks[static_cast<size_t>(i)].start;
                out_tokens[i].length = toks[static_cast<size_t>(i)].length;
                out_tokens[i].kind = static_cast<uint8_t>(toks[static_cast<size_t>(i)].kind);
                out_tokens[i].reserved[0] = 0;
                out_tokens[i].reserved[1] = 0;
                out_tokens[i].reserved[2] = 0;
            }
        }
        return HLIB_OK;
    } catch (...) {
        return HLIB_ERROR_OUT_OF_MEMORY;
    }
}

hlib_status HLIB_CALL hlib_editor_request_completions(
    const hlib_editor* editor,
    int32_t request_id,
    const char* uri,
    int32_t line,
    int32_t character,
    char* out_json,
    int32_t capacity,
    int32_t* out_length) noexcept {
    if (!editor || !uri) return HLIB_ERROR_INVALID_ARGUMENT;
    try {
        const std::string payload =
            "{\"jsonrpc\":\"2.0\",\"id\":" + std::to_string(request_id) +
            ",\"method\":\"textDocument/completion\",\"params\":{\"textDocument\":{\"uri\":\"" +
            EscapeJson(uri) + "\"},\"position\":{\"line\":" + std::to_string(line) +
            ",\"character\":" + std::to_string(character) + "}}}";
        const int32_t len = static_cast<int32_t>(payload.size());
        if (out_length) *out_length = len;
        if (out_json && capacity > 0) {
            const int32_t copyLen = (len < capacity - 1) ? len : (capacity - 1);
            if (copyLen > 0) std::memcpy(out_json, payload.data(), static_cast<size_t>(copyLen));
            out_json[copyLen] = '\0';
        }
        return HLIB_OK;
    } catch (...) {
        return HLIB_ERROR_OUT_OF_MEMORY;
    }
}

hlib_status HLIB_CALL hlib_editor_render(
    const hlib_editor* editor,
    const hlib_editor_renderer* renderer,
    float viewport_w,
    float viewport_h,
    float line_height) noexcept {
    if (!editor || !renderer || renderer->struct_size < sizeof(hlib_editor_renderer)) {
        return HLIB_ERROR_INVALID_ARGUMENT;
    }
    try {
        CallbackRenderer cb(*renderer);
        editor->view.Render(cb, viewport_w, viewport_h, line_height);
        return HLIB_OK;
    } catch (...) {
        return HLIB_ERROR_BACKEND;
    }
}

}  // extern "C"
