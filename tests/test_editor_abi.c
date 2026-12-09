#include <stdio.h>
#include <string.h>
#include "HLIB/hlib_editor.h"

typedef struct render_stats {
    int rects;
    int runs;
} render_stats;

static void HLIB_CALL on_draw_rect(void* ud, float x, float y, float w, float h, uint32_t rgba) {
    (void)x; (void)y; (void)w; (void)h; (void)rgba;
    ((render_stats*)ud)->rects++;
}

static void HLIB_CALL on_draw_run(void* ud, float x, float y, const char* text, int32_t len, uint8_t kind) {
    (void)x; (void)y; (void)text; (void)len; (void)kind;
    ((render_stats*)ud)->runs++;
}

static float HLIB_CALL on_measure(void* ud, const char* text, int32_t len) {
    (void)ud; (void)text;
    return (float)len * 8.0f;
}

int main(void) {
    hlib_editor* ed = NULL;
    if (hlib_editor_create(HLIB_ABI_VERSION, &ed) != HLIB_OK || !ed) {
        fprintf(stderr, "FAIL: hlib_editor_create\n");
        return 1;
    }

    hlib_editor_set_language(ed, "cpp");
    hlib_editor_set_text(ed, "int x = 1;\n", -1);
    hlib_editor_set_selection(ed, 8, 9);
    hlib_editor_insert(ed, "42", 2);

    char buf[128] = {0};
    int32_t len = 0;
    hlib_editor_get_text(ed, buf, (int32_t)sizeof(buf), &len);
    if (strcmp(buf, "int x = 42;\n") != 0) {
        fprintf(stderr, "FAIL: unexpected text '%s'\n", buf);
        hlib_editor_destroy(ed);
        return 1;
    }

    hlib_editor_undo(ed);
    hlib_editor_get_text(ed, buf, (int32_t)sizeof(buf), &len);
    if (strcmp(buf, "int x = 1;\n") != 0) {
        fprintf(stderr, "FAIL: undo text '%s'\n", buf);
        hlib_editor_destroy(ed);
        return 1;
    }

    hlib_editor_token toks[16];
    int32_t tok_count = 0;
    hlib_editor_tokenize_line(ed, 0, toks, 16, &tok_count);
    if (tok_count < 4 || toks[0].kind != HLIB_TOKEN_TYPE) {
        fprintf(stderr, "FAIL: tokenize_line count=%d\n", tok_count);
        hlib_editor_destroy(ed);
        return 1;
    }

    char comp[256] = {0};
    int32_t comp_len = 0;
    hlib_editor_request_completions(ed, 7, "file:///main.cpp", 0, 5, comp, (int32_t)sizeof(comp), &comp_len);
    if (strstr(comp, "textDocument/completion") == NULL) {
        fprintf(stderr, "FAIL: completion JSON '%s'\n", comp);
        hlib_editor_destroy(ed);
        return 1;
    }

    render_stats stats = {0, 0};
    hlib_editor_renderer renderer = {
        (uint32_t)sizeof(hlib_editor_renderer),
        &stats,
        on_draw_rect,
        on_draw_run,
        on_measure
    };
    if (hlib_editor_render(ed, &renderer, 640.0f, 480.0f, 20.0f) != HLIB_OK ||
        stats.rects != 1 || stats.runs < 4) {
        fprintf(stderr, "FAIL: render stats rects=%d runs=%d\n", stats.rects, stats.runs);
        hlib_editor_destroy(ed);
        return 1;
    }

    hlib_editor_destroy(ed);
    printf("HLIB Editor C ABI consumer test passed.\n");
    return 0;
}
