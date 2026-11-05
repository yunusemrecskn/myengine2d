#include "Scene/RenderChanges.h"
#include "Scene/Hierarchy.h"
#include <cctype>
#include <unordered_set>
#include <algorithm>
#include <cmath>

namespace Hierarchy {
namespace {

constexpr int kMaxDepth = 256;   // bozuk veride sonsuz döngüye karşı

// Eksenlerden yerel dönüşüm alanları (açı derece, işaretli ölçek).
void axesToTransform(const glm::vec2& axisX, const glm::vec2& axisY,
                     float& rotationDegrees, glm::vec2& scale) {
    rotationDegrees = glm::degrees(std::atan2(axisX.y, axisX.x));
    const float det = axisX.x * axisY.y - axisX.y * axisY.x;
    scale = { glm::length(axisX), glm::length(axisY) * (det < 0.f ? -1.f : 1.f) };
}

} // namespace

// ── World ────────────────────────────────────────────────────────────────────
glm::vec2 World::toLocalVector(const glm::vec2& v) const {
    const float det = determinant();
    if (!invertible()) return { 0.f, 0.f };
    return { (v.x * axisY.y - v.y * axisY.x) / det,
             (axisX.x * v.y - axisX.y * v.x) / det };
}

glm::vec2 World::toLocal(const glm::vec2& worldPoint) const {
    return toLocalVector(worldPoint - position);
}

float World::rotationDegrees() const {
    return glm::degrees(std::atan2(axisX.y, axisX.x));
}

glm::vec2 World::scale() const {
    float rotation = 0.f;
    glm::vec2 s;
    axesToTransform(axisX, axisY, rotation, s);
    return s;
}

World World::operator*(const World& child) const {
    World out;
    out.position = apply(child.position);
    out.z = z + child.z;
    out.axisX = applyVector(child.axisX);
    out.axisY = applyVector(child.axisY);
    return out;
}

World local(const TransformComponent& t) {
    World w;
    w.position = { t.position.x, t.position.y };
    w.z = t.position.z;
    const float r = glm::radians(t.rotation.z);
    const float c = std::cos(r), s = std::sin(r);
    w.axisX = glm::vec2(c, s) * t.scale.x;
    w.axisY = glm::vec2(-s, c) * t.scale.y;
    return w;
}

World world(const entt::registry& reg, entt::entity e) {
    const auto* t = reg.try_get<TransformComponent>(e);
    if (!t) return {};
    World w = local(*t);
    entt::entity p = parent(reg, e);
    for (int depth = 0; p != entt::null && depth < kMaxDepth; ++depth) {
        if (const auto* pt = reg.try_get<TransformComponent>(p)) w = local(*pt) * w;
        p = parent(reg, p);
    }
    return w;
}

World parentWorld(const entt::registry& reg, entt::entity e) {
    const entt::entity p = parent(reg, e);
    return p == entt::null ? World{} : world(reg, p);
}

// ── Sorgular ─────────────────────────────────────────────────────────────────
entt::entity parent(const entt::registry& reg, entt::entity e) {
    if (!reg.valid(e)) return entt::null;
    const auto* rel = reg.try_get<RelationshipComponent>(e);
    if (!rel || rel->parent == entt::null || !reg.valid(rel->parent)) return entt::null;
    return rel->parent;
}

bool hasParent(const entt::registry& reg, entt::entity e) {
    return parent(reg, e) != entt::null;
}

const std::vector<entt::entity>& children(const entt::registry& reg, entt::entity e) {
    static const std::vector<entt::entity> none;
    if (!reg.valid(e)) return none;
    const auto* rel = reg.try_get<RelationshipComponent>(e);
    return rel ? rel->children : none;
}

bool isAncestorOrSelf(const entt::registry& reg, entt::entity ancestor, entt::entity e) {
    for (int depth = 0; e != entt::null && depth < kMaxDepth; ++depth) {
        if (e == ancestor) return true;
        e = parent(reg, e);
    }
    return false;
}

void collectSubtree(const entt::registry& reg, entt::entity e, std::vector<entt::entity>& out) {
    if (!reg.valid(e)) return;
    // Açık yığınla derinlik öncelikli, ebeveyn önce; çocuk sırası korunur.
    std::vector<std::pair<entt::entity, int>> stack{ { e, 0 } };
    while (!stack.empty()) {
        const auto [node, depth] = stack.back();
        stack.pop_back();
        out.push_back(node);
        if (depth >= kMaxDepth) continue;
        const auto& kids = children(reg, node);
        for (auto it = kids.rbegin(); it != kids.rend(); ++it)
            if (reg.valid(*it)) stack.push_back({ *it, depth + 1 });
    }
}

std::vector<entt::entity> roots(const entt::registry& reg) {
    std::vector<entt::entity> out;
    const auto view = reg.view<const TagComponent>();
    out.reserve(view.size());
    for (const entt::entity e : view)
        if (!hasParent(reg, e)) out.push_back(e);
    std::sort(out.begin(), out.end(), [](entt::entity a, entt::entity b) {
        return static_cast<std::uint32_t>(a) < static_cast<std::uint32_t>(b);
    });
    return out;
}

// ── Değişiklik ───────────────────────────────────────────────────────────────
bool setParent(entt::registry& reg, entt::entity child, entt::entity newParent,
               bool keepWorld, int index) {
    if (!reg.valid(child)) return false;
    if (newParent != entt::null &&
        (!reg.valid(newParent) || isAncestorOrSelf(reg, child, newParent)))
        return false;   // kendine ya da kendi torununa bağlanamaz

    RenderChanges::mark(reg,child,RenderDirty::All);
    const World before = world(reg, child);
    const entt::entity oldParent = parent(reg, child);

    // Eski ebeveynin listesinden çıkar (aynı ebeveyn içinde sıra değişimi de).
    if (oldParent != entt::null) {
        if (auto* pr = reg.try_get<RelationshipComponent>(oldParent)) {
            auto& siblings = pr->children;
            const auto it = std::find(siblings.begin(), siblings.end(), child);
            if (it != siblings.end()) {
                const int oldIndex = static_cast<int>(it - siblings.begin());
                siblings.erase(it);
                if (oldParent == newParent && index > oldIndex) --index;
            }
        }
    }

    if (newParent == entt::null) {
        if (auto* rel = reg.try_get<RelationshipComponent>(child)) rel->parent = entt::null;
    } else {
        // emplace aynı storage'daki başvuruları geçersiz kılabilir: önce iki
        // bileşeni de oluştur, sonra yeniden al.
        (void)reg.get_or_emplace<RelationshipComponent>(newParent);
        (void)reg.get_or_emplace<RelationshipComponent>(child);
        reg.get<RelationshipComponent>(child).parent = newParent;
        auto& siblings = reg.get<RelationshipComponent>(newParent).children;
        if (index < 0 || index >= static_cast<int>(siblings.size()))
            siblings.push_back(child);
        else
            siblings.insert(siblings.begin() + index, child);
    }

    if (keepWorld) {
        // Sıfır ölçekli ebeveynde dünya pozu korunamaz: yerel değerler kalır
        // (yoksa çocuğa 0 ölçek yazılır, ebeveyn büyüyünce de geri gelmezdi).
        const World pw = parentWorld(reg, child);
        if (auto* t = reg.try_get<TransformComponent>(child); t && pw.invertible()) {
            const glm::vec2 p = pw.toLocal(before.position);
            float rotation = 0.f;
            glm::vec2 scale;
            axesToTransform(pw.toLocalVector(before.axisX), pw.toLocalVector(before.axisY),
                            rotation, scale);
            t->position = { p.x, p.y, before.z - pw.z };
            t->rotation.z = rotation;
            t->scale.x = scale.x;
            t->scale.y = scale.y;
        }
    }
    return true;
}

void setWorldPosition(entt::registry& reg, entt::entity e, const glm::vec2& position) {
    RenderChanges::mark(reg,e,RenderDirty::Transform);
    auto* t = reg.try_get<TransformComponent>(e);
    if (!t) return;
    const World pw = parentWorld(reg, e);
    if (!pw.invertible()) return;   // sıfır ölçekli ebeveyn: yerel konum korunur
    const glm::vec2 p = pw.toLocal(position);
    t->position.x = p.x;
    t->position.y = p.y;
}

void setWorldPose(entt::registry& reg, entt::entity e, const glm::vec2& position,
                  float rotationDegrees) {
    RenderChanges::mark(reg,e,RenderDirty::Transform);
    auto* t = reg.try_get<TransformComponent>(e);
    if (!t) return;
    const World pw = parentWorld(reg, e);
    if (!pw.invertible()) return;
    const glm::vec2 p = pw.toLocal(position);
    const float r = glm::radians(rotationDegrees);
    const glm::vec2 dir = pw.toLocalVector({ std::cos(r), std::sin(r) });
    t->position.x = p.x;
    t->position.y = p.y;
    if (dir.x != 0.f || dir.y != 0.f)
        t->rotation.z = glm::degrees(std::atan2(dir.y, dir.x));
}

void setWorldTransform(entt::registry& reg, entt::entity e, const glm::vec2& position,
                       float rotationDegrees, const glm::vec2& scale) {
    RenderChanges::mark(reg,e,RenderDirty::Transform);
    auto* t = reg.try_get<TransformComponent>(e);
    if (!t) return;
    const World pw = parentWorld(reg, e);
    if (!pw.invertible()) return;
    const float r = glm::radians(rotationDegrees);
    const glm::vec2 ax = glm::vec2(std::cos(r), std::sin(r)) * scale.x;
    const glm::vec2 ay = glm::vec2(-std::sin(r), std::cos(r)) * scale.y;
    const glm::vec2 p = pw.toLocal(position);
    float rotation = 0.f;
    glm::vec2 s;
    axesToTransform(pw.toLocalVector(ax), pw.toLocalVector(ay), rotation, s);
    t->position.x = p.x;
    t->position.y = p.y;
    t->rotation.z = rotation;
    t->scale.x = s.x;
    t->scale.y = s.y;
}

void onRelationshipDestroyed(entt::registry& reg, entt::entity e) {
    const auto* rel = reg.try_get<RelationshipComponent>(e);
    if (!rel) return;
    // Yalnız mevcut bileşenlerin alanları değişir (ekleme/silme yok), bu
    // yüzden storage başvuruları geçerli kalır.
    if (rel->parent != entt::null && reg.valid(rel->parent)) {
        if (auto* pr = reg.try_get<RelationshipComponent>(rel->parent)) {
            auto& siblings = pr->children;
            siblings.erase(std::remove(siblings.begin(), siblings.end(), e), siblings.end());
        }
    }
    for (const entt::entity child : rel->children) {
        if (!reg.valid(child)) continue;
        auto* cr = reg.try_get<RelationshipComponent>(child);
        if (!cr || cr->parent != e) continue;
        // Ebeveyn ham registry.destroy ile silindi (Scene::destroyEntity
        // çocukları önce siler): çocuk köke geçer ama dünyada YERİNDE kalır —
        // yerel koordinatları dünya koordinatı sayılıp sıçramasın.
        const bool parentHasTransform = reg.all_of<TransformComponent>(e);
        const World w = parentHasTransform ? world(reg, child) : World{};
        cr->parent = entt::null;
        if (auto* t = reg.try_get<TransformComponent>(child); t && parentHasTransform) {
            float rotation = 0.f;
            glm::vec2 scale{ 1.f, 1.f };
            axesToTransform(w.axisX, w.axisY, rotation, scale);
            t->position.x = w.position.x;
            t->position.y = w.position.y;
            t->rotation.z = rotation;
            t->scale.x = scale.x;
            t->scale.y = scale.y;
        }
    }
}

} // namespace Hierarchy

// ── Adlar ──────────────────────────────────────────────────────────────────
namespace {
const std::string& nameOf(const entt::registry& reg, entt::entity e) {
    static const std::string empty;
    const auto* tag = reg.try_get<TagComponent>(e);
    return tag ? tag->name : empty;
}

// Kardeş grubu: ebeveynin çocukları ya da (ebeveyn yoksa) bütün kökler.
std::vector<entt::entity> siblings(const entt::registry& reg, entt::entity parentEntity) {
    if (parentEntity != entt::null && reg.valid(parentEntity)) return Hierarchy::children(reg, parentEntity);
    return Hierarchy::roots(reg);
}

// "Coin 12" → "Coin"; sonu sayı olmayan ad aynen.
std::string stripNumber(const std::string& name) {
    const std::size_t space = name.find_last_of(' ');
    if (space == std::string::npos || space + 1 >= name.size()) return name;
    for (std::size_t i = space + 1; i < name.size(); ++i)
        if (!std::isdigit(static_cast<unsigned char>(name[i]))) return name;
    return name.substr(0, space);
}

std::string nextFree(const std::unordered_set<std::string>& used, const std::string& name) {
    if (!used.count(name)) return name;
    const std::string base = stripNumber(name);
    for (int n = 2;; ++n) {
        std::string candidate = base + " " + std::to_string(n);
        if (!used.count(candidate)) return candidate;
    }
}
} // namespace

namespace Hierarchy {

std::string uniqueName(const entt::registry& reg, entt::entity parentEntity, const std::string& wanted,
                       entt::entity self) {
    std::unordered_set<std::string> used;
    for (const entt::entity e : siblings(reg, parentEntity))
        if (e != self && reg.valid(e)) used.insert(nameOf(reg, e));
    return nextFree(used, wanted.empty() ? std::string("Nesne") : wanted);
}

bool makeNameUnique(entt::registry& reg, entt::entity e) {
    auto* tag = reg.valid(e) ? reg.try_get<TagComponent>(e) : nullptr;
    if (!tag) return false;
    const std::string unique = uniqueName(reg, parent(reg, e), tag->name, e);
    if (unique == tag->name) return false;
    tag->name = unique;
    return true;
}

bool hasDuplicateName(const entt::registry& reg, entt::entity e) {
    if (!reg.valid(e)) return false;
    const std::string& name = nameOf(reg, e);
    for (const entt::entity s : siblings(reg, parent(reg, e)))
        if (s != e && reg.valid(s) && nameOf(reg, s) == name) return true;
    return false;
}

int makeAllNamesUnique(entt::registry& reg) {
    int renamed = 0;
    // Her kardeş grubunda ilk görülen adını korur, sonrakiler numaralanır.
    auto fixGroup = [&](const std::vector<entt::entity>& group) {
        std::unordered_set<std::string> used, seen;
        for (const entt::entity e : group) used.insert(nameOf(reg, e));
        for (const entt::entity e : group) {
            auto* tag = reg.try_get<TagComponent>(e);
            if (!tag) continue;
            if (seen.insert(tag->name).second) continue;
            tag->name = nextFree(used, tag->name);
            used.insert(tag->name);
            seen.insert(tag->name);
            ++renamed;
        }
    };
    fixGroup(roots(reg));
    std::vector<entt::entity> parents;
    reg.view<RelationshipComponent>().each([&](entt::entity e, const RelationshipComponent& r) {
        if (!r.children.empty()) parents.push_back(e);
    });
    for (const entt::entity p : parents) fixGroup(children(reg, p));
    return renamed;
}

} // namespace Hierarchy
