#include "Scene/Scene.h"
#include "Scene/Hierarchy.h"
#include <cmath>
#include "Core/Log.h"
#include "Platform/Input.h"
#include "Core/MathUtils.h"
#include "Core/Random.h"
#include "Core/Types.h"
#include <algorithm>
#include <exception>

namespace {

Scene::SystemInstaller         s_defaultSystems = nullptr;
Scene::ScriptInstanceDestroyer s_destroyScript = nullptr;
Scene::CoverHandler            s_coverHandler = nullptr;
Scene::RenderPoseProvider      s_renderPose = nullptr;

// Script örneğini yıkar (onDestroy). Örneği yalnız Gameplay kurar ve ilk
// kurulumdan önce yıkıcıyı takar; örnek varsa yıkıcı da vardır.
void destroyScriptInstance(NativeScriptComponent& component) {
    if (component.instance && s_destroyScript) s_destroyScript(component);
}

// EnTT bu sinyali component storage'dan silinmeden hemen önce yayınlar.
// Böylece entity destroy, Inspector'dan component remove ve registry clear
// yollarının tamamı aynı NativeScript yaşam döngüsünü kullanır.
void onNativeScriptRemoved(entt::registry& registry, entt::entity entity) {
    if (auto* component = registry.try_get<NativeScriptComponent>(entity))
        destroyScriptInstance(*component);
}

} // namespace

void Scene::setDefaultSystems(SystemInstaller installer) { s_defaultSystems = installer; }
void Scene::setScriptInstanceDestroyer(ScriptInstanceDestroyer destroyer) { s_destroyScript = destroyer; }
void Scene::setCoverHandler(CoverHandler handler) { s_coverHandler = handler; }
void Scene::setRenderPoseProvider(RenderPoseProvider provider) { s_renderPose = provider; }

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
    if (s_defaultSystems) {
        s_defaultSystems(*this);
        m_systemsInstalled = true;
    }
}

Scene::~Scene() {
    for (ServiceSlot& slot : m_services) slot.service->onSceneClosing();
    // basic_registry destructor'u destruction sinyallerini yayınlamak zorunda
    // değil. Component'leri açıkça temizleyerek onDestroy'u garanti ediyoruz.
    m_registry.clear<NativeScriptComponent>();
    // Servisler eklenme sırasının tersiyle, kayıt defteri hâlâ yerindeyken.
    while (!m_services.empty()) m_services.pop_back();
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
            destroyScriptInstance(*ns);
        if (!m_registry.valid(node)) continue;   // onDestroy nesneyi silmiş olabilir

        // Entity'ye bağlı bekleyen işleri iptal et: ölü nesneye dokunan bir geri
        // çağrı ya da onu hareket ettirmeye çalışan bir tween kalmasın.
        m_timers.cancelAllOwnedBy(node);
        m_tweens.cancelAllOn(node);
        dropCollisionListeners(node);

        // Servisler (fizik: Box2D gövdesi dünyada 'hayalet' kalmasın) haber alır.
        for (std::size_t i = 0; i < m_services.size(); ++i)
            m_services[i].service->onEntityDestroying(node);

        // registry.destroy, NativeScriptComponent ve RelationshipComponent için
        // yukarıdaki on_destroy callback'lerini çalıştırır.
        m_registry.destroy(node);
    }
}

entt::entity Scene::getPrimaryCamera() const {
    auto view = m_registry.view<CameraComponent, TransformComponent>(entt::exclude<DisabledTag>);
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

// Silinen nesnenin dinleyicileri (başka bir script'in kurduğu da olabilir):
// sahibinin kaydı kalırsa harita sahne boyunca büyürdü.
void Scene::dropCollisionListeners(entt::entity self) {
    const auto it = m_collisionListeners.find(self);
    if (it == m_collisionListeners.end()) return;
    for (CollisionListener& l : it->second) {
        m_collisionListenerOwner.erase(l.id);
        l.alive = false;
    }
    if (m_collisionDispatchDepth > 0) {   // dağıtım sürüyor: bitince ayıklanır
        m_collisionListenersDirty = true;
        return;
    }
    m_collisionListeners.erase(it);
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
    if (s_coverHandler) s_coverHandler(*this, covered);   // ör. sesleri beklet / sürdür
}

void Scene::refreshEntityStates() {
    auto& reg = m_registry;
    // Hızlı yol: durum bileşeni yok, önceki karelerden etiket yok, duraklatma yok.
    if (reg.storage<EntityStateComponent>().empty() && reg.storage<DisabledTag>().empty() &&
        reg.storage<HiddenTag>().empty() && reg.storage<FrozenTag>().empty() && !m_paused)
        return;
    reg.clear<DisabledTag>();
    reg.clear<HiddenTag>();
    reg.clear<FrozenTag>();
    // Köklerden aşağı tek geçiş: kapalı/gizli ve işleme modu miras geçer.
    struct Item { entt::entity e; bool enabled; bool visible; ProcessMode mode; };
    std::vector<Item> stack;
    for (const entt::entity root : Hierarchy::roots(reg))
        stack.push_back({ root, true, true, ProcessMode::Pausable });
    while (!stack.empty()) {
        Item it = stack.back();
        stack.pop_back();
        if (const auto* st = reg.try_get<EntityStateComponent>(it.e)) {
            it.enabled = it.enabled && st->enabled;
            it.visible = it.visible && st->visible;
            if (st->processMode != ProcessMode::Inherit) it.mode = st->processMode;
        }
        if (!it.enabled) reg.emplace<DisabledTag>(it.e);
        if (!it.enabled || !it.visible) reg.emplace<HiddenTag>(it.e);
        const bool frozen = it.mode == ProcessMode::Disabled ||
                            (m_paused && it.mode == ProcessMode::Pausable) ||
                            (!m_paused && it.mode == ProcessMode::WhenPaused);
        if (frozen) reg.emplace<FrozenTag>(it.e);
        for (const entt::entity child : Hierarchy::children(reg, it.e))
            if (reg.valid(child)) stack.push_back({ child, it.enabled, it.visible, it.mode });
    }
}

namespace {
void setState(entt::registry& reg, entt::entity e, const std::function<void(EntityStateComponent&)>& change) {
    if (!reg.valid(e)) return;
    EntityStateComponent state = reg.all_of<EntityStateComponent>(e) ? reg.get<EntityStateComponent>(e)
                                                                     : EntityStateComponent{};
    change(state);
    const bool defaults = state.enabled && state.visible && state.processMode == ProcessMode::Inherit;
    if (defaults) reg.remove<EntityStateComponent>(e);
    else reg.emplace_or_replace<EntityStateComponent>(e, state);
}

template <bool EntityStateComponent::*Flag>
bool flagInTree(const entt::registry& reg, entt::entity e) {
    for (int guard = 0; guard < 256 && reg.valid(e); ++guard, e = Hierarchy::parent(reg, e))
        if (const auto* st = reg.try_get<EntityStateComponent>(e); st && !(st->*Flag)) return false;
    return true;
}
} // namespace

void Scene::setEnabled(entt::entity e, bool enabled) {
    setState(m_registry, e, [enabled](EntityStateComponent& s) { s.enabled = enabled; });
    refreshEntityStates();
}

void Scene::setVisible(entt::entity e, bool visible) {
    setState(m_registry, e, [visible](EntityStateComponent& s) { s.visible = visible; });
    refreshEntityStates();
}

void Scene::setProcessMode(entt::entity e, ProcessMode mode) {
    setState(m_registry, e, [mode](EntityStateComponent& s) { s.processMode = mode; });
    refreshEntityStates();
}

bool Scene::isEnabledInTree(entt::entity e) const { return flagInTree<&EntityStateComponent::enabled>(m_registry, e); }
bool Scene::isVisibleInTree(entt::entity e) const {
    return isEnabledInTree(e) && flagInTree<&EntityStateComponent::visible>(m_registry, e);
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
    m_time += dt;
    // Kurulumdan önce yaratılmış sahne (sistemler sonradan verildi) ilk karede kurulur.
    if (!m_systemsInstalled) {
        m_systemsInstalled = true;
        if (s_defaultSystems && m_systems.empty()) {
            s_defaultSystems(*this);
        } else if (m_systems.empty()) {
            static bool warned = false;
            if (!warned) {
                warned = true;
                LOG_WARN("Sahnenin sistemi yok: Runtime::useDefaultSystems() çağrılmadı");
            }
        }
    }
    m_systems.run(*this, dt, m_systemTrace);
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
                glm::vec2 targetPos = Hierarchy::world(m_registry, target).position;
                // Fizikle hareket eden kök hedef: çizimdeki (interpolasyonlu)
                // konumu izlenir; yoksa ekran hedefe göre adım adım titrerdi.
                if (s_renderPose && !Hierarchy::hasParent(m_registry, target)) {
                    glm::vec2 drawn;
                    if (s_renderPose(*this, target, drawn)) targetPos = drawn;
                }
                // Öne bakma: hız hedefin konum farkından (CharacterBody, fizik,
                // tween ya da script; hangi yoldan hareket ederse etsin).
                if (dt > 0.f) {
                    const glm::vec2 velocity = cam.runtimeHasTarget
                        ? (targetPos - cam.runtimeLastTarget) / dt : glm::vec2(0.f);
                    const float full = std::max(1.f, cam.lookAheadSpeed);
                    const glm::vec2 look = glm::clamp(velocity / full, -1.f, 1.f) * cam.lookAhead;
                    cam.runtimeLookAhead = cam.lookAheadSmoothing > 0.f
                        ? Math::damp(cam.runtimeLookAhead, look, cam.lookAheadSmoothing, dt) : look;
                    cam.runtimeLastTarget = targetPos;
                    cam.runtimeHasTarget = true;
                }
                const glm::vec2 focus = targetPos + cam.followOffset + cam.runtimeLookAhead;
                const glm::vec2 current = Hierarchy::world(m_registry, e).position;
                // Ölü bölge: odak bölgenin içindeyse o eksende kamera yerinde kalır.
                glm::vec2 desired = focus;
                for (int axis = 0; axis < 2; ++axis) {
                    const float margin = cam.deadZone[axis];
                    if (margin <= 0.f) continue;
                    if (focus[axis] > current[axis] + margin) desired[axis] = focus[axis] - margin;
                    else if (focus[axis] < current[axis] - margin) desired[axis] = focus[axis] + margin;
                    else desired[axis] = current[axis];
                }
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
