// HLIB::Engine::RHI device factory and Automatic backend selection (ARCHITECTURE Phase 05).
#include "Backends.hpp"

#include <cstdlib>

namespace HLIB::Engine::RHI {

const char* ToString(Backend b) {
    switch (b) {
        case Backend::Automatic: return "Automatic";
        case Backend::Vulkan: return "Vulkan";
        case Backend::OpenGLES: return "OpenGL ES";
    }
    return "?";
}

std::vector<Backend> CompiledBackends() {
    std::vector<Backend> b;
#ifdef RHI_HAVE_VULKAN
    b.push_back(Backend::Vulkan);
#endif
#ifdef RHI_HAVE_GLES
    b.push_back(Backend::OpenGLES);
#endif
    return b;
}

static HLIB::Engine::Core::Result<std::unique_ptr<Device>> CreateOne(Backend b, const DeviceOptions& opt) {
#ifdef RHI_HAVE_VULKAN
    if (b == Backend::Vulkan) return CreateVulkanDevice(opt);
#endif
#ifdef RHI_HAVE_GLES
    if (b == Backend::OpenGLES) return CreateGlesDevice(opt);
#endif
    return HLIB::Engine::Core::MakeError(HLIB::Engine::Core::ErrorCode::NotSupported, std::string(ToString(b)) + " backend is not compiled into this build");
}

HLIB::Engine::Core::Result<std::unique_ptr<Device>> CreateDevice(Backend backend, const DeviceOptions& opt) {
    if (const char* env = std::getenv("HENGINE_BACKEND")) {
        std::string v = env;
        if (v == "vulkan") backend = Backend::Vulkan;
        else if (v == "gles" || v == "opengles") backend = Backend::OpenGLES;
    }
    if (backend != Backend::Automatic) return CreateOne(backend, opt);
    // Automatic: the first compiled backend that yields a working device; failures are logged and the next one tried
    std::string why;
    for (Backend b : CompiledBackends()) {
        auto dev = CreateOne(b, opt);
        if (dev) {
            HLOG_INFO("HEngine.RHI", "backend selected", {"backend", ToString(b)}, {"device", dev.Value()->Info().deviceName});
            return dev;
        }
        HLOG_WARN("HEngine.RHI", "backend unavailable, trying the next", {"backend", ToString(b)}, {"reason", dev.Err().message});
        why += std::string(why.empty() ? "" : "; ") + ToString(b) + ": " + dev.Err().message;
    }
    return HLIB::Engine::Core::MakeError(HLIB::Engine::Core::ErrorCode::NotSupported, "no graphics backend could start (" + (why.empty() ? std::string("none compiled") : why) + ")");
}

}  // namespace HLIB::Engine::RHI
