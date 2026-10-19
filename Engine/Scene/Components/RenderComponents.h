#pragma once
// Çizim: sprite, shader materyali, ışık, çokgen, çizgi, parallax, yazı, kamera bileşenleri. Toplayıcı: Scene/Components/Components.h
#include "RHI/RHITypes.h"   // BlendMode, SamplerFilter, TextureWrap
#include "Renderer/Geometry2D.h"   // çizgi biçimleri, çokgen/çizgi stili
#include "Renderer/ShaderMaterial.h"
#include <glm/glm.hpp>
#include <string>
#include <vector>
#include <cstdint>
#include <glm/gtc/matrix_transform.hpp>
#include <map>
#include <memory>
#include <algorithm>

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
    // Y sıralı katmanda sıralama noktasının nesne merkezinden dikey kayması
    // (px; ör. -boy/2 = ayaklar). Sahne ayarı: Görüntü > Y sıralı katmanlar.
    float        sortOffset = 0.f;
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
// Veri ve önbellek çizim katmanındadır (Renderer/ShaderMaterial.h); bileşen
// aynı alanları taşır: shaderPath, params, textures, setParam, setTexture…
struct ShaderMaterialComponent : ShaderMaterial {};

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
    // Aydınlattığı çizim katmanları (bit = katman 0..15; Godot item_cull_mask):
    // ör. oyuncunun feneri uzak arka planı aydınlatmasın.
    std::uint16_t layerMask = 0xFFFF;
};

// ─── Tuval katmanı (Godot CanvasLayer) ───────────────────────────────────
//  Altındaki sprite, çokgen, çizgi ve metinler kameradan bağımsız olarak
//  ekranın piksel uzayında (sol alt köken, y yukarı) ve bu nesnenin kendi
//  dönüşümüyle (konum, açı, ölçek) çizilir: HUD'da canlı sprite'lar, ekrana
//  yapışık ön plan sisi, sinematik siyah bantlar. Sıra: dünya ve ekran
//  efektlerinden sonra, ekrana sabit metin ve arayüzden önce; birden çok tuval
//  katmanı layer'a göre (küçük önce). Işıktan etkilenmez. followCamera: kamerayla
//  birlikte kayar ama yine dünyanın üstünde ayrı geçişte çizilir. Editörde içerik
//  dünya kökenine yerleşmiş görünür (oyunda ekranın sol alt köşesi).
struct CanvasLayerComponent {
    int  layer = 1;
    bool followCamera = false;
};

// ─── Alt görüntü (Godot SubViewport) ──────────────────────────────────────
//  Sahneyi kendi dokusuna çizer: mini harita, dikiz aynası, güvenlik kamerası
//  ekranı, bölünmüş ekran. Ana sahneden önce çizilir; bir sprite, çokgen,
//  arayüz resmi ya da materyal dokusu onu "viewport:<nesnenin adı>" yoluyla
//  gösterir. Kamera adı verilmişse o kameranın konumundan ve yakınlığından,
//  verilmemişse bu nesnenin konumundan zoom ile bakar (oyuncunun çocuğu
//  yapılırsa onu izler). Kendi dokusunu gösteren çizimler kendi görüntüsünde
//  saydam görünür (geri besleme olmaz); görüntünün içindeki başka görüntü bir
//  önceki karesiyle görünür.
struct SubViewportRuntime;   // hedef doku (SceneRender/SubViewports.cpp)
// Çalışma zamanı yuvası: kopyalanmaz (çoğaltılan nesne kendi hedefini kurar).
struct SubViewportSlot {
    std::shared_ptr<SubViewportRuntime> ptr;
    SubViewportSlot() = default;
    SubViewportSlot(const SubViewportSlot&) {}
    SubViewportSlot& operator=(const SubViewportSlot&) { ptr.reset(); return *this; }
    SubViewportSlot(SubViewportSlot&&) noexcept = default;
    SubViewportSlot& operator=(SubViewportSlot&&) noexcept = default;
};

struct SubViewportComponent {
    enum class Update : std::uint8_t { Always, Once, Disabled };
    enum class Background : std::uint8_t { Scene, Transparent, Color };

    int        width = 320, height = 180;   // doku boyutu (piksel)
    std::string camera;                     // kamera nesnesinin adı (boş = bu nesne + zoom)
    float      zoom = 0.35f;                // kamera yoksa: küçük = daha geniş alan
    Update     update = Update::Always;     // Once: bir kez (refresh() ile yeniden)
    Background background = Background::Scene;
    glm::vec4  clearColor{ 0.05f, 0.06f, 0.09f, 1.f };
    bool       postEffects = false;         // sahnenin ekran efektleri
    bool       drawUI = false;              // arayüz de çizilsin

    // ── Durum (serileştirilmez) ─────────────────────────────────────────
    SubViewportSlot runtime;
    bool rendered = false;                  // Once: çizildi

    void refresh() { rendered = false; }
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

    // Üçgen üretiminin (Geometry2D) aldığı stil.
    Geometry2D::PolygonStyle style() const {
        return { color, textureOffset, textureScale, textureRotation };
    }
};

// ─── Kalın çizgi (Godot Line2D) ────────────────────────────────────────────
struct Line2DComponent {
    using Joint = Geometry2D::LineJoint;          // Sharp, Bevel, Round
    using Cap = Geometry2D::LineCap;              // None, Box, Round
    using TextureMode = Geometry2D::LineTextureMode;   // Stretch, Tile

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

    // Üçgen üretiminin (Geometry2D) aldığı stil.
    Geometry2D::LineStyle style() const {
        return { width, color, gradient, endColor, joint, beginCap, endCap, closed, sharpLimit, textureMode };
    }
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
    // Kayma kökü (C0-14): false → dünya kökeni (kamera (0,0)'dayken yerinde);
    // true → nesnenin kendi konumu: kamera nesnenin üstündeyken editörde
    // konduğu yerde görünür. Editörün eklediği yeni Parallax'ta açıktır.
    bool      relative    = false;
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
    // Zengin metin (C1.7; Renderer/RichText.h): [color=#ffcc00]…[/color], [b]…[/b],
    // [img]simge.png[/img]. Kapalıyken köşeli parantezler olduğu gibi yazılır.
    bool         rich = false;
    // > 0: satırlar bu genişlikte (px) kelime sınırından kaydırılır.
    float        wrapWidth = 0.f;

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
    // Öne bakma (C0-8): hedefin hareket yönünde bu kadar ilerisi gösterilir
    // (px; x ve y ayrı, 0 kapalı). Hız lookAheadSpeed'e varınca tam değer;
    // öne bakmanın kendisi lookAheadSmoothing saniyede yumuşar.
    glm::vec2   lookAhead = { 0.f, 0.f };
    float       lookAheadSpeed = 300.f;    // px/sn
    float       lookAheadSmoothing = 0.4f; // sn
    // Ölü bölge (Godot drag margin): hedef kamera merkezinden bu yarı boyut
    // (px) içinde kaldıkça kamera kımıldamaz; dışına çıkınca kenarından çekilir.
    glm::vec2   deadZone = { 0.f, 0.f };
    // Çalışma zamanı: hedefin son konumu (hız için) ve o anki öne bakma.
    glm::vec2   runtimeLastTarget = { 0.f, 0.f };
    bool        runtimeHasTarget = false;
    glm::vec2   runtimeLookAhead = { 0.f, 0.f };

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
