#pragma once
#include "Core/Export.h"
#include "Scene/SceneService.h"
#include <glm/glm.hpp>
#include <box2d/box2d.h>
#include <entt/entt.hpp>
#include <cstdint>
#include <functional>
#include <vector>

class Scene;
struct RigidBodyComponent;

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

// Sahnenin servisidir (Scene::enablePhysics kurar, sahne kapanırken kapanır).
class MYENGINE_API PhysicsWorld : public SceneService {
public:
    static constexpr float PIXELS_PER_METER = 32.f;

    static inline float  toMeters(float px) { return px / PIXELS_PER_METER; }
    static inline float  toPixels(float m) { return m * PIXELS_PER_METER; }
    static inline b2Vec2 toMetersVec(const glm::vec2& p) { return { p.x / PIXELS_PER_METER, p.y / PIXELS_PER_METER }; }
    static inline glm::vec2 toPixelsVec(const b2Vec2& m) { return { m.x * PIXELS_PER_METER, m.y * PIXELS_PER_METER }; }

    PhysicsWorld();
    ~PhysicsWorld() override;
    // Sahne nesneyi yok etmeden hemen önce: gövdesi dünyada "hayalet" kalmasın.
    void onEntityDestroying(entt::entity e) override { destroyBody(e); }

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
    // Oyun sırasında Fizik Gövdesi ya da çarpıştırıcı eklenen nesneler: bir
    // sonraki adımın başında gövdeleri kurulur (çarpıştırıcısı sonradan
    // eklenen gövde hızını koruyarak yeniden kurulur). Script'ten üretilen
    // nesne aynı karede hız alabilsin diye hemen de çağrılabilir.
    void createPendingBodies();

    // Şekil tek yönlü platform mu (Box/Polygon/ChainCollider::oneWay)?
    static bool isOneWayShape(b2ShapeId shape);

    // Gövdeleri hazır olan ama henüz kurulmamış eklemleri kurar (JointComponent).
    void createPendingJoints();

    // Tekil entity'nin Box2D gövdesini + heap handle'larını güvenle yok eder.
    // Scene::destroyEntity bunu çağırır → silinen entity'den 'hayalet collider' kalmaz.
    void destroyBody(entt::entity e);

    // Son fizik adımının süresi (ms) ve o adımda çok iş parçacığı kullanıldı mı.
    float lastStepMs() const { return m_lastStepMs; }
    bool  lastStepParallel() const { return !m_serialStep; }

    // Bu sayının altında uyanık gövde varken adım tek iş parçacığında atılır:
    // küçük dünyalarda iş parçacığı eşitlemesinin maliyeti kazançtan büyüktür.
    // (Testler ve ayar için değiştirilebilir; 0 = her zaman paralel.)
    // Script API'sinin hız/itme birimi (Ayarlar > Fizik katmanları > Script hız
    // birimi). true: piksel/sn (editörle aynı, yeni projeler); false: metre/sn
    // (4.1 öncesi projeler; 1 m = 32 px). Karakter Gövdesi her zaman piksel.
    static void setScriptPixelUnits(bool pixels);
    static bool scriptPixelUnits();
    // Script hızını Box2D'nin birimine çeviren çarpan.
    static float scriptToMeters();

    static void setParallelBodyThreshold(int bodies);
    static int  parallelBodyThreshold();

    // ── Sabit adım ve interpolasyon (C1.2) ──────────────────────────────
    // Her sabit fizik adımından hemen önce çağrılır (script'lerin
    // onFixedUpdate'i; Runtime kurar). Fizik script'leri bilmez.
    using SubstepHook = void (*)(Scene& scene, float fixedDt);
    static void setSubstepHook(SubstepHook hook);
    // Bir adımın içindeyken true: o an uygulanan kuvvet o adıma verilir.
    static bool inFixedStep();
    // Proje ayarı (Ayarlar > Fizik): dinamik gövdeler çizimde son iki fizik
    // pozu arasında oranlanır; 144 Hz ekranda 60 Hz fiziğin takılması biter.
    static void setInterpolationEnabled(bool on);
    static bool interpolationEnabled();
    // Son adımdan sonra artan sürenin adıma oranı (0..1).
    float interpolationAlpha() const;
    // Kök nesnenin çizimdeki pozu (x, y, açı); interpolasyon uygulanmıyorsa false.
    bool renderPose(entt::entity e, glm::vec3& out) const;
    // Çizimden önce dönüşümlere oranlı pozu yazar, sonra geri alır (oyun kodu
    // her zaman gerçek fizik pozunu görür).
    void beginRenderInterpolation();
    void endRenderInterpolation();

    // Statik engel geometrisi her değiştiğinde artar: statik gövde kuruldu,
    // silindi, taşındı, türü değişti ya da şekli değişti. Yol bulma ızgarası
    // (Scene::navigation) buna bakarak kendiliğinden yenilenir.
    std::uint64_t staticGeometryVersion() const { return m_staticVersion; }

private:
    // Gövde statikse statik geometri sürümünü artırır.
    void noteStaticChange(b2BodyId body);
    void noteShapeChange(const void* fixture);
    void noteShapeListChange(const void* shapes);
    bool createJoint(entt::entity e);
    // Eklem ayarları oyun sırasında değiştiyse: motor alanları yerinde
    // güncellenir, diğerleri eklemi yeniden kurar.
    void refreshJoints();
    // Bir adım öncesi ECS → Box2D eşitlemesi: değişen gövde ayarları ve
    // şekiller, oyun kodunun Transform'a yazdığı konumlar (kinematik gövde
    // hızla sürülür, diğerleri ışınlanır), biriken kuvvetler. steps: bu
    // karede atılacak sabit adım sayısı.
    void syncBodiesBeforeStep(int steps);
    // Kapalı nesnelerin (C1.1, DisabledTag) gövdelerini Box2D'de devre dışı bırakır.
    void syncEnabledBodies();
    // Gövde ayarlarını (tür, yerçekimi ölçeği, sönüm...) Box2D'ye yazar.
    void applyBodyConfig(entt::entity e, RigidBodyComponent& rb, b2BodyId body);
    // Çarpıştırıcıların Box2D şekillerini kurar. onlyMissing: yalnız şekli
    // olmayanlar (gövdesi olan nesneye sonradan eklenen çarpıştırıcı).
    // Kurulan şekil sayısı.
    int  buildShapes(entt::entity e, b2BodyId body, const glm::vec2& worldScale, bool onlyMissing);
    // Ayarı (boyut, ofset, ölçek, sensör...) değişen şekilleri yeniden kurar,
    // yalnız malzemesi değişenleri yerinde günceller.
    void refreshShapes();
    void onBodyComponentAdded(entt::registry& reg, entt::entity e);
    // Oyun sırasında bileşen kaldırılınca (script remove<T>(), Inspector)
    // Box2D tarafı da kaldırılır: dünyada görünmez gövde/şekil kalmaz,
    // tanıtıcılar sızmaz.
    void onRigidBodyRemoved(entt::registry& reg, entt::entity e);
    void onBoxRemoved(entt::registry& reg, entt::entity e);
    void onCircleRemoved(entt::registry& reg, entt::entity e);
    void onCapsuleRemoved(entt::registry& reg, entt::entity e);
    void onPolygonRemoved(entt::registry& reg, entt::entity e);
    void onChainRemoved(entt::registry& reg, entt::entity e);
    void onJointRemoved(entt::registry& reg, entt::entity e);
    void connectSignals(entt::registry& reg, bool connect);
    std::vector<entt::entity> m_pendingBodies;   // sonradan gövde/çarpıştırıcı alanlar
    b2BodyId groundBody();          // dünyaya sabit eklemlerin karşı gövdesi
    b2BodyId m_groundBody = b2_nullBodyId;
    bool     m_binding = false;     // bindScene gövde döngüsü sürüyor

    void processCollisionEvents();
    // Adımda hareket eden gövdelerin dönüşümlerini ECS'e yazar (Box2D'nin
    // hareket olayları: yalnız gerçekten hareket edenler, tek dizide).
    void syncMovedBodies();

    // Box2D görev sistemi köprüsü (Core/JobSystem).
    static void* enqueueTask(void (*task)(int, int, std::uint32_t, void*), int itemCount,
                             int minRange, void* taskContext, void* userContext);
    static void  finishTask(void* userTask, void* userContext);
    bool  m_serialStep = true;   // bu adım tek iş parçacığında mı
    float m_lastStepMs = 0.f;

    // Bu karenin adımlarında uygulanacaklar (syncBodiesBeforeStep doldurur).
    struct KinematicDrive {
        b2BodyId body;
        b2Vec2   fromPosition, toPosition;   // metre
        float    fromAngle, toAngle;         // radyan (toAngle en kısa yoldan)
    };
    struct ForceJob {
        b2BodyId body;
        b2Vec2   force;
        float    torque;
    };
    std::vector<KinematicDrive> m_drives;
    std::vector<ForceJob>       m_forces;
    std::uint64_t               m_staticVersion = 0;

    b2WorldId m_worldId = b2_nullWorldId;
    Scene* m_scene = nullptr;

    float m_accumulator = 0.f;
    std::uint32_t m_stepCounter = 0;          // sabit adım sayacı (interpolasyon)
    std::vector<entt::entity> m_lastMoved;    // son adımda hareket eden dinamik gövdeler
    std::vector<std::pair<entt::entity, glm::vec3>> m_renderSaved;   // çizim sonrası geri yazılacak
    bool  m_hasDisabledBodies = false;   // devre dışı gövde var: açılınca geri alınır
    static constexpr float FIXED_TIMESTEP = 1.f / 60.f;
    static constexpr int   SUB_STEP_COUNT = 4;
    static constexpr int   MAX_STEPS_PER_FRAME = 5; // spiral of death koruması

    CollisionCallback m_onBegin;
    CollisionCallback m_onEnd;
};
