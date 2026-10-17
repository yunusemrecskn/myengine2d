#include "Scene/Scene.h"
#include "Scene/Hierarchy.h"
#include "ECS/ScriptRegistry.h"
#include "Audio/AudioEngine.h"
#include "Physics/PhysicsWorld.h"
#include <cmath>
#include "Systems/Navigation.h"
#include "Systems/ParticleSystem.h"
#include "Systems/UISystem.h"
#include "Systems/AnimationSystem.h"
#include "Core/Input.h"
#include "Core/MathUtils.h"
#include "Core/Random.h"
#include "Core/Types.h"
#include <algorithm>
#include <exception>

namespace {

// EnTT bu sinyali component storage'dan silinmeden hemen önce yayınlar.
// Böylece entity destroy, Inspector'dan component remove ve registry clear
// yollarının tamamı aynı NativeScript yaşam döngüsünü kullanır.
void onNativeScriptRemoved(entt::registry& registry, entt::entity entity) {
    if (auto* component = registry.try_get<NativeScriptComponent>(entity))
        ScriptRegistry::destroyInstance(*component);
}

} // namespace

Scene::Scene(std::string name) : m_name(std::move(name)) {
    // EnTT bir nesneyi silerken bileşen havuzlarını oluşturulma sırasının
    // TERSİYLE boşaltır. Ad ve Transform havuzları sinyal bağlanan havuzlardan
    // önce kurulur: ağaç kancası (çocuğu dünyada yerinde bırakır) çalışırken
    // Transform'lar hâlâ yerindedir.
    m_registry.storage<TagComponent>();
    m_registry.storage<TransformComponent>();
    m_registry.on_destroy<NativeScriptComponent>()
        .connect<&onNativeScriptRemoved>();
    // Hangi yoldan silinirse silinsin (Scene, registry.destroy, clear) ağaçta
    // sarkık handle kalmaz: ebeveynin listesinden çıkar, çocuklar köke geçer.
    m_registry.on_destroy<RelationshipComponent>()
        .connect<&Hierarchy::onRelationshipDestroyed>();
}

const Navigation::Grid& Scene::navigation() {
    // Bekleyen gövdeler önce kurulur: ilk karede (script'in onCreate'i fizik
    // adımından önce çalışır) istenen ızgara da sahnenin engellerini görür.
    if (m_physicsWorld) m_physicsWorld->createPendingBodies();
    const std::uint64_t version = m_physicsWorld ? m_physicsWorld->staticGeometryVersion() : 0;
    // Statik engeller değişince (kapı silindi, duvar taşındı) ızgara
    // kendiliğinden yenilenir. Sürekli değişen geometri (her kare taşınan
    // statik gövde) onu her istekte değil, en çok kNavigationAutoRebuild
    // saniyede bir kurdurur; invalidateNavigation() hemen kurdurur.
    constexpr float kNavigationAutoRebuild = 0.25f;
    const bool geometryChanged = version != m_navigationVersion &&
                                 m_navigationAge >= kNavigationAutoRebuild;
    if (!m_navigation || m_navigationDirty || geometryChanged) {
        m_navigation = std::make_unique<Navigation::Grid>(Navigation::buildGrid(*this, m_settings.navigation));
        m_navigationDirty = false;
        m_navigationVersion = version;
        m_navigationAge = 0.f;
    }
    return *m_navigation;
}

Scene::~Scene() {
    // basic_registry destructor'u destruction sinyallerini yayınlamak zorunda
    // değil. Component'leri açıkça temizleyerek onDestroy'u garanti ediyoruz.
    m_registry.clear<NativeScriptComponent>();
}

Entity Scene::createEntity(const std::string& name) {
    Entity e{ m_registry.create(), this };
    e.addComponent<TagComponent>(name);
    e.addComponent<TransformComponent>();
    return e;
}

Entity Scene::createChild(entt::entity parent, const std::string& name) {
    Entity e = createEntity(name);
    if (m_registry.valid(parent))
        Hierarchy::setParent(m_registry, e.getHandle(), parent, /*keepWorld=*/false);
    return e;
}

void Scene::destroyEntity(Entity entity) {
    entt::entity h = entity.getHandle();
    if (!m_registry.valid(h)) return;

    // Nesne çocuklarıyla birlikte gider (Godot'taki queue_free gibi).
    // Çocuklar önce yok edilir; her biri ebeveyninin listesinden kendini çıkarır.
    std::vector<entt::entity> subtree;
    Hierarchy::collectSubtree(m_registry, h, subtree);
    for (auto it = subtree.rbegin(); it != subtree.rend(); ++it) {
        const entt::entity node = *it;
        if (!m_registry.valid(node)) continue;

        // Script'in onDestroy'u nesnenin bütün bileşenleri yerindeyken çalışır
        // (konumunda patlama üretmek, puan eklemek). registry.destroy'a
        // bırakılsaydı havuz sırasına göre Transform'u çoktan silinmiş olurdu.
        if (auto* ns = m_registry.try_get<NativeScriptComponent>(node))
            ScriptRegistry::destroyInstance(*ns);
        if (!m_registry.valid(node)) continue;   // onDestroy nesneyi silmiş olabilir

        // Entity'ye bağlı bekleyen işleri iptal et: ölü nesneye dokunan bir geri
        // çağrı ya da onu hareket ettirmeye çalışan bir tween kalmasın.
        m_timers.cancelAllOwnedBy(node);
        m_tweens.cancelAllOn(node);

        // Önce fizik tarafını yık — Box2D gövdesi dünyada 'hayalet' kalmasın
        if (m_physicsWorld)
            m_physicsWorld->destroyBody(node);

        // registry.destroy, NativeScriptComponent ve RelationshipComponent için
        // yukarıdaki on_destroy callback'lerini çalıştırır.
        m_registry.destroy(node);
    }
}

entt::entity Scene::getPrimaryCamera() const {
    auto view = m_registry.view<CameraComponent, TransformComponent>();
    for (auto e : view) {
        if (view.get<CameraComponent>(e).primary)
            return e;
    }
    return entt::null;
}

entt::entity Scene::findByTag(const std::string& tag) const {
    auto view = m_registry.view<TagComponent>();
    for (auto e : view) {
        if (view.get<TagComponent>(e).name == tag) return e;
    }
    return entt::null;
}

// ──────────────────────────────────────────────────────────────────────────────
void Scene::enablePhysics(const glm::vec2& gravity) {
    m_physicsWorld = std::make_unique<PhysicsWorld>();
    m_physicsWorld->setGravity(gravity);
    m_physicsWorld->bindScene(this);
    m_navigationDirty = true;   // engeller artık fizik şekillerinden okunur

    // Kayıtlı collision handler'ları ve olay yayınını physics world'e bağla
    if (m_onBegin || m_onEnd || m_collisionEvents) bindCollisionDispatch();
}

// Box2D temasları: önce sahnenin (varsa) eski tip handler'ı, sonra olay
// yayını. Handler kopyalanarak çağrılır: geri çağrı yeni handler kurarsa
// çalışmakta olan std::function silinmesin.
void Scene::bindCollisionDispatch() {
    if (!m_physicsWorld) return;
    m_physicsWorld->onCollisionBegin([this](const CollisionInfo& info) {
        if (CollisionHandler handler = m_onBegin) handler(*this, info);
        m_events.emit(CollisionStarted{ info.a, info.b });
        dispatchCollision(info.a, info.b, true);
        dispatchCollision(info.b, info.a, true);
    });
    m_physicsWorld->onCollisionEnd([this](const CollisionInfo& info) {
        if (CollisionHandler handler = m_onEnd) handler(*this, info);
        m_events.emit(CollisionEnded{ info.a, info.b });
        dispatchCollision(info.a, info.b, false);
        dispatchCollision(info.b, info.a, false);
    });
}

std::uint64_t Scene::listenCollisions(entt::entity self, bool began, EntityCollisionFn fn) {
    if (!fn || self == entt::null) return 0;
    enableCollisionEvents();
    const std::uint64_t id = ++m_nextCollisionListener;
    CollisionListener listener;
    listener.id = id;
    listener.began = began;
    listener.fn = std::make_shared<EntityCollisionFn>(std::move(fn));
    m_collisionListeners[self].push_back(std::move(listener));
    m_collisionListenerOwner[id] = self;
    return id;
}

void Scene::unlistenCollisions(std::uint64_t id) {
    const auto owner = m_collisionListenerOwner.find(id);
    if (owner == m_collisionListenerOwner.end()) return;
    const entt::entity self = owner->second;
    m_collisionListenerOwner.erase(owner);
    const auto it = m_collisionListeners.find(self);
    if (it == m_collisionListeners.end()) return;
    auto& list = it->second;
    if (m_collisionDispatchDepth > 0) {
        // Dağıtım sürüyor: işaretle, dağıtım bitince ayıklanır.
        for (CollisionListener& l : list)
            if (l.id == id) l.alive = false;
        m_collisionListenersDirty = true;
        return;
    }
    list.erase(std::remove_if(list.begin(), list.end(),
                              [id](const CollisionListener& l) { return l.id == id; }),
               list.end());
    if (list.empty()) m_collisionListeners.erase(it);
}

void Scene::dispatchCollision(entt::entity self, entt::entity other, bool began) {
    if (m_collisionListeners.empty()) return;
    auto it = m_collisionListeners.find(self);
    if (it == m_collisionListeners.end()) return;
    if (!m_registry.valid(other)) return;
    ++m_collisionDispatchDepth;
    // Dinleyici çalışırken yeni dinleyici eklenebilir (harita/vektör büyür) ya
    // da dinleyiciler sökülebilir: her adımda liste yeniden bulunur, bu
    // dağıtımda yalnız başlangıçta var olanlar çağrılır.
    const size_t count = it->second.size();
    for (size_t i = 0; i < count; ++i) {
        it = m_collisionListeners.find(self);
        if (it == m_collisionListeners.end() || i >= it->second.size()) break;
        const CollisionListener& l = it->second[i];
        if (!l.alive || l.began != began) continue;
        const std::shared_ptr<EntityCollisionFn> fn = l.fn;
        if (!m_registry.valid(other)) break;
        (*fn)(other);
    }
    if (--m_collisionDispatchDepth == 0 && m_collisionListenersDirty) {
        m_collisionListenersDirty = false;
        for (auto li = m_collisionListeners.begin(); li != m_collisionListeners.end();) {
            auto& list = li->second;
            list.erase(std::remove_if(list.begin(), list.end(),
                                      [](const CollisionListener& l) { return !l.alive; }),
                       list.end());
            li = list.empty() ? m_collisionListeners.erase(li) : std::next(li);
        }
    }
}

void Scene::setOnCollisionBegin(CollisionHandler h) {
    m_onBegin = std::move(h);
    if (m_onBegin) bindCollisionDispatch();
}

void Scene::setOnCollisionEnd(CollisionHandler h) {
    m_onEnd = std::move(h);
    if (m_onEnd) bindCollisionDispatch();
}

void Scene::enableCollisionEvents() {
    if (m_collisionEvents) return;
    m_collisionEvents = true;
    bindCollisionDispatch();
}

// ──────────────────────────────────────────────────────────────────────────────
void Scene::queueDestroy(entt::entity e) {
    if (!m_registry.valid(e)) return;
    if (!m_destroySet.insert(e).second) return;   // zaten kuyrukta
    m_destroyQueue.push_back(e);
}

bool Scene::isQueuedForDestroy(entt::entity e) const {
    return m_destroySet.count(e) != 0;
}

void Scene::setCovered(bool covered) {
    if (covered == m_covered) return;
    m_covered = covered;
    if (covered) {
        // Yalnız o an çalanlar bekletilir: zaten susmuş ya da script'in kendi
        // duraklattığı ses, sahne açılınca kendiliğinden başlamaz.
        m_coverPaused.clear();
        m_registry.view<AudioSourceComponent>().each([&](entt::entity e, AudioSourceComponent& a) {
            if (!AudioSource::isPlaying(a)) return;
            AudioSource::pause(a);
            if (AudioSource::isPaused(a)) m_coverPaused.push_back(e);
        });
        return;
    }
    for (entt::entity e : m_coverPaused)
        if (auto* a = m_registry.valid(e) ? m_registry.try_get<AudioSourceComponent>(e) : nullptr)
            AudioSource::resume(*a);
    m_coverPaused.clear();
}

void Scene::flushDestroyQueue() {
    // Silinen nesnenin onDestroy'u yeni silme isteyebilir: kuyruk boşalana dek.
    for (int guard = 0; guard < 8 && !m_destroyQueue.empty(); ++guard) {
        std::vector<entt::entity> queue;
        queue.swap(m_destroyQueue);
        m_destroySet.clear();
        for (const entt::entity e : queue)
            if (m_registry.valid(e)) destroyEntity(Entity{ e, this });
    }
}

// ──────────────────────────────────────────────────────────────────────────────
void Scene::onUpdate(float dt) {
    m_navigationAge += dt;
    // Sistem sırası kaydı (testler): adımların adları çağrı sırasıyla.
    auto trace = [this](const char* system) { if (m_systemTrace) m_systemTrace->push_back(system); };

    // 0) Arayüz girdisi (fare, odak): script'ler bu karenin tıklamalarını görür.
    trace("ui");
    UI::update(*this);

    // 0b) Yeni script'ler fizikten ÖNCE başlar: onCreate'te kurulan çarpışma
    //     dinleyicileri sahnenin (ve yeni nesnenin) ilk temaslarını kaçırmaz.
    trace("scripts.start");
    startPendingScripts();

    // 1) Fizik
    trace("physics");
    if (m_physicsWorld) {
        m_physicsWorld->step(dt);
    }

    // Parallax kendiliğinden kayması (bulutlar, akan arka plan). Tekrar aralığı
    // olan eksende sarılır: uzun oyunda float hassasiyeti kaybolmasın.
    trace("parallax");
    m_registry.view<ParallaxComponent>().each([dt](ParallaxComponent& p) {
        if (p.autoScroll == glm::vec2(0.f)) return;
        p.autoOffset += p.autoScroll * dt;
        for (int axis = 0; axis < 2; ++axis)
            if (p.repeatSize[axis] > 0.f)
                p.autoOffset[axis] = std::fmod(p.autoOffset[axis], p.repeatSize[axis]);
    });

    // 2) Native scripts (registry'den veya elle bind'den gelenler)
    trace("scripts.update");
    updateScripts(dt);

    // 2b) Yol bulma ajanları (script'lerin verdiği hedeflere)
    trace("navigation");
    Navigation::updateAgents(*this, dt);

    // 3) Sprite animation
    trace("sprite_animation");
    m_registry.view<SpriteAnimationComponent, SpriteComponent>().each(
        [dt](auto& anim, auto& sprite) {
            if (anim.frameCount <= 1 || anim.columns < 1 || anim.rows < 1) return;
            // Kare sayısı Inspector'dan sayfadakinden büyük girilmiş olabilir:
            // sayfanın dışına taşma.
            const int count = std::min(anim.frameCount, anim.columns * anim.rows);
            anim.currentFrame = std::clamp(anim.currentFrame, 0, count - 1);

            if (anim.playing && anim.fps > 0.f && count > 1) {
                const float frameTime = 1.f / anim.fps;
                anim.timer += dt;
                // Büyük dt'de birden çok kare ilerleyebilir. Adım sayısı tek
                // bölmeyle bulunur: çok yüksek fps döngüyü kilitlemez.
                if (anim.timer >= frameTime) {
                    const double steps = std::floor(static_cast<double>(anim.timer) / frameTime);
                    anim.timer = std::fmod(anim.timer, frameTime);
                    if (anim.loop) {
                        anim.currentFrame = static_cast<int>(
                            std::fmod(anim.currentFrame + steps, static_cast<double>(count)));
                    } else if (anim.currentFrame + steps > count - 1) {
                        // Son kare süresini doldurdu: son karede dur.
                        anim.currentFrame = count - 1;
                        anim.playing = false;
                    } else {
                        anim.currentFrame += static_cast<int>(steps);
                    }
                }
            }

            // UV'yi HER ZAMAN currentFrame'den hesapla → ilk kare (frame 0) de
            // doğru görünür (eskiden ilk kare değişene kadar tüm sheet görünüyordu).
            int col = anim.currentFrame % anim.columns;
            int row = anim.currentFrame / anim.columns;
            sprite.uvOffset = { col / (float)anim.columns, row / (float)anim.rows };
            sprite.uvSize = { 1.f / anim.columns,        1.f / anim.rows };
        }
    );

    // 4) Parçacık sistemleri (v3) — yayma, entegrasyon, autoDestroy toplama
    trace("particles");
    ParticleSystem::update(*this, dt, /*onlyPreview=*/false);

    // 4b) Ses kaynakları: "başlangıçta çal" ve ses düzeyi.
    trace("audio_sources");
    m_registry.view<AudioSourceComponent>().each([](AudioSourceComponent& a) { AudioSource::update(a); });

    // 5) Sahne servisleri — script'lerden SONRA çalışır ki aynı karede
    //    kurulan bir zamanlayıcı/tween hemen bir kare ilerlemiş olmasın.
    trace("timers");
    m_timers.update(dt, &m_registry);
    trace("tweens");
    m_tweens.update(dt, m_registry);
    // Animasyonlar script'lerden sonra: aynı özelliği ikisi de değiştirirse animasyon kazanır.
    trace("animation");
    Animation::update(*this, dt);

    // 6) Kamera takibi/sınırları/sarsıntısı
    trace("cameras");
    updateCameras(dt);

    // 7) Bu karede queueDestroy ile silinmesi istenenler
    trace("destroy_queue");
    flushDestroyQueue();
}

// Script'i kurar ve onCreate'ini çağırır. Kurulamayan (onCreate istisna
// atan, fabrikası boş dönen) script bir daha denenmez: her kare yeniden
// kurulup aynı yan etkileri (nesne üretme) ve aynı hatayı tekrarlamasın.
bool Scene::startScript(entt::entity entity) {
    if (!m_registry.valid(entity)) return false;
    auto* ns = m_registry.try_get<NativeScriptComponent>(entity);
    if (!ns) return false;
    if (ns->instance) return true;
    if (ns->startFailed) return false;

    // Sahne yüklenirken henüz kayıtlı olmayan script daha sonra kayıt
    // edilmiş olabilir. Saklanan adı kaybetmeden gecikmeli resolve et.
    if (!ns->instantiate && !ns->scriptName.empty() && ScriptRegistry::has(ns->scriptName)) {
        ScriptRegistry::bindTo(m_registry, entity, ns->scriptName);
        ns = m_registry.try_get<NativeScriptComponent>(entity);
        if (!ns) return false;
    }
    if (!ns->instantiate) return false;

    NativeScriptComponent::ScriptBase* created = nullptr;
    const std::string scriptName = ns->scriptName;
    auto fail = [&](const char* what) {
        LOG_ERROR("Script onCreate failed (" << scriptName << "): " << what
                  << " — script bu oyunda yeniden başlatılmayacak");
        if (!m_registry.valid(entity)) return;
        auto* current = m_registry.try_get<NativeScriptComponent>(entity);
        if (!current) return;
        if (current->instance == created) ScriptRegistry::destroyInstance(*current);
        current = m_registry.try_get<NativeScriptComponent>(entity);   // onDestroy sonrası
        if (current) current->startFailed = true;
    };
    try {
        created = ns->instantiate();
        if (!created) {
            LOG_ERROR("Script factory returned null: " << scriptName);
            ns->startFailed = true;
            return false;
        }
        ns->instance = created;
        created->entity = entity;
        created->registry = &m_registry;
        created->scene = this;
        ScriptRegistry::applyProperties(*ns);
        ScriptRegistry::RunningScope running(created);
        created->onCreate();
    }
    catch (const std::exception& ex) {
        fail(ex.what());
        return false;
    }
    catch (...) {
        fail("unknown exception");
        return false;
    }
    // onCreate entity'yi silebilir ya da script'i değiştirebilir.
    if (!m_registry.valid(entity)) return false;
    const auto* current = m_registry.try_get<NativeScriptComponent>(entity);
    return current && current->instance;
}

void Scene::startScripts(const std::vector<entt::entity>& entities) {
    for (const entt::entity e : entities) startScript(e);
}

void Scene::startPendingScripts() {
    // Liste önce alınır: onCreate yeni script'li nesne üretebilir ya da
    // nesne silebilir (görünüm üzerinde dönerken değiştirmek tanımsız).
    std::vector<entt::entity> pending;
    {
        auto view = m_registry.view<NativeScriptComponent>();
        for (const entt::entity e : view) {
            const auto& ns = view.get<NativeScriptComponent>(e);
            if (!ns.instance && !ns.startFailed) pending.push_back(e);
        }
    }
    startScripts(pending);
}

// Script'ler: önce bu karenin listesi alınır. Bir script başka bir nesneyi
// (ya da kendini) silerse, ya da yeni script'li nesne yaratırsa EnTT'nin
// görünümü üzerinde dönerken bu tanımsız davranıştır; listede dönmek güvenli.
// Bu karede yaratılan nesnelerin script'leri bir sonraki karede güncellenir.
void Scene::updateScripts(float dt) {
    std::vector<entt::entity> order;
    order.swap(m_scriptOrder);   // önceki karenin belleğini kullan
    {
        auto view = m_registry.view<NativeScriptComponent>();
        order.assign(view.begin(), view.end());
    }
    for (const entt::entity entity : order) {
        // Fizik adımında (çarpışma geri çağrısında) eklenen script'ler de
        // burada başlar; başlamış olanlar için yalnız bir arama.
        if (!startScript(entity)) continue;
        auto* current = m_registry.try_get<NativeScriptComponent>(entity);
        if (!current || !current->instance) continue;
        auto* instance = current->instance;
        // Kopya: onUpdate nesnesini hemen silerse bileşen (ve adı) gider.
        const std::string scriptName = current->scriptName;
        try {
            ScriptRegistry::RunningScope running(instance);
            instance->onUpdate(dt);
        }
        catch (const std::exception& ex) {
            LOG_ERROR("Script onUpdate failed (" << scriptName
                      << "): " << ex.what());
        }
        catch (...) {
            LOG_ERROR("Script onUpdate failed (" << scriptName
                      << "): unknown exception");
        }
    }
    order.swap(m_scriptOrder);
}

// ══════════════════════════════════════════════════════════════════════════
//  Gruplar
// ══════════════════════════════════════════════════════════════════════════
void Scene::addToGroup(entt::entity e, const std::string& group) {
    if (!m_registry.valid(e) || group.empty()) return;
    auto& gc = m_registry.get_or_emplace<GroupComponent>(e);
    gc.add(group);
}

void Scene::removeFromGroup(entt::entity e, const std::string& group) {
    if (!m_registry.valid(e)) return;
    if (auto* gc = m_registry.try_get<GroupComponent>(e)) gc->remove(group);
}

bool Scene::isInGroup(entt::entity e, const std::string& group) const {
    if (!m_registry.valid(e)) return false;
    const auto* gc = m_registry.try_get<GroupComponent>(e);
    return gc && gc->has(group);
}

std::vector<Entity> Scene::findAllInGroup(const std::string& group) {
    std::vector<Entity> out;
    if (group.empty()) return out;
    auto view = m_registry.view<GroupComponent>();
    for (auto e : view)
        if (view.get<GroupComponent>(e).has(group)) out.emplace_back(e, this);
    return out;
}

Entity Scene::findFirstInGroup(const std::string& group) {
    if (!group.empty()) {
        auto view = m_registry.view<GroupComponent>();
        for (auto e : view)
            if (view.get<GroupComponent>(e).has(group)) return Entity{e, this};
    }
    return Entity{};
}

void Scene::forEachInGroup(const std::string& group,
                           const std::function<void(Entity)>& fn) {
    if (!fn) return;
    // Önce listeyi topla: geri çağrı entity silebilir ve view üzerinde
    // dönerken silmek tanımsız davranıştır.
    const std::vector<Entity> members = findAllInGroup(group);
    for (Entity e : members)
        if (e.isValid()) fn(e);
}

std::vector<Entity> Scene::findAllByTag(const std::string& tag) {
    std::vector<Entity> out;
    auto view = m_registry.view<TagComponent>();
    for (auto e : view)
        if (view.get<TagComponent>(e).name == tag) out.emplace_back(e, this);
    return out;
}

entt::entity Scene::findByTagOrGroup(const std::string& name) const {
    if (name.empty()) return entt::null;
    const entt::entity byTag = findByTag(name);
    if (byTag != entt::null) return byTag;
    auto view = m_registry.view<GroupComponent>();
    for (auto e : view)
        if (view.get<GroupComponent>(e).has(name)) return e;
    return entt::null;
}

// ══════════════════════════════════════════════════════════════════════════
//  Kamera: takip, sınırlar, sarsıntı
// ══════════════════════════════════════════════════════════════════════════
void Scene::shakeCamera(float strength, float duration) {
    const entt::entity cam = getPrimaryCamera();
    if (cam == entt::null) return;
    m_registry.get<CameraComponent>(cam).shake(strength, duration);
}

void Scene::updateCameras(float dt) {
    auto view = m_registry.view<CameraComponent, TransformComponent>();
    for (auto e : view) {
        auto& cam = view.get<CameraComponent>(e);

        // ── Takip ───────────────────────────────────────────────────────
        if (!cam.followTag.empty()) {
            const entt::entity target = findByTagOrGroup(cam.followTag);
            // Kamera takip ettiği nesnenin çocuğuysa zaten onunla gider.
            if (target != entt::null && target != e &&
                m_registry.all_of<TransformComponent>(target) &&
                !Hierarchy::isAncestorOrSelf(m_registry, target, e)) {
                // Konumlar dünya uzayındadır: hedef ya da kamera bir ağacın
                // içinde olsa da doğru takip edilir.
                const glm::vec2 desired =
                    Hierarchy::world(m_registry, target).position + cam.followOffset;
                const glm::vec2 current = Hierarchy::world(m_registry, e).position;
                // damp: kare hızından bağımsız yumuşatma. Sabit katsayılı
                // lerp 30 ve 144 FPS'te farklı hızda takip ederdi.
                const glm::vec2 next =
                    cam.followSmoothing > 0.f
                        ? Math::damp(current, desired, cam.followSmoothing, dt)
                        : desired;
                Hierarchy::setWorldPosition(m_registry, e, next);
            }
        }

        // ── Sınırlar ────────────────────────────────────────────────────
        // Görünen alan sınırların içinde kalır (oyun görüntüsünün boyutuyla).
        if (cam.useLimits) {
            const glm::vec2 view = Input::getGameViewSize();
            const glm::vec2 p = Hierarchy::world(m_registry, e).position;
            const glm::vec2 clamped = cam.clampToLimits(p, view.x, view.y);
            if (clamped != p) Hierarchy::setWorldPosition(m_registry, e, clamped);
        }

        // ── Sarsıntı ────────────────────────────────────────────────────
        // Sarsıntı takip/sınırlardan SONRA uygulanır ve konuma KALICI olarak
        // yazılmaz: her kare yeniden hesaplanan geçici bir sapmadır.
        if (cam.shakeTimer > 0.f) {
            cam.shakeTimer = std::max(0.f, cam.shakeTimer - dt);
            const float remaining = cam.shakeDuration > 0.f
                                        ? cam.shakeTimer / cam.shakeDuration : 0.f;
            cam.shakeOffset = Random::insideCircle(cam.shakeStrength * remaining);
            if (cam.shakeTimer <= 0.f) {
                cam.shakeStrength = 0.f;
                cam.shakeOffset = { 0.f, 0.f };
            }
        } else {
            cam.shakeOffset = { 0.f, 0.f };
        }
    }
}
