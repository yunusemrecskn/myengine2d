#pragma once
#include <optional>
#include <string>
#include "RHI/RHITypes.h"

// ══════════════════════════════════════════════════════════════════════════════
//  AppConfig — Uygulama / pencere konfigürasyonu (RUNTIME)
//
//  Eskiden Core/Types.h içinde `namespace Config { constexpr ... }` vardı.
//  Sorun: constexpr olduğu için 3. bir kullanıcı pencere boyutunu/başlığını
//  DEĞİŞTİREMİYORDU — motor kaynağını düzenlemek zorundaydı.
//
//  Artık kullanıcı kendi değerlerini verip Application'a geçer:
//
//      AppConfig cfg;
//      cfg.title  = "Benim Oyunum";
//      cfg.width  = 1920;
//      cfg.height = 1080;
//      cfg.vsync  = true;
//      cfg.backend = RenderBackend::Vulkan;   // boş bırakılırsa otomatik
//      MyApp app(cfg);
//      app.run();
//
//  Hiç vermezse varsayılanlar kullanılır.
// ══════════════════════════════════════════════════════════════════════════════
struct AppConfig {
    std::string title  = "2D Game Engine";
    int         width  = 1280;
    int         height = 720;
    bool        vsync  = false;
    bool        fullscreen = false;   // borderless tam ekran (masaüstü çözünürlüğü)
    // Pencerenin küçültülebileceği en küçük boyut (nokta). 0 = sınır yok.
    // Editör arayüzü sığsın diye kendi sınırını verir; oyunlar istedikleri
    // boyutta açılır (ör. 640×360 retro pencere).
    int         minWidth  = 0;
    int         minHeight = 0;

    // ── Render backend seçimi ────────────────────────────────────────────
    // Boş  → platformun varsayılanı (macOS: Metal, diğerleri: OpenGL).
    // Öncelik: --rhi=<backend> > MYENGINE_RHI > bu tercih > platform.
    std::optional<RenderBackend> backend;

    // İstenen kurulamazsa derlemedeki diğer backend'leri dene; kapalıysa hata.
    bool allowBackendFallback = true;
    RenderDeviceOptions renderDevice;

    // Geliştirici kısayolları: F1 çarpışma şekilleri, F12 ekran görüntüsü.
    // Dışa aktarılan oyunda kapalıdır (oyuncu F1'e basınca hata ayıklama
    // çizimi görmesin, uygulama klasörüne dosya yazılmasın).
    bool debugKeys = true;

    // Pencere simgesi (C4): PNG yolu (paketten ya da diskten). Boş: platformun
    // varsayılanı (macOS'ta .app'in simgesi, Windows'ta .exe'nin simgesi).
    std::string icon;

    // Genişletme alanı (motor destekledikçe kullanılır):
    // bool resizable  = true;
    // int  msaaSamples = 0;
    // std::string assetRoot = "assets/";
};
