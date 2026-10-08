#include "Assets/AssetManager.h"
#include "Renderer/Renderer2D.h"
#include "Renderer/Font.h"
#include "Renderer/RHI/GraphicsDevice.h"

std::unordered_map<std::string, unsigned int>         AssetManager::s_textures;
std::unordered_map<std::string, std::unique_ptr<Font>> AssetManager::s_fonts;

void AssetManager::init() {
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
    s_fonts.clear();    // unique_ptr otomatik temizler
    LOG_INFO("AssetManager shut down.");
}

// ─── Texture ────────────────────────────────────────────────────────────────
unsigned int AssetManager::loadTexture(const std::string& path) {
    // "viewport:<ad>": alt görüntünün dokusu, dosya değil (çizimde bağlanır).
    if (path.rfind("viewport:", 0) == 0) return 0;
    auto it = s_textures.find(path);
    if (it != s_textures.end()) return it->second;
    unsigned int id = Renderer2D::loadTexture(path);
    // Başarısız yüklemeyi cache'leme: dosya daha sonra oluşturulur/değiştirilirse
    // yeniden denenebilsin ve cache hiçbir renderer-owned fallback'e sahip olmasın.
    if (id != 0 && id != Renderer2D::getWhiteTextureID())
        s_textures[path] = id;
    return id;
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
    }
}

// ─── Font ───────────────────────────────────────────────────────────────────
std::string AssetManager::makeFontKey(const std::string& path, float size) {
    return path + "@" + std::to_string((int)size);
}

Font* AssetManager::loadFont(const std::string& path, float pixelHeight) {
    std::string key = makeFontKey(path, pixelHeight);
    auto it = s_fonts.find(key);
    if (it != s_fonts.end()) return it->second.get();

    auto font = std::make_unique<Font>();
    if (!font->loadFromFile(path, pixelHeight)) {
        LOG_ERROR("Font load failed: " << path);
        return nullptr;
    }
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
