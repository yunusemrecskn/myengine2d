#pragma once
#include "RHI/GraphicsDevice.h"
#include <vulkan/vulkan.h>
#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  VulkanDevice — Vulkan 1.3+ backend'i
//
//  macOS'ta MoltenVK (Vulkan → Metal çevirici) üzerinden, Windows/Linux'ta
//  yerel sürücüyle çalışır. VK_KHR_dynamic_rendering (1.3 çekirdeği) kullanır:
//  bu sayede VkRenderPass/VkFramebuffer nesneleri gerekmez ve motorun tembel
//  "pass ilk çizimde açılır" modeli doğrudan karşılanır.
// ══════════════════════════════════════════════════════════════════════════════
class VulkanDevice final : public GraphicsDevice {
public:
    ~VulkanDevice() override;

    RenderBackend backend() const override { return RenderBackend::Vulkan; }
    const char*   deviceName() const override { return m_deviceName.c_str(); }
    float         lastGpuFrameMs() const override { return m_gpuFrameMs; }

    bool init(SDL_Window* window, bool vsync) override;
    void shutdown() override;
    void onResize(int drawableWidth, int drawableHeight) override;

    bool beginFrame() override;
    void endFrame() override;

    void bindRenderTarget(RenderTargetHandle target) override;
    void clear(float r, float g, float b, float a) override;
    void cancelPendingClear() override { if (!m_renderingActive) m_pendingClear = false; }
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
    bool targetSize(RenderTargetHandle target, int& width, int& height) const override {
        uint32_t w = 0, h = 0;
        targetExtent(target, w, h);
        width = static_cast<int>(w);
        height = static_cast<int>(h);
        return w > 0 && h > 0;
    }
    void               destroyRenderTarget(RenderTargetHandle target) override;
    TextureHandle      renderTargetTexture(RenderTargetHandle target) const override;
    bool               readRenderTarget(RenderTargetHandle target,
                                        std::vector<unsigned char>& outRGBA,
                                        int& outWidth, int& outHeight) override;
    void               requestBackbufferCapture() override { m_captureRequested = true; }
    bool               fetchCapture(std::vector<unsigned char>& outRGBA,
                                    int& outWidth, int& outHeight) override;

    void submitBatch(const BatchDrawDesc& desc) override;
    void submitMesh(const MeshDrawDesc& desc) override;

    InstanceBufferHandle createInstanceBuffer(const QuadInstance* data, size_t count) override;
    void updateInstanceBuffer(InstanceBufferHandle buffer, const QuadInstance* data,
                              size_t count) override;
    void destroyInstanceBuffer(InstanceBufferHandle buffer) override;
    void submitRetained(const RetainedDrawDesc& desc) override;
    ShaderHandle createShader(const ShaderDesc& desc, std::string& error) override;
    void         destroyShader(ShaderHandle shader) override;
    void drawFullscreen(const FullscreenDesc& desc) override;
    double drawableWaitMs() const override { return m_drawableWaitMs; }

    NativeDeviceInfo nativeInfo() const override;
    bool           beginNativePass(NativePass& out) override;
    void           nativeStateChanged() override;
    bool           nativeTexture(TextureHandle texture, NativeTexture& out) const override;
    std::uint64_t  recordingFrame() const override { return m_frameSerial + (m_frameActive ? 0 : 1); }
    std::uint64_t  completedFrame() const override {
        return m_frameSerial > kFramesInFlight ? m_frameSerial - kFramesInFlight : 0;
    }

private:
    static constexpr uint32_t kFramesInFlight = 2;

    // GPU kare süresi (C2.9): kare yuvası başına iki zaman damgası (başı/sonu);
    // yuva yeniden kullanılırken (fence beklendi) önceki sonucu okunur.
    VkQueryPool       m_timestampPool = VK_NULL_HANDLE;
    float             m_timestampPeriod = 0.f;    // ns / tık
    std::uint64_t     m_timestampMask = ~0ull;
    std::vector<bool> m_timestampWritten;
    bool              m_timestampStarted = false;
    float             m_gpuFrameMs = -1.f;

    struct Texture {
        VkImage        image  = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImageView    view   = VK_NULL_HANDLE;
        VkSampler      sampler = VK_NULL_HANDLE;
        VkImageLayout  layout = VK_IMAGE_LAYOUT_UNDEFINED;
        VkFormat       format = VK_FORMAT_R8G8B8A8_UNORM;
        TextureFilter  filter = TextureFilter::LinearMipmap;   // oluşturulurkenki
        bool           mips   = false;
        int            width = 0, height = 0;
        bool           isRenderTarget = false;
        bool           inUse = false;
    };
    // Silinen doku: onu kullanmış olabilecek son kare (lastFrame) GPU'da
    // bitene dek kaynakları yaşar (beginFrame toplar).
    struct RetiredTexture {
        std::uint64_t lastFrame = 0;
        Texture       texture;
    };
    struct RenderTarget {
        TextureHandle color = kInvalidTexture;
        int  width = 0, height = 0;
        bool inUse = false;
    };
    struct Buffer {
        VkBuffer       buffer = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        void*          mapped = nullptr;
        VkDeviceSize   size   = 0;
    };

    // Bir batch'in 16 doku yuvası (fallback uygulanmış hâli) ve örnekleme
    // kodları — descriptor set önbelleğinin anahtarı. Aynı küme kare içinde
    // tek set paylaşır.
    struct TextureSetKey {
        std::array<TextureHandle, RHI::kMaxBatchTextures> handles{};
        std::array<SamplerCode, RHI::kMaxBatchTextures>   samplers{};
        bool operator==(const TextureSetKey& o) const {
            return handles == o.handles && samplers == o.samplers;
        }
    };
    struct TextureSetKeyHash {
        size_t operator()(const TextureSetKey& key) const noexcept {
            std::uint64_t h = 1469598103934665603ull;          // FNV-1a
            for (TextureHandle t : key.handles) { h ^= t; h *= 1099511628211ull; }
            for (SamplerCode c : key.samplers)  { h ^= c; h *= 1099511628211ull; }
            return static_cast<size_t>(h);
        }
    };

    // Uçuştaki her kareye ait kaynaklar. Kare başında o karenin fence'i
    // beklendiği için hepsi güvenle sıfırlanır.
    struct FrameResources {
        // Descriptor havuzları: etkin havuz dolunca yenisi eklenir, kare
        // başında hepsi sıfırlanır — kare başına batch sayısı sınırı yoktur.
        std::vector<VkDescriptorPool> descriptorPools;
        size_t   activePool       = 0;
        uint32_t setsInActivePool = 0;
        std::unordered_map<TextureSetKey, VkDescriptorSet, TextureSetKeyHash> setCache;
        // Instance arenası: host-visible parçalar + bump imleci. Batch'ler
        // aynı parçayı ofsetle paylaşır; parça dolunca sıradaki kullanılır.
        std::vector<Buffer> instanceChunks;
        size_t       chunkIndex  = 0;
        VkDeviceSize chunkOffset = 0;
        // Bu kare yuvası yeniden başlarken (fence beklendikten sonra) silinecek
        // kalıcı tamponlar: GPU onları okuyor olabilirdi.
        std::vector<Buffer> deferredFree;
        std::vector<VkPipeline> deferredPipelines;   // silinen kullanıcı shader'ları
        // Aydınlatma blokları (dinamik ofsetli uniform tamponu): parça başına
        // bir set; aynı revizyon kare içinde bir kez yüklenir.
        struct UboChunk {
            Buffer          buffer{};
            VkDescriptorSet set = VK_NULL_HANDLE;   // havuz her kare sıfırlanır
        };
        std::vector<UboChunk> uboChunks;
        size_t       uboChunk  = 0;
        VkDeviceSize uboOffset = 0;
        std::unordered_map<std::uint64_t, std::pair<VkDescriptorSet, uint32_t>> lightingCache;
        // Kare içi doku yüklemelerinin ara tamponu (büyüyebilir).
        Buffer       staging{};
        VkDeviceSize stagingOffset = 0;
    };

    // ── Kurulum adımları ─────────────────────────────────────────────────
    bool createInstance();
    bool createSurface();
    bool pickPhysicalDevice();
    bool createLogicalDevice();
    bool createSwapchain(bool vsync);
    void destroySwapchain();
    bool recreateSwapchain();
    bool createCommandResources();
    bool createPipelineResources();

    // ── Yardımcılar ──────────────────────────────────────────────────────
    uint32_t findMemoryType(uint32_t typeBits, VkMemoryPropertyFlags props) const;
    bool     createBuffer(VkDeviceSize size, VkBufferUsageFlags usage,
                          VkMemoryPropertyFlags props, Buffer& out) const;
    void     destroyBuffer(Buffer& buffer) const;
    VkCommandBuffer beginOneShot() const;
    void            endOneShot(VkCommandBuffer cmd) const;
    void     transitionImage(VkCommandBuffer cmd, VkImage image,
                             VkImageLayout from, VkImageLayout to,
                             uint32_t mipLevels = 1) const;
    // shader ≠ 0 → kullanıcı shader'ının fragment modülü (yoksa varsayılan).
    VkPipeline pipelineFor(VkFormat format, BlendMode blend, ShaderHandle shader = kDefaultShader);
    VkPipeline meshPipelineFor(VkFormat format, BlendMode blend,
                               ShaderHandle shader = kDefaultShader);
    // vertex ≠ 0: kullanıcı shader'ının köşe aşaması (yoksa motorun hazır aşaması).
    VkPipeline createBatchPipeline(VkFormat format, BlendMode blend, bool mesh,
                                   VkShaderModule fragment, VkShaderModule vertex = VK_NULL_HANDLE);
    VkShaderModule fragmentModuleFor(ShaderHandle shader) const;
    VkShaderModule vertexModuleFor(ShaderHandle shader, bool mesh) const;
    VkPipeline postPipelineFor(VkFormat format, bool additive);
    // Örnekleme kodu (≠ 0) için sampler (önbellekli).
    VkSampler  samplerFor(const Texture& tex, SamplerCode code);
    VkDescriptorPool createBatchDescriptorPool() const;
    VkDescriptorSet  allocateBatchSet(FrameResources& frame,
                                      VkDescriptorSetLayout layout = VK_NULL_HANDLE);
    bool             allocateInstances(FrameResources& frame, VkDeviceSize bytes,
                                       VkBuffer& outBuffer, VkDeviceSize& outOffset,
                                       void*& outPtr);
    void             resetBindingState();
    // Doku set'i + pipeline + instance tamponu + push constant bağlayıp çizer
    // (batch ve kalıcı çizimin ortak yolu).
    void             drawInstances(VkBuffer buffer, VkDeviceSize offset, size_t quadCount,
                                   const TextureHandle* textures, size_t textureCount,
                                   const SamplerCode* samplers, BlendMode blend,
                                   const glm::mat4& viewProjection,
                                   const LightingUniforms* lighting,
                                   std::uint64_t lightingRevision, ShaderHandle shader);
    void             deferDestroy(Buffer& buffer);
    bool             bindDrawState(VkPipeline pipeline, VkBuffer vertexBuffer,
                                   VkDeviceSize vertexOffset, const TextureHandle* textures,
                                   size_t textureCount, const SamplerCode* samplers,
                                   const glm::mat4& viewProjection,
                                   const LightingUniforms* lighting,
                                   std::uint64_t lightingRevision);
    // Bu karenin aydınlatma bloğu: (set, dinamik ofset). nullptr → kapalı blok.
    bool             lightingBlock(const LightingUniforms* lighting, std::uint64_t revision,
                                   VkDescriptorSet& outSet, uint32_t& outOffset);
    void             recordTextureUpload(VkCommandBuffer cmd, Texture& tex, VkBuffer staging,
                                         VkDeviceSize offset);
    TextureHandle storeTexture(const Texture& tex);
    Texture*       lookupTexture(TextureHandle handle);
    const Texture* lookupTexture(TextureHandle handle) const;

    // ── Tembel dynamic-rendering pass yönetimi ───────────────────────────
    // Swapchain görüntüsünü ilk gerçekten gerektiği anda alır (geç alma).
    bool acquireImage();
    void ensureRendering();
    void endRendering();
    void flushPendingClear();
    VkImageView   targetImageView(RenderTargetHandle target) const;
    VkFormat      targetFormat(RenderTargetHandle target) const;
    void          targetExtent(RenderTargetHandle target, uint32_t& w, uint32_t& h) const;

    SDL_Window*      m_window         = nullptr;
    VkInstance       m_instance       = VK_NULL_HANDLE;
    VkSurfaceKHR     m_surface        = VK_NULL_HANDLE;
    VkPhysicalDevice m_physicalDevice = VK_NULL_HANDLE;
    VkDevice         m_device         = VK_NULL_HANDLE;
    VkQueue          m_queue          = VK_NULL_HANDLE;
    uint32_t         m_queueFamily    = 0;
    std::string      m_deviceName     = "Vulkan";
    bool             m_vsync          = true;
    bool             m_validation     = false;

    // Swapchain
    VkSwapchainKHR           m_swapchain = VK_NULL_HANDLE;
    VkFormat                 m_swapchainFormat = VK_FORMAT_B8G8R8A8_UNORM;
    VkExtent2D               m_swapchainExtent{};
    std::vector<VkImage>     m_swapchainImages;
    std::vector<VkImageView> m_swapchainViews;
    std::vector<VkSemaphore> m_renderFinished;   // sunum başına (görüntü başına)
    uint32_t                 m_imageIndex = 0;
    bool                     m_swapchainDirty = false;
    bool                     m_imageAcquired = false;   // bu karede görüntü alındı mı
    bool                     m_acquireFailed = false;   // bu karede alınamadı
    bool                     m_lastFrameNoImage = false;

    // Kare kaynakları
    VkCommandPool                m_commandPool = VK_NULL_HANDLE;
    std::vector<VkCommandBuffer> m_commandBuffers;
    std::vector<VkSemaphore>     m_imageAvailable;
    std::vector<VkFence>         m_inFlight;
    std::vector<FrameResources>  m_frames;
    uint32_t                     m_frame = 0;

    // Pipeline
    VkDescriptorSetLayout m_setLayout      = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_lightingSetLayout = VK_NULL_HANDLE;   // set 1: aydınlatma bloğu
    VkDeviceSize          m_uboAlignment   = 256;
    VkPipelineLayout      m_pipelineLayout = VK_NULL_HANDLE;
    VkShaderModule        m_vertModule     = VK_NULL_HANDLE;
    VkShaderModule        m_fragModule     = VK_NULL_HANDLE;
    struct PipelineEntry {
        VkFormat     format;
        BlendMode    blend;
        ShaderHandle shader;
        VkPipeline   pipeline;
    };
    // Kullanıcı shader'larının fragment modülleri: handle = index + 1.
    std::vector<VkShaderModule> m_shaderModules;
    // vertex() varsa köşe modülleri ([0] quad, [1] mesh); m_shaderModules ile aynı sıra.
    std::vector<std::array<VkShaderModule, 2>> m_vertexModules;
    std::vector<PipelineEntry> m_pipelines;
    std::vector<PipelineEntry> m_meshPipelines;
    VkShaderModule        m_meshVertModule = VK_NULL_HANDLE;
    // Tam ekran (post-processing) geçişi: 2 dokulu set + push constant.
    VkDescriptorSetLayout m_postSetLayout      = VK_NULL_HANDLE;
    VkPipelineLayout      m_postPipelineLayout = VK_NULL_HANDLE;
    VkShaderModule        m_postVertModule     = VK_NULL_HANDLE;
    VkShaderModule        m_postFragModule     = VK_NULL_HANDLE;
    struct PostPipelineEntry {
        VkFormat   format;
        bool       additive;
        VkPipeline pipeline;
    };
    std::vector<PostPipelineEntry> m_postPipelines;
    double m_drawableWaitMs = 0.0;   // vkAcquireNextImageKHR beklemesi (artan sayaç)
    // Sampler'lar: (filtre 3 × kenar 3 × mipmap 2); VK_NULL_HANDLE = henüz yok.
    static constexpr size_t kSamplerSlots = 18;
    VkSampler m_samplers[kSamplerSlots] = {};
    Buffer                m_indexBuffer{};

    // Kare durumu
    VkCommandBuffer    m_cmd = VK_NULL_HANDLE;
    bool               m_frameActive     = false;
    bool               m_renderingActive = false;
    bool               m_pendingClear    = false;
    bool               m_swapchainTouched = false;
    VkClearValue       m_clearValue{};
    RenderTargetHandle m_currentTarget = kDefaultRenderTarget;
    VkViewport         m_viewport{};
    VkRect2D           m_scissor{};

    // Komut buffer'ına en son bağlanan durum — değişmeyeni tekrar bağlamayız.
    // Yeni rendering kapsamı açıldığında ve ImGui komut yazdıktan sonra
    // resetBindingState ile sıfırlanır.
    VkPipeline      m_boundPipeline     = VK_NULL_HANDLE;
    VkDescriptorSet m_boundSet          = VK_NULL_HANDLE;
    VkBuffer        m_boundVertexBuffer = VK_NULL_HANDLE;
    VkDescriptorSet m_boundLightingSet  = VK_NULL_HANDLE;
    uint32_t        m_boundLightingOffset = 0;
    VkDeviceSize    m_boundVertexOffset = 0;
    bool            m_indexBufferBound  = false;
    bool            m_pushConstantsValid = false;
    glm::mat4       m_lastViewProjection{1.f};
    float           m_lastFlipY = 0.f;

    std::vector<Texture>      m_textures;
    std::vector<std::uint16_t> m_textureGen;   // yuva nesli (RHI::packHandle)
    std::vector<RetiredTexture> m_retiredTextures;
    std::uint64_t             m_frameSerial = 0;   // başlatılan son karenin sıra numarası
    void releaseTexture(Texture& tex);

    static void convertReadback(const uint8_t* src, int w, int h, VkFormat format,
                                bool flipRows, std::vector<unsigned char>& out);
    // all=false: GPU'da işi kesin biten karelerin dokuları; all=true: hepsi
    // (cihaz boştayken, kapanışta).
    void collectRetiredTextures(bool all);
    std::vector<RenderTarget> m_targets;
    // Kalıcı instance tamponları: handle = index + 1; buffer boşsa yuva boş.
    struct RetainedBuffer {
        Buffer buffer{};
        size_t count = 0;
    };
    std::vector<RetainedBuffer> m_retained;

    // Ekran görüntüsü
    bool m_captureRequested = false;
    std::vector<unsigned char> m_captureData;
    int  m_captureWidth = 0, m_captureHeight = 0;
};
