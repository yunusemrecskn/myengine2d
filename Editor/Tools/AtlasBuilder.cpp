#include "Editor/Tools/AtlasBuilder.h"
#include "Assets/AssetMeta.h"
#include "Core/FileUtil.h"
#include "nlohmann/json.hpp"
#include "stb/stb_image.h"
#include "stb/stb_image_write.h"
#include <algorithm>
#include <map>
#include <numeric>
#include <set>
#include <unordered_map>

namespace AtlasBuilder {
namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

constexpr int kPageSize = 2048;
constexpr int kPadding = 4;   // her kenar: kenar pikselleri buraya uzatılır (süzme taşmasın)

std::string lowerExt(const std::string& name) {
    std::string ext = fs::u8path(name).extension().u8string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext;
}

struct Uses { int sprite = 0; int other = 0; std::string reason; };

// Sahne/prefab JSON'unda yolların kullanımı: Sprite.texturePath (uygun koşulda)
// sprite kullanımıdır; başka her yerde geçen aynı yol "başka" kullanımdır.
void scanJson(const json& node, std::unordered_map<std::string, Uses>& uses, const std::string& file) {
    if (node.is_string()) {
        const auto it = uses.find(node.get<std::string>());
        if (it != uses.end() && ++it->second.other == 1) it->second.reason = file + " içinde sprite dışı kullanım";
        return;
    }
    if (node.is_array()) {
        for (const json& child : node) scanJson(child, uses, file);
        return;
    }
    if (!node.is_object()) return;
    const json* sprite = nullptr;
    if (const auto it = node.find("Sprite"); it != node.end() && it->is_object()) sprite = &*it;
    std::string spritePath;
    if (sprite)
        if (const auto t = sprite->find("texturePath"); t != sprite->end() && t->is_string()) spritePath = t->get<std::string>();
    if (!spritePath.empty()) {
        if (const auto it = uses.find(spritePath); it != uses.end()) {
            std::string wrap = sprite->contains("wrap") && (*sprite)["wrap"].is_string() ? (*sprite)["wrap"].get<std::string>() : "clamp";
            std::transform(wrap.begin(), wrap.end(), wrap.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            const auto normal = sprite->find("normalMap");
            const bool plain = !node.contains("ShaderMaterial") && wrap == "clamp" &&
                               (normal == sprite->end() || (normal->is_string() && normal->get<std::string>().empty()));
            if (plain) ++it->second.sprite;
            else if (++it->second.other == 1) it->second.reason = file + ": shader, normal haritası ya da tekrar eden sarma";
        }
    }
    for (auto it = node.begin(); it != node.end(); ++it) {
        if (sprite && it.key() == "Sprite") {
            for (auto s = sprite->begin(); s != sprite->end(); ++s)
                if (s.key() != "texturePath") scanJson(s.value(), uses, file);
            continue;
        }
        scanJson(it.value(), uses, file);
    }
}

// Düz metinde yolun ya da dosya adının geçmesi (script, shader, csv...).
void scanText(const std::string& text, std::unordered_map<std::string, Uses>& uses, const std::string& file) {
    for (auto& [path, u] : uses) {
        const std::string name = fs::u8path(path).filename().u8string();
        if (text.find(path) != std::string::npos || (!name.empty() && text.find(name) != std::string::npos))
            if (++u.other == 1) u.reason = file + " içinde adı geçiyor";
    }
}

void extrude(std::vector<unsigned char>& page, int pageW, const unsigned char* img, int w, int h, int x0, int y0, int pad) {
    // Görsel ve çevresindeki pay: pay pikselleri en yakın kenar pikselidir.
    for (int y = -pad; y < h + pad; ++y) {
        const int sy = std::clamp(y, 0, h - 1);
        for (int x = -pad; x < w + pad; ++x) {
            const int sx = std::clamp(x, 0, w - 1);
            const unsigned char* src = img + (static_cast<size_t>(sy) * w + sx) * 4;
            unsigned char* dst = page.data() + (static_cast<size_t>(y0 + y) * pageW + (x0 + x)) * 4;
            std::copy_n(src, 4, dst);
        }
    }
}

} // namespace

std::vector<Placement> pack(const std::vector<glm::ivec2>& sizes, int pageSize, int padding, int& pageCount) {
    std::vector<Placement> out(sizes.size());
    std::vector<size_t> order(sizes.size());
    std::iota(order.begin(), order.end(), size_t{ 0 });
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        return sizes[a].y != sizes[b].y ? sizes[a].y > sizes[b].y : sizes[a].x > sizes[b].x;
    });
    pageCount = 0;
    int page = -1, x = 0, y = 0, rowH = 0;
    for (size_t i : order) {
        const int w = sizes[i].x + 2 * padding, h = sizes[i].y + 2 * padding;
        if (sizes[i].x <= 0 || sizes[i].y <= 0 || w > pageSize || h > pageSize) continue;   // yerleşmez
        if (page < 0) { page = 0; pageCount = 1; }
        if (x + w > pageSize) { x = 0; y += rowH; rowH = 0; }        // yeni satır
        if (y + h > pageSize) { ++page; ++pageCount; x = y = rowH = 0; }   // yeni sayfa
        out[i] = Placement{ page, Rect{ x + padding, y + padding, sizes[i].x, sizes[i].y } };
        x += w;
        rowH = std::max(rowH, h);
    }
    return out;
}

std::vector<std::string> eligible(const fs::path& projectRoot, const Assets& assets, int maxSide, std::vector<std::string>* why) {
    std::unordered_map<std::string, Uses> uses;
    for (const auto& [name, source] : assets) {
        if (lowerExt(name) != ".png" || name.rfind("atlas/", 0) == 0) continue;
        int w = 0, h = 0, n = 0;
        if (!stbi_info(source.u8string().c_str(), &w, &h, &n)) continue;
        if (w > maxSide || h > maxSide) {
            if (why) why->push_back(name + ": büyük (" + std::to_string(w) + "×" + std::to_string(h) + ")");
            continue;
        }
        uses[name] = Uses{};
    }
    if (uses.empty()) return {};
    // Paketteki metin dosyaları: JSON ağaç olarak, diğerleri düz metin olarak.
    static const std::set<std::string> kText = { ".json", ".tmj", ".tsj", ".csv", ".txt", ".shader", ".glsl", ".md", ".ini", ".xml" };
    for (const auto& [name, source] : assets) {
        const std::string ext = lowerExt(name);
        if (!kText.count(ext)) continue;
        std::string text;
        if (!FileUtil::readFile(source, text)) continue;
        if (ext == ".json" || ext == ".tmj" || ext == ".tsj") {
            try {
                scanJson(json::parse(text), uses, name);
                continue;
            } catch (...) {}
        }
        scanText(text, uses, name);
    }
    // Script kaynakları pakete girmez ama yolları çalışma zamanında yükleyebilir.
    std::error_code ec;
    const fs::path scripts = projectRoot / "Scripts";
    if (fs::is_directory(scripts, ec))
        for (fs::recursive_directory_iterator it(scripts, fs::directory_options::skip_permission_denied, ec), end;
             !ec && it != end; it.increment(ec)) {
            if (!it->is_regular_file(ec)) continue;
            std::string text;
            if (FileUtil::readFile(it->path(), text)) scanText(text, uses, "Scripts/" + it->path().filename().u8string());
        }
    std::vector<std::string> out;
    for (const auto& [path, u] : uses) {
        if (u.sprite > 0 && u.other == 0) out.push_back(path);
        else if (why && u.other > 0) why->push_back(path + ": " + u.reason);
    }
    std::sort(out.begin(), out.end());
    return out;
}

bool build(const fs::path& projectRoot, const Assets& assets, Result& out, std::string& error) {
    out = {};
    const std::vector<std::string> paths = eligible(projectRoot, assets);
    if (paths.size() < 2) return true;
    std::unordered_map<std::string, fs::path> sources;
    for (const auto& [name, source] : assets) sources[name] = source;

    struct Image { std::string path; int w = 0, h = 0; std::vector<unsigned char> rgba; };
    // İçe aktarma ayarı aynı olanlar aynı sayfalarda (sayfanın süzmesi/mipmap'i ortak).
    std::map<AssetMeta::TextureImport, std::vector<Image>> groups;
    for (const std::string& path : paths) {
        int w = 0, h = 0, n = 0;
        stbi_set_flip_vertically_on_load_thread(true);   // satırlar aşağıda çevrilir; diğer yükleyicileri etkilemez
        unsigned char* data = stbi_load(sources[path].u8string().c_str(), &w, &h, &n, 4);
        if (!data) continue;
        Image img{ path, w, h, std::vector<unsigned char>(static_cast<size_t>(w) * h * 4) };
        const size_t row = static_cast<size_t>(w) * 4;
        for (int y = 0; y < h; ++y)   // üst satır önce
            std::copy_n(data + static_cast<size_t>(h - 1 - y) * row, row, img.rgba.data() + static_cast<size_t>(y) * row);
        stbi_image_free(data);
        AssetMeta::Meta meta;
        AssetMeta::load((projectRoot / fs::u8path(path)).u8string(), meta);
        groups[meta.texture].push_back(std::move(img));
    }

    json pages = json::array(), sprites = json::object();
    for (auto& [import, images] : groups) {
        if (images.size() < 2) continue;   // tek görsellik sayfa kazanç getirmez
        std::vector<glm::ivec2> sizes;
        for (const Image& img : images) sizes.emplace_back(img.w, img.h);
        int pageCount = 0;
        const std::vector<Placement> placed = pack(sizes, kPageSize, kPadding, pageCount);
        for (int p = 0; p < pageCount; ++p) {
            int pw = 0, ph = 0;
            for (size_t i = 0; i < images.size(); ++i)
                if (placed[i].page == p) {
                    pw = std::max(pw, placed[i].rect.x + placed[i].rect.w + kPadding);
                    ph = std::max(ph, placed[i].rect.y + placed[i].rect.h + kPadding);
                }
            pw = (pw + 3) / 4 * 4;
            ph = (ph + 3) / 4 * 4;
            std::vector<unsigned char> page(static_cast<size_t>(pw) * ph * 4, 0);
            const int index = static_cast<int>(pages.size());
            for (size_t i = 0; i < images.size(); ++i) {
                if (placed[i].page != p) continue;
                const Rect& r = placed[i].rect;
                extrude(page, pw, images[i].rgba.data(), r.w, r.h, r.x, r.y, kPadding);
                sprites[images[i].path] = { {"page", index}, {"rect", { r.x, r.y, r.w, r.h }} };
                out.packed.push_back(images[i].path);
            }
            std::string png;
            stbi_write_png_to_func([](void* ctx, void* data, int size) {
                static_cast<std::string*>(ctx)->append(static_cast<const char*>(data), static_cast<size_t>(size));
            }, &png, pw, ph, 4, page.data(), pw * 4);
            if (png.empty()) { error = "atlas sayfası kodlanamadı"; out = {}; return false; }
            const std::string name = "atlas/atlas" + std::to_string(index) + ".png";
            out.entries.push_back(PakWriter::Entry{ name, {}, std::move(png) });
            pages.push_back({ {"path", name}, {"width", pw}, {"height", ph}, {"import", AssetMeta::importName(import)} });
        }
    }
    out.pages = static_cast<int>(pages.size());
    if (out.packed.empty()) return true;
    std::sort(out.packed.begin(), out.packed.end());
    const json manifest = { {"format", 1}, {"pages", pages}, {"sprites", sprites} };
    out.entries.push_back(PakWriter::Entry{ "atlas/atlas.json", {}, manifest.dump(1) });
    return true;
}

} // namespace AtlasBuilder
