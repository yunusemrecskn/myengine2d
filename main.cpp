// ╔══════════════════════════════════════════════════════════════════════════╗
// ║  Giriş Noktası — Oyun çalıştırıcısı (GameRuntime) VEYA Editör            ║
// ║                                                                          ║
// ║  EDITOR_BUILD = 1 → Dear ImGui editörü açılır.                           ║
// ║  EDITOR_BUILD = 0 → projenin başlangıç sahnesi doğrudan oynatılır.       ║
// ║  game_boot.json   → dışa aktarılmış oyun: o dosyadaki sahneyle başlar.   ║
// ║                                                                          ║
// ║  Motor hiçbir oyunu tanımaz: oyunun davranışı sahne dosyalarındaki       ║
// ║  script'lerden (Scripts/) gelir, sahneler arası geçişi script'ler yapar. ║
// ╚══════════════════════════════════════════════════════════════════════════╝

#ifndef SDL_MAIN_HANDLED   // CMake de tanımlar
  #define SDL_MAIN_HANDLED
#endif
#ifndef EDITOR_BUILD
  #define EDITOR_BUILD 1   // CMake verilmediyse geliştirme varsayılanı
#endif

#include <Engine.h>
#include <SDL2/SDL.h>
#include <algorithm>
#include <cstdlib>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <vector>
#include "nlohmann/json.hpp"
#include "Core/PlatformPaths.h"

// ── Scriptler ────────────────────────────────────────────────────────────
// Buraya script include'u EKLENMEZ. Scripts/ altındaki her .cpp otomatik
// derlenir ve kendini MYENGINE_REGISTER_SCRIPT ile kaydeder.

#include "Scene/ProjectSettings.h"
#include "ECS/ScriptModule.h"

#if EDITOR_BUILD
#include "Editor/EditorApp.h"
#endif

namespace fs = std::filesystem;

// Finder/Explorer bir uygulamayı proje klasörü dışında bir çalışma diziniyle
// başlatabilir. Varlık yollarını değiştirmeden önce güvenilir bir içerik kökü
// seçiyoruz: dışa aktarılmış oyunun klasörü, geliştirme kaynak ağacı, ardından
// macOS .app/Contents/Resources.
static void selectContentRoot() {
    std::error_code ec;
    const fs::path initial = fs::current_path(ec);

    auto isContentRoot = [](const fs::path& root) {
        if (root.empty()) return false;
        std::error_code checkEc;
        if (!fs::is_directory(root, checkEc)) return false;
        return fs::exists(root / "game_boot.json", checkEc) ||
               fs::exists(root / "project.json", checkEc);
    };

    std::vector<fs::path> candidates;
    candidates.push_back(initial);
    const fs::path bundledResources = PlatformPaths::resourceDirectory();
    // Dışa aktarılmış .app kendi game_boot.json dosyasını kaynak ağacından
    // önce kullanmalı; geliştirici makinesinde dahi yanlışlıkla editör açılmaz.
    if (!bundledResources.empty() &&
        fs::exists(bundledResources / "game_boot.json", ec))
        candidates.push_back(bundledResources);
    // Proje seçilmemişse örnek oyun şablonu (geliştirme ve Windows paketi).
    if (const fs::path engineData = PlatformPaths::engineDataDirectory(); !engineData.empty())
        candidates.push_back(engineData / "templates" / "platformer");
    candidates.push_back(bundledResources);
    candidates.push_back(PlatformPaths::executableDirectory());

    for (const fs::path& candidate : candidates) {
        if (!isContentRoot(candidate)) continue;
        fs::current_path(candidate, ec);
        if (!ec) {
            LOG_INFO("Content root: " << fs::current_path().string());
            return;
        }
        ec.clear();
    }

    LOG_WARN("No content root found; keeping working directory: "
             << initial.string());
}

// Script'ler Scripts/ klasöründen kendilerini kaydeder; burada yalnız sonucu
// günlüğe yazıyoruz. (Oyuna özgü kayıt YOKTUR — motor oyunu tanımaz.)
static void registerContent() {
    ScriptRegistry::logRegistered();
}

// ══════════════════════════════════════════════════════════════════════════
//  OYUN ÇALIŞTIRICISI — herhangi bir oyunu başlangıç sahnesinden açar
//
//  Sahne dosyası yüklenir, script'leri çalışır; menü → bölüm → sonuç gibi
//  geçişleri script'ler SceneManager::loadScene / pushSceneFile ile yapar.
// ══════════════════════════════════════════════════════════════════════════
class GameRuntime : public Application {
public:
    using Application::Application;

    std::string startScene;   // boşsa project.json ya da projedeki ilk sahne

    void onInit() override {
        // Script host derlemesinde oyunun script'leri ayrı modüldedir: dışa
        // aktarılan oyunda içerik kökünün yanında (Resources) durur.
        if (ScriptModule::enabled()) {
            std::error_code ec;
            const fs::path module = fs::current_path(ec) / ScriptModule::defaultFileName();
            if (fs::is_regular_file(module, ec)) {
                ScriptModule::setModulePath(module);
                std::string error;
                if (!ScriptModule::load(error))
                    LOG_ERROR("Script modülü yüklenemedi: " << error);
            }
        }
        registerContent();
        if (startScene.empty()) startScene = ProjectSettings::resolveStartScene(".");
        if (startScene.empty()) {
            LOG_ERROR("Oynatılacak sahne yok: project.json'da \"startScene\" "
                      "tanımlayın ya da projeye bir sahne dosyası ekleyin.");
            return;
        }
        LOG_INFO("Başlangıç sahnesi: " << startScene);
        SceneManager::loadScene(startScene);
    }
};

#if EDITOR_BUILD
// ══════════════════════════════════════════════════════════════════════════
//  EDİTÖR — içeriği kaydeden ince host
// ══════════════════════════════════════════════════════════════════════════
class EditorHost : public EditorApp {
public:
    using EditorApp::EditorApp;
    void onRegisterContent() override { registerContent(); }
};
#endif

// ══════════════════════════════════════════════════════════════════════════
//  game_boot.json — DIŞA AKTARILMIŞ OYUN kimliği
//  Exe'nin yanında bu dosya varsa aynı binary editör değil OYUN olarak açılır
//  (GameExporter yazar). Böylece "exe'ye dışa aktarma" yeni derleme gerektirmez:
//  runtime zaten motorun kendisidir.
// ══════════════════════════════════════════════════════════════════════════
struct GameBoot {
    std::string scene;          // boşsa project.json / ilk sahne
    std::string title = "Oyun";
    int  width = 1600, height = 900;
    bool fullscreen = false;
};

static bool loadGameBoot(GameBoot& out) {
    std::ifstream f("game_boot.json");
    if (!f) return false;
    try {
        nlohmann::json j; f >> j;
        out.scene      = j.value("scene", out.scene);
        out.title      = j.value("title", out.title);
        out.width      = j.value("width", out.width);
        out.height     = j.value("height", out.height);
        out.fullscreen = j.value("fullscreen", out.fullscreen);
        out.width      = std::clamp(out.width, 320, 16384);
        out.height     = std::clamp(out.height, 240, 16384);
        if (out.title.empty()) out.title = "Oyun";
        return true;
    } catch (...) { return false; }
}

// ══════════════════════════════════════════════════════════════════════════
int main() {
    // Günlük bir dosyaya yönlendirildiğinde (MyEngine.command motoru böyle
    // başlatır) stdout blok tamponlu olur ve satırlar ancak tampon dolunca
    // görünürdü; `tail -f` ile canlı izlemek imkânsız olurdu. Satır tamponu
    // terminalde de aynı davranışı verir, kaybı yoktur.
    std::setvbuf(stdout, nullptr, _IOLBF, 0);

    SDL_SetMainReady();
    selectContentRoot();


    AppConfig cfg;
    cfg.width = 1280;
    cfg.height = 720;
    cfg.vsync = true;
    // Görsel doğrulama: pencere boyutu ("1600x1200"). Normal açılışta yoktur.
    if (const char* requestedSize = std::getenv("MYENGINE_WINDOW_SIZE")) {
        int w = 0, h = 0;
        if (std::sscanf(requestedSize, "%dx%d", &w, &h) == 2 && w >= 320 && h >= 240) {
            cfg.width = w;
            cfg.height = h;
        }
    }
    if (const char* requestedVsync = std::getenv("MYENGINE_VSYNC")) {
        const std::string value(requestedVsync);
        cfg.vsync = !(value == "0" || value == "false" || value == "off");
    }

    // ── Dışa aktarılmış oyun modu? ──────────────────────────────────────
    GameBoot boot;
    if (loadGameBoot(boot)) {
        cfg.title      = boot.title;
        cfg.width      = boot.width;
        cfg.height     = boot.height;
        cfg.fullscreen = boot.fullscreen;
        GameRuntime game(cfg);
        game.startScene = boot.scene;
        game.run();
        return 0;
    }

#if EDITOR_BUILD
    cfg.title = "MyEngine 2D";
    // Ana araç çubuğu, dock başlıkları ve modal düğmeleri üst üste binmesin.
    cfg.minWidth = 900;
    cfg.minHeight = 600;
    EditorHost app(cfg);
#else
    cfg.title = "MyEngine 2D — Oyun";
    GameRuntime app(cfg);
#endif
    app.run();
    return 0;
}
