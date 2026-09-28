#include "Scene/Scene.h"
#include "ECS/ScriptRegistry.h"
#include "Physics/PhysicsWorld.h"
#include "Systems/ParticleSystem.h"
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

void Scene::destroyEntity(Entity entity) {
    entt::entity h = entity.getHandle();
    if (!m_registry.valid(h)) return;

    // Entity'ye bağlı bekleyen işleri iptal et: ölü nesneye dokunan bir geri
    // çağrı ya da onu hareket ettirmeye çalışan bir tween kalmasın.
    m_timers.cancelAllOwnedBy(h);
    m_tweens.cancelAllOn(h);

    // Önce fizik tarafını yık — Box2D gövdesi dünyada 'hayalet' kalmasın
    if (m_physicsWorld)
        m_physicsWorld->destroyBody(h);

    // registry.destroy, NativeScriptComponent için yukarıdaki on_destroy
    // callback'ini çalıştırır.
    m_registry.destroy(h);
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
    // 1) Fizik
    if (m_physicsWorld) {
        m_physicsWorld->step(dt);
    }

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
            if (target != entt::null && target != e) {
                if (auto* tt = m_registry.try_get<TransformComponent>(target)) {
                    const glm::vec2 desired{ tt->position.x + cam.followOffset.x,
                                             tt->position.y + cam.followOffset.y };
                    const glm::vec2 current{ transform.position.x,
                                             transform.position.y };
                    // damp: kare hızından bağımsız yumuşatma. Sabit katsayılı
                    // lerp 30 ve 144 FPS'te farklı hızda takip ederdi.
                    const glm::vec2 next =
                        cam.followSmoothing > 0.f
                            ? Math::damp(current, desired, cam.followSmoothing, dt)
                            : desired;
                    transform.position.x = next.x;
                    transform.position.y = next.y;
                }
            }
        }

        // ── Sınırlar ────────────────────────────────────────────────────
        if (cam.useLimits) {
            transform.position.x = Math::clamp(transform.position.x,
                                               std::min(cam.limits.x, cam.limits.z),
                                               std::max(cam.limits.x, cam.limits.z));
            transform.position.y = Math::clamp(transform.position.y,
                                               std::min(cam.limits.y, cam.limits.w),
                                               std::max(cam.limits.y, cam.limits.w));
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
