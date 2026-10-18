#include "Systems/SpriteAnimationSystem.h"
#include "Scene/Scene.h"
#include <algorithm>
#include <cmath>

void SpriteAnimationSystem::update(Scene& scene, float dt) {
    scene.getRegistry().view<SpriteAnimationComponent, SpriteComponent>().each(
        [dt](auto& anim, auto& sprite) {
            if (anim.frameCount <= 1 || anim.columns < 1 || anim.rows < 1) return;
            // Kare sayısı Inspector'dan sayfadakinden büyük girilmiş olabilir:
            // sayfanın dışına taşma.
            const int count = std::min(anim.frameCount, anim.columns * anim.rows);
            anim.currentFrame = std::clamp(anim.currentFrame, 0, count - 1);

            if (anim.playing && anim.fps > 0.f && count > 1) {
                const float frameTime = 1.f / anim.fps;
                anim.timer += dt;
                // Büyük dt'de birden çok kare ilerleyebilir. Adım sayısı tek
                // bölmeyle bulunur: çok yüksek fps döngüyü kilitlemez.
                if (anim.timer >= frameTime) {
                    const double steps = std::floor(static_cast<double>(anim.timer) / frameTime);
                    anim.timer = std::fmod(anim.timer, frameTime);
                    if (anim.loop) {
                        anim.currentFrame = static_cast<int>(
                            std::fmod(anim.currentFrame + steps, static_cast<double>(count)));
                    } else if (anim.currentFrame + steps > count - 1) {
                        // Son kare süresini doldurdu: son karede dur.
                        anim.currentFrame = count - 1;
                        anim.playing = false;
                    } else {
                        anim.currentFrame += static_cast<int>(steps);
                    }
                }
            }

            // UV'yi HER ZAMAN currentFrame'den hesapla → ilk kare (frame 0) de
            // doğru görünür (eskiden ilk kare değişene kadar tüm sheet görünüyordu).
            anim.frameUV(anim.currentFrame, sprite.uvOffset, sprite.uvSize);
        }
    );
}
