#pragma once
#include <map>
#include <string>
#include <vector>

struct TilemapComponent;

// ══════════════════════════════════════════════════════════════════════════════
//  Autotile — terrain ile karo boyama (Faz C0-1; Godot terrain sets karşılığı)
//
//  Bir terrain, komşuluk maskesine göre hangi karonun konacağını söyler:
//  zemin boyanınca kenar, köşe ve iç karolar kendiliğinden seçilir. Boyanan
//  ya da silinen hücreyle birlikte 8 komşusu da yeniden seçilir.
//
//  Modlar:
//    Sides  — 4 komşu (K=1, D=2, G=4, B=8): 16 karo. Basit kenar setleri.
//    Blob   — 8 komşu (K=1, KD=2, D=4, GD=8, G=16, GB=32, B=64, KB=128); köşe
//             yalnız iki yanındaki kenar da doluysa sayılır: 47 farklı karo.
//             Godot'nun "köşe ve kenar eşleştir" kipi.
//  Bir maskeye birden çok karo verilebilir (çeşit): hücrenin konumundan
//  seçilir, yeniden boyamada değişmez.
//
//  Terrain'ler karo görselinin yanındaki dosyadadır ve o görseli kullanan
//  bütün haritalarda geçerlidir:  art/tiles.png → art/tiles.tileset.json
//      { "format": 1, "terrains": [ { "name": "Taş", "mode": "sides",
//        "tiles": { "0": [1], "1": [2], ..., "15": [17, 18, 19] },
//        "extraFull": [33, 34] } ] }                     (extraFull isteğe bağlı)
// ══════════════════════════════════════════════════════════════════════════════
namespace Autotile {

enum class Mode { Sides, Blob };

struct Terrain {
    std::string name;
    Mode        mode = Mode::Sides;
    // maske → karolar (gid, 1 tabanlı). İlki asıl karo, diğerleri çeşittir.
    std::map<int, std::vector<int>> tiles;
    // Harita dışındaki komşu dolu sayılır (kenara dayanan zemin kapanmaz).
    bool outsideIsTerrain = true;
    // Elle konan dolu karolar (ör. derinlikte koyu iç dolgu): terrain sayılır,
    // dolu kaldıkça korunur; boyama bunları seçmez.
    std::vector<int> extraFull;

    // Bu karo terrain'in karolarından biri mi (extraFull dahil)?
    bool contains(int gid) const;
    // Maskenin karosu: tam eşleşme, yoksa en yakın tanımlı maske (Blob'da
    // köşesiz hali), yoksa dolu karo. Çeşit hücre konumundan seçilir.
    int tileFor(int mask, int col, int row) const;
    bool empty() const { return tiles.empty(); }
};

struct Tileset {
    std::vector<Terrain> terrains;
    const Terrain* find(const std::string& name) const;
    Terrain*       find(const std::string& name);
};

// Mod için geçerli maskeler (Sides: 0..15; Blob: 47 maske, artan sırada).
const std::vector<int>& masks(Mode mode);
// Dolu (bütün komşuları terrain) maske: Sides 15, Blob 255.
int fullMask(Mode mode);
const char* modeName(Mode mode);   // "sides" / "blob"

// Sides düzeninde sıralı 16 karo: maske m → firstGid + m (Son Fener gibi setler).
Terrain sidesSequential(const std::string& name, int firstGid);

// Hücrenin komşuluk maskesi (hücre ne olursa olsun komşulara bakar).
int maskAt(const TilemapComponent& map, int col, int row, const Terrain& terrain);

// Hücreyi terrain ile boyar / terrain'den siler ve çevresini yeniden seçer.
// Dikdörtgen biçimleri bir fırça darbesidir (uçlar dahil).
void paint(TilemapComponent& map, int col, int row, const Terrain& terrain);
void erase(TilemapComponent& map, int col, int row, const Terrain& terrain);
void paintRect(TilemapComponent& map, int col0, int row0, int col1, int row1, const Terrain& terrain);
void eraseRect(TilemapComponent& map, int col0, int row0, int col1, int row1, const Terrain& terrain);
// Bölgedeki terrain hücrelerinin karolarını yeniden seçer (terrain değişince).
void refresh(TilemapComponent& map, const Terrain& terrain);

// ── Araç bölgeleri (editörün çizgi/dikdörtgen/dolgu araçları, script'ler) ──
struct Cell { int col = 0, row = 0; };
// İki hücre arasındaki düz çizgi (uçlar dahil, köşegen adımlarla).
std::vector<Cell> lineCells(int col0, int row0, int col1, int row1);
// Dolgu bölgesi: hücreden dört yönde ulaşılan, onunla aynı karoyu taşıyan
// hücreler. Terrain verilir ve hücre terrain'deyse terrain'in bütün karoları
// aynı sayılır (kenar ve köşe karoları tek bölge). Harita dışı: boş liste.
std::vector<Cell> floodRegion(const TilemapComponent& map, int col, int row,
                              const Terrain* terrain = nullptr);
// Hücreleri terrain ile boyar / terrain'den siler ve çevrelerini yeniden seçer.
void paintCells(TilemapComponent& map, const std::vector<Cell>& cells, const Terrain& terrain);
void eraseCells(TilemapComponent& map, const std::vector<Cell>& cells, const Terrain& terrain);

// ── Dosya ────────────────────────────────────────────────────────────────
std::string sidecarPath(const std::string& tilesetImage);
// Yoksa false ve boş Tileset (hata değildir). Bozuksa false ve error.
bool load(const std::string& tilesetImage, Tileset& out, std::string* error = nullptr);
bool save(const std::string& tilesetImage, const Tileset& tileset, std::string* error = nullptr);

// Görselin terrain'leri (yüklenir ve önbelleğe alınır; save önbelleği yeniler).
// Script'ten: Autotile::paint(harita, sütun, satır, *Autotile::tilesetFor(yol).find("Taş"))
const Tileset& tilesetFor(const std::string& tilesetImage);

} // namespace Autotile
