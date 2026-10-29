#include "Runtime/Application.h"
#include "Runtime/DefaultSystems.h"
#include "Core/Types.h"
#include "Core/Log.h"
#include "Core/BackgroundTasks.h"
#include "Platform/Input.h"
#include "Platform/InputMap.h"
#include "Renderer/Renderer2D.h"
#include "SceneRender/SceneRenderer.h"
#include "Renderer/Font.h"
#include "Scene/Scene.h"
#include "Scene/Settings.h"
#include "Scene/PlayerInput.h"
#include "Runtime/SceneManager.h"
#include "Assets/AssetManager.h"
#include "Audio/AudioEngine.h"
#include "RHI/GraphicsDevice.h"
#include "Renderer/ScreenCapture.h"
#include <SDL2/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>

static Application* s_instance = nullptr;

// Fizik collider debug görselleştirme (F1). Editör de doğrudan yazar.
static bool s_showColliders = false;
static int  s_lastCulled   = 0;
static ScreenScaling s_screen;   // proje ayarı (ekran ölçekleme)

Application::Application() : Application(AppConfig{}) {}

Application::Application(const AppConfig& config) : m_config(config) {
    s_instance = this;
    // Uygulamanın her sahnesi (oyun, editörün Oynat'ı) aynı sistem sırasıyla çalışır.
    Runtime::useDefaultSystems();
}

int Application::getEntityCount() const {
    if (auto* scene = SceneManager::getCurrent()) {
        return (int)scene->getRegistry().view<TagComponent>().size();
    }
    return 0;
}

void Application::run() {
    // ── Başlatma ─────────────────────────────────────────────────────────
    if (!m_engine.start(m_config)) return;

    // Girdi eylemleri: önce oyuncunun kaydettiği tuş ayarları, yoksa makul
    // varsayılanlar. setupDefaults var olan eylemleri ezmez, bu yüzden
    // yüklenen ayarların üstüne yalnız EKSİK eylemler eklenir.
    InputMap::load("input.json");
    InputMap::setupDefaults();
    // Oyuncunun önceki oyunda değiştirdiği tuşlar (kayıt klasörü varsa: oyun).
    PlayerInput::begin();

    m_running = true;
    onInit();
    SceneManager::processPending();

    // Otomatik ekran görüntüsü (bkz. ana döngüdeki kullanım).
    const char* autoShotPath = std::getenv("MYENGINE_SCREENSHOT");
    const char* autoShotFrameEnv = std::getenv("MYENGINE_SCREENSHOT_FRAME");
    const bool  autoShotExit = std::getenv("MYENGINE_SCREENSHOT_EXIT") != nullptr;
    const long  autoShotFrame = autoShotFrameEnv ? std::strtol(autoShotFrameEnv, nullptr, 10) : 60;
    long frameCounter = 0;

    Uint64 prev = SDL_GetPerformanceCounter();
    const double freq = static_cast<double>(SDL_GetPerformanceFrequency());

    LOG_INFO("Main loop started.");

    while (m_running && m_window.isOpen()) {
        Input::beginFrame();
        processEvents();
        Input::setWindowSize({ static_cast<float>(m_window.getWidth()),
                               static_cast<float>(m_window.getHeight()) });

        // Küçültülmüş pencereyi tam hızda güncellemek CPU/GPU'yu boş yere
        // tüketir. Zaman sayacını da sıfırlayarak geri dönünce dt sıçramasını
        // engelliyoruz.
        if (m_window.isMinimized()) {
            SDL_Delay(16);
            prev = SDL_GetPerformanceCounter();
            continue;
        }

        const Uint64 now = SDL_GetPerformanceCounter();
        float dt = static_cast<float>(static_cast<double>(now - prev) / freq);
        prev = now;
        dt = std::clamp(dt, 0.f, 0.05f);

        m_lastDt = dt;
        float instantFPS = (dt > 0.f) ? (1.f / dt) : 0.f;
        if (m_smoothFPS == 0.f) m_smoothFPS = instantFPS;
        else m_smoothFPS = m_smoothFPS * 0.9f + instantFPS * 0.1f;

        Renderer2D::resetStats();
        s_lastCulled = 0;
        // Biten arka plan işlerinin geri çağrıları (ana iş parçacığı, sahneden önce).
        BackgroundTasks::pump();

        // Editör PLAY modunda duraklatma: bayrak açıkken sahne DONAR
        // (çizim sürer, simülasyon durur). Kare-kare ilerletme editörde.
        if (!m_scenePaused) {
            // Son çare: oyun kodundan kaçan bir istisna editörü (kaydedilmemiş
            // işle birlikte) ya da oyunu kapatmasın; hata konsola yazılır.
            try {
                if (auto* scene = SceneManager::getCurrent())
                    scene->onUpdate(dt);
            } catch (const std::exception& ex) {
                LOG_ERROR("Sahne güncellemesi hata verdi: " << ex.what());
            } catch (...) {
                LOG_ERROR("Sahne güncellemesi hata verdi (bilinmeyen istisna)");
            }
            SceneManager::update(dt);   // sahne geçişi (kararma) ilerler
        }
        onUpdate(dt);

        // Backend kareyi başlatamazsa (swapchain yeniden kuruluyor, drawable
        // hazır değil) bu kareyi atla — endFrame ÇAĞRILMAMALI. Kısa bir bekleme
        // koyuyoruz: hedef kalıcı olarak hazır değilse (ör. sıfır boyutlu
        // pencere) döngü CPU'yu boşa tüketmesin.
        const auto frameStatus = m_window.beginFrameStatus();
        if (frameStatus == GraphicsDevice::FrameStatus::DeviceLost) {
            LOG_ERROR("Renderer device failed; stopping the render loop.");
            m_running = false;
            break;
        }
        if (frameStatus != GraphicsDevice::FrameStatus::Ready) {
            SDL_Delay(8);
            prev = SDL_GetPerformanceCounter();
            SceneManager::processPending();
            continue;
        }

        // Ekran sahnenin arka plan rengiyle temizlenir (Sahne ayarları → Görüntü).
        // Üst katman sahnede alttaki görünen sahnenin rengi.
        {
            const std::vector<Scene*> visible = SceneManager::visibleScenes();
            const glm::vec4 bg = visible.empty() ? EnvironmentSettings{}.background
                                                 : visible.front()->settings().environment.background;
            Renderer2D::clear(bg.r, bg.g, bg.b, bg.a);
        }
        if (m_useDefaultSceneRender)
            renderScene();
        onRender();

        m_window.endFrame();
        ScreenCapture::processPending();

        // Otomasyon kancası: backend'ler arası görsel doğrulama (CI) için
        // belirli bir karede ekran görüntüsü alıp isteğe bağlı olarak çıkar.
        //     MYENGINE_SCREENSHOT=cikti.png MYENGINE_SCREENSHOT_FRAME=90 \
        //     MYENGINE_SCREENSHOT_EXIT=1 ./MyEngine
        if (autoShotPath && frameCounter == autoShotFrame)
            ScreenCapture::requestScreenshot(autoShotPath);
        if (autoShotPath && autoShotExit && frameCounter > autoShotFrame &&
            !ScreenCapture::hasPending())
            m_running = false;
        ++frameCounter;

        SceneManager::processPending();
        if (SceneManager::consumeQuitRequest()) onQuitRequested();
        Settings::flush();   // bu karede değişen oyuncu ayarları
        PlayerInput::flush();
        if (const int wait = idleWaitMs(); wait > 0) SDL_WaitEventTimeout(nullptr, wait);
    }

    onShutdown();
    BackgroundTasks::shutdown();   // geri çağrılar kapanan sahnelere dokunmasın
    m_scaledTarget.destroy();   // cihaz kapanmadan
    Settings::flush();
    PlayerInput::flush();
    SceneManager::clear();
    SceneManager::processPending();
    m_engine.stop();
    LOG_INFO("Engine shut down.");
}

void Application::processEvents() {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        // Bir UI klavye/mouse odağını almış olsa bile release/focus-lost
        // olaylarını yutmamalıyız; aksi halde oyun tarafında tuş takılı kalır.
        const bool releaseEvent =
            e.type == SDL_KEYUP || e.type == SDL_MOUSEBUTTONUP ||
            (e.type == SDL_WINDOWEVENT &&
             e.window.event == SDL_WINDOWEVENT_FOCUS_LOST);
        if (releaseEvent) Input::processEvent(e);

        const bool consumed = onEvent(e);

        // Resize notifications always reach the device. Close requests may be
        // consumed by the editor while it asks about unsaved documents.
        switch (e.type) {
        case SDL_QUIT:
            if (!consumed) m_window.close();
            break;
        case SDL_WINDOWEVENT:
            if (e.window.event == SDL_WINDOWEVENT_CLOSE &&
                e.window.windowID == SDL_GetWindowID(m_window.getSDLWindow())) {
                if (!consumed) m_window.close();
                break;
            }
            if (e.window.event == SDL_WINDOWEVENT_RESIZED ||
                e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED ||
                e.window.event == SDL_WINDOWEVENT_MAXIMIZED ||
                e.window.event == SDL_WINDOWEVENT_RESTORED ||
                // Pencere başka yoğunlukta bir ekrana geçti (Retina ↔ normal):
                // mantıksal boyut aynı kalsa da piksel boyutu değişir.
                e.window.event == SDL_WINDOWEVENT_DISPLAY_CHANGED) {
                // refreshSize drawable boyutu tazeler ve cihaza onResize
                // bildirir (swapchain/viewport güncellemesi orada yapılır).
                m_window.refreshSize();
            }
            break;
        default: break;
        }

        if (consumed) continue;
        if (!releaseEvent) Input::processEvent(e);

        // Geliştirici kısayolları (dışa aktarılan oyunda kapalı). Sahneyi
        // diske yazan bir kısayol yoktur: Oynat sırasında projedeki sahne
        // dosyasının üzerine oyunun o anki hali yazılırdı.
        if (!m_config.debugKeys) continue;
        switch (e.type) {
        case SDL_KEYDOWN:
            // F1 → fizik collider'larını göster/gizle (debug görselleştirme)
            if (e.key.keysym.sym == SDLK_F1 && e.key.repeat == 0)
                s_showColliders = !s_showColliders;
            // F12 → pencere içeriğini PNG olarak kaydet
            else if (e.key.keysym.sym == SDLK_F12 && e.key.repeat == 0) {
                char name[64];
                std::snprintf(name, sizeof(name), "screenshot_%llu.png",
                              static_cast<unsigned long long>(SDL_GetTicks64()));
                ScreenCapture::requestScreenshot(name);
            }
            break;
        // NOT: ESC ile pencere kapatma kaldırıldı.
        // Sahne yönetimi (pause, geri dön vs.) için ESC sahnelere bırakılıyor.
        default: break;
        }
    }
}

void Application::renderScene() {
    const ScreenLayout layout = renderGameScaled(m_window.getWidth(), m_window.getHeight());
    // Fare oyun dikdörtgenine göre çevrilir; kamera mantıksal çözünürlüğü görür.
    if (s_screen.mode == StretchMode::Disabled) Input::setWindowGameView({}, {}, {});
    else Input::setWindowGameView({ layout.x, layout.y }, { layout.w, layout.h }, { layout.viewW, layout.viewH });
    SceneRenderer::drawFadeOverlay(SceneManager::transitionAlpha());
}

// Oyunun görünen sahneleri alttan üste (SceneManager::visibleScenes): üst
// katman sahne alttakinin üstüne, ekranı silmeden ve ekran efektsiz çizilir.
void Application::renderVisibleScenes(int width, int height, float pixelSnap) {
    const std::vector<Scene*> visible = SceneManager::visibleScenes();
    for (std::size_t i = 0; i < visible.size(); ++i) {
        SceneRenderer::Options options;
        options.applyParallax = true;
        options.drawColliders = s_showColliders && i + 1 == visible.size();
        options.culledOut     = &s_lastCulled;
        options.overlay       = i > 0;
        options.pixelSnap     = pixelSnap;
        SceneRenderer::render(*visible[i], width, height, options);
    }
}

// ── Ekran ölçekleme ──────────────────────────────────────────────────────────
ScreenLayout Application::renderScaled(int width, int height, const glm::vec4& background,
                                       const std::function<void(int, int, float)>& draw) {
    GraphicsDevice* dev = RHI::device();
    const RenderTargetHandle outer = dev ? dev->currentRenderTarget() : kDefaultRenderTarget;
    int pxW = width, pxH = height;
    if (dev) dev->targetSize(outer, pxW, pxH);
    const float ratio = width > 0 && pxW > 0 ? static_cast<float>(pxW) / static_cast<float>(width) : 1.f;
    const ScreenLayout layout = ScreenFit::fit(s_screen, static_cast<float>(width), static_cast<float>(height), ratio);
    const float snap = s_screen.pixelSnap ? layout.pixelUnit : 0.f;
    const int viewW = std::max(1, static_cast<int>(std::lround(layout.viewW)));
    const int viewH = std::max(1, static_cast<int>(std::lround(layout.viewH)));
    if (layout.targetW <= 0 || layout.targetH <= 0 || !dev) {
        draw(viewW, viewH, snap);   // doğrudan: kamera çıkışın tamamına oturur
        return layout;
    }
    if (!m_scaledTarget.isValid()) m_scaledTarget.create(layout.targetW, layout.targetH);
    else m_scaledTarget.resize(layout.targetW, layout.targetH);
    m_scaledTarget.bind();
    Renderer2D::clear(background.r, background.g, background.b, background.a);
    draw(viewW, viewH, snap);
    // Çıkışa dön (pencere ya da editörün paneli): bantlar siyah, oyun en yakın komşuyla.
    dev->bindRenderTarget(outer);
    Renderer2D::clear(0.f, 0.f, 0.f, 1.f);
    Renderer2D::beginScene(glm::ortho(0.f, static_cast<float>(width), 0.f, static_cast<float>(height), -1.f, 1.f));
    Renderer2D::setSampler(makeSamplerCode(SamplerFilter::Nearest, TextureWrap::Clamp));
    Renderer2D::drawSpriteFast({ layout.x + layout.w * 0.5f, static_cast<float>(height) - (layout.y + layout.h * 0.5f), 0.f },
                               { layout.w, layout.h }, m_scaledTarget.getColorTexture());
    Renderer2D::endScene();
    return layout;
}

ScreenLayout Application::renderGameScaled(int width, int height) {
    const std::vector<Scene*> visible = SceneManager::visibleScenes();
    const glm::vec4 bg = visible.empty() ? EnvironmentSettings{}.background
                                         : visible.front()->settings().environment.background;
    return renderScaled(width, height, bg, [this](int w, int h, float snap) { renderVisibleScenes(w, h, snap); });
}

ScreenLayout Application::renderSceneScaled(Scene* scene, int width, int height) {
    const glm::vec4 bg = scene ? scene->settings().environment.background : EnvironmentSettings{}.background;
    return renderScaled(width, height, bg, [this, scene](int w, int h, float snap) {
        if (!scene) return;
        SceneRenderer::Options options;
        options.drawColliders = s_showColliders;
        options.culledOut     = &s_lastCulled;
        options.pixelSnap     = snap;
        SceneRenderer::render(*scene, w, h, options);
    });
}

void Application::setScreenScaling(const ScreenScaling& scaling) { s_screen = scaling; }
const ScreenScaling& Application::screenScaling() { return s_screen; }

// ── Sahneyi verilen boyuttaki hedefe çiz ─────────────────────────────────────
// overrideViewProj == nullptr → sahnenin primary kamerası kullanılır.
// overrideViewProj != nullptr → editör kamerası gibi harici bir VP kullanılır;
//                                sahnede kamera olması gerekmez.
// Asıl çizim SceneRenderer'dadır; burası uygulama durumunu (F1, culled sayacı) bağlar.
void Application::renderSceneTo(Scene* scene, int width, int height,
                                const glm::mat4* overrideViewProj) {
    // Harici VP = editörün serbest kamerası: parallax uygulanmaz (yerleştirme
    // sırasında nesneler kaymasın). Oyun ve Oyun paneli ana kamerayı kullanır.
    renderSceneTo(scene, width, height, overrideViewProj, overrideViewProj == nullptr);
}

void Application::renderSceneTo(Scene* scene, int width, int height,
                                const glm::mat4* overrideViewProj, bool applyParallax) {
    if (!scene) return;
    SceneRenderer::Options options;
    options.overrideViewProj = overrideViewProj;
    options.applyParallax    = applyParallax;
    options.drawColliders    = s_showColliders;
    options.culledOut        = &s_lastCulled;
    SceneRenderer::render(*scene, width, height, options);
}

// ── Durum erişimcileri (B9a: statik veri yalnız bu dosyada) ──
Application* Application::get() { return s_instance; }
bool Application::showColliders() { return s_showColliders; }
void Application::setShowColliders(bool show) { s_showColliders = show; }
int Application::lastCulled() { return s_lastCulled; }
