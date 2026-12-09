#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "HLIB/CodeEditor/Document.hpp"
#include "HLIB/CodeEditor/Features.hpp"

namespace HLIB::CodeEditor {

class EditorView {
public:
    EditorView() = default;

    Document& GetDocument() { return m_doc; }
    const Document& GetDocument() const { return m_doc; }

    void SetLanguage(std::string_view languageId) { m_language = std::string(languageId); }
    const std::string& GetLanguage() const { return m_language; }

    void SetScrollLine(int32_t firstVisibleLine) { m_scrollLine = firstVisibleLine < 0 ? 0 : firstVisibleLine; }
    int32_t GetScrollLine() const { return m_scrollLine; }

    void RefreshFolds() { m_folds = ComputeFoldRanges(m_doc); }
    const std::vector<FoldRange>& GetFolds() const { return m_folds; }

    // Emits draw calls purely via host IRenderer (no platform/window/font types in HLIB).
    void Render(IRenderer& renderer, float viewportWidth, float viewportHeight, float lineHeight) const;

private:
    Document m_doc;
    std::string m_language = "cpp";
    int32_t m_scrollLine = 0;
    std::vector<FoldRange> m_folds;
};

}  // namespace HLIB::CodeEditor
