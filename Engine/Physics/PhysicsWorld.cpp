#include "Scene/RenderChanges.h"
#include "Physics/PhysicsWorld.h"
#include "Scene/Scene.h"
#include "Scene/Hierarchy.h"
#include "Scene/Components/Components.h"
#include "Core/Types.h"
#include "Core/JobSystem.h"
#include "Core/Geometry.h"
#include <glm/gtc/constants.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  Box2D v3 notları:
//  - Tüm "Id" tipleri by-value geçilir (b2WorldId, b2BodyId, b2ShapeId).
//  - userData için b2BodyDef::userData (void*) kullanılır; entity'i pointer gibi kaydediyoruz.
//  - Contact listener yok: her step sonrası b2World_GetContactEvents() ile olayları çekeriz.
// ══════════════════════════════════════════════════════════════════════════════

// Entity -> void* (userData) - handle'ı 64-bit pointer slot'una sığdır
static inline void* entityToUserData(entt::entity e) {
    return reinterpret_cast<void*>(static_cast<std::uintptr_t>(e));
}
static inline entt::entity userDataToEntity(void* ud) {
    return static_cast<entt::entity>(reinterpret_cast<std::uintptr_t>(ud));
}

// Tek yönlü platform şekillerinin userData işareti (adresi önemli, değeri değil).
static int s_oneWayTag = 0;
static inline void* oneWayTag() { return &s_oneWayTag; }

// Birden çok Box2D şekli üreten bileşenlerin (çokgen, kenar) çalışma zamanı listesi.
using ShapeList = std::vector<b2ShapeId>;
static void freeShapeList(void*& runtime) {
    delete static_cast<ShapeList*>(runtime);
    runtime = nullptr;
}

// Tek yönlü platform: temas yalnız diğer gövde platformun "üstünde" iken
// (platformun yukarı yönüne göre) kurulur; alttan gelen geçer. Box2D'nin
// iş parçacıklarından çağrılır: yalnız okur, dünyayı değiştirmez.
static bool preSolveOneWay(b2ShapeId shapeA, b2ShapeId shapeB, b2Manifold* manifold, void*) {
    const bool aOneWay = b2Shape_GetUserData(shapeA) == oneWayTag();
    const bool bOneWay = b2Shape_GetUserData(shapeB) == oneWayTag();
    if (aOneWay == bOneWay) return true;          // ikisi de değil (ya da ikisi de)
    const b2ShapeId platform = aOneWay ? shapeA : shapeB;
    const b2Rot rot = b2Body_GetRotation(b2Shape_GetBody(platform));
    const b2Vec2 up = b2RotateVector(rot, { 0.f, 1.f });
    // Normal A'dan B'ye: platform A ise diğeri normal yönünde olmalı.
    const b2Vec2 n = aOneWay ? manifold->normal : b2Neg(manifold->normal);
    return b2Dot(n, up) > 0.5f;
}

// Çokgen dışbükey mi (kendini kesmeyen, yön fark etmez)?
static bool isConvex(const std::vector<b2Vec2>& p) {
    const size_t n = p.size();
    if (n < 3) return false;
    int sign = 0;
    for (size_t i = 0; i < n; ++i) {
        const b2Vec2 a = p[i], b = p[(i + 1) % n], c = p[(i + 2) % n];
        const float cross = (b.x - a.x) * (c.y - b.y) - (b.y - a.y) * (c.x - b.x);
        if (std::abs(cross) < 1e-9f) continue;
        const int s = cross > 0.f ? 1 : -1;
        if (sign == 0) sign = s;
        else if (s != sign) return false;
    }
    return sign != 0;
}

bool PhysicsWorld::isOneWayShape(b2ShapeId shape) {
    return b2Shape_IsValid(shape) && b2Shape_GetUserData(shape) == oneWayTag();
}

// ──────────────────────────────────────────────────────────────────────────────

static int  s_parallelBodyThreshold = 128;
static bool s_scriptPixelUnits = true;   // Script API hız birimi: piksel/sn
static PhysicsWorld::SubstepHook s_substepHook = nullptr;   // script onFixedUpdate (Runtime)
static bool s_inFixedStep = false;       // adım kancası çalışıyor
static bool s_interpolation = true;      // proje ayarı: çizimde fizik interpolasyonu

PhysicsWorld::PhysicsWorld() {
    b2WorldDef def = b2DefaultWorldDef();
    def.gravity = { 0.f, -9.81f };
    // Çok iş parçacıklı çözücü: Box2D işini motorun ortak havuzuna dağıtır.
    // İşçi sayısı = havuz + ana iş parçacığı (Box2D yalnız ana iş parçacığından
    // adımlanır; ana iş parçacığı 0 numaralı işçidir).
    const std::uint32_t workers = JobSystem::get().workerCount();
    if (workers > 1) {
        def.workerCount     = static_cast<int>(workers);
        def.enqueueTask     = &PhysicsWorld::enqueueTask;
        def.finishTask      = &PhysicsWorld::finishTask;
        def.userTaskContext = this;
    }
    m_worldId = b2CreateWorld(&def);
    b2World_SetPreSolveCallback(m_worldId, &preSolveOneWay, nullptr);
    LOG_INFO("PhysicsWorld (Box2D v3) created — " << workers << " işçi.");
}

PhysicsWorld::~PhysicsWorld() {
    // Heap'te tuttuğumuz b2BodyId/b2ShapeId handle'larını temizle
    if (m_scene) {
        auto& reg = m_scene->getRegistry();
        // Önce sinyaller: aşağıdaki temizlik silme kancalarını tetiklemesin.
        connectSignals(reg, false);
        reg.view<RigidBodyComponent>().each([](auto& rb) {
            if (rb.runtimeBody) {
                delete static_cast<b2BodyId*>(rb.runtimeBody);
                rb.runtimeBody = nullptr;
            }
            });
        reg.view<BoxColliderComponent>().each([](auto& col) {
            if (col.runtimeFixture) {
                delete static_cast<b2ShapeId*>(col.runtimeFixture);
                col.runtimeFixture = nullptr;
            }
            });
        reg.view<CircleColliderComponent>().each([](auto& col) {
            if (col.runtimeFixture) {
                delete static_cast<b2ShapeId*>(col.runtimeFixture);
                col.runtimeFixture = nullptr;
            }
            });
        reg.view<CapsuleColliderComponent>().each([](auto& col) {
            delete static_cast<b2ShapeId*>(col.runtimeFixture);
            col.runtimeFixture = nullptr;
            });
        reg.view<PolygonColliderComponent>().each([](auto& col) { freeShapeList(col.runtimeShapes); });
        reg.view<ChainColliderComponent>().each([](auto& col) { freeShapeList(col.runtimeShapes); });
        reg.view<JointComponent>().each([](auto& j) {
            delete static_cast<b2JointId*>(j.runtimeJoint);
            j.runtimeJoint = nullptr;
            });
    }

    if (B2_IS_NON_NULL(m_worldId)) {
        b2DestroyWorld(m_worldId);
        m_worldId = b2_nullWorldId;
    }
    LOG_INFO("PhysicsWorld destroyed.");
}

// ── Box2D görev köprüsü ─────────────────────────────────────────────────────
// Küçük dünyada (m_serialStep) iş anında, çağıranda seri çalıştırılır ve
// nullptr döner — Box2D bunu "seri çalıştı, finish gerekmez" diye yorumlar.
// Çözücünün işçi görevleri sırayla seri çalışınca da doğru sonuç verir: ilk
// görev (sürücü) bütün aşamaları kendisi bitirir, diğerleri hemen çıkar.
void* PhysicsWorld::enqueueTask(void (*task)(int, int, std::uint32_t, void*), int itemCount,
                                int minRange, void* taskContext, void* userContext) {
    auto* world = static_cast<PhysicsWorld*>(userContext);
    if (world->m_serialStep) {
        task(0, itemCount, 0, taskContext);
        return nullptr;
    }
    return JobSystem::get().enqueue(task, taskContext, itemCount, minRange);
}

void PhysicsWorld::finishTask(void* userTask, void*) {
    JobSystem::get().finish(static_cast<JobSystem::Task*>(userTask));
}

void PhysicsWorld::setGravity(const glm::vec2& g) {
    // g piksel/s² biriminde → metre/s² çevir
    b2World_SetGravity(m_worldId, { g.x / PIXELS_PER_METER, g.y / PIXELS_PER_METER });
}

// ──────────────────────────────────────────────────────────────────────────────
void PhysicsWorld::bindScene(Scene* scene) {
    if (!scene) {
        LOG_WARN("PhysicsWorld::bindScene null scene ignored.");
        return;
    }
    m_scene = scene;

    auto& reg = scene->getRegistry();
    auto view = reg.view<TransformComponent, RigidBodyComponent>();
    m_binding = true;              // eklemler bütün gövdeler kurulunca, bir kez
    for (auto e : view) {
        createBodyForEntity(e);
    }
    m_binding = false;
    createPendingJoints();

    // Oyun sırasında eklenen gövde ve çarpıştırıcılar (spawn edilen mermi,
    // script'in eklediği Fizik Gövdesi) bir sonraki adımda kurulur;
    // kaldırılanların Box2D tarafı hemen kaldırılır.
    connectSignals(reg, true);

    LOG_INFO("PhysicsWorld bound to scene: " << scene->getName());
}

void PhysicsWorld::connectSignals(entt::registry& reg, bool connect) {
    if (!connect) {
        reg.on_construct<RigidBodyComponent>().disconnect(this);
        reg.on_construct<BoxColliderComponent>().disconnect(this);
        reg.on_construct<CircleColliderComponent>().disconnect(this);
        reg.on_construct<CapsuleColliderComponent>().disconnect(this);
        reg.on_construct<PolygonColliderComponent>().disconnect(this);
        reg.on_construct<ChainColliderComponent>().disconnect(this);
        reg.on_construct<JointComponent>().disconnect(this);
        reg.on_destroy<RigidBodyComponent>().disconnect(this);
        reg.on_destroy<BoxColliderComponent>().disconnect(this);
        reg.on_destroy<CircleColliderComponent>().disconnect(this);
        reg.on_destroy<CapsuleColliderComponent>().disconnect(this);
        reg.on_destroy<PolygonColliderComponent>().disconnect(this);
        reg.on_destroy<ChainColliderComponent>().disconnect(this);
        reg.on_destroy<JointComponent>().disconnect(this);
        return;
    }
    reg.on_construct<RigidBodyComponent>().connect<&PhysicsWorld::onBodyComponentAdded>(*this);
    reg.on_construct<BoxColliderComponent>().connect<&PhysicsWorld::onBodyComponentAdded>(*this);
    reg.on_construct<CircleColliderComponent>().connect<&PhysicsWorld::onBodyComponentAdded>(*this);
    reg.on_construct<CapsuleColliderComponent>().connect<&PhysicsWorld::onBodyComponentAdded>(*this);
    reg.on_construct<PolygonColliderComponent>().connect<&PhysicsWorld::onBodyComponentAdded>(*this);
    reg.on_construct<ChainColliderComponent>().connect<&PhysicsWorld::onBodyComponentAdded>(*this);
    // Oyun sırasında eklenen eklem bir sonraki adımda kurulur.
    reg.on_construct<JointComponent>().connect<&PhysicsWorld::onBodyComponentAdded>(*this);
    reg.on_destroy<RigidBodyComponent>().connect<&PhysicsWorld::onRigidBodyRemoved>(*this);
    reg.on_destroy<BoxColliderComponent>().connect<&PhysicsWorld::onBoxRemoved>(*this);
    reg.on_destroy<CircleColliderComponent>().connect<&PhysicsWorld::onCircleRemoved>(*this);
    reg.on_destroy<CapsuleColliderComponent>().connect<&PhysicsWorld::onCapsuleRemoved>(*this);
    reg.on_destroy<PolygonColliderComponent>().connect<&PhysicsWorld::onPolygonRemoved>(*this);
    reg.on_destroy<ChainColliderComponent>().connect<&PhysicsWorld::onChainRemoved>(*this);
    reg.on_destroy<JointComponent>().connect<&PhysicsWorld::onJointRemoved>(*this);
}

namespace {
// Tek şekilli çarpıştırıcının Box2D şeklini ve tanıtıcısını bırakır.
void releaseShape(void*& handle) {
    if (!handle) return;
    auto* id = static_cast<b2ShapeId*>(handle);
    if (b2Shape_IsValid(*id)) b2DestroyShape(*id, /*updateBodyMass=*/true);
    delete id;
    handle = nullptr;
}
void releaseShapeList(void*& runtime) {
    if (!runtime) return;
    for (const b2ShapeId id : *static_cast<ShapeList*>(runtime))
        if (b2Shape_IsValid(id)) b2DestroyShape(id, /*updateBodyMass=*/true);
    freeShapeList(runtime);
}
} // namespace

void PhysicsWorld::noteStaticChange(b2BodyId body) {
    if (b2Body_IsValid(body) && b2Body_GetType(body) == b2_staticBody) ++m_staticVersion;
}
void PhysicsWorld::noteShapeChange(const void* fixture) {
    if (!fixture) return;
    const b2ShapeId id = *static_cast<const b2ShapeId*>(fixture);
    if (b2Shape_IsValid(id)) noteStaticChange(b2Shape_GetBody(id));
}
void PhysicsWorld::noteShapeListChange(const void* shapes) {
    if (!shapes) return;
    for (const b2ShapeId id : *static_cast<const ShapeList*>(shapes))
        if (b2Shape_IsValid(id)) { noteStaticChange(b2Shape_GetBody(id)); return; }
}

// Gövde kaldırılınca şekilleri ve eklemleri de gider (destroyBody hepsini bırakır).
void PhysicsWorld::onRigidBodyRemoved(entt::registry&, entt::entity e) { destroyBody(e); }
void PhysicsWorld::onBoxRemoved(entt::registry& reg, entt::entity e) {
    if (auto* c = reg.try_get<BoxColliderComponent>(e)) {
        noteShapeChange(c->runtimeFixture);
        releaseShape(c->runtimeFixture);
    }
}
void PhysicsWorld::onCircleRemoved(entt::registry& reg, entt::entity e) {
    if (auto* c = reg.try_get<CircleColliderComponent>(e)) {
        noteShapeChange(c->runtimeFixture);
        releaseShape(c->runtimeFixture);
    }
}
void PhysicsWorld::onCapsuleRemoved(entt::registry& reg, entt::entity e) {
    if (auto* c = reg.try_get<CapsuleColliderComponent>(e)) {
        noteShapeChange(c->runtimeFixture);
        releaseShape(c->runtimeFixture);
    }
}
void PhysicsWorld::onPolygonRemoved(entt::registry& reg, entt::entity e) {
    if (auto* c = reg.try_get<PolygonColliderComponent>(e)) {
        noteShapeListChange(c->runtimeShapes);
        releaseShapeList(c->runtimeShapes);
    }
}
void PhysicsWorld::onChainRemoved(entt::registry& reg, entt::entity e) {
    if (auto* c = reg.try_get<ChainColliderComponent>(e)) {
        noteShapeListChange(c->runtimeShapes);
        releaseShapeList(c->runtimeShapes);
    }
}
void PhysicsWorld::onJointRemoved(entt::registry& reg, entt::entity e) {
    auto* j = reg.try_get<JointComponent>(e);
    if (!j || !j->runtimeJoint) return;
    auto* id = static_cast<b2JointId*>(j->runtimeJoint);
    if (b2Joint_IsValid(*id)) b2DestroyJoint(*id);
    delete id;
    j->runtimeJoint = nullptr;
}

namespace {

// Ayar özetleri: bileşen alanları oyun sırasında değişti mi? (FNV-1a)
struct KeyHash {
    std::uint64_t h = 1469598103934665603ull;
    void bytes(const void* p, std::size_t n) {
        const auto* b = static_cast<const unsigned char*>(p);
        for (std::size_t i = 0; i < n; ++i) { h ^= b[i]; h *= 1099511628211ull; }
    }
    KeyHash& f(float v) { bytes(&v, sizeof v); return *this; }
    KeyHash& i(std::int64_t v) { bytes(&v, sizeof v); return *this; }
    KeyHash& v2(const glm::vec2& v) { return f(v.x).f(v.y); }
    KeyHash& s(const std::string& v) { i(static_cast<std::int64_t>(v.size())); bytes(v.data(), v.size()); return *this; }
    KeyHash& pts(const std::vector<glm::vec2>& p) {
        i(static_cast<std::int64_t>(p.size()));
        for (const glm::vec2& q : p) v2(q);
        return *this;
    }
    std::uint64_t done() const { return h ? h : 1; }   // 0 = "henüz kurulmadı"
};

bool finite2(const glm::vec2& v) { return std::isfinite(v.x) && std::isfinite(v.y); }

// Nesnenin dünyadaki konumu, açısı ve (işaretli) ölçeği. Kök nesnede yerel
// dönüşümün kendisi; ağaçtakinde kökten itibaren çarpım.
struct Pose {
    glm::vec2 position{ 0.f, 0.f };
    float     degrees = 0.f;
    glm::vec2 scale{ 1.f, 1.f };
    bool finite() const { return finite2(position) && std::isfinite(degrees) && finite2(scale); }
};
Pose worldPose(const entt::registry& reg, entt::entity e, const TransformComponent& t, bool inTree) {
    if (!inTree) return { { t.position.x, t.position.y }, t.rotation.z, { t.scale.x, t.scale.y } };
    const Hierarchy::World w = Hierarchy::world(reg, e);
    return { w.position, w.rotationDegrees(), w.scale() };
}

// İki açının farkı, -π..π aralığında.
float angleDelta(float from, float to) {
    float d = std::fmod(to - from, 2.f * glm::pi<float>());
    if (d > glm::pi<float>()) d -= 2.f * glm::pi<float>();
    if (d < -glm::pi<float>()) d += 2.f * glm::pi<float>();
    return d;
}

std::uint64_t bodyConfigKey(const RigidBodyComponent& rb, bool character) {
    KeyHash k;
    k.i(static_cast<int>(rb.type)).f(rb.gravityScale).i(rb.fixedRotation).f(rb.linearDamping)
     .f(rb.angularDamping).i(rb.bullet).i(rb.canSleep).i(character);
    return k.done();
}

// Şekil anahtarı: değişince şekil yeniden kurulur (geometri, sensör, tek yön,
// nesnenin ölçeği). Malzeme anahtarı: değişince şekil yerinde güncellenir.
std::uint64_t shapeKey(const BoxColliderComponent& c, const glm::vec2& scale) {
    return KeyHash().v2(c.offset).v2(c.size).i(c.isSensor).i(c.oneWay).v2(scale).done();
}
std::uint64_t shapeKey(const CircleColliderComponent& c, const glm::vec2& scale) {
    return KeyHash().v2(c.offset).f(c.radius).i(c.isSensor).v2(scale).done();
}
std::uint64_t shapeKey(const CapsuleColliderComponent& c, const glm::vec2& scale) {
    return KeyHash().v2(c.offset).f(c.radius).f(c.height).i(c.horizontal).i(c.isSensor).v2(scale).done();
}
std::uint64_t shapeKey(const PolygonColliderComponent& c, const glm::vec2& scale) {
    return KeyHash().pts(c.points).i(c.isSensor).i(c.oneWay).v2(scale).done();
}
std::uint64_t shapeKey(const ChainColliderComponent& c, const glm::vec2& scale) {
    return KeyHash().pts(c.points).i(c.closed).i(c.oneWay).v2(scale).done();
}
template <typename C> std::uint64_t materialKey(const C& c) {
    return KeyHash().f(c.density).f(c.friction).f(c.restitution).i(c.categoryBits).i(c.maskBits).done();
}
std::uint64_t materialKey(const ChainColliderComponent& c) {
    return KeyHash().f(c.friction).f(c.restitution).i(c.categoryBits).i(c.maskBits).done();
}

b2ShapeDef makeShapeDef(float density, float friction, float restitution, bool sensor,
                        std::uint16_t category, std::uint16_t mask, bool oneWay) {
    b2ShapeDef sd = b2DefaultShapeDef();
    sd.density = std::max(0.f, density);
    sd.material.friction = std::max(0.f, friction);
    sd.material.restitution = std::clamp(restitution, 0.f, 1.f);
    // Contact event'lerini HER ZAMAN aç: çarpışma callback'lerinin
    // enablePhysics'ten önce mi sonra mı kaydedildiği fark etmez (sıra
    // tuzağı yok). step() zaten handler yoksa erken çıkar — boşa iş olmaz.
    sd.enableContactEvents = true;
    sd.enableSensorEvents = true;
    sd.isSensor = sensor;
    // Çarpışma katmanları: iki şekil ancak KARŞILIKLI olarak birbirinin
    // maskesindeyse temas eder (bkz. CollisionLayer).
    sd.filter.categoryBits = category;
    sd.filter.maskBits = mask;
    if (oneWay && !sensor) {
        sd.enablePreSolveEvents = true;
        sd.userData = oneWayTag();
    }
    return sd;
}

void applyMaterial(b2ShapeId shape, float density, float friction, float restitution,
                   std::uint16_t category, std::uint16_t mask) {
    if (!b2Shape_IsValid(shape)) return;
    b2Shape_SetDensity(shape, std::max(0.f, density), /*updateBodyMass=*/true);
    b2Shape_SetFriction(shape, std::max(0.f, friction));
    b2Shape_SetRestitution(shape, std::clamp(restitution, 0.f, 1.f));
    b2Filter filter = b2Shape_GetFilter(shape);
    filter.categoryBits = category;
    filter.maskBits = mask;
    b2Shape_SetFilter(shape, filter);
}

// Nesnenin ölçeğiyle yerel noktayı gövde uzayına (metre) çevirir. Aynalanmış
// (negatif ölçekli) nesnede şekil de aynalanır; ağaçtaki X aynası dünya
// açısına 180° olarak, Y aynası işaretli Y ölçeğine yansır.
struct ShapeSpace {
    glm::vec2 signedScale;   // işaretli, mutlak değeri en az 0.0001
    explicit ShapeSpace(const glm::vec2& s) {
        signedScale = { std::max(std::abs(s.x), 0.0001f) * (s.x < 0.f ? -1.f : 1.f),
                        std::max(std::abs(s.y), 0.0001f) * (s.y < 0.f ? -1.f : 1.f) };
    }
    float absX() const { return std::abs(signedScale.x); }
    float absY() const { return std::abs(signedScale.y); }
    b2Vec2 point(const glm::vec2& p) const {
        return { p.x * signedScale.x / PhysicsWorld::PIXELS_PER_METER,
                 p.y * signedScale.y / PhysicsWorld::PIXELS_PER_METER };
    }
};

void buildBox(b2BodyId body, BoxColliderComponent& col, const ShapeSpace& space) {
    const b2ShapeDef sd = makeShapeDef(col.density, col.friction, col.restitution, col.isSensor,
                                       col.categoryBits, col.maskBits, col.oneWay);
    const float hx = std::max(std::abs(col.size.x) * space.absX() * 0.5f /
                              PhysicsWorld::PIXELS_PER_METER, 0.0001f);
    const float hy = std::max(std::abs(col.size.y) * space.absY() * 0.5f /
                              PhysicsWorld::PIXELS_PER_METER, 0.0001f);
    const b2Polygon box = b2MakeOffsetBox(hx, hy, space.point(col.offset), b2Rot_identity);
    col.runtimeFixture = new b2ShapeId(b2CreatePolygonShape(body, &sd, &box));
}

void buildCircle(b2BodyId body, CircleColliderComponent& col, const ShapeSpace& space) {
    const b2ShapeDef sd = makeShapeDef(col.density, col.friction, col.restitution, col.isSensor,
                                       col.categoryBits, col.maskBits, false);
    b2Circle circle;
    circle.center = space.point(col.offset);
    circle.radius = std::max(std::abs(col.radius) * std::max(space.absX(), space.absY()) /
                             PhysicsWorld::PIXELS_PER_METER, 0.0001f);
    col.runtimeFixture = new b2ShapeId(b2CreateCircleShape(body, &sd, &circle));
}

void buildCapsule(b2BodyId body, CapsuleColliderComponent& col, const ShapeSpace& space) {
    const b2ShapeDef sd = makeShapeDef(col.density, col.friction, col.restitution, col.isSensor,
                                       col.categoryBits, col.maskBits, false);
    const float along = col.horizontal ? space.absX() : space.absY();
    const float across = col.horizontal ? space.absY() : space.absX();
    const float radius = std::max(std::abs(col.radius) * across, 0.01f);
    const float half = std::max(0.f, std::abs(col.height) * along * 0.5f - radius);
    const b2Vec2 c = space.point(col.offset);
    constexpr float ppm = PhysicsWorld::PIXELS_PER_METER;
    b2ShapeId shape;
    if (half < 0.01f) {   // boy ≤ çap: daire
        const b2Circle circle{ c, radius / ppm };
        shape = b2CreateCircleShape(body, &sd, &circle);
    } else {
        const b2Vec2 d = col.horizontal ? b2Vec2{ half / ppm, 0.f } : b2Vec2{ 0.f, half / ppm };
        const b2Capsule capsule{ b2Sub(c, d), b2Add(c, d), radius / ppm };
        shape = b2CreateCapsuleShape(body, &sd, &capsule);
    }
    col.runtimeFixture = new b2ShapeId(shape);
}

// Çokgen: dışbükey ve ≤ 8 köşe ise tek şekil, değilse üçgenlere bölünür.
// 3'ten az noktada şekil kurulmaz ama liste boş da olsa "kurulmuş" sayılır.
void buildPolygon(b2BodyId body, PolygonColliderComponent& col, const ShapeSpace& space) {
    auto* shapes = new ShapeList();
    col.runtimeShapes = shapes;
    if (col.points.size() < 3) return;
    const b2ShapeDef sd = makeShapeDef(col.density, col.friction, col.restitution, col.isSensor,
                                       col.categoryBits, col.maskBits, col.oneWay);
    std::vector<b2Vec2> pts;
    pts.reserve(col.points.size());
    for (const glm::vec2& p : col.points) {
        if (!finite2(p)) return;
        pts.push_back(space.point(p));
    }
    auto addHull = [&](const b2Vec2* points, int count) {
        const b2Hull hull = b2ComputeHull(points, count);
        if (hull.count < 3) return;
        const b2Polygon polygon = b2MakePolygon(&hull, 0.f);
        shapes->push_back(b2CreatePolygonShape(body, &sd, &polygon));
    };
    if (pts.size() <= B2_MAX_POLYGON_VERTICES && isConvex(pts)) {
        addHull(pts.data(), static_cast<int>(pts.size()));
        return;
    }
    std::vector<std::uint32_t> indices;
    if (!Geometry::triangulate(col.points, indices)) {
        LOG_WARN("Çokgen çarpıştırıcı üçgenlenemedi (kendini kesiyor olabilir).");
        return;
    }
    for (size_t i = 0; i + 2 < indices.size(); i += 3) {
        const b2Vec2 tri[3] = { pts[indices[i]], pts[indices[i + 1]], pts[indices[i + 2]] };
        addHull(tri, 3);
    }
}

// Kenar: her ardışık nokta çifti iki yanlı bir doğru parçası.
void buildChain(b2BodyId body, ChainColliderComponent& col, const ShapeSpace& space) {
    auto* shapes = new ShapeList();
    col.runtimeShapes = shapes;
    if (col.points.size() < 2) return;
    const b2ShapeDef sd = makeShapeDef(0.f, col.friction, col.restitution, false,
                                       col.categoryBits, col.maskBits, col.oneWay);
    const size_t n = col.points.size();
    const size_t edges = col.closed && n > 2 ? n : n - 1;
    for (size_t i = 0; i < edges; ++i) {
        const glm::vec2& a = col.points[i];
        const glm::vec2& b = col.points[(i + 1) % n];
        if (!finite2(a) || !finite2(b)) continue;
        const b2Segment segment{ space.point(a), space.point(b) };
        if (b2DistanceSquared(segment.point1, segment.point2) < 1e-8f) continue;
        shapes->push_back(b2CreateSegmentShape(body, &sd, &segment));
    }
}

glm::vec2 colliderScale(const entt::registry& reg, entt::entity e, const TransformComponent& t) {
    return Hierarchy::hasParent(reg, e) ? Hierarchy::world(reg, e).scale()
                                        : glm::vec2{ t.scale.x, t.scale.y };
}
b2BodyId bodyOf(const RigidBodyComponent& rb) {
    return rb.runtimeBody ? *static_cast<b2BodyId*>(rb.runtimeBody) : b2_nullBodyId;
}

// Tek şekilli çarpıştırıcılar (kutu, daire, kapsül) için refreshShapes adımı.
// Dönen değer: statik bir gövdenin şekli yeniden kuruldu mu.
template <typename Collider, typename Build>
bool refreshSingleShapes(entt::registry& reg, Build build) {
    bool staticChanged = false;
    auto view = reg.view<Collider, RigidBodyComponent, TransformComponent>();
    for (const entt::entity e : view) {
        auto& col = view.template get<Collider>(e);
        const b2BodyId body = bodyOf(view.template get<RigidBodyComponent>(e));
        if (!col.runtimeFixture || !b2Body_IsValid(body)) continue;
        const glm::vec2 scale = colliderScale(reg, e, view.template get<TransformComponent>(e));
        if (!finite2(scale)) continue;
        const std::uint64_t key = shapeKey(col, scale);
        if (key != col.runtimeShapeKey) {
            releaseShape(col.runtimeFixture);
            build(body, col, ShapeSpace(scale));
            col.runtimeShapeKey = key;
            col.runtimeMaterialKey = materialKey(col);
            staticChanged |= b2Body_GetType(body) == b2_staticBody;
        } else if (const std::uint64_t mat = materialKey(col); mat != col.runtimeMaterialKey) {
            applyMaterial(*static_cast<b2ShapeId*>(col.runtimeFixture), col.density, col.friction,
                          col.restitution, col.categoryBits, col.maskBits);
            col.runtimeMaterialKey = mat;
        }
    }
    return staticChanged;
}

} // namespace

void PhysicsWorld::onBodyComponentAdded(entt::registry&, entt::entity e) {
    if (m_pendingBodies.empty() || m_pendingBodies.back() != e) m_pendingBodies.push_back(e);
}

void PhysicsWorld::createPendingBodies() {
    if (!m_scene || m_pendingBodies.empty()) return;
    auto& reg = m_scene->getRegistry();
    std::vector<entt::entity> pending;
    pending.swap(m_pendingBodies);
    std::sort(pending.begin(), pending.end());
    pending.erase(std::unique(pending.begin(), pending.end()), pending.end());
    bool needJoints = false;
    for (const entt::entity e : pending) {
        if (!reg.valid(e)) continue;
        if (reg.all_of<JointComponent>(e)) needJoints = true;
        if (!reg.all_of<TransformComponent, RigidBodyComponent>(e)) continue;
        auto& rb = reg.get<RigidBodyComponent>(e);
        const bool hasBody = rb.runtimeBody && b2Body_IsValid(*static_cast<b2BodyId*>(rb.runtimeBody));
        if (!hasBody) {
            createBodyForEntity(e);
            needJoints = true;
            continue;
        }
        // Gövdesi olan nesneye çarpıştırıcı eklendi: yalnız yeni şekil kurulur;
        // gövde (hızı, temasları, eklemleri) olduğu gibi kalır.
        const auto& t = reg.get<TransformComponent>(e);
        const bool inTree = Hierarchy::hasParent(reg, e);
        const Pose pose = worldPose(reg, e, t, inTree);
        buildShapes(e, *static_cast<b2BodyId*>(rb.runtimeBody), pose.scale, /*onlyMissing=*/true);
    }
    if (needJoints) createPendingJoints();
}

int PhysicsWorld::buildShapes(entt::entity e, b2BodyId body, const glm::vec2& worldScale,
                              bool onlyMissing) {
    auto& reg = m_scene->getRegistry();
    const ShapeSpace space(worldScale);
    int built = 0;
    if (auto* c = reg.try_get<BoxColliderComponent>(e); c && (!onlyMissing || !c->runtimeFixture)) {
        releaseShape(c->runtimeFixture);
        buildBox(body, *c, space);
        c->runtimeShapeKey = shapeKey(*c, worldScale);
        c->runtimeMaterialKey = materialKey(*c);
        ++built;
    }
    if (auto* c = reg.try_get<CircleColliderComponent>(e); c && (!onlyMissing || !c->runtimeFixture)) {
        releaseShape(c->runtimeFixture);
        buildCircle(body, *c, space);
        c->runtimeShapeKey = shapeKey(*c, worldScale);
        c->runtimeMaterialKey = materialKey(*c);
        ++built;
    }
    if (auto* c = reg.try_get<CapsuleColliderComponent>(e); c && (!onlyMissing || !c->runtimeFixture)) {
        releaseShape(c->runtimeFixture);
        buildCapsule(body, *c, space);
        c->runtimeShapeKey = shapeKey(*c, worldScale);
        c->runtimeMaterialKey = materialKey(*c);
        ++built;
    }
    if (auto* c = reg.try_get<PolygonColliderComponent>(e); c && (!onlyMissing || !c->runtimeShapes)) {
        releaseShapeList(c->runtimeShapes);
        buildPolygon(body, *c, space);
        c->runtimeShapeKey = shapeKey(*c, worldScale);
        c->runtimeMaterialKey = materialKey(*c);
        ++built;
    }
    if (auto* c = reg.try_get<ChainColliderComponent>(e); c && (!onlyMissing || !c->runtimeShapes)) {
        releaseShapeList(c->runtimeShapes);
        buildChain(body, *c, space);
        c->runtimeShapeKey = shapeKey(*c, worldScale);
        c->runtimeMaterialKey = materialKey(*c);
        ++built;
    }
    if (built > 0) noteStaticChange(body);
    return built;
}

void PhysicsWorld::applyBodyConfig(entt::entity e, RigidBodyComponent& rb, b2BodyId body) {
    auto& reg = m_scene->getRegistry();
    const bool character = reg.all_of<CharacterBodyComponent>(e);
    const std::uint64_t key = bodyConfigKey(rb, character);
    if (key == rb.runtimeConfig) return;
    rb.runtimeConfig = key;
    b2BodyType type = b2_dynamicBody;
    switch (rb.type) {
    case RigidBodyComponent::BodyType::Static:    type = b2_staticBody;    break;
    case RigidBodyComponent::BodyType::Dynamic:   type = b2_dynamicBody;   break;
    case RigidBodyComponent::BodyType::Kinematic: type = b2_kinematicBody; break;
    }
    // Karakter gövdesini kod yürütür (moveAndSlide): her zaman kinematik.
    if (character) type = b2_kinematicBody;
    if (const b2BodyType old = b2Body_GetType(body); old != type) {
        if (old == b2_staticBody || type == b2_staticBody) ++m_staticVersion;
        b2Body_SetType(body, type);
    }
    b2Body_SetGravityScale(body, rb.gravityScale);
    b2Body_SetFixedRotation(body, rb.fixedRotation);
    b2Body_SetLinearDamping(body, std::max(0.f, rb.linearDamping));
    b2Body_SetAngularDamping(body, std::max(0.f, rb.angularDamping));
    b2Body_SetBullet(body, rb.bullet);
    b2Body_EnableSleep(body, rb.canSleep);
}

// ──────────────────────────────────────────────────────────────────────────────
void PhysicsWorld::createBodyForEntity(entt::entity e) {
    if (!m_scene || !B2_IS_NON_NULL(m_worldId)) return;
    auto& reg = m_scene->getRegistry();
    if (!reg.valid(e) ||
        !reg.all_of<TransformComponent, RigidBodyComponent>(e)) return;
    auto& t = reg.get<TransformComponent>(e);
    auto& rb = reg.get<RigidBodyComponent>(e);

    // Inspector veya spawn kodu aynı entity için tekrar çağırabilir. Geçerli
    // gövde zaten varsa ikinci bir Box2D gövdesi üretme.
    if (rb.runtimeBody) {
        auto* existing = static_cast<b2BodyId*>(rb.runtimeBody);
        if (b2Body_IsValid(*existing)) return;
        delete existing;
        rb.runtimeBody = nullptr;
        if (auto* col = reg.try_get<BoxColliderComponent>(e)) {
            delete static_cast<b2ShapeId*>(col->runtimeFixture);
            col->runtimeFixture = nullptr;
        }
        if (auto* col = reg.try_get<CircleColliderComponent>(e)) {
            delete static_cast<b2ShapeId*>(col->runtimeFixture);
            col->runtimeFixture = nullptr;
        }
        if (auto* col = reg.try_get<CapsuleColliderComponent>(e)) {
            delete static_cast<b2ShapeId*>(col->runtimeFixture);
            col->runtimeFixture = nullptr;
        }
        if (auto* col = reg.try_get<PolygonColliderComponent>(e)) freeShapeList(col->runtimeShapes);
        if (auto* col = reg.try_get<ChainColliderComponent>(e)) freeShapeList(col->runtimeShapes);
    }

    // Gövde dünya uzayındadır: ağaçtaki bir nesne ebeveyninin konumu, açısı
    // ve ölçeğiyle birlikte yerleşir. Kök nesnelerde dünya = yerel.
    const bool inTree = Hierarchy::hasParent(reg, e);
    const Pose pose = worldPose(reg, e, t, inTree);
    if (!pose.finite()) {
        // NaN/sonsuz bir konum Box2D'nin uzamsal ağacını bozar (sürüm
        // derlemesinde denetim yok); gövde kurulmaz.
        LOG_ERROR("Fizik gövdesi kurulmadı: nesnenin konumu/ölçeği geçersiz (NaN) — entity "
                  << static_cast<std::uint32_t>(e));
        return;
    }

    // Body tanımı
    const bool character = reg.all_of<CharacterBodyComponent>(e);
    b2BodyDef bd = b2DefaultBodyDef();
    switch (rb.type) {
    case RigidBodyComponent::BodyType::Static:    bd.type = b2_staticBody;    break;
    case RigidBodyComponent::BodyType::Dynamic:   bd.type = b2_dynamicBody;   break;
    case RigidBodyComponent::BodyType::Kinematic: bd.type = b2_kinematicBody; break;
    }
    // Karakter gövdesini kod yürütür (moveAndSlide): her zaman kinematik.
    if (character) bd.type = b2_kinematicBody;
    bd.position = toMetersVec(pose.position);
    bd.rotation = b2MakeRot(glm::radians(pose.degrees));
    bd.fixedRotation = rb.fixedRotation;
    bd.gravityScale = rb.gravityScale;
    bd.linearDamping = std::max(0.f, rb.linearDamping);
    bd.angularDamping = std::max(0.f, rb.angularDamping);
    bd.isBullet = rb.bullet;
    bd.enableSleep = rb.canSleep;
    bd.userData = entityToUserData(e);

    b2BodyId body = b2CreateBody(m_worldId, &bd);
    if (!b2Body_IsValid(body)) {
        LOG_ERROR("Box2D body could not be created for entity "
                  << static_cast<std::uint32_t>(e));
        return;
    }
    rb.runtimeBody = new b2BodyId(body);
    rb.runtimeConfig = bodyConfigKey(rb, character);
    rb.drivenByTransform = false;
    rb.runtimeSyncedPose = { t.position.x, t.position.y, t.rotation.z };
    rb.runtimeSyncedValid = true;

    buildShapes(e, body, pose.scale, /*onlyMissing=*/false);

    // Bu gövdeyi bekleyen eklemler (sonradan doğan nesne, bağlandığı gövde).
    if (!m_binding) createPendingJoints();
}

// Ayarı değişen şekiller: geometri/sensör/ölçek değiştiyse şekil yeniden
// kurulur, yalnız malzeme (sürtünme, sekme, yoğunluk, katman) değiştiyse
// yerinde güncellenir. Gövde (hızı, eklemleri) olduğu gibi kalır.
void PhysicsWorld::refreshShapes() {
    auto& reg = m_scene->getRegistry();
    auto scaleOf = [&reg](entt::entity e, const TransformComponent& t) { return colliderScale(reg, e, t); };
    bool staticChanged = refreshSingleShapes<BoxColliderComponent>(reg, buildBox);
    staticChanged |= refreshSingleShapes<CircleColliderComponent>(reg, buildCircle);
    staticChanged |= refreshSingleShapes<CapsuleColliderComponent>(reg, buildCapsule);
    if (staticChanged) ++m_staticVersion;

    auto polygons = reg.view<PolygonColliderComponent, RigidBodyComponent, TransformComponent>();
    for (const entt::entity e : polygons) {
        auto& col = polygons.get<PolygonColliderComponent>(e);
        const b2BodyId body = bodyOf(polygons.get<RigidBodyComponent>(e));
        if (!col.runtimeShapes || !b2Body_IsValid(body)) continue;
        const glm::vec2 scale = scaleOf(e, polygons.get<TransformComponent>(e));
        if (!finite2(scale)) continue;
        const std::uint64_t key = shapeKey(col, scale);
        if (key != col.runtimeShapeKey) {
            releaseShapeList(col.runtimeShapes);
            buildPolygon(body, col, ShapeSpace(scale));
            col.runtimeShapeKey = key;
            col.runtimeMaterialKey = materialKey(col);
            noteStaticChange(body);
        } else if (const std::uint64_t mat = materialKey(col); mat != col.runtimeMaterialKey) {
            for (const b2ShapeId s : *static_cast<ShapeList*>(col.runtimeShapes))
                applyMaterial(s, col.density, col.friction, col.restitution, col.categoryBits, col.maskBits);
            col.runtimeMaterialKey = mat;
        }
    }
    auto chains = reg.view<ChainColliderComponent, RigidBodyComponent, TransformComponent>();
    for (const entt::entity e : chains) {
        auto& col = chains.get<ChainColliderComponent>(e);
        const b2BodyId body = bodyOf(chains.get<RigidBodyComponent>(e));
        if (!col.runtimeShapes || !b2Body_IsValid(body)) continue;
        const glm::vec2 scale = scaleOf(e, chains.get<TransformComponent>(e));
        if (!finite2(scale)) continue;
        const std::uint64_t key = shapeKey(col, scale);
        if (key != col.runtimeShapeKey) {
            releaseShapeList(col.runtimeShapes);
            buildChain(body, col, ShapeSpace(scale));
            col.runtimeShapeKey = key;
            col.runtimeMaterialKey = materialKey(col);
            noteStaticChange(body);
        } else if (const std::uint64_t mat = materialKey(col); mat != col.runtimeMaterialKey) {
            for (const b2ShapeId s : *static_cast<ShapeList*>(col.runtimeShapes))
                applyMaterial(s, 0.f, col.friction, col.restitution, col.categoryBits, col.maskBits);
            col.runtimeMaterialKey = mat;
        }
    }
}

// ECS → Box2D, adımlardan önce. Gövde ile Transform'un son eşitlendiği anki
// Transform değeri saklıdır (runtimeSyncedPose):
//   • Transform ondan farklıysa onu oyun kodu (script, tween, animasyon,
//     Inspector) değiştirmiştir ve gövde Transform'a taşınır:
//       - statik gövde ışınlanır; dinamik gövde ışınlanır ve uyanır (hızı
//         korunur); karakter gövdesi ışınlanır (onu moveAndSlide yürütür);
//       - kinematik gövde bu karenin adımları boyunca HIZLA hedefe sürülür
//         (b2Body_SetTargetTransform): üstündeki nesneleri taşır, iter.
//   • Transform aynıysa ama gövde başka yerdeyse gövdeyi Box2D çağrısı
//     (Physics::teleport) oynatmıştır: Transform gövdeye uyar.
// Ağaçtaki statik/kinematik gövdeler ebeveynlerini izler. Ağaçtaki dinamik
// gövde izlemez: ebeveyni hareket ederse gövde yerinde kalır, yerel konumu
// gövdeden yeniden hesaplanır.
void PhysicsWorld::syncBodiesBeforeStep(int steps) {
    auto& reg = m_scene->getRegistry();
    m_drives.clear();
    m_forces.clear();
    constexpr float kPositionEpsilon = 1e-4f;   // metre (~0.003 px)
    constexpr float kAngleEpsilon = 1e-4f;      // radyan
    constexpr float kTransformEpsilon = 1e-3f;  // piksel / derece
    static int s_nanWarnings = 0;
    auto warnNaN = [] {
        if (s_nanWarnings++ < 5) LOG_WARN("Geçersiz (NaN) konum fizik gövdesine yazılmadı.");
    };

    auto view = reg.view<RigidBodyComponent, TransformComponent>();
    for (const entt::entity e : view) {
        auto& rb = view.get<RigidBodyComponent>(e);
        if (!rb.runtimeBody) continue;
        const b2BodyId body = *static_cast<b2BodyId*>(rb.runtimeBody);
        if (!b2Body_IsValid(body)) continue;
        auto& t = view.get<TransformComponent>(e);

        applyBodyConfig(e, rb, body);

        // Sürekli kuvvetler: adım atılacaksa her adımda uygulanmak üzere
        // alınır; adım yoksa bekler (bu karenin script'i yazarsa değiştirir).
        if (rb.forceWritten) {
            if (steps > 0) {
                if (rb.pendingForce != glm::vec2(0.f) || rb.pendingTorque != 0.f)
                    m_forces.push_back({ body, { rb.pendingForce.x, rb.pendingForce.y }, rb.pendingTorque });
                rb.pendingForce = { 0.f, 0.f };
                rb.pendingTorque = 0.f;
                rb.forceWritten = false;
                rb.forceStale = false;
            } else {
                rb.forceStale = true;
            }
        }

        const bool inTree = Hierarchy::hasParent(reg, e);
        const b2BodyType type = b2Body_GetType(body);
        const bool character = reg.all_of<CharacterBodyComponent>(e);
        const bool kinematicDriven = type == b2_kinematicBody && !character;
        const glm::vec3 local{ t.position.x, t.position.y, t.rotation.z };
        const bool transformChanged = !rb.runtimeSyncedValid ||
            std::abs(local.x - rb.runtimeSyncedPose.x) > kTransformEpsilon ||
            std::abs(local.y - rb.runtimeSyncedPose.y) > kTransformEpsilon ||
            std::abs(local.z - rb.runtimeSyncedPose.z) > kTransformEpsilon;

        const b2Vec2 current = b2Body_GetPosition(body);
        const float currentAngle = b2Rot_GetAngle(b2Body_GetRotation(body));

        // Ağaçtaki dinamik gövde: ebeveyni izlemez.
        if (inTree && type == b2_dynamicBody) {
            const Hierarchy::World w = Hierarchy::world(reg, e);
            if (transformChanged) {
                const Pose pose{ w.position, w.rotationDegrees(), w.scale() };
                if (!pose.finite()) { warnNaN(); continue; }
                b2Body_SetTransform(body, toMetersVec(pose.position), b2MakeRot(glm::radians(pose.degrees)));
                b2Body_SetAwake(body, true);
            } else {
                const glm::vec2 bodyPx = toPixelsVec(current);
                if (glm::distance(bodyPx, w.position) > kTransformEpsilon) {
                    const float angle = rb.fixedRotation ? w.rotationDegrees() : glm::degrees(currentAngle);
                    Hierarchy::setWorldPose(reg, e, bodyPx, angle);
                }
            }
            rb.runtimeSyncedPose = { t.position.x, t.position.y, t.rotation.z };
            rb.runtimeSyncedValid = true;
            continue;
        }

        // Hedef: kökte Transform'un kendisi, ağaçta (ebeveyni izleyen
        // statik/kinematik gövde) dünya pozu — ebeveyn hareket edince de değişir.
        const Pose pose = worldPose(reg, e, t, inTree);
        const b2Vec2 target = toMetersVec(pose.position);
        const float targetAngle = glm::radians(pose.degrees);
        const float dAngle = angleDelta(currentAngle, targetAngle);
        const bool bodyDiffers = std::abs(current.x - target.x) > kPositionEpsilon ||
                                 std::abs(current.y - target.y) > kPositionEpsilon ||
                                 std::abs(dAngle) > kAngleEpsilon;
        const bool pushToBody = transformChanged || (inTree && bodyDiffers);

        if (!pushToBody) {
            if (kinematicDriven && rb.drivenByTransform && steps > 0) {
                // Sürüş bitti (tween durdu): gövde yerinde dursun.
                b2Body_SetLinearVelocity(body, { 0.f, 0.f });
                b2Body_SetAngularVelocity(body, 0.f);
                rb.drivenByTransform = false;
            }
            if (!inTree && bodyDiffers) {
                // Gövdeyi bir Box2D çağrısı taşımış: Transform ona uyar.
                if (type == b2_staticBody) ++m_staticVersion;
                t.position.x = toPixels(current.x);
                t.position.y = toPixels(current.y);
                if (!rb.fixedRotation) t.rotation.z = glm::degrees(currentAngle);
                rb.runtimeSyncedPose = { t.position.x, t.position.y, t.rotation.z };
            }
            continue;
        }
        if (!pose.finite()) { warnNaN(); continue; }

        // Kinematik gövdenin adım başına bu kadardan uzağa taşınması sürüş
        // değil ışınlamadır (platformu yerine sıfırlamak, yeniden doğurmak):
        // sürülseydi Box2D'nin hız sınırına takılır, kalan yol kaybolurdu.
        constexpr float kTeleportMetersPerStep = 4.f;   // 128 px
        const float travel = b2Distance(current, target);
        if (kinematicDriven && travel > kTeleportMetersPerStep * static_cast<float>(std::max(1, steps))) {
            b2Body_SetTransform(body, target, b2MakeRot(targetAngle));
            b2Body_SetLinearVelocity(body, { 0.f, 0.f });
            b2Body_SetAngularVelocity(body, 0.f);
            rb.drivenByTransform = false;
        } else if (kinematicDriven) {
            // Adım yoksa sürüş bir sonraki adımlı kareye kalır (eşitlenmiş
            // sayılmaz).
            if (steps <= 0) continue;
            if (bodyDiffers) {
                m_drives.push_back({ body, current, target, currentAngle, currentAngle + dAngle });
                rb.drivenByTransform = true;
            }
        } else if (bodyDiffers) {
            b2Body_SetTransform(body, target, b2MakeRot(targetAngle));
            if (type == b2_dynamicBody) b2Body_SetAwake(body, true);
            if (type == b2_staticBody) ++m_staticVersion;
        }
        rb.runtimeSyncedPose = { t.position.x, t.position.y, t.rotation.z };
        rb.runtimeSyncedValid = true;
    }
}

// ──────────────────────────────────────────────────────────────────────────────
//  Eklemler
// ──────────────────────────────────────────────────────────────────────────────
b2BodyId PhysicsWorld::groundBody() {
    if (!B2_IS_NON_NULL(m_groundBody) || !b2Body_IsValid(m_groundBody)) {
        b2BodyDef bd = b2DefaultBodyDef();
        bd.userData = entityToUserData(entt::null);
        m_groundBody = b2CreateBody(m_worldId, &bd);
    }
    return m_groundBody;
}

void PhysicsWorld::createPendingJoints() {
    if (!m_scene) return;
    auto& reg = m_scene->getRegistry();
    auto view = reg.view<JointComponent, RigidBodyComponent>();
    for (auto e : view) {
        auto& joint = view.get<JointComponent>(e);
        if (joint.runtimeJoint) {
            if (b2Joint_IsValid(*static_cast<b2JointId*>(joint.runtimeJoint))) continue;
            delete static_cast<b2JointId*>(joint.runtimeJoint);   // bağlı gövde silinmiş
            joint.runtimeJoint = nullptr;
        }
        // Bağlandığı nesne silindiyse eklem kopuk kalır: aynı adı taşıyan
        // başka bir nesneye (sonradan doğan bir kopyaya) sessizce bağlanmaz.
        if (joint.runtimeConnectedResolved && !reg.valid(joint.runtimeConnected)) continue;
        createJoint(e);
    }
}

namespace {
// Değişince eklemi yeniden kuran alanlar / yerinde güncellenen motor alanları.
std::uint64_t jointRebuildKey(const JointComponent& j) {
    return KeyHash().i(static_cast<int>(j.type)).s(j.connectedTo).v2(j.anchor).v2(j.connectedAnchor)
        .i(j.collideConnected).i(j.useLimits).f(j.lower).f(j.upper).f(j.length)
        .f(j.stiffness).f(j.damping).v2(j.axis).done();
}
std::uint64_t jointMotorKey(const JointComponent& j) {
    return KeyHash().i(j.motor).f(j.motorSpeed).f(j.maxMotorForce).done();
}
} // namespace

bool PhysicsWorld::createJoint(entt::entity e) {
    auto& reg = m_scene->getRegistry();
    auto* joint = reg.try_get<JointComponent>(e);
    auto* rbSelf = reg.try_get<RigidBodyComponent>(e);
    if (!joint || !rbSelf || !rbSelf->runtimeBody) return false;
    // Box2D'de eklemin çerçevesi (eksen, açı sınırı, motor yönü) A gövdesine
    // aittir: A = bağlanılan gövde (ya da dünya), B = bu nesne. Böylece sınır
    // ve motor "bu nesnenin bağlı olduğu şeye göre" hareketini anlatır
    // (tekerlek araca göre döner, asansör dünyaya göre kayar).
    const b2BodyId bodyB = *static_cast<b2BodyId*>(rbSelf->runtimeBody);
    if (!b2Body_IsValid(bodyB)) return false;

    b2BodyId bodyA = b2_nullBodyId;
    entt::entity other = entt::null;
    if (!joint->connectedTo.empty()) {
        // Bağlanılan nesne ilk bulunuşta hatırlanır; sonraki kurulumlar
        // (gövdesi yeniden kurulunca) aynı nesneye bağlanır.
        if (!joint->runtimeConnectedResolved) {
            other = m_scene->findByTagOrGroup(joint->connectedTo);
            if (other == entt::null || other == e) return false;
            joint->runtimeConnected = other;
            joint->runtimeConnectedResolved = true;
        }
        other = joint->runtimeConnected;
        if (other == e || !reg.valid(other)) return false;
        const auto* rbOther = reg.try_get<RigidBodyComponent>(other);
        if (!rbOther || !rbOther->runtimeBody) return false;   // gövdesi henüz yok: sonra
        bodyA = *static_cast<b2BodyId*>(rbOther->runtimeBody);
        if (!b2Body_IsValid(bodyA)) return false;
    } else {
        bodyA = groundBody();
    }

    const Hierarchy::World selfWorld = Hierarchy::world(reg, e);
    const glm::vec2 worldSelf = selfWorld.apply(joint->anchor);
    const glm::vec2 worldOther = other != entt::null
        ? Hierarchy::world(reg, other).apply(joint->connectedAnchor) : worldSelf;
    const b2Vec2 localA = b2Body_GetLocalPoint(bodyA, toMetersVec(worldOther));
    const b2Vec2 localB = b2Body_GetLocalPoint(bodyB, toMetersVec(worldSelf));
    const float referenceAngle = b2Rot_GetAngle(b2Body_GetRotation(bodyB)) -
                                 b2Rot_GetAngle(b2Body_GetRotation(bodyA));
    // Boy verilmemişse ilk kurulumdaki uzaklık; yeniden kurulumda aynısı
    // kullanılır (o anki uzaklık değil).
    if (joint->length <= 0.f && joint->runtimeRestLength < 0.f)
        joint->runtimeRestLength = glm::distance(worldSelf, worldOther);
    const float restLength = (joint->length > 0.f ? joint->length : joint->runtimeRestLength) /
                             PIXELS_PER_METER;
    // Eksen bu nesnenin yönüne göre verilir (sahnede göründüğü gibi), A'nın
    // yerel uzayına çevrilir: A dönerse eksen de onunla döner.
    glm::vec2 axis = selfWorld.applyVector(joint->axis);
    if (glm::dot(axis, axis) < 1e-8f) axis = { 0.f, 1.f };
    axis = glm::normalize(axis);
    const b2Vec2 localAxisA = b2Body_GetLocalVector(bodyA, { axis.x, axis.y });

    b2JointId id = b2_nullJointId;
    switch (joint->type) {
    case JointComponent::Type::Pin: {
        b2RevoluteJointDef d = b2DefaultRevoluteJointDef();
        d.bodyIdA = bodyA; d.bodyIdB = bodyB;
        d.localAnchorA = localA; d.localAnchorB = localB;
        d.referenceAngle = referenceAngle;
        d.enableLimit = joint->useLimits;
        d.lowerAngle = glm::radians(std::min(joint->lower, joint->upper));
        d.upperAngle = glm::radians(std::max(joint->lower, joint->upper));
        d.enableMotor = joint->motor;
        d.motorSpeed = glm::radians(joint->motorSpeed);
        d.maxMotorTorque = std::max(0.f, joint->maxMotorForce);
        d.collideConnected = joint->collideConnected;
        id = b2CreateRevoluteJoint(m_worldId, &d);
        break;
    }
    case JointComponent::Type::Spring:
    case JointComponent::Type::Rope: {
        b2DistanceJointDef d = b2DefaultDistanceJointDef();
        d.bodyIdA = bodyA; d.bodyIdB = bodyB;
        d.localAnchorA = localA; d.localAnchorB = localB;
        d.length = std::max(restLength, 0.01f);
        d.enableSpring = true;
        if (joint->type == JointComponent::Type::Spring) {
            d.hertz = std::max(0.f, joint->stiffness);
            d.dampingRatio = std::max(0.f, joint->damping);
        } else {
            // İp: kuvvetsiz (hertz 0), yalnız en uzun boy sınırı.
            d.hertz = 0.f;
            d.dampingRatio = 0.f;
            d.enableLimit = true;
            d.minLength = 0.f;
            d.maxLength = d.length;
        }
        d.collideConnected = joint->collideConnected;
        id = b2CreateDistanceJoint(m_worldId, &d);
        break;
    }
    case JointComponent::Type::Slider: {
        b2PrismaticJointDef d = b2DefaultPrismaticJointDef();
        d.bodyIdA = bodyA; d.bodyIdB = bodyB;
        d.localAnchorA = localA; d.localAnchorB = localB;
        d.localAxisA = localAxisA;
        d.referenceAngle = referenceAngle;
        d.enableLimit = joint->useLimits;
        d.lowerTranslation = std::min(joint->lower, joint->upper) / PIXELS_PER_METER;
        d.upperTranslation = std::max(joint->lower, joint->upper) / PIXELS_PER_METER;
        d.enableMotor = joint->motor;
        d.motorSpeed = joint->motorSpeed / PIXELS_PER_METER;
        d.maxMotorForce = std::max(0.f, joint->maxMotorForce);
        d.collideConnected = joint->collideConnected;
        id = b2CreatePrismaticJoint(m_worldId, &d);
        break;
    }
    case JointComponent::Type::Weld: {
        b2WeldJointDef d = b2DefaultWeldJointDef();
        d.bodyIdA = bodyA; d.bodyIdB = bodyB;
        d.localAnchorA = localA; d.localAnchorB = localB;
        d.referenceAngle = referenceAngle;
        d.collideConnected = joint->collideConnected;
        id = b2CreateWeldJoint(m_worldId, &d);
        break;
    }
    case JointComponent::Type::Wheel: {
        b2WheelJointDef d = b2DefaultWheelJointDef();
        d.bodyIdA = bodyA; d.bodyIdB = bodyB;
        d.localAnchorA = localA; d.localAnchorB = localB;
        d.localAxisA = localAxisA;
        d.enableSpring = joint->stiffness > 0.f;
        d.hertz = std::max(0.f, joint->stiffness);
        d.dampingRatio = std::max(0.f, joint->damping);
        d.enableLimit = joint->useLimits;
        d.lowerTranslation = std::min(joint->lower, joint->upper) / PIXELS_PER_METER;
        d.upperTranslation = std::max(joint->lower, joint->upper) / PIXELS_PER_METER;
        d.enableMotor = joint->motor;
        d.motorSpeed = glm::radians(joint->motorSpeed);
        d.maxMotorTorque = std::max(0.f, joint->maxMotorForce);
        d.collideConnected = joint->collideConnected;
        id = b2CreateWheelJoint(m_worldId, &d);
        break;
    }
    }
    if (!b2Joint_IsValid(id)) return false;
    joint->runtimeJoint = new b2JointId(id);
    joint->runtimeRebuildKey = jointRebuildKey(*joint);
    joint->runtimeMotorKey = jointMotorKey(*joint);
    return true;
}

void PhysicsWorld::refreshJoints() {
    auto& reg = m_scene->getRegistry();
    auto view = reg.view<JointComponent>();
    for (const entt::entity e : view) {
        auto& joint = view.get<JointComponent>(e);
        if (!joint.runtimeJoint) continue;
        const b2JointId id = *static_cast<b2JointId*>(joint.runtimeJoint);
        if (!b2Joint_IsValid(id)) continue;
        if (jointRebuildKey(joint) != joint.runtimeRebuildKey) {
            // connectedTo başka bir nesneyi gösteriyorsa yeniden çözülür ve
            // dinlenme boyu yeniden ölçülür.
            if (joint.runtimeConnectedResolved) {
                const entt::entity o = joint.runtimeConnected;
                const auto* tag = reg.valid(o) ? reg.try_get<TagComponent>(o) : nullptr;
                const bool stillMatches = !joint.connectedTo.empty() && tag &&
                    (tag->name == joint.connectedTo || m_scene->isInGroup(o, joint.connectedTo));
                if (!stillMatches) {
                    joint.runtimeConnectedResolved = false;
                    joint.runtimeConnected = entt::null;
                    joint.runtimeRestLength = -1.f;
                }
            }
            b2DestroyJoint(id);
            delete static_cast<b2JointId*>(joint.runtimeJoint);
            joint.runtimeJoint = nullptr;
            createJoint(e);
            continue;
        }
        const std::uint64_t motorKey = jointMotorKey(joint);
        if (motorKey == joint.runtimeMotorKey) continue;
        joint.runtimeMotorKey = motorKey;
        switch (joint.type) {
        case JointComponent::Type::Pin:
            b2RevoluteJoint_EnableMotor(id, joint.motor);
            b2RevoluteJoint_SetMotorSpeed(id, glm::radians(joint.motorSpeed));
            b2RevoluteJoint_SetMaxMotorTorque(id, std::max(0.f, joint.maxMotorForce));
            break;
        case JointComponent::Type::Slider:
            b2PrismaticJoint_EnableMotor(id, joint.motor);
            b2PrismaticJoint_SetMotorSpeed(id, joint.motorSpeed / PIXELS_PER_METER);
            b2PrismaticJoint_SetMaxMotorForce(id, std::max(0.f, joint.maxMotorForce));
            break;
        case JointComponent::Type::Wheel:
            b2WheelJoint_EnableMotor(id, joint.motor);
            b2WheelJoint_SetMotorSpeed(id, glm::radians(joint.motorSpeed));
            b2WheelJoint_SetMaxMotorTorque(id, std::max(0.f, joint.maxMotorForce));
            break;
        default:
            break;
        }
        b2Body_SetAwake(b2Joint_GetBodyB(id), true);
    }
}

// ──────────────────────────────────────────────────────────────────────────────
// Kapalı nesnenin gövdesi Box2D'de devre dışı: çarpışmaz, sorgulara girmez,
// eklemleri bekler. Nesne açılınca kaldığı yerden sürer.
void PhysicsWorld::syncEnabledBodies() {
    auto& reg = m_scene->getRegistry();
    if (reg.storage<DisabledTag>().empty() && !m_hasDisabledBodies) return;
    bool anyDisabled = false;
    for (auto [e, rb] : reg.view<RigidBodyComponent>().each()) {
        if (!rb.runtimeBody) continue;
        const b2BodyId id = *static_cast<b2BodyId*>(rb.runtimeBody);
        if (!b2Body_IsValid(id)) continue;
        const bool enabled = !reg.all_of<DisabledTag>(e);
        if (b2Body_IsEnabled(id) != enabled) {
            if (enabled) b2Body_Enable(id);
            else b2Body_Disable(id);
        }
        anyDisabled = anyDisabled || !enabled;
    }
    m_hasDisabledBodies = anyDisabled;
}

void PhysicsWorld::step(float dt) {
    if (!m_scene) return;
    createPendingBodies();
    syncEnabledBodies();

    // "Spiral of death" koruması
    if (!std::isfinite(dt) || dt <= 0.f) return;
    dt = std::min(dt, 0.1f);

    m_accumulator += dt;
    int steps = 0;
    for (float pending = m_accumulator; pending >= FIXED_TIMESTEP && steps < MAX_STEPS_PER_FRAME;
         pending -= FIXED_TIMESTEP)
        ++steps;

    // ECS → Box2D: oyun sırasında değişen ayarlar ve şekiller, eklemler,
    // Transform'a yazılmış konumlar, biriken kuvvetler.
    refreshShapes();
    refreshJoints();
    syncBodiesBeforeStep(steps);

    const auto stepStart = std::chrono::steady_clock::now();
    for (int i = 0; i < steps; ++i) {
        // Script'lerin onFixedUpdate'i: bu adımdan önce, sabit dt ile. Burada
        // uygulanan kuvvet bu adıma verilir (Physics::applyForce).
        if (s_substepHook) {
            s_inFixedStep = true;
            s_substepHook(*m_scene, FIXED_TIMESTEP);
            s_inFixedStep = false;
        }
        ++m_stepCounter;
        m_lastMoved.clear();
        // Kinematik gövdeler hedeflerine bu karenin adımlarına bölünerek
        // sürülür: hız = yol / süre, üstlerindekini taşırlar.
        const float alpha = static_cast<float>(i + 1) / static_cast<float>(steps);
        for (const KinematicDrive& d : m_drives) {
            if (!b2Body_IsValid(d.body)) continue;
            b2Transform target;
            target.p = b2Lerp(d.fromPosition, d.toPosition, alpha);
            target.q = b2MakeRot(d.fromAngle + (d.toAngle - d.fromAngle) * alpha);
            b2Body_SetTargetTransform(d.body, target, FIXED_TIMESTEP);
        }
        // Box2D kuvvetleri her adımın sonunda sıfırlar: sürekli kuvvet her
        // adımda yeniden uygulanır.
        for (const ForceJob& f : m_forces) {
            if (!b2Body_IsValid(f.body)) continue;
            if (f.force.x != 0.f || f.force.y != 0.f) b2Body_ApplyForceToCenter(f.body, f.force, true);
            if (f.torque != 0.f) b2Body_ApplyTorque(f.body, f.torque, true);
        }
        m_serialStep = JobSystem::get().workerCount() <= 1 ||
                       b2World_GetAwakeBodyCount(m_worldId) < s_parallelBodyThreshold;
        b2World_Step(m_worldId, FIXED_TIMESTEP, SUB_STEP_COUNT);
        // Box2D olay dizileri yalnız son adıma aittir: hareket ve çarpışma
        // olayları her sabit adımın hemen ardından okunur (düşük FPS'te bir
        // karede birden çok adım atılırsa da hiçbiri kaybolmaz).
        syncMovedBodies();
        processCollisionEvents();
        m_accumulator -= FIXED_TIMESTEP;
    }
    if (steps > 0)
        m_lastStepMs = std::chrono::duration<float, std::milli>(
            std::chrono::steady_clock::now() - stepStart).count();
    if (m_accumulator >= FIXED_TIMESTEP) {
        m_accumulator = 0.f;
    }
}

// Box2D → ECS dönüşüm eşitlemesi. Eskiden her kare BÜTÜN gövdeler tek tek
// sorgulanıyordu (gövde başına birkaç kimlik doğrulaması); hareket olayları
// yalnız bu adımda hareket edenleri tek bir dizide verir — uyuyan ve statik
// gövdeler hiç görülmez.
void PhysicsWorld::syncMovedBodies() {
    auto& reg = m_scene->getRegistry();
    const b2BodyEvents events = b2World_GetBodyEvents(m_worldId);
    for (int i = 0; i < events.moveCount; ++i) {
        const b2BodyMoveEvent& ev = events.moveEvents[i];
        const entt::entity e = userDataToEntity(ev.userData);
        if (!reg.valid(e)) continue;
        auto* rb = reg.try_get<RigidBodyComponent>(e);
        auto* t  = reg.try_get<TransformComponent>(e);
        if (!rb || !t || !b2Body_IsValid(ev.bodyId)) continue;
        const b2BodyType type = b2Body_GetType(ev.bodyId);
        if (type == b2_staticBody) continue;

        const b2Vec2 pos = ev.transform.p;
        // İnterpolasyon: dinamik gövdenin bu adımdan önceki pozu.
        if (type == b2_dynamicBody) {
            rb->runtimePrevPose = rb->runtimeSyncedValid ? rb->runtimeSyncedPose
                                                         : glm::vec3(t->position.x, t->position.y, t->rotation.z);
            rb->runtimeMovedStep = m_stepCounter;
            m_lastMoved.push_back(e);
        }
        if (Hierarchy::hasParent(reg, e)) {
            // Ağaçtaki nesne: gövdenin dünya konumu ebeveyne göre yerele çevrilir.
            if (type != b2_dynamicBody) continue;  // ebeveyni izliyor
            const float angle = rb->fixedRotation
                ? Hierarchy::world(reg, e).rotationDegrees()
                : glm::degrees(b2Rot_GetAngle(ev.transform.q));
            Hierarchy::setWorldPose(reg, e, { toPixels(pos.x), toPixels(pos.y) }, angle);
            rb->runtimeSyncedPose = { t->position.x, t->position.y, t->rotation.z };
            rb->runtimeSyncedValid = true;
            continue;
        }
        RenderChanges::mark(reg,e,RenderDirty::Transform);
        t->position.x = toPixels(pos.x);
        t->position.y = toPixels(pos.y);
        if (!rb->fixedRotation)
            t->rotation.z = glm::degrees(b2Rot_GetAngle(ev.transform.q));
        rb->runtimeSyncedPose = { t->position.x, t->position.y, t->rotation.z };
        rb->runtimeSyncedValid = true;
    }
}

// ──────────────────────────────────────────────────────────────────────────────
void PhysicsWorld::processCollisionEvents() {
    // Handler yoksa event queue'yu okumaya bile girme — büyük sahnelerde
    // b2World_GetContactEvents pahalı bir kopya yapıyor
    if (!m_onBegin && !m_onEnd) return;

    std::vector<CollisionInfo> begins;
    std::vector<CollisionInfo> ends;

    auto appendPair = [](std::vector<CollisionInfo>& destination,
                         b2ShapeId shapeA, b2ShapeId shapeB) {
        if (!b2Shape_IsValid(shapeA) || !b2Shape_IsValid(shapeB)) return;
        const b2BodyId bodyA = b2Shape_GetBody(shapeA);
        const b2BodyId bodyB = b2Shape_GetBody(shapeB);
        if (!b2Body_IsValid(bodyA) || !b2Body_IsValid(bodyB)) return;
        destination.push_back({
            userDataToEntity(b2Body_GetUserData(bodyA)),
            userDataToEntity(b2Body_GetUserData(bodyB))
        });
    };

    const b2ContactEvents contacts = b2World_GetContactEvents(m_worldId);
    if (m_onBegin) {
        begins.reserve(static_cast<std::size_t>(contacts.beginCount));
        for (int i = 0; i < contacts.beginCount; ++i)
            appendPair(begins, contacts.beginEvents[i].shapeIdA,
                       contacts.beginEvents[i].shapeIdB);
    }
    if (m_onEnd) {
        ends.reserve(static_cast<std::size_t>(contacts.endCount));
        for (int i = 0; i < contacts.endCount; ++i)
            appendPair(ends, contacts.endEvents[i].shapeIdA,
                       contacts.endEvents[i].shapeIdB);
    }

    // Sensor'lar contact event üretmez; ayrı event akışını birleştiriyoruz.
    const b2SensorEvents sensors = b2World_GetSensorEvents(m_worldId);
    if (m_onBegin) {
        begins.reserve(begins.size() + static_cast<std::size_t>(sensors.beginCount));
        for (int i = 0; i < sensors.beginCount; ++i)
            appendPair(begins, sensors.beginEvents[i].sensorShapeId,
                       sensors.beginEvents[i].visitorShapeId);
    }
    if (m_onEnd) {
        ends.reserve(ends.size() + static_cast<std::size_t>(sensors.endCount));
        for (int i = 0; i < sensors.endCount; ++i)
            appendPair(ends, sensors.endEvents[i].sensorShapeId,
                       sensors.endEvents[i].visitorShapeId);
    }

    // Önce Box2D'nin geçici event dizilerinden kopyaladık; callback artık
    // entity/body silse bile diziyi iterasyon sırasında geçersiz kılmaz.
    // İşleyicinin kopyası çağrılır: işleyici (script) çalışırken
    // setOnCollisionBegin ile kendisini değiştirse de çağrı güvende kalır.
    const CollisionCallback onBegin = m_onBegin;
    const CollisionCallback onEnd = m_onEnd;
    if (onBegin) for (const CollisionInfo& info : begins) onBegin(info);
    if (onEnd) for (const CollisionInfo& info : ends) onEnd(info);
}

// ── Tekil gövde yıkımı ───────────────────────────────────────────────────
// Box2D v3'te b2DestroyBody, gövdeye bağlı shape'leri de yok eder; bizim
// görevimiz heap'te tuttuğumuz Id handle'larını serbest bırakıp component
// işaretçilerini sıfırlamak. (Bkz: Bitirme I'de tespit edilen coin bug'ı.)
void PhysicsWorld::destroyBody(entt::entity e) {
    if (!m_scene) return;
    auto& reg = m_scene->getRegistry();

    if (auto* rb = reg.try_get<RigidBodyComponent>(e)) {
        if (rb->runtimeBody) {
            b2BodyId* id = static_cast<b2BodyId*>(rb->runtimeBody);
            if (b2Body_IsValid(*id)) {
                if (b2Body_GetShapeCount(*id) > 0) noteStaticChange(*id);
                b2DestroyBody(*id);
            }
            delete id;
            rb->runtimeBody = nullptr;
        }
    }
    if (auto* bc = reg.try_get<BoxColliderComponent>(e)) {
        delete static_cast<b2ShapeId*>(bc->runtimeFixture);
        bc->runtimeFixture = nullptr;
    }
    if (auto* cc = reg.try_get<CircleColliderComponent>(e)) {
        delete static_cast<b2ShapeId*>(cc->runtimeFixture);
        cc->runtimeFixture = nullptr;
    }
    if (auto* cc = reg.try_get<CapsuleColliderComponent>(e)) {
        delete static_cast<b2ShapeId*>(cc->runtimeFixture);
        cc->runtimeFixture = nullptr;
    }
    if (auto* pc = reg.try_get<PolygonColliderComponent>(e)) freeShapeList(pc->runtimeShapes);
    if (auto* ch = reg.try_get<ChainColliderComponent>(e)) freeShapeList(ch->runtimeShapes);
    // Gövdeyle birlikte Box2D eklemlerini de yok eder; tanıtıcı serbest kalır.
    // Bu gövdeye bağlı başka nesnelerin eklemleri geçersizleşir (IsValid false).
    if (auto* j = reg.try_get<JointComponent>(e)) {
        delete static_cast<b2JointId*>(j->runtimeJoint);
        j->runtimeJoint = nullptr;
    }
}

// ══════════════════════════════════════════════════════════════════════════════
//  Scene'in fizik üyeleri (Faz B7)
//  Sahne fiziği tanımaz: dünya sahnenin servisidir. Bu üyeler Scene.h'da
//  bildirilir (var olan çağrılar ve script'ler için) ama burada tanımlıdır.
// ══════════════════════════════════════════════════════════════════════════════
void Scene::enablePhysics(const glm::vec2& gravity) {
    // Eski dünya (varsa) yenisi yerine geçerken kapanır, yenisi sonra bağlanır.
    PhysicsWorld& world = setService(std::make_unique<PhysicsWorld>());
    world.setGravity(gravity);
    world.bindScene(this);
    m_navigationDirty = true;   // engeller artık fizik şekillerinden okunur

    // Kayıtlı collision handler'ları ve olay yayınını physics world'e bağla
    if (m_onBegin || m_onEnd || m_collisionEvents) bindCollisionDispatch();
}

PhysicsWorld* Scene::getPhysicsWorld() const { return findService<PhysicsWorld>(); }

// Box2D temasları: önce sahnenin (varsa) eski tip handler'ı, sonra olay
// yayını. Handler kopyalanarak çağrılır: geri çağrı yeni handler kurarsa
// çalışmakta olan std::function silinmesin.
void Scene::bindCollisionDispatch() {
    PhysicsWorld* world = getPhysicsWorld();
    if (!world) return;
    world->onCollisionBegin([this](const CollisionInfo& info) {
        if (CollisionHandler handler = m_onBegin) handler(*this, info);
        m_events.emit(CollisionStarted{ info.a, info.b });
        dispatchCollision(info.a, info.b, true);
        dispatchCollision(info.b, info.a, true);
    });
    world->onCollisionEnd([this](const CollisionInfo& info) {
        if (CollisionHandler handler = m_onEnd) handler(*this, info);
        m_events.emit(CollisionEnded{ info.a, info.b });
        dispatchCollision(info.a, info.b, false);
        dispatchCollision(info.b, info.a, false);
    });
}

// ── Durum erişimcileri (B9a: statik veri yalnız bu dosyada) ──
void PhysicsWorld::setSubstepHook(SubstepHook hook) { s_substepHook = hook; }
bool PhysicsWorld::inFixedStep() { return s_inFixedStep; }
void PhysicsWorld::setInterpolationEnabled(bool on) { s_interpolation = on; }
bool PhysicsWorld::interpolationEnabled() { return s_interpolation; }

float PhysicsWorld::interpolationAlpha() const {
    return std::clamp(m_accumulator / FIXED_TIMESTEP, 0.f, 1.f);
}

namespace {
// Önceki ve son poz arasında oran; açı en kısa yoldan.
glm::vec3 lerpPose(const glm::vec3& a, const glm::vec3& b, float t) {
    const float turn = std::fmod(b.z - a.z + 540.f, 360.f) - 180.f;
    return { a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + turn * t };
}
} // namespace

bool PhysicsWorld::renderPose(entt::entity e, glm::vec3& out) const {
    if (!s_interpolation || !m_scene) return false;
    const auto& reg = m_scene->getRegistry();
    const auto* rb = reg.try_get<RigidBodyComponent>(e);
    const auto* t = reg.try_get<TransformComponent>(e);
    // Yalnız son adımda hareket etmiş ve o andan beri oyun kodunun dokunmadığı
    // (ışınlanmamış) gövde.
    if (!rb || !t || rb->runtimeMovedStep != m_stepCounter || m_stepCounter == 0 || !rb->runtimeSyncedValid ||
        t->position.x != rb->runtimeSyncedPose.x || t->position.y != rb->runtimeSyncedPose.y ||
        t->rotation.z != rb->runtimeSyncedPose.z)
        return false;
    out = lerpPose(rb->runtimePrevPose, rb->runtimeSyncedPose, interpolationAlpha());
    if (rb->fixedRotation) out.z = t->rotation.z;
    return true;
}

void PhysicsWorld::beginRenderInterpolation() {
    m_renderSaved.clear();
    if (!s_interpolation || !m_scene) return;
    auto& reg = m_scene->getRegistry();
    for (const entt::entity e : m_lastMoved) {
        if (!reg.valid(e)) continue;
        glm::vec3 pose;
        if (!renderPose(e, pose)) continue;
        auto& t = reg.get<TransformComponent>(e);
        m_renderSaved.push_back({ e, glm::vec3(t.position.x, t.position.y, t.rotation.z) });
        t.position.x = pose.x;
        t.position.y = pose.y;
        t.rotation.z = pose.z;
        RenderChanges::mark(reg,e,RenderDirty::Transform);
    }
}

void PhysicsWorld::endRenderInterpolation() {
    if (!m_scene) return;
    auto& reg = m_scene->getRegistry();
    for (const auto& [e, pose] : m_renderSaved) {
        if (auto* t = reg.try_get<TransformComponent>(e)) {
            t->position.x = pose.x;
            t->position.y = pose.y;
            t->rotation.z = pose.z;
            RenderChanges::mark(reg,e,RenderDirty::Transform);
        }
    }
    m_renderSaved.clear();
}

void PhysicsWorld::setScriptPixelUnits(bool pixels) { s_scriptPixelUnits = pixels; }
bool PhysicsWorld::scriptPixelUnits() { return s_scriptPixelUnits; }
float PhysicsWorld::scriptToMeters() { return s_scriptPixelUnits ? 1.f / PIXELS_PER_METER : 1.f; }
void PhysicsWorld::setParallelBodyThreshold(int bodies) { s_parallelBodyThreshold = bodies; }
int PhysicsWorld::parallelBodyThreshold() { return s_parallelBodyThreshold; }
