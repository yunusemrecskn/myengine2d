#pragma once
#include "RHI/GraphicsDevice.h"
#include "RHI/ResourceSlots.h"
#include "RHI/SpriteStreams.h"
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

typedef void* SDL_GLContext;

// ══════════════════════════════════════════════════════════════════════════════
//  GLDevice — OpenGL 3.3 Core (macOS'ta 4.1 Core) backend'i
//
//  Motorun ilk günden beri kullandığı yol. Batch instance düzeni ve shader'ı
//  Metal/Vulkan backend'leriyle bire bir aynı sonucu üretir.
//
//  Gönderim maliyeti:
//   • Instance verisi halka (ring) VBO'ya yazılır; GPU'nun henüz okuyor
//     olabileceği bölgeye asla yazılmaz, orphan yalnız halka başa sarınca.
//   • Doku/program/VAO/VP durumu önbelleklenir; değişmeyen bağlama atlanır.
//     Başka GL kodunun bu durumu değiştirebildiği her noktada önbellek
//     geçersiz kılınır (invalidateStateCache).
// ══════════════════════════════════════════════════════════════════════════════
class GLDevice final : public GraphicsDevice {
public:
    ~GLDevice() override;

    RenderBackend backend() const override { return RenderBackend::OpenGL; }
    const char*   deviceName() const override { return m_deviceName.c_str(); }
    const char* presentationMode() const override;
    std::uint32_t maxTextureDimension() const override { return m_maxTextureDimension; }
    std::uint32_t maxTargetDimension() const override { return m_maxTargetDimension; }

    bool init(SDL_Window* window, bool vsync) override;
    void shutdown() override;
    void onResize(int drawableWidth, int drawableHeight) override;

    bool beginFrame(bool present = true) override;
    bool waitIdle() override;
    void endFrame() override;
    bool isFrameActive() const override {return m_frameActive;}

    void bindRenderTarget(RenderTargetHandle target) override;
    void clear(float r, float g, float b, float a) override;
    void setViewport(int x, int y, int width, int height) override;
    void setScissor(int x, int y, int width, int height) override;
    void clearScissor() override;

    TextureHandle createTexture(const TextureDesc& desc) override;

    bool          replaceTexture(TextureHandle texture, const TextureDesc& desc) override;
    void          destroyTexture(TextureHandle texture) override;
    void          updateTexture(TextureHandle texture, const void* rgbaPixels) override;
    bool          getTextureSize(TextureHandle texture, int& w, int& h) const override;

    RenderTargetHandle createRenderTarget(int width, int height,
                                          RenderTargetFormat format) override;
    RenderTargetHandle currentRenderTarget() const override { return m_currentTarget; }
    bool targetSize(RenderTargetHandle target, int& width, int& height) const override;
    void               destroyRenderTarget(RenderTargetHandle target) override;
    TextureHandle      renderTargetTexture(RenderTargetHandle target) const override;
    bool               readRenderTarget(RenderTargetHandle target,
                                        std::vector<unsigned char>& outRGBA,
                                        int& outWidth, int& outHeight) override;
    RHI::ReadbackCapabilities asyncReadbackCapabilities() const override;
    RHI::ReadbackRequestResult enqueueReadback(RenderTargetHandle target,std::uint64_t maxBytes) override;
    RHI::ReadbackPollResult pollReadback(RHI::ReadbackHandle handle,RHI::ReadbackData& output) override;
    bool cancelReadback(RHI::ReadbackHandle handle) override;
    void collectReadbacks() override;
    RHI::ReadbackStats readbackStats() const override {return m_readbacks.stats();}
    void               requestBackbufferCapture() override { m_captureRequested = true; }
    float              lastGpuFrameMs() const override { return m_gpuFrameMs; }
    bool               fetchCapture(std::vector<unsigned char>& outRGBA,
                                    int& outWidth, int& outHeight) override;

    void submitBatch(const BatchDrawDesc& desc) override;
    void submitMesh(const MeshDrawDesc& desc) override;

    InstanceBufferHandle createInstanceBuffer(const QuadInstance* data, size_t count) override;
    void updateInstanceBuffer(InstanceBufferHandle buffer, const QuadInstance* data,
                              size_t count) override;
    void destroyInstanceBuffer(InstanceBufferHandle buffer) override;
    void submitRetained(const RetainedDrawDesc& desc) override;
    bool supportsSpriteStreams() const override { return true; }
    InstanceBufferHandle createSpriteBuffer(const SpriteStreamUpdate& update) override;
    void updateSpriteBuffer(InstanceBufferHandle buffer, const SpriteStreamUpdate& update) override;
    void destroySpriteBuffer(InstanceBufferHandle buffer) override;
    void submitSpriteBuffer(const RetainedDrawDesc& desc) override;
    ShaderHandle createShader(const ShaderDesc& desc, std::string& error) override;
    void         destroyShader(ShaderHandle shader) override;
    void drawFullscreen(const FullscreenDesc& desc) override;

    NativeDeviceInfo nativeInfo() const override;
    bool          beginNativePass(NativePass& out) override;
    void          nativeStateChanged() override {
        invalidateStateCache();
        for(auto& sprite:m_sprites) sprite.attributeFirst=~size_t(0);
    }
    bool          nativeTexture(TextureHandle texture, NativeTexture& out) const override;

private:
    // Batch programları: instanced quad ve üçgen listesi (mesh) aynı fragment
    // shader'ını paylaşır. Uniform değerleri program durumudur; önbellek de
    // program başınadır.
    struct ProgramState {
        unsigned int  id = 0;
        int           vpLocation = -1;
        int           lightingLocation = -1;
        mutable bool  vpValid = false;
        glm::mat4     lastVP{1.f};
        mutable bool  lightingValid = false;
        std::uint64_t lightingKey = 0;
        // Işık bloğundan yüklenen vec4 sayısı: varsayılan program yalnız ışık
        // kısmını, kullanıcı shader'ı bloğun tamamını (TIME + parametreler) okur.
        int           lightingVec4s = 2 + 3 * static_cast<int>(RHI::kMaxLights);
    };
    // Kullanıcı shader'ı: aynı fragment iki köşe aşamasıyla (quad, mesh) bağlanır.
    struct CustomShader {
        ProgramState quad;
        ProgramState mesh;
    };
    struct RenderTarget {
        unsigned int fbo      = 0;
        unsigned int colorTex = 0;
        TextureHandle colorHandle = 0;
        unsigned int depthRbo = 0;
        int          width    = 0;
        int          height   = 0;
        RenderTargetFormat format=RenderTargetFormat::RGBA8;
    };

    void createBatchResources();
    void destroyBatchResources();
    // Instance attribute işaretçilerini halkadaki bölgenin başına yönlendirir
    // (macOS GL 4.1'de base-instance yok; ofset işaretçiye gömülür).
    void pointInstanceAttributes(size_t byteOffset);
    // Önbelleklenen GL durumunu "bilinmiyor" yapar; sonraki batch her şeyi
    // yeniden bağlar. const: getTextureSize gibi const yollardan da çağrılır.
    void invalidateStateCache() const;
    // Örnekleme kodu (≠ 0) için sampler nesnesi.
    unsigned int samplerFor(TextureHandle texture, SamplerCode code);
    // Doku/sampler/karışım/program/VP durumunu kurar (batch ve kalıcı çizim ortak).
    void bindDrawState(ProgramState& program, const TextureHandle* textures,
                       size_t textureCount, const SamplerCode* samplers, BlendMode blend,
                       const glm::mat4& viewProjection,
                       const LightingUniforms* lighting, std::uint64_t revision);
    void initProgram(ProgramState& program, const char* vertexSrc);
    // Çizimin programı: kullanıcı shader'ı varsa onunki (yoksa varsayılan).
    ProgramState& programFor(ShaderHandle shader, bool mesh);

    SDL_Window*   m_window    = nullptr;
    SDL_GLContext m_glContext = nullptr;
    bool m_frameActive=false;
    std::string   m_deviceName = "OpenGL";

    ProgramState m_quadProgram;
    ProgramState m_meshProgram;
    // handle = index + 1; boş yuva = nullptr.
    std::vector<std::unique_ptr<CustomShader>> m_shaders;

    // Batch kaynakları
    unsigned int m_vao      = 0;
    unsigned int m_vbo      = 0;
    unsigned int m_ibo      = 0;
    unsigned int m_fallbackTexture = 0;   // kullanılmayan sampler unit'leri için
    // Mesh kaynakları (her çizimde yeniden doldurulan akış tamponları)
    unsigned int m_meshVao  = 0;
    unsigned int m_meshVbo  = 0;
    unsigned int m_meshIbo  = 0;

    // Tam ekran (post-processing) programı; köşe tamponu yok (boş VAO).
    unsigned int m_postProgram = 0;
    unsigned int m_postVao     = 0;
    int          m_postParamsLoc = -1;
    int          m_postPassLoc   = -1;
    int          m_postFlipLoc   = -1;
    size_t       m_maxQuadsPerBatch = 0;

    // Halka instance buffer'ı: kapasite = kRingBatches × batch başına azami bayt.
    static constexpr size_t kRingBatches = 4;
    size_t       m_ringCapacity = 0;
    size_t       m_ringOffset   = 0;

    // Durum önbelleği (kUnknownGL = bilinmiyor → mutlaka bağla)
    static constexpr unsigned int kUnknownGL = 0xFFFFFFFFu;
    mutable unsigned int m_boundTex[RHI::kMaxBatchTextures] = {};
    mutable unsigned int m_boundProgram = kUnknownGL;
    mutable bool         m_vaoBound     = false;   // m_vao (instanced quad) bağlı mı
    mutable unsigned int m_boundSampler[RHI::kMaxBatchTextures] = {};
    mutable bool         m_blendValid   = false;
    BlendMode            m_blend        = BlendMode::Mix;

    // Dokunun oluşturulurkenki filtresi ve mipmap'i (örnekleme kodu çözümü için).
    struct TextureInfo {
        TextureFilter filter = TextureFilter::LinearMipmap;
        bool          mips   = false;
    };
    std::unordered_map<unsigned int, TextureInfo> m_textureInfo;
    // GL adına boyut, içerik, filtre ve mipmap'i (yeniden) yazar.
    bool specifyTexture(unsigned int id, const TextureDesc& desc);
    unsigned int textureName(TextureHandle handle) const {
        const auto name=m_textureSlots.index(handle);
        return name==RHI::ResourceSlots::invalid ? 0u : static_cast<unsigned int>(name);
    }
    // Sampler nesneleri: (filtre 3 × kenar 3 × mipmap 2); 0 = henüz yok.
    static constexpr size_t kSamplerSlots = 18;
    unsigned int m_samplers[kSamplerSlots] = {};

    // Kalıcı instance tamponları: handle = index + 1; 0 = boş yuva.
    struct RetainedBuffer {
        unsigned int vbo   = 0;
        size_t       count = 0;
    };
    std::vector<RetainedBuffer> m_retained;
    RHI::ResourceSlots m_retainedSlots,m_spriteSlots,m_targetSlots,m_shaderSlots,m_textureSlots;
    struct SpriteBuffer {
        struct Version {unsigned int name=0;size_t capacity=0;std::uint64_t revision=0,lastUse=0;};
        struct Stream {std::vector<Version> versions;size_t current=0;bool versioned=false;};
        unsigned int transforms=0, appearances=0, vao=0;
        size_t count=0, attributeFirst=~size_t(0);
        SpriteStreamHistory history;
        Stream transformVersions,appearanceVersions;
    };
    std::vector<SpriteBuffer> m_sprites;
    void collectStreamFences();
    std::deque<std::pair<void*,std::uint64_t>> m_streamFences;
    std::uint64_t m_streamCompleted=0;
    bool m_streamingDrawn=false;

    // handle = index + 1  (0 = varsayılan framebuffer)
    std::vector<RenderTarget> m_targets;
    RenderTargetHandle        m_currentTarget = kDefaultRenderTarget;
    int m_drawableWidth  = 0;
    std::uint32_t m_maxTextureDimension=0,m_maxTargetDimension=0;
    int m_drawableHeight = 0;

    // Ekran görüntüsü
    bool m_captureRequested = false;
    std::vector<unsigned char> m_captureData;
    int  m_captureWidth = 0, m_captureHeight = 0;
    struct AsyncReadback {unsigned int buffer=0;void* fence=nullptr;};
    RHI::ReadbackQueue<AsyncReadback> m_readbacks;
    void releaseReadback(AsyncReadback& job);
    RHI::ReadbackState readbackState(const AsyncReadback& job);

    // GPU kare süresi (C2.9): GL_TIME_ELAPSED sorgu halkası; sonuç hazır
    // olunca okunur, hiç beklenmez (değer birkaç kare geriden gelir).
    void collectTimers();
    static constexpr int kTimerQueries = 4;
    unsigned int m_timerQueries[kTimerQueries] = {};
    bool  m_timerPending[kTimerQueries] = {};
    std::uint64_t m_timerSerial[kTimerQueries] = {};
    int   m_timerIndex = 0;
    bool  m_timerActive = false;
    bool  m_timersSupported = false;
    float m_gpuFrameMs = -1.f;
};
