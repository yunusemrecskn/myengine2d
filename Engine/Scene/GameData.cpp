#include "Scene/GameData.h"
#include "Scene/ValueStore.h"
#include "Core/SessionScope.h"
#include "Core/FileUtil.h"
#include "Core/Log.h"
#include "nlohmann/json.hpp"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <variant>

namespace fs = std::filesystem;

namespace {
ValueStore& store() {
    static ValueStore values;
    return values;
}
struct SaveMeta {
    int version = 0;          // oyunun kayıt sürümü (setVersion)
    int loadedVersion = 0;    // son yüklenen kaydınki
    std::uint64_t generation = 1;
    std::vector<void (*)()> beforeSave;
};
SaveMeta& meta() {
    static SaveMeta m;
    return m;
}
} // namespace

std::vector<std::string> ValueStore::keys() const {
    std::vector<std::string> out;
    out.reserve(values.size());
    for (const auto& [key, value] : values) out.push_back(key);
    std::sort(out.begin(), out.end());
    return out;
}

nlohmann::json ValueStore::toJson() const {
    nlohmann::json out = nlohmann::json::object();
    for (const auto& [key, value] : values) {
        if (const int* i = std::get_if<int>(&value)) out[key] = { { "i", *i } };
        else if (const float* f = std::get_if<float>(&value)) out[key] = { { "f", *f } };
        else if (const bool* b = std::get_if<bool>(&value)) out[key] = { { "b", *b } };
        else out[key] = { { "s", std::get<std::string>(value) } };
    }
    return out;
}

ValueStore ValueStore::fromJson(const nlohmann::json& in) {
    ValueStore out;
    if (!in.is_object()) return out;
    for (auto entry = in.begin(); entry != in.end(); ++entry) {
        if (!entry->is_object() || entry->size() != 1) continue;
        const auto it = entry->begin();          // tek alan: tür etiketi → değer
        const std::string& type = it.key();
        const nlohmann::json& v = it.value();
        if (type == "i" && v.is_number_integer()) {
            if (v.is_number_unsigned()) {
                if (v.get<std::uint64_t>() <= static_cast<std::uint64_t>(std::numeric_limits<int>::max()))
                    out.values[entry.key()] = v.get<int>();
            } else if (const auto value = v.get<std::int64_t>();
                       value >= std::numeric_limits<int>::min() && value <= std::numeric_limits<int>::max())
                out.values[entry.key()] = static_cast<int>(value);
        }
        else if (type == "f" && v.is_number()) {
            const double value = v.get<double>();
            if (std::isfinite(value) && std::abs(value) <= std::numeric_limits<float>::max())
                out.values[entry.key()] = static_cast<float>(value);
        }
        else if (type == "b" && v.is_boolean()) out.values[entry.key()] = v.get<bool>();
        else if (type == "s" && v.is_string()) out.values[entry.key()] = v.get<std::string>();
    }
    return out;
}

void GameData::setInt(const std::string& key, int value) { store().values[key] = value; }
int GameData::getInt(const std::string& key, int fallback) { return store().getInt(key, fallback); }

int GameData::addInt(const std::string& key, int delta) {
    const auto sum = static_cast<std::int64_t>(getInt(key, 0)) + delta;
    const int next = static_cast<int>(std::clamp(sum,
        static_cast<std::int64_t>(std::numeric_limits<int>::min()),
        static_cast<std::int64_t>(std::numeric_limits<int>::max())));
    setInt(key, next);
    return next;
}

void GameData::setFloat(const std::string& key, float value) { store().values[key] = value; }
float GameData::getFloat(const std::string& key, float fallback) { return store().getFloat(key, fallback); }
void GameData::setBool(const std::string& key, bool value) { store().values[key] = value; }
bool GameData::getBool(const std::string& key, bool fallback) { return store().getBool(key, fallback); }
void GameData::setString(const std::string& key, const std::string& value) { store().values[key] = value; }
std::string GameData::getString(const std::string& key, const std::string& fallback) {
    return store().getString(key, fallback);
}

bool GameData::has(const std::string& key) { return store().find(key) != nullptr; }
void GameData::erase(const std::string& key) { store().values.erase(key); }
void GameData::clear() {
    store().values.clear();
    ++meta().generation;
}
std::vector<std::string> GameData::keys() { return store().keys(); }

// ════════════════════════════════════════════════════════════════════════════
//  Kayıt / yükleme
//  Biçim: {"format":1,"savedAt":<unix>,"values":{"coins":{"i":5},"hiz":{"f":1.5},
//          "kazandi":{"b":true},"ad":{"s":"Ece"}}} — tür etiketi int/float ayrımını korur.
// ════════════════════════════════════════════════════════════════════════════
namespace {

fs::path& saveDir() {
    static fs::path dir;
    return dir;
}

std::string slotFile(const std::string& slot) {
    std::string name;
    for (unsigned char c : slot)
        name += (std::isalnum(c) || c == '-' || c == '_') ? static_cast<char>(c) : '_';
    if (name.empty()) name = "kayit";
    return name + ".json";
}

fs::path slotPath(const std::string& slot) {
    return saveDir().empty() ? fs::path{} : saveDir() / slotFile(slot);
}

bool readSave(const std::string& slot, nlohmann::json& out) {
    const fs::path path = slotPath(slot);
    std::string text;
    if (path.empty() || !FileUtil::readFile(path, text)) return false;
    try {
        out = nlohmann::json::parse(text);
        return out.is_object() && out.value("format", 0) >= 1 && out.contains("values") &&
               out["values"].is_object();
    } catch (...) {
        LOG_WARN("Kayıt okunamadı (bozuk): " << path.string());
        return false;
    }
}

} // namespace

void GameData::setSaveDirectory(const fs::path& dir) { saveDir() = dir; }
const fs::path& GameData::saveDirectory() { return saveDir(); }

SessionScope GameData::beginSession(const fs::path& saveDirectory) {
    struct Saved {
        ValueStore values;
        fs::path dir;
    };
    struct SavedMeta { int version, loadedVersion; };
    auto saved = std::make_shared<Saved>(Saved{ std::move(store()), saveDir() });
    auto savedMeta = std::make_shared<SavedMeta>(SavedMeta{ meta().version, meta().loadedVersion });
    store().values.clear();
    ++meta().generation;
    meta().version = meta().loadedVersion = 0;
    if (!saveDirectory.empty()) saveDir() = saveDirectory;
    return SessionScope([saved, savedMeta] {
        store() = std::move(saved->values);
        saveDir() = std::move(saved->dir);
        meta().version = savedMeta->version;
        meta().loadedVersion = savedMeta->loadedVersion;
        ++meta().generation;
    });
}

bool GameData::save(const std::string& slot) {
    const fs::path path = slotPath(slot);
    if (path.empty()) {
        LOG_ERROR("Kayıt klasörü ayarlı değil; oyun kaydedilemedi.");
        return false;
    }
    for (void (*hook)() : meta().beforeSave) hook();   // canlı sahnelerin kalıcı nesneleri
    const nlohmann::json values = store().toJson();
    const long long now = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    nlohmann::json doc = { { "format", 1 }, { "savedAt", now }, { "values", values } };
    if (meta().version != 0) doc["version"] = meta().version;
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    if (!FileUtil::writeFileAtomically(path, doc.dump(2, ' ', false, nlohmann::json::error_handler_t::replace))) {
        LOG_ERROR("Oyun kaydedilemedi: " << path.string());
        return false;
    }
    return true;
}

bool GameData::load(const std::string& slot) {
    nlohmann::json doc;
    if (!readSave(slot, doc)) return false;
    store() = ValueStore::fromJson(doc["values"]);
    const auto v = doc.find("version");
    meta().loadedVersion = v != doc.end() && v->is_number_integer() ? v->get<int>() : 0;
    ++meta().generation;
    return true;
}

bool GameData::saveExists(const std::string& slot) {
    nlohmann::json doc;
    return readSave(slot, doc);
}

bool GameData::deleteSave(const std::string& slot) {
    const fs::path path = slotPath(slot);
    std::error_code ec;
    return !path.empty() && fs::remove(path, ec);
}

std::vector<std::string> GameData::saveSlots() {
    std::vector<std::string> out;
    std::error_code ec;
    if (saveDir().empty() || !fs::is_directory(saveDir(), ec)) return out;
    for (fs::directory_iterator it(saveDir(), ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code fileEc;
        if (!it->is_regular_file(fileEc) || it->path().extension() != ".json") continue;
        const std::string slot = it->path().stem().u8string();
        if (saveExists(slot)) out.push_back(slot);
    }
    std::sort(out.begin(), out.end());
    return out;
}

void GameData::setVersion(int version) { meta().version = version; }
int GameData::version() { return meta().version; }
int GameData::loadedVersion() { return meta().loadedVersion; }

int GameData::saveVersion(const std::string& slot) {
    nlohmann::json doc;
    if (!readSave(slot, doc)) return -1;
    const auto v = doc.find("version");
    return v != doc.end() && v->is_number_integer() ? v->get<int>() : 0;
}

void GameData::addBeforeSave(void (*hook)()) {
    auto& hooks = meta().beforeSave;
    if (std::find(hooks.begin(), hooks.end(), hook) == hooks.end()) hooks.push_back(hook);
}

std::uint64_t GameData::generation() { return meta().generation; }

long long GameData::saveTime(const std::string& slot) {
    nlohmann::json doc;
    if (!readSave(slot, doc)) return 0;
    const auto it = doc.find("savedAt");
    return it != doc.end() && it->is_number_integer() ? it->get<long long>() : 0LL;
}
