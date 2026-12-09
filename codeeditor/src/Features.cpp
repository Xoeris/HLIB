#include "HLIB/CodeEditor/Features.hpp"

#include <algorithm>
#include <cctype>
#include <unordered_set>

namespace HLIB::CodeEditor {

namespace {

const std::unordered_set<std::string_view>& Keywords() {
    static const std::unordered_set<std::string_view> kWords = {
        "if", "else", "for", "while", "do", "switch", "case", "default", "break", "continue",
        "return", "class", "struct", "enum", "namespace", "using", "public", "private", "protected",
        "virtual", "override", "const", "constexpr", "static", "inline", "template", "typename",
        "auto", "void", "fn", "let", "mut", "pub", "impl", "trait", "match", "async", "await",
        "function", "var", "import", "export", "from", "def", "pass", "yield", "true", "false", "null", "nullptr"
    };
    return kWords;
}

const std::unordered_set<std::string_view>& BuiltinTypes() {
    static const std::unordered_set<std::string_view> kTypes = {
        "int", "float", "double", "bool", "char", "size_t", "int32_t", "uint32_t", "int64_t", "uint64_t",
        "string", "i32", "u32", "i64", "u64", "f32", "f64", "usize", "vec2", "vec3", "vec4", "mat4"
    };
    return kTypes;
}

bool IsIdentStart(char c) {
    return std::isalpha(static_cast<unsigned char>(c)) || c == '_';
}

bool IsIdentChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}

char ToLowerAscii(char c) {
    return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
}

}  // namespace

std::vector<Token> TokenizeLine(std::string_view line, std::string_view languageId) {
    std::vector<Token> tokens;
    const int32_t n = static_cast<int32_t>(line.size());
    int32_t i = 0;
    const bool pythonHash = (languageId == "python" || languageId == "py" || languageId == "sh" || languageId == "bash");

    while (i < n) {
        char c = line[static_cast<size_t>(i)];
        if (c == ' ' || c == '\t') {
            ++i;
            continue;
        }
        // Line comment
        if ((c == '/' && i + 1 < n && line[static_cast<size_t>(i + 1)] == '/') ||
            (pythonHash && c == '#')) {
            tokens.push_back({ i, n - i, TokenKind::Comment });
            break;
        }
        // Preprocessor directive
        if (c == '#' && !pythonHash) {
            tokens.push_back({ i, n - i, TokenKind::Preprocessor });
            break;
        }
        // String literal
        if (c == '"' || c == '\'') {
            const char quote = c;
            const int32_t start = i++;
            while (i < n) {
                if (line[static_cast<size_t>(i)] == '\\' && i + 1 < n) {
                    i += 2;
                    continue;
                }
                if (line[static_cast<size_t>(i)] == quote) {
                    ++i;
                    break;
                }
                ++i;
            }
            tokens.push_back({ start, i - start, TokenKind::String });
            continue;
        }
        // Number literal
        if (std::isdigit(static_cast<unsigned char>(c))) {
            const int32_t start = i++;
            while (i < n && (std::isalnum(static_cast<unsigned char>(line[static_cast<size_t>(i)])) ||
                             line[static_cast<size_t>(i)] == '.' || line[static_cast<size_t>(i)] == '_')) {
                ++i;
            }
            tokens.push_back({ start, i - start, TokenKind::Number });
            continue;
        }
        // Identifier / keyword / type
        if (IsIdentStart(c)) {
            const int32_t start = i++;
            while (i < n && IsIdentChar(line[static_cast<size_t>(i)])) ++i;
            const auto word = line.substr(static_cast<size_t>(start), static_cast<size_t>(i - start));
            TokenKind kind = TokenKind::Plain;
            if (Keywords().count(word)) kind = TokenKind::Keyword;
            else if (BuiltinTypes().count(word)) kind = TokenKind::Type;
            tokens.push_back({ start, i - start, kind });
            continue;
        }
        // Operator / punctuation
        tokens.push_back({ i, 1, TokenKind::Operator });
        ++i;
    }
    return tokens;
}

std::vector<FoldRange> ComputeFoldRanges(const Document& doc) {
    std::vector<FoldRange> ranges;
    std::vector<int32_t> braceStack;
    const int32_t lines = doc.GetLineCount();
    for (int32_t line = 0; line < lines; ++line) {
        const auto view = doc.GetLineView(line);
        for (char c : view) {
            if (c == '{') {
                braceStack.push_back(line);
            } else if (c == '}' && !braceStack.empty()) {
                const int32_t openLine = braceStack.back();
                braceStack.pop_back();
                if (line > openLine) {
                    ranges.push_back({ openLine, line, false });
                }
            }
        }
    }
    std::sort(ranges.begin(), ranges.end(), [](const FoldRange& a, const FoldRange& b) {
        return a.startLine != b.startLine ? a.startLine < b.startLine : a.endLine < b.endLine;
    });
    return ranges;
}

std::vector<SearchMatch> FindAll(const Document& doc, std::string_view needle, bool caseSensitive) {
    std::vector<SearchMatch> out;
    if (needle.empty()) return out;
    const std::string& hay = doc.GetText();
    if (needle.size() > hay.size()) return out;

    for (size_t i = 0; i + needle.size() <= hay.size(); ++i) {
        bool match = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            const char a = caseSensitive ? hay[i + j] : ToLowerAscii(hay[i + j]);
            const char b = caseSensitive ? needle[j] : ToLowerAscii(needle[j]);
            if (a != b) {
                match = false;
                break;
            }
        }
        if (match) {
            int32_t line = 0, col = 0;
            doc.OffsetToLineCol(static_cast<int32_t>(i), line, col);
            out.push_back({ static_cast<int32_t>(i), static_cast<int32_t>(needle.size()), line, col });
        }
    }
    return out;
}

std::vector<MinimapLine> BuildMinimapData(const Document& doc, std::string_view languageId) {
    const int32_t lines = doc.GetLineCount();
    std::vector<MinimapLine> out;
    out.reserve(static_cast<size_t>(lines));
    for (int32_t i = 0; i < lines; ++i) {
        const auto view = doc.GetLineView(i);
        const int32_t indent = doc.GetLeadingIndentColumns(i);
        const auto toks = TokenizeLine(view, languageId);
        TokenKind dom = TokenKind::Plain;
        for (const auto& t : toks) {
            if (t.kind != TokenKind::Plain && t.kind != TokenKind::Operator) {
                dom = t.kind;
                break;
            }
        }
        out.push_back({ i, indent, static_cast<int32_t>(view.size()), dom });
    }
    return out;
}

}  // namespace HLIB::CodeEditor
