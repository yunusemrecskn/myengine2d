#pragma once
#include <entt/entt.hpp>
#include <string>
#include <memory>
#include <functional>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "Scene/Components/Components.h"
#include "Scene/EventBus.h"
#include "Scene/SystemPipeline.h"
#include "Scene/Timers.h"
#include "Scene/TweenManager.h"

class Entity;
class PhysicsWorld;
namespace Navigation { class Grid; }
struct CollisionInfo;

// ══════════════════════════════════════════════════════════════════════════════
//  SceneSettings — Sahneye ait çalışma zamanı ayarları
//
//  Sahne dosyasına ("settings") yazılır. Editörün Oynat modu ve dışa aktarılan
//  oyun sahneyi AYNI değerlerle çalıştırır; ayar editörde değil sahnededir.
// ══════════════════════════════════════════════════════════════════════════════
// ── Görüntü ortamı (Godot'taki WorldEnvironment'ın 2D karşılığı) ──────────
// Arka plan rengi ve sahnenin üstüne uygulanan ekran efektleri. Efektlerden
// biri açıksa sahne HDR bir ara hedefe çizilir ve tam ekran geçişlerle
// (Renderer/PostProcess) pencereye birleştirilir; ekrana sabit metinler (HUD)
// efektlerden SONRA çizilir, etkilenmez.
struct EnvironmentSettings {
    glm::vec4 background = { 0.10f, 0.10f, 0.15f, 1.f };   // ekranın temizlendiği renk
    // Ortam ışığı (Godot CanvasModulate): ışıksız yerlerin rengi. Beyaz ve
    // sahnede ışık yoksa aydınlatma tamamen kapalıdır (ek maliyet yok).
    glm::vec3 ambientLight = { 1.f, 1.f, 1.f };

    // Parlama (glow / bloom): eşiği aşan parlak yerler çevresine taşar.
    // HDR ara hedef sayesinde üst üste binen toplamalı (Add) çizimler 1'i
    // aşar — ateş, ışık, büyü efektleri en çok onlar parlar.
    bool  glow = false;
    float glowIntensity = 0.8f;
    float glowThreshold = 0.8f;
    float glowSpread    = 1.f;      // 0.5 dar .. 2 geniş

    // Renk ayarı
    bool      adjust = false;
    float     brightness = 1.f;
    float     contrast   = 1.f;
    float     saturation = 1.f;
    glm::vec3 tint = { 1.f, 1.f, 1.f };

    // Vinyet: kenarlar karartılır (ya da renklendirilir).
    bool      vignette = false;
    float     vignetteIntensity  = 0.45f;
    float     vignetteSmoothness = 0.6f;
    glm::vec3 vignetteColor = { 0.f, 0.f, 0.f };

    bool postEnabled() const { return glow || adjust || vignette; }

    bool operator==(const EnvironmentSettings& o) const {
        return background == o.background && ambientLight == o.ambientLight && glow == o.glow &&
               glowIntensity == o.glowIntensity && glowThreshold == o.glowThreshold &&
               glowSpread == o.glowSpread && adjust == o.adjust &&
               brightness == o.brightness && contrast == o.contrast &&
               saturation == o.saturation && tint == o.tint && vignette == o.vignette &&
               vignetteIntensity == o.vignetteIntensity &&
               vignetteSmoothness == o.vignetteSmoothness && vignetteColor == o.vignetteColor;
    }
    bool operator!=(const EnvironmentSettings& o) const { return !(*this == o); }
};

// ── Yol bulma ızgarası (Systems/Navigation) ──────────────────────────────
struct NavigationSettings {
    float cellSize = 16.f;      // px; küçük hücre daha hassas ama daha yavaş
    float agentRadius = 12.f;   // px; engellerden bu kadar uzak durulur
    bool  diagonal = true;      // çapraz yürüyüş (köşe kesmeden)
    bool operator==(const NavigationSettings& o) const {
        return cellSize == o.cellSize && agentRadius == o.agentRadius && diagonal == o.diagonal;
    }
    bool operator!=(const NavigationSettings& o) const { return !(*this == o); }
};

// ── Fizik temas olayları (scene.events()) ────────────────────────────────
// Katı temas başladı/bitti ya da bir Tetik alanına girildi/çıkıldı. Script'te
// onCollision / onCollisionEnd bunları bu nesneye süzer.
struct CollisionStarted { entt::entity a; entt::entity b; };
struct CollisionEnded   { entt::entity a; entt::entity b; };

struct SceneSettings {
    glm::vec2   gravity = { 0.f, -800.f };  // px/s² (25 m/s² × 32 px/m)
    std::string music;                     // boş → sahne açılınca müzik susar
    float       musicVolume = 0.5f;        // 0..1
    EnvironmentSettings environment;
    NavigationSettings  navigation;

    bool operator==(const SceneSettings& o) const {
        return gravity == o.gravity && music == o.music && musicVolume == o.musicVolume &&
               environment == o.environment && navigation == o.navigation;
    }
};

// ══════════════════════════════════════════════════════════════════════════════
//  Scene
//  Entity'lerin + opsiyonel bir PhysicsWorld'ün yaşadığı ortam.
//
//  Sahne yaşam döngüsü:
//    1) Entity'leri oluştur (createEntity, component ekle)
//    2) enablePhysics() çağır — RigidBody'leri Box2D'ye aktarır
//    3) setCollisionHandler() ile çarpışma callback'lerini kaydet
//    4) onUpdate() her frame çağrılır
//
//  JSON yüklerken:
//    1) SceneSerializer::deserialize entity'leri yükler
//       (RigidBody, Collider, Script ismi dahil — her şey JSON'dan gelir)
//    2) Scene::enablePhysics() ile fizik aktif edilir
//    3) Scene::setCollisionHandler() ile callback'ler bağlanır (önceden kaydedilmişse
//       aynı handler LoadedScene'de de kullanılır)
// ══════════════════════════════════════════════════════════════════════════════

class Scene {
public:
    explicit Scene(std::string name = "New Scene");
    virtual ~Scene();

    // Entity
    Entity createEntity(const std::string& name = "Entity");
    // parent'ın çocuğu olarak oluşturur; yerel (0,0) ebeveynin konumudur.
    // Ağaç işlemleri (ebeveyn değiştirme, dünya konumu): Scene/Hierarchy.h
    Entity createChild(entt::entity parent, const std::string& name = "Entity");
    // Nesneyi bütün çocuklarıyla birlikte HEMEN yok eder.
    void   destroyEntity(Entity entity);
    // Kare sonunda yok eder (Godot queue_free): bu karenin geri kalanında
    // nesne hâlâ geçerlidir. Script'ler kendini ya da başkasını silerken bunu
    // kullanır; döngünün ortasında silmenin bütün tehlikelerini önler.
    void   queueDestroy(entt::entity e);
    bool   isQueuedForDestroy(entt::entity e) const;

    // Güncelleme: boru hattındaki sistemleri sırayla çalıştırır.
    virtual void onUpdate(float dt);

    // ── Sistemler (Faz B6) ─────────────────────────────────────────────
    // Sahnenin kare başına çalıştırdığı sistemler. Sahne onları tanımaz;
    // varsayılan sırayı üst katman kurar (Runtime/DefaultSystems). Kurucu,
    // setDefaultSystems ile verilmiş kurulumu uygular.
    SystemPipeline&       systems()       { return m_systems; }
    const SystemPipeline& systems() const { return m_systems; }
    using SystemInstaller = void (*)(Scene&);
    static void setDefaultSystems(SystemInstaller installer);
    // Script örneğini yıkan işlev (Gameplay kurar: onDestroy, hot reload
    // modülü). Sahne bileşen silinirken ve nesne yok edilirken bunu çağırır.
    using ScriptInstanceDestroyer = void (*)(NativeScriptComponent&);
    static void setScriptInstanceDestroyer(ScriptInstanceDestroyer destroyer);

    // Sistem adımları (boru hattındaki sistemler çağırır).
    // Kamera takibi/sınırları/sarsıntısı — CameraComponent alanlarına göre.
    void updateCameras(float dt);
    // queueDestroy ile istenenleri yok eder (kare sonu).
    void flushDestroyQueue();

    // ── Yığında örtülme ────────────────────────────────────────────────
    // SceneManager üstüne sahne itilince true, üstteki kalkınca false verir.
    // Örtülen sahne güncellenmez; o an çalan AudioSource'ları da bekler ve
    // sahne yeniden açılınca kaldıkları yerden sürer. Müzik globaldir, değişmez.
    void setCovered(bool covered);
    bool isCovered() const { return m_covered; }

    // Testler için: onUpdate her sistem adımının adını (çağrı sırasıyla) bu
    // listeye ekler. nullptr kapatır. Mimari değişiklikleri sırayı korumalı.
    void setSystemTrace(std::vector<std::string>* out) { m_systemTrace = out; }

    // Erişim
    entt::registry& getRegistry() { return m_registry; }
    const std::string& getName() const { return m_name; }
    void setName(const std::string& n) { m_name = n; }   // v3: yüklemede geri al
    entt::entity       getPrimaryCamera() const;

    // Tag ile entity bul (birden fazlaysa ilkini döndürür)
    entt::entity findByTag(const std::string& tag) const;
    // Aynı ada sahip TÜM entity'ler ("Coin", "Enemy" ...).
    std::vector<Entity> findAllByTag(const std::string& tag);

    // ── Gruplar (Godot node groups) ────────────────────────────────────
    // Tag tek bir isimdir; grup ise bir entity'nin ait olabileceği çoklu,
    // sorgulanabilir kümedir. Oyun kodu tek tek nesne aramak yerine anlamlı
    // kümelerle çalışır: "enemy", "pickup", "solid", "checkpoint" ...
    void addToGroup(entt::entity e, const std::string& group);
    void removeFromGroup(entt::entity e, const std::string& group);
    bool isInGroup(entt::entity e, const std::string& group) const;
    std::vector<Entity> findAllInGroup(const std::string& group);
    Entity findFirstInGroup(const std::string& group);
    // Gruptaki her entity için çağır (silme güvenli: önce liste toplanır).
    void forEachInGroup(const std::string& group,
                        const std::function<void(Entity)>& fn);

    // Ad ya da grup adıyla arar — kamera takibi gibi "hangisi olursa" durumları
    // için tek çağrı yeter.
    entt::entity findByTagOrGroup(const std::string& name) const;

    // ── Sahne servisleri ───────────────────────────────────────────────
    // Üçü de sahneye aittir: oyun duraklayınca donar, sahne değişince silinir.
    TimerManager& timers() { return m_timers; }
    TweenManager& tweens() { return m_tweens; }
    EventBus&     events() { return m_events; }

    // Sahne ayarları (yerçekimi, müzik) — sahne dosyasıyla birlikte saklanır.
    SceneSettings&       settings()       { return m_settings; }
    const SceneSettings& settings() const { return m_settings; }

    // Kısayollar — en sık kullanılan üç çağrı.
    //   after(2.f, [&]{ ... });            // 2 saniye sonra bir kez
    //   every(0.5f, [&]{ ... });           // her yarım saniyede
    //   tween(e).moveBy({0,40}, 0.3f);     // özellik animasyonu
    TimerHandle after(float seconds, std::function<void()> fn,
                      entt::entity owner = entt::null) {
        return m_timers.after(seconds, std::move(fn), owner);
    }
    TimerHandle every(float seconds, std::function<void()> fn,
                      entt::entity owner = entt::null) {
        return m_timers.every(seconds, std::move(fn), owner);
    }
    void cancelTimer(TimerHandle handle) { m_timers.cancel(handle); }
    TweenManager::Builder tween(entt::entity e) { return m_tweens.on(e); }

    // Birincil kamerayı sarsar (hasar/patlama geri bildirimi).
    void shakeCamera(float strength, float duration);

    // ── Fizik ──────────────────────────────────────────────────────────
    void enablePhysics(const glm::vec2& gravity = { 0.f, -600.f });
    PhysicsWorld* getPhysicsWorld() { return m_physicsWorld.get(); }

    // Yol bulma ızgarası: ilk istekte sahnenin engellerinden kurulur. Statik
    // fizik engelleri değişince (kapı silindi, duvar taşındı) kendiliğinden
    // yenilenir; fiziksiz sahnede tilemap hücreleri değişince ya da hemen
    // yenilensin istenince invalidateNavigation() çağrılır.
    const Navigation::Grid& navigation();
    void invalidateNavigation() { m_navigationDirty = true; }
    // Kurulmuş ve güncel ızgara (F1 görünümü için; kurmaz). Yoksa nullptr.
    const Navigation::Grid* builtNavigation() const {
        return m_navigationDirty ? nullptr : m_navigation.get();
    }
    bool hasPhysics() const { return m_physicsWorld != nullptr; }

    // ── Collision handler (rebind edilebilir) ──────────────────────────
    // Bu callback'ler sahne tarafından hatırlanır. enablePhysics'ten sonra
    // tekrar setCollisionHandler çağırmak yeterli — yüklenen sahneler de
    // aynı handler'ı kullanır.
    using CollisionHandler = std::function<void(Scene&, const CollisionInfo&)>;
    void setOnCollisionBegin(CollisionHandler h);
    void setOnCollisionEnd(CollisionHandler h);
    // Temasları CollisionStarted / CollisionEnded olayı olarak yayınlar
    // (Script::onCollision açar; kimse dinlemiyorsa fizik olay okumaz).
    void enableCollisionEvents();

    // Bir nesnenin temaslarını dinler (Script::onCollision bunu kullanır).
    // Temas yalnız o nesnenin dinleyicilerine gider: 300 düşman dinlese de
    // her temas yalnız iki nesneye bakar. began=false → temas bitişi.
    // Dönen kimlikle unlistenCollisions kaldırır.
    using EntityCollisionFn = std::function<void(entt::entity other)>;
    std::uint64_t listenCollisions(entt::entity self, bool began, EntityCollisionFn fn);
    void          unlistenCollisions(std::uint64_t id);

    template<typename... Components, typename Func>
    void forEach(Func fn) {
        m_registry.view<Components...>().each(fn);
    }

protected:
    void bindCollisionDispatch();
    void dispatchCollision(entt::entity self, entt::entity other, bool began);

    std::string    m_name;
    entt::registry m_registry;
    std::unique_ptr<PhysicsWorld> m_physicsWorld;
    std::unique_ptr<Navigation::Grid> m_navigation;
    bool m_navigationDirty = true;
    std::uint64_t m_navigationVersion = 0;   // kurulduğu andaki statik geometri sürümü
    float m_navigationAge = 0.f;             // son kurulumdan beri geçen sahne süresi

    TimerManager m_timers;
    TweenManager m_tweens;
    EventBus     m_events;
    SceneSettings m_settings;

    CollisionHandler m_onBegin;
    CollisionHandler m_onEnd;
    bool m_collisionEvents = false;

    std::vector<entt::entity> m_destroyQueue;   // queueDestroy: kare sonunda (sırayla)
    std::unordered_set<entt::entity> m_destroySet;   // isQueuedForDestroy: O(1)
    bool m_covered = false;
    std::vector<std::string>* m_systemTrace = nullptr;
    SystemPipeline m_systems;
    bool m_systemsInstalled = false;
    std::vector<entt::entity> m_coverPaused;    // setCovered(true)'nun beklettiği sesler

    // Nesne başına çarpışma dinleyicileri (listenCollisions).
    struct CollisionListener {
        std::uint64_t id = 0;
        bool began = true;
        bool alive = true;
        std::shared_ptr<EntityCollisionFn> fn;   // çağrı sırasında liste büyüse de güvende
    };
    std::unordered_map<entt::entity, std::vector<CollisionListener>> m_collisionListeners;
    std::unordered_map<std::uint64_t, entt::entity> m_collisionListenerOwner;
    std::uint64_t m_nextCollisionListener = 0;
    int  m_collisionDispatchDepth = 0;
    bool m_collisionListenersDirty = false;

    friend class Entity;
};

// ══════════════════════════════════════════════════════════════════════════════
//  Entity (ince sarmalayıcı)
// ══════════════════════════════════════════════════════════════════════════════
class Entity {
public:
    Entity() = default;
    Entity(entt::entity handle, Scene* scene) : m_handle(handle), m_scene(scene) {}

    template<typename T, typename... Args>
    T& addComponent(Args&&... args) {
        return m_scene->m_registry.emplace<T>(m_handle, std::forward<Args>(args)...);
    }

    template<typename T>
    T& getComponent() {
        return m_scene->m_registry.get<T>(m_handle);
    }

    template<typename T>
    bool hasComponent() const {
        return m_scene->m_registry.all_of<T>(m_handle);
    }

    template<typename T>
    void removeComponent() {
        m_scene->m_registry.remove<T>(m_handle);
    }

    bool isValid() const {
        return m_scene && m_scene->m_registry.valid(m_handle);
    }

    entt::entity getHandle() const { return m_handle; }
    operator bool() const { return isValid(); }
    bool operator==(const Entity& other) const { return m_handle == other.m_handle; }

private:
    entt::entity m_handle = entt::null;
    Scene* m_scene = nullptr;
};