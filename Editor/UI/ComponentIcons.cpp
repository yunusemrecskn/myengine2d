#include "Editor/UI/ComponentIcons.h"
#include "Scene/Reflection/ComponentRegistry.h"
#include <algorithm>
#include <vector>

namespace ComponentIcons {

using EditorUI::Icon;

Icon byName(const std::string& name) {
    struct Entry { const char* name; Icon icon; };
    static const Entry kIcons[] = {
        { "sprite", Icon::Scene },        { "text", Icon::Text },
        { "camera", Icon::Camera },       { "light", Icon::Light },
        { "box", Icon::Box },             { "crosshair", Icon::Crosshair },
        { "capsule", Icon::Capsule },     { "polygon", Icon::Polygon },
        { "line", Icon::Line },           { "joint", Icon::Joint },
        { "move", Icon::Move },           { "play", Icon::Play },
        { "spark", Icon::Spark },         { "sound", Icon::Sound },
        { "shader", Icon::Shader },       { "grid", Icon::Grid },
        { "code", Icon::Code },
        { "ui-panel", Icon::UIPanel },    { "ui-image", Icon::UIImage },
        { "ui-button", Icon::UIButton },  { "ui-progress", Icon::UIProgress },
        { "ui-slider", Icon::UISlider },  { "ui-check", Icon::UICheck },
        { "ui-layout", Icon::UILayout },
    };
    for (const Entry& entry : kIcons)
        if (name == entry.name) return entry.icon;
    return Icon::Box;
}

Icon of(const ComponentInfo& info) { return byName(info.icon); }

Icon forEntity(const entt::registry& reg, entt::entity e) {
    // Simge belirleyen bileşenler öncelik sırasıyla; kayıt değişirse yeniden kurulur.
    struct Candidate {
        int  priority;
        bool (*has)(const entt::registry&, entt::entity);
        Icon icon;
    };
    static std::vector<Candidate> candidates;
    static std::size_t builtFrom = 0;
    const auto& all = ComponentRegistry::all();
    if (builtFrom != all.size()) {
        candidates.clear();
        for (const ComponentInfo& info : all)
            if (info.iconPriority > 0 && info.has) candidates.push_back({ info.iconPriority, info.has, of(info) });
        std::stable_sort(candidates.begin(), candidates.end(),
                         [](const Candidate& a, const Candidate& b) { return a.priority > b.priority; });
        builtFrom = all.size();
    }
    for (const Candidate& c : candidates)
        if (c.has(reg, e)) return c.icon;
    return Icon::Box;
}

} // namespace ComponentIcons
