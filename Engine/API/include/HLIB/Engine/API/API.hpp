// HLIB::Engine::API & HLIB::Engine::Application - the developer-facing HENGINE API (ARCHITECTURE §5).
// Backend-independent: no Vulkan, OpenGL ES or window-system type is visible here (Rule 3).
// Resources are owned by the Application and addressed by stable handles.
#pragma once

#include "HLIB/Engine/Core/Core.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#define HAPI_VERSION_MAJOR 0
#define HAPI_VERSION_MINOR 1

namespace HLIB::Engine::Application { class Application; }

namespace HLIB::Engine::API {

enum class GraphicsBackend { Automatic, Vulkan, OpenGLES };
const char* ToString(GraphicsBackend b);

struct ShaderHandle { uint32_t id = 0; explicit operator bool() const { return id != 0; } };
struct MeshHandle { uint32_t id = 0; explicit operator bool() const { return id != 0; } };
struct TextureHandle { uint32_t id = 0; explicit operator bool() const { return id != 0; } };

struct TextureOptions {
    bool linearFilter = true;  // false = nearest (pixel art, lookup tables)
    bool repeat = true;        // false = clamp to edge
};

// Per-draw shader parameters, set by HSL property name (offsets come from the shader's reflection).
class Material {
public:
    Material() = default;
    bool SetFloat(const std::string& name, float v);
    bool SetVector(const std::string& name, std::array<float, 4> v);  // float2/3/4 and color use the first N components
    bool SetMatrix(const std::string& name, const std::array<float, 16>& columnMajor);
    bool SetTexture(const std::string& name, TextureHandle texture);  // a texture2D property
    ShaderHandle Shader() const { return shader_; }
    const std::vector<uint8_t>& Data() const { return data_; }

private:
    friend class HLIB::Engine::Application::Application;
    struct Field { std::string name; uint32_t offset, size, components; };
    ShaderHandle shader_;
    std::vector<Field> fields_;
    std::vector<std::string> textureNames_;  // texture2D properties in binding order
    std::vector<TextureHandle> textures_;
    std::vector<uint8_t> data_;
};

struct FrameStats {
    uint64_t frameIndex = 0;
    double deltaSeconds = 0;
    double cpuFrameMs = 0;  // BeginFrame -> EndFrame
    uint32_t drawCalls = 0;
};

}  // namespace HLIB::Engine::API

namespace HLIB::Engine::Application {

using HLIB::Engine::API::FrameStats;
using HLIB::Engine::API::GraphicsBackend;
using HLIB::Engine::API::Material;
using HLIB::Engine::API::MeshHandle;
using HLIB::Engine::API::ShaderHandle;
using HLIB::Engine::API::TextureHandle;
using HLIB::Engine::API::TextureOptions;

struct ApplicationDesc {
    std::string name = "Horizone Application";
    GraphicsBackend graphicsBackend = GraphicsBackend::Automatic;
    uint32_t width = 1280, height = 720;
    bool headless = false;    // no window (also chosen automatically when no display is available)
    uint32_t msaaSamples = 1; // anti-aliasing samples per pixel (clamped to the device)
    uint64_t maxFrames = 0;   // stop after this many frames (0 = until the window closes / Quit())
    std::array<float, 4> clearColor{0.05f, 0.05f, 0.07f, 1.0f};
};

class Application {
public:
    explicit Application(ApplicationDesc desc = {});
    ~Application();
    Application(const Application&) = delete;
    Application& operator=(const Application&) = delete;

    HLIB::Engine::Core::Error Initialize();
    bool IsRunning() const;
    void BeginFrame();
    void Render();
    void EndFrame();
    void Shutdown();
    void Quit();

    // ── resources ──
    // Compiles HSL (variant = defines) and creates the pipeline on the active backend.
    HLIB::Engine::Core::Result<ShaderHandle> LoadShader(const std::string& hslSource, const std::vector<std::string>& defines = {}, const std::string& name = "<hsl>");
    HLIB::Engine::Core::Result<ShaderHandle> LoadShaderFile(const std::string& path, const std::vector<std::string>& defines = {});
    // Interleaved float vertices matching the shader's attributes (stride from reflection).
    HLIB::Engine::Core::Result<MeshHandle> CreateMesh(ShaderHandle shader, const std::vector<float>& vertices);
    HLIB::Engine::Core::Result<Material> CreateMaterial(ShaderHandle shader);  // starts with the shader's property defaults
    // RGBA8 pixels, first row = v 0
    HLIB::Engine::Core::Result<TextureHandle> CreateTexture(uint32_t width, uint32_t height, const std::vector<uint8_t>& rgba, TextureOptions options = {});
    void Destroy(TextureHandle h);
    void Destroy(MeshHandle h);
    void Destroy(ShaderHandle h);

    // ── per frame ──
    void Draw(MeshHandle mesh, const Material& material, uint32_t instances = 1);  // queued until Render()
    HLIB::Engine::Core::Result<std::vector<uint8_t>> Screenshot();  // RGBA8, top row first, of the last rendered frame

    const FrameStats& Stats() const;
    GraphicsBackend ActiveBackend() const;
    std::string DeviceName() const;
    uint32_t Width() const;
    uint32_t Height() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace HLIB::Engine::Application
