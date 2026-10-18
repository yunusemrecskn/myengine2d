#include "Renderer/ShaderLibrary.h"
#include "Core/Log.h"
#include "Core/VirtualFS.h"
#include "Renderer/ShaderMaterial.h"
#include "RHI/GraphicsDevice.h"
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <unordered_map>

// Materyalin çalışma zamanı önbelleği (Renderer/ShaderMaterial.h).
struct ShaderMaterialRuntime {
    std::string                  path;                 // çözülen shaderPath
    const ShaderLibrary::Shader* shader = nullptr;
    std::uint64_t                version  = ~0ull;     // paketlendiği shader sürümü
    std::uint64_t                revision = ~0ull;     // paketlendiği bileşen revizyonu
    std::uint64_t                content  = 0;         // paketlendiği params/textures özeti
    std::uint64_t                generation = 0;       // kütüphane kapanınca işaretçi geçersiz
    ShaderLibrary::Resolved      resolved;
};

namespace {

namespace fs = std::filesystem;

struct Entry {
    ShaderLibrary::Shader shader;
    fs::file_time_type    mtime{};
    bool                  hasMtime = false;
};

std::unordered_map<std::string, std::unique_ptr<Entry>> g_shaders;
// shutdown'da artar: materyallerin önbelleğindeki Shader işaretçileri geçersizdir.
std::uint64_t g_generation = 1;
// Doku parametresi atanmamışken kullanılan 1×1 dokular (renk → doku).
std::unordered_map<std::uint32_t, TextureHandle> g_fallbackTextures;

// Motorun dosyasız shader'ları (registerSource).
std::unordered_map<std::string, std::string>& builtinSources() {
    static std::unordered_map<std::string, std::string> sources;
    return sources;
}

bool readFile(const std::string& path, std::string& out) {
    const auto it = builtinSources().find(path);
    if (it != builtinSources().end()) { out = it->second; return true; }
    return VirtualFS::readFile(path, out);   // paket (dışa aktarılan oyun) ya da disk
}

// Kaynağı derler ve cihaz shader'ını kurar. Başarılıysa eski cihaz shader'ı
// bırakılır ve sürüm artar; değilse eskisi kalır, hata yazılır.
bool rebuild(Entry& entry) {
    ShaderLibrary::Shader& s = entry.shader;
    std::error_code ec;
    entry.mtime = fs::last_write_time(s.path, ec);
    entry.hasMtime = !ec;

    std::string source;
    if (!readFile(s.path, source)) {
        s.error = "dosya okunamadı: " + s.path;
        return false;
    }
    GraphicsDevice* dev = RHI::device();
    const RenderBackend backend = dev ? dev->backend() : RenderBackend::Vulkan;
    CompiledShader compiled;
    std::string error;
    if (!ShaderCompiler::compile(source, backend, compiled, error)) {
        s.error = error;
        return false;
    }
    ShaderHandle handle = kDefaultShader;
    if (dev) {
        ShaderDesc desc;
        desc.spirv      = compiled.spirv.data();
        desc.spirvWords = compiled.spirv.size();
        desc.glsl       = compiled.glsl330.c_str();
        desc.msl        = compiled.msl.c_str();
        desc.mslEntry   = ShaderCompiler::kMslEntry;
        desc.debugName  = s.path.c_str();
        if (compiled.info.hasVertex) {
            for (int mesh = 0; mesh < 2; ++mesh) {
                desc.spirvVertex[mesh]      = compiled.spirvVertex[mesh].data();
                desc.spirvVertexWords[mesh] = compiled.spirvVertex[mesh].size();
                desc.glslVertex[mesh]       = compiled.glsl330Vertex[mesh].c_str();
                desc.mslVertex[mesh]        = compiled.mslVertex[mesh].c_str();
            }
            desc.mslVertexEntry = ShaderCompiler::kMslVertexEntry;
        }
        handle = dev->createShader(desc, error);
        if (handle == kDefaultShader) {
            s.error = error.empty() ? "cihaz shader'ı oluşturulamadı" : error;
            return false;
        }
    }
    if (dev && s.handle != kDefaultShader) dev->destroyShader(s.handle);
    s.handle = handle;
    s.info = std::move(compiled.info);
    s.error.clear();
    s.compiled = true;
    ++s.version;
    return true;
}

TextureHandle fallbackTexture(const glm::vec4& texel) {
    const std::uint32_t rgba = packRGBA8(texel);
    if (rgba == 0xFFFFFFFFu) return Renderer2D::getWhiteTextureID();
    auto it = g_fallbackTextures.find(rgba);
    if (it != g_fallbackTextures.end()) return it->second;
    GraphicsDevice* dev = RHI::device();
    if (!dev) return kInvalidTexture;
    TextureDesc desc;
    desc.pixels = &rgba;
    desc.width = desc.height = 1;
    desc.channels = 4;
    desc.filter = TextureFilter::Nearest;
    desc.generateMipmaps = false;
    desc.debugName = "shader_param_fallback";
    const TextureHandle tex = dev->createTexture(desc);
    g_fallbackTextures[rgba] = tex;
    return tex;
}

ShaderLibrary::TextureLoader g_textureLoader = nullptr;

void pack(const ShaderMaterial& m, const ShaderLibrary::Shader& shader,
          ShaderLibrary::Resolved& out) {
    out = ShaderLibrary::Resolved{};
    Renderer2D::ShaderState& st = out.state;
    st.shader = shader.handle;
    for (const ShaderParam& p : shader.info.params) {
        if (p.slot < 0 || p.slot >= static_cast<int>(RHI::kMaxShaderParams)) continue;
        if (p.type == ShaderParamType::Sampler) {
            if (st.textureCount >= Renderer2D::kMaxShaderTextures) continue;
            TextureHandle tex = kInvalidTexture;
            const auto it = m.textures.find(p.name);
            if (!p.screen && it != m.textures.end() && !it->second.empty())
                tex = g_textureLoader ? g_textureLoader(it->second) : kInvalidTexture;
            if (tex == kInvalidTexture) tex = fallbackTexture(p.defaultTexel);
            if (p.screen && out.screenTexture < 0) out.screenTexture = st.textureCount;
            const int i = st.textureCount++;
            st.textures[i] = tex;
            st.samplers[i] = p.sampler;
            st.textureParams[i] = static_cast<std::uint8_t>(p.slot);
            continue;
        }
        const auto it = m.params.find(p.name);
        const glm::vec4 value = it != m.params.end() ? it->second : p.defaultValue;
        st.params[p.slot] = ShaderCompiler::packParam(p, value);
    }
    out.hasBlend = shader.info.hasBlend;
    out.blend = shader.info.blend;
}

}  // namespace

const ShaderLibrary::Shader* ShaderLibrary::load(const std::string& path) {
    if (path.empty()) return nullptr;
    auto it = g_shaders.find(path);
    if (it != g_shaders.end()) return &it->second->shader;
    auto entry = std::make_unique<Entry>();
    entry->shader.path = path;
    if (!rebuild(*entry))
        LOG_ERROR("Shader derlenemedi: " << path << "\n" << entry->shader.error);
    Entry* raw = entry.get();
    g_shaders.emplace(path, std::move(entry));
    return &raw->shader;
}

void ShaderLibrary::registerSource(const std::string& path, const std::string& source) {
    std::string& slot = builtinSources()[path];
    if (slot == source) return;
    slot = source;
    // Önceden yüklendiyse yeni kaynakla yeniden derlenir.
    if (auto it = g_shaders.find(path); it != g_shaders.end() && !rebuild(*it->second))
        LOG_ERROR("Shader derlenemedi: " << path << "\n" << it->second->shader.error);
}

namespace {
// params/textures içerik özeti (FNV-1a): script alanlara setParam yerine
// doğrudan yazsa da (m.params["x"] = ...) önbellek bayat kalmaz.
std::uint64_t materialContentKey(const ShaderMaterial& m) {
    std::uint64_t h = 1469598103934665603ull;
    auto bytes = [&h](const void* p, std::size_t n) {
        const auto* b = static_cast<const unsigned char*>(p);
        for (std::size_t i = 0; i < n; ++i) { h ^= b[i]; h *= 1099511628211ull; }
    };
    for (const auto& [name, value] : m.params) {
        bytes(name.data(), name.size());
        bytes(&value, sizeof value);
    }
    h ^= 0xFFu; h *= 1099511628211ull;   // params ile textures ayrılsın
    for (const auto& [name, path] : m.textures) {
        bytes(name.data(), name.size());
        bytes(path.data(), path.size());
        h ^= 0u; h *= 1099511628211ull;
    }
    return h;
}
} // namespace

const ShaderLibrary::Resolved* ShaderLibrary::resolve(const ShaderMaterial& m) {
    if (m.shaderPath.empty()) return nullptr;
    if (!m.runtime.ptr) m.runtime.ptr = std::make_shared<ShaderMaterialRuntime>();
    ShaderMaterialRuntime& rt = *m.runtime.ptr;
    if (rt.path != m.shaderPath || !rt.shader || rt.generation != g_generation) {
        rt.path = m.shaderPath;
        rt.shader = load(m.shaderPath);
        rt.generation = g_generation;
        rt.version = ~0ull;
    }
    const Shader* shader = rt.shader;
    if (!shader || !shader->compiled || shader->handle == kDefaultShader) return nullptr;
    const std::uint64_t content = materialContentKey(m);
    if (rt.version != shader->version || rt.revision != m.revision || rt.content != content) {
        pack(m, *shader, rt.resolved);
        rt.version = shader->version;
        rt.revision = m.revision;
        rt.content = content;
    }
    return &rt.resolved;
}

void ShaderLibrary::setTextureLoader(TextureLoader loader) { g_textureLoader = loader; }

int ShaderLibrary::pollChanges() {
    int rebuilt = 0;
    for (auto& [path, entry] : g_shaders) {
        std::error_code ec;
        const fs::file_time_type mtime = fs::last_write_time(path, ec);
        if (ec) continue;   // dosya (henüz) yok
        if (entry->hasMtime && mtime == entry->mtime) continue;
        ++rebuilt;
        if (rebuild(*entry)) LOG_INFO("Shader yeniden yüklendi: " << path);
        else LOG_ERROR("Shader derlenemedi: " << path << "\n" << entry->shader.error);
    }
    return rebuilt;
}

float ShaderLibrary::clockSeconds() {
    static const auto start = std::chrono::steady_clock::now();
    const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    return static_cast<float>(std::fmod(t, 3600.0));
}

void ShaderLibrary::shutdown() {
    GraphicsDevice* dev = RHI::device();
    for (auto& [path, entry] : g_shaders) {
        if (dev && entry->shader.handle != kDefaultShader) dev->destroyShader(entry->shader.handle);
        entry->shader.handle = kDefaultShader;
    }
    g_shaders.clear();
    ++g_generation;
    for (auto& [rgba, tex] : g_fallbackTextures)
        if (dev && tex != kInvalidTexture) dev->destroyTexture(tex);
    g_fallbackTextures.clear();
}
