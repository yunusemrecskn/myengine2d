#pragma once
#include "Gameplay/ScriptProperties.h"
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <string>
#include <functional>
#include <map>
#include <memory>
#include <vector>
#include <algorithm>
#include <cstdint>
#include "RHI/RHITypes.h"   // BlendMode, SamplerFilter, TextureWrap

// ─── EnTT kütüphanesi (header-only) ───────────────────────────────────────
// ThirdParty/entt/entt.hpp dosyasının mevcut olduğunu varsayar
#include <entt/entt.hpp>

// ═══════════════════════════════════════════════════════════════════════════
//  CORE COMPONENTS
// ═══════════════════════════════════════════════════════════════════════════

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

// ─── Prefab örneği (iç içe sahne) ─────────────────────────────────────────
// Godot'ta bir sahneyi başka bir sahneye örnek olarak koymanın karşılığı.
// Örneğin kökünde kaynak dosya tutulur; alt ağaç o dosyadan kurulur. Sahne
// dosyasına yalnız kökün adı, dönüşümü, grupları ve örneğe SONRADAN eklenen
// çocuklar yazılır. Böylece prefab düzenlenince bütün örnekler bir sonraki
// yüklemede güncellenir.
struct PrefabInstanceComponent {
    std::string source;     // proje köküne göreli prefab (ya da sahne) dosyası
    bool missing = false;   // kaynak açılamadı: yer tutucu, referans korunur
};

// Bir örneğin içinden (kaynak dosyadan) gelen nesne. Sahneye yazılmaz;
// değiştirmek için prefab açılır ya da örneğin bağlantısı koparılır.
struct PrefabPartComponent {
    entt::entity instanceRoot = entt::null;
};

// ─── Sprite: 2D çizim bileşeni ────────────────────────────────────────────
struct SpriteComponent {
    unsigned int textureID = 0;  // OpenGL texture handle
    std::string  texturePath = "";  // Serialization için — AssetManager path'i
    glm::vec4    color = { 1.f, 1.f, 1.f, 1.f }; // tint rengi
    glm::vec2    size = { 1.f, 1.f };             // dünya birimi boyutu

    // UV (spritesheet için)
    glm::vec2    uvOffset = { 0.f, 0.f };
    glm::vec2    uvSize = { 1.f, 1.f };

    int          layer = 0;  // çizim sırası
    bool         flipX = false;
    bool         flipY = false;

    // ── Malzeme (Godot'taki CanvasItem blend / texture_filter / texture_repeat) ──
    BlendMode     blend  = BlendMode::Mix;         // toplama: ışık/ateş, çarpma: gölge
    SamplerFilter filter = SamplerFilter::Default; // keskin (pixel-art) / yumuşak
    TextureWrap   wrap   = TextureWrap::Clamp;     // tekrarla: döşeme, kayan arka plan
    // Doku bölgesi sprite üzerinde kaç kez tekrarlanır (uvSize ile çarpılır).
    // Yalnız wrap = Repeat/Mirror iken uygulanır.
    glm::vec2     tiling = { 1.f, 1.f };

    SamplerCode samplerCode() const { return makeSamplerCode(filter, wrap); }

    // ── 9 dilim (Godot NinePatchRect) ─────────────────────────────────────
    // Açıkken doku 3×3 parçaya bölünür: köşeler boyutunu korur, kenarlar tek
    // yönde, orta iki yönde uzar (panel, çerçeve, buton). Kenar payları doku
    // pikseli: x = sol, y = sağ, z = alt, w = üst.
    bool      nineSlice = false;
    glm::vec4 sliceMargins = { 8.f, 8.f, 8.f, 8.f };

    // ── Aydınlatma (Godot: normal_map, unshaded malzeme) ──────────────────
    std::string  normalMapPath;        // boş = normal map yok (düz yüzey)
    unsigned int normalMapID = 0;      // runtime
    bool         unshaded = false;     // ışık ve ortam ışığından etkilenmez
};

// ─── Shader materyali (Godot ShaderMaterial) ─────────────────────────────────
//  Sprite, Polygon2D, Line2D ve Tilemap'in fragment aşamasını kullanıcı
//  shader'ıyla (.shader, Renderer/ShaderCompiler.h) değiştirir. params yalnız
//  shader'daki varsayılandan farklı verilen değerleri tutar (float: x, vec2:
//  xy, ... int/bool: x). Değerler setParam/setTexture ile değiştirilir;
//  alanlara doğrudan yazmak da çalışır (çizim önbelleği içeriği karşılaştırır).
struct ShaderMaterialRuntime;   // Renderer/ShaderLibrary.cpp
// Çalışma zamanı önbelleği: serileştirilmez, kopyalanmaz (TilemapCacheSlot gibi).
struct ShaderMaterialSlot {
    std::shared_ptr<ShaderMaterialRuntime> ptr;
    ShaderMaterialSlot() = default;
    ShaderMaterialSlot(const ShaderMaterialSlot&) {}
    ShaderMaterialSlot& operator=(const ShaderMaterialSlot&) { ptr.reset(); return *this; }
    ShaderMaterialSlot(ShaderMaterialSlot&&) noexcept = default;
    ShaderMaterialSlot& operator=(ShaderMaterialSlot&&) noexcept = default;
};

struct ShaderMaterialComponent {
    std::string                        shaderPath;
    std::map<std::string, glm::vec4>   params;     // uniform adı → değer
    std::map<std::string, std::string> textures;   // sampler2D uniform'u → doku dosyası
    std::uint64_t                      revision = 0;

    void setParam(const std::string& name, const glm::vec4& value) {
        params[name] = value;
        ++revision;
    }
    void setParam(const std::string& name, float value) {
        setParam(name, glm::vec4(value, 0.f, 0.f, 0.f));
    }
    void setTexture(const std::string& name, const std::string& path) {
        if (path.empty()) textures.erase(name);
        else textures[name] = path;
        ++revision;
    }
    // Uniform'u shader'daki varsayılanına döndürür.
    void resetParam(const std::string& name) {
        params.erase(name);
        textures.erase(name);
        ++revision;
    }
    void setShader(const std::string& path) {
        shaderPath = path;
        ++revision;
    }

    mutable ShaderMaterialSlot runtime;
};

// ─── 2D ışık (Godot PointLight2D) ─────────────────────────────────────────
//  Çevresini yarıçapı kadar aydınlatır; sahne ayarlarındaki ortam ışığına
//  eklenir. Gölgeler LightOccluder2D'lerden (ve gölge düşüren tilemap'lerden)
//  kutupsal bir gölge haritasıyla hesaplanır.
struct Light2DComponent {
    glm::vec3 color  = { 1.f, 1.f, 1.f };
    float     energy = 1.f;
    float     radius = 256.f;          // px
    float     falloff = 1.f;           // zayıflama üssü: (1 - uzaklık/yarıçap)^falloff
    float     height  = 48.f;          // normal map'li yüzeylere göre yükseklik (px)
    bool      shadows = false;
    float     shadowSoftness = 2.f;    // gölge kenarı yumuşaklığı (açı adımı)
    bool      enabled = true;
};

// Çokgen/çizgi bileşenlerinin çalışma zamanı önbelleği: yerel uzay üçgenleri,
// içerik (noktalar, renk, doku...) değişmedikçe yeniden üretilmez.
struct ShapeMeshCache {
    std::uint64_t              key = 0;
    std::vector<MeshVertex>    vertices;
    std::vector<std::uint32_t> indices;
};

// ─── Çokgen (Godot Polygon2D) ──────────────────────────────────────────────
//  Yerel uzayda dolu bir çokgen (içbükey olabilir, kendini kesmemeli). Doku
//  verilirse yerel konumdan UV üretilir: doku pikseli = döndür(nokta) / ölçek
//  + kaydırma; varsayılan tekrar açıktır (zemin, arazi dolgusu).
struct Polygon2DComponent {
    std::vector<glm::vec2> points = { { -48.f, -32.f }, { 48.f, -32.f },
                                      { 64.f, 24.f },   { 0.f, 48.f }, { -64.f, 24.f } };
    glm::vec4    color = { 1.f, 1.f, 1.f, 1.f };
    std::string  texturePath;
    unsigned int textureID = 0;
    glm::vec2    textureOffset = { 0.f, 0.f };   // doku pikseli
    glm::vec2    textureScale  = { 1.f, 1.f };
    float        textureRotation = 0.f;          // derece
    int          layer = 0;
    BlendMode    blend  = BlendMode::Mix;
    SamplerFilter filter = SamplerFilter::Default;
    TextureWrap  wrap   = TextureWrap::Repeat;
    bool         unshaded = false;

    mutable ShapeMeshCache meshCache;   // çalışma zamanı
};

// ─── Kalın çizgi (Godot Line2D) ────────────────────────────────────────────
struct Line2DComponent {
    enum class Joint : std::uint8_t { Sharp = 0, Bevel, Round };
    enum class Cap   : std::uint8_t { None = 0, Box, Round };
    enum class TextureMode : std::uint8_t { Stretch = 0, Tile };

    std::vector<glm::vec2> points = { { -64.f, 0.f }, { 0.f, 32.f }, { 64.f, 0.f } };
    float     width = 8.f;
    glm::vec4 color = { 1.f, 1.f, 1.f, 1.f };
    bool      gradient = false;                 // başlangıç → bitiş rengi
    glm::vec4 endColor = { 1.f, 1.f, 1.f, 1.f };
    Joint     joint = Joint::Sharp;
    Cap       beginCap = Cap::None;
    Cap       endCap   = Cap::None;
    bool      closed = false;
    float     sharpLimit = 2.f;                 // sivri köşe en fazla genişlik × bu kadar uzar
    std::string  texturePath;
    unsigned int textureID = 0;
    TextureMode  textureMode = TextureMode::Stretch;
    int       layer = 0;
    BlendMode blend = BlendMode::Mix;
    bool      unshaded = false;

    mutable ShapeMeshCache meshCache;   // çalışma zamanı
};

// ─── Parallax (Godot Parallax2D) ───────────────────────────────────────────
//  Nesne (ve alt ağacı) kameraya göre farklı hızda kayar: scrollScale 0 →
//  ekranda sabit (gökyüzü), 1 → dünyayla birlikte, 0.5 → yarı hızda (uzak
//  dağlar). repeatSize > 0 olan eksende nesne bu aralıkla sonsuz döşenir.
//  autoScroll px/sn kendiliğinden kayma (bulutlar). Editörün düzenleme
//  görünümünde uygulanmaz (nesneler yazıldıkları yerde görünür).
struct ParallaxComponent {
    glm::vec2 scrollScale = { 0.5f, 0.5f };
    glm::vec2 repeatSize  = { 0.f, 0.f };
    glm::vec2 autoScroll  = { 0.f, 0.f };
    glm::vec2 autoOffset  = { 0.f, 0.f };   // çalışma zamanı (serileştirilmez)
};

// ─── Işık engelleyici (Godot LightOccluder2D) ─────────────────────────────
//  Yerel uzayda bir çokgen; kenarları gölge düşüren ışıkları keser.
struct LightOccluder2DComponent {
    std::vector<glm::vec2> points = { { -16.f, -16.f }, { 16.f, -16.f },
                                      { 16.f, 16.f },   { -16.f, 16.f } };
    bool closed = true;                // son nokta ilkine bağlanır
    // Işığa bakan kenarlar gölge düşürmez (Godot cull_mode): nesnenin aydınlık
    // yüzü görünür, gölge ARKASINDAN başlar (kasa, duvar, sütun). Kapalıyken
    // çokgenin içi de gölgede kalır. Açık çokgende etkisizdir.
    bool frontLit = true;
};

// ─── Text: Dünya içi yazı bileşeni ────────────────────────────────────────
class Font;
struct TextComponent {
    std::string  text = "";
    Font* font = nullptr;    // Font yaşam süresini sahne/asset yönetir
    std::string  fontPath = "";       // Serialization için
    float        fontSize = 28.f;     // Serialization için
    glm::vec4    color = { 1.f, 1.f, 1.f, 1.f };
    float        scale = 1.f;
    int          layer = 5;          // Sprite'ların üstünde
    bool         centered = false;    // True ise position metnin merkezi olur

    // Ekrana sabit metin (HUD: skor, can, süre). Kamera hareket etse de ekranda
    // aynı yerde durur. anchor ekranın hangi noktasına tutunduğunu söyler:
    // (0,0) sol alt, (0.5,0.5) orta, (0,1) sol üst, (1,1) sağ üst. Transform
    // konumu o noktadan PİKSEL cinsinden kaymadır (y yukarı).
    bool         screenSpace = false;
    glm::vec2    anchor = { 0.f, 1.f };
    // Dünya metni ışıktan ve ortam ışığından etkilenmez (karanlık sahnedeki
    // başlık, tabela, ipucu). Ekrana sabit metin zaten etkilenmez.
    bool         unshaded = false;

    // Çalışma zamanı: font hangi yol/puntoyla yüklendi. Çizici, script fontu
    // ya da puntoyu değiştirince (ya da bileşen koddan eklenince) yeniden yükler.
    std::string  loadedFontPath;
    float        loadedFontSize = 0.f;
};

// ─── Camera: 2D ortografik kamera ────────────────────────────────────────
struct CameraComponent {
    float zoom = 1.f;
    float nearPlane = -1.f;
    float farPlane = 1.f;
    bool  primary = true;  // Aktif kamera mı?

    // ── Takip (Godot Camera2D) ───────────────────────────────────────────
    // Boş değilse: bu ada/gruba sahip entity izlenir. Script yazmadan
    // "kamera oyuncuyu takip etsin" demenin yolu.
    std::string followTag;                 // TagComponent adı ya da grup adı
    glm::vec2   followOffset = { 0.f, 0.f };
    // Yumuşatma süresi (saniye). 0 = anında yapış. Kare hızından bağımsızdır.
    float       followSmoothing = 0.15f;

    // ── Sınırlar ─────────────────────────────────────────────────────────
    // Kameranın GÖRDÜĞÜ alan bu dikdörtgenin dışına taşmaz (minX, minY, maxX,
    // maxY; Godot Camera2D limit_*): seviyenin sınırları verilir, ekranda
    // seviyenin dışındaki boşluk görünmez. Seviye ekrandan küçükse ortalanır.
    bool      useLimits = false;
    glm::vec4 limits = { -2000.f, -2000.f, 2000.f, 2000.f };

    // Görüntü merkezini sınırlara oturtur. viewW/viewH: görüntünün piksel
    // boyutu (0 ise yalnız merkez sınırlanır).
    glm::vec2 clampToLimits(glm::vec2 center, float viewW, float viewH) const {
        if (!useLimits) return center;
        const float z = zoom > 0.f ? zoom : 1.f;
        const float half[2] = { viewW > 0.f ? viewW * 0.5f / z : 0.f,
                                viewH > 0.f ? viewH * 0.5f / z : 0.f };
        const float lo[2] = { std::min(limits.x, limits.z), std::min(limits.y, limits.w) };
        const float hi[2] = { std::max(limits.x, limits.z), std::max(limits.y, limits.w) };
        for (int axis = 0; axis < 2; ++axis) {
            if (hi[axis] - lo[axis] <= 2.f * half[axis])
                center[axis] = (lo[axis] + hi[axis]) * 0.5f;
            else
                center[axis] = std::clamp(center[axis], lo[axis] + half[axis], hi[axis] - half[axis]);
        }
        return center;
    }

    // ── Sarsıntı (runtime; serialize edilmez) ────────────────────────────
    float shakeStrength = 0.f;   // piksel genlik
    float shakeTimer    = 0.f;   // kalan süre
    float shakeDuration = 0.f;
    // Bu karenin sarsıntı sapması: çizimde kameranın konumuna eklenir,
    // konuma yazılmaz (sarsıntı bitince kamera tam yerindedir).
    glm::vec2 shakeOffset = { 0.f, 0.f };

    // Kamerayı sarsar (hasar, patlama). Daha güçlü istek devam edeni ezer.
    void shake(float strength, float duration) {
        if (strength <= 0.f || duration <= 0.f) return;
        if (strength >= shakeStrength || shakeTimer <= 0.f) {
            shakeStrength = strength;
            shakeDuration = duration;
            shakeTimer    = duration;
        }
    }

    glm::mat4 getProjection(float viewportW, float viewportH) const {
        const float z = zoom > 0.f ? zoom : 1.f;   // 0 / negatif yakınlaştırma görüntüyü bozmasın
        float halfW = (viewportW * 0.5f) / z;
        float halfH = (viewportH * 0.5f) / z;
        return glm::ortho(-halfW, halfW, -halfH, halfH, nearPlane, farPlane);
    }
};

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

// ─── Yol bulma ajanı (Godot NavigationAgent2D) ───────────────────────────
//  Hedefe sahnenin yol bulma ızgarası üzerinden (engellerin etrafından)
//  gider. Script navigateTo(hedef) der ya da followTarget bir nesnenin adını
//  verir (düşman oyuncuyu kovalar). autoMove açıkken ajan nesneyi kendisi
//  yürütür: Karakter Gövdesi varsa moveAndSlide ile (o zaman script ayrıca
//  moveAndSlide çağırmamalı), dinamik gövdeyse hızla, yoksa konumla.
struct NavigationAgentComponent {
    float       speed = 140.f;          // px/sn
    float       arriveDistance = 6.f;   // hedefe bu kadar yaklaşınca varılmış sayılır
    float       repathInterval = 0.4f;  // takip ederken yolun tazelenme aralığı (sn)
    bool        autoMove = true;
    std::string followTarget;           // boş değilse bu adlı/gruptaki nesneyi izler

    // ── Durum (serileştirilmez) ─────────────────────────────────────────
    glm::vec2   target = { 0.f, 0.f };
    bool        active = false;
    bool        finished = false;
    bool        pathDirty = false;
    std::vector<glm::vec2> path;
    size_t      index = 0;
    float       timer = 0.f;
    glm::vec2   nextPoint = { 0.f, 0.f };   // autoMove kapalıyken script buraya yürür

    void navigateTo(const glm::vec2& point) {
        target = point;
        active = true;
        finished = false;
        pathDirty = true;
    }
    void stop() { active = false; path.clear(); }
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

// ─── AudioSource: Ses oynatma bileşeni ───────────────────────────────────
//  Nesneye bağlı ses (ortam sesi, makine uğultusu, şelale...). playOnStart
//  açıksa sahne başlayınca çalar; script playAudio()/stopAudio() ile yönetir.
//  Ses düzeyi her kare uygulanır (animasyonun "Ses düzeyi" izi de çalışır).
//  Nesne silinince sesi de durur.
struct AudioSourceRuntime;   // Audio/AudioEngine.cpp (miniaudio sesi)
// Çalışma zamanı sesi: serileştirilmez, kopyalanmaz (ShaderMaterialSlot gibi);
// son sahibi gidince ses durur ve bırakılır.
struct AudioSourceSlot {
    std::shared_ptr<AudioSourceRuntime> ptr;
    AudioSourceSlot() = default;
    AudioSourceSlot(const AudioSourceSlot&) {}
    AudioSourceSlot& operator=(const AudioSourceSlot&) { ptr.reset(); return *this; }
    AudioSourceSlot(AudioSourceSlot&&) noexcept = default;
    AudioSourceSlot& operator=(AudioSourceSlot&&) noexcept = default;
};

struct AudioSourceComponent {
    std::string filePath;
    float       volume = 1.f;
    bool        loop = false;
    bool        playOnStart = false;

    bool started = false;              // çalışma zamanı: playOnStart denendi
    mutable AudioSourceSlot runtime;   // çalışma zamanı: miniaudio sesi
};

// ─── SpriteAnimation: Spritesheet animasyonu ─────────────────────────────
struct SpriteAnimationComponent {
    int   frameCount = 1;
    int   currentFrame = 0;
    float fps = 12.f;
    float timer = 0.f;
    bool  loop = true;
    bool  playing = true;

    // Spritesheet boyutları (kaç sütun, kaç satır)
    int columns = 1;
    int rows = 1;

    // Karenin sayfadaki UV dikdörtgeni. Kareler soldan sağa, satırlar görselin
    // ÜSTÜNDEN sayılır (kare 0 = sol üst). Dokular dikey çevrilerek yüklendiği
    // için v ekseni alttan başlar; satır burada çevrilir (tilemap ile aynı kural).
    void frameUV(int frame, glm::vec2& uvOffset, glm::vec2& uvSize) const {
        const int cols = columns < 1 ? 1 : columns;
        const int rws  = rows < 1 ? 1 : rows;
        const int col = frame % cols;
        const int row = (frame / cols) % rws;
        uvOffset = { col / static_cast<float>(cols), (rws - 1 - row) / static_cast<float>(rws) };
        uvSize   = { 1.f / cols, 1.f / rws };
    }
};

// ─── NativeScript: C++ script bağlama ────────────────────────────────────
class Scene;   // ScriptBase'in sahne işaretçisi için (tanım Scene/Scene.h'da)

struct NativeScriptComponent {
    // Kullanım:
    //   auto& ns = registry.emplace<NativeScriptComponent>(entity);
    //   ns.bind<PlayerController>();
    struct ScriptBase {
        entt::entity entity = entt::null;
        entt::registry* registry = nullptr;
        // Script'in içinde yaşadığı sahne. Zamanlayıcı, tween, grup, olay ve
        // fizik sorgularına erişim buradan gelir; Scene::onUpdate doldurur.
        // Rahat API için Gameplay/Script.h içindeki `Script` tabanını kullan.
        Scene* scene = nullptr;
        virtual void onCreate() {}
        virtual void onUpdate(float /*dt*/) {}
        virtual void onDestroy() {}
        virtual ~ScriptBase() = default;
        // Inspector'da düzenlenen değişkenler (Gameplay/ScriptProperties.h).
        virtual void properties(ScriptProperties& /*p*/) {}
    };

    ScriptBase* instance = nullptr;
    std::string scriptName;   // Serialization + registry lookup için
    // onCreate istisna attı ya da fabrika boş döndü: script bu bağlamada bir
    // daha kurulmaz (her kare yeniden kurulup aynı hatayı vermesin). Yeniden
    // bağlama (başka script, hot reload) sıfırlar. Kaydedilmez.
    bool startFailed = false;
    // Bu nesneye özel script ayarları (Inspector'da değiştirilenler; sahne
    // dosyasına yazılır, script başlarken değişkenlere konur).
    ScriptValueMap propertyValues;

    std::function<ScriptBase* ()>     instantiate;
    std::function<void(ScriptBase*)> destroy;

    // Template bind — runtime type olmadan kullanmak istersen.
    // Ama ScriptRegistry::bindTo(...) tercih edilir (scriptName otomatik set edilir).
    template<typename T>
    void bind() {
        instantiate = []() -> ScriptBase* { return new T(); };
        destroy = [](ScriptBase* s) { delete static_cast<T*>(s); s = nullptr; };
    }
};


// ═══════════════════════════════════════════════════════════════════════════
//  v3 COMPONENTS — Tilemap & Particle
// ═══════════════════════════════════════════════════════════════════════════

// ─── Tilemap: Izgara tabanlı harita ──────────────────────────────────────
//  • transform.position = haritanın SOL-ÜST köşesi (Tiled ile aynı köken).
//    Hücreler +x yönünde sağa, -y yönünde aşağı dizilir.
//  • tiles: width*height eleman, satır-major, satır 0 = EN ÜST satır.
//    0 = boş hücre, 1..N = tileset'teki kare (1 tabanlı gid).
//  • Çizim TilemapRenderer'da yapılır ve KAMERA DIŞI HÜCRELER ATLANIR
//    (frustum culling) — 10.000 hücrelik harita bile yalnız görüneni çizer.
//  • generateColliders=true ise Play başlarken dolu hücrelerden greedy
//    birleştirme ile az sayıda STATİK Box2D collider üretilir.
// Tilemap'in GPU'daki parça önbelleği (SceneRender/TilemapRenderer.cpp). Çalışma
// zamanı verisidir: serileştirilmez ve kopyalanmaz — kopyalanan (çoğaltılan,
// prefab'dan örneklenen) harita kendi önbelleğini sıfırdan kurar.
struct TilemapRenderCache;
struct TilemapCacheSlot {
    std::shared_ptr<TilemapRenderCache> cache;
    TilemapCacheSlot() = default;
    TilemapCacheSlot(const TilemapCacheSlot&) {}
    TilemapCacheSlot& operator=(const TilemapCacheSlot&) { cache.reset(); return *this; }
    TilemapCacheSlot(TilemapCacheSlot&&) noexcept = default;
    TilemapCacheSlot& operator=(TilemapCacheSlot&&) noexcept = default;
};

struct TilemapComponent {
    std::string  tilesetPath;          // tileset dokusu (serialization)
    unsigned int tilesetTexture = 0;   // GL handle (runtime)
    int  tilesetColumns = 1;           // tileset görselindeki sütun sayısı
    int  tilesetRows    = 1;           // tileset görselindeki satır sayısı

    int   width  = 16;                 // harita genişliği (hücre)
    int   height = 8;                  // harita yüksekliği (hücre)
    float cellSize = 32.f;             // bir hücrenin dünya boyutu (px)
    std::vector<int> tiles;            // gid dizisi (yukarıya bak)

    int       layer = 0;               // çizim katmanı (sprite'larla aynı uzay)
    glm::vec4 tint  = { 1.f, 1.f, 1.f, 1.f };
    bool      generateColliders = true;
    // Karo dokusunun filtresi. Pixel-art tileset'lerde "keskin" karo
    // kenarlarında komşu karodan renk sızmasını da önler.
    SamplerFilter filter = SamplerFilter::Default;
    // Dolu hücrelerin dış kenarları ışıkları keser (duvar gölgeleri).
    bool castShadows = false;

    // Çizim önbelleği (çalışma zamanı): karolar 32×32'lik parçalar halinde
    // GPU'da tutulur, yalnız değişen parça yeniden yüklenir.
    mutable TilemapCacheSlot renderCache;

    void ensureSize() {
        if ((int)tiles.size() != width * height)
            tiles.assign((size_t)width * (size_t)height, 0);
    }
    int at(int c, int r) const {
        if (c < 0 || r < 0 || c >= width || r >= height) return 0;
        size_t i = (size_t)r * (size_t)width + (size_t)c;
        return i < tiles.size() ? tiles[i] : 0;
    }
    void set(int c, int r, int gid) {
        if (c < 0 || r < 0 || c >= width || r >= height) return;
        ensureSize();
        tiles[(size_t)r * (size_t)width + (size_t)c] = gid;
    }
    // Mevcut içeriği koruyarak yeniden boyutlandırır.
    void resize(int w, int h) {
        w = std::max(1, w); h = std::max(1, h);
        std::vector<int> nt((size_t)w * (size_t)h, 0);
        for (int r = 0; r < std::min(h, height); r++)
            for (int c = 0; c < std::min(w, width); c++)
                nt[(size_t)r * w + c] = at(c, r);
        width = w; height = h; tiles = std::move(nt);
    }
};

// ─── ParticleEmitter: CPU parçacık yayıcı ────────────────────────────────
//  Havuzlanmış (pooled) parçacıklar component içinde yaşar; ParticleSystem
//  her frame ilerletir, Renderer2D batch'ine tek tek quad olarak yazılır
//  (10.000 parçacık ≈ 1-2 draw call). Runtime alanları serialize edilmez.
struct ParticleEmitterComponent {
    // Yayma
    bool  emitting     = true;
    float emissionRate = 40.f;         // parçacık / saniye
    int   maxParticles = 512;
    float spawnRadius  = 4.f;          // çıkış noktası dağılımı (px)

    // Yaşam süresi (saniye, min..max arası rastgele)
    float lifeMin = 0.6f, lifeMax = 1.2f;

    // Başlangıç hızı aralığı (px/sn) — her eksen min..max arası rastgele
    glm::vec2 velMin = { -40.f,  60.f };
    glm::vec2 velMax = {  40.f, 140.f };
    float gravity = -300.f;            // px/sn² (y eksenine uygulanır)

    // Görsel (doğum → ölüm arası lineer geçiş)
    float sizeStart = 10.f, sizeEnd = 0.f;
    glm::vec4 colorStart = { 1.f, 0.8f, 0.2f, 1.f };
    glm::vec4 colorEnd   = { 1.f, 0.2f, 0.f, 0.f };

    std::string  texturePath;          // boş = dokusuz (beyaz quad)
    unsigned int textureID = 0;
    int layer = 8;
    BlendMode blend = BlendMode::Mix;  // ateş/kıvılcım için Add parlak görünür
    bool unshaded = false;             // ışıktan etkilenmez (ateş, büyü efektleri)

    // Editör / FX
    bool preview     = true;           // EDIT modunda canlı önizleme
    bool autoDestroy = false;          // emitting=false + havuz boş → entity yok edilir

    // ── Runtime (serialize edilmez) ─────────────────────────────────────
    struct Particle {
        glm::vec2 pos{ 0.f, 0.f };
        glm::vec2 vel{ 0.f, 0.f };
        float life = 0.f;              // kalan süre
        float maxLife = 1.f;
    };
    std::vector<Particle> pool;
    float emitAccum = 0.f;
    // En az bir parçacık doğdu mu: autoDestroy yalnız yaymış ve sönmüş
    // yayıcıyı toplar (yayması kapalı bekleyen, sonra tetiklenecek efekt kalır).
    bool  hasEmitted = false;
};

// Arayüz bileşenleri (UIRect, UIButton, UILabel...)
#include "Scene/Components/UIComponents.h"

// Anahtar kareli animasyon (AnimationPlayer)
#include "Scene/Components/AnimationComponents.h"

// GPU parçacıkları (GPUParticles2D)
#include "Scene/Components/GPUParticlesComponent.h"
