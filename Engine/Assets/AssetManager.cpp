#include "Assets/AssetManager.h"
#include "Assets/AssetMeta.h"
#include "Renderer/ShaderLibrary.h"
#include "Renderer/Renderer2D.h"
#include "Renderer/Font.h"
#include "RHI/GraphicsDevice.h"
#include "Core/VirtualFS.h"
#include <filesystem>
#include <algorithm>
#include <chrono>

static std::unordered_map<std::string, unsigned int>         s_textures;
static std::unordered_map<std::string, long long>            s_textureStamps;

namespace {
// Varlığın içe aktarma ayarına göre doku örneklemesi (yan dosya yoksa varsayılan).
void importSettings(const std::string& path, TextureFilter& filter, bool& mipmaps) {
    AssetMeta::Meta meta;
    AssetMeta::load(path, meta);
    AssetMeta::textureSettings(meta.texture, filter, mipmaps);
}
// Dosyanın değişiklik zamanı (okunamazsa 0). Paketteki dosyalar değişmez.
long long fileStamp(const std::string& path) {
    if (VirtualFS::mounted()) return 0;
    std::error_code ec;
    const auto t = std::filesystem::last_write_time(std::filesystem::u8path(path), ec);
    return ec ? 0 : static_cast<long long>(t.time_since_epoch().count());
}
} // namespace
static std::unordered_map<std::string, std::unique_ptr<Font>> s_fonts;

void AssetManager::init() {
    // Shader materyallerinin dokuları buradan yüklenir (çizim katmanı varlıkları bilmez).
    ShaderLibrary::setTextureLoader(&AssetManager::loadTexture);
    LOG_INFO("AssetManager initialized.");
}

void AssetManager::shutdown() {
    const unsigned int fallback = Renderer2D::getWhiteTextureID();
    for (auto& [path, id] : s_textures) {
        // AssetManager yalnız başarılı dosya texture'larının sahibidir. Eski
        // cache/veri akışından fallback sızmış olsa bile renderer-owned white
        // texture burada silinmemeli.
        if (id != 0 && id != fallback)
            Renderer2D::destroyTexture(id);
    }
    s_textures.clear();
    s_textureStamps.clear();
    s_fonts.clear();    // unique_ptr otomatik temizler
    LOG_INFO("AssetManager shut down.");
}

// ─── Texture ────────────────────────────────────────────────────────────────
unsigned int AssetManager::loadTexture(const std::string& path) {
    auto it = s_textures.find(path);
    if (it != s_textures.end()) return it->second;
    TextureFilter filter;
    bool mipmaps;
    importSettings(path, filter, mipmaps);
    unsigned int id = Renderer2D::loadTexture(path, filter, mipmaps);
    // Başarısız yüklemeyi cache'leme: dosya daha sonra oluşturulur/değiştirilirse
    // yeniden denenebilsin ve cache hiçbir renderer-owned fallback'e sahip olmasın.
    if (id != 0 && id != Renderer2D::getWhiteTextureID()) {
        s_textures[path] = id;
        s_textureStamps[path] = fileStamp(path) ^ (fileStamp(AssetMeta::metaPath(path)) * 31);
    }
    return id;
}

int AssetManager::reloadChanged() {
    if (VirtualFS::mounted()) return 0;
    int reloaded = 0;
    for (const auto& [path, id] : s_textures) {
        // Resim ya da içe aktarma ayarı (yan dosya) değiştiyse.
        const long long stamp = fileStamp(path) ^ (fileStamp(AssetMeta::metaPath(path)) * 31);
        long long& known = s_textureStamps[path];
        if (stamp == 0 || stamp == known) continue;
        known = stamp;   // bozuk dosya her çağrıda yeniden denenmesin
        TextureFilter filter;
        bool mipmaps;
        importSettings(path, filter, mipmaps);
        if (Renderer2D::reloadTexture(id, path, filter, mipmaps)) ++reloaded;
    }
    return reloaded;
}

bool AssetManager::reimport(const std::string& path) {
    const auto it = s_textures.find(path);
    if (it == s_textures.end()) return false;
    TextureFilter filter;
    bool mipmaps;
    importSettings(path, filter, mipmaps);
    s_textureStamps[path] = fileStamp(path) ^ (fileStamp(AssetMeta::metaPath(path)) * 31);
    return Renderer2D::reloadTexture(it->second, path, filter, mipmaps);
}

unsigned int AssetManager::getTexture(const std::string& path) {
    auto it = s_textures.find(path);
    if (it == s_textures.end()) {
        LOG_WARN("Texture not in cache, loading: " << path);
        return loadTexture(path);
    }
    return it->second;
}

bool AssetManager::hasTexture(const std::string& path) {
    auto it = s_textures.find(path);
    return it != s_textures.end() && it->second != 0;
}

void AssetManager::unloadTexture(const std::string& path) {
    auto it = s_textures.find(path);
    if (it != s_textures.end()) {
        if (it->second != 0 && it->second != Renderer2D::getWhiteTextureID())
            Renderer2D::destroyTexture(it->second);
        s_textures.erase(it);
        s_textureStamps.erase(path);
    }
}

// ─── Font ───────────────────────────────────────────────────────────────────
std::string AssetManager::makeFontKey(const std::string& path, float size) {
    return path + "@" + std::to_string((int)size);
}

Font* AssetManager::loadFont(const std::string& path, float pixelHeight) {
    pixelHeight = std::max(1.f, pixelHeight);
    std::string key = makeFontKey(path, pixelHeight);
    auto it = s_fonts.find(key);
    if (it != s_fonts.end()) return it->second.get();

    // Açılamayan font her karede (ve her metin için) yeniden denenip günlüğü
    // doldurmasın: birkaç saniye beklenir (dosya sonradan eklenebilir).
    using Clock = std::chrono::steady_clock;
    static std::unordered_map<std::string, Clock::time_point> s_failed;
    if (const auto failed = s_failed.find(key);
        failed != s_failed.end() && Clock::now() - failed->second < std::chrono::seconds(3))
        return nullptr;

    auto font = std::make_unique<Font>();
    if (!font->loadFromFile(path, pixelHeight)) {
        if (s_failed.find(key) == s_failed.end()) LOG_ERROR("Font load failed: " << path);
        s_failed[key] = Clock::now();
        return nullptr;
    }
    s_failed.erase(key);
    Font* ptr = font.get();
    s_fonts[key] = std::move(font);
    return ptr;
}

Font* AssetManager::getFont(const std::string& path, float pixelHeight) {
    return loadFont(path, pixelHeight);
}

// ─── Stats ──────────────────────────────────────────────────────────────────
size_t AssetManager::getLoadedTextureCount() { return s_textures.size(); }
size_t AssetManager::getLoadedFontCount() { return s_fonts.size(); }

void AssetManager::printStats() {
    LOG_INFO("=== Asset Manager Stats ===");
    LOG_INFO("Textures: " << s_textures.size());
    for (const auto& [path, id] : s_textures) {
        LOG_INFO("  [" << id << "] " << path);
    }
    LOG_INFO("Fonts: " << s_fonts.size());
    for (const auto& [key, _] : s_fonts) {
        LOG_INFO("  " << key);
    }
}

// ── Texture boyut sorgusu (aktif RHI cihazından; ayrı cache gerekmez) ───────
bool AssetManager::getTextureSize(unsigned int id, int& w, int& h) {
    GraphicsDevice* dev = RHI::device();
    if (!id || !dev) return false;
    return dev->getTextureSize(id, w, h);
}
