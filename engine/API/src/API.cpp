// HAPI implementation: composes Shaders (HSL compiler), RHI (device) and an optional SDL3 window.
#include "HLIB/Engine/API/API.hpp"

#include "HLIB/Engine/RHI/RHI.hpp"
#include "HLIB/Engine/Shaders/Shaders.hpp"

#include <cstring>
#include <fstream>
#include <map>
#include <sstream>

#ifdef HAPI_HAVE_SDL
#include <SDL3/SDL.h>
#endif

namespace HLIB::Engine::API {

using HLIB::Engine::Core::ErrorCode;
using HLIB::Engine::Core::MakeError;

const char* ToString(GraphicsBackend b) {
    switch (b) {
        case GraphicsBackend::Automatic: return "Automatic";
        case GraphicsBackend::Vulkan: return "Vulkan";
        case GraphicsBackend::OpenGLES: return "OpenGL ES";
    }
    return "?";
}

// ── Material ──
bool Material::SetFloat(const std::string& name, float v) { return SetVector(name, {v, 0, 0, 0}); }

bool Material::SetVector(const std::string& name, std::array<float, 4> v) {
    for (auto& f : fields_) {
        if (f.name != name || f.components > 4) continue;
        std::memcpy(data_.data() + f.offset, v.data(), f.components * sizeof(float));
        return true;
    }
    return false;
}

bool Material::SetMatrix(const std::string& name, const std::array<float, 16>& m) {
    for (auto& f : fields_) {
        if (f.name != name || f.components < 4) continue;
        // std140: each matrix column is padded to 16 bytes
        uint32_t n = f.components == 16 ? 4 : f.components == 9 ? 3 : 2;
        for (uint32_t c = 0; c < n; ++c) std::memcpy(data_.data() + f.offset + c * 16, &m[c * 4], n * sizeof(float));
        return true;
    }
    return false;
}

bool Material::SetTexture(const std::string& name, TextureHandle texture) {
    for (size_t i = 0; i < textureNames_.size(); ++i)
        if (textureNames_[i] == name) { textures_[i] = texture; return true; }
    return false;
}

// ── Application ──
}  // namespace HLIB::Engine::Application::API

namespace HLIB::Engine::Application {

using HLIB::Engine::Core::ErrorCode;
using HLIB::Engine::Core::MakeError;

struct Application::Impl {
    ApplicationDesc desc;
    std::unique_ptr<RHI::Device> device;
    RHI::RenderTargetHandle target;
    struct Shader { RHI::PipelineHandle pipeline; Shaders::Reflection reflection; };
    struct Mesh { RHI::BufferHandle buffer; uint32_t vertexCount; ShaderHandle shader; };
    std::map<uint32_t, Shader> shaders;
    std::map<uint32_t, Mesh> meshes;
    std::map<uint32_t, RHI::TextureHandle> textures;
    uint32_t nextId = 1;
    RHI::Pass pass;
    bool running = false, initialized = false, rendered = false;
    HLIB::Engine::Core::Clock clock, frameClock;
    FrameStats stats;
#ifdef HAPI_HAVE_SDL
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    SDL_Texture* texture = nullptr;
#endif
};

Application::Application(ApplicationDesc desc) : impl_(std::make_unique<Impl>()) { impl_->desc = std::move(desc); }
Application::~Application() { Shutdown(); }

HLIB::Engine::Core::Error Application::Initialize() {
    auto& I = *impl_;
    if (I.initialized) return {};
    auto p = HLIB::Engine::Platform::GetPlatformInfo();
    HLOG_INFO("HAPI", "initialize", {"app", I.desc.name}, {"os", ToString(p.os)}, {"arch", ToString(p.arch)},
              {"threads", p.hardwareThreads}, {"hapi", std::to_string(HAPI_VERSION_MAJOR) + "." + std::to_string(HAPI_VERSION_MINOR)});
    RHI::Backend want = I.desc.graphicsBackend == GraphicsBackend::Vulkan     ? RHI::Backend::Vulkan
                        : I.desc.graphicsBackend == GraphicsBackend::OpenGLES ? RHI::Backend::OpenGLES
                                                                              : RHI::Backend::Automatic;
    RHI::DeviceOptions devOpt;
    devOpt.msaaSamples = I.desc.msaaSamples;
    auto dev = RHI::CreateDevice(want, devOpt);
    if (!dev) return dev.Err();
    I.device = std::move(dev.Value());
    auto rt = I.device->CreateRenderTarget(I.desc.width, I.desc.height);
    if (!rt) return rt.Err();
    I.target = rt.Value();
    HLOG_INFO("HAPI", "graphics ready", {"backend", RHI::ToString(I.device->Info().backend)}, {"device", I.device->Info().deviceName},
              {"api", I.device->Info().apiVersion});

#ifdef HAPI_HAVE_SDL
    // shortcut: frames are presented by CPU readback into a software SDL renderer (works for both backends and never
    // touches the engine's GL context); replace with a native swapchain per backend in HRENDER.
    if (!I.desc.headless && SDL_Init(SDL_INIT_VIDEO)) {
        I.window = SDL_CreateWindow(I.desc.name.c_str(), (int)I.desc.width, (int)I.desc.height, SDL_WINDOW_RESIZABLE);
        if (I.window) I.renderer = SDL_CreateRenderer(I.window, "software");
        if (I.renderer) I.texture = SDL_CreateTexture(I.renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, (int)I.desc.width, (int)I.desc.height);
        if (!I.texture) {
            HLOG_WARN("HAPI", "no window, running headless", {"reason", SDL_GetError()});
            if (I.renderer) SDL_DestroyRenderer(I.renderer);
            if (I.window) SDL_DestroyWindow(I.window);
            I.renderer = nullptr;
            I.window = nullptr;
            SDL_Quit();
        }
    }
#endif
    I.initialized = I.running = true;
    return {};
}

bool Application::IsRunning() const {
    auto& I = *impl_;
    return I.running && (I.desc.maxFrames == 0 || I.stats.frameIndex < I.desc.maxFrames);
}

void Application::Quit() { impl_->running = false; }

void Application::BeginFrame() {
    auto& I = *impl_;
    I.frameClock.Tick();
    I.stats.deltaSeconds = I.clock.Tick();
    I.pass = {};
    I.pass.target = I.target;
    I.pass.clearColor = I.desc.clearColor;
#ifdef HAPI_HAVE_SDL
    SDL_Event e;
    while (I.window && SDL_PollEvent(&e))
        if (e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) I.running = false;
#endif
}

void Application::Draw(MeshHandle mesh, const Material& material, uint32_t instances) {
    auto& I = *impl_;
    auto m = I.meshes.find(mesh.id);
    auto s = I.shaders.find(material.Shader().id);
    if (m == I.meshes.end() || s == I.shaders.end()) {
        HLOG_WARN("HAPI", "Draw ignored: unknown mesh or material shader");
        return;
    }
    RHI::DrawCall dc{s->second.pipeline, m->second.buffer, m->second.vertexCount, 0, instances, material.Data(), {}};
    for (auto t : material.textures_) {
        auto it = I.textures.find(t.id);
        if (it == I.textures.end()) {
            HLOG_WARN("HAPI", "Draw ignored: a texture of the material is not set or was destroyed");
            return;
        }
        dc.textures.push_back(it->second);
    }
    I.pass.draws.push_back(std::move(dc));
}

void Application::Render() {
    auto& I = *impl_;
    if (!I.device) return;
    if (auto e = I.device->Submit(I.pass); !e.Ok()) {
        HLOG_ERROR("HAPI", "frame submit failed", {"error", e.ToString()});
        if (e.code == ErrorCode::DeviceLost) I.running = false;  // shortcut: device-loss recovery (recreate resources) is not implemented yet
        return;
    }
    I.stats.drawCalls = (uint32_t)I.pass.draws.size();
    I.rendered = true;
}

void Application::EndFrame() {
    auto& I = *impl_;
#ifdef HAPI_HAVE_SDL
    if (I.texture && I.rendered) {
        auto px = I.device->ReadPixels(I.target);
        if (px) {
            SDL_UpdateTexture(I.texture, nullptr, px.Value().data(), (int)I.desc.width * 4);
            SDL_RenderClear(I.renderer);
            SDL_RenderTexture(I.renderer, I.texture, nullptr, nullptr);
            SDL_RenderPresent(I.renderer);
        }
    }
#endif
    I.stats.cpuFrameMs = I.frameClock.Tick() * 1000.0;
    ++I.stats.frameIndex;
}

void Application::Shutdown() {
    auto& I = *impl_;
    if (!I.initialized) return;
#ifdef HAPI_HAVE_SDL
    if (I.texture) SDL_DestroyTexture(I.texture);
    if (I.renderer) SDL_DestroyRenderer(I.renderer);
    if (I.window) { SDL_DestroyWindow(I.window); SDL_Quit(); }
    I.texture = nullptr; I.renderer = nullptr; I.window = nullptr;
#endif
    I.meshes.clear();
    I.shaders.clear();
    I.textures.clear();
    I.device.reset();  // the device destroys every resource it still owns
    I.initialized = I.running = false;
    HLOG_INFO("HAPI", "shutdown", {"frames", I.stats.frameIndex});
}

HLIB::Engine::Core::Result<ShaderHandle> Application::LoadShader(const std::string& src, const std::vector<std::string>& defines, const std::string& name) {
    auto& I = *impl_;
    if (!I.device) return MakeError(ErrorCode::InvalidArgument, "LoadShader before Initialize");
    Shaders::CompileOptions opt;
    opt.fileName = name;
    opt.defines = defines;
    opt.spirv = I.device->Info().backend == RHI::Backend::Vulkan;
    Shaders::CompiledShader cs = Shaders::Compile(src, opt);
    if (!cs.ok) return MakeError(ErrorCode::CompileFailed, cs.DiagnosticsText());
    for (auto& d : cs.diagnostics) HLOG_WARN("HEngine.Shaders", d.ToString());

    RHI::PipelineDesc pd;
    pd.spirvVertex = std::move(cs.spirvVertex);
    pd.spirvFragment = std::move(cs.spirvFragment);
    pd.glslesVertex = std::move(cs.glslVertex);
    pd.glslesFragment = std::move(cs.glslFragment);
    uint32_t offset = 0;
    for (auto& a : cs.reflection.attributes) {
        uint32_t comps = (uint32_t)Shaders::ComponentCount(a.type);
        pd.attributes.push_back({a.location, comps, offset});
        offset += comps * 4;
    }
    pd.vertexStride = cs.reflection.vertexStride;
    pd.uniformBlockSize = cs.reflection.propertyBlockSize;
    for (auto& p : cs.reflection.properties)
        if (Shaders::IsTexture(p.type)) pd.textureNames.push_back(p.glslName);  // reflection lists them in binding order
    pd.depthTest = true;
    auto pipe = I.device->CreatePipeline(pd);
    if (!pipe) return pipe.Err();
    uint32_t id = I.nextId++;
    I.shaders[id] = {pipe.Value(), std::move(cs.reflection)};
    return ShaderHandle{id};
}

HLIB::Engine::Core::Result<ShaderHandle> Application::LoadShaderFile(const std::string& path, const std::vector<std::string>& defines) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return MakeError(ErrorCode::IoError, "cannot read " + path);
    std::stringstream ss;
    ss << f.rdbuf();
    return LoadShader(ss.str(), defines, path);
}

HLIB::Engine::Core::Result<MeshHandle> Application::CreateMesh(ShaderHandle shader, const std::vector<float>& vertices) {
    auto& I = *impl_;
    auto s = I.shaders.find(shader.id);
    if (s == I.shaders.end()) return MakeError(ErrorCode::InvalidArgument, "CreateMesh: unknown shader");
    uint32_t floatsPerVertex = s->second.reflection.vertexStride / 4;
    if (floatsPerVertex == 0 || vertices.empty() || vertices.size() % floatsPerVertex != 0)
        return MakeError(ErrorCode::InvalidArgument, "CreateMesh: vertex data is not a whole number of " + std::to_string(floatsPerVertex) + "-float vertices");
    auto b = I.device->CreateVertexBuffer(vertices.data(), vertices.size() * sizeof(float));
    if (!b) return b.Err();
    uint32_t id = I.nextId++;
    I.meshes[id] = {b.Value(), (uint32_t)(vertices.size() / floatsPerVertex), shader};
    return MeshHandle{id};
}

HLIB::Engine::Core::Result<Material> Application::CreateMaterial(ShaderHandle shader) {
    auto& I = *impl_;
    auto s = I.shaders.find(shader.id);
    if (s == I.shaders.end()) return MakeError(ErrorCode::InvalidArgument, "CreateMaterial: unknown shader");
    Material m;
    m.shader_ = shader;
    m.data_.assign(s->second.reflection.propertyBlockSize, 0);
    for (auto& p : s->second.reflection.properties) {
        if (Shaders::IsTexture(p.type)) {
            m.textureNames_.push_back(p.name);
            m.textures_.push_back({});
            continue;
        }
        m.fields_.push_back({p.name, p.offset, p.size, (uint32_t)Shaders::ComponentCount(p.type)});
        if (!p.defaultValue.empty() && Shaders::ComponentCount(p.type) <= 4)
            std::memcpy(m.data_.data() + p.offset, p.defaultValue.data(), std::min<size_t>(p.size, p.defaultValue.size() * 4));
    }
    return m;
}

void Application::Destroy(MeshHandle h) {
    auto& I = *impl_;
    if (auto it = I.meshes.find(h.id); it != I.meshes.end()) {
        I.device->Destroy(it->second.buffer);
        I.meshes.erase(it);
    }
}

HLIB::Engine::Core::Result<TextureHandle> Application::CreateTexture(uint32_t width, uint32_t height, const std::vector<uint8_t>& rgba, TextureOptions options) {
    auto& I = *impl_;
    if (!I.device) return MakeError(ErrorCode::InvalidArgument, "CreateTexture before Initialize");
    if (rgba.size() != (size_t)width * height * 4) return MakeError(ErrorCode::InvalidArgument, "CreateTexture: pixel data is not width * height * 4 bytes");
    RHI::TextureDesc d{width, height, options.linearFilter ? RHI::Filter::Linear : RHI::Filter::Nearest,
                       options.repeat ? RHI::AddressMode::Repeat : RHI::AddressMode::ClampToEdge};
    auto t = I.device->CreateTexture2D(d, rgba.data());
    if (!t) return t.Err();
    uint32_t id = I.nextId++;
    I.textures[id] = t.Value();
    return TextureHandle{id};
}

void Application::Destroy(TextureHandle h) {
    auto& I = *impl_;
    if (auto it = I.textures.find(h.id); it != I.textures.end()) {
        I.device->Destroy(it->second);
        I.textures.erase(it);
    }
}

void Application::Destroy(ShaderHandle h) {
    auto& I = *impl_;
    if (auto it = I.shaders.find(h.id); it != I.shaders.end()) {
        I.device->Destroy(it->second.pipeline);
        I.shaders.erase(it);
    }
}

HLIB::Engine::Core::Result<std::vector<uint8_t>> Application::Screenshot() {
    auto& I = *impl_;
    if (!I.device) return MakeError(ErrorCode::InvalidArgument, "Screenshot before Initialize");
    return I.device->ReadPixels(I.target);
}

const FrameStats& Application::Stats() const { return impl_->stats; }
GraphicsBackend Application::ActiveBackend() const {
    if (!impl_->device) return GraphicsBackend::Automatic;
    return impl_->device->Info().backend == RHI::Backend::Vulkan ? GraphicsBackend::Vulkan : GraphicsBackend::OpenGLES;
}
std::string Application::DeviceName() const { return impl_->device ? impl_->device->Info().deviceName : ""; }
uint32_t Application::Width() const { return impl_->desc.width; }
uint32_t Application::Height() const { return impl_->desc.height; }

}  // namespace HLIB::Engine::Application
