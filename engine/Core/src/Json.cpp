#include "HLIB/Engine/Core/Json.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace HLIB::Engine::Serialization {
using Core::ErrorCode;
using Core::MakeError;
using Core::Result;


static const Json kNull;

const Json& Json::operator[](size_t i) const { return type_ == Type::Array && i < arr_.size() ? arr_[i] : kNull; }

void Json::Push(Json v) {
    if (type_ != Type::Array) { *this = Array(); }
    arr_.push_back(std::move(v));
}

const Json& Json::operator[](const std::string& key) const {
    if (type_ != Type::Object) return kNull;
    auto it = obj_.find(key);
    return it == obj_.end() ? kNull : it->second;
}

Json& Json::Set(const std::string& key, Json v) {
    if (type_ != Type::Object) *this = Object();
    return obj_[key] = std::move(v);
}

static void Escape(std::string& out, const std::string& s) {
    out += '"';
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char b[8];
                    std::snprintf(b, sizeof b, "\\u%04x", c);
                    out += b;
                } else out += (char)c;
        }
    }
    out += '"';
}

void Json::DumpTo(std::string& out, int indent, int depth) const {
    auto nl = [&](int d) {
        if (indent <= 0) return;
        out += '\n';
        out.append((size_t)(d * indent), ' ');
    };
    switch (type_) {
        case Type::Null: out += "null"; break;
        case Type::Bool: out += bool_ ? "true" : "false"; break;
        case Type::Number: {
            if (!std::isfinite(num_)) { out += "null"; break; }
            char b[32];
            // shortest form that reads back to the same double
            for (int prec = 6; prec <= 17; ++prec) {
                std::snprintf(b, sizeof b, "%.*g", prec, num_);
                if (std::strtod(b, nullptr) == num_) break;
            }
            out += b;
            break;
        }
        case Type::String: Escape(out, str_); break;
        case Type::Array:
            if (arr_.empty()) { out += "[]"; break; }
            out += '[';
            for (size_t i = 0; i < arr_.size(); ++i) {
                if (i) out += ',';
                nl(depth + 1);
                arr_[i].DumpTo(out, indent, depth + 1);
            }
            nl(depth);
            out += ']';
            break;
        case Type::Object:
            if (obj_.empty()) { out += "{}"; break; }
            out += '{';
            {
                bool first = true;
                for (auto& [k, v] : obj_) {
                    if (!first) out += ',';
                    first = false;
                    nl(depth + 1);
                    Escape(out, k);
                    out += indent > 0 ? ": " : ":";
                    v.DumpTo(out, indent, depth + 1);
                }
            }
            nl(depth);
            out += '}';
            break;
    }
}

std::string Json::Dump(int indent) const {
    std::string s;
    DumpTo(s, indent, 0);
    return s;
}

namespace {
struct Parser {
    const std::string& s;
    size_t i = 0;
    std::string err;

    std::string Where() const {
        int line = 1, col = 1;
        for (size_t k = 0; k < i && k < s.size(); ++k) {
            if (s[k] == '\n') { ++line; col = 1; }
            else ++col;
        }
        return std::to_string(line) + ":" + std::to_string(col);
    }
    bool Fail(const std::string& m) {
        if (err.empty()) err = "JSON " + Where() + ": " + m;
        return false;
    }
    void Ws() { while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) ++i; }
    bool Lit(const char* w) {
        size_t n = std::char_traits<char>::length(w);
        if (s.compare(i, n, w) != 0) return false;
        i += n;
        return true;
    }

    bool Value(Json& out, int depth) {
        if (depth > 256) return Fail("nesting too deep");
        Ws();
        if (i >= s.size()) return Fail("unexpected end of input");
        char c = s[i];
        if (c == '{') return ObjectV(out, depth);
        if (c == '[') return ArrayV(out, depth);
        if (c == '"') { std::string str; if (!StringV(str)) return false; out = Json(std::move(str)); return true; }
        if (Lit("true")) { out = Json(true); return true; }
        if (Lit("false")) { out = Json(false); return true; }
        if (Lit("null")) { out = Json(); return true; }
        if (c == '-' || (c >= '0' && c <= '9')) return NumberV(out);
        return Fail(std::string("unexpected character '") + c + "'");
    }

    bool NumberV(Json& out) {
        size_t b = i;
        if (s[i] == '-') ++i;
        if (i >= s.size() || !(s[i] >= '0' && s[i] <= '9')) return Fail("invalid number");
        while (i < s.size() && ((s[i] >= '0' && s[i] <= '9') || s[i] == '.' || s[i] == 'e' || s[i] == 'E' || s[i] == '+' || s[i] == '-')) ++i;
        std::string t = s.substr(b, i - b);
        char* end = nullptr;
        double v = std::strtod(t.c_str(), &end);
        if (!end || *end != '\0') { i = b; return Fail("invalid number '" + t + "'"); }
        out = Json(v);
        return true;
    }

    static void Utf8(std::string& o, uint32_t cp) {
        if (cp < 0x80) o += (char)cp;
        else if (cp < 0x800) { o += (char)(0xC0 | (cp >> 6)); o += (char)(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { o += (char)(0xE0 | (cp >> 12)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
        else { o += (char)(0xF0 | (cp >> 18)); o += (char)(0x80 | ((cp >> 12) & 0x3F)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
    }

    bool Hex4(uint32_t& v) {
        if (i + 4 > s.size()) return Fail("truncated \\u escape");
        v = 0;
        for (int k = 0; k < 4; ++k) {
            char h = s[i++];
            v <<= 4;
            if (h >= '0' && h <= '9') v |= (uint32_t)(h - '0');
            else if (h >= 'a' && h <= 'f') v |= (uint32_t)(h - 'a' + 10);
            else if (h >= 'A' && h <= 'F') v |= (uint32_t)(h - 'A' + 10);
            else return Fail("invalid \\u escape");
        }
        return true;
    }

    bool StringV(std::string& out) {
        ++i;  // opening quote
        while (i < s.size()) {
            char c = s[i++];
            if (c == '"') return true;
            if ((unsigned char)c < 0x20) return Fail("control character in string");
            if (c != '\\') { out += c; continue; }
            if (i >= s.size()) break;
            char e = s[i++];
            switch (e) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    uint32_t cp;
                    if (!Hex4(cp)) return false;
                    if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < s.size() && s[i] == '\\' && s[i + 1] == 'u') {
                        i += 2;
                        uint32_t lo;
                        if (!Hex4(lo)) return false;
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    }
                    Utf8(out, cp);
                    break;
                }
                default: return Fail(std::string("invalid escape \\") + e);
            }
        }
        return Fail("unterminated string");
    }

    bool ArrayV(Json& out, int depth) {
        ++i;
        out = Json::Array();
        Ws();
        if (i < s.size() && s[i] == ']') { ++i; return true; }
        for (;;) {
            Json v;
            if (!Value(v, depth + 1)) return false;
            out.Push(std::move(v));
            Ws();
            if (i < s.size() && s[i] == ',') { ++i; continue; }
            if (i < s.size() && s[i] == ']') { ++i; return true; }
            return Fail("expected ',' or ']'");
        }
    }

    bool ObjectV(Json& out, int depth) {
        ++i;
        out = Json::Object();
        Ws();
        if (i < s.size() && s[i] == '}') { ++i; return true; }
        for (;;) {
            Ws();
            if (i >= s.size() || s[i] != '"') return Fail("expected a string key");
            std::string key;
            if (!StringV(key)) return false;
            Ws();
            if (i >= s.size() || s[i] != ':') return Fail("expected ':'");
            ++i;
            Json v;
            if (!Value(v, depth + 1)) return false;
            out.Set(key, std::move(v));
            Ws();
            if (i < s.size() && s[i] == ',') { ++i; continue; }
            if (i < s.size() && s[i] == '}') { ++i; return true; }
            return Fail("expected ',' or '}'");
        }
    }
};
}  // namespace

Result<Json> Json::Parse(const std::string& text) {
    Parser p{text, 0, {}};
    Json v;
    if (!p.Value(v, 0)) return MakeError(ErrorCode::InvalidArgument, p.err);
    p.Ws();
    if (p.i != text.size()) { p.Fail("trailing characters after the value"); return MakeError(ErrorCode::InvalidArgument, p.err); }
    return v;
}

}  // namespace HLIB::Engine::Serialization
