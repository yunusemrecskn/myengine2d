#include "Scene/Import/TiledImporter.h"
#include "Scene/Scene.h"
#include "Scene/Components/Components.h"
#include "Scene/Autotile.h"
#include "Assets/AssetManager.h"
#include "Core/Log.h"
#include "nlohmann/json.hpp"
#include <filesystem>
#include <fstream>
#include <algorithm>

using json = nlohmann::json;
namespace fs = std::filesystem;

namespace {
    void fail(std::string* err, const std::string& msg) {
        if (err) *err = msg;
        LOG_ERROR("TiledImporter: " << msg);
    }

    // Doku yolu projeye (çalışma dizinine) göreli yazılır: sahne başka bir
    // makinede ve dışa aktarılan oyunun paketinde de çözülsün.
    std::string projectRelative(const fs::path& file) {
        std::error_code ec;
        const fs::path absolute = fs::weakly_canonical(file, ec);
        const fs::path root = fs::weakly_canonical(fs::current_path(ec), ec);
        if (!ec && !absolute.empty() && !root.empty()) {
            const fs::path rel = absolute.lexically_relative(root);
            if (!rel.empty() && !rel.is_absolute() && *rel.begin() != "..") return rel.generic_u8string();
        }
        return file.lexically_normal().generic_u8string();
    }

    // Tiled tam sayı alanları: yoksa ya da türü yanlışsa varsayılan.
    int intField(const json& o, const char* key, int fallback) {
        const auto it = o.find(key);
        return it != o.end() && it->is_number() ? it->get<int>() : fallback;
    }
}

int TiledImporter::importTMJ(Scene& scene, const std::string& path,
                             std::string* err) {
    std::ifstream file(fs::u8path(path), std::ios::binary);
    if (!file) { fail(err, "Dosya açılamadı: " + path); return 0; }

    json map;
    try { file >> map; }
    catch (const std::exception& ex) {
        fail(err, std::string("JSON okunamadı: ") + ex.what()); return 0;
    }

    if (!map.is_object() || !map.contains("layers") || !map["layers"].is_array() ||
        !map.contains("tilesets") || !map["tilesets"].is_array()) {
        fail(err, "Geçerli bir Tiled haritası değil ('layers'/'tilesets' yok).");
        return 0;
    }
    if (map.value("infinite", false)) {
        fail(err, "Sonsuz (infinite) haritalar desteklenmiyor. Tiled'da Map > Map Properties > "
                  "'Infinite' seçeneğini kapatıp yeniden kaydedin.");
        return 0;
    }

    // Yarıda kalan aktarım sahneye yarım katman bırakmasın.
    std::vector<entt::entity> created;
    auto rollback = [&] {
        for (entt::entity e : created)
            if (scene.getRegistry().valid(e)) scene.destroyEntity(Entity{ e, &scene });
    };

    try {
        const float cell = static_cast<float>(std::max(1, intField(map, "tilewidth", 32)));

        // ── Tileset (ilk tileset kullanılır) ────────────────────────────
        if (map["tilesets"].empty()) { fail(err, "Haritada tileset yok."); return 0; }
        const json& tsRef = map["tilesets"][0];
        const int firstgid = intField(tsRef, "firstgid", 1);
        const int nextFirstgid = map["tilesets"].size() > 1
                               ? intField(map["tilesets"][1], "firstgid", 1 << 28) : (1 << 28);
        if (map["tilesets"].size() > 1)
            LOG_WARN("TiledImporter: haritada birden fazla tileset var; yalnız "
                     "ilki kullanılacak, diğerlerine ait kareler boş bırakılır.");

        json ts;                       // asıl tileset verisi (gömülü ya da .tsj)
        fs::path tsBaseDir = fs::u8path(path).parent_path();   // image çözümleme kökü
        if (tsRef.contains("source")) {
            const fs::path src = tsBaseDir / fs::u8path(tsRef.at("source").get<std::string>());
            std::string ext = src.extension().string();
            std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
            if (ext == ".tsx") {
                fail(err, "Harici .tsx (XML) tileset desteklenmiyor. Tiled'da tileset'i "
                          "JSON (.tsj) olarak kaydedin ya da 'Embed in Map' ile gömün.");
                return 0;
            }
            std::ifstream tf(src, std::ios::binary);
            if (!tf) { fail(err, "Tileset dosyası açılamadı: " + src.u8string()); return 0; }
            tf >> ts;
            tsBaseDir = src.parent_path();     // image bu dosyaya göre görecelidir
        } else {
            ts = tsRef;                        // gömülü tileset
        }

        const int columns   = std::max(1, intField(ts, "columns", 1));
        const int tilecount = std::max(1, intField(ts, "tilecount", columns));
        const int rows      = std::max(1, (tilecount + columns - 1) / columns);

        // ── Tileset görselini yükle ─────────────────────────────────────
        unsigned int texID = 0;
        std::string texPathStr;
        if (ts.contains("image") && ts["image"].is_string()) {
            texPathStr = projectRelative(tsBaseDir / fs::u8path(ts["image"].get<std::string>()));
            texID = AssetManager::loadTexture(texPathStr);
            if (!texID)
                LOG_WARN("TiledImporter: tileset görseli yüklenemedi: " << texPathStr
                         << " (harita yine de aktarılır, doku sonradan bağlanabilir)");
        }

        // ── Karo ayarları: animasyon ve özellikler (C3.1) ──────────────
        if (!texPathStr.empty() && ts.contains("tiles") && ts["tiles"].is_array()) {
            Autotile::Tileset settings;
            Autotile::load(texPathStr, settings);   // var olan terrain'ler korunur
            int withSettings = 0;
            for (const json& tile : ts["tiles"]) {
                if (!tile.is_object() || !tile.contains("id") || !tile["id"].is_number_integer()) continue;
                const int gid = tile["id"].get<int>() + 1;
                if (gid <= 0 || gid > columns * rows) continue;
                Autotile::TileInfo info = settings.info(gid);
                if (const auto anim = tile.find("animation"); anim != tile.end() && anim->is_array()) {
                    info.frames.clear();
                    double total = 0.0;
                    for (const json& f : *anim) {
                        if (!f.is_object()) continue;
                        info.frames.push_back(intField(f, "tileid", 0) + 1);
                        total += std::max(1, intField(f, "duration", 100));
                    }
                    // Tiled kare başına süre verir; motor tek hız kullanır (ortalama).
                    if (!info.frames.empty()) info.fps = static_cast<float>(1000.0 * info.frames.size() / total);
                }
                if (const auto props = tile.find("properties"); props != tile.end() && props->is_array())
                    for (const json& prop : *props) {
                        if (!prop.is_object() || !prop.contains("value")) continue;
                        const std::string name = prop.value("name", std::string());
                        const json& value = prop["value"];
                        if (name.empty()) continue;
                        if (name == "shape" && value.is_string()) info.shape = Autotile::shapeFromName(value.get<std::string>());
                        else if (name == "shadow" && value.is_boolean()) info.shadow = value.get<bool>();
                        else if (value.is_string()) info.props[name] = value.get<std::string>();
                        else if (value.is_primitive() && !value.is_null()) info.props[name] = value.dump();
                    }
                if (!info.isDefault()) {
                    settings.tiles[gid] = std::move(info);
                    ++withSettings;
                }
            }
            std::string saveError;
            if (withSettings > 0 && !Autotile::save(texPathStr, settings, &saveError))
                LOG_WARN("TiledImporter: karo ayarları yazılamadı: " << saveError);
            else if (withSettings > 0)
                LOG_INFO("TiledImporter: " << withSettings << " karonun animasyonu/özellikleri aktarıldı.");
        }

        // ── Tile katmanları ─────────────────────────────────────────────
        int imported = 0, skippedForeign = 0;
        for (const auto& layer : map["layers"]) {
            if (!layer.is_object() || layer.value("type", "") != "tilelayer") continue;
            if (!layer.value("visible", true)) continue;            // gizli katmanı alma

            if (!layer.contains("data") || !layer["data"].is_array()) {
                rollback();
                fail(err, "Katman verisi CSV değil. Tiled'da Map > Map Properties > "
                          "'Tile Layer Format' ayarını CSV yapın.");
                return 0;
            }

            const int w = intField(layer, "width",  intField(map, "width",  0));
            const int h = intField(layer, "height", intField(map, "height", 0));
            if (w <= 0 || h <= 0) continue;

            Entity e = scene.createEntity(layer.value("name", std::string("Tilemap")));
            created.push_back(e.getHandle());
            auto& tm = e.addComponent<TilemapComponent>();
            tm.width  = w;
            tm.height = h;
            tm.cellSize = cell;
            tm.tilesetColumns = columns;
            tm.tilesetRows    = rows;
            tm.tilesetPath    = texPathStr;
            tm.tilesetTexture = texID;
            tm.layer = std::clamp(imported, 0, 15);                 // katman sırası korunur
            tm.tint.a = std::clamp(layer.value("opacity", 1.f), 0.f, 1.f);

            // Tiled özel özelliği: katmana "colliders" (bool) eklenirse collider
            // üretimi ona göre ayarlanır. Dekor katmanları (çalı, bayrak...) için
            // colliders=false verin — oyuncu içlerinden geçebilsin.
            if (const auto props = layer.find("properties"); props != layer.end() && props->is_array())
                for (const auto& prop : *props)
                    if (prop.is_object() && prop.value("name", "") == "colliders" &&
                        prop.contains("value") && prop["value"].is_boolean())
                        tm.generateColliders = prop["value"].get<bool>();

            tm.tiles.reserve(static_cast<size_t>(w) * static_cast<size_t>(h));
            for (const auto& raw : layer["data"]) {
                // Tiled: üst 3 bit flip bayrağı — temizle
                const unsigned int g = raw.is_number() ? raw.get<unsigned int>() & 0x0FFFFFFFu : 0u;
                int local = 0;
                if (g != 0) {
                    if (static_cast<int>(g) >= firstgid && static_cast<int>(g) < nextFirstgid)
                        local = static_cast<int>(g) - firstgid + 1;
                    else
                        skippedForeign++;                            // başka tileset'in karesi
                }
                tm.tiles.push_back(local);
            }
            // Boyu uymayan veri kırpılır ya da boş hücrelerle tamamlanır (sıfırlanmaz).
            tm.tiles.resize(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
            imported++;
        }

        if (imported == 0) {
            fail(err, "Haritada görünür tile katmanı bulunamadı.");
            return 0;
        }
        if (skippedForeign > 0 && err)
            *err = std::to_string(skippedForeign) +
                   " hücre başka tileset'e aitti, boş bırakıldı.";

        LOG_INFO("TiledImporter: " << imported << " katman aktarıldı (" << path << ")");
        return imported;
    } catch (const std::exception& ex) {
        rollback();
        fail(err, std::string("Tiled dosyası beklenmeyen biçimde: ") + ex.what());
        return 0;
    }
}
