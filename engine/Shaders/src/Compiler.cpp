// HSL driver: preprocess -> lex -> parse -> analyse (HIR) -> generate GLSL ES / GLSL 450 -> SPIR-V.
#include "Internal.hpp"

#include <algorithm>
#include <sstream>

namespace HLIB::Engine::Shaders {

using namespace detail;

const char* ToString(ValueType t) {
    switch (t) {
        case ValueType::Bool: return "bool";
        case ValueType::Int: return "int";
        case ValueType::Float: return "float";
        case ValueType::Float2: return "float2";
        case ValueType::Float3: return "float3";
        case ValueType::Float4: return "float4";
        case ValueType::Int2: return "int2";
        case ValueType::Int3: return "int3";
        case ValueType::Int4: return "int4";
        case ValueType::Float2x2: return "float2x2";
        case ValueType::Float3x3: return "float3x3";
        case ValueType::Float4x4: return "float4x4";
        case ValueType::Texture2D: return "texture2D";
        case ValueType::Texture3D: return "texture3D";
    }
    return "?";
}

int ComponentCount(ValueType t) {
    if (IsTexture(t)) return 0;
    int n = VectorSize(t);
    return IsMatrix(t) ? n * n : n;
}

std::string Diagnostic::ToString() const {
    return file + ":" + std::to_string(line) + ":" + std::to_string(col) + ": " + (severity == Severity::Error ? "error" : "warning") + ": " + message;
}

std::string CompiledShader::DiagnosticsText() const {
    std::string s;
    for (auto& d : diagnostics) s += d.ToString() + "\n";
    return s;
}

static std::string JsonStr(const std::string& s) {
    std::string o = "\"";
    for (char c : s) {
        if (c == '"' || c == '\\') o += '\\';
        o += c;
    }
    return o + "\"";
}

std::string Reflection::ToJson() const {
    std::ostringstream o;
    o << "{\n  \"shader\": " << JsonStr(shaderName) << ",\n  \"propertyBlockSize\": " << propertyBlockSize << ",\n  \"properties\": [";
    for (size_t i = 0; i < properties.size(); ++i) {
        auto& p = properties[i];
        o << (i ? "," : "") << "\n    {\"name\": " << JsonStr(p.name) << ", \"type\": \"" << Shaders::ToString(p.type) << "\"";
        if (IsTexture(p.type)) o << ", \"binding\": " << p.binding << ", \"glsl\": " << JsonStr(p.glslName);
        else o << ", \"offset\": " << p.offset << ", \"size\": " << p.size;
        if (!p.defaultValue.empty()) {
            o << ", \"default\": [";
            for (size_t k = 0; k < p.defaultValue.size(); ++k) o << (k ? ", " : "") << p.defaultValue[k];
            o << "]";
        }
        o << "}";
    }
    o << "\n  ],\n  \"vertexStride\": " << vertexStride << ",\n  \"attributes\": [";
    for (size_t i = 0; i < attributes.size(); ++i)
        o << (i ? "," : "") << "\n    {\"name\": " << JsonStr(attributes[i].name) << ", \"type\": \"" << Shaders::ToString(attributes[i].type) << "\", \"location\": " << attributes[i].location << "}";
    o << "\n  ]\n}\n";
    return o.str();
}

CompiledShader Compile(const std::string& source, const CompileOptions& options) {
    CompiledShader out;
    Diags d;
    d.file = options.fileName;
    auto finish = [&] {
        out.diagnostics = std::move(d.list);
        out.ok = !std::any_of(out.diagnostics.begin(), out.diagnostics.end(), [](auto& x) { return x.severity == Diagnostic::Severity::Error; });
        return out;
    };

    std::string pre = Preprocess(source, options.defines, d);
    auto toks = Lex(pre, d);
    if (d.HasErrors()) return finish();
    auto ast = Parse(toks, d);
    if (!ast || d.HasErrors()) return finish();
    if (!Analyze(*ast, options, d)) return finish();

    auto es = GenerateGlsl(*ast, Target::GLSLES, out.reflection);
    out.glslVertex = std::move(es.vertex);
    out.glslFragment = std::move(es.fragment);
    auto vk = GenerateGlsl(*ast, Target::SPIRV, out.reflection);
    out.glsl450Vertex = std::move(vk.vertex);
    out.glsl450Fragment = std::move(vk.fragment);

    if (options.spirv) {
        std::string log;
        // A failure here is a compiler bug (sema accepted what the backend rejects): report it, with the generated GLSL log
        if (!SpirvFromGlsl(out.glsl450Vertex, Stage::Vertex, out.spirvVertex, log))
            d.Error(ast->line, ast->col, "internal: SPIR-V generation failed for the vertex stage: " + log);
        if (!SpirvFromGlsl(out.glsl450Fragment, Stage::Fragment, out.spirvFragment, log))
            d.Error(ast->line, ast->col, "internal: SPIR-V generation failed for the fragment stage: " + log);
    }
    return finish();
}

}  // namespace HLIB::Engine::Shaders
