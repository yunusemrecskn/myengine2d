#include "Renderer/Renderer2D.h"
#include "RHI/IndexedTextures.h"
#include "Core/VirtualFS.h"
#include "Core/Utf8.h"
#include "Renderer/Font.h"
#include "Renderer/QuadMath.h"
#include "Renderer/PostProcess.h"
#include "Renderer/Lighting2D.h"
#include "Renderer/ShaderLibrary.h"
#include "RHI/GraphicsDevice.h"
#include "Core/Types.h"
#include <glm/gtc/matrix_transform.hpp>
#define STB_IMAGE_IMPLEMENTATION
#include "stb/stb_image.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <unordered_map>

// ─── Durum (yalnız bu dosyada; B9a) ─────────────────────────────────────────
static TextureHandle s_whiteTexture = kInvalidTexture;
static bool          s_initialized = false;

// Batch durumu — instance düzeni RHI ile paylaşılır (RHI/RHITypes.h)
static QuadInstance* s_cpuInstanceStorage = nullptr;
static InstanceAllocation s_allocation;
static QuadInstance* s_instanceBuffer = nullptr;   // CPU buffer, flush'ta GPU'ya yüklenir
static QuadInstance* s_instancePtr = nullptr;      // yazma imleci
static size_t s_quadCount = 0;
static std::uint16_t s_textureMask = 0;
// Bekleyen batch'in türü: quad'lar ya da mesh (ikisi aynı anda bekleyemez).
static bool   s_meshBatch = false;
static std::vector<MeshVertex>    s_meshVertices;
static std::vector<std::uint32_t> s_meshIndices;
// Mesh beklerken gelen quad mesh'e dört köşe olarak katılır: arayüzde kutu
// (mesh) ve yazı (quad) art arda gelir; her geçişte batch bölünseydi öğe
// başına iki çizim çağrısı olurdu. Uzun quad dizisi (binlerce sprite) mesh'i
// kapatıp instance yoluna döner: orada quad başına 64 bayt yeterlidir.
static bool     s_quadIntoMesh = false;   // reserveQuad'ın kararı (bir sonraki pushInstance için)
static unsigned s_meshQuadRun = 0;        // son mesh'ten bu yana mesh'e katılan quad
constexpr unsigned kMaxMeshQuadRun = 512;

static std::array<TextureHandle, Renderer2D::MAX_TEXTURES> s_textureSlots{};   // 0. = beyaz
static std::array<SamplerCode, Renderer2D::MAX_TEXTURES>   s_slotSamplers{};
static std::array<std::uint64_t, Renderer2D::MAX_TEXTURES> s_slotKeys{};
static size_t s_textureSlotCount = 0;
// Son istenen doku ve yuvası — art arda aynı doku (tilemap, parçacık,
// yazı) en yaygın durumdur; doğrusal yuva taramasını atlar.
static TextureHandle s_lastSlotTexture = kInvalidTexture;
static SamplerCode   s_lastSlotSampler = 0;
static std::uint64_t s_lastSlotKey = 0;
static int           s_lastSlot = 0;
static BlendMode     s_blend   = BlendMode::Mix;
static SamplerCode   s_sampler = 0;
static unsigned int  s_normalMap = 0;
static bool          s_unshaded  = false;
static bool          s_sdf       = false;   // drawText: mesafe alanlı font atlası
static const LightingUniforms* s_lighting = nullptr;
static std::uint64_t s_lightingRevision = 0;
// Bütün uniform blok revizyonları tek sayaçtan: backend önbelleği
// (revizyon → içerik) ışık ve materyal bloklarını karıştırmaz.
static std::uint64_t s_revisionCounter = 0;
static Renderer2D::ShaderState s_shader{};
static int           s_shaderTexSlots[Renderer2D::kMaxShaderTextures] = {};
static float         s_shaderTime = 0.f;
static glm::vec4     s_screen{ 0.f };   // beginScene'deki hedef: boyut, 1/boyut
static LightingUniforms s_shaderBlock{};
static LightingUniforms s_lastShaderBlock{};
static std::uint64_t s_shaderBlockRevision = 0;
static TextureHandle s_shadowTexture = kInvalidTexture;

// Doku görünümleri (atlas bölgeleri). Boşken sprite çizimleri hiç aramaz.
struct TextureView { TextureHandle atlas = kInvalidTexture; glm::vec4 region{ 0.f, 0.f, 1.f, 1.f }; int w = 0, h = 0; };
static std::unordered_map<TextureHandle, TextureView> s_views;
static std::uint64_t s_viewRevision = 1;

static unsigned int s_lastViewInTex = 0;
static const TextureView* s_lastViewResult = nullptr;

// Sprite çizimi: görünümse atlas dokusu ve bölgeye çevrilmiş UV.
static inline void resolveView(unsigned int& textureID, glm::vec2& uvOffset, glm::vec2& uvSize) {
    if (s_views.empty() || textureID == 0) return;
    const TextureView* view = nullptr;
    if (textureID == s_lastViewInTex) {
        view = s_lastViewResult;
    } else {
        const auto it = s_views.find(textureID);
        view = (it != s_views.end()) ? &it->second : nullptr;
        s_lastViewInTex = textureID;
        s_lastViewResult = view;
    }
    if (!view) return;
    textureID = view->atlas;
    Renderer2D::remapToRegion(view->region, uvOffset, uvSize);
}
// UV'si çevrilemeyen yollar (mesh, kalıcı tampon): atlasın tamamı görünür;
// dışa aktarma bu yollarda kullanılan dokuyu atlasa koymaz (bir kez uyarılır).
static inline unsigned int viewAtlasOnly(unsigned int textureID) {
    if (s_views.empty()) return textureID;
    const auto it = s_views.find(textureID);
    if (it == s_views.end()) return textureID;
    static bool warned = false;
    if (!warned) {
        warned = true;
        LOG_WARN("Atlas bölgesi sprite dışı bir çizimde kullanıldı; UV çevrilemez.");
    }
    return it->second.atlas;
}
// Geri besleme koruması (C1.10d): o an çizilen hedefin dokusu yerine saydam doku örneklenir.
static TextureHandle s_clearTexture = kInvalidTexture;
static TextureHandle s_feedbackTexture = kInvalidTexture;

static glm::mat4         s_viewProjection = glm::mat4(1.f);
static glm::vec4         s_viewBounds{};   // minX, minY, maxX, maxY
static bool              s_hasViewBounds = false;
static Renderer2D::Stats s_stats{};

// ═══════════════════════════════════════════════════════════════════════════
//  INIT / SHUTDOWN
// ═══════════════════════════════════════════════════════════════════════════
void Renderer2D::init() {
    if (s_initialized) return;
    GraphicsDevice* dev = RHI::device();
    if (!dev) {
        LOG_ERROR("Renderer2D::init — aktif GraphicsDevice yok.");
        return;
    }

    // CPU instance buffer — flush'ta tek parça halinde GPU'ya yüklenir.
    s_cpuInstanceStorage = new QuadInstance[MAX_QUADS];
    s_instanceBuffer = s_cpuInstanceStorage;
    s_instancePtr    = s_instanceBuffer;

    // 1x1 beyaz doku: dokusuz renkli quad'lar bunu örnekler.
    const std::uint32_t white = 0xFFFFFFFFu;
    TextureDesc desc;
    desc.pixels    = &white;
    desc.width     = 1;
    desc.height    = 1;
    desc.channels  = 4;
    desc.filter    = TextureFilter::Nearest;
    desc.generateMipmaps = false;
    desc.debugName = "renderer2d_white";
    s_whiteTexture = dev->createTexture(desc);
    const std::uint32_t clear = 0u;
    desc.pixels    = &clear;
    desc.debugName = "renderer2d_clear";
    s_clearTexture = dev->createTexture(desc);

    s_textureSlots.fill(s_whiteTexture);
    s_textureSlotCount = 1;
    s_quadCount = 0;
    s_initialized = true;

    LOG_INFO("Renderer2D (batch) hazır — " << RHI::backendName(dev->backend())
             << ", batch başına en fazla " << MAX_QUADS << " quad");
}

void Renderer2D::shutdown() {
    ++s_viewRevision;
    s_views.clear();           // yer tutucu dokular cihazla birlikte gider
    PostProcess::shutdown();   // ara hedefler cihaz kapanmadan bırakılır
    Lighting2D::shutdown();
    ShaderLibrary::shutdown();
    if (s_whiteTexture != kInvalidTexture) {
        if (GraphicsDevice* dev = RHI::device()) dev->destroyTexture(s_whiteTexture);
        s_whiteTexture = kInvalidTexture;
    }
    if (s_clearTexture != kInvalidTexture) {
        if (GraphicsDevice* dev = RHI::device()) dev->destroyTexture(s_clearTexture);
        s_clearTexture = kInvalidTexture;
    }
    s_feedbackTexture = kInvalidTexture;
    delete[] s_cpuInstanceStorage;
    s_cpuInstanceStorage = nullptr;
    s_allocation = {};
    s_instanceBuffer = nullptr;
    s_instancePtr    = nullptr;
    s_textureSlots.fill(kInvalidTexture);
    s_slotSamplers.fill(0);
    s_slotKeys.fill(0);
    s_lastSlotKey = 0;
    s_lastViewInTex = 0;
    s_lastViewResult = nullptr;
    s_textureSlotCount = 0;
    s_quadCount        = 0;
    s_blend            = BlendMode::Mix;
    s_sampler          = 0;
    s_normalMap        = 0;
    s_unshaded         = false;
    s_lighting         = nullptr;
    s_shader           = ShaderState{};
    s_shaderBlockRevision = 0;
    s_shadowTexture    = kInvalidTexture;
    s_hasViewBounds    = false;
    s_viewProjection   = glm::mat4(1.f);
    s_stats            = {};
    s_initialized      = false;
}

void Renderer2D::clear(float r, float g, float b, float a) {
    if (GraphicsDevice* dev = RHI::device()) dev->clear(r, g, b, a);
}

// ═══════════════════════════════════════════════════════════════════════════
//  BATCH YÖNETİMİ
// ═══════════════════════════════════════════════════════════════════════════
void Renderer2D::startBatch() {
    s_textureMask = 0;
    s_allocation = {};
    s_instanceBuffer = s_cpuInstanceStorage;
    s_instancePtr = s_instanceBuffer;
    s_quadCount = 0;
    s_meshBatch = false;
    s_meshVertices.clear();
    s_meshIndices.clear();
    s_quadIntoMesh = false;
    s_meshQuadRun = 0;
    s_textureSlotCount = 1;
    // Kullanılmayan sampler unit'leri de her zaman geçerli bir fallback'e
    // bakar. Bu, Apple OpenGL'deki "texture unloadable" uyarısını önler.
    s_textureSlots.fill(s_whiteTexture);
    s_slotSamplers.fill(0);
    s_slotKeys.fill(0);
    s_slotKeys[0] = static_cast<std::uint64_t>(s_whiteTexture) << 8;
    s_lastSlotTexture = kInvalidTexture;
    s_lastSlotSampler = 0;
    s_lastSlotKey = 0;
    s_lastSlot = 0;
    if (s_shader.textureCount > 0) reserveShaderTextures();
}

void Renderer2D::reserveShaderTextures() {
    for (int i = 0; i < s_shader.textureCount; ++i) {
        const int slot = getTextureSlot(s_shader.textures[i], s_shader.samplers[i]);
        s_shaderTexSlots[i] = slot < 0 ? 0 : slot;   // yer yoksa beyaz (olmaz: batch başı)
    }
}

const LightingUniforms* Renderer2D::drawUniforms(const int* texSlots, std::uint64_t& revision) {
    if (s_shader.shader == kDefaultShader) {
        revision = s_lightingRevision;
        return s_lighting;
    }
    static const LightingUniforms kUnlit{ { 1.f, 1.f, 1.f, 0.f }, { 0.f, 0.f, 0.f, 0.f }, {}, {} };
    s_shaderBlock = s_lighting ? *s_lighting : kUnlit;
    s_shaderBlock.info.w = s_shaderTime;
    s_shaderBlock.screen = s_screen;
    for (size_t i = 0; i < RHI::kMaxShaderParams; ++i) s_shaderBlock.user[i] = s_shader.params[i];
    for (int i = 0; i < s_shader.textureCount; ++i)
        s_shaderBlock.user[s_shader.textureParams[i] % RHI::kMaxShaderParams].x =
            static_cast<float>(texSlots[i]);
    // İçerik değişmediyse revizyon aynı kalır: backend yeniden yüklemez.
    if (s_shaderBlockRevision == 0 ||
        std::memcmp(&s_shaderBlock, &s_lastShaderBlock, sizeof(LightingUniforms)) != 0) {
        s_lastShaderBlock = s_shaderBlock;
        s_shaderBlockRevision = ++s_revisionCounter;
    }
    revision = s_shaderBlockRevision;
    return &s_shaderBlock;
}

void Renderer2D::setShader(const ShaderState* state) {
    static const ShaderState kDefault{};
    const ShaderState& next = state ? *state : kDefault;
    const bool same =
        next.shader == s_shader.shader && next.textureCount == s_shader.textureCount &&
        (next.shader == kDefaultShader ||
         (std::memcmp(next.params, s_shader.params, sizeof(next.params)) == 0 &&
          std::memcmp(next.textures, s_shader.textures, sizeof(next.textures)) == 0 &&
          std::memcmp(next.samplers, s_shader.samplers, sizeof(next.samplers)) == 0 &&
          std::memcmp(next.textureParams, s_shader.textureParams,
                      sizeof(next.textureParams)) == 0));
    if (same) return;
    if (s_quadCount > 0 || !s_meshIndices.empty()) {
        s_stats.flushStateChange++;
        flushBatch();
    }
    s_shader = next;
    if (s_shader.shader == kDefaultShader) s_shader.textureCount = 0;
    s_shader.textureCount = std::min<std::uint8_t>(s_shader.textureCount, kMaxShaderTextures);
    reserveShaderTextures();
}

void Renderer2D::flushBatch() {
    if (s_meshBatch) {
        if (s_meshIndices.empty()) { startBatch(); return; }
        if (GraphicsDevice* dev = RHI::device()) {
            s_textureSlots[RHI::kShadowTextureSlot] =
                s_shadowTexture != kInvalidTexture ? s_shadowTexture : s_whiteTexture;
            MeshDrawDesc draw;
            draw.vertices     = s_meshVertices.data();
            draw.vertexCount  = s_meshVertices.size();
            draw.indices      = s_meshIndices.data();
            draw.indexCount   = s_meshIndices.size();
            draw.textures     = s_textureSlots.data();
            draw.textureCount = MAX_TEXTURES;
            draw.samplers     = s_slotSamplers.data();
            draw.blend        = s_blend;
            draw.viewProjection = s_viewProjection;
            draw.lighting     = drawUniforms(s_shaderTexSlots, draw.lightingRevision);
            draw.shader       = s_shader.shader;
            dev->submitMesh(draw);
            s_stats.drawCalls++;
        }
        startBatch();
        return;
    }
    if (s_quadCount == 0) return;

    GraphicsDevice* dev = RHI::device();
    if (dev) {
        BatchDrawDesc draw;
        draw.textureMask    = s_textureMask;
        draw.instances      = s_instanceBuffer;
        draw.quadCount      = s_quadCount;
        // 16 yuvanın hepsi verilir: boşlar beyaz, 15 gölge haritası.
        s_textureSlots[RHI::kShadowTextureSlot] =
            s_shadowTexture != kInvalidTexture ? s_shadowTexture : s_whiteTexture;
        draw.textures       = s_textureSlots.data();
        draw.textureCount   = MAX_TEXTURES;
        draw.samplers       = s_slotSamplers.data();
        draw.blend          = s_blend;
        draw.lighting       = drawUniforms(s_shaderTexSlots, draw.lightingRevision);
        draw.shader         = s_shader.shader;
        draw.viewProjection = s_viewProjection;
        if (s_allocation.data) dev->submitAllocatedBatch(draw, s_allocation);
        else dev->submitBatch(draw);
        s_stats.drawCalls++;
    }

    // Bir sonraki batch için reset
    startBatch();
}

void Renderer2D::beginScene(const glm::mat4& vp) {
    s_viewProjection = vp;

    // Parçacık renderer'ının kullanacağı konservatif dünya AABB'si.
    s_hasViewBounds = false;
    const glm::mat4 invVP = glm::inverse(vp);
    glm::vec2 mn(std::numeric_limits<float>::max());
    glm::vec2 mx(std::numeric_limits<float>::lowest());
    const glm::vec2 ndcCorners[4] = {
        {-1.f, -1.f}, {1.f, -1.f}, {1.f, 1.f}, {-1.f, 1.f}
    };
    bool valid = true;
    for (const glm::vec2& ndc : ndcCorners) {
        glm::vec4 world = invVP * glm::vec4(ndc, 0.f, 1.f);
        if (!std::isfinite(world.w) || std::abs(world.w) < 1e-7f) {
            valid = false;
            break;
        }
        world /= world.w;
        if (!std::isfinite(world.x) || !std::isfinite(world.y)) {
            valid = false;
            break;
        }
        mn = glm::min(mn, glm::vec2(world));
        mx = glm::max(mx, glm::vec2(world));
    }
    if (valid) {
        s_viewBounds = {mn.x, mn.y, mx.x, mx.y};
        s_hasViewBounds = true;
    }
    s_blend   = BlendMode::Mix;
    s_sampler = 0;
    s_normalMap = 0;
    s_unshaded = false;
    s_lighting = nullptr;
    s_shadowTexture = kInvalidTexture;
    s_shader = ShaderState{};
    // Kullanıcı shader'larının SCREEN_PIXEL_SIZE'ı: o an bağlı hedefin boyutu.
    s_screen = glm::vec4(0.f);
    if (GraphicsDevice* dev = RHI::device()) {
        int w = 0, h = 0;
        if (dev->targetSize(dev->currentRenderTarget(), w, h) && w > 0 && h > 0)
            s_screen = { static_cast<float>(w), static_cast<float>(h), 1.f / static_cast<float>(w),
                         1.f / static_cast<float>(h) };
    }
    startBatch();
}

void Renderer2D::setLighting(const LightingUniforms* lighting, unsigned int shadowTexture) {
    // Sahne içinde aynı blok yeniden verilirse (katman döngüsü: maskesiz ışıklarda
    // her katman aynı bloğu ister) batch bölünmez, blok yeniden yüklenmez.
    // beginScene bloğu sıfırlar: her karenin ilk çağrısı içeriği tazeler.
    if (lighting && lighting == s_lighting && shadowTexture == s_shadowTexture) return;
    if (s_quadCount > 0 || !s_meshIndices.empty()) {
        s_stats.flushStateChange++;
        flushBatch();
    }
    s_lighting = lighting;
    s_shadowTexture = lighting ? shadowTexture : kInvalidTexture;
    // İçerik değişmiş olabilir: yeniden yüklensin.
    if (lighting) s_lightingRevision = ++s_revisionCounter;
}

void Renderer2D::setBlendMode(BlendMode mode) {
    if (mode == s_blend) return;
    if (s_quadCount > 0 || !s_meshIndices.empty()) {
        s_stats.flushStateChange++;
        flushBatch();
    }
    s_blend = mode;
}

void Renderer2D::endScene() {
    flushBatch();
}

// ─── Texture slot bulucu / ayırıcı ─────────────────────────────────────────
// İstenen texture zaten batch'te var mı? Varsa slot'unu döndür.
// Yoksa ve yer varsa yeni slot aç. Yer yoksa -1 döner (flush gerekir).
// Yuva (doku, örnekleme kodu) çiftidir: aynı doku iki farklı filtreyle aynı
// batch'te iki yuva kaplar. Beyaz doku düz renktir; kodu önemsizdir.
int Renderer2D::getTextureSlot(unsigned int textureID) {
    return getTextureSlot(textureID, s_sampler);
}

int Renderer2D::getTextureSlot(unsigned int textureID, SamplerCode sampler) {
    if (textureID != 0 && textureID == s_feedbackTexture) textureID = s_clearTexture;   // hedef kendini okumaz
    if (textureID == 0 || textureID == s_whiteTexture) return 0; // beyaz texture
    const std::uint64_t key = (static_cast<std::uint64_t>(textureID) << 8) | static_cast<std::uint64_t>(sampler);
    if (key == s_lastSlotKey) return s_lastSlot;

    for (size_t i = 1; i < s_textureSlotCount; i++) {
        if (s_slotKeys[i] == key) {
            s_lastSlotKey = key;
            s_lastSlotTexture = textureID;
            s_lastSlotSampler = sampler;
            s_lastSlot = static_cast<int>(i);
            return s_lastSlot;
        }
    }

    if (s_textureSlotCount >= MAX_USER_TEXTURES) return -1; // dolu → flush

    const int slot = static_cast<int>(s_textureSlotCount);
    s_textureSlots[slot] = textureID;
    s_slotSamplers[slot] = sampler;
    s_slotKeys[slot] = key;
    s_textureSlotCount++;
    s_lastSlotKey = key;
    s_lastSlotTexture = textureID;
    s_lastSlotSampler = sampler;
    s_lastSlot = slot;
    return slot;
}

int Renderer2D::reserveQuad(unsigned int textureID) {
    s_quadIntoMesh = false;
    if (s_meshBatch) {
        // Bekleyen mesh'e katılabilir mi? Kullanıcı shader'ının köşe aşaması
        // quad ile mesh'te farklıdır; normal map quad'ın dönüş eksenlerini ister.
        const bool joinable = s_shader.shader == kDefaultShader && s_normalMap == 0 &&
                              s_meshQuadRun < kMaxMeshQuadRun &&
                              s_meshVertices.size() + 4 <= RHI::kMaxMeshVertices &&
                              s_meshIndices.size() + 6 <= RHI::kMaxMeshIndices;
        if (!joinable) {
            flushBatch();   // bekleyen mesh önce (çizim sırası)
        } else {
            const int code = reserveTextureCode(textureID);
            // Doku yuvaları dolduysa mesh gönderildi: quad yeni (instance) batch'te.
            s_quadIntoMesh = s_meshBatch;
            if (s_quadIntoMesh) ++s_meshQuadRun;
            return code;
        }
    }
    if (s_quadCount >= MAX_QUADS) {
        s_stats.flushQuadFull++;
        flushBatch();
    }
    return reserveTextureCode(textureID);
}

int Renderer2D::reserveTextureCode(unsigned int textureID) {
    int slot = getTextureSlot(textureID);
    int normalSlot = s_normalMap ? getTextureSlot(s_normalMap) : -1;
    if (slot < 0 || (s_normalMap && normalSlot < 0)) {
        // Doku yuvaları doldu → flush, yeni batch'te ikisini birlikte yeniden dene
        s_stats.flushTextureFull++;
        flushBatch();
        slot = getTextureSlot(textureID);
        normalSlot = s_normalMap ? getTextureSlot(s_normalMap) : -1;
    }
    return (slot & 15) | (((normalSlot + 1) & 31) << 4) | (s_unshaded ? 512 : 0) | (s_sdf ? 1024 : 0);
}

// ═══════════════════════════════════════════════════════════════════════════
//  DRAW API
// ═══════════════════════════════════════════════════════════════════════════
void Renderer2D::pushInstance(const glm::vec3& center, const glm::vec4& axes,
    const glm::vec2& uvOffset, const glm::vec2& uvSize,
    std::uint32_t colorBL, std::uint32_t colorBR,
    std::uint32_t colorTR, std::uint32_t colorTL, int texSlot) {
    if (s_quadIntoMesh) {
        // Köşeler shader'daki quad yoluyla aynı: yerel (±0.5, ±0.5), BL BR TR TL.
        s_quadIntoMesh = false;
        static constexpr float kLocal[4][2] = { { -0.5f, -0.5f }, { 0.5f, -0.5f }, { 0.5f, 0.5f }, { -0.5f, 0.5f } };
        const std::uint32_t colors[4] = { colorBL, colorBR, colorTR, colorTL };
        const auto base = static_cast<std::uint32_t>(s_meshVertices.size());
        for (int i = 0; i < 4; ++i) {
            const float lx = kLocal[i][0], ly = kLocal[i][1];
            MeshVertex v{};
            v.position = { center.x + axes.x * lx + axes.z * ly, center.y + axes.y * lx + axes.w * ly, center.z };
            v.texCode = static_cast<float>(texSlot);
            v.uv = { uvOffset.x + uvSize.x * (lx + 0.5f), uvOffset.y + uvSize.y * (ly + 0.5f) };
            v.color = colors[i];
            s_meshVertices.push_back(v);
        }
        for (const std::uint32_t k : { 0u, 1u, 2u, 2u, 3u, 0u }) s_meshIndices.push_back(base + k);
        s_stats.quadCount++;
        return;
    }
    if (s_quadCount == 0) {
        if (GraphicsDevice* dev = RHI::device()) s_allocation = dev->allocateInstances(MAX_QUADS);
        if (s_allocation.data) s_instanceBuffer = s_allocation.data;
        s_instancePtr = s_instanceBuffer;
    }
    s_textureMask |= static_cast<std::uint16_t>(1u << (texSlot & 15));
    QuadInstance& q = *s_instancePtr++;
    q.center    = center;
    q.texIndex  = static_cast<float>(texSlot);   // doku kodu (packTexCode)
    q.axes      = axes;
    q.uvRect    = { uvOffset.x, uvOffset.y, uvSize.x, uvSize.y };
    q.colors[0] = colorBL;
    q.colors[1] = colorBR;
    q.colors[2] = colorTR;
    q.colors[3] = colorTL;
    s_quadCount++;
    s_stats.quadCount++;
}

void Renderer2D::drawMesh(const MeshVertex* vertices, size_t vertexCount,
                          const std::uint32_t* indices, size_t indexCount,
                          unsigned int textureID) {
    if (!vertices || !indices || vertexCount == 0 || indexCount < 3) return;
    if (vertexCount > RHI::kMaxMeshVertices || indexCount > RHI::kMaxMeshIndices) {
        // Sessizce kaybolan çizim yerine bir kez uyarı (aynı mesh her kare gelir).
        static bool warned = false;
        if (!warned) {
            warned = true;
            LOG_WARN("Mesh çizilmedi: " << vertexCount << " köşe / " << indexCount
                     << " indeks (sınır " << RHI::kMaxMeshVertices << " köşe). Çokgeni bölün.");
        }
        return;
    }
    if (!s_meshBatch) {
        if (s_quadCount > 0) flushBatch();   // bekleyen quad'lar önce
        s_meshBatch = true;
    }
    if (s_meshVertices.size() + vertexCount > RHI::kMaxMeshVertices ||
        s_meshIndices.size() + indexCount > RHI::kMaxMeshIndices) {
        flushBatch();
        s_meshBatch = true;
    }
    const int code = reserveTextureCode(viewAtlasOnly(textureID));
    s_meshBatch = true;   // reserveTextureCode flush ettiyse tür sıfırlanmış olabilir
    s_meshQuadRun = 0;    // ardından gelen quad'lar yine katılabilir
    const auto base = static_cast<std::uint32_t>(s_meshVertices.size());
    const float texCode = static_cast<float>(code);
    for (size_t i = 0; i < vertexCount; ++i) {
        MeshVertex v = vertices[i];
        v.texCode = texCode;
        s_meshVertices.push_back(v);
    }
    for (size_t i = 0; i < indexCount; ++i) s_meshIndices.push_back(base + indices[i]);
}

void Renderer2D::drawQuad(const glm::vec3& pos, const glm::vec2& size,
    const glm::vec4& color) {
    drawSpriteFast(pos, size, 0, color);
}

void Renderer2D::drawQuadGradient(const glm::vec3& center, const glm::vec2& size,
    const glm::vec4& cBL, const glm::vec4& cBR,
    const glm::vec4& cTR, const glm::vec4& cTL) {
    const int texSlot = reserveQuad(s_whiteTexture);   // beyaz doku → saf renk
    pushInstance(center, { size.x, 0.f, 0.f, size.y }, { 0.f, 0.f }, { 1.f, 1.f },
                 packRGBA8(cBL), packRGBA8(cBR), packRGBA8(cTR), packRGBA8(cTL),
                 texSlot);
}

// Genel yol: yerel (0,0)..(1,1) quad'ı dönüştüren tam matris (X/Y eğimi
// dahil). Ortografik izdüşüm doğrusal olduğundan quad yine merkez + iki
// eksenle tam olarak ifade edilir:
//   merkez = M·(0.5, 0.5, 0, 1),  eksenX = M·(1,0,0,0),  eksenY = M·(0,1,0,0)
void Renderer2D::drawSprite(const glm::mat4& transform,
    unsigned int textureID,
    const glm::vec4& color,
    glm::vec2 uvOffset,
    glm::vec2 uvSize) {
    resolveView(textureID, uvOffset, uvSize);
    const int texSlot = reserveQuad(textureID);
    const glm::vec4 c = transform * glm::vec4(0.5f, 0.5f, 0.f, 1.f);
    const glm::vec4 axes{ transform[0].x, transform[0].y,
                          transform[1].x, transform[1].y };
    const std::uint32_t rgba = packRGBA8(color);
    pushInstance({ c.x, c.y, c.z }, axes, uvOffset, uvSize, rgba, rgba, rgba, rgba,
                 texSlot);
}

// 2D dönüşlü yol — eksenler QuadMath ile tek sin/cos'tan hesaplanır.
void Renderer2D::drawSpriteRotated(const glm::vec3& center,
    const glm::vec2& signedSize,
    float rotationRad,
    unsigned int textureID,
    const glm::vec4& color,
    glm::vec2 uvOffset,
    glm::vec2 uvSize) {
    resolveView(textureID, uvOffset, uvSize);
    const int texSlot = reserveQuad(textureID);
    const QuadAxes a = quadAxes(signedSize, rotationRad);
    const std::uint32_t rgba = packRGBA8(color);
    pushInstance(center, { a.x.x, a.x.y, a.y.x, a.y.y }, uvOffset, uvSize,
                 rgba, rgba, rgba, rgba, texSlot);
}

void Renderer2D::drawSpriteAxes(const glm::vec3& center,
    const glm::vec2& axisX,
    const glm::vec2& axisY,
    unsigned int textureID,
    const glm::vec4& color,
    glm::vec2 uvOffset,
    glm::vec2 uvSize) {
    resolveView(textureID, uvOffset, uvSize);
    const int texSlot = reserveQuad(textureID);
    const std::uint32_t rgba = packRGBA8(color);
    pushInstance(center, { axisX.x, axisX.y, axisY.x, axisY.y }, uvOffset, uvSize,
                 rgba, rgba, rgba, rgba, texSlot);
}

// Hızlı path — dönüşsüz sprite: eksenler doğrudan boyuttur (w,0) / (0,h).
// Negatif boyut aynalar. 10K+ sprite senaryolarında en sık yol budur.
void Renderer2D::drawSpriteFast(const glm::vec3& centerPos,
    const glm::vec2& size,
    unsigned int textureID,
    const glm::vec4& color,
    glm::vec2 uvOffset,
    glm::vec2 uvSize) {
    resolveView(textureID, uvOffset, uvSize);
    const int texSlot = reserveQuad(textureID);
    const std::uint32_t rgba = packRGBA8(color);
    pushInstance(centerPos, { size.x, 0.f, 0.f, size.y }, uvOffset, uvSize,
                 rgba, rgba, rgba, rgba, texSlot);
}

std::uint64_t Renderer2D::textureViewRevision() { return s_viewRevision; }
void Renderer2D::resolveSpriteTexture(TextureHandle& texture, glm::vec2& offset, glm::vec2& size) {
    resolveView(texture, offset, size);
}

void Renderer2D::drawIndexedPacket(InstanceBufferHandle buffer,size_t count,const TextureHandle* textures,
                                    const SamplerCode* samplers,BlendMode blend) {
    auto* dev=RHI::device();if(!dev || !buffer || !count) return;
    flushBatch();
    std::array<TextureHandle,IndexedTextures::Count> slots;
    std::copy(textures,textures+slots.size(),slots.begin());
    for(auto& texture:slots) if(texture==s_feedbackTexture && s_feedbackTexture) texture=s_clearTexture;
    slots[IndexedTextures::Shadow]=s_shadowTexture?s_shadowTexture:s_whiteTexture;
    RetainedDrawDesc desc;desc.buffer=buffer;desc.count=count;desc.textures=slots.data();desc.textureCount=slots.size();
    desc.samplers=samplers;desc.blend=blend;desc.viewProjection=s_viewProjection;
    desc.lighting=s_lighting;desc.lightingRevision=s_lightingRevision;
    desc.ordinarySprite=true;
    dev->submitIndexedSprites(desc);++s_stats.drawCalls;s_stats.quadCount+=static_cast<unsigned>(count);
}

void Renderer2D::drawPacket(InstanceBufferHandle buffer, size_t count, const TextureHandle* textures,
                            const SamplerCode* samplers, BlendMode blend, std::uint16_t mask, const glm::vec4* bounds, bool spriteStream,
                            InstanceBufferHandle drawOrder) {
    GraphicsDevice* dev = RHI::device();
    if (!dev || !buffer || !count) return;
    flushBatch();
    std::array<TextureHandle, MAX_TEXTURES> slots;
    std::copy(textures, textures + MAX_TEXTURES, slots.begin());
    for (auto& texture : slots)
        if (texture == s_feedbackTexture && s_feedbackTexture) texture = s_clearTexture;
    slots[RHI::kShadowTextureSlot] = s_shadowTexture ? s_shadowTexture : s_whiteTexture;
    RetainedDrawDesc draw;
    draw.buffer = buffer; draw.count = count; draw.textureMask = mask;
    draw.ordinarySprite=spriteStream;
    draw.textures = slots.data(); draw.textureCount = MAX_TEXTURES;
    draw.samplers = samplers; draw.blend = blend; draw.viewProjection = s_viewProjection;
    draw.lighting = s_lighting; draw.lightingRevision = s_lightingRevision;
    if (drawOrder) dev->submitOrderedSprites(draw,drawOrder);
    else if (spriteStream) dev->submitSpriteBuffer(draw);
    else if (bounds && dev->supportsGpuCulling()) dev->submitCulled(draw, *bounds);
    else dev->submitRetained(draw);
    ++s_stats.drawCalls;
    s_stats.quadCount += static_cast<unsigned>(count);
}

void Renderer2D::drawRetained(InstanceBufferHandle buffer, size_t first, size_t count,
                              unsigned int textureID, SamplerCode sampler,
                              const glm::mat4& model) {
    if (buffer == kInvalidInstanceBuffer || count == 0) return;
    GraphicsDevice* dev = RHI::device();
    if (!dev) return;
    flushBatch();   // sıra: önce bu ana kadar biriken quad'lar
    std::array<TextureHandle, MAX_TEXTURES> textures;
    std::array<SamplerCode, MAX_TEXTURES>   samplers{};
    textures.fill(s_whiteTexture);
    textureID = viewAtlasOnly(textureID);
    textures[0] = textureID ? textureID : s_whiteTexture;
    textures[RHI::kShadowTextureSlot] =
        s_shadowTexture != kInvalidTexture ? s_shadowTexture : s_whiteTexture;
    samplers[0] = sampler;
    // Materyal dokuları 1..4 yuvalarına (0 = harita dokusu, 15 = gölge).
    int shaderSlots[kMaxShaderTextures] = {};
    for (int i = 0; i < s_shader.textureCount; ++i) {
        const int slot = 1 + i;
        textures[slot] = s_shader.textures[i] ? s_shader.textures[i] : s_whiteTexture;
        samplers[slot] = s_shader.samplers[i];
        shaderSlots[i] = slot;
    }
    RetainedDrawDesc draw;
    draw.textureMask    = 1;
    draw.buffer         = buffer;
    draw.first          = first;
    draw.count          = count;
    draw.textures       = textures.data();
    draw.textureCount   = MAX_TEXTURES;
    draw.samplers       = samplers.data();
    draw.blend          = s_blend;
    draw.viewProjection = s_viewProjection * model;
    draw.lighting       = drawUniforms(shaderSlots, draw.lightingRevision);
    draw.shader         = s_shader.shader;
    dev->submitRetained(draw);
    s_stats.drawCalls++;
    s_stats.quadCount += static_cast<unsigned int>(count);
}

// ═══════════════════════════════════════════════════════════════════════════
//  TEXT RENDERING
// ═══════════════════════════════════════════════════════════════════════════
void Renderer2D::drawText(const Font& font,
    const std::string& text,
    const glm::vec2& position,
    const glm::vec4& color,
    float scale) {
    font.prepare(text);   // eksik harfler atlasa, değişen atlas GPU'ya (metin başına bir kez)
    unsigned int atlas = font.getAtlasTexture();
    if (!atlas) return;
    s_sdf = font.isSdf();   // harf quad'ları mesafe alanıyla çizilir

    float cursorX = position.x;
    float baselineY = position.y - font.getAscent() * scale;

    // UTF-8: bayt değil kod noktası ilerlenir (ş, ğ, İ iki bayttır).
    uint32_t prev = 0;
    for (std::size_t i = 0; i < text.size();) {
        const uint32_t cp = Utf8::next(text, i);
        if (cp == '\n') {
            cursorX = position.x;
            baselineY -= font.getLineHeight() * scale;
            prev = 0;
            continue;
        }
        if (cp == '\t') {
            if (const GlyphInfo* space = font.getGlyph(' ')) cursorX += space->advance * 4.f * scale;
            prev = 0;
            continue;
        }

        const GlyphInfo* g = font.getGlyph(cp);
        if (!g) continue;
        cursorX += font.kerning(prev, cp) * scale;
        prev = cp;

        float glyphLeft = cursorX + g->offset.x * scale;
        float glyphTop = baselineY - g->offset.y * scale;
        float glyphBottom = glyphTop - g->size.y * scale;
        float w = g->size.x * scale;
        float h = g->size.y * scale;

        // UV flip — atlas y-down, quad y-up
        glm::vec2 uvOffset = { g->uv0.x, g->uv1.y };
        glm::vec2 uvSize = { g->uv1.x - g->uv0.x,
                              -(g->uv1.y - g->uv0.y) };

        if (w > 0.f && h > 0.f)   // boşluk gibi şekilsiz harfler çizilmez
            drawSpriteFast({glyphLeft + w * 0.5f, glyphBottom + h * 0.5f, 0.f},
                           {w, h}, atlas, color, uvOffset, uvSize);

        cursorX += g->advance * scale;
    }
    s_sdf = false;
}

void Renderer2D::drawTextScreen(const Font& font, const std::string& text,
    const glm::vec2& screenPos, const glm::vec4& color,
    float scale, float screenW, float screenH) {
    // Ayrı bir "scene" gibi davran: önce mevcut batch'i flush, sonra ortho, yeni batch
    flushBatch();

    const glm::mat4 savedVP = s_viewProjection;
    const BlendMode savedBlend = s_blend;
    const SamplerCode savedSampler = s_sampler;
    const LightingUniforms* savedLighting = s_lighting;
    const unsigned int savedNormal = s_normalMap;
    const bool savedUnshaded = s_unshaded;
    s_viewProjection = glm::ortho(0.f, screenW, 0.f, screenH, -1.f, 1.f);
    s_blend = BlendMode::Mix;
    s_sampler = 0;
    s_lighting = nullptr;   // ekran metni ışıktan etkilenmez
    s_normalMap = 0;
    s_unshaded = true;
    startBatch();

    glm::vec2 flipped = { screenPos.x, screenH - screenPos.y };
    drawText(font, text, flipped, color, scale);

    flushBatch();
    s_viewProjection = savedVP;
    s_blend = savedBlend;
    s_sampler = savedSampler;
    s_lighting = savedLighting;
    s_normalMap = savedNormal;
    s_unshaded = savedUnshaded;
    startBatch();  // ana batch'i yeniden başlat (çağıran endScene'e kadar yazmaya devam edebilir)
}

// ═══════════════════════════════════════════════════════════════════════════
//  TEXTURE LOADING
// ═══════════════════════════════════════════════════════════════════════════
namespace {
// Dosyayı (paketten ya da diskten) çözer; satırlar GL düzeninde (alt satır
// önce). Başarısızsa nullptr ve günlüğe neden yazılır; stbi_image_free ile bırakılır.
unsigned char* decodeImage(const std::string& path, int& w, int& h, int& ch) {
    stbi_set_flip_vertically_on_load_thread(true);
    std::string bytes;
    if (!VirtualFS::readFile(path, bytes)) {
        LOG_ERROR("Texture load failed: " << path << " (can't fopen)");
        return nullptr;
    }
    unsigned char* data = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(bytes.data()),
                                                static_cast<int>(bytes.size()), &w, &h, &ch, 0);
    if (!data) {
        const char* reason = stbi_failure_reason();
        LOG_ERROR("Texture load failed: " << path
                  << (reason ? std::string(" (") + reason + ")" : std::string{}));
        return nullptr;
    }
    if (ch < 1 || ch > 4) {
        LOG_ERROR("Texture has unsupported channel count " << ch << ": " << path);
        stbi_image_free(data);
        return nullptr;
    }
    return data;
}

TextureDesc fileTextureDesc(const unsigned char* data, int w, int h, int ch, const std::string& path,
                            TextureFilter filter, bool mipmaps) {
    TextureDesc desc;
    desc.pixels    = data;
    desc.width     = w;
    desc.height    = h;
    desc.channels  = ch;
    desc.filter    = filter;
    desc.generateMipmaps = mipmaps;
    desc.debugName = path;
    return desc;
}
} // namespace

unsigned int Renderer2D::loadTexture(const std::string& path, TextureFilter filter, bool mipmaps) {
    GraphicsDevice* dev = RHI::device();
    if (!dev) {
        LOG_ERROR("Doku yüklenemedi (cihaz yok): " << path);
        return kInvalidTexture;
    }
    int w = 0, h = 0, ch = 0;
    // Dışa aktarılan oyunda doku paketten (game.pak), aksi halde diskten.
    unsigned char* data = decodeImage(path, w, h, ch);
    // 0 açık bir başarısızlık değeridir. Ortak white texture'ı döndürmek,
    // AssetManager'ın onu bu dosyanın sahibi sanıp silmesine yol açıyordu.
    if (!data) return kInvalidTexture;

    const TextureHandle id = dev->createTexture(fileTextureDesc(data, w, h, ch, path, filter, mipmaps));
    stbi_image_free(data);

    if (id == kInvalidTexture) {
        LOG_ERROR("GPU dokusu ayrılamadı: " << path);
        return kInvalidTexture;
    }
    LOG_INFO("Texture loaded: " << path << " (" << w << "x" << h << ")");
    return id;
}

unsigned char* Renderer2D::decodeImageFile(const std::string& path, int& w, int& h, int& ch) {
    return decodeImage(path, w, h, ch);
}

void Renderer2D::freeDecodedImage(unsigned char* pixels) {
    if (pixels) stbi_image_free(pixels);
}

unsigned int Renderer2D::createTextureFromImage(const unsigned char* pixels, int w, int h, int ch,
                                                const std::string& path, TextureFilter filter, bool mipmaps) {
    GraphicsDevice* dev = RHI::device();
    if (!dev || !pixels) return kInvalidTexture;
    const TextureHandle id = dev->createTexture(fileTextureDesc(pixels, w, h, ch, path, filter, mipmaps));
    if (id == kInvalidTexture) LOG_ERROR("GPU dokusu ayrılamadı: " << path);
    else LOG_INFO("Texture loaded (async): " << path << " (" << w << "x" << h << ")");
    return id;
}

bool Renderer2D::reloadTexture(unsigned int textureID, const std::string& path, TextureFilter filter,
                               bool mipmaps) {
    GraphicsDevice* dev = RHI::device();
    if (!dev || textureID == kInvalidTexture || textureID == s_whiteTexture) return false;
    int w = 0, h = 0, ch = 0;
    unsigned char* data = decodeImage(path, w, h, ch);
    if (!data) return false;   // bozuk dosya: eski resim kalır
    // Bekleyen batch eski içerikle çizilsin (GL'de içerik hemen değişir).
    for (size_t i = 1; i < s_textureSlotCount; ++i)
        if (s_textureSlots[i] == textureID) { flushBatch(); break; }
    const bool ok = dev->replaceTexture(textureID, fileTextureDesc(data, w, h, ch, path, filter, mipmaps));
    stbi_image_free(data);
    if (ok) LOG_INFO("Texture reloaded: " << path << " (" << w << "x" << h << ")");
    return ok;
}

unsigned int Renderer2D::createTexture(const void* pixels, int width, int height,
                                       int channels, TextureFilter filter) {
    GraphicsDevice* dev = RHI::device();
    if (!dev || !pixels || width <= 0 || height <= 0) return kInvalidTexture;
    TextureDesc desc;
    desc.pixels    = pixels;
    desc.width     = width;
    desc.height    = height;
    desc.channels  = channels;
    desc.filter    = filter;
    desc.generateMipmaps = (filter == TextureFilter::LinearMipmap);
    return dev->createTexture(desc);
}

unsigned int Renderer2D::createTextureView(unsigned int atlas, const glm::vec4& region, int w, int h) {
    ++s_viewRevision;
    s_lastViewInTex = 0;
    s_lastViewResult = nullptr;
    // Tanıtıcı benzersiz olsun diye 1×1'lik yer tutucu bir doku ayrılır; çizimde atlas kullanılır.
    const unsigned char white[4] = { 255, 255, 255, 255 };
    const unsigned int id = createTexture(white, 1, 1, 4, TextureFilter::Nearest);
    if (id == kInvalidTexture) return kInvalidTexture;
    s_views[id] = TextureView{ atlas, region, w, h };
    return id;
}

bool Renderer2D::textureView(unsigned int id, unsigned int& atlas, glm::vec4& region, int& w, int& h) {
    const auto it = s_views.find(id);
    if (it == s_views.end()) return false;
    atlas = it->second.atlas;
    region = it->second.region;
    w = it->second.w;
    h = it->second.h;
    return true;
}

void Renderer2D::destroyTexture(unsigned int textureID) {
    if (textureID == kInvalidTexture || textureID == s_whiteTexture) return;
    ++s_viewRevision;
    s_lastViewInTex = 0;
    s_lastViewResult = nullptr;
    s_views.erase(textureID);
    // Dokuyu kullanan, henüz çizilmemiş batch önce çizilir: yoksa silinen
    // (GL'de hemen yeniden verilebilen) ada bakan bir yuva kalırdı.
    for (size_t i = 1; i < s_textureSlotCount; ++i)
        if (s_textureSlots[i] == textureID) { flushBatch(); break; }
    if (GraphicsDevice* dev = RHI::device()) dev->destroyTexture(textureID);
}

bool Renderer2D::getViewBounds(glm::vec4& out) {
    if (!s_hasViewBounds) return false;
    out = s_viewBounds;
    return true;
}

bool Renderer2D::isQuadVisible(const glm::vec2& center, const glm::vec2& size) {
    if (!s_hasViewBounds) return true;
    const glm::vec2 half = glm::abs(size) * 0.5f;
    return center.x + half.x >= s_viewBounds.x &&
           center.x - half.x <= s_viewBounds.z &&
           center.y + half.y >= s_viewBounds.y &&
           center.y - half.y <= s_viewBounds.w;
}

Renderer2D::Stats Renderer2D::getStats() { return s_stats; }
void Renderer2D::resetStats() { s_stats = {}; }

// ── Durum erişimcileri (B9a: statik veri yalnız bu dosyada) ──
BlendMode Renderer2D::getBlendMode() { return s_blend; }
void Renderer2D::setSampler(SamplerCode code) { s_sampler = code; }
SamplerCode Renderer2D::getSampler() { return s_sampler; }
void Renderer2D::setNormalMap(unsigned int textureID) { s_normalMap = textureID; }
void Renderer2D::setUnshaded(bool unshaded) { s_unshaded = unshaded; }
ShaderHandle Renderer2D::getShader() { return s_shader.shader; }
void Renderer2D::setShaderTime(float seconds) { s_shaderTime = seconds; }
float Renderer2D::getShaderTime() { return s_shaderTime; }
void Renderer2D::addSceneCpuTime(float ms) { s_stats.sceneCpuMs += ms; }
unsigned int Renderer2D::getWhiteTextureID() { return s_whiteTexture; }

void Renderer2D::setFeedbackGuard(unsigned int texture) {
    if (texture == s_feedbackTexture) return;
    flushBatch();                 // bekleyenler eski hedefe aittir
    s_feedbackTexture = texture;
    startBatch();                 // materyal dokuları korumayla yeniden yerleşir
}
bool Renderer2D::isInitialized() { return s_initialized; }
