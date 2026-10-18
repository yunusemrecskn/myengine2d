#pragma once
#include "Scene/Reflection/Fields.h"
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
    // Özel kancalar (alan tanımına sığmayan bileşenler). Verilmişse genel
    // kayıt/yükleme yerine bunlar çalışır:
    //   write: bileşen varsa entityJson[key]'i yazar.
    //   read : entityJson[key] varsa bileşeni kurar ve okur (hatada istisna).
    void (*write)(entt::registry& reg, entt::entity e, nlohmann::json& entityJson) = nullptr;
    void (*read)(Scene& scene, Entity e, const nlohmann::json& entityJson) = nullptr;

    // ── Genel tanım (describe<T>) ──────────────────────────────────────────
    std::vector<FieldInfo> fields;
    void* (*find)(entt::registry& reg, entt::entity e) = nullptr;      // yoksa nullptr
    void* (*emplace)(entt::registry& reg, entt::entity e) = nullptr;
    const void* defaults = nullptr;   // varsayılan kurulmuş örnek (IfNotDefault)
    // Okumadan sonra: alanlar arası düzeltmeler, alanlara sığmayan anahtarlar ve
    // yan etkiler (doku yükleme). object = bileşenin JSON nesnesi.
    void (*afterRead)(Scene& scene, Entity e, void* component, const nlohmann::json& object) = nullptr;
    // Yazmadan sonra: alanlara sığmayan anahtarlar (out = bileşenin JSON nesnesi).
    void (*afterWrite)(const void* component, nlohmann::json& out) = nullptr;
};

// Alan listesiyle tanımlanan bileşen: kayıt ve yükleme genel kodla yapılır.
template <typename C>
ComponentInfo describe(std::string key, int order, std::vector<FieldInfo> fields) {
    ComponentInfo info;
    info.key = std::move(key);
    info.order = order;
    info.fields = std::move(fields);
    info.find = [](entt::registry& reg, entt::entity e) -> void* { return reg.try_get<C>(e); };
    info.emplace = [](entt::registry& reg, entt::entity e) -> void* { return &reg.emplace<C>(e); };
    static const C defaults{};
    info.defaults = &defaults;
    return info;
}

namespace ComponentRegistry {
// Aynı anahtar zaten kayıtlıysa (yerleşikler dahil) yerine geçer.
void add(ComponentInfo info);
// order'a göre sıralı.
const std::vector<ComponentInfo>& all();
const ComponentInfo* find(const std::string& key);
// Motorun kendi bileşenleri (Scene/Reflection/BuiltinComponents.cpp); kayıt
// ilk kullanımda bunları kendisi ekler.
std::vector<ComponentInfo> builtins();
}
