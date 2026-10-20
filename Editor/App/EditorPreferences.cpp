#include "Editor/App/EditorPreferences.h"
#include "nlohmann/json.hpp"
#include <SDL2/SDL.h>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <system_error>

namespace EditorAppInternal {

std::filesystem::path editorPreferencesPath() {
    // Görsel regresyon/CI çalıştırmaları gerçek kullanıcının son projesini ve
    // dock düzenini değiştirmesin. Normal uygulama bu değişkeni tanımlamaz.
    if (const char* disabled = std::getenv("MYENGINE_EDITOR_NO_PERSIST")) {
        if (disabled[0] != '\0' && std::strcmp(disabled, "0") != 0)
            return {};
    }
    char* base = SDL_GetPrefPath("MyEngine", "MyEngine2D");
    if (!base) return {};
    std::filesystem::path path(base);
    SDL_free(base);
    return path / "editor_state.json";
}

bool loadEditorPreferences(EditorPreferences& preferences) {
    const std::filesystem::path path = editorPreferencesPath();
    if (path.empty()) return false;
    std::ifstream stream(path, std::ios::binary);
    if (!stream) return false;
    try {
        const nlohmann::json data = nlohmann::json::parse(stream);
        preferences.layoutVersion = data.value("layoutVersion", 0);
        preferences.projectRoot = data.value("projectRoot", std::string{});
        preferences.scenePath = data.value("scenePath", std::string{});
        preferences.theme = data.value("theme", preferences.theme);
        preferences.gradient = data.value("gradient", true);
        preferences.showConsole = data.value("showConsole", true);
        preferences.showProfiler = data.value("showProfiler", false);
        preferences.showTiles = data.value("showTiles", false);
        preferences.showHistory = data.value("showHistory", false);
        preferences.showAnimTree = data.value("showAnimTree", false);
        preferences.snap = data.value("snap", false);
        preferences.snapMove = data.value("snapMove", 16.f);
        preferences.snapAngle = data.value("snapAngle", 15.f);
        preferences.showGrid = data.value("showGrid", true);
        preferences.showRulers = data.value("showRulers", true);
        preferences.snapObjects = data.value("snapObjects", true);
        preferences.showCode = data.value("showCode", false);
        preferences.showGameView = data.value("showGameView", true);
        preferences.codeTheme = data.value("codeTheme", preferences.codeTheme);
        preferences.codeFontName = data.value("codeFontName", std::string{});
        preferences.codeFontSize = data.value("codeFontSize", 14.f);
        preferences.checkUpdates = data.value("checkUpdates", true);
        preferences.renderer = data.value("renderer", std::string("auto"));
        preferences.lastUpdateCheck = data.value("lastUpdateCheck", 0LL);
        preferences.knownVersion = data.value("knownVersion", std::string{});
        preferences.knownPage = data.value("knownPage", std::string{});
        return true;
    } catch (...) {
        return false;
    }
}

void saveEditorPreferences(const EditorPreferences& preferences) {
    const std::filesystem::path path = editorPreferencesPath();
    if (path.empty()) return;
    const std::filesystem::path temporary = path.string() + ".tmp";
    nlohmann::json data = {
        {"layoutVersion", preferences.layoutVersion},
        {"projectRoot", preferences.projectRoot},
        {"scenePath", preferences.scenePath},
        {"theme", preferences.theme},
        {"gradient", preferences.gradient},
        {"showConsole", preferences.showConsole},
        {"showProfiler", preferences.showProfiler},
        {"showTiles", preferences.showTiles},
        {"showHistory", preferences.showHistory},
        {"showAnimTree", preferences.showAnimTree},
        {"snap", preferences.snap},
        {"snapMove", preferences.snapMove},
        {"snapAngle", preferences.snapAngle},
        {"showGrid", preferences.showGrid},
        {"showRulers", preferences.showRulers},
        {"snapObjects", preferences.snapObjects},
        {"showCode", preferences.showCode},
        {"showGameView", preferences.showGameView},
        {"codeTheme", preferences.codeTheme},
        {"codeFontName", preferences.codeFontName},
        {"codeFontSize", preferences.codeFontSize},
        {"checkUpdates", preferences.checkUpdates},
        {"renderer", preferences.renderer},
        {"lastUpdateCheck", preferences.lastUpdateCheck},
        {"knownVersion", preferences.knownVersion},
        {"knownPage", preferences.knownPage},
    };
    std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
    if (!stream) return;
    stream << data.dump(2, ' ', false, nlohmann::json::error_handler_t::replace);
    stream.close();
    if (!stream) return;
    std::error_code ec;
    std::filesystem::rename(temporary, path, ec);
    if (ec) {
        std::filesystem::remove(path, ec);
        ec.clear();
        std::filesystem::rename(temporary, path, ec);
    }
}

} // namespace EditorAppInternal
