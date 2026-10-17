#pragma once
#include "Renderer/RHI/RHITypes.h"
#include <cstdint>
#include <memory>
#include <vector>

struct SDL_Window;
struct ImDrawData;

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

    // ── Dear ImGui köprüsü ───────────────────────────────────────────────
    // Backend'e uygun imgui_impl_* arka ucunu kurar/kapatır. SDL2 platform
    // arka ucu çağıran tarafından yönetilir; burada yalnız renderer kısmı var.
    virtual bool imguiInit() = 0;
    virtual void imguiShutdown() = 0;
    virtual void imguiNewFrame() = 0;
    virtual void imguiRenderDrawData(ImDrawData* drawData) = 0;
    // ImGui::Image() için doku kimliği. GL'de doku adı, Metal'de MTLTexture*,
    // Vulkan'da VkDescriptorSet olur — çağıran bunu bilmek zorunda değildir.
    virtual ImGuiTextureID imguiTextureID(TextureHandle texture) = 0;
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
