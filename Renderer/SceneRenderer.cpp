#include "Renderer/SceneRenderer.h"
#include "Renderer/Renderer2D.h"
#include "Renderer/DebugDraw.h"
#include "Renderer/Font.h"
#include "Renderer/TilemapRenderer.h"
#include "Scene/Scene.h"
#include "Scene/Hierarchy.h"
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
        // Ağaçtaki kamera (ör. oyuncunun çocuğu) dünya konumundan bakar; kendi
        // açısı ve ölçeği yereldir (Godot Camera2D gibi ebeveynin dönüşünü almaz).
        TransformComponent camTrans = reg.get<TransformComponent>(camEnt);
        if (Hierarchy::hasParent(reg, camEnt)) {
            const Hierarchy::World w = Hierarchy::world(reg, camEnt);
            camTrans.position = { w.position.x, w.position.y, w.z };
        }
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
        int                       world = -1;   // ağaçtaki çocuk: s_worlds indeksi
    };
    struct TilemapRef {
        const TransformComponent* t;
        const TilemapComponent*   tm;
    };
    static constexpr int MAX_LAYERS = 16;
    static std::vector<SpriteRef>  layerBuckets[MAX_LAYERS];
    static std::vector<TilemapRef> tilemapBuckets[MAX_LAYERS];
    // Ebeveyni olan nesnelerin dünya dönüşümleri (kare boyunca). Kök
    // nesneler buraya hiç girmez; yolları ağaçtan önceki haliyle aynıdır.
    static std::vector<Hierarchy::World> s_worlds;
    static std::vector<TransformComponent> s_worldTilemaps;
    for (auto& b : layerBuckets) b.clear();
    for (auto& b : tilemapBuckets) b.clear();
    s_worlds.clear();
    s_worldTilemaps.clear();
    const auto& relations = reg.storage<RelationshipComponent>();
    auto isChild = [&](entt::entity e) {
        return relations.contains(e) && Hierarchy::hasParent(reg, e);
    };

    reg.view<TransformComponent, SpriteComponent>().each(
        [&](entt::entity e, const TransformComponent& t, const SpriteComponent& s) {
            if (isChild(e)) {
                const Hierarchy::World w = Hierarchy::world(reg, e);
                const float rad = 0.5f * (glm::length(w.axisX) * std::abs(s.size.x) +
                                          glm::length(w.axisY) * std::abs(s.size.y));
                if (w.position.x + rad < camAABB.x || w.position.x - rad > camAABB.z ||
                    w.position.y + rad < camAABB.y || w.position.y - rad > camAABB.w) {
                    if (options.culledOut) (*options.culledOut)++;
                    return;
                }
                const int layer = std::clamp(s.layer, 0, MAX_LAYERS - 1);
                s_worlds.push_back(w);
                layerBuckets[layer].push_back({ &t, &s, static_cast<int>(s_worlds.size()) - 1 });
                return;
            }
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
    // Çocuk tilemap'lerin dünya konumu ayrı tutulur (dönüşü yok sayılır).
    // Vektör önce doldurulur, sonra işaretçiler alınır: büyürken yer değiştirmesin.
    reg.view<TransformComponent, TilemapComponent>().each(
        [&](entt::entity e, const TransformComponent& t, const TilemapComponent&) {
            if (!isChild(e)) return;
            const Hierarchy::World w = Hierarchy::world(reg, e);
            TransformComponent wt = t;
            wt.position = { w.position.x, w.position.y, w.z };
            s_worldTilemaps.push_back(wt);
        });
    std::size_t worldTilemap = 0;
    reg.view<TransformComponent, TilemapComponent>().each(
        [&](entt::entity e, const TransformComponent& t, const TilemapComponent& tm) {
            const TransformComponent* placed =
                isChild(e) ? &s_worldTilemaps[worldTilemap++] : &t;
            if (tm.layer >= 0 && tm.layer < MAX_LAYERS)
                tilemapBuckets[tm.layer].push_back({ placed, &tm });
        });

    for (int L = 0; L < MAX_LAYERS; L++) {
        // Katman içi sıra: tilemap (zemin) → sprite'lar → parçacıklar (üstte)
        for (const TilemapRef& ref : tilemapBuckets[L])
            TilemapRenderer::renderMap(*ref.t, *ref.tm, camAABB, options.culledOut);

        for (const SpriteRef& ref : layerBuckets[L]) {
            const TransformComponent& t = *ref.t;
            const SpriteComponent&    s = *ref.s;

            // Malzeme: karışım modu değişirse batch bölünür; örnekleme kodu yuvaya gider.
            Renderer2D::setBlendMode(s.blend);
            Renderer2D::setSampler(s.samplerCode());

            glm::vec2 uvOff = s.uvOffset;
            glm::vec2 uvSz = s.uvSize * s.tiling;
            if (s.flipX) { uvOff.x += uvSz.x; uvSz.x = -uvSz.x; }
            if (s.flipY) { uvOff.y += uvSz.y; uvSz.y = -uvSz.y; }

            if (ref.world >= 0) {   // ağaçtaki çocuk: eksenler dünya dönüşümünden
                const Hierarchy::World& w = s_worlds[static_cast<std::size_t>(ref.world)];
                Renderer2D::drawSpriteAxes({ w.position.x, w.position.y, w.z },
                                           w.axisX * s.size.x, w.axisY * s.size.y,
                                           s.textureID, s.color, uvOff, uvSz);
                continue;
            }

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
    Renderer2D::setBlendMode(BlendMode::Mix);
    Renderer2D::setSampler(0);

    // Metin: "position" ortalanmışsa metnin merkezi, değilse sol üst köşesi.
    auto drawTextAt = [](const TextComponent& txt, glm::vec2 pos, float scaleMul = 1.f) {
        const float scale = txt.scale * scaleMul;
        if (txt.centered) {
            pos.x -= txt.font->measureWidth(txt.text) * scale * 0.5f;
            pos.y += txt.font->getAscent() * scale * 0.5f;
        }
        Renderer2D::drawText(*txt.font, txt.text, pos, txt.color, scale);
    };

    auto textView = reg.view<TransformComponent, TextComponent>();
    bool hasScreenText = false;
    textView.each([&](entt::entity e, const TransformComponent& t, const TextComponent& txt) {
        if (!txt.font || txt.text.empty()) return;
        if (txt.screenSpace) { hasScreenText = true; return; }
        if (isChild(e)) {   // ebeveynin konumu ve ölçeği uygulanır (dönüş değil)
            const Hierarchy::World w = Hierarchy::world(reg, e);
            drawTextAt(txt, w.position, std::abs(w.scale().x));
            return;
        }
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
