// HSL compiler internals: tokens, AST and HIR annotations. The parser builds the AST; semantic analysis resolves every
// name and type in place, which turns the same tree into HIR 1.0 (Documentation/HSL-1.1.md §8). Codegen reads only HIR.
#pragma once

#include "HLIB/Engine/Shaders/Shaders.hpp"

#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace HLIB::Engine::Shaders::detail {

// ── diagnostics sink shared by all phases ──
struct Diags {
    std::string file;
    std::vector<Diagnostic> list;
    bool conditional = false;  // the source used #if/#ifdef/#ifndef: reachability depends on the variant
    bool HasErrors() const;
    void Error(int line, int col, std::string msg);
    void Warning(int line, int col, std::string msg);
};

// ── preprocessor + lexer ──
std::string Preprocess(const std::string& src, const std::vector<std::string>& defines, Diags& d);

enum class Tok { Ident, Int, Float, Punct, End };
struct Token {
    Tok kind;
    std::string text;
    int line, col;
};
std::vector<Token> Lex(const std::string& src, Diags& d);

// ── AST / HIR ──
enum class SymKind { None, Local, Param, Const, Property, Attribute, Varying, LoopVar };

struct Expr;
using ExprPtr = std::unique_ptr<Expr>;

enum class ExprKind { IntLit, FloatLit, BoolLit, Name, Member, Index, Call, Unary, Binary };

struct Expr {
    ExprKind kind;
    int line = 0, col = 0;
    std::string text;           // Name: identifier · Member: field · Call: callee · Unary/Binary: operator
    double number = 0;          // literals
    std::vector<ExprPtr> args;  // Member/Index/Unary: args[0] is the operand; Binary: lhs, rhs; Call: arguments

    // HIR annotations (filled by semantic analysis)
    std::optional<ValueType> type;     // empty = erroneous expression (already reported)
    SymKind sym = SymKind::None;       // for Name / attr.x / vary.x
    bool isSwizzle = false;
    enum class CallKind { None, Constructor, Builtin, User } callKind = CallKind::None;
    std::optional<std::vector<double>> constValue;  // set when the expression folds to a constant
};

enum class StmtKind { Let, Var, Assign, If, For, Break, Continue, Return, Discard, ExprStmt, Block };

struct Stmt;
using StmtPtr = std::unique_ptr<Stmt>;

struct Stmt {
    StmtKind kind;
    int line = 0, col = 0;
    std::string name;                   // Let/Var/For: variable · Assign: operator ("=", "+=", ...)
    std::optional<ValueType> declType;  // Var with explicit type; filled for Let/Var by sema
    ExprPtr a, b;                       // Let/Var: a=init · Assign: a=target b=value · If: a=cond · For: a=from b=to · Return: a
    std::vector<StmtPtr> body, elseBody;
};

struct VarDecl {
    std::string name;
    ValueType type;
    ExprPtr init;  // properties: default · consts: value
    int line = 0, col = 0;
};

struct Param {
    std::string name;
    ValueType type;
    bool isOut = false;
};

struct Function {
    std::string name;
    std::vector<Param> params;
    std::optional<ValueType> ret;  // empty = no result
    std::vector<StmtPtr> body;
    int line = 0, col = 0;
    bool usedByVertex = false, usedByFragment = false;  // reachability (optimisation: unreachable functions are not emitted)
    std::vector<std::string> calls;                     // user functions called directly (filled by sema)
};

struct ShaderAST {
    std::string name;
    int line = 0, col = 0;
    std::vector<VarDecl> properties, attributes, varyings, consts;
    std::vector<Function> functions;
    std::vector<StmtPtr> vertex, fragment;
    bool hasVertex = false, hasFragment = false;
};

std::optional<ShaderAST> Parse(const std::vector<Token>& toks, Diags& d);
std::optional<ValueType> TypeFromName(const std::string& name);  // "float3" -> Float3, "color" -> Float4

// semantic analysis + optimisation (constant folding, reachability). Returns false on errors.
bool Analyze(ShaderAST& ast, const CompileOptions& opt, Diags& d);

// code generation
struct GlslOut {
    std::string vertex, fragment;
};
GlslOut GenerateGlsl(const ShaderAST& ast, Target target, Reflection& refl);
void BuildReflection(const ShaderAST& ast, Reflection& refl);
bool SpirvFromGlsl(const std::string& glsl, Stage stage, std::vector<uint32_t>& out, std::string& log);

// type helpers shared by sema and codegen
bool IsFloatFamily(ValueType t);  // float, floatN
bool IsIntFamily(ValueType t);    // int, intN
bool IsMatrix(ValueType t);
bool IsVector(ValueType t);
bool IsScalar(ValueType t);
ValueType BaseScalar(ValueType t);  // Float3 -> Float, Int2 -> Int, Float4x4 -> Float
int VectorSize(ValueType t);        // Float3 -> 3, scalars -> 1
ValueType VectorOf(ValueType scalar, int n);
const char* GlslName(ValueType t);

}  // namespace HLIB::Engine::Shaders::detail
