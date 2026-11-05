#pragma once
#include "RHI/GraphicsDevice.h"
#include "RHI/ResourceSlots.h"
#include "RHI/SpriteStreams.h"
#include "RHI/IndexedTextures.h"
#include "RHI/BufferRanges.h"
#include "RHI/VulkanImageState.h"
#include "RHI/QueueTimeline.h"
#include <vulkan/vulkan.h>
#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>
#include <list>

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
    const char* presentationMode() const override { return m_presentationMode.c_str(); }
    float         lastGpuFrameMs() const override { return m_gpuFrameMs; }
    std::uint64_t bufferStorageBytes() const override { return m_bufferReservedBytes; }

    bool init(SDL_Window* window, bool vsync) override;
    void shutdown() override;
    void onResize(int drawableWidth, int drawableHeight) override;

    bool beginFrame(bool present = true) override;
    bool waitIdle() override;
    void endFrame() override;
    bool isFrameActive() const override {return m_frameActive;}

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
    RHI::ReadbackCapabilities asyncReadbackCapabilities() const override;
    RHI::ReadbackRequestResult enqueueReadback(RenderTargetHandle target,std::uint64_t maxBytes) override;
    RHI::ReadbackPollResult pollReadback(RHI::ReadbackHandle handle,RHI::ReadbackData& output) override;
    bool cancelReadback(RHI::ReadbackHandle handle) override;
    void collectReadbacks() override;
    RHI::ReadbackStats readbackStats() const override {return m_readbacks.stats();}
    void               requestBackbufferCapture() override { m_captureRequested = true; }
    bool usesPresentFences() const {return m_presentFenceMode!=0;}
    bool               fetchCapture(std::vector<unsigned char>& outRGBA,
                                    int& outWidth, int& outHeight) override;

    void submitBatch(const BatchDrawDesc& desc) override;
    InstanceAllocation allocateInstances(size_t count) override;
    void submitAllocatedBatch(const BatchDrawDesc& desc, const InstanceAllocation& allocation) override;
    void submitMesh(const MeshDrawDesc& desc) override;

    InstanceBufferHandle createInstanceBuffer(const QuadInstance* data, size_t count) override;
    void updateInstanceBuffer(InstanceBufferHandle buffer, const QuadInstance* data,
                              size_t count) override;
    void destroyInstanceBuffer(InstanceBufferHandle buffer) override;
    void submitRetained(const RetainedDrawDesc& desc) override;
    bool supportsSpriteStreams() const override { return true; }
    std::uint64_t maxBufferBytes() const override { return m_maxBufferAllocationSize; }
    std::uint32_t maxTextureDimension() const override { return m_maxTextureDimension; }
    std::uint32_t maxTargetDimension() const override { return m_maxTargetDimension; }
    bool supportsSpriteOrdering() const override { return m_orderedSupported; }
    size_t maxSpriteOrderingRecords() const override;
    void submitOrderedSprites(const RetainedDrawDesc&,InstanceBufferHandle) override;
    InstanceBufferHandle createSpriteBuffer(const SpriteStreamUpdate& update) override;
    void updateSpriteBuffer(InstanceBufferHandle buffer, const SpriteStreamUpdate& update) override;
    void destroySpriteBuffer(InstanceBufferHandle buffer) override;
    void submitSpriteBuffer(const RetainedDrawDesc& desc) override;
    bool supportsIndexedSprites() const override { return m_indexedSupported; }
    void submitIndexedSprites(const RetainedDrawDesc& desc) override;
    bool supportsGpuCulling() const override { return m_cullPipeline != VK_NULL_HANDLE; }
    void submitCulled(const RetainedDrawDesc& desc, const glm::vec4& bounds) override;
    ShaderHandle createShader(const ShaderDesc& desc, std::string& error) override;
    void         destroyShader(ShaderHandle shader) override;
    void drawFullscreen(const FullscreenDesc& desc) override;
    bool downsampleBloom(const BloomDownsampleDesc& desc) override;
    RenderTargetHandle createStorageRenderTarget(int w,int h,RenderTargetFormat f) override { return createRenderTargetWithUsage(w,h,f,true); }
    RenderTargetHandle createRenderTargetWithUsage(int w,int h,RenderTargetFormat f,bool storage);
    double drawableWaitMs() const override { return m_drawableWaitMs; }

    NativeDeviceInfo nativeInfo() const override;
    bool           beginNativePass(NativePass& out) override;
    bool           beginNativePass(NativePass& out,const NativeTextureRead* reads,std::size_t count) override;
    std::size_t maxRetainedSpritesPerDraw() const override {return m_retainedPacketCap;}
    void           nativeStateChanged() override;
    bool           nativeTexture(TextureHandle texture, NativeTexture& out) const override;
    std::uint64_t  recordingFrame() const override { return m_frameSerial + (m_frameActive ? 0 : 1); }
    std::uint64_t  completedFrame() const override {
        return m_completedSerial;
    }

private:
    // Fixed for the lifetime of the device; optional latency/throughput diagnostic.
    uint32_t m_framesInFlight = 3;
    std::size_t m_retainedPacketCap=RHI::kMaxQuadsPerBatch;
    std::uint8_t m_spriteColorMode=0; // 0 interpolated, 1 flat FP32, 2 packed/FP32
    bool m_solidSprites=false; // opt-in until image/performance gates pass
    bool m_sync2=false,m_indexedUpdateAfterBind=false;
    int m_argumentBuffersOverride=-1; // per-instance MoltenVK setting; -1 follows driver/env
    RHI::QueueTimeline m_queueTimeline;

    // GPU kare süresi (C2.9): kare yuvası başına iki zaman damgası (başı/sonu);
    // yuva yeniden kullanılırken (fence beklendi) önceki sonucu okunur.
    VkQueryPool       m_timestampPool = VK_NULL_HANDLE;
    float             m_timestampPeriod = 0.f;    // ns / tık
    std::uint64_t     m_timestampMask = ~0ull;
    std::vector<bool> m_timestampWritten;
    bool              m_timestampStarted = false;
    unsigned m_timestampInterval = 1; // diagnostic cadence; 0 disables GPU queries
    float             m_gpuFrameMs = -1.f;
    void collectTimestamp(uint32_t slot);

    struct Texture {
        VkImage        image  = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImageView    view   = VK_NULL_HANDLE;
        VkSampler      sampler = VK_NULL_HANDLE;
        VkImageLayout  layout = VK_IMAGE_LAYOUT_UNDEFINED;
        std::uint32_t mipLevels=1;
        mutable std::uint64_t recordedFrame=0;
        std::array<RHI::VulkanImageState,32> states{};
        VkFormat       format = VK_FORMAT_R8G8B8A8_UNORM;
        TextureFilter  filter = TextureFilter::LinearMipmap;   // oluşturulurkenki
        bool           mips   = false;
        bool           solidWhite = false;
        int            width = 0, height = 0;
        bool           isRenderTarget = false;
        bool           storage = false;
        bool           inUse = false;
    };
    // Silinen doku: onu kullanmış olabilecek son kare (lastFrame) GPU'da
    // bitene dek kaynakları yaşar (beginFrame toplar).
    struct RetiredTexture {
        std::uint64_t lastFrame = 0;
        Texture       texture;
        RHI::QueueToken completion{};
        TextureHandle handle=kInvalidTexture;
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
        std::uint64_t bindingRevision = 0;
        VkDeviceSize allocationSize=0, allocationOffset=0;
        std::uint32_t page=UINT32_MAX;
    };
    struct BufferPage {
        VkDeviceMemory memory=VK_NULL_HANDLE;
        void* mapped=nullptr;
        std::uint32_t type=0, live=0;
        VkDeviceSize size=0;
        BufferRanges ranges{};
    };
    struct AsyncReadback {Buffer staging{};VkCommandBuffer command=VK_NULL_HANDLE;VkFence fence=VK_NULL_HANDLE;RHI::QueueToken completion{};};
    RHI::ReadbackQueue<AsyncReadback> m_readbacks;
    VkCommandPool m_readbackPool=VK_NULL_HANDLE;
    VkCommandPool m_uploadPool=VK_NULL_HANDLE;
    struct TransferJob {
        Buffer staging{};
        VkCommandBuffer command=VK_NULL_HANDLE;
        VkFence fence=VK_NULL_HANDLE;
        RHI::QueueToken completion{};
        bool poisoned=false;
    };
    std::list<TransferJob> m_transfers;
    void releaseTransfer(TransferJob&);
    void collectTransfers(bool all=false);
    void releaseReadback(AsyncReadback& job);
    RHI::ReadbackState readbackState(const AsyncReadback& job);
    mutable std::vector<BufferPage> m_bufferPages;
    mutable std::uint64_t m_bufferReservedBytes=0;
    mutable std::uint64_t m_bufferBindingRevision=0;
    bool m_bufferPooling=true;
    bool m_deviceLocalStreams=false;
    std::uint64_t uploadSpriteRanges(Buffer&,const void*,const std::vector<InstanceRange>&);

    // Bir batch'in 16 doku yuvası (fallback uygulanmış hâli) ve örnekleme
    // kodları — descriptor set önbelleğinin anahtarı. Aynı küme kare içinde
    // tek set paylaşır.
    struct TextureSetKey {
        std::uint64_t revision = 0;
        std::array<TextureHandle, RHI::kMaxBatchTextures> handles{};
        std::array<SamplerCode, RHI::kMaxBatchTextures>   samplers{};
        bool operator==(const TextureSetKey& o) const {
            return revision == o.revision && handles == o.handles && samplers == o.samplers;
        }
    };
    struct TextureSetKeyHash {
        size_t operator()(const TextureSetKey& key) const noexcept {
            std::uint64_t h = 1469598103934665603ull;          // FNV-1a
            h ^= key.revision; h *= 1099511628211ull;
            for (TextureHandle t : key.handles) { h ^= t; h *= 1099511628211ull; }
            for (SamplerCode c : key.samplers)  { h ^= c; h *= 1099511628211ull; }
            return static_cast<size_t>(h);
        }
    };

    struct OrderSetKey {
        std::array<VkBuffer,3> buffers{};
        std::array<std::uint64_t,3> revisions{};
        std::array<VkDeviceSize,3> ranges{};
        bool operator==(const OrderSetKey& other) const {
            return buffers==other.buffers && revisions==other.revisions && ranges==other.ranges;
        }
    };
    struct OrderSetHash {
        size_t operator()(const OrderSetKey& key) const noexcept {
            std::uint64_t h=1469598103934665603ull;
            for(auto value:key.revisions) {h^=value;h*=1099511628211ull;}
            for(auto value:key.ranges) {h^=value;h*=1099511628211ull;}
            return static_cast<size_t>(h);
        }
    };
    // Uçuştaki her kareye ait kaynaklar. Kare başında o karenin fence'i
    // beklendiği için hepsi güvenle sıfırlanır.
    Buffer m_unlitUniforms;
    VkDescriptorPool m_unlitPool = VK_NULL_HANDLE;
    VkDescriptorSet m_unlitSet = VK_NULL_HANDLE;
    struct CullBuffers {
        Buffer output, scratch, args;
        VkDescriptorSet set = VK_NULL_HANDLE;
        VkBuffer source = VK_NULL_HANDLE;
        std::uint64_t sourceRevision=0;
        VkDeviceSize sourceOffset=0,sourceRange=0;
    };
    std::uint64_t m_textureBindingRevision = 1;
    bool m_computeSupported = false;
    VkDescriptorSetLayout m_cullSetLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_cullLayout = VK_NULL_HANDLE;
    VkPipeline m_cullPipeline = VK_NULL_HANDLE;
    bool createCullingResources();
    struct FrameResources {
        std::vector<CullBuffers> cullBuffers;
        size_t cullIndex = 0;
        std::uint64_t serial = 0;
        RHI::QueueToken completion{};
        VkCommandPool commandPool=VK_NULL_HANDLE;
        // Descriptor havuzları: etkin havuz dolunca yenisi eklenir, kare
        // başında hepsi sıfırlanır — kare başına batch sayısı sınırı yoktur.
        std::vector<VkDescriptorPool> descriptorPools;
        size_t   activePool       = 0;
        uint32_t setsInActivePool = 0;
        std::unordered_map<TextureSetKey, VkDescriptorSet, TextureSetKeyHash> setCache;
        std::unordered_map<TextureSetKey,VkDescriptorSet,TextureSetKeyHash> postSetCache;
        std::unordered_map<TextureSetKey,VkDescriptorSet,TextureSetKeyHash> bloomSetCache;
        std::unordered_map<OrderSetKey,VkDescriptorSet,OrderSetHash> orderSetCache;
        std::vector<VkDescriptorPool> persistentPools;
        size_t persistentPool = 0;
        uint32_t persistentSets = 0;
        std::uint64_t textureRevision = 0;
        std::vector<VkDescriptorPool> indexedPools;
        size_t indexedPool = 0;
        uint32_t indexedSets = 0;
        std::uint64_t indexedRevision = 0;
        std::unordered_map<IndexedTextures::Key,VkDescriptorSet,IndexedTextures::Hash> indexedCache;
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
    static VKAPI_ATTR VkBool32 VKAPI_CALL validationMessage(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
        VkDebugUtilsMessageTypeFlagsEXT type, const VkDebugUtilsMessengerCallbackDataEXT* data, void* owner);
    VkDebugUtilsMessengerEXT m_debugMessenger = VK_NULL_HANDLE;
    void destroyDebugMessenger();
    bool createInstance();
    bool createSurface();
    bool pickPhysicalDevice();
    bool createLogicalDevice();
    bool createSwapchain(bool vsync);
    void destroySwapchain();
    bool recreateSwapchain();
    bool preparePresentFence();
    bool waitPresentations();
    bool createCommandResources();
    bool createPipelineResources();
    void createPipelineCache();
    void savePipelineCache();
    VkPipelineCache m_pipelineCache = VK_NULL_HANDLE;
    std::string m_pipelineCachePath;
    std::string m_pipelineConfigKey;

    // ── Yardımcılar ──────────────────────────────────────────────────────
    uint32_t findMemoryType(uint32_t typeBits, VkMemoryPropertyFlags props) const;
    bool     createBuffer(VkDeviceSize size, VkBufferUsageFlags usage,
                           VkMemoryPropertyFlags props, Buffer& out, bool allowPooling=true) const;
    void     destroyBuffer(Buffer& buffer) const;
    VkCommandBuffer beginOneShot();
    bool            endOneShot(VkCommandBuffer cmd,Buffer* ownedStaging=nullptr,bool wait=false);
    void imageBarriers(VkCommandBuffer,VkPipelineStageFlags,VkPipelineStageFlags,
                       std::uint32_t,const VkImageMemoryBarrier*) const;
    void useTexture(VkCommandBuffer,Texture&,VkImageLayout,VkPipelineStageFlags,VkAccessFlags,
                    std::uint32_t firstMip=0,std::uint32_t mipCount=0);
    bool prepareTextureReads(const TextureHandle*,std::size_t,VkPipelineStageFlags,bool conservative=false);
    void hostReadBarrier(VkCommandBuffer,const Buffer&) const;
    void finishTextureUpload(VkCommandBuffer,Texture&);
    void logRuntimeConfiguration();
    void     transitionImage(VkCommandBuffer cmd, VkImage image,
                             VkImageLayout from, VkImageLayout to,
                             uint32_t mipLevels = 1,
                             VkPipelineStageFlags shaderStages = VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT) const;
    // shader ≠ 0 → kullanıcı shader'ının fragment modülü (yoksa varsayılan).
    VkPipeline pipelineFor(VkFormat format, BlendMode blend, ShaderHandle shader = kDefaultShader, std::uint8_t variant = 0);
    VkPipeline meshPipelineFor(VkFormat format, BlendMode blend,
                               ShaderHandle shader = kDefaultShader);
    // vertex ≠ 0: kullanıcı shader'ının köşe aşaması (yoksa motorun hazır aşaması).
    VkPipeline createBatchPipeline(VkFormat format, BlendMode blend, bool mesh,
                                   VkShaderModule fragment, VkShaderModule vertex = VK_NULL_HANDLE, std::uint8_t variant = 0, bool sprite = false, VkPipelineLayout layout = VK_NULL_HANDLE);
    bool m_solidTextures = false;
    std::uint8_t specializedVariant(const LightingUniforms* lighting,std::uint16_t mask,const TextureHandle* textures,size_t count) const;
    VkShaderModule fragmentModuleFor(ShaderHandle shader) const;
    VkShaderModule vertexModuleFor(ShaderHandle shader, bool mesh) const;
    VkPipeline postPipelineFor(VkFormat format,bool additive,PostPass pass=PostPass::Copy,std::uint32_t features=0);
    // Örnekleme kodu (≠ 0) için sampler (önbellekli).
    VkSampler  samplerFor(const Texture& tex, SamplerCode code);
    VkDescriptorPool createBatchDescriptorPool() const;
    VkDescriptorSet  allocateBatchSet(FrameResources& frame,
                                      VkDescriptorSetLayout layout = VK_NULL_HANDLE);
    VkDescriptorSet allocatePersistentSet(FrameResources& frame, VkDescriptorSetLayout layout);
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
                                   std::uint64_t lightingRevision, ShaderHandle shader, std::uint16_t textureMask);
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
    Texture* lookupNativeRead(const NativeTextureRead&);

    // ── Tembel dynamic-rendering pass yönetimi ───────────────────────────
    // Swapchain görüntüsünü ilk gerçekten gerektiği anda alır (geç alma).
    bool acquireImage();
    void ensureRendering(bool discard=false);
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
    std::string m_presentationMode = "unknown";

    // Swapchain
    VkSwapchainKHR           m_swapchain = VK_NULL_HANDLE;
    VkFormat                 m_swapchainFormat = VK_FORMAT_B8G8R8A8_UNORM;
    VkExtent2D               m_swapchainExtent{};
    std::vector<VkImage>     m_swapchainImages;
    std::vector<VkImageView> m_swapchainViews;
    std::vector<VkSemaphore> m_renderFinished;   // sunum başına (görüntü başına)
    std::vector<VkFence> m_presentFences;
    std::vector<std::uint8_t> m_presentPending;
    std::uint8_t m_presentFenceMode=0; // 0 legacy, 1 EXT, 2 KHR maintenance1
    bool m_surfaceMaintenanceExt=false,m_surfaceMaintenanceKhr=false;
    bool m_swapchainTransferSource=false;
    uint32_t                 m_imageIndex = 0;
    bool                     m_swapchainDirty = false;
    bool                     m_imageAcquired = false;   // bu karede görüntü alındı mı
    bool                     m_acquireFailed = false;   // bu karede alınamadı
    bool                     m_lastFrameNoImage = false;

    // Kare kaynakları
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
    VkShaderModule m_halfFragModule = VK_NULL_HANDLE;
    VkShaderModule m_spriteVertModule = VK_NULL_HANDLE;
    VkShaderModule m_spriteColorVert=VK_NULL_HANDLE,m_spriteColorFrag=VK_NULL_HANDLE,m_spriteColorPull=VK_NULL_HANDLE;
    VkShaderModule m_solidSpriteVert=VK_NULL_HANDLE,m_solidSpriteFrag=VK_NULL_HANDLE;
    VkShaderModule m_pullVertModule = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_pullSetLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_pullLayout = VK_NULL_HANDLE;
    bool m_orderedSupported=false;
    VkDeviceSize m_maxStorageBufferRange = 0;
    std::uint32_t m_maxTextureDimension=0,m_maxTargetDimension=0;
    VkDeviceSize m_storageBufferAlignment=1,m_maxBufferAllocationSize=0;
    std::uint32_t m_maxCullGroups=0;
    bool createOrderedResources();
    bool m_float16 = false, m_halfIO = false;
    VkShaderModule m_ioVertModule = VK_NULL_HANDLE, m_ioMeshVertModule = VK_NULL_HANDLE;
    bool m_indexedSupported = false;
    VkDescriptorSetLayout m_indexedSetLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_indexedLayout = VK_NULL_HANDLE;
    VkShaderModule m_indexedFrag = VK_NULL_HANDLE, m_indexedHalfFrag = VK_NULL_HANDLE;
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
    struct FastPipeline { VkFormat format; BlendMode blend; std::uint8_t variant; VkPipeline pipeline; };
    std::vector<FastPipeline> m_fastPipelines;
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
        PostPass pass;
        std::uint32_t features;
        VkPipeline pipeline;
    };
    std::vector<PostPipelineEntry> m_postPipelines;
    VkDescriptorSetLayout m_bloomSetLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_bloomLayout = VK_NULL_HANDLE;
    VkPipeline m_bloomPipeline = VK_NULL_HANDLE;
    bool m_bloomAttempted = false;
    bool createBloomPipeline();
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
    struct RetainedVersion { Buffer buffer{}; std::uint64_t lastUse = 0;RHI::QueueToken completion{}; };
    struct RetainedBuffer {
        Buffer buffer{};
        size_t count = 0;
        std::uint64_t lastUse = 0;
        std::vector<RetainedVersion> previous;
    };
    std::uint64_t m_completedSerial = 0;
    std::vector<RetainedVersion> m_retiredBuffers;
    struct RetiredPipeline {VkPipeline pipeline=VK_NULL_HANDLE;std::uint64_t frame=0;RHI::QueueToken completion{};};
    std::vector<RetiredPipeline> m_retiredPipelines;
    void collectRetiredBuffers(bool all);
    std::vector<RetainedBuffer> m_retained;
    RHI::ResourceSlots m_retainedSlots,m_spriteSlots,m_targetSlots,m_shaderSlots,m_textureSlots;
    struct SpriteVersion { Buffer buffer{}; size_t capacity=0; std::uint64_t revision=0,lastUse=0; };
    struct SpriteVersions { std::vector<SpriteVersion> versions; size_t current=0; };
    struct SpriteBuffer {
        SpriteStreamHistory history;
        SpriteVersions transforms,appearances;
        bool alive=false,mayHaveSdf=true;
    };
    std::vector<SpriteBuffer> m_sprites;
    VkPipeline spritePipelineFor(VkFormat format,BlendMode blend,std::uint8_t variant);
    std::vector<FastPipeline> m_spritePipelines, m_indexedPipelines;

    // Ekran görüntüsü
    bool m_captureRequested = false;
    std::vector<unsigned char> m_captureData;
    int  m_captureWidth = 0, m_captureHeight = 0;
};
