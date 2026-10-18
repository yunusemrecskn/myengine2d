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

    // ── Tür ve varlık sorguları (describe<T> doldurur) ─────────────────────
    entt::id_type type = 0;   // entt::type_hash<T>
    bool (*has)(const entt::registry& reg, entt::entity e) = nullptr;
    void (*remove)(entt::registry& reg, entt::entity e) = nullptr;

    // ── Editör bilgisi (Faz B8c) ───────────────────────────────────────────
    // Unity'nin [AddComponentMenu]'sü gibi bileşenin tanımıyla birlikte durur:
    // "Bileşen ekle" menüsü, Inspector kart başlığı ve simgeler buradan gelir.
    // Simge bir addır ("box", "ui-button"); editör kendi çizimine eşler.
    // name boşsa bileşen menüde görünmez.
    std::string name;            // "Kutu Çarpıştırıcı"
    std::string category;        // menü başlığı: "Fizik"
    std::string icon;            // "box"
    std::string keywords;        // menüde arama: "box collider çarpışma"
    // Nesnenin simgesi (hiyerarşi, Inspector başlığı): bileşenleri arasında en
    // yüksek öncelikli olanın simgesi. 0 = nesnenin simgesini belirlemez.
    int iconPriority = 0;

    // ── Animasyon (Faz B8d) ────────────────────────────────────────────────
    // Canlandırılabilir alanların iz kimliği "<animPrefix>.<alan anahtarı>"
    // ("light.energy"); animGroup editörün "İz ekle" menüsündeki gruptur.
    std::string animPrefix;
    std::string animGroup;

    ComponentInfo& animation(std::string prefix, std::string group) {
        animPrefix = std::move(prefix);
        animGroup = std::move(group);
        return *this;
    }
    ComponentInfo& menu(std::string category_, std::string name_, std::string icon_,
                        std::string keywords_ = {}) {
        category = std::move(category_);
        name = std::move(name_);
        icon = std::move(icon_);
        keywords = std::move(keywords_);
        return *this;
    }
    ComponentInfo& entityIcon(int priority) {
        iconPriority = priority;
        return *this;
    }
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
    info.type = entt::type_hash<C>::value();
    info.has = [](const entt::registry& reg, entt::entity e) { return reg.all_of<C>(e); };
    info.remove = [](entt::registry& reg, entt::entity e) { reg.remove<C>(e); };
    return info;
}

namespace ComponentRegistry {
// Aynı anahtar zaten kayıtlıysa (yerleşikler dahil) yerine geçer.
void add(ComponentInfo info);
// order'a göre sıralı.
const std::vector<ComponentInfo>& all();
const ComponentInfo* find(const std::string& key);
const ComponentInfo* findType(entt::id_type type);
template <typename C> const ComponentInfo* find() { return findType(entt::type_hash<C>::value()); }
// Motorun kendi bileşenleri (Scene/Reflection/BuiltinComponents.cpp); kayıt
// ilk kullanımda bunları kendisi ekler.
std::vector<ComponentInfo> builtins();
}
