#include "Assets/AssetManager.h"
#include "Assets/AssetMeta.h"
#include "Renderer/ShaderLibrary.h"
#include "Renderer/Renderer2D.h"
#include "Renderer/Font.h"
#include "RHI/GraphicsDevice.h"
#include "Core/VirtualFS.h"
#include "nlohmann/json.hpp"
#include <filesystem>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>

static std::unordered_map<std::string, unsigned int>         s_textures;
static std::unordered_map<std::string, long long>            s_textureStamps;
static std::unordered_map<std::string, unsigned int>         s_virtualTextures;   // sahibi başka sistem
// Açılamayan dosyalar → o anki değişiklik zamanı. Dosya değişmedikçe (ya da
// oluşturulmadıkça) yeniden okunmaz: eksik bir görsel her karede diskten
// okunup günlüğe hata yazmasın (arayüz resmi, zengin metin simgesi).
static std::unordered_map<std::string, long long>            s_failedTextures;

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

// Sprite atlası (C3.4b): yol → sayfa + piksel dikdörtgeni; sayfalar ilk kullanımda yüklenir.
struct AtlasPage {
    std::string path;
    AssetMeta::TextureImport import = AssetMeta::TextureImport::Default;
    int width = 0, height = 0;
    unsigned int texture = 0;
};
struct AtlasEntry { int page = 0; int x = 0, y = 0, w = 0, h = 0; };
static std::vector<AtlasPage> s_atlasPages;
static std::unordered_map<std::string, AtlasEntry> s_atlas;

bool AssetManager::loadAtlas(const std::string& manifestPath) {
    clearAtlas();
    std::string text;
    if (!VirtualFS::readFile(manifestPath, text)) return false;
    try {
        const nlohmann::json doc = nlohmann::json::parse(text);
        for (const nlohmann::json& jp : doc.at("pages")) {
            AtlasPage page;
            page.path = jp.at("path").get<std::string>();
            page.width = jp.at("width").get<int>();
            page.height = jp.at("height").get<int>();
            const std::string import = jp.value("import", std::string("default"));
            for (const auto mode : { AssetMeta::TextureImport::Default, AssetMeta::TextureImport::Pixel,
                                     AssetMeta::TextureImport::Smooth })
                if (import == AssetMeta::importName(mode)) page.import = mode;
            if (page.width <= 0 || page.height <= 0) throw std::runtime_error("bad page size");
            s_atlasPages.push_back(std::move(page));
        }
        for (const auto& [path, je] : doc.at("sprites").items()) {
            AtlasEntry e;
            e.page = je.at("page").get<int>();
            const nlohmann::json& r = je.at("rect");
            e.x = r.at(0).get<int>(); e.y = r.at(1).get<int>(); e.w = r.at(2).get<int>(); e.h = r.at(3).get<int>();
            if (e.page < 0 || e.page >= static_cast<int>(s_atlasPages.size()) || e.w <= 0 || e.h <= 0) continue;
            s_atlas[path] = e;
        }
    } catch (const std::exception& ex) {
        LOG_WARN("Sprite atlası okunamadı (" << manifestPath << "): " << ex.what());
        clearAtlas();
        return false;
    }
    LOG_INFO("Sprite atlası: " << s_atlas.size() << " görsel, " << s_atlasPages.size() << " sayfa");
    return true;
}

bool AssetManager::inAtlas(const std::string& path) { return s_atlas.count(path) != 0; }

void AssetManager::clearAtlas() {
    for (AtlasPage& page : s_atlasPages)
        if (page.texture) Renderer2D::destroyTexture(page.texture);
    s_atlasPages.clear();
    s_atlas.clear();
}

namespace {
// Atlastaki görselin görünümü (sayfa gerekirse yüklenir). Yoksa 0.
unsigned int atlasView(const std::string& path) {
    const auto it = s_atlas.find(path);
    if (it == s_atlas.end()) return 0;
    AtlasPage& page = s_atlasPages[static_cast<size_t>(it->second.page)];
    if (!page.texture) {
        TextureFilter filter;
        bool mipmaps;
        AssetMeta::textureSettings(page.import, filter, mipmaps);
        page.texture = Renderer2D::loadTexture(page.path, filter, mipmaps);
        if (!page.texture || page.texture == Renderer2D::getWhiteTextureID()) { page.texture = 0; return 0; }
    }
    // Dokular dikey çevrik yüklenir: v ekseni sayfanın altından başlar.
    const AtlasEntry& e = it->second;
    const float pw = static_cast<float>(page.width), ph = static_cast<float>(page.height);
    const glm::vec4 region{ e.x / pw, (ph - e.y - e.h) / ph, e.w / pw, e.h / ph };
    return Renderer2D::createTextureView(page.texture, region, e.w, e.h);
}
} // namespace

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
    s_virtualTextures.clear();
    s_failedTextures.clear();
    clearAtlas();
    s_fonts.clear();    // unique_ptr otomatik temizler
    LOG_INFO("AssetManager shut down.");
}

// ─── Texture ────────────────────────────────────────────────────────────────
unsigned int AssetManager::loadTexture(const std::string& path) {
    if (isVirtualPath(path)) {
        const auto v = s_virtualTextures.find(path);
        return v == s_virtualTextures.end() ? 0u : v->second;
    }
    auto it = s_textures.find(path);
    if (it != s_textures.end()) return it->second;
    if (!s_atlas.empty())
        if (const unsigned int view = atlasView(path)) {
            s_textures[path] = view;
            return view;
        }
    if (const auto failed = s_failedTextures.find(path);
        failed != s_failedTextures.end() && failed->second == fileStamp(path))
        return 0;
    TextureFilter filter;
    bool mipmaps;
    importSettings(path, filter, mipmaps);
    unsigned int id = Renderer2D::loadTexture(path, filter, mipmaps);
    // Başarısız yükleme dokular arasında tutulmaz (cache hiçbir renderer-owned
    // fallback'e sahip olmasın); dosya oluşturulur/değiştirilirse yeniden denenir.
    if (id != 0 && id != Renderer2D::getWhiteTextureID()) {
        s_textures[path] = id;
        s_textureStamps[path] = fileStamp(path) ^ (fileStamp(AssetMeta::metaPath(path)) * 31);
        s_failedTextures.erase(path);
    } else if (Renderer2D::isInitialized()) {   // cihazsız (başsız) yükleme hata sayılmaz
        s_failedTextures[path] = fileStamp(path);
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

int AssetManager::unloadUnused(const std::unordered_set<std::string>& keepPaths,
                               const std::unordered_set<unsigned int>& keepIds) {
    int released = 0;
    for (auto it = s_textures.begin(); it != s_textures.end();) {
        if (keepPaths.count(it->first) || keepIds.count(it->second)) { ++it; continue; }
        if (it->second != 0 && it->second != Renderer2D::getWhiteTextureID())
            Renderer2D::destroyTexture(it->second);
        s_textureStamps.erase(it->first);
        it = s_textures.erase(it);
        ++released;
    }
    if (released) LOG_INFO("Kullanılmayan " << released << " doku bırakıldı.");
    return released;
}

namespace { bool s_unloadOnSceneChange = true; }
void AssetManager::setUnloadOnSceneChange(bool on) { s_unloadOnSceneChange = on; }
bool AssetManager::unloadOnSceneChange() { return s_unloadOnSceneChange; }

// ─── Ön yükleme ─────────────────────────────────────────────────────────────
struct AssetPrefetch::State {
    struct Item {
        std::string       path;
        unsigned char*    pixels = nullptr;
        int               w = 0, h = 0, ch = 0;
        std::atomic<int>  state{ 0 };   // 0 bekliyor, 1 çözüldü, 2 yüklendi, 3 açılamadı
    };
    std::vector<std::unique_ptr<Item>> items;
    std::atomic<bool> stop{ false };
    std::thread worker;
};

AssetPrefetch::AssetPrefetch(std::vector<std::string> paths) : m_state(std::make_unique<State>()) {
    std::unordered_set<std::string> seen;
    for (std::string& p : paths) {
        // Zaten yüklü ya da atlasta (bölge görünümü anında kurulur, çözülecek dosya yok).
        if (p.empty() || s_textures.count(p) || s_atlas.count(p) || !seen.insert(p).second) continue;
        auto item = std::make_unique<State::Item>();
        item->path = std::move(p);
        m_state->items.push_back(std::move(item));
    }
    if (m_state->items.empty()) return;
    State* state = m_state.get();
    state->worker = std::thread([state] {
        for (auto& item : state->items) {
            if (state->stop.load()) break;
            item->pixels = Renderer2D::decodeImageFile(item->path, item->w, item->h, item->ch);
            item->state.store(item->pixels ? 1 : 3);
        }
    });
}

AssetPrefetch::~AssetPrefetch() {
    if (!m_state) return;
    m_state->stop.store(true);
    if (m_state->worker.joinable()) m_state->worker.join();
    for (auto& item : m_state->items)
        if (item->state.load() == 1) Renderer2D::freeDecodedImage(item->pixels);
}

void AssetPrefetch::update(int maxUploads) {
    int uploaded = 0;
    for (auto& item : m_state->items) {
        if (uploaded >= maxUploads) break;
        if (item->state.load() != 1) continue;
        if (!s_textures.count(item->path)) {   // bu arada eşzamanlı yüklenmemişse
            TextureFilter filter;
            bool mipmaps;
            importSettings(item->path, filter, mipmaps);
            const unsigned int id = Renderer2D::createTextureFromImage(item->pixels, item->w, item->h, item->ch,
                                                                       item->path, filter, mipmaps);
            if (id != 0 && id != Renderer2D::getWhiteTextureID()) {
                s_textures[item->path] = id;
                s_textureStamps[item->path] = fileStamp(item->path) ^ (fileStamp(AssetMeta::metaPath(item->path)) * 31);
            }
        }
        Renderer2D::freeDecodedImage(item->pixels);
        item->pixels = nullptr;
        item->state.store(2);
        ++uploaded;
    }
}

float AssetPrefetch::progress() const {
    if (m_state->items.empty()) return 1.f;
    int finished = 0;
    for (const auto& item : m_state->items) finished += item->state.load() >= 2;
    return static_cast<float>(finished) / static_cast<float>(m_state->items.size());
}

bool AssetPrefetch::done() const { return progress() >= 1.f; }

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
    if (isVirtualPath(path)) return loadTexture(path);
    auto it = s_textures.find(path);
    if (it == s_textures.end()) {
        LOG_WARN("Texture not in cache, loading: " << path);
        return loadTexture(path);
    }
    return it->second;
}

bool AssetManager::hasTexture(const std::string& path) {
    if (isVirtualPath(path)) return loadTexture(path) != 0;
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
    // Font o boyda hazırlanır: dev (ya da NaN) değer int'e taşmasın, dev atlas
    // ayrılmasın (fuzz: 2^31 px'lik metin). Büyük metin SDF'yle ölçeklenir.
    constexpr float kMaxFontPixels = 512.f;
    pixelHeight = std::min(std::max(1.f, pixelHeight), kMaxFontPixels);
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
std::vector<AssetManager::TextureInfo> AssetManager::textureList(std::size_t limit) {
    std::vector<TextureInfo> out;
    out.reserve(s_textures.size());
    for (const auto& [path, id] : s_textures) {
        TextureInfo info;
        info.path = path;
        getTextureSize(id, info.width, info.height);
        out.push_back(std::move(info));
    }
    std::sort(out.begin(), out.end(), [](const TextureInfo& a, const TextureInfo& b) {
        return static_cast<long long>(a.width) * a.height > static_cast<long long>(b.width) * b.height;
    });
    if (limit && out.size() > limit) out.resize(limit);
    return out;
}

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
bool AssetManager::isVirtualPath(const std::string& path) {
    // Şema en az iki harf ve ayraçtan önce: Windows'taki "C:/..." dosya yoludur.
    const std::size_t colon = path.find(':');
    return colon != std::string::npos && colon >= 2 && path.find_first_of("/\\") > colon;
}

void AssetManager::setVirtualTexture(const std::string& path, unsigned int id) {
    if (id == 0) s_virtualTextures.erase(path);
    else s_virtualTextures[path] = id;
}

void AssetManager::removeVirtualTexture(const std::string& path, unsigned int id) {
    const auto it = s_virtualTextures.find(path);
    if (it != s_virtualTextures.end() && it->second == id) s_virtualTextures.erase(it);
}

size_t AssetManager::virtualTextureCount() { return s_virtualTextures.size(); }

bool AssetManager::getTextureSize(unsigned int id, int& w, int& h) {
    GraphicsDevice* dev = RHI::device();
    if (!id || !dev) return false;
    unsigned int atlas = 0;
    glm::vec4 region;
    if (Renderer2D::textureView(id, atlas, region, w, h)) return true;   // atlas bölgesi: kendi boyu
    return dev->getTextureSize(id, w, h);
}
