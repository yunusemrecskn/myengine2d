#pragma once
#include "Scene/Components/AnimationTreeComponent.h"
#include <entt/entt.hpp>
#include <string>

class Scene;

// ══════════════════════════════════════════════════════════════════════════════
//  AnimationTree sistemi — durum makinesi (bileşen: Scene/Components/AnimationTreeComponent.h)
//
//  update: script'lerden SONRA, animasyonlardan ÖNCE çalışır: script'lerin bu
//  karede yazdığı parametrelerle geçişler denenir, yeni durumun animasyonu
//  aynı karede oynamaya başlar. Kullanılmayan tetikler kare sonunda kapanır.
//  blend: AnimationPlayer'dan SONRA çalışır: çapraz geçişte çıkılan animasyon
//  ve 1D karışımın ikinci noktası, uygulanmış değerlerin üstüne ağırlıkla karışır.
// ══════════════════════════════════════════════════════════════════════════════

// Durum değişince (scene.events() ya da Script::onAnimationState).
struct AnimationStateChanged { entt::entity entity; std::string from; std::string to; };

namespace AnimationTree {

void update(Scene& scene, float dt);
void blend(Scene& scene, float dt);

// Parametre yazma/okuma (adı yoksa false / 0). Tetik: 1 yazılır, bir geçiş
// kullanınca ya da kare sonunda kapanır.
bool  setParam(AnimationTreeComponent& tree, const std::string& name, float value);
float param(const AnimationTreeComponent& tree, const std::string& name);
// Koşul sağlanıyor mu (parametrenin güncel değeriyle)?
bool  test(const AnimationTreeComponent& tree, const AnimCondition& condition);
// Duruma hemen geçer (geçiş kurallarına bakmadan; durum yoksa false).
bool  travel(AnimationTreeComponent& tree, const std::string& state);
const std::string& currentState(const AnimationTreeComponent& tree);

}  // namespace AnimationTree
