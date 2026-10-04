#pragma once
#include <glm/glm.hpp>
#include <cstddef>
#include <cstdint>
#include <string>

// ══════════════════════════════════════════════════════════════════════════════
//  RHITypes — Backend'den bağımsız render tipleri
//
//  Motor kodu (Renderer2D, Font, AssetManager, Editor) artık doğrudan OpenGL
//  çağırmaz; buradaki tipler + GraphicsDevice arayüzü üzerinden konuşur.
//  Böylece aynı 2D batch mimarisi OpenGL / Metal / Vulkan üzerinde çalışır.
// ══════════════════════════════════════════════════════════════════════════════

enum class RenderBackend {
    OpenGL,
    Metal,
    Vulkan,
};

// Doku tanıtıcısı. Motorun geri kalanı bunu opak bir sayı olarak taşır.
// OpenGL backend'inde bu doğrudan GL texture name'idir; Metal/Vulkan
// backend'lerinde device içindeki tabloya işaret eden sentetik bir ID'dir.
// 0 daima "doku yok" anlamına gelir.
using TextureHandle = unsigned int;
inline constexpr TextureHandle kInvalidTexture = 0;

// Dear ImGui'nin doku kimliği (ImTextureID = ImU64). RHI başlıklarının imgui.h
// içermemesi için burada eşdeğer tipi kullanıyoruz.
using ImGuiTextureID = unsigned long long;

// Kalıcı (retained) instance tamponu: içeriği GPU'da kalır, kareler arasında
// yeniden yüklenmez (tilemap parçaları gibi seyrek değişen geometri). 0 = yok.
using InstanceBufferHandle = unsigned int;
inline constexpr InstanceBufferHandle kInvalidInstanceBuffer = 0;

// Render hedefi (offscreen). 0 = pencerenin backbuffer'ı.
using RenderTargetHandle = unsigned int;
inline constexpr RenderTargetHandle kDefaultRenderTarget = 0;

// Offscreen hedefin renk biçimi. RGBA16F (HDR) 1'in üstündeki değerleri
// tutar: üst üste binen toplamalı ışık/ateş parlama (glow) efektine taşar.
enum class RenderTargetFormat : std::uint8_t {
    RGBA8 = 0,
    RGBA16F,
};

// ── Tam ekran (post-processing) geçişleri ──────────────────────────────────
// Üç backend'de aynı "post" shader'ı; geçiş türü ve parametreler:
//   Copy       out = tex0
//   Prefilter  4 örnekli küçültme + yumuşak eşik:   p0 = (texel.xy, eşik, diz)
//   Downsample dual-Kawase küçültme (5 örnek):        p0 = (texel.xy)
//   Upsample   dual-Kawase büyütme (8 örnek):         p0 = (texel.xy, yayılma)
//   Composite  sahne + parlama, renk ayarı, vinyet:
//              p0 = (parlama şiddeti, parlama açık, vinyet şiddeti, vinyet yumuşaklığı)
//              p1 = (parlaklık, kontrast, doygunluk, renk ayarı açık)
//              p2 = (renk tonu.rgb, en-boy oranı)
//              p3 = (vinyet rengi.rgb, vinyet açık)
// texel = GİRİŞ dokusunun (tex0) 1/boyutu.
enum class PostPass : std::uint8_t { Copy = 0, Prefilter, Downsample, Upsample, Composite };

struct FullscreenDesc {
    PostPass      pass = PostPass::Copy;
    TextureHandle textures[2] = { 0, 0 };   // [1] yalnız Composite'te (parlama)
    glm::vec4     params[4]{};
    bool          additive = false;         // true: hedefe EKLE (ONE, ONE); false: üzerine yaz
};
// Shader'lardaki uniform bloğu ile birebir (GLSL std140 / MSL / push constant).
struct PostUniforms {
    glm::vec4 params[4];
    float     pass;      // PostPass
    float     flipY;
    float     _pad[2];
};
static_assert(sizeof(PostUniforms) == 80, "PostUniforms duzeni shader'larla uyusmuyor");

// Doku örnekleme modu — pixel-art için Nearest, UI/foto için Linear.
enum class TextureFilter {
    Nearest,
    Linear,
    LinearMipmap,   // min: mipmap linear, mag: nearest (sprite atlasları için)
};

// ── Çizim başına örnekleme (sampler) ────────────────────────────────────────
// Doku oluşturulurken bir varsayılan filtre alır (TextureDesc::filter). Sprite
// gibi çizimler bunu ve kenar davranışını kendi başına değiştirebilir (Godot'taki
// CanvasItem texture_filter / texture_repeat). Kod 0 = dokunun kendi filtresi +
// kenara sabitle, yani eski davranış; backend'ler bu durumda hiçbir şey değiştirmez.
enum class SamplerFilter : std::uint8_t {
    Default = 0,   // dokunun oluşturulurkenki filtresi
    Nearest,       // keskin (pixel-art)
    Linear,        // yumuşak (büyütmede de doğrusal; mipmap varsa kullanılır)
};
enum class TextureWrap : std::uint8_t {
    Clamp = 0,     // kenar pikseli uzar
    Repeat,        // doku tekrarlanır (döşeme, kayan arka plan)
    Mirror,        // aynalayarak tekrarlanır
};
using SamplerCode = std::uint8_t;
constexpr SamplerCode makeSamplerCode(SamplerFilter filter, TextureWrap wrap) {
    return static_cast<SamplerCode>(static_cast<unsigned>(filter) |
                                    (static_cast<unsigned>(wrap) << 2));
}
constexpr SamplerFilter samplerFilterOf(SamplerCode code) {
    return static_cast<SamplerFilter>(code & 3u);
}
constexpr TextureWrap samplerWrapOf(SamplerCode code) {
    return static_cast<TextureWrap>((code >> 2) & 3u);
}
// Kod ve dokunun kendi filtresi → gerçekte kullanılacak filtre.
constexpr TextureFilter resolveSamplerFilter(SamplerCode code, TextureFilter own) {
    switch (samplerFilterOf(code)) {
    case SamplerFilter::Nearest: return TextureFilter::Nearest;
    case SamplerFilter::Linear:  return TextureFilter::Linear;
    default:                     return own;
    }
}

// ── Karışım (blend) modu ────────────────────────────────────────────────────
// Batch shader'ları rengi ÖN-ÇARPILMIŞ (premultiplied: rgb·a, a) üretir; modların
// sonucu (s = kaynak, d = hedef, sa = kaynak alfası):
//   Mix       rgb = s + d·(1 - sa)        klasik saydamlık (varsayılan)
//   Add       rgb = s + d                 ışık, ateş, kıvılcım, parıltı
//   Subtract  rgb = d - s                 karartma, negatif ışık
//   Multiply  rgb = d · lerp(1, src, sa)  gölge, renklendirme (saydam yer etkisiz)
// Alfa kanalı: Mix ve Add kaplamayı ekler; Subtract ve Multiply hedefinkini korur.
enum class BlendMode : std::uint8_t { Mix = 0, Add, Subtract, Multiply };
inline constexpr std::size_t kBlendModeCount = 4;

struct TextureDesc {
    const void*   pixels   = nullptr;   // RGBA8 veya `channels` kanallı ham veri
    int           width    = 0;
    int           height   = 0;
    int           channels = 4;         // 1,2,3,4 — backend RGBA8'e genişletir
    TextureFilter filter   = TextureFilter::LinearMipmap;
    bool          generateMipmaps = true;
    std::string   debugName;
};

// ── Batch renderer'ın instance düzeni ──────────────────────────────────────
// Quad başına TEK bir instance yazılır (eskiden 4 × 40 baytlık vertex =
// 160 bayt; şimdi 64 bayt). Köşeleri vertex shader üretir:
//
//   vid ∈ {0,1,2,3} = BL, BR, TR, TL       (index buffer: 0,1,2, 2,3,0)
//   local(vid)      = (-.5,-.5) (+.5,-.5) (+.5,+.5) (-.5,+.5)
//   konum           = center.xy + axes.xy · local.x + axes.zw · local.y,  z = center.z
//   uv              = uvRect.xy + uvRect.zw · (local + 0.5)
//   renk            = colors[vid]  (RGBA8 normalize → 0..1)
//
// axes 2×2 afin matristir: ölçek, Z dönüşü, aynalama (negatif boyut), çizgi
// ve X/Y eğiminin ortografik izdüşümü tek biçimde ifade edilir. Dört köşe
// rengi gradient quad'ları karşılar; düz renkli quad'da dördü aynıdır.
struct QuadInstance {
    glm::vec3     center;     //  0  dünya merkezi (z = çizim z'si)
    float         texIndex;   // 12  batch doku yuvası 0..15
    glm::vec4     axes;       // 16  xy = yerel X ekseni·genişlik, zw = yerel Y ekseni·yükseklik
    glm::vec4     uvRect;     // 32  xy = uvOffset, zw = uvSize (negatif = flip)
    std::uint32_t colors[4];  // 48  RGBA8 (R en düşük bayt), köşe sırası BL, BR, TR, TL
};

// Metal (MSL), Vulkan (SPIR-V) ve GL vertex attribute tanımları bu yerleşimi
// ELLE tekrarlar. GLM hizalaması değişirse burada patlasın, ekranda değil.
static_assert(sizeof(QuadInstance) == 64, "QuadInstance duzeni shader'larla uyusmuyor");
static_assert(offsetof(QuadInstance, center)   == 0,  "QuadInstance.center offset degisti");
static_assert(offsetof(QuadInstance, texIndex) == 12, "QuadInstance.texIndex offset degisti");
static_assert(offsetof(QuadInstance, axes)     == 16, "QuadInstance.axes offset degisti");
static_assert(offsetof(QuadInstance, uvRect)   == 32, "QuadInstance.uvRect offset degisti");
static_assert(offsetof(QuadInstance, colors)   == 48, "QuadInstance.colors offset degisti");

// 0..1 float rengi RGBA8'e paketler (kırpma + en yakına yuvarlama). Bellekte
// bayt sırası R, G, B, A olur: GL_UNSIGNED_BYTE×4 normalized,
// VK_FORMAT_R8G8B8A8_UNORM ve MTLVertexFormatUChar4Normalized ile birebir.
inline std::uint32_t packRGBA8(const glm::vec4& c) {
    auto u8 = [](float v) -> std::uint32_t {
        if (!(v > 0.f)) return 0u;                         // negatif ve NaN → 0
        if (v >= 1.f)   return 255u;
        return static_cast<std::uint32_t>(v * 255.f + 0.5f);
    };
    return u8(c.r) | (u8(c.g) << 8) | (u8(c.b) << 16) | (u8(c.a) << 24);
}

// Tek bir draw call'a karşılık gelen batch tanımı.
struct BatchDrawDesc {
    const QuadInstance*  instances   = nullptr;
    size_t               quadCount   = 0;     // instance sayısı (<= kMaxQuadsPerBatch)
    const TextureHandle* textures    = nullptr;
    size_t               textureCount = 0;    // <= RHI::kMaxBatchTextures
    // Yuva başına örnekleme kodu (textureCount adet). nullptr → hepsi 0.
    const SamplerCode*   samplers    = nullptr;
    BlendMode            blend       = BlendMode::Mix;
    glm::mat4            viewProjection{1.f};
};

// Kalıcı tampondaki [first, first + count) instance'larını çizer. Doku, örnekleme,
// karışım ve VP alanları BatchDrawDesc ile aynı anlamdadır (instance'ların
// texIndex'i bu dizideki yuvayı gösterir).
struct RetainedDrawDesc {
    InstanceBufferHandle buffer      = kInvalidInstanceBuffer;
    size_t               first       = 0;
    size_t               count       = 0;
    const TextureHandle* textures    = nullptr;
    size_t               textureCount = 0;
    const SamplerCode*   samplers    = nullptr;
    BlendMode            blend       = BlendMode::Mix;
    glm::mat4            viewProjection{1.f};
};

namespace RHI {
// Batch başına bağlanabilecek doku sayısı. Shader'lar bu sabite göre yazılır;
// değiştirilirse üç backend'in shader'ı da güncellenmelidir.
inline constexpr size_t kMaxBatchTextures = 16;

// Bir batch'e sığan azami quad (instance) sayısı. Renderer2D bu sınıra
// ulaşınca otomatik flush eder.
inline constexpr size_t kMaxQuadsPerBatch = 10000;
inline constexpr size_t kMaxInstanceBytesPerBatch = kMaxQuadsPerBatch * sizeof(QuadInstance);
// Tek quad'ın index deseni (instanced çizimde bütün batch'ler paylaşır).
inline constexpr std::uint32_t kQuadIndices[6] = { 0, 1, 2, 2, 3, 0 };

const char*   backendName(RenderBackend backend);
// "opengl" / "gl" / "metal" / "vulkan" (büyük-küçük harf duyarsız).
bool          parseBackend(const std::string& text, RenderBackend& out);
// Bu platformda derlenmiş ve kullanılabilir mi?
bool          isBackendAvailable(RenderBackend backend);
// Platformun tercih ettiği backend (macOS → Metal, diğerleri → OpenGL).
RenderBackend defaultBackend();
}  // namespace RHI
