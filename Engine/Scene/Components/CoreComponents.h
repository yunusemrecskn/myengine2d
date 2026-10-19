#pragma once
// Çekirdek: ad, gruplar, dönüşüm, sahne ağacı, prefab örneği bileşenleri. Toplayıcı: Scene/Components/Components.h
#include <glm/glm.hpp>
#include <string>
#include <vector>
#include <cstdint>
#include <glm/gtc/matrix_transform.hpp>
#include <entt/entt.hpp>

// ─── Tag: Entity'nin ismi/kimliği ─────────────────────────────────────────
struct TagComponent {
    std::string name;
    explicit TagComponent(std::string n = "Entity") : name(std::move(n)) {}
};

// ─── Group: Entity'yi isimli KÜMELERE sokar ──────────────────────────────
//  Tag tek bir isimdir ("Player"); grup ise çoklu ve sorgulanabilir bir
//  etikettir. Godot'un "node groups" kavramının karşılığı.
//
//      scene.addToGroup(e, "enemy");
//      for (Entity d : scene.findAllInGroup("enemy")) d.get<Health>().hp -= 10;
//
//  Tipik kullanım: "enemy", "pickup", "solid", "damageable", "checkpoint".
//  Kod tek tek entity aramak yerine ANLAMLI kümelerle çalışır.
struct GroupComponent {
    std::vector<std::string> groups;

    bool has(const std::string& g) const {
        return std::find(groups.begin(), groups.end(), g) != groups.end();
    }
    void add(const std::string& g) {
        if (!g.empty() && !has(g)) groups.push_back(g);
    }
    void remove(const std::string& g) {
        groups.erase(std::remove(groups.begin(), groups.end(), g), groups.end());
    }
};

// ─── Transform: Konum, döndürme, ölçek ───────────────────────────────────
struct TransformComponent {
    glm::vec3 position = { 0.f, 0.f, 0.f };
    glm::vec3 rotation = { 0.f, 0.f, 0.f }; // Euler açıları (derece)
    glm::vec3 scale = { 1.f, 1.f, 1.f };

    glm::mat4 getMatrix() const {
        glm::mat4 m = glm::mat4(1.f);
        m = glm::translate(m, position);
        m = glm::rotate(m, glm::radians(rotation.z), { 0.f, 0.f, 1.f });
        m = glm::rotate(m, glm::radians(rotation.y), { 0.f, 1.f, 0.f });
        m = glm::rotate(m, glm::radians(rotation.x), { 1.f, 0.f, 0.f });
        m = glm::scale(m, scale);
        return m;
    }
};

// ─── Sahne ağacı: ebeveyn ve sıralı çocuklar ─────────────────────────────
// Godot'taki düğüm ağacının karşılığı. Bir nesnenin TransformComponent'i
// EBEVEYNİNE GÖRELİDİR: ebeveyn hareket edince, döndükçe ya da ölçeklendikçe
// çocuklar onunla birlikte gider (oyuncunun silahı, kameranın oyuncuyu
// izlemesi, bir aracın tekerlekleri...). Ebeveyni olmayan nesnelerde yerel ve
// dünya dönüşümü aynıdır. Yalnız ağaçta yer alan nesnelerde bulunur; ilişkiler
// Scene/Hierarchy.h ile kurulur (elle değiştirmeyin).
struct RelationshipComponent {
    entt::entity parent = entt::null;
    std::vector<entt::entity> children;   // sıralı: hiyerarşi ve dosya sırası
};

// ─── Nesne durumu: etkin, görünür, işleme modu (C1.1) ─────────────────────
//  Godot'taki visible + process_mode, Unity'deki SetActive. Bileşen yalnız
//  varsayılandan farklıysa bulunur. Etkinlik ve görünürlük alt ağaca geçer:
//  kapalı (ya da gizli) ebeveynin çocukları da kapalıdır (gizlidir).
//    Kapalı: çizilmez, script'i güncellenmez (başlamamışsa başlamaz), fizik
//            gövdesi devre dışı, animasyon/parçacık/yol bulma durur.
//    Gizli : yalnız çizilmez; çalışmaya devam eder.
//  İşleme modu sahne duraklatıldığında (Scene::setPaused) kimin çalışacağını
//  söyler: Miras (ebeveyninki; kökte Duraklatılabilir), Duraklatılabilir,
//  Her zaman (duraklatma menüsü), Yalnız duraklatılınca, Kapalı (hiç işlemez
//  ama görünür).
enum class ProcessMode : std::uint8_t { Inherit, Pausable, Always, WhenPaused, Disabled };
struct EntityStateComponent {
    bool        enabled = true;
    bool        visible = true;
    ProcessMode processMode = ProcessMode::Inherit;
};
// Çalışma zamanı etiketleri (Scene::refreshEntityStates kurar; kaydedilmez).
struct DisabledTag {};   // nesne ya da bir atası kapalı
struct HiddenTag {};     // çizilmez: kapalı ya da gizli
struct FrozenTag {};     // işleme moduna göre bu karede işlemez (duraklatma, Kapalı mod)

// ─── Prefab örneği (iç içe sahne) ─────────────────────────────────────────
// Godot'ta bir sahneyi başka bir sahneye örnek olarak koymanın karşılığı.
// Örneğin kökünde kaynak dosya tutulur; alt ağaç o dosyadan kurulur. Sahne
// dosyasına yalnız kökün adı, dönüşümü, grupları ve örneğe SONRADAN eklenen
// çocuklar yazılır. Böylece prefab düzenlenince bütün örnekler bir sonraki
// yüklemede güncellenir.
struct PrefabInstanceComponent {
    std::string source;     // proje köküne göreli prefab (ya da sahne) dosyası
    bool missing = false;   // kaynak açılamadı: yer tutucu, referans korunur
    // Kaynak açılamadıysa dosyadaki geçersiz kılmalar (JSON metni) olduğu gibi
    // saklanır ve geri yazılır: prefab dönünce kaybolmamış olurlar.
    std::string keptOverrides;
};

// Bir örneğin içinden (kaynak dosyadan) gelen nesne. Sahneye yazılmaz;
// değiştirmek için prefab açılır ya da örneğin bağlantısı koparılır.
struct PrefabPartComponent {
    entt::entity instanceRoot = entt::null;
};
