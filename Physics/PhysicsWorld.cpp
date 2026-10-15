#include "Physics/PhysicsWorld.h"
#include "Scene/Scene.h"
#include "Scene/Hierarchy.h"
#include "ECS/Components.h"
#include "Core/Types.h"
#include "Core/JobSystem.h"
#include "Renderer/Geometry2D.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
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

int PhysicsWorld::s_parallelBodyThreshold = 128;
bool PhysicsWorld::s_scriptPixelUnits = true;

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

// Gövde kaldırılınca şekilleri ve eklemleri de gider (destroyBody hepsini bırakır).
void PhysicsWorld::onRigidBodyRemoved(entt::registry&, entt::entity e) { destroyBody(e); }
void PhysicsWorld::onBoxRemoved(entt::registry& reg, entt::entity e) {
    if (auto* c = reg.try_get<BoxColliderComponent>(e)) releaseShape(c->runtimeFixture);
}
void PhysicsWorld::onCircleRemoved(entt::registry& reg, entt::entity e) {
    if (auto* c = reg.try_get<CircleColliderComponent>(e)) releaseShape(c->runtimeFixture);
}
void PhysicsWorld::onCapsuleRemoved(entt::registry& reg, entt::entity e) {
    if (auto* c = reg.try_get<CapsuleColliderComponent>(e)) releaseShape(c->runtimeFixture);
}
void PhysicsWorld::onPolygonRemoved(entt::registry& reg, entt::entity e) {
    if (auto* c = reg.try_get<PolygonColliderComponent>(e)) releaseShapeList(c->runtimeShapes);
}
void PhysicsWorld::onChainRemoved(entt::registry& reg, entt::entity e) {
    if (auto* c = reg.try_get<ChainColliderComponent>(e)) releaseShapeList(c->runtimeShapes);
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
// Gövdesi kurulduktan sonra eklenmiş (şekli olmayan) çarpıştırıcı var mı?
bool hasUnbuiltCollider(const entt::registry& reg, entt::entity e) {
    if (const auto* c = reg.try_get<BoxColliderComponent>(e); c && !c->runtimeFixture) return true;
    if (const auto* c = reg.try_get<CircleColliderComponent>(e); c && !c->runtimeFixture) return true;
    if (const auto* c = reg.try_get<CapsuleColliderComponent>(e); c && !c->runtimeFixture) return true;
    if (const auto* c = reg.try_get<PolygonColliderComponent>(e); c && !c->runtimeShapes) return true;
    if (const auto* c = reg.try_get<ChainColliderComponent>(e); c && !c->runtimeShapes) return true;
    return false;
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
    bool created = false;
    for (const entt::entity e : pending) {
        if (!reg.valid(e) || !reg.all_of<TransformComponent, RigidBodyComponent>(e)) continue;
        auto& rb = reg.get<RigidBodyComponent>(e);
        const bool hasBody = rb.runtimeBody && b2Body_IsValid(*static_cast<b2BodyId*>(rb.runtimeBody));
        if (hasBody && !hasUnbuiltCollider(reg, e)) continue;   // kod zaten kurmuş
        if (hasBody) {
            // Gövdesi olan nesneye çarpıştırıcı eklendi: şekil gövdeyle birlikte
            // kurulduğundan gövde yeniden kurulur; hızı korunur.
            const b2BodyId old = *static_cast<b2BodyId*>(rb.runtimeBody);
            const b2Vec2 v = b2Body_GetLinearVelocity(old);
            const float w = b2Body_GetAngularVelocity(old);
            destroyBody(e);
            createBodyForEntity(e);
            if (auto* again = reg.try_get<RigidBodyComponent>(e); again && again->runtimeBody) {
                const b2BodyId body = *static_cast<b2BodyId*>(again->runtimeBody);
                if (b2Body_IsValid(body)) {
                    b2Body_SetLinearVelocity(body, v);
                    b2Body_SetAngularVelocity(body, w);
                }
            }
        } else {
            createBodyForEntity(e);
        }
        created = true;
    }
    if (created) createPendingJoints();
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

    // Body tanımı
    b2BodyDef bd = b2DefaultBodyDef();
    switch (rb.type) {
    case RigidBodyComponent::BodyType::Static:    bd.type = b2_staticBody;    break;
    case RigidBodyComponent::BodyType::Dynamic:   bd.type = b2_dynamicBody;   break;
    case RigidBodyComponent::BodyType::Kinematic: bd.type = b2_kinematicBody; break;
    }
    // Karakter gövdesini kod yürütür (moveAndSlide): her zaman kinematik.
    if (reg.all_of<CharacterBodyComponent>(e)) bd.type = b2_kinematicBody;
    // Gövde dünya uzayındadır: ağaçtaki bir nesne ebeveyninin konumu, açısı
    // ve ölçeğiyle birlikte yerleşir. Kök nesnelerde dünya = yerel.
    const bool inTree = Hierarchy::hasParent(reg, e);
    const Hierarchy::World world = inTree ? Hierarchy::world(reg, e) : Hierarchy::local(t);
    bd.position = toMetersVec(world.position);
    bd.rotation = b2MakeRot(glm::radians(inTree ? world.rotationDegrees() : t.rotation.z));
    bd.fixedRotation = rb.fixedRotation;
    bd.gravityScale = rb.gravityScale;
    bd.linearDamping = rb.linearDamping;
    bd.angularDamping = rb.angularDamping;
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

    const glm::vec2 worldScale = inTree ? world.scale() : glm::vec2{ t.scale.x, t.scale.y };
    const float scaleX = std::max(std::abs(worldScale.x), 0.0001f);
    const float scaleY = std::max(std::abs(worldScale.y), 0.0001f);

    // Box collider
    if (reg.all_of<BoxColliderComponent>(e)) {
        auto& col = reg.get<BoxColliderComponent>(e);

        b2ShapeDef sd = b2DefaultShapeDef();
        sd.density = std::max(0.f, col.density);
        sd.material.friction = std::max(0.f, col.friction);
        sd.material.restitution = std::clamp(col.restitution, 0.f, 1.f);
        // Contact event'lerini HER ZAMAN aç: çarpışma callback'lerinin
        // enablePhysics'ten önce mi sonra mı kaydedildiği fark etmez (sıra
        // tuzağı yok). step() zaten handler yoksa erken çıkar — boşa iş olmaz.
        sd.enableContactEvents = true;
        sd.enableSensorEvents = true;
        sd.isSensor = col.isSensor;
        // Çarpışma katmanları: iki şekil ancak KARŞILIKLI olarak birbirinin
        // maskesindeyse temas eder (bkz. CollisionLayer).
        sd.filter.categoryBits = col.categoryBits;
        sd.filter.maskBits     = col.maskBits;

        const float hx = std::max(std::abs(col.size.x) * scaleX * 0.5f /
                                  PIXELS_PER_METER, 0.0001f);
        const float hy = std::max(std::abs(col.size.y) * scaleY * 0.5f /
                                  PIXELS_PER_METER, 0.0001f);
        const b2Vec2 center = { col.offset.x * scaleX / PIXELS_PER_METER,
                                col.offset.y * scaleY / PIXELS_PER_METER };
        b2Polygon box = b2MakeOffsetBox(hx, hy, center, b2Rot_identity);

        b2ShapeId shape = b2CreatePolygonShape(body, &sd, &box);
        col.runtimeFixture = new b2ShapeId(shape);
    }

    // Circle collider
    if (reg.all_of<CircleColliderComponent>(e)) {
        auto& col = reg.get<CircleColliderComponent>(e);

        b2ShapeDef sd = b2DefaultShapeDef();
        sd.density = std::max(0.f, col.density);
        sd.material.friction = std::max(0.f, col.friction);
        sd.material.restitution = std::clamp(col.restitution, 0.f, 1.f);
        sd.enableContactEvents = true;   // her zaman aç (box ile aynı gerekçe)
        sd.enableSensorEvents = true;
        sd.isSensor = col.isSensor;
        sd.filter.categoryBits = col.categoryBits;
        sd.filter.maskBits     = col.maskBits;

        b2Circle circle;
        circle.center = { col.offset.x * scaleX / PIXELS_PER_METER,
                          col.offset.y * scaleY / PIXELS_PER_METER };
        circle.radius = std::max(std::abs(col.radius) * std::max(scaleX, scaleY) /
                                 PIXELS_PER_METER, 0.0001f);

        b2ShapeId shape = b2CreateCircleShape(body, &sd, &circle);
        col.runtimeFixture = new b2ShapeId(shape);
    }

    // Kutu dışındaki şekillerin ortak ayarları.
    auto makeShapeDef = [](float density, float friction, float restitution, bool sensor,
                           std::uint16_t category, std::uint16_t mask, bool oneWay) {
        b2ShapeDef sd = b2DefaultShapeDef();
        sd.density = std::max(0.f, density);
        sd.material.friction = std::max(0.f, friction);
        sd.material.restitution = std::clamp(restitution, 0.f, 1.f);
        sd.enableContactEvents = true;
        sd.enableSensorEvents = true;
        sd.isSensor = sensor;
        sd.filter.categoryBits = category;
        sd.filter.maskBits = mask;
        if (oneWay && !sensor) {
            sd.enablePreSolveEvents = true;
            sd.userData = oneWayTag();
        }
        return sd;
    };
    auto toLocal = [scaleX, scaleY, &worldScale](const glm::vec2& p) {
        // Aynalanmış (negatif ölçekli) nesnede şekil de aynalanır.
        return b2Vec2{ p.x * scaleX * (worldScale.x < 0.f ? -1.f : 1.f) / PIXELS_PER_METER,
                       p.y * scaleY * (worldScale.y < 0.f ? -1.f : 1.f) / PIXELS_PER_METER };
    };

    // Kapsül
    if (auto* col = reg.try_get<CapsuleColliderComponent>(e)) {
        const b2ShapeDef sd = makeShapeDef(col->density, col->friction, col->restitution,
                                           col->isSensor, col->categoryBits, col->maskBits, false);
        const float along = col->horizontal ? scaleX : scaleY;
        const float across = col->horizontal ? scaleY : scaleX;
        const float radius = std::max(std::abs(col->radius) * across, 0.01f);
        const float half = std::max(0.f, std::abs(col->height) * along * 0.5f - radius);
        const b2Vec2 c = toLocal(col->offset);
        b2ShapeId shape;
        if (half < 0.01f) {   // boy ≤ çap: daire
            b2Circle circle{ c, radius / PIXELS_PER_METER };
            shape = b2CreateCircleShape(body, &sd, &circle);
        } else {
            const b2Vec2 d = col->horizontal ? b2Vec2{ half / PIXELS_PER_METER, 0.f }
                                             : b2Vec2{ 0.f, half / PIXELS_PER_METER };
            b2Capsule capsule{ b2Sub(c, d), b2Add(c, d), radius / PIXELS_PER_METER };
            shape = b2CreateCapsuleShape(body, &sd, &capsule);
        }
        col->runtimeFixture = new b2ShapeId(shape);
    }

    // Çokgen: dışbükey ve ≤ 8 köşe ise tek şekil, değilse üçgenlere bölünür.
    if (auto* col = reg.try_get<PolygonColliderComponent>(e); col && col->points.size() >= 3) {
        const b2ShapeDef sd = makeShapeDef(col->density, col->friction, col->restitution,
                                           col->isSensor, col->categoryBits, col->maskBits,
                                           col->oneWay);
        auto* shapes = new ShapeList();
        std::vector<b2Vec2> pts;
        for (const glm::vec2& p : col->points) pts.push_back(toLocal(p));
        auto addHull = [&](const b2Vec2* points, int count) {
            const b2Hull hull = b2ComputeHull(points, count);
            if (hull.count < 3) return;
            const b2Polygon polygon = b2MakePolygon(&hull, 0.f);
            shapes->push_back(b2CreatePolygonShape(body, &sd, &polygon));
        };
        if (pts.size() <= B2_MAX_POLYGON_VERTICES && isConvex(pts)) {
            addHull(pts.data(), static_cast<int>(pts.size()));
        } else {
            std::vector<std::uint32_t> indices;
            if (Geometry2D::triangulate(col->points, indices)) {
                for (size_t i = 0; i + 2 < indices.size(); i += 3) {
                    const b2Vec2 tri[3] = { pts[indices[i]], pts[indices[i + 1]], pts[indices[i + 2]] };
                    addHull(tri, 3);
                }
            } else {
                LOG_WARN("Çokgen çarpıştırıcı üçgenlenemedi (kendini kesiyor olabilir).");
            }
        }
        col->runtimeShapes = shapes;
    }

    // Kenar: her ardışık nokta çifti iki yanlı bir doğru parçası.
    if (auto* col = reg.try_get<ChainColliderComponent>(e); col && col->points.size() >= 2) {
        const b2ShapeDef sd = makeShapeDef(0.f, col->friction, col->restitution, false,
                                           col->categoryBits, col->maskBits, col->oneWay);
        auto* shapes = new ShapeList();
        const size_t n = col->points.size();
        const size_t edges = col->closed && n > 2 ? n : n - 1;
        for (size_t i = 0; i < edges; ++i) {
            const b2Segment segment{ toLocal(col->points[i]), toLocal(col->points[(i + 1) % n]) };
            if (b2DistanceSquared(segment.point1, segment.point2) < 1e-8f) continue;
            shapes->push_back(b2CreateSegmentShape(body, &sd, &segment));
        }
        col->runtimeShapes = shapes;
    }

    // Kutu ve çokgen tek yönlü olabilir (kutu yukarıda oluşturuldu).
    if (auto* bc = reg.try_get<BoxColliderComponent>(e); bc && bc->oneWay && !bc->isSensor &&
                                                          bc->runtimeFixture) {
        const b2ShapeId shape = *static_cast<b2ShapeId*>(bc->runtimeFixture);
        b2Shape_SetUserData(shape, oneWayTag());
        b2Shape_EnablePreSolveEvents(shape, true);
    }

    // Bu gövdeyi bekleyen eklemler (sonradan doğan nesne, bağlandığı gövde).
    if (!m_binding) createPendingJoints();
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
        createJoint(e);
    }
}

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
        other = m_scene->findByTagOrGroup(joint->connectedTo);
        if (other == entt::null || other == e) return false;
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
    const float restLength = joint->length > 0.f
        ? joint->length / PIXELS_PER_METER
        : glm::distance(worldSelf, worldOther) / PIXELS_PER_METER;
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
    return true;
}

// ──────────────────────────────────────────────────────────────────────────────
void PhysicsWorld::step(float dt) {
    if (!m_scene) return;
    createPendingBodies();

    // "Spiral of death" koruması
    if (!std::isfinite(dt) || dt <= 0.f) return;
    dt = std::min(dt, 0.1f);

    // Ağaçtaki sabit/kinematik gövdeler ebeveynleriyle birlikte hareket eder
    // (oyuncuya bağlı bir kılıç alanı, hareketli platformun üstündeki tetik).
    // Dinamik gövdeleri fizik sürer; onlar ebeveyni izlemez (Godot RigidBody2D).
    {
        // Yalnız ağaçtaki nesneler taranır (EnTT en küçük havuzu dolaşır):
        // ağaçta olmayan binlerce gövdeye her kare dokunulmaz.
        auto& reg = m_scene->getRegistry();
        auto bodies = reg.view<RelationshipComponent, TransformComponent, RigidBodyComponent>();
        for (auto e : bodies) {
            if (!Hierarchy::hasParent(reg, e)) continue;
            auto& rb = bodies.get<RigidBodyComponent>(e);
            if (rb.type == RigidBodyComponent::BodyType::Dynamic || !rb.runtimeBody) continue;
            const b2BodyId body = *static_cast<b2BodyId*>(rb.runtimeBody);
            if (!b2Body_IsValid(body)) continue;
            const Hierarchy::World w = Hierarchy::world(reg, e);
            const b2Vec2 target = toMetersVec(w.position);
            const b2Rot rot = b2MakeRot(glm::radians(w.rotationDegrees()));
            const b2Vec2 current = b2Body_GetPosition(body);
            const b2Rot currentRot = b2Body_GetRotation(body);
            if (std::abs(current.x - target.x) > 1e-5f || std::abs(current.y - target.y) > 1e-5f ||
                std::abs(b2Rot_GetAngle(currentRot) - b2Rot_GetAngle(rot)) > 1e-5f)
                b2Body_SetTransform(body, target, rot);
        }
    }

    m_accumulator += dt;
    int stepCount = 0;
    const auto stepStart = std::chrono::steady_clock::now();
    while (m_accumulator >= FIXED_TIMESTEP && stepCount < MAX_STEPS_PER_FRAME) {
        m_serialStep = JobSystem::get().workerCount() <= 1 ||
                       b2World_GetAwakeBodyCount(m_worldId) < s_parallelBodyThreshold;
        b2World_Step(m_worldId, FIXED_TIMESTEP, SUB_STEP_COUNT);
        // Box2D olay dizileri yalnız son adıma aittir: hareket ve çarpışma
        // olayları her sabit adımın hemen ardından okunur (düşük FPS'te bir
        // karede birden çok adım atılırsa da hiçbiri kaybolmaz).
        syncMovedBodies();
        processCollisionEvents();
        m_accumulator -= FIXED_TIMESTEP;
        stepCount++;
    }
    if (stepCount > 0)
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
        if (!rb || !t || rb->type == RigidBodyComponent::BodyType::Static) continue;

        const b2Vec2 pos = ev.transform.p;
        if (Hierarchy::hasParent(reg, e)) {
            // Ağaçtaki nesne: gövdenin dünya konumu ebeveyne göre yerele çevrilir.
            if (rb->type != RigidBodyComponent::BodyType::Dynamic) continue;  // ebeveyni izliyor
            const float angle = rb->fixedRotation
                ? Hierarchy::world(reg, e).rotationDegrees()
                : glm::degrees(b2Rot_GetAngle(ev.transform.q));
            Hierarchy::setWorldPose(reg, e, { toPixels(pos.x), toPixels(pos.y) }, angle);
            continue;
        }
        t->position.x = toPixels(pos.x);
        t->position.y = toPixels(pos.y);
        if (!rb->fixedRotation)
            t->rotation.z = glm::degrees(b2Rot_GetAngle(ev.transform.q));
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
    if (m_onBegin) for (const CollisionInfo& info : begins) m_onBegin(info);
    if (m_onEnd) for (const CollisionInfo& info : ends) m_onEnd(info);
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
            if (b2Body_IsValid(*id))
                b2DestroyBody(*id);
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
