#pragma once
#include "RHI/RHITypes.h"
#include "RHI/AsyncReadback.h"
#include <cstdint>
#include <chrono>
#include <atomic>
#include <deque>
#include <mutex>
#include <memory>
#include <unordered_map>
#include <vector>
#include <thread>

struct SDL_Window;

// ══════════════════════════════════════════════════════════════════════════════
//  GraphicsDevice — RHI (Render Hardware Interface)
//
//  Motorun GPU ile konuştuğu TEK arayüz. Üç somut uygulaması var:
//      • GLDevice     — OpenGL 3.3 / 4.1 Core   (Windows, Linux, macOS)
//      • MetalDevice  — Apple Metal             (macOS)
//      • VulkanDevice — Vulkan 1.3+ / MoltenVK  (Windows, Linux, macOS)
//
//  ── Kare (frame) yaşam döngüsü ───────────────────────────────────────────
//      beginFrame()                  // swapchain/drawable edin
//        bindRenderTarget(fbo)       // hedefi değiştir (0 = pencere)
//        clear(r,g,b,a)              // hedefi temizle
//        submitBatch(desc)           // bir draw call
//        ...
//      endFrame()                    // submit + present
//
//  Metal/Vulkan'da "render pass" kavramı vardır; clear bir pass yükleme
//  eylemidir. Bu yüzden pass'ler TEMBEL (lazy) açılır: bindRenderTarget yalnız
//  hedefi işaretler, gerçek pass ilk clear/submitBatch çağrısında başlar.
//  OpenGL'de bu ayrım görünmez — aynı kod her üç backend'de de doğru çalışır.
// ══════════════════════════════════════════════════════════════════════════════
class GraphicsDevice {
public:
    GraphicsDevice();
    virtual ~GraphicsDevice();
    GraphicsDevice(const GraphicsDevice&) = delete;
    GraphicsDevice& operator=(const GraphicsDevice&) = delete;

    // Changes on shutdown, including reinitialization at the same address.
    // Compare the active device pointer before dereferencing a cached owner.
    std::uint64_t resourceEpoch() const { return m_resourceEpoch; }
    struct ResourceOwner {
        GraphicsDevice* device=nullptr;
        std::uint64_t epoch=0;
        std::thread::id thread;
        bool ready=false;
    };
    std::weak_ptr<const ResourceOwner> resourceOwner() const { return m_resourceOwner; }
    enum class FrameStatus : std::uint8_t { Ready, TemporarilyUnavailable, DeviceLost };
    FrameStatus beginFrameStatus(bool present = true) {
        if (hasDeviceError()) return FrameStatus::DeviceLost;
        if (beginFrame(present)) return FrameStatus::Ready;
        return hasDeviceError() ? FrameStatus::DeviceLost : FrameStatus::TemporarilyUnavailable;
    }

    virtual RenderBackend backend() const = 0;
    // Sürücü/GPU adı — log ve editör "Hakkında" panelinde gösterilir.
    virtual const char*   deviceName() const = 0;
    virtual const char* presentationMode() const { return "unknown"; }
    // Must be called before init; returns false after a backend locks its options.
    bool configure(const RenderDeviceOptions& options);
    unsigned framesInFlight() const { return m_effectiveFrameDepth; } // 0: driver managed
    RHI::ReadbackLimits readbackLimits() const {return m_options.readback;}
    bool gpuTimestampsEnabled() const { return m_options.gpuTimestamps; }
    // Explicit backend-owned buffer memory; zero means unavailable.
    virtual std::uint64_t bufferStorageBytes() const { return 0; }

    // ── Yaşam döngüsü ────────────────────────────────────────────────────
    virtual bool init(SDL_Window* window, bool vsync) = 0;
    virtual void shutdown() = 0;

    // Pencere yeniden boyutlandı — swapchain/drawable yeniden kurulur.
    virtual void onResize(int drawableWidth, int drawableHeight) = 0;

    // false dönerse kare atlanmalıdır (ör. swapchain yeniden kuruluyor,
    // pencere simge durumunda). Bu durumda endFrame ÇAĞRILMAZ.
    virtual bool beginFrame(bool present = true) = 0;
    virtual void endFrame() = 0;
    // Kare dışında: bütün gönderilen işi bitirir; görüntü geri okuması yapmaz.
    virtual bool waitIdle() = 0;
    virtual bool isFrameActive() const {return false;}

    struct GpuSample { std::uint64_t frame = 0; double milliseconds = -1.0; };
    struct FrameCounters {
        // Geometry uploads (instance/vertex/index), excluding textures and uniforms.
        // Allocations count explicit buffer storage creation/renewal, not driver internals.
        std::uint64_t uploadBytes = 0, bufferAllocations = 0;
        std::uint64_t descriptorWrites = 0, descriptorHits = 0;
        std::uint64_t retainedDraws = 0, transientDraws = 0;
        std::uint64_t gpuCullDraws = 0, gpuCullCandidates = 0;
        std::uint64_t gpuOrderDraws = 0;
        std::uint64_t transformBytes = 0, appearanceBytes = 0;
        std::uint64_t deviceMemoryAllocations = 0, bufferPoolHits = 0;
        std::uint64_t imageBarriers = 0, layoutTransitions = 0, renderPasses = 0;
        std::uint64_t queueSubmits = 0, pipelineCreations = 0;
        std::uint64_t stagingBytes = 0, retiredBytes = 0;
        double slotWaitMs = 0, submitMs = 0, presentMs = 0;
    };
    // Ölçüm açıkken tamamlanmış örnekler yalnız bir kez tüketilir. Normal
    // oyunda kuyruk tutulmaz. GPU callback'i ve ana thread arasında güvenli.
    void enableFrameMeasurements(bool enabled) { m_measurements.store(enabled); }
    bool pollGpuSample(GpuSample& sample);
    std::uint64_t frameNumber() const { return m_measureFrame; }
    FrameCounters frameCounters() const { return m_frameCounters; }
    bool hasDeviceError() const { return m_deviceError.load(); }


    // ── Hedef / durum ────────────────────────────────────────────────────
    virtual void bindRenderTarget(RenderTargetHandle target) = 0;
    virtual void clear(float r, float g, float b, float a) = 0;
    // Bağlı hedefin henüz uygulanmamış temizliğini iptal eder (hedef birazdan
    // tamamen üzerine yazılacaksa). Metal/Vulkan'da temizlik bir pass açar;
    // pencere hedefinde bu, yüzeyi erkenden almak (beklemek) demektir.
    // Temizlik zaten uygulandıysa ya da backend anında temizliyorsa etkisizdir.
    virtual void cancelPendingClear() {}
    virtual void setViewport(int x, int y, int width, int height) = 0;
    // Makas (kırpma): sonraki çizimler yalnız bu dikdörtgene düşer. Hedef
    // pikseli, SOL ALT köken (motorun y-yukarı düzeni; arka uç çevirir).
    // bindRenderTarget ve clearScissor kaldırır. Kaydırma kutusu (UI) kullanır.
    virtual void setScissor(int x, int y, int width, int height) = 0;
    virtual void clearScissor() = 0;

    // ── Doku ─────────────────────────────────────────────────────────────
    virtual TextureHandle createTexture(const TextureDesc& desc) = 0;
    virtual void          destroyTexture(TextureHandle texture) = 0;
    // Dokunun bütün içeriğini yeniler (RGBA8, oluşturulduğu boyutta). Kare
    // içinde çağrılabilir: yükleme sıradaki çizimlerden önce, önceki
    // çizimlerden sonra uygulanır (GPU sırası korunur).
    virtual void          updateTexture(TextureHandle texture, const void* rgbaPixels) = 0;
    virtual bool          getTextureSize(TextureHandle texture,
                                         int& width, int& height) const = 0;
    // Dokuyu yeni içerikle (boyutu, kanal sayısı farklı olabilir) baştan
    // kurar; TANITICI AYNI KALIR, onu tutan bileşenler yeni resmi çizer
    // (değişen dosyanın yeniden yüklenmesi). Kare içinde çağrılabilir.
    virtual bool          replaceTexture(TextureHandle texture, const TextureDesc& desc) = 0;

    // ── Offscreen render hedefi (editör viewport'u, post-processing) ─────
    virtual RenderTargetHandle createRenderTarget(int width, int height,
                                                  RenderTargetFormat format) = 0;
    RenderTargetHandle createRenderTarget(int width, int height) {
        return createRenderTarget(width, height, RenderTargetFormat::RGBA8);
    }
    // Şu an bağlı hedef (bindRenderTarget ile en son seçilen).
    virtual RenderTargetHandle currentRenderTarget() const = 0;
    // Hedefin PİKSEL boyutu (0 = pencerenin çizim yüzeyi; Retina'da nokta
    // boyutunun katı). Hedef yoksa false.
    virtual bool targetSize(RenderTargetHandle target, int& width, int& height) const = 0;
    virtual void               destroyRenderTarget(RenderTargetHandle target) = 0;
    virtual TextureHandle      renderTargetTexture(RenderTargetHandle target) const = 0;

    // Hedefin renk ekini CPU'ya RGBA8 olarak okur (satır 0 = ALT satır, yani
    // OpenGL düzeni — üç backend de aynı düzeni döndürür). Ekran görüntüsü ve
    // backend'ler arası görsel eşitlik testi için kullanılır.
    virtual bool readRenderTarget(RenderTargetHandle target,
                                  std::vector<unsigned char>& outRGBA,
                                  int& outWidth, int& outHeight) = 0;

    // Explicit asynchronous offscreen capture. No waitIdle/fence wait is
    // allowed in enqueue/poll/cancel/collect. Ready consumes the native handle
    // and returns RGBA8 data; Pending leaves output untouched. Check format and
    // recording-frame capabilities instead of falling back to synchronous IO.
    virtual RHI::ReadbackCapabilities asyncReadbackCapabilities() const {return {false,false,false,false,readbackLimits()};}
    virtual RHI::ReadbackRequestResult enqueueReadback(RenderTargetHandle,std::uint64_t) {return {0,RHI::ReadbackError::Unsupported};}
    virtual RHI::ReadbackPollResult pollReadback(RHI::ReadbackHandle,RHI::ReadbackData&) {return {};}
    virtual bool cancelReadback(RHI::ReadbackHandle) {return false;}
    virtual void collectReadbacks() {}
    virtual RHI::ReadbackStats readbackStats() const {RHI::ReadbackStats result;result.limits=readbackLimits();return result;}

    // Ekran görüntüsü. Backbuffer'ın doğru okunma ANI backend'e göre değişir
    // (GL'de swap'ten önce, Metal/Vulkan'da submit tamamlandıktan sonra), bu
    // yüzden istek işaretlenir ve gerçek yakalama endFrame içinde yapılır.
    // Sonuç endFrame'den SONRA fetchCapture ile alınır.
    virtual void requestBackbufferCapture() = 0;
    virtual bool fetchCapture(std::vector<unsigned char>& outRGBA,
                              int& outWidth, int& outHeight) = 0;

    // ── Çizim ────────────────────────────────────────────────────────────
    virtual void submitBatch(const BatchDrawDesc& desc) = 0;
    virtual InstanceAllocation allocateInstances(size_t) { return {}; }
    virtual void submitAllocatedBatch(const BatchDrawDesc& desc, const InstanceAllocation&) { submitBatch(desc); }
    // Üçgen listesi (Polygon2D, Line2D). Batch ile aynı fragment aşaması.
    virtual void submitMesh(const MeshDrawDesc& desc) = 0;

    // ── Kalıcı instance tamponları ───────────────────────────────────────
    // İçerik GPU'da kalır; her kare yeniden yüklenmez. update içeriği (ve
    // gerekirse boyutu) değiştirir — uçuştaki karelerin okuduğu eski veri
    // bozulmaz (tampon sürümleri GPU tamamlanınca yeniden kullanılır).
    virtual InstanceBufferHandle createInstanceBuffer(const QuadInstance* data, size_t count) = 0;
    virtual void updateInstanceBuffer(InstanceBufferHandle buffer, const QuadInstance* data,
                                      size_t count) = 0;
    virtual void destroyInstanceBuffer(InstanceBufferHandle buffer) = 0;
    virtual void submitRetained(const RetainedDrawDesc& desc) = 0;
    virtual bool supportsSpriteStreams() const { return false; }
    virtual InstanceBufferHandle createSpriteBuffer(const SpriteStreamUpdate&) { return 0; }
    virtual void updateSpriteBuffer(InstanceBufferHandle, const SpriteStreamUpdate&) {}
    virtual void destroySpriteBuffer(InstanceBufferHandle) {}
    virtual void submitSpriteBuffer(const RetainedDrawDesc&) {}
    virtual bool supportsSpriteOrdering() const { return false; }
    // Logical records addressable by a single ordered draw (not allocation size).
    virtual size_t maxSpriteOrderingRecords() const { return 0; }
    // Order is an instance buffer containing packed uint32 (record, texCode)
    // pairs, padded to QuadInstance blocks. Producer validates record indices.
    virtual void submitOrderedSprites(const RetainedDrawDesc&,InstanceBufferHandle) {}
    virtual bool supportsGpuCulling() const { return false; }
    // Stable compaction: transparent primitives retain their original order.
    virtual void submitCulled(const RetainedDrawDesc& desc, const glm::vec4&) { submitRetained(desc); }

    // ── Kullanıcı shader'ları ────────────────────────────────────────────
    // Fragment aşamasını değiştiren shader (ShaderCompiler çıktısı). Hata
    // olursa 0 döner ve error doldurulur. destroy uçuştaki kareleri bozmaz.
    virtual ShaderHandle createShader(const ShaderDesc& desc, std::string& error) = 0;
    virtual void         destroyShader(ShaderHandle shader) = 0;

    // Bağlı hedefin tamamına tam ekran geçiş çizer (post-processing). Girdi
    // dokuları offscreen hedeflerin renk ekleridir (doğrusal örneklenir).
    virtual void drawFullscreen(const FullscreenDesc& desc) = 0;

    // Pencere yüzeyini (drawable / swapchain görüntüsü) beklemekle geçen
    // TOPLAM süre (ms, artan sayaç). Ölçüm araçları CPU işinden ayırmak için
    // fark alır. Bekleme yapmayan backend'lerde 0.
    virtual double drawableWaitMs() const { return 0.0; }

    // Son tamamlanan karenin GPU süresi (ms). Backend ölçemiyorsa -1.
    // Değer birkaç kare geriden gelir (GPU işi CPU'dan sonra biter).
    virtual float lastGpuFrameMs() const { return -1.f; }

    // ── Yerel erişim (dış çizim kodu, ör. editörün arayüz kütüphanesi) ────
    virtual NativeDeviceInfo nativeInfo() const = 0;
    // Karenin pencere pass'ini (gerekirse) açar ve yerel komut nesnelerini
    // verir; dış kod kendi çizimini kaydedip nativeStateChanged() çağırır.
    // Kare dışında ya da pencere yüzeyi yoksa false.
    virtual bool beginNativePass(NativePass& out) = 0;
    virtual bool beginNativePass(NativePass& out,const NativeTextureRead*,std::size_t) {return beginNativePass(out);}
    // Retained instancing has no relationship to immediate/mesh index limits.
    virtual std::size_t maxRetainedSpritesPerDraw() const {return RHI::kMaxQuadsPerBatch;}
    // Dış kod grafik API durumunu değiştirdi (pipeline, set, viewport...):
    // backend bağlama önbelleğini unutur, dinamik durumu geri yükler.
    virtual void nativeStateChanged() = 0;
    virtual bool nativeTexture(TextureHandle texture, NativeTexture& out) const = 0;
    // Doku silinince ya da replaceTexture ile yerel nesnesi değişince çağrılır
    // (tanıtıcının eski yerel karşılığını tutan dış kod onu bırakır).
    using TextureReleasedFn = std::function<void(TextureHandle)>;
    void setTextureReleasedCallback(TextureReleasedFn fn) { m_textureReleased = std::move(fn); }
    // Kare sıra numaraları: dış kodun kendi GPU kaynaklarını kare ömrüne
    // bağlaması için. recordingFrame: kaydedilen kare (kare dışındaysa
    // sıradaki); completedFrame: bu ve önceki karelerin GPU işi kesin bitti.
    // Kaynakları komut tamponunca tutulan backend'lerde (GL, Metal) ikisi eşittir.
    virtual std::uint64_t recordingFrame() const { return 0; }
    virtual std::uint64_t completedFrame() const { return recordingFrame(); }

    // ── Bellek sayımı (profiler, C2.9) ───────────────────────────────────
    // Tahmini GPU belleği: dokular RGBA8 (mipmap'liyse ×4/3), render
    // hedefleri biçimlerine göre (RGBA8 4, RGBA16F 8 bayt/piksel).
    struct ResourceStats {
        int           textures = 0;
        std::uint64_t textureBytes = 0;
        int           targets = 0;
        std::uint64_t targetBytes = 0;
    };
    ResourceStats resourceStats() const { return m_stats; }

    // False leaves targets/state untouched; caller uses ordinary fullscreen passes.
    // Success writes every requested level and preserves the bound target/viewport.
    virtual bool downsampleBloom(const BloomDownsampleDesc&) { return false; }
    // Opt in only for compute destinations; ordinary HDR attachments retain
    // the driver's render-target compression opportunities.
    virtual RenderTargetHandle createStorageRenderTarget(int width,int height,RenderTargetFormat format) {
        return createRenderTarget(width,height,format);
    }

    // Separate indexed-sprite encoding: low 8 bits are a material-table
    // index, bit 9 is unshaded. Only ordinary sprite streams use this path;
    // custom shaders/normal maps retain the original 4-bit slot contract.
    virtual bool supportsIndexedSprites() const { return false; }
    virtual void submitIndexedSprites(const RetainedDrawDesc&) {}
    virtual std::uint64_t maxBufferBytes() const;
    // Engine-usable 2D ceilings, queried once from the active native context.
    virtual std::uint32_t maxTextureDimension() const { return 0; }
    virtual std::uint32_t maxTargetDimension() const { return maxTextureDimension(); }

protected:
    void markResourceOwnerReady() {
        m_resourceOwner->thread=std::this_thread::get_id();m_resourceOwner->ready=true;
    }
    void invalidateResourceOwners();
    unsigned resolveFrameDepth(unsigned defaultDepth);
    using MeasurementClock = std::chrono::steady_clock;
    MeasurementClock::time_point measurementStart() const {
        return m_measurements.load(std::memory_order_relaxed) ? MeasurementClock::now() : MeasurementClock::time_point{};
    }
    static double measurementElapsed(MeasurementClock::time_point start) {
        return start == MeasurementClock::time_point{} ? 0.0 :
            std::chrono::duration<double, std::milli>(MeasurementClock::now() - start).count();
    }
    void startMeasuredFrame(bool present) {
        m_presentFrame = present;
        ++m_measureFrame;
        m_frameCounters = {};
    }
    void completeMeasuredFrame(std::uint64_t frame, double milliseconds);
    void deviceError() { m_deviceError.store(true); }
    bool m_presentFrame = true;
    mutable FrameCounters m_frameCounters;
    void notifyTextureReleased(TextureHandle texture) const {
        if (m_textureReleased) m_textureReleased(texture);
    }
    // Arka uçlar oluşturma (yenilemede de) ve silmede çağırır.
    void trackTexture(TextureHandle texture, int width, int height, bool mipmaps);
    void untrackTexture(TextureHandle texture);
    void moveTextureTracking(TextureHandle from, TextureHandle to);   // geçici yuvadan asıl tanıtıcıya
    void trackTarget(RenderTargetHandle target, int width, int height, RenderTargetFormat format);
    void untrackTarget(RenderTargetHandle target);

private:
    std::uint64_t m_resourceEpoch = 0;
    std::shared_ptr<ResourceOwner> m_resourceOwner;
    RenderDeviceOptions m_options;
    unsigned m_effectiveFrameDepth = 0;
    bool m_optionsLocked = false;
    std::uint64_t m_measureFrame = 0;
    std::atomic<bool> m_measurements{false}, m_deviceError{false};
    std::mutex m_sampleMutex;
    std::deque<GpuSample> m_gpuSamples;
    TextureReleasedFn m_textureReleased;
    std::unordered_map<TextureHandle, std::uint64_t>      m_textureBytes;
    std::unordered_map<RenderTargetHandle, std::uint64_t> m_targetBytes;
    ResourceStats m_stats;
};

namespace RHI {

// Process-wide, runtime-owned namespace for devices and independent V2 owners.
std::uint64_t nextResourceOwnerEpoch();

// Bu backend için SDL_CreateWindow'a eklenmesi gereken bayraklar
// (SDL_WINDOW_OPENGL / SDL_WINDOW_METAL / SDL_WINDOW_VULKAN).
std::uint32_t windowFlagsFor(RenderBackend backend);

// İstenen backend'i oluşturur. Kullanılamıyorsa nullptr döner
// (çağıran OpenGL'e düşebilir).
std::unique_ptr<GraphicsDevice> createDevice(RenderBackend backend);

// ── Global erişim ────────────────────────────────────────────────────────
// Motor tek bir cihazla çalışır. Window::init cihazı kurar ve buraya yazar.
GraphicsDevice* device();
void            setDevice(GraphicsDevice* dev);
// Cihaz kurulmuş mu? (Headless testler cihazsız çalışır.)
inline bool     hasDevice() { return device() != nullptr; }

}  // namespace RHI
