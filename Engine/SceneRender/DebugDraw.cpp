#include "SceneRender/DebugDraw.h"
#include "Renderer/Renderer2D.h"
#include "Scene/Components/Components.h"
#include "Physics/PhysicsHelpers.h"
#include "Scene/Hierarchy.h"

#include <algorithm>
#include <cmath>
#include <vector>

// ── Debug renkleri (dosya-yerel) ───────────────────────────────────────────
namespace {
    const glm::vec4 kDynamic  = { 0.25f, 1.00f, 0.35f, 0.9f }; // yeşil
    const glm::vec4 kStatic   = { 0.40f, 0.70f, 1.00f, 0.9f }; // mavi
    const glm::vec4 kSensor   = { 1.00f, 0.90f, 0.20f, 0.9f }; // sarı
    const glm::vec4 kVelocity = { 1.00f, 0.30f, 0.30f, 0.9f }; // kırmızı
    const glm::vec4 kCenter   = { 1.00f, 1.00f, 1.00f, 1.0f }; // beyaz

    // Bir entity'nin rigidbody tipine göre çerçeve rengi
    glm::vec4 bodyColor(entt::registry& reg, entt::entity e, bool isSensor) {
        if (isSensor) return kSensor;
        if (auto* rb = reg.try_get<RigidBodyComponent>(e)) {
            if (rb->type == RigidBodyComponent::BodyType::Static) return kStatic;
        }
        return kDynamic;
    }
}

// ══════════════════════════════════════════════════════════════════════════
//  PRIMITIFLER
// ══════════════════════════════════════════════════════════════════════════

void DebugDraw::drawLine(const glm::vec2& a, const glm::vec2& b,
    const glm::vec4& color, float thickness) {
    glm::vec2 d = b - a;
    float len = glm::length(d);
    if (len < 1e-4f) return;

    float angle = std::atan2(d.y, d.x);     // radyan
    glm::vec2 mid = (a + b) * 0.5f;

    // Çizgi = merkezi orta noktada, boyu len, eni thickness olan döndürülmüş
    // quad. Matris kurmadan 2D dönüşlü yoldan çizilir (editör ızgarası ve
    // collider görünümü karede yüzlerce/binlerce çizgi üretir).
    Renderer2D::drawSpriteRotated(glm::vec3(mid, 0.f), { len, thickness }, angle,
                                  0, color);   // textureID=0 → beyaz, renk tint
}

void DebugDraw::drawRect(const glm::vec2& center, const glm::vec2& size,
    float rotationDeg, const glm::vec4& color, float thickness) {
    float r = glm::radians(rotationDeg);
    glm::vec2 ax = { std::cos(r),  std::sin(r) };   // yerel x ekseni
    glm::vec2 ay = { -std::sin(r), std::cos(r) };   // yerel y ekseni
    glm::vec2 ex = ax * (size.x * 0.5f);
    glm::vec2 ey = ay * (size.y * 0.5f);

    glm::vec2 c0 = center - ex - ey;
    glm::vec2 c1 = center + ex - ey;
    glm::vec2 c2 = center + ex + ey;
    glm::vec2 c3 = center - ex + ey;

    drawLine(c0, c1, color, thickness);
    drawLine(c1, c2, color, thickness);
    drawLine(c2, c3, color, thickness);
    drawLine(c3, c0, color, thickness);
}

void DebugDraw::drawCircle(const glm::vec2& center, float radius,
    const glm::vec4& color, float thickness, int segments) {
    if (segments < 3) segments = 3;
    const float step = 6.2831853f / (float)segments;   // 2π / n
    glm::vec2 prev = { center.x + radius, center.y };
    for (int i = 1; i <= segments; i++) {
        float a = step * (float)i;
        glm::vec2 cur = { center.x + std::cos(a) * radius,
                          center.y + std::sin(a) * radius };
        drawLine(prev, cur, color, thickness);
        prev = cur;
    }
}

void DebugDraw::drawPoint(const glm::vec2& center, float sizeWorld,
    const glm::vec4& color) {
    Renderer2D::drawQuad(glm::vec3(center, 0.f), { sizeWorld, sizeWorld }, color);
}

// ══════════════════════════════════════════════════════════════════════════
//  FİZİK DEBUG PASS
// ══════════════════════════════════════════════════════════════════════════
namespace {
// Çarpıştırıcının dünyadaki yeri: ağaçtaki nesnelerde ebeveynin dönüşümü dahil.
struct Pose { glm::vec3 position; glm::vec3 rotation; glm::vec3 scale; };
Pose poseOf(const entt::registry& reg, entt::entity e, const TransformComponent& t) {
    if (!Hierarchy::hasParent(reg, e)) return { t.position, t.rotation, t.scale };
    const Hierarchy::World w = Hierarchy::world(reg, e);
    const glm::vec2 s = w.scale();
    return { { w.position.x, w.position.y, w.z }, { 0.f, 0.f, w.rotationDegrees() },
             { s.x, s.y, 1.f } };
}
} // namespace

void DebugDraw::drawPhysics(entt::registry& reg, bool drawVelocities) {
    // ── Box collider'lar ──────────────────────────────────────────────────
    auto boxView = reg.view<TransformComponent, BoxColliderComponent>();
    for (auto e : boxView) {
        const Pose t = poseOf(reg, e, boxView.get<TransformComponent>(e));
        if (std::abs(t.scale.x) <= 0.001f || std::abs(t.scale.y) <= 0.001f)
            continue;   // gizlenen entity (örn. scale=0)
        auto& bc = boxView.get<BoxColliderComponent>(e);

        // collider merkezi = pozisyon + (gövde açısıyla döndürülmüş offset)
        float r = glm::radians(t.rotation.z);
        const glm::vec2 scaledOffset = {
            bc.offset.x * std::abs(t.scale.x),
            bc.offset.y * std::abs(t.scale.y)
        };
        glm::vec2 off = {
            scaledOffset.x * std::cos(r) - scaledOffset.y * std::sin(r),
            scaledOffset.x * std::sin(r) + scaledOffset.y * std::cos(r)
        };
        glm::vec2 center = glm::vec2(t.position.x, t.position.y) + off;

        drawRect(center,
            { std::abs(bc.size.x * t.scale.x),
              std::abs(bc.size.y * t.scale.y) }, t.rotation.z,
            bodyColor(reg, e, bc.isSensor), 2.f);
    }

    // ── Circle collider'lar ───────────────────────────────────────────────
    auto circView = reg.view<TransformComponent, CircleColliderComponent>();
    for (auto e : circView) {
        const Pose t = poseOf(reg, e, circView.get<TransformComponent>(e));
        if (std::abs(t.scale.x) <= 0.001f || std::abs(t.scale.y) <= 0.001f)
            continue;
        auto& cc = circView.get<CircleColliderComponent>(e);
        const float r = glm::radians(t.rotation.z);
        const glm::vec2 scaledOffset = {
            cc.offset.x * std::abs(t.scale.x),
            cc.offset.y * std::abs(t.scale.y)
        };
        const glm::vec2 rotatedOffset = {
            scaledOffset.x * std::cos(r) - scaledOffset.y * std::sin(r),
            scaledOffset.x * std::sin(r) + scaledOffset.y * std::cos(r)
        };
        glm::vec2 center = glm::vec2(t.position.x, t.position.y) + rotatedOffset;
        drawCircle(center, std::abs(cc.radius) *
                   std::max(std::abs(t.scale.x), std::abs(t.scale.y)),
                   bodyColor(reg, e, cc.isSensor), 2.f);
    }

    // ── Kapsüller: iki yarım daire + yan kenarlar ─────────────────────────
    reg.view<TransformComponent, CapsuleColliderComponent>().each(
        [&](entt::entity e, const TransformComponent&, const CapsuleColliderComponent& c) {
            const Hierarchy::World w = Hierarchy::world(reg, e);
            const float half = std::max(0.f, c.height * 0.5f - c.radius);
            const glm::vec2 axis = c.horizontal ? glm::vec2{ 1.f, 0.f } : glm::vec2{ 0.f, 1.f };
            const glm::vec2 side = c.horizontal ? glm::vec2{ 0.f, 1.f } : glm::vec2{ -1.f, 0.f };
            std::vector<glm::vec2> outline;
            constexpr int kArc = 12;
            for (int end = 0; end < 2; ++end) {
                const float dir = end == 0 ? 1.f : -1.f;
                const glm::vec2 center = c.offset + axis * (half * dir);
                for (int i = 0; i <= kArc; ++i) {
                    const float a = 3.14159265f * static_cast<float>(i) / kArc;
                    outline.push_back(center + (side * std::cos(a) + axis * std::sin(a)) * c.radius * dir);
                }
            }
            const glm::vec4 col = bodyColor(reg, e, c.isSensor);
            for (size_t i = 0; i < outline.size(); ++i)
                drawLine(w.apply(outline[i]), w.apply(outline[(i + 1) % outline.size()]), col, 2.f);
        });

    // ── Çokgen ve kenar çarpıştırıcılar ───────────────────────────────────
    auto drawPolyline = [&](entt::entity e, const std::vector<glm::vec2>& pts, bool closed,
                            const glm::vec4& col) {
        const size_t n = pts.size();
        if (n < 2) return;
        const Hierarchy::World w = Hierarchy::world(reg, e);
        const size_t edges = closed && n > 2 ? n : n - 1;
        for (size_t i = 0; i < edges; ++i)
            drawLine(w.apply(pts[i]), w.apply(pts[(i + 1) % n]), col, 2.f);
    };
    reg.view<TransformComponent, PolygonColliderComponent>().each(
        [&](entt::entity e, const TransformComponent&, const PolygonColliderComponent& c) {
            drawPolyline(e, c.points, true, bodyColor(reg, e, c.isSensor));
        });
    reg.view<TransformComponent, ChainColliderComponent>().each(
        [&](entt::entity e, const TransformComponent&, const ChainColliderComponent& c) {
            drawPolyline(e, c.points, c.closed, bodyColor(reg, e, false));
        });

    // ── Eklemler: iki bağlantı noktası ve aralarındaki çizgi ──────────────
    reg.view<TransformComponent, JointComponent>().each(
        [&](entt::entity e, const TransformComponent&, const JointComponent& j) {
            const glm::vec4 kJoint = { 1.f, 0.55f, 0.95f, 0.95f };   // pembe
            const glm::vec2 a = Hierarchy::world(reg, e).apply(j.anchor);
            glm::vec2 b = a;
            if (!j.connectedTo.empty()) {
                entt::entity other = entt::null;
                for (auto [x, tag] : reg.view<TagComponent>().each())
                    if (tag.name == j.connectedTo) { other = x; break; }
                if (other != entt::null) b = Hierarchy::world(reg, other).apply(j.connectedAnchor);
            }
            drawLine(a, b, kJoint, 2.f);
            drawCircle(a, 5.f, kJoint, 2.f);
            if (b != a) drawCircle(b, 5.f, kJoint, 2.f);
        });

    // ── Yol bulma ajanlarının kalan yolları (camgöbeği) ───────────────────
    reg.view<TransformComponent, NavigationAgentComponent>().each(
        [&](entt::entity e, const TransformComponent&, const NavigationAgentComponent& a) {
            if (!a.active || a.path.empty()) return;
            const glm::vec4 kPath = { 0.30f, 0.90f, 1.00f, 0.9f };
            glm::vec2 from = Hierarchy::world(reg, e).position;
            for (size_t i = std::min(a.index, a.path.size() - 1); i < a.path.size(); ++i) {
                drawLine(from, a.path[i], kPath, 2.f);
                drawCircle(a.path[i], 3.f, kPath, 1.5f);
                from = a.path[i];
            }
        });

    // ── Gövde merkezleri + hız vektörleri ─────────────────────────────────
    auto rbView = reg.view<TransformComponent, RigidBodyComponent>();
    for (auto e : rbView) {
        const Pose t = poseOf(reg, e, rbView.get<TransformComponent>(e));
        if (std::abs(t.scale.x) <= 0.001f || std::abs(t.scale.y) <= 0.001f)
            continue;
        auto& rb = rbView.get<RigidBodyComponent>(e);

        glm::vec2 p = { t.position.x, t.position.y };
        drawPoint(p, 5.f, kCenter);

        if (drawVelocities &&
            rb.type == RigidBodyComponent::BodyType::Dynamic &&
            Physics::isValid(rb)) {
            glm::vec2 v = Physics::getLinearVelocity(rb);
            // Hız px/sn — vektörü görünür uzunlukta tut (0.15 ölçek)
            glm::vec2 tip = p + v * 0.15f;
            drawLine(p, tip, kVelocity, 2.f);
        }
    }
}
