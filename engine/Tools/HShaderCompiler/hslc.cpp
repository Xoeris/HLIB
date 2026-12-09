// hslc - HSL command-line compiler (HShaderCompiler, ARCHITECTURE §33 Tools/).
//   hslc shader.hsl [-o out_prefix] [-D NAME]... [--profile basic|standard|advanced] [--print glsles|glsl450|reflection]
// Writes <prefix>.vert.spv, .frag.spv, .vert.glsles, .frag.glsles and .reflect.json. Exit code 1 on errors.
#include "HLIB/Engine/Shaders/Shaders.hpp"

#include <cstdio>
#include <fstream>
#include <iostream>
#include <sstream>

static bool WriteFile(const std::string& path, const void* data, size_t size) {
    std::ofstream f(path, std::ios::binary);
    f.write(static_cast<const char*>(data), (std::streamsize)size);
    return (bool)f;
}

int main(int argc, char** argv) {
    std::string input, prefix, print;
    HLIB::Engine::Shaders::CompileOptions opt;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> std::string { if (i + 1 >= argc) { std::cerr << "hslc: " << a << " needs a value\n"; std::exit(2); } return argv[++i]; };
        if (a == "-o") prefix = next();
        else if (a == "-D") opt.defines.push_back(next());
        else if (a.rfind("-D", 0) == 0) opt.defines.push_back(a.substr(2));
        else if (a == "--profile") {
            std::string p = next();
            if (p == "basic") opt.profile = HLIB::Engine::Shaders::Profile::Basic;
            else if (p == "standard") opt.profile = HLIB::Engine::Shaders::Profile::Standard;
            else if (p == "advanced") opt.profile = HLIB::Engine::Shaders::Profile::Advanced;
            else { std::cerr << "hslc: unknown profile " << p << "\n"; return 2; }
        } else if (a == "--print") print = next();
        else if (a == "-h" || a == "--help") {
            std::cout << "usage: hslc shader.hsl [-o prefix] [-D NAME]... [--profile basic|standard|advanced] [--print glsles|glsl450|reflection]\n";
            return 0;
        } else if (input.empty()) input = a;
        else { std::cerr << "hslc: unexpected argument " << a << "\n"; return 2; }
    }
    if (input.empty()) { std::cerr << "hslc: no input file (try --help)\n"; return 2; }
    std::ifstream f(input, std::ios::binary);
    if (!f) { std::cerr << "hslc: cannot read " << input << "\n"; return 2; }
    std::stringstream ss;
    ss << f.rdbuf();
    opt.fileName = input;

    HLIB::Engine::Shaders::CompiledShader r = HLIB::Engine::Shaders::Compile(ss.str(), opt);
    std::cerr << r.DiagnosticsText();
    if (!r.ok) return 1;
    if (print == "glsles") std::cout << r.glslVertex << "\n" << r.glslFragment;
    else if (print == "glsl450") std::cout << r.glsl450Vertex << "\n" << r.glsl450Fragment;
    else if (print == "reflection") std::cout << r.reflection.ToJson();
    if (prefix.empty()) return 0;
    bool ok = WriteFile(prefix + ".vert.spv", r.spirvVertex.data(), r.spirvVertex.size() * 4) &&
              WriteFile(prefix + ".frag.spv", r.spirvFragment.data(), r.spirvFragment.size() * 4) &&
              WriteFile(prefix + ".vert.glsles", r.glslVertex.data(), r.glslVertex.size()) &&
              WriteFile(prefix + ".frag.glsles", r.glslFragment.data(), r.glslFragment.size());
    std::string json = r.reflection.ToJson();
    ok = ok && WriteFile(prefix + ".reflect.json", json.data(), json.size());
    if (!ok) { std::cerr << "hslc: cannot write output files with prefix " << prefix << "\n"; return 2; }
    return 0;
}
