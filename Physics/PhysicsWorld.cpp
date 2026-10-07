#include "Physics/PhysicsWorld.h"
#include "Scene/Scene.h"
#include "Scene/Hierarchy.h"
#include "ECS/Components.h"
#include "Core/Types.h"
#include "Core/JobSystem.h"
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

// ──────────────────────────────────────────────────────────────────────────────

int PhysicsWorld::s_parallelBodyThreshold = 128;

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
    LOG_INFO("PhysicsWorld (Box2D v3) created — " << workers << " işçi.");
}

PhysicsWorld::~PhysicsWorld() {
    // Heap'te tuttuğumuz b2BodyId/b2ShapeId handle'larını temizle
    if (m_scene) {
        auto& reg = m_scene->getRegistry();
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
    for (auto e : view) {
        createBodyForEntity(e);
    }

    LOG_INFO("PhysicsWorld bound to scene: " << scene->getName());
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
    }

    // Body tanımı
    b2BodyDef bd = b2DefaultBodyDef();
    switch (rb.type) {
    case RigidBodyComponent::BodyType::Static:    bd.type = b2_staticBody;    break;
    case RigidBodyComponent::BodyType::Dynamic:   bd.type = b2_dynamicBody;   break;
    case RigidBodyComponent::BodyType::Kinematic: bd.type = b2_kinematicBody; break;
    }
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
}

// ──────────────────────────────────────────────────────────────────────────────
void PhysicsWorld::step(float dt) {
    if (!m_scene) return;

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
}
