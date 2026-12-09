#include "HLIB/CodeEditor/View.hpp"

#include <algorithm>

namespace HLIB::CodeEditor {

void EditorView::Render(IRenderer& renderer, float viewportWidth, float viewportHeight, float lineHeight) const {
    if (lineHeight <= 0.0f || viewportWidth <= 0.0f || viewportHeight <= 0.0f) return;

    // Background rect
    renderer.DrawRect(0.0f, 0.0f, viewportWidth, viewportHeight, 0x14161BFFu);

    const int32_t totalLines = m_doc.GetLineCount();
    const int32_t visibleCount = static_cast<int32_t>(viewportHeight / lineHeight) + 2;
    const int32_t endLine = std::min(totalLines, m_scrollLine + visibleCount);

    for (int32_t line = m_scrollLine; line < endLine; ++line) {
        const float y = static_cast<float>(line - m_scrollLine) * lineHeight;
        const auto text = m_doc.GetLineView(line);
        const auto tokens = TokenizeLine(text, m_language);
        float x = 0.0f;
        int32_t cursor = 0;
        for (const auto& tok : tokens) {
            if (tok.start > cursor) {
                const auto gap = text.substr(static_cast<size_t>(cursor), static_cast<size_t>(tok.start - cursor));
                x += renderer.MeasureText(gap);
            }
            const auto slice = text.substr(static_cast<size_t>(tok.start), static_cast<size_t>(tok.length));
            renderer.DrawRun(x, y, slice, tok.kind);
            x += renderer.MeasureText(slice);
            cursor = tok.start + tok.length;
        }
    }
}

}  // namespace HLIB::CodeEditor
