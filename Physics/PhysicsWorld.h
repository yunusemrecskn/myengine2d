#pragma once
#include <glm/glm.hpp>
#include <box2d/box2d.h>
#include <entt/entt.hpp>
#include <functional>
#include <vector>

class Scene;

// ══════════════════════════════════════════════════════════════════════════════
//  Physics World — Box2D v3 API
//  Her sahnenin kendi PhysicsWorld'ü vardır.
//
//  Birim dönüşümü:
//    Box2D metre-saniye birimlerinde çalışır (1 metre = 32 piksel).
//    Oyun kodu piksel kullanır, PIXELS_PER_METER ile çeviririz.
// ══════════════════════════════════════════════════════════════════════════════

struct CollisionInfo {
    entt::entity a;
    entt::entity b;
};

class PhysicsWorld {
public:
    static constexpr float PIXELS_PER_METER = 32.f;

    static inline float  toMeters(float px) { return px / PIXELS_PER_METER; }
    static inline float  toPixels(float m) { return m * PIXELS_PER_METER; }
    static inline b2Vec2 toMetersVec(const glm::vec2& p) { return { p.x / PIXELS_PER_METER, p.y / PIXELS_PER_METER }; }
    static inline glm::vec2 toPixelsVec(const b2Vec2& m) { return { m.x * PIXELS_PER_METER, m.y * PIXELS_PER_METER }; }

    PhysicsWorld();
    ~PhysicsWorld();

    void bindScene(Scene* scene);
    void step(float dt);

    void setGravity(const glm::vec2& g);

    using CollisionCallback = std::function<void(const CollisionInfo&)>;
    void onCollisionBegin(CollisionCallback cb) { m_onBegin = std::move(cb); }
    void onCollisionEnd(CollisionCallback cb) { m_onEnd = std::move(cb); }

    b2WorldId getWorldId() const { return m_worldId; }
    Scene* getScene()   const { return m_scene; }

    // Runtime'da yeni entity için gövde oluştur (editör Play / dinamik spawn)
    void createBodyForEntity(entt::entity e);

    // Tekil entity'nin Box2D gövdesini + heap handle'larını güvenle yok eder.
    // Scene::destroyEntity bunu çağırır → silinen entity'den 'hayalet collider' kalmaz.
    void destroyBody(entt::entity e);

private:
    void processCollisionEvents();

    b2WorldId m_worldId = b2_nullWorldId;
    Scene* m_scene = nullptr;

    float m_accumulator = 0.f;
    static constexpr float FIXED_TIMESTEP = 1.f / 60.f;
    static constexpr int   SUB_STEP_COUNT = 4;
    static constexpr int   MAX_STEPS_PER_FRAME = 5; // spiral of death koruması

    CollisionCallback m_onBegin;
    CollisionCallback m_onEnd;
};
