#pragma once
#include <glm/glm.hpp>
#include <algorithm>
#include <cmath>

// ══════════════════════════════════════════════════════════════════════════════
//  Math — Oyun kodunda sürekli lazım olan küçük yardımcılar
//
//  Oyun mantığı yazarken tekrar tekrar elle yazılan işlemler (bir değeri
//  hedefe doğru sabit hızla yaklaştırma, açı farkını en kısa yönden alma,
//  bir aralıktan diğerine haritalama...) burada tek yerde toplanır.
//
//      x = Math::moveToward(x, hedef, hiz * dt);   // ivmesiz yaklaşma
//      a = Math::lerpAngle(a, hedefAci, 0.2f);     // 350° → 10° kısa yoldan
//      t = Math::remap(hp, 0, 100, 0.f, 1.f);      // can → doluluk oranı
// ══════════════════════════════════════════════════════════════════════════════
namespace Math {

inline constexpr float PI  = 3.14159265358979323846f;
inline constexpr float TAU = PI * 2.f;

inline float radians(float degrees) { return degrees * (PI / 180.f); }
inline float degrees(float radians) { return radians * (180.f / PI); }

template <typename T>
inline T clamp(T value, T lo, T hi) { return value < lo ? lo : (value > hi ? hi : value); }

inline float clamp01(float v) { return clamp(v, 0.f, 1.f); }

inline float sign(float v) { return v > 0.f ? 1.f : (v < 0.f ? -1.f : 0.f); }

// Değeri hedefe doğru EN FAZLA `delta` kadar yaklaştırır; hedefi aşmaz.
// Lerp'ten farkı: hız sabittir ve hedefe gerçekten VARIR (lerp asla varmaz).
inline float moveToward(float from, float to, float delta) {
    const float diff = to - from;
    if (std::abs(diff) <= delta) return to;
    return from + sign(diff) * delta;
}

inline glm::vec2 moveToward(const glm::vec2& from, const glm::vec2& to, float delta) {
    const glm::vec2 diff = to - from;
    const float len = glm::length(diff);
    if (len <= delta || len < 1e-6f) return to;
    return from + diff / len * delta;
}

// Kare-alma olmadan uzaklık karşılaştırması (sıralama/menzil testleri için).
inline float distanceSquared(const glm::vec2& a, const glm::vec2& b) {
    const glm::vec2 d = a - b;
    return d.x * d.x + d.y * d.y;
}
inline float distance(const glm::vec2& a, const glm::vec2& b) {
    return std::sqrt(distanceSquared(a, b));
}
inline bool withinRange(const glm::vec2& a, const glm::vec2& b, float range) {
    return distanceSquared(a, b) <= range * range;
}

// Sıfır uzunluklu vektörde NaN üretmeyen normalize.
inline glm::vec2 normalizedOrZero(const glm::vec2& v) {
    const float len = glm::length(v);
    return len > 1e-6f ? v / len : glm::vec2{0.f, 0.f};
}

// Bir aralıktan diğerine doğrusal haritalama (girdi aralığı dışına taşabilir).
inline float remap(float value, float inMin, float inMax, float outMin, float outMax) {
    if (std::abs(inMax - inMin) < 1e-9f) return outMin;
    return outMin + (value - inMin) / (inMax - inMin) * (outMax - outMin);
}
inline float remapClamped(float value, float inMin, float inMax,
                          float outMin, float outMax) {
    return clamp(remap(value, inMin, inMax, outMin, outMax),
                 std::min(outMin, outMax), std::max(outMin, outMax));
}

// Değeri [0, range) aralığına sarar (negatiflerde de doğru çalışır).
inline float wrap(float value, float range) {
    if (range <= 0.f) return 0.f;
    const float r = std::fmod(value, range);
    return r < 0.f ? r + range : r;
}

// Izgaraya oturtma (snap) — editör ve tile tabanlı hareket için.
inline float snapped(float value, float step) {
    if (step <= 0.f) return value;
    return std::round(value / step) * step;
}
inline glm::vec2 snapped(const glm::vec2& v, float step) {
    return { snapped(v.x, step), snapped(v.y, step) };
}

// İki açı arasındaki EN KISA fark (derece) — sonuç [-180, 180].
inline float angleDelta(float fromDeg, float toDeg) {
    float d = std::fmod(toDeg - fromDeg + 180.f, 360.f);
    if (d < 0.f) d += 360.f;
    return d - 180.f;
}

// Açılar arası lerp: 350° → 10° arası 20° döner, 340° değil.
inline float lerpAngle(float fromDeg, float toDeg, float t) {
    return fromDeg + angleDelta(fromDeg, toDeg) * clamp01(t);
}

// Açıyı hedefe doğru sabit hızla döndürür (en kısa yön).
inline float rotateToward(float fromDeg, float toDeg, float maxDeltaDeg) {
    const float d = angleDelta(fromDeg, toDeg);
    if (std::abs(d) <= maxDeltaDeg) return toDeg;
    return fromDeg + sign(d) * maxDeltaDeg;
}

// Vektörün yönü (derece, +x ekseninden saat yönünün tersine).
inline float angleOf(const glm::vec2& v) { return degrees(std::atan2(v.y, v.x)); }
// Dereceden birim yön vektörü.
inline glm::vec2 fromAngle(float deg) {
    const float r = radians(deg);
    return { std::cos(r), std::sin(r) };
}
inline glm::vec2 rotate(const glm::vec2& v, float deg) {
    const float r = radians(deg), c = std::cos(r), s = std::sin(r);
    return { v.x * c - v.y * s, v.x * s + v.y * c };
}

// Kare hızından bağımsız yumuşatma. Sabit `t` ile lerp, FPS değişince farklı
// hızda yumuşatır; bu sürüm dt'yi hesaba katar (kamera takibi vb. için).
inline float damp(float from, float to, float smoothing, float dt) {
    if (smoothing <= 0.f) return to;
    return to + (from - to) * std::exp(-dt / smoothing);
}
inline glm::vec2 damp(const glm::vec2& from, const glm::vec2& to,
                      float smoothing, float dt) {
    if (smoothing <= 0.f) return to;
    const float k = std::exp(-dt / smoothing);
    return to + (from - to) * k;
}

// AABB örtüşme testi (merkez + yarı-boyut) — tetik/menzil kontrolleri için.
inline bool aabbOverlap(const glm::vec2& centerA, const glm::vec2& halfA,
                        const glm::vec2& centerB, const glm::vec2& halfB) {
    return std::abs(centerA.x - centerB.x) < (halfA.x + halfB.x) &&
           std::abs(centerA.y - centerB.y) < (halfA.y + halfB.y);
}

}  // namespace Math
