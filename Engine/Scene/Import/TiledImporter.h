#pragma once
#include <string>
class Scene;

// ══════════════════════════════════════════════════════════════════════════════
//  TiledImporter — Tiled Map Editor .tmj (JSON) içe aktarıcı
//
//  Desteklenen: CSV kodlu tile katmanları, haritaya gömülü tileset VEYA
//  harici .tsj (JSON) tileset. Her görünür tile katmanı için sahnede bir
//  Tilemap entity'si oluşturur (katman sırası korunur, opaklık tint.a olur).
//
//  Desteklenmeyen (anlaşılır hata mesajıyla reddedilir):
//    • base64/zlib kodlu katman verisi → Tiled'da "Tile Layer Format: CSV" seçin
//    • .tsx (XML) tileset → Tiled'da tileset'i JSON olarak kaydedin ya da gömün
//
//  Tiled → motor eşlemesi:
//    • Harita kökeni (0,0) = ilk entity'nin transform.position'ı (sol-üst).
//    • Tiled'ın firstgid'li global gid'leri, motorun 1 tabanlı yerel gid'ine
//      çevrilir; flip bayrakları (üst 3 bit) temizlenir.
//    • Katman özel özelliği "colliders" (bool): false ise o katman için
//      Play'de collider üretilmez (dekor katmanları böyle işaretlenir).
//    • Karo setindeki karo animasyonları ve karo özellikleri karo görselinin
//      .tileset.json dosyasına yazılır (Autotile::TileInfo; terrain'lere
//      dokunulmaz). "shape" (full, none, oneway, halfTop, halfBottom,
//      slopeRight, slopeLeft) ve "shadow" (bool) özellikleri karo ayarıdır.
// ══════════════════════════════════════════════════════════════════════════════
class TiledImporter {
public:
    // Dönen değer: içe aktarılan katman sayısı. 0 = hata (err doldurulur).
    static int importTMJ(Scene& scene, const std::string& path,
                         std::string* err = nullptr);
};
