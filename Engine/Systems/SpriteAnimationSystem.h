#pragma once

class Scene;

// Sprite sayfası animasyonu: SpriteAnimation bileşenli nesnelerin karesini
// ilerletir ve sprite'ın UV dikdörtgenini kareden hesaplar (Faz B6'da
// Scene::onUpdate'ten ayrıldı; sahnenin "sprite_animation" sistemi).
struct SpriteAnimationComponent;
struct SpriteComponent;

namespace SpriteAnimationSystem {
void update(Scene& scene, float dt);
// Boşluklu/aralıklı sayfada (margin/spacing) karelerin yeri dokunun piksel
// boyuna bağlıdır: sheetSize'ı sprite'ın dokusundan doldurur (editör önizlemesi de).
void syncSheetSize(SpriteAnimationComponent& anim, const SpriteComponent& sprite);
}
