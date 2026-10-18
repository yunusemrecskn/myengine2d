#pragma once
#include <glm/glm.hpp>
#include <cstdint>
#include <random>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  Random — Oyun için rastgelelik
//
//  rand() yerine Mersenne Twister; deterministik tekrar için seed verilebilir
//  (aynı seed = aynı oyun akışı, hata ayıklama ve speedrun testleri için).
//
//      float x  = Random::range(-100.f, 100.f);
//      int   dmg = Random::range(8, 12);
//      if (Random::chance(0.25f)) dropLoot();
//      auto dir = Random::direction();          // birim yön vektörü
//      auto& e  = Random::pick(dusmanListesi);
// ══════════════════════════════════════════════════════════════════════════════
class SessionScope;

namespace Random {

namespace detail {
// Tek üreteç motorun içinde (Core/Random.cpp) tanımlıdır. Satır içi bir
// fonksiyonun yerel statiği olsaydı Windows'ta her DLL (script modülü dahil)
// kendi kopyasını alırdı: script'in Random::seed'i motoru etkilemezdi.
std::mt19937& engine();
}  // namespace detail

// Aynı tohum → aynı sayı dizisi. Tekrarlanabilir testler için.
inline void seed(std::uint32_t value) { detail::engine().seed(value); }

// Yeniden rastgele tohumlar.
void reseed();
// Oyun oturumu (Runtime/GameSession): üreteci saklar ve taze bir tohumla
// başlatır; oturum bitince saklanan üreteç kaldığı yerden sürer. Oyunun
// koyduğu sabit tohum editöre ve sonraki Oynat'a taşınmaz.
SessionScope beginSession();

// [min, max] aralığında tamsayı (her iki uç dahil).
inline int range(int min, int max) {
    if (min > max) std::swap(min, max);
    return std::uniform_int_distribution<int>(min, max)(detail::engine());
}

// [min, max) aralığında ondalık.
inline float range(float min, float max) {
    if (min > max) std::swap(min, max);
    return std::uniform_real_distribution<float>(min, max)(detail::engine());
}

inline float value() { return range(0.f, 1.f); }          // [0, 1)

// p olasılıkla true (p = 0.25 → %25).
inline bool chance(float p) { return value() < p; }

inline bool coinFlip() { return range(0, 1) == 1; }

inline int sign() { return coinFlip() ? 1 : -1; }

// Bileşen bazında rastgele vektör.
inline glm::vec2 range(const glm::vec2& min, const glm::vec2& max) {
    return { range(min.x, max.x), range(min.y, max.y) };
}

// Birim çember üzerinde rastgele YÖN (uzunluk = 1).
inline glm::vec2 direction() {
    const float a = range(0.f, 6.2831853f);
    return { std::cos(a), std::sin(a) };
}

// Yarıçapı `radius` olan dairenin İÇİNDE düzgün dağılımlı nokta.
inline glm::vec2 insideCircle(float radius = 1.f) {
    // sqrt olmadan merkeze yığılır; sqrt düzgün alan dağılımı verir.
    return direction() * (radius * std::sqrt(value()));
}

// Konteynerden rastgele eleman (boşsa davranış tanımsızdır — önce boş mu bak).
template <typename Container>
inline auto& pick(Container& c) {
    return c[static_cast<size_t>(range(0, static_cast<int>(c.size()) - 1))];
}
template <typename Container>
inline const auto& pick(const Container& c) {
    return c[static_cast<size_t>(range(0, static_cast<int>(c.size()) - 1))];
}

// Ağırlıklı seçim: ağırlıkların indeksini döndürür (ganimet tabloları için).
inline int pickWeighted(const std::vector<float>& weights) {
    float total = 0.f;
    for (float w : weights) total += (w > 0.f ? w : 0.f);
    if (total <= 0.f) return -1;
    float roll = range(0.f, total);
    for (size_t i = 0; i < weights.size(); ++i) {
        const float w = weights[i] > 0.f ? weights[i] : 0.f;
        if (roll < w) return static_cast<int>(i);
        roll -= w;
    }
    return static_cast<int>(weights.size()) - 1;
}

// Alfa = 1 olan rastgele parlak renk (hata ayıklama/efekt için).
inline glm::vec4 color() {
    return { range(0.3f, 1.f), range(0.3f, 1.f), range(0.3f, 1.f), 1.f };
}

}  // namespace Random
