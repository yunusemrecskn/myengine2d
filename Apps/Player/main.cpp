// ╔══════════════════════════════════════════════════════════════════════════╗
// ║  Oyun çalıştırıcısı giriş noktası (MyEnginePlayer; dışa aktarılan oyun)  ║
// ║                                                                          ║
// ║  game.pak / game_boot.json → dışa aktarılmış oyun; --project <klasör> →  ║
// ║  proje klasöründen oyun; değilse çalışma dizinindeki proje. Editör ve    ║
// ║  Dear ImGui bu uygulamaya girmez (ctest game_purity denetler).           ║
// ╚══════════════════════════════════════════════════════════════════════════╝
#ifndef SDL_MAIN_HANDLED   // CMake de tanımlar
  #define SDL_MAIN_HANDLED
#endif

#include "Runtime/GameLauncher.h"
#include "Platform/Window.h"
#include <cstdio>

int main(int argc, char** argv) {
    GameLauncher::prepareProcess();
    std::string rendererError;
    if (!Window::configureBackendArguments(argc, argv, rendererError)) {
        std::fprintf(stderr, "%s\n", rendererError.c_str());
        return 2;
    }
    GameLauncher::Options options;
#ifdef MYENGINE_EMBEDDED_GAME
    // Script'leri uygulamaya gömülü derleme (script host'suz Windows).
    options.embeddedTemplate = MYENGINE_EMBEDDED_GAME;
#endif
    int exitCode = 0;
    if (GameLauncher::runIfGame(argc, argv, exitCode, options)) return exitCode;
    return GameLauncher::runWorkingDirectoryProject();
}
