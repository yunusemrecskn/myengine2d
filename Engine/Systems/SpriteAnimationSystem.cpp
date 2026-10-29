#include "Systems/SpriteAnimationSystem.h"
#include "Scene/Scene.h"
#include "Assets/AssetManager.h"
#include <algorithm>
#include <cmath>

namespace {

// Kare sırasını dt kadar ilerletir. Büyük dt'de birden çok kare ilerleyebilir;
// adım sayısı tek bölmeyle bulunur: çok yüksek fps döngüyü kilitlemez.
// Döngüsüz dizi son karesinin süresini doldurunca orada durur (playing kapanır).
void advance(int& index, int count, float fps, bool loop, float& timer, bool& playing, float dt) {
    index = std::clamp(index, 0, count - 1);
    if (!playing || fps <= 0.f || count <= 1) return;
    const float frameTime = 1.f / fps;
    timer += dt;
    if (timer < frameTime) return;
    const double steps = std::floor(static_cast<double>(timer) / frameTime);
    timer = std::fmod(timer, frameTime);
    if (loop) {
        index = static_cast<int>(std::fmod(index + steps, static_cast<double>(count)));
    } else if (index + steps > count - 1) {
        index = count - 1;
        playing = false;
    } else {
        index += static_cast<int>(steps);
    }
}

} // namespace

void SpriteAnimationSystem::syncSheetSize(SpriteAnimationComponent& anim, const SpriteComponent& sprite) {
    if (!anim.hasGaps()) return;
    int w = 0, h = 0;
    if (AssetManager::getTextureSize(sprite.textureID, w, h)) anim.sheetSize = { float(w), float(h) };
}

void SpriteAnimationSystem::update(Scene& scene, float dt) {
    RenderChanges::markMatching<SpriteAnimationComponent>(scene.getRegistry(),RenderDirty::Appearance);
    // Kapalı ya da donuk (duraklatılmış) nesnenin karesi ilerlemez (C1.1).
    scene.getRegistry().view<SpriteAnimationComponent, SpriteComponent>(entt::exclude<DisabledTag, FrozenTag>).each(
        [frameDt = dt](auto& anim, auto& sprite) {
            if (anim.columns < 1 || anim.rows < 1) return;
            const float dt = frameDt * anim.speedScale;
            syncSheetSize(anim, sprite);
            // Adlı klip: kendi kareleri, hızı ve döngüsü.
            if (const SpriteClip* clip = anim.activeClip()) {
                advance(anim.clipIndex, static_cast<int>(clip->frames.size()), clip->fps, clip->loop,
                        anim.timer, anim.playing, dt);
                anim.currentFrame = anim.displayFrame();
                anim.frameUV(anim.currentFrame, sprite.uvOffset, sprite.uvSize);
                return;
            }
            if (anim.frameCount <= 1) return;
            // Kare sayısı Inspector'dan sayfadakinden büyük girilmiş olabilir:
            // sayfanın dışına taşma.
            // (64 bit: dev sütun × satır taşmasın; fuzz.)
            const int count = static_cast<int>(std::min<long long>(
                anim.frameCount, static_cast<long long>(anim.columns) * anim.rows));
            advance(anim.currentFrame, count, anim.fps, anim.loop, anim.timer, anim.playing, dt);

            // UV'yi HER ZAMAN currentFrame'den hesapla → ilk kare (frame 0) de
            // doğru görünür (eskiden ilk kare değişene kadar tüm sheet görünüyordu).
            anim.frameUV(anim.currentFrame, sprite.uvOffset, sprite.uvSize);
        }
    );
}
