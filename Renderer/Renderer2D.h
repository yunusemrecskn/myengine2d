#pragma once
#include "Core/Export.h"
#include <glm/glm.hpp>
#include <string>
#include <array>
#include <cstdint>
#include <vector>
#include "Renderer/RHI/RHITypes.h"

class Font;

// ══════════════════════════════════════════════════════════════════════════════
//  Renderer2D — Batch Renderer
//
//  Eski immediate-mode (her sprite = 1 draw call) yerine batch mimarisi:
//  • Tek büyük buffer'a binlerce quad yazılır — quad başına TEK instance
//    (64 bayt, bkz. QuadInstance); köşeleri vertex shader üretir
//  • 16'ya kadar farklı texture aynı batch'te kullanılabilir (multi-sampler)
//  • beginScene ↔ endScene arası sprite'lar toplanır, endScene'de flush olur
//  • Batch dolunca (MAX_QUADS veya 16 texture) otomatik flush → yeni batch
//
//  Draw call sayısı 10000'den birkaç taneye düşer → 10x-50x performans artışı.
//
//  v3.7: Sınıf artık doğrudan OpenGL çağırmaz. Batch'leme (vertex yazma, doku
//  slot yönetimi, culling) CPU tarafında burada kalır; GPU işini aktif
//  GraphicsDevice yapar. Aynı kod OpenGL, Metal ve Vulkan üzerinde çalışır.
// ══════════════════════════════════════════════════════════════════════════════

class MYENGINE_API Renderer2D {
public:
    static constexpr size_t MAX_QUADS = RHI::kMaxQuadsPerBatch;
    static constexpr size_t MAX_TEXTURES = RHI::kMaxBatchTextures;
    // Kullanıcı dokularına açık yuvalar: sonuncusu (15) gölge haritasınındır.
    static constexpr size_t MAX_USER_TEXTURES = RHI::kShadowTextureSlot;

    static void init();
    static void shutdown();

    // ── Frame / sahne yönetimi ──────────────────────────────────────────
    static void beginScene(const glm::mat4& viewProjection);
    static void endScene();     // Batch'i flush eder (tek draw call)
    // Bekleyen batch'i hemen gönderir (sahne sürer). Hedef değiştirmeden önce
    // (ör. ekran kopyası) çizim sırasını korumak için.
    static void flush() { flushBatch(); }
    static void clear(float r = 0.1f, float g = 0.1f, float b = 0.15f, float a = 1.f);

    // ── Çizim durumu (beginScene'de varsayılana döner) ──────────────────
    // Karışım modu değişince bekleyen batch gönderilir (farklı pipeline).
    // Aynı moddaki ardışık çizimler tek batch'te kalır.
    static void      setBlendMode(BlendMode mode);
    static BlendMode getBlendMode() { return s_blend; }
    // Sonraki dokulu çizimlerin örnekleme kodu (filtre + kenar davranışı).
    // Batch bölmez: doku yuvası (doku, kod) çiftine göre ayrılır.
    static void        setSampler(SamplerCode code) { s_sampler = code; }
    static SamplerCode getSampler() { return s_sampler; }

    // ── 2D aydınlatma ───────────────────────────────────────────────────
    // lighting != nullptr → sonraki çizimler ışıklarla gölgelenir (bkz.
    // RHITypes.h, LightingUniforms). İşaretçi endScene'e kadar geçerli
    // kalmalıdır. shadowTexture: kutupsal gölge haritası (0 → beyaz).
    // Değişince bekleyen batch gönderilir.
    static void setLighting(const LightingUniforms* lighting, unsigned int shadowTexture);
    // Sonraki dokulu çizimlerin normal map'i (0 = yok). Batch bölmez.
    static void setNormalMap(unsigned int textureID) { s_normalMap = textureID; }
    // Sonraki çizimler ışıktan etkilenmesin (arayüz, ateş, efekt). Batch bölmez.
    static void setUnshaded(bool unshaded) { s_unshaded = unshaded; }

    // ── Kullanıcı shader'ı (materyal) ───────────────────────────────────
    // Sonraki çizimlerin fragment aşaması (Renderer/ShaderCompiler.h). params
    // LightingUniforms::user düzenindedir; doku parametrelerinin x bileşenini
    // (batch'teki doku yuvası) Renderer2D doldurur. Durum (shader, parametre,
    // doku) değişince bekleyen batch gönderilir; aynı materyalli ardışık
    // çizimler tek batch'te kalır.
    static constexpr int kMaxShaderTextures = 4;
    struct ShaderState {
        ShaderHandle  shader = kDefaultShader;
        glm::vec4     params[RHI::kMaxShaderParams]{};
        TextureHandle textures[kMaxShaderTextures]{};
        SamplerCode   samplers[kMaxShaderTextures]{};
        std::uint8_t  textureParams[kMaxShaderTextures]{};   // doku → params yuvası
        std::uint8_t  textureCount = 0;
    };
    // nullptr → varsayılan shader.
    static void setShader(const ShaderState* state);
    static ShaderHandle getShader() { return s_shader.shader; }
    // Kullanıcı shader'larının TIME değeri (saniye).
    static void  setShaderTime(float seconds) { s_shaderTime = seconds; }
    static float getShaderTime() { return s_shaderTime; }

    // ── Çizim komutları (batch'e ekler) ─────────────────────────────────
    static void drawQuad(const glm::vec3& position,
        const glm::vec2& size,
        const glm::vec4& color = { 1,1,1,1 });

    // Köşe-renkli quad (gradient). 4 köşe rengi: sol-alt, sağ-alt, sağ-üst, sol-üst.
    // Editör viewport'unun gradient arka planı bunu kullanır.
    static void drawQuadGradient(const glm::vec3& center, const glm::vec2& size,
        const glm::vec4& cBL, const glm::vec4& cBR,
        const glm::vec4& cTR, const glm::vec4& cTL);

    // Hızlı path — rotation yoksa doğrudan pozisyon+boyutla vertex yazar.
    // Matris çarpımı yapmaz, ~3-4x daha hızlıdır.
    static void drawSpriteFast(const glm::vec3& centerPos,
        const glm::vec2& size,
        unsigned int     textureID,
        const glm::vec4& color = { 1,1,1,1 },
        const glm::vec2& uvOffset = { 0,0 },
        const glm::vec2& uvSize = { 1,1 });

    // 2D dönüşlü/ölçekli sprite — matris kurmadan, tek sin/cos ile köşe hesabı.
    // signedSize ölçeği içerir; negatif bileşen aynalar (matris yoluyla aynı).
    // Yalnız Z dönüşü olan her sprite için drawSprite(mat4) yerine bu kullanılır.
    static void drawSpriteRotated(const glm::vec3& center,
        const glm::vec2& signedSize,
        float            rotationRad,
        unsigned int     textureID,
        const glm::vec4& color = { 1,1,1,1 },
        const glm::vec2& uvOffset = { 0,0 },
        const glm::vec2& uvSize = { 1,1 });

    // Genel 2D afin sprite: yerel X ve Y eksenleri (boyut, dönüş, ölçek ve
    // eğilme dahil) doğrudan verilir. Sahne ağacındaki çocuklar böyle çizilir.
    static void drawSpriteAxes(const glm::vec3& center,
        const glm::vec2& axisX,
        const glm::vec2& axisY,
        unsigned int     textureID,
        const glm::vec4& color = { 1,1,1,1 },
        const glm::vec2& uvOffset = { 0,0 },
        const glm::vec2& uvSize = { 1,1 });

    // Tam transform matrisi ile sprite (X/Y eğimi dahil genel durum)
    static void drawSprite(const glm::mat4& transform,
        unsigned int     textureID,
        const glm::vec4& color = { 1,1,1,1 },
        const glm::vec2& uvOffset = { 0,0 },
        const glm::vec2& uvSize = { 1,1 });

    // Kalıcı (GPU'da duran) instance tamponundaki [first, first+count) quad'ları
    // çizer — tilemap parçaları gibi her kare yeniden üretilmeyen geometri.
    // Bekleyen batch önce gönderilir (çizim sırası korunur). Instance'ların
    // texIndex'i 0 olmalıdır (tek doku yuvası); model, VP'ye eklenen dönüşümdür.
    static void drawRetained(InstanceBufferHandle buffer, size_t first, size_t count,
                             unsigned int textureID, SamplerCode sampler,
                             const glm::mat4& model);

    // Üçgen listesi (dünya uzayı): Polygon2D, Line2D. Köşelerin texCode alanı
    // doku + normal map + unshaded durumuna göre doldurulur; indeksler 3'erli.
    // Ardışık mesh'ler aynı batch'te birleşir; quad'a geçişte gönderilir
    // (çizim sırası korunur).
    static void drawMesh(const MeshVertex* vertices, size_t vertexCount,
                         const std::uint32_t* indices, size_t indexCount,
                         unsigned int textureID);

    // ── Text ────────────────────────────────────────────────────────────
    static void drawText(const Font& font,
        const std::string& text,
        const glm::vec2& position,
        const glm::vec4& color = { 1,1,1,1 },
        float scale = 1.f);

    static void drawTextScreen(const Font& font,
        const std::string& text,
        const glm::vec2& screenPos,
        const glm::vec4& color = { 1,1,1,1 },
        float scale = 1.f,
        float screenW = 1280.f,
        float screenH = 720.f);

    // ── Texture yükleme ─────────────────────────────────────────────────
    static unsigned int loadTexture(const std::string& path);
    // Dosyayı yeniden okuyup aynı tanıtıcının içeriğini değiştirir (boyutu
    // farklı olabilir). Okunamazsa eski resim kalır ve false döner.
    static bool reloadTexture(unsigned int textureID, const std::string& path);

    // Ham piksel verisinden doku oluşturur (Font atlası, prosedürel dokular).
    static unsigned int createTexture(const void* pixels, int width, int height,
                                      int channels,
                                      TextureFilter filter = TextureFilter::LinearMipmap);
    static void         destroyTexture(unsigned int textureID);

    // Geçerli sahne VP'sinden hesaplanan görünür dünya dikdörtgenine göre
    // eksen hizalı bir quad görünür mü? Parçacık gibi yüksek adetli çağıranlar
    // batch'e vertex yazmadan önce ucuz bir CPU culling yapabilir.
    static bool isQuadVisible(const glm::vec2& center, const glm::vec2& size);

    // beginScene'de ters VP'den hesaplanan görünür dünya dikdörtgeni
    // { minX, minY, maxX, maxY }. VP dejenereyse false döner (culling yapılmamalı).
    static bool getViewBounds(glm::vec4& out);

    // ── İstatistikler ────────────────────────────────────────────────────
    struct Stats {
        unsigned int drawCalls = 0;
        unsigned int quadCount = 0;
        // Batch'in neden bölündüğü: quad kapasitesi mi, 16 doku yuvası mı?
        // (endScene / ekran metni gibi açık flush'lar sayılmaz.)
        unsigned int flushQuadFull    = 0;
        unsigned int flushTextureFull = 0;
        // Karışım modu değişimi yüzünden gönderilen batch'ler.
        unsigned int flushStateChange = 0;
        // SceneRenderer::render'da geçen CPU süresi (culling + vertex üretimi
        // + GPU'ya gönderim). Bir karede birden çok sahne çizimi toplanır.
        float        sceneCpuMs = 0.f;
    };
    static Stats getStats();
    static void  resetStats();
    static void  addSceneCpuTime(float ms) { s_stats.sceneCpuMs += ms; }

    // Editör/araçlar: slot-0 beyaz doku (dokusuz renkli quad çizimi için)
    static unsigned int getWhiteTextureID() { return s_whiteTexture; }

    // Renderer başlatıldı mı? (Headless testler cihazsız çalışır.)
    static bool isInitialized() { return s_initialized; }

private:
    static void startBatch();
    static void flushBatch();
    static int  getTextureSlot(unsigned int textureID); // -1 dönerse batch dolu
    static int  getTextureSlot(unsigned int textureID, SamplerCode sampler);
    // Materyalin dokularını bu batch'te yuvalara yerleştirir (batch başında).
    static void reserveShaderTextures();
    // Çizimin uniform bloğu: varsayılan shader'da ışık bloğu; kullanıcı
    // shader'ında ışık + TIME + parametreler (texSlots: doku parametrelerinin
    // batch yuvaları).
    static const LightingUniforms* drawUniforms(const int* texSlots, std::uint64_t& revision);
    // Bir quad için yer ayırır: gerekirse flush eder. Dönen değer doku kodudur
    // (yuva + normal map yuvası + unshaded; RHITypes.h, packTexCode).
    static int  reserveQuad(unsigned int textureID);
    // Doku (+ normal map) yuvalarını ayırır; sığmazsa flush edip yeniden dener.
    static int  reserveTextureCode(unsigned int textureID);
    // Ayrılmış yere instance yazar. Düz renkli quad'da dört köşe aynı renktir.
    static void pushInstance(const glm::vec3& center, const glm::vec4& axes,
                             const glm::vec2& uvOffset, const glm::vec2& uvSize,
                             std::uint32_t colorBL, std::uint32_t colorBR,
                             std::uint32_t colorTR, std::uint32_t colorTL,
                             int texSlot);

    static TextureHandle s_whiteTexture;
    static bool          s_initialized;

    // Batch state — instance düzeni RHI ile paylaşılır (Renderer/RHI/RHITypes.h)
    static QuadInstance* s_instanceBuffer;  // CPU buffer, flush'ta GPU'ya yüklenir
    static QuadInstance* s_instancePtr;     // Yazma cursor'u
    static size_t      s_quadCount;
    // Bekleyen batch'in türü: quad'lar ya da mesh (ikisi aynı anda bekleyemez).
    static bool        s_meshBatch;
    static std::vector<MeshVertex>    s_meshVertices;
    static std::vector<std::uint32_t> s_meshIndices;

    static std::array<TextureHandle, MAX_TEXTURES> s_textureSlots; // 0'ıncı = white
    static std::array<SamplerCode, MAX_TEXTURES>   s_slotSamplers; // yuvanın örnekleme kodu
    static size_t      s_textureSlotCount;
    // Son istenen doku ve yuvası — art arda aynı doku (tilemap, parçacık,
    // yazı) en yaygın durumdur; doğrusal yuva taramasını atlar.
    static TextureHandle s_lastSlotTexture;
    static SamplerCode   s_lastSlotSampler;
    static int           s_lastSlot;

    static BlendMode   s_blend;
    static SamplerCode s_sampler;
    static unsigned int s_normalMap;
    static bool         s_unshaded;
    static bool         s_sdf;          // drawText: mesafe alanlı font atlası
    static const LightingUniforms* s_lighting;
    static std::uint64_t s_lightingRevision;
    // Bütün uniform blok revizyonları tek sayaçtan: backend önbelleği
    // (revizyon → içerik) ışık ve materyal bloklarını karıştırmaz.
    static std::uint64_t s_revisionCounter;
    static ShaderState   s_shader;
    static int           s_shaderTexSlots[kMaxShaderTextures];
    static float         s_shaderTime;
    static glm::vec4     s_screen;          // beginScene'deki hedef: boyut, 1/boyut
    static LightingUniforms s_shaderBlock;
    static LightingUniforms s_lastShaderBlock;
    static std::uint64_t s_shaderBlockRevision;
    static TextureHandle s_shadowTexture;

    static glm::mat4 s_viewProjection;
    static glm::vec4 s_viewBounds; // minX, minY, maxX, maxY
    static bool      s_hasViewBounds;
    static Stats     s_stats;
};
