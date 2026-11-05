#include "Runtime/Application.h"
#include "Runtime/GameSession.h"
#include "Runtime/RuntimeScene.h"
#include "Runtime/SceneManager.h"
#include "RHI/GraphicsDevice.h"
#include "Platform/CrashHandler.h"
#include <SDL2/SDL.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>

// This is a wall-clock stability check, not an FPS benchmark. Vsync bounds GPU load.
class Soak final : public Application {
public:
    Soak(const AppConfig& config, double seconds) : Application(config), duration(seconds) {}
    bool passed = false;
    void onInit() override {
        started = Clock::now();
        GameSession::Options options;
        options.saveDirectory = std::filesystem::current_path() / ".myengine" / "saves";
        session = std::make_unique<GameSession>(options);
        auto scene = std::make_shared<RuntimeScene>("Level1.json");
        if (!scene->isLoaded()) { quit(); return; }
        SceneManager::pushScene(scene);
        initialized = true;
    }
    void onUpdate(float) override {
        if (!initialized) return;
        ++frames;
        const double elapsed = std::chrono::duration<double>(Clock::now() - started).count();
        if (elapsed >= nextSample) {
            const auto stats = getWindow().getDevice()->resourceStats();
            if (samples == 1) baseline = stats;
            if (samples > 1 && (stats.textures > baseline.textures + 32 || stats.targets > baseline.targets + 8)) {
                std::fprintf(stderr, "FAIL soak resource growth: textures %d -> %d, targets %d -> %d\n",
                    baseline.textures, stats.textures, baseline.targets, stats.targets);
                failed = true; quit();
            }
            std::printf("SOAK sample seconds=%.2f frames=%llu textures=%d texture_bytes=%llu targets=%d target_bytes=%llu\n",
                elapsed, frames, stats.textures, static_cast<unsigned long long>(stats.textureBytes),
                stats.targets, static_cast<unsigned long long>(stats.targetBytes));
            std::fflush(stdout);
            ++samples;
            nextSample = elapsed + std::min(30., std::max(.1, duration / 4.));
        }
        if (elapsed >= nextReload) {
            SceneManager::loadScene("Level1.json");
            nextReload = elapsed + 30.;
            ++reloads;
            SDL_SetWindowSize(getWindow().getSDLWindow(), reloads % 2 ? 960 : 800, reloads % 2 ? 540 : 600);
        }
        if (elapsed >= duration) {
            passed = !failed && frames >= 3 && samples >= 3;
            std::printf("%s soak complete seconds=%.2f frames=%llu reloads=%d samples=%d\n",
                passed ? "PASS" : "FAIL", elapsed, frames, reloads, samples);
            quit();
        }
    }
    void onShutdown() override { session.reset(); }
private:
    using Clock = std::chrono::steady_clock;
    Clock::time_point started;
    double duration, nextSample = 0, nextReload = 30;
    unsigned long long frames = 0;
    int reloads = 0, samples = 0;
    bool initialized = false, failed = false;
    GraphicsDevice::ResourceStats baseline{};
    std::unique_ptr<GameSession> session;
};

int main(int argc, char** argv) {
    CrashHandler::install("Runtime soak");
    if (argc != 4) { std::fprintf(stderr, "usage: MyEngineRuntimeSoak backend seconds project\n"); return 2; }
    AppConfig config;
    RenderBackend backend;
    if (!RHI::parseBackend(argv[1], backend)) return 2;
    char* end = nullptr;
    const double duration = std::strtod(argv[2], &end);
    if (!end || *end || !std::isfinite(duration) || duration < 1) return 2;
    config.backend = backend;
    config.allowBackendFallback = false;
    config.title = "MyEngine QA soak"; config.width = 960; config.height = 540;
    config.vsync = true;
    std::filesystem::current_path(std::filesystem::u8path(argv[3]));
    Soak app(config, duration);
    app.run();
    return app.passed ? 0 : 1;
}
