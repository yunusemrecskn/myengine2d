#include "Scene/PlayerInput.h"
#include "Scene/GameData.h"
#include "Platform/InputMap.h"
#include "Core/FileUtil.h"
#include "Core/Log.h"
#include "Core/SessionScope.h"
#include <cstdint>

namespace fs = std::filesystem;

namespace PlayerInput {

namespace {
struct State {
    bool          active = false;
    fs::path      path;
    std::uint64_t savedRevision = 0;
};
State& state() {
    static State s;
    return s;
}
} // namespace

fs::path file() {
    const fs::path& dir = GameData::saveDirectory();
    // Adındaki nokta yuva adında olamaz: GameData::save bu dosyanın üstüne yazamaz.
    return dir.empty() ? fs::path{} : dir / "player.input.json";
}

void begin() {
    State& s = state();
    s.active = false;
    s.path = file();
    if (s.path.empty()) return;
    InputMap::setDefaults();
    std::string text;
    if (FileUtil::readFile(s.path, text) && !InputMap::applyOverrides(text))
        LOG_WARN("Tuş ayarları okunamadı (bozuk), oyunun tuşlarıyla başlanıyor: " << s.path.string());
    s.savedRevision = InputMap::revision();
    s.active = true;
}

void flush() {
    State& s = state();
    if (!s.active || InputMap::revision() == s.savedRevision) return;
    s.savedRevision = InputMap::revision();
    const std::string text = InputMap::overridesToJson();
    std::error_code ec;
    if (text.empty()) {
        fs::remove(s.path, ec);   // oyuncu varsayılanlara döndü
        return;
    }
    fs::create_directories(s.path.parent_path(), ec);
    std::string error;
    if (!FileUtil::writeFileAtomically(s.path, text, &error))
        LOG_ERROR("Tuş ayarları yazılamadı: " << s.path.string() << " (" << error << ")");
}

SessionScope beginSession() {
    begin();
    return SessionScope([] {
        flush();
        state().active = false;
    });
}

} // namespace PlayerInput
