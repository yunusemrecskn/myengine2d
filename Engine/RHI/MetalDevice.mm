#include "RHI/MetalDevice.h"
#include "RHI/MetalCommands.h"
#include "RHI/TextureBounds.h"
#include "RHI/ScissorBounds.h"
#include "RHI/ResourceSlots.h"
#include "RHI/SpriteStreams.h"
#include "RHI/TiledLights.h"
#include "RHI/IndexedTextures.h"
#include <unordered_map>
#include "RHI/GpuCulling.h"
#include "Core/Log.h"

#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

#include <SDL2/SDL.h>
#include <SDL2/SDL_metal.h>

#include <glm/glm.hpp>
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstring>
#include <cmath>
#include <cstdlib>
#include <new>
#include <string>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  Metal batch shader: tek .metal kaynak, offline metallib + runtime fallback
//
//  Quad başına TEK instance (QuadInstance, 64 bayt) okunur; dört köşeyi vertex
//  shader üretir. Instance düzeni pipeline'daki MTLVertexDescriptor ile
//  tanımlanır (bkz. pipelineFor) ve RHITypes.h'deki static_assert'lerle
//  kilitlidir. Renkler UChar4Normalized ile DONANIMDA normalize edilir;
//  GL (GL_UNSIGNED_BYTE normalized) ve Vulkan (R8G8B8A8_UNORM) ile aynı sonuç.
//
//  Mevcut fragment renk hesabı half kullanır; geometri/UV ve hassas ışık
//  hesabı float kalır. Performans ve görüntü farkları native testlerle ölçülür.
//  UV'ler tam hassasiyette kalır (büyük atlaslarda örnekleme kaymasın).
//
//  İki backend farkı burada kapatılır:
//   • Derinlik: GL clip-space z ∈ [-w, w], Metal'de [0, w] → z = (z + w) * 0.5
//   • Y ekseni: Metal doku satır 0'ı NDC y=+1'e yazar, GL ise y=-1'e. Offscreen
//     hedeflerde u_FlipY = -1 ile GL'in satır düzeni birebir taklit edilir;
//     böylece editör viewport'u her backend'de aynı UV'lerle gösterilir.
// ══════════════════════════════════════════════════════════════════════════════
#include "metal_shader_source.h"
#ifdef MYENGINE_METAL_OFFLINE
#include "metal_shader_library.h"
#endif

#include "RHI/MetalPipelines.h"

namespace {

// Opt-in native fault injection; the selected operation consumes the hook.
bool metalFault(const char* operation) {
    const char* requested=std::getenv("MYENGINE_METAL_FAIL");
    if(!requested || std::strcmp(requested,operation)) return false;
    SDL_setenv("MYENGINE_METAL_FAIL","",1);
    LOG_WARN("Metal injected failure: " << operation);
    return true;
}

id<MTLLibrary> loadMetalLibrary(id<MTLDevice> device,int variant,NSError** error) {
#ifdef MYENGINE_METAL_OFFLINE
    const unsigned char* bytes=variant==1?kMetalLibrary_ordinary:variant==2?kMetalLibrary_indexed:variant==3?kMetalLibrary_cull:variant==4?kMetalLibrary_bloom:kMetalLibrary_batch;
    const size_t size=variant==1?sizeof(kMetalLibrary_ordinary):variant==2?sizeof(kMetalLibrary_indexed):variant==3?sizeof(kMetalLibrary_cull):variant==4?sizeof(kMetalLibrary_bloom):sizeof(kMetalLibrary_batch);
    dispatch_data_t data=dispatch_data_create(bytes,size,nullptr,DISPATCH_DATA_DESTRUCTOR_DEFAULT);
    id<MTLLibrary> library=[device newLibraryWithData:data error:error];
    if(library) return library;
    LOG_WARN("Metal offline library unavailable; compiling the same source at runtime");
    if(error) *error=nil;
#endif
    NSString* source=variant==1?[@"#define MYENGINE_ORDINARY_SPRITES 1\n" stringByAppendingString:kMetalShaderSource]:
        variant==2?[@"#define MYENGINE_INDEXED_TEXTURES 1\n" stringByAppendingString:kMetalShaderSource]:
        variant==3?kCullMetalSource:variant==4?kBloomMetalSource:kMetalShaderSource;
    return [device newLibraryWithSource:source options:[MTLCompileOptions new] error:error];
}

constexpr NSUInteger kMaxFramesInFlight = 3;

// Instance arenasının parça boyutu: dört dolu batch sığar. Bir kare daha
// fazlasına ihtiyaç duyarsa arena yeni parça ekleyerek büyür (küçülmez).
constexpr NSUInteger kArenaChunkBytes =
    static_cast<NSUInteger>(4 * RHI::kMaxInstanceBytesPerBatch);
// Batch'lerin arena içindeki başlangıç hizası (setVertexBuffer ofseti).
constexpr NSUInteger kArenaAlignment = 256;

struct MetalUniforms {
    glm::mat4 viewProjection;
    float     flipY;
    float     _pad[3];
};
using PostUniforms = ::PostUniforms;   // RHITypes.h (shader'larla aynı düzen)

// BlendMode → Metal karışım durumu (kaynak ön-çarpılmış). GL ve Vulkan
// backend'lerindeki tablolarla birebir aynıdır.
void applyBlend(MTLRenderPipelineColorAttachmentDescriptor* att, BlendMode mode) {
    att.blendingEnabled     = YES;
    att.rgbBlendOperation   = MTLBlendOperationAdd;
    att.alphaBlendOperation = MTLBlendOperationAdd;
    switch (mode) {
    case BlendMode::Add:
        att.sourceRGBBlendFactor        = MTLBlendFactorOne;
        att.destinationRGBBlendFactor   = MTLBlendFactorOne;
        att.sourceAlphaBlendFactor      = MTLBlendFactorOne;
        att.destinationAlphaBlendFactor = MTLBlendFactorOne;
        break;
    case BlendMode::Subtract:
        att.rgbBlendOperation           = MTLBlendOperationReverseSubtract;
        att.sourceRGBBlendFactor        = MTLBlendFactorOne;
        att.destinationRGBBlendFactor   = MTLBlendFactorOne;
        att.sourceAlphaBlendFactor      = MTLBlendFactorZero;
        att.destinationAlphaBlendFactor = MTLBlendFactorOne;
        break;
    case BlendMode::Multiply:
        att.sourceRGBBlendFactor        = MTLBlendFactorDestinationColor;
        att.destinationRGBBlendFactor   = MTLBlendFactorOneMinusSourceAlpha;
        att.sourceAlphaBlendFactor      = MTLBlendFactorZero;
        att.destinationAlphaBlendFactor = MTLBlendFactorOne;
        break;
    case BlendMode::Mix:
    default:
        att.sourceRGBBlendFactor        = MTLBlendFactorOne;
        att.destinationRGBBlendFactor   = MTLBlendFactorOneMinusSourceAlpha;
        att.sourceAlphaBlendFactor      = MTLBlendFactorOne;
        att.destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
        break;
    }
}

MTLSamplerAddressMode addressFor(TextureWrap wrap) {
    switch (wrap) {
    case TextureWrap::Repeat: return MTLSamplerAddressModeRepeat;
    case TextureWrap::Mirror: return MTLSamplerAddressModeMirrorRepeat;
    default:                  return MTLSamplerAddressModeClampToEdge;
    }
}

}  // namespace

// ══════════════════════════════════════════════════════════════════════════════
class MetalDevice final : public GraphicsDevice {
public:
    ~MetalDevice() override { shutdown(); }

    RenderBackend backend() const override { return RenderBackend::Metal; }
    const char*   deviceName() const override { return m_deviceName.c_str(); }
    const char* presentationMode() const override { return m_layer.displaySyncEnabled ? "display-synchronized" : "immediate"; }

    bool init(SDL_Window* window, bool vsync) override;
    void shutdown() override;
    void onResize(int drawableWidth, int drawableHeight) override;

    bool beginFrame(bool present = true) override;
    bool waitIdle() override;
    void endFrame() override;
    bool isFrameActive() const override {return m_frameActive;}
    bool rasterBloomEnabled() const {
        const auto mode=std::getenv("MYENGINE_METAL_BLOOM");
        return mode && *mode?std::strcmp(mode,"raster")==0:m_rasterBloom;
    }

    void bindRenderTarget(RenderTargetHandle target) override;
    void clear(float r, float g, float b, float a) override;
    void cancelPendingClear() override { if (!m_encoder) m_pendingClear = false; }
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
        if (target == kDefaultRenderTarget) {
            width = m_drawableWidth;
            height = m_drawableHeight;
            return width > 0 && height > 0;
        }
        const size_t index = m_targetSlots.index(target);
        if (index >= m_targets.size() || !m_targets[index].inUse) return false;
        width = m_targets[index].width;
        height = m_targets[index].height;
        return true;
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
    // Yakalama için sonraki yüzeyler okunabilir (framebufferOnly = NO) istenir;
    // yakalama bitince katman yeniden yalnız-çizim moduna döner.
    void               requestBackbufferCapture() override {
        m_captureRequested = true;
        if (m_layer) m_layer.framebufferOnly = NO;
    }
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
    std::uint64_t maxBufferBytes() const override { return m_device ? m_device.maxBufferLength : 0; }
    // Supported macOS Metal families guarantee at least 16k 2D images.
    // Keep this usable ceiling conservative even on newer 32k families.
    std::uint32_t maxTextureDimension() const override { return m_device ? 16384u : 0u; }
    bool supportsSpriteOrdering() const override { return maxSpriteOrderingRecords() != 0; }
    size_t maxSpriteOrderingRecords() const override {
        return m_device ? RHI::spriteOrderingLimit(m_device.maxBufferLength) : 0;
    }
    void submitOrderedSprites(const RetainedDrawDesc&,InstanceBufferHandle) override;
    InstanceBufferHandle createSpriteBuffer(const SpriteStreamUpdate& update) override;
    void updateSpriteBuffer(InstanceBufferHandle buffer,const SpriteStreamUpdate& update) override;
    void destroySpriteBuffer(InstanceBufferHandle buffer) override;
    void submitSpriteBuffer(const RetainedDrawDesc& desc) override;
    bool supportsIndexedSprites() const override { return m_indexedEncoder!=nil; }
    void submitIndexedSprites(const RetainedDrawDesc& desc) override;
    bool supportsGpuCulling() const override { return m_cullPipeline != nil; }
    void submitCulled(const RetainedDrawDesc& desc, const glm::vec4& bounds) override;
    ShaderHandle createShader(const ShaderDesc& desc, std::string& error) override;
    void         destroyShader(ShaderHandle shader) override;
    void drawFullscreen(const FullscreenDesc& desc) override;
    bool downsampleBloom(const BloomDownsampleDesc& desc) override;
    RenderTargetHandle createStorageRenderTarget(int w,int h,RenderTargetFormat f) override { return createRenderTargetWithUsage(w,h,f,true); }
    RenderTargetHandle createRenderTargetWithUsage(int w,int h,RenderTargetFormat f,bool storage);
    double drawableWaitMs() const override { return m_drawableWaitMs; }
    float lastGpuFrameMs() const override { return m_gpuFrameMs.load(std::memory_order_relaxed); }
    std::uint64_t recordingFrame() const override { return frameNumber() + (m_frameActive ? 0 : 1); }
    std::uint64_t completedFrame() const override { return m_completedSerial.load(); }

    NativeDeviceInfo nativeInfo() const override;
    bool           beginNativePass(NativePass& out) override;
    bool           beginNativePass(NativePass& out,const NativeTextureRead* reads,size_t count) override;
    void           nativeStateChanged() override;
    bool           nativeTexture(TextureHandle texture, NativeTexture& out) const override;

private:
    struct TextureEntry {
        id<MTLTexture>      texture = nil;
        id<MTLSamplerState> sampler = nil;
        TextureFilter       filter  = TextureFilter::LinearMipmap;   // oluşturulurkenki
        bool                mips    = false;
        bool                inUse   = false;
        bool solidWhite=false;
    };
    struct TargetEntry {
        TextureHandle  color  = kInvalidTexture;
        MTLPixelFormat format = MTLPixelFormatRGBA8Unorm;
        int  width  = 0;
        int  height = 0;
        bool inUse  = false;
    };

    // Pencerenin çizim yüzeyini (drawable) ilk gerçekten gerektiği anda alır.
    // nextDrawable, pencere sunucusu bir yüzey bırakana kadar CPU'yu bekletir;
    // karenin başında değil de ilk ekran çiziminde almak, o ana kadarki CPU
    // işinin (sahne hazırlığı, offscreen hedefler) bu bekleyişle örtüşmesini
    // sağlar (Apple: "acquire the drawable as late as possible").
    bool acquireDrawable();
    // Tembel render pass: gerçek encoder ilk clear/draw çağrısında açılır.
    void ensureEncoder(bool discard=false);
    void endEncoder();
    void flushPendingClear();
    // Encoder'a en son bağlanan durumu unutur (yeni encoder, ImGui çizimi).
    void resetBindingCache();

    id<MTLTexture>            targetTexture(RenderTargetHandle target) const;
    MTLPixelFormat            targetPixelFormat(RenderTargetHandle target) const;
    // Batch pipeline'ı; shader ≠ 0 → kullanıcı shader'ının fragment'ı.
    id<MTLRenderPipelineState> pipelineFor(MTLPixelFormat format, BlendMode blend,
                                           ShaderHandle shader = kDefaultShader, std::uint8_t variant = 0);
    // Pipeline oluşturur (mesh: MeshVertex köşeleri, değilse QuadInstance).
    // vertex ≠ nil: kullanıcı shader'ının köşe aşaması (vertex()).
    id<MTLRenderPipelineState> buildPipeline(MTLPixelFormat format, BlendMode blend, bool mesh,
                                             id<MTLFunction> fragment, std::string* error,
                                             id<MTLFunction> vertex = nil, bool builtinFragment = false, bool sprite = false, bool ordered = false, bool packed = false);
    id<MTLRenderPipelineState> postPipelineFor(MTLPixelFormat format,bool additive,PostPass pass=PostPass::Copy,std::uint32_t features=0);
    // Örnekleme kodu (≠ 0) için sampler durumu (önbellekli).
    id<MTLSamplerState>        samplerFor(const TextureEntry& entry, SamplerCode code);
    // Encoder'a pipeline, instance tamponu, uniform ve doku/sampler kümesini
    // bağlayıp quadCount instance çizer (batch ve kalıcı çizim ortak yolu).
    void drawInstances(id<MTLBuffer> buffer, NSUInteger offset, size_t quadCount,
                       const TextureHandle* textures, size_t textureCount,
                       const SamplerCode* samplers, BlendMode blend,
                       const glm::mat4& viewProjection,
                       const LightingUniforms* lighting, std::uint64_t lightingRevision,
                       ShaderHandle shader, std::uint16_t textureMask);
    // Pipeline, köşe tamponu (0), VP (1), aydınlatma ve doku/sampler kümesini
    // bağlar — çizim çağrısı çağıranındır (quad: instanced, mesh: indeksli).
    bool bindDrawState(id<MTLRenderPipelineState> pso, id<MTLBuffer> vertexBuffer,
                       NSUInteger vertexOffset, const TextureHandle* textures,
                       size_t textureCount, const SamplerCode* samplers,
                       const glm::mat4& viewProjection,
                       const LightingUniforms* lighting, std::uint64_t lightingRevision,
                       bool customVertexStage = false,bool skipLighting=false,bool skipTextures=false);
    id<MTLRenderPipelineState> meshPipelineFor(MTLPixelFormat format, BlendMode blend,
                                               ShaderHandle shader = kDefaultShader);
    MTLRenderPassDescriptor*  passDescriptorFor(RenderTargetHandle target,
                                                bool useClear) const;
    // Bu karenin arenasından `bytes` kadar yer ayırır; buffer ve ofseti döner.
    void*                     allocInstances(size_t bytes, __strong id<MTLBuffer>& outBuffer,
                                             NSUInteger& outOffset);
    TextureHandle             storeTexture(id<MTLTexture> tex, id<MTLSamplerState> smp,
                                           TextureFilter filter, bool mips);
    // Geçerli tanıtıcının kaydı; yok ya da bayatsa (yuvası başka dokuya
    // verilmiş) nullptr.
    TextureEntry*             findTexture(TextureHandle handle);
    const TextureEntry*       findTexture(TextureHandle handle) const;

    SDL_Window*            m_window     = nullptr;
    SDL_MetalView          m_view       = nullptr;
    CAMetalLayer*          m_layer      = nil;
    id<MTLDevice>          m_device     = nil;
    id<MTLCommandQueue>    m_queue      = nil;
    id<MTLLibrary>         m_library    = nil;
    MetalNative::PipelineCompiler m_pipelineCompiler;
    id<MTLLibrary>         m_spriteLibrary = nil;
    id<MTLComputePipelineState> m_cullPipeline = nil;
    id<MTLComputePipelineState> m_bloomPipeline = nil;
    bool m_bloomAttempted = false;
    bool m_rasterBloom=false;
    id<MTLRenderPipelineState> m_bloomRasterPSO[2]={nil,nil};
    bool rasterBloom(const BloomDownsampleDesc& desc,id<MTLTexture> source,id<MTLTexture> __strong const* targets);
    id<MTLBuffer>          m_indexBuffer = nil;
    dispatch_semaphore_t   m_frameSemaphore = nullptr;
    NSUInteger m_framesInFlight = kMaxFramesInFlight;
    std::string            m_deviceName = "Metal";

    // Kare durumu
    id<MTLCommandBuffer>        m_commandBuffer = nil;
    id<CAMetalDrawable>         m_drawable      = nil;
    MetalNative::RenderEncoder m_encoder;
#if MYENGINE_HAS_METAL4_SDK
    std::unique_ptr<MetalNative::Metal4Stream> m_metal4;
#endif
    id<MTLCommandBuffer> legacyFrameCommand();
    MetalNative::ComputeEncoder computeEncoder(bool vertexOutput=false);
    MetalNative::TransferEncoder transferEncoder(id<MTLCommandBuffer> outside=nil);
    bool m_nativeTransfers=true;
    MetalFrameDiagnostics m_diagnostics;
    friend MetalFrameDiagnostics metalFrameDiagnostics(const GraphicsDevice& device);
    id<MTLCommandBuffer> transferCommand();
    void submitTransfer(id<MTLCommandBuffer> command);
    uint64_t m_frameSubmissionStart=0;
    uint64_t m_framePipelineStart=0;
    bool  m_frameActive     = false;
    bool  m_drawableTouched = false;   // bu kare backbuffer'a hiç yazıldı mı?
    bool  m_drawableFailed  = false;   // bu karede yüzey alınamadı (pencere gizli)
    bool  m_lastFrameNoDrawable = false;
    bool  m_pendingClear    = false;
    MTLClearColor m_clearColor = MTLClearColorMake(0, 0, 0, 1);

    RenderTargetHandle m_currentTarget = kDefaultRenderTarget;
    MTLViewport        m_viewport{};
    bool               m_viewportSet = false;
    MTLScissorRect     m_scissor{};
    bool               m_scissorSet = false;   // makas açık (setScissor)

    // Instance arenası — uçuştaki her kare yuvası için ayrı. Batch'ler büyük
    // paylaşımlı buffer parçalarından ofsetle alt tahsis edilir; yuva
    // beginFrame'de sıfırlanır. Semaphore, yuvanın önceki kullanıcısı olan
    // karenin GPU'da bittiğini garanti eder → okunan veri üzerine yazılmaz.
    struct FrameArena {
        std::vector<id<MTLBuffer>> chunks;
        size_t chunk  = 0;   // yazılan parça
        size_t offset = 0;   // o parçadaki yazma konumu
    };
    FrameArena m_arenas[kMaxFramesInFlight];
    NSUInteger m_frameIndex = 0;

    // Encoder bağlama önbelleği: aynı PSO/buffer/doku kümesi tekrar kurulmaz.
    // Encoder yenilenince ve ImGui aynı encoder'a çizdikten sonra sıfırlanır.
    // Dokular zayıf tutulur: encoder'a bağlanan kaynağı komut buffer'ı zaten
    // tutar, yani kare içinde adres yeniden kullanılamaz.
    id<MTLRenderPipelineState> m_boundPipeline = nil;
    id<MTLBuffer>              m_boundInstanceBuffer = nil;
    bool                       m_texturesBound = false;
    bool                       m_lightingBound = false;
    bool m_uniformsBound = false;
    MetalUniforms m_boundUniforms{};
    bool m_textureInputsCached=false,m_vertexTexturesBound=false;
    uint64_t m_boundTextureRevision=0;
    size_t m_boundTextureCount=0;
    std::array<TextureHandle,RHI::kMaxBatchTextures> m_boundTextureInputs{};
    std::array<SamplerCode,RHI::kMaxBatchTextures> m_boundSamplerInputs{};
    std::uint64_t              m_boundLightingKey = 0;
    __unsafe_unretained id<MTLTexture>      m_boundTextures[RHI::kMaxBatchTextures] = {};
    __unsafe_unretained id<MTLSamplerState> m_boundSamplers[RHI::kMaxBatchTextures] = {};

    std::vector<TextureEntry> m_textures;
    // A UI command can store the raw texture before beginFrame and replace or
    // delete its public handle before encoding. Hold that physical version for
    // the prospective frame, then until its GPU slot is safe to reuse.
    NSHashTable* m_pendingNativePins=nil;
    NSHashTable* m_nativePins[kMaxFramesInFlight]={};
    std::vector<id<MTLCommandBuffer>> m_uploads;
    // Outside-frame copies share a bounded submission. Each copy keeps its
    // own tracked blit encoder, including repeated updates and mip generation.
    id<MTLCommandBuffer> m_uploadBatch=nil;
    size_t m_uploadBatchBytes=0,m_uploadBatchCopies=0;
    id<MTLCommandBuffer> uploadCommand(size_t bytes);
    void finishUpload(size_t bytes);
    void flushUploads();
    bool collectUploads(bool wait=false);
    std::vector<TargetEntry>  m_targets;
    struct AsyncReadback {
        id<MTLBuffer> staging=nil;
        id<MTLTexture> source=nil;
        id<MTLCommandBuffer> command=nil;
    };
    RHI::ReadbackQueue<AsyncReadback> m_readbacks;
    void releaseReadback(AsyncReadback& job);
    RHI::ReadbackState readbackState(const AsyncReadback& job);
    // Kalıcı instance tamponları: handle = index + 1; nil = boş yuva. Güncelleme
    // yeni MTLBuffer ayırır — eskisini uçuştaki komut buffer'ları tutar (ARC).
    struct RetainedVersion { id<MTLBuffer> buffer = nil; std::uint64_t lastUse = 0; };
    struct RetainedBuffer {
        id<MTLBuffer> buffer = nil;
        size_t count = 0;
        std::uint64_t lastUse = 0;
        std::vector<RetainedVersion> previous;
    };
    std::atomic<std::uint64_t> m_completedSerial{0};
    std::vector<RetainedBuffer> m_retained;
    RHI::ResourceSlots m_retainedSlots,m_spriteSlots,m_targetSlots,m_shaderSlots,m_textureSlots;
    struct SpriteVersion { id<MTLBuffer> buffer=nil; size_t capacity=0; std::uint64_t revision=0,lastUse=0; };
    struct SpriteVersions { std::vector<SpriteVersion> versions; size_t current=0; };
    struct SpriteBuffer { SpriteStreamHistory history; SpriteVersions transforms,appearances; bool alive=false,mayHaveSdf=false; };
    bool m_fastSprites=false;
    bool m_linearSprites=false;
    id<MTLBuffer> m_linearIndices=nil;
    size_t m_linearCapacity=0;
    void drawSpriteGeometry(size_t count,bool linear);
    uint8_t spriteVariant(const RetainedDrawDesc&,const SpriteBuffer&,bool ordered=false) const;
    std::vector<SpriteBuffer> m_sprites;
    id<MTLRenderPipelineState> spritePipelineFor(MTLPixelFormat format,BlendMode blend,std::uint8_t variant,bool linear=false);
    struct PipelineEntry {
        MTLPixelFormat             format;
        BlendMode                  blend;
        ShaderHandle               shader;
        id<MTLRenderPipelineState> pso;
    };
    // Kullanıcı shader'ları: handle = index + 1; nil fragment = boş yuva.
    struct CustomShader {
        id<MTLLibrary>  library  = nil;
        id<MTLFunction> fragment = nil;
        // vertex() varsa: [0] quad, [1] mesh (SPIRV-Cross ayrı kaynak üretir).
        id<MTLLibrary>  vertexLibrary[2] = { nil, nil };
        id<MTLFunction> vertex[2]        = { nil, nil };
    };
    std::vector<CustomShader> m_shaders;
    id<MTLFunction> customFragment(ShaderHandle shader) const;
    id<MTLFunction> customVertex(ShaderHandle shader, bool mesh) const;
    std::vector<PipelineEntry> m_pipelines;
    struct FastPipeline { MTLPixelFormat format; BlendMode blend; std::uint16_t variant; id<MTLRenderPipelineState> pso; };
    std::vector<FastPipeline> m_fastPipelines;
    std::vector<FastPipeline> m_spritePipelines,m_indexedPipelines;
    id<MTLLibrary> m_indexedLibrary=nil;
    id<MTLFunction> m_indexedFunctions[3]={nil,nil,nil};
    id<MTLArgumentEncoder> m_indexedEncoder=nil;
    struct IndexedTable {
        id<MTLBuffer> arguments=nil;
        std::array<id<MTLResource>,IndexedTextures::Count> resources{};
        std::array<id<MTLSamplerState>,IndexedTextures::Count> samplers{};
    };
    std::unordered_map<IndexedTextures::Key,IndexedTable,IndexedTextures::Hash> m_indexedTables[kMaxFramesInFlight];
    uint64_t m_indexedTextureRevision=0, m_indexedFrameRevision[kMaxFramesInFlight]={};
    struct PostPipelineEntry {
        MTLPixelFormat             format;
        bool                       additive;
        PostPass pass;
        std::uint32_t features;
        id<MTLRenderPipelineState> pso;
    };
    std::vector<PostPipelineEntry> m_postPipelines;
    std::vector<PipelineEntry>     m_meshPipelines;
    double m_drawableWaitMs = 0.0;   // nextDrawable beklemesi (artan sayaç)
    // Sampler durumları: (filtre 3 × kenar 3 × mipmap 2); nil = henüz yok.
    static constexpr size_t kSamplerSlots = 18;
    id<MTLSamplerState> m_samplers[kSamplerSlots] = {};

    int  m_drawableWidth  = 0;
    int  m_drawableHeight = 0;

    // Ekran görüntüsü. Sunulan drawable'ın dokusuna güçlü referans tutuyoruz:
    // endFrame'den sonra m_drawable bırakılır ama doku okunabilir kalmalıdır.
    std::atomic<float> m_gpuFrameMs{ -1.f };   // tamamlanma işleyicisi yazar

    bool m_captureRequested = false;
    id<MTLTexture> m_lastPresented = nil;
    std::vector<unsigned char> m_captureData;
    int  m_captureWidth = 0, m_captureHeight = 0;
};

// ══════════════════════════════════════════════════════════════════════════════
//  Yaşam döngüsü
// ══════════════════════════════════════════════════════════════════════════════
bool MetalDevice::init(SDL_Window* window, bool vsync) {
    const char* requestedAPI=std::getenv("MYENGINE_METAL_API");
    const std::string api=requestedAPI?requestedAPI:"auto";
    if(api!="auto" && api!="legacy" && api!="metal4") {
        LOG_ERROR("Invalid MYENGINE_METAL_API: " << api);return false;
    }
    const char* spritePath=std::getenv("MYENGINE_METAL_SPRITE_PATH");
    if(spritePath && std::strcmp(spritePath,"reference") && std::strcmp(spritePath,"auto")) {
        LOG_ERROR("Invalid MYENGINE_METAL_SPRITE_PATH");return false;
    }
    m_fastSprites=spritePath && !std::strcmp(spritePath,"auto");
    const auto fetch=std::getenv("MYENGINE_METAL_SPRITE_FETCH");
    if(fetch && std::strcmp(fetch,"linear") && std::strcmp(fetch,"instanced")) {LOG_ERROR("Invalid MYENGINE_METAL_SPRITE_FETCH");return false;}
    m_linearSprites=fetch && !std::strcmp(fetch,"linear");
    const auto bloom=std::getenv("MYENGINE_METAL_BLOOM");
    if(bloom && std::strcmp(bloom,"raster") && std::strcmp(bloom,"compute")) {LOG_ERROR("Invalid MYENGINE_METAL_BLOOM");return false;}
    m_rasterBloom=bloom && !std::strcmp(bloom,"raster");
    const auto transfers=std::getenv("MYENGINE_METAL_TRANSFERS");
    if(transfers && std::strcmp(transfers,"native") && std::strcmp(transfers,"legacy")) {LOG_ERROR("Invalid MYENGINE_METAL_TRANSFERS");return false;}
    m_nativeTransfers=!transfers || !std::strcmp(transfers,"native");
    m_framesInFlight = resolveFrameDepth(3);
    m_readbacks.configure(readbackLimits());
    @autoreleasepool {
        m_window = window;

        m_view = SDL_Metal_CreateView(window);
        if (!m_view) {
            LOG_ERROR("SDL_Metal_CreateView başarısız: " << SDL_GetError());
            return false;
        }
        m_layer = (__bridge CAMetalLayer*)SDL_Metal_GetLayer(m_view);
        if (!m_layer) {
            LOG_ERROR("CAMetalLayer alınamadı.");
            return false;
        }

        m_device = MTLCreateSystemDefaultDevice();
        if (!m_device) {
            LOG_ERROR("Metal cihazı bulunamadı.");
            return false;
        }

        std::uint64_t shaderHash=1469598103934665603ull;
        for(NSString* source in @[kMetalShaderSource,kCullMetalSource,kBloomMetalSource])
            for(const unsigned char* c=(const unsigned char*)source.UTF8String;*c;++c) shaderHash=(shaderHash^*c)*1099511628211ull;
#ifdef MYENGINE_METAL_OFFLINE
        for(const auto bytes:{std::make_pair(kMetalLibrary_batch,sizeof(kMetalLibrary_batch)),std::make_pair(kMetalLibrary_ordinary,sizeof(kMetalLibrary_ordinary)),
                              std::make_pair(kMetalLibrary_indexed,sizeof(kMetalLibrary_indexed)),std::make_pair(kMetalLibrary_cull,sizeof(kMetalLibrary_cull)),std::make_pair(kMetalLibrary_bloom,sizeof(kMetalLibrary_bloom))})
            for(size_t i=0;i<bytes.second;++i) shaderHash=(shaderHash^bytes.first[i])*1099511628211ull;
#endif
        if(!m_pipelineCompiler.init(m_device,api=="metal4",shaderHash)) return false;

        if(m_device.argumentBuffersSupport==MTLArgumentBuffersTier2 && m_device.maxArgumentBufferSamplerCount>=IndexedTextures::Count) {
            NSError* error=nil;
            m_indexedLibrary=loadMetalLibrary(m_device,2,&error);
            for(int i=0;i<2 && m_indexedLibrary;++i) {
                auto values=[MTLFunctionConstantValues new];bool unlit=i!=0;
                [values setConstantValue:&unlit type:MTLDataTypeBool atIndex:0];
                m_indexedFunctions[i]=m_pipelineCompiler.function(m_indexedLibrary,@"fs_indexed",values,&error);
            }
            m_indexedFunctions[2]=m_pipelineCompiler.function(m_indexedLibrary,@"fs_indexed_packed");
            if(m_indexedFunctions[0] && m_indexedFunctions[1])
                m_indexedEncoder=[m_indexedFunctions[1] newArgumentEncoderWithBufferIndex:1];
            if(!m_indexedEncoder) LOG_WARN("Metal indexed sprites unavailable: " << (error?error.localizedDescription.UTF8String:"argument encoder unavailable"));
        }

        m_layer.device = m_device;
        m_layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
        // Yalnız-çizim yüzeyi: Apple GPU'ları onu kayıpsız sıkıştırır; harmanlama
        // ağırlıklı (overdraw) sahnelerde bant genişliğini belirgin düşürür.
        // Ekran görüntüsü istenince geçici olarak kapatılır (bkz.
        // requestBackbufferCapture).
        m_layer.framebufferOnly = YES;
        // displaySyncEnabled = NO → vsync kapalı (present hemen döner).
        m_layer.displaySyncEnabled = vsync ? YES : NO;

        m_queue = [m_device newCommandQueue];
        if (!m_queue) {
            LOG_ERROR("Metal command queue oluşturulamadı.");
            return false;
        }
        const auto pinOptions=NSPointerFunctionsStrongMemory|NSPointerFunctionsObjectPointerPersonality;
        m_pendingNativePins=[NSHashTable hashTableWithOptions:pinOptions];
        if(!m_pendingNativePins) return false;
        for(auto& pins:m_nativePins) {
            pins=[NSHashTable hashTableWithOptions:pinOptions];
            if(!pins) return false;
        }
        if(api=="metal4") {
#if MYENGINE_HAS_METAL4_SDK
            if(@available(macOS 26.0,*)) {
                if([m_device supportsFamily:MTLGPUFamilyMetal4]) {
                    m_metal4=std::make_unique<MetalNative::Metal4Stream>();
                    if(!m_metal4->init(m_device,m_queue,m_layer)) return false;
                }
            }
            if(!m_metal4)
#endif
            {LOG_ERROR("Metal 4 requested but unavailable on this SDK/OS/device");return false;}
        }

        NSError* error = nil;
        m_library=loadMetalLibrary(m_device,0,&error);
        if (!m_library) {
            LOG_ERROR("Metal shader derlenemedi: "
                      << (error ? error.localizedDescription.UTF8String : "?"));
            return false;
        }

        // Tek quad'ın index deseni (0,1,2, 2,3,0) — bütün instance'lar paylaşır.
        m_indexBuffer = [m_device newBufferWithBytes:RHI::kQuadIndices
                                              length:sizeof(RHI::kQuadIndices)
                                             options:MTLResourceStorageModeShared];
        if(!m_indexBuffer) return false;
#if MYENGINE_HAS_METAL4_SDK
        if(m_metal4) m_metal4->persist(m_indexBuffer);
#endif

        m_frameSemaphore = dispatch_semaphore_create(m_framesInFlight);
        id<MTLLibrary> cullLibrary = loadMetalLibrary(m_device,3,&error);
        if (!cullLibrary) { LOG_ERROR("Metal culling shader: " << error.localizedDescription.UTF8String); return false; }
        m_cullPipeline = m_pipelineCompiler.compute(m_pipelineCompiler.function(cullLibrary,@"compactSprites"),&error);
#if MYENGINE_HAS_METAL4_SDK
        if(m_metal4) m_metal4->persist(m_cullPipeline);
#endif
        if (!m_cullPipeline) { LOG_ERROR("Metal culling pipeline unavailable"); return false; }
        if (m_cullPipeline.maxTotalThreadsPerThreadgroup < 256) m_cullPipeline = nil;

        SDL_Metal_GetDrawableSize(window, &m_drawableWidth, &m_drawableHeight);
        m_layer.drawableSize = CGSizeMake(m_drawableWidth, m_drawableHeight);

        for (auto format : {MTLPixelFormatBGRA8Unorm, MTLPixelFormatRGBA8Unorm, MTLPixelFormatRGBA16Float}) {
            for (auto blend : {BlendMode::Mix, BlendMode::Add, BlendMode::Subtract, BlendMode::Multiply}) {
                for (std::uint8_t variant = 0; variant < 4; ++variant)
                    if (!pipelineFor(format, blend, kDefaultShader, variant)) return false;
            }
        }
        m_deviceName = m_device.name.UTF8String;
        LOG_INFO("Metal sprite fetch: "<<(m_linearSprites?"linear":"instanced"));
        LOG_INFO("Metal bloom path: "<<(m_rasterBloom?"raster":"compute"));
#if MYENGINE_HAS_METAL4_SDK
        LOG_INFO("Metal frame transfers: "<<(m_metal4 && m_nativeTransfers?"native":"legacy"));
#else
        LOG_INFO("Metal frame transfers: legacy");
#endif

        LOG_INFO("RHI: Metal — " << m_deviceName);
        LOG_INFO("Metal runtime: api=" << (api=="metal4"?"metal4":"legacy")
                 << ", requested=" << api << ", depth=" << m_framesInFlight
                 << ", auto_promotion=pending-validation");
        LOG_INFO("Metal sprite path: " << (m_fastSprites?"optimized":"reference"));
        markResourceOwnerReady();
        return true;
    }
}

void MetalDevice::shutdown() {
    invalidateResourceOwners();
    @autoreleasepool {
        endEncoder();
        // Kare ortasında kapanış: beginFrame'in aldığı yuva hiç gönderilmeyen
        // komut tamponu yüzünden geri verilmezdi ve aşağıdaki bekleme kilitlenirdi.
        if (m_frameActive) {
#if MYENGINE_HAS_METAL4_SDK
            if(m_metal4) m_metal4->abort();
#endif
            m_commandBuffer = nil;
            m_drawable = nil;
            m_frameActive = false;
            if (m_frameSemaphore) dispatch_semaphore_signal(m_frameSemaphore);
        }

        // Uçuştaki kareler bitmeden kaynakları bırakma.
        if (m_frameSemaphore) {
            for (NSUInteger i = 0; i < m_framesInFlight; ++i)
                dispatch_semaphore_wait(m_frameSemaphore, DISPATCH_TIME_FOREVER);
            for (NSUInteger i = 0; i < m_framesInFlight; ++i)
                dispatch_semaphore_signal(m_frameSemaphore);
            m_frameSemaphore = nullptr;
        }

        // Readback command buffers are not frame-semaphore participants. Drain
        // them explicitly at teardown before releasing their buffers/textures.
        for(auto& pair:m_readbacks.entries()) if(pair.second.submitted && pair.second.native.command)
            [pair.second.native.command waitUntilCompleted];
        m_readbacks.clearAfterIdle([&](auto& job){releaseReadback(job);});
        collectUploads(true);
#if MYENGINE_HAS_METAL4_SDK
        if(m_metal4) {m_metal4->drain();m_metal4.reset();}
#endif
        m_textures.clear();
        m_pendingNativePins=nil;
        for(auto& pins:m_nativePins) pins=nil;
        m_targets.clear();
        m_retained.clear();
        m_sprites.clear();
        m_spritePipelines.clear();m_indexedPipelines.clear();
        for(auto& tables:m_indexedTables) tables.clear();
        m_indexedEncoder=nil;m_indexedFunctions[0]=m_indexedFunctions[1]=m_indexedFunctions[2]=nil;m_indexedLibrary=nil;
        m_spriteLibrary=nil;
        m_pipelines.clear();
        m_fastPipelines.clear();
        m_postPipelines.clear();
        m_meshPipelines.clear();
        m_shaders.clear();
        for (NSUInteger i = 0; i < kSamplerSlots; ++i) m_samplers[i] = nil;
        for (FrameArena& arena : m_arenas) arena = FrameArena{};
        resetBindingCache();

        m_commandBuffer = nil;
        m_drawable      = nil;
        m_lastPresented = nil;
        m_indexBuffer   = nil;m_linearIndices=nil;m_linearCapacity=0;
        m_pipelineCompiler.shutdown();
        m_library       = nil;
        m_cullPipeline  = nil;
        m_bloomPipeline = nil;m_bloomRasterPSO[0]=m_bloomRasterPSO[1]=nil;
        m_bloomAttempted = false;
        m_queue         = nil;
        m_device        = nil;
        m_layer         = nil;

        if (m_view) { SDL_Metal_DestroyView(m_view); m_view = nullptr; }
        m_window = nullptr;
    }
    m_retainedSlots.clear();m_spriteSlots.clear();m_targetSlots.clear();m_shaderSlots.clear();m_textureSlots.clear();
}

void MetalDevice::onResize(int drawableWidth, int drawableHeight) {
    m_drawableWidth  = drawableWidth;
    m_drawableHeight = drawableHeight;
    if (m_layer && drawableWidth > 0 && drawableHeight > 0)
        m_layer.drawableSize = CGSizeMake(drawableWidth, drawableHeight);
}

// ══════════════════════════════════════════════════════════════════════════════
//  Kare
// ══════════════════════════════════════════════════════════════════════════════
bool MetalDevice::beginFrame(bool present) {
    if (hasDeviceError()) return false;
    if (m_frameActive) return true;
    flushUploads();
    collectReadbacks();if(!collectUploads() || hasDeviceError()) return false;
    @autoreleasepool {
        const auto slotStart = measurementStart();
        dispatch_semaphore_wait(m_frameSemaphore, DISPATCH_TIME_FOREVER);
        const double slotWait = measurementElapsed(slotStart);

        // Yüzey normalde ilk ekran çiziminde alınır (acquireDrawable). Önceki
        // karede alınamadıysa (pencere gizli/simge) burada denenir; yine yoksa
        // kare atlanır ve çağıran kısa bir süre bekler — boşa dönen döngü olmaz.
        m_drawable = nil;
        if (present && m_lastFrameNoDrawable) {
            m_drawable = [m_layer nextDrawable];
            if (!m_drawable) {
                dispatch_semaphore_signal(m_frameSemaphore);
                return false;
            }
        }

        startMeasuredFrame(present);
        m_framePipelineStart=m_pipelineCompiler.creations;
        m_diagnostics={};m_diagnostics.available=true;
#if MYENGINE_HAS_METAL4_SDK
        m_diagnostics.nativeTransfers=bool(m_metal4) && m_nativeTransfers;
#endif
        m_frameCounters.slotWaitMs = slotWait;
        bool modern=false;
#if MYENGINE_HAS_METAL4_SDK
        modern=bool(m_metal4);
#endif
        m_commandBuffer=modern?nil:[m_queue commandBuffer];
        if (!modern && !m_commandBuffer) {
            deviceError();
            dispatch_semaphore_signal(m_frameSemaphore);
            return false;
        }
        m_frameActive     = true;
        m_drawableTouched = false;
        m_drawableFailed  = false;
        m_pendingClear    = false;
        m_currentTarget   = kDefaultRenderTarget;
        m_encoder = {};
        m_frameIndex      = (m_frameIndex + 1) % m_framesInFlight;
#if MYENGINE_HAS_METAL4_SDK
        if(m_metal4 && !m_metal4->begin(m_frameIndex,gpuTimestampsEnabled())) {
            m_frameActive=false;dispatch_semaphore_signal(m_frameSemaphore);deviceError();return false;
        }
        if(m_metal4) m_frameSubmissionStart=m_metal4->submissions();
        // A retry may have acquired the drawable before the frame slot was
        // initialized. It still needs Metal 4's drawable availability wait.
        if(m_metal4 && m_drawable) m_metal4->acquire(m_drawable);
#endif
        [m_nativePins[m_frameIndex] removeAllObjects];
        for(id texture in m_pendingNativePins) [m_nativePins[m_frameIndex] addObject:texture];
        [m_pendingNativePins removeAllObjects];
        // This slot's prior command buffer completed. Bound table cache
        // growth and release resources only at this safe reuse boundary.
        if(m_indexedFrameRevision[m_frameIndex]!=m_indexedTextureRevision || m_indexedTables[m_frameIndex].size()>128) {
            m_indexedTables[m_frameIndex].clear();
            m_indexedFrameRevision[m_frameIndex]=m_indexedTextureRevision;
        }
        m_arenas[m_frameIndex].chunk  = 0;
        m_arenas[m_frameIndex].offset = 0;
        resetBindingCache();
        setViewport(0, 0, m_drawableWidth, m_drawableHeight);
        return true;
    }
}

bool MetalDevice::waitIdle() {
    if (m_frameActive || !m_frameSemaphore) return false;
    for (NSUInteger i = 0; i < m_framesInFlight; ++i)
        dispatch_semaphore_wait(m_frameSemaphore, DISPATCH_TIME_FOREVER);
    for (NSUInteger i = 0; i < m_framesInFlight; ++i)
        dispatch_semaphore_signal(m_frameSemaphore);
    for(auto& pair:m_readbacks.entries()) if(pair.second.submitted && pair.second.native.command)
        [pair.second.native.command waitUntilCompleted];
#if MYENGINE_HAS_METAL4_SDK
    if(m_metal4) {m_metal4->drain();if(m_metal4->failed()) deviceError();}
#endif
    collectUploads(true);
    collectReadbacks();
    return !hasDeviceError();
}

id<MTLCommandBuffer> MetalDevice::legacyFrameCommand() {
#if MYENGINE_HAS_METAL4_SDK
    if(m_metal4) m_commandBuffer=m_metal4->legacy();
#endif
    return m_commandBuffer;
}

MetalNative::ComputeEncoder MetalDevice::computeEncoder(bool vertexOutput) {
    endEncoder();
    MetalNative::ComputeEncoder encoder;
#if MYENGINE_HAS_METAL4_SDK
    if(m_metal4) encoder=MetalNative::ComputeEncoder(*m_metal4,vertexOutput);else
#endif
    encoder=MetalNative::ComputeEncoder([legacyFrameCommand() computeCommandEncoder]);
    if(encoder) ++m_diagnostics.computeEncoders;
    return encoder;
}

MetalNative::TransferEncoder MetalDevice::transferEncoder(id<MTLCommandBuffer> outside) {
    if(outside) return MetalNative::TransferEncoder([outside blitCommandEncoder]);
    endEncoder();
    MetalNative::TransferEncoder encoder;
#if MYENGINE_HAS_METAL4_SDK
    if(m_metal4 && m_nativeTransfers) encoder=MetalNative::TransferEncoder(*m_metal4);else
#endif
    encoder=MetalNative::TransferEncoder([legacyFrameCommand() blitCommandEncoder]);
    if(encoder) ++m_diagnostics.transferEncoders;
    return encoder;
}

id<MTLCommandBuffer> MetalDevice::transferCommand() {
    // Readback or another external transfer must follow every pending upload.
    flushUploads();
    id<MTLCommandBuffer> command=[m_queue commandBuffer];
#if MYENGINE_HAS_METAL4_SDK
    if(m_metal4 && command) {endEncoder();m_metal4->prepareExternal(command);}
#endif
    return command;
}

void MetalDevice::submitTransfer(id<MTLCommandBuffer> command) {
#if MYENGINE_HAS_METAL4_SDK
    if(m_metal4) {endEncoder();m_metal4->submitExternal(command);return;}
#endif
    [command commit];
}

void MetalDevice::endFrame() {
    if(!m_frameActive) return;
    @autoreleasepool {
        flushPendingClear();endEncoder();
        if(!m_drawableTouched && acquireDrawable()) {
            auto desc=passDescriptorFor(kDefaultRenderTarget,true);
            MetalNative::RenderEncoder encoder;
#if MYENGINE_HAS_METAL4_SDK
            if(m_metal4) encoder=MetalNative::RenderEncoder(*m_metal4,desc);else
#endif
            encoder=MetalNative::RenderEncoder([m_commandBuffer renderCommandEncoderWithDescriptor:desc]);
            if(!encoder) deviceError();else {encoder.end();++m_frameCounters.renderPasses;}
        }
        // Copy the drawable before presentation, never from an already presented
        // surface. Only explicit capture waits on the CPU.
        id<MTLBuffer> capture=nil;
        const bool capturing=m_captureRequested && m_drawable && !m_drawable.texture.framebufferOnly;
        const NSUInteger width=capturing?m_drawable.texture.width:0,height=capturing?m_drawable.texture.height:0;
        if(capturing) {
            capture=[m_device newBufferWithLength:width*height*4 options:MTLResourceStorageModeShared];
            auto blit=capture?transferEncoder():MetalNative::TransferEncoder{};
            if(!capture || !blit) {deviceError();capture=nil;}
            else {
                blit.read(m_drawable.texture,MTLSizeMake(width,height,1),capture,width*4);
                blit.end();
            }
        }
        dispatch_semaphore_t sem=m_frameSemaphore;
        const auto serial=frameNumber();
        auto done=[this,serial,sem](bool failed,double gpu) {
            if(failed) {LOG_ERROR("Metal frame submission failed");deviceError();}
            if(gpuTimestampsEnabled()) {
                if(gpu>=0) m_gpuFrameMs.store(float(gpu),std::memory_order_relaxed);
                completeMeasuredFrame(serial,gpu);
            }
            auto previous=m_completedSerial.load();
            while(previous<serial && !m_completedSerial.compare_exchange_weak(previous,serial)) {}
            dispatch_semaphore_signal(sem);
        };
        const auto submitStart=measurementStart();
#if MYENGINE_HAS_METAL4_SDK
        if(m_metal4) {
            m_metal4->finish(m_drawable,done);
            m_frameCounters.queueSubmits=m_metal4->submissions()-m_frameSubmissionStart;
        } else
#endif
        {
            [m_commandBuffer addCompletedHandler:^(id<MTLCommandBuffer> command) {
                const double start=gpuTimestampsEnabled()?command.GPUStartTime:0,end=gpuTimestampsEnabled()?command.GPUEndTime:0;
                done(command.status==MTLCommandBufferStatusError,start>0 && end>=start?(end-start)*1000:-1);
            }];
            if(m_drawable) [m_commandBuffer presentDrawable:m_drawable];
            [m_commandBuffer commit];++m_frameCounters.queueSubmits;
        }
        m_frameCounters.submitMs=measurementElapsed(submitStart);
        m_frameCounters.pipelineCreations=m_pipelineCompiler.creations-m_framePipelineStart;
        m_lastFrameNoDrawable=m_presentFrame && !m_drawable;
        m_lastPresented=nil;
        if(capturing) {
#if MYENGINE_HAS_METAL4_SDK
            if(m_metal4) m_metal4->drain();else
#endif
            [m_commandBuffer waitUntilCompleted];
            m_captureData.clear();
            if(capture && !hasDeviceError()) {
                m_captureData.resize(width*height*4);
                const auto* src=static_cast<const unsigned char*>(capture.contents);
                for(NSUInteger y=0;y<height;++y) for(NSUInteger x=0;x<width;++x) {
                    const auto from=((height-1-y)*width+x)*4,to=(y*width+x)*4;
                    m_captureData[to]=src[from+2];m_captureData[to+1]=src[from+1];
                    m_captureData[to+2]=src[from];m_captureData[to+3]=src[from+3];
                }
                m_captureWidth=int(width);m_captureHeight=int(height);
            }
            m_captureRequested=false;m_layer.framebufferOnly=YES;
        }
        m_commandBuffer=nil;m_drawable=nil;m_frameActive=false;
    }
}

// ══════════════════════════════════════════════════════════════════════════════
//  Render pass yönetimi (tembel)
// ══════════════════════════════════════════════════════════════════════════════
MTLRenderPassDescriptor* MetalDevice::passDescriptorFor(RenderTargetHandle target,
                                                        bool useClear) const {
    MTLRenderPassDescriptor* desc = [MTLRenderPassDescriptor renderPassDescriptor];
    desc.colorAttachments[0].texture = targetTexture(target);
    desc.colorAttachments[0].loadAction =
        useClear ? MTLLoadActionClear : MTLLoadActionLoad;
    desc.colorAttachments[0].storeAction = MTLStoreActionStore;
    desc.colorAttachments[0].clearColor  = m_clearColor;
    return desc;
}

bool MetalDevice::acquireDrawable() {
    if (!m_presentFrame) return false;
    if (m_drawable) return true;
    if (!m_frameActive || m_drawableFailed) return false;
    @autoreleasepool {
        const CFTimeInterval waitStart = CACurrentMediaTime();
        m_drawable = [m_layer nextDrawable];
        m_drawableWaitMs += (CACurrentMediaTime() - waitStart) * 1000.0;
        if (!m_drawable) m_drawableFailed = true;   // bu kare ekrana çizim atlanır
#if MYENGINE_HAS_METAL4_SDK
        if(m_drawable && m_metal4) m_metal4->acquire(m_drawable);
#endif
        return m_drawable != nil;
    }
}

void MetalDevice::ensureEncoder(bool discard) {
    if (m_encoder || !m_frameActive || hasDeviceError()) return;
    if (m_currentTarget == kDefaultRenderTarget && !acquireDrawable()) return;
    @autoreleasepool {
        id<MTLTexture> tex = targetTexture(m_currentTarget);
        if (!tex) return;

        MTLRenderPassDescriptor* desc = passDescriptorFor(m_currentTarget, m_pendingClear);
        if(discard && !m_pendingClear && m_viewportSet && m_viewport.originX==0 && m_viewport.originY==0 &&
           m_viewport.width==tex.width && m_viewport.height==tex.height &&
           (!m_scissorSet || (m_scissor.x==0 && m_scissor.y==0 && m_scissor.width==tex.width && m_scissor.height==tex.height)))
            desc.colorAttachments[0].loadAction=MTLLoadActionDontCare;
#if MYENGINE_HAS_METAL4_SDK
        if(m_metal4) m_encoder=MetalNative::RenderEncoder(*m_metal4,desc);
        else
#endif
        m_encoder=MetalNative::RenderEncoder([m_commandBuffer renderCommandEncoderWithDescriptor:desc]);
        resetBindingCache();
        if(!m_encoder) {deviceError();return;}
        ++m_frameCounters.renderPasses;
        m_pendingClear = false;
        if (m_currentTarget == kDefaultRenderTarget) m_drawableTouched = true;
        if (m_viewportSet) m_encoder.viewport(m_viewport);
        if (m_scissorSet) m_encoder.scissor(m_scissor);
    }
}

void MetalDevice::endEncoder() {
    if (!m_encoder) return;
    m_encoder.end();
    m_encoder = {};
    resetBindingCache();
}

void MetalDevice::resetBindingCache() {
    m_uniformsBound=false;
    m_textureInputsCached=false;m_vertexTexturesBound=false;
    m_boundPipeline       = nil;
    m_boundInstanceBuffer = nil;
    m_texturesBound       = false;
    m_lightingBound       = false;
}

// Hedef değişmeden/kare bitmeden önce bekleyen clear'ı boş bir pass ile uygular.
void MetalDevice::flushPendingClear() {
    if (!m_pendingClear || m_encoder || !m_frameActive) return;
    ensureEncoder();
    endEncoder();
}

void MetalDevice::bindRenderTarget(RenderTargetHandle target) {
    if (m_frameActive) flushPendingClear();
    endEncoder();
    m_currentTarget = target;
    m_scissorSet = false;   // makas hedefe özgüdür

    if (target == kDefaultRenderTarget) {
        setViewport(0, 0, m_drawableWidth, m_drawableHeight);
    } else {
        const size_t index = m_targetSlots.index(target);
        if (index < m_targets.size() && m_targets[index].inUse)
            setViewport(0, 0, m_targets[index].width, m_targets[index].height);
    }
}

void MetalDevice::clear(float r, float g, float b, float a) {
    // Zaten açık bir pass varsa kapat: yeni pass Clear yükleme eylemiyle açılır.
    endEncoder();
    m_clearColor   = MTLClearColorMake(r, g, b, a);
    m_pendingClear = true;
}

void MetalDevice::setViewport(int x, int y, int width, int height) {
    m_viewport.originX = x;
    m_viewport.originY = y;
    m_viewport.width   = width;
    m_viewport.height  = height;
    m_viewport.znear   = 0.0;
    m_viewport.zfar    = 1.0;
    m_viewportSet      = true;
    if (m_encoder) m_encoder.viewport(m_viewport);
}

// Pencere hedefi y'si aşağı; ekran dışı hedefler GL düzeninde (flipY = -1):
// orada sol alt köken doğrudan kullanılır. Metal dikdörtgenin hedef içinde
// kalmasını ister.
void MetalDevice::setScissor(int x, int y, int width, int height) {
    int tw = m_drawableWidth, th = m_drawableHeight;
    if (m_currentTarget != kDefaultRenderTarget) {
        const size_t index = m_targetSlots.index(m_currentTarget);
        if (index >= m_targets.size() || !m_targets[index].inUse) return;
        tw = m_targets[index].width;
        th = m_targets[index].height;
    }
    const auto clip=RHI::clippedScissor(x,y,width,height,tw,th,m_currentTarget==kDefaultRenderTarget);
    m_scissor = { NSUInteger(clip.x),NSUInteger(clip.y),NSUInteger(clip.width),NSUInteger(clip.height) };
    m_scissorSet = true;
    if (m_encoder) m_encoder.scissor(m_scissor);
}

void MetalDevice::clearScissor() {
    if (!m_scissorSet) return;
    m_scissorSet = false;
    if (!m_encoder) return;
    int tw = m_drawableWidth, th = m_drawableHeight;
    if (m_currentTarget != kDefaultRenderTarget) {
        const size_t index = m_targetSlots.index(m_currentTarget);
        if (index < m_targets.size() && m_targets[index].inUse) {
            tw = m_targets[index].width;
            th = m_targets[index].height;
        }
    }
    m_encoder.scissor(MTLScissorRect{ 0, 0, static_cast<NSUInteger>(tw), static_cast<NSUInteger>(th) });
}

// ══════════════════════════════════════════════════════════════════════════════
//  Doku
// ══════════════════════════════════════════════════════════════════════════════
TextureHandle MetalDevice::storeTexture(id<MTLTexture> tex,id<MTLSamplerState> smp,
                                        TextureFilter filter,bool mips) try {
    if(!tex || !smp) return 0;
    if(metalFault("texture.metadata")) throw std::bad_alloc();
    size_t slot=0;while(slot<m_textures.size() && m_textures[slot].inUse) ++slot;
    if(slot==m_textures.size()) m_textures.emplace_back();
    if(metalFault("texture.handle")) return 0;
    const auto handle=m_textureSlots.create(slot);
    if(!handle) return 0;
    m_textures[slot]={tex,smp,filter,mips,true};
    ++m_indexedTextureRevision;
    return handle;
} catch(const std::bad_alloc&) { return 0; }

id<MTLCommandBuffer> MetalDevice::uploadCommand(size_t bytes) {
    constexpr size_t limit=8*1024*1024;
    if(!collectUploads()) return nil;
    if(m_uploadBatch && (bytes>limit || m_uploadBatchBytes>limit-bytes)) flushUploads();
    if(!m_uploadBatch) {
        // Reserve before native encoding so an allocation failure cannot strand
        // an open encoder or an untracked submitted command.
        if(m_uploads.size()==m_uploads.capacity())
            m_uploads.reserve(std::max<size_t>(8,m_uploads.size()*2));
        auto command=metalFault("upload.command")?nil:transferCommand();
        if(!command) return nil;
        command.label=@"Batched texture uploads";
        m_uploads.push_back(command);
        m_uploadBatch=command;
    }
    return m_uploadBatch;
}

void MetalDevice::finishUpload(size_t bytes) {
    m_uploadBatchBytes+=bytes;++m_uploadBatchCopies;
    if(m_uploadBatchBytes>=8*1024*1024 || m_uploadBatchCopies>=64) flushUploads();
}

void MetalDevice::flushUploads() {
    if(!m_uploadBatch) return;
    auto command=m_uploadBatch;
    m_uploadBatch=nil;m_uploadBatchBytes=m_uploadBatchCopies=0;
    submitTransfer(command);
}

bool MetalDevice::collectUploads(bool wait) {
    if(wait) flushUploads();
    for(auto it=m_uploads.begin();it!=m_uploads.end();) {
        if(wait) [*it waitUntilCompleted];
        const auto state=(*it).status;
        if(state==MTLCommandBufferStatusError) {
            LOG_ERROR("Metal upload: " << (*it).error.localizedDescription.UTF8String);
            deviceError();
        }
        if(state==MTLCommandBufferStatusCompleted || state==MTLCommandBufferStatusError) it=m_uploads.erase(it);
        else ++it;
    }
    return !hasDeviceError();
}

MetalDevice::TextureEntry* MetalDevice::findTexture(TextureHandle handle) {
    const size_t index = m_textureSlots.index(handle);
    if (index >= m_textures.size() || !m_textures[index].inUse)
        return nullptr;
    return &m_textures[index];
}

const MetalDevice::TextureEntry* MetalDevice::findTexture(TextureHandle handle) const {
    return const_cast<MetalDevice*>(this)->findTexture(handle);
}

TextureHandle MetalDevice::createTexture(const TextureDesc& desc) try {
    if (!m_device || hasDeviceError() || !RHI::validTextureDesc(desc,maxTextureDimension(),maxBufferBytes())) return kInvalidTexture;

    @autoreleasepool {
        // Metal 1/2/3 kanallı yüklemeyi GL gibi genişletmez; CPU'da RGBA8'e çevir.
        const int w = desc.width, h = desc.height;
        std::vector<uint8_t> rgba;
        const uint8_t* src = static_cast<const uint8_t*>(desc.pixels);
        const uint8_t* pixels = src;
        if (desc.channels != 4) {
            rgba.resize(static_cast<size_t>(w) * h * 4);
            for (size_t i = 0, n = static_cast<size_t>(w) * h; i < n; ++i) {
                uint8_t r = 255, g = 255, b = 255, a = 255;
                if (src) {
                    switch (desc.channels) {
                    case 1: r = g = b = src[i]; a = 255; break;
                    case 2: r = g = b = src[i * 2]; a = src[i * 2 + 1]; break;
                    case 3: r = src[i * 3]; g = src[i * 3 + 1]; b = src[i * 3 + 2]; break;
                    default: break;
                    }
                }
                rgba[i * 4 + 0] = r; rgba[i * 4 + 1] = g;
                rgba[i * 4 + 2] = b; rgba[i * 4 + 3] = a;
            }
            pixels = rgba.data();
        }

        const bool wantMips = desc.generateMipmaps &&
                              desc.filter == TextureFilter::LinearMipmap &&
                              w > 1 && h > 1;

        MTLTextureDescriptor* td = [MTLTextureDescriptor
            texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                         width:w
                                        height:h
                                     mipmapped:(wantMips ? YES : NO)];
        td.usage = MTLTextureUsageShaderRead;
        td.storageMode = MTLStorageModePrivate;

        // Private storage doğrudan yazılamaz; staging buffer + blit kullan.
        id<MTLTexture> tex = metalFault("texture.create")?nil:[m_device newTextureWithDescriptor:td];
        if (!tex) return kInvalidTexture;

        if (pixels) {
            const NSUInteger bytesPerRow = static_cast<NSUInteger>(w) * 4;
            id<MTLBuffer> staging = metalFault("upload.buffer")?nil:
                [m_device newBufferWithBytes:pixels
                                      length:bytesPerRow * static_cast<NSUInteger>(h)
                                     options:MTLResourceStorageModeShared];
            if(!staging) return 0;
            // New textures created during a frame join that frame's ordered
            // command stream. Asset-loading bursts outside it share a batch.
            id<MTLCommandBuffer> cb=nil;
            if(m_frameActive) {
                if(metalFault("upload.command")) return 0;
            } else cb=uploadCommand(bytesPerRow*static_cast<NSUInteger>(h));
            if(!m_frameActive && !cb) return 0;
            auto blit=metalFault("upload.encoder")?MetalNative::TransferEncoder{}:transferEncoder(cb);
            if(!blit) return 0;
            blit.upload(staging,0,bytesPerRow,MTLSizeMake(w,h,1),tex);
            if(wantMips) blit.mipmaps(tex);
            blit.end();
            if(m_frameActive) m_diagnostics.textureUploadBytes+=bytesPerRow*static_cast<NSUInteger>(h);
            if(!m_frameActive) finishUpload(bytesPerRow*static_cast<NSUInteger>(h));
        }

        MTLSamplerDescriptor* sd = [MTLSamplerDescriptor new];
        sd.supportArgumentBuffers = YES;
        sd.sAddressMode = MTLSamplerAddressModeClampToEdge;
        sd.tAddressMode = MTLSamplerAddressModeClampToEdge;
        switch (desc.filter) {
        case TextureFilter::Nearest:
            sd.minFilter = MTLSamplerMinMagFilterNearest;
            sd.magFilter = MTLSamplerMinMagFilterNearest;
            sd.mipFilter = MTLSamplerMipFilterNotMipmapped;
            break;
        case TextureFilter::Linear:
            sd.minFilter = MTLSamplerMinMagFilterLinear;
            sd.magFilter = MTLSamplerMinMagFilterLinear;
            sd.mipFilter = MTLSamplerMipFilterNotMipmapped;
            break;
        case TextureFilter::LinearMipmap:
            // GL yolu ile aynı: küçültmede trilinear, büyütmede nearest
            // (pixel-art sprite'lar keskin kalsın).
            sd.minFilter = MTLSamplerMinMagFilterLinear;
            sd.magFilter = MTLSamplerMinMagFilterNearest;
            sd.mipFilter = wantMips ? MTLSamplerMipFilterLinear
                                    : MTLSamplerMipFilterNotMipmapped;
            break;
        }
        id<MTLSamplerState> smp = metalFault("texture.sampler")?nil:[m_device newSamplerStateWithDescriptor:sd];
        const TextureHandle handle=storeTexture(tex,smp,desc.filter,wantMips);
        if(!handle) return 0;
        findTexture(handle)->solidWhite=w==1 && h==1 && pixels && pixels[0]==255 && pixels[1]==255 && pixels[2]==255 && pixels[3]==255;
        try {trackTexture(handle,desc.width,desc.height,wantMips);}
        catch(...) {destroyTexture(handle);throw;}
        return handle;
    }
} catch(const std::bad_alloc&) {return 0;}

// Kare içindeyken yükleme karenin komut buffer'ına blit olarak eklenir: GPU'da
// önceki çizimlerden sonra, sonrakilerden önce uygulanır. Açık render pass
// kapatılır; sonraki çizim pass'i tembelce LOAD ile yeniden açar.
void MetalDevice::updateTexture(TextureHandle texture, const void* rgbaPixels) try {
    TextureEntry* entry = findTexture(texture);
    if (!entry || !rgbaPixels || hasDeviceError()) return;
    @autoreleasepool {
        id<MTLTexture> tex = entry->texture;
        const NSUInteger w = tex.width, h = tex.height;
        const NSUInteger bytesPerRow = w * 4;
        const size_t bytes = static_cast<size_t>(bytesPerRow * h);
        id<MTLBuffer> staging = nil;
        NSUInteger    offset = 0;
        id<MTLCommandBuffer> cb = nil;
        if (m_frameActive) {
            void* dst = allocInstances(bytes, staging, offset);
            if (!dst) {deviceError();return;}
            std::memcpy(dst, rgbaPixels, bytes);
        } else {
            staging = [m_device newBufferWithBytes:rgbaPixels length:bytes
                                           options:MTLResourceStorageModeShared];
            if(staging) cb = uploadCommand(bytes);
        }
        if(!staging || (!m_frameActive && !cb)) {deviceError();return;}
        auto blit=metalFault("upload.encoder")?MetalNative::TransferEncoder{}:transferEncoder(cb);
        if(!blit) {deviceError();return;}
        blit.upload(staging,offset,bytesPerRow,MTLSizeMake(w,h,1),tex);
        if(tex.mipmapLevelCount>1) blit.mipmaps(tex);
        blit.end();
        if(m_frameActive) m_diagnostics.textureUploadBytes+=bytes;
        const auto* rgba=static_cast<const unsigned char*>(rgbaPixels);
        entry->solidWhite=w==1 && h==1 && rgba[0]==255 && rgba[1]==255 && rgba[2]==255 && rgba[3]==255;
        if (!m_frameActive) finishUpload(bytes);
    }
} catch(const std::bad_alloc&) {deviceError();}

bool MetalDevice::replaceTexture(TextureHandle texture, const TextureDesc& desc) {
    if (!findTexture(texture)) return false;
    for(const auto& target:m_targets) if(target.inUse && target.color==texture) return false;
    // Geçici yuvada kurulur, eski yuvaya taşınır: tanıtıcı aynı kalır. Eski
    // MTLTexture'ı uçuştaki komut tamponları kendileri tutar.
    const TextureHandle temp = createTexture(desc);
    TextureEntry* fresh = findTexture(temp);
    if (!fresh) return false;
    TextureEntry moved = *fresh;
    *fresh = TextureEntry{};
    m_textureSlots.erase(temp);
    TextureEntry* slot = findTexture(texture);
    if (!slot) return false;
    notifyTextureReleased(texture);   // yerel nesne değişti (MTLTexture)
    *slot = moved;
    moveTextureTracking(temp, texture);
    m_texturesBound = false;   // bağlı doku kümesi önbelleği eski nesneye bakıyor
    return true;
}

void MetalDevice::destroyTexture(TextureHandle texture) {
    ++m_indexedTextureRevision;
    // Komut tamponları kullandıkları dokuları tutar (retained references):
    // kaydı bırakmak GPU işini bozmaz.
    if (TextureEntry* entry = findTexture(texture)) {
        notifyTextureReleased(texture);
        *entry = TextureEntry{};
        m_textureSlots.erase(texture);
        untrackTexture(texture);
        // Bağlı küme önbelleği nesne adresini karşılaştırır; aynı adreste
        // yeni bir doku açılırsa bağlama atlanmasın.
        m_texturesBound = false;
    }
}

bool MetalDevice::getTextureSize(TextureHandle texture, int& w, int& h) const {
    const TextureEntry* entry = findTexture(texture);
    if (!entry) return false;
    id<MTLTexture> tex = entry->texture;
    if (!tex) return false;
    w = static_cast<int>(tex.width);
    h = static_cast<int>(tex.height);
    return w > 0 && h > 0;
}

id<MTLTexture> MetalDevice::targetTexture(RenderTargetHandle target) const {
    if (target == kDefaultRenderTarget)
        return m_drawable ? m_drawable.texture : m_lastPresented;
    const size_t index = m_targetSlots.index(target);
    if (index >= m_targets.size() || !m_targets[index].inUse) return nil;
    const TextureEntry* entry = findTexture(m_targets[index].color);
    return entry ? entry->texture : nil;
}

MTLPixelFormat MetalDevice::targetPixelFormat(RenderTargetHandle target) const {
    if (target == kDefaultRenderTarget) return MTLPixelFormatBGRA8Unorm;
    const size_t index = m_targetSlots.index(target);
    if (index < m_targets.size() && m_targets[index].inUse) return m_targets[index].format;
    return MTLPixelFormatRGBA8Unorm;
}

// ══════════════════════════════════════════════════════════════════════════════
//  Offscreen render hedefi
// ══════════════════════════════════════════════════════════════════════════════
RenderTargetHandle MetalDevice::createRenderTarget(int width, int height,
                                                   RenderTargetFormat format) {
    return createRenderTargetWithUsage(width,height,format,false);
}
RenderTargetHandle MetalDevice::createRenderTargetWithUsage(int width,int height,RenderTargetFormat format,bool storage) {
    if (!m_device || !RHI::validTargetDesc(width,height,format,maxTargetDimension())) return kDefaultRenderTarget;
    const MTLPixelFormat pixelFormat = format == RenderTargetFormat::RGBA16F
                                           ? MTLPixelFormatRGBA16Float
                                           : MTLPixelFormatRGBA8Unorm;

    @autoreleasepool {
        MTLTextureDescriptor* td = [MTLTextureDescriptor
            texture2DDescriptorWithPixelFormat:pixelFormat
                                         width:width
                                        height:height
                                     mipmapped:NO];
        td.usage = MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
        if(storage && format==RenderTargetFormat::RGBA16F) td.usage |= MTLTextureUsageShaderWrite;
        td.storageMode = MTLStorageModePrivate;
        id<MTLTexture> tex = metalFault("texture.create")?nil:[m_device newTextureWithDescriptor:td];
        if (!tex) return kDefaultRenderTarget;

        MTLSamplerDescriptor* sd = [MTLSamplerDescriptor new];
        sd.supportArgumentBuffers = YES;
        sd.minFilter = MTLSamplerMinMagFilterLinear;
        sd.magFilter = MTLSamplerMinMagFilterLinear;
        sd.sAddressMode = MTLSamplerAddressModeClampToEdge;
        sd.tAddressMode = MTLSamplerAddressModeClampToEdge;
        id<MTLSamplerState> smp = metalFault("texture.sampler")?nil:[m_device newSamplerStateWithDescriptor:sd];

        const auto color=storeTexture(tex,smp,TextureFilter::Linear,false);
        if(!color) return 0;
        try {
            if(metalFault("target.metadata")) throw std::bad_alloc();
            size_t slot=0;while(slot<m_targets.size() && m_targets[slot].inUse) ++slot;
            if(slot==m_targets.size()) m_targets.emplace_back();
            const auto handle=metalFault("target.handle")?0:m_targetSlots.create(slot);
            if(!handle) {destroyTexture(color);return 0;}
            try {trackTarget(handle,width,height,format);}
            catch(...) {m_targetSlots.erase(handle);throw;}
            m_targets[slot]={color,pixelFormat,width,height,true};
            return handle;
        } catch(const std::bad_alloc&) {destroyTexture(color);return 0;}
    }
}

void MetalDevice::destroyRenderTarget(RenderTargetHandle target) {
    if (target == kDefaultRenderTarget) return;
    const size_t index = m_targetSlots.index(target);
    if (index >= m_targets.size()) return;
    // Resolve the lazy clear while the old attachment still exists, before
    // it can survive the switch and clear the next target instead.
    if (m_currentTarget == target) bindRenderTarget(kDefaultRenderTarget);
    destroyTexture(m_targets[index].color);
    m_targets[index] = TargetEntry{};
    m_targetSlots.erase(target);
    untrackTarget(target);
}

TextureHandle MetalDevice::renderTargetTexture(RenderTargetHandle target) const {
    if (target == kDefaultRenderTarget) return kInvalidTexture;
    const size_t index = m_targetSlots.index(target);
    if (index >= m_targets.size() || !m_targets[index].inUse) return kInvalidTexture;
    return m_targets[index].color;
}

// Hedefin içeriğini CPU'ya okur. Kendi command buffer'ını açıp beklediği için
// KARE BİTTİKTEN sonra (endFrame ardından) çağrılmalıdır; aynı kuyruktaki daha
// önce gönderilmiş işler tamamlanmış olur.
bool MetalDevice::readRenderTarget(RenderTargetHandle target,
                                   std::vector<unsigned char>& outRGBA,
                                   int& outWidth, int& outHeight) {
    if(!m_device || m_frameActive || hasDeviceError()) return false;
    @autoreleasepool {
        id<MTLTexture> tex = targetTexture(target);
        if (!tex || tex.framebufferOnly) return false;   // yalnız-çizim yüzeyi okunamaz
        // Geri okuma 8 bitlik hedefler içindir (HDR ara hedefler okunmaz).
        if (tex.pixelFormat != MTLPixelFormatRGBA8Unorm &&
            tex.pixelFormat != MTLPixelFormatBGRA8Unorm)
            return false;

        const NSUInteger w = tex.width, h = tex.height;
        if (w == 0 || h == 0) return false;

        const NSUInteger bytesPerRow = w * 4;
        id<MTLBuffer> staging = metalFault("readback.buffer")?nil:
            [m_device newBufferWithLength:bytesPerRow * h options:MTLResourceStorageModeShared];
        if (!staging) return false;

        id<MTLCommandBuffer> cb = metalFault("readback.command")?nil:transferCommand();
        if(!cb) return false;
        id<MTLBlitCommandEncoder> blit = metalFault("readback.encoder")?nil:[cb blitCommandEncoder];
        if(!blit) return false;
        [blit copyFromTexture:tex
                  sourceSlice:0
                  sourceLevel:0
                 sourceOrigin:MTLOriginMake(0, 0, 0)
                   sourceSize:MTLSizeMake(w, h, 1)
                     toBuffer:staging
            destinationOffset:0
       destinationBytesPerRow:bytesPerRow
     destinationBytesPerImage:bytesPerRow * h];
        [blit endEncoding];
        submitTransfer(cb);
        [cb waitUntilCompleted];
        if(cb.status==MTLCommandBufferStatusError) {deviceError();return false;}
        if(metalFault("readback.complete")) return false;

        outRGBA.resize(static_cast<size_t>(w) * h * 4);
        const uint8_t* src = static_cast<const uint8_t*>(staging.contents);

        // RHI sözleşmesi: satır 0 = ALT satır (GL düzeni).
        //  • Offscreen hedefte shader zaten Y'yi çevirdiği için satır düzeni
        //    GL ile aynıdır → düz kopya.
        //  • Backbuffer'da çevirme yok; satır 0 üsttür → ters kopyala.
        const bool needsRowFlip = (target == kDefaultRenderTarget);
        // Drawable BGRA8, offscreen hedefler RGBA8 formatındadır.
        const bool swapRB = (tex.pixelFormat == MTLPixelFormatBGRA8Unorm);

        for (NSUInteger y = 0; y < h; ++y) {
            const NSUInteger srcRow = needsRowFlip ? (h - 1 - y) : y;
            const uint8_t* srcPtr = src + srcRow * bytesPerRow;
            uint8_t* dstPtr = outRGBA.data() + static_cast<size_t>(y) * bytesPerRow;
            if (!swapRB) {
                std::memcpy(dstPtr, srcPtr, bytesPerRow);
            } else {
                for (NSUInteger x = 0; x < w; ++x) {
                    dstPtr[x * 4 + 0] = srcPtr[x * 4 + 2];
                    dstPtr[x * 4 + 1] = srcPtr[x * 4 + 1];
                    dstPtr[x * 4 + 2] = srcPtr[x * 4 + 0];
                    dstPtr[x * 4 + 3] = srcPtr[x * 4 + 3];
                }
            }
        }
        outWidth  = static_cast<int>(w);
        outHeight = static_cast<int>(h);
        return true;
    }
}

RHI::ReadbackCapabilities MetalDevice::asyncReadbackCapabilities() const {
    return {bool(m_device) && !hasDeviceError() && m_readbacks.enabled(),false,false,false,m_readbacks.limits()};
}
void MetalDevice::releaseReadback(AsyncReadback& job) {job.command=nil;job.staging=nil;job.source=nil;}
RHI::ReadbackState MetalDevice::readbackState(const AsyncReadback& job) {
    if(!job.command) return RHI::ReadbackState::Failed;
    const auto status=job.command.status;
    if(status==MTLCommandBufferStatusCompleted) return RHI::ReadbackState::Ready;
    if(status==MTLCommandBufferStatusError) {deviceError();return RHI::ReadbackState::Failed;}
    return RHI::ReadbackState::Pending;
}
RHI::ReadbackRequestResult MetalDevice::enqueueReadback(RenderTargetHandle target,std::uint64_t maxBytes) {
    using Error=RHI::ReadbackError;
    if(!m_device || !m_queue || hasDeviceError()) return {0,Error::DeviceLost};
    if(m_frameActive) return {0,Error::InvalidState};
    @autoreleasepool {
        id<MTLTexture> source=target?targetTexture(target):nil;
        if(!source || source.framebufferOnly) return {0,Error::InvalidTarget};
        if(source.pixelFormat!=MTLPixelFormatRGBA8Unorm) return {0,Error::Unsupported};
        const auto layout=RHI::readbackLayout(int(source.width),int(source.height),256,maxBufferBytes());
        collectReadbacks();if(hasDeviceError()) return {0,Error::DeviceLost};
        const auto reserved=m_readbacks.reserve(layout,maxBytes);if(!reserved) return reserved;
        RHI::ReadbackReservation rollback(m_readbacks,reserved.handle,[&](auto& value){releaseReadback(value);});
        auto* entry=m_readbacks.get(reserved.handle);auto& job=entry->native;
        const auto abort=[&](Error error) {
            m_readbacks.fail(reserved.handle,error);
            m_readbacks.erase(reserved.handle,[&](auto& value){releaseReadback(value);});return RHI::ReadbackRequestResult{0,error};
        };
        job.source=source;
        job.staging=[m_device newBufferWithLength:NSUInteger(layout.storageBytes) options:MTLResourceStorageModeShared];
        if(!job.staging) return abort(Error::BackendFailure);
        job.command=transferCommand();if(!job.command) return abort(Error::BackendFailure);
        job.command.label=@"Async offscreen RGBA8 readback";
        id<MTLBlitCommandEncoder> encoder=[job.command blitCommandEncoder];if(!encoder) return abort(Error::BackendFailure);
        [encoder copyFromTexture:source sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0)
                     sourceSize:MTLSizeMake(NSUInteger(layout.width),NSUInteger(layout.height),1)
                       toBuffer:job.staging destinationOffset:0 destinationBytesPerRow:NSUInteger(layout.rowStride)
            destinationBytesPerImage:0];
        [encoder endEncoding];m_readbacks.submitted(reserved.handle);submitTransfer(job.command);return reserved;
    }
}
RHI::ReadbackPollResult MetalDevice::pollReadback(RHI::ReadbackHandle handle,RHI::ReadbackData& output) {
    using State=RHI::ReadbackState;using Error=RHI::ReadbackError;
    auto* entry=m_readbacks.get(handle);if(!entry || entry->abandoned) return {};
    if(!m_device || hasDeviceError()) return {State::Failed,Error::DeviceLost};
    const auto status=readbackState(entry->native);
    if(status==State::Pending) return {State::Pending,Error::None};
    if(status!=State::Ready || !entry->native.staging.contents) {
        const auto error=status==State::Failed?Error::DeviceLost:Error::BackendFailure;
        // Metal Error is a terminal command-buffer status; unlike an uncertain
        // fence query, its referenced native storage can now be released.
        m_readbacks.fail(handle,error);m_readbacks.erase(handle,[&](auto& job){releaseReadback(job);});return {State::Failed,error};
    }
    RHI::ReadbackData result;result.rgba.resize(std::size_t(entry->layout.outputBytes));
    const auto rowBytes=std::size_t(entry->layout.width)*4;
    const auto* data=static_cast<const unsigned char*>(entry->native.staging.contents);
    for(int row=0;row<entry->layout.height;++row)
        std::memcpy(result.rgba.data()+std::size_t(row)*rowBytes,data+std::size_t(row)*std::size_t(entry->layout.rowStride),rowBytes);
    result.width=entry->layout.width;result.height=entry->layout.height;result.rowStride=rowBytes;
    m_readbacks.erase(handle,[&](auto& job){releaseReadback(job);},true);output=std::move(result);return {State::Ready,Error::None};
}
bool MetalDevice::cancelReadback(RHI::ReadbackHandle handle) {
    if(!m_readbacks.abandon(handle)) return false;collectReadbacks();return true;
}
void MetalDevice::collectReadbacks() {
    if(!m_device || !m_readbacks.hasAbandoned()) return;
    auto& entries=m_readbacks.entries();
    for(auto it=entries.begin();it!=entries.end();) {
        const auto handle=it->first;auto& entry=(it++)->second;if(!entry.abandoned) continue;
        const auto status=readbackState(entry.native);
        if(status==RHI::ReadbackState::Pending) continue;
        if(status==RHI::ReadbackState::Failed) m_readbacks.fail(handle,RHI::ReadbackError::DeviceLost);
        m_readbacks.erase(handle,[&](auto& job){releaseReadback(job);});
    }
}

bool MetalDevice::fetchCapture(std::vector<unsigned char>& outRGBA,
                               int& outWidth, int& outHeight) {
    if (m_captureData.empty()) return false;
    outRGBA.swap(m_captureData);
    m_captureData.clear();
    outWidth = m_captureWidth;
    outHeight = m_captureHeight;
    return true;
}

// ══════════════════════════════════════════════════════════════════════════════
//  Çizim
// ══════════════════════════════════════════════════════════════════════════════
id<MTLFunction> MetalDevice::customFragment(ShaderHandle shader) const {
    if (shader == kDefaultShader || m_shaderSlots.index(shader) >= m_shaders.size()) return nil;
    return m_shaders[m_shaderSlots.index(shader)].fragment;
}

id<MTLFunction> MetalDevice::customVertex(ShaderHandle shader, bool mesh) const {
    if (shader == kDefaultShader || m_shaderSlots.index(shader) >= m_shaders.size()) return nil;
    return m_shaders[m_shaderSlots.index(shader)].vertex[mesh ? 1 : 0];
}

id<MTLRenderPipelineState> MetalDevice::buildPipeline(MTLPixelFormat format, BlendMode blend,
                                                      bool mesh, id<MTLFunction> fragment,
                                                      std::string* error, id<MTLFunction> vertex, bool builtinFragment, bool sprite, bool ordered,bool packed) {
    @autoreleasepool {
        MTLRenderPipelineDescriptor* pd = [MTLRenderPipelineDescriptor new];
        if (fragment && !builtinFragment) {
            pd.vertexFunction = vertex ? vertex
                                       : m_pipelineCompiler.function(m_library,mesh ? @"vs_mesh_custom" : @"vs_batch_custom");
            pd.fragmentFunction = fragment;
        } else {
            pd.vertexFunction   = vertex ? vertex : m_pipelineCompiler.function(m_library,mesh ? @"vs_mesh" : @"vs_batch");
            pd.fragmentFunction = fragment ? fragment : m_pipelineCompiler.function(m_library,@"fs_batch");
        }

        MTLVertexDescriptor* vd = [MTLVertexDescriptor vertexDescriptor];
        if (mesh) {
            // MeshVertex düzeni (RHITypes.h) — köşe başına bir adım.
            const struct { MTLVertexFormat format; NSUInteger offset; } attrs[4] = {
                { MTLVertexFormatFloat3,           offsetof(MeshVertex, position) },
                { MTLVertexFormatFloat,            offsetof(MeshVertex, texCode)  },
                { MTLVertexFormatFloat2,           offsetof(MeshVertex, uv)       },
                { MTLVertexFormatUChar4Normalized, offsetof(MeshVertex, color)    },
            };
            for (NSUInteger i = 0; i < 4; ++i) {
                vd.attributes[i].format      = attrs[i].format;
                vd.attributes[i].offset      = attrs[i].offset;
                vd.attributes[i].bufferIndex = 0;
            }
            vd.layouts[0].stride       = sizeof(MeshVertex);
            vd.layouts[0].stepFunction = MTLVertexStepFunctionPerVertex;
        } else {
            // QuadInstance düzeni (RHITypes.h) — buffer(0), instance başına bir adım.
            const struct { MTLVertexFormat format; NSUInteger offset; } attrs[8] = {
                { MTLVertexFormatFloat3,           offsetof(QuadInstance, center)   },
                { MTLVertexFormatFloat,            offsetof(QuadInstance, texIndex) },
                { MTLVertexFormatFloat4,           offsetof(QuadInstance, axes)     },
                { MTLVertexFormatFloat4,           offsetof(QuadInstance, uvRect)   },
                { MTLVertexFormatUChar4Normalized, offsetof(QuadInstance, colors) + 0  },
                { MTLVertexFormatUChar4Normalized, offsetof(QuadInstance, colors) + 4  },
                { MTLVertexFormatUChar4Normalized, offsetof(QuadInstance, colors) + 8  },
                { MTLVertexFormatUChar4Normalized, offsetof(QuadInstance, colors) + 12 },
            };
            for (NSUInteger i = 0; i < 8; ++i) {
                vd.attributes[i].format      = attrs[i].format;
                vd.attributes[i].offset      = attrs[i].offset;
                vd.attributes[i].bufferIndex = 0;
            }
            vd.layouts[0].stride       = sizeof(QuadInstance);
            vd.layouts[0].stepFunction = MTLVertexStepFunctionPerInstance;
            vd.layouts[0].stepRate     = 1;
        }
        if(sprite) {
            vd.attributes[0].offset=0; vd.attributes[2].offset=16;
            vd.attributes[1].bufferIndex=2; vd.attributes[1].offset=20;
            vd.attributes[3].bufferIndex=2; vd.attributes[3].offset=0;
            for(NSUInteger i=4;i<8;++i) { vd.attributes[i].bufferIndex=2; vd.attributes[i].offset=16; }
            vd.layouts[0].stride=32;
            vd.layouts[2].stride=32; vd.layouts[2].stepFunction=MTLVertexStepFunctionPerInstance; vd.layouts[2].stepRate=1;
            if(packed) vd.attributes[4].format=MTLVertexFormatUInt;
        }
        pd.vertexDescriptor = ordered?nil:vd;
        if(ordered) pd.vertexBuffers[3].mutability=MTLMutabilityImmutable;
        // Vertex data is read-only for every draw. CPU writes finish before
        // commit, and frame/version ownership prevents concurrent overwrite.
        pd.vertexBuffers[0].mutability = MTLMutabilityImmutable;
        if(sprite) pd.vertexBuffers[2].mutability=MTLMutabilityImmutable;
        pd.colorAttachments[0].pixelFormat = format;
        applyBlend(pd.colorAttachments[0], blend);

        NSError* nsError = nil;
        id<MTLRenderPipelineState> pso =
            metalFault("pipeline.create")?nil:m_pipelineCompiler.render(pd,&nsError);
        ++m_frameCounters.pipelineCreations;
        if (!pso) {
            const char* message = nsError ? nsError.localizedDescription.UTF8String : "?";
            if (error) *error = std::string("Metal pipeline oluşturulamadı: ") + message;
            else LOG_ERROR("Metal " << (mesh ? "mesh " : "") << "pipeline oluşturulamadı: "
                                    << message);
        }
#if MYENGINE_HAS_METAL4_SDK
        if(m_metal4 && builtinFragment) m_metal4->persist(pso);
#endif
        return pso;
    }
}

id<MTLRenderPipelineState> MetalDevice::pipelineFor(MTLPixelFormat format, BlendMode blend,
                                                    ShaderHandle shader, std::uint8_t variant) {
    if (shader == kDefaultShader && variant) {
        for (const auto& p : m_fastPipelines)
            if (p.format == format && p.blend == blend && p.variant == variant) return p.pso;
        NSString* name = variant == 2 ? @"fs_single0" : variant == 3 ? @"fs_single1" : @"fs_unlit";
        auto pso = buildPipeline(format, blend, false, m_pipelineCompiler.function(m_library,name), nullptr,
                                 m_pipelineCompiler.function(m_library,@"vs_batch_unlit"), true);
        if (pso) m_fastPipelines.push_back({format, blend, variant, pso});
        return pso;
    }
    for (const PipelineEntry& entry : m_pipelines)
        if (entry.format == format && entry.blend == blend && entry.shader == shader)
            return entry.pso;
    id<MTLFunction> fragment = customFragment(shader);
    if (shader != kDefaultShader && !fragment) return pipelineFor(format, blend);
    id<MTLRenderPipelineState> pso =
        buildPipeline(format, blend, false, fragment, nullptr, customVertex(shader, false));
    if (pso) m_pipelines.push_back({ format, blend, shader, pso });
    return pso;
}

id<MTLSamplerState> MetalDevice::samplerFor(const TextureEntry& entry, SamplerCode code) {
    const TextureFilter filter = resolveSamplerFilter(code, entry.filter);
    const TextureWrap   wrap   = samplerWrapOf(code);
    const size_t index = (static_cast<size_t>(filter) * 3 + static_cast<size_t>(wrap)) * 2 +
                         (entry.mips ? 1 : 0);
    if (index >= kSamplerSlots) return entry.sampler;
    if (m_samplers[index]) return m_samplers[index];

    @autoreleasepool {
        MTLSamplerDescriptor* sd = [MTLSamplerDescriptor new];
        sd.supportArgumentBuffers = YES;
        sd.sAddressMode = addressFor(wrap);
        sd.tAddressMode = addressFor(wrap);
        sd.mipFilter = entry.mips ? MTLSamplerMipFilterLinear : MTLSamplerMipFilterNotMipmapped;
        switch (filter) {
        case TextureFilter::Nearest:
            sd.minFilter = MTLSamplerMinMagFilterNearest;
            sd.magFilter = MTLSamplerMinMagFilterNearest;
            sd.mipFilter = MTLSamplerMipFilterNotMipmapped;
            break;
        case TextureFilter::Linear:
            sd.minFilter = MTLSamplerMinMagFilterLinear;
            sd.magFilter = MTLSamplerMinMagFilterLinear;
            break;
        case TextureFilter::LinearMipmap:
            sd.minFilter = MTLSamplerMinMagFilterLinear;
            sd.magFilter = MTLSamplerMinMagFilterNearest;
            break;
        }
        m_samplers[index] = metalFault("sampler.create")?nil:[m_device newSamplerStateWithDescriptor:sd];
        if(!m_samplers[index]) deviceError();
        return m_samplers[index];
    }
}

void* MetalDevice::allocInstances(size_t bytes, __strong id<MTLBuffer>& outBuffer,
                                  NSUInteger& outOffset) {
    FrameArena& arena = m_arenas[m_frameIndex];
    size_t offset = (arena.offset + kArenaAlignment - 1) & ~(kArenaAlignment - 1);
    // Sıradaki parçaya sığmıyorsa bir sonrakine geç; parça kalmadıysa ekle.
    while (arena.chunk < arena.chunks.size() &&
           offset + bytes > arena.chunks[arena.chunk].length) {
        ++arena.chunk;
        offset = 0;
    }
    if (arena.chunk == arena.chunks.size()) {
        const NSUInteger length = std::max<NSUInteger>(kArenaChunkBytes, bytes);
        ++m_frameCounters.bufferAllocations;
        id<MTLBuffer> buf = [m_device newBufferWithLength:length
                                                  options:MTLResourceStorageModeShared];
        if (!buf) return nullptr;
        arena.chunks.push_back(buf);
        offset = 0;
    }
    outBuffer = arena.chunks[arena.chunk];
    outOffset = offset;
    arena.offset = offset + bytes;
    return static_cast<char*>(outBuffer.contents) + offset;
}

InstanceAllocation MetalDevice::allocateInstances(size_t count) {
    if (!m_frameActive || !count || count > RHI::kMaxQuadsPerBatch) return {};
    id<MTLBuffer> buffer = nil; NSUInteger offset = 0;
    void* data = allocInstances(count * sizeof(QuadInstance), buffer, offset);
    return {static_cast<QuadInstance*>(data), reinterpret_cast<uint64_t>((__bridge void*)buffer), offset, count};
}

void MetalDevice::submitAllocatedBatch(const BatchDrawDesc& desc, const InstanceAllocation& allocation) {
    if (!m_frameActive || !allocation.data || !desc.quadCount || desc.quadCount > allocation.capacity) return;
    id<MTLBuffer> buffer = (__bridge id<MTLBuffer>)reinterpret_cast<void*>(allocation.token);
    auto& arena = m_arenas[m_frameIndex];
    if (arena.chunk < arena.chunks.size() && arena.chunks[arena.chunk] == buffer &&
        arena.offset == allocation.offset + allocation.capacity * sizeof(QuadInstance))
        arena.offset = allocation.offset + desc.quadCount * sizeof(QuadInstance);
    ensureEncoder();
    if (!m_encoder) return;
    m_frameCounters.uploadBytes += desc.quadCount * sizeof(QuadInstance);
    ++m_frameCounters.transientDraws;
    drawInstances(buffer, allocation.offset, desc.quadCount, desc.textures, desc.textureCount, desc.samplers,
                  desc.blend, desc.viewProjection, desc.lighting, desc.lightingRevision, desc.shader, desc.textureMask);
}

void MetalDevice::submitBatch(const BatchDrawDesc& desc) {
    ++m_frameCounters.transientDraws;
    m_frameCounters.uploadBytes += desc.quadCount * sizeof(QuadInstance);
    if (!m_frameActive || desc.quadCount == 0 || !desc.instances) return;

    ensureEncoder();
    if (!m_encoder) return;

    const size_t quadCount = desc.quadCount < RHI::kMaxQuadsPerBatch
                                 ? desc.quadCount : RHI::kMaxQuadsPerBatch;

    const size_t bytes = quadCount * sizeof(QuadInstance);
    id<MTLBuffer> ibuf = nil;
    NSUInteger    ioffset = 0;
    void* dst = allocInstances(bytes, ibuf, ioffset);
    if (!dst) {deviceError();return;}
    std::memcpy(dst, desc.instances, bytes);
    drawInstances(ibuf, ioffset, quadCount, desc.textures, desc.textureCount, desc.samplers,
                  desc.blend, desc.viewProjection, desc.lighting, desc.lightingRevision,
                  desc.shader, desc.textureMask);
}

void MetalDevice::drawInstances(id<MTLBuffer> ibuf, NSUInteger ioffset, size_t quadCount,
                                const TextureHandle* textureHandles, size_t textureCount,
                                const SamplerCode* samplerCodes, BlendMode blend,
                                const glm::mat4& viewProjection,
                                const LightingUniforms* lighting, std::uint64_t lightingRevision,
                                ShaderHandle shader, std::uint16_t textureMask) {
    id<MTLRenderPipelineState> pso = pipelineFor(targetPixelFormat(m_currentTarget), blend, shader, RHI::batchVariant(lighting, textureMask));
    if (!pso) {deviceError();return;}
    if(!bindDrawState(pso, ibuf, ioffset, textureHandles, textureCount, samplerCodes,
                  viewProjection, lighting, lightingRevision, customVertex(shader, false) != nil)) return;
    m_encoder.indexed(MTLPrimitiveTypeTriangle,6,MTLIndexTypeUInt32,m_indexBuffer,0,quadCount);
}

bool MetalDevice::bindDrawState(id<MTLRenderPipelineState> pso, id<MTLBuffer> vertexBuffer,
                                NSUInteger vertexOffset, const TextureHandle* textureHandles,
                                size_t textureCount, const SamplerCode* samplerCodes,
                                const glm::mat4& viewProjection,
                                const LightingUniforms* lighting, std::uint64_t lightingRevision,
                                bool customVertexStage,bool skipLighting,bool skipTextures) {
    MetalUniforms uniforms{};
    uniforms.viewProjection = viewProjection;
    // Offscreen hedefte GL'in satır düzenini taklit et (bkz. shader yorumu).
    uniforms.flipY = (m_currentTarget == kDefaultRenderTarget) ? 1.f : -1.f;

    if (pso != m_boundPipeline) {
        m_encoder.pipeline(pso);
        m_boundPipeline = pso;
    }
    // Aynı arena parçası → yalnız ofseti güncelle (buffer yeniden bağlanmaz).
    if (vertexBuffer == m_boundInstanceBuffer) {
        m_encoder.vertexOffset(vertexOffset,0);
    } else {
        m_encoder.buffer(vertexBuffer,vertexOffset,0,0);
        m_boundInstanceBuffer = vertexBuffer;
    }
    if(!m_uniformsBound || std::memcmp(&uniforms,&m_boundUniforms,sizeof(uniforms))) {
        m_encoder.vertexBytes(&uniforms,sizeof(uniforms),1);
        m_boundUniforms=uniforms;m_uniformsBound=true;
    }
    // Aydınlatma bloğu: içerik (revizyon) değişince bağlanır. Kapalıyken
    // yalnız "kapalı" bayraklı başlık yeterlidir (ışık dizisi okunmaz) — ama
    // shader tam bloğu bildirdiği için boyut yine tam verilir.
    static const LightingUniforms kUnlit{ { 1.f, 1.f, 1.f, 0.f }, { 0.f, 0.f, 0.f, 0.f }, {} };
    const std::uint64_t lightingKey = lighting ? lightingRevision : 0;
    // Kullanıcının köşe aşaması (vertex()) TIME ve parametreleri aynı bloktan
    // okur: buffer(2). Yalnız bu shader'larda bağlanır (önbelleksiz).
    if (customVertexStage)
        m_encoder.vertexBytes((lighting ? lighting : &kUnlit),sizeof(LightingUniforms),2);
    if (!skipLighting && (!m_lightingBound || m_boundLightingKey != lightingKey || (lighting && !lightingRevision))) {
        const auto block=TiledLights::build(lighting ? *lighting : kUnlit);
        m_encoder.fragmentBytes(&block,sizeof(block),0);
        m_boundLightingKey = lightingKey;
        m_lightingBound = !lighting || lightingRevision!=0;
    }
#if MYENGINE_HAS_METAL4_SDK
    if(m_metal4 && m_metal4->failed()) {deviceError();return false;}
#endif
    if(skipTextures) return true;
    const size_t inputs=std::min(textureCount,size_t(RHI::kMaxBatchTextures));
    bool identical=m_textureInputsCached && inputs==m_boundTextureCount && m_boundTextureRevision==m_indexedTextureRevision;
    for(size_t i=0;identical && i<inputs;++i)
        identical=m_boundTextureInputs[i]==textureHandles[i] && m_boundSamplerInputs[i]==(samplerCodes?samplerCodes[i]:0);
    if(identical && (!customVertexStage || m_vertexTexturesBound)) return true;
    if(!identical) m_vertexTexturesBound=false;

    // Kullanılmayan slot'lar da geçerli bir dokuya bakmalı — slot 0 (beyaz)
    // ile doldurulur; shader statik olarak 16 slot'un tamamını görebilir.
    __unsafe_unretained id<MTLTexture>      fallbackTex = nil;
    __unsafe_unretained id<MTLSamplerState> fallbackSmp = nil;
    if (textureCount > 0) {
        if (const TextureEntry* first = findTexture(textureHandles[0])) {
            fallbackTex = first->texture;
            fallbackSmp = first->sampler;
        }
    }

    __unsafe_unretained id<MTLTexture>      textures[RHI::kMaxBatchTextures];
    __unsafe_unretained id<MTLSamplerState> samplers[RHI::kMaxBatchTextures];
    for (size_t i = 0; i < RHI::kMaxBatchTextures; ++i) {
        textures[i] = fallbackTex;
        samplers[i] = fallbackSmp;
        if (i < textureCount) {
            if (const TextureEntry* entry = findTexture(textureHandles[i])) {
                const SamplerCode code = samplerCodes ? samplerCodes[i] : 0;
                textures[i] = entry->texture;
                samplers[i] = code ? samplerFor(*entry, code) : entry->sampler;
                if(!samplers[i]) {deviceError();return false;}
            }
        }
    }
    // 32 ayrı çağrı yerine iki toplu çağrı; küme değişmediyse hiç çağrı yok.
    const NSRange all = NSMakeRange(0, RHI::kMaxBatchTextures);
    bool texturesChanged = !m_texturesBound;
    bool samplersChanged = !m_texturesBound;
    for (size_t i = 0; i < RHI::kMaxBatchTextures; ++i) {
        texturesChanged |= (textures[i] != m_boundTextures[i]);
        samplersChanged |= (samplers[i] != m_boundSamplers[i]);
    }
    if (texturesChanged) {
        m_encoder.textures(textures,all);
        for (size_t i = 0; i < RHI::kMaxBatchTextures; ++i) m_boundTextures[i] = textures[i];
    }
    if (samplersChanged) {
        m_encoder.samplers(samplers,all);
        for (size_t i = 0; i < RHI::kMaxBatchTextures; ++i) m_boundSamplers[i] = samplers[i];
    }
    m_texturesBound = true;
    if (customVertexStage) {
        m_encoder.textures(textures,all,0);
        m_encoder.samplers(samplers,all,0);
        m_vertexTexturesBound=true;
    }
    for(size_t i=0;i<inputs;++i) {m_boundTextureInputs[i]=textureHandles[i];m_boundSamplerInputs[i]=samplerCodes?samplerCodes[i]:0;}
    m_boundTextureCount=inputs;m_boundTextureRevision=m_indexedTextureRevision;m_textureInputsCached=true;
    return !hasDeviceError();
}

// ══════════════════════════════════════════════════════════════════════════════
//  Mesh (üçgen listesi)
// ══════════════════════════════════════════════════════════════════════════════
id<MTLRenderPipelineState> MetalDevice::meshPipelineFor(MTLPixelFormat format, BlendMode blend,
                                                        ShaderHandle shader) {
    for (const PipelineEntry& entry : m_meshPipelines)
        if (entry.format == format && entry.blend == blend && entry.shader == shader)
            return entry.pso;
    id<MTLFunction> fragment = customFragment(shader);
    if (shader != kDefaultShader && !fragment) return meshPipelineFor(format, blend);
    id<MTLRenderPipelineState> pso =
        buildPipeline(format, blend, true, fragment, nullptr, customVertex(shader, true));
    if (pso) m_meshPipelines.push_back({ format, blend, shader, pso });
    return pso;
}

// ══════════════════════════════════════════════════════════════════════════════
//  Kullanıcı shader'ları
// ══════════════════════════════════════════════════════════════════════════════
ShaderHandle MetalDevice::createShader(const ShaderDesc& desc, std::string& error) try {
    if (!desc.msl || !*desc.msl) {
        error = "Metal için MSL kaynağı yok";
        return kDefaultShader;
    }
    @autoreleasepool {
        NSError* nsError = nil;
        MTLCompileOptions* options = [MTLCompileOptions new];
        CustomShader shader;
        shader.library = [m_device newLibraryWithSource:[NSString stringWithUTF8String:desc.msl]
                                                options:options
                                                  error:&nsError];
        if (!shader.library) {
            error = std::string("MSL derlenemedi: ") +
                    (nsError ? nsError.localizedDescription.UTF8String : "?");
            return kDefaultShader;
        }
        shader.fragment = [shader.library
            newFunctionWithName:[NSString stringWithUTF8String:desc.mslEntry ? desc.mslEntry
                                                                            : "fs_custom"]];
        if (!shader.fragment) {
            error = "MSL giriş noktası bulunamadı";
            return kDefaultShader;
        }
        if (desc.hasVertex()) {
            for (int mesh = 0; mesh < 2; ++mesh) {
                if (!desc.mslVertex[mesh] || !*desc.mslVertex[mesh]) {
                    error = "Metal için köşe aşaması (MSL) yok";
                    return kDefaultShader;
                }
                shader.vertexLibrary[mesh] =
                    [m_device newLibraryWithSource:[NSString stringWithUTF8String:desc.mslVertex[mesh]]
                                           options:options
                                             error:&nsError];
                if (!shader.vertexLibrary[mesh]) {
                    error = std::string("MSL köşe aşaması derlenemedi: ") +
                            (nsError ? nsError.localizedDescription.UTF8String : "?");
                    return kDefaultShader;
                }
                shader.vertex[mesh] = [shader.vertexLibrary[mesh]
                    newFunctionWithName:[NSString stringWithUTF8String:desc.mslVertexEntry
                                                                        ? desc.mslVertexEntry
                                                                        : "vs_custom"]];
                if (!shader.vertex[mesh]) {
                    error = "MSL köşe giriş noktası bulunamadı";
                    return kDefaultShader;
                }
            }
        }
        // Köşe/fragment arayüz uyumu pipeline kurulurken denetlenir: hatayı
        // çizim anında değil şimdi raporla (pencere biçimi, varsayılan karışım).
        const MTLPixelFormat probeFormat = m_layer ? m_layer.pixelFormat : MTLPixelFormatBGRA8Unorm;
        for (const bool mesh : { false, true }) {
            if (!buildPipeline(probeFormat, BlendMode::Mix, mesh, shader.fragment, &error,
                               shader.vertex[mesh ? 1 : 0]))
                return kDefaultShader;
        }
        if(metalFault("shader.metadata")) throw std::bad_alloc();
        size_t slot=0;while(slot<m_shaders.size() && m_shaders[slot].fragment) ++slot;
        if(slot==m_shaders.size()) m_shaders.emplace_back();
        const auto handle=metalFault("shader.handle")?0:m_shaderSlots.create(slot);
        if(!handle) {error="Metal shader handle allocation failed";return 0;}
        m_shaders[slot]=shader;
        return handle;
    }
} catch(const std::bad_alloc&) {error="Metal shader metadata allocation failed";return 0;}

void MetalDevice::destroyShader(ShaderHandle shader) {
    if (shader == kDefaultShader || m_shaderSlots.index(shader) >= m_shaders.size()) return;
    // Uçuştaki komut buffer'ları pipeline'larını kendileri tutar (ARC).
    auto drop = [&](std::vector<PipelineEntry>& list) {
        for (const PipelineEntry& e : list)
            if (e.shader == shader && e.pso == m_boundPipeline) m_boundPipeline = nil;
        list.erase(std::remove_if(list.begin(), list.end(),
                                  [&](const PipelineEntry& e) { return e.shader == shader; }),
                   list.end());
    };
    drop(m_pipelines);
    drop(m_meshPipelines);
    m_shaders[m_shaderSlots.index(shader)] = CustomShader{};
    m_shaderSlots.erase(shader);
}

void MetalDevice::submitMesh(const MeshDrawDesc& desc) {
    if (!m_frameActive || !desc.vertices || !desc.indices || desc.vertexCount == 0 ||
        desc.indexCount < 3)
        return;
    ensureEncoder();
    if (!m_encoder) return;
    id<MTLRenderPipelineState> pso =
        meshPipelineFor(targetPixelFormat(m_currentTarget), desc.blend, desc.shader);
    if (!pso) {deviceError();return;}
    const size_t vbytes = desc.vertexCount * sizeof(MeshVertex);
    const size_t ibytes = desc.indexCount * sizeof(std::uint32_t);
    id<MTLBuffer> vbuf = nil, ibuf = nil;
    NSUInteger voff = 0, ioff = 0;
    void* vdst = allocInstances(vbytes, vbuf, voff);
    if (!vdst) {deviceError();return;}
    std::memcpy(vdst, desc.vertices, vbytes);
    void* idst = allocInstances(ibytes, ibuf, ioff);
    if (!idst) {deviceError();return;}
    std::memcpy(idst, desc.indices, ibytes);
    m_frameCounters.uploadBytes += vbytes + ibytes;
    if(!bindDrawState(pso, vbuf, voff, desc.textures, desc.textureCount, desc.samplers,
                  desc.viewProjection, desc.lighting, desc.lightingRevision,
                  customVertex(desc.shader, true) != nil)) return;
    m_encoder.indexed(MTLPrimitiveTypeTriangle,desc.indexCount,MTLIndexTypeUInt32,ibuf,ioff);
}

// ══════════════════════════════════════════════════════════════════════════════
//  Tam ekran geçiş (post-processing)
// ══════════════════════════════════════════════════════════════════════════════
id<MTLRenderPipelineState> MetalDevice::postPipelineFor(MTLPixelFormat format,bool additive,PostPass pass,std::uint32_t features) {
    for (const PostPipelineEntry& entry : m_postPipelines)
        if (entry.format == format && entry.additive == additive && entry.pass==pass && entry.features==features) return entry.pso;
    @autoreleasepool {
        MTLRenderPipelineDescriptor* pd = [MTLRenderPipelineDescriptor new];
        pd.vertexFunction   = m_pipelineCompiler.function(m_library,@"vs_post");
        MTLFunctionConstantValues* constants=[MTLFunctionConstantValues new];
        const int passValue=static_cast<int>(pass);
        [constants setConstantValue:&passValue type:MTLDataTypeInt atIndex:7];
        [constants setConstantValue:&features type:MTLDataTypeUInt atIndex:8];
        NSError* functionError=nil;
        pd.fragmentFunction = m_pipelineCompiler.function(m_library,@"fs_post",constants,&functionError);
        if(!pd.fragmentFunction) {LOG_ERROR("Metal post specialization: "<<functionError.localizedDescription.UTF8String);return nil;}
        pd.colorAttachments[0].pixelFormat = format;
        if (additive) {
            MTLRenderPipelineColorAttachmentDescriptor* att = pd.colorAttachments[0];
            att.blendingEnabled             = YES;
            att.rgbBlendOperation           = MTLBlendOperationAdd;
            att.alphaBlendOperation         = MTLBlendOperationAdd;
            att.sourceRGBBlendFactor        = MTLBlendFactorOne;
            att.destinationRGBBlendFactor   = MTLBlendFactorOne;
            att.sourceAlphaBlendFactor      = MTLBlendFactorOne;
            att.destinationAlphaBlendFactor = MTLBlendFactorOne;
        }
        NSError* error = nil;
        id<MTLRenderPipelineState> pso =
            m_pipelineCompiler.render(pd,&error);
        if (!pso) {
            LOG_ERROR("Metal post pipeline oluşturulamadı: "
                      << (error ? error.localizedDescription.UTF8String : "?"));
            return nil;
        }
#if MYENGINE_HAS_METAL4_SDK
        if(m_metal4) m_metal4->persist(pso);
#endif
        m_postPipelines.push_back({ format, additive, pass, features, pso });
        return pso;
    }
}

bool MetalDevice::rasterBloom(const BloomDownsampleDesc& desc,id<MTLTexture> source,id<MTLTexture> __strong const* targets) {
    for(int i=0;i<2;++i) if(!m_bloomRasterPSO[i]) {
        const bool extract=i==0;auto values=[MTLFunctionConstantValues new];
        [values setConstantValue:&extract type:MTLDataTypeBool atIndex:9];
        NSError* error=nil;auto fragment=m_pipelineCompiler.function(m_library,@"fs_bloom_raster",values,&error);
        auto pd=[MTLRenderPipelineDescriptor new];pd.vertexFunction=m_pipelineCompiler.function(m_library,@"vs_post");pd.fragmentFunction=fragment;
        pd.colorAttachments[0].pixelFormat=MTLPixelFormatRGBA16Float;
        m_bloomRasterPSO[i]=m_pipelineCompiler.render(pd,&error);++m_frameCounters.pipelineCreations;
        if(!m_bloomRasterPSO[i]) {deviceError();return false;}
#if MYENGINE_HAS_METAL4_SDK
        if(m_metal4) m_metal4->persist(m_bloomRasterPSO[i]);
#endif
    }
    flushPendingClear();endEncoder();
    const auto saved=m_currentTarget;const auto viewport=m_viewport;const auto scissor=m_scissor;
    const bool viewportSet=m_viewportSet,scissorSet=m_scissorSet;
    for(unsigned i=0;i<desc.levels;++i) {
        bindRenderTarget(desc.targets[i]);ensureEncoder(true);
        if(!m_encoder) {deviceError();break;}
        PostUniforms uniforms{};uniforms.flipY=-1;
        uniforms.params[0]={float(targets[i].width),float(targets[i].height),desc.threshold,desc.knee};
        m_encoder.pipeline(m_bloomRasterPSO[i?1:0]);
        m_encoder.vertexBytes(&uniforms,sizeof(uniforms),0);m_encoder.fragmentBytes(&uniforms,sizeof(uniforms),0);
        m_encoder.texture(i?targets[i-1]:source,0);m_encoder.primitives(MTLPrimitiveTypeTriangle,0,3);
        endEncoder();
    }
    bindRenderTarget(saved);m_viewport=viewport;m_scissor=scissor;m_viewportSet=viewportSet;m_scissorSet=scissorSet;
    resetBindingCache();return !hasDeviceError();
}

bool MetalDevice::downsampleBloom(const BloomDownsampleDesc& desc) {
    if(!m_frameActive || desc.levels<2 || desc.levels>4) return false;
    const auto* input=findTexture(desc.source);
    if(!input || input->texture.pixelFormat!=MTLPixelFormatRGBA16Float) return false;
    id<MTLTexture> targets[4];
    auto width=input->texture.width,height=input->texture.height;
    for(unsigned i=0;i<desc.levels;++i) {
        if(!desc.targets[i] || (width&1u) || (height&1u)) return false;
        auto t=targetTexture(desc.targets[i]);width/=2;height/=2;
        if(!t || t==input->texture || t.pixelFormat!=MTLPixelFormatRGBA16Float ||
           (!rasterBloomEnabled() && !(t.usage&MTLTextureUsageShaderWrite)) || t.width!=width || t.height!=height) return false;
        for(unsigned j=0;j<i;++j) if(t==targets[j]) return false;
        targets[i]=t;
    }
    if(rasterBloomEnabled()) return rasterBloom(desc,input->texture,targets);
    if(!m_bloomAttempted) {
        m_bloomAttempted=true;NSError* error=nil;
        auto library=loadMetalLibrary(m_device,4,&error);
        if(library) m_bloomPipeline=m_pipelineCompiler.compute(m_pipelineCompiler.function(library,@"downsampleBloom"),&error);
#if MYENGINE_HAS_METAL4_SDK
        if(m_metal4) m_metal4->persist(m_bloomPipeline);
#endif
        if(!m_bloomPipeline) LOG_WARN("Metal fused bloom unavailable: " << (error?error.localizedDescription.UTF8String:"unknown"));
    }
    if(!m_bloomPipeline || m_bloomPipeline.maxTotalThreadsPerThreadgroup<64) return false;
    flushPendingClear();endEncoder();
    auto encoder=computeEncoder();
    if(!encoder) {deviceError();return false;}
    encoder.pipeline(m_bloomPipeline);
    encoder.texture(input->texture,0);
    for(unsigned i=0;i<4;++i) encoder.texture(targets[std::min(i,desc.levels-1)],i+1);
    struct Params { std::uint32_t levels;float threshold,knee;std::uint32_t pad; } pc{desc.levels,desc.threshold,desc.knee,0};
    encoder.bytes(&pc,sizeof(pc),0);
    encoder.dispatch(MTLSizeMake((targets[0].width+7)/8,(targets[0].height+7)/8,1),MTLSizeMake(8,8,1));
    encoder.end();
    resetBindingCache();
    return true;
}

void MetalDevice::drawFullscreen(const FullscreenDesc& desc) {
    if (!m_frameActive) return;
    ensureEncoder(desc.overwritesTarget && !desc.additive);
    if (!m_encoder) return;
    id<MTLRenderPipelineState> pso =
        postPipelineFor(targetPixelFormat(m_currentTarget),desc.additive,desc.pass,
            (desc.params[0].y>.5f?1u:0u)|(desc.params[1].w>.5f?2u:0u)|(desc.params[3].w>.5f?4u:0u));
    if (!pso) {deviceError();return;}

    PostUniforms uniforms{};
    for (int i = 0; i < 4; ++i) uniforms.params[i] = desc.params[i];
    uniforms.pass  = static_cast<float>(desc.pass);
    // Batch ile aynı: offscreen hedefte GL satır düzeni taklit edilir.
    uniforms.flipY = (m_currentTarget == kDefaultRenderTarget) ? 1.f : -1.f;

    m_encoder.pipeline(pso);
    m_encoder.vertexBytes(&uniforms,sizeof(uniforms),0);
    m_encoder.fragmentBytes(&uniforms,sizeof(uniforms),0);
    for (NSUInteger i = 0; i < 2; ++i) {
        TextureHandle handle = desc.textures[i] ? desc.textures[i] : desc.textures[0];
        if (const TextureEntry* entry = findTexture(handle)) {
            m_encoder.texture(entry->texture,i);
            m_encoder.sampler(entry->sampler,i);
        }
    }
    m_encoder.primitives(MTLPrimitiveTypeTriangle,0,3);
    // Pipeline, vertex tamponu 0 ve doku yuvaları 0-1 değişti.
    resetBindingCache();
}

// ══════════════════════════════════════════════════════════════════════════════
//  Kalıcı instance tamponları
// ══════════════════════════════════════════════════════════════════════════════
id<MTLRenderPipelineState> MetalDevice::spritePipelineFor(MTLPixelFormat format,BlendMode blend,std::uint8_t variant,bool linear) {
    const std::uint16_t key=variant|(linear?256u:0u);
    for(const auto& entry:m_spritePipelines)
        if(entry.format==format && entry.blend==blend && entry.variant==key) return entry.pso;
    const bool ordinary=(variant&64u)!=0;
    const bool ordered=(variant&128u)!=0;
    const auto shaderVariant=variant&15u;
    const bool solid=(variant&32u)!=0,packed=(variant&16u)!=0 || solid;
    if(ordinary && !m_spriteLibrary) {
        NSError* error=nil;
        m_spriteLibrary=loadMetalLibrary(m_device,1,&error);
        if(!m_spriteLibrary) {LOG_ERROR("Metal ordinary sprite shader: "<<error.localizedDescription.UTF8String);return nil;}
    }
    auto library=ordinary?m_spriteLibrary:m_library;
    NSString* fragment=shaderVariant==2?@"fs_single0":shaderVariant==3?@"fs_single1":shaderVariant?@"fs_unlit":@"fs_batch";
    NSString* vertex=ordered?(shaderVariant?@"vs_sprite_pull_unlit":@"vs_sprite_pull"):
        (shaderVariant?@"vs_sprite_unlit":@"vs_sprite");
    if(solid) {fragment=@"fs_sprite_solid";vertex=ordered?@"vs_sprite_pull_solid":@"vs_sprite_solid";}
    else if(packed) {
        fragment=shaderVariant==2?@"fs_sprite_packed_single0":shaderVariant==3?@"fs_sprite_packed_single1":@"fs_sprite_packed";
        vertex=ordered?@"vs_sprite_pull_packed":@"vs_sprite_packed";
    }
    if(linear) vertex=ordered?(solid?@"vs_sprite_linear_pull_solid":packed?@"vs_sprite_linear_pull_packed":shaderVariant?@"vs_sprite_linear_pull_unlit":@"vs_sprite_linear_pull"):
        (solid?@"vs_sprite_linear_solid":packed?@"vs_sprite_linear_packed":shaderVariant?@"vs_sprite_linear_unlit":@"vs_sprite_linear");
    auto pipeline=buildPipeline(format,blend,false,m_pipelineCompiler.function(library,fragment),nullptr,
        m_pipelineCompiler.function(library,vertex),true,true,ordered||linear,packed);
    if(pipeline) m_spritePipelines.push_back({format,blend,key,pipeline});
    return pipeline;
}
InstanceBufferHandle MetalDevice::createSpriteBuffer(const SpriteStreamUpdate& update) {
    if(!SpriteStreamHistory::validUpdate(update) || !RHI::bufferRangeFits(std::max<size_t>(update.count,1),32,maxBufferBytes())) return 0;
    size_t slot=0; while(slot<m_sprites.size() && m_sprites[slot].alive) ++slot;
    if(slot==m_sprites.size()) m_sprites.emplace_back();
    m_sprites[slot].alive=true;
    const auto handle=m_spriteSlots.create(slot);
    if(!handle) {m_sprites[slot].alive=false;return 0;}
    updateSpriteBuffer(handle,update);
    if(hasDeviceError()) {destroySpriteBuffer(handle);return 0;}
    return handle;
}
void MetalDevice::updateSpriteBuffer(InstanceBufferHandle handle,const SpriteStreamUpdate& update) {
    if(!handle || m_spriteSlots.index(handle)>=m_sprites.size()) return;
    if(!RHI::bufferRangeFits(std::max<size_t>(update.count,1),32,maxBufferBytes())) {deviceError();return;}
    auto& sprite=m_sprites[m_spriteSlots.index(handle)];
    const bool resized=sprite.history.count()!=update.count;
    const bool initial=sprite.history.revision()==0;
    if(!sprite.alive || !sprite.history.record(update)) { deviceError(); return; }
    if(m_fastSprites && (initial || resized || update.appearanceRangeCount)) {
        const bool full=initial || resized || (update.appearanceRangeCount==1 && update.appearanceRanges[0].first==0 && update.appearanceRanges[0].count==update.count);
        if(full) sprite.mayHaveSdf=false;
        const auto inspect=[&](size_t first,size_t count) {
            for(size_t i=first;!sprite.mayHaveSdf && i<first+count;++i) {
                const float code=update.appearances[i].texIndex;
                sprite.mayHaveSdf=!std::isfinite(code) || code<0 || code>2047 || (static_cast<unsigned>(code+.5f)&1024u)!=0;
            }
        };
        if(full) inspect(0,update.count);
        else for(size_t i=0;i<update.appearanceRangeCount && !sprite.mayHaveSdf;++i)
            inspect(update.appearanceRanges[i].first,update.appearanceRanges[i].count);
    }
    const auto completed=m_completedSerial.load();
    auto upload=[&](SpriteVersions& stream,const void* source,bool appearance,bool dirty) {
        if(!dirty && !resized && !stream.versions.empty()) {
            stream.versions[stream.current].revision=sprite.history.revision(); return;
        }
        size_t index=stream.current;
        if(stream.versions.empty() || stream.versions[index].lastUse>completed || stream.versions[index].capacity<update.count) {
            index=0;
            while(index<stream.versions.size() && (stream.versions[index].lastUse>completed || stream.versions[index].capacity<update.count)) ++index;
            if(index==stream.versions.size()) {
                SpriteVersion version; version.capacity=RHI::grownBufferCapacity(update.count,256,maxBufferBytes()/32);
                version.buffer=[m_device newBufferWithLength:version.capacity*32 options:MTLResourceStorageModeShared];
                if(!version.buffer) { deviceError(); return; }
                ++m_frameCounters.bufferAllocations;
                stream.versions.push_back(version);
            }
        }
        stream.current=index; auto& version=stream.versions[index];
        auto ranges=sprite.history.since(version.revision);
        const auto bytes=SpriteStreamHistory::copy(version.buffer.contents,source,32,appearance?ranges.appearances:ranges.transforms);
        m_frameCounters.uploadBytes+=bytes;
        (appearance?m_frameCounters.appearanceBytes:m_frameCounters.transformBytes)+=bytes;
        version.revision=sprite.history.revision(); version.lastUse=0;
    };
    upload(sprite.transforms,update.transforms,false,update.transformRangeCount!=0);
    upload(sprite.appearances,update.appearances,true,update.appearanceRangeCount!=0);
}
void MetalDevice::destroySpriteBuffer(InstanceBufferHandle handle) {
    if(!handle || m_spriteSlots.index(handle)>=m_sprites.size()) return;
    auto& sprite=m_sprites[m_spriteSlots.index(handle)];
    sprite=SpriteBuffer{};
    m_spriteSlots.erase(handle);
}
uint8_t MetalDevice::spriteVariant(const RetainedDrawDesc& desc,const SpriteBuffer& sprite,bool ordered) const {
    uint8_t variant=RHI::batchVariant(desc.lighting,desc.textureMask);
    if(m_fastSprites && variant && desc.shader==kDefaultShader) {
        variant|=16u;
        const auto mask=desc.textureMask;
        if(!sprite.mayHaveSdf && (!ordered || desc.ordinarySprite) && mask && !(mask&(mask-1)) && desc.textures) {
            unsigned slot=0;while(!(mask&(1u<<slot))) ++slot;
            if(slot<desc.textureCount) if(const auto* texture=findTexture(desc.textures[slot]);texture && texture->solidWhite) variant|=32u;
        }
    }
    return variant|(ordered?128u:0u)|(desc.ordinarySprite?64u:0u);
}
void MetalDevice::submitOrderedSprites(const RetainedDrawDesc& desc,InstanceBufferHandle order) {
    if(!m_frameActive || !desc.count || !desc.buffer || m_spriteSlots.index(desc.buffer)>=m_sprites.size() || !order || m_retainedSlots.index(order)>=m_retained.size()) return;
    auto& sprite=m_sprites[m_spriteSlots.index(desc.buffer)];auto& sequence=m_retained[m_retainedSlots.index(order)];
    if(!sprite.alive || sprite.transforms.versions.empty() || sprite.appearances.versions.empty() ||
       !sequence.buffer || desc.first != 0 || RHI::packedOrderBlocks(desc.count)>sequence.count ||
       sprite.history.count()>maxSpriteOrderingRecords()) {deviceError();return;}
    auto& transform=sprite.transforms.versions[sprite.transforms.current];
    auto& appearance=sprite.appearances.versions[sprite.appearances.current];
    transform.lastUse=appearance.lastUse=sequence.lastUse=frameNumber();
    ensureEncoder();if(!m_encoder) return;
    const bool linear=m_linearSprites && desc.ordinarySprite && !sprite.mayHaveSdf;
    const uint8_t variant=spriteVariant(desc,sprite,true);
    const auto pipeline=spritePipelineFor(targetPixelFormat(m_currentTarget),desc.blend,variant,linear);
    if(!pipeline) {deviceError();return;}
    if(!bindDrawState(pipeline,transform.buffer,0,desc.textures,desc.textureCount,desc.samplers,
        desc.viewProjection,desc.lighting,desc.lightingRevision,false,(variant&16u)!=0,(variant&32u)!=0)) return;
    m_encoder.buffer(appearance.buffer,0,2,0);
    m_encoder.buffer(sequence.buffer,0,3,0);
    drawSpriteGeometry(desc.count,linear);
    ++m_frameCounters.retainedDraws;++m_frameCounters.gpuOrderDraws;
}

void MetalDevice::drawSpriteGeometry(size_t count,bool linear) {
    if(!linear) {m_encoder.indexed(MTLPrimitiveTypeTriangle,6,MTLIndexTypeUInt32,m_indexBuffer,0,count);return;}
    if(count>m_linearCapacity) {
        if(!RHI::bufferRangeFits(count,6*sizeof(std::uint32_t),maxBufferBytes()) || count>std::numeric_limits<std::uint32_t>::max()/4) {deviceError();return;}
        auto next=[m_device newBufferWithLength:count*6*sizeof(std::uint32_t) options:MTLResourceStorageModeShared];
        if(!next) {deviceError();return;}
        auto* indices=static_cast<std::uint32_t*>(next.contents);
        for(size_t i=0;i<count;++i) for(unsigned j=0;j<6;++j) indices[i*6+j]=std::uint32_t(i*4)+RHI::kQuadIndices[j];
        m_linearIndices=next;m_linearCapacity=count;++m_frameCounters.bufferAllocations;
    }
    m_encoder.indexed(MTLPrimitiveTypeTriangle,count*6,MTLIndexTypeUInt32,m_linearIndices,0,1);
}

void MetalDevice::submitSpriteBuffer(const RetainedDrawDesc& desc) {
    if(!m_frameActive || !desc.buffer || m_spriteSlots.index(desc.buffer)>=m_sprites.size() || !desc.count) return;
    auto& sprite=m_sprites[m_spriteSlots.index(desc.buffer)];
    if(!sprite.alive || sprite.transforms.versions.empty() || sprite.appearances.versions.empty() || desc.first>=sprite.history.count()) return;
    auto& appearance=sprite.appearances.versions[sprite.appearances.current];
    auto& version=sprite.transforms.versions[sprite.transforms.current]; appearance.lastUse=version.lastUse=frameNumber();
    ensureEncoder(); if(!m_encoder) return;
    const bool linear=m_linearSprites && desc.ordinarySprite && !sprite.mayHaveSdf;
    const auto variant=spriteVariant(desc,sprite);
    auto pipeline=spritePipelineFor(targetPixelFormat(m_currentTarget),desc.blend,variant,linear);
    if(!pipeline) { deviceError(); return; }
    if(!bindDrawState(pipeline,version.buffer,desc.first*32,desc.textures,desc.textureCount,desc.samplers,desc.viewProjection,
                  desc.lighting,desc.lightingRevision,false,(variant&16u)!=0,(variant&32u)!=0)) return;
    m_encoder.buffer(appearance.buffer,desc.first*32,2,0);
    drawSpriteGeometry(std::min(desc.count,sprite.history.count()-desc.first),linear);
    ++m_frameCounters.retainedDraws;
}

void MetalDevice::submitIndexedSprites(const RetainedDrawDesc& desc) {
    if(!m_frameActive || !m_indexedEncoder || !desc.buffer || m_spriteSlots.index(desc.buffer)>=m_sprites.size() || !desc.count ||
       !desc.textures || desc.textureCount!=IndexedTextures::Count || desc.shader!=kDefaultShader) return;
    auto& sprite=m_sprites[m_spriteSlots.index(desc.buffer)];
    if(!sprite.alive || sprite.transforms.versions.empty() || sprite.appearances.versions.empty() || desc.first>=sprite.history.count()) return;
    const auto* fallback=findTexture(desc.textures[0]);if(!fallback) return;
    IndexedTextures::Key key;
    __unsafe_unretained id<MTLTexture> textures[IndexedTextures::Count];
    __unsafe_unretained id<MTLSamplerState> samplers[IndexedTextures::Count];
    for(size_t i=0;i<IndexedTextures::Count;++i) {
        const auto* texture=findTexture(desc.textures[i]);const bool valid=texture!=nullptr;if(!texture) texture=fallback;
        const auto code=valid && desc.samplers?desc.samplers[i]:0;
        textures[i]=texture->texture;samplers[i]=samplerFor(*texture,code);
        key.textures[i]=reinterpret_cast<std::uintptr_t>((__bridge void*)textures[i]);key.samplers[i]=code;
    }
    auto& tables=m_indexedTables[m_frameIndex];auto found=tables.find(key);
    if(found==tables.end()) {
        IndexedTable table;
        table.arguments=[m_device newBufferWithLength:m_indexedEncoder.encodedLength options:MTLResourceStorageModeShared];
        if(!table.arguments) {deviceError();return;}
        [m_indexedEncoder setArgumentBuffer:table.arguments offset:0];
        [m_indexedEncoder setTextures:textures withRange:NSMakeRange(0,IndexedTextures::Count)];
        [m_indexedEncoder setSamplerStates:samplers withRange:NSMakeRange(IndexedTextures::Count,IndexedTextures::Count)];
        for(size_t i=0;i<IndexedTextures::Count;++i) {table.resources[i]=textures[i];table.samplers[i]=samplers[i];}
        found=tables.emplace(key,std::move(table)).first;++m_frameCounters.bufferAllocations;
    }
    const bool unlit=RHI::batchVariant(desc.lighting,0)!=0;
    const std::uint8_t variant=unlit?(m_fastSprites && desc.ordinarySprite && !sprite.mayHaveSdf && m_indexedFunctions[2]?2:1):0;
    const bool linear=m_linearSprites && desc.ordinarySprite && !sprite.mayHaveSdf;
    const std::uint16_t pipelineKey=variant|(linear?256u:0u);
    const auto format=targetPixelFormat(m_currentTarget);id<MTLRenderPipelineState> pipeline=nil;
    for(const auto& e:m_indexedPipelines) if(e.format==format && e.blend==desc.blend && e.variant==pipelineKey) {pipeline=e.pso;break;}
    if(!pipeline) {
        pipeline=buildPipeline(format,desc.blend,false,m_indexedFunctions[variant],nullptr,
            m_pipelineCompiler.function(m_library,linear?(variant==2?@"vs_sprite_linear_packed":variant?@"vs_sprite_linear_unlit":@"vs_sprite_linear"):
                (variant==2?@"vs_sprite_packed":variant?@"vs_sprite_unlit":@"vs_sprite")),true,true,linear,variant==2);
        if(pipeline) m_indexedPipelines.push_back({format,desc.blend,pipelineKey,pipeline});
    }
    if(!pipeline) {deviceError();return;}
    auto& transform=sprite.transforms.versions[sprite.transforms.current];auto& appearance=sprite.appearances.versions[sprite.appearances.current];
    transform.lastUse=appearance.lastUse=frameNumber();ensureEncoder();if(!m_encoder) return;
    // Reuse the existing VP/lighting and vertex state; the indexed fragment
    // reads its separate argument buffer instead of the legacy texture slots.
    if(!bindDrawState(pipeline,transform.buffer,desc.first*32,desc.textures,1,desc.samplers,desc.viewProjection,desc.lighting,desc.lightingRevision,false,variant!=0,true)) return;
    const auto& table=found->second;
    m_encoder.resources(table.resources.data(),IndexedTextures::Count,MTLResourceUsageRead,MTLRenderStageFragment);
    m_encoder.buffer(table.arguments,0,1,1);
    m_encoder.buffer(appearance.buffer,desc.first*32,2,0);
    drawSpriteGeometry(std::min(desc.count,sprite.history.count()-desc.first),linear);
    ++m_frameCounters.retainedDraws;
}

InstanceBufferHandle MetalDevice::createInstanceBuffer(const QuadInstance* data, size_t count) try {
    if(!RHI::bufferRangeFits(std::max<size_t>(count,1),sizeof(QuadInstance),maxBufferBytes())) return 0;
    m_frameCounters.uploadBytes += data ? count * sizeof(QuadInstance) : 0;
    if (!m_device) return kInvalidInstanceBuffer;
    if (count == 0) data = nullptr;   // boş tampon: kopyalanacak öğe yok (tek öğelik yer ayrılır)
    RetainedBuffer rb;
    const NSUInteger bytes = static_cast<NSUInteger>(std::max<size_t>(count, 1) * sizeof(QuadInstance));
    ++m_frameCounters.bufferAllocations;
    rb.buffer = data ? [m_device newBufferWithBytes:data length:bytes
                                            options:MTLResourceStorageModeShared]
                     : [m_device newBufferWithLength:bytes options:MTLResourceStorageModeShared];
    if (!rb.buffer) return kInvalidInstanceBuffer;
    rb.count = data ? count : 0;
    if(metalFault("buffer.metadata")) throw std::bad_alloc();
    size_t slot=0;while(slot<m_retained.size() && m_retained[slot].buffer) ++slot;
    if(slot==m_retained.size()) m_retained.emplace_back();
    const auto handle=metalFault("buffer.handle")?0:m_retainedSlots.create(slot);
    if(!handle) return 0;
    m_retained[slot]=std::move(rb);
    return handle;
} catch(const std::bad_alloc&) {return 0;}

void MetalDevice::updateInstanceBuffer(InstanceBufferHandle buffer, const QuadInstance* data,
                                       size_t count) {
    if(!RHI::bufferRangeFits(std::max<size_t>(count,1),sizeof(QuadInstance),maxBufferBytes())) {deviceError();return;}
    m_frameCounters.uploadBytes += data ? count * sizeof(QuadInstance) : 0;
    if (buffer == kInvalidInstanceBuffer || m_retainedSlots.index(buffer) >= m_retained.size()) return;
    RetainedBuffer& rb = m_retained[m_retainedSlots.index(buffer)];
    if (!rb.buffer) return;
    if (count == 0) data = nullptr;   // boş tampon: kopyalanacak öğe yok
    const NSUInteger bytes = static_cast<NSUInteger>(std::max<size_t>(count, 1) * sizeof(QuadInstance));
    const auto completed = m_completedSerial.load();
    if (rb.lastUse > completed || rb.buffer.length < bytes) {
        rb.previous.push_back({rb.buffer, rb.lastUse});
        rb.buffer = nil;
        for (size_t i = 0; i < rb.previous.size(); ++i) {
            if (rb.previous[i].lastUse <= completed && rb.previous[i].buffer.length >= bytes) {
                rb.buffer = rb.previous[i].buffer;
                rb.previous.erase(rb.previous.begin() + static_cast<std::ptrdiff_t>(i));
                break;
            }
        }
        if (!rb.buffer) {
            const NSUInteger capacity=RHI::grownBufferCapacity(bytes,4096,maxBufferBytes());
            rb.buffer = [m_device newBufferWithLength:capacity options:MTLResourceStorageModeShared];
            ++m_frameCounters.bufferAllocations;
        }
        rb.previous.erase(std::remove_if(rb.previous.begin(), rb.previous.end(), [&](const RetainedVersion& v) {
            return v.lastUse <= completed && v.buffer.length < bytes;
        }), rb.previous.end());
    }
    if (!rb.buffer) { deviceError(); rb.count = 0; return; }
    if (data) std::memcpy(rb.buffer.contents, data, count * sizeof(QuadInstance));
    rb.count = data ? count : 0;
    rb.lastUse = 0;
    m_boundInstanceBuffer = nil;
}

void MetalDevice::destroyInstanceBuffer(InstanceBufferHandle buffer) {
    if (buffer == kInvalidInstanceBuffer || m_retainedSlots.index(buffer) >= m_retained.size()) return;
    m_retained[m_retainedSlots.index(buffer)] = RetainedBuffer{};
    m_retainedSlots.erase(buffer);
    m_boundInstanceBuffer = nil;
}

void MetalDevice::submitCulled(const RetainedDrawDesc& desc, const glm::vec4& bounds) {
    if (!m_frameActive || !desc.buffer || m_retainedSlots.index(desc.buffer) >= m_retained.size() || !desc.count) return;
    RetainedBuffer& rb = m_retained[m_retainedSlots.index(desc.buffer)];
    if (!rb.buffer || desc.first >= rb.count) return;
    const size_t count = std::min(desc.count, rb.count - desc.first);
    if (!m_cullPipeline || desc.shader != kDefaultShader) { submitRetained(desc); return; }
    const size_t groups = (count + 255) / 256;
    id<MTLBuffer> output = nil, scratch = nil, args = nil;
    NSUInteger outOffset = 0, scratchOffset = 0, argsOffset = 0;
    if (!allocInstances(count * sizeof(QuadInstance), output, outOffset) ||
        !allocInstances((count + groups) * sizeof(uint32_t), scratch, scratchOffset) ||
        !allocInstances(5 * sizeof(uint32_t), args, argsOffset)) { deviceError(); return; }
    rb.lastUse = frameNumber();
    endEncoder();
    // Keep autoreleased encoders inside this call; the command buffer and the
    // frame arena retain all submitted resources until completion.
    @autoreleasepool {
        // Keep the three stable compaction phases in one compute pass. Barriers
        // publish each phase's scratch/argument writes before its consumers.
        GpuCullParams params{bounds, static_cast<uint32_t>(count), static_cast<uint32_t>(desc.first), 0, 0};
        auto enc=computeEncoder(true);
        if(!enc) {deviceError();return;}
        enc.pipeline(m_cullPipeline);
        enc.buffer(rb.buffer,0,0);enc.buffer(output,outOffset,1);
        enc.buffer(scratch,scratchOffset,2);enc.buffer(args,argsOffset,3);
        for (uint32_t phase = 0; phase < 3; ++phase) {
            params.phase = phase;
            enc.bytes(&params,sizeof(params),4);
            enc.dispatch(MTLSizeMake(phase==1?1:groups,1,1),MTLSizeMake(256,1,1));
            if(phase<2) enc.bufferBarrier();
        }
        enc.end();
    }
    rb.lastUse = frameNumber();
    ensureEncoder();
    if (!m_encoder) return;
    auto pipeline = pipelineFor(targetPixelFormat(m_currentTarget), desc.blend, desc.shader, RHI::batchVariant(desc.lighting, desc.textureMask));
    if (!pipeline) { deviceError(); return; }
    if(!bindDrawState(pipeline, output, outOffset, desc.textures, desc.textureCount, desc.samplers,
                  desc.viewProjection, desc.lighting, desc.lightingRevision, false)) return;
    m_encoder.indirect(MTLPrimitiveTypeTriangle,MTLIndexTypeUInt32,m_indexBuffer,0,args,argsOffset);
    ++m_frameCounters.gpuCullDraws;
    m_frameCounters.gpuCullCandidates += count;
}

void MetalDevice::submitRetained(const RetainedDrawDesc& desc) {
    ++m_frameCounters.retainedDraws;
    if (!m_frameActive || desc.buffer == kInvalidInstanceBuffer ||
        m_retainedSlots.index(desc.buffer) >= m_retained.size())
        return;
    RetainedBuffer& rb = m_retained[m_retainedSlots.index(desc.buffer)];
    if (!rb.buffer || desc.count == 0 || desc.first >= rb.count) return;
    rb.lastUse = frameNumber();
    ensureEncoder();
    if (!m_encoder) return;
    const size_t count = std::min(desc.count, rb.count - desc.first);
    drawInstances(rb.buffer, static_cast<NSUInteger>(desc.first * sizeof(QuadInstance)), count,
                  desc.textures, desc.textureCount, desc.samplers, desc.blend,
                  desc.viewProjection, desc.lighting, desc.lightingRevision, desc.shader, desc.textureMask);
}

// ══════════════════════════════════════════════════════════════════════════════
//  Yerel erişim (editörün arayüz arka ucu)
// ══════════════════════════════════════════════════════════════════════════════
NativeDeviceInfo MetalDevice::nativeInfo() const {
    NativeDeviceInfo info;
    info.backend = RenderBackend::Metal;
    info.window = m_window;
    info.device = (__bridge void*)m_device;
    info.queue = (__bridge void*)m_queue;
    info.backbufferFormat = static_cast<std::uint32_t>(m_layer ? m_layer.pixelFormat
                                                               : MTLPixelFormatBGRA8Unorm);
    return info;
}

void MetalDevice::nativeStateChanged() {
#if MYENGINE_HAS_METAL4_SDK
    if(m_metal4) {
        // End the legacy native segment so the next engine draw returns to
        // Metal 4, with a fresh encoder and its saved viewport/scissor state.
        endEncoder();return;
    }
#endif
    resetBindingCache();
    if(!m_encoder) return;
    if(m_viewportSet) m_encoder.viewport(m_viewport);
    if(m_scissorSet) m_encoder.scissor(m_scissor);
    else {
        int width=0,height=0;
        if(targetSize(m_currentTarget,width,height) && width>0 && height>0)
            m_encoder.scissor(MTLScissorRect{0,0,static_cast<NSUInteger>(width),static_cast<NSUInteger>(height)});
    }
}

bool MetalDevice::beginNativePass(NativePass& out) {
    if (!m_frameActive || hasDeviceError()) return false;
#if MYENGINE_HAS_METAL4_SDK
    if(m_metal4) {
        flushPendingClear();endEncoder();
        if(m_currentTarget==kDefaultRenderTarget && !acquireDrawable()) return false;
        auto desc=passDescriptorFor(m_currentTarget,false);
        m_commandBuffer=legacyFrameCommand();
        m_encoder=MetalNative::RenderEncoder([m_commandBuffer renderCommandEncoderWithDescriptor:desc]);
        if(!m_encoder) {deviceError();return false;}
        if(m_currentTarget==kDefaultRenderTarget) m_drawableTouched=true;
        if(m_viewportSet) m_encoder.viewport(m_viewport);
        if(m_scissorSet) m_encoder.scissor(m_scissor);
        resetBindingCache();++m_frameCounters.renderPasses;
    } else
#endif
    ensureEncoder();
    if (!m_encoder) return false;
    out.commandBuffer = (__bridge void*)m_commandBuffer;
    out.encoder = (__bridge void*)m_encoder.native();
    return true;
}

bool MetalDevice::beginNativePass(NativePass& out,const NativeTextureRead* reads,size_t count) {
    if(!m_frameActive || (count && !reads)) return false;
    for(size_t i=0;i<count;++i) {
        const auto& read=reads[i];
        const auto stages=static_cast<unsigned>(read.stages);
        if(stages<1 || stages>3) return false;
        id<MTLTexture> texture=nil;
        const auto* entry=findTexture(read.texture);
        if(entry && (!read.nativeHandle || read.nativeHandle==reinterpret_cast<std::uint64_t>((__bridge void*)entry->texture)))
            texture=entry->texture;
        else if(read.nativeHandle) {
            // Compare against owned objects; never dereference an arbitrary
            // nativeHandle supplied by the caller.
            for(id<MTLTexture> pinned in m_nativePins[m_frameIndex])
                if(read.nativeHandle==reinterpret_cast<std::uint64_t>((__bridge void*)pinned)) {texture=pinned;break;}
        }
        if(!texture || texture==targetTexture(m_currentTarget)) return false;
        [m_nativePins[m_frameIndex] addObject:texture];
    }
    return beginNativePass(out);
}

bool MetalDevice::nativeTexture(TextureHandle texture, NativeTexture& out) const {
    const TextureEntry* entry = findTexture(texture);
    if (!entry || !entry->texture) return false;
    [m_frameActive?m_nativePins[m_frameIndex]:m_pendingNativePins addObject:entry->texture];
    out = NativeTexture{};
    out.handle = reinterpret_cast<std::uint64_t>((__bridge void*)entry->texture);
    return true;
}

std::unique_ptr<GraphicsDevice> createMetalDevice() {
    return std::make_unique<MetalDevice>();
}

bool metalRasterBloomEnabled(const GraphicsDevice& device) {
    return device.backend()==RenderBackend::Metal && static_cast<const MetalDevice&>(device).rasterBloomEnabled();
}

MetalFrameDiagnostics metalFrameDiagnostics(const GraphicsDevice& device) {
    return device.backend()==RenderBackend::Metal?static_cast<const MetalDevice&>(device).m_diagnostics:MetalFrameDiagnostics{};
}
