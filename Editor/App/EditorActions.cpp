#include "Editor/App/EditorActions.h"
#include "nlohmann/json.hpp"
#include <algorithm>

EditorAction& EditorActions::add(EditorAction action) {
    for (EditorAction& existing : m_actions)
        if (existing.id == action.id) return existing = std::move(action);
    m_actions.push_back(std::move(action));
    return m_actions.back();
}

const EditorAction* EditorActions::find(const std::string& id) const {
    for (const EditorAction& action : m_actions)
        if (action.id == id) return &action;
    return nullptr;
}

bool EditorActions::enabled(const EditorAction& action) const {
    return action.run && (!action.enabled || action.enabled());
}

bool EditorActions::enabled(const std::string& id) const {
    const EditorAction* action = find(id);
    return action && enabled(*action);
}

bool EditorActions::run(const std::string& id) {
    const EditorAction* action = find(id);
    if (!action || !enabled(*action)) return false;
    // Kopya: eylem kaydı değiştirebilir (ör. proje değişince yeniden kurulum).
    const std::function<void()> body = action->run;
    body();
    return true;
}

void EditorActions::handleShortcuts() {
    if (m_capturing) return;
    const ImGuiIO& io = ImGui::GetIO();
    const bool primary = io.KeyCtrl || io.KeySuper;
    std::vector<std::string> fired;
    for (const EditorAction& action : m_actions) {
        for (const Shortcut& s : action.shortcuts) {
            if (s.key == ImGuiKey_None || s.engineInput) continue;
            if (s.primary != primary || s.shift != io.KeyShift || io.KeyAlt) continue;
            if (!s.whileTyping && io.WantTextInput) continue;
            if (!ImGui::IsKeyPressed(s.key, false)) continue;
            if (enabled(action)) fired.push_back(action.id);
            break;
        }
    }
    // Döngüden sonra: eylem kaydı değiştirirse yineleyici geçersizleşmesin.
    for (const std::string& id : fired) run(id);
}

bool EditorActions::menuItem(const std::string& id, bool selected) {
    const EditorAction* action = find(id);
    if (!action) return false;
    const std::string keys = shortcutText(id);
    if (!ImGui::MenuItem(action->label().c_str(), keys.empty() ? nullptr : keys.c_str(),
                         selected, enabled(*action)))
        return false;
    return run(id);
}

std::string EditorActions::formatShortcut(const Shortcut& s) {
    if (s.key == ImGuiKey_None) return {};
    std::string text;
    if (s.primary) text += "Ctrl/⌘+";
    if (s.shift) text += "Shift+";
    switch (s.key) {
    case ImGuiKey_Delete:    text += "Del"; break;
    case ImGuiKey_Backspace: text += "⌫"; break;
    case ImGuiKey_Comma:     text += ","; break;
    default:                 text += ImGui::GetKeyName(s.key); break;
    }
    return text;
}

std::string EditorActions::shortcutText(const std::string& id) const {
    const EditorAction* action = find(id);
    return action && !action->shortcuts.empty() ? formatShortcut(action->shortcuts.front()) : std::string();
}

// ── Kısayol düzenleyici (C2.10) ─────────────────────────────────────────────
namespace {

ImGuiKey keyByName(const std::string& name) {
    for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_NamedKey_END; ++k)
        if (name == ImGui::GetKeyName(static_cast<ImGuiKey>(k))) return static_cast<ImGuiKey>(k);
    return ImGuiKey_None;
}

EditorAction* findMutable(std::vector<EditorAction>& actions, const std::string& id) {
    for (EditorAction& action : actions)
        if (action.id == id) return &action;
    return nullptr;
}

bool sameList(const std::vector<Shortcut>& a, const std::vector<Shortcut>& b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (!a[i].sameKeys(b[i])) return false;
    return true;
}

} // namespace

void EditorActions::captureDefaults() {
    for (EditorAction& action : m_actions) action.defaults = action.shortcuts;
}

bool EditorActions::editable(const EditorAction& action) {
    return std::none_of(action.defaults.begin(), action.defaults.end(), [](const Shortcut& s) { return s.engineInput; });
}

std::string EditorActions::setShortcut(const std::string& id, Shortcut shortcut) {
    EditorAction* target = findMutable(m_actions, id);
    if (!target || !editable(*target) || shortcut.key == ImGuiKey_None) return {};
    // Davranış (yazarken de çalışır mı) eylemin kendi varsayılanından gelir.
    const Shortcut base = !target->defaults.empty() ? target->defaults.front() : Shortcut{};
    shortcut.whileTyping = base.whileTyping;
    shortcut.engineInput = false;
    std::string taken;
    for (EditorAction& other : m_actions) {
        if (&other == target) continue;
        const auto before = other.shortcuts.size();
        other.shortcuts.erase(std::remove_if(other.shortcuts.begin(), other.shortcuts.end(),
                                             [&](const Shortcut& s) { return s.sameKeys(shortcut) && !s.engineInput; }),
                              other.shortcuts.end());
        if (other.shortcuts.size() != before) taken = other.id;
    }
    target->shortcuts = { shortcut };
    return taken;
}

void EditorActions::clearShortcuts(const std::string& id) {
    if (EditorAction* action = findMutable(m_actions, id); action && editable(*action)) action->shortcuts.clear();
}

void EditorActions::resetShortcuts(const std::string& id) {
    if (EditorAction* action = findMutable(m_actions, id)) action->shortcuts = action->defaults;
}

bool EditorActions::isDefault(const EditorAction& action) const { return sameList(action.shortcuts, action.defaults); }

std::string EditorActions::overridesToJson() const {
    nlohmann::json out = nlohmann::json::object();
    for (const EditorAction& action : m_actions) {
        if (isDefault(action) || !editable(action)) continue;
        nlohmann::json list = nlohmann::json::array();
        for (const Shortcut& s : action.shortcuts)
            list.push_back({ { "key", ImGui::GetKeyName(s.key) }, { "primary", s.primary }, { "shift", s.shift } });
        out[action.id] = std::move(list);
    }
    return out.dump(2);
}

int EditorActions::applyOverrides(const std::string& text) {
    const nlohmann::json data = nlohmann::json::parse(text, nullptr, false);
    if (!data.is_object()) return 0;
    int applied = 0;
    for (auto it = data.begin(); it != data.end(); ++it) {
        EditorAction* action = findMutable(m_actions, it.key());
        if (!action || !editable(*action) || !it.value().is_array()) continue;
        std::vector<Shortcut> list;
        for (const nlohmann::json& entry : it.value()) {
            if (!entry.is_object()) continue;
            const ImGuiKey key = keyByName(entry.value("key", std::string()));
            if (key == ImGuiKey_None) continue;
            Shortcut s(key, entry.value("primary", false), entry.value("shift", false));
            s.whileTyping = !action->defaults.empty() && action->defaults.front().whileTyping;
            list.push_back(s);
        }
        action->shortcuts = std::move(list);
        ++applied;
    }
    return applied;
}
