#pragma once
#include <glm/glm.hpp>
#include <cstdint>
#include <map>
#include <memory>
#include <string>

// ══════════════════════════════════════════════════════════════════════════════
//  ShaderMaterial — kullanıcı shader'ı (.shader) ve değerleri. ShaderLibrary
//  bunu çizim durumuna çevirir; ShaderMaterialComponent bu türden türer.
// ══════════════════════════════════════════════════════════════════════════════
struct ShaderMaterialRuntime;   // Renderer/ShaderLibrary.cpp
// Çalışma zamanı önbelleği: serileştirilmez, kopyalanmaz (TilemapCacheSlot gibi).
struct ShaderMaterialSlot {
    std::shared_ptr<ShaderMaterialRuntime> ptr;
    ShaderMaterialSlot() = default;
    ShaderMaterialSlot(const ShaderMaterialSlot&) {}
    ShaderMaterialSlot& operator=(const ShaderMaterialSlot&) { ptr.reset(); return *this; }
    ShaderMaterialSlot(ShaderMaterialSlot&&) noexcept = default;
    ShaderMaterialSlot& operator=(ShaderMaterialSlot&&) noexcept = default;
};

struct ShaderMaterial {
    std::string                        shaderPath;
    std::map<std::string, glm::vec4>   params;     // uniform adı → değer
    std::map<std::string, std::string> textures;   // sampler2D uniform'u → doku dosyası
    std::uint64_t                      revision = 0;

    void setParam(const std::string& name, const glm::vec4& value) {
        params[name] = value;
        ++revision;
    }
    void setParam(const std::string& name, float value) {
        setParam(name, glm::vec4(value, 0.f, 0.f, 0.f));
    }
    void setTexture(const std::string& name, const std::string& path) {
        if (path.empty()) textures.erase(name);
        else textures[name] = path;
        ++revision;
    }
    // Uniform'u shader'daki varsayılanına döndürür.
    void resetParam(const std::string& name) {
        params.erase(name);
        textures.erase(name);
        ++revision;
    }
    void setShader(const std::string& path) {
        shaderPath = path;
        ++revision;
    }

    mutable ShaderMaterialSlot runtime;
};
