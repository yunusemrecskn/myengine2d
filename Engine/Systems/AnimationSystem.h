#pragma once
#include "Scene/Components/AnimationComponents.h"
#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <cstdint>
#include <string>
#include <vector>

class Scene;

// ══════════════════════════════════════════════════════════════════════════════
//  AnimationSystem — AnimationPlayer oynatması (bileşen: Scene/Components/AnimationComponents.h)
//
//  Scene::onUpdate script'lerden SONRA çalıştırır: aynı özelliği hem script
//  hem animasyon değiştiriyorsa animasyon kazanır (Godot ile aynı). Olay
//  iz'leri ve biten animasyonlar tarama bitince EventBus'a yayılır.
// ══════════════════════════════════════════════════════════════════════════════

// Olaylar (scene.events() ya da Script::onAnimationEvent / onAnimationFinished)
struct AnimationEvent    { entt::entity player; std::string animation; std::string name; };
struct AnimationFinished { entt::entity player; std::string animation; };

namespace Animation {

enum class ValueType : std::uint8_t { Float, Vec2, Color, Bool, Int };

struct PropertyInfo {
    const char* id;      // dosyada saklanan ad ("position")
    const char* label;   // editörde görünen ad ("Konum")
    const char* group;   // editör menüsündeki grup ("Dönüşüm")
    ValueType   type;
};

// Bilinen özellikler (shader parametreleri "shader:<uniform>" biçimindedir).
const std::vector<PropertyInfo>& properties();
bool        propertyType(const std::string& id, ValueType& out);
std::string propertyLabel(const std::string& id);
// Nesnede bu özelliği taşıyan bileşen var mı?
bool hasProperty(const entt::registry& reg, entt::entity e, const std::string& id);
bool getProperty(const entt::registry& reg, entt::entity e, const std::string& id, glm::vec4& out);
bool setProperty(entt::registry& reg, entt::entity e, const std::string& id, const glm::vec4& value);

// Hedef yolu: "" = oynatıcının kendisi, "Kol/El" = çocuk adları, ".." = ebeveyn.
entt::entity resolve(const entt::registry& reg, entt::entity player, const std::string& path);
// resolve'un tersi (editör): hedef oynatıcının altında değilse boş değil, "?" döner.
std::string pathTo(const entt::registry& reg, entt::entity player, entt::entity target);

// Geçiş eğrisi (0..1 → 0..1).
float ease(AnimEase e, float t);
// İzin t saniyedeki değeri. Anahtar yoksa false.
bool sample(const AnimTrack& track, float t, ValueType type, glm::vec4& out);

// Oynatma
bool play(AnimationPlayerComponent& player, const std::string& name, bool restart = false);
void stop(AnimationPlayerComponent& player, bool resetToStart = false);
void update(Scene& scene, float dt);
// Animasyonu belirli zamanda uygular (editör önizlemesi; olay yaymaz).
void apply(entt::registry& reg, entt::entity player, const AnimationClip& clip, float time);

}  // namespace Animation
