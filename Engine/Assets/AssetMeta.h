#pragma once
#include "RHI/RHITypes.h"   // TextureFilter
#include <string>

// ══════════════════════════════════════════════════════════════════════════════
//  AssetMeta — varlığın yan dosyası (C1.3): kalıcı kimlik ve içe aktarma ayarı
//
//  art/oyuncu.png → art/oyuncu.png.meta
//      { "format": 1, "uuid": "9f3c…", "texture": { "filter": "pixel" } }
//  Dosya yalnız bir ayar varsayılandan farklı olunca yazılır (projeler yüzlerce
//  yan dosyayla dolmasın); yoksa her şey varsayılandır. UUID dosya ilk
//  yazıldığında üretilir ve dosya taşınsa da değişmez (editörün yeniden
//  adlandırma/taşıma işlemleri için).
//  Doku filtresi:
//    Varsayılan — küçültürken mipmap'li yumuşak, büyütürken keskin (çoğu sprite)
//    Piksel     — her zaman keskin, mipmap yok (piksel sanatı: bulanıklık yok)
//    Yumuşak    — büyütürken de yumuşak (fotoğraf, büyük arka plan)
//  Sprite'ın kendi "Filtre" ayarı (Doku/Keskin/Yumuşak) bunun üstüne yazar.
// ══════════════════════════════════════════════════════════════════════════════
namespace AssetMeta {

enum class TextureImport { Default, Pixel, Smooth };

struct Meta {
    std::string   uuid;
    TextureImport texture = TextureImport::Default;
    bool isDefault() const { return texture == TextureImport::Default; }
};

std::string metaPath(const std::string& assetPath);
// Yoksa varsayılanlar (uuid boş) ve false. Paketli oyunda paketten okunur.
bool load(const std::string& assetPath, Meta& out);
// Varsayılansa ve uuid yoksa yazmaz (var olanı siler). uuid boşsa üretir.
bool save(const std::string& assetPath, Meta meta);
std::string newUuid();

const char* importName(TextureImport mode);   // "default" / "pixel" / "smooth"
// Dokunun RHI ayarı (filtre + mipmap).
void textureSettings(TextureImport mode, TextureFilter& filter, bool& mipmaps);

} // namespace AssetMeta
