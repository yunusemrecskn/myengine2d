#include "Systems/TwoBoneIK.h"
#include "Scene/Scene.h"
#include "Scene/Hierarchy.h"
#include "Scene/Components/Components.h"
#include <algorithm>
#include <cmath>

namespace TwoBoneIK {
namespace {

constexpr float kRadToDeg = 57.29577951308232f;

float angleOf(glm::vec2 v) { return std::atan2(v.y, v.x) * kRadToDeg; }

// a'dan b'ye en kısa yoldan t kadar (derece).
float lerpAngle(float a, float b, float t) {
    float d = std::fmod(b - a, 360.f);
    if (d > 180.f) d -= 360.f;
    if (d < -180.f) d += 360.f;
    return a + d * t;
}

entt::entity childNamed(const entt::registry& reg, entt::entity parent, const std::string& name) {
    const auto& kids = Hierarchy::children(reg, parent);
    if (kids.empty()) return entt::null;
    if (name.empty()) return kids.front();
    for (const entt::entity c : kids)
        if (const auto* tag = reg.try_get<TagComponent>(c); tag && tag->name == name) return c;
    return entt::null;
}

// Bir kemik nesnesinin yerel dönüşünü, çocuğunun (kemiğin ucunun) dünyada
// `worldDir` yönüne bakacağı açıya çevirir.
float rotationFacing(const entt::registry& reg, entt::entity bone, const glm::vec2& childLocal,
                     const glm::vec2& worldDir) {
    const auto& t = reg.get<TransformComponent>(bone);
    const Hierarchy::World parent = Hierarchy::parentWorld(reg, bone);
    const glm::vec2 inParent = parent.invertible() ? parent.toLocalVector(worldDir) : worldDir;
    // Kemik yerelde ölçeklenmiş çocuk konumu yönünde uzanır: R(r)·(s ⊙ çocuk).
    const glm::vec2 restDir = glm::vec2(t.scale.x, t.scale.y) * childLocal;
    return angleOf(inParent) - angleOf(restDir);
}

} // namespace

Solution solve(glm::vec2 shoulder, float l1, float l2, glm::vec2 target, bool flip) {
    Solution out;
    const glm::vec2 toTarget = target - shoulder;
    const float dist = glm::length(toTarget);
    const glm::vec2 dir = dist > 1e-6f ? toTarget / dist : glm::vec2(1.f, 0.f);
    const float maxReach = l1 + l2;
    const float minReach = std::fabs(l1 - l2);
    // Erişim aralığına çekilmiş uzaklık: dışarıdaysa kol gerilir / katlanır.
    const float d = std::clamp(dist, minReach, maxReach);
    out.reached = dist <= maxReach + 1e-3f && dist >= minReach - 1e-3f;
    float cosA = 1.f;
    if (l1 > 1e-6f && d > 1e-6f) cosA = (l1 * l1 + d * d - l2 * l2) / (2.f * l1 * d);
    const float a = std::acos(std::clamp(cosA, -1.f, 1.f)) * (flip ? -1.f : 1.f);
    const float c = std::cos(a), s = std::sin(a);
    const glm::vec2 bone1{ dir.x * c - dir.y * s, dir.x * s + dir.y * c };
    out.elbow = shoulder + bone1 * l1;
    out.tip = shoulder + dir * d;
    return out;
}

bool apply(Scene& scene, entt::entity root, TwoBoneIKComponent& ik) {
    entt::registry& reg = scene.getRegistry();
    const entt::entity joint = childNamed(reg, root, ik.joint);
    if (joint == entt::null) return false;
    const entt::entity tip = childNamed(reg, joint, ik.tip);
    if (tip == entt::null) return false;
    auto* rootT = reg.try_get<TransformComponent>(root);
    auto* jointT = reg.try_get<TransformComponent>(joint);
    const auto* tipT = reg.try_get<TransformComponent>(tip);
    if (!rootT || !jointT || !tipT) return false;

    glm::vec2 target = ik.targetPosition;
    if (!ik.target.empty()) {
        const entt::entity t = scene.findByTag(ik.target);
        if (t == entt::null) return false;
        target = Hierarchy::world(reg, t).position;
        ik.targetPosition = target;
    }

    const glm::vec2 jointLocal{ jointT->position.x, jointT->position.y };
    const glm::vec2 tipLocal{ tipT->position.x, tipT->position.y };
    const glm::vec2 S = Hierarchy::world(reg, root).position;
    const glm::vec2 E = Hierarchy::world(reg, joint).position;
    const glm::vec2 H = Hierarchy::world(reg, tip).position;
    const float l1 = glm::length(E - S), l2 = glm::length(H - E);
    ik.reach = l1 + l2;
    if (l1 < 1e-4f || l2 < 1e-4f) return false;

    const Solution sol = solve(S, l1, l2, target, ik.flip);
    ik.reached = sol.reached;
    const float w = std::clamp(ik.weight, 0.f, 1.f);

    // Üst kemik: dirsek çözümdeki yerine baksın.
    const float rootRot = rotationFacing(reg, root, jointLocal, sol.elbow - S);
    rootT->rotation.z = lerpAngle(rootT->rotation.z, rootRot, w);
    // Alt kemik: üst kemik döndükten sonraki dirsekten uca.
    const glm::vec2 elbowNow = Hierarchy::world(reg, joint).position;
    const float jointRot = rotationFacing(reg, joint, tipLocal, sol.tip - elbowNow);
    jointT->rotation.z = lerpAngle(jointT->rotation.z, jointRot, w);
    return true;
}

void update(Scene& scene, float) {
    entt::registry& reg = scene.getRegistry();
    auto view = reg.view<TwoBoneIKComponent, TransformComponent>(entt::exclude<DisabledTag, FrozenTag>);
    for (const entt::entity e : view) {
        auto& ik = view.get<TwoBoneIKComponent>(e);
        if (!ik.enabled || ik.weight <= 0.f) continue;
        apply(scene, e, ik);
    }
}

} // namespace TwoBoneIK
