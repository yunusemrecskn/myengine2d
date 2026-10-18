#include "Editor/UI/Gizmo.h"
#include "Scene/Components/Components.h"
#include "SceneRender/DebugDraw.h"
#include <glm/glm.hpp>
#include <cmath>
#include <algorithm>

// ── Ekran-sabit geometri (dünya birimi = ekran px / zoom) ───────────────────
namespace {
    constexpr float AXIS_LEN   = 72.f;   // ok gövdesi uzunluğu (ekran px)
    constexpr float TIP_LEN    = 14.f;   // ok ucu
    constexpr float CENTER_R   = 10.f;   // merkez tutamaç yarı-kenarı
    constexpr float HANDLE_R   = 8.f;    // ölçek kare tutamacı yarı-kenarı
    constexpr float RING_R     = 56.f;   // döndürme halkası yarıçapı
    constexpr float TOL        = 8.f;    // isabet toleransı

    // Renkler
    const glm::vec4 C_X      { 0.93f, 0.30f, 0.26f, 1.f };
    const glm::vec4 C_Y      { 0.35f, 0.85f, 0.42f, 1.f };
    const glm::vec4 C_CENTER { 0.96f, 0.62f, 0.20f, 1.f };
    const glm::vec4 C_RING   { 0.42f, 0.70f, 1.00f, 1.f };
    const glm::vec4 C_HOT    { 1.00f, 0.95f, 0.40f, 1.f };  // vurgu

    float snapTo(float v, float step) {
        return step > 0.0001f ? std::round(v / step) * step : v;
    }
}

// ════════════════════════════════════════════════════════════════════════════
//  HIT TEST — dünya uzayında, tolerans zoom'a göre ölçekli
// ════════════════════════════════════════════════════════════════════════════
Gizmo::Part Gizmo::hitTest(const TransformComponent& t, const glm::vec2& mw,
                           float zoom) const {
    const glm::vec2 c{ t.position.x, t.position.y };
    const float s   = 1.f / std::max(zoom, 0.0001f);
    const float tol = TOL * s;
    const glm::vec2 d = mw - c;

    switch (mode) {
    case Mode::Move: {
        if (std::abs(d.x) <= CENTER_R * s && std::abs(d.y) <= CENTER_R * s)
            return Part::Center;
        // X oku: y ~ 0, x ∈ [merkez dışı, uç]
        if (std::abs(d.y) <= tol &&
            d.x >= CENTER_R * s && d.x <= (AXIS_LEN + TIP_LEN) * s)
            return Part::AxisX;
        if (std::abs(d.x) <= tol &&
            d.y >= CENTER_R * s && d.y <= (AXIS_LEN + TIP_LEN) * s)
            return Part::AxisY;
        return Part::None;
    }
    case Mode::Scale: {
        // Uç kareler önce (merkezle çakışmasınlar)
        glm::vec2 hx = c + glm::vec2{ AXIS_LEN * s, 0.f };
        glm::vec2 hy = c + glm::vec2{ 0.f, AXIS_LEN * s };
        if (std::abs(mw.x - hx.x) <= HANDLE_R * s &&
            std::abs(mw.y - hx.y) <= HANDLE_R * s) return Part::ScaleX;
        if (std::abs(mw.x - hy.x) <= HANDLE_R * s &&
            std::abs(mw.y - hy.y) <= HANDLE_R * s) return Part::ScaleY;
        if (std::abs(d.x) <= CENTER_R * s && std::abs(d.y) <= CENTER_R * s)
            return Part::ScaleUniform;
        // Çubuklar da tutulabilsin
        if (std::abs(d.y) <= tol && d.x >= 0.f && d.x <= AXIS_LEN * s)
            return Part::ScaleX;
        if (std::abs(d.x) <= tol && d.y >= 0.f && d.y <= AXIS_LEN * s)
            return Part::ScaleY;
        return Part::None;
    }
    case Mode::Rotate: {
        float dist = glm::length(d);
        if (std::abs(dist - RING_R * s) <= tol)
            return Part::RotateRing;
        return Part::None;
    }
    default: return Part::None;
    }
}

// ════════════════════════════════════════════════════════════════════════════
//  UPDATE — sürükleme durumu + değer uygulama
// ════════════════════════════════════════════════════════════════════════════
bool Gizmo::update(TransformComponent& t, const glm::vec2& /*halfSize*/,
                   const Ctx& c) {
    m_finished = false;
    if (mode == Mode::None) { m_hot = m_active = Part::None; return false; }

    const glm::vec2 center{ t.position.x, t.position.y };

    // ── Boşta: hover + tık ile yakala ───────────────────────────────────
    if (m_active == Part::None) {
        m_hot = hitTest(t, c.mouseWorld, c.zoom);
        if (c.mouseClicked && m_hot != Part::None) {
            m_active     = m_hot;
            m_startMouse = c.mouseWorld;
            m_startPos   = center;
            m_startScale = t.scale;
            m_startRot   = t.rotation.z;
            glm::vec2 d  = c.mouseWorld - center;
            m_startDist  = std::max(glm::length(d), 0.0001f);
            m_startAngle = std::atan2(d.y, d.x);
        }
        return m_active != Part::None;   // hover bile olsa seçim tıklamasını yeme
    }

    // ── Sürükleme bitti mi? ─────────────────────────────────────────────
    if (!c.mouseDown) {
        m_active   = Part::None;
        m_finished = true;               // EditorApp → history.push
        return true;
    }

    // ── Aktif sürükleme ─────────────────────────────────────────────────
    const glm::vec2 delta = c.mouseWorld - m_startMouse;
    const float ref = AXIS_LEN / std::max(c.zoom, 0.0001f);   // ölçek referansı

    switch (m_active) {
    case Part::Center:
        t.position.x = c.snap ? snapTo(m_startPos.x + delta.x, c.snapMove)
                              : m_startPos.x + delta.x;
        t.position.y = c.snap ? snapTo(m_startPos.y + delta.y, c.snapMove)
                              : m_startPos.y + delta.y;
        break;
    case Part::AxisX:
        t.position.x = c.snap ? snapTo(m_startPos.x + delta.x, c.snapMove)
                              : m_startPos.x + delta.x;
        break;
    case Part::AxisY:
        t.position.y = c.snap ? snapTo(m_startPos.y + delta.y, c.snapMove)
                              : m_startPos.y + delta.y;
        break;
    case Part::RotateRing: {
        glm::vec2 d = c.mouseWorld - center;
        if (glm::length(d) > 0.0001f) {
            float a   = std::atan2(d.y, d.x);
            float deg = m_startRot + glm::degrees(a - m_startAngle);
            if (c.snap) deg = snapTo(deg, c.snapAngle);
            t.rotation.z = deg;
        }
        break;
    }
    case Part::ScaleUniform: {
        float dnow = std::max(glm::length(c.mouseWorld - m_startPos), 0.0001f);
        float f    = dnow / m_startDist;
        t.scale.x = m_startScale.x * f;
        t.scale.y = m_startScale.y * f;
        break;
    }
    case Part::ScaleX: {
        float f = 1.f + delta.x / ref;
        t.scale.x = m_startScale.x * std::max(0.01f, f);
        break;
    }
    case Part::ScaleY: {
        float f = 1.f + delta.y / ref;
        t.scale.y = m_startScale.y * std::max(0.01f, f);
        break;
    }
    default: break;
    }
    return true;
}

// ════════════════════════════════════════════════════════════════════════════
//  DRAW — DebugDraw primitifleriyle overlay
// ════════════════════════════════════════════════════════════════════════════
void Gizmo::draw(const TransformComponent& t, const glm::vec2& /*halfSize*/,
                 float zoom) const {
    if (mode == Mode::None) return;

    const float s = 1.f / std::max(zoom, 0.0001f);
    const glm::vec2 c{ t.position.x, t.position.y };
    const float th = 2.2f * s;   // çizgi kalınlığı (ekran-sabit)

    auto col = [&](Part p, const glm::vec4& base) {
        return (m_active == p || (m_active == Part::None && m_hot == p))
               ? C_HOT : base;
    };

    switch (mode) {
    case Mode::Move: {
        glm::vec2 ex = c + glm::vec2{ AXIS_LEN * s, 0.f };
        glm::vec2 ey = c + glm::vec2{ 0.f, AXIS_LEN * s };
        glm::vec4 cx = col(Part::AxisX, C_X), cy = col(Part::AxisY, C_Y);

        DebugDraw::drawLine(c, ex, cx, th);
        DebugDraw::drawLine(ex, ex + glm::vec2{ TIP_LEN * s, 0.f } +
                                 glm::vec2{ -TIP_LEN * s, TIP_LEN * 0.55f * s }, cx, th);
        DebugDraw::drawLine(ex, ex + glm::vec2{ TIP_LEN * s, 0.f } +
                                 glm::vec2{ -TIP_LEN * s, -TIP_LEN * 0.55f * s }, cx, th);

        DebugDraw::drawLine(c, ey, cy, th);
        DebugDraw::drawLine(ey, ey + glm::vec2{ 0.f, TIP_LEN * s } +
                                 glm::vec2{  TIP_LEN * 0.55f * s, -TIP_LEN * s }, cy, th);
        DebugDraw::drawLine(ey, ey + glm::vec2{ 0.f, TIP_LEN * s } +
                                 glm::vec2{ -TIP_LEN * 0.55f * s, -TIP_LEN * s }, cy, th);

        DebugDraw::drawPoint(c, CENTER_R * 2.f * s, col(Part::Center, C_CENTER));
        break;
    }
    case Mode::Scale: {
        glm::vec2 hx = c + glm::vec2{ AXIS_LEN * s, 0.f };
        glm::vec2 hy = c + glm::vec2{ 0.f, AXIS_LEN * s };
        DebugDraw::drawLine(c, hx, col(Part::ScaleX, C_X), th);
        DebugDraw::drawLine(c, hy, col(Part::ScaleY, C_Y), th);
        DebugDraw::drawPoint(hx, HANDLE_R * 2.f * s, col(Part::ScaleX, C_X));
        DebugDraw::drawPoint(hy, HANDLE_R * 2.f * s, col(Part::ScaleY, C_Y));
        DebugDraw::drawPoint(c,  CENTER_R * 2.f * s, col(Part::ScaleUniform, C_CENTER));
        break;
    }
    case Mode::Rotate: {
        glm::vec4 cr = col(Part::RotateRing, C_RING);
        DebugDraw::drawCircle(c, RING_R * s, cr, th, 40);
        // Mevcut açı ibresi
        float a = glm::radians(t.rotation.z);
        glm::vec2 tip = c + glm::vec2{ std::cos(a), std::sin(a) } * (RING_R * s);
        DebugDraw::drawLine(c, tip, cr, th * 0.8f);
        break;
    }
    default: break;
    }
}
