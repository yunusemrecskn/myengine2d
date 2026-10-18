#include "Platform/InputMap.h"
#include "Core/SessionScope.h"
#include <memory>
#include "Core/FileUtil.h"
#include "Core/VirtualFS.h"
#include "Core/Log.h"
#include "nlohmann/json.hpp"

#include <algorithm>

using json = nlohmann::json;

namespace {
// Eylem sırası kullanıcıya gösterilirken kararlı olsun diye ekleme sırasını
// da saklıyoruz (unordered_map tek başına rastgele sıra verirdi).
std::unordered_map<std::string, std::vector<InputMap::Binding>> g_actions;
std::vector<std::string> g_order;

std::vector<InputMap::Binding>& ensure(const std::string& action) {
    auto it = g_actions.find(action);
    if (it == g_actions.end()) {
        g_order.push_back(action);
        return g_actions[action];
    }
    return it->second;
}

const char* padButtonName(int button) {
    switch (button) {
    case SDL_CONTROLLER_BUTTON_A:             return "Pad A";
    case SDL_CONTROLLER_BUTTON_B:             return "Pad B";
    case SDL_CONTROLLER_BUTTON_X:             return "Pad X";
    case SDL_CONTROLLER_BUTTON_Y:             return "Pad Y";
    case SDL_CONTROLLER_BUTTON_BACK:          return "Pad Back";
    case SDL_CONTROLLER_BUTTON_START:         return "Pad Start";
    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:  return "Pad LB";
    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: return "Pad RB";
    case SDL_CONTROLLER_BUTTON_DPAD_UP:       return "Pad Yukarı";
    case SDL_CONTROLLER_BUTTON_DPAD_DOWN:     return "Pad Aşağı";
    case SDL_CONTROLLER_BUTTON_DPAD_LEFT:     return "Pad Sol";
    case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:    return "Pad Sağ";
    default:                                  return "Pad ?";
    }
}

const char* padAxisName(int axis) {
    switch (axis) {
    case SDL_CONTROLLER_AXIS_LEFTX:        return "Sol Çubuk X";
    case SDL_CONTROLLER_AXIS_LEFTY:        return "Sol Çubuk Y";
    case SDL_CONTROLLER_AXIS_RIGHTX:       return "Sağ Çubuk X";
    case SDL_CONTROLLER_AXIS_RIGHTY:       return "Sağ Çubuk Y";
    case SDL_CONTROLLER_AXIS_TRIGGERLEFT:  return "Sol Tetik";
    case SDL_CONTROLLER_AXIS_TRIGGERRIGHT: return "Sağ Tetik";
    default:                               return "Eksen ?";
    }
}

const char* kindKey(InputMap::Binding::Kind kind) {
    switch (kind) {
    case InputMap::Binding::Kind::Key:         return "key";
    case InputMap::Binding::Kind::MouseButton: return "mouse";
    case InputMap::Binding::Kind::PadButton:   return "pad";
    case InputMap::Binding::Kind::PadAxis:     return "axis";
    }
    return "key";
}

bool parseKind(const std::string& text, InputMap::Binding::Kind& out) {
    if (text == "key")   { out = InputMap::Binding::Kind::Key;         return true; }
    if (text == "mouse") { out = InputMap::Binding::Kind::MouseButton; return true; }
    if (text == "pad")   { out = InputMap::Binding::Kind::PadButton;   return true; }
    if (text == "axis")  { out = InputMap::Binding::Kind::PadAxis;     return true; }
    return false;
}

// Aynı kaynağı iki kez bağlamak sessiz bir hata kaynağıdır; ekleme öncesi bak.
bool alreadyBound(const std::vector<InputMap::Binding>& list,
                  const InputMap::Binding& candidate) {
    for (const InputMap::Binding& b : list)
        if (b.kind == candidate.kind && b.code == candidate.code &&
            (b.kind != InputMap::Binding::Kind::PadAxis ||
             b.axisDirection == candidate.axisDirection))
            return true;
    return false;
}

void addBinding(const std::string& action, const InputMap::Binding& binding) {
    std::vector<InputMap::Binding>& list = ensure(action);
    if (!alreadyBound(list, binding)) list.push_back(binding);
}
}  // namespace

namespace InputMap {

void addAction(const std::string& action) { ensure(action); }

void bindKey(const std::string& action, SDL_Keycode key) {
    Binding b; b.kind = Binding::Kind::Key; b.code = static_cast<int>(key);
    addBinding(action, b);
}

void bindMouseButton(const std::string& action, int button) {
    Binding b; b.kind = Binding::Kind::MouseButton; b.code = button;
    addBinding(action, b);
}

void bindPadButton(const std::string& action, int button) {
    Binding b; b.kind = Binding::Kind::PadButton; b.code = button;
    addBinding(action, b);
}

void bindPadAxis(const std::string& action, int axis, float direction,
                 float deadZone) {
    Binding b;
    b.kind = Binding::Kind::PadAxis;
    b.code = axis;
    b.axisDirection = direction >= 0.f ? 1.f : -1.f;
    b.deadZone = std::clamp(deadZone, 0.f, 0.95f);
    addBinding(action, b);
}

void clearAction(const std::string& action) {
    auto it = g_actions.find(action);
    if (it != g_actions.end()) it->second.clear();
}

void eraseAction(const std::string& action) {
    g_actions.erase(action);
    g_order.erase(std::remove(g_order.begin(), g_order.end(), action), g_order.end());
}

void clearAll() { g_actions.clear(); g_order.clear(); }

Snapshot snapshot() {
    Snapshot snap;
    snap.actions.reserve(g_order.size());
    for (const std::string& name : g_order) snap.actions.emplace_back(name, g_actions[name]);
    return snap;
}

void restore(const Snapshot& snap) {
    clearAll();
    for (const auto& [name, bindings] : snap.actions) ensure(name) = bindings;
}

SessionScope beginSession() {
    auto saved = std::make_shared<Snapshot>(snapshot());
    return SessionScope([saved] { restore(*saved); });
}

bool hasAction(const std::string& action) { return g_actions.count(action) != 0; }

std::vector<std::string> actionNames() { return g_order; }

const std::vector<Binding>* bindingsOf(const std::string& action) {
    auto it = g_actions.find(action);
    return it == g_actions.end() ? nullptr : &it->second;
}

std::string describe(const Binding& binding) {
    switch (binding.kind) {
    case Binding::Kind::Key: {
        const char* name = SDL_GetKeyName(static_cast<SDL_Keycode>(binding.code));
        return (name && *name) ? name : "Bilinmeyen tuş";
    }
    case Binding::Kind::MouseButton:
        switch (binding.code) {
        case SDL_BUTTON_LEFT:   return "Fare Sol";
        case SDL_BUTTON_RIGHT:  return "Fare Sağ";
        case SDL_BUTTON_MIDDLE: return "Fare Orta";
        default:                return "Fare " + std::to_string(binding.code);
        }
    case Binding::Kind::PadButton:
        return padButtonName(binding.code);
    case Binding::Kind::PadAxis:
        return std::string(padAxisName(binding.code)) +
               (binding.axisDirection >= 0.f ? " +" : " -");
    }
    return "?";
}

std::string describeAction(const std::string& action) {
    const std::vector<Binding>* list = bindingsOf(action);
    if (!list || list->empty()) return "(bağlı değil)";
    std::string out;
    for (const Binding& b : *list) {
        if (!out.empty()) out += ", ";
        out += describe(b);
    }
    return out;
}

void setupDefaults() {
    // Zaten tanımlı eylemler EZİLMEZ: kullanıcı kendi haritasını kurduysa
    // (ya da input.json yüklendiyse) burası hiçbir şeyi bozmaz.
    auto define = [](const std::string& name, auto&& binder) {
        if (hasAction(name)) return;
        addAction(name);
        binder(name);
    };

    // ── Arayüz gezinme ──────────────────────────────────────────────────
    define("ui_left", [](const std::string& a) {
        bindKey(a, SDLK_LEFT);  bindPadButton(a, SDL_CONTROLLER_BUTTON_DPAD_LEFT);
        bindPadAxis(a, SDL_CONTROLLER_AXIS_LEFTX, -1.f);
    });
    define("ui_right", [](const std::string& a) {
        bindKey(a, SDLK_RIGHT); bindPadButton(a, SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
        bindPadAxis(a, SDL_CONTROLLER_AXIS_LEFTX, 1.f);
    });
    define("ui_up", [](const std::string& a) {
        bindKey(a, SDLK_UP);    bindPadButton(a, SDL_CONTROLLER_BUTTON_DPAD_UP);
        bindPadAxis(a, SDL_CONTROLLER_AXIS_LEFTY, -1.f);
    });
    define("ui_down", [](const std::string& a) {
        bindKey(a, SDLK_DOWN);  bindPadButton(a, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
        bindPadAxis(a, SDL_CONTROLLER_AXIS_LEFTY, 1.f);
    });
    define("ui_accept", [](const std::string& a) {
        bindKey(a, SDLK_RETURN); bindKey(a, SDLK_SPACE);
        bindPadButton(a, SDL_CONTROLLER_BUTTON_A);
    });
    define("ui_cancel", [](const std::string& a) {
        bindKey(a, SDLK_ESCAPE); bindPadButton(a, SDL_CONTROLLER_BUTTON_B);
    });

    // ── Oyun ────────────────────────────────────────────────────────────
    define("move_left", [](const std::string& a) {
        bindKey(a, SDLK_a); bindKey(a, SDLK_LEFT);
        bindPadButton(a, SDL_CONTROLLER_BUTTON_DPAD_LEFT);
        bindPadAxis(a, SDL_CONTROLLER_AXIS_LEFTX, -1.f);
    });
    define("move_right", [](const std::string& a) {
        bindKey(a, SDLK_d); bindKey(a, SDLK_RIGHT);
        bindPadButton(a, SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
        bindPadAxis(a, SDL_CONTROLLER_AXIS_LEFTX, 1.f);
    });
    define("move_up", [](const std::string& a) {
        bindKey(a, SDLK_w); bindKey(a, SDLK_UP);
        bindPadAxis(a, SDL_CONTROLLER_AXIS_LEFTY, -1.f);
    });
    define("move_down", [](const std::string& a) {
        bindKey(a, SDLK_s); bindKey(a, SDLK_DOWN);
        bindPadAxis(a, SDL_CONTROLLER_AXIS_LEFTY, 1.f);
    });
    // W yalnız move_up'tadır: yukarı nişan alan ya da tırmanan oyunda W'ye
    // basmak zıplatmasın (C0-12). Zıplamayı W'ye de isteyen oyun input.json'da
    // ya da Ayarlar > Girdi'de ekler.
    define("jump", [](const std::string& a) {
        bindKey(a, SDLK_SPACE);
        bindPadButton(a, SDL_CONTROLLER_BUTTON_A);
    });
    define("fire", [](const std::string& a) {
        bindKey(a, SDLK_j); bindMouseButton(a, SDL_BUTTON_LEFT);
        bindPadAxis(a, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 1.f, 0.5f);
    });
    define("pause", [](const std::string& a) {
        bindKey(a, SDLK_ESCAPE); bindPadButton(a, SDL_CONTROLLER_BUTTON_START);
    });
}

bool save(const std::string& path) {
    json out = json::object();
    json actions = json::object();
    for (const std::string& name : g_order) {
        auto it = g_actions.find(name);
        if (it == g_actions.end()) continue;
        json list = json::array();
        for (const Binding& b : it->second) {
            json entry;
            entry["type"] = kindKey(b.kind);
            entry["code"] = b.code;
            if (b.kind == Binding::Kind::Key)
                entry["name"] = SDL_GetKeyName(static_cast<SDL_Keycode>(b.code));
            if (b.kind == Binding::Kind::PadAxis) {
                entry["direction"] = b.axisDirection;
                entry["deadZone"]  = b.deadZone;
            }
            list.push_back(entry);
        }
        actions[name] = list;
    }
    out["version"] = 1;
    out["actions"] = actions;

    std::string error;
    if (!FileUtil::writeFileAtomically(std::filesystem::u8path(path), out.dump(2, ' ', false, json::error_handler_t::replace) + "\n", &error)) {
        LOG_ERROR("Girdi haritası yazılamadı: " << path << " (" << error << ")");
        return false;
    }
    LOG_INFO("Girdi haritası kaydedildi: " << path);
    return true;
}

bool load(const std::string& path) {
    std::string text;
    if (!VirtualFS::readFile(path, text)) return false;   // dosya yoksa varsayılanlarda kal

    // Önce ayrı bir listeye okunur: dosya bozuksa mevcut harita yerinde kalır.
    std::vector<std::pair<std::string, std::vector<Binding>>> parsed;
    try {
        const json in = json::parse(text);
        if (!in.is_object() || !in.contains("actions") || !in["actions"].is_object()) {
            LOG_ERROR("Girdi haritası biçimi geçersiz: " << path);
            return false;
        }
        for (const auto& [name, list] : in["actions"].items()) {
            parsed.push_back({ name, {} });
            if (!list.is_array()) continue;
            for (const json& entry : list) {
                if (!entry.is_object()) continue;
                const auto num = [&](const char* field, double fallback) {
                    const auto it = entry.find(field);
                    return it != entry.end() && it->is_number() ? it->get<double>() : fallback;
                };
                const auto type = entry.find("type");
                Binding b;
                if (!parseKind(type != entry.end() && type->is_string() ? type->get<std::string>()
                                                                          : std::string("key"),
                               b.kind))
                    continue;
                b.code = static_cast<int>(num("code", 0.0));
                b.axisDirection = num("direction", 1.0) >= 0.0 ? 1.f : -1.f;
                b.deadZone = std::clamp(static_cast<float>(num("deadZone", 0.35)), 0.f, 0.95f);
                if (!alreadyBound(parsed.back().second, b)) parsed.back().second.push_back(b);
            }
        }
    } catch (const std::exception& ex) {
        LOG_ERROR("Girdi haritası okunamadı (" << path << "): " << ex.what());
        return false;
    }

    clearAll();
    for (auto& [name, bindings] : parsed) {
        addAction(name);
        for (const Binding& b : bindings) addBinding(name, b);
    }
    LOG_INFO("Girdi haritası yüklendi: " << path
             << " (" << g_order.size() << " eylem)");
    return true;
}

}  // namespace InputMap
