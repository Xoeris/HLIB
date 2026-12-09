// SPIR-V back end: the generated Vulkan GLSL 450 goes through glslang (an established toolchain, ARCHITECTURE §10.4).
// HSL owns the language, front end and semantics; glslang only performs the final GLSL -> SPIR-V lowering.
#include "Internal.hpp"

#ifdef SHADERS_HAVE_GLSLANG
#include <glslang/Public/ResourceLimits.h>
#include <glslang/Public/ShaderLang.h>
#include <glslang/SPIRV/GlslangToSpv.h>
#include <mutex>
#endif

namespace HLIB::Engine::Shaders::detail {

bool SpirvFromGlsl(const std::string& glsl, Stage stage, std::vector<uint32_t>& out, std::string& log) {
#ifdef SHADERS_HAVE_GLSLANG
    static std::once_flag once;
    std::call_once(once, [] { glslang::InitializeProcess(); });  // process-wide; glslang has no matching need to finalize early
    EShLanguage lang = stage == Stage::Vertex ? EShLangVertex : EShLangFragment;
    glslang::TShader shader(lang);
    const char* src = glsl.c_str();
    shader.setStrings(&src, 1);
    shader.setEnvInput(glslang::EShSourceGlsl, lang, glslang::EShClientVulkan, 100);
    shader.setEnvClient(glslang::EShClientVulkan, glslang::EShTargetVulkan_1_0);  // Vulkan 1.0: no mandatory advanced features (Rule 4)
    shader.setEnvTarget(glslang::EShTargetSpv, glslang::EShTargetSpv_1_0);
    auto msgs = (EShMessages)(EShMsgSpvRules | EShMsgVulkanRules);
    if (!shader.parse(GetDefaultResources(), 450, false, msgs)) {
        log = shader.getInfoLog();
        return false;
    }
    glslang::TProgram program;
    program.addShader(&shader);
    if (!program.link(msgs)) {
        log = program.getInfoLog();
        return false;
    }
    glslang::SpvOptions opt;
    opt.validate = true;
    glslang::GlslangToSpv(*program.getIntermediate(lang), out, &opt);
    return !out.empty();
#else
    (void)glsl; (void)stage; (void)out;
    log = "HSL was built without glslang: SPIR-V output is unavailable";
    return false;
#endif
}

}  // namespace HLIB::Engine::Shaders::detail

namespace HLIB::Engine::Shaders {
bool SpirvAvailable() {
#ifdef SHADERS_HAVE_GLSLANG
    return true;
#else
    return false;
#endif
}
}  // namespace HLIB::Engine::Shaders
