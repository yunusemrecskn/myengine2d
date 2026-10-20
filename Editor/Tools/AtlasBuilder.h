#pragma once
#include "Core/VirtualFS.h"   // PakWriter::Entry
#include <glm/glm.hpp>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  AtlasBuilder — dışa aktarmada sprite atlası (C3.4b)
//
//  Çizici bir partide en çok 15 doku taşır; aynı katmanda çok sayıda farklı
//  küçük görsel karışınca parti bölünür (render bench "multitex": 10 bin
//  sprite, 24 doku → 715 çizim). Dışa aktarma küçük sprite görsellerini atlas
//  sayfalarına paketler; oyun bu yollara atlasın bölgesini gösteren bir doku
//  görünümü verir (AssetManager::loadAtlas). Sahne dosyaları değişmez.
//
//  Yalnız güvenle taşınabilen görseller girer: sahne ve prefab'larda yalnız
//  Sprite dokusu olarak kullanılan (shader materyali, normal haritası, tekrar
//  eden sarma yok), başka hiçbir bileşende, ayar dosyasında ya da script
//  kaynağında adı geçmeyen, kenarı en çok 512 piksel PNG'ler.
// ══════════════════════════════════════════════════════════════════════════════
namespace AtlasBuilder {

struct Rect { int x = 0, y = 0, w = 0, h = 0; };
struct Placement { int page = -1; Rect rect; };   // rect: görselin kendisi (pay hariç)

// Raf paketleme (saf): büyükten küçüğe satırlara dizer, sığmayan yeni sayfaya
// geçer; padding her kenardaki pay. Sayfadan büyük görsel yerleşmez (page -1).
std::vector<Placement> pack(const std::vector<glm::ivec2>& sizes, int pageSize, int padding, int& pageCount);

using Assets = std::vector<std::pair<std::string, std::filesystem::path>>;   // (paketteki yol, dosya)

// Atlasa girebilecek görseller (paketteki yollar, sıralı). why: elenenlerin nedeni (isteğe bağlı).
std::vector<std::string> eligible(const std::filesystem::path& projectRoot, const Assets& assets,
                                  int maxSide = 512, std::vector<std::string>* why = nullptr);

struct Result {
    std::vector<PakWriter::Entry> entries;   // atlas/atlasN.png + atlas/atlas.json
    std::vector<std::string> packed;         // atlasa giren yollar (paketten çıkarılır)
    int pages = 0;
};
// Uygun görsel ikiden azsa atlas kurulmaz (true, boş sonuç).
bool build(const std::filesystem::path& projectRoot, const Assets& assets, Result& out, std::string& error);

} // namespace AtlasBuilder
