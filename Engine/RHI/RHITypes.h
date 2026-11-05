#pragma once
#include <glm/glm.hpp>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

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

// Startup-only: changing queue depth while resources are in flight is unsafe.
enum class FrameDepth : std::uint8_t { Auto = 0, One = 1, Two = 2, Three = 3 };
namespace RHI {
struct ReadbackLimits {
    std::uint64_t stagingBytes=128ull*1024ull*1024ull;
    std::uint32_t requests=64;
};
}
struct RenderDeviceOptions {
    FrameDepth frameDepth = FrameDepth::Auto;
    bool gpuTimestamps = true;
    // Device-wide, across every RendererContext. Zero disables async readback.
    RHI::ReadbackLimits readback{};
};

// Doku tanıtıcısı. Motorun geri kalanı bunu opak bir sayı olarak taşır.
// Bütün backend'lerde opaktır; yerel GL/Metal/Vulkan nesnesi değildir.
// Yerel nesne yalnız GraphicsDevice::nativeTexture üzerinden alınır.
// 0 daima "doku yok" anlamına gelir.
using TextureHandle = unsigned int;
inline constexpr TextureHandle kInvalidTexture = 0;

// Eski packing yardımcıları kaynak uyumluluğu için korunur. Backend'ler artık
// ResourceSlots kullanır; public kimlik silindikten sonra yeniden atanmaz.
namespace RHI {
inline constexpr unsigned kHandleIndexBits = 20;
inline constexpr TextureHandle kHandleIndexMask = (1u << kHandleIndexBits) - 1u;
inline constexpr unsigned kHandleGenerationMask = 0xFFFu;
inline TextureHandle packHandle(std::size_t index, unsigned generation) {
    return ((generation & kHandleGenerationMask) << kHandleIndexBits) |
           static_cast<TextureHandle>(index + 1);
}
// kInvalidTexture için de çağrılabilir: SIZE_MAX döner (hiçbir yuva).
inline std::size_t handleIndex(TextureHandle handle) {
    return static_cast<std::size_t>(handle & kHandleIndexMask) - 1;
}
inline unsigned handleGeneration(TextureHandle handle) {
    return (handle >> kHandleIndexBits) & kHandleGenerationMask;
}
}  // namespace RHI

// ── Yerel erişim (dış çizim kodu: editörün ImGui arka ucu) ─────────────────
// RHI üçüncü taraf bir arayüz kütüphanesini bilmez; dış kod backend'in yerel
// nesnelerini bu yapılarla alır ve kendi çizimini karenin pencere pass'ine
// kaydeder. Alanlar backend'e göre doldurulur, diğerleri boş kalır.
struct NativeDeviceInfo {
    RenderBackend backend = RenderBackend::OpenGL;
    void*         window = nullptr;          // SDL_Window*
    void*         glContext = nullptr;       // SDL_GLContext (OpenGL)
    void*         device = nullptr;          // id<MTLDevice> (Metal) / VkDevice (Vulkan)
    void*         instance = nullptr;        // VkInstance
    void*         physicalDevice = nullptr;  // VkPhysicalDevice
    void*         queue = nullptr;           // VkQueue
    std::uint32_t queueFamily = 0;
    std::uint32_t backbufferFormat = 0;      // VkFormat / MTLPixelFormat
    std::uint32_t imageCount = 0;            // Vulkan swapchain görüntü sayısı
};

// Geçerli karenin pencere pass'i (beginNativePass).
struct NativePass {
    void* commandBuffer = nullptr;   // VkCommandBuffer / id<MTLCommandBuffer>
    void* encoder = nullptr;         // id<MTLRenderCommandEncoder>
};

// Explicit native sampling declarations. The old beginNativePass overload
// remains conservative; explicit lists must include every sampled RHI texture.
enum class NativeSampleStage : std::uint8_t { Fragment=1, Vertex=2, VertexAndFragment=3 };
struct NativeTextureRead {
    TextureHandle texture=kInvalidTexture;
    NativeSampleStage stages=NativeSampleStage::Fragment;
    // Optional physical image view from nativeTexture(). Pins a replaced or
    // deleted texture version that already appears in recorded native UI data.
    std::uint64_t nativeHandle=0;
};

// Dokunun yerel karşılığı: GL doku adı / id<MTLTexture> / VkImageView (+ VkSampler).
struct NativeTexture {
    std::uint64_t handle = 0;
    void*         sampler = nullptr;   // VkSampler (Vulkan)
    std::uint32_t layout = 0;          // VkImageLayout (Vulkan; örneklenirkenki düzen)
};

// Kalıcı (retained) instance tamponu: içeriği GPU'da kalır, kareler arasında
// yeniden yüklenmez (tilemap parçaları gibi seyrek değişen geometri). 0 = yok.
using InstanceBufferHandle = unsigned int;
inline constexpr InstanceBufferHandle kInvalidInstanceBuffer = 0;

// Kullanıcı shader'ı (Renderer/ShaderCompiler.h çıktısından oluşturulur). Batch,
// mesh ve kalıcı çizimlerin fragment aşamasını, vertex() varsa köşe aşamasını
// da değiştirir; bağlama düzeni varsayılanla aynıdır. 0 = varsayılan batch shader'ı.
using ShaderHandle = unsigned int;
inline constexpr ShaderHandle kDefaultShader = 0;

// Backend'in kullandığı biçim dolu olmalıdır (diğerleri boş kalabilir).
struct ShaderDesc {
    const std::uint32_t* spirv      = nullptr;   // Vulkan: SPIR-V fragment
    size_t               spirvWords = 0;
    const char*          glsl       = nullptr;   // OpenGL: GLSL 330 fragment
    const char*          msl        = nullptr;   // Metal: MSL kaynağı
    const char*          mslEntry   = "fs_custom";
    const char*          debugName  = "";
    // vertex() varsa köşe aşamaları: [0] quad (QuadInstance), [1] mesh
    // (MeshVertex). Boşsa motorun hazır köşe aşaması kullanılır.
    const std::uint32_t* spirvVertex[2]      = { nullptr, nullptr };
    size_t               spirvVertexWords[2] = { 0, 0 };
    const char*          glslVertex[2]       = { nullptr, nullptr };   // GLSL 330
    const char*          mslVertex[2]        = { nullptr, nullptr };   // ayrı MSL kaynakları
    const char*          mslVertexEntry      = "vs_custom";
    bool hasVertex() const {
        return spirvVertexWords[0] || (glslVertex[0] && *glslVertex[0]) || (mslVertex[0] && *mslVertex[0]);
    }
};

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
// Aligned variants require a full-extent 2:1 reduction and linear filtering.
// At these pixel centers the four adjacent texels equal one bilinear sample.
enum class PostPass : std::uint8_t { Copy = 0, Prefilter, Downsample, Upsample, Composite, Prefilter2x, Downsample2x };

// Optional fused HDR pyramid: 2–4 exact 2:1 levels, distinct RGBA16F targets.
// Intermediate values must round to FP16 exactly as separate render passes do.
struct BloomDownsampleDesc {
    TextureHandle source = 0;
    RenderTargetHandle targets[4]{};
    unsigned levels = 0;
    float threshold = 1.f, knee = .5f;
};

struct FullscreenDesc {
    PostPass      pass = PostPass::Copy;
    TextureHandle textures[2] = { 0, 0 };   // [1] yalnız Composite'te (parlama)
    glm::vec4     params[4]{};
    bool          additive = false;         // true: hedefe EKLE (ONE, ONE); false: üzerine yaz
    bool          overwritesTarget = false; // hint: full viewport, no preserved destination pixels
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

// Retained ordinary sprites: independently versioned transform/appearance
// streams. Coordinates remain FP32; the existing general quad ABI is intact.
struct SpriteTransform {
    glm::vec3 center{};
    float reserved = 0;
    glm::vec4 axes{};
};
struct SpriteAppearance {
    glm::vec4 uvRect{};
    std::uint32_t color = 0xffffffffu;
    float texIndex = 0;
    std::uint32_t reserved[2]{};
};
static_assert(sizeof(SpriteTransform) == 32 && offsetof(SpriteTransform, axes) == 16, "sprite transform layout");
static_assert(sizeof(SpriteAppearance) == 32 && offsetof(SpriteAppearance, color) == 16 &&
              offsetof(SpriteAppearance, texIndex) == 20, "sprite appearance layout");
struct InstanceRange { size_t first = 0, count = 0; };
struct SpriteStreamUpdate {
    // Full current canonical arrays remain readable for this call. Ranges
    // identify changes since the preceding update, not since a GPU version.
    const SpriteTransform* transforms = nullptr;
    const SpriteAppearance* appearances = nullptr;
    size_t count = 0;
    const InstanceRange* transformRanges = nullptr;
    size_t transformRangeCount = 0;
    const InstanceRange* appearanceRanges = nullptr;
    size_t appearanceRangeCount = 0;
};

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

// ── 2D aydınlatma (ileri / forward) ────────────────────────────────────────
// Batch shader'ı her pikselde karedeki görünür ışıkları dolaşır:
//     ışık = ortam + Σ renk·enerji · zayıflama · (normal map'te N·L) · gölge
//     sonuç = doku·renk · ışık
// Gölgeler kutupsal bir gölge haritasından okunur (doku yuvası 15): satır
// başına bir ışık, sütun = açı (kShadowBins), değer = ışık yarıçapına oranla
// en yakın engelleyicinin uzaklığı (16 bit: R yüksek, G düşük bayt).
namespace RHI {
inline constexpr size_t kMaxLights = 32;   // C1.10: 16 → 32 (gölgelendiricilerde dizi 3 × 32)
inline constexpr int    kShadowBins = 1024;
// Batch'te gölge haritasına ayrılan doku yuvası (kullanıcı dokuları 0..14).
inline constexpr size_t kShadowTextureSlot = 15;
}  // namespace RHI

struct LightGPU {
    glm::vec4 posRadius;     // xy = dünya konumu, z = yarıçap, w = yükseklik (normal map)
    glm::vec4 colorFalloff;  // rgb = renk·enerji, w = zayıflama üssü
    glm::vec4 shadow;        // x = gölge satırı (-1 = gölgesiz), y = yumuşaklık (açı kutusu)
};
namespace RHI {
// Kullanıcı shader'ının (.shader) parametre yuvası sayısı: parametre başına bir
// vec4 (doku parametresinde x = batch doku yuvası).
inline constexpr size_t kMaxShaderParams = 16;
}  // namespace RHI

// Shader'lardaki "Lighting" bloğu ile birebir (std140: yalnız vec4'ler). Varsayılan
// batch shader'ı yalnız ışık kısmını okur; kullanıcı shader'ları (ShaderCompiler)
// TIME'ı ve parametrelerini de buradan alır.
struct LightingUniforms {
    glm::vec4 ambient{ 1.f, 1.f, 1.f, 0.f };   // rgb = ortam ışığı, a = 1 → aydınlatma açık
    glm::vec4 info{ 0.f };                       // x = ışık sayısı, y = kShadowBins, z = gölge satırı sayısı,
                                                 // w = TIME (saniye; kullanıcı shader'ları)
    LightGPU  lights[RHI::kMaxLights]{};
    glm::vec4 user[RHI::kMaxShaderParams]{};    // kullanıcı shader parametreleri
    glm::vec4 screen{ 0.f };                     // xy = hedef boyutu (piksel), zw = 1 / boyut
};
static_assert(sizeof(LightingUniforms) == 48 + 48 * RHI::kMaxLights + 16 * RHI::kMaxShaderParams,
              "LightingUniforms duzeni shader'larla uyusmuyor");

// Instance'ın texIndex alanı bir koddur (tam sayı, float'ta kesin):
//   bit 0-3 doku yuvası, bit 4-8 normal map yuvası + 1 (0 = yok),
//   bit 9  ışıktan etkilenmez (unshaded),
//   bit 10 mesafe alanlı yazı (SDF): alfa kenara uzaklıktır, kenar piksel
//          genişliğinde yumuşatılır (Renderer/Font.h).
inline float packTexCode(int slot, int normalSlot, bool unshaded, bool sdf = false) {
    return static_cast<float>((slot & 15) | (((normalSlot + 1) & 31) << 4) |
                              (unshaded ? 512 : 0) | (sdf ? 1024 : 0));
}
// ── Genel üçgen çizimi (mesh) ──────────────────────────────────────────────
// Quad'la ifade edilemeyen geometri: Polygon2D (çokgen), Line2D (kalın çizgi,
// birleşim ve uçlar), iz efektleri. Fragment aşaması batch ile AYNIDIR (doku
// kodu, aydınlatma, karışım, örnekleme); yalnız köşeler hazır verilir.
struct MeshVertex {
    glm::vec3     position;   //  0  dünya konumu (z = çizim z'si)
    float         texCode;    // 12  packTexCode (yuva + normal map + unshaded)
    glm::vec2     uv;         // 16
    std::uint32_t color;      // 24  RGBA8 (packRGBA8)
    float         _pad;       // 28
};
static_assert(sizeof(MeshVertex) == 32, "MeshVertex duzeni shader'larla uyusmuyor");
static_assert(offsetof(MeshVertex, texCode) == 12 && offsetof(MeshVertex, uv) == 16 &&
              offsetof(MeshVertex, color) == 24, "MeshVertex offsetleri degisti");

// Frame-owned mapped range; valid until that frame completes. Tokens are opaque.
struct InstanceAllocation {
    QuadInstance* data = nullptr;
    std::uint64_t token = 0;
    size_t offset = 0, capacity = 0;
};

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
    // nullptr → aydınlatma kapalı. lightingRevision aynıysa içerik aynıdır
    // (backend yeniden yüklemeyi atlayabilir).
    const LightingUniforms* lighting = nullptr;
    std::uint64_t        lightingRevision = 0;
    // Kullanıcı shader'ı (0 = varsayılan). Kullanıcı shader'ı TIME ve
    // parametrelerini lighting bloğundan okur: o zaman lighting boş olamaz.
    ShaderHandle         shader = kDefaultShader;
    std::uint16_t textureMask = 0; // bit n: base-color slot actually used; 0 = unknown
};

// Üçgen listesi çizimi (indices 3'erli). Doku/örnekleme/karışım/VP/ışık
// alanları BatchDrawDesc ile aynı anlamdadır.
struct MeshDrawDesc {
    const MeshVertex*    vertices    = nullptr;
    size_t               vertexCount = 0;
    const std::uint32_t* indices     = nullptr;
    size_t               indexCount  = 0;
    const TextureHandle* textures    = nullptr;
    size_t               textureCount = 0;
    const SamplerCode*   samplers    = nullptr;
    BlendMode            blend       = BlendMode::Mix;
    glm::mat4            viewProjection{1.f};
    const LightingUniforms* lighting = nullptr;
    std::uint64_t        lightingRevision = 0;
    ShaderHandle         shader = kDefaultShader;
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
    const LightingUniforms* lighting = nullptr;
    std::uint64_t        lightingRevision = 0;
    ShaderHandle         shader = kDefaultShader;
    std::uint16_t textureMask = 0; // bit n: base-color slot actually used; 0 = unknown
    // Explicit producer promise: ordinary sprite colors/UVs, no SDF or normal map.
    // Raw RHI callers retain the general shader contract by default.
    bool ordinarySprite = false;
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
// Bir mesh batch'ine sığan azami köşe ve indeks sayısı.
inline constexpr size_t kMaxMeshVertices = 65536;
inline constexpr size_t kMaxMeshIndices  = kMaxMeshVertices * 3;

struct BackendSelection {
    RenderBackend backend;
    std::string source;
    std::string error;
};
// Saf seçim işlevi: CLI > ortam > tercih; "auto" platform varsayılanıdır.
// 0 = full lighting, 1 = unlit, 2/3 = unlit with one base texture in slot 0/1.
std::uint8_t batchVariant(const LightingUniforms* lighting, std::uint16_t textureMask);
BackendSelection selectBackend(const std::string& preference, const std::string& environment,
                               const std::string& commandLine);
bool prepareVulkanLoader();
void releaseVulkanLoader();
const char*   backendName(RenderBackend backend);
// "opengl" / "gl" / "metal" / "vulkan" (büyük-küçük harf duyarsız).
bool          parseBackend(const std::string& text, RenderBackend& out);
// Bu platformda derlenmiş ve kullanılabilir mi?
bool          isBackendAvailable(RenderBackend backend);
// Platformun tercih ettiği backend (macOS → Metal, diğerleri → OpenGL).
RenderBackend defaultBackend();
// Bu derlemedeki bütün backend'ler, tercih sırasıyla (varsayılan ilk).
std::vector<RenderBackend> availableBackends();
// Ayar dosyalarındaki ad ("metal", "opengl", "vulkan").
const char*   backendKey(RenderBackend backend);
// Arayüz için kısa açıklama (seçim kartları).
const char*   backendDescription(RenderBackend backend);
}  // namespace RHI
