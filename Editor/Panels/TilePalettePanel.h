#pragma once
#include <entt/entt.hpp>

class Scene;

// ══════════════════════════════════════════════════════════════════════════════
//  TilePalettePanel — Tileset kare seçici + harita araçları
//
//  Seçili entity'de Tilemap varsa tileset görselini kare kare paletler;
//  bir kareye tıkla → viewport'ta "Boyama modu" ile sol tık boyar,
//  Shift (veya Silgi) siler. Fırça 1-4 hücre. Harita boyutu buradan
//  yeniden boyutlandırılır (içerik korunur).
//
//  Boyamanın kendisi EditorApp::paintTiles'ta (viewport fare olaylarına
//  erişim orada); bu panel yalnız DURUMU (gid/fırça/mod) tutar ve UI çizer.
// ══════════════════════════════════════════════════════════════════════════════
class TilePalettePanel {
public:
    // true dönerse haritada YAPISAL değişiklik oldu (boyut/temizle)
    // → EditorApp geçmişe (undo) kaydeder.
    bool draw(Scene* scene, entt::entity selected, bool* open = nullptr);

    // Viewport boyama durumu (EditorApp okur)
    bool paintMode = false;
    bool eraser    = false;
    int  brush     = 1;      // fırça kenarı (hücre)
    int  gid       = 1;      // seçili kare (1 tabanlı; 0 = silgi)
};
