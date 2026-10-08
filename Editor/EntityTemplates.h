#pragma once
#include "Editor/EditorWidgets.h"
#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <string>

class Scene;

// ══════════════════════════════════════════════════════════════════════════════
//  EntityTemplates — Hazır nesneler ve hazır sahneler
//
//  "Yeni nesne" menüsü Hiyerarşi'nin + düğmesinde ve sahnedeki sağ tık
//  menüsünde AYNIDIR; nesne istenen noktada (görünen alanın ortası ya da
//  tıklanan yer) oluşur. Hazır sahneler "Yeni Sahne" penceresindeki
//  şablonlardır. Hiçbiri belirli bir oyunu ya da script'i varsaymaz.
// ══════════════════════════════════════════════════════════════════════════════
namespace EntityTemplates {

enum class Kind {
    Empty, Sprite, Text, HudText, Camera,
    PhysicsBox, Platform, Trigger, Character, OneWayPlatform,
    Particles, Tilemap, GPUFire, GPURain, GPUBurst, MiniMap,
    Light, Occluder,
    Polygon, Line,
    // Arayüz (UI): ekrana sabit, çapalı kutular
    UIPanel, UILabel, UIButton, UIImage, UIProgress, UISlider, UICheckBox,
    UIVBox, UIHBox, UIMenu,
};

// Arayüz nesnesi mi (seçili arayüz nesnesinin içine eklenir)?
bool isUIKind(Kind kind);
// create + arayüz nesnesi seçili bir panelin/kapsayıcının içine konur (Godot gibi).
entt::entity createFor(Scene& scene, Kind kind, const glm::vec2& position, entt::entity selected);
// Arayüz nesnesinin ikonu (arayüz değilse false).
bool uiIcon(const entt::registry& reg, entt::entity e, EditorUI::Icon& out);
// Metin şablonları için projedeki font (kökteki tercih edilir; yoksa boş).
std::string defaultFontPath();

// Nesne oluşturur ve seçilmesi için döndürür.
entt::entity create(Scene& scene, Kind kind, const glm::vec2& position);

// Kategorilere ayrılmış menü öğelerini çizer (açık bir popup/menü içinde).
// Bir öğe seçildiyse chosen yazılır ve true döner.
bool drawMenu(Kind& chosen);

// ── Hazır sahneler ─────────────────────────────────────────────────────────
enum class SceneKind { Empty, Platformer, TopDown, Menu, COUNT };

struct SceneInfo {
    const char*   title;
    const char*   description;
    EditorUI::Icon icon;
};
const SceneInfo& sceneInfo(SceneKind kind);

// Boş bir sahneyi şablona göre doldurur (kamera her şablonda vardır).
void buildScene(Scene& scene, SceneKind kind);

} // namespace EntityTemplates
