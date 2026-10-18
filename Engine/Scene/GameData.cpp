#include "Scene/GameData.h"
#include "Core/SessionScope.h"
#include "Core/FileUtil.h"
#include "Core/Log.h"
#include "nlohmann/json.hpp"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <unordered_map>
#include <variant>

namespace fs = std::filesystem;

namespace {
using Value = std::variant<int, float, bool, std::string>;

std::unordered_map<std::string, Value>& store() {
    static std::unordered_map<std::string, Value> values;
    return values;
}

const Value* find(const std::string& key) {
    const auto it = store().find(key);
    return it == store().end() ? nullptr : &it->second;
}
} // namespace

void GameData::setInt(const std::string& key, int value) { store()[key] = value; }

int GameData::getInt(const std::string& key, int fallback) {
    const Value* v = find(key);
    if (!v) return fallback;
    if (const int* i = std::get_if<int>(v)) return *i;
    if (const float* f = std::get_if<float>(v)) return static_cast<int>(*f);
    if (const bool* b = std::get_if<bool>(v)) return *b ? 1 : 0;
    return fallback;
}

int GameData::addInt(const std::string& key, int delta) {
    const int next = getInt(key, 0) + delta;
    setInt(key, next);
    return next;
}

void GameData::setFloat(const std::string& key, float value) { store()[key] = value; }

float GameData::getFloat(const std::string& key, float fallback) {
    const Value* v = find(key);
    if (!v) return fallback;
    if (const float* f = std::get_if<float>(v)) return *f;
    if (const int* i = std::get_if<int>(v)) return static_cast<float>(*i);
    return fallback;
}

void GameData::setBool(const std::string& key, bool value) { store()[key] = value; }

bool GameData::getBool(const std::string& key, bool fallback) {
    const Value* v = find(key);
    if (!v) return fallback;
    if (const bool* b = std::get_if<bool>(v)) return *b;
    if (const int* i = std::get_if<int>(v)) return *i != 0;
    return fallback;
}

void GameData::setString(const std::string& key, const std::string& value) {
    store()[key] = value;
}

std::string GameData::getString(const std::string& key, const std::string& fallback) {
    const Value* v = find(key);
    if (const std::string* s = v ? std::get_if<std::string>(v) : nullptr) return *s;
    return fallback;
}

bool GameData::has(const std::string& key) { return find(key) != nullptr; }
void GameData::erase(const std::string& key) { store().erase(key); }
void GameData::clear() { store().clear(); }

std::vector<std::string> GameData::keys() {
    std::vector<std::string> out;
    out.reserve(store().size());
    for (const auto& [key, value] : store()) out.push_back(key);
    std::sort(out.begin(), out.end());
    return out;
}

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
        std::unordered_map<std::string, Value> values;
        fs::path dir;
    };
    auto saved = std::make_shared<Saved>(Saved{ std::move(store()), saveDir() });
    store().clear();
    if (!saveDirectory.empty()) saveDir() = saveDirectory;
    return SessionScope([saved] {
        store() = std::move(saved->values);
        saveDir() = std::move(saved->dir);
    });
}

bool GameData::save(const std::string& slot) {
    const fs::path path = slotPath(slot);
    if (path.empty()) {
        LOG_ERROR("Kayıt klasörü ayarlı değil; oyun kaydedilemedi.");
        return false;
    }
    nlohmann::json values = nlohmann::json::object();
    for (const auto& [key, value] : store()) {
        if (const int* i = std::get_if<int>(&value)) values[key] = { { "i", *i } };
        else if (const float* f = std::get_if<float>(&value)) values[key] = { { "f", *f } };
        else if (const bool* b = std::get_if<bool>(&value)) values[key] = { { "b", *b } };
        else values[key] = { { "s", std::get<std::string>(value) } };
    }
    const long long now = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    const nlohmann::json doc = { { "format", 1 }, { "savedAt", now }, { "values", values } };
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
    std::unordered_map<std::string, Value> loaded;
    for (const auto& [key, entry] : doc["values"].items()) {
        if (!entry.is_object() || entry.size() != 1) continue;
        const auto it = entry.begin();          // tek alan: tür etiketi → değer
        const std::string& type = it.key();
        const nlohmann::json& v = it.value();
        if (type == "i" && v.is_number_integer()) loaded[key] = v.get<int>();
        else if (type == "f" && v.is_number()) loaded[key] = v.get<float>();
        else if (type == "b" && v.is_boolean()) loaded[key] = v.get<bool>();
        else if (type == "s" && v.is_string()) loaded[key] = v.get<std::string>();
    }
    store() = std::move(loaded);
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

long long GameData::saveTime(const std::string& slot) {
    nlohmann::json doc;
    if (!readSave(slot, doc)) return 0;
    const auto it = doc.find("savedAt");
    return it != doc.end() && it->is_number_integer() ? it->get<long long>() : 0LL;
}
