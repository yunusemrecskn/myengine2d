#pragma once
#include <entt/entt.hpp>
#include <glm/glm.hpp>

class Scene;
struct TwoBoneIKComponent;

// İki kemikli IK (Scene/Components/IKComponents.h). Sahnenin "ik" sistemi:
// animasyonlardan sonra, script'lerin onLateUpdate'inden ve kameradan önce
// çalışır; animasyonun verdiği pozun üstüne yazar (weight ile karışır).
namespace TwoBoneIK {

// Saf çözüm (dünya uzayında): omuz S, kemik boyları l1 ve l2, hedef T.
// Dirseğin yeni konumu ve ucun ulaştığı nokta döner. flip bükülme yönünü
// değiştirir. Hedef erişim dışındaysa kol hedefe doğru düz uzanır (ya da
// içeri katlanır); reached o zaman false.
struct Solution {
    glm::vec2 elbow{ 0.f };
    glm::vec2 tip{ 0.f };
    bool      reached = false;
};
Solution solve(glm::vec2 shoulder, float l1, float l2, glm::vec2 target, bool flip);

// Bir IK zincirini çözüp omuzun ve dirseğin yerel dönüşünü yazar.
// Zincir eksikse (dirsek ya da uç yok) false.
bool apply(Scene& scene, entt::entity root, TwoBoneIKComponent& ik);

void update(Scene& scene, float dt);

} // namespace TwoBoneIK
