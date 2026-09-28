#include "Scene/GameData.h"
#include <unordered_map>
#include <variant>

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
