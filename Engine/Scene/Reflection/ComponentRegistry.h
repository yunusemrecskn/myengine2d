#pragma once
#include "nlohmann/json.hpp"
#include <entt/entt.hpp>
#include <string>
#include <vector>

class Scene;
class Entity;

// ══════════════════════════════════════════════════════════════════════════════
//  ComponentRegistry — bileşenlerin tek kaydı (Faz B8)
//
//  Sahne dosyası kaydı/yüklemesi bu listeyi sırasıyla dolaşır. Sıra yükleme
//  sırasıdır ve önemlidir: fizik gövdesi çarpıştırıcılardan önce kurulur.
//  (B8b'de alanlar genel tanımlara, B8c'de editörün bileşen menüsü buraya geçer.)
// ══════════════════════════════════════════════════════════════════════════════
struct ComponentInfo {
    std::string key;    // sahne dosyasındaki anahtar ("Sprite")
    int         order = 0;
    // Bileşen varsa entityJson[key]'i yazar.
    void (*write)(entt::registry& reg, entt::entity e, nlohmann::json& entityJson) = nullptr;
    // entityJson[key] varsa bileşeni kurar ve okur (hatalı değerde istisna atar).
    void (*read)(Scene& scene, Entity e, const nlohmann::json& entityJson) = nullptr;
};

namespace ComponentRegistry {
// Aynı anahtar zaten kayıtlıysa yerine geçer.
void add(ComponentInfo info);
// order'a göre sıralı.
const std::vector<ComponentInfo>& all();
const ComponentInfo* find(const std::string& key);
}
