#pragma once
#include "RHI/RHITypes.h"
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

struct SDL_Window;

// ══════════════════════════════════════════════════════════════════════════════
//  GraphicsDevice — RHI (Render Hardware Interface)
//
//  Motorun GPU ile konuştuğu TEK arayüz. Üç somut uygulaması var:
//      • GLDevice     — OpenGL 3.3 / 4.1 Core   (Windows, Linux, macOS)
//      • MetalDevice  — Apple Metal             (macOS)
//      • VulkanDevice — Vulkan 1.0+ / MoltenVK  (Windows, Linux, macOS)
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
    virtual ~GraphicsDevice() = default;

    virtual RenderBackend backend() const = 0;
    // Sürücü/GPU adı — log ve editör "Hakkında" panelinde gösterilir.
    virtual const char*   deviceName() const = 0;

    // ── Yaşam döngüsü ────────────────────────────────────────────────────
    virtual bool init(SDL_Window* window, bool vsync) = 0;
    virtual void shutdown() = 0;

    // Pencere yeniden boyutlandı — swapchain/drawable yeniden kurulur.
    virtual void onResize(int drawableWidth, int drawableHeight) = 0;

    // false dönerse kare atlanmalıdır (ör. swapchain yeniden kuruluyor,
    // pencere simge durumunda). Bu durumda endFrame ÇAĞRILMAZ.
    virtual bool beginFrame() = 0;
    virtual void endFrame() = 0;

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

    // Ekran görüntüsü. Backbuffer'ın doğru okunma ANI backend'e göre değişir
    // (GL'de swap'ten önce, Metal/Vulkan'da submit tamamlandıktan sonra), bu
    // yüzden istek işaretlenir ve gerçek yakalama endFrame içinde yapılır.
    // Sonuç endFrame'den SONRA fetchCapture ile alınır.
    virtual void requestBackbufferCapture() = 0;
    virtual bool fetchCapture(std::vector<unsigned char>& outRGBA,
                              int& outWidth, int& outHeight) = 0;

    // ── Çizim ────────────────────────────────────────────────────────────
    virtual void submitBatch(const BatchDrawDesc& desc) = 0;
    // Üçgen listesi (Polygon2D, Line2D). Batch ile aynı fragment aşaması.
    virtual void submitMesh(const MeshDrawDesc& desc) = 0;

    // ── Kalıcı instance tamponları ───────────────────────────────────────
    // İçerik GPU'da kalır; her kare yeniden yüklenmez. update içeriği (ve
    // gerekirse boyutu) değiştirir — uçuştaki karelerin okuduğu eski veri
    // bozulmaz (backend yeni depolama ayırır, eskisini GPU bitince bırakır).
    virtual InstanceBufferHandle createInstanceBuffer(const QuadInstance* data, size_t count) = 0;
    virtual void updateInstanceBuffer(InstanceBufferHandle buffer, const QuadInstance* data,
                                      size_t count) = 0;
    virtual void destroyInstanceBuffer(InstanceBufferHandle buffer) = 0;
    virtual void submitRetained(const RetainedDrawDesc& desc) = 0;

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

protected:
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
    TextureReleasedFn m_textureReleased;
    std::unordered_map<TextureHandle, std::uint64_t>      m_textureBytes;
    std::unordered_map<RenderTargetHandle, std::uint64_t> m_targetBytes;
    ResourceStats m_stats;
};

namespace RHI {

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
