#pragma once
#include "Scene/Autotile.h"
#include <entt/entt.hpp>
#include <string>

class Scene;
struct TilemapComponent;

// ══════════════════════════════════════════════════════════════════════════════
//  TilePalettePanel — Tileset kare seçici + harita araçları
//
//  Seçili entity'de Tilemap varsa tileset görselini kare kare paletler;
//  bir kareye tıkla → viewport'ta "Boyama modu" ile sol tık boyar,
//  Shift (veya Silgi) siler. Fırça 1-4 hücre. Harita boyutu buradan
//  yeniden boyutlandırılır (içerik korunur).
//
//  Terrain fırçası (Scene/Autotile): karo setinin terrain'lerinden biri
//  seçiliyse boyama kenar/köşe karolarını kendiliğinden seçer. Terrain'ler
//  burada oluşturulur ve düzenlenir (maske yuvasına paletten karo atanır);
//  karo görselinin yanındaki .tileset.json dosyasına yazılır.
//
//  Boyamanın kendisi EditorApp::paintTiles'ta (viewport fare olaylarına
//  erişim orada); bu panel yalnız DURUMU (gid/fırça/mod) tutar ve UI çizer.
// ══════════════════════════════════════════════════════════════════════════════
class TilePalettePanel {
public:
    // true dönerse haritada YAPISAL değişiklik oldu (boyut/temizle/terrain
    // yeniden seçimi) → EditorApp geçmişe (undo) kaydeder.
    bool draw(Scene* scene, entt::entity selected, bool* open = nullptr);

    // Boyamada kullanılacak terrain (karo fırçasıysa nullptr).
    const Autotile::Terrain* activeTerrain(const TilemapComponent& map);

    // Boyama aracı: fırça sürükledikçe boyar; çizgi ve dikdörtgen sürüklenip
    // bırakınca, dolgu tıklayınca bitişik aynı karoları (Godot: kova).
    enum class Tool { Brush, Line, Rect, Fill };

    // Viewport boyama durumu (EditorApp okur)
    bool paintMode = false;
    bool eraser    = false;
    Tool tool      = Tool::Brush;
    int  brush     = 1;      // fırça kenarı (hücre; fırça ve çizgi)
    int  gid       = 1;      // seçili kare (1 tabanlı; 0 = silgi)
    std::string terrain;     // seçili terrain adı (boş: karo fırçası)

private:
    // Haritanın karo görselinin terrain'leri (görsel değişince yeniden yüklenir).
    void syncTileset(const TilemapComponent& map);
    // Terrain bölümü; değişiklik olduysa true (harita yeniden seçildi).
    bool drawTerrains(TilemapComponent& map);
    bool saveTileset(TilemapComponent& map);

    std::string       m_tilesetPath;
    Autotile::Tileset m_tileset;
    std::string       m_error;
    bool              m_editTerrain = false;   // maske yuvaları görünür
    int               m_slot = -1;             // düzenlenen maske (yuva)
    char              m_newName[64] = "Zemin";
    int               m_newMode = 0;           // 0 Kenar 16, 1 Blob 47
    bool              m_newSequential = true;  // Kenar 16: seçili karodan sıralı
};
