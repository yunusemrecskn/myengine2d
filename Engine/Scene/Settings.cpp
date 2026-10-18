#include "Scene/Settings.h"
#include "Scene/GameData.h"
#include "Scene/ValueStore.h"
#include "Core/FileUtil.h"
#include "Core/Log.h"

namespace fs = std::filesystem;

namespace {

struct State {
    ValueStore store;
    fs::path   loadedFrom;   // okunduğu (ve yazılacağı) dosya
    bool       loaded = false;
    bool       dirty = false;
};

State& state() {
    static State s;
    return s;
}

void write(State& s) {
    if (!s.dirty) return;
    s.dirty = false;
    if (s.loadedFrom.empty()) return;
    std::error_code ec;
    fs::create_directories(s.loadedFrom.parent_path(), ec);
    const nlohmann::json doc = { { "format", 1 }, { "values", s.store.toJson() } };
    if (!FileUtil::writeFileAtomically(s.loadedFrom, doc.dump(2, ' ', false, nlohmann::json::error_handler_t::replace)))
        LOG_ERROR("Ayarlar yazılamadı: " << s.loadedFrom.string());
}

// Kayıt klasörü değiştiyse (oyun oturumu, başka proje) önce eski dosyaya
// yazılır, sonra yenisi okunur.
State& current() {
    State& s = state();
    const fs::path path = Settings::file();
    if (s.loaded && path == s.loadedFrom) return s;
    write(s);
    s.store = {};
    s.loadedFrom = path;
    s.loaded = true;
    std::string text;
    if (!path.empty() && FileUtil::readFile(path, text)) {
        try {
            const nlohmann::json doc = nlohmann::json::parse(text);
            if (doc.is_object() && doc.contains("values")) s.store = ValueStore::fromJson(doc["values"]);
        } catch (...) {
            LOG_WARN("Ayar dosyası okunamadı (bozuk), varsayılanlarla başlanıyor: " << path.string());
        }
    }
    return s;
}

template <typename T> void set(const std::string& key, const T& value) {
    State& s = current();
    const auto it = s.store.values.find(key);
    if (it != s.store.values.end() && it->second == ValueStore::Value(value)) return;
    s.store.values[key] = value;
    s.dirty = true;
}

} // namespace

fs::path Settings::file() {
    const fs::path& dir = GameData::saveDirectory();
    // Adındaki nokta yuva adında olamaz ('_' olur): GameData::save hiçbir
    // yuva adıyla bu dosyanın üstüne yazamaz, saveSlots onu yuva saymaz.
    return dir.empty() ? fs::path{} : dir / "player.settings.json";
}

void Settings::setInt(const std::string& key, int value) { set(key, value); }
int Settings::getInt(const std::string& key, int fallback) { return current().store.getInt(key, fallback); }
void Settings::setFloat(const std::string& key, float value) { set(key, value); }
float Settings::getFloat(const std::string& key, float fallback) { return current().store.getFloat(key, fallback); }
void Settings::setBool(const std::string& key, bool value) { set(key, value); }
bool Settings::getBool(const std::string& key, bool fallback) { return current().store.getBool(key, fallback); }
void Settings::setString(const std::string& key, const std::string& value) { set(key, value); }
std::string Settings::getString(const std::string& key, const std::string& fallback) {
    return current().store.getString(key, fallback);
}

bool Settings::has(const std::string& key) { return current().store.find(key) != nullptr; }

void Settings::erase(const std::string& key) {
    State& s = current();
    if (s.store.values.erase(key)) s.dirty = true;
}

std::vector<std::string> Settings::keys() { return current().store.keys(); }

void Settings::flush() { write(state()); }
