#pragma once
#include "Core/Export.h"
#include <functional>
#include <memory>
#include <glm/glm.hpp>
#include "Core/ScreenFit.h"
#include "Renderer/Framebuffer.h"
#include "Platform/Window.h"
#include "Platform/AppConfig.h"
#include "Runtime/EngineContext.h"
#include "Scene/Scene.h"

union SDL_Event;   // SDL başlığı Window.h üzerinden zaten gelir; netlik için

// ══════════════════════════════════════════════════════════════════════════════
//  Application
//  Motor çekirdeği: pencere, ana döngü, sahne yönetimi, performans ölçümü
//
//  Kullanım (3. şahıs):
//      class MyGame : public Application {
//          void onInit() override { /* sahne/script kaydı */ }
//          void onRender() override { /* HUD vb. */ }
//      };
//
//  Editör gibi gelişmiş kullanıcılar için ek kancalar:
//      • onEvent(e)  → SDL olayını motor işlemeden ÖNCE görür (true = olayı yut)
//      • m_useDefaultSceneRender = false → varsayılan sahne çizimini kapat,
//        renderSceneTo(...) ile istediğin hedefe (örn. framebuffer) kendin çiz.
// ══════════════════════════════════════════════════════════════════════════════
class MYENGINE_API Application {
public:
    Application();                                  // varsayılan AppConfig
    explicit Application(const AppConfig& config);  // özel config
    virtual ~Application() = default;

    void run();
    void quit() { m_running = false; }

    virtual void onInit() {}
    virtual void onUpdate(float /*dt*/) {}
    virtual void onRender() {}
    virtual void onShutdown() {}

    // SDL olayı motor işlemeden önce çağrılır. true dönersen olay yutulur
    // (kapanış isteği ertelenir; Input'a ve F1/F12 kısayollarına ulaşmaz). Editör ImGui'ye
    // olay iletmek ve UI odaklıyken oyunun girdi almasını engellemek için kullanır.
    virtual bool onEvent(const SDL_Event& e) { (void)e; return false; }

    // Oyun kodu quitGame() çağırdı. Varsayılan: uygulama kapanır. Editör
    // ezer ve yalnız oynatmayı durdurur (oyunun "Çıkış" düğmesi editörü kapatmasın).
    virtual void onQuitRequested() { quit(); }

    // Kare sonunda en çok bu kadar (ms) beklenir; 0 → beklenmez. Bekleme bir
    // olay (fare, klavye, pencere) gelince hemen biter. Editör, penceresi odakta
    // değilken düzenleme ekranını saniyede ~10 kez çizer (pil, işlemci).
    virtual int idleWaitMs() { return 0; }

    static Application* get();
    Window&           getWindow()  { return m_engine.window(); }
    const AppConfig&  getConfig() const { return m_config; }

    // Ekran ölçekleme (C1.6; Core/ScreenFit.h): oyunun taban çözünürlüğünün
    // pencereye (editörde görüntü paneline) oturması. Oyun açılırken proje
    // ayarından kurulur; taban = arayüzün referans boyutu.
    static void setScreenScaling(const ScreenScaling& scaling);
    static const ScreenScaling& screenScaling();

    // Çarpıştırıcı çizimi: F1 ile aç/kapanır; editör de değiştirebilir.
    static bool showColliders();
    static void setShowColliders(bool show);

    // true → SceneManager'daki aktif sahnenin onUpdate'i ATLANIR (Pause).
    // EditorApp play modunda duraklatma/kare-ilerletme için kullanır.
    bool m_scenePaused = false;

    // Bu frame'de frustum culling ile ATLANAN sprite + tilemap hücresi sayısı.
    // Her frame başında sıfırlanır; İstatistik/Profiler panelleri okur.
    static int lastCulled();

    // ── Performans ölçümleri (her frame güncellenir) ─────────────────────
    float getDeltaTime()   const { return m_lastDt; }
    float getFPS()         const { return m_smoothFPS; }
    float getFrameTimeMS() const { return m_lastDt * 1000.f; }
    int   getEntityCount() const;

protected:
    // Süreç düzeyindeki sistemler (pencere, cihaz, Renderer2D, ses...): run() açar ve kapatır.
    EngineContext m_engine;
    Window&       m_window = m_engine.window();
    AppConfig     m_config;

    // false → run() varsayılan sahne çizimini atlar (editör FBO'ya kendi çizer)
    bool m_useDefaultSceneRender = true;

    // Verilen sahneyi verilen boyuttaki hedefe çizer.
    // overrideViewProj verilirse sahnenin kamerası yerine o VP kullanılır
    // (editör kamerası). nullptr ise sahnenin primary kamerası aranır.
    void renderSceneTo(Scene* scene, int width, int height,
                       const glm::mat4* overrideViewProj = nullptr);
    // applyParallax: harici VP'de de parallax uygulanır (editörün parallax önizlemesi).
    void renderSceneTo(Scene* scene, int width, int height,
                       const glm::mat4* overrideViewProj, bool applyParallax);
    // Oyunun görünen sahneleri (üst katman sahnenin altındakiler dahil).
    // pixelSnap > 0: kamera piksel ızgarasına oturur (SceneRenderer::Options).
    void renderVisibleScenes(int width, int height, float pixelSnap = 0.f);
    // Ekran ölçeklemeli çizim: o an bağlı hedefe (width × height mantıksal
    // boyut) oyunun görünen sahneleri / tek sahne (editörün Oyun önizlemesi).
    // Gerekirse ara hedefe çizip en yakın komşu ile büyütür, artan yer siyah
    // bant olur. Dönen yerleşim fare dikdörtgeni içindir (Input::setGameView).
    ScreenLayout renderGameScaled(int width, int height);
    ScreenLayout renderSceneScaled(Scene* scene, int width, int height);

private:
    void processEvents();
    void renderScene();    // varsayılan yol: aktif sahneyi pencereye çiz
    // draw(viewW, viewH, pixelSnap) oyunu mantıksal çözünürlükte çizer.
    ScreenLayout renderScaled(int width, int height, const glm::vec4& background,
                              const std::function<void(int, int, float)>& draw);
    Framebuffer m_scaledTarget;   // ölçeklemenin ara hedefi (gerekince kurulur)

    bool  m_running   = false;
    float m_lastDt    = 0.f;
    float m_smoothFPS = 0.f;   // exponential moving average
};
