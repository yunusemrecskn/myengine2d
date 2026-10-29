#pragma once
#include "Platform/AppConfig.h"
#include "Platform/Window.h"

namespace RenderV2 { class RendererContext; }

// ══════════════════════════════════════════════════════════════════════════════
//  EngineContext — süreç düzeyindeki sistemlerin yaşam döngüsü (Faz B9c)
//
//  Süreçte bir tane olan her şey: pencere ve GPU cihazı, Renderer2D'nin batch
//  durumu, doku/font önbelleği (AssetManager), ses aygıtı (AudioEngine), iş
//  parçacığı havuzu (JobSystem) ve oyun kolu bağlantıları (Input). Açılış
//  sırası aşağıdan yukarı, kapanış tersidir; ikisi de yalnız burada yazılıdır.
//
//      pencere + cihaz → Renderer2D → AssetManager → AudioEngine → JobSystem
//
//  Oyunun kendi durumu (sahne yığını, GameData, girdi bağlamaları, dil, çalan
//  sesler) süreç düzeyinde değil, oyun oturumundadır (Runtime/GameSession).
//  Durum modüllerin .cpp'lerinde gizli kalır (B9a); bağlam sahiplik ve sıra
//  bilgisini taşır.
// ══════════════════════════════════════════════════════════════════════════════
class EngineContext {
public:
    EngineContext();
    ~EngineContext();   // stop()
    EngineContext(const EngineContext&) = delete;
    EngineContext& operator=(const EngineContext&) = delete;

    // Pencere açılamazsa false (hiçbir sistem kurulmaz).
    bool start(const AppConfig& config);
    // Ters sırayla kapatır; start() başarısızsa ya da zaten durmuşsa bir şey yapmaz.
    void stop();
    bool running() const { return m_running; }

    Window& window() { return m_window; }
    RenderV2::RendererContext* renderer() { return m_renderer.get(); }

private:
    void applyIcon(const std::string& path);   // PNG → pencere simgesi (okunamazsa sessiz)

    Window m_window;
    std::unique_ptr<RenderV2::RendererContext> m_renderer;
    bool   m_running = false;
};
