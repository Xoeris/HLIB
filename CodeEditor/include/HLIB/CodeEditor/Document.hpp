#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace HLIB::CodeEditor {

struct CaretRange {
    int32_t start = 0;
    int32_t end = 0;
};

class Document {
public:
    Document();

    void SetText(std::string_view text);
    const std::string& GetText() const { return m_text; }
    int32_t GetTextLength() const { return static_cast<int32_t>(m_text.size()); }

    int32_t GetLineCount() const { return static_cast<int32_t>(m_lineStarts.size()); }
    int32_t GetLineStart(int32_t line) const;
    int32_t GetLineEnd(int32_t line) const;
    std::string GetLineContent(int32_t line) const;
    std::string_view GetLineView(int32_t line) const;
    int32_t GetLeadingIndentColumns(int32_t line, int32_t indentSize = 4) const;

    // Primary caret / selection (byte offsets in UTF-8 m_text)
    int32_t selStart = 0;
    int32_t selEnd = 0;
    std::vector<CaretRange> extraCarets;

    int32_t CaretCount() const { return 1 + static_cast<int32_t>(extraCarets.size()); }
    CaretRange GetCaret(int32_t index) const;
    void SetCaret(int32_t index, int32_t start, int32_t end);
    void AddCaret(int32_t start, int32_t end);
    void ClearExtraCarets() { extraCarets.clear(); }
    void NormalizeCarets();
    void ClampCarets();

    void OffsetToLineCol(int32_t offset, int32_t& outLine, int32_t& outCol) const;
    int32_t LineColToOffset(int32_t line, int32_t col) const;

    void Insert(std::string_view text);
    void DeleteSelection(bool backspace);
    void DeleteForward();

    bool IsDirty() const { return m_dirty; }
    void ClearDirty() { m_dirty = false; }

    void CommitUndo();
    void Undo();
    void Redo();
    bool CanUndo() const { return !m_undoStack.empty(); }
    bool CanRedo() const { return !m_redoStack.empty(); }
    void BeginUndoTransaction();
    void EndUndoTransaction();

    bool LastEditChangedLineCount() const { return m_lastEditLineCountChanged; }
    int32_t LastEditLine() const { return m_lastEditLine; }
    int32_t LastEditLineDelta() const { return m_lastEditLineDelta; }

private:
    struct Snapshot {
        std::string text;
        int32_t selStart = 0;
        int32_t selEnd = 0;
    };

    std::string m_text;
    std::vector<int32_t> m_lineStarts;
    bool m_dirty = false;
    bool m_lastEditLineCountChanged = false;
    int32_t m_lastEditLine = 0;
    int32_t m_lastEditLineDelta = 0;
    int32_t m_transactionDepth = 0;
    std::vector<Snapshot> m_undoStack;
    std::vector<Snapshot> m_redoStack;
    static constexpr size_t kMaxUndoDepth = 200;

    void RebuildLineTable();
};

}  // namespace HLIB::CodeEditor
