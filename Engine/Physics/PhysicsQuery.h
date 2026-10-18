#pragma once
#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <cstdint>
#include <vector>
#include "Scene/Components/Components.h"

class Scene;

// ══════════════════════════════════════════════════════════════════════════════
//  Physics sorguları — "orada ne var?" sorusunun cevabı
//
//  Bunlar olmadan oyun kodu zemin/menzil/görüş testi için TÜM entity'leri elle
//  dolaşmak zorunda kalır (yavaş, hatalı, tekrar eden kod). Box2D'nin uzamsal
//  ağacını kullanmak hem doğru hem çok daha hızlıdır.
//
//      // Zemin var mı? (platform oyununun en sık ihtiyacı)
//      if (Physics::isOnFloor(scene, self)) zipla();
//
//      // Görüş hattı: oyuncuyu duvar arkasından görme
//      auto hit = Physics::raycast(scene, dusmanPos, oyuncuPos);
//      if (hit && hit.entity == oyuncu) atesEt();
//
//      // Patlama yarıçapındaki herkes
//      for (auto e : Physics::overlapCircle(scene, merkez, 120.f))
//          hasarVer(e);
//
//  Tüm konumlar PİKSEL cinsindendir; metre dönüşümü içeride yapılır.
// ══════════════════════════════════════════════════════════════════════════════
namespace Physics {

struct RayHit {
    bool         hit    = false;
    entt::entity entity = entt::null;
    glm::vec2    point{0.f, 0.f};    // çarpma noktası (piksel)
    glm::vec2    normal{0.f, 0.f};   // yüzey normali (birim)
    float        distance = 0.f;     // başlangıçtan uzaklık (piksel)

    explicit operator bool() const { return hit; }
};

// İki nokta arasında ışın atar; EN YAKIN engeli döndürür.
RayHit raycast(Scene& scene, const glm::vec2& from, const glm::vec2& to,
               std::uint16_t mask = CollisionLayer::All);

// Yön + uzunlukla ışın (yön normalize edilmese de olur).
RayHit raycastDirection(Scene& scene, const glm::vec2& origin,
                        const glm::vec2& direction, float length,
                        std::uint16_t mask = CollisionLayer::All);

// Verilen entity'yi yok sayan ışın — nesnenin kendi collider'ına takılmasın.
RayHit raycastIgnoring(Scene& scene, const glm::vec2& from, const glm::vec2& to,
                       entt::entity ignore,
                       std::uint16_t mask = CollisionLayer::All);

// Dikdörtgenle örtüşen entity'ler (merkez + YARI boyut, piksel).
std::vector<entt::entity> overlapBox(Scene& scene, const glm::vec2& center,
                                     const glm::vec2& halfSize,
                                     std::uint16_t mask = CollisionLayer::All);

// Daireyle örtüşen entity'ler (piksel yarıçap).
std::vector<entt::entity> overlapCircle(Scene& scene, const glm::vec2& center,
                                        float radius,
                                        std::uint16_t mask = CollisionLayer::All);

// Noktanın içinde bulunduğu ilk entity (fare ile nesne seçme vb.).
entt::entity pointQuery(Scene& scene, const glm::vec2& point,
                        std::uint16_t mask = CollisionLayer::All);

// Entity'nin ayaklarının hemen altında katı bir yüzey var mı?
// Collider'ının alt kenarından `probeDistance` piksel aşağı ışın atar.
// Yukarı doğru hızlıyken false döner → zıplama tepesinde çift zıplama olmaz.
bool isOnFloor(Scene& scene, entt::entity entity, float probeDistance = 4.f,
               std::uint16_t mask = CollisionLayer::All);

// Duvara temas (yön: -1 sol, +1 sağ).
bool isOnWall(Scene& scene, entt::entity entity, float direction,
              float probeDistance = 3.f,
              std::uint16_t mask = CollisionLayer::All);

}  // namespace Physics
