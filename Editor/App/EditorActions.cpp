#include "Editor/App/EditorActions.h"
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
