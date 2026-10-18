#pragma once
#include <cmath>
#include <string>
#include "Scene/Components/Components.h"
#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  Hierarchy — sahne ağacı (ebeveyn-çocuk) ve dünya dönüşümleri
//
//  TransformComponent ebeveyne görelidir. Bir nesnenin dünyadaki yeri, kökten
//  kendisine kadar bütün yerel dönüşümlerin çarpımıdır:
//
//      Oyuncu (100, 0)                  → dünyada (100, 0)
//        └─ Silah (20, 5), 30°          → dünyada (120, 5), 30°
//
//  2D'de dönüşüm afin bir matristir: konum + iki eksen (dönüş ve ölçek; ebeveyn
//  eşit olmayan ölçekle dönerse eğilme de). Çizim bu eksenleri olduğu gibi
//  kullanır; fizik ve editör dönüş/ölçek gerektiğinde eksenlerden türetir.
//
//  Ağaçta olmayan nesneler (RelationshipComponent'siz) köktür ve ek maliyet
//  yoktur: dünya dönüşümleri yerel dönüşümleridir.
// ══════════════════════════════════════════════════════════════════════════════
namespace Hierarchy {

// 2D afin dünya dönüşümü.
struct World {
    glm::vec2 position{ 0.f, 0.f };
    float     z = 0.f;
    glm::vec2 axisX{ 1.f, 0.f };   // yerel +X'in dünyadaki karşılığı (ölçek dahil)
    glm::vec2 axisY{ 0.f, 1.f };   // yerel +Y'nin dünyadaki karşılığı (ölçek dahil)

    // Yerel nokta → dünya.
    glm::vec2 apply(const glm::vec2& local) const {
        return position + axisX * local.x + axisY * local.y;
    }
    // Yerel yön (öteleme olmadan) → dünya.
    glm::vec2 applyVector(const glm::vec2& v) const { return axisX * v.x + axisY * v.y; }
    // Dünya noktası → bu dönüşümün yerel uzayı. Dejenere (ölçek 0) ise orijin.
    glm::vec2 toLocal(const glm::vec2& worldPoint) const;
    glm::vec2 toLocalVector(const glm::vec2& worldVector) const;

    float     rotationDegrees() const;   // X ekseninin açısı
    glm::vec2 scale() const;             // eksen uzunlukları; aynalamada Y negatif
    float     determinant() const { return axisX.x * axisY.y - axisX.y * axisY.x; }
    // Sıfır ölçekli (tekil) dönüşüm tersine çevrilemez: dünyadan yerele
    // çeviriler anlamsızdır, yerel değerler olduğu gibi korunur.
    bool      invertible() const { return std::abs(determinant()) >= 1e-12f; }

    // this ∘ child: child yerel dönüşümünü bu dönüşümün içine yerleştirir.
    World operator*(const World& child) const;
};

// Bir TransformComponent'in kendi (yerel) dönüşümü. Yalnız Z dönüşü ve X/Y
// ölçeği hesaba katılır; X/Y eğimi (3B dönüş) ağaçta taşınmaz.
World local(const TransformComponent& t);

// Nesnenin dünya dönüşümü (kökten itibaren). Transform'u yoksa birim döner.
World world(const entt::registry& reg, entt::entity e);
// Nesnenin ebeveyninin dünya dönüşümü (kökse birim).
World parentWorld(const entt::registry& reg, entt::entity e);

// ── Sorgular ────────────────────────────────────────────────────────────────
entt::entity parent(const entt::registry& reg, entt::entity e);
bool hasParent(const entt::registry& reg, entt::entity e);
const std::vector<entt::entity>& children(const entt::registry& reg, entt::entity e);
// ancestor, e'nin kendisi ya da atalarından biri mi?
bool isAncestorOrSelf(const entt::registry& reg, entt::entity ancestor, entt::entity e);
// e ve bütün alt ağacı; ebeveyn her zaman çocuklarından önce gelir.
void collectSubtree(const entt::registry& reg, entt::entity e, std::vector<entt::entity>& out);
// Kökler (ebeveyni olmayanlar), oluşturulma sırasıyla.
std::vector<entt::entity> roots(const entt::registry& reg);

// ── Adlar ──────────────────────────────────────────────────────────────────
// Kardeşler (aynı ebeveynin çocukları; ebeveynsizler kendi aralarında) aynı
// adı taşımaz (Godot gibi): hiyerarşide hangisinin hangisi olduğu belli olur,
// findChild("Silah") tek sonuç verir. Farklı ebeveynlerin çocukları aynı adı
// taşıyabilir (her düşmanın "Silah"ı).
//
// `wanted` kardeşler arasında kullanılıyorsa sonuna sayı eklenir:
// "Coin" → "Coin 2" → "Coin 3". `self` karşılaştırmaya katılmaz.
std::string uniqueName(const entt::registry& reg, entt::entity parent, const std::string& wanted,
                       entt::entity self = entt::null);
// Nesnenin adını kardeşleri arasında benzersiz yapar. Ad değiştiyse true.
bool makeNameUnique(entt::registry& reg, entt::entity e);
// Bu nesneyle aynı adı taşıyan kardeş var mı?
bool hasDuplicateName(const entt::registry& reg, entt::entity e);
// Bütün sahnede kardeşler arasındaki aynı adları numaralandırır (eski
// sahneler için). Yeniden adlandırılan nesne sayısı.
int makeAllNamesUnique(entt::registry& reg);

// ── Değişiklik ──────────────────────────────────────────────────────────────
// child'ı newParent'ın çocuğu yapar (entt::null → köke taşır). index < 0 ise
// sona eklenir, aksi halde o sıraya. keepWorld: nesne dünyada yerinde kalır,
// yerel dönüşümü yeni ebeveyne göre yeniden hesaplanır (editörde sürükle-bırak).
// Nesneyi kendi alt ağacına bağlamak reddedilir (false).
bool setParent(entt::registry& reg, entt::entity child, entt::entity newParent,
               bool keepWorld = true, int index = -1);

// Dünya konumunu ayarlar (yerel konum ebeveyne göre hesaplanır).
void setWorldPosition(entt::registry& reg, entt::entity e, const glm::vec2& position);
// Dünya konumu + açısını ayarlar (fizik gövdesi → nesne). Ölçek korunur.
void setWorldPose(entt::registry& reg, entt::entity e, const glm::vec2& position,
                  float rotationDegrees);
// Dünya dönüşümünü (konum, açı, ölçek) ayarlar; eğilme yok sayılır.
void setWorldTransform(entt::registry& reg, entt::entity e, const glm::vec2& position,
                       float rotationDegrees, const glm::vec2& scale);

// Bir nesne yok edilirken ağaçtaki bağlarını temizler: ebeveynin çocuk
// listesinden çıkar, çocuklarını köke taşır. Scene bunu registry'nin
// on_destroy sinyaline bağlar; ağaçta sarkık handle kalmaz.
void onRelationshipDestroyed(entt::registry& reg, entt::entity e);

} // namespace Hierarchy
