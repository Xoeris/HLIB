#include <cstdio>
#include <string>
#include <vector>

#include "HLIB/CodeEditor/Document.hpp"
#include "HLIB/CodeEditor/Features.hpp"
#include "HLIB/CodeEditor/View.hpp"

using namespace HLIB::CodeEditor;

namespace {

class MockRenderer final : public IRenderer {
public:
    int rectCalls = 0;
    int runCalls = 0;
    void DrawRect(float, float, float, float, uint32_t) override { ++rectCalls; }
    void DrawRun(float, float, std::string_view, TokenKind) override { ++runCalls; }
    float MeasureText(std::string_view text) override { return static_cast<float>(text.size()) * 8.0f; }
};

int Check(bool cond, const char* msg) {
    if (!cond) {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        return 1;
    }
    return 0;
}

}  // namespace

int main() {
    int fail = 0;

    // 1. Known-answer buffer, line table, insert/delete, undo/redo tests
    Document doc;
    doc.SetText("int main() {\n    return 42;\n}\n");
    fail += Check(doc.GetLineCount() == 4, "line count == 4");
    fail += Check(doc.GetLineContent(0) == "int main() {", "line 0 content");
    fail += Check(doc.GetLineContent(1) == "    return 42;", "line 1 content");
    fail += Check(doc.GetLeadingIndentColumns(1) == 4, "leading indent == 4");

    int32_t line = 0, col = 0;
    const int32_t retOff = doc.LineColToOffset(1, 4);
    doc.OffsetToLineCol(retOff, line, col);
    fail += Check(line == 1 && col == 4, "LineColToOffset/OffsetToLineCol round-trip");

    doc.SetCaret(0, retOff, retOff + 6);
    doc.Insert("yield");
    fail += Check(doc.GetLineContent(1) == "    yield 42;", "replace selection");
    fail += Check(doc.CanUndo(), "CanUndo after Insert");

    doc.Undo();
    fail += Check(doc.GetLineContent(1) == "    return 42;", "Undo restores original text");
    fail += Check(doc.CanRedo(), "CanRedo after Undo");

    doc.Redo();
    fail += Check(doc.GetLineContent(1) == "    yield 42;", "Redo reapplies edit");

    // 2. Multi-caret normalization
    doc.AddCaret(0, 3);
    doc.AddCaret(2, 5);
    doc.NormalizeCarets();
    fail += Check(doc.CaretCount() == 2, "overlapping carets merged");

    // 3. Syntax tokenization, folding, search, minimap
    const auto toks = TokenizeLine("int x = 42; // comment", "cpp");
    fail += Check(!toks.empty() && toks[0].kind == TokenKind::Type, "token 0 is Type");
    fail += Check(toks.back().kind == TokenKind::Comment, "last token is Comment");

    const auto folds = ComputeFoldRanges(doc);
    fail += Check(folds.size() == 1 && folds[0].startLine == 0 && folds[0].endLine == 2, "brace fold range");

    const auto matches = FindAll(doc, "42", true);
    fail += Check(matches.size() == 1 && matches[0].line == 1, "search finds '42' on line 1");

    const auto minimap = BuildMinimapData(doc, "cpp");
    fail += Check(minimap.size() == 4 && minimap[1].indentCols == 4, "minimap data built");

    // 4. Platform-neutral view + host IRenderer callback
    EditorView view;
    view.GetDocument().SetText("fn main() {\n    let x = 1;\n}");
    view.SetLanguage("rust");
    MockRenderer mr;
    view.Render(mr, 800.0f, 600.0f, 20.0f);
    fail += Check(mr.rectCalls == 1 && mr.runCalls >= 6, "EditorView emitted draw commands via IRenderer");

    if (fail == 0) std::printf("CodeEditorCore tests passed.\n");
    return fail ? 1 : 0;
}
