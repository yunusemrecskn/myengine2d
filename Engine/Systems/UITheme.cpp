#include "Systems/UITheme.h"
#include "Scene/Hierarchy.h"
#include "Core/VirtualFS.h"
#include "Core/Log.h"
#include "nlohmann/json.hpp"
#include <chrono>
#include <filesystem>
#include <unordered_map>

namespace UIThemes {

namespace {

using json = nlohmann::json;
namespace fs = std::filesystem;

struct Cached {
    UITheme theme;
    bool ok = false;
    fs::file_time_type stamp{};
    std::chrono::steady_clock::time_point checked{};   // dosya en son ne zaman denetlendi
};
std::unordered_map<std::string, Cached>& cache() {
    static std::unordered_map<std::string, Cached> c;
    return c;
}

glm::vec4 color(const json& j, const char* key, const glm::vec4& fallback, bool* found = nullptr) {
    const auto it = j.find(key);
    if (it == j.end() || !it->is_array() || it->size() < 3) return fallback;
    glm::vec4 c = fallback;
    for (std::size_t i = 0; i < 4 && i < it->size(); ++i)
        if ((*it)[i].is_number()) c[static_cast<int>(i)] = (*it)[i].get<float>();
    if (it->size() == 3) c.a = 1.f;
    if (found) *found = true;
    return c;
}

json colorJson(const glm::vec4& c) { return json::array({ c.r, c.g, c.b, c.a }); }

UIStyle style(const json& j, const UIStyle& fallback) {
    UIStyle s = fallback;
    if (!j.is_object()) return s;
    s.color = color(j, "color", s.color);
    s.borderColor = color(j, "borderColor", s.borderColor);
    s.borderWidth = j.value("borderWidth", s.borderWidth);
    s.cornerRadius = j.value("cornerRadius", s.cornerRadius);
    s.texturePath = j.value("texture", s.texturePath);
    s.slice = color(j, "slice", s.slice);
    return s;
}

json styleJson(const UIStyle& s) {
    json j{ { "color", colorJson(s.color) }, { "borderColor", colorJson(s.borderColor) },
            { "borderWidth", s.borderWidth }, { "cornerRadius", s.cornerRadius } };
    if (!s.texturePath.empty()) {
        j["texture"] = s.texturePath;
        j["slice"] = colorJson(s.slice);
    }
    return j;
}

} // namespace

bool parse(const std::string& text, UITheme& t) {
    t = UITheme{};
    json j;
    try {
        j = json::parse(text);
    } catch (...) {
        return false;
    }
    if (!j.is_object()) return false;
    t.font = j.value("font", std::string());
    t.fontSize = j.value("fontSize", 0.f);
    t.textColor = color(j, "textColor", t.textColor, &t.hasTextColor);
    t.accent = color(j, "accent", t.accent, &t.hasAccent);
    if (const auto it = j.find("panel"); it != j.end() && it->is_object()) {
        t.panel = style(*it, UIPanelComponent{}.style);
        t.hasPanel = true;
    }
    if (const auto it = j.find("button"); it != j.end() && it->is_object()) {
        const UIButtonComponent def;
        t.buttonNormal = style(it->value("normal", json::object()), def.normal);
        t.buttonHover = style(it->value("hover", json::object()), def.hover);
        t.buttonPressed = style(it->value("pressed", json::object()), def.pressed);
        t.buttonText = color(*it, "textColor", t.buttonText, &t.hasButtonText);
        t.hasButton = true;
    }
    if (const auto it = j.find("field"); it != j.end() && it->is_object()) {
        t.fieldColor = color(*it, "color", t.fieldColor);
        t.fieldBorder = color(*it, "borderColor", t.fieldBorder);
        t.fieldRadius = it->value("cornerRadius", t.fieldRadius);
        t.hasField = true;
    }
    return true;
}

std::string toJson(const UITheme& t) {
    json j = json::object();
    if (!t.font.empty()) j["font"] = t.font;
    if (t.fontSize > 0.f) j["fontSize"] = t.fontSize;
    if (t.hasTextColor) j["textColor"] = colorJson(t.textColor);
    if (t.hasAccent) j["accent"] = colorJson(t.accent);
    if (t.hasPanel) j["panel"] = styleJson(t.panel);
    if (t.hasButton) {
        json b{ { "normal", styleJson(t.buttonNormal) }, { "hover", styleJson(t.buttonHover) },
                { "pressed", styleJson(t.buttonPressed) } };
        if (t.hasButtonText) b["textColor"] = colorJson(t.buttonText);
        j["button"] = b;
    }
    if (t.hasField)
        j["field"] = { { "color", colorJson(t.fieldColor) }, { "borderColor", colorJson(t.fieldBorder) },
                       { "cornerRadius", t.fieldRadius } };
    return j.dump(2) + "\n";
}

const UITheme* load(const std::string& path) {
    if (path.empty()) return nullptr;
    auto& entry = cache()[path];
    // Her nesne her kare sorar: dosya en çok yarım saniyede bir denetlenir.
    const auto now = std::chrono::steady_clock::now();
    if (entry.ok && now - entry.checked < std::chrono::milliseconds(500)) return &entry.theme;
    entry.checked = now;
    std::error_code ec;
    const fs::path file = fs::u8path(path);
    const auto stamp = fs::last_write_time(file, ec);   // paketteyse zaman yok: bir kez okunur
    if (entry.ok && (ec || stamp == entry.stamp)) return &entry.theme;
    std::string text;
    if (!VirtualFS::readFile(path, text)) {
        if (!entry.ok) return nullptr;
        return &entry.theme;
    }
    UITheme theme;
    if (!parse(text, theme)) {
        LOG_WARN("Arayüz teması okunamadı: " << path);
        return entry.ok ? &entry.theme : nullptr;
    }
    entry.theme = std::move(theme);
    entry.ok = true;
    entry.stamp = ec ? fs::file_time_type{} : stamp;
    return &entry.theme;
}

void forget(const std::string& path) { cache().erase(path); }

const UITheme* forEntity(const entt::registry& reg, entt::entity e) {
    for (entt::entity a = e; a != entt::null && reg.valid(a); a = Hierarchy::parent(reg, a))
        if (const auto* tc = reg.try_get<UIThemeComponent>(a); tc && !tc->themePath.empty())
            return load(tc->themePath);
    return nullptr;
}

// ── Uygulama: kontrolün varsayılanda kalan alanları temadan ─────────────────
namespace {
template <typename T> const T& defaults() {
    static const T value{};
    return value;
}

void font(std::string& path, float& size, float defaultSize, const UITheme& t) {
    if (path.empty()) path = t.font;
    if (t.fontSize > 0.f && size == defaultSize) size = t.fontSize;
}
} // namespace

void apply(UIPanelComponent& c, const UITheme& t) {
    if (t.hasPanel && c.style == defaults<UIPanelComponent>().style) c.style = t.panel;
}

void apply(UILabelComponent& c, const UITheme& t) {
    font(c.fontPath, c.fontSize, defaults<UILabelComponent>().fontSize, t);
    if (t.hasTextColor && c.color == defaults<UILabelComponent>().color) c.color = t.textColor;
}

void apply(UIButtonComponent& c, const UITheme& t) {
    const UIButtonComponent& d = defaults<UIButtonComponent>();
    font(c.fontPath, c.fontSize, d.fontSize, t);
    if (c.textColor == d.textColor) {
        if (t.hasButtonText) c.textColor = t.buttonText;
        else if (t.hasTextColor) c.textColor = t.textColor;
    }
    if (t.hasButton) {
        if (c.normal == d.normal) c.normal = t.buttonNormal;
        if (c.hover == d.hover) c.hover = t.buttonHover;
        if (c.pressed == d.pressed) c.pressed = t.buttonPressed;
    }
    if (t.hasAccent && c.focusColor == d.focusColor) c.focusColor = t.accent;
}

void apply(UICheckBoxComponent& c, const UITheme& t) {
    const UICheckBoxComponent& d = defaults<UICheckBoxComponent>();
    font(c.fontPath, c.fontSize, d.fontSize, t);
    if (t.hasTextColor && c.textColor == d.textColor) c.textColor = t.textColor;
    if (t.hasAccent && c.checkColor == d.checkColor) c.checkColor = t.accent;
    if (t.hasField && c.boxColor == d.boxColor) c.boxColor = t.fieldColor;
}

void apply(UISliderComponent& c, const UITheme& t) {
    const UISliderComponent& d = defaults<UISliderComponent>();
    if (t.hasAccent && c.fillColor == d.fillColor) c.fillColor = t.accent;
    if (t.hasField && c.trackColor == d.trackColor) c.trackColor = t.fieldColor;
}

void apply(UIProgressBarComponent& c, const UITheme& t) {
    const UIProgressBarComponent& d = defaults<UIProgressBarComponent>();
    font(c.fontPath, c.fontSize, d.fontSize, t);
    if (t.hasTextColor && c.textColor == d.textColor) c.textColor = t.textColor;
    if (t.hasField && c.background == d.background) {
        c.background.color = t.fieldColor;
        c.background.cornerRadius = t.fieldRadius;
    }
}

void apply(UILineEditComponent& c, const UITheme& t) {
    const UILineEditComponent& d = defaults<UILineEditComponent>();
    font(c.fontPath, c.fontSize, d.fontSize, t);
    if (t.hasTextColor && c.textColor == d.textColor) c.textColor = t.textColor;
    if (t.hasAccent && c.focusColor == d.focusColor) c.focusColor = t.accent;
    if (t.hasField) {
        if (c.boxColor == d.boxColor) c.boxColor = t.fieldColor;
        if (c.borderColor == d.borderColor) c.borderColor = t.fieldBorder;
        if (c.cornerRadius == d.cornerRadius) c.cornerRadius = t.fieldRadius;
    }
}

void apply(UIDropdownComponent& c, const UITheme& t) {
    const UIDropdownComponent& d = defaults<UIDropdownComponent>();
    font(c.fontPath, c.fontSize, d.fontSize, t);
    if (c.textColor == d.textColor) {
        if (t.hasButtonText) c.textColor = t.buttonText;
        else if (t.hasTextColor) c.textColor = t.textColor;
    }
    if (t.hasButton) {
        if (c.boxColor == d.boxColor) c.boxColor = t.buttonNormal.color;
        if (c.hoverColor == d.hoverColor) c.hoverColor = t.buttonHover.color;
        if (c.cornerRadius == d.cornerRadius) c.cornerRadius = t.buttonNormal.cornerRadius;
    }
    if (t.hasField && c.listColor == d.listColor) c.listColor = { t.fieldColor.r, t.fieldColor.g, t.fieldColor.b, 0.98f };
    if (t.hasAccent && c.highlightColor == d.highlightColor) c.highlightColor = { t.accent.r, t.accent.g, t.accent.b, 0.30f };
}

void apply(UITabsComponent& c, const UITheme& t) {
    const UITabsComponent& d = defaults<UITabsComponent>();
    font(c.fontPath, c.fontSize, d.fontSize, t);
    if (t.hasTextColor && c.textColor == d.textColor) c.textColor = t.textColor;
    if (t.hasField && c.tabColor == d.tabColor) c.tabColor = t.fieldColor;
    if (t.hasButton) {
        if (c.activeColor == d.activeColor) c.activeColor = t.buttonNormal.color;
        if (c.hoverColor == d.hoverColor) c.hoverColor = t.buttonHover.color;
    }
}

} // namespace UIThemes
