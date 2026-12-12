// HLIB::Engine::RHI Vulkan backend - the only file allowed to call Vulkan (Rule 1). Vulkan 1.0 core, no extensions required
// (Rule 4); buffers live in host-visible memory, which works on integrated and discrete GPUs alike (Rule 5).
#include "Backends.hpp"

#include <vulkan/vulkan.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <map>

namespace HLIB::Engine::RHI {

namespace {

using HLIB::Engine::Core::ErrorCode;
using HLIB::Engine::Core::MakeError;

const char* VkResultName(VkResult r) {
    switch (r) {
        case VK_SUCCESS: return "VK_SUCCESS";
        case VK_ERROR_OUT_OF_HOST_MEMORY: return "VK_ERROR_OUT_OF_HOST_MEMORY";
        case VK_ERROR_OUT_OF_DEVICE_MEMORY: return "VK_ERROR_OUT_OF_DEVICE_MEMORY";
        case VK_ERROR_INITIALIZATION_FAILED: return "VK_ERROR_INITIALIZATION_FAILED";
        case VK_ERROR_DEVICE_LOST: return "VK_ERROR_DEVICE_LOST";
        case VK_ERROR_LAYER_NOT_PRESENT: return "VK_ERROR_LAYER_NOT_PRESENT";
        case VK_ERROR_EXTENSION_NOT_PRESENT: return "VK_ERROR_EXTENSION_NOT_PRESENT";
        case VK_ERROR_INCOMPATIBLE_DRIVER: return "VK_ERROR_INCOMPATIBLE_DRIVER";
        default: return "VkResult error";
    }
}

HLIB::Engine::Core::Error VkErr(VkResult r, const char* what) {
    return MakeError(r == VK_ERROR_DEVICE_LOST ? ErrorCode::DeviceLost
                     : (r == VK_ERROR_OUT_OF_HOST_MEMORY || r == VK_ERROR_OUT_OF_DEVICE_MEMORY) ? ErrorCode::OutOfMemory
                                                                                                 : ErrorCode::BackendFailure,
                     std::string(what) + " failed: " + VkResultName(r) + " (" + std::to_string((int)r) + ")");
}

#define VK_TRY(call, what)                          \
    do {                                            \
        VkResult r_ = (call);                       \
        if (r_ != VK_SUCCESS) return VkErr(r_, what); \
    } while (0)

constexpr VkFormat kColorFormat = VK_FORMAT_R8G8B8A8_UNORM;
// depth: the most precise format the device supports (editor cameras use tiny near planes); D16 is always available

struct Buffer {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkDeviceSize size = 0;
    void* mapped = nullptr;
};

struct Image {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
};

struct Pipeline {
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;  // binding 0: property block (dynamic UBO), 1..N: textures
    uint32_t uniformBlockSize = 0;
    uint32_t textureCount = 0;
    bool lines = false;
};

struct Texture {
    Image image;
    VkSampler sampler = VK_NULL_HANDLE;
    VkDeviceSize bytes = 0;
    bool borrowed = false;  // true for TargetTexture handles (image owned by Target)
};

struct Target {
    uint32_t width = 0, height = 0;
    Image color, depth;  // color: single-sample (resolve target, read back); depth: multisampled when MSAA is on
    Image msColor;       // multisampled colour when MSAA is on
    VkFramebuffer framebuffer = VK_NULL_HANDLE;
    Buffer readback;
    bool sampled = false;
    TextureHandle colorTex;
    bool rendered = false;
    bool readbackFresh = false;  // Submit already copied the last frame into `readback`
};

class VulkanDevice final : public Device {
public:
    ~VulkanDevice() override { Shutdown(); }

    HLIB::Engine::Core::Error Init(const DeviceOptions& opt) {
        // instance (Vulkan 1.0, optional validation layer)
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName = "HENGINE";
        app.pEngineName = "HENGINE";
        app.engineVersion = VK_MAKE_VERSION(0, 1, 0);
        app.apiVersion = VK_API_VERSION_1_0;
        VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        ici.pApplicationInfo = &app;
        const char* layer = "VK_LAYER_KHRONOS_validation";
        const char* env = std::getenv("HENGINE_VK_VALIDATION");
        bool validation = opt.validation || (env && std::string(env) == "1");
        if (validation && HasLayer(layer)) {
            ici.enabledLayerCount = 1;
            ici.ppEnabledLayerNames = &layer;
        }
        VK_TRY(vkCreateInstance(&ici, nullptr, &instance_), "vkCreateInstance");

        // physical device: one with a graphics queue; discrete or integrated per preference
        uint32_t n = 0;
        vkEnumeratePhysicalDevices(instance_, &n, nullptr);
        if (n == 0) return MakeError(ErrorCode::NotSupported, "no Vulkan physical device");
        std::vector<VkPhysicalDevice> gpus(n);
        vkEnumeratePhysicalDevices(instance_, &n, gpus.data());
        bool wantDiscrete = opt.preferDiscreteGpu;
        if (const char* g = std::getenv("HENGINE_GPU")) wantDiscrete = std::string(g) != "integrated";
        int best = -1, bestScore = -1;
        for (uint32_t i = 0; i < n; ++i) {
            VkPhysicalDeviceProperties p;
            vkGetPhysicalDeviceProperties(gpus[i], &p);
            uint32_t qf = GraphicsQueueFamily(gpus[i]);
            if (qf == UINT32_MAX) continue;
            int score = 1;
            bool discrete = p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
            bool integrated = p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;
            if (discrete) score += wantDiscrete ? 10 : 5;
            if (integrated) score += wantDiscrete ? 5 : 10;
            if (score > bestScore) { best = (int)i; bestScore = score; }
        }
        if (best < 0) return MakeError(ErrorCode::NotSupported, "no Vulkan device with a graphics queue");
        gpu_ = gpus[best];
        queueFamily_ = GraphicsQueueFamily(gpu_);
        vkGetPhysicalDeviceProperties(gpu_, &props_);
        vkGetPhysicalDeviceMemoryProperties(gpu_, &memProps_);

        // optional features: wide lines when available (lineWidth > 1 falls back to 1 px otherwise)
        VkPhysicalDeviceFeatures avail{}, enable{};
        vkGetPhysicalDeviceFeatures(gpu_, &avail);
        enable.wideLines = avail.wideLines;
        wideLines_ = avail.wideLines == VK_TRUE;
        // MSAA: the largest requested sample count both colour and depth support
        VkSampleCountFlags counts = props_.limits.framebufferColorSampleCounts & props_.limits.framebufferDepthSampleCounts;
        for (uint32_t want = std::min<uint32_t>(std::max<uint32_t>(opt.msaaSamples, 1), 8); want > 1; want /= 2)
            if (counts & want) { samples_ = (VkSampleCountFlagBits)want; break; }

        float prio = 1.0f;
        VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        qci.queueFamilyIndex = queueFamily_;
        qci.queueCount = 1;
        qci.pQueuePriorities = &prio;
        VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        dci.queueCreateInfoCount = 1;
        dci.pQueueCreateInfos = &qci;
        dci.pEnabledFeatures = &enable;
        VK_TRY(vkCreateDevice(gpu_, &dci, nullptr, &device_), "vkCreateDevice");
        vkGetDeviceQueue(device_, queueFamily_, 0, &queue_);

        VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pci.queueFamilyIndex = queueFamily_;
        VK_TRY(vkCreateCommandPool(device_, &pci, nullptr, &cmdPool_), "vkCreateCommandPool");
        VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        cai.commandPool = cmdPool_;
        cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cai.commandBufferCount = 1;
        VK_TRY(vkAllocateCommandBuffers(device_, &cai, &cmd_), "vkAllocateCommandBuffers");
        VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        VK_TRY(vkCreateFence(device_, &fci, nullptr, &fence_), "vkCreateFence");

        for (VkFormat f : {VK_FORMAT_D32_SFLOAT, VK_FORMAT_X8_D24_UNORM_PACK32, VK_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_D16_UNORM}) {
            VkFormatProperties fp;
            vkGetPhysicalDeviceFormatProperties(gpu_, f, &fp);
            if (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) { depthFormat_ = f; break; }
        }
        if (auto e = CreateRenderPass(); !e.Ok()) return e;
        if (auto e = CreateSampledRenderPass(); !e.Ok()) return e;

        info_.backend = Backend::Vulkan;
        info_.deviceName = props_.deviceName;
        info_.apiVersion = std::to_string(VK_VERSION_MAJOR(props_.apiVersion)) + "." + std::to_string(VK_VERSION_MINOR(props_.apiVersion)) + "." +
                           std::to_string(VK_VERSION_PATCH(props_.apiVersion));
        info_.driver = "driver " + std::to_string(props_.driverVersion) + ", vendor 0x" + Hex(props_.vendorID);
        info_.discreteGpu = props_.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
        info_.maxTextureSize = props_.limits.maxImageDimension2D;
        info_.msaaSamples = (uint32_t)samples_;
        info_.maxLineWidth = wideLines_ ? props_.limits.lineWidthRange[1] : 1.0f;
        return {};
    }

    const DeviceInfo& Info() const override { return info_; }

    HLIB::Engine::Core::Result<BufferHandle> CreateVertexBuffer(const void* data, size_t bytes) override {
        if (!data || bytes == 0) return MakeError(ErrorCode::InvalidArgument, "empty vertex buffer");
        Buffer b;
        if (auto e = MakeBuffer(bytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, b); !e.Ok()) return e;
        std::memcpy(b.mapped, data, bytes);
        uint32_t id = nextId_++;
        buffers_[id] = b;
        return BufferHandle{id};
    }

    HLIB::Engine::Core::Result<PipelineHandle> CreatePipeline(const PipelineDesc& d) override {
        if (d.spirvVertex.empty() || d.spirvFragment.empty()) return MakeError(ErrorCode::InvalidArgument, "pipeline needs SPIR-V for both stages");
        VkShaderModule vs, fs;
        if (auto e = MakeModule(d.spirvVertex, vs); !e.Ok()) return e;
        if (auto e = MakeModule(d.spirvFragment, fs); !e.Ok()) { vkDestroyShaderModule(device_, vs, nullptr); return e; }

        Pipeline p;
        p.uniformBlockSize = d.uniformBlockSize;
        p.textureCount = (uint32_t)d.textureNames.size();
        std::vector<VkDescriptorSetLayoutBinding> binds;
        const VkShaderStageFlags stagesAll = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
        if (p.uniformBlockSize) binds.push_back({0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, stagesAll, nullptr});
        for (uint32_t i = 0; i < p.textureCount; ++i) binds.push_back({1 + i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, stagesAll, nullptr});
        VkResult r = VK_SUCCESS;
        if (!binds.empty()) {
            VkDescriptorSetLayoutCreateInfo sci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
            sci.bindingCount = (uint32_t)binds.size();
            sci.pBindings = binds.data();
            r = vkCreateDescriptorSetLayout(device_, &sci, nullptr, &p.setLayout);
        }
        VkPipelineLayoutCreateInfo lci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        if (p.setLayout) {
            lci.setLayoutCount = 1;
            lci.pSetLayouts = &p.setLayout;
        }
        if (r == VK_SUCCESS) r = vkCreatePipelineLayout(device_, &lci, nullptr, &p.layout);
        if (r != VK_SUCCESS) {
            if (p.setLayout) vkDestroyDescriptorSetLayout(device_, p.setLayout, nullptr);
            vkDestroyShaderModule(device_, vs, nullptr);
            vkDestroyShaderModule(device_, fs, nullptr);
            return VkErr(r, "vkCreatePipelineLayout");
        }

        VkPipelineShaderStageCreateInfo stages[2]{};
        stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main", nullptr};
        stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main", nullptr};

        VkVertexInputBindingDescription bind{0, d.vertexStride, VK_VERTEX_INPUT_RATE_VERTEX};
        std::vector<VkVertexInputAttributeDescription> attrs;
        static const VkFormat fmts[] = {VK_FORMAT_R32_SFLOAT, VK_FORMAT_R32G32_SFLOAT, VK_FORMAT_R32G32B32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT};
        for (auto& a : d.attributes) attrs.push_back({a.location, 0, fmts[std::clamp(a.components, 1u, 4u) - 1], a.offset});
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        vi.vertexBindingDescriptionCount = d.attributes.empty() ? 0 : 1;
        vi.pVertexBindingDescriptions = &bind;
        vi.vertexAttributeDescriptionCount = (uint32_t)attrs.size();
        vi.pVertexAttributeDescriptions = attrs.data();
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        ia.topology = d.topology == Topology::Lines ? VK_PRIMITIVE_TOPOLOGY_LINE_LIST : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        vp.viewportCount = 1;
        vp.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rs.polygonMode = VK_POLYGON_MODE_FILL;
        rs.cullMode = VK_CULL_MODE_NONE;
        // HSL flips Y for Vulkan so the image is upright; on-screen winding is then the same as on GL, and Vulkan's winding
        // rule already accounts for its y-down framebuffer, so counter-clockwise stays front-facing (test_rhi checks it)
        rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        rs.lineWidth = 1.0f;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples = d.sampledTarget ? VK_SAMPLE_COUNT_1_BIT : samples_;
        VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        ds.depthTestEnable = d.depthTest;
        ds.depthWriteEnable = d.depthTest && d.depthWrite;
        ds.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
        VkPipelineColorBlendAttachmentState cba{};
        cba.colorWriteMask = 0xF;
        if (d.alphaBlend) {
            cba.blendEnable = VK_TRUE;
            cba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
            cba.dstColorBlendFactor = d.additive ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            cba.colorBlendOp = VK_BLEND_OP_ADD;
            cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            cba.alphaBlendOp = VK_BLEND_OP_ADD;
        }
        VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        cb.attachmentCount = 1;
        cb.pAttachments = &cba;
        VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_LINE_WIDTH};
        VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dy.dynamicStateCount = (d.topology == Topology::Lines && wideLines_) ? 3 : 2;
        dy.pDynamicStates = dyn;

        VkGraphicsPipelineCreateInfo gci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        gci.stageCount = 2;
        gci.pStages = stages;
        gci.pVertexInputState = &vi;
        gci.pInputAssemblyState = &ia;
        gci.pViewportState = &vp;
        gci.pRasterizationState = &rs;
        gci.pMultisampleState = &ms;
        gci.pDepthStencilState = &ds;
        gci.pColorBlendState = &cb;
        gci.pDynamicState = &dy;
        gci.layout = p.layout;
        gci.renderPass = d.sampledTarget ? sampledRenderPass_ : renderPass_;
        r = vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &gci, nullptr, &p.pipeline);
        vkDestroyShaderModule(device_, vs, nullptr);
        vkDestroyShaderModule(device_, fs, nullptr);
        if (r != VK_SUCCESS) {
            vkDestroyPipelineLayout(device_, p.layout, nullptr);
            if (p.setLayout) vkDestroyDescriptorSetLayout(device_, p.setLayout, nullptr);
            return VkErr(r, "vkCreateGraphicsPipelines");
        }
        p.lines = d.topology == Topology::Lines;
        uint32_t id = nextId_++;
        pipelines_[id] = p;
        return PipelineHandle{id};
    }

    HLIB::Engine::Core::Result<RenderTargetHandle> CreateRenderTarget(uint32_t w, uint32_t h) override {
        if (w == 0 || h == 0 || w > props_.limits.maxFramebufferWidth || h > props_.limits.maxFramebufferHeight)
            return MakeError(ErrorCode::InvalidArgument, "render target size " + std::to_string(w) + "x" + std::to_string(h) + " is out of range");
        Target t;
        t.width = w;
        t.height = h;
        auto fail = [&](HLIB::Engine::Core::Error e) { DestroyTarget(t); return e; };
        if (auto e = MakeImage(w, h, kColorFormat, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT, t.color); !e.Ok()) return fail(e);
        if (auto e = MakeImage(w, h, depthFormat_, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT, t.depth, samples_); !e.Ok()) return fail(e);
        bool msaa = samples_ != VK_SAMPLE_COUNT_1_BIT;
        if (msaa) {
            if (auto e = MakeImage(w, h, kColorFormat, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT, VK_IMAGE_ASPECT_COLOR_BIT, t.msColor, samples_); !e.Ok()) return fail(e);
        }
        // attachments: [colour or MS colour, depth, (resolve colour)]
        VkImageView views[3] = {msaa ? t.msColor.view : t.color.view, t.depth.view, t.color.view};
        VkFramebufferCreateInfo fci{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fci.renderPass = renderPass_;
        fci.attachmentCount = msaa ? 3 : 2;
        fci.pAttachments = views;
        fci.width = w;
        fci.height = h;
        fci.layers = 1;
        if (VkResult r = vkCreateFramebuffer(device_, &fci, nullptr, &t.framebuffer); r != VK_SUCCESS) return fail(VkErr(r, "vkCreateFramebuffer"));
        if (auto e = MakeBuffer((VkDeviceSize)w * h * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, t.readback, true); !e.Ok()) return fail(e);
        uint32_t id = nextId_++;
        targets_[id] = t;
        return RenderTargetHandle{id};
    }

    HLIB::Engine::Core::Result<RenderTargetHandle> CreateSampledTarget(uint32_t w, uint32_t h, Filter filter) override {
        if (w == 0 || h == 0 || w > props_.limits.maxFramebufferWidth || h > props_.limits.maxFramebufferHeight)
            return MakeError(ErrorCode::InvalidArgument, "sampled target size " + std::to_string(w) + "x" + std::to_string(h) + " is out of range");
        Target t;
        t.width = w;
        t.height = h;
        t.sampled = true;
        auto fail = [&](HLIB::Engine::Core::Error e) { DestroyTarget(t); return e; };
        if (auto e = MakeImage(w, h, kColorFormat, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT, t.color); !e.Ok()) return fail(e);
        if (auto e = MakeImage(w, h, depthFormat_, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT, t.depth); !e.Ok()) return fail(e);
        VkImageView views[2] = {t.color.view, t.depth.view};
        VkFramebufferCreateInfo fci{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fci.renderPass = sampledRenderPass_;
        fci.attachmentCount = 2;
        fci.pAttachments = views;
        fci.width = w;
        fci.height = h;
        fci.layers = 1;
        if (VkResult r = vkCreateFramebuffer(device_, &fci, nullptr, &t.framebuffer); r != VK_SUCCESS) return fail(VkErr(r, "vkCreateFramebuffer(sampled)"));
        VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        VkFilter f = filter == Filter::Nearest ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
        sci.magFilter = sci.minFilter = f;
        sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sci.maxLod = 0.0f;
        Texture tex;
        tex.image = t.color;
        tex.borrowed = true;
        if (VkResult r = vkCreateSampler(device_, &sci, nullptr, &tex.sampler); r != VK_SUCCESS) return fail(VkErr(r, "vkCreateSampler(sampled)"));
        uint32_t texId = nextId_++;
        textures_[texId] = tex;
        t.colorTex = TextureHandle{texId};
        uint32_t id = nextId_++;
        targets_[id] = t;
        return RenderTargetHandle{id};
    }

    TextureHandle TargetTexture(RenderTargetHandle h) override {
        auto it = targets_.find(h.id);
        return it != targets_.end() ? it->second.colorTex : TextureHandle{};
    }

    HLIB::Engine::Core::Result<TextureHandle> CreateTexture2D(const TextureDesc& d, const void* rgba) override {
        if (!rgba || d.width == 0 || d.height == 0 || d.width > props_.limits.maxImageDimension2D || d.height > props_.limits.maxImageDimension2D)
            return MakeError(ErrorCode::InvalidArgument, "texture size " + std::to_string(d.width) + "x" + std::to_string(d.height) + " is out of range");
        Texture t;
        t.bytes = (VkDeviceSize)d.width * d.height * 4;
        auto fail = [&](HLIB::Engine::Core::Error e) { DestroyTexture(t); return e; };
        if (auto e = MakeImage(d.width, d.height, kColorFormat, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT, t.image); !e.Ok()) return fail(e);
        Buffer staging;
        if (auto e = MakeBuffer(t.bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, staging); !e.Ok()) return fail(e);
        std::memcpy(staging.mapped, rgba, t.bytes);
        // UNDEFINED -> TRANSFER_DST -> copy -> SHADER_READ_ONLY
        vkResetCommandBuffer(cmd_, 0);
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(cmd_, &bi);
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = t.image.image;
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(cmd_, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {d.width, d.height, 1};
        vkCmdCopyBufferToImage(cmd_, staging.buffer, t.image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(cmd_, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
        vkEndCommandBuffer(cmd_);
        auto e = SubmitAndWait();
        DestroyBuffer(staging);
        if (!e.Ok()) return fail(e);

        VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        VkFilter f = d.filter == Filter::Nearest ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
        VkSamplerAddressMode am = d.address == AddressMode::Repeat ? VK_SAMPLER_ADDRESS_MODE_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sci.magFilter = sci.minFilter = f;
        sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        sci.addressModeU = sci.addressModeV = sci.addressModeW = am;
        sci.maxLod = 0.0f;
        if (VkResult r = vkCreateSampler(device_, &sci, nullptr, &t.sampler); r != VK_SUCCESS) return fail(VkErr(r, "vkCreateSampler"));
        HLIB::Engine::Memory::MemoryTracker::Record(HLIB::Engine::Memory::MemTag::Texture, (int64_t)t.bytes);
        uint32_t id = nextId_++;
        textures_[id] = t;
        return TextureHandle{id};
    }

    HLIB::Engine::Core::Result<TextureHandle> CreateTexture3D(const Texture3DDesc& d, const void* rgba) override {
        uint32_t max3 = props_.limits.maxImageDimension3D;
        if (!rgba || d.width == 0 || d.height == 0 || d.depth == 0 || d.width > max3 || d.height > max3 || d.depth > max3)
            return MakeError(ErrorCode::InvalidArgument, "3D texture size " + std::to_string(d.width) + "x" + std::to_string(d.height) + "x" + std::to_string(d.depth) + " is out of range");
        Texture t;
        t.bytes = (VkDeviceSize)d.width * d.height * d.depth * 4;
        auto fail = [&](HLIB::Engine::Core::Error e) { DestroyTexture(t); return e; };
        if (auto e = MakeImage(d.width, d.height, kColorFormat, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT, t.image, VK_SAMPLE_COUNT_1_BIT, d.depth, true); !e.Ok())
            return fail(e);
        Buffer staging;
        if (auto e = MakeBuffer(t.bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, staging); !e.Ok()) return fail(e);
        std::memcpy(staging.mapped, rgba, t.bytes);
        vkResetCommandBuffer(cmd_, 0);
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(cmd_, &bi);
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = t.image.image;
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(cmd_, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {d.width, d.height, d.depth};
        vkCmdCopyBufferToImage(cmd_, staging.buffer, t.image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(cmd_, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
        vkEndCommandBuffer(cmd_);
        auto e = SubmitAndWait();
        DestroyBuffer(staging);
        if (!e.Ok()) return fail(e);

        VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        VkFilter f = d.filter == Filter::Nearest ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
        VkSamplerAddressMode am = d.address == AddressMode::Repeat ? VK_SAMPLER_ADDRESS_MODE_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sci.magFilter = sci.minFilter = f;
        sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        sci.addressModeU = sci.addressModeV = sci.addressModeW = am;
        sci.maxLod = 0.0f;
        if (VkResult r = vkCreateSampler(device_, &sci, nullptr, &t.sampler); r != VK_SUCCESS) return fail(VkErr(r, "vkCreateSampler"));
        HLIB::Engine::Memory::MemoryTracker::Record(HLIB::Engine::Memory::MemTag::Texture, (int64_t)t.bytes);
        uint32_t id = nextId_++;
        textures_[id] = t;
        return TextureHandle{id};
    }

    HLIB::Engine::Core::Error Submit(const Pass& pass) override {
        auto ti = targets_.find(pass.target.id);
        if (ti == targets_.end()) return MakeError(ErrorCode::InvalidArgument, "Submit: unknown render target");
        Target& t = ti->second;

        // uniforms: one host-visible buffer per submit, each draw at an aligned dynamic offset
        VkDeviceSize align = std::max<VkDeviceSize>(16, props_.limits.minUniformBufferOffsetAlignment);
        std::vector<uint32_t> offsets(pass.draws.size(), 0);
        VkDeviceSize total = 0;
        for (size_t i = 0; i < pass.draws.size(); ++i) {
            auto pi = pipelines_.find(pass.draws[i].pipeline.id);
            if (pi == pipelines_.end()) return MakeError(ErrorCode::InvalidArgument, "Submit: unknown pipeline");
            if (!buffers_.count(pass.draws[i].vertices.id)) return MakeError(ErrorCode::InvalidArgument, "Submit: unknown vertex buffer");
            if (pass.draws[i].uniforms.size() > pi->second.uniformBlockSize)
                return MakeError(ErrorCode::InvalidArgument, "Submit: uniform data larger than the pipeline's property block");
            if (pass.draws[i].textures.size() != pi->second.textureCount)
                return MakeError(ErrorCode::InvalidArgument, "Submit: the draw does not supply one texture per shader texture");
            for (auto t : pass.draws[i].textures)
                if (!textures_.count(t.id)) return MakeError(ErrorCode::InvalidArgument, "Submit: unknown texture");
            if (pi->second.uniformBlockSize) {
                offsets[i] = (uint32_t)total;
                total += (pi->second.uniformBlockSize + align - 1) / align * align;
            }
        }
        if (total > 0) {
            if (auto e = EnsureUniformBuffer(total); !e.Ok()) return e;
            for (size_t i = 0; i < pass.draws.size(); ++i) {
                auto& p = pipelines_[pass.draws[i].pipeline.id];
                if (!p.uniformBlockSize) continue;
                auto* dst = static_cast<uint8_t*>(ubo_.mapped) + offsets[i];
                std::memset(dst, 0, p.uniformBlockSize);
                std::memcpy(dst, pass.draws[i].uniforms.data(), pass.draws[i].uniforms.size());
            }
        }

        // one descriptor set per draw from a pool reset every submit (the previous submit has completed: Submit waits)
        std::vector<VkDescriptorSet> sets(pass.draws.size(), VK_NULL_HANDLE);
        if (auto e = EnsureDescriptorPool((uint32_t)pass.draws.size()); !e.Ok()) return e;
        vkResetDescriptorPool(device_, descPool_, 0);
        for (size_t i = 0; i < pass.draws.size(); ++i) {
            Pipeline& p = pipelines_[pass.draws[i].pipeline.id];
            if (!p.setLayout) continue;
            VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
            ai.descriptorPool = descPool_;
            ai.descriptorSetCount = 1;
            ai.pSetLayouts = &p.setLayout;
            VK_TRY(vkAllocateDescriptorSets(device_, &ai, &sets[i]), "vkAllocateDescriptorSets");
            std::vector<VkWriteDescriptorSet> writes;
            VkDescriptorBufferInfo ubi{ubo_.buffer, 0, UniformRange()};
            std::vector<VkDescriptorImageInfo> imgs(p.textureCount);
            if (p.uniformBlockSize) {
                VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
                w.dstSet = sets[i];
                w.dstBinding = 0;
                w.descriptorCount = 1;
                w.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
                w.pBufferInfo = &ubi;
                writes.push_back(w);
            }
            for (uint32_t k = 0; k < p.textureCount; ++k) {
                Texture& t = textures_[pass.draws[i].textures[k].id];
                imgs[k] = {t.sampler, t.image.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
                VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
                w.dstSet = sets[i];
                w.dstBinding = 1 + k;
                w.descriptorCount = 1;
                w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
                w.pImageInfo = &imgs[k];
                writes.push_back(w);
            }
            vkUpdateDescriptorSets(device_, (uint32_t)writes.size(), writes.data(), 0, nullptr);
        }

        VK_TRY(vkResetCommandBuffer(cmd_, 0), "vkResetCommandBuffer");
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        VK_TRY(vkBeginCommandBuffer(cmd_, &bi), "vkBeginCommandBuffer");
        VkClearValue clears[2];
        std::memcpy(clears[0].color.float32, pass.clearColor.data(), sizeof(float) * 4);
        clears[1].depthStencil = {1.0f, 0};
        VkRenderPassBeginInfo rbi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        rbi.renderPass = t.sampled ? sampledRenderPass_ : renderPass_;
        rbi.framebuffer = t.framebuffer;
        rbi.renderArea = {{0, 0}, {t.width, t.height}};
        rbi.clearValueCount = 2;
        rbi.pClearValues = clears;
        vkCmdBeginRenderPass(cmd_, &rbi, VK_SUBPASS_CONTENTS_INLINE);
        VkViewport viewport{0, 0, (float)t.width, (float)t.height, 0, 1};
        VkRect2D scissor{{0, 0}, {t.width, t.height}};
        vkCmdSetViewport(cmd_, 0, 1, &viewport);
        vkCmdSetScissor(cmd_, 0, 1, &scissor);
        for (size_t i = 0; i < pass.draws.size(); ++i) {
            const DrawCall& dc = pass.draws[i];
            Pipeline& p = pipelines_[dc.pipeline.id];
            vkCmdBindPipeline(cmd_, VK_PIPELINE_BIND_POINT_GRAPHICS, p.pipeline);
            if (p.lines && wideLines_) vkCmdSetLineWidth(cmd_, std::clamp(dc.lineWidth, props_.limits.lineWidthRange[0], props_.limits.lineWidthRange[1]));
            if (sets[i]) vkCmdBindDescriptorSets(cmd_, VK_PIPELINE_BIND_POINT_GRAPHICS, p.layout, 0, 1, &sets[i], p.uniformBlockSize ? 1 : 0, &offsets[i]);
            VkDeviceSize zero = 0;
            vkCmdBindVertexBuffers(cmd_, 0, 1, &buffers_[dc.vertices.id].buffer, &zero);
            vkCmdDraw(cmd_, dc.vertexCount, std::max(1u, dc.instanceCount), dc.firstVertex, 0);
        }
        vkCmdEndRenderPass(cmd_);  // final layout: TRANSFER_SRC_OPTIMAL (or SHADER_READ_ONLY_OPTIMAL when sampled)
        if (!t.sampled) RecordReadback(t);  // same submission: ReadPixels then only copies memory, no second GPU round trip
        VK_TRY(vkEndCommandBuffer(cmd_), "vkEndCommandBuffer");
        if (auto e = SubmitAndWait(); !e.Ok()) return e;
        t.rendered = true;
        t.readbackFresh = !t.sampled;
        return {};
    }

    HLIB::Engine::Core::Result<std::vector<uint8_t>> ReadPixels(RenderTargetHandle h) override {
        auto ti = targets_.find(h.id);
        if (ti == targets_.end()) return MakeError(ErrorCode::InvalidArgument, "ReadPixels: unknown render target");
        std::vector<uint8_t> px((size_t)ti->second.width * ti->second.height * 4);
        if (auto e = ReadPixelsInto(h, px.data(), px.size()); !e.Ok()) return e;
        return px;
    }

    HLIB::Engine::Core::Error ReadPixelsInto(RenderTargetHandle h, uint8_t* dst, size_t size) override {
        auto ti = targets_.find(h.id);
        if (ti == targets_.end()) return MakeError(ErrorCode::InvalidArgument, "ReadPixels: unknown render target");
        Target& t = ti->second;
        if (!t.rendered) return MakeError(ErrorCode::InvalidArgument, "ReadPixels: nothing has been rendered to this target");
        if (!dst || size < (size_t)t.width * t.height * 4) return MakeError(ErrorCode::InvalidArgument, "ReadPixelsInto: destination too small");
        if (t.readbackFresh) {
            std::memcpy(dst, t.readback.mapped, (size_t)t.width * t.height * 4);
            return {};
        }
        VkResult r = vkResetCommandBuffer(cmd_, 0);
        if (r != VK_SUCCESS) return VkErr(r, "vkResetCommandBuffer");
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(cmd_, &bi);
        RecordReadback(t);
        r = vkEndCommandBuffer(cmd_);
        if (r != VK_SUCCESS) return VkErr(r, "vkEndCommandBuffer");
        if (auto e = SubmitAndWait(); !e.Ok()) return e;
        std::memcpy(dst, t.readback.mapped, (size_t)t.width * t.height * 4);  // Vulkan images are already top row first
        return {};
    }

    void Destroy(BufferHandle h) override {
        if (auto it = buffers_.find(h.id); it != buffers_.end()) {
            vkDeviceWaitIdle(device_);
            DestroyBuffer(it->second);
            buffers_.erase(it);
        }
    }
    void Destroy(PipelineHandle h) override {
        if (auto it = pipelines_.find(h.id); it != pipelines_.end()) {
            vkDeviceWaitIdle(device_);
            DestroyPipeline(it->second);
            pipelines_.erase(it);
        }
    }
    void Destroy(TextureHandle h) override {
        if (auto it = textures_.find(h.id); it != textures_.end()) {
            vkDeviceWaitIdle(device_);
            DestroyTexture(it->second);
            textures_.erase(it);
        }
    }
    void Destroy(RenderTargetHandle h) override {
        if (auto it = targets_.find(h.id); it != targets_.end()) {
            vkDeviceWaitIdle(device_);
            DestroyTarget(it->second);
            targets_.erase(it);
        }
    }

private:
    VkInstance instance_ = VK_NULL_HANDLE;
    VkPhysicalDevice gpu_ = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties props_{};
    VkPhysicalDeviceMemoryProperties memProps_{};
    VkDevice device_ = VK_NULL_HANDLE;
    uint32_t queueFamily_ = 0;
    VkQueue queue_ = VK_NULL_HANDLE;
    VkCommandPool cmdPool_ = VK_NULL_HANDLE;
    VkCommandBuffer cmd_ = VK_NULL_HANDLE;
    VkFence fence_ = VK_NULL_HANDLE;
    VkRenderPass renderPass_ = VK_NULL_HANDLE;
    VkRenderPass sampledRenderPass_ = VK_NULL_HANDLE;
    VkFormat depthFormat_ = VK_FORMAT_D16_UNORM;
    VkSampleCountFlagBits samples_ = VK_SAMPLE_COUNT_1_BIT;
    bool wideLines_ = false;
    VkDescriptorPool descPool_ = VK_NULL_HANDLE;
    uint32_t descPoolSets_ = 0;
    Buffer ubo_;
    DeviceInfo info_;
    uint32_t nextId_ = 1;
    std::map<uint32_t, Buffer> buffers_;
    std::map<uint32_t, Pipeline> pipelines_;
    std::map<uint32_t, Target> targets_;
    std::map<uint32_t, Texture> textures_;

    static std::string Hex(uint32_t v) {
        char b[16];
        std::snprintf(b, sizeof b, "%04x", v);
        return b;
    }

    static bool HasLayer(const char* name) {
        uint32_t n = 0;
        vkEnumerateInstanceLayerProperties(&n, nullptr);
        std::vector<VkLayerProperties> l(n);
        vkEnumerateInstanceLayerProperties(&n, l.data());
        return std::any_of(l.begin(), l.end(), [&](auto& p) { return std::strcmp(p.layerName, name) == 0; });
    }

    static uint32_t GraphicsQueueFamily(VkPhysicalDevice gpu) {
        uint32_t n = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(gpu, &n, nullptr);
        std::vector<VkQueueFamilyProperties> q(n);
        vkGetPhysicalDeviceQueueFamilyProperties(gpu, &n, q.data());
        for (uint32_t i = 0; i < n; ++i)
            if (q[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) return i;
        return UINT32_MAX;
    }

    uint32_t MemoryType(uint32_t bits, VkMemoryPropertyFlags want) const {
        for (uint32_t i = 0; i < memProps_.memoryTypeCount; ++i)
            if ((bits & (1u << i)) && (memProps_.memoryTypes[i].propertyFlags & want) == want) return i;
        return UINT32_MAX;
    }

    HLIB::Engine::Core::Error MakeBuffer(VkDeviceSize size, VkBufferUsageFlags usage, Buffer& b, bool cpuReads = false) {
        VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bci.size = size;
        bci.usage = usage;
        VK_TRY(vkCreateBuffer(device_, &bci, nullptr, &b.buffer), "vkCreateBuffer");
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(device_, b.buffer, &req);
        // the CPU reads readback buffers: cached memory makes that memcpy many times faster than write-combined memory
        uint32_t type = cpuReads ? MemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT) : UINT32_MAX;
        if (type == UINT32_MAX) type = MemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if (type == UINT32_MAX) { DestroyBuffer(b); return MakeError(ErrorCode::NotSupported, "no host-visible coherent memory type"); }
        VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        mai.allocationSize = req.size;
        mai.memoryTypeIndex = type;
        if (VkResult r = vkAllocateMemory(device_, &mai, nullptr, &b.memory); r != VK_SUCCESS) { DestroyBuffer(b); return VkErr(r, "vkAllocateMemory"); }
        vkBindBufferMemory(device_, b.buffer, b.memory, 0);
        if (VkResult r = vkMapMemory(device_, b.memory, 0, VK_WHOLE_SIZE, 0, &b.mapped); r != VK_SUCCESS) { DestroyBuffer(b); return VkErr(r, "vkMapMemory"); }
        b.size = req.size;
        HLIB::Engine::Memory::MemoryTracker::Record(HLIB::Engine::Memory::MemTag::Graphics, (int64_t)b.size);
        return {};
    }

    // colour image -> host-visible readback buffer, made visible to the CPU
    void RecordReadback(Target& t) {
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {t.width, t.height, 1};
        vkCmdCopyImageToBuffer(cmd_, t.color.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, t.readback.buffer, 1, &region);
        VkBufferMemoryBarrier bar{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
        bar.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        bar.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        bar.srcQueueFamilyIndex = bar.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        bar.buffer = t.readback.buffer;
        bar.size = VK_WHOLE_SIZE;
        vkCmdPipelineBarrier(cmd_, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, nullptr, 1, &bar, 0, nullptr);
    }

    void DestroyBuffer(Buffer& b) {
        if (b.memory) {
            if (b.mapped) vkUnmapMemory(device_, b.memory);
            vkFreeMemory(device_, b.memory, nullptr);
            HLIB::Engine::Memory::MemoryTracker::Record(HLIB::Engine::Memory::MemTag::Graphics, -(int64_t)b.size);
        }
        if (b.buffer) vkDestroyBuffer(device_, b.buffer, nullptr);
        b = {};
    }

    HLIB::Engine::Core::Error MakeImage(uint32_t w, uint32_t h, VkFormat fmt, VkImageUsageFlags usage, VkImageAspectFlags aspect, Image& img,
                           VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT, uint32_t depth = 1, bool is3D = false) {
        VkImageCreateInfo ici{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ici.imageType = is3D ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
        ici.format = fmt;
        ici.extent = {w, h, depth};
        ici.mipLevels = 1;
        ici.arrayLayers = 1;
        ici.samples = samples;
        ici.tiling = VK_IMAGE_TILING_OPTIMAL;
        ici.usage = usage;
        ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        VK_TRY(vkCreateImage(device_, &ici, nullptr, &img.image), "vkCreateImage");
        VkMemoryRequirements req;
        vkGetImageMemoryRequirements(device_, img.image, &req);
        uint32_t type = MemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (type == UINT32_MAX) type = MemoryType(req.memoryTypeBits, 0);
        VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        mai.allocationSize = req.size;
        mai.memoryTypeIndex = type;
        VK_TRY(vkAllocateMemory(device_, &mai, nullptr, &img.memory), "vkAllocateMemory(image)");
        vkBindImageMemory(device_, img.image, img.memory, 0);
        VkImageViewCreateInfo vci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vci.image = img.image;
        vci.viewType = is3D ? VK_IMAGE_VIEW_TYPE_3D : VK_IMAGE_VIEW_TYPE_2D;
        vci.format = fmt;
        vci.subresourceRange = {aspect, 0, 1, 0, 1};
        VK_TRY(vkCreateImageView(device_, &vci, nullptr, &img.view), "vkCreateImageView");
        return {};
    }

    void DestroyImage(Image& img) {
        if (img.view) vkDestroyImageView(device_, img.view, nullptr);
        if (img.image) vkDestroyImage(device_, img.image, nullptr);
        if (img.memory) vkFreeMemory(device_, img.memory, nullptr);
        img = {};
    }

    void DestroyTarget(Target& t) {
        if (t.colorTex) {
            if (auto it = textures_.find(t.colorTex.id); it != textures_.end()) {
                if (it->second.sampler) vkDestroySampler(device_, it->second.sampler, nullptr);
                textures_.erase(it);
            }
        }
        if (t.framebuffer) vkDestroyFramebuffer(device_, t.framebuffer, nullptr);
        DestroyImage(t.color);
        DestroyImage(t.msColor);
        DestroyImage(t.depth);
        DestroyBuffer(t.readback);
        t = {};
    }

    HLIB::Engine::Core::Error MakeModule(const std::vector<uint32_t>& code, VkShaderModule& m) {
        VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        ci.codeSize = code.size() * 4;
        ci.pCode = code.data();
        VK_TRY(vkCreateShaderModule(device_, &ci, nullptr, &m), "vkCreateShaderModule");
        return {};
    }

    HLIB::Engine::Core::Error CreateRenderPass() {
        bool msaa = samples_ != VK_SAMPLE_COUNT_1_BIT;
        // 0: colour (multisampled when MSAA: resolved into 2 and discarded), 1: depth, 2: resolve colour (MSAA only)
        VkAttachmentDescription att[3]{};
        att[0].format = kColorFormat;
        att[0].samples = samples_;
        att[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        att[0].storeOp = msaa ? VK_ATTACHMENT_STORE_OP_DONT_CARE : VK_ATTACHMENT_STORE_OP_STORE;
        att[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        att[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        att[0].finalLayout = msaa ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        att[1] = att[0];
        att[1].format = depthFormat_;
        att[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        att[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        att[2] = att[0];
        att[2].samples = VK_SAMPLE_COUNT_1_BIT;
        att[2].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att[2].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        att[2].finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        VkAttachmentReference colorRef{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkAttachmentReference depthRef{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
        VkAttachmentReference resolveRef{2, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription sub{};
        sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.colorAttachmentCount = 1;
        sub.pColorAttachments = &colorRef;
        sub.pDepthStencilAttachment = &depthRef;
        if (msaa) sub.pResolveAttachments = &resolveRef;
        // make the colour writes visible to the transfer that reads the image back afterwards
        VkSubpassDependency dep{};
        dep.srcSubpass = 0;
        dep.dstSubpass = VK_SUBPASS_EXTERNAL;
        dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dep.dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
        dep.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        dep.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        VkRenderPassCreateInfo rci{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        rci.attachmentCount = msaa ? 3 : 2;
        rci.pAttachments = att;
        rci.subpassCount = 1;
        rci.pSubpasses = &sub;
        rci.dependencyCount = 1;
        rci.pDependencies = &dep;
        VK_TRY(vkCreateRenderPass(device_, &rci, nullptr, &renderPass_), "vkCreateRenderPass");
        return {};
    }

    HLIB::Engine::Core::Error CreateSampledRenderPass() {
        VkAttachmentDescription att[2]{};
        att[0].format = kColorFormat;
        att[0].samples = VK_SAMPLE_COUNT_1_BIT;
        att[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        att[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        att[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        att[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        att[0].finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        att[1] = att[0];
        att[1].format = depthFormat_;
        att[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        att[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        VkAttachmentReference colorRef{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkAttachmentReference depthRef{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
        VkSubpassDescription sub{};
        sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.colorAttachmentCount = 1;
        sub.pColorAttachments = &colorRef;
        sub.pDepthStencilAttachment = &depthRef;
        VkSubpassDependency dep{};
        dep.srcSubpass = 0;
        dep.dstSubpass = VK_SUBPASS_EXTERNAL;
        dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dep.dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        dep.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        dep.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        VkRenderPassCreateInfo rci{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        rci.attachmentCount = 2;
        rci.pAttachments = att;
        rci.subpassCount = 1;
        rci.pSubpasses = &sub;
        rci.dependencyCount = 1;
        rci.pDependencies = &dep;
        VK_TRY(vkCreateRenderPass(device_, &rci, nullptr, &sampledRenderPass_), "vkCreateRenderPass(sampled)");
        return {};
    }

    // Sized for `draws` sets; grows by doubling. Every set may hold the UBO and up to 16 textures.
    HLIB::Engine::Core::Error EnsureDescriptorPool(uint32_t draws) {
        if (descPool_ && descPoolSets_ >= std::max(1u, draws)) return {};
        uint32_t n = std::max(64u, descPoolSets_);
        while (n < draws) n *= 2;
        if (descPool_) { vkDeviceWaitIdle(device_); vkDestroyDescriptorPool(device_, descPool_, nullptr); descPool_ = VK_NULL_HANDLE; }
        VkDescriptorPoolSize ps[2] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, n}, {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, n * 16}};
        VkDescriptorPoolCreateInfo pci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pci.maxSets = n;
        pci.poolSizeCount = 2;
        pci.pPoolSizes = ps;
        VK_TRY(vkCreateDescriptorPool(device_, &pci, nullptr, &descPool_), "vkCreateDescriptorPool");
        descPoolSets_ = n;
        return {};
    }

    void DestroyPipeline(Pipeline& p) {
        if (p.pipeline) vkDestroyPipeline(device_, p.pipeline, nullptr);
        if (p.layout) vkDestroyPipelineLayout(device_, p.layout, nullptr);
        if (p.setLayout) vkDestroyDescriptorSetLayout(device_, p.setLayout, nullptr);
        p = {};
    }

    void DestroyTexture(Texture& t) {
        if (t.sampler) {
            vkDestroySampler(device_, t.sampler, nullptr);
            if (!t.borrowed) HLIB::Engine::Memory::MemoryTracker::Record(HLIB::Engine::Memory::MemTag::Texture, -(int64_t)t.bytes);
        }
        if (!t.borrowed) DestroyImage(t.image);
        t = {};
    }

    // The dynamic-offset descriptor has a fixed range, and offset + range must stay inside the buffer, so the buffer
    // holds every draw's block plus one full range of slack.
    VkDeviceSize UniformRange() const { return std::min<VkDeviceSize>(16 * 1024, props_.limits.maxUniformBufferRange); }

    HLIB::Engine::Core::Error EnsureUniformBuffer(VkDeviceSize used) {
        VkDeviceSize need = used + UniformRange();
        if (ubo_.buffer && ubo_.size >= need) return {};
        vkDeviceWaitIdle(device_);
        DestroyBuffer(ubo_);
        VkDeviceSize cap = 4096;
        while (cap < need) cap *= 2;
        if (auto e = MakeBuffer(cap, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, ubo_); !e.Ok()) return e;
        return {};
    }

    HLIB::Engine::Core::Error SubmitAndWait() {
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        si.commandBufferCount = 1;
        si.pCommandBuffers = &cmd_;
        VK_TRY(vkResetFences(device_, 1, &fence_), "vkResetFences");
        VK_TRY(vkQueueSubmit(queue_, 1, &si, fence_), "vkQueueSubmit");
        VK_TRY(vkWaitForFences(device_, 1, &fence_, VK_TRUE, 10'000'000'000ull), "vkWaitForFences");
        return {};
    }

    void Shutdown() {
        if (device_) {
            vkDeviceWaitIdle(device_);
            for (auto& [id, b] : buffers_) DestroyBuffer(b);
            for (auto& [id, p] : pipelines_) DestroyPipeline(p);
            for (auto& [id, t] : textures_) DestroyTexture(t);
            textures_.clear();
            for (auto& [id, t] : targets_) DestroyTarget(t);
            buffers_.clear(); pipelines_.clear(); targets_.clear();
            DestroyBuffer(ubo_);
            if (descPool_) vkDestroyDescriptorPool(device_, descPool_, nullptr);
            if (renderPass_) vkDestroyRenderPass(device_, renderPass_, nullptr);
            if (sampledRenderPass_) vkDestroyRenderPass(device_, sampledRenderPass_, nullptr);
            if (fence_) vkDestroyFence(device_, fence_, nullptr);
            if (cmdPool_) vkDestroyCommandPool(device_, cmdPool_, nullptr);
            vkDestroyDevice(device_, nullptr);
            device_ = VK_NULL_HANDLE;
        }
        if (instance_) { vkDestroyInstance(instance_, nullptr); instance_ = VK_NULL_HANDLE; }
    }
};

}  // namespace

HLIB::Engine::Core::Result<std::unique_ptr<Device>> CreateVulkanDevice(const DeviceOptions& opt) {
    auto dev = std::make_unique<VulkanDevice>();
    if (auto e = dev->Init(opt); !e.Ok()) return e;
    return std::unique_ptr<Device>(std::move(dev));
}

}  // namespace HLIB::Engine::RHI
