#pragma once
#include "Editor/UI/EditorWidgets.h"
#include <entt/entt.hpp>
#include <string>

struct ComponentInfo;

// ══════════════════════════════════════════════════════════════════════════════
//  ComponentIcons — bileşen kaydındaki simge adlarının editör çizimi (Faz B8c)
//
//  Motor bileşenin simgesini adıyla verir ("box", "ui-button"); burada
//  EditorUI'nin çizilen simgelerine eşlenir. Nesnenin simgesi (hiyerarşi,
//  Inspector başlığı) bileşenleri arasında en yüksek iconPriority'li olanınkidir.
// ══════════════════════════════════════════════════════════════════════════════
namespace ComponentIcons {

// Bilinmeyen ad: kutu.
EditorUI::Icon byName(const std::string& name);
EditorUI::Icon of(const ComponentInfo& info);
// Simgesini belirleyen bileşeni yoksa kutu.
EditorUI::Icon forEntity(const entt::registry& reg, entt::entity e);

} // namespace ComponentIcons
