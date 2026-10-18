#pragma once

class Scene;

// Sprite sayfası animasyonu: SpriteAnimation bileşenli nesnelerin karesini
// ilerletir ve sprite'ın UV dikdörtgenini kareden hesaplar (Faz B6'da
// Scene::onUpdate'ten ayrıldı; sahnenin "sprite_animation" sistemi).
namespace SpriteAnimationSystem {
void update(Scene& scene, float dt);
}
