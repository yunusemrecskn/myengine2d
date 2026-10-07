#pragma once
#include <cstdint>
#include <string>
#include <vector>

// GLSL 450 fragment / köşe shader'ı → SPIR-V (glslang). ShaderCompiler'ın iç parçası;
// ayrı çeviri birimidir çünkü glslang'ın ve SPIRV-Cross'un spirv.hpp başlıkları
// aynı koruma adını kullanır ve birlikte derlenemez.
namespace ShaderSpirv {
// Hata: "satır N: açıklama" satırları (#line ile kullanıcı dosyasının satırları).
bool compileFragment(const std::string& glsl, std::vector<std::uint32_t>& spirv,
                     std::string& error);
bool compileVertex(const std::string& glsl, std::vector<std::uint32_t>& spirv,
                   std::string& error);
}  // namespace ShaderSpirv
