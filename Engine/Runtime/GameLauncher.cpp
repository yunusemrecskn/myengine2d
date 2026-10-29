#include "Runtime/GameLauncher.h"
#include "Platform/CrashHandler.h"
#include "Assets/AssetManager.h"
#include "Runtime/Application.h"
#include "Runtime/DebugServer.h"
#include "Renderer/Renderer2D.h"
#include "Runtime/SceneManager.h"
#include "Audio/AudioEngine.h"
#include "Gameplay/ScriptModule.h"
#include "Gameplay/ScriptRegistry.h"
#include "Physics/PhysicsWorld.h"
#include "Platform/PlatformPaths.h"
#include "Platform/Process.h"
#include "RHI/GraphicsDevice.h"
#include "Scene/GameData.h"
#include "Scene/ProjectSettings.h"
#include "Systems/UISystem.h"
#include "Core/Localization.h"
#include "Core/Log.h"
#include "Core/VirtualFS.h"
#include "nlohmann/json.hpp"
#include <SDL2/SDL.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <vector>

namespace fs = std::filesystem;

namespace GameLauncher {
namespace {

// Paket bağlandı mı (runIfGame): paketi olup kimliği olmayan oyun bozuktur.
bool s_packed = false;

// Finder/Explorer bir uygulamayı proje klasörü dışında bir çalışma diziniyle
// başlatabilir. Varlık yollarını değiştirmeden önce güvenilir bir içerik kökü
// seçiyoruz: dışa aktarılmış oyunun klasörü, geliştirme kaynak ağacı, ardından
// macOS .app/Contents/Resources.
void selectContentRoot(const std::string& embeddedTemplate) {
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
    // Script'leri uygulamaya gömülü derleme (script host'suz Windows): proje
    // seçilmemişse gömülü oyunun şablonu. Adını CMake verir; motor kodu oyunu tanımaz.
    if (!embeddedTemplate.empty())
        if (const fs::path engineData = PlatformPaths::engineDataDirectory(); !engineData.empty())
            candidates.push_back(engineData / "templates" / embeddedTemplate);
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
    int         debugPort = 0; // editörün canlı hata ayıklayıcısı (--debug-port); 0 = yok
    bool        startupSucceeded = false;

    void onInit() override {
        // Arayüz, oyunun tasarlandığı (taban) çözünürlüğe göre ölçeklenir.
        UI::setReferenceSize({ static_cast<float>(Application::screenScaling().baseWidth),
                               static_cast<float>(Application::screenScaling().baseHeight) });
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
        ScriptRegistry::logRegistered();   // oyuna özgü kayıt yok: motor oyunu tanımaz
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
        if (!SceneManager::getCurrent()) {
            fail("Başlangıç sahnesi açılamadı: " + startScene);
            return;
        }
        startupSucceeded = true;
        if (debugPort > 0) m_debug.connect(debugPort, getConfig().title);
    }

    void onUpdate(float dt) override {
        if (!m_debug.connected()) return;
        DebugServer::Stats stats;
        stats.fps = getFPS();
        stats.frameMs = getFrameTimeMS();
        stats.drawCalls = m_lastDrawCalls;   // önceki karenin çizimi (bu kare henüz çizilmedi)
        stats.entities = getEntityCount();
        m_debug.update(SceneManager::getCurrent(), stats, dt, m_scenePaused);
    }

    void onRender() override {
        if (m_debug.connected()) m_lastDrawCalls = static_cast<int>(Renderer2D::getStats().drawCalls);
    }

    void onShutdown() override { m_debug.shutdown(); }

private:
    DebugServer m_debug;
    int         m_lastDrawCalls = 0;

    // Oynayan kişi terminal görmez: hata bir pencereyle söylenir, günlük yeri eklenir.
    void fail(const std::string& message) {
        std::string text = message;
        if (const fs::path logs = PlatformPaths::logDirectory(getConfig().title); !logs.empty())
            text += "\n\nAyrıntılar: " + (logs / "game.log").string();
        if (!std::getenv("MYENGINE_NO_ERROR_DIALOGS"))
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, getConfig().title.c_str(), text.c_str(),
                                     getWindow().getSDLWindow());
        quit();
    }
};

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
    bool interpolation = true;
    AudioMix audio{};                     // ses veri yolları (project.json "audio")
    ScreenScaling screen{};               // ekran ölçekleme (taban = width × height)
    int  windowWidth = 0, windowHeight = 0;   // açılış penceresi; 0 = taban
    std::string icon;                     // paketteki pencere simgesi (boş: platformun)
};

// "auto" ya da tanınmayan ad → platformun varsayılanı (boş optional).
std::optional<RenderBackend> rendererFromSettingImpl(const std::string& name) {
    RenderBackend backend{};
    if (name.empty() || name == "auto" || !RHI::parseBackend(name, backend)) return std::nullopt;
    return backend;
}

bool loadGameBoot(GameBoot& out) {
    std::string text;
    if (!VirtualFS::readFile("game_boot.json", text)) return false;
    try {
        const nlohmann::json j = nlohmann::json::parse(text);
        out.scene      = j.value("scene", out.scene);
        out.title      = j.value("title", out.title);
        out.renderer   = j.value("renderer", out.renderer);
        out.scriptUnits = j.value("scriptUnits", out.scriptUnits);
        out.interpolation = j.value("interpolation", out.interpolation);
        if (const auto audio = j.find("audio"); audio != j.end())
            ProjectSettings::parseAudioMix(audio->dump(), out.audio);
        out.width      = j.value("width", out.width);
        out.height     = j.value("height", out.height);
        out.fullscreen = j.value("fullscreen", out.fullscreen);
        out.language   = j.value("language", out.language);
        out.icon       = j.value("icon", out.icon);
        out.width      = std::clamp(out.width, kMinGameSize, kMaxGameSize);
        out.height     = std::clamp(out.height, kMinGameSize, kMaxGameSize);
        out.screen.mode = ScreenFit::parseMode(j.value("stretch", std::string("disabled")));
        out.screen.aspect = ScreenFit::parseAspect(j.value("aspect", std::string("keep")));
        out.screen.integerScale = j.value("integerScale", false);
        out.screen.pixelSnap = j.value("pixelSnap", false);
        out.screen.baseWidth = out.width;
        out.screen.baseHeight = out.height;
        const int ww = j.value("windowWidth", 0), wh = j.value("windowHeight", 0);
        out.windowWidth  = ww > 0 ? std::clamp(ww, kMinGameSize, kMaxGameSize) : 0;
        out.windowHeight = wh > 0 ? std::clamp(wh, kMinGameSize, kMaxGameSize) : 0;
        if (out.title.empty()) out.title = "Oyun";
        return true;
    } catch (...) { return false; }
}

// Dışa aktarılan oyunun paketi: macOS .app'te Resources/game.pak, Windows'ta
// .exe'nin yanında ya da sonuna eklenmiş. Bulunursa çalışma dizini paketin
// klasörü olur (paketten okunmayan göreli yollar da oraya göre çözülür).
bool mountGamePack() {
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
fs::path bundledScriptModule() {
    const fs::path exeDir = PlatformPaths::executableDirectory();
    std::error_code ec;
    for (const fs::path& candidate : { exeDir / ".." / "Frameworks" / ScriptModule::defaultFileName(),
                                       exeDir / ScriptModule::defaultFileName() })
        if (fs::is_regular_file(candidate, ec)) return candidate.lexically_normal();
    return {};
}

// Oyunu verilen pencere ayarlarıyla oynatır.
int play(const AppConfig& cfg, const std::string& startScene, const std::string& language,
         const fs::path& scriptModule, int debugPort = 0) {
    GameRuntime game(cfg);
    game.startScene = startScene;
    game.language = language;
    game.scriptModule = scriptModule;
    game.debugPort = debugPort;
    game.run();
    return game.startupSucceeded ? 0 : 1;
}

} // namespace

void prepareProcess() {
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
}

AppConfig windowDefaults() {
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
    return cfg;
}

std::optional<RenderBackend> rendererFromSetting(const std::string& name) {
    return rendererFromSettingImpl(name);
}

bool runIfGame(int argc, char** argv, int& exitCode, const Options& options) {
    // --project <klasör>: oyunu proje klasöründen, editörsüz çalıştır (editörün
    // "Ayrı pencerede oyna" komutu; dışa aktarmadan son halini denemek için).
    std::string projectArg;
    int debugPort = 0;   // --debug-port <n>: editörün canlı hata ayıklayıcısına bağlan (C2.8)
    for (int i = 1; i + 1 < argc; ++i) {
        if (std::string(argv[i]) == "--project") projectArg = argv[i + 1];
        if (std::string(argv[i]) == "--debug-port") debugPort = std::atoi(argv[i + 1]);
    }

    s_packed = projectArg.empty() && mountGamePack();
    if (!s_packed && projectArg.empty()) selectContentRoot(options.embeddedTemplate);

    AppConfig cfg = windowDefaults();

    // ── Proje klasöründen oyun (editörün "Ayrı pencerede oyna") ──────────
    if (!projectArg.empty()) {
        std::error_code ec;
        const fs::path root = fs::weakly_canonical(fs::u8path(projectArg), ec);
        fs::current_path(root, ec);
        ProjectInfo info;
        ProjectSettings::load(root.string(), info);
        cfg.title      = info.game.title.empty() ? info.name : info.game.title;
        cfg.width      = info.game.openWidth();
        cfg.height     = info.game.openHeight();
        Application::setScreenScaling(info.game.screenScaling());
        cfg.fullscreen = info.game.fullscreen;
        cfg.backend    = rendererFromSetting(info.game.renderer);
        if (!info.game.icon.empty()) cfg.icon = (root / fs::u8path(info.game.icon)).u8string();
        PhysicsWorld::setScriptPixelUnits(info.layers.scriptUnits == "pixels");
        PhysicsWorld::setInterpolationEnabled(info.layers.interpolation);
        AudioEngine::applyMix(info.audio);
        Log::openFile((PlatformPaths::logDirectory() / "play.log").string());
        CrashHandler::install(cfg.title, PlatformPaths::logDirectory() / "play_crash.log", /*dialog=*/true);
        GameData::setSaveDirectory(root / ".myengine" / "saves");
        // Otomasyon: başlangıç sahnesi yerine verilen sahne (görsel doğrulama).
        std::string start;
        if (const char* scene = std::getenv("MYENGINE_START_SCENE"); scene && scene[0]) start = scene;
        fs::path module = root / ".myengine" / "build" / "debug" / ScriptModule::defaultFileName();
        if (!fs::is_regular_file(module, ec)) module.clear();
        exitCode = play(cfg, start, info.game.language, module, debugPort);
        return true;
    }

    // ── Dışa aktarılmış oyun ─────────────────────────────────────────────
    GameBoot boot;
    if (loadGameBoot(boot)) {
        cfg.title      = boot.title;
        cfg.width      = boot.windowWidth > 0 ? boot.windowWidth : boot.width;
        cfg.height     = boot.windowHeight > 0 ? boot.windowHeight : boot.height;
        Application::setScreenScaling(boot.screen);
        cfg.fullscreen = boot.fullscreen;
        cfg.backend    = rendererFromSetting(boot.renderer);
        cfg.debugKeys  = false;   // oyuncunun F1/F12'si hata ayıklama yapmasın
        cfg.icon       = boot.icon;
        PhysicsWorld::setScriptPixelUnits(boot.scriptUnits == "pixels");
        PhysicsWorld::setInterpolationEnabled(boot.interpolation);
        AudioEngine::applyMix(boot.audio);
        if (const fs::path logs = PlatformPaths::logDirectory(boot.title); !logs.empty()) {
            Log::openFile((logs / "game.log").string());
            CrashHandler::install(boot.title, logs / "crash.log", /*dialog=*/true);
        }
        // Oyun kayıtları oyuncunun kullanıcı klasöründe (günlüklerin yanında).
        if (const fs::path data = PlatformPaths::userDataDirectory(boot.title); !data.empty())
            GameData::setSaveDirectory(data / "saves");
        // Dışa aktarmanın paketlediği sprite atlası (yoksa sessizce atlanır).
        AssetManager::loadAtlas("atlas/atlas.json");
        exitCode = play(cfg, boot.scene, boot.language, bundledScriptModule());
        return true;
    }
    return false;
}

int runWorkingDirectoryProject() {
    if (s_packed || !ProjectSettings::isProject(".")) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "MyEngine 2D",
            "Oyun verisi bulunamadı (game.pak). Oyunu yeniden indirin ya da "
            "editörde yeniden dışa aktarın.", nullptr);
        return 1;
    }
    AppConfig cfg = windowDefaults();
    cfg.title = "MyEngine 2D — Oyun";
    GameData::setSaveDirectory(fs::current_path() / ".myengine" / "saves");
    ProjectInfo info;
    ProjectSettings::load(".", info);
    cfg.backend = rendererFromSetting(info.game.renderer);
    Application::setScreenScaling(info.game.screenScaling());
    PhysicsWorld::setScriptPixelUnits(info.layers.scriptUnits == "pixels");
    PhysicsWorld::setInterpolationEnabled(info.layers.interpolation);
    AudioEngine::applyMix(info.audio);
    return play(cfg, {}, info.game.language, {});
}

} // namespace GameLauncher
