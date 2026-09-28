#include "Renderer/SceneRenderer.h"
#include "Renderer/Renderer2D.h"
#include "Renderer/DebugDraw.h"
#include "Renderer/Font.h"
#include "Renderer/TilemapRenderer.h"
#include "Scene/Scene.h"
#include "Systems/ParticleSystem.h"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <vector>

bool SceneRenderer::render(Scene& scene, int width, int height, const Options& options) {
    const auto cpuStart = std::chrono::steady_clock::now();
    auto& reg = scene.getRegistry();

    glm::mat4 viewProj;
    if (options.overrideViewProj) {
        viewProj = *options.overrideViewProj;
    } else {
        auto camEnt = scene.getPrimaryCamera();
        if (camEnt == entt::null) return false;
        auto& cam      = reg.get<CameraComponent>(camEnt);
        auto& camTrans = reg.get<TransformComponent>(camEnt);
        glm::mat4 proj = cam.getProjection((float)width, (float)height);
        glm::mat4 view = glm::inverse(camTrans.getMatrix());
        viewProj = proj * view;
    }

    Renderer2D::beginScene(viewProj);

    // ── Kameranın gördüğü dünya dikdörtgeni (frustum culling için) ──────
    // beginScene ters VP'den zaten hesaplar. VP dejenereyse (ör. zoom = 0)
    // culling kapatılır: hiçbir şey yanlışlıkla elenmez.
    glm::vec4 camAABB;
    if (!Renderer2D::getViewBounds(camAABB))
        camAABB = { -FLT_MAX, -FLT_MAX, FLT_MAX, FLT_MAX };

    // Kovalar bileşen İŞARETÇİSİ tutar: çizim döngüsü her sprite için iki
    // bileşeni sparse-set'ten yeniden aramaz. Çizim sırasında hiçbir storage
    // yapısal olarak değişmediği için (tilemap, parçacık ve DebugDraw yalnız
    // okur) işaretçiler kare boyunca geçerlidir.
    struct SpriteRef {
        const TransformComponent* t;
        const SpriteComponent*    s;
    };
    struct TilemapRef {
        const TransformComponent* t;
        const TilemapComponent*   tm;
    };
    static constexpr int MAX_LAYERS = 16;
    static std::vector<SpriteRef>  layerBuckets[MAX_LAYERS];
    static std::vector<TilemapRef> tilemapBuckets[MAX_LAYERS];
    for (auto& b : layerBuckets) b.clear();
    for (auto& b : tilemapBuckets) b.clear();

    reg.view<TransformComponent, SpriteComponent>().each(
        [&](const TransformComponent& t, const SpriteComponent& s) {
            // ── Frustum culling: kamera dışındaki sprite batch'e hiç girmez ──
            // Konservatif yarıçap: en büyük yarı-kenar × √2 (her rotasyonu kapsar).
            const float hx = std::abs(s.size.x * t.scale.x) * 0.5f;
            const float hy = std::abs(s.size.y * t.scale.y) * 0.5f;
            const float rad = std::max(hx, hy) * 1.4143f;
            if (t.position.x + rad < camAABB.x || t.position.x - rad > camAABB.z ||
                t.position.y + rad < camAABB.y || t.position.y - rad > camAABB.w) {
                if (options.culledOut) (*options.culledOut)++;
                return;
            }
            const int layer = std::clamp(s.layer, 0, MAX_LAYERS - 1);
            layerBuckets[layer].push_back({ &t, &s });
        });

    // Tilemap'ler sprite'lardan farklı olarak kırpılmaz: 0..15 dışındaki
    // katmanlar çizilmez (eski davranış).
    reg.view<TransformComponent, TilemapComponent>().each(
        [&](const TransformComponent& t, const TilemapComponent& tm) {
            if (tm.layer >= 0 && tm.layer < MAX_LAYERS)
                tilemapBuckets[tm.layer].push_back({ &t, &tm });
        });

    for (int L = 0; L < MAX_LAYERS; L++) {
        // Katman içi sıra: tilemap (zemin) → sprite'lar → parçacıklar (üstte)
        for (const TilemapRef& ref : tilemapBuckets[L])
            TilemapRenderer::renderMap(*ref.t, *ref.tm, camAABB, options.culledOut);

        for (const SpriteRef& ref : layerBuckets[L]) {
            const TransformComponent& t = *ref.t;
            const SpriteComponent&    s = *ref.s;

            glm::vec2 uvOff = s.uvOffset;
            glm::vec2 uvSz = s.uvSize;
            if (s.flipX) { uvOff.x += uvSz.x; uvSz.x = -uvSz.x; }
            if (s.flipY) { uvOff.y += uvSz.y; uvSz.y = -uvSz.y; }

            // Ölçek boyuta katılır; negatif ölçek işaretli boyutla aynalar.
            const glm::vec2 signedSize{ s.size.x * t.scale.x, s.size.y * t.scale.y };
            const bool tiltZero = (t.rotation.x == 0.f && t.rotation.y == 0.f);

            if (tiltZero && t.rotation.z == 0.f) {
                Renderer2D::drawSpriteFast(t.position, signedSize, s.textureID,
                                           s.color, uvOff, uvSz);
            }
            else if (tiltZero) {
                Renderer2D::drawSpriteRotated(t.position, signedSize,
                                              glm::radians(t.rotation.z),
                                              s.textureID, s.color, uvOff, uvSz);
            }
            else {
                // X/Y eğimi (gerçek 3B dönüş) — genel matris yolu.
                glm::mat4 transform = t.getMatrix();
                transform = glm::scale(transform, { s.size.x, s.size.y, 1.f });
                transform = glm::translate(transform, { -0.5f, -0.5f, 0.f });
                Renderer2D::drawSprite(transform, s.textureID, s.color, uvOff, uvSz);
            }
        }

        ParticleSystem::renderLayer(reg, L);
    }

    // Metin: "position" ortalanmışsa metnin merkezi, değilse sol üst köşesi.
    auto drawTextAt = [](const TextComponent& txt, glm::vec2 pos) {
        if (txt.centered) {
            pos.x -= txt.font->measureWidth(txt.text) * txt.scale * 0.5f;
            pos.y += txt.font->getAscent() * txt.scale * 0.5f;
        }
        Renderer2D::drawText(*txt.font, txt.text, pos, txt.color, txt.scale);
    };

    auto textView = reg.view<TransformComponent, TextComponent>();
    bool hasScreenText = false;
    textView.each([&](const TransformComponent& t, const TextComponent& txt) {
        if (!txt.font || txt.text.empty()) return;
        if (txt.screenSpace) { hasScreenText = true; return; }
        drawTextAt(txt, { t.position.x, t.position.y });
        });

    // ── Debug pass (F1) ──────────────────────────────────────────────────
    if (options.drawColliders)
        DebugDraw::drawPhysics(reg, /*drawVelocities=*/true);

    Renderer2D::endScene();

    // ── Ekrana sabit metinler (HUD) — piksel uzayında, sahnenin üstünde ──
    if (hasScreenText) {
        const float w = static_cast<float>(width), h = static_cast<float>(height);
        Renderer2D::beginScene(glm::ortho(0.f, w, 0.f, h, -1.f, 1.f));
        textView.each([&](const TransformComponent& t, const TextComponent& txt) {
            if (!txt.font || txt.text.empty() || !txt.screenSpace) return;
            drawTextAt(txt, { txt.anchor.x * w + t.position.x,
                              txt.anchor.y * h + t.position.y });
            });
        Renderer2D::endScene();
    }

    const auto cpuEnd = std::chrono::steady_clock::now();
    Renderer2D::addSceneCpuTime(
        std::chrono::duration<float, std::milli>(cpuEnd - cpuStart).count());
    return true;
}

void SceneRenderer::drawFadeOverlay(float alpha) {
    if (alpha <= 0.f) return;
    Renderer2D::beginScene(glm::ortho(0.f, 1.f, 0.f, 1.f, -1.f, 1.f));
    Renderer2D::drawQuad({ 0.5f, 0.5f, 0.f }, { 1.f, 1.f },
                         { 0.f, 0.f, 0.f, std::min(alpha, 1.f) });
    Renderer2D::endScene();
}
