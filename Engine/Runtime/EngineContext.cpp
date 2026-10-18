#include "Runtime/EngineContext.h"
#include "Renderer/Renderer2D.h"
#include "Assets/AssetManager.h"
#include "Audio/AudioEngine.h"
#include "Platform/Input.h"
#include "Core/JobSystem.h"
#include "Core/Log.h"

EngineContext::~EngineContext() { stop(); }

bool EngineContext::start(const AppConfig& config) {
    if (m_running) return true;
    if (!m_window.init(config.title, config.width, config.height,
                       config.vsync, config.fullscreen,
                       config.backend, config.allowBackendFallback)) {
        LOG_ERROR("Window could not be created!");
        return false;
    }
    if (config.minWidth > 0 || config.minHeight > 0)
        m_window.setMinimumSize(config.minWidth, config.minHeight);

    Renderer2D::init();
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
    Renderer2D::shutdown();
    m_window.shutdown();        // en son: GPU cihazı
}
