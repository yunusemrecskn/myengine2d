#include "Scene/Scene.h"
#include "Scene/Hierarchy.h"
#include "ECS/ScriptRegistry.h"
#include "Physics/PhysicsWorld.h"
#include <cmath>
#include "Systems/Navigation.h"
#include "Systems/ParticleSystem.h"
#include "Systems/UISystem.h"
#include "Systems/AnimationSystem.h"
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
    m_registry.on_destroy<NativeScriptComponent>()
        .connect<&onNativeScriptRemoved>();
    // Hangi yoldan silinirse silinsin (Scene, registry.destroy, clear) ağaçta
    // sarkık handle kalmaz: ebeveynin listesinden çıkar, çocuklar köke geçer.
    m_registry.on_destroy<RelationshipComponent>()
        .connect<&Hierarchy::onRelationshipDestroyed>();
}

const Navigation::Grid& Scene::navigation() {
    if (!m_navigation || m_navigationDirty) {
        m_navigation = std::make_unique<Navigation::Grid>(Navigation::buildGrid(*this, m_settings.navigation));
        m_navigationDirty = false;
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

    // Kayıtlı collision handler'ları physics world'e bağla
    if (m_onBegin) {
        auto handler = m_onBegin; // copy
        m_physicsWorld->onCollisionBegin([this, handler](const CollisionInfo& info) {
            handler(*this, info);
            });
    }
    if (m_onEnd) {
        auto handler = m_onEnd;
        m_physicsWorld->onCollisionEnd([this, handler](const CollisionInfo& info) {
            handler(*this, info);
            });
    }
}

void Scene::setOnCollisionBegin(CollisionHandler h) {
    m_onBegin = std::move(h);
    if (m_physicsWorld && m_onBegin) {
        auto handler = m_onBegin;
        m_physicsWorld->onCollisionBegin([this, handler](const CollisionInfo& info) {
            handler(*this, info);
            });
    }
}

void Scene::setOnCollisionEnd(CollisionHandler h) {
    m_onEnd = std::move(h);
    if (m_physicsWorld && m_onEnd) {
        auto handler = m_onEnd;
        m_physicsWorld->onCollisionEnd([this, handler](const CollisionInfo& info) {
            handler(*this, info);
            });
    }
}

// ──────────────────────────────────────────────────────────────────────────────
void Scene::onUpdate(float dt) {
    // 0) Arayüz girdisi (fare, odak): script'ler bu karenin tıklamalarını görür.
    UI::update(*this);

    // 1) Fizik
    if (m_physicsWorld) {
        m_physicsWorld->step(dt);
    }

    // Parallax kendiliğinden kayması (bulutlar, akan arka plan). Tekrar aralığı
    // olan eksende sarılır: uzun oyunda float hassasiyeti kaybolmasın.
    m_registry.view<ParallaxComponent>().each([dt](ParallaxComponent& p) {
        if (p.autoScroll == glm::vec2(0.f)) return;
        p.autoOffset += p.autoScroll * dt;
        for (int axis = 0; axis < 2; ++axis)
            if (p.repeatSize[axis] > 0.f)
                p.autoOffset[axis] = std::fmod(p.autoOffset[axis], p.repeatSize[axis]);
    });

    // 2) Native scripts (registry'den veya elle bind'den gelenler)
    m_registry.view<NativeScriptComponent>().each([&](auto entity, auto& ns) {
        // Sahne yüklenirken henüz kayıtlı olmayan script daha sonra kayıt
        // edilmiş olabilir. Saklanan adı kaybetmeden gecikmeli resolve et.
        if (!ns.instance && !ns.instantiate && !ns.scriptName.empty()
            && ScriptRegistry::has(ns.scriptName)) {
            ScriptRegistry::bindTo(m_registry, entity, ns.scriptName);
        }

        if (!ns.instance && ns.instantiate) {
            NativeScriptComponent::ScriptBase* created = nullptr;
            const std::string scriptName = ns.scriptName;
            try {
                created = ns.instantiate();
                if (!created) {
                    LOG_ERROR("Script factory returned null: " << scriptName);
                    return;
                }
                ns.instance = created;
                created->entity = entity;
                created->registry = &m_registry;
                created->scene = this;
                created->onCreate();
            }
            catch (const std::exception& ex) {
                LOG_ERROR("Script onCreate failed (" << scriptName
                          << "): " << ex.what());
                if (m_registry.valid(entity)) {
                    if (auto* current = m_registry.try_get<NativeScriptComponent>(entity);
                        current && current->instance == created) {
                        ScriptRegistry::destroyInstance(*current);
                    }
                }
                return;
            }
            catch (...) {
                LOG_ERROR("Script onCreate failed (" << scriptName
                          << "): unknown exception");
                if (m_registry.valid(entity)) {
                    if (auto* current = m_registry.try_get<NativeScriptComponent>(entity);
                        current && current->instance == created) {
                        ScriptRegistry::destroyInstance(*current);
                    }
                }
                return;
            }
        }

        // onCreate entity/component'i silebilir ya da yeniden bind edebilir.
        // Callback sonrası eski referansa dokunmadan güncel component'i edin.
        if (!m_registry.valid(entity)) return;
        auto* current = m_registry.try_get<NativeScriptComponent>(entity);
        if (current && current->instance) {
            auto* instance = current->instance;
            const std::string scriptName = current->scriptName;
            try {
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
        });

    // 2b) Yol bulma ajanları (script'lerin verdiği hedeflere)
    Navigation::updateAgents(*this, dt);

    // 3) Sprite animation
    m_registry.view<SpriteAnimationComponent, SpriteComponent>().each(
        [dt](auto& anim, auto& sprite) {
            if (anim.frameCount <= 1 || anim.columns < 1 || anim.rows < 1) return;

            if (anim.playing && anim.fps > 0.f) {
                const float frameTime = 1.f / anim.fps;
                anim.timer += dt;
                // Büyük dt'de birden çok kare ilerleyebilir
                while (anim.timer >= frameTime) {
                    anim.timer -= frameTime;
                    if (anim.currentFrame + 1 >= anim.frameCount) {
                        if (anim.loop) {
                            anim.currentFrame = 0;
                        }
                        else {
                            anim.currentFrame = anim.frameCount - 1;
                            anim.playing = false;   // son karede dur
                            break;
                        }
                    }
                    else {
                        anim.currentFrame++;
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
    ParticleSystem::update(*this, dt, /*onlyPreview=*/false);

    // 5) Sahne servisleri — script'lerden SONRA çalışır ki aynı karede
    //    kurulan bir zamanlayıcı/tween hemen bir kare ilerlemiş olmasın.
    m_timers.update(dt, &m_registry);
    m_tweens.update(dt, m_registry);
    // Animasyonlar script'lerden sonra: aynı özelliği ikisi de değiştirirse animasyon kazanır.
    Animation::update(*this, dt);

    // 6) Kamera takibi/sınırları/sarsıntısı
    updateCameras(dt);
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
        auto& transform = view.get<TransformComponent>(e);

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
        if (cam.useLimits) {
            glm::vec2 p = Hierarchy::world(m_registry, e).position;
            p.x = Math::clamp(p.x, std::min(cam.limits.x, cam.limits.z),
                              std::max(cam.limits.x, cam.limits.z));
            p.y = Math::clamp(p.y, std::min(cam.limits.y, cam.limits.w),
                              std::max(cam.limits.y, cam.limits.w));
            Hierarchy::setWorldPosition(m_registry, e, p);
        }

        // ── Sarsıntı ────────────────────────────────────────────────────
        // Sarsıntı takip/sınırlardan SONRA uygulanır ve konuma KALICI olarak
        // yazılmaz: her kare yeniden hesaplanan geçici bir sapmadır.
        if (cam.shakeTimer > 0.f) {
            cam.shakeTimer = std::max(0.f, cam.shakeTimer - dt);
            const float remaining = cam.shakeDuration > 0.f
                                        ? cam.shakeTimer / cam.shakeDuration : 0.f;
            const glm::vec2 offset =
                Random::insideCircle(cam.shakeStrength * remaining);
            transform.position.x += offset.x;
            transform.position.y += offset.y;
            if (cam.shakeTimer <= 0.f) cam.shakeStrength = 0.f;
        }
    }
}
