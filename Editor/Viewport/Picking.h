#pragma once
#include "Editor/UI/EditorWidgets.h"
#include "Scene/Components/Components.h"
#include <entt/entt.hpp>
#include <glm/glm.hpp>

// ══════════════════════════════════════════════════════════════════════════════
//  Picking — sahne görünümünde bir nesnenin kapladığı alan ve seçimi (Faz B10c)
//
//  Saf işlevler: yalnız kayıt defterini okur, ImGui ve editör durumu bilmez
//  (testlerden doğrudan çağrılır). Editör seçim çerçevesini, gizmo tutamaçlarını
//  ve tıklanan nesneyi bunlarla bulur.
// ══════════════════════════════════════════════════════════════════════════════
namespace Picking {

// Nesnenin sahnede kapladığı dikdörtgen (dünya birimi; dönüş derece).
struct VisualBounds {
    glm::vec2 center{ 0.f, 0.f };
    glm::vec2 size{ 0.f, 0.f };
    float     rotationDeg = 0.f;
    int       layer = 0;
};

// Nesnenin dünyadaki konum/açı/ölçeği (ağaçtaki nesnede ebeveynler dahil).
struct EditorPose { glm::vec2 position; float rotationDeg; glm::vec2 scale; };
EditorPose poseOf(const entt::registry& reg, entt::entity e, const TransformComponent& t);

// Metnin kutusu. Konum, ortalanmamış metinde sol üst köşe, ortalanmışta merkez.
bool textBox(const TextComponent& txt, glm::vec2 pos, VisualBounds& out, float scaleMul = 1.f);
// Ekrana sabit nesne: HUD metni ya da arayüz kutusu (kamerayla kaymaz).
bool isScreenSpace(const entt::registry& reg, entt::entity e);
// Kapsayıcının dizdiği arayüz nesnesi (elle taşınmaz).
bool uiManaged(const entt::registry& reg, entt::entity e);
// Sahnede tıklanarak seçilebilen arayüz nesnesi (görünür ve bir görseli var).
bool uiPickable(const entt::registry& reg, entt::entity e);
// Ekrana sabit nesnenin kutusu, görüntünün piksel uzayında (sol alt köken, y yukarı).
bool hudBounds(const entt::registry& reg, entt::entity e, const glm::vec2& viewSize, VisualBounds& out);
// Görünür kapsamı olmayan nesnede (boş nesne, kamera, ses...) false: bunlar
// sahnede küçük bir ikonla gösterilir ve o ikondan seçilir.
bool visualBounds(const entt::registry& reg, entt::entity e, VisualBounds& out);
bool insideBox(const VisualBounds& b, const glm::vec2& p);
// Görünmeyen nesnenin sahnedeki ikonu.
EditorUI::Icon markerIcon(const entt::registry& reg, entt::entity e);
// Gizmo tutamaçlarının yarı boyutu: sprite'ta görselin kenarı, diğerlerinde sabit kutu.
glm::vec2 gizmoHalfSize(const entt::registry& reg, entt::entity e);
// Gizmo dünya uzayında çalışır: ağaçtaki nesne için dünya dönüşümlü vekil kurulur,
// gizmo onu değiştirince sonuç yerel dönüşüme geri yazılır.
TransformComponent worldProxy(const entt::registry& reg, entt::entity e);
void applyWorldProxy(entt::registry& reg, entt::entity e, const TransformComponent& proxy);

// İmlecin altındaki nesne. world: dünya noktası; hud: aynı noktanın görüntü
// piksel uzayındaki yeri (sol alt köken); markerRadius: görünmeyen nesnenin
// ikonunun dünya birimindeki yarıçapı. Öncelik: arayüz (çizim sırasıyla) >
// ekran metni > görünmeyen nesnenin ikonu > çizim katmanı yüksek olan;
// eşitlikte küçük olan kazanır. Prefab'ın iç parçası örneğin kökünü seçer.
entt::entity pick(const entt::registry& reg, const glm::vec2& world, const glm::vec2& hud,
                  const glm::vec2& viewSize, float markerRadius);

// Kutu seçimi (C2.1): dünya dikdörtgenine (iki köşe, sıra fark etmez) değen
// nesneler — görseli olanın döndürülmüş kutusu, olmayanın konumu. Ekrana sabit
// ve gizli nesneler alınmaz; prefab'ın iç parçası örneğin kökünü verir.
std::vector<entt::entity> pickBox(const entt::registry& reg, const glm::vec2& a, const glm::vec2& b);

} // namespace Picking
