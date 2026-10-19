#pragma once
// Fizik: gövde, çarpışma katmanları, çarpıştırıcılar, karakter gövdesi, eklem bileşenleri. Toplayıcı: Scene/Components/Components.h
#include <glm/glm.hpp>
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>
#include <cstdint>
#include <entt/entt.hpp>

// ─── RigidBody: Box2D fizik bileşeni ──────────────────────────────────────
struct RigidBodyComponent {
    enum class BodyType { Static, Dynamic, Kinematic };
    BodyType type = BodyType::Dynamic;
    float    gravityScale = 1.f;
    bool     fixedRotation = false;

    // Hareketi yavaşlatır (hava sürtünmesi benzeri)
    float    linearDamping = 0.f;
    float    angularDamping = 0.1f;

    // Hızlı nesneler için sürekli çarpışma algılaması (tunneling önler)
    bool     bullet = false;

    // Durunca uykuya geçebilir mi (Godot can_sleep). Uyuyan gövde hiç
    // hesaplanmaz; bir şey çarpınca kendiliğinden uyanır. Kapatmak yalnız her
    // an tepki vermesi gereken özel gövdeler (ör. elle itilen) için gerekir.
    bool     canSleep = true;

    // ── Çalışma zamanı (fizik sistemi yazar; kaydedilmez) ───────────────
    // Box2D b2BodyId handle'ı (heap'te tutulur, fizik sistemi set eder)
    void* runtimeBody = nullptr;
    // Physics::applyForce/applyTorque'un bu karede biriktirdiği sürekli kuvvet
    // (Box2D birimi). Sonraki karenin her sabit fizik adımında uygulanır.
    glm::vec2 pendingForce = { 0.f, 0.f };
    float     pendingTorque = 0.f;
    bool      forceWritten = false;
    bool      forceStale = false;   // adım atılmayan karede bekledi; yeni yazan değiştirir
    // Box2D'ye son yazılan gövde ayarlarının özeti: alanlar oyun sırasında
    // değişince (gravityScale, tür...) gövde güncellenir.
    std::uint64_t runtimeConfig = 0;
    // Kinematik gövde Transform'daki konuma hızla sürülüyor (tween, animasyon).
    bool      drivenByTransform = false;
    // Gövde ile Transform'un son eşitlendiği andaki Transform değerleri
    // (yerel x, y, açı). Transform bundan farklıysa onu oyun kodu değiştirmiştir
    // (gövde Transform'a taşınır); aynıysa ve gövde başka yerdeyse gövdeyi
    // Box2D çağrısı ya da ebeveyn hareketi oynatmıştır (Transform gövdeye uyar).
    glm::vec3 runtimeSyncedPose = { 0.f, 0.f, 0.f };
    bool      runtimeSyncedValid = false;
    // Fizik interpolasyonu (C1.2): son sabit adımdan önceki poz ve gövdenin
    // en son hareket ettiği adımın numarası (dinamik gövdeler).
    glm::vec3     runtimePrevPose = { 0.f, 0.f, 0.f };
    std::uint32_t runtimeMovedStep = 0;
};

// ─── Çarpışma katmanı bitleri ────────────────────────────────────────────
//  Neyin neyle çarpışacağını belirler (Godot'un layer/mask'i).
//    category = "ben hangi katmandayım"
//    mask     = "hangi katmanlarla çarpışırım"
//  İki şekil ancak KARŞILIKLI olarak birbirinin maskesindeyse çarpışır.
//  Örnek: mermi düşmana çarpsın ama oyuncudan geçsin.
namespace CollisionLayer {
    enum : std::uint16_t {
        Default = 1 << 0,
        Player  = 1 << 1,
        Enemy   = 1 << 2,
        Pickup  = 1 << 3,
        Ground  = 1 << 4,
        Bullet  = 1 << 5,
        Trigger = 1 << 6,
        All     = 0xFFFF,
    };
}

// ─── BoxCollider: 2D kutu çarpışma bileşeni ──────────────────────────────
struct BoxColliderComponent {
    glm::vec2 offset = { 0.f, 0.f };
    glm::vec2 size = { 1.f, 1.f };
    float     density = 1.f;
    float     friction = 0.5f;
    float     restitution = 0.f;

    // Sensor: fiziksel değil, sadece overlap tetikleyicisi (trigger zone)
    bool      isSensor = false;
    // Tek yönlü platform: yalnız üstten çarpışır (alttan zıplayan geçer).
    bool      oneWay = false;

    // Çarpışma filtreleme (bkz. CollisionLayer)
    std::uint16_t categoryBits = CollisionLayer::Default;
    std::uint16_t maskBits     = CollisionLayer::All;

    // Box2D b2ShapeId handle'ı
    void* runtimeFixture = nullptr;
    // Box2D şeklinin kurulduğu ayarların özeti (fizik sistemi; kaydedilmez).
    std::uint64_t runtimeShapeKey = 0;
    std::uint64_t runtimeMaterialKey = 0;
};

// ─── CircleCollider: 2D daire çarpışma bileşeni ──────────────────────────
struct CircleColliderComponent {
    glm::vec2 offset = { 0.f, 0.f };
    float     radius = 0.5f;
    float     density = 1.f;
    float     friction = 0.5f;
    float     restitution = 0.f;
    bool      isSensor = false;

    // Çarpışma filtreleme (bkz. CollisionLayer)
    std::uint16_t categoryBits = CollisionLayer::Default;
    std::uint16_t maskBits     = CollisionLayer::All;

    void* runtimeFixture = nullptr;
    // Box2D şeklinin kurulduğu ayarların özeti (fizik sistemi; kaydedilmez).
    std::uint64_t runtimeShapeKey = 0;
    std::uint64_t runtimeMaterialKey = 0;
};

// ─── Kapsül çarpıştırıcı (Godot CapsuleShape2D) ─────────────────────────
//  İki yarım daire ve aradaki dikdörtgen. Karakterler için en iyi şekildir:
//  karo kenarlarına ve basamaklara takılmadan kayar (kutunun köşesi takılır).
struct CapsuleColliderComponent {
    glm::vec2 offset = { 0.f, 0.f };
    float     radius = 16.f;
    float     height = 64.f;          // toplam boy (iki yarıçap dahil)
    bool      horizontal = false;     // yatay kapsül (araç, mermi)
    float     density = 1.f;
    float     friction = 0.5f;
    float     restitution = 0.f;
    bool      isSensor = false;
    std::uint16_t categoryBits = CollisionLayer::Default;
    std::uint16_t maskBits     = CollisionLayer::All;
    void* runtimeFixture = nullptr;
    // Box2D şeklinin kurulduğu ayarların özeti (fizik sistemi; kaydedilmez).
    std::uint64_t runtimeShapeKey = 0;
    std::uint64_t runtimeMaterialKey = 0;
};

// ─── Çokgen çarpıştırıcı (Godot CollisionPolygon2D) ──────────────────────
//  Yerel uzayda (piksel) kapalı çokgen. İçbükey olabilir: üçgenlere bölünür,
//  her parça ayrı şekil olur. Kendini kesmemelidir.
//  oneWay: tek yönlü platform — yalnız üstten (nesnenin yukarısı) çarpışır;
//  alttan zıplayan geçer, üstüne düşen durur.
struct PolygonColliderComponent {
    std::vector<glm::vec2> points = { { -32.f, -32.f }, { 32.f, -32.f },
                                      { 32.f, 32.f }, { -32.f, 32.f } };
    float density = 1.f;
    float friction = 0.5f;
    float restitution = 0.f;
    bool  isSensor = false;
    bool  oneWay = false;
    std::uint16_t categoryBits = CollisionLayer::Default;
    std::uint16_t maskBits     = CollisionLayer::All;
    void* runtimeShapes = nullptr;    // std::vector<b2ShapeId>* (fizik sistemi)
    // Box2D şeklinin kurulduğu ayarların özeti (fizik sistemi; kaydedilmez).
    std::uint64_t runtimeShapeKey = 0;
    std::uint64_t runtimeMaterialKey = 0;
};

// ─── Kenar çarpıştırıcı (Godot SegmentShape2D, StaticBody kenarları) ──────
//  Kalınlıksız çizgi: arazi, eğimli zemin, seviye sınırı. Ardışık noktalar
//  arasındaki kenarlar iki yandan da çarpışır; kapalıysa son nokta ilkine
//  bağlanır. oneWay: yalnız üstten çarpışan platform.
struct ChainColliderComponent {
    std::vector<glm::vec2> points = { { -128.f, 0.f }, { 0.f, 32.f }, { 128.f, 0.f } };
    bool  closed = false;
    float friction = 0.6f;
    float restitution = 0.f;
    bool  oneWay = false;
    std::uint16_t categoryBits = CollisionLayer::Default;
    std::uint16_t maskBits     = CollisionLayer::All;
    void* runtimeShapes = nullptr;    // std::vector<b2ShapeId>* (fizik sistemi)
    // Box2D şeklinin kurulduğu ayarların özeti (fizik sistemi; kaydedilmez).
    std::uint64_t runtimeShapeKey = 0;
    std::uint64_t runtimeMaterialKey = 0;
};

// ─── Karakter gövdesi (Godot CharacterBody2D) ────────────────────────────
//  Kodla yürütülen karakter: script velocity'yi ayarlar ve moveAndSlide(dt)
//  çağırır; karakter duvara, zemine ve tavana çarpınca durur ya da yüzey
//  boyunca kayar, yokuş çıkar, yokuş inerken zeminden kopmaz, hareketli
//  platformla birlikte gider. Fizik gövdesi kinematik olur (dinamik nesneler
//  ona çarpar, ışınlar onu görür). Şekil aynı nesnedeki kapsül (önerilen),
//  kutu ya da daire çarpıştırıcısıdır; çarpışma katmanları onunkilerdir.
//
//      void onUpdate(float dt) override {
//          setVelocityX(axis("sol", "sag") * 220.f);
//          if (isOnFloor() && action("zipla").pressed()) setVelocityY(520.f);
//          moveAndSlide(dt);              // yerçekimi kendiliğinden uygulanır
//      }
struct CharacterBodyComponent {
    glm::vec2 velocity = { 0.f, 0.f };   // px/sn; çarpışmada kırpılır
    float gravityScale = 1.f;            // havadayken sahne yerçekimi × bu (0 = kapalı)
    float floorMaxAngle = 46.f;          // derece; daha dik yüzey duvar sayılır
    float floorSnap = 8.f;               // px; yokuş aşağı inerken zeminde kalma payı
    bool  stopOnSlope = true;            // eğimde duran karakter aşağı kaymaz
    float pushForce = 1.f;               // dinamik nesneleri itme gücü (0 = itemez)

    // ── Durum (moveAndSlide yazar; serileştirilmez) ─────────────────────
    bool      onFloor = false;
    bool      onWall = false;
    bool      onCeiling = false;
    glm::vec2 floorNormal = { 0.f, 1.f };
    glm::vec2 wallNormal = { 0.f, 0.f };
    glm::vec2 platformVelocity = { 0.f, 0.f };   // üstünde durduğu gövdenin hızı
};


// ─── Eklem (Godot PinJoint2D, DampedSpringJoint2D, GrooveJoint2D...) ──────
//  Bu nesnenin fizik gövdesini başka bir gövdeye (connectedTo: adı ya da
//  grubu) ya da boşsa dünyaya bağlar. Her iki nesnede de Fizik Gövdesi olmalı.
//    Pin    : menteşe — bağlantı noktası etrafında döner (kapı, sarkaç, tekerlek)
//    Spring : yay — dinlenme boyuna doğru çeker (amortisör, lastik)
//    Rope   : ip — en çok "boy" kadar uzaklaşabilir, gevşeyebilir
//    Slider : ray — yalnız eksen boyunca kayar (asansör, piston)
//    Weld   : kaynak — birlikte hareket eder (kırılabilir yapıların parçaları)
//    Wheel  : tekerlek — eksen boyunca yaylı süspansiyon + dönme motoru (araç)
//  Açılar derece, uzunluklar piksel, hızlar derece/sn ya da piksel/sn.
struct JointComponent {
    enum class Type { Pin, Spring, Rope, Slider, Weld, Wheel };
    Type        type = Type::Pin;
    std::string connectedTo;                  // boş → dünyaya sabit
    glm::vec2   anchor = { 0.f, 0.f };        // bu nesnede (yerel piksel)
    glm::vec2   connectedAnchor = { 0.f, 0.f };   // bağlı nesnede (yerel piksel)
    bool        collideConnected = false;     // bağlı iki gövde birbirine çarpsın mı

    // Pin: açı sınırı (derece); Slider/Wheel: konum sınırı (piksel)
    bool  useLimits = false;
    float lower = -45.f;
    float upper = 45.f;
    // Motor (Pin, Slider, Wheel): sabit hızla döndürür/kaydırır
    bool  motor = false;
    float motorSpeed = 90.f;                  // derece/sn (Pin, Wheel) ya da piksel/sn (Slider)
    float maxMotorForce = 500.f;              // tork/kuvvet sınırı
    // Spring, Rope: boy (0 → başlangıçtaki uzaklık)
    float length = 0.f;
    // Yay sertliği (Hz; 0 → katı) ve sönüm (0 = hiç, 1 = salınımsız)
    float stiffness = 4.f;
    float damping = 0.5f;
    // Slider, Wheel: kayma ekseni — bu nesnenin yönüne göre (sahnede görüldüğü
    // gibi); oyunda bağlı gövdeyle birlikte döner (aracın süspansiyonu).
    // Sınır ve motor, bu nesnenin bağlı gövdeye göre hareketini anlatır.
    glm::vec2 axis = { 0.f, 1.f };

    void* runtimeJoint = nullptr;             // b2JointId* (fizik sistemi)
    // Kurulan eklemin ayar özetleri: motor alanları değişince eklem güncellenir,
    // diğerleri değişince yeniden kurulur. Bağlanılan nesne ilk kurulumda
    // çözülür ve hatırlanır; o nesne silinirse eklem aynı adlı başka nesneye
    // sessizce bağlanmaz.
    std::uint64_t runtimeRebuildKey = 0;
    std::uint64_t runtimeMotorKey = 0;
    float         runtimeRestLength = -1.f;   // piksel; ilk kurulumda ölçülen boy
    entt::entity  runtimeConnected = entt::null;
    bool          runtimeConnectedResolved = false;
};

// ─── Zincir: ip köprü, zincir, sarkan ip (C0-7) ──────────────────────────
//  Tek nesneden: nesnenin konumu başlangıç, `end` bitiş noktasıdır. Oyun
//  başlarken halkalar (dinamik gövdeler, zincirin çocukları) kurulur ve pin
//  eklemleriyle birbirine bağlanır; uçlar dünyaya, bir nesneye (hareketli
//  platform) bağlanır ya da bitiş serbest kalır. Gevşeklik sarkmayı verir.
//  Halkaya görsel ya da prefab konur; çizgi halkalar boyunca çizilir (ip).
//  Editörde halkalar sahneye yazılmaz, görüntü alanında önizlenir.
struct JointChainComponent {
    glm::vec2   end = { 256.f, 0.f };   // bitiş noktası, nesneye göre (px)
    int         links = 12;             // halka sayısı
    float       slack = 0.1f;           // fazladan boy oranı: 0 gergin, 0,3 belirgin sarkık
    float       thickness = 8.f;        // halka kalınlığı (çarpışma ve görsel, px)
    float       density = 1.f;
    std::string startAttach;            // boş: başlangıç dünyaya sabit; ad: o nesneye bağlı
    std::string endAttach;              // boş: bitiş dünyaya sabit; ad: o nesneye bağlı
    bool        endFree = false;        // bitiş serbest (sarkan zincir, sallanan ip)
    std::string linkTexture;            // halka görseli (tahta, halka); boşsa görünmez
    std::string linkPrefab;             // ya da halka prefab'ı (gövdesi yoksa eklenir)
    bool        line = true;            // halkalar boyunca çizgi (ip)
    float       lineWidth = 4.f;
    glm::vec4   lineColor = { 0.55f, 0.42f, 0.3f, 1.f };
    int         layer = 0;              // halka görselleri ve çizginin katmanı

    // Çalışma zamanı (ChainSystem): kurulan halkalar ve yarım boyları.
    bool                      runtimeBuilt = false;
    std::vector<entt::entity> runtimeLinks;
    std::vector<float>        runtimeHalfLengths;

    // Halkaların eklem noktaları (nesneye göre, links + 1 nokta): yay yüksekliği
    // gevşeklikten bulunur (sığ parabolde yay boyu ≈ d + 8h²/(3d)); yerçekimi
    // yönünde (aşağı) sarkar.
    std::vector<glm::vec2> plannedPoints() const {
        std::vector<glm::vec2> out;
        const int n = std::max(1, std::min(links, 200));
        const float d = std::sqrt(end.x * end.x + end.y * end.y);
        if (d < 1e-3f) return out;
        const glm::vec2 dir = end / d;
        glm::vec2 down{ dir.y, -dir.x };
        if (down.y > 0.f) down = -down;
        const float h = std::sqrt(3.f * d * d * std::max(0.f, slack) / 8.f);
        for (int k = 0; k <= n; ++k) {
            const float t = static_cast<float>(k) / static_cast<float>(n);
            out.push_back(dir * (t * d) + down * (4.f * h * t * (1.f - t)));
        }
        return out;
    }
};
