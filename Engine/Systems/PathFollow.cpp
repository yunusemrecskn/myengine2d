#include "Systems/PathFollow.h"
#include "Scene/Hierarchy.h"
#include "Scene/PathMath.h"
#include "Scene/Scene.h"
#include <cmath>
#include <vector>

namespace PathFollow {

namespace {

using EndMode = PathFollow2DComponent::EndMode;

float wrap(float v, float length) {
    if (length <= 0.f) return 0.f;
    float r = std::fmod(v, length);
    if (r < 0.f) r += length;
    return r;
}

// Yürüyen takipçinin bir karelik ilerlemesi; uçlarda endMode uygulanır.
void advance(PathFollow2DComponent& f, float length, float dt) {
    if (f.finished || f.speed == 0.f || length <= 0.f) return;
    f.progress += f.speed * f.direction * dt;
    switch (f.endMode) {
    case EndMode::Loop:
        f.progress = wrap(f.progress, length);
        break;
    case EndMode::PingPong:
        // Uzun bir kare birden çok sekme gerektirebilir.
        for (int i = 0; i < 8 && (f.progress < 0.f || f.progress > length); ++i) {
            f.progress = f.progress > length ? 2.f * length - f.progress : -f.progress;
            f.direction = -f.direction;
        }
        f.progress = glm::clamp(f.progress, 0.f, length);
        break;
    case EndMode::Stop:
        if (f.progress >= length || f.progress <= 0.f) {
            f.progress = glm::clamp(f.progress, 0.f, length);
            f.finished = true;
        }
        break;
    }
}

} // namespace

entt::entity findPath(Scene& scene, entt::entity follower) {
    const auto& reg = scene.getRegistry();
    if (!reg.valid(follower)) return entt::null;
    const auto* f = reg.try_get<PathFollow2DComponent>(follower);
    if (f && !f->path.empty()) {
        // Yalnız yollar arasında aranır: aynı adlı başka bir nesne seçilmez.
        for (const entt::entity e : reg.view<const Path2DComponent, const TagComponent>())
            if (e != follower && reg.get<TagComponent>(e).name == f->path) return e;
        return entt::null;
    }
    const entt::entity parent = Hierarchy::parent(reg, follower);
    return parent != entt::null && reg.all_of<Path2DComponent>(parent) ? parent : entt::null;
}

void locate(Path2DComponent& path, const PathFollow2DComponent& f, glm::vec2& point, glm::vec2& tangent) {
    const float length = PathMath::bake(path);
    float d = f.progress + f.offset.x;
    d = f.endMode == EndMode::Loop ? wrap(d, length) : glm::clamp(d, 0.f, length);
    PathMath::sample(path, d, point, tangent);
    point += glm::vec2(-tangent.y, tangent.x) * f.offset.y;
}

void update(Scene& scene, float dt) {
    auto& reg = scene.getRegistry();
    if (reg.storage<PathFollow2DComponent>().empty()) return;
    std::vector<entt::entity> followers;
    for (const entt::entity e : reg.view<PathFollow2DComponent, TransformComponent>(entt::exclude<DisabledTag, FrozenTag>))
        followers.push_back(e);
    for (const entt::entity e : followers) {
        auto& f = reg.get<PathFollow2DComponent>(e);
        // Adla seçilen yol önbellekte: her karede sahne taranmaz.
        entt::entity pathE = entt::null;
        if (!f.path.empty() && reg.valid(f.runtimePath) && reg.all_of<Path2DComponent, TagComponent>(f.runtimePath) &&
            reg.get<TagComponent>(f.runtimePath).name == f.path)
            pathE = f.runtimePath;
        else
            pathE = findPath(scene, e);
        f.runtimePath = f.path.empty() ? entt::null : pathE;
        if (pathE == entt::null) continue;

        auto& path = reg.get<Path2DComponent>(pathE);
        f.length = PathMath::bake(path);
        advance(f, f.length, dt);
        if (f.speed == 0.f && f.length > 0.f)   // script yürütüyor: aralık dışı değer uca ya da başa
            f.progress = f.endMode == EndMode::Loop ? wrap(f.progress, f.length) : glm::clamp(f.progress, 0.f, f.length);

        glm::vec2 point, tangent;
        locate(path, f, point, tangent);
        if (f.path.empty()) {
            // Ebeveynin yolu: yerel uzay = takipçinin Transform'u.
            auto& t = reg.get<TransformComponent>(e);
            t.position.x = point.x;
            t.position.y = point.y;
            if (f.rotate) t.rotation.z = glm::degrees(std::atan2(tangent.y, tangent.x));
        } else {
            const Hierarchy::World world = Hierarchy::world(reg, pathE);
            const glm::vec2 at = world.apply(point);
            if (f.rotate) {
                const glm::vec2 dir = world.applyVector(tangent);
                Hierarchy::setWorldPose(reg, e, at, glm::degrees(std::atan2(dir.y, dir.x)));
            } else {
                Hierarchy::setWorldPosition(reg, e, at);
            }
        }
    }
}

} // namespace PathFollow
