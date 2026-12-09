/* HLIB.CodeEditor C ABI. Opaque handles, fixed-width error codes, no STL or exceptions. Usable from C11 and C++. */
#ifndef HLIB_EDITOR_H
#define HLIB_EDITOR_H

#include <stdint.h>
#include "HLIB/hlib.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct hlib_editor hlib_editor;

#define HLIB_TOKEN_PLAIN 0u
#define HLIB_TOKEN_KEYWORD 1u
#define HLIB_TOKEN_TYPE 2u
#define HLIB_TOKEN_STRING 3u
#define HLIB_TOKEN_COMMENT 4u
#define HLIB_TOKEN_NUMBER 5u
#define HLIB_TOKEN_OPERATOR 6u
#define HLIB_TOKEN_PREPROCESSOR 7u

typedef struct hlib_editor_token {
    int32_t start;
    int32_t length;
    uint8_t kind;
    uint8_t reserved[3];
} hlib_editor_token;

/* Host-implemented rendering callbacks (desktop, mobile, or custom UI hosts). */
typedef void (HLIB_CALL *hlib_editor_draw_rect_fn)(void* user_data, float x, float y, float w, float h, uint32_t rgba);
typedef void (HLIB_CALL *hlib_editor_draw_run_fn)(void* user_data, float x, float y, const char* utf8_text, int32_t length, uint8_t token_kind);
typedef float (HLIB_CALL *hlib_editor_measure_text_fn)(void* user_data, const char* utf8_text, int32_t length);

typedef struct hlib_editor_renderer {
    uint32_t struct_size;
    void* user_data;
    hlib_editor_draw_rect_fn draw_rect;
    hlib_editor_draw_run_fn draw_run;
    hlib_editor_measure_text_fn measure_text;
} hlib_editor_renderer;

HLIB_API hlib_status HLIB_CALL hlib_editor_create(uint32_t abi_version, hlib_editor** out_editor) HLIB_NOEXCEPT;
HLIB_API void HLIB_CALL hlib_editor_destroy(hlib_editor* editor) HLIB_NOEXCEPT;

HLIB_API hlib_status HLIB_CALL hlib_editor_set_language(hlib_editor* editor, const char* language_id) HLIB_NOEXCEPT;
HLIB_API hlib_status HLIB_CALL hlib_editor_set_text(hlib_editor* editor, const char* utf8_text, int32_t length) HLIB_NOEXCEPT;
HLIB_API hlib_status HLIB_CALL hlib_editor_get_text(const hlib_editor* editor, char* out_buf, int32_t capacity, int32_t* out_length) HLIB_NOEXCEPT;
HLIB_API int32_t HLIB_CALL hlib_editor_get_line_count(const hlib_editor* editor) HLIB_NOEXCEPT;

HLIB_API hlib_status HLIB_CALL hlib_editor_set_selection(hlib_editor* editor, int32_t start, int32_t end) HLIB_NOEXCEPT;
HLIB_API hlib_status HLIB_CALL hlib_editor_insert(hlib_editor* editor, const char* utf8_text, int32_t length) HLIB_NOEXCEPT;
HLIB_API hlib_status HLIB_CALL hlib_editor_undo(hlib_editor* editor) HLIB_NOEXCEPT;
HLIB_API hlib_status HLIB_CALL hlib_editor_redo(hlib_editor* editor) HLIB_NOEXCEPT;

HLIB_API hlib_status HLIB_CALL hlib_editor_tokenize_line(
    const hlib_editor* editor,
    int32_t line,
    hlib_editor_token* out_tokens,
    int32_t capacity,
    int32_t* out_count) HLIB_NOEXCEPT;

/* Builds an LSP textDocument/completion JSON-RPC payload for the host or Lsp transport. */
HLIB_API hlib_status HLIB_CALL hlib_editor_request_completions(
    const hlib_editor* editor,
    int32_t request_id,
    const char* uri,
    int32_t line,
    int32_t character,
    char* out_json,
    int32_t capacity,
    int32_t* out_length) HLIB_NOEXCEPT;

HLIB_API hlib_status HLIB_CALL hlib_editor_render(
    const hlib_editor* editor,
    const hlib_editor_renderer* renderer,
    float viewport_w,
    float viewport_h,
    float line_height) HLIB_NOEXCEPT;

#ifdef __cplusplus
}
#endif
#endif
