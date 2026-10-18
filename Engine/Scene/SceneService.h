#pragma once
#include <entt/entt.hpp>

// ══════════════════════════════════════════════════════════════════════════════
//  SceneService — sahnenin sahip olduğu, üst katmanın kurduğu nesne (Faz B7)
//
//  Fizik dünyası, yol bulma durumu gibi. Sahne türlerini bilmez: servisleri
//  kayıt defterinden ÖNCE ve eklenme sırasının tersiyle kapatır; bir nesne yok
//  edilmeden hemen önce (bileşenleri hâlâ yerindeyken) her servise haber verir.
// ══════════════════════════════════════════════════════════════════════════════
class SceneService {
public:
    virtual ~SceneService() = default;
    virtual void onEntityDestroying(entt::entity /*entity*/) {}
};
