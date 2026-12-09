// HLIB::Engine::RHI - Render Hardware Interface (ARCHITECTURE §7, §8). Backend-independent device interface:
// typed resource handles with explicit lifetime, a pass/draw submission model and capability reporting.
// No Vulkan or OpenGL ES type appears here (Rules 1-3); each backend lives in its own source file.
#pragma once

#include "HLIB/Engine/Core/Core.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace HLIB::Engine::RHI {

enum class Backend { Automatic, Vulkan, OpenGLES };
const char* ToString(Backend b);

// Stable handles: a slot id that is never reused while the device lives. 0 = null.
struct BufferHandle { uint32_t id = 0; explicit operator bool() const { return id != 0; } };
struct PipelineHandle { uint32_t id = 0; explicit operator bool() const { return id != 0; } };
struct RenderTargetHandle { uint32_t id = 0; explicit operator bool() const { return id != 0; } };
struct TextureHandle { uint32_t id = 0; explicit operator bool() const { return id != 0; } };

enum class Filter { Nearest, Linear };
enum class Topology { Triangles, Lines };
enum class AddressMode { Repeat, ClampToEdge };

struct TextureDesc {
    uint32_t width = 0, height = 0;  // RGBA8, first row = v 0
    Filter filter = Filter::Linear;
    AddressMode address = AddressMode::Repeat;
};

struct Texture3DDesc {
    uint32_t width = 0, height = 0, depth = 0;  // RGBA8, slices z = 0..depth-1
    Filter filter = Filter::Linear;
    AddressMode address = AddressMode::Repeat;
};

struct DeviceInfo {
    Backend backend = Backend::Automatic;
    std::string deviceName, driver, apiVersion;
    bool discreteGpu = false;
    uint32_t maxTextureSize = 0;
    uint32_t msaaSamples = 1;        // samples per pixel of render targets (DeviceOptions::msaaSamples, clamped)
    float maxLineWidth = 1.0f;       // > 1 when wide lines are supported
};

struct DeviceOptions {
    // GPU choice on multi-GPU machines. Overridden by HENGINE_GPU=integrated|discrete.
    bool preferDiscreteGpu = true;
    bool validation = false;  // Vulkan validation layer when installed (HENGINE_VK_VALIDATION=1)
    uint32_t msaaSamples = 1; // 1, 2, 4 or 8; clamped to what the device supports (render targets resolve automatically)
};

struct VertexAttribute {
    uint32_t location = 0;
    uint32_t components = 4;  // float components (1-4)
    uint32_t offset = 0;      // bytes from the start of the vertex
};

// A compiled shader program in both backend forms (HSL produces all of it) plus its interface.
struct PipelineDesc {
    std::vector<uint32_t> spirvVertex, spirvFragment;  // Vulkan
    std::string glslesVertex, glslesFragment;          // OpenGL ES 3.0
    std::vector<VertexAttribute> attributes;
    uint32_t vertexStride = 0;
    uint32_t uniformBlockSize = 0;  // std140 property block; 0 = none
    // Textures in binding order (HSL: Vulkan binding 1.., GLES texture unit 1..); GLES needs their GLSL sampler names.
    std::vector<std::string> textureNames;
    Topology topology = Topology::Triangles;
    bool depthTest = false;
    bool depthWrite = true;     // with depthTest: also write depth (off for overlays and transparent layers)
    bool alphaBlend = false;    // src alpha / one minus src alpha
    bool additive = false;      // with alphaBlend: the destination factor is one (glows, particles)
    bool sampledTarget = false; // true when this pipeline renders into a CreateSampledTarget (single-sample) pass
};

struct DrawCall {
    PipelineHandle pipeline;
    BufferHandle vertices;
    uint32_t vertexCount = 0;
    uint32_t firstVertex = 0;
    uint32_t instanceCount = 1;
    std::vector<uint8_t> uniforms;  // property block contents (std140), at most PipelineDesc::uniformBlockSize bytes
    std::vector<TextureHandle> textures;  // one per PipelineDesc::textureNames entry, same order
    float lineWidth = 1.0f;               // line pipelines; clamped to DeviceInfo::maxLineWidth
};

struct Pass {
    RenderTargetHandle target;
    std::array<float, 4> clearColor{0, 0, 0, 1};
    std::vector<DrawCall> draws;
};

class Device {
public:
    virtual ~Device() = default;
    virtual const DeviceInfo& Info() const = 0;

    virtual HLIB::Engine::Core::Result<BufferHandle> CreateVertexBuffer(const void* data, size_t bytes) = 0;
    virtual HLIB::Engine::Core::Result<PipelineHandle> CreatePipeline(const PipelineDesc& desc) = 0;
    virtual HLIB::Engine::Core::Result<RenderTargetHandle> CreateRenderTarget(uint32_t width, uint32_t height) = 0;  // RGBA8 + depth
    // Single-sample RGBA8 + depth render target whose colour attachment can be sampled by a later pass via TargetTexture().
    virtual HLIB::Engine::Core::Result<RenderTargetHandle> CreateSampledTarget(uint32_t width, uint32_t height, Filter filter = Filter::Linear) = 0;
    virtual TextureHandle TargetTexture(RenderTargetHandle target) = 0;
    virtual HLIB::Engine::Core::Result<TextureHandle> CreateTexture2D(const TextureDesc& desc, const void* rgba8) = 0;
    virtual HLIB::Engine::Core::Result<TextureHandle> CreateTexture3D(const Texture3DDesc& desc, const void* rgba8) = 0;

    // Records and executes one pass and waits for it to finish.
    // shortcut: synchronous submit (no frames in flight); move to per-frame fences when HRENDER drives presentation.
    virtual HLIB::Engine::Core::Error Submit(const Pass& pass) = 0;
    // RGBA8 pixels, top row first, identical layout on every backend.
    virtual HLIB::Engine::Core::Result<std::vector<uint8_t>> ReadPixels(RenderTargetHandle target) = 0;
    // Same pixels written straight into dst (width * height * 4 bytes): no allocation, for per-frame readback.
    virtual HLIB::Engine::Core::Error ReadPixelsInto(RenderTargetHandle target, uint8_t* dst, size_t size) = 0;

    virtual void Destroy(BufferHandle h) = 0;
    virtual void Destroy(PipelineHandle h) = 0;
    virtual void Destroy(RenderTargetHandle h) = 0;
    virtual void Destroy(TextureHandle h) = 0;
};

// Backends compiled into this build, in Automatic preference order.
std::vector<Backend> CompiledBackends();

// Automatic (Phase 05 backend selection): Vulkan when a usable device exists, otherwise OpenGL ES.
// HENGINE_BACKEND=vulkan|gles overrides the request.
HLIB::Engine::Core::Result<std::unique_ptr<Device>> CreateDevice(Backend backend = Backend::Automatic, const DeviceOptions& options = {});

}  // namespace HLIB::Engine::RHI
