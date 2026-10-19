#include "Editor/Viewport/Picking.h"
#include "Scene/Hierarchy.h"
#include "Scene/Components/Components.h"
#include "Systems/UISystem.h"
#include "Scene/SceneSerializer.h"
#include <unordered_map>
#include <vector>
#include "Renderer/Font.h"
#include "Core/Localization.h"
#include <glm/gtc/constants.hpp>
#include <algorithm>
#include <cmath>
#include <limits>

namespace Picking {


// Metnin kutusu. Konum, ortalanmamış metinde sol üst köşe, ortalanmışta
// merkezdir (SceneRenderer ile aynı kural).
bool textBox(const TextComponent& txt, glm::vec2 pos, VisualBounds& out, float scaleMul) {
    if (!txt.font || txt.text.empty()) return false;
    const std::string& shown = Localization::translate(txt.text);   // çizilen metin
    float widest = 0.f;
    int lines = 0;
    for (std::size_t start = 0;;) {
        const std::size_t end = shown.find('\n', start);
        widest = std::max(widest, txt.font->measureWidth(
            shown.substr(start, end == std::string::npos ? std::string::npos : end - start)));
        ++lines;
        if (end == std::string::npos) break;
        start = end + 1;
    }
    const float scale = txt.scale * scaleMul;
    const float w = widest * scale;
    const float h = txt.font->getLineHeight() * scale * static_cast<float>(lines);
    if (txt.centered) {
        pos.x -= w * 0.5f;
        pos.y += txt.font->getAscent() * scale * 0.5f;
    }
    out.center = { pos.x + w * 0.5f, pos.y - h * 0.5f };
    out.size = { w, h };
    out.rotationDeg = 0.f;
    out.layer = txt.layer;
    return w > 0.f && h > 0.f;
}

// Ekrana sabit nesne: HUD metni ya da arayüz kutusu (kamerayla kaymaz).
bool isScreenSpace(const entt::registry& reg, entt::entity e) {
    if (reg.all_of<UIRectComponent>(e)) return true;
    const auto* txt = reg.try_get<TextComponent>(e);
    return txt && txt->screenSpace;
}

// Kapsayıcının dizdiği arayüz nesnesi (elle taşınmaz).
bool uiManaged(const entt::registry& reg, entt::entity e) {
    const entt::entity parent = Hierarchy::parent(reg, e);
    return parent != entt::null && reg.all_of<UIContainerComponent>(parent);
}

// Sahnede tıklanarak seçilebilen arayüz nesnesi: görünür ve bir görseli var
// (salt kapsayıcı/kutu ekranı kaplayıp dünyayı seçilemez yapmasın; o
// Hiyerarşi'den seçilir).
bool uiPickable(const entt::registry& reg, entt::entity e) {
    const auto* r = reg.try_get<UIRectComponent>(e);
    if (!r || !r->shown) return false;
    return reg.any_of<UIPanelComponent, UILabelComponent, UIImageComponent, UIButtonComponent,
                      UIProgressBarComponent, UISliderComponent, UICheckBoxComponent>(e);
}

// Ekrana sabit nesnenin kutusu, görüntünün piksel uzayında (sol alt köken, y yukarı).
bool hudBounds(const entt::registry& reg, entt::entity e, const glm::vec2& viewSize,
               VisualBounds& out) {
    if (const auto* r = reg.try_get<UIRectComponent>(e)) {
        const UI::State* st = UI::tryState(reg);
        if (!st || st->rootSize.x <= 0.f || st->rootSize.y <= 0.f || !r->shown) return false;
        const glm::vec2 k = viewSize / st->rootSize;
        out.center = r->center() * k;
        out.size = r->size() * k;
        out.rotationDeg = 0.f;
        out.layer = 0;
        return out.size.x > 0.f && out.size.y > 0.f;
    }
    const auto* t = reg.try_get<TransformComponent>(e);
    const auto* txt = reg.try_get<TextComponent>(e);
    if (!t || !txt || !txt->screenSpace) return false;
    return textBox(*txt, { txt->anchor.x * viewSize.x + t->position.x,
                           txt->anchor.y * viewSize.y + t->position.y }, out);
}

// Görünür bir kapsamı olmayan nesneler (boş nesne, kamera, ses, parçacık
// yayıcı, fontu seçilmemiş metin) için false döner: bunlar sahnede küçük bir
// ikonla gösterilir ve o ikondan seçilir.
// Nesnenin dünyadaki konum/açı/ölçeği (ağaçtaki nesnede ebeveynler dahil).
EditorPose poseOf(const entt::registry& reg, entt::entity e, const TransformComponent& t) {
    if (!Hierarchy::hasParent(reg, e))
        return { { t.position.x, t.position.y }, t.rotation.z, { t.scale.x, t.scale.y } };
    const Hierarchy::World w = Hierarchy::world(reg, e);
    return { w.position, w.rotationDegrees(), w.scale() };
}

bool visualBounds(const entt::registry& reg, entt::entity e, VisualBounds& out) {
    const auto* t = reg.try_get<TransformComponent>(e);
    if (!t) return false;
    const EditorPose pose = poseOf(reg, e, *t);
    const glm::vec2 pos = pose.position;
    const glm::vec2 scale{ std::abs(pose.scale.x), std::abs(pose.scale.y) };
    auto withOffset = [&](glm::vec2 offset) {
        const float r = glm::radians(pose.rotationDeg);
        offset *= scale;
        return pos + glm::vec2(offset.x * std::cos(r) - offset.y * std::sin(r),
                               offset.x * std::sin(r) + offset.y * std::cos(r));
    };
    if (const auto* s = reg.try_get<SpriteComponent>(e)) {
        out = { pos, s->size * scale, pose.rotationDeg, s->layer };
        return out.size.x > 0.f && out.size.y > 0.f;
    }
    // Çokgen ve çizgi: yerel noktaların kutusu (çizgide yarım kalınlık payı).
    auto pointsBox = [&](const std::vector<glm::vec2>& pts, float pad, int layer) {
        if (pts.empty()) return false;
        glm::vec2 mn(std::numeric_limits<float>::max()), mx(std::numeric_limits<float>::lowest());
        for (const glm::vec2& p : pts) { mn = glm::min(mn, p); mx = glm::max(mx, p); }
        mn -= glm::vec2(pad);
        mx += glm::vec2(pad);
        out = { withOffset((mn + mx) * 0.5f), (mx - mn) * scale, pose.rotationDeg, layer };
        return out.size.x > 0.f && out.size.y > 0.f;
    };
    if (const auto* pg = reg.try_get<Polygon2DComponent>(e)) return pointsBox(pg->points, 0.f, pg->layer);
    if (const auto* ln = reg.try_get<Line2DComponent>(e))
        return pointsBox(ln->points, ln->width * 0.5f, ln->layer);
    if (const auto* txt = reg.try_get<TextComponent>(e); txt && !txt->screenSpace)
        if (textBox(*txt, pos, out, Hierarchy::hasParent(reg, e) ? scale.x : 1.f)) return true;
    if (const auto* tm = reg.try_get<TilemapComponent>(e)) {
        const glm::vec2 sz{ tm->width * tm->cellSize, tm->height * tm->cellSize };
        out = { { pos.x + sz.x * 0.5f, pos.y - sz.y * 0.5f }, sz, 0.f, tm->layer };
        return sz.x > 0.f && sz.y > 0.f;
    }
    if (const auto* bc = reg.try_get<BoxColliderComponent>(e)) {
        out = { withOffset(bc->offset), bc->size * scale, pose.rotationDeg, 0 };
        return out.size.x > 0.f && out.size.y > 0.f;
    }
    if (const auto* cc = reg.try_get<CircleColliderComponent>(e)) {
        const float d = std::abs(cc->radius) * std::max(scale.x, scale.y) * 2.f;
        out = { withOffset(cc->offset), { d, d }, 0.f, 0 };
        return d > 0.f;
    }
    if (const auto* cap = reg.try_get<CapsuleColliderComponent>(e)) {
        const glm::vec2 size = cap->horizontal ? glm::vec2{ cap->height, cap->radius * 2.f }
                                               : glm::vec2{ cap->radius * 2.f, cap->height };
        out = { withOffset(cap->offset), size * scale, pose.rotationDeg, 0 };
        return out.size.x > 0.f && out.size.y > 0.f;
    }
    if (const auto* pc = reg.try_get<PolygonColliderComponent>(e)) return pointsBox(pc->points, 0.f, 0);
    if (const auto* ch = reg.try_get<ChainColliderComponent>(e)) return pointsBox(ch->points, 4.f, 0);
    return false;
}

bool insideBox(const VisualBounds& b, const glm::vec2& p) {
    const float r = glm::radians(-b.rotationDeg);
    const glm::vec2 d = p - b.center;
    const glm::vec2 local{ d.x * std::cos(r) - d.y * std::sin(r),
                           d.x * std::sin(r) + d.y * std::cos(r) };
    return std::abs(local.x) <= b.size.x * 0.5f && std::abs(local.y) <= b.size.y * 0.5f;
}

// Görünmeyen nesnenin sahnedeki ikonu.
EditorUI::Icon markerIcon(const entt::registry& reg, entt::entity e) {
    if (reg.all_of<CameraComponent>(e))          return EditorUI::Icon::Camera;
    if (reg.all_of<Light2DComponent>(e))         return EditorUI::Icon::Light;
    if (reg.all_of<ParticleEmitterComponent>(e)) return EditorUI::Icon::Spark;
    if (reg.all_of<AudioSourceComponent>(e))     return EditorUI::Icon::Sound;
    if (reg.all_of<TextComponent>(e))            return EditorUI::Icon::Text;
    return EditorUI::Icon::Crosshair;
}

// Gizmo tutamaçlarının yerleştiği yarı boyut: sprite'ta görselin kenarı,
// diğerlerinde sabit bir kutu.
glm::vec2 gizmoHalfSize(const entt::registry& reg, entt::entity e) {
    const auto* t = reg.try_get<TransformComponent>(e);
    if (const auto* sp = reg.try_get<SpriteComponent>(e); t && sp) {
        const glm::vec2 s = poseOf(reg, e, *t).scale;
        return { sp->size.x * 0.5f * std::abs(s.x), sp->size.y * 0.5f * std::abs(s.y) };
    }
    return { 20.f, 20.f };
}

// Gizmo dünya uzayında çalışır. Ağaçtaki nesne için dünya dönüşümüyle bir
// vekil kurulur; gizmo onu değiştirince sonuç yerel dönüşüme geri yazılır.
TransformComponent worldProxy(const entt::registry& reg, entt::entity e) {
    TransformComponent proxy = reg.get<TransformComponent>(e);
    if (!Hierarchy::hasParent(reg, e)) return proxy;
    const EditorPose pose = poseOf(reg, e, proxy);
    const Hierarchy::World w = Hierarchy::world(reg, e);
    proxy.position = { pose.position.x, pose.position.y, w.z };
    proxy.rotation = { 0.f, 0.f, pose.rotationDeg };
    proxy.scale = { pose.scale.x, pose.scale.y, proxy.scale.z };
    return proxy;
}

void applyWorldProxy(entt::registry& reg, entt::entity e, const TransformComponent& proxy) {
    Hierarchy::setWorldTransform(reg, e, { proxy.position.x, proxy.position.y },
                                 proxy.rotation.z, { proxy.scale.x, proxy.scale.y });
}

entt::entity pick(const entt::registry& reg, const glm::vec2& world, const glm::vec2& hud,
                  const glm::vec2& viewSize, float markerRadius) {
    constexpr int kHudRank = 1 << 20;
    constexpr int kMarkerRank = 1 << 19;
    entt::entity best = entt::null;
    int bestRank = std::numeric_limits<int>::min();
    float bestArea = std::numeric_limits<float>::max();
    auto consider = [&](entt::entity e, int rank, float area) {
        if (rank > bestRank || (rank == bestRank && area < bestArea)) {
            best = e; bestRank = rank; bestArea = area;
        }
    };

    std::unordered_map<entt::entity, int> uiOrder;
    {
        std::vector<entt::entity> order;
        UI::collectDrawOrder(reg, order);
        for (size_t i = 0; i < order.size(); ++i) uiOrder[order[i]] = static_cast<int>(i);
    }
    const auto view = reg.view<const TransformComponent>();
    for (const entt::entity e : view) {
        if (reg.all_of<HiddenTag>(e)) continue;   // çizilmeyen nesne sahnede seçilmez (hiyerarşiden seçilir)
        VisualBounds b;
        if (isScreenSpace(reg, e)) {
            if (reg.all_of<UIRectComponent>(e)) {
                // Arayüz: çizim sırasında üstte olan kazanır (HUD metninin de üstünde).
                const auto it = uiOrder.find(e);
                if (it != uiOrder.end() && uiPickable(reg, e) && hudBounds(reg, e, viewSize, b) &&
                    insideBox(b, hud))
                    consider(e, kHudRank + 4096 + it->second, b.size.x * b.size.y);
                continue;
            }
            if (hudBounds(reg, e, viewSize, b) && insideBox(b, hud))
                consider(e, kHudRank + b.layer, b.size.x * b.size.y);
            continue;
        }
        if (visualBounds(reg, e, b)) {
            if (insideBox(b, world)) consider(e, b.layer, b.size.x * b.size.y);
        } else {
            const auto& t = view.get<const TransformComponent>(e);
            if (glm::length(world - poseOf(reg, e, t).position) <= markerRadius)
                consider(e, kMarkerRank, 0.f);
        }
    }
    // Prefab'ın iç parçasına tıklamak örneğin kökünü seçer (Godot gibi).
    return best == entt::null ? best : SceneSerializer::outermostInstance(reg, best);
}

std::vector<entt::entity> pickBox(const entt::registry& reg, const glm::vec2& a, const glm::vec2& b) {
    const glm::vec2 mn = glm::min(a, b), mx = glm::max(a, b);
    std::vector<entt::entity> out;
    auto add = [&](entt::entity e) {
        e = SceneSerializer::outermostInstance(reg, e);
        if (std::find(out.begin(), out.end(), e) == out.end()) out.push_back(e);
    };
    const auto view = reg.view<const TransformComponent>();
    for (const entt::entity e : view) {
        if (reg.all_of<HiddenTag>(e) || isScreenSpace(reg, e)) continue;
        VisualBounds vb;
        if (visualBounds(reg, e, vb)) {
            // Döndürülmüş kutunun eksen hizalı sınırı dikdörtgenle kesişiyor mu?
            const float r = glm::radians(vb.rotationDeg);
            const glm::vec2 ax = glm::vec2(std::cos(r), std::sin(r)) * (vb.size.x * 0.5f);
            const glm::vec2 ay = glm::vec2(-std::sin(r), std::cos(r)) * (vb.size.y * 0.5f);
            const glm::vec2 ext = glm::abs(ax) + glm::abs(ay);
            if (vb.center.x + ext.x >= mn.x && vb.center.x - ext.x <= mx.x &&
                vb.center.y + ext.y >= mn.y && vb.center.y - ext.y <= mx.y)
                add(e);
        } else {
            const glm::vec2 p = poseOf(reg, e, view.get<const TransformComponent>(e)).position;
            if (p.x >= mn.x && p.x <= mx.x && p.y >= mn.y && p.y <= mx.y) add(e);
        }
    }
    return out;
}

} // namespace Picking
