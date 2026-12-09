// HSL semantic analysis: resolves names, checks types, folds constants, computes reachability and validates the
// hardware profile. On success the AST carries all HIR annotations (Internal.hpp).
#include "Internal.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <set>

namespace HLIB::Engine::Shaders::detail {

namespace {

enum class Ctx { Function, Vertex, Fragment };

struct Local {
    ValueType type;
    SymKind kind;  // Local (let/var), Param, LoopVar
    bool mutableVar;
};

struct ProfileLimits {
    int textures, attributes, varyingSlots, blockBytes;
};
ProfileLimits Limits(Profile p) {
    switch (p) {
        case Profile::Basic: return {8, 8, 8, 16 * 1024};
        case Profile::Standard: return {16, 16, 15, 16 * 1024};
        case Profile::Advanced: return {32, 16, 31, 64 * 1024};
    }
    return {8, 8, 8, 16 * 1024};
}

std::string TypeName(ValueType t) { return ToString(t); }

class Sema {
public:
    Sema(ShaderAST& ast, const CompileOptions& opt, Diags& d) : ast_(ast), opt_(opt), d_(d) {}

    bool Run() {
        DeclareGlobals();
        for (auto& f : ast_.functions) funcs_[f.name] = &f;
        for (auto& f : ast_.functions) CheckFunction(f);
        CheckStage(ast_.vertex, Ctx::Vertex);
        CheckStage(ast_.fragment, Ctx::Fragment);
        MarkReachable();
        CheckRecursion();
        CheckProfile();
        return !d_.HasErrors();
    }

private:
    ShaderAST& ast_;
    const CompileOptions& opt_;
    Diags& d_;
    std::map<std::string, const VarDecl*> props_, attrs_, varys_, consts_;
    std::map<std::string, Function*> funcs_;
    std::vector<std::map<std::string, Local>> scopes_;
    Ctx ctx_ = Ctx::Function;
    Function* curFn_ = nullptr;
    std::set<std::string> vertexCalls_, fragmentCalls_;
    int returns_ = 0;
    int loopDepth_ = 0;

    // ── declarations ──
    void Unique(std::set<std::string>& seen, const std::string& name, int line, int col, const char* what) {
        if (!seen.insert(name).second) d_.Error(line, col, std::string("'") + name + "' is already declared (" + what + ")");
    }

    void DeclareGlobals() {
        std::set<std::string> globals;
        for (auto& c : ast_.consts) {
            Unique(globals, c.name, c.line, c.col, "constant");
            if (IsTexture(c.type)) d_.Error(c.line, c.col, "a constant cannot be a " + TypeName(c.type));
            CheckExpr(*c.init);
            Coerce(*c.init, c.type);
            if (c.init->type && *c.init->type != c.type)
                d_.Error(c.line, c.col, "constant '" + c.name + "' is " + TypeName(c.type) + " but its value is " + TypeName(*c.init->type));
            else if (c.init->type && !c.init->constValue)
                d_.Error(c.line, c.col, "the value of constant '" + c.name + "' is not a compile-time constant");
            consts_[c.name] = &c;
        }
        for (auto& p : ast_.properties) {
            Unique(globals, p.name, p.line, p.col, "property");
            if (p.init) {
                if (IsTexture(p.type)) d_.Error(p.line, p.col, "a " + TypeName(p.type) + " property cannot have a default value");
                CheckExpr(*p.init);
                Coerce(*p.init, p.type);
                if (p.init->type && *p.init->type != p.type)
                    d_.Error(p.line, p.col, "default of '" + p.name + "' is " + TypeName(*p.init->type) + ", expected " + TypeName(p.type));
                else if (p.init->type && !p.init->constValue)
                    d_.Error(p.line, p.col, "the default of '" + p.name + "' is not a compile-time constant");
            }
            props_[p.name] = &p;
        }
        std::set<std::string> a, v;
        for (auto& x : ast_.attributes) {
            Unique(a, x.name, x.line, x.col, "attribute");
            if (!IsFloatFamily(x.type)) d_.Error(x.line, x.col, "attribute '" + x.name + "' must be float, float2, float3 or float4 in HSL 1.0");
            attrs_[x.name] = &x;
        }
        for (auto& x : ast_.varyings) {
            Unique(v, x.name, x.line, x.col, "varying");
            if (IsTexture(x.type) || x.type == ValueType::Bool) d_.Error(x.line, x.col, "varying '" + x.name + "' cannot be " + TypeName(x.type));
            varys_[x.name] = &x;
        }
        for (auto& f : ast_.functions) {
            Unique(globals, f.name, f.line, f.col, "function");
            if (TypeFromName(f.name)) d_.Error(f.line, f.col, "'" + f.name + "' is a type name");
        }
    }

    // ── scopes ──
    Local* Find(const std::string& n) {
        for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
            auto f = it->find(n);
            if (f != it->end()) return &f->second;
        }
        return nullptr;
    }
    void Declare(const std::string& n, Local l, int line, int col) {
        if (scopes_.back().count(n)) d_.Error(line, col, "'" + n + "' is already declared in this scope");
        else if (props_.count(n) || consts_.count(n)) d_.Error(line, col, "'" + n + "' hides a property or constant of the same name");
        scopes_.back()[n] = l;
    }

    void CheckFunction(Function& f) {
        ctx_ = Ctx::Function;
        curFn_ = &f;
        returns_ = 0;
        loopDepth_ = 0;
        scopes_.assign(1, {});
        std::set<std::string> seen;
        for (auto& p : f.params) {
            if (IsTexture(p.type)) d_.Error(f.line, f.col, "parameter '" + p.name + "': textures are read through properties, not passed");
            if (!seen.insert(p.name).second) d_.Error(f.line, f.col, "duplicate parameter '" + p.name + "'");
            scopes_.back()[p.name] = {p.type, SymKind::Param, p.isOut};
        }
        Stmts(f.body);
        if (f.ret && returns_ == 0) d_.Error(f.line, f.col, "function '" + f.name + "' must return a " + TypeName(*f.ret));
        curFn_ = nullptr;
    }

    void CheckStage(std::vector<StmtPtr>& body, Ctx c) {
        ctx_ = c;
        curFn_ = nullptr;
        returns_ = 0;
        loopDepth_ = 0;
        scopes_.assign(1, {});
        Stmts(body);
        bool present = c == Ctx::Vertex ? ast_.hasVertex : ast_.hasFragment;
        if (present && returns_ == 0)
            d_.Error(ast_.line, ast_.col, c == Ctx::Vertex ? "the vertex block must return the clip-space position (float4)" : "the fragment block must return a color (float4)");
    }

    // ── statements ──
    void Stmts(std::vector<StmtPtr>& list) {
        scopes_.emplace_back();
        for (auto& s : list) Statement(*s);
        scopes_.pop_back();
    }

    void Statement(Stmt& s) {
        switch (s.kind) {
            case StmtKind::Let:
            case StmtKind::Var: {
                ValueType t = s.declType.value_or(ValueType::Float);
                if (s.a) {
                    CheckExpr(*s.a);
                    if (s.declType) Coerce(*s.a, *s.declType);
                    if (s.a->type) {
                        if (s.declType && *s.a->type != *s.declType)
                            d_.Error(s.line, s.col, "'" + s.name + "' is " + TypeName(*s.declType) + " but the value is " + TypeName(*s.a->type));
                        if (!s.declType) t = *s.a->type;
                    }
                }
                if (IsTexture(t)) d_.Error(s.line, s.col, "a variable cannot hold a " + TypeName(t));
                s.declType = t;
                Declare(s.name, {t, SymKind::Local, s.kind == StmtKind::Var}, s.line, s.col);
                break;
            }
            case StmtKind::Assign: {
                CheckExpr(*s.a);
                CheckExpr(*s.b);
                if (!s.a->type || !s.b->type) break;
                CheckLvalue(*s.a);
                ValueType t = *s.a->type;
                if (s.name == "=") {
                    Coerce(*s.b, t);
                    if (*s.b->type != t) d_.Error(s.line, s.col, "cannot assign " + TypeName(*s.b->type) + " to " + TypeName(t));
                } else {
                    auto r = ArithResult(s.name.substr(0, 1), *s.a, *s.b, s.line, s.col);
                    if (r && *r != t) d_.Error(s.line, s.col, "'" + s.name + "' would change the type of the target from " + TypeName(t) + " to " + TypeName(*r));
                }
                break;
            }
            case StmtKind::If:
                CheckExpr(*s.a);
                if (s.a->type && *s.a->type != ValueType::Bool) d_.Error(s.a->line, s.a->col, "condition must be bool, not " + TypeName(*s.a->type));
                Stmts(s.body);
                Stmts(s.elseBody);
                break;
            case StmtKind::For:
                CheckExpr(*s.a);
                CheckExpr(*s.b);
                for (Expr* e : {s.a.get(), s.b.get()})
                    if (e->type && *e->type != ValueType::Int) d_.Error(e->line, e->col, "loop bounds must be int, not " + TypeName(*e->type));
                scopes_.emplace_back();
                scopes_.back()[s.name] = {ValueType::Int, SymKind::LoopVar, false};
                ++loopDepth_;
                Stmts(s.body);
                --loopDepth_;
                scopes_.pop_back();
                break;
            case StmtKind::Break:
                if (loopDepth_ == 0) d_.Error(s.line, s.col, "break is only allowed inside a loop");
                break;
            case StmtKind::Continue:
                if (loopDepth_ == 0) d_.Error(s.line, s.col, "continue is only allowed inside a loop");
                break;
            case StmtKind::Return: {
                ++returns_;
                std::optional<ValueType> want;
                if (ctx_ == Ctx::Function) want = curFn_->ret;
                else want = ValueType::Float4;
                if (!s.a) {
                    if (want) d_.Error(s.line, s.col, "return needs a " + TypeName(*want) + " value");
                    break;
                }
                CheckExpr(*s.a);
                if (!want) { d_.Error(s.line, s.col, "function '" + curFn_->name + "' has no result type ('-> T')"); break; }
                Coerce(*s.a, *want);
                if (s.a->type && *s.a->type != *want) d_.Error(s.line, s.col, "returns " + TypeName(*s.a->type) + ", expected " + TypeName(*want));
                break;
            }
            case StmtKind::Discard:
                if (ctx_ != Ctx::Fragment) d_.Error(s.line, s.col, "discard is only allowed in the fragment block");
                break;
            case StmtKind::ExprStmt:
                allowVoid_ = true;
                CheckExpr(*s.a);
                allowVoid_ = false;
                if (s.a->kind != ExprKind::Call) d_.Warning(s.line, s.col, "expression result is unused");
                break;
            case StmtKind::Block:
                Stmts(s.body);
                break;
        }
    }

    void CheckLvalue(Expr& e) {
        switch (e.kind) {
            case ExprKind::Name:
                if (e.sym == SymKind::Local || e.sym == SymKind::Param) {
                    if (!Find(e.text)->mutableVar)
                        d_.Error(e.line, e.col, e.sym == SymKind::Param ? "'" + e.text + "' is an input parameter and cannot be assigned (use out)" : "'" + e.text + "' is a let binding and cannot be assigned (use var)");
                    return;
                }
                d_.Error(e.line, e.col, "'" + e.text + "' cannot be assigned");
                return;
            case ExprKind::Member:
                if (e.sym == SymKind::Varying) {
                    if (ctx_ != Ctx::Vertex) d_.Error(e.line, e.col, "varyings are written only in the vertex block");
                    return;
                }
                if (e.isSwizzle) {
                    std::set<char> comps(e.text.begin(), e.text.end());
                    if (comps.size() != e.text.size()) d_.Error(e.line, e.col, "swizzle '" + e.text + "' repeats a component and cannot be assigned");
                    CheckLvalue(*e.args[0]);
                    return;
                }
                break;
            case ExprKind::Index:
                CheckLvalue(*e.args[0]);
                return;
            default: break;
        }
        d_.Error(e.line, e.col, "this expression cannot be assigned");
    }

    // ── expressions ──
    // An integer literal (possibly negated) used where a float is expected becomes a float literal.
    static bool IsIntLiteral(const Expr& e) {
        return e.kind == ExprKind::IntLit || (e.kind == ExprKind::Unary && e.text == "-" && IsIntLiteral(*e.args[0]));
    }
    void Coerce(Expr& e, ValueType want) {
        if (!e.type || *e.type != ValueType::Int || BaseScalar(want) != ValueType::Float || !IsIntLiteral(e)) return;
        for (Expr* x = &e;; x = x->args[0].get()) {  // the value is unchanged; only the type (and the literal's kind) change
            x->type = ValueType::Float;
            if (x->kind != ExprKind::Unary) { x->kind = ExprKind::FloatLit; break; }
        }
    }

    void CheckExpr(Expr& e) {
        switch (e.kind) {
            case ExprKind::IntLit: e.type = ValueType::Int; e.constValue = std::vector<double>{e.number}; return;
            case ExprKind::FloatLit: e.type = ValueType::Float; e.constValue = std::vector<double>{e.number}; return;
            case ExprKind::BoolLit: e.type = ValueType::Bool; e.constValue = std::vector<double>{e.number}; return;
            case ExprKind::Name: return NameExpr(e);
            case ExprKind::Member: return MemberExpr(e);
            case ExprKind::Index: return IndexExpr(e);
            case ExprKind::Call: return CallExpr(e);
            case ExprKind::Unary: return UnaryExpr(e);
            case ExprKind::Binary: return BinaryExpr(e);
        }
    }

    void NameExpr(Expr& e) {
        if (e.text == "attr" || e.text == "vary") { d_.Error(e.line, e.col, "'" + e.text + "' must be followed by '.<name>'"); return; }
        if (Local* l = Find(e.text)) { e.type = l->type; e.sym = l->kind; return; }
        if (auto c = consts_.find(e.text); c != consts_.end()) {
            e.type = c->second->type;
            e.sym = SymKind::Const;
            if (c->second->init) e.constValue = c->second->init->constValue;
            return;
        }
        if (auto p = props_.find(e.text); p != props_.end()) { e.type = p->second->type; e.sym = SymKind::Property; return; }
        if (funcs_.count(e.text)) { d_.Error(e.line, e.col, "function '" + e.text + "' must be called"); return; }
        d_.Error(e.line, e.col, "unknown name '" + e.text + "'");
    }

    void MemberExpr(Expr& e) {
        Expr& obj = *e.args[0];
        if (obj.kind == ExprKind::Name && (obj.text == "attr" || obj.text == "vary") && !Find(obj.text)) {
            bool isAttr = obj.text == "attr";
            auto& table = isAttr ? attrs_ : varys_;
            auto it = table.find(e.text);
            if (it == table.end()) { d_.Error(e.line, e.col, std::string("no ") + (isAttr ? "attribute" : "varying") + " named '" + e.text + "'"); return; }
            if (ctx_ == Ctx::Function) { d_.Error(e.line, e.col, std::string(isAttr ? "attributes" : "varyings") + " are only available in the vertex and fragment blocks"); return; }
            if (isAttr && ctx_ != Ctx::Vertex) { d_.Error(e.line, e.col, "attributes are only available in the vertex block"); return; }
            e.type = it->second->type;
            e.sym = isAttr ? SymKind::Attribute : SymKind::Varying;
            return;
        }
        CheckExpr(obj);
        if (!obj.type) return;
        ValueType t = *obj.type;
        if (!IsVector(t)) { d_.Error(e.line, e.col, TypeName(t) + " has no field '" + e.text + "'"); return; }
        const std::string xyzw = "xyzw", rgba = "rgba";
        bool useX = xyzw.find(e.text[0]) != std::string::npos;
        const std::string& set = useX ? xyzw : rgba;
        int n = VectorSize(t);
        if (e.text.size() > 4) { d_.Error(e.line, e.col, "swizzle '" + e.text + "' is longer than 4"); return; }
        std::vector<double> folded;
        for (char c : e.text) {
            auto idx = set.find(c);
            if (idx == std::string::npos) { d_.Error(e.line, e.col, "invalid swizzle '" + e.text + "' (use xyzw or rgba, not mixed)"); return; }
            if ((int)idx >= n) { d_.Error(e.line, e.col, "swizzle '" + e.text + "' reads past the end of a " + TypeName(t)); return; }
            if (obj.constValue) folded.push_back((*obj.constValue)[idx]);
        }
        e.isSwizzle = true;
        e.type = VectorOf(BaseScalar(t), (int)e.text.size());
        if (obj.constValue) e.constValue = folded;
    }

    void IndexExpr(Expr& e) {
        CheckExpr(*e.args[0]);
        CheckExpr(*e.args[1]);
        if (!e.args[0]->type || !e.args[1]->type) return;
        if (*e.args[1]->type != ValueType::Int) { d_.Error(e.line, e.col, "index must be int"); return; }
        ValueType t = *e.args[0]->type;
        if (IsVector(t)) e.type = BaseScalar(t);
        else if (IsMatrix(t)) e.type = VectorOf(ValueType::Float, VectorSize(t));
        else { d_.Error(e.line, e.col, "cannot index a " + TypeName(t)); return; }
        if (e.args[1]->constValue) {
            int i = (int)(*e.args[1]->constValue)[0];
            if (i < 0 || i >= VectorSize(t)) d_.Error(e.line, e.col, "index " + std::to_string(i) + " is out of range for " + TypeName(t));
        }
    }

    void UnaryExpr(Expr& e) {
        Expr& x = *e.args[0];
        CheckExpr(x);
        if (!x.type) return;
        if (e.text == "!") {
            if (*x.type != ValueType::Bool) { d_.Error(e.line, e.col, "'!' needs bool, not " + TypeName(*x.type)); return; }
        } else if (*x.type == ValueType::Bool || IsTexture(*x.type)) {
            d_.Error(e.line, e.col, "cannot negate a " + TypeName(*x.type));
            return;
        }
        e.type = x.type;
        if (x.constValue) {
            auto v = *x.constValue;
            for (auto& c : v) c = e.text == "-" ? -c : (c == 0 ? 1 : 0);
            e.constValue = v;
        }
    }

    // result type of lhs op rhs for + - * / % (after literal coercion); reports errors
    std::optional<ValueType> ArithResult(const std::string& op, Expr& l, Expr& r, int line, int col) {
        // a literal int next to a float-family operand becomes a float
        if (BaseScalar(*l.type) == ValueType::Float && *l.type != ValueType::Bool) Coerce(r, *l.type);
        if (BaseScalar(*r.type) == ValueType::Float && *r.type != ValueType::Bool) Coerce(l, *r.type);
        ValueType a = *l.type, b = *r.type;
        auto bad = [&] {
            d_.Error(line, col, "operator '" + op + "' cannot combine " + TypeName(a) + " and " + TypeName(b));
            return std::optional<ValueType>{};
        };
        if (a == ValueType::Bool || b == ValueType::Bool || IsTexture(a) || IsTexture(b)) return bad();
        if (op == "%") {
            if (!IsIntFamily(a) || !IsIntFamily(b)) { d_.Error(line, col, "'%' is integer-only"); return std::nullopt; }
        }
        if (a == b) return a;
        if (BaseScalar(a) != BaseScalar(b)) return bad();
        if (IsScalar(a)) return b;  // scalar op vector / matrix
        if (IsScalar(b)) return a;
        if (op == "*") {
            if (IsMatrix(a) && IsVector(b) && VectorSize(a) == VectorSize(b)) return b;
            if (IsVector(a) && IsMatrix(b) && VectorSize(a) == VectorSize(b)) return a;
        }
        return bad();
    }

    static double Apply(const std::string& op, double x, double y, bool integer) {
        if (op == "+") return x + y;
        if (op == "-") return x - y;
        if (op == "*") return x * y;
        if (op == "/") return integer ? (y == 0 ? 0 : std::trunc(x / y)) : x / y;
        if (op == "%") return y == 0 ? 0 : std::fmod(x, y);
        return 0;
    }

    void BinaryExpr(Expr& e) {
        Expr& l = *e.args[0];
        Expr& r = *e.args[1];
        CheckExpr(l);
        CheckExpr(r);
        if (!l.type || !r.type) return;
        const std::string& op = e.text;
        if (op == "&&" || op == "||") {
            if (*l.type != ValueType::Bool || *r.type != ValueType::Bool) { d_.Error(e.line, e.col, "'" + op + "' needs bool operands"); return; }
            e.type = ValueType::Bool;
            if (l.constValue && r.constValue)
                e.constValue = std::vector<double>{op == "&&" ? double((*l.constValue)[0] && (*r.constValue)[0]) : double((*l.constValue)[0] || (*r.constValue)[0])};
            return;
        }
        if (op == "<" || op == "<=" || op == ">" || op == ">=" || op == "==" || op == "!=") {
            if (BaseScalar(*l.type) == ValueType::Float) Coerce(r, *l.type);
            if (BaseScalar(*r.type) == ValueType::Float) Coerce(l, *r.type);
            bool eq = op == "==" || op == "!=";
            if (*l.type != *r.type || IsTexture(*l.type) || (!eq && !IsScalar(*l.type)) || (!eq && *l.type == ValueType::Bool)) {
                d_.Error(e.line, e.col, "cannot compare " + TypeName(*l.type) + " " + op + " " + TypeName(*r.type));
                return;
            }
            e.type = ValueType::Bool;
            if (l.constValue && r.constValue && IsScalar(*l.type)) {
                double x = (*l.constValue)[0], y = (*r.constValue)[0];
                bool v = op == "<" ? x < y : op == "<=" ? x <= y : op == ">" ? x > y : op == ">=" ? x >= y : op == "==" ? x == y : x != y;
                e.constValue = std::vector<double>{double(v)};
            }
            return;
        }
        auto t = ArithResult(op, l, r, e.line, e.col);
        if (!t) return;
        e.type = t;
        // fold component-wise for scalar/vector operands (matrix products are not folded)
        if (l.constValue && r.constValue && !IsMatrix(*l.type) && !IsMatrix(*r.type)) {
            const auto& a = *l.constValue;
            const auto& b = *r.constValue;
            size_t n = std::max(a.size(), b.size());
            std::vector<double> v(n);
            bool integer = BaseScalar(*t) == ValueType::Int;
            for (size_t i = 0; i < n; ++i) v[i] = Apply(op, a[a.size() == 1 ? 0 : i], b[b.size() == 1 ? 0 : i], integer);
            e.constValue = v;
        }
    }

    // ── calls ──
    void CallExpr(Expr& e) {
        bool allowVoid = allowVoid_;
        allowVoid_ = false;
        for (auto& a : e.args) CheckExpr(*a);
        allowVoid_ = allowVoid;
        for (auto& a : e.args) if (!a->type) return;
        if (auto ctor = TypeFromName(e.text)) return Constructor(e, *ctor);
        if (auto f = funcs_.find(e.text); f != funcs_.end()) return UserCall(e, *f->second);
        return Builtin(e);
    }

    void Constructor(Expr& e, ValueType t) {
        e.callKind = Expr::CallKind::Constructor;
        if (IsTexture(t) || t == ValueType::Bool) { d_.Error(e.line, e.col, "cannot construct a " + TypeName(t)); return; }
        int want = ComponentCount(t);
        int have = 0;
        for (auto& a : e.args) {
            if (BaseScalar(t) == ValueType::Float) Coerce(*a, VectorOf(ValueType::Float, VectorSize(*a->type)));
            if (*a->type == ValueType::Bool || IsTexture(*a->type)) { d_.Error(a->line, a->col, "cannot build a " + TypeName(t) + " from " + TypeName(*a->type)); return; }
            have += ComponentCount(*a->type);
        }
        bool splat = e.args.size() == 1 && IsScalar(*e.args[0]->type);
        bool matFromMat = e.args.size() == 1 && IsMatrix(t) && IsMatrix(*e.args[0]->type);
        if (e.args.empty() || (!splat && !matFromMat && have != want)) {
            d_.Error(e.line, e.col, TypeName(t) + " needs " + std::to_string(want) + " components, got " + std::to_string(have));
            return;
        }
        e.type = t;
        if (std::all_of(e.args.begin(), e.args.end(), [](auto& a) { return a->constValue.has_value(); }) && !IsMatrix(t)) {
            std::vector<double> v;
            for (auto& a : e.args) v.insert(v.end(), a->constValue->begin(), a->constValue->end());
            if (splat) v.assign(want, v[0]);
            if (BaseScalar(t) == ValueType::Int) for (auto& x : v) x = std::trunc(x);
            e.constValue = v;
        }
    }

    void UserCall(Expr& e, Function& f) {
        e.callKind = Expr::CallKind::User;
        if (e.args.size() != f.params.size()) {
            d_.Error(e.line, e.col, "'" + f.name + "' takes " + std::to_string(f.params.size()) + " argument(s), got " + std::to_string(e.args.size()));
            return;
        }
        for (size_t i = 0; i < e.args.size(); ++i) {
            if (f.params[i].isOut) {
                CheckLvalue(*e.args[i]);
            } else {
                Coerce(*e.args[i], f.params[i].type);
            }
            if (*e.args[i]->type != f.params[i].type) {
                d_.Error(e.args[i]->line, e.args[i]->col, "argument " + std::to_string(i + 1) + " of '" + f.name + "' is " + TypeName(*e.args[i]->type) + ", expected " + TypeName(f.params[i].type));
                return;
            }
        }
        if (curFn_) curFn_->calls.push_back(f.name);
        else (ctx_ == Ctx::Vertex ? vertexCalls_ : fragmentCalls_).insert(f.name);
        if (!f.ret && !allowVoid_) d_.Error(e.line, e.col, "'" + f.name + "' returns nothing and cannot be used as a value");
        e.type = f.ret;  // empty for a statement call of a function without result
    }
    bool allowVoid_ = false;

    void Builtin(Expr& e) {
        e.callKind = Expr::CallKind::Builtin;
        const std::string& n = e.text;
        size_t argc = e.args.size();
        auto argsErr = [&](const std::string& sig) { d_.Error(e.line, e.col, "no match for " + n + "(" + ArgList(e) + "); expected " + sig); };

        if (n == "front_facing") {
            if (argc != 0) return argsErr("front_facing()");
            if (ctx_ != Ctx::Fragment) { d_.Error(e.line, e.col, "front_facing() is only available in the fragment block"); return; }
            e.type = ValueType::Bool;
            return;
        }
        if (n == "frag_coord") {
            if (argc != 0) return argsErr("frag_coord()");
            if (ctx_ != Ctx::Fragment) { d_.Error(e.line, e.col, "frag_coord() is only available in the fragment block"); return; }
            e.type = ValueType::Float4;
            return;
        }
        if (n == "sample") {
            if (argc == 2 && *e.args[0]->type == ValueType::Texture2D) {
                Coerce(*e.args[1], ValueType::Float2);
                if (*e.args[1]->type == ValueType::Float2) { e.type = ValueType::Float4; return; }
            }
            if (argc == 2 && *e.args[0]->type == ValueType::Texture3D) {
                Coerce(*e.args[1], ValueType::Float3);
                if (*e.args[1]->type == ValueType::Float3) { e.type = ValueType::Float4; return; }
            }
            return argsErr("sample(texture2D, float2) or sample(texture3D, float3)");
        }
        if (n == "transpose") {
            if (argc != 1 || !IsMatrix(*e.args[0]->type)) return argsErr("transpose(float2x2|float3x3|float4x4)");
            e.type = e.args[0]->type;
            return;
        }
        if (n == "cross") {
            for (auto& a : e.args) Coerce(*a, ValueType::Float3);
            if (argc != 2 || *e.args[0]->type != ValueType::Float3 || *e.args[1]->type != ValueType::Float3) return argsErr("cross(float3, float3)");
            e.type = ValueType::Float3;
            return;
        }
        // generic T in {float, float2, float3, float4}; 'S' positions accept float as well
        struct Sig { const char* pattern; bool scalarResult; };  // pattern: T=generic, F=float scalar
        static const std::map<std::string, std::vector<Sig>> table = {
            {"abs", {{"T", false}}}, {"sign", {{"T", false}}}, {"floor", {{"T", false}}}, {"ceil", {{"T", false}}},
            {"fract", {{"T", false}}}, {"sqrt", {{"T", false}}}, {"exp", {{"T", false}}}, {"log", {{"T", false}}},
            {"sin", {{"T", false}}}, {"cos", {{"T", false}}}, {"tan", {{"T", false}}},
            {"asin", {{"T", false}}}, {"acos", {{"T", false}}}, {"atan", {{"T", false}, {"TT", false}}},
            {"degrees", {{"T", false}}}, {"radians", {{"T", false}}}, {"saturate", {{"T", false}}},
            {"normalize", {{"T", false}}}, {"length", {{"T", true}}},
            {"min", {{"TT", false}}}, {"max", {{"TT", false}}}, {"pow", {{"TT", false}}}, {"step", {{"TT", false}}},
            {"reflect", {{"TT", false}}}, {"dot", {{"TT", true}}}, {"distance", {{"TT", true}}},
            {"clamp", {{"TTT", false}, {"TFF", false}}}, {"mix", {{"TTT", false}, {"TTF", false}}},
            {"smoothstep", {{"TTT", false}, {"FFT", false}}},
        };
        auto it = table.find(n);
        if (it == table.end()) { d_.Error(e.line, e.col, "unknown function '" + n + "'"); return; }
        // T comes from the first non-literal float-family argument in a T position
        for (const Sig& sig : it->second) {
            if (std::string(sig.pattern).size() != argc) continue;
            std::optional<ValueType> T;
            for (size_t i = 0; i < argc; ++i)
                if (sig.pattern[i] == 'T' && IsFloatFamily(*e.args[i]->type) && !(IsIntLiteral(*e.args[i]))) { T = *e.args[i]->type; break; }
            if (!T) {
                bool allNum = true;
                for (size_t i = 0; i < argc; ++i) allNum = allNum && (IsIntLiteral(*e.args[i]) || IsFloatFamily(*e.args[i]->type));
                if (!allNum) continue;
                T = ValueType::Float;
                for (size_t i = 0; i < argc; ++i) if (sig.pattern[i] == 'T' && IsFloatFamily(*e.args[i]->type)) { T = *e.args[i]->type; break; }
            }
            bool ok = true;
            for (size_t i = 0; i < argc && ok; ++i) {
                ValueType want = sig.pattern[i] == 'T' ? *T : ValueType::Float;
                Coerce(*e.args[i], want);
                ok = *e.args[i]->type == want;
            }
            if (!ok) continue;
            e.type = sig.scalarResult ? ValueType::Float : *T;
            return;
        }
        std::string sigs;
        for (const Sig& s : it->second) {
            std::string p;
            for (const char* c = s.pattern; *c; ++c) p += std::string(p.empty() ? "" : ", ") + (*c == 'T' ? "T" : "float");
            sigs += (sigs.empty() ? "" : " or ") + n + "(" + p + ")";
        }
        argsErr(sigs + " with T = float..float4");
    }

    static std::string ArgList(const Expr& e) {
        std::string s;
        for (auto& a : e.args) s += (s.empty() ? "" : ", ") + (a->type ? TypeName(*a->type) : std::string("?"));
        return s;
    }

    // ── reachability (optimisation) and recursion ──
    void MarkReachable() {
        std::function<void(const std::string&, bool)> mark = [&](const std::string& name, bool vertex) {
            auto it = funcs_.find(name);
            if (it == funcs_.end()) return;
            Function& f = *it->second;
            bool& flag = vertex ? f.usedByVertex : f.usedByFragment;
            if (flag) return;
            flag = true;
            for (auto& c : f.calls) mark(c, vertex);
        };
        for (auto& n : vertexCalls_) mark(n, true);
        for (auto& n : fragmentCalls_) mark(n, false);
        for (auto& f : ast_.functions)
            if (!f.usedByVertex && !f.usedByFragment && !d_.conditional) d_.Warning(f.line, f.col, "function '" + f.name + "' is never used");
    }

    void CheckRecursion() {
        std::map<std::string, int> state;  // 0 unvisited, 1 on the DFS stack, 2 finished
        std::set<std::string> reported;
        std::function<void(Function&)> visit = [&](Function& f) {
            state[f.name] = 1;
            for (auto& c : f.calls) {
                auto it = funcs_.find(c);
                if (it == funcs_.end()) continue;
                if (state[c] == 1) {
                    if (reported.insert(c).second)
                        d_.Error(it->second->line, it->second->col, "function '" + c + "' is recursive (GPU shading languages do not support recursion)");
                } else if (state[c] == 0) visit(*it->second);
            }
            state[f.name] = 2;
        };
        for (auto& f : ast_.functions)
            if (state[f.name] == 0) visit(f);
    }

    // ── hardware profile (Rule 12: validate before code generation) ──
    void CheckProfile() {
        ProfileLimits lim = Limits(opt_.profile);
        const char* pname = opt_.profile == Profile::Basic ? "Basic" : opt_.profile == Profile::Standard ? "Standard" : "Advanced";
        int textures = 0, slots = 0;
        for (auto& p : ast_.properties) textures += IsTexture(p.type);
        for (auto& v : ast_.varyings) slots += IsMatrix(v.type) ? VectorSize(v.type) : 1;
        if (textures > lim.textures) d_.Error(ast_.line, ast_.col, std::to_string(textures) + " textures exceed the " + pname + " profile limit of " + std::to_string(lim.textures));
        if ((int)ast_.attributes.size() > lim.attributes) d_.Error(ast_.line, ast_.col, std::to_string(ast_.attributes.size()) + " attributes exceed the " + pname + " profile limit of " + std::to_string(lim.attributes));
        if (slots > lim.varyingSlots) d_.Error(ast_.line, ast_.col, std::to_string(slots) + " varying slots exceed the " + pname + " profile limit of " + std::to_string(lim.varyingSlots));
        Reflection r;
        BuildReflection(ast_, r);
        if ((int)r.propertyBlockSize > lim.blockBytes) d_.Error(ast_.line, ast_.col, "property block of " + std::to_string(r.propertyBlockSize) + " bytes exceeds the " + pname + " profile limit");
    }
};

}  // namespace

bool Analyze(ShaderAST& ast, const CompileOptions& opt, Diags& d) { return Sema(ast, opt, d).Run(); }

}  // namespace HLIB::Engine::Shaders::detail
