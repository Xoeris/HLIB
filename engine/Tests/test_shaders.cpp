#include "Check.hpp"
#include "HLIB/Engine/Shaders/Shaders.hpp"

#include <cstdlib>
#include <fstream>
#include <sstream>

using namespace HLIB::Engine::Shaders;

// HLIB_ENGINE_SHADER_DIR overrides the build-time path (running on another machine, e.g. an Android device over adb)
static std::string ShaderDir() {
    const char* env = std::getenv("HLIB_ENGINE_SHADER_DIR");
    return env ? env : HLIB_ENGINE_SHADER_DIR_DEFAULT;
}

static std::string ReadFile(const std::string& p) {
    std::ifstream f(p);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

static bool Has(const std::string& hay, const std::string& needle) { return hay.find(needle) != std::string::npos; }

// compiles a shader whose vertex/fragment bodies are given; returns the first error text ("" if it compiled)
static std::string Err(const std::string& decls, const std::string& vertex = "return float4(0.0);", const std::string& fragment = "return float4(1.0);",
                       Profile profile = Profile::Basic) {
    std::string src = "shader T {\n" + decls + "\nvertex {\n" + vertex + "\n}\nfragment {\n" + fragment + "\n}\n}\n";
    CompileOptions o;
    o.profile = profile;
    o.spirv = false;
    auto r = Compile(src, o);
    for (auto& d : r.diagnostics)
        if (d.severity == Diagnostic::Severity::Error) return d.ToString();
    return "";
}

int main() {
    std::string src = ReadFile(ShaderDir() + "/Triangle.hsl");
    CHECK(!src.empty());

    // ── the conformance shader compiles for both targets ──
    CompileOptions opt;
    opt.fileName = "Triangle.hsl";
    opt.spirv = SpirvAvailable();
    CompiledShader r = Compile(src, opt);
    if (!r.ok) std::printf("%s", r.DiagnosticsText().c_str());
    CHECK(r.ok);
    CHECK(Has(r.glslVertex, "#version 300 es"));
    CHECK(Has(r.glsl450Vertex, "#version 450"));
    CHECK(Has(r.glsl450Vertex, "layout(std140, set = 0, binding = 0) uniform HProperties"));
    CHECK(Has(r.glsl450Vertex, "-h_pos.y"));          // Vulkan clip-space conversion
    CHECK(!Has(r.glslVertex, "-h_pos.y"));
    CHECK(!Has(r.glslVertex, "f_luminance"));          // luminance is only reachable from the fragment variant with GRAYSCALE
    if (SpirvAvailable()) {
        CHECK(!r.spirvVertex.empty() && r.spirvVertex[0] == 0x07230203u);  // SPIR-V magic
        CHECK(!r.spirvFragment.empty() && r.spirvFragment[0] == 0x07230203u);
    } else {
        std::printf("SPIR-V checks skipped: this build has no glslang\n");
        CompileOptions want = opt;
        want.spirv = true;
        CHECK(!Compile(src, want).ok);  // asking for SPIR-V without the backend must fail clearly
    }
    if (!r.spirvVertex.empty()) std::printf("SPIR-V: vertex %zu words, fragment %zu words\n", r.spirvVertex.size(), r.spirvFragment.size());

    // reflection (std140)
    const Reflection& rf = r.reflection;
    CHECK(rf.shaderName == "Triangle");
    CHECK(rf.properties.size() == 2);
    CHECK(rf.properties[0].name == "Tint" && rf.properties[0].offset == 0 && rf.properties[0].size == 16);
    CHECK(rf.properties[1].name == "Brightness" && rf.properties[1].offset == 16 && rf.properties[1].size == 4);
    CHECK(rf.propertyBlockSize == 32);
    CHECK(rf.properties[0].defaultValue == std::vector<float>({1, 1, 1, 1}));
    CHECK(rf.attributes.size() == 2 && rf.attributes[1].name == "color" && rf.attributes[1].location == 1);
    CHECK(rf.vertexStride == 20);
    CHECK(Has(rf.ToJson(), "\"propertyBlockSize\": 32"));

    // ── shader variants (conditional compilation) ──
    CompileOptions gray = opt;
    gray.defines = {"GRAYSCALE"};
    gray.spirv = false;
    CompiledShader g = Compile(src, gray);
    CHECK(g.ok);
    CHECK(Has(g.glslFragment, "f_luminance"));
    CHECK(!Has(r.glslFragment, "f_luminance"));

    // ── constant folding ──
    {
        CompileOptions o;
        o.spirv = false;
        auto c = Compile("shader K { const float HALF = 1.0 / 2.0; const float3 V = float3(HALF) * 4; "
                         "vertex { return float4(V, 1); } fragment { return float4(HALF + 0.25); } }", o);
        CHECK(c.ok);
        CHECK(Has(c.glslVertex, "vec4(2.0, 2.0, 2.0, 1.0)"));
        CHECK(Has(c.glslFragment, "vec4(0.75, 0.75, 0.75, 0.75)"));
    }

    // ── language features compile ──
    CHECK(Err("properties { float4x4 MVP; texture2D Albedo; } attributes { float3 p; float2 uv; } varyings { float2 uv; }"
              "fn f(float x) -> float { var y = x; for i in 0..4 { y += float(i); } if (y > 2.0) { return y; } else { return -y; } }",
              "vary.uv = attr.uv; let w = f(1.0); return MVP * float4(attr.p.xyz, w);",
              "let c = sample(Albedo, vary.uv); if (c.a < 0.5) { discard; } return float4(saturate(c.rgb), 1) * clamp(c.a, 0.0, 1.0);") == "");
    CHECK(Err("", "var v: float4 = float4(1, 2, 3, 4); v.xy = v.yx; v[0] = 1; return v;") == "");

    // ── diagnostics ──
    auto expect = [](const std::string& err, const std::string& part) {
        bool ok = Has(err, part);
        if (!ok) std::printf("  expected \"%s\" in: %s\n", part.c_str(), err.c_str());
        return ok;
    };
    CHECK(expect(Err("", "return float4(nope);"), "unknown name 'nope'"));
    CHECK(expect(Err("", "return float3(1.0);"), "returns float3, expected float4"));
    CHECK(expect(Err("", "let a = 1.0; a = 2.0; return float4(a);"), "let binding"));
    CHECK(expect(Err("attributes { float2 p; }", "return float4(0.0);", "return float4(attr.p, 0, 1);"), "only available in the vertex block"));
    CHECK(expect(Err("varyings { float2 uv; }", "vary.uv = float2(0.0); return float4(0.0);", "vary.uv = float2(1.0); return float4(1.0);"), "written only in the vertex block"));
    CHECK(expect(Err("compute { }"), "compute stage is not supported"));
    CHECK(expect(Err("", "return float4(1.0) + float3(1.0);"), "cannot combine float4 and float3"));
    CHECK(expect(Err("", "let v = float3(1.0); return float4(v.xq, 0, 0);"), "invalid swizzle"));
    CHECK(expect(Err("", "if (1.0) { } return float4(0.0);"), "condition must be bool"));
    CHECK(expect(Err("fn a(float x) -> float { return b(x); } fn b(float x) -> float { return a(x); }", "return float4(a(1.0));"), "recursive"));
    CHECK(expect(Err("", "return float4(dot(float3(1.0), float2(1.0)));"), "no match for dot(float3, float2)"));
    CHECK(expect(Err("", "discard; return float4(0.0);"), "only allowed in the fragment block"));
    CHECK(Err("", "return float4(0.0);", "var n = float3(0, 1, 0); if (!front_facing()) { n = -n; } return float4(n, 1);") == "");
    CHECK(expect(Err("", "if (front_facing()) { } return float4(0.0);"), "only available in the fragment block"));
    // ── HSL 1.1: texture3D, out params, break/continue, inverse trig, degrees/radians, frag_coord ──
    {
        CompileOptions o;
        o.spirv = SpirvAvailable();
        const std::string s11 =
            "shader SkyFeat {\n"
            "  properties { texture3D Noise; }\n"
            "  fn split(float x, out float3 t) -> float {\n"
            "    var acc = 0.0;\n"
            "    for i in 0..8 {\n"
            "      if (i == 1) { continue; }\n"
            "      acc += x;\n"
            "      if (i == 4) { break; }\n"
            "    }\n"
            "    t = float3(asin(x), acos(x), atan(x, 1.0));\n"
            "    return degrees(radians(atan(acc)));\n"
            "  }\n"
            "  vertex { return float4(0.0); }\n"
            "  fragment {\n"
            "    var tv = float3(0.0);\n"
            "    let a = split(0.5, tv);\n"
            "    let px = frag_coord().xy;\n"
            "    let n = sample(Noise, float3(px * 0.001, a));\n"
            "    return float4(tv + n.rgb, 1.0);\n"
            "  }\n"
            "}\n";
        auto c = Compile(s11, o);
        if (!c.ok) std::printf("%s", c.DiagnosticsText().c_str());
        CHECK(c.ok);
        CHECK(Has(c.glslFragment, "sampler3D p_Noise"));
        CHECK(Has(c.glslFragment, "out vec3 l_t"));
        CHECK(Has(c.glslFragment, "gl_FragCoord"));
        CHECK(c.reflection.properties.size() == 1 && c.reflection.properties[0].type == ValueType::Texture3D && c.reflection.properties[0].binding == 1);
    }
    CHECK(expect(Err("", "break; return float4(0.0);"), "inside a loop"));
    CHECK(expect(Err("", "continue; return float4(0.0);"), "inside a loop"));
    CHECK(expect(Err("fn f(out float x) { x = 1.0; }", "let a = 0.0; f(a); return float4(0.0);"), "let binding"));
    CHECK(expect(Err("fn f(float x) { x = 1.0; }", "f(0.0); return float4(0.0);"), "input parameter"));
    CHECK(expect(Err("", "let p = frag_coord(); return p;"), "only available in the fragment block"));
    CHECK(expect(Err("properties { texture3D N; }", "return float4(0.0);", "return sample(N, float2(0.0));"), "sample(texture3D, float3)"));
    // ── E4: ShaderGraph-emitted HSL 1.1 compiles to both GLSL ES 3.00 and SPIR-V ──
    {
        CompileOptions o;
        o.spirv = SpirvAvailable();
        const std::string graphHsl =
            "shader MaterialGraph {\n"
            "  properties { float4x4 MVP; float4x4 Model; float3 Eye; float Lit; float3 SunDir; float3 SunCol; float3 SkyUp; float3 SkyDown; float Exposure; texture2D Tex0; }\n"
            "  attributes { float3 position; float3 normal; float2 uv; }\n"
            "  varyings { float3 world; float3 local; float3 normal; float2 uv; }\n"
            "  fn hz_checker(float3 x) -> float { let c = floor(x + float3(1e-4)); let s = c.x + c.y + c.z; return s - 2.0 * floor(s * 0.5); }\n"
            "  vertex { vary.local = attr.position; vary.world = (Model * float4(attr.position, 1.0)).xyz; vary.normal = (Model * float4(attr.normal, 0.0)).xyz; vary.uv = attr.uv; return MVP * float4(attr.position, 1.0); }\n"
            "  fragment { let t = sample(Tex0, vary.uv); let chk = hz_checker(vary.local * 4.0); let base = mix(t.rgb, float3(0.8, 0.45, 0.2), chk); return float4(base, 1.0); }\n"
            "}\n";
        auto c = Compile(graphHsl, o);
        if (!c.ok) std::printf("%s", c.DiagnosticsText().c_str());
        CHECK(c.ok);
    }
    CHECK(expect(Err("fn v() { } ", "let x = v(); return float4(0.0);"), "returns nothing"));
    CHECK(expect(Err("properties { texture2D t0; texture2D t1; texture2D t2; texture2D t3; texture2D t4; texture2D t5; texture2D t6; texture2D t7; texture2D t8; }"),
                 "exceed the Basic profile limit"));
    CHECK(Err("properties { texture2D t0; texture2D t1; texture2D t2; texture2D t3; texture2D t4; texture2D t5; texture2D t6; texture2D t7; texture2D t8; }",
              "return float4(0.0);", "return float4(1.0);", Profile::Standard) == "");
    CHECK(expect(Err("", "return float4(0.0)"), "expected ';'"));
    // line:column points at the offending token (line 3 = the vertex body)
    CHECK(expect(Err("", "return float4(nope);"), "<hsl>:4:15: error"));
    {
        CompileOptions o;
        o.spirv = false;
        auto c = Compile("#ifdef X\nshader A {}\n", o);
        CHECK(!c.ok && Has(c.DiagnosticsText(), "#if without #endif"));
    }
    return Checks::Exit();
}
