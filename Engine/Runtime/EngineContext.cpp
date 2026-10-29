#include "Runtime/EngineContext.h"
#include "Renderer/Renderer2D.h"
#include "Renderer/V2/RendererContext.h"
#include "Assets/AssetManager.h"
#include "Audio/AudioEngine.h"
#include "Platform/Input.h"
#include "Core/JobSystem.h"
#include "Core/Log.h"
#include <vector>

EngineContext::EngineContext() = default;
EngineContext::~EngineContext() { stop(); }

void EngineContext::applyIcon(const std::string& path) {
    int w = 0, h = 0, ch = 0;
    unsigned char* pixels = Renderer2D::decodeImageFile(path, w, h, ch);
    if (!pixels) return;
    // Çözücü alt satırı önce ve kendi kanal sayısıyla verir; SDL üst satır önce RGBA ister.
    std::vector<unsigned char> rgba(static_cast<size_t>(w) * h * 4);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const unsigned char* s = pixels + (static_cast<size_t>(h - 1 - y) * w + x) * ch;
            unsigned char* d = rgba.data() + (static_cast<size_t>(y) * w + x) * 4;
            d[0] = s[0];
            d[1] = ch >= 3 ? s[1] : s[0];
            d[2] = ch >= 3 ? s[2] : s[0];
            d[3] = ch == 4 ? s[3] : ch == 2 ? s[1] : 255;
        }
    Renderer2D::freeDecodedImage(pixels);
    if (m_window.setIcon(rgba.data(), w, h)) LOG_INFO("Pencere simgesi: " << path << " (" << w << "x" << h << ")");
}

bool EngineContext::start(const AppConfig& config) {
    if (m_running) return true;
    if (!m_window.init(config.title, config.width, config.height,
                       config.vsync, config.fullscreen,
                       config.backend, config.allowBackendFallback, config.renderDevice)) {
        LOG_ERROR("Window could not be created!");
        return false;
    }
    if (config.minWidth > 0 || config.minHeight > 0)
        m_window.setMinimumSize(config.minWidth, config.minHeight);

    if (!config.icon.empty()) applyIcon(config.icon);

    Renderer2D::init();
    m_renderer=std::make_unique<RenderV2::RendererContext>(*m_window.getDevice());
    AssetManager::init();       // doku yükleyicisi Renderer2D'yi kullanır
    AudioEngine::init();        // aygıt yoksa sessiz sürer
    JobSystem::get();           // işçiler ilk karede değil açılışta başlar
    m_running = true;
    return true;
}

void EngineContext::stop() {
    if (!m_running) return;
    m_running = false;
    AudioEngine::shutdown();
    AssetManager::shutdown();   // dokular cihaz yaşarken bırakılır
    Input::shutdown();          // oyun kolları
    m_renderer.reset();         // V2 resources retire while the device is alive
    Renderer2D::shutdown();
    m_window.shutdown();        // en son: GPU cihazı
}
