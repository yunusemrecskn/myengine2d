#pragma once
#include "nlohmann/json.hpp"
#include <cmath>
#include <limits>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  ValueStore — GameData ve Settings'in ortak anahtar-değer deposu (motor içi)
//
//  Dosya biçimi: {"coins":{"i":5},"hiz":{"f":1.5},"kazandi":{"b":true},
//  "ad":{"s":"Ece"}} — tür etiketi int/float ayrımını korur. Okunurken türü
//  tanınmayan girdiler atlanır. Okuyucu tür dönüşümü yapar (int ↔ float, bool).
// ══════════════════════════════════════════════════════════════════════════════
struct ValueStore {
    using Value = std::variant<int, float, bool, std::string>;
    std::unordered_map<std::string, Value> values;

    const Value* find(const std::string& key) const {
        const auto it = values.find(key);
        return it == values.end() ? nullptr : &it->second;
    }
    int getInt(const std::string& key, int fallback) const {
        const Value* v = find(key);
        if (!v) return fallback;
        if (const int* i = std::get_if<int>(v)) return *i;
        if (const float* f = std::get_if<float>(v)) {
            const double value = *f;
            if (!std::isfinite(value) || value < std::numeric_limits<int>::min() ||
                value > std::numeric_limits<int>::max()) return fallback;
            return static_cast<int>(value);
        }
        if (const bool* b = std::get_if<bool>(v)) return *b ? 1 : 0;
        return fallback;
    }
    float getFloat(const std::string& key, float fallback) const {
        const Value* v = find(key);
        if (!v) return fallback;
        if (const float* f = std::get_if<float>(v)) return *f;
        if (const int* i = std::get_if<int>(v)) return static_cast<float>(*i);
        return fallback;
    }
    bool getBool(const std::string& key, bool fallback) const {
        const Value* v = find(key);
        if (!v) return fallback;
        if (const bool* b = std::get_if<bool>(v)) return *b;
        if (const int* i = std::get_if<int>(v)) return *i != 0;
        return fallback;
    }
    std::string getString(const std::string& key, const std::string& fallback) const {
        const Value* v = find(key);
        if (const std::string* s = v ? std::get_if<std::string>(v) : nullptr) return *s;
        return fallback;
    }
    std::vector<std::string> keys() const;

    nlohmann::json toJson() const;
    // Tanınmayan girdiler atlanır; values nesne değilse depo boş döner.
    static ValueStore fromJson(const nlohmann::json& values);
};
