// ╔══════════════════════════════════════════════════════════════════════════╗
// ║  Editör giriş noktası (MyEngine)                                        ║
// ║                                                                          ║
// ║  Komut satırı araçları (--export, --build-scripts) pencere açmaz.        ║
// ║  --project, game.pak ya da game_boot.json varsa uygulama oyun olarak     ║
// ║  açılır (Runtime/GameLauncher); yoksa Dear ImGui editörü.                ║
// ╚══════════════════════════════════════════════════════════════════════════╝
#ifndef SDL_MAIN_HANDLED   // CMake de tanımlar
  #define SDL_MAIN_HANDLED
#endif

#include "Runtime/GameLauncher.h"
#include "Platform/Window.h"
#include <cstdio>
#include "Gameplay/ScriptRegistry.h"
#include "Platform/PlatformPaths.h"
#include "Platform/CrashHandler.h"
#include "Platform/Process.h"
#include "Scene/ProjectSettings.h"
#include "Core/Log.h"
#include "Editor/App/EditorApp.h"
#include "Editor/Tools/GameExporter.h"
#include "Editor/Tools/ScriptBuilder.h"
#include <SDL2/SDL.h>
#include <cstdio>
#include <filesystem>
#include <string>

namespace fs = std::filesystem;

namespace {

// Editör, script'lerin kaydını yalnız günlüğe yazar (oyuna özgü kayıt yok).
class EditorHost : public EditorApp {
public:
    using EditorApp::EditorApp;
    void onRegisterContent() override { ScriptRegistry::logRegistered(); }
};

// Komut satırından dışa aktarma (pencere açılmaz):
//   MyEngine --export <proje> [--out <klasör>] [--name <ad>] [--no-zip] [--no-atlas]
// Ayarlar projenin project.json dosyasından (game bölümü) gelir.
int exportFromCommandLine(int argc, char** argv) {
    std::string project, outDir = "export", name;
    bool zip = true, atlas = true;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--export" && i + 1 < argc) project = argv[++i];
        else if (a == "--out" && i + 1 < argc) outDir = argv[++i];
        else if (a == "--name" && i + 1 < argc) name = argv[++i];
        else if (a == "--no-zip") zip = false;
        else if (a == "--no-atlas") atlas = false;
    }
    if (project.empty() || !ProjectSettings::isProject(project)) {
        std::fprintf(stderr, "Proje bulunamadı (project.json yok): %s\n", project.c_str());
        return 2;
    }
    ProjectInfo info;
    ProjectSettings::load(project, info);
    // Bütün proje ayarları (arka uç, script hız birimi, ses yolları, ekran ölçekleme
    // dahil) editörün dışa aktarma penceresiyle aynı kaynaktan.
    ExportOptions o = GameExporter::optionsFromProject(project, info);
    o.outDir = outDir;
    if (!name.empty()) o.exeName = name;
    o.zip = zip;
    o.atlas = atlas;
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

// Komut satırından script derleme (paketleme şablonun hazır modülünü böyle üretir):
//   MyEngine --build-scripts <proje> [--release] [--out <modül dosyası>]
int buildScriptsFromCommandLine(int argc, char** argv) {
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

} // namespace

int main(int argc, char** argv) {
    GameLauncher::prepareProcess();
    std::string rendererError;
    if (!Window::configureBackendArguments(argc, argv, rendererError)) {
        std::fprintf(stderr, "%s\n", rendererError.c_str());
        return 2;
    }
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--export") return exportFromCommandLine(argc, argv);
        if (std::string(argv[i]) == "--build-scripts") return buildScriptsFromCommandLine(argc, argv);
    }
    GameLauncher::Options options;
#ifdef MYENGINE_EMBEDDED_GAME
    // Script'leri uygulamaya gömülü derleme (script host'suz Windows): proje
    // seçilmemişse gömülü oyunun şablonu açılır.
    options.embeddedTemplate = MYENGINE_EMBEDDED_GAME;
#endif
    int exitCode = 0;
    if (GameLauncher::runIfGame(argc, argv, exitCode, options)) return exitCode;

    if (const fs::path logs = PlatformPaths::logDirectory(); !logs.empty()) {
        Log::openFile((logs / "editor.log").string());
        CrashHandler::install("MyEngine 2D", logs / "crash.log", /*dialog=*/true);
    }
    AppConfig cfg = GameLauncher::windowDefaults();
    cfg.title = "MyEngine 2D";
    // Editörün çizim arka ucu: Ayarlar > Editör > Çizim (MYENGINE_RHI ezer).
    cfg.backend = GameLauncher::rendererFromSetting(EditorApp::savedRenderer());
    // Ana araç çubuğu, dock başlıkları ve modal düğmeleri üst üste binmesin.
    cfg.minWidth = 900;
    cfg.minHeight = 600;
    // Arka plandaki editöre ilk tıklama pencereyi öne getirirken düğmeye /
    // alana da ulaşsın (yoksa her alan için iki tık gerekirdi). Oyunda kapalı
    // kalır: odak tıklaması oyunda ateş etmesin.
    SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
    EditorHost app(cfg);
    app.run();
    // Ayarlar > Çizim > "Şimdi yeniden başlat": yeni arka uçla yeniden açılır.
    if (EditorApp::restartRequested()) {
        std::string error;
        if (!Process::launchDetached({ PlatformPaths::executablePath().u8string() }, &error))
            LOG_ERROR("Editör yeniden açılamadı: " << error);
    }
    return 0;
}
