// ══════════════════════════════════════════════════════════════════════════════
//  MyEngineShaderc — .shader dosyasını derleyip denetler
//
//      MyEngineShaderc dosya.shader            hata yoksa parametreleri listeler
//      MyEngineShaderc dosya.shader --glsl450  üretilen GLSL 450 (Vulkan) metni
//      MyEngineShaderc dosya.shader --glsl330  OpenGL için çevrilmiş metin
//      MyEngineShaderc dosya.shader --msl      Metal için çevrilmiş metin
//      MyEngineShaderc dosya.shader --spirv x  SPIR-V ikilisini x dosyasına yazar
//
//  Çıkış kodu: 0 = derlendi, 1 = hata (satır numarasıyla yazılır).
// ══════════════════════════════════════════════════════════════════════════════
#include "Renderer/ShaderCompiler.h"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

namespace {

const char* typeName(ShaderParamType t) {
    switch (t) {
    case ShaderParamType::Vec2: return "vec2";
    case ShaderParamType::Vec3: return "vec3";
    case ShaderParamType::Vec4: return "vec4";
    case ShaderParamType::Int: return "int";
    case ShaderParamType::Bool: return "bool";
    case ShaderParamType::Sampler: return "sampler2D";
    default: return "float";
    }
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "kullanım: %s dosya.shader [--glsl450|--glsl330|--msl]\n", argv[0]);
        return 2;
    }
    std::ifstream file(argv[1], std::ios::binary);
    if (!file) {
        std::fprintf(stderr, "%s: açılamadı\n", argv[1]);
        return 1;
    }
    std::stringstream ss;
    ss << file.rdbuf();
    const char* mode = argc > 2 ? argv[2] : "";

    RenderBackend backend = RenderBackend::Vulkan;
    if (std::strcmp(mode, "--glsl330") == 0) backend = RenderBackend::OpenGL;
    if (std::strcmp(mode, "--msl") == 0) backend = RenderBackend::Metal;

    CompiledShader shader;
    std::string error;
    if (!ShaderCompiler::compile(ss.str(), backend, shader, error)) {
        std::fprintf(stderr, "%s:\n%s\n", argv[1], error.c_str());
        return 1;
    }
    if (std::strcmp(mode, "--spirv") == 0) {
        if (argc < 4) {
            std::fprintf(stderr, "--spirv için çıkış dosyası gerekli\n");
            return 2;
        }
        std::ofstream spv(argv[3], std::ios::binary);
        spv.write(reinterpret_cast<const char*>(shader.spirv.data()),
                  static_cast<std::streamsize>(shader.spirv.size() * sizeof(std::uint32_t)));
        return spv ? 0 : 1;
    }
    if (std::strcmp(mode, "--glsl450") == 0) {
        std::fputs(shader.info.glsl.c_str(), stdout);
    } else if (backend == RenderBackend::OpenGL) {
        std::fputs(shader.glsl330.c_str(), stdout);
    } else if (backend == RenderBackend::Metal) {
        std::fputs(shader.msl.c_str(), stdout);
    } else {
        std::printf("%s: derlendi (%zu SPIR-V sözcüğü)\n", argv[1], shader.spirv.size());
        for (const ShaderParam& p : shader.info.params) {
            std::printf("  %-10s %-16s yuva %2d  varsayılan (%g, %g, %g, %g)\n", typeName(p.type),
                        p.name.c_str(), p.slot, p.defaultValue.x, p.defaultValue.y,
                        p.defaultValue.z, p.defaultValue.w);
        }
    }
    return 0;
}
