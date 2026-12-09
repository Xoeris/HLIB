// HSL front end: preprocessor (conditional compilation), lexer, recursive-descent parser.
#include "Internal.hpp"

#include <algorithm>
#include <cctype>
#include <set>
#include <sstream>

namespace HLIB::Engine::Shaders::detail {

// ── diagnostics ──
bool Diags::HasErrors() const {
    return std::any_of(list.begin(), list.end(), [](auto& x) { return x.severity == Diagnostic::Severity::Error; });
}
void Diags::Error(int line, int col, std::string msg) { list.push_back({Diagnostic::Severity::Error, file, line, col, std::move(msg)}); }
void Diags::Warning(int line, int col, std::string msg) { list.push_back({Diagnostic::Severity::Warning, file, line, col, std::move(msg)}); }

// ── type helpers ──
std::optional<ValueType> TypeFromName(const std::string& n) {
    static const std::pair<const char*, ValueType> table[] = {
        {"bool", ValueType::Bool},         {"int", ValueType::Int},           {"float", ValueType::Float},
        {"float2", ValueType::Float2},     {"float3", ValueType::Float3},     {"float4", ValueType::Float4},
        {"int2", ValueType::Int2},         {"int3", ValueType::Int3},         {"int4", ValueType::Int4},
        {"float2x2", ValueType::Float2x2}, {"float3x3", ValueType::Float3x3}, {"float4x4", ValueType::Float4x4},
        {"color", ValueType::Float4},      {"texture2D", ValueType::Texture2D}, {"texture3D", ValueType::Texture3D},
    };
    for (auto& [name, t] : table)
        if (n == name) return t;
    return std::nullopt;
}

bool IsFloatFamily(ValueType t) { return t == ValueType::Float || t == ValueType::Float2 || t == ValueType::Float3 || t == ValueType::Float4; }
bool IsIntFamily(ValueType t) { return t == ValueType::Int || t == ValueType::Int2 || t == ValueType::Int3 || t == ValueType::Int4; }
bool IsMatrix(ValueType t) { return t == ValueType::Float2x2 || t == ValueType::Float3x3 || t == ValueType::Float4x4; }
bool IsScalar(ValueType t) { return t == ValueType::Bool || t == ValueType::Int || t == ValueType::Float; }
bool IsVector(ValueType t) { return (IsFloatFamily(t) || IsIntFamily(t)) && !IsScalar(t); }

ValueType BaseScalar(ValueType t) {
    if (IsIntFamily(t)) return ValueType::Int;
    if (t == ValueType::Bool) return ValueType::Bool;
    return ValueType::Float;
}

int VectorSize(ValueType t) {
    switch (t) {
        case ValueType::Float2: case ValueType::Int2: case ValueType::Float2x2: return 2;
        case ValueType::Float3: case ValueType::Int3: case ValueType::Float3x3: return 3;
        case ValueType::Float4: case ValueType::Int4: case ValueType::Float4x4: return 4;
        default: return 1;
    }
}

ValueType VectorOf(ValueType scalar, int n) {
    static const ValueType f[] = {ValueType::Float, ValueType::Float, ValueType::Float2, ValueType::Float3, ValueType::Float4};
    static const ValueType i[] = {ValueType::Int, ValueType::Int, ValueType::Int2, ValueType::Int3, ValueType::Int4};
    return scalar == ValueType::Int ? i[n] : f[n];
}

const char* GlslName(ValueType t) {
    switch (t) {
        case ValueType::Bool: return "bool";
        case ValueType::Int: return "int";
        case ValueType::Float: return "float";
        case ValueType::Float2: return "vec2";
        case ValueType::Float3: return "vec3";
        case ValueType::Float4: return "vec4";
        case ValueType::Int2: return "ivec2";
        case ValueType::Int3: return "ivec3";
        case ValueType::Int4: return "ivec4";
        case ValueType::Float2x2: return "mat2";
        case ValueType::Float3x3: return "mat3";
        case ValueType::Float4x4: return "mat4";
        case ValueType::Texture2D: return "sampler2D";
        case ValueType::Texture3D: return "sampler3D";
    }
    return "?";
}

// ── preprocessor: #define / #ifdef / #ifndef / #if / #else / #endif; removed lines stay as blank lines (keeps line numbers) ──
std::string Preprocess(const std::string& src, const std::vector<std::string>& defines, Diags& d) {
    std::set<std::string> defs;
    for (auto& def : defines) {
        auto eq = def.find('=');
        if (eq == std::string::npos) defs.insert(def);
        else if (def.substr(eq + 1) != "0") defs.insert(def.substr(0, eq));
    }
    struct Frame { bool active, parentActive, sawElse; int line; };
    std::vector<Frame> stack;
    auto active = [&] { return stack.empty() || stack.back().active; };

    std::istringstream in(src);
    std::string line, out;
    int n = 0;
    while (std::getline(in, line)) {
        ++n;
        size_t p = line.find_first_not_of(" \t");
        if (p == std::string::npos || line[p] != '#') {
            out += active() ? line : "";
            out += '\n';
            continue;
        }
        std::istringstream dl(line.substr(p + 1));
        std::string dir, name;
        dl >> dir >> name;
        int col = (int)p + 1;
        if (dir == "define") {
            if (name.empty()) d.Error(n, col, "#define needs a name");
            else if (active()) defs.insert(name);
        } else if (dir == "ifdef" || dir == "ifndef" || dir == "if") {
            d.conditional = true;
            if (name.empty()) d.Error(n, col, "#" + dir + " needs a name");
            bool cond = defs.count(name) > 0;
            if (dir == "ifndef") cond = !cond;
            bool parent = active();
            stack.push_back({parent && cond, parent, false, n});
        } else if (dir == "else") {
            if (stack.empty()) d.Error(n, col, "#else without #if");
            else if (stack.back().sawElse) d.Error(n, col, "second #else for the #if on line " + std::to_string(stack.back().line));
            else {
                auto& f = stack.back();
                f.sawElse = true;
                f.active = f.parentActive && !f.active;
            }
        } else if (dir == "endif") {
            if (stack.empty()) d.Error(n, col, "#endif without #if");
            else stack.pop_back();
        } else {
            d.Error(n, col, "unknown directive #" + dir);
        }
        out += '\n';
    }
    if (!stack.empty()) d.Error(stack.back().line, 1, "#if without #endif");
    return out;
}

// ── lexer ──
std::vector<Token> Lex(const std::string& s, Diags& d) {
    std::vector<Token> t;
    int line = 1, col = 1;
    size_t i = 0;
    auto adv = [&](size_t k = 1) {
        for (size_t j = 0; j < k && i < s.size(); ++j, ++i) {
            if (s[i] == '\n') { ++line; col = 1; }
            else ++col;
        }
    };
    static const char* punct3[] = {nullptr};
    (void)punct3;
    static const char* punct2[] = {"..", "->", "+=", "-=", "*=", "/=", "<=", ">=", "==", "!=", "&&", "||"};
    while (i < s.size()) {
        char c = s[i];
        if (std::isspace((unsigned char)c)) { adv(); continue; }
        if (c == '/' && i + 1 < s.size() && s[i + 1] == '/') { while (i < s.size() && s[i] != '\n') adv(); continue; }
        if (c == '/' && i + 1 < s.size() && s[i + 1] == '*') {
            int l0 = line, c0 = col;
            adv(2);
            while (i + 1 < s.size() && !(s[i] == '*' && s[i + 1] == '/')) adv();
            if (i + 1 >= s.size()) { d.Error(l0, c0, "unterminated block comment"); break; }
            adv(2);
            continue;
        }
        int l0 = line, c0 = col;
        if (std::isalpha((unsigned char)c) || c == '_') {
            size_t b = i;
            while (i < s.size() && (std::isalnum((unsigned char)s[i]) || s[i] == '_')) adv();
            t.push_back({Tok::Ident, s.substr(b, i - b), l0, c0});
            continue;
        }
        // numbers: "1..4" is int, range, int - a '.' followed by '.' is not part of the number
        if (std::isdigit((unsigned char)c) || (c == '.' && i + 1 < s.size() && std::isdigit((unsigned char)s[i + 1]))) {
            size_t b = i;
            bool isFloat = false;
            while (i < s.size() && std::isdigit((unsigned char)s[i])) adv();
            if (i < s.size() && s[i] == '.' && !(i + 1 < s.size() && s[i + 1] == '.')) {
                isFloat = true;
                adv();
                while (i < s.size() && std::isdigit((unsigned char)s[i])) adv();
            }
            if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
                size_t save = i;
                int sl = line, sc = col;
                adv();
                if (i < s.size() && (s[i] == '+' || s[i] == '-')) adv();
                if (i < s.size() && std::isdigit((unsigned char)s[i])) {
                    isFloat = true;
                    while (i < s.size() && std::isdigit((unsigned char)s[i])) adv();
                } else { i = save; line = sl; col = sc; }
            }
            t.push_back({isFloat ? Tok::Float : Tok::Int, s.substr(b, i - b), l0, c0});
            continue;
        }
        bool matched = false;
        for (const char* p : punct2) {
            if (s.compare(i, 2, p) == 0) {
                t.push_back({Tok::Punct, p, l0, c0});
                adv(2);
                matched = true;
                break;
            }
        }
        if (matched) continue;
        if (std::string("{}()[];,.:=+-*/%<>!").find(c) != std::string::npos) {
            t.push_back({Tok::Punct, std::string(1, c), l0, c0});
            adv();
            continue;
        }
        d.Error(l0, c0, std::string("unexpected character '") + c + "'");
        adv();
    }
    t.push_back({Tok::End, "", line, col});
    return t;
}

// ── parser ──
namespace {

struct ParseError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

const std::set<std::string> kKeywords = {"shader", "properties", "attributes", "varyings", "vertex", "fragment", "compute",
                                         "fn", "out", "let", "var", "const", "return", "if", "else", "for", "in", "break", "continue", "discard", "true", "false"};

class Parser {
public:
    Parser(const std::vector<Token>& t, Diags& d) : t_(t), d_(d) {}

    std::optional<ShaderAST> Run() {
        ShaderAST ast;
        try {
            const Token& kw = Peek();
            Expect("shader");
            ast.line = kw.line; ast.col = kw.col;
            ast.name = ExpectIdent("shader name");
            Expect("{");
            while (!Is("}") && !AtEnd()) {
                try { TopLevel(ast); } catch (const ParseError&) { SyncTop(); }
            }
            Expect("}");
            if (!AtEnd()) Fail(Peek(), "only one shader per file");
        } catch (const ParseError&) {
            return std::nullopt;
        }
        if (!ast.hasVertex) d_.Error(ast.line, ast.col, "shader '" + ast.name + "' has no vertex block");
        if (!ast.hasFragment) d_.Error(ast.line, ast.col, "shader '" + ast.name + "' has no fragment block");
        return ast;
    }

private:
    const std::vector<Token>& t_;
    Diags& d_;
    size_t p_ = 0;

    const Token& Peek(size_t k = 0) const { return t_[std::min(p_ + k, t_.size() - 1)]; }
    bool AtEnd() const { return Peek().kind == Tok::End; }
    bool Is(const char* s) const { return (Peek().kind == Tok::Punct || Peek().kind == Tok::Ident) && Peek().text == s; }
    const Token& Next() { const Token& x = Peek(); if (!AtEnd()) ++p_; return x; }
    bool Accept(const char* s) { if (Is(s)) { ++p_; return true; } return false; }
    [[noreturn]] void Fail(const Token& at, const std::string& msg) {
        d_.Error(at.line, at.col, msg);
        throw ParseError(msg);
    }
    void Expect(const char* s) {
        if (!Accept(s)) Fail(Peek(), std::string("expected '") + s + "'" + Found());
    }
    std::string Found() const { return AtEnd() ? " at end of file" : ", found '" + Peek().text + "'"; }
    std::string ExpectIdent(const char* what) {
        const Token& x = Peek();
        if (x.kind != Tok::Ident || kKeywords.count(x.text)) Fail(x, std::string("expected ") + what + Found());
        ++p_;
        if (x.text.rfind("h_", 0) == 0 || x.text.rfind("gl_", 0) == 0) d_.Error(x.line, x.col, "identifiers starting with 'h_' or 'gl_' are reserved");
        return x.text;
    }
    ValueType ExpectType() {
        const Token& x = Peek();
        auto ty = x.kind == Tok::Ident ? TypeFromName(x.text) : std::nullopt;
        if (!ty) Fail(x, "expected a type" + Found());
        ++p_;
        return *ty;
    }
    // skip to the next top-level item after an error
    void SyncTop() {
        int depth = 0;
        while (!AtEnd()) {
            if (Is("{")) ++depth;
            if (Is("}")) { if (depth == 0) return; if (--depth == 0) { ++p_; return; } }
            if (Is(";") && depth == 0) { ++p_; return; }
            ++p_;
        }
    }
    void SyncStmt() {
        int depth = 0;
        while (!AtEnd()) {
            if (Is("{")) ++depth;
            else if (Is("}")) { if (depth == 0) return; --depth; }
            else if (Is(";") && depth == 0) { ++p_; return; }
            ++p_;
        }
    }

    void TopLevel(ShaderAST& ast) {
        const Token& kw = Peek();
        if (Accept("properties")) DeclBlock(ast.properties, true);
        else if (Accept("attributes")) DeclBlock(ast.attributes, false);
        else if (Accept("varyings")) DeclBlock(ast.varyings, false);
        else if (Accept("const")) {
            VarDecl v;
            v.line = Peek().line; v.col = Peek().col;
            v.type = ExpectType();
            v.name = ExpectIdent("constant name");
            Expect("=");
            v.init = Expression();
            Expect(";");
            ast.consts.push_back(std::move(v));
        } else if (Accept("fn")) ast.functions.push_back(Func(kw));
        else if (Accept("vertex")) {
            if (ast.hasVertex) d_.Error(kw.line, kw.col, "second vertex block");
            ast.hasVertex = true;
            ast.vertex = Block();
        } else if (Accept("fragment")) {
            if (ast.hasFragment) d_.Error(kw.line, kw.col, "second fragment block");
            ast.hasFragment = true;
            ast.fragment = Block();
        } else if (Accept("compute")) {
            d_.Error(kw.line, kw.col, "the compute stage is not supported by HSL 1.0 targets (Vertex and Fragment only)");
            Block();
        } else Fail(kw, "expected properties, attributes, varyings, const, fn, vertex or fragment" + Found());
    }

    void DeclBlock(std::vector<VarDecl>& out, bool allowDefault) {
        Expect("{");
        while (!Accept("}")) {
            if (AtEnd()) Fail(Peek(), "expected '}'");
            try {
                VarDecl v;
                v.line = Peek().line; v.col = Peek().col;
                v.type = ExpectType();
                v.name = ExpectIdent("a name");
                if (allowDefault && Accept("=")) v.init = Expression();
                Expect(";");
                out.push_back(std::move(v));
            } catch (const ParseError&) { SyncStmt(); }
        }
    }

    Function Func(const Token& kw) {
        Function f;
        f.line = kw.line; f.col = kw.col;
        f.name = ExpectIdent("function name");
        Expect("(");
        if (!Is(")")) {
            do {
                Param prm;
                prm.isOut = Accept("out");
                prm.type = ExpectType();
                prm.name = ExpectIdent("parameter name");
                f.params.push_back(prm);
            } while (Accept(","));
        }
        Expect(")");
        if (Accept("->")) f.ret = ExpectType();
        f.body = Block();
        return f;
    }

    std::vector<StmtPtr> Block() {
        Expect("{");
        std::vector<StmtPtr> out;
        while (!Accept("}")) {
            if (AtEnd()) Fail(Peek(), "expected '}'");
            try { out.push_back(Statement()); } catch (const ParseError&) { SyncStmt(); }
        }
        return out;
    }

    StmtPtr MakeStmt(StmtKind k, const Token& at) {
        auto s = std::make_unique<Stmt>();
        s->kind = k; s->line = at.line; s->col = at.col;
        return s;
    }

    StmtPtr Statement() {
        const Token& at = Peek();
        if (Accept("let") || Accept("var")) {
            auto s = MakeStmt(at.text == "let" ? StmtKind::Let : StmtKind::Var, at);
            s->name = ExpectIdent("variable name");
            if (Accept(":")) s->declType = ExpectType();
            if (Accept("=")) s->a = Expression();
            else if (s->kind == StmtKind::Let || !s->declType) Fail(Peek(), "expected '=' (a " + std::string(s->kind == StmtKind::Let ? "let" : "var without a type") + " needs a value)");
            Expect(";");
            return s;
        }
        if (Accept("if")) {
            auto s = MakeStmt(StmtKind::If, at);
            Expect("(");
            s->a = Expression();
            Expect(")");
            s->body = Block();
            if (Accept("else")) {
                if (Is("if")) s->elseBody.push_back(Statement());
                else s->elseBody = Block();
            }
            return s;
        }
        if (Accept("for")) {
            auto s = MakeStmt(StmtKind::For, at);
            s->name = ExpectIdent("loop variable");
            Expect("in");
            s->a = Expression();
            Expect("..");
            s->b = Expression();
            s->body = Block();
            return s;
        }
        if (Accept("break")) {
            auto s = MakeStmt(StmtKind::Break, at);
            Expect(";");
            return s;
        }
        if (Accept("continue")) {
            auto s = MakeStmt(StmtKind::Continue, at);
            Expect(";");
            return s;
        }
        if (Accept("return")) {
            auto s = MakeStmt(StmtKind::Return, at);
            if (!Is(";")) s->a = Expression();
            Expect(";");
            return s;
        }
        if (Accept("discard")) {
            auto s = MakeStmt(StmtKind::Discard, at);
            Expect(";");
            return s;
        }
        if (Is("{")) {
            auto s = MakeStmt(StmtKind::Block, at);
            s->body = Block();
            return s;
        }
        auto e = Expression();
        for (const char* op : {"=", "+=", "-=", "*=", "/="}) {
            if (Accept(op)) {
                auto s = MakeStmt(StmtKind::Assign, at);
                s->name = op;
                s->a = std::move(e);
                s->b = Expression();
                Expect(";");
                return s;
            }
        }
        auto s = MakeStmt(StmtKind::ExprStmt, at);
        s->a = std::move(e);
        Expect(";");
        return s;
    }

    ExprPtr MakeExpr(ExprKind k, const Token& at) {
        auto e = std::make_unique<Expr>();
        e->kind = k; e->line = at.line; e->col = at.col;
        return e;
    }

    // precedence climbing: || && ==,!= <,<=,>,>= +,- *,/,%
    ExprPtr Expression() { return Binary(0); }

    static int Prec(const std::string& op) {
        if (op == "||") return 1;
        if (op == "&&") return 2;
        if (op == "==" || op == "!=") return 3;
        if (op == "<" || op == "<=" || op == ">" || op == ">=") return 4;
        if (op == "+" || op == "-") return 5;
        if (op == "*" || op == "/" || op == "%") return 6;
        return 0;
    }

    ExprPtr Binary(int minPrec) {
        auto lhs = Unary();
        for (;;) {
            const Token& op = Peek();
            int prec = op.kind == Tok::Punct ? Prec(op.text) : 0;
            if (prec == 0 || prec <= minPrec) return lhs;
            ++p_;
            auto rhs = Binary(prec);
            auto e = MakeExpr(ExprKind::Binary, op);
            e->text = op.text;
            e->args.push_back(std::move(lhs));
            e->args.push_back(std::move(rhs));
            lhs = std::move(e);
        }
    }

    ExprPtr Unary() {
        const Token& at = Peek();
        if (at.kind == Tok::Punct && (at.text == "-" || at.text == "!")) {
            ++p_;
            auto e = MakeExpr(ExprKind::Unary, at);
            e->text = at.text;
            e->args.push_back(Unary());
            return e;
        }
        return Postfix(Primary());
    }

    ExprPtr Postfix(ExprPtr e) {
        for (;;) {
            const Token& at = Peek();
            if (Accept(".")) {
                auto m = MakeExpr(ExprKind::Member, at);
                const Token& f = Next();
                if (f.kind != Tok::Ident) Fail(f, "expected a field or swizzle after '.'");
                m->text = f.text;
                m->args.push_back(std::move(e));
                e = std::move(m);
            } else if (Accept("[")) {
                auto m = MakeExpr(ExprKind::Index, at);
                m->args.push_back(std::move(e));
                m->args.push_back(Expression());
                Expect("]");
                e = std::move(m);
            } else return e;
        }
    }

    ExprPtr Primary() {
        const Token& at = Peek();
        if (at.kind == Tok::Int || at.kind == Tok::Float) {
            ++p_;
            auto e = MakeExpr(at.kind == Tok::Int ? ExprKind::IntLit : ExprKind::FloatLit, at);
            e->number = std::stod(at.text);
            e->text = at.text;
            return e;
        }
        if (Accept("true") || Accept("false")) {
            auto e = MakeExpr(ExprKind::BoolLit, at);
            e->number = at.text == "true" ? 1 : 0;
            return e;
        }
        if (Accept("(")) {
            auto e = Expression();
            Expect(")");
            return e;
        }
        if (at.kind == Tok::Ident && (!kKeywords.count(at.text))) {
            ++p_;
            if (Accept("(")) {
                auto e = MakeExpr(ExprKind::Call, at);
                e->text = at.text;
                if (!Is(")")) {
                    do e->args.push_back(Expression());
                    while (Accept(","));
                }
                Expect(")");
                return e;
            }
            auto e = MakeExpr(ExprKind::Name, at);
            e->text = at.text;
            return e;
        }
        Fail(at, "expected an expression" + Found());
    }
};

}  // namespace

std::optional<ShaderAST> Parse(const std::vector<Token>& toks, Diags& d) { return Parser(toks, d).Run(); }

}  // namespace HLIB::Engine::Shaders::detail
