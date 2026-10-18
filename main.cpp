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
#include <optional>
#include <vector>
#include "nlohmann/json.hpp"
#include "Platform/PlatformPaths.h"
#include "Platform/Process.h"
#include "Physics/PhysicsWorld.h"
#include "RHI/GraphicsDevice.h"
#include "Core/VirtualFS.h"
#include "Core/Localization.h"
#include "Systems/UISystem.h"

// ── Scriptler ────────────────────────────────────────────────────────────
// Buraya script include'u EKLENMEZ. Scripts/ altındaki her .cpp otomatik
// derlenir ve kendini MYENGINE_REGISTER_SCRIPT ile kaydeder.

#include "Scene/GameData.h"
#include "Scene/ProjectSettings.h"
#include "Gameplay/ScriptModule.h"

#if EDITOR_BUILD
#include "Editor/App/EditorApp.h"
#include "Editor/Tools/GameExporter.h"
#include "Editor/Tools/ScriptBuilder.h"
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
#ifdef MYENGINE_EMBEDDED_GAME
    // Script'leri uygulamaya gömülü derleme (script host'suz Windows): proje
    // seçilmemişse gömülü oyunun şablonu. Adını CMake verir; motor kodu oyunu tanımaz.
    if (const fs::path engineData = PlatformPaths::engineDataDirectory(); !engineData.empty())
        candidates.push_back(engineData / "templates" / MYENGINE_EMBEDDED_GAME);
#endif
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
    std::string language = "auto";   // çeviri dili (project.json → game.language)
    fs::path    scriptModule; // boşsa script modülü yok (script'ler gömülü ya da hiç yok)

    void onInit() override {
        // Arayüz, oyunun tasarlandığı çözünürlüğe göre ölçeklenir.
        UI::setReferenceSize({ static_cast<float>(getConfig().width),
                               static_cast<float>(getConfig().height) });
        // Script host derlemesinde oyunun script'leri ayrı modüldedir (dışa
        // aktarılan .app: Contents/Frameworks/GameScripts.dylib).
        if (ScriptModule::enabled() && !scriptModule.empty()) {
            ScriptModule::setModulePath(scriptModule);
            std::string error;
            if (!ScriptModule::load(error)) {
                LOG_ERROR("Script modülü yüklenemedi: " << error);
                fail("Oyunun kodu yüklenemedi.\n\n" + error);
                return;
            }
        }
        registerContent();
        // Çeviri tabloları (translations.csv, translations/*.csv) sahneden önce.
        if (Localization::loadProject() > 0) {
            Localization::setLanguage(language);
            LOG_INFO("Oyun dili: " << Localization::language() << " (ayar: " << language << ")");
        }
        if (startScene.empty()) startScene = ProjectSettings::resolveStartScene(".");
        if (startScene.empty()) {
            LOG_ERROR("Oynatılacak sahne yok: project.json'da \"startScene\" "
                      "tanımlayın ya da projeye bir sahne dosyası ekleyin.");
            fail("Oynatılacak sahne bulunamadı.");
            return;
        }
        LOG_INFO("Başlangıç sahnesi: " << startScene);
        SceneManager::loadScene(startScene);
        SceneManager::processPending();
        if (!SceneManager::getCurrent())
            fail("Başlangıç sahnesi açılamadı: " + startScene);
    }

private:
    // Oynayan kişi terminal görmez: hata bir pencereyle söylenir, günlük yeri eklenir.
    void fail(const std::string& message) {
        std::string text = message;
        if (const fs::path logs = PlatformPaths::logDirectory(getConfig().title); !logs.empty())
            text += "\n\nAyrıntılar: " + (logs / "game.log").string();
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, getConfig().title.c_str(), text.c_str(),
                                 getWindow().getSDLWindow());
        quit();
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
    std::string language = "auto";
    std::string renderer = "auto";
    std::string scriptUnits = "meters";   // alanı olmayan eski dışa aktarımlar
};

// "auto" ya da tanınmayan ad → platformun varsayılanı (boş optional).
static std::optional<RenderBackend> rendererFromSetting(const std::string& name) {
    RenderBackend backend{};
    if (name.empty() || name == "auto" || !RHI::parseBackend(name, backend)) return std::nullopt;
    return backend;
}

static bool loadGameBoot(GameBoot& out) {
    std::string text;
    if (!VirtualFS::readFile("game_boot.json", text)) return false;
    try {
        const nlohmann::json j = nlohmann::json::parse(text);
        out.scene      = j.value("scene", out.scene);
        out.title      = j.value("title", out.title);
        out.renderer   = j.value("renderer", out.renderer);
        out.scriptUnits = j.value("scriptUnits", out.scriptUnits);
        out.width      = j.value("width", out.width);
        out.height     = j.value("height", out.height);
        out.fullscreen = j.value("fullscreen", out.fullscreen);
        out.language   = j.value("language", out.language);
        out.width      = std::clamp(out.width, 320, 16384);
        out.height     = std::clamp(out.height, 240, 16384);
        if (out.title.empty()) out.title = "Oyun";
        return true;
    } catch (...) { return false; }
}

// Dışa aktarılan oyunun paketi: macOS .app'te Resources/game.pak, Windows'ta
// .exe'nin yanında ya da sonuna eklenmiş. Bulunursa çalışma dizini paketin
// klasörü olur (paketten okunmayan göreli yollar da oraya göre çözülür).
static bool mountGamePack() {
    std::vector<fs::path> candidates;
    if (const char* pak = std::getenv("MYENGINE_GAME_PAK"); pak && pak[0]) candidates.emplace_back(pak);
    candidates.push_back(PlatformPaths::resourceDirectory() / "game.pak");
    candidates.push_back(PlatformPaths::executablePath());   // sonuna eklenmiş paket
    for (const fs::path& candidate : candidates) {
        std::error_code ec;
        if (candidate.empty() || !fs::is_regular_file(candidate, ec)) continue;
        std::string error;
        if (!VirtualFS::mount(candidate, error)) continue;
        fs::current_path(candidate.parent_path(), ec);
        LOG_INFO("Oyun paketi: " << candidate.string() << " (" << VirtualFS::entryCount() << " dosya)");
        return true;
    }
    return false;
}

// Dışa aktarılan oyunun script modülü (uygulamanın içinde).
static fs::path bundledScriptModule() {
    const fs::path exeDir = PlatformPaths::executableDirectory();
    std::error_code ec;
    for (const fs::path& candidate : { exeDir / ".." / "Frameworks" / ScriptModule::defaultFileName(),
                                       exeDir / ScriptModule::defaultFileName() })
        if (fs::is_regular_file(candidate, ec)) return candidate.lexically_normal();
    return {};
}

#if EDITOR_BUILD
// Komut satırından dışa aktarma (pencere açılmaz):
//   MyEngine --export <proje> [--out <klasör>] [--name <ad>] [--no-zip]
// Ayarlar projenin project.json dosyasından (game bölümü) gelir.
static int exportFromCommandLine(int argc, char** argv) {
    std::string project, outDir = "export", name;
    bool zip = true;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--export" && i + 1 < argc) project = argv[++i];
        else if (a == "--out" && i + 1 < argc) outDir = argv[++i];
        else if (a == "--name" && i + 1 < argc) name = argv[++i];
        else if (a == "--no-zip") zip = false;
    }
    if (project.empty() || !ProjectSettings::isProject(project)) {
        std::fprintf(stderr, "Proje bulunamadı (project.json yok): %s\n", project.c_str());
        return 2;
    }
    ProjectInfo info;
    ProjectSettings::load(project, info);
    ExportOptions o;
    o.projectRoot = project;
    o.outDir = outDir;
    o.exeName = name.empty() ? info.name : name;
    o.scene = ProjectSettings::resolveStartScene(project);
    o.title = info.game.title.empty() ? info.name : info.game.title;
    o.width = info.game.width;
    o.height = info.game.height;
    o.fullscreen = info.game.fullscreen;
    o.version = info.game.version;
    o.bundleId = info.game.bundleId;
    o.icon = info.game.icon;
    o.language = info.game.language;
    o.zip = zip;
    o.onLine = [](const std::string& line) { std::printf("%s\n", line.c_str()); };
    std::string summary, error;
    ExportReport report;
    if (!GameExporter::run(o, summary, error, &report)) {
        std::fprintf(stderr, "Dışa aktarma başarısız: %s\n", error.c_str());
        return 1;
    }
    std::printf("Hazır: %s\n", report.app.string().c_str());
    if (!report.zip.empty()) std::printf("Paylaşım: %s\n", report.zip.string().c_str());
    return 0;
}
#endif

#if EDITOR_BUILD
// Komut satırından script derleme (paketleme şablonun hazır modülünü böyle üretir):
//   MyEngine --build-scripts <proje> [--release] [--out <modül dosyası>]
static int buildScriptsFromCommandLine(int argc, char** argv) {
    ScriptBuilder::Request request;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--build-scripts" && i + 1 < argc) request.projectRoot = fs::u8path(argv[++i]);
        else if (a == "--release") request.config = ScriptBuilder::Config::Release;
        else if (a == "--out" && i + 1 < argc) request.output = fs::u8path(argv[++i]);
    }
    if (request.projectRoot.empty()) {
        std::fprintf(stderr, "Proje klasörü verilmedi.\n");
        return 2;
    }
    const ScriptBuilder::Result result = ScriptBuilder::build(
        request, [](const std::string& line) { std::printf("%s\n", line.c_str()); });
    if (!result.ok) {
        std::fprintf(stderr, "Script derlemesi başarısız: %s\n", result.error.c_str());
        return 1;
    }
    std::printf("%s\n", result.noScripts ? "Projede script yok." : result.module.string().c_str());
    return 0;
}
#endif

// ══════════════════════════════════════════════════════════════════════════
int main(int argc, char** argv) {
    // Günlük bir dosyaya yönlendirildiğinde (MyEngine.command motoru böyle
    // başlatır) stdout blok tamponlu olur ve satırlar ancak tampon dolunca
    // görünürdü; `tail -f` ile canlı izlemek imkânsız olurdu. Satır tamponu
    // terminalde de aynı davranışı verir, kaybı yoktur.
#if defined(_WIN32)
    // MSVC'de _IOLBF tam tamponla aynıdır ve 0 boyut GEÇERSİZ parametredir:
    // süreç anında kapanır (0xC0000409). Windows'ta tamponsuz.
    std::setvbuf(stdout, nullptr, _IONBF, 0);
#else
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
#endif

    Process::hardenSearchPaths();
    SDL_SetMainReady();
#if EDITOR_BUILD
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--export") return exportFromCommandLine(argc, argv);
        if (std::string(argv[i]) == "--build-scripts") return buildScriptsFromCommandLine(argc, argv);
    }
#endif

    // --project <klasör>: oyunu proje klasöründen, editörsüz çalıştır (editörün
    // "Ayrı pencerede oyna" komutu; dışa aktarmadan son halini denemek için).
    std::string projectArg;
    for (int i = 1; i + 1 < argc; ++i)
        if (std::string(argv[i]) == "--project") projectArg = argv[i + 1];

    const bool packed = projectArg.empty() && mountGamePack();
    if (!packed && projectArg.empty()) selectContentRoot();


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

    // ── Proje klasöründen oyun (editörün "Ayrı pencerede oyna") ──────────
    if (!projectArg.empty()) {
        std::error_code ec;
        const fs::path root = fs::weakly_canonical(fs::u8path(projectArg), ec);
        fs::current_path(root, ec);
        ProjectInfo info;
        ProjectSettings::load(root.string(), info);
        cfg.title      = info.game.title.empty() ? info.name : info.game.title;
        cfg.width      = info.game.width;
        cfg.height     = info.game.height;
        cfg.fullscreen = info.game.fullscreen;
        cfg.backend    = rendererFromSetting(info.game.renderer);
        PhysicsWorld::setScriptPixelUnits(info.layers.scriptUnits == "pixels");
        Log::openFile((PlatformPaths::logDirectory() / "play.log").string());
        GameData::setSaveDirectory(root / ".myengine" / "saves");
        GameRuntime game(cfg);
        game.language = info.game.language;
        // Otomasyon: başlangıç sahnesi yerine verilen sahne (görsel doğrulama).
        if (const char* start = std::getenv("MYENGINE_START_SCENE"); start && start[0])
            game.startScene = start;
        const fs::path module = root / ".myengine" / "build" / "debug" / ScriptModule::defaultFileName();
        if (fs::is_regular_file(module, ec)) game.scriptModule = module;
        game.run();
        return 0;
    }

    // ── Dışa aktarılmış oyun modu? ──────────────────────────────────────
    GameBoot boot;
    if (loadGameBoot(boot)) {
        cfg.title      = boot.title;
        cfg.width      = boot.width;
        cfg.height     = boot.height;
        cfg.fullscreen = boot.fullscreen;
        cfg.backend    = rendererFromSetting(boot.renderer);
        cfg.debugKeys  = false;   // oyuncunun F1/F12'si hata ayıklama yapmasın
        PhysicsWorld::setScriptPixelUnits(boot.scriptUnits == "pixels");
        if (const fs::path logs = PlatformPaths::logDirectory(boot.title); !logs.empty())
            Log::openFile((logs / "game.log").string());
        // Oyun kayıtları oyuncunun kullanıcı klasöründe (günlüklerin yanında).
        if (const fs::path data = PlatformPaths::userDataDirectory(boot.title); !data.empty())
            GameData::setSaveDirectory(data / "saves");
        GameRuntime game(cfg);
        game.startScene = boot.scene;
        game.language = boot.language;
        game.scriptModule = bundledScriptModule();
        game.run();
        return 0;
    }
#if !EDITOR_BUILD
    if (packed || !ProjectSettings::isProject(".")) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "MyEngine 2D",
            "Oyun verisi bulunamadı (game.pak). Oyunu yeniden indirin ya da "
            "editörde yeniden dışa aktarın.", nullptr);
        return 1;
    }
#endif

#if EDITOR_BUILD
    if (const fs::path logs = PlatformPaths::logDirectory(); !logs.empty())
        Log::openFile((logs / "editor.log").string());
    cfg.title = "MyEngine 2D";
    // Editörün çizim arka ucu: Ayarlar > Editör > Çizim (MYENGINE_RHI ezer).
    cfg.backend = rendererFromSetting(EditorApp::savedRenderer());
    // Ana araç çubuğu, dock başlıkları ve modal düğmeleri üst üste binmesin.
    cfg.minWidth = 900;
    cfg.minHeight = 600;
    EditorHost app(cfg);
    app.run();
    // Ayarlar > Çizim > "Şimdi yeniden başlat": yeni arka uçla yeniden açılır.
    if (EditorApp::restartRequested()) {
        std::string error;
        if (!Process::launchDetached({ PlatformPaths::executablePath().u8string() }, &error))
            LOG_ERROR("Editör yeniden açılamadı: " << error);
    }
    return 0;
#else
    cfg.title = "MyEngine 2D — Oyun";
    GameData::setSaveDirectory(fs::current_path() / ".myengine" / "saves");
    ProjectInfo localInfo;
    ProjectSettings::load(".", localInfo);
    cfg.backend = rendererFromSetting(localInfo.game.renderer);
    PhysicsWorld::setScriptPixelUnits(localInfo.layers.scriptUnits == "pixels");
    GameRuntime app(cfg);
    app.language = localInfo.game.language;
#endif
    app.run();
    return 0;
}
