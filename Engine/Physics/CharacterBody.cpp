#include "Physics/CharacterBody.h"
#include "Physics/PhysicsWorld.h"
#include "Scene/Components/Components.h"
#include "Scene/Hierarchy.h"
#include "Scene/Scene.h"
#include <box2d/box2d.h>
#include <glm/glm.hpp>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <vector>

namespace Physics {
namespace {

constexpr float kPixelsPerMeter = PhysicsWorld::PIXELS_PER_METER;
inline b2Vec2 toMeters(const glm::vec2& p) { return { p.x / kPixelsPerMeter, p.y / kPixelsPerMeter }; }
inline glm::vec2 toPixels(const b2Vec2& m) { return { m.x * kPixelsPerMeter, m.y * kPixelsPerMeter }; }

// Karakterin şekli: karakter merkezine göre iki merkez + yarıçap (metre) ve
// çarpıştırıcısının katmanları.
struct MoverShape {
    b2Vec2 c1{}, c2{};
    float radius = 0.f;
    b2QueryFilter filter = b2DefaultQueryFilter();
};

bool moverShape(entt::registry& reg, entt::entity e, MoverShape& out) {
    const glm::vec2 s = glm::abs(Hierarchy::world(reg, e).scale());
    auto fromAxis = [&](glm::vec2 offset, float halfSegment, float radius, bool horizontal) {
        const b2Vec2 c = toMeters(offset);
        const b2Vec2 d = horizontal ? b2Vec2{ halfSegment / kPixelsPerMeter, 0.f }
                                    : b2Vec2{ 0.f, halfSegment / kPixelsPerMeter };
        out.c1 = b2Sub(c, d);
        out.c2 = b2Add(c, d);
        // Box2D karakter yarıçapı en az 2 × linearSlop olmalı.
        out.radius = std::max(radius / kPixelsPerMeter, 0.02f);
        if (b2DistanceSquared(out.c1, out.c2) < 1e-8f) out.c2.y += 1e-4f;   // daire
    };
    auto setFilter = [&](std::uint16_t category, std::uint16_t mask) {
        out.filter.categoryBits = category;
        out.filter.maskBits = mask;
    };
    if (const auto* c = reg.try_get<CapsuleColliderComponent>(e)) {
        const float along = c->horizontal ? s.x : s.y;
        const float across = c->horizontal ? s.y : s.x;
        const float r = std::abs(c->radius) * across;
        fromAxis(c->offset * s, std::max(0.f, std::abs(c->height) * along * 0.5f - r), r, c->horizontal);
        setFilter(c->categoryBits, c->maskBits);
        return true;
    }
    if (const auto* b = reg.try_get<BoxColliderComponent>(e)) {
        // Kutu, köşeleri yuvarlatılmış bir kapsülle temsil edilir: karo
        // kenarlarına takılmaz.
        const float hw = std::abs(b->size.x) * s.x * 0.5f;
        const float hh = std::abs(b->size.y) * s.y * 0.5f;
        if (hh >= hw) fromAxis(b->offset * s, hh - hw, hw, false);
        else          fromAxis(b->offset * s, hw - hh, hh, true);
        setFilter(b->categoryBits, b->maskBits);
        return true;
    }
    if (const auto* c = reg.try_get<CircleColliderComponent>(e)) {
        fromAxis(c->offset * s, 0.f, std::abs(c->radius) * std::max(s.x, s.y), false);
        setFilter(c->categoryBits, c->maskBits);
        return true;
    }
    return false;
}

struct Query {
    b2BodyId self{};
    b2Vec2   motion{};                    // bu adımdaki hareket (tek yönlü platform kararı)
    float     fraction = 1.f;             // süpürme sonucu
    b2Vec2    normal{};
    b2ShapeId shape = b2_nullShapeId;
    std::vector<b2CollisionPlane> planes; // temas yüzeyleri
    std::vector<b2ShapeId> planeShapes;
};

// Atlanan şekiller: karakterin kendisi, tetikler; tek yönlü platformlarda
// alttan/yandan gelinen ya da yukarı giderken içinden geçilen temaslar.
bool ignored(const Query& q, b2ShapeId shape, b2Vec2 normal) {
    if (B2_ID_EQUALS(b2Shape_GetBody(shape), q.self)) return true;
    if (b2Shape_IsSensor(shape)) return true;
    if (PhysicsWorld::isOneWayShape(shape)) {
        const b2Vec2 up = b2RotateVector(b2Body_GetRotation(b2Shape_GetBody(shape)), { 0.f, 1.f });
        if (b2Dot(normal, up) < 0.5f) return true;
        if (b2Dot(q.motion, up) > 1e-6f) return true;
    }
    return false;
}

float castCallback(b2ShapeId shape, b2Vec2, b2Vec2 normal, float fraction, void* context) {
    auto* q = static_cast<Query*>(context);
    // Başta değen şekil süpürmeyi durdurmaz; onu yüzey çözücü ele alır
    // (Box2D'nin b2World_CastMover'ı da böyle yapar).
    if (fraction <= 0.f || ignored(*q, shape, normal)) return -1.f;
    if (fraction < q->fraction) {
        q->fraction = fraction;
        q->normal = normal;
        q->shape = shape;
    }
    return fraction;
}

bool planeCallback(b2ShapeId shape, const b2PlaneResult* result, void* context) {
    auto* q = static_cast<Query*>(context);
    if (!result->hit || ignored(*q, shape, result->plane.normal)) return true;
    q->planes.push_back({ result->plane, FLT_MAX, 0.f, true });
    q->planeShapes.push_back(shape);
    return true;
}

b2Capsule capsuleAt(const MoverShape& m, b2Vec2 p, float grow = 0.f) {
    return { b2Add(p, m.c1), b2Add(p, m.c2), m.radius + grow };
}

// p'den delta kadar süpürür; engel varsa ona kadarki oran (0..1).
float sweep(b2WorldId world, const MoverShape& m, b2Vec2 p, b2Vec2 delta, Query& q) {
    q.fraction = 1.f;
    q.shape = b2_nullShapeId;
    const b2Capsule c = capsuleAt(m, p);
    const b2Vec2 points[2] = { c.center1, c.center2 };
    const b2ShapeProxy proxy = b2MakeProxy(points, 2, c.radius);
    b2World_CastShape(world, &proxy, delta, m.filter, castCallback, &q);
    return q.fraction;
}

void collectPlanes(b2WorldId world, const MoverShape& m, b2Vec2 p, float grow, Query& q) {
    q.planes.clear();
    q.planeShapes.clear();
    const b2Capsule c = capsuleAt(m, p, grow);
    b2World_CollideMover(world, &c, m.filter, planeCallback, &q);
}

} // namespace

bool moveAndSlide(Scene& scene, entt::entity e, float dt) {
    auto& reg = scene.getRegistry();
    if (!reg.valid(e) || !(dt > 0.f)) return false;
    auto* cb = reg.try_get<CharacterBodyComponent>(e);
    if (!cb) return false;
    const glm::vec2 up{ 0.f, 1.f };
    const bool wasOnFloor = cb->onFloor;

    PhysicsWorld* pw = scene.getPhysicsWorld();
    auto* rb = reg.try_get<RigidBodyComponent>(e);
    MoverShape shape;
    const bool physical = pw && rb && rb->runtimeBody &&
                          b2Body_IsValid(*static_cast<b2BodyId*>(rb->runtimeBody)) &&
                          moverShape(reg, e, shape);

    // Havadayken yerçekimi.
    if (cb->gravityScale != 0.f && !wasOnFloor) {
        const glm::vec2 g = pw ? toPixels(b2World_GetGravity(pw->getWorldId()))
                               : scene.settings().gravity;
        cb->velocity += g * cb->gravityScale * dt;
    }

    glm::vec2 motion = cb->velocity * dt;
    if (wasOnFloor) {
        // Eğimde durma: zemindeyken aşağı yönlü bileşen kaydırmaz (yapışma payı
        // tutar). Hareketli platform karakteri üstünde taşır.
        if (cb->stopOnSlope && glm::dot(motion, up) < 0.f) motion -= up * glm::dot(motion, up);
        motion += cb->platformVelocity * dt;
    }

    const glm::vec2 startPx = Hierarchy::world(reg, e).position;
    if (!physical) {
        Hierarchy::setWorldPosition(reg, e, startPx + motion);
        cb->onFloor = cb->onWall = cb->onCeiling = false;
        return false;
    }

    const b2WorldId world = pw->getWorldId();
    const b2BodyId self = *static_cast<b2BodyId*>(rb->runtimeBody);
    Query q;
    q.self = self;
    q.motion = toMeters(motion);

    // Box2D karakter örneğinin döngüsü: bulunulan yerdeki temas yüzeylerini
    // topla → hedefe giden, yüzeylere girmeyen ötelemeyi çöz → onu süpür ve
    // yeni bir engelde dur → tekrarla.
    b2Vec2 p = toMeters(startPx);
    const b2Vec2 target = b2Add(p, toMeters(motion));
    bool hitSomething = false;
    for (int iteration = 0; iteration < 5; ++iteration) {
        collectPlanes(world, shape, p, 0.f, q);
        const b2PlaneSolverResult solved = b2SolvePlanes(b2Sub(target, p), q.planes.data(),
                                                         static_cast<int>(q.planes.size()));
        for (const b2CollisionPlane& plane : q.planes)
            if (plane.push > 0.f) hitSomething = true;
        const float fraction = sweep(world, shape, p, solved.translation, q);
        const b2Vec2 delta = b2MulSV(fraction, solved.translation);
        p = b2Add(p, delta);
        if (fraction < 1.f) {
            hitSomething = true;
            // Dinamik gövdeleri it (Godot'ta script'in elle yaptığı iş).
            if (cb->pushForce > 0.f && b2Shape_IsValid(q.shape)) {
                const b2BodyId other = b2Shape_GetBody(q.shape);
                const float into = -b2Dot(toMeters(cb->velocity), q.normal);
                if (b2Body_GetType(other) == b2_dynamicBody && into > 0.f)
                    b2Body_ApplyLinearImpulseToCenter(
                        other, b2MulSV(-into * cb->pushForce * b2Body_GetMass(other) * 0.5f, q.normal),
                        true);
            }
        }
        if (b2LengthSquared(delta) < 1e-8f) break;
    }

    // Son konumdaki temaslar (1 px pay): zemin, duvar, tavan.
    const float cosFloor = std::cos(glm::radians(std::clamp(cb->floorMaxAngle, 0.f, 89.f)));
    cb->onFloor = cb->onWall = cb->onCeiling = false;
    cb->wallNormal = { 0.f, 0.f };
    cb->platformVelocity = { 0.f, 0.f };
    b2ShapeId floorShape = b2_nullShapeId;
    q.motion = { 0.f, 0.f };
    collectPlanes(world, shape, p, 1.f / kPixelsPerMeter, q);
    for (size_t i = 0; i < q.planes.size(); ++i) {
        const b2Vec2 n = q.planes[i].plane.normal;
        if (n.y >= cosFloor) {
            if (!cb->onFloor || n.y > cb->floorNormal.y) {
                cb->floorNormal = { n.x, n.y };
                floorShape = q.planeShapes[i];
            }
            cb->onFloor = true;
        } else if (n.y <= -cosFloor) {
            cb->onCeiling = true;
        } else {
            cb->onWall = true;
            cb->wallNormal = { n.x, n.y };
        }
    }

    // Zemine yapışma: az önce zemindeydi, zıplamıyor; yokuş aşağı inerken
    // altındaki zemine kadar indir (rampadan "uçmasın").
    if (!cb->onFloor && wasOnFloor && glm::dot(cb->velocity, up) <= 0.f && cb->floorSnap > 0.f) {
        const b2Vec2 down = toMeters(-up * cb->floorSnap);
        q.motion = down;
        const float fraction = sweep(world, shape, p, down, q);
        if (fraction < 1.f && q.normal.y >= cosFloor) {
            p = b2Add(p, b2MulSV(fraction, down));
            cb->onFloor = true;
            cb->floorNormal = { q.normal.x, q.normal.y };
            floorShape = q.shape;
        }
    }

    // Hız: temas yüzeylerine doğru bileşen kırpılır (yere inince düşme hızı,
    // tavana çarpınca zıplama hızı, duvara çarpınca yatay hız sıfırlanır).
    glm::vec2& v = cb->velocity;
    if (cb->onFloor && glm::dot(v, cb->floorNormal) < 0.f)
        v -= cb->floorNormal * glm::dot(v, cb->floorNormal);
    if (cb->onCeiling && v.y > 0.f) v.y = 0.f;
    if (cb->onWall && glm::dot(v, cb->wallNormal) < 0.f)
        v -= cb->wallNormal * glm::dot(v, cb->wallNormal);
    if (cb->onFloor && b2Shape_IsValid(floorShape)) {
        const b2BodyId floorBody = b2Shape_GetBody(floorShape);
        if (b2Body_GetType(floorBody) != b2_staticBody)
            cb->platformVelocity = toPixels(b2Body_GetLinearVelocity(floorBody));
    }

    // Gövde ve dönüşüm yeni konuma. Kinematik gövde ışınlanır, hızı sıfır
    // kalır ki sonraki fizik adımı onu bir daha taşımasın.
    b2Body_SetTransform(self, p, b2Body_GetRotation(self));
    b2Body_SetLinearVelocity(self, { 0.f, 0.f });
    Hierarchy::setWorldPosition(reg, e, toPixels(p));
    return hitSomething;
}

} // namespace Physics
