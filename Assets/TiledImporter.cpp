#include "Assets/TiledImporter.h"
#include "Scene/Scene.h"
#include "ECS/Components.h"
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
}

int TiledImporter::importTMJ(Scene& scene, const std::string& path,
                             std::string* err) {
    std::ifstream file(path);
    if (!file) { fail(err, "Dosya açılamadı: " + path); return 0; }

    json map;
    try { file >> map; }
    catch (const std::exception& ex) {
        fail(err, std::string("JSON parse hatasi: ") + ex.what()); return 0;
    }

    if (!map.contains("layers") || !map.contains("tilesets")) {
        fail(err, "Geçerli bir Tiled haritası değil ('layers'/'tilesets' yok).");
        return 0;
    }

    const float cell = map.value("tilewidth", 32.0f);

    // ── Tileset (ilk tileset kullanılır) ────────────────────────────────
    if (map["tilesets"].empty()) { fail(err, "Haritada tileset yok."); return 0; }
    const json& tsRef = map["tilesets"][0];
    int firstgid = tsRef.value("firstgid", 1);
    int nextFirstgid = (map["tilesets"].size() > 1)
                     ? map["tilesets"][1].value("firstgid", 1 << 28)
                     : (1 << 28);
    if (map["tilesets"].size() > 1)
        LOG_WARN("TiledImporter: haritada birden fazla tileset var; yalnız "
                 "ilki kullanılacak, diğerlerine ait kareler boş bırakılır.");

    json ts;                       // asıl tileset verisi (gömülü ya da .tsj)
    fs::path tsBaseDir = fs::path(path).parent_path();   // image çözümleme kökü
    if (tsRef.contains("source")) {
        fs::path src = tsBaseDir / tsRef["source"].get<std::string>();
        std::string ext = src.extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
        if (ext == ".tsx") {
            fail(err, "Harici .tsx (XML) tileset desteklenmiyor. Tiled'da tileset'i "
                      "JSON (.tsj) olarak kaydedin ya da 'Embed in Map' ile gomun.");
            return 0;
        }
        std::ifstream tf(src);
        if (!tf) { fail(err, "Tileset dosyası açılamadı: " + src.string()); return 0; }
        try { tf >> ts; }
        catch (const std::exception& ex) {
            fail(err, std::string("Tileset JSON hatasi: ") + ex.what()); return 0;
        }
        tsBaseDir = src.parent_path();     // image bu dosyaya göre görecelidir
    } else {
        ts = tsRef;                        // gömülü tileset
    }

    int columns   = std::max(1, ts.value("columns", 1));
    int tilecount = std::max(1, ts.value("tilecount", columns));
    int rows      = std::max(1, tilecount / columns);

    // ── Tileset görselini yükle ─────────────────────────────────────────
    unsigned int texID = 0;
    std::string texPathStr;
    if (ts.contains("image")) {
        fs::path img = (tsBaseDir / ts["image"].get<std::string>()).lexically_normal();
        texPathStr = img.generic_string();
        texID = AssetManager::loadTexture(texPathStr);
        if (!texID)
            LOG_WARN("TiledImporter: tileset görseli yüklenemedi: " << texPathStr
                     << " (harita yine de aktarılır, doku sonradan bağlanabilir)");
    }

    // ── Tile katmanları ─────────────────────────────────────────────────
    int imported = 0, skippedForeign = 0;
    for (const auto& layer : map["layers"]) {
        if (layer.value("type", "") != "tilelayer") continue;
        if (!layer.value("visible", true)) continue;            // gizli katmanı alma

        if (!layer.contains("data") || !layer["data"].is_array()) {
            fail(err, "Katman verisi CSV değil. Tiled'da Map > Map Properties > "
                      "'Tile Layer Format' ayarını CSV yapın.");
            return imported;
        }

        int w = layer.value("width",  map.value("width",  0));
        int h = layer.value("height", map.value("height", 0));
        if (w <= 0 || h <= 0) continue;

        Entity e = scene.createEntity(layer.value("name", std::string("Tilemap")));
        auto& tm = e.addComponent<TilemapComponent>();
        tm.width  = w;
        tm.height = h;
        tm.cellSize = cell;
        tm.tilesetColumns = columns;
        tm.tilesetRows    = rows;
        tm.tilesetPath    = texPathStr;
        tm.tilesetTexture = texID;
        tm.layer = std::clamp(imported, 0, 15);                 // katman sırası korunur
        tm.tint.a = layer.value("opacity", 1.f);

        // Tiled özel özelliği: katmana "colliders" (bool) eklenirse collider
        // üretimi ona göre ayarlanır. Dekor katmanları (çalı, bayrak...) için
        // colliders=false verin — oyuncu içlerinden geçebilsin.
        if (layer.contains("properties"))
            for (const auto& prop : layer["properties"])
                if (prop.value("name", "") == "colliders")
                    tm.generateColliders = prop.value("value", true);
        tm.tiles.reserve((size_t)w * h);

        for (const auto& raw : layer["data"]) {
            // Tiled: üst 3 bit flip bayrağı — temizle
            unsigned int g = raw.get<unsigned int>() & 0x0FFFFFFFu;
            int local = 0;
            if (g != 0) {
                if ((int)g >= firstgid && (int)g < nextFirstgid)
                    local = (int)g - firstgid + 1;
                else
                    skippedForeign++;                            // başka tileset'in karesi
            }
            tm.tiles.push_back(local);
        }
        tm.ensureSize();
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
}
