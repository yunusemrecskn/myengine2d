#pragma once
// Ters kinematik bileşenleri. Toplayıcı: Scene/Components/Components.h
#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <string>

// ─── İki kemikli IK (Godot SkeletonModification2DTwoBoneIK) ──────────────
//  Bu bileşen "üst kemik" nesnesine (omuz, kalça) eklenir. Zincir sahne
//  ağacından okunur:
//
//      Omuz (TwoBoneIK)          ← üst kemiğin dönüş noktası
//        └─ Dirsek               ← alt kemiğin dönüş noktası (joint)
//             └─ El              ← uç (tip): hedefe uzanan nokta
//
//  Kemik boyları dirseğin omuza, elin dirseğe göre yerel konumundan gelir;
//  yani kemik görselleri (Sprite) nesnelere olduğu gibi takılır, ayrı bir
//  iskelet kaynağı gerekmez. Her karede (animasyondan sonra) omuzun ve dirseğin
//  yerel dönüşü, uç hedefe değecek şekilde kosinüs kuralıyla çözülür. Hedef
//  erişilemeyecek kadar uzaksa kol hedefe doğru gerilir.
//
//  joint/tip boşsa ilk çocuk ve onun ilk çocuğu kullanılır. target bir nesne
//  adıdır (sahnede aranır); boşsa targetPosition (dünya) kullanılır, script
//  onu her karede yazabilir. weight 0..1 animasyonla IK arasında karıştırır.
struct TwoBoneIKComponent {
    std::string target;                     // hedef nesnenin adı (boş: targetPosition)
    glm::vec2   targetPosition{ 64.f, 0.f };   // dünya uzayında hedef
    std::string joint;                      // dirsek: bu nesnenin çocuğu (boş: ilk çocuk)
    std::string tip;                        // uç: dirseğin çocuğu (boş: ilk çocuk)
    bool        flip = false;               // dirseğin büküldüğü yön
    float       weight = 1.f;               // 0: animasyon, 1: tam IK
    bool        enabled = true;

    // ── Durum (serileştirilmez) ─────────────────────────────────────────
    bool  reached = false;                  // uç son karede hedefe değdi mi
    float reach = 0.f;                      // zincirin toplam boyu (px, dünya)
};
