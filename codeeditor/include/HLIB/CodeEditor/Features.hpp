#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "HLIB/CodeEditor/Document.hpp"

namespace HLIB::CodeEditor {

enum class TokenKind : uint8_t {
    Plain = 0,
    Keyword = 1,
    Type = 2,
    String = 3,
    Comment = 4,
    Number = 5,
    Operator = 6,
    Preprocessor = 7,
};

struct Token {
    int32_t start = 0;      // byte offset within line
    int32_t length = 0;     // byte length
    TokenKind kind = TokenKind::Plain;
};

struct FoldRange {
    int32_t startLine = 0;
    int32_t endLine = 0;
    bool collapsed = false;
};

struct SearchMatch {
    int32_t offset = 0;
    int32_t length = 0;
    int32_t line = 0;
    int32_t column = 0;
};

struct MinimapLine {
    int32_t line = 0;
    int32_t indentCols = 0;
    int32_t lengthCols = 0;
    TokenKind dominantKind = TokenKind::Plain;
};

// Pure platform-neutral syntax tokenizer (C/C++, C#, Rust, JS/TS, Python, JSON, HSL).
std::vector<Token> TokenizeLine(std::string_view line, std::string_view languageId);

// Brace/indent folding analysis.
std::vector<FoldRange> ComputeFoldRanges(const Document& doc);

// Substring search.
std::vector<SearchMatch> FindAll(const Document& doc, std::string_view needle, bool caseSensitive = true);

// Minimap data extraction (no rendering or GPU types).
std::vector<MinimapLine> BuildMinimapData(const Document& doc, std::string_view languageId);

// Thin host-implemented rendering & platform adapter interfaces.
class IRenderer {
public:
    virtual ~IRenderer() = default;
    virtual void DrawRect(float x, float y, float w, float h, uint32_t rgba) = 0;
    virtual void DrawRun(float x, float y, std::string_view utf8Text, TokenKind kind) = 0;
    virtual float MeasureText(std::string_view utf8Text) = 0;
};

class IClipboard {
public:
    virtual ~IClipboard() = default;
    virtual std::string GetText() = 0;
    virtual void SetText(std::string_view utf8Text) = 0;
};

class IFileWatcher {
public:
    virtual ~IFileWatcher() = default;
    virtual bool Watch(std::string_view path) = 0;
    virtual void Unwatch(std::string_view path) = 0;
};

}  // namespace HLIB::CodeEditor
