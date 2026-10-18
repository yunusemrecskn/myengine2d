#pragma once
#include <glm/glm.hpp>
#include <entt/entt.hpp>

// ══════════════════════════════════════════════════════════════════════════════
//  DebugDraw — Fizik / geometri debug görselleştirme
//
//  Mevcut Renderer2D batch'ini kullanır; YENİ shader/draw-mode YOKTUR.
//   • Çizgi = döndürülmüş ince quad  (Renderer2D::drawSpriteRotated, matrissiz)
//   • Nokta = küçük dolu quad         (Renderer2D::drawQuad)
//
//  KULLANIM: Tüm çağrılar Renderer2D::beginScene() ↔ endScene() ARASINDA
//  yapılmalıdır (dünya uzayı view-projection aktifken). SceneRenderer bu pass'i
//  F1 ile açılıp kapanan bir toggle olarak (Options::drawColliders) çağırır.
//
//  Renkler:
//   • Yeşil  = dinamik/kinematik collider
//   • Mavi   = statik collider (zemin, platform)
//   • Sarı   = sensor (trigger zone — coin, ölüm bölgesi)
//   • Kırmızı= hız vektörü (dinamik gövdeler)
//   • Beyaz  = gövde merkezi noktası
// ══════════════════════════════════════════════════════════════════════════════
class DebugDraw {
public:
    // ── Genel primitifler (dünya uzayı) ─────────────────────────────────────
    static void drawLine(const glm::vec2& a, const glm::vec2& b,
        const glm::vec4& color, float thickness = 2.f);

    static void drawRect(const glm::vec2& center, const glm::vec2& size,
        float rotationDeg, const glm::vec4& color, float thickness = 2.f);

    static void drawCircle(const glm::vec2& center, float radius,
        const glm::vec4& color, float thickness = 2.f, int segments = 24);

    static void drawPoint(const glm::vec2& center, float sizeWorld,
        const glm::vec4& color);

    // ── Fizik debug: tüm collider'ları + merkezleri + hız vektörlerini çizer ─
    static void drawPhysics(entt::registry& reg, bool drawVelocities = true);
};
