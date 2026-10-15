#include "Physics/PhysicsQuery.h"
#include "Physics/PhysicsWorld.h"
#include "Scene/Scene.h"
#include "Scene/Hierarchy.h"
#include "Core/MathUtils.h"

#include <algorithm>
#include <cmath>

namespace {

// Box2D gövdesinin userData'sında entity saklanır (PhysicsWorld yazar).
// DİKKAT: entity 0 nullptr olarak kodlanır — bu yüzden "userData boşsa isabet
// yok" DEMEK YANLIŞ olur. Bunun yerine çözülen handle registry'de doğrulanır.
entt::entity entityOfShape(b2ShapeId shape, const entt::registry& reg) {
    if (!b2Shape_IsValid(shape)) return entt::null;
    const b2BodyId body = b2Shape_GetBody(shape);
    if (!b2Body_IsValid(body)) return entt::null;
    const entt::entity e = static_cast<entt::entity>(
        reinterpret_cast<std::uintptr_t>(b2Body_GetUserData(body)));
    return reg.valid(e) ? e : entt::null;
}

b2QueryFilter makeFilter(std::uint16_t mask) {
    b2QueryFilter filter = b2DefaultQueryFilter();
    filter.categoryBits = CollisionLayer::All;
    filter.maskBits     = mask;
    return filter;
}

// Sahnenin fizik dünyası yoksa sorgular sessizce boş sonuç döndürür; oyun
// kodu her çağrıda hasPhysics() kontrolü yazmak zorunda kalmaz.
b2WorldId worldOf(Scene& scene) {
    PhysicsWorld* world = scene.getPhysicsWorld();
    return world ? world->getWorldId() : b2_nullWorldId;
}

struct OverlapContext {
    std::vector<entt::entity>* out = nullptr;
    const entt::registry* registry = nullptr;
    entt::entity ignore = entt::null;
    // Kaba (broadphase) AABB sonucunu kesinleştirmek için sorgu kutusu.
    glm::vec2 queryMin{0.f}, queryMax{0.f};
    bool circle = false;
    glm::vec2 circleCenter{0.f};
    float circleRadius = 0.f;
};

bool collectOverlap(b2ShapeId shapeId, void* rawContext) {
    auto* ctx = static_cast<OverlapContext*>(rawContext);
    const entt::entity e = entityOfShape(shapeId, *ctx->registry);
    if (e == entt::null || e == ctx->ignore) return true;

    // b2World_OverlapAABB yalnız OLASI örtüşmeleri verir; şeklin gerçek
    // AABB'siyle kesin bir test yapıp yanlış pozitifleri eliyoruz.
    const b2AABB aabb = b2Shape_GetAABB(shapeId);
    const glm::vec2 shapeMin = PhysicsWorld::toPixelsVec(aabb.lowerBound);
    const glm::vec2 shapeMax = PhysicsWorld::toPixelsVec(aabb.upperBound);

    if (ctx->circle) {
        // Daire merkezinin şekil AABB'sine en yakın noktası yarıçap içinde mi?
        const float cx = std::clamp(ctx->circleCenter.x, shapeMin.x, shapeMax.x);
        const float cy = std::clamp(ctx->circleCenter.y, shapeMin.y, shapeMax.y);
        if (Math::distanceSquared({cx, cy}, ctx->circleCenter) >
            ctx->circleRadius * ctx->circleRadius)
            return true;
    } else {
        if (shapeMax.x < ctx->queryMin.x || shapeMin.x > ctx->queryMax.x ||
            shapeMax.y < ctx->queryMin.y || shapeMin.y > ctx->queryMax.y)
            return true;
    }

    // Aynı entity'nin birden çok şekli olabilir; tekrar ekleme.
    if (std::find(ctx->out->begin(), ctx->out->end(), e) == ctx->out->end())
        ctx->out->push_back(e);
    return true;   // taramaya devam
}

std::vector<entt::entity> overlapAABBInternal(Scene& scene,
                                              const glm::vec2& center,
                                              const glm::vec2& halfSize,
                                              std::uint16_t mask,
                                              entt::entity ignore,
                                              bool asCircle, float radius) {
    std::vector<entt::entity> result;
    const b2WorldId world = worldOf(scene);
    if (!b2World_IsValid(world)) return result;

    b2AABB aabb;
    aabb.lowerBound = PhysicsWorld::toMetersVec(center - halfSize);
    aabb.upperBound = PhysicsWorld::toMetersVec(center + halfSize);

    OverlapContext ctx;
    ctx.out      = &result;
    ctx.registry = &scene.getRegistry();
    ctx.ignore   = ignore;
    ctx.queryMin = center - halfSize;
    ctx.queryMax = center + halfSize;
    ctx.circle = asCircle;
    ctx.circleCenter = center;
    ctx.circleRadius = radius;

    b2World_OverlapAABB(world, aabb, makeFilter(mask), collectOverlap, &ctx);
    return result;
}

// Işın taraması bağlamı. b2World_CastRayClosest özel filtre kabul etmediği
// için ham b2World_CastRay + kendi geri çağrımızı kullanıyoruz; böylece
// SENSÖRLERİ ve istenen entity'yi eleyebiliyoruz.
//
// Sensörleri elemek kritik: coin/tetik gibi sensör collider'lar katı yüzey
// değildir. Elenmezlerse oyuncu havada bir coin'in üstünde "zeminde" sayılır
// ve orada zıplayabilirdi.
struct CastContext {
    const entt::registry* registry = nullptr;
    entt::entity ignore = entt::null;
    bool includeSensors = false;
    Physics::RayHit best;
};

float castCallback(b2ShapeId shapeId, b2Vec2 point, b2Vec2 normal,
                   float fraction, void* rawContext) {
    auto* ctx = static_cast<CastContext*>(rawContext);

    if (!ctx->includeSensors && b2Shape_IsSensor(shapeId))
        return -1.f;   // bu şekli yok say, taramaya devam et

    const entt::entity e = entityOfShape(shapeId, *ctx->registry);
    if (e == entt::null || e == ctx->ignore)
        return -1.f;

    ctx->best.hit    = true;
    ctx->best.entity = e;
    ctx->best.point  = PhysicsWorld::toPixelsVec(point);
    ctx->best.normal = { normal.x, normal.y };
    ctx->best.distance = fraction;   // şimdilik oran; aşağıda piksele çevrilir
    return fraction;                 // ışını buraya kırp → en yakını bul
}

Physics::RayHit castInternal(Scene& scene, const glm::vec2& from,
                            const glm::vec2& to, std::uint16_t mask,
                            entt::entity ignore, bool includeSensors = false) {
    Physics::RayHit result;
    const b2WorldId world = worldOf(scene);
    if (!b2World_IsValid(world)) return result;

    const glm::vec2 delta = to - from;
    const float length = glm::length(delta);
    if (length < 1e-4f) return result;

    CastContext ctx;
    ctx.registry = &scene.getRegistry();
    ctx.ignore = ignore;
    ctx.includeSensors = includeSensors;

    b2World_CastRay(world, PhysicsWorld::toMetersVec(from),
                    PhysicsWorld::toMetersVec(delta), makeFilter(mask),
                    castCallback, &ctx);

    result = ctx.best;
    if (result.hit) result.distance *= length;   // oran → piksel
    return result;
}

// Entity'nin collider'ından yarı-boyut ve merkez kayması (dünya pikseli).
// Box2D şekli nesnenin dünya ölçeğiyle kurulur; burada da aynı ölçek
// uygulanır (büyütülmüş oyuncuda zemin ışını gövdenin içinden başlamasın).
// Collider yoksa sprite'a bakar.
bool colliderHalfExtents(entt::registry& reg, entt::entity e, glm::vec2& outHalf,
                         glm::vec2& outOffset) {
    const glm::vec2 s = glm::abs(Hierarchy::world(reg, e).scale());
    if (auto* box = reg.try_get<BoxColliderComponent>(e)) {
        outHalf   = glm::abs(box->size) * 0.5f * s;
        outOffset = box->offset * s;
        return true;
    }
    if (auto* cap = reg.try_get<CapsuleColliderComponent>(e)) {
        const float r = std::abs(cap->radius), h = std::abs(cap->height) * 0.5f;
        outHalf   = cap->horizontal ? glm::vec2{ std::max(h, r) * s.x, r * s.y }
                                    : glm::vec2{ r * s.x, std::max(h, r) * s.y };
        outOffset = cap->offset * s;
        return true;
    }
    if (auto* circle = reg.try_get<CircleColliderComponent>(e)) {
        const float r = std::abs(circle->radius) * std::max(s.x, s.y);
        outHalf   = { r, r };
        outOffset = circle->offset * s;
        return true;
    }
    if (auto* poly = reg.try_get<PolygonColliderComponent>(e); poly && !poly->points.empty()) {
        glm::vec2 lo = poly->points.front(), hi = lo;
        for (const glm::vec2& p : poly->points) { lo = glm::min(lo, p); hi = glm::max(hi, p); }
        outHalf   = (hi - lo) * 0.5f * s;
        outOffset = (hi + lo) * 0.5f * s;
        return true;
    }
    if (auto* sprite = reg.try_get<SpriteComponent>(e)) {
        outHalf   = glm::abs(sprite->size) * 0.5f * s;
        outOffset = { 0.f, 0.f };
        return true;
    }
    return false;
}

}  // namespace

namespace Physics {

RayHit raycast(Scene& scene, const glm::vec2& from, const glm::vec2& to,
               std::uint16_t mask) {
    return castInternal(scene, from, to, mask, entt::null);
}

RayHit raycastDirection(Scene& scene, const glm::vec2& origin,
                        const glm::vec2& direction, float length,
                        std::uint16_t mask) {
    return castInternal(scene, origin,
                        origin + Math::normalizedOrZero(direction) * length,
                        mask, entt::null);
}

RayHit raycastIgnoring(Scene& scene, const glm::vec2& from, const glm::vec2& to,
                       entt::entity ignore, std::uint16_t mask) {
    return castInternal(scene, from, to, mask, ignore);
}

std::vector<entt::entity> overlapBox(Scene& scene, const glm::vec2& center,
                                     const glm::vec2& halfSize,
                                     std::uint16_t mask) {
    return overlapAABBInternal(scene, center, glm::abs(halfSize), mask,
                               entt::null, /*asCircle*/ false, 0.f);
}

std::vector<entt::entity> overlapCircle(Scene& scene, const glm::vec2& center,
                                        float radius, std::uint16_t mask) {
    const float r = std::abs(radius);
    return overlapAABBInternal(scene, center, {r, r}, mask, entt::null,
                               /*asCircle*/ true, r);
}

entt::entity pointQuery(Scene& scene, const glm::vec2& point,
                        std::uint16_t mask) {
    // Sıfır boyutlu AABB bazı ağaç uygulamalarında hiçbir şey döndürmez;
    // yarım pikselik bir kutu güvenli ve pratikte aynı sonucu verir.
    std::vector<entt::entity> hits =
        overlapAABBInternal(scene, point, {0.5f, 0.5f}, mask, entt::null,
                            /*asCircle*/ false, 0.f);
    return hits.empty() ? entt::null : hits.front();
}

bool isOnFloor(Scene& scene, entt::entity entity, float probeDistance,
               std::uint16_t mask) {
    entt::registry& reg = scene.getRegistry();
    if (!reg.valid(entity)) return false;

    auto* transform = reg.try_get<TransformComponent>(entity);
    if (!transform) return false;

    // Yükselirken zeminde sayılmak çift zıplamaya yol açar.
    if (auto* rb = reg.try_get<RigidBodyComponent>(entity)) {
        if (rb->runtimeBody) {
            const b2BodyId body = *static_cast<b2BodyId*>(rb->runtimeBody);
            if (b2Body_IsValid(body) && b2Body_GetLinearVelocity(body).y > 0.5f)
                return false;
        }
    }

    glm::vec2 half{16.f, 16.f}, offset{0.f, 0.f};
    colliderHalfExtents(reg, entity, half, offset);

    const glm::vec2 center = Hierarchy::world(reg, entity).position + offset;
    const float bottom = center.y - half.y;
    const float probe  = std::max(probeDistance, 0.5f);

    // Üç ışın: sol kenar, orta, sağ kenar. Tek ışın kenarda boşluğa denk
    // gelip "havadayım" derdi (platform kenarında zıplayamama hatası).
    const float inset = std::max(half.x - 2.f, 0.f);
    const float xs[3] = {center.x - inset, center.x, center.x + inset};
    for (float x : xs) {
        const RayHit hit = raycastIgnoring(scene, {x, bottom + 1.f},
                                           {x, bottom - probe}, entity, mask);
        if (hit) return true;
    }
    return false;
}

bool isOnWall(Scene& scene, entt::entity entity, float direction,
              float probeDistance, std::uint16_t mask) {
    entt::registry& reg = scene.getRegistry();
    if (!reg.valid(entity)) return false;
    auto* transform = reg.try_get<TransformComponent>(entity);
    if (!transform) return false;

    glm::vec2 half{16.f, 16.f}, offset{0.f, 0.f};
    colliderHalfExtents(reg, entity, half, offset);

    const glm::vec2 center = Hierarchy::world(reg, entity).position + offset;
    const float sign  = direction >= 0.f ? 1.f : -1.f;
    const float edge  = center.x + sign * half.x;
    const float probe = std::max(probeDistance, 0.5f);

    const float inset = std::max(half.y - 2.f, 0.f);
    const float ys[3] = {center.y - inset, center.y, center.y + inset};
    for (float y : ys) {
        const RayHit hit = raycastIgnoring(scene, {edge - sign, y},
                                           {edge + sign * probe, y}, entity, mask);
        if (hit) return true;
    }
    return false;
}

}  // namespace Physics
