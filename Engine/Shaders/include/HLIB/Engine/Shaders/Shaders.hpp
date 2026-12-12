// HLIB::Engine::Shaders - Horizone Shading Language (HSL) compiler (Documentation/HSL-1.1.md, ARCHITECTURE §10).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace HLIB::Engine::Shaders {

enum class Profile { Basic, Standard, Advanced };  // ARCHITECTURE §31 hardware capability profiles
enum class Target { SPIRV, GLSLES };                // Vulkan / OpenGL ES 3.0
enum class Stage { Vertex, Fragment };

struct Diagnostic {
    enum class Severity { Error, Warning } severity;
    std::string file;
    int line = 0, col = 0;
    std::string message;
    std::string ToString() const;  // "file:line:col: error: message"
};

struct CompileOptions {
    std::string fileName = "<hsl>";
    Profile profile = Profile::Basic;
    std::vector<std::string> defines;  // shader variant (#ifdef ...)
    bool spirv = true;                 // produce SPIR-V (needs glslang); GLSL ES is always produced
};

enum class ValueType { Bool, Int, Float, Float2, Float3, Float4, Int2, Int3, Int4, Float2x2, Float3x3, Float4x4, Texture2D, Texture3D };
inline bool IsTexture(ValueType t) { return t == ValueType::Texture2D || t == ValueType::Texture3D; }
const char* ToString(ValueType t);
int ComponentCount(ValueType t);  // Float3 -> 3, Float4x4 -> 16, Texture* -> 0

// Reflection metadata (what RHI and the material system need to bind a compiled shader)
struct PropertyInfo {
    std::string name;
    ValueType type;
    uint32_t offset = 0, size = 0;    // std140, in the property block (textures: 0)
    uint32_t binding = 0;             // textures: Vulkan binding / GLES texture unit
    std::string glslName;             // name in the generated GLSL (GLES binds samplers by name)
    std::vector<float> defaultValue;  // empty when the property has no default
};

struct AttributeInfo {
    std::string name;
    ValueType type;
    uint32_t location = 0;
};

struct Reflection {
    std::string shaderName;
    std::vector<PropertyInfo> properties;  // block members, then textures
    uint32_t propertyBlockSize = 0;        // 0 when there are no block members
    std::vector<AttributeInfo> attributes;
    uint32_t vertexStride = 0;             // tightly packed float attributes, in declaration order
    std::string ToJson() const;
};

struct CompiledShader {
    bool ok = false;
    std::vector<Diagnostic> diagnostics;
    std::string glslVertex, glslFragment;          // GLSL ES 3.00
    std::string glsl450Vertex, glsl450Fragment;    // Vulkan GLSL (input to the SPIR-V step)
    std::vector<uint32_t> spirvVertex, spirvFragment;
    Reflection reflection;
    std::string DiagnosticsText() const;
};

CompiledShader Compile(const std::string& source, const CompileOptions& options = {});

// True when this build can emit SPIR-V (HLIBEngineShaders was built with glslang). Requesting SPIR-V without it is a compile error.
bool SpirvAvailable();

}  // namespace HLIB::Engine::Shaders
