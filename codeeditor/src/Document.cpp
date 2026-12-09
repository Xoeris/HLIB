#include "HLIB/CodeEditor/Document.hpp"

#include <algorithm>

namespace HLIB::CodeEditor {

Document::Document() {
    m_lineStarts.push_back(0);
}

void Document::RebuildLineTable() {
    m_lineStarts.clear();
    m_lineStarts.push_back(0);
    for (size_t i = 0; i < m_text.size(); ++i) {
        if (m_text[i] == '\n') {
            m_lineStarts.push_back(static_cast<int32_t>(i + 1));
        }
    }
}

void Document::SetText(std::string_view text) {
    m_text.assign(text.data(), text.size());
    RebuildLineTable();
    selStart = 0;
    selEnd = 0;
    extraCarets.clear();
    m_undoStack.clear();
    m_redoStack.clear();
    m_dirty = false;
    m_lastEditLineCountChanged = true;
    m_lastEditLine = 0;
    m_lastEditLineDelta = 0;
}

int32_t Document::GetLineStart(int32_t line) const {
    if (line <= 0) return 0;
    if (line >= GetLineCount()) return GetTextLength();
    return m_lineStarts[static_cast<size_t>(line)];
}

int32_t Document::GetLineEnd(int32_t line) const {
    if (line < 0) return 0;
    const int32_t count = GetLineCount();
    if (line >= count) return GetTextLength();
    int32_t end = (line + 1 < count) ? m_lineStarts[static_cast<size_t>(line + 1)] - 1 : GetTextLength();
    if (end > m_lineStarts[static_cast<size_t>(line)] && m_text[static_cast<size_t>(end - 1)] == '\r') {
        --end;
    }
    return end;
}

std::string Document::GetLineContent(int32_t line) const {
    return std::string(GetLineView(line));
}

std::string_view Document::GetLineView(int32_t line) const {
    if (line < 0 || line >= GetLineCount()) return {};
    const int32_t start = GetLineStart(line);
    const int32_t end = GetLineEnd(line);
    return std::string_view(m_text.data() + start, static_cast<size_t>(std::max(0, end - start)));
}

int32_t Document::GetLeadingIndentColumns(int32_t line, int32_t indentSize) const {
    const auto view = GetLineView(line);
    int32_t cols = 0;
    for (char ch : view) {
        if (ch == ' ') ++cols;
        else if (ch == '\t') cols += indentSize;
        else break;
    }
    return cols;
}

CaretRange Document::GetCaret(int32_t index) const {
    if (index <= 0) return { selStart, selEnd };
    const size_t idx = static_cast<size_t>(index - 1);
    if (idx >= extraCarets.size()) return { selStart, selEnd };
    return extraCarets[idx];
}

void Document::SetCaret(int32_t index, int32_t start, int32_t end) {
    if (start > end) std::swap(start, end);
    start = std::clamp(start, 0, GetTextLength());
    end = std::clamp(end, 0, GetTextLength());
    if (index <= 0) {
        selStart = start;
        selEnd = end;
        return;
    }
    const size_t idx = static_cast<size_t>(index - 1);
    if (idx < extraCarets.size()) {
        extraCarets[idx] = { start, end };
    }
}

void Document::AddCaret(int32_t start, int32_t end) {
    if (start > end) std::swap(start, end);
    start = std::clamp(start, 0, GetTextLength());
    end = std::clamp(end, 0, GetTextLength());
    if (start == selStart && end == selEnd) return;
    for (const auto& c : extraCarets) {
        if (c.start == start && c.end == end) return;
    }
    extraCarets.push_back({ start, end });
}

void Document::NormalizeCarets() {
    std::vector<CaretRange> all;
    all.reserve(1 + extraCarets.size());
    all.push_back({ std::min(selStart, selEnd), std::max(selStart, selEnd) });
    for (auto c : extraCarets) {
        all.push_back({ std::min(c.start, c.end), std::max(c.start, c.end) });
    }
    std::sort(all.begin(), all.end(), [](const CaretRange& a, const CaretRange& b) {
        return a.start != b.start ? a.start < b.start : a.end < b.end;
    });
    std::vector<CaretRange> merged;
    for (const auto& c : all) {
        if (!merged.empty() && c.start <= merged.back().end) {
            merged.back().end = std::max(merged.back().end, c.end);
        } else {
            merged.push_back(c);
        }
    }
    selStart = merged.back().start;
    selEnd = merged.back().end;
    merged.pop_back();
    extraCarets = std::move(merged);
}

void Document::ClampCarets() {
    const int32_t len = GetTextLength();
    selStart = std::clamp(selStart, 0, len);
    selEnd = std::clamp(selEnd, 0, len);
    if (selStart > selEnd) std::swap(selStart, selEnd);
    for (auto& c : extraCarets) {
        c.start = std::clamp(c.start, 0, len);
        c.end = std::clamp(c.end, 0, len);
        if (c.start > c.end) std::swap(c.start, c.end);
    }
}

void Document::OffsetToLineCol(int32_t offset, int32_t& outLine, int32_t& outCol) const {
    offset = std::clamp(offset, 0, GetTextLength());
    auto it = std::upper_bound(m_lineStarts.begin(), m_lineStarts.end(), offset);
    outLine = static_cast<int32_t>(std::max<std::ptrdiff_t>(0, (it - m_lineStarts.begin()) - 1));
    outCol = offset - m_lineStarts[static_cast<size_t>(outLine)];
}

int32_t Document::LineColToOffset(int32_t line, int32_t col) const {
    line = std::clamp(line, 0, std::max(0, GetLineCount() - 1));
    const int32_t start = GetLineStart(line);
    const int32_t end = GetLineEnd(line);
    return std::clamp(start + std::max(0, col), start, end);
}

void Document::CommitUndo() {
    if (m_transactionDepth > 0) return;
    if (m_undoStack.size() >= kMaxUndoDepth) {
        m_undoStack.erase(m_undoStack.begin());
    }
    m_undoStack.push_back({ m_text, selStart, selEnd });
    m_redoStack.clear();
}

void Document::BeginUndoTransaction() {
    if (m_transactionDepth == 0) {
        CommitUndo();
    }
    ++m_transactionDepth;
}

void Document::EndUndoTransaction() {
    if (m_transactionDepth > 0) --m_transactionDepth;
}

void Document::Undo() {
    if (m_undoStack.empty()) return;
    m_redoStack.push_back({ m_text, selStart, selEnd });
    auto snap = std::move(m_undoStack.back());
    m_undoStack.pop_back();
    const int32_t oldLines = GetLineCount();
    m_text = std::move(snap.text);
    selStart = snap.selStart;
    selEnd = snap.selEnd;
    extraCarets.clear();
    RebuildLineTable();
    m_lastEditLineCountChanged = (GetLineCount() != oldLines);
    m_lastEditLine = 0;
    m_lastEditLineDelta = GetLineCount() - oldLines;
    m_dirty = true;
}

void Document::Redo() {
    if (m_redoStack.empty()) return;
    m_undoStack.push_back({ m_text, selStart, selEnd });
    auto snap = std::move(m_redoStack.back());
    m_redoStack.pop_back();
    const int32_t oldLines = GetLineCount();
    m_text = std::move(snap.text);
    selStart = snap.selStart;
    selEnd = snap.selEnd;
    extraCarets.clear();
    RebuildLineTable();
    m_lastEditLineCountChanged = (GetLineCount() != oldLines);
    m_lastEditLine = 0;
    m_lastEditLineDelta = GetLineCount() - oldLines;
    m_dirty = true;
}

void Document::Insert(std::string_view text) {
    CommitUndo();
    ClampCarets();
    const int32_t oldLines = GetLineCount();
    int32_t line = 0, col = 0;
    OffsetToLineCol(selStart, line, col);

    m_text.replace(static_cast<size_t>(selStart), static_cast<size_t>(selEnd - selStart), text.data(), text.size());
    selStart += static_cast<int32_t>(text.size());
    selEnd = selStart;
    extraCarets.clear();
    RebuildLineTable();
    m_dirty = true;
    m_lastEditLine = line;
    m_lastEditLineDelta = GetLineCount() - oldLines;
    m_lastEditLineCountChanged = (m_lastEditLineDelta != 0);
}

void Document::DeleteSelection(bool backspace) {
    ClampCarets();
    if (selStart == selEnd) {
        if (!backspace || selStart == 0) return;
        selStart -= 1;
    }
    CommitUndo();
    const int32_t oldLines = GetLineCount();
    int32_t line = 0, col = 0;
    OffsetToLineCol(selStart, line, col);

    m_text.erase(static_cast<size_t>(selStart), static_cast<size_t>(selEnd - selStart));
    selEnd = selStart;
    extraCarets.clear();
    RebuildLineTable();
    m_dirty = true;
    m_lastEditLine = line;
    m_lastEditLineDelta = GetLineCount() - oldLines;
    m_lastEditLineCountChanged = (m_lastEditLineDelta != 0);
}

void Document::DeleteForward() {
    ClampCarets();
    if (selStart == selEnd) {
        if (selEnd >= GetTextLength()) return;
        selEnd += 1;
    }
    DeleteSelection(false);
}

}  // namespace HLIB::CodeEditor
