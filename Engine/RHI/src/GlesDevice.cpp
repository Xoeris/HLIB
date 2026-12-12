// HLIB::Engine::RHI OpenGL ES 3.0 backend - the only file allowed to call OpenGL ES / EGL (Rule 2).
// Headless: an EGL surfaceless context (Mesa) or a 16x16 pbuffer, rendering into framebuffer objects.
// A GL context is bound to one thread: use a GLES Device from the thread that created it.
#include "Backends.hpp"

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>

#include <algorithm>
#include <cstring>
#include <map>

namespace HLIB::Engine::RHI {

namespace {

using HLIB::Engine::Core::ErrorCode;
using HLIB::Engine::Core::MakeError;

struct GlBuffer { GLuint id = 0; size_t size = 0; };
struct GlPipeline {
    GLuint program = 0;
    std::vector<VertexAttribute> attributes;
    uint32_t stride = 0, uniformBlockSize = 0;
    bool depthTest = false;
    size_t textureCount = 0;
    GLenum mode = GL_TRIANGLES;
    bool depthWrite = true, alphaBlend = false, additive = false;
};
struct GlTexture { GLuint id = 0; GLenum target = GL_TEXTURE_2D; size_t bytes = 0; bool borrowed = false; };
struct GlTarget {
    GLuint fbo = 0, color = 0, depth = 0;      // the render framebuffer (multisampled when MSAA is on; color is a texture when sampled)
    GLuint resolveFbo = 0, resolveColor = 0;   // MSAA only: single-sample copy that is read back
    uint32_t width = 0, height = 0;
    bool sampled = false;
    TextureHandle colorTex;
    bool rendered = false;
};

class GlesDevice final : public Device {
public:
    ~GlesDevice() override { Shutdown(); }

    HLIB::Engine::Core::Error Init(const DeviceOptions& opt) {
        // Prefer the Mesa surfaceless platform (no window system needed), then the default display.
        auto getPlatformDisplay = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
        const char* clientExts = eglQueryString(EGL_NO_DISPLAY, EGL_EXTENSIONS);
        bool surfacelessPlatform = clientExts && std::strstr(clientExts, "EGL_MESA_platform_surfaceless");
        if (getPlatformDisplay && surfacelessPlatform) display_ = getPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
        EGLint major = 0, minor = 0;
        if (display_ == EGL_NO_DISPLAY || !eglInitialize(display_, &major, &minor)) {
            display_ = eglGetDisplay(EGL_DEFAULT_DISPLAY);
            if (display_ == EGL_NO_DISPLAY || !eglInitialize(display_, &major, &minor))
                return MakeError(ErrorCode::NotSupported, "EGL: no display could be initialised");
        }
        if (!eglBindAPI(EGL_OPENGL_ES_API)) return MakeError(ErrorCode::NotSupported, "EGL: OpenGL ES API unavailable");
        const char* exts = eglQueryString(display_, EGL_EXTENSIONS);
        bool surfacelessCtx = exts && std::strstr(exts, "EGL_KHR_surfaceless_context");

        EGLint cfgAttrs[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, surfacelessCtx ? 0 : EGL_PBUFFER_BIT,
                             EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE};
        EGLConfig cfg;
        EGLint n = 0;
        if (!eglChooseConfig(display_, cfgAttrs, &cfg, 1, &n) || n == 0) return MakeError(ErrorCode::NotSupported, "EGL: no OpenGL ES 3 config");
        EGLint ctxAttrs[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 0, EGL_NONE};
        context_ = eglCreateContext(display_, cfg, EGL_NO_CONTEXT, ctxAttrs);
        if (context_ == EGL_NO_CONTEXT) return MakeError(ErrorCode::NotSupported, "EGL: cannot create an OpenGL ES 3.0 context");
        if (!surfacelessCtx) {
            EGLint pb[] = {EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE};
            surface_ = eglCreatePbufferSurface(display_, cfg, pb);
            if (surface_ == EGL_NO_SURFACE) return MakeError(ErrorCode::NotSupported, "EGL: cannot create a pbuffer");
        }
        if (!eglMakeCurrent(display_, surface_, surface_, context_)) return MakeError(ErrorCode::BackendFailure, "EGL: eglMakeCurrent failed");

        glGenVertexArrays(1, &vao_);
        glGenBuffers(1, &ubo_);
        info_.backend = Backend::OpenGLES;
        info_.deviceName = Str(glGetString(GL_RENDERER));
        info_.apiVersion = Str(glGetString(GL_VERSION));
        info_.driver = Str(glGetString(GL_VENDOR)) + ", EGL " + std::to_string(major) + "." + std::to_string(minor);
        GLint maxTex = 0;
        glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTex);
        info_.maxTextureSize = (uint32_t)maxTex;
        GLint maxSamples = 1;
        glGetIntegerv(GL_MAX_SAMPLES, &maxSamples);
        samples_ = 1;
        for (uint32_t want = std::min<uint32_t>(std::max<uint32_t>(opt.msaaSamples, 1), 8); want > 1; want /= 2)
            if ((GLint)want <= maxSamples) { samples_ = want; break; }
        info_.msaaSamples = samples_;
        GLfloat lw[2] = {1, 1};
        glGetFloatv(GL_ALIASED_LINE_WIDTH_RANGE, lw);
        lineRange_[0] = lw[0]; lineRange_[1] = lw[1];
        info_.maxLineWidth = lw[1];
        return CheckGl("context setup");
    }

    const DeviceInfo& Info() const override { return info_; }

    HLIB::Engine::Core::Result<BufferHandle> CreateVertexBuffer(const void* data, size_t bytes) override {
        if (!data || bytes == 0) return MakeError(ErrorCode::InvalidArgument, "empty vertex buffer");
        GlBuffer b;
        b.size = bytes;
        glGenBuffers(1, &b.id);
        glBindBuffer(GL_ARRAY_BUFFER, b.id);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)bytes, data, GL_STATIC_DRAW);
        if (auto e = CheckGl("glBufferData"); !e.Ok()) { glDeleteBuffers(1, &b.id); return e; }
        HLIB::Engine::Memory::MemoryTracker::Record(HLIB::Engine::Memory::MemTag::Graphics, (int64_t)bytes);
        uint32_t id = nextId_++;
        buffers_[id] = b;
        return BufferHandle{id};
    }

    HLIB::Engine::Core::Result<PipelineHandle> CreatePipeline(const PipelineDesc& d) override {
        if (d.glslesVertex.empty() || d.glslesFragment.empty()) return MakeError(ErrorCode::InvalidArgument, "pipeline needs GLSL ES for both stages");
        GLuint vs = 0, fs = 0;
        std::string log;
        if (!CompileShader(GL_VERTEX_SHADER, d.glslesVertex, vs, log)) return MakeError(ErrorCode::CompileFailed, "GLSL ES vertex shader: " + log);
        if (!CompileShader(GL_FRAGMENT_SHADER, d.glslesFragment, fs, log)) { glDeleteShader(vs); return MakeError(ErrorCode::CompileFailed, "GLSL ES fragment shader: " + log); }
        GLuint prog = glCreateProgram();
        glAttachShader(prog, vs);
        glAttachShader(prog, fs);
        glLinkProgram(prog);
        glDeleteShader(vs);
        glDeleteShader(fs);
        GLint ok = 0;
        glGetProgramiv(prog, GL_LINK_STATUS, &ok);
        if (!ok) {
            char buf[2048] = {};
            glGetProgramInfoLog(prog, sizeof buf, nullptr, buf);
            glDeleteProgram(prog);
            return MakeError(ErrorCode::CompileFailed, std::string("GLSL ES link: ") + buf);
        }
        // HSL convention: the property block is binding 0 (GLSL ES 3.00 cannot say so in the shader)
        GLuint block = glGetUniformBlockIndex(prog, "HProperties");
        if (block != GL_INVALID_INDEX) glUniformBlockBinding(prog, block, 0);
        // HSL convention: texture i samples from unit i + 1 (GLSL ES 3.00 has no layout(binding))
        glUseProgram(prog);
        for (size_t i = 0; i < d.textureNames.size(); ++i) {
            GLint loc = glGetUniformLocation(prog, d.textureNames[i].c_str());
            if (loc >= 0) glUniform1i(loc, (GLint)(i + 1));
        }
        glUseProgram(0);
        GlPipeline p{prog, d.attributes, d.vertexStride, d.uniformBlockSize, d.depthTest, d.textureNames.size(),
                     d.topology == Topology::Lines ? (GLenum)GL_LINES : (GLenum)GL_TRIANGLES, d.depthWrite, d.alphaBlend, d.additive};
        uint32_t id = nextId_++;
        pipelines_[id] = p;
        return PipelineHandle{id};
    }

    HLIB::Engine::Core::Result<RenderTargetHandle> CreateRenderTarget(uint32_t w, uint32_t h) override {
        GLint maxRb = 0;
        glGetIntegerv(GL_MAX_RENDERBUFFER_SIZE, &maxRb);
        if (w == 0 || h == 0 || (GLint)w > maxRb || (GLint)h > maxRb)
            return MakeError(ErrorCode::InvalidArgument, "render target size " + std::to_string(w) + "x" + std::to_string(h) + " is out of range");
        GlTarget t;
        t.width = w;
        t.height = h;
        glGenFramebuffers(1, &t.fbo);
        glGenRenderbuffers(1, &t.color);
        glGenRenderbuffers(1, &t.depth);
        glBindRenderbuffer(GL_RENDERBUFFER, t.color);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples_ > 1 ? (GLsizei)samples_ : 0, GL_RGBA8, (GLsizei)w, (GLsizei)h);
        glBindRenderbuffer(GL_RENDERBUFFER, t.depth);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples_ > 1 ? (GLsizei)samples_ : 0, GL_DEPTH_COMPONENT24, (GLsizei)w, (GLsizei)h);  // 24-bit is core in ES 3.0
        glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, t.color);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, t.depth);
        GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        if (status == GL_FRAMEBUFFER_COMPLETE && samples_ > 1) {
            glGenFramebuffers(1, &t.resolveFbo);
            glGenRenderbuffers(1, &t.resolveColor);
            glBindRenderbuffer(GL_RENDERBUFFER, t.resolveColor);
            glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, (GLsizei)w, (GLsizei)h);
            glBindFramebuffer(GL_FRAMEBUFFER, t.resolveFbo);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, t.resolveColor);
            status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        }
        if (status != GL_FRAMEBUFFER_COMPLETE) {
            DestroyTarget(t);
            return MakeError(ErrorCode::BackendFailure, "framebuffer incomplete (0x" + std::to_string(status) + ")");
        }
        HLIB::Engine::Memory::MemoryTracker::Record(HLIB::Engine::Memory::MemTag::Graphics, (int64_t)w * h * 8);
        uint32_t id = nextId_++;
        targets_[id] = t;
        return RenderTargetHandle{id};
    }

    HLIB::Engine::Core::Result<RenderTargetHandle> CreateSampledTarget(uint32_t w, uint32_t h, Filter filter) override {
        if (w == 0 || h == 0 || w > info_.maxTextureSize || h > info_.maxTextureSize)
            return MakeError(ErrorCode::InvalidArgument, "sampled target size " + std::to_string(w) + "x" + std::to_string(h) + " is out of range");
        GlTarget t;
        t.width = w;
        t.height = h;
        t.sampled = true;
        glGenFramebuffers(1, &t.fbo);
        glGenTextures(1, &t.color);
        glBindTexture(GL_TEXTURE_2D, t.color);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)w, (GLsizei)h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        GLint f = filter == Filter::Nearest ? GL_NEAREST : GL_LINEAR;
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, f);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, f);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_2D, 0);
        glGenRenderbuffers(1, &t.depth);
        glBindRenderbuffer(GL_RENDERBUFFER, t.depth);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, (GLsizei)w, (GLsizei)h);
        glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.color, 0);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, t.depth);
        GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        if (status != GL_FRAMEBUFFER_COMPLETE) {
            DestroyTarget(t);
            return MakeError(ErrorCode::BackendFailure, "sampled framebuffer incomplete (0x" + std::to_string(status) + ")");
        }
        uint32_t texId = nextId_++;
        textures_[texId] = GlTexture{t.color, GL_TEXTURE_2D, 0, true};
        t.colorTex = TextureHandle{texId};
        HLIB::Engine::Memory::MemoryTracker::Record(HLIB::Engine::Memory::MemTag::Graphics, (int64_t)w * h * 8);
        uint32_t id = nextId_++;
        targets_[id] = t;
        return RenderTargetHandle{id};
    }

    TextureHandle TargetTexture(RenderTargetHandle h) override {
        auto it = targets_.find(h.id);
        return it != targets_.end() ? it->second.colorTex : TextureHandle{};
    }

    HLIB::Engine::Core::Result<TextureHandle> CreateTexture2D(const TextureDesc& d, const void* rgba) override {
        if (!rgba || d.width == 0 || d.height == 0 || d.width > info_.maxTextureSize || d.height > info_.maxTextureSize)
            return MakeError(ErrorCode::InvalidArgument, "texture size " + std::to_string(d.width) + "x" + std::to_string(d.height) + " is out of range");
        GlTexture t;
        t.bytes = (size_t)d.width * d.height * 4;
        glGenTextures(1, &t.id);
        glBindTexture(GL_TEXTURE_2D, t.id);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)d.width, (GLsizei)d.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        GLint filter = d.filter == Filter::Nearest ? GL_NEAREST : GL_LINEAR;
        GLint wrap = d.address == AddressMode::Repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE;
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);
        glBindTexture(GL_TEXTURE_2D, 0);
        if (auto e = CheckGl("glTexImage2D"); !e.Ok()) { glDeleteTextures(1, &t.id); return e; }
        HLIB::Engine::Memory::MemoryTracker::Record(HLIB::Engine::Memory::MemTag::Texture, (int64_t)t.bytes);
        uint32_t id = nextId_++;
        textures_[id] = t;
        return TextureHandle{id};
    }

    HLIB::Engine::Core::Result<TextureHandle> CreateTexture3D(const Texture3DDesc& d, const void* rgba) override {
        GLint max3 = 0;
        glGetIntegerv(GL_MAX_3D_TEXTURE_SIZE, &max3);
        if (!rgba || d.width == 0 || d.height == 0 || d.depth == 0 || (GLint)d.width > max3 || (GLint)d.height > max3 || (GLint)d.depth > max3)
            return MakeError(ErrorCode::InvalidArgument, "3D texture size " + std::to_string(d.width) + "x" + std::to_string(d.height) + "x" + std::to_string(d.depth) + " is out of range");
        GlTexture t;
        t.target = GL_TEXTURE_3D;
        t.bytes = (size_t)d.width * d.height * d.depth * 4;
        glGenTextures(1, &t.id);
        glBindTexture(GL_TEXTURE_3D, t.id);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage3D(GL_TEXTURE_3D, 0, GL_RGBA8, (GLsizei)d.width, (GLsizei)d.height, (GLsizei)d.depth, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        GLint filter = d.filter == Filter::Nearest ? GL_NEAREST : GL_LINEAR;
        GLint wrap = d.address == AddressMode::Repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE;
        glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, filter);
        glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, filter);
        glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_S, wrap);
        glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_T, wrap);
        glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, wrap);
        glBindTexture(GL_TEXTURE_3D, 0);
        if (auto e = CheckGl("glTexImage3D"); !e.Ok()) { glDeleteTextures(1, &t.id); return e; }
        HLIB::Engine::Memory::MemoryTracker::Record(HLIB::Engine::Memory::MemTag::Texture, (int64_t)t.bytes);
        uint32_t id = nextId_++;
        textures_[id] = t;
        return TextureHandle{id};
    }

    HLIB::Engine::Core::Error Submit(const Pass& pass) override {
        auto ti = targets_.find(pass.target.id);
        if (ti == targets_.end()) return MakeError(ErrorCode::InvalidArgument, "Submit: unknown render target");
        GlTarget& t = ti->second;
        for (auto& dc : pass.draws) {
            auto pi = pipelines_.find(dc.pipeline.id);
            if (pi == pipelines_.end()) return MakeError(ErrorCode::InvalidArgument, "Submit: unknown pipeline");
            if (!buffers_.count(dc.vertices.id)) return MakeError(ErrorCode::InvalidArgument, "Submit: unknown vertex buffer");
            if (dc.uniforms.size() > pi->second.uniformBlockSize) return MakeError(ErrorCode::InvalidArgument, "Submit: uniform data larger than the pipeline's property block");
            if (dc.textures.size() != pi->second.textureCount) return MakeError(ErrorCode::InvalidArgument, "Submit: the draw does not supply one texture per shader texture");
            for (auto t : dc.textures)
                if (!textures_.count(t.id)) return MakeError(ErrorCode::InvalidArgument, "Submit: unknown texture");
        }
        glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
        glViewport(0, 0, (GLsizei)t.width, (GLsizei)t.height);
        glDisable(GL_CULL_FACE);
        glDisable(GL_BLEND);
        glDepthMask(GL_TRUE);
        glClearColor(pass.clearColor[0], pass.clearColor[1], pass.clearColor[2], pass.clearColor[3]);
        glClearDepthf(1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glBindVertexArray(vao_);
        std::vector<uint8_t> block;
        for (auto& dc : pass.draws) {
            GlPipeline& p = pipelines_[dc.pipeline.id];
            glUseProgram(p.program);
            if (p.depthTest) { glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); }
            else glDisable(GL_DEPTH_TEST);
            glDepthMask(p.depthTest && p.depthWrite ? GL_TRUE : GL_FALSE);
            if (p.alphaBlend) {
                glEnable(GL_BLEND);
                glBlendFuncSeparate(GL_SRC_ALPHA, p.additive ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            } else glDisable(GL_BLEND);
            if (p.uniformBlockSize) {
                block.assign(p.uniformBlockSize, 0);
                std::memcpy(block.data(), dc.uniforms.data(), dc.uniforms.size());
                glBindBuffer(GL_UNIFORM_BUFFER, ubo_);
                glBufferData(GL_UNIFORM_BUFFER, (GLsizeiptr)block.size(), block.data(), GL_STREAM_DRAW);
                glBindBufferBase(GL_UNIFORM_BUFFER, 0, ubo_);
            }
            for (size_t i = 0; i < dc.textures.size(); ++i) {
                glActiveTexture(GL_TEXTURE0 + 1 + (GLenum)i);
                const GlTexture& tex = textures_[dc.textures[i].id];
                glBindTexture(tex.target, tex.id);
            }
            glBindBuffer(GL_ARRAY_BUFFER, buffers_[dc.vertices.id].id);
            for (GLuint i = 0; i < 16; ++i) glDisableVertexAttribArray(i);
            for (auto& a : p.attributes) {
                glEnableVertexAttribArray(a.location);
                glVertexAttribPointer(a.location, (GLint)a.components, GL_FLOAT, GL_FALSE, (GLsizei)p.stride, reinterpret_cast<const void*>((uintptr_t)a.offset));
            }
            if (p.mode == GL_LINES) glLineWidth(std::clamp(dc.lineWidth, lineRange_[0], lineRange_[1]));
            if (dc.instanceCount > 1) glDrawArraysInstanced(p.mode, (GLint)dc.firstVertex, (GLsizei)dc.vertexCount, (GLsizei)dc.instanceCount);
            else glDrawArrays(p.mode, (GLint)dc.firstVertex, (GLsizei)dc.vertexCount);
        }
        glDepthMask(GL_TRUE);
        if (t.resolveFbo) {  // MSAA: resolve into the single-sample framebuffer that ReadPixels reads
            glBindFramebuffer(GL_READ_FRAMEBUFFER, t.fbo);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, t.resolveFbo);
            glBlitFramebuffer(0, 0, (GLint)t.width, (GLint)t.height, 0, 0, (GLint)t.width, (GLint)t.height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        }
        if (auto e = CheckGl("Submit"); !e.Ok()) return e;
        t.rendered = true;
        return {};
    }

    HLIB::Engine::Core::Result<std::vector<uint8_t>> ReadPixels(RenderTargetHandle h) override {
        auto ti = targets_.find(h.id);
        if (ti == targets_.end()) return MakeError(ErrorCode::InvalidArgument, "ReadPixels: unknown render target");
        std::vector<uint8_t> px((size_t)ti->second.width * ti->second.height * 4);
        if (auto e = ReadPixelsInto(h, px.data(), px.size()); !e.Ok()) return e;
        return px;
    }

    HLIB::Engine::Core::Error ReadPixelsInto(RenderTargetHandle h, uint8_t* px, size_t size) override {
        auto ti = targets_.find(h.id);
        if (ti == targets_.end()) return MakeError(ErrorCode::InvalidArgument, "ReadPixels: unknown render target");
        GlTarget& t = ti->second;
        if (!t.rendered) return MakeError(ErrorCode::InvalidArgument, "ReadPixels: nothing has been rendered to this target");
        if (!px || size < (size_t)t.width * t.height * 4) return MakeError(ErrorCode::InvalidArgument, "ReadPixelsInto: destination too small");
        glBindFramebuffer(GL_FRAMEBUFFER, t.resolveFbo ? t.resolveFbo : t.fbo);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, (GLsizei)t.width, (GLsizei)t.height, GL_RGBA, GL_UNSIGNED_BYTE, px);
        if (auto e = CheckGl("glReadPixels"); !e.Ok()) return e;
        // GL's first row is the bottom one: flip so every backend returns top row first
        size_t row = (size_t)t.width * 4;
        std::vector<uint8_t> tmp(row);
        for (uint32_t y = 0; y < t.height / 2; ++y) {
            uint8_t* a = px + y * row;
            uint8_t* b = px + (t.height - 1 - y) * row;
            std::memcpy(tmp.data(), a, row);
            std::memcpy(a, b, row);
            std::memcpy(b, tmp.data(), row);
        }
        return {};
    }

    void Destroy(BufferHandle h) override {
        if (auto it = buffers_.find(h.id); it != buffers_.end()) {
            glDeleteBuffers(1, &it->second.id);
            HLIB::Engine::Memory::MemoryTracker::Record(HLIB::Engine::Memory::MemTag::Graphics, -(int64_t)it->second.size);
            buffers_.erase(it);
        }
    }
    void Destroy(PipelineHandle h) override {
        if (auto it = pipelines_.find(h.id); it != pipelines_.end()) {
            glDeleteProgram(it->second.program);
            pipelines_.erase(it);
        }
    }
    void Destroy(TextureHandle h) override {
        if (auto it = textures_.find(h.id); it != textures_.end()) {
            if (!it->second.borrowed) {
                glDeleteTextures(1, &it->second.id);
                HLIB::Engine::Memory::MemoryTracker::Record(HLIB::Engine::Memory::MemTag::Texture, -(int64_t)it->second.bytes);
            }
            textures_.erase(it);
        }
    }
    void Destroy(RenderTargetHandle h) override {
        if (auto it = targets_.find(h.id); it != targets_.end()) {
            if (it->second.colorTex) textures_.erase(it->second.colorTex.id);
            HLIB::Engine::Memory::MemoryTracker::Record(HLIB::Engine::Memory::MemTag::Graphics, -(int64_t)it->second.width * it->second.height * 8);
            DestroyTarget(it->second);
            targets_.erase(it);
        }
    }

private:
    EGLDisplay display_ = EGL_NO_DISPLAY;
    EGLContext context_ = EGL_NO_CONTEXT;
    EGLSurface surface_ = EGL_NO_SURFACE;
    GLuint vao_ = 0, ubo_ = 0;
    uint32_t samples_ = 1;
    float lineRange_[2] = {1, 1};
    DeviceInfo info_;
    uint32_t nextId_ = 1;
    std::map<uint32_t, GlBuffer> buffers_;
    std::map<uint32_t, GlPipeline> pipelines_;
    std::map<uint32_t, GlTarget> targets_;
    std::map<uint32_t, GlTexture> textures_;

    static std::string Str(const GLubyte* s) { return s ? reinterpret_cast<const char*>(s) : ""; }

    static HLIB::Engine::Core::Error CheckGl(const char* what) {
        GLenum e = glGetError();
        if (e == GL_NO_ERROR) return {};
        GLenum next;
        while ((next = glGetError()) != GL_NO_ERROR) {}  // drain
        return MakeError(e == GL_OUT_OF_MEMORY ? ErrorCode::OutOfMemory : ErrorCode::BackendFailure, std::string(what) + ": GL error 0x" + std::to_string(e));
    }

    static bool CompileShader(GLenum type, const std::string& src, GLuint& out, std::string& log) {
        out = glCreateShader(type);
        const char* s = src.c_str();
        glShaderSource(out, 1, &s, nullptr);
        glCompileShader(out);
        GLint ok = 0;
        glGetShaderiv(out, GL_COMPILE_STATUS, &ok);
        if (ok) return true;
        char buf[2048] = {};
        glGetShaderInfoLog(out, sizeof buf, nullptr, buf);
        log = buf;
        glDeleteShader(out);
        out = 0;
        return false;
    }

    static void DestroyTarget(GlTarget& t) {
        if (t.fbo) glDeleteFramebuffers(1, &t.fbo);
        if (t.color) {
            if (t.sampled) glDeleteTextures(1, &t.color);
            else glDeleteRenderbuffers(1, &t.color);
        }
        if (t.depth) glDeleteRenderbuffers(1, &t.depth);
        if (t.resolveFbo) glDeleteFramebuffers(1, &t.resolveFbo);
        if (t.resolveColor) glDeleteRenderbuffers(1, &t.resolveColor);
        t = {};
    }

    void Shutdown() {
        if (display_ == EGL_NO_DISPLAY) return;
        if (context_ != EGL_NO_CONTEXT) {
            eglMakeCurrent(display_, surface_, surface_, context_);
            for (auto& [id, b] : buffers_) { glDeleteBuffers(1, &b.id); HLIB::Engine::Memory::MemoryTracker::Record(HLIB::Engine::Memory::MemTag::Graphics, -(int64_t)b.size); }
            for (auto& [id, p] : pipelines_) glDeleteProgram(p.program);
            for (auto& [id, t] : textures_) if (!t.borrowed) { glDeleteTextures(1, &t.id); HLIB::Engine::Memory::MemoryTracker::Record(HLIB::Engine::Memory::MemTag::Texture, -(int64_t)t.bytes); }
            for (auto& [id, t] : targets_) { HLIB::Engine::Memory::MemoryTracker::Record(HLIB::Engine::Memory::MemTag::Graphics, -(int64_t)t.width * t.height * 8); DestroyTarget(t); }
            if (ubo_) glDeleteBuffers(1, &ubo_);
            if (vao_) glDeleteVertexArrays(1, &vao_);
            eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            eglDestroyContext(display_, context_);
        }
        if (surface_ != EGL_NO_SURFACE) eglDestroySurface(display_, surface_);
        eglTerminate(display_);
        display_ = EGL_NO_DISPLAY;
    }
};

}  // namespace

HLIB::Engine::Core::Result<std::unique_ptr<Device>> CreateGlesDevice(const DeviceOptions& opt) {
    auto dev = std::make_unique<GlesDevice>();
    if (auto e = dev->Init(opt); !e.Ok()) return e;
    return std::unique_ptr<Device>(std::move(dev));
}

}  // namespace HLIB::Engine::RHI
