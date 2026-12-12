// RHI backend conformance (Rule 10): one HSL shader, rendered through every backend that can start on this machine,
// must give the same image. Also exercises HAPI (shader load, mesh, material by property name, screenshot).
#include "Check.hpp"
#include "HLIB/Engine/API/API.hpp"
#include "HLIB/Engine/RHI/RHI.hpp"
#include "HLIB/Engine/Shaders/Shaders.hpp"

#include <cstdlib>
#include <fstream>
#include <sstream>

using namespace HLIB::Engine::API;
using HLIB::Engine::Application::Application;
using HLIB::Engine::Application::ApplicationDesc;
namespace RHI = HLIB::Engine::RHI;
namespace Shaders = HLIB::Engine::Shaders;

constexpr uint32_t W = 64, H = 64;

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

struct Px { int r, g, b, a; };
static Px At(const std::vector<uint8_t>& img, uint32_t x, uint32_t y) {
    const uint8_t* p = &img[(y * W + x) * 4];
    return {p[0], p[1], p[2], p[3]};
}
static bool Near(Px p, Px q, int tol = 3) {
    return std::abs(p.r - q.r) <= tol && std::abs(p.g - q.g) <= tol && std::abs(p.b - q.b) <= tol && std::abs(p.a - q.a) <= tol;
}

// Renders the conformance scene; returns an empty image when the backend cannot start here.
static std::vector<uint8_t> RenderWith(GraphicsBackend backend, std::string& deviceName) {
    ApplicationDesc desc;
    desc.name = "RHI conformance";
    desc.graphicsBackend = backend;
    desc.width = W;
    desc.height = H;
    desc.headless = true;
    desc.clearColor = {0, 0, 1, 1};
    Application app(desc);
    if (auto e = app.Initialize(); !e.Ok()) {
        std::printf("  %s: not available here (%s) - skipped\n", ToString(backend), e.ToString().c_str());
        return {};
    }
    deviceName = app.DeviceName();
    CHECK(app.ActiveBackend() == backend);

    auto shader = app.LoadShader(ReadFile(ShaderDir() + "/Triangle.hsl"), {}, "Triangle.hsl");
    if (!shader) std::printf("%s\n", shader.Err().ToString().c_str());
    CHECK(shader.Ok());
    if (!shader) return {};
    // lower-left half of the screen in HSL clip space (+Y up): position xy, colour rgb
    auto mesh = app.CreateMesh(*shader, {-1, -1, 1, 0, 0,   1, -1, 1, 0, 0,   -1, 1, 1, 0, 0});
    CHECK(mesh.Ok());
    CHECK(!app.CreateMesh(*shader, {1, 2, 3}).Ok());  // not a whole vertex
    auto mat = app.CreateMaterial(*shader);
    CHECK(mat.Ok());
    CHECK(mat->SetVector("Tint", {0.5f, 1, 1, 1}));
    CHECK(mat->SetFloat("Brightness", 1.0f));
    CHECK(!mat->SetFloat("NoSuchProperty", 1.0f));

    CHECK(!app.Screenshot().Ok());  // nothing rendered yet
    app.BeginFrame();
    app.Draw(*mesh, *mat);
    app.Render();
    app.EndFrame();
    CHECK(app.Stats().frameIndex == 1 && app.Stats().drawCalls == 1);
    auto img = app.Screenshot();
    CHECK(img.Ok());
    if (!img) return {};
    CHECK(img->size() == W * H * 4);
    return img.Value();
}

// Full-screen quad sampling a 2x2 nearest-filtered texture: red green / blue white (row 0 = v 0 = top of the screen)
static std::vector<uint8_t> RenderTextured(GraphicsBackend backend) {
    ApplicationDesc desc;
    desc.graphicsBackend = backend;
    desc.width = W;
    desc.height = H;
    desc.headless = true;
    Application app(desc);
    if (!app.Initialize().Ok()) return {};
    auto shader = app.LoadShader(R"(shader Textured {
        properties { texture2D Albedo; color Tint = float4(1.0); }
        attributes { float2 position; float2 uv; }
        varyings { float2 uv; }
        vertex { vary.uv = attr.uv; return float4(attr.position, 0.0, 1.0); }
        fragment { return sample(Albedo, vary.uv) * Tint; }
    })");
    if (!shader) std::printf("%s\n", shader.Err().ToString().c_str());
    CHECK(shader.Ok());
    if (!shader) return {};
    auto mesh = app.CreateMesh(*shader, {-1, -1, 0, 1,   1, -1, 1, 1,   1, 1, 1, 0,
                                         -1, -1, 0, 1,   1, 1, 1, 0,   -1, 1, 0, 0});
    auto tex = app.CreateTexture(2, 2, {255, 0, 0, 255,  0, 255, 0, 255,  0, 0, 255, 255,  255, 255, 255, 255}, {false, false});
    CHECK(tex.Ok());
    CHECK(!app.CreateTexture(2, 2, {1, 2, 3}).Ok());  // wrong size
    auto mat = app.CreateMaterial(*shader);
    CHECK(mesh.Ok() && mat.Ok());
    if (!mesh || !tex || !mat) return {};
    // a material whose texture is not set is not drawn
    app.BeginFrame();
    app.Draw(*mesh, *mat);
    app.Render();
    app.EndFrame();
    CHECK(app.Stats().drawCalls == 0);
    CHECK(mat->SetTexture("Albedo", *tex));
    CHECK(!mat->SetTexture("Nope", *tex));
    app.BeginFrame();
    app.Draw(*mesh, *mat);
    app.Render();
    app.EndFrame();
    CHECK(app.Stats().drawCalls == 1);
    auto img = app.Screenshot();
    return img ? img.Value() : std::vector<uint8_t>{};
}

int main() {
    std::vector<std::pair<GraphicsBackend, std::vector<uint8_t>>> results;
    for (GraphicsBackend b : {GraphicsBackend::Vulkan, GraphicsBackend::OpenGLES}) {
        std::string dev;
        auto img = RenderWith(b, dev);
        if (img.empty()) continue;
        std::printf("  %s on %s\n", ToString(b), dev.c_str());
        // bottom-left is inside the triangle: red 1.0 * Tint.r 0.5; top-right shows the blue clear colour
        Px inside = At(img, 8, H - 8), outside = At(img, W - 8, 8);
        std::printf("    inside  = %d %d %d %d\n    outside = %d %d %d %d\n", inside.r, inside.g, inside.b, inside.a, outside.r, outside.g, outside.b, outside.a);
        CHECK(Near(inside, {128, 0, 0, 255}));
        CHECK(Near(outside, {0, 0, 255, 255}));
        results.emplace_back(b, std::move(img));
    }
    CHECK(!results.empty());  // at least one backend must work on a supported machine

    // cross-backend: identical apart from rasterisation differences on the diagonal edge
    if (results.size() == 2) {
        int differing = 0;
        for (uint32_t y = 0; y < H; ++y)
            for (uint32_t x = 0; x < W; ++x)
                if (!Near(At(results[0].second, x, y), At(results[1].second, x, y))) ++differing;
        std::printf("  Vulkan vs OpenGL ES: %d of %u pixels differ\n", differing, W * H);
        CHECK(differing <= (int)W);  // at most one edge pixel per row
    }

    // textures: corners show the matching texels on every backend, and the backends agree
    std::vector<std::vector<uint8_t>> textured;
    for (GraphicsBackend b : {GraphicsBackend::Vulkan, GraphicsBackend::OpenGLES}) {
        auto img = RenderTextured(b);
        if (img.empty()) continue;
        Px tl = At(img, 4, 4), tr = At(img, W - 4, 4), bl = At(img, 4, H - 4), br = At(img, W - 4, H - 4);
        std::printf("  %s texture corners: TL %d,%d,%d TR %d,%d,%d BL %d,%d,%d BR %d,%d,%d\n", ToString(b), tl.r, tl.g, tl.b, tr.r, tr.g, tr.b, bl.r, bl.g, bl.b, br.r, br.g, br.b);
        CHECK(Near(tl, {255, 0, 0, 255}) && Near(tr, {0, 255, 0, 255}) && Near(bl, {0, 0, 255, 255}) && Near(br, {255, 255, 255, 255}));
        textured.push_back(std::move(img));
    }
    if (textured.size() == 2) CHECK(textured[0] == textured[1]);

    // 3D textures: sample slice z=0 (red) on the left half and z=1 (green) on the right half on every backend
    std::vector<std::vector<uint8_t>> vol;
    for (RHI::Backend b : {RHI::Backend::Vulkan, RHI::Backend::OpenGLES}) {
        auto dev = RHI::CreateDevice(b);
        if (!dev) continue;
        Shaders::CompileOptions co;
        co.spirv = b == RHI::Backend::Vulkan;
        auto cs = Shaders::Compile(R"(shader Vol {
            properties { texture3D Volume; }
            attributes { float2 position; }
            varyings { float2 uv; }
            vertex { vary.uv = attr.position * 0.5 + 0.5; return float4(attr.position, 0.0, 1.0); }
            fragment { return sample(Volume, float3(0.5, 0.5, vary.uv.x)); }
        })", co);
        CHECK(cs.ok);
        if (!cs.ok) continue;
        RHI::PipelineDesc pd;
        pd.spirvVertex = cs.spirvVertex; pd.spirvFragment = cs.spirvFragment;
        pd.glslesVertex = cs.glslVertex; pd.glslesFragment = cs.glslFragment;
        pd.attributes = {{0, 2, 0}}; pd.vertexStride = 8;
        pd.textureNames = {"p_Volume"};
        auto pipe = (*dev)->CreatePipeline(pd);
        float tri[6] = {-1, -1, 3, -1, -1, 3};
        auto vb = (*dev)->CreateVertexBuffer(tri, sizeof tri);
        auto rt = (*dev)->CreateRenderTarget(W, H);
        // 1x1x2 volume: slice 0 = red, slice 1 = green
        uint8_t vox[8] = {255, 0, 0, 255,  0, 255, 0, 255};
        auto tex = (*dev)->CreateTexture3D({1, 1, 2, RHI::Filter::Nearest, RHI::AddressMode::ClampToEdge}, vox);
        CHECK(pipe.Ok() && vb.Ok() && rt.Ok() && tex.Ok());
        if (!pipe || !vb || !rt || !tex) continue;
        RHI::Pass pass{*rt, {0, 0, 0, 1}, {}};
        RHI::DrawCall dc;
        dc.pipeline = *pipe; dc.vertices = *vb; dc.vertexCount = 3; dc.textures = {*tex};
        pass.draws.push_back(dc);
        CHECK((*dev)->Submit(pass).Ok());
        auto img = (*dev)->ReadPixels(*rt);
        CHECK(img.Ok());
        if (!img) continue;
        Px left = At(*img, 4, H / 2), right = At(*img, W - 4, H / 2);
        std::printf("  %s 3D texture: left %d,%d,%d right %d,%d,%d\n", RHI::ToString(b), left.r, left.g, left.b, right.r, right.g, right.b);
        CHECK(Near(left, {255, 0, 0, 255}) && Near(right, {0, 255, 0, 255}));
        vol.push_back(std::move(img.Value()));
    }
    if (vol.size() == 2) CHECK(vol[0] == vol[1]);

    // Sampled render target (render-to-texture): pass 1 draws solid green into a sampled target, pass 2 samples it
    std::vector<std::vector<uint8_t>> rtt;
    for (RHI::Backend b : {RHI::Backend::Vulkan, RHI::Backend::OpenGLES}) {
        RHI::DeviceOptions opt;
        opt.msaaSamples = 4;  // also verifies single-sample sampled target works alongside 4x MSAA main target
        auto dev = RHI::CreateDevice(b, opt);
        if (!dev) continue;
        Shaders::CompileOptions co;
        co.spirv = b == RHI::Backend::Vulkan;
        auto csW = Shaders::Compile(R"(shader WriteGreen {
            attributes { float2 position; }
            vertex { return float4(attr.position, 0.0, 1.0); }
            fragment { return float4(0.0, 1.0, 0.25, 1.0); }
        })", co);
        auto csR = Shaders::Compile(R"(shader ReadTex {
            properties { texture2D Src; }
            attributes { float2 position; }
            varyings { float2 uv; }
            vertex { vary.uv = attr.position * 0.5 + 0.5; return float4(attr.position, 0.0, 1.0); }
            fragment { return sample(Src, vary.uv); }
        })", co);
        CHECK(csW.ok && csR.ok);
        if (!csW.ok || !csR.ok) continue;
        RHI::PipelineDesc pdW;
        pdW.spirvVertex = csW.spirvVertex; pdW.spirvFragment = csW.spirvFragment;
        pdW.glslesVertex = csW.glslVertex; pdW.glslesFragment = csW.glslFragment;
        pdW.attributes = {{0, 2, 0}}; pdW.vertexStride = 8; pdW.sampledTarget = true;
        RHI::PipelineDesc pdR;
        pdR.spirvVertex = csR.spirvVertex; pdR.spirvFragment = csR.spirvFragment;
        pdR.glslesVertex = csR.glslVertex; pdR.glslesFragment = csR.glslFragment;
        pdR.attributes = {{0, 2, 0}}; pdR.vertexStride = 8; pdR.textureNames = {"p_Src"};
        auto pW = (*dev)->CreatePipeline(pdW), pR = (*dev)->CreatePipeline(pdR);
        float tri[6] = {-1, -1, 3, -1, -1, 3};
        auto vb = (*dev)->CreateVertexBuffer(tri, sizeof tri);
        auto off = (*dev)->CreateSampledTarget(32, 32, RHI::Filter::Nearest);
        auto mainRt = (*dev)->CreateRenderTarget(W, H);
        CHECK(pW.Ok() && pR.Ok() && vb.Ok() && off.Ok() && mainRt.Ok());
        if (!pW || !pR || !vb || !off || !mainRt) continue;
        RHI::Pass pass1{*off, {0, 0, 0, 1}, {}};
        RHI::DrawCall d1; d1.pipeline = *pW; d1.vertices = *vb; d1.vertexCount = 3;
        pass1.draws.push_back(d1);
        CHECK((*dev)->Submit(pass1).Ok());
        RHI::Pass pass2{*mainRt, {0, 0, 0, 1}, {}};
        RHI::DrawCall d2; d2.pipeline = *pR; d2.vertices = *vb; d2.vertexCount = 3; d2.textures = {(*dev)->TargetTexture(*off)};
        pass2.draws.push_back(d2);
        CHECK((*dev)->Submit(pass2).Ok());
        auto img = (*dev)->ReadPixels(*mainRt);
        CHECK(img.Ok());
        if (!img) continue;
        Px c = At(*img, W / 2, H / 2);
        std::printf("  %s sampled target: center %d,%d,%d\n", RHI::ToString(b), c.r, c.g, c.b);
        CHECK(Near(c, {0, 255, 64, 255}));
        rtt.push_back(std::move(img.Value()));
    }
    if (rtt.size() == 2) CHECK(rtt[0] == rtt[1]);

    // front_facing(): a counter-clockwise triangle (HSL clip space, +Y up) is front-facing on every backend
    for (GraphicsBackend b : {GraphicsBackend::Vulkan, GraphicsBackend::OpenGLES}) {
        ApplicationDesc d;
        d.graphicsBackend = b;
        d.width = d.height = 16;
        d.headless = true;
        Application app(d);
        if (!app.Initialize().Ok()) continue;
        auto sh = app.LoadShader(R"(shader Facing {
            attributes { float2 position; }
            vertex { return float4(attr.position, 0.0, 1.0); }
            fragment { if (front_facing()) { return float4(0.0, 1.0, 0.0, 1.0); } return float4(1.0, 0.0, 0.0, 1.0); }
        })");
        CHECK(sh.Ok());
        if (!sh) continue;
        auto ccw = app.CreateMesh(*sh, {-1, -1, 3, -1, -1, 3});  // counter-clockwise, covers the screen
        auto mat = app.CreateMaterial(*sh);
        app.BeginFrame();
        app.Draw(*ccw, *mat);
        app.Render();
        app.EndFrame();
        auto img = app.Screenshot();
        Px c = img ? Px{(*img)[0], (*img)[1], (*img)[2], (*img)[3]} : Px{0, 0, 0, 0};
        std::printf("  %s: counter-clockwise triangle is %s\n", ToString(b), c.g > 200 ? "front-facing" : "BACK-facing");
        CHECK(c.g > 200 && c.r < 50);
    }

    // MSAA 4x: the triangle's diagonal edge is blended, its interior is not, and the backends agree
    std::vector<std::vector<uint8_t>> msaa;
    for (GraphicsBackend b : {GraphicsBackend::Vulkan, GraphicsBackend::OpenGLES}) {
        ApplicationDesc d;
        d.graphicsBackend = b;
        d.width = d.height = W;
        d.headless = true;
        d.msaaSamples = 4;
        d.clearColor = {0, 0, 1, 1};
        Application app(d);
        if (!app.Initialize().Ok()) continue;
        auto sh = app.LoadShader(ReadFile(ShaderDir() + "/Triangle.hsl"));
        auto mesh = sh ? app.CreateMesh(*sh, {-1, -1, 1, 0, 0,   1, -1, 1, 0, 0,   -1, 1, 1, 0, 0}) : HLIB::Engine::Core::Result<MeshHandle>(HLIB::Engine::Core::MakeError(HLIB::Engine::Core::ErrorCode::InvalidArgument, "no shader"));
        auto mat = sh ? app.CreateMaterial(*sh) : HLIB::Engine::Core::Result<Material>(HLIB::Engine::Core::MakeError(HLIB::Engine::Core::ErrorCode::InvalidArgument, "no shader"));
        CHECK(mesh.Ok() && mat.Ok());
        if (!mesh || !mat) continue;
        app.BeginFrame();
        app.Draw(*mesh, *mat);
        app.Render();
        app.EndFrame();
        auto img = app.Screenshot();
        CHECK(img.Ok());
        if (!img) continue;
        int blended = 0;
        for (uint32_t y = 0; y < H; ++y)
            for (uint32_t x = 0; x < W; ++x) {
                Px p = At(*img, x, y);
                if (p.r > 20 && p.r < 235 && p.b > 20 && p.b < 235) ++blended;  // a mix of red and the blue clear colour
            }
        std::printf("  %s MSAA 4x: %d blended edge pixels\n", ToString(b), blended);
        CHECK(blended >= (int)W / 2);                        // the edge is anti-aliased
        CHECK(Near(At(*img, 8, H - 8), {255, 0, 0, 255}));   // interior untouched
        msaa.push_back(std::move(img.Value()));
    }
    if (msaa.size() == 2) {
        int differing = 0;
        for (uint32_t y = 0; y < H; ++y)
            for (uint32_t x = 0; x < W; ++x)
                if (!Near(At(msaa[0], x, y), At(msaa[1], x, y), 40)) ++differing;  // sample patterns differ slightly per driver
        std::printf("  MSAA Vulkan vs OpenGL ES: %d of %u pixels differ by more than 40\n", differing, W * H);
        CHECK(differing <= (int)W / 4);
    }

    // Automatic selection picks a working backend
    {
        ApplicationDesc d;
        d.headless = true;
        d.width = d.height = 16;
        Application app(d);
        CHECK(app.Initialize().Ok());
        CHECK(app.ActiveBackend() != GraphicsBackend::Automatic);
        std::printf("  Automatic selected %s\n", ToString(app.ActiveBackend()));
    }
    // HSL errors surface as CompileFailed with diagnostics
    {
        ApplicationDesc d;
        d.headless = true;
        d.width = d.height = 16;
        Application app(d);
        if (app.Initialize().Ok()) {
            auto s = app.LoadShader("shader X { vertex { return 1; } fragment { return float4(0.0); } }");
            CHECK(!s.Ok() && s.Err().code == HLIB::Engine::Core::ErrorCode::CompileFailed);
        }
    }
    return Checks::Exit();
}
