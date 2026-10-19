#include "Assets/AssetMeta.h"
#include "Core/FileUtil.h"
#include "Core/Log.h"
#include "Core/VirtualFS.h"
#include "nlohmann/json.hpp"
#include <cstdint>
#include <filesystem>
#include <cstdio>
#include <random>

namespace AssetMeta {

std::string metaPath(const std::string& assetPath) { return assetPath.empty() ? std::string() : assetPath + ".meta"; }

const char* importName(TextureImport mode) {
    switch (mode) {
    case TextureImport::Pixel:  return "pixel";
    case TextureImport::Smooth: return "smooth";
    default:                    return "default";
    }
}

void textureSettings(TextureImport mode, TextureFilter& filter, bool& mipmaps) {
    switch (mode) {
    case TextureImport::Pixel:  filter = TextureFilter::Nearest; mipmaps = false; break;
    case TextureImport::Smooth: filter = TextureFilter::Linear;  mipmaps = false; break;
    default:                    filter = TextureFilter::LinearMipmap; mipmaps = true; break;
    }
}

bool load(const std::string& assetPath, Meta& out) {
    out = {};
    std::string text;
    const std::string path = metaPath(assetPath);
    if (path.empty() || !VirtualFS::readFile(path, text)) return false;
    try {
        const nlohmann::json doc = nlohmann::json::parse(text);
        out.uuid = doc.value("uuid", std::string());
        if (const auto tex = doc.find("texture"); tex != doc.end() && tex->is_object()) {
            const std::string filter = tex->value("filter", std::string("default"));
            out.texture = filter == "pixel" ? TextureImport::Pixel
                        : filter == "smooth" ? TextureImport::Smooth : TextureImport::Default;
        }
        return true;
    } catch (const std::exception& ex) {
        LOG_WARN("Varlık yan dosyası okunamadı (varsayılanlar kullanılıyor): " << path << " (" << ex.what() << ")");
        out = {};
        return false;
    }
}

bool save(const std::string& assetPath, Meta meta) {
    const std::filesystem::path path = std::filesystem::u8path(metaPath(assetPath));
    if (path.empty()) return false;
    std::error_code ec;
    if (meta.isDefault() && meta.uuid.empty()) {
        std::filesystem::remove(path, ec);
        return true;
    }
    if (meta.uuid.empty()) meta.uuid = newUuid();
    nlohmann::json doc = { { "format", 1 }, { "uuid", meta.uuid } };
    if (meta.texture != TextureImport::Default) doc["texture"] = { { "filter", importName(meta.texture) } };
    return FileUtil::writeFileAtomically(path, doc.dump(2) + "\n");
}

std::string newUuid() {
    // Rastgele (v4) UUID: 122 rastgele bit; sürüm (4) ve varyant (10xx) bitleri sabit.
    static thread_local std::mt19937_64 rng{ (static_cast<std::uint64_t>(std::random_device{}()) << 32) ^
                                             std::random_device{}() };
    std::uint64_t hi = rng(), lo = rng();
    hi = (hi & 0xFFFFFFFFFFFF0FFFull) | 0x0000000000004000ull;
    lo = (lo & 0x3FFFFFFFFFFFFFFFull) | 0x8000000000000000ull;
    char text[37];
    std::snprintf(text, sizeof(text), "%08x-%04x-%04x-%04x-%012llx",
                  static_cast<unsigned>(hi >> 32), static_cast<unsigned>((hi >> 16) & 0xFFFF),
                  static_cast<unsigned>(hi & 0xFFFF), static_cast<unsigned>(lo >> 48),
                  static_cast<unsigned long long>(lo & 0xFFFFFFFFFFFFull));
    return text;
}

} // namespace AssetMeta
