#pragma once
#include <string>
#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include "Scene/Components/UIComponents.h"

// ══════════════════════════════════════════════════════════════════════════════
//  UITheme — arayüz teması (C1.8d; bileşen: UIThemeComponent)
//
//  Tema dosyası (.theme.json; bütün alanlar isteğe bağlı):
//    {
//      "font": "fonts/Inter.ttf", "fontSize": 24,
//      "textColor": [1,1,1,1], "accent": [0.4,0.8,0.98,1],
//      "panel":  { "color": [...], "borderColor": [...], "borderWidth": 1, "cornerRadius": 12 },
//      "button": { "normal": {...}, "hover": {...}, "pressed": {...}, "textColor": [...] },
//      "field":  { "color": [...], "borderColor": [...], "cornerRadius": 8 }
//    }
//  Uygulama kuralı: kontrolün alanı kendi varsayılanındaysa temadaki değer
//  kullanılır; değiştirilmişse kontrolünki kalır. Dosya değişince yeniden okunur.
// ══════════════════════════════════════════════════════════════════════════════
struct UITheme {
    std::string font;
    float       fontSize = 0.f;              // 0 = temada yok
    glm::vec4   textColor{ 1.f, 1.f, 1.f, 1.f };
    bool        hasTextColor = false;
    glm::vec4   accent{ 0.40f, 0.80f, 0.98f, 1.f };
    bool        hasAccent = false;
    UIStyle     panel;
    bool        hasPanel = false;
    UIStyle     buttonNormal, buttonHover, buttonPressed;
    bool        hasButton = false;
    glm::vec4   buttonText{ 1.f, 1.f, 1.f, 1.f };
    bool        hasButtonText = false;
    glm::vec4   fieldColor{ 0.06f, 0.07f, 0.10f, 0.95f };
    glm::vec4   fieldBorder{ 1.f, 1.f, 1.f, 0.16f };
    float       fieldRadius = 8.f;
    bool        hasField = false;
};

namespace UIThemes {

// Dosyayı okur (yol başına önbellek; dosya değişince yenilenir). Okunamazsa nullptr.
const UITheme* load(const std::string& path);
// Nesneye uygulanan tema: kendisinde ya da en yakın atasında UIThemeComponent.
const UITheme* forEntity(const entt::registry& reg, entt::entity e);
// Tema JSON'u (dosyaya yazmak için; editörün tema kartı kullanır).
std::string toJson(const UITheme& theme);
bool parse(const std::string& json, UITheme& out);
void forget(const std::string& path);   // önbellekten at (editör kaydedince)

// Kontrolün temalı kopyası: varsayılanda kalan alanlar temadan.
void apply(UIPanelComponent& c, const UITheme& t);
void apply(UILabelComponent& c, const UITheme& t);
void apply(UIButtonComponent& c, const UITheme& t);
void apply(UICheckBoxComponent& c, const UITheme& t);
void apply(UISliderComponent& c, const UITheme& t);
void apply(UIProgressBarComponent& c, const UITheme& t);
void apply(UILineEditComponent& c, const UITheme& t);
void apply(UIDropdownComponent& c, const UITheme& t);
void apply(UITabsComponent& c, const UITheme& t);

// Temalı kopya (tema yoksa kendisi): const T& t = UIThemes::themed(reg, e, comp, tmp).
template <typename T>
const T& themed(const entt::registry& reg, entt::entity e, const T& component, T& storage) {
    const UITheme* theme = forEntity(reg, e);
    if (!theme) return component;
    storage = component;
    apply(storage, *theme);
    return storage;
}

} // namespace UIThemes
