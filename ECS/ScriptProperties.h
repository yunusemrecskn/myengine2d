#pragma once
#include <glm/glm.hpp>
#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  Script ayarları — Inspector'da düzenlenen script değişkenleri (Godot @export)
//
//  Script, ayarlarını properties() içinde bildirir; Inspector her biri için
//  uygun alanı (kaydırıcı, onay kutusu, renk, yazı) çizer. Nesneye özel değer
//  sahne dosyasına yazılır ve script başlarken (onCreate'ten önce) değişkene
//  konur. Kod değişmeden aynı script farklı nesnelerde farklı ayarla çalışır:
//
//      struct DusmanScript : Script {
//          float hiz = 120.f;
//          int   can = 3;
//          bool  ucar = false;
//          void properties(ScriptProperties& p) override {
//              p.add("hiz", hiz, 0.f, 600.f, "Yürüme hızı (px/sn)");
//              p.add("can", can, 1, 20);
//              p.add("ucar", ucar);
//          }
//      };
//
//  Oynarken Inspector değişkenlerin o anki değerini gösterir; değiştirilen
//  değer çalışan script'e hemen uygulanır (oyunu durdurmadan ayar yapılır).
// ══════════════════════════════════════════════════════════════════════════════

// Sahne dosyasındaki değer: türü script bildirene kadar bilinmez, bu yüzden
// JSON'un doğal türlerinden biri olarak saklanır ve uygulanırken çevrilir.
struct ScriptValue {
    enum class Kind { Bool, Number, String, Vec2, Vec4 };
    Kind        kind = Kind::Number;
    glm::vec4   number{ 0.f };   // Bool: x 0/1, Number: x, Vec2: xy, Vec4: xyzw
    std::string text;

    bool operator==(const ScriptValue& o) const {
        return kind == o.kind && number == o.number && text == o.text;
    }
    bool operator!=(const ScriptValue& o) const { return !(*this == o); }
};
using ScriptValueMap = std::map<std::string, ScriptValue>;

class ScriptProperties {
public:
    enum class Type { Bool, Int, Float, String, Vec2, Color };

    // Inspector'ın bir ayar için bildiği her şey.
    struct Info {
        std::string name;
        Type        type = Type::Float;
        ScriptValue value;            // Describe: varsayılan, Read: o anki değer
        float       min = 0.f, max = 0.f;   // ikisi eşitse sınır yok
        std::string tip;
    };

    // ── Script'in kullandığı arayüz ─────────────────────────────────────
    void add(const char* name, float& v, float min = 0.f, float max = 0.f, const char* tip = nullptr) {
        visit(name, Type::Float, &v, min, max, tip);
    }
    void add(const char* name, int& v, int min = 0, int max = 0, const char* tip = nullptr) {
        visit(name, Type::Int, &v, static_cast<float>(min), static_cast<float>(max), tip);
    }
    void add(const char* name, bool& v, const char* tip = nullptr) {
        visit(name, Type::Bool, &v, 0.f, 0.f, tip);
    }
    void add(const char* name, std::string& v, const char* tip = nullptr) {
        visit(name, Type::String, &v, 0.f, 0.f, tip);
    }
    void add(const char* name, glm::vec2& v, const char* tip = nullptr) {
        visit(name, Type::Vec2, &v, 0.f, 0.f, tip);
    }
    // RGBA renk (0..1): Inspector renk seçici gösterir.
    void color(const char* name, glm::vec4& v, const char* tip = nullptr) {
        visit(name, Type::Color, &v, 0.f, 0.f, tip);
    }

    // ── Motorun kullandığı kipler ───────────────────────────────────────
    // Describe: ayarların listesi (değer = script'teki varsayılan).
    static ScriptProperties describer(std::vector<Info>& out) {
        ScriptProperties p; p.m_mode = Mode::Describe; p.m_list = &out; return p;
    }
    // Read: çalışan script'in o anki değerleri.
    static ScriptProperties reader(std::vector<Info>& out) {
        ScriptProperties p; p.m_mode = Mode::Read; p.m_list = &out; return p;
    }
    // Apply: kayıtlı değerleri değişkenlere yazar (bilinmeyen ad yok sayılır).
    static ScriptProperties applier(const ScriptValueMap& values) {
        ScriptProperties p; p.m_mode = Mode::Apply; p.m_values = &values; return p;
    }

    static ScriptValue toValue(Type type, const void* field) {
        ScriptValue v;
        switch (type) {
        case Type::Bool:   v.kind = ScriptValue::Kind::Bool;   v.number.x = *static_cast<const bool*>(field) ? 1.f : 0.f; break;
        case Type::Int:    v.kind = ScriptValue::Kind::Number; v.number.x = static_cast<float>(*static_cast<const int*>(field)); break;
        case Type::Float:  v.kind = ScriptValue::Kind::Number; v.number.x = *static_cast<const float*>(field); break;
        case Type::String: v.kind = ScriptValue::Kind::String; v.text = *static_cast<const std::string*>(field); break;
        case Type::Vec2:   v.kind = ScriptValue::Kind::Vec2;   v.number = glm::vec4(*static_cast<const glm::vec2*>(field), 0.f, 0.f); break;
        case Type::Color:  v.kind = ScriptValue::Kind::Vec4;   v.number = *static_cast<const glm::vec4*>(field); break;
        }
        return v;
    }

    // Kayıtlı değeri bildirilen türe çevirir (tür uyuşmazsa dokunmaz).
    static bool fromValue(Type type, const ScriptValue& v, void* field, float min, float max) {
        const bool clampRange = max > min;
        switch (type) {
        case Type::Bool:
            if (v.kind != ScriptValue::Kind::Bool && v.kind != ScriptValue::Kind::Number) return false;
            *static_cast<bool*>(field) = v.number.x > 0.5f;
            return true;
        case Type::Int: {
            if (v.kind != ScriptValue::Kind::Number || !std::isfinite(v.number.x)) return false;
            float x = v.number.x;
            if (clampRange) x = std::clamp(x, min, max);
            x = std::clamp(x, -2147483520.f, 2147483520.f);   // int'e sığmayan değer taşmasın
            *static_cast<int*>(field) = static_cast<int>(std::lround(x));
            return true;
        }
        case Type::Float: {
            if (v.kind != ScriptValue::Kind::Number || !std::isfinite(v.number.x)) return false;
            *static_cast<float*>(field) = clampRange ? std::clamp(v.number.x, min, max) : v.number.x;
            return true;
        }
        case Type::String:
            if (v.kind != ScriptValue::Kind::String) return false;
            *static_cast<std::string*>(field) = v.text;
            return true;
        case Type::Vec2:
            if (v.kind != ScriptValue::Kind::Vec2) return false;
            *static_cast<glm::vec2*>(field) = glm::vec2(v.number);
            return true;
        case Type::Color:
            if (v.kind != ScriptValue::Kind::Vec4) return false;
            *static_cast<glm::vec4*>(field) = v.number;
            return true;
        }
        return false;
    }

private:
    enum class Mode { Describe, Read, Apply };

    void visit(const char* name, Type type, void* field, float min, float max, const char* tip) {
        if (!name || !*name) return;
        if (m_mode == Mode::Apply) {
            const auto it = m_values->find(name);
            if (it != m_values->end()) fromValue(type, it->second, field, min, max);
            return;
        }
        Info info;
        info.name = name;
        info.type = type;
        info.value = toValue(type, field);
        info.min = min;
        info.max = max;
        if (tip) info.tip = tip;
        m_list->push_back(std::move(info));
    }

    Mode m_mode = Mode::Describe;
    std::vector<Info>*    m_list = nullptr;
    const ScriptValueMap* m_values = nullptr;
};
