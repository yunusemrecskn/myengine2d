#pragma once
#include <cmath>
#include <algorithm>
#include <functional>

// ══════════════════════════════════════════════════════════════════════════════
//  Tween — Easing fonksiyonları, lerp ve zaman-tabanlı değer animasyonu
//
//  Tamamen header-only ve BAĞIMLILIKSIZ (glm bile gerekmez; lerp şablonu
//  '+' ve '*' destekleyen her tipte çalışır — float, glm::vec2/3/4 ...).
//
//  Camera shake ve particle sistemleri bunun üstüne oturacak.
//
//  KULLANIM 1 — anlık easing değeri:
//      float k = Tween::easeOutCubic(t);          // t ∈ [0,1]
//      sprite.scale = Tween::lerp(1.0f, 1.5f, k);
//
//  KULLANIM 2 — zaman-tabanlı tween (her frame update):
//      Tween::Tweener<glm::vec2> move;
//      move.start(from, to, 0.6f, Tween::Ease::OutBack);
//      ... her frame: move.update(dt);  pos = move.value();
//      if (move.finished()) { ... }
// ══════════════════════════════════════════════════════════════════════════════
namespace Tween {

    // ── Genel lerp (her '+' ve '*' destekleyen tip) ─────────────────────────
    template<typename T>
    inline T lerp(const T& a, const T& b, float t) {
        return a + (b - a) * t;
    }

    inline float clamp01(float t) { return t < 0.f ? 0.f : (t > 1.f ? 1.f : t); }

    // ── Easing fonksiyonları: t ∈ [0,1] → eğri ∈ [0,1] ──────────────────────
    inline float linear(float t) { return t; }

    inline float easeInQuad(float t) { return t * t; }
    inline float easeOutQuad(float t) { return 1.f - (1.f - t) * (1.f - t); }
    inline float easeInOutQuad(float t) {
        return t < 0.5f ? 2.f * t * t : 1.f - std::pow(-2.f * t + 2.f, 2.f) * 0.5f;
    }

    inline float easeInCubic(float t) { return t * t * t; }
    inline float easeOutCubic(float t) { float u = 1.f - t; return 1.f - u * u * u; }
    inline float easeInOutCubic(float t) {
        return t < 0.5f ? 4.f * t * t * t : 1.f - std::pow(-2.f * t + 2.f, 3.f) * 0.5f;
    }

    inline float easeInSine(float t) { return 1.f - std::cos((t * 3.14159265f) * 0.5f); }
    inline float easeOutSine(float t) { return std::sin((t * 3.14159265f) * 0.5f); }
    inline float easeInOutSine(float t) { return -(std::cos(3.14159265f * t) - 1.f) * 0.5f; }

    inline float easeInExpo(float t) { return t <= 0.f ? 0.f : std::pow(2.f, 10.f * t - 10.f); }
    inline float easeOutExpo(float t) { return t >= 1.f ? 1.f : 1.f - std::pow(2.f, -10.f * t); }

    // Overshoot (geri tepme ile hafif aşma) — UI pop-in için ideal
    inline float easeOutBack(float t) {
        const float c1 = 1.70158f, c3 = c1 + 1.f;
        float u = t - 1.f;
        return 1.f + c3 * u * u * u + c1 * u * u;
    }

    // Elastik (yaylı titreşim)
    inline float easeOutElastic(float t) {
        if (t <= 0.f) return 0.f;
        if (t >= 1.f) return 1.f;
        const float c4 = (2.f * 3.14159265f) / 3.f;
        return std::pow(2.f, -10.f * t) * std::sin((t * 10.f - 0.75f) * c4) + 1.f;
    }

    // Zıplama
    inline float easeOutBounce(float t) {
        const float n1 = 7.5625f, d1 = 2.75f;
        if (t < 1.f / d1)      return n1 * t * t;
        else if (t < 2.f / d1) { t -= 1.5f / d1; return n1 * t * t + 0.75f; }
        else if (t < 2.5f / d1) { t -= 2.25f / d1; return n1 * t * t + 0.9375f; }
        else { t -= 2.625f / d1; return n1 * t * t + 0.984375f; }
    }

    // ── Enum + tek noktadan çağırma ─────────────────────────────────────────
    enum class Ease {
        Linear,
        InQuad, OutQuad, InOutQuad,
        InCubic, OutCubic, InOutCubic,
        InSine, OutSine, InOutSine,
        InExpo, OutExpo,
        OutBack, OutElastic, OutBounce
    };

    inline float apply(Ease e, float t) {
        t = clamp01(t);
        switch (e) {
        case Ease::Linear:     return linear(t);
        case Ease::InQuad:     return easeInQuad(t);
        case Ease::OutQuad:    return easeOutQuad(t);
        case Ease::InOutQuad:  return easeInOutQuad(t);
        case Ease::InCubic:    return easeInCubic(t);
        case Ease::OutCubic:   return easeOutCubic(t);
        case Ease::InOutCubic: return easeInOutCubic(t);
        case Ease::InSine:     return easeInSine(t);
        case Ease::OutSine:    return easeOutSine(t);
        case Ease::InOutSine:  return easeInOutSine(t);
        case Ease::InExpo:     return easeInExpo(t);
        case Ease::OutExpo:    return easeOutExpo(t);
        case Ease::OutBack:    return easeOutBack(t);
        case Ease::OutElastic: return easeOutElastic(t);
        case Ease::OutBounce:  return easeOutBounce(t);
        }
        return t;
    }

    // ── Zaman-tabanlı tween: bir değeri süre boyunca animasyonlar ───────────
    template<typename T>
    class Tweener {
    public:
        void start(const T& from, const T& to, float duration, Ease ease = Ease::OutCubic) {
            m_from = from; m_to = to;
            m_duration = (duration > 0.f) ? duration : 0.0001f;
            m_ease = ease; m_elapsed = 0.f; m_active = true; m_value = from;
        }

        void update(float dt) {
            if (!m_active) return;
            m_elapsed += dt;
            float t = clamp01(m_elapsed / m_duration);
            m_value = lerp(m_from, m_to, apply(m_ease, t));
            if (t >= 1.f) { m_active = false; if (m_onComplete) m_onComplete(); }
        }

        const T& value()   const { return m_value; }
        bool     active()  const { return m_active; }
        bool     finished() const { return !m_active && m_elapsed > 0.f; }
        void     onComplete(std::function<void()> cb) { m_onComplete = std::move(cb); }
        void     stop() { m_active = false; }

    private:
        T     m_from{}, m_to{}, m_value{};
        float m_duration = 1.f, m_elapsed = 0.f;
        Ease  m_ease = Ease::OutCubic;
        bool  m_active = false;
        std::function<void()> m_onComplete;
    };

} // namespace Tween