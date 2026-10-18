#include "Renderer/ShaderSpirv.h"

#if MYENGINE_HAS_SHADER_COMPILER
#include <glslang/Public/ResourceLimits.h>
#include <glslang/Public/ShaderLang.h>
#include <glslang/SPIRV/GlslangToSpv.h>
#include <mutex>
#include <regex>
#include <sstream>

namespace {

std::string trim(const std::string& s) {
    const size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return {};
    return s.substr(b, s.find_last_not_of(" \t\r\n") - b + 1);
}

// glslang günlüğü: "ERROR: 0:12: 'x' : undeclared identifier" → "satır 12: ..."
std::string formatLog(const std::string& log) {
    std::string out;
    std::istringstream lines(log);
    static const std::regex re("^ERROR: \\d+:(\\d+): (.*)$");
    for (std::string line; std::getline(lines, line);) {
        std::smatch m;
        if (std::regex_match(line, m, re)) {
            if (m[2].str().find("compilation terminated") != std::string::npos) continue;
            std::string message = trim(m[2].str());
            if (message.rfind("'' :", 0) == 0) message = trim(message.substr(4));
            if (!out.empty()) out += "\n";
            out += "satır " + m[1].str() + ": " + message;
        }
    }
    if (out.empty()) out = trim(log);
    return out;
}

bool compileStage(EShLanguage stage, const std::string& glsl, std::vector<std::uint32_t>& spirv,
                  std::string& error) {
    static std::once_flag s_init;
    std::call_once(s_init, [] { glslang::InitializeProcess(); });

    glslang::TShader shader(stage);
    const char* text = glsl.c_str();
    shader.setStrings(&text, 1);
    shader.setEnvInput(glslang::EShSourceGlsl, stage, glslang::EShClientVulkan, 100);
    shader.setEnvClient(glslang::EShClientVulkan, glslang::EShTargetVulkan_1_0);
    shader.setEnvTarget(glslang::EShTargetSpv, glslang::EShTargetSpv_1_0);
    const auto messages = static_cast<EShMessages>(EShMsgSpvRules | EShMsgVulkanRules);
    if (!shader.parse(GetDefaultResources(), 450, false, messages)) {
        error = formatLog(shader.getInfoLog());
        return false;
    }
    glslang::TProgram program;
    program.addShader(&shader);
    if (!program.link(messages)) {
        error = formatLog(program.getInfoLog());
        return false;
    }
    glslang::SpvOptions options;
    options.disableOptimizer = true;
    options.validate = false;
    spirv.clear();
    glslang::GlslangToSpv(*program.getIntermediate(stage), spirv, &options);
    if (spirv.empty()) {
        error = "SPIR-V üretilemedi";
        return false;
    }
    return true;
}

}  // namespace

bool ShaderSpirv::compileFragment(const std::string& glsl, std::vector<std::uint32_t>& spirv,
                                  std::string& error) {
    return compileStage(EShLangFragment, glsl, spirv, error);
}

bool ShaderSpirv::compileVertex(const std::string& glsl, std::vector<std::uint32_t>& spirv,
                                std::string& error) {
    return compileStage(EShLangVertex, glsl, spirv, error);
}

#else

bool ShaderSpirv::compileFragment(const std::string&, std::vector<std::uint32_t>& spirv,
                                  std::string& error) {
    spirv.clear();
    error = "shader derleyicisi bu derlemede yok (glslang)";
    return false;
}

bool ShaderSpirv::compileVertex(const std::string& glsl, std::vector<std::uint32_t>& spirv,
                                std::string& error) {
    return compileFragment(glsl, spirv, error);
}

#endif
