#pragma once
#include "Scene/Scene.h"
#include "Scene/Hierarchy.h"
#include "Runtime/SceneManager.h"
#include "Scene/GameData.h"
#include "Scene/Settings.h"
#include "Scene/SceneSerializer.h"
#include "Gameplay/ScriptRegistry.h"
#include "Gameplay/ScriptSystem.h"
#include "Physics/PhysicsWorld.h"
#include "SceneRender/SceneRenderer.h"
#include "Physics/CharacterBody.h"
#include "Physics/PhysicsHelpers.h"
#include "Physics/PhysicsQuery.h"
#include "Audio/AudioEngine.h"
#include "Systems/AudioSources.h"
#include "Systems/Navigation.h"
#include "Systems/UISystem.h"
#include "Systems/AnimationSystem.h"
#include "Systems/AnimationTree.h"
#include "Systems/ParticleSystem.h"
#include "Platform/Input.h"
#include "Core/Localization.h"
#include "Core/MathUtils.h"
#include "Core/Random.h"
#include "Core/BackgroundTasks.h"
#include <algorithm>
#include <limits>
#include <optional>
#include <type_traits>

// ══════════════════════════════════════════════════════════════════════════════
//  Script — Oyun davranışı yazmanın KISA yolu
//
//  Ham `NativeScriptComponent::ScriptBase` yalnız `entity` ve `registry` verir;
//  bu yüzden basit işler bile uzun yazılır:
//
//      auto* rb = registry->try_get<RigidBodyComponent>(entity);
//      if (!rb || !Physics::isValid(*rb)) return;
//      glm::vec2 v = Physics::getLinearVelocity(*rb);
//      Physics::setLinearVelocity(*rb, { hiz, v.y });
//
//  `Script`'ten türeyince aynı iş tek satır olur:
//
//      setVelocityX(hiz);
//
//  Motorun bütün oyun kolaylıkları (girdi eylemleri, gruplar, zamanlayıcılar,
//  tween'ler, olaylar, fizik sorguları, kamera, ses) buradan tek noktadan
//  erişilir. Tam örnek:
//
//      struct DusmanScript : Script {
//          float hiz = 40.f;
//          void onCreate() override {
//              addToGroup("enemy");
//              every(2.f, [this]{ atesEt(); });     // her 2 saniyede
//          }
//          void onUpdate(float dt) override {
//              Entity oyuncu = find("Player");
//              if (!oyuncu) return;
//              if (isNear(oyuncu, 300.f)) moveToward(oyuncu, hiz * dt);
//              if (hasar) { shakeCamera(5.f, 0.2f); tween().shake(4.f, 0.2f); }
//          }
//          // Inspector'da nesne başına ayarlanır (Scene/ScriptProperties.h):
//          void properties(ScriptProperties& p) override { p.add("hiz", hiz, 0.f, 400.f); }
//      };
//
//  Script'in kurduğu dinleyiciler (onClick, onCollision, on<Olay>...) ve
//  zamanlayıcılar (after, every) script silinince kendiliğinden kaldırılır.
// ══════════════════════════════════════════════════════════════════════════════
struct Script : NativeScriptComponent::ScriptBase {
    ~Script() override { releaseSubscriptions(); }

    // ── Kimlik ve erişim ────────────────────────────────────────────────
    Entity self() const { return Entity{entity, scene}; }
    Scene& world() const { return *scene; }
    entt::registry& reg() const { return *registry; }
    bool valid() const { return registry && registry->valid(entity); }

    // ── Bileşenler ──────────────────────────────────────────────────────
    template <typename T> T& get() {
        if constexpr(std::is_same_v<T,TransformComponent>) RenderChanges::mark(*registry,entity,RenderDirty::Transform);
        if constexpr(std::is_same_v<T,SpriteComponent>) RenderChanges::mark(*registry,entity,RenderDirty::All);
        return registry->get<T>(entity);
    }
    template <typename T> T* tryGet() { return registry->try_get<T>(entity); }
    template <typename T> bool has() const { return registry->all_of<T>(entity); }
    template <typename T, typename... Args> T& add(Args&&... args) {
        return registry->emplace_or_replace<T>(entity, std::forward<Args>(args)...);
    }
    template <typename T> void remove() { registry->remove<T>(entity); }

    TransformComponent& transform() { RenderChanges::mark(*registry,entity,RenderDirty::Transform); return registry->get<TransformComponent>(entity); }
    SpriteComponent*    sprite()    { RenderChanges::mark(*registry,entity); return registry->try_get<SpriteComponent>(entity); }

    const std::string& name() const {
        static const std::string empty;
        auto* tag = registry->try_get<TagComponent>(entity);
        return tag ? tag->name : empty;
    }

    // ── Konum ───────────────────────────────────────────────────────────
    // position/rotation EBEVEYNE GÖREDİR (Godot'taki position). Dünyadaki yer
    // için globalPosition/setGlobalPosition. Ebeveyni olmayan nesnede aynıdır.
    glm::vec2 position() const {
        auto* t = registry->try_get<TransformComponent>(entity);
        return t ? glm::vec2{t->position.x, t->position.y} : glm::vec2{0.f, 0.f};
    }
    void setPosition(const glm::vec2& p) {
        if (auto* t = registry->try_get<TransformComponent>(entity)) {
            t->position.x = p.x; t->position.y = p.y;
            RenderChanges::mark(*registry,entity,RenderDirty::Transform);
        }
    }
    void translate(const glm::vec2& delta) { setPosition(position() + delta); }

    float rotation() const {
        auto* t = registry->try_get<TransformComponent>(entity);
        return t ? t->rotation.z : 0.f;
    }
    void setRotation(float degrees) {
        if (auto* t = registry->try_get<TransformComponent>(entity)) {
            t->rotation.z = degrees;
            RenderChanges::mark(*registry,entity,RenderDirty::Transform);
        }
    }

    // Bildirimli çizim isteğe bağlıdır; ham alan yazımından sonra markRenderDirty çağrılır.
    void setRenderUpdateMode(RenderUpdateMode mode) { if(scene) scene->setRenderUpdateMode(entity,mode); }
    void markRenderDirty(RenderDirty flags=RenderDirty::All) { if(registry) RenderChanges::mark(*registry,entity,flags); }
    auto editTransform() { return scene->editTransform(entity); }
    auto editSprite() { return scene->editSprite(entity); }

    glm::vec2 globalPosition() const {
        return registry ? Hierarchy::world(*registry, entity).position : glm::vec2{ 0.f, 0.f };
    }
    void setGlobalPosition(const glm::vec2& p) {
        if (registry) Hierarchy::setWorldPosition(*registry, entity, p);
    }
    float globalRotation() const {
        return registry ? Hierarchy::world(*registry, entity).rotationDegrees() : 0.f;
    }

    // ── Sahne ağacı ─────────────────────────────────────────────────────
    //   Entity silah = createChild("Silah");      // oyuncuyla birlikte gider
    //   findChild("Kalkan");  parent();  children();
    //   mermi.setParent...  → setParent(Entity{}) ile köke taşınır
    Entity parent() const {
        if (!registry) return {};
        const entt::entity p = Hierarchy::parent(*registry, entity);
        return p == entt::null ? Entity{} : Entity{ p, scene };
    }
    std::vector<Entity> children() const {
        std::vector<Entity> out;
        if (!registry) return out;
        for (const entt::entity c : Hierarchy::children(*registry, entity))
            if (registry->valid(c)) out.emplace_back(c, scene);
        return out;
    }
    // Doğrudan çocuklar arasında adıyla arar (Godot: get_node("Ad")).
    Entity findChild(const std::string& childName) const {
        if (!registry) return {};
        for (const entt::entity c : Hierarchy::children(*registry, entity)) {
            const auto* tag = registry->try_get<TagComponent>(c);
            if (tag && tag->name == childName) return Entity{ c, scene };
        }
        return {};
    }
    Entity createChild(const std::string& childName) {
        return scene ? scene->createChild(entity, childName) : Entity{};
    }
    // Bu nesneyi other'ın çocuğu yapar (Entity{} → köke taşır). keepWorld:
    // dünyada yerinde kalır. Kendi alt ağacına bağlanamaz (false döner).
    bool setParent(Entity other, bool keepWorld = true) {
        return registry && Hierarchy::setParent(*registry, entity,
                                                other ? other.getHandle() : entt::null,
                                                keepWorld);
    }

    // ── Yaşam döngüsü ───────────────────────────────────────────────────
    // Nesneyi (çocuklarıyla) kare sonunda yok eder (Godot queue_free). Bu
    // karenin geri kalanında nesne ve script geçerlidir; destroy()'dan sonra
    // ses çalmak, puan eklemek güvenlidir.
    void destroy() { if (scene) scene->queueDestroy(entity); }
    // Başka bir nesneyi kare sonunda yok eder.
    void destroy(Entity other) { if (scene && other) scene->queueDestroy(other.getHandle()); }
    bool isQueuedForDestroy() const { return scene && scene->isQueuedForDestroy(entity); }
    // `seconds` sonra yok eder (mermi ömrü, geçici efekt).
    TimerHandle destroyAfter(float seconds) {
        if (!scene) return kInvalidTimer;
        const entt::entity target = entity;
        Scene* s = scene;
        return s->after(seconds, [s, target] { s->queueDestroy(target); }, entity);
    }

    // ── Arama ───────────────────────────────────────────────────────────
    Entity find(const std::string& tag) const {
        if (!scene) return {};
        const entt::entity e = scene->findByTag(tag);
        return e == entt::null ? Entity{} : Entity{e, scene};
    }
    std::vector<Entity> findAll(const std::string& tag) const {
        return scene ? scene->findAllByTag(tag) : std::vector<Entity>{};
    }
    Entity findInGroup(const std::string& group) const {
        return scene ? scene->findFirstInGroup(group) : Entity{};
    }
    std::vector<Entity> findAllInGroup(const std::string& group) const {
        return scene ? scene->findAllInGroup(group) : std::vector<Entity>{};
    }

    // ── Etkinlik, görünürlük, duraklatma (C1.1) ─────────────────────────
    // Kapalı nesne çizilmez, script'i güncellenmez (onDisable/onEnable
    // çağrılır), fizik gövdesi devre dışı; çocukları da kapalıdır. Gizli
    // nesne yalnız çizilmez. Değişiklik aynı karede geçerlidir.
    void setEnabled(bool on) { if (scene) scene->setEnabled(entity, on); }
    void setEnabled(Entity other, bool on) { if (scene && other) scene->setEnabled(other.getHandle(), on); }
    bool isEnabled() const { return scene && scene->isEnabledInTree(entity); }
    bool isEnabled(Entity other) const { return scene && other && scene->isEnabledInTree(other.getHandle()); }
    void setVisible(bool on) { if (scene) scene->setVisible(entity, on); }
    void setVisible(Entity other, bool on) { if (scene && other) scene->setVisible(other.getHandle(), on); }
    bool isVisible() const { return scene && scene->isVisibleInTree(entity); }
    // Oyunu duraklatır: fizik durur, "Duraklatılabilir" nesneler donar;
    // işleme modu "Her zaman" ya da "Yalnız duraklatılınca" olanlar çalışır.
    void pauseGame(bool paused = true) { if (scene) scene->setPaused(paused); }
    bool isGamePaused() const { return scene && scene->isPaused(); }
    void setProcessMode(ProcessMode mode) { if (scene) scene->setProcessMode(entity, mode); }
    void setProcessMode(Entity other, ProcessMode mode) {
        if (scene && other) scene->setProcessMode(other.getHandle(), mode);
    }

    // ── Başka nesnenin script'i ─────────────────────────────────────────
    // Nesnenin script'i T türündeyse ona erişilir; değişkenleri ve işlevleri
    // doğrudan kullanılır:  if (auto* o = scriptOf<OyuncuScript>(diger)) o->hasarAl(1);
    // Script henüz başlamadıysa (sahnenin ilk karesi) burada başlatılır. Yoksa,
    // türü başkaysa ya da nesne silinmişse nullptr. İşaretçiyi saklamayın, her
    // seferinde sorun: nesne silinince ve hot reload'da geçersiz olur.
    template <typename T> T* scriptOf(Entity other) const {
        if (!registry || !other || !registry->valid(other.getHandle())) return nullptr;
        const entt::entity e = other.getHandle();
        const auto* ns = registry->try_get<NativeScriptComponent>(e);
        if (!ns) return nullptr;
        if (!ns->instance && scene) ScriptSystem::start(*scene, e);
        ns = registry->try_get<NativeScriptComponent>(e);
        return ns && ns->instance ? dynamic_cast<T*>(ns->instance) : nullptr;
    }
    // Adıyla bulunan ilk nesnenin script'i:  scriptOf<KapiScript>("Kapi2")
    template <typename T> T* scriptOf(const std::string& tag) const { return scriptOf<T>(find(tag)); }

    // ── Gruplar ─────────────────────────────────────────────────────────
    void addToGroup(const std::string& group) {
        if (scene) scene->addToGroup(entity, group);
    }
    void removeFromGroup(const std::string& group) {
        if (scene) scene->removeFromGroup(entity, group);
    }
    bool inGroup(const std::string& group) const {
        return scene && scene->isInGroup(entity, group);
    }
    // Başka nesne bu grupta mı? (çarpışmada "düşmana mı değdim?")
    bool inGroup(Entity other, const std::string& group) const {
        return scene && other && scene->isInGroup(other.getHandle(), group);
    }
    // Başka nesnenin adı.
    std::string nameOf(Entity other) const {
        const auto* tag = other && registry ? registry->try_get<TagComponent>(other.getHandle()) : nullptr;
        return tag ? tag->name : std::string();
    }

    // ── Mesafe / yön ────────────────────────────────────────────────────
    float distanceTo(const glm::vec2& point) const {
        return Math::distance(globalPosition(), point);
    }
    float distanceTo(Entity other) const {
        if (!other.isValid()) return 1e9f;
        return distanceTo(Hierarchy::world(*registry, other.getHandle()).position);
    }
    bool isNear(Entity other, float range) const {
        return other.isValid() && distanceTo(other) <= range;
    }
    glm::vec2 directionTo(const glm::vec2& point) const {
        return Math::normalizedOrZero(point - globalPosition());
    }
    glm::vec2 directionTo(Entity other) const {
        if (!other.isValid()) return {0.f, 0.f};
        return directionTo(Hierarchy::world(*registry, other.getHandle()).position);
    }
    // Hedefe (dünya noktası) doğru `step` piksel ilerler (fizik kullanmayan basit takip).
    void moveToward(const glm::vec2& target, float step) {
        setGlobalPosition(Math::moveToward(globalPosition(), target, step));
    }
    void moveToward(Entity other, float step) {
        if (!other.isValid()) return;
        moveToward(Hierarchy::world(*registry, other.getHandle()).position, step);
    }

    // ── Fizik ───────────────────────────────────────────────────────────
    RigidBodyComponent* body() { return registry->try_get<RigidBodyComponent>(entity); }
    CharacterBodyComponent* character() { return registry->try_get<CharacterBodyComponent>(entity); }

    // Karakter gövdesinde karakterin hızı, değilse fizik gövdesinin hızı.
    // Birim px/sn (projenin Script hız birimi metre ise fizik gövdesinde m/sn:
    // Ayarlar > Fizik katmanları).
    glm::vec2 velocity() {
        if (auto* cb = character()) return cb->velocity;
        auto* rb = bodyOf(entity);
        return rb ? Physics::getLinearVelocity(*rb) / PhysicsWorld::scriptToMeters() : glm::vec2{0.f, 0.f};
    }
    void setVelocity(const glm::vec2& v) { setVelocityOf(self(), v); }
    // Başka nesnenin hızı (ör. az önce üretilen mermi).
    void setVelocityOf(Entity other, const glm::vec2& v) {
        if (!other || !registry) return;
        const entt::entity e = other.getHandle();
        if (auto* cb = registry->try_get<CharacterBodyComponent>(e)) { cb->velocity = v; return; }
        if (auto* rb = bodyOf(e)) Physics::setLinearVelocity(*rb, v * PhysicsWorld::scriptToMeters());
    }

    // Karakteri hızıyla bir kare yürütür: duvarda durur, zeminde ve
    // yokuşta kayar, yerçekimini uygular (Godot move_and_slide). Bir şeye
    // çarptıysa true. Nesnede Karakter Gövdesi olmalı.
    bool moveAndSlide(float dt) {
        return scene && Physics::moveAndSlide(*scene, entity, dt);
    }
    bool isOnCeiling() const {
        const auto* cb = registry->try_get<CharacterBodyComponent>(entity);
        return cb && cb->onCeiling;
    }
    void setVelocityX(float x) { const glm::vec2 v = velocity(); setVelocity({x, v.y}); }
    void setVelocityY(float y) { const glm::vec2 v = velocity(); setVelocity({v.x, y}); }
    // Anlık itme (kütle × hız; hız biriminde): zıplama, patlama itişi.
    void applyImpulse(const glm::vec2& impulse) {
        if (auto* rb = bodyOf(entity)) Physics::applyImpulse(*rb, impulse * PhysicsWorld::scriptToMeters());
    }
    // Sürekli itiş (roket motoru, rüzgâr, mıknatıs): her karede çağrılır,
    // etkisi kare hızından bağımsızdır. Kuvvet = kütle × ivme (hız birimi/sn).
    void applyForce(const glm::vec2& force) {
        if (auto* rb = registry ? registry->try_get<RigidBodyComponent>(entity) : nullptr)
            Physics::applyForce(*rb, force * PhysicsWorld::scriptToMeters());
    }
    // Sürekli döndürme kuvveti (N·m); applyForce gibi her karede çağrılır.
    void applyTorque(float torque) {
        if (auto* rb = registry ? registry->try_get<RigidBodyComponent>(entity) : nullptr)
            Physics::applyTorque(*rb, torque);
    }

    // Ayakların altında zemin var mı? (Box2D uzamsal sorgusu — tüm entity'leri
    // elle dolaşmaz.) Yükselirken false döner: zıplama tepesinde çift zıplama yok.
    // Karakter gövdesinde son moveAndSlide'ın sonucu.
    bool isOnFloor(float probe = 4.f) const {
        if (const auto* cb = registry->try_get<CharacterBodyComponent>(entity)) return cb->onFloor;
        return scene && Physics::isOnFloor(*scene, entity, probe);
    }
    // direction: -1 sol, +1 sağ (karakterde 0 = herhangi bir yan).
    bool isOnWall(float direction, float probe = 3.f) const {
        if (const auto* cb = registry->try_get<CharacterBodyComponent>(entity))
            return cb->onWall && (direction == 0.f || cb->wallNormal.x * direction < 0.f);
        return scene && Physics::isOnWall(*scene, entity, direction, probe);
    }
    Physics::RayHit raycast(const glm::vec2& direction, float length,
                            std::uint16_t mask = CollisionLayer::All) const {
        if (!scene) return {};
        const glm::vec2 from = globalPosition();
        return Physics::raycastIgnoring(
            *scene, from, from + Math::normalizedOrZero(direction) * length, entity, mask);
    }
    std::vector<entt::entity> overlapCircle(float radius,
                                            std::uint16_t mask = CollisionLayer::All) const {
        return scene ? Physics::overlapCircle(*scene, globalPosition(), radius, mask)
                     : std::vector<entt::entity>{};
    }

    // ── Çarpışma ────────────────────────────────────────────────────────
    // Bu nesnenin Fizik Gövdesi bir şeye çarpınca ya da bir Tetik alanına
    // girince (ya da tetikse içine bir şey girince) çağrılır:
    //   onCollision([this](Entity diger) {
    //       if (inGroup(diger, "dusman")) { hasarAl(1); destroy(diger); }
    //   });
    // Nesnede Fizik Gövdesi ve bir çarpıştırıcı olmalı. İki KİNEMATİK gövde
    // (CharacterBody'li oyuncu ↔ kinematik düşman) temas üretmez (Box2D kuralı):
    // birinde tetik (isSensor) çarpıştırıcı kullanın ya da overlaps() ile sınayın.
    void onCollision(std::function<void(Entity)> fn) { listenCollision(true, std::move(fn)); }
    // Temas bittiğinde (tetik alanından çıkınca).
    void onCollisionEnd(std::function<void(Entity)> fn) { listenCollision(false, std::move(fn)); }

    // ── Nesne üretme ────────────────────────────────────────────────────
    // Prefab dosyasından yeni nesne kurar ve dünyada `at` noktasına koyar
    // (mermi, düşman, efekt). Fizik gövdesi hemen kurulur, aynı karede hız
    // verilebilir; script'lerinin onCreate'i hemen çalışır (onCollision
    // dinleyicisi ilk temasını kaçırmaz), ilk onUpdate sonraki karededir:
    //   Entity mermi = spawn("prefabs/mermi.prefab.json", globalPosition());
    //   setVelocityOf(mermi, {600.f, 0.f});
    Entity spawn(const std::string& prefabPath, const glm::vec2& at) {
        if (!scene || !registry) return {};
        const entt::entity e = SceneSerializer::instantiatePrefab(*scene, prefabPath, /*announce=*/false);
        if (e == entt::null) return {};
        Hierarchy::setWorldPosition(*registry, e, at);
        if (PhysicsWorld* physics = scene->getPhysicsWorld()) physics->createPendingBodies();
        std::vector<entt::entity> subtree;
        Hierarchy::collectSubtree(*registry, e, subtree);
        ScriptSystem::start(*scene, subtree);
        if (!registry->valid(e)) return {};   // onCreate kendini silmiş olabilir
        return Entity{ e, scene };
    }
    // Bu nesnenin yerinde üretir.
    Entity spawn(const std::string& prefabPath) { return spawn(prefabPath, globalPosition()); }

    // ── Fare ────────────────────────────────────────────────────────────
    // Farenin oyun dünyasındaki yeri (nişan alma, tıklanan yere yürüme).
    // Kamera yoksa (0, 0).
    glm::vec2 mouseWorldPosition() const {
        if (!scene) return { 0.f, 0.f };
        const glm::vec2 size = Input::getGameViewSize();
        glm::mat4 viewProj;
        if (size.x <= 0.f || size.y <= 0.f ||
            !SceneRenderer::cameraViewProjection(*scene, size.x, size.y, viewProj))
            return { 0.f, 0.f };
        const glm::vec2 uv = Input::getGameMouse();   // 0..1, sol alt köken
        const glm::vec4 world = glm::inverse(viewProj) * glm::vec4(uv * 2.f - 1.f, 0.f, 1.f);
        return glm::vec2(world) / (world.w != 0.f ? world.w : 1.f);
    }

    // ── Ekran ───────────────────────────────────────────────────────────
    // Dünya noktasının oyun görüntüsündeki yeri: 0..1, sol alt köken (arayüzün
    // tutunma noktasıyla aynı). Düşmanın üstünde can çubuğu, ekran dışındaki
    // hedefe kenarda ok. Kamera yoksa (-1, -1).
    glm::vec2 worldToScreen(const glm::vec2& point) const {
        glm::mat4 viewProj;
        if (!cameraViewProjection(viewProj)) return { -1.f, -1.f };
        const glm::vec4 clip = viewProj * glm::vec4(point, 0.f, 1.f);
        const glm::vec2 ndc = glm::vec2(clip) / (clip.w != 0.f ? clip.w : 1.f);
        return ndc * 0.5f + 0.5f;
    }
    // Bu nesne kameranın gördüğü alanda mı? Sprite'ı varsa boyutu (ölçek ve
    // her açı dahil) hesaba katılır. margin > 0 görüş alanını her yönde o kadar
    // (dünya birimi) genişletir. Ekrandan çıkan mermiyi silmek, görünmeyen
    // düşmanı bekletmek için:
    //     if (!isOnScreen(64.f)) destroy();
    bool isOnScreen(float margin = 0.f) const { return isOnScreen(self(), margin); }
    bool isOnScreen(Entity other, float margin = 0.f) const {
        if (!registry || !other.isValid()) return false;
        glm::mat4 viewProj;
        if (!cameraViewProjection(viewProj)) return false;
        const Hierarchy::World w = Hierarchy::world(*registry, other.getHandle());
        float radius = margin;
        if (const auto* sp = registry->try_get<SpriteComponent>(other.getHandle()))
            radius += 0.5f * (glm::length(w.axisX) * std::abs(sp->size.x) + glm::length(w.axisY) * std::abs(sp->size.y));
        // Görüş dikdörtgeni: ters izdüşümle dört köşe (kamera dönükse de kapsar).
        const glm::mat4 inv = glm::inverse(viewProj);
        glm::vec2 mn(std::numeric_limits<float>::max()), mx(std::numeric_limits<float>::lowest());
        for (const glm::vec2 corner : { glm::vec2(-1.f, -1.f), glm::vec2(1.f, -1.f), glm::vec2(1.f, 1.f), glm::vec2(-1.f, 1.f) }) {
            const glm::vec4 p = inv * glm::vec4(corner, 0.f, 1.f);
            const glm::vec2 q = glm::vec2(p) / (p.w != 0.f ? p.w : 1.f);
            mn = glm::min(mn, q);
            mx = glm::max(mx, q);
        }
        return w.position.x + radius >= mn.x && w.position.x - radius <= mx.x &&
               w.position.y + radius >= mn.y && w.position.y - radius <= mx.y;
    }

    // ── Yol bulma ───────────────────────────────────────────────────────
    // Bu nesneden hedefe engellerin etrafından geçen yol (dünya noktaları;
    // ilki bu nesnenin konumu). Ulaşılamazsa boş.
    std::vector<glm::vec2> findPath(const glm::vec2& target) const {
        return scene ? scene->navigation().findPath(globalPosition(), target) : std::vector<glm::vec2>{};
    }
    // Yol Bulma Ajanı varsa hedefe yürütür (ajan yoksa eklenir).
    void navigateTo(const glm::vec2& target) {
        if (registry) registry->get_or_emplace<NavigationAgentComponent>(entity).navigateTo(target);
    }
    void navigateTo(Entity other) {
        if (registry && other.isValid())
            navigateTo(Hierarchy::world(*registry, other.getHandle()).position);
    }
    // Yolu ve otomatik takibi iptal eder. autoMove açıksa yürüyüş hızını
    // durdurur; platform karakterinin/gövdesinin düşüş hızını korur.
    void stopNavigation() {
        if (!registry || !registry->valid(entity)) return;
        auto* agent = registry->try_get<NavigationAgentComponent>(entity);
        if (!agent) return;
        agent->stop();
        if (!agent->autoMove) return;
        if (auto* cb = registry->try_get<CharacterBodyComponent>(entity)) {
            cb->velocity = cb->gravityScale != 0.f ? glm::vec2{ 0.f, cb->velocity.y } : glm::vec2{ 0.f };
        } else if (auto* rb = registry->try_get<RigidBodyComponent>(entity);
                   rb && rb->type == RigidBodyComponent::BodyType::Dynamic && Physics::isValid(*rb)) {
            const auto body = Physics::getBodyId(*rb);
            const bool falling = rb->gravityScale != 0.f &&
                std::abs(b2World_GetGravity(b2Body_GetWorld(body)).y) > 1e-4f;
            const auto velocity = Physics::getLinearVelocity(*rb);
            Physics::setLinearVelocity(*rb, falling ? glm::vec2{ 0.f, velocity.y } : glm::vec2{ 0.f });
        }
    }
    bool navigationFinished() const {
        const auto* a = registry && registry->valid(entity)
            ? registry->try_get<NavigationAgentComponent>(entity) : nullptr;
        return !a || a->finished || !a->active;
    }
    // Izgarayı hemen yeniden kurdurur. Statik fizik engelleri değişince
    // (kapı silindi, duvar taşındı) bu kendiliğinden olur; fiziksiz sahnede
    // tilemap hücreleri değişince çağrılır.
    void refreshNavigation() { if (scene) scene->invalidateNavigation(); }

    // ── Parçacıklar ─────────────────────────────────────────────────────
    // Bu nesnenin yayıcısını (CPU ya da GPU) açar/kapatır. Kapanınca yeni
    // parçacık doğmaz, yaşayanlar ömrünü tamamlar.
    void setEmitting(bool on) {
        if (!registry) return;
        if (auto* g = registry->try_get<GPUParticlesComponent>(entity)) g->emitting = on;
        if (auto* p = registry->try_get<ParticleEmitterComponent>(entity)) p->emitting = on;
    }
    // GPU yayıcısını baştan başlatır (tek seferlik patlamayı yeniden oynatır).
    void restartParticles() {
        if (auto* g = registry ? registry->try_get<GPUParticlesComponent>(entity) : nullptr) g->restart();
    }
    // Tek seferlik patlama (bitince kendini siler). Renk sonunda saydamlaşır;
    // görünüm BurstStyle ile:
    //     BurstStyle kivilcim; kivilcim.blend = BlendMode::Add; kivilcim.unshaded = true;
    //     spawnBurst(konum, 24, { 1.f, 0.7f, 0.3f, 1.f }, kivilcim);
    Entity spawnBurst(const glm::vec2& at, int count, const glm::vec4& color, const BurstStyle& style = {}) {
        if (!scene) return {};
        const glm::vec4 end{ color.r, color.g, color.b, 0.f };
        return Entity{ ParticleSystem::spawnBurst(*scene, at, count, color, end, style), scene };
    }
    // Editörde tasarlanmış yayıcı prefab'ından patlama (count < 0: yayıcının en çoğu).
    Entity spawnBurst(const std::string& prefab, const glm::vec2& at, int count = -1) {
        if (!scene) return {};
        const entt::entity e = ParticleSystem::spawnBurstPrefab(*scene, prefab, at, count);
        return e == entt::null ? Entity{} : Entity{ e, scene };
    }

    // ── Sprite kareleri (SpriteAnimation klipleri) ──────────────────────
    // Sprite sayfasının adlı klibini oynatır ("bekle", "kos"...; Godot'taki
    // AnimatedSprite2D.play). Aynı klip oynuyorsa baştan almaz (restart = true
    // ile alır). Klip ya da SpriteAnimation yoksa false.
    bool playFrames(const std::string& clip, bool restart = false) {
        auto* a = registry ? registry->try_get<SpriteAnimationComponent>(entity) : nullptr;
        return a && a->play(clip, restart);
    }
    bool playFrames(Entity other, const std::string& clip, bool restart = false) {
        auto* a = registry && other ? registry->try_get<SpriteAnimationComponent>(other.getHandle()) : nullptr;
        return a && a->play(clip, restart);
    }
    // Oynayan klibin adı (klipsiz: boş).
    std::string currentFrames() const {
        const auto* a = registry ? registry->try_get<SpriteAnimationComponent>(entity) : nullptr;
        return a && a->activeClip() ? a->clip : std::string();
    }
    // Döngüsüz klip (ör. "vurus") son karesine varıp durdu mu.
    bool framesFinished() const {
        const auto* a = registry ? registry->try_get<SpriteAnimationComponent>(entity) : nullptr;
        return a && a->finished();
    }

    // ── Animasyon (AnimationPlayer) ─────────────────────────────────────
    // Bu nesnenin oynatıcısında animasyon başlatır; zaten çalıyorsa baştan
    // almaz (restart = true ile alır). Yoksa false.
    bool playAnimation(const std::string& name, bool restart = false) {
        auto* ap = registry ? registry->try_get<AnimationPlayerComponent>(entity) : nullptr;
        return ap && Animation::play(*ap, name, restart);
    }
    bool playAnimation(Entity other, const std::string& name, bool restart = false) {
        auto* ap = registry && other ? registry->try_get<AnimationPlayerComponent>(other.getHandle()) : nullptr;
        return ap && Animation::play(*ap, name, restart);
    }
    void stopAnimation(bool resetToStart = false) {
        if (auto* ap = registry ? registry->try_get<AnimationPlayerComponent>(entity) : nullptr)
            Animation::stop(*ap, resetToStart);
    }
    bool isAnimationPlaying(const std::string& name = {}) const {
        const auto* ap = registry ? registry->try_get<AnimationPlayerComponent>(entity) : nullptr;
        if (!ap || !ap->playing) return false;
        return name.empty() || (ap->currentClip() && ap->currentClip()->name == name);
    }
    std::string currentAnimation() const {
        const auto* ap = registry ? registry->try_get<AnimationPlayerComponent>(entity) : nullptr;
        return ap && ap->currentClip() ? ap->currentClip()->name : std::string();
    }
    // Olay iz'indeki anahtar (ör. "adim", "vurus") bu nesnenin animasyonunda gelince.
    void onAnimationEvent(const std::string& name, std::function<void()> fn) {
        const entt::entity self = entity;
        listen<AnimationEvent>([self, name, fn = std::move(fn)](const AnimationEvent& ev) {
            if (ev.player == self && ev.name == name) fn();
        });
    }
    // Döngüsüz animasyon bitince (adıyla).
    void onAnimationFinished(std::function<void(const std::string&)> fn) {
        const entt::entity self = entity;
        listen<AnimationFinished>([self, fn = std::move(fn)](const AnimationFinished& ev) {
            if (ev.player == self) fn(ev.animation);
        });
    }

    // ── Animasyon durum makinesi (AnimationTree) ────────────────────────
    // Script yalnız parametreleri yazar; hangi animasyonun çalacağına
    // Animasyon Ağacı'ndaki geçişler karar verir:
    //   setAnimParam("hiz", std::abs(velocity().x));
    //   setAnimFlag("yerde", isOnFloor());
    //   if (Input::isActionPressed("saldir")) fireAnimTrigger("saldir");
    void setAnimParam(const std::string& name, float value) {
        if (auto* tree = registry ? registry->try_get<AnimationTreeComponent>(entity) : nullptr)
            AnimationTree::setParam(*tree, name, value);
    }
    void setAnimFlag(const std::string& name, bool value) { setAnimParam(name, value ? 1.f : 0.f); }
    // Tetik: bir geçiş kullanınca (ya da bu karenin sonunda) kendiliğinden kapanır.
    void fireAnimTrigger(const std::string& name) { setAnimParam(name, 1.f); }
    float animParam(const std::string& name) const {
        const auto* tree = registry ? registry->try_get<AnimationTreeComponent>(entity) : nullptr;
        return tree ? AnimationTree::param(*tree, name) : 0.f;
    }
    // Durum makinesinin güncel durumu ("Kos"); ağaç yoksa boş.
    std::string animState() const {
        const auto* tree = registry ? registry->try_get<AnimationTreeComponent>(entity) : nullptr;
        return tree ? AnimationTree::currentState(*tree) : std::string();
    }
    // Kurallara bakmadan duruma geç (ör. ölünce "Olum").
    void travelAnimState(const std::string& state) {
        if (auto* tree = registry ? registry->try_get<AnimationTreeComponent>(entity) : nullptr)
            AnimationTree::travel(*tree, state);
    }
    // Bu nesnenin durumu değişince (önceki, yeni).
    void onAnimationState(std::function<void(const std::string& from, const std::string& to)> fn) {
        const entt::entity self = entity;
        listen<AnimationStateChanged>([self, fn = std::move(fn)](const AnimationStateChanged& ev) {
            if (ev.entity == self) fn(ev.from, ev.to);
        });
    }

    // ── Arayüz (UI) ─────────────────────────────────────────────────────
    // Düğme bu karede basıldı mı (fareyle ya da odaktayken Enter/gamepad A)?
    //   if (buttonPressed("Basla")) loadScene("level1.json");
    bool buttonPressed(const std::string& name) const {
        const auto* b = uiComponent<UIButtonComponent>(name);
        return b && b->justPressed;
    }
    // Her basışta çağrılır: onClick("Ayarlar", [this] { showUI("AyarPaneli"); });
    void onClick(const std::string& name, std::function<void()> fn) {
        const Entity b = find(name);
        if (!scene || !b) return;
        const entt::entity target = b.getHandle();
        listen<UIButtonPressed>(
            [target, fn = std::move(fn)](const UIButtonPressed& ev) { if (ev.button == target) fn(); });
    }
    // Kaydırıcı ve ilerleme çubuğunun değeri; onay kutusu ve açılır düğmede 0/1.
    float uiValue(const std::string& name) const {
        if (const auto* s = uiComponent<UISliderComponent>(name)) return s->value;
        if (const auto* p = uiComponent<UIProgressBarComponent>(name)) return p->value;
        if (const auto* c = uiComponent<UICheckBoxComponent>(name)) return c->checked ? 1.f : 0.f;
        if (const auto* b = uiComponent<UIButtonComponent>(name)) return b->toggled ? 1.f : 0.f;
        return 0.f;
    }
    void setUIValue(const std::string& name, float value) {
        if (auto* s = uiComponent<UISliderComponent>(name)) s->value = value;
        if (auto* p = uiComponent<UIProgressBarComponent>(name)) p->value = value;
        if (auto* c = uiComponent<UICheckBoxComponent>(name)) c->checked = value > 0.5f;
        if (auto* b = uiComponent<UIButtonComponent>(name)) b->toggled = value > 0.5f;
    }
    // Etiketin, düğmenin ya da onay kutusunun yazısı (çeviri anahtarı olabilir).
    void setUIText(const std::string& name, const std::string& text) {
        if (auto* l = uiComponent<UILabelComponent>(name)) l->text = text;
        if (auto* b = uiComponent<UIButtonComponent>(name)) b->text = text;
        if (auto* c = uiComponent<UICheckBoxComponent>(name)) c->text = text;
        if (uiComponent<UILineEditComponent>(name)) UI::setLineEditText(*registry, find(name).getHandle(), text);
    }
    // Metin kutusunun (ya da etiketin, düğmenin) yazısı.
    std::string uiText(const std::string& name) const {
        if (const auto* e = uiComponent<UILineEditComponent>(name)) return e->text;
        if (const auto* l = uiComponent<UILabelComponent>(name)) return l->text;
        if (const auto* b = uiComponent<UIButtonComponent>(name)) return b->text;
        return {};
    }
    // Metin kutusunda Enter'a basılınca (sohbet, isim girişi, şifre).
    void onTextSubmitted(const std::string& name, std::function<void(const std::string&)> fn) {
        const Entity box = find(name);
        if (!scene || !box) return;
        const entt::entity target = box.getHandle();
        listen<UITextSubmitted>([target, fn = std::move(fn)](const UITextSubmitted& ev) {
            if (ev.control == target) fn(ev.text);
        });
    }
    // Metin kutusunun yazısı her değiştiğinde.
    void onTextChanged(const std::string& name, std::function<void(const std::string&)> fn) {
        const Entity box = find(name);
        if (!scene || !box) return;
        const entt::entity target = box.getHandle();
        listen<UITextChanged>([target, fn = std::move(fn)](const UITextChanged& ev) {
            if (ev.control == target) fn(ev.text);
        });
    }
    // Açılır listenin seçili öğesi ya da sekmelerin seçili sayfası (yoksa -1).
    int uiSelected(const std::string& name) const {
        if (const auto* d = uiComponent<UIDropdownComponent>(name)) return d->selected;
        if (const auto* t = uiComponent<UITabsComponent>(name)) return t->current;
        return -1;
    }
    void setUISelected(const std::string& name, int index) {
        if (auto* d = uiComponent<UIDropdownComponent>(name)) d->selected = index;
        if (auto* t = uiComponent<UITabsComponent>(name)) t->current = index;
    }
    // Açılır listede seçim değişince (sıra ve yazı).
    void onItemSelected(const std::string& name, std::function<void(int, const std::string&)> fn) {
        const Entity list = find(name);
        if (!scene || !list) return;
        const entt::entity target = list.getHandle();
        listen<UIItemSelected>([target, fn = std::move(fn)](const UIItemSelected& ev) {
            if (ev.control == target) fn(ev.index, ev.text);
        });
    }
    // Sekme değişince.
    void onTabChanged(const std::string& name, std::function<void(int)> fn) {
        const Entity tabs = find(name);
        if (!scene || !tabs) return;
        const entt::entity target = tabs.getHandle();
        listen<UITabChanged>([target, fn = std::move(fn)](const UITabChanged& ev) {
            if (ev.control == target) fn(ev.index);
        });
    }
    // Bir metin kutusuna yazılıyor mu: yazarken klavyeyle oynanan şeyleri (ham
    // Input::isKeyHeld) atlamak için. Eylemler (Input::action) zaten susar.
    bool isTypingText() const { return registry && UI::isEditingText(*registry); }
    // Arayüz nesnesini (ve çocuklarını) gösterir / gizler: menü, duraklatma paneli.
    void showUI(const std::string& name, bool visible = true) {
        if (auto* r = uiComponent<UIRectComponent>(name)) r->visible = visible;
    }
    void hideUI(const std::string& name) { showUI(name, false); }
    // Kaydırma kutusunun kayması (UI birimi; y aşağı, x sağa). scrollUIToEnd: en alta (sohbet, günlük).
    glm::vec2 uiScroll(const std::string& name) const {
        const auto* sc = uiComponent<UIScrollComponent>(name);
        return sc ? sc->scroll : glm::vec2(0.f);
    }
    void scrollUI(const std::string& name, glm::vec2 scroll) {
        if (auto* sc = uiComponent<UIScrollComponent>(name)) sc->scroll = glm::clamp(scroll, glm::vec2(0.f), sc->maxScroll());
    }
    void scrollUIToEnd(const std::string& name) {
        if (auto* sc = uiComponent<UIScrollComponent>(name)) sc->scroll.y = 1e9f;   // yerleşim sınırlar
    }
    // Klavye/gamepad odağını verir (ok tuşları ve Enter o kontrolden başlar).
    void focusUI(const std::string& name) {
        const Entity e = find(name);
        if (registry && e) UI::focus(*registry, e.getHandle());
    }
    // Fare bir arayüz panelinin/düğmesinin üstünde mi? (Tıklama oyuna gitmesin.)
    bool pointerOverUI() const { return registry && UI::pointerOverUI(*registry); }

    // ── Çeviri (translations.csv) ───────────────────────────────────────
    // Anahtarın etkin dildeki metni; anahtar yoksa kendisi döner.
    // Metin bileşenine anahtarın kendisi yazılırsa çevirisi kendiliğinden görünür;
    // sayı gibi değişen parçalar için:  yazi.text = tr("GOLD", { std::to_string(altin) });
    std::string tr(const std::string& key) const { return Localization::translate(key); }
    std::string tr(const std::string& key, const std::vector<std::string>& args) const {
        return Localization::format(key, args);
    }
    // "tr", "en"... ya da "auto" (sistem dili). Metin bileşenleri hemen değişir;
    // oyuncunun seçimini saklamak için GameData::save kullanın.
    void setLanguage(const std::string& code) { Localization::setLanguage(code); }
    std::string language() const { return Localization::language(); }
    std::vector<std::string> languages() const { return Localization::languages(); }

    // ── Zaman ───────────────────────────────────────────────────────────
    // Zamanlayıcılar bu entity'ye bağlıdır: entity yok edilirse iptal olur.
    // Script silinirse (nesne silinmese de: script değiştirildi) iptal olur.
    TimerHandle after(float seconds, std::function<void()> fn) {
        return trackTimer(scene ? scene->after(seconds, guarded(std::move(fn)), entity) : kInvalidTimer);
    }
    TimerHandle every(float seconds, std::function<void()> fn) {
        return trackTimer(scene ? scene->every(seconds, guarded(std::move(fn)), entity) : kInvalidTimer);
    }
    void cancelTimer(TimerHandle handle) { if (scene) scene->cancelTimer(handle); }

    // ── Arka plan işi (çoklu iş parçacığı) ──────────────────────────────
    // Ağır bir hesap (prosedürel harita, uzun yol arama, büyük kayıt dosyası)
    // oyunu dondurmasın: work arka plandaki bir iş parçacığında çalışır, done
    // sonucu bir sonraki karenin başında ANA iş parçacığında alır — sahneye ve
    // bileşenlere orada dokunun. work içinde sahneye, bileşenlere ve bu
    // script'in üyelerine DOKUNMAYIN; girdileri değer olarak yakalayın.
    // Script silinirse done çağrılmaz (Core/BackgroundTasks.h).
    //     runInBackground([w = genislik, h = yukseklik] { return labirentUret(w, h); },
    //                     [this](std::vector<int> harita) { haritayiKur(harita); });
    template <typename Work, typename Done>
    void runInBackground(Work work, Done done) {
        using Result = std::invoke_result_t<Work&>;
        std::weak_ptr<char> token = m_lifeToken;
        Script* self = this;
        if constexpr (std::is_void_v<Result>) {
            BackgroundTasks::run(std::move(work), [self, token, done = std::move(done)]() mutable {
                if (token.expired()) return;
                ScriptRegistry::RunningScope running(self);
                done();
            });
        } else {
            auto result = std::make_shared<std::optional<Result>>();
            BackgroundTasks::run([result, work = std::move(work)]() mutable { result->emplace(work()); },
                                 [self, token, result, done = std::move(done)]() mutable {
                                     if (token.expired() || !result->has_value()) return;
                                     ScriptRegistry::RunningScope running(self);
                                     done(std::move(**result));
                                 });
        }
    }
    // Sonucu beklenmeyen iş (ör. kayıt dosyasını sıkıştırıp yazmak).
    template <typename Work>
    void runInBackground(Work work) { BackgroundTasks::run(std::move(work)); }

    // ── Tween ───────────────────────────────────────────────────────────
    // onComplete script silinmişse çağrılmaz (başka nesnenin tween'i, bu
    // nesne öldükten sonra bitse bile).
    TweenManager::Builder tween() { return guardedTween(entity); }
    TweenManager::Builder tween(Entity other) { return guardedTween(other.getHandle()); }

    // ── Olaylar ─────────────────────────────────────────────────────────
    template <typename E> void emit(const E& event) {
        if (scene) scene->events().emit(event);
    }
    // Script silinince dinleyici kendiliğinden kaldırılır.
    template <typename E> void on(std::function<void(const E&)> handler) {
        listen<E>(std::move(handler));
    }

    // ── Tetik alanı ─────────────────────────────────────────────────────
    // İki entity'nin kutuları örtüşüyor mu? (Eksen hizalı; dönüş yok sayılır.)
    // Kutu çarpıştırıcının sınır kutusudur (kutu, daire, kapsül ya da çokgen;
    // ofset ve ölçek dahil); çarpıştırıcı yoksa Sprite boyutu.
    // "Oyuncu paraya/ölüm bölgesine/kapıya değdi mi?" gibi tetiklerin en
    // basit ve her Box2D sürümünde güvenilir yolu.
    bool overlaps(Entity other) const {
        if (!other || !registry || !valid()) return false;
        glm::vec2 aMin, aMax, bMin, bMax;
        return boundsOf(*registry, entity, aMin, aMax) &&
               boundsOf(*registry, other.getHandle(), bMin, bMax) &&
               aMin.x < bMax.x && bMin.x < aMax.x && aMin.y < bMax.y && bMin.y < aMax.y;
    }
    bool overlaps(const std::string& tag) const { return overlaps(find(tag)); }

    // Oyundan çık: dışa aktarılan oyunda uygulama kapanır, editörde yalnız
    // oynatma durur. (Application::get()->quit() editörü de kapatır; kullanmayın.)
    void quitGame() { SceneManager::requestQuit(); }

    // ── Sahneler ────────────────────────────────────────────────────────
    // Yollar proje köküne göredir ("level2.json"). Geçiş kare sonunda olur;
    // çağıran script o karenin geri kalanını güvenle bitirir.
    //   loadScene   : her şeyi kapat, bu sahneyi aç (fade > 0 → kararıp açılır)
    //   pushScene   : üstüne aç (duraklatma menüsü); alttaki sahne donar
    //   popScene    : üstteki sahneyi kapat, alttaki kaldığı yerden sürer
    //   reloadScene : bu sahneyi baştan başlat
    // Sahneler arası veri (skor, can...) için GameData::setInt/getInt vb.
    void loadScene(const std::string& path, float fade = 0.35f) {
        SceneManager::loadScene(path, fade);
    }
    // Görselleri arka planda yükleyip açar; bu arada oyun akar (yükleme ekranı):
    //   loadSceneAsync("Bolum2.json");  ...  bar->value = loadingProgress();
    void loadSceneAsync(const std::string& path, float fade = 0.35f) { SceneManager::loadSceneAsync(path, fade); }
    float loadingProgress() const { return SceneManager::loadingProgress(); }   // 0..1, yoksa -1
    void pushScene(const std::string& path) { SceneManager::pushSceneFile(path); }
    void popScene() { SceneManager::pop(); }
    void reloadScene(float fade = 0.35f) { SceneManager::reloadScene(fade); }

    // ── Kayıt / yükleme ─────────────────────────────────────────────────
    // GameData deposunu (skor, açılan bölümler, ayarlar...) diske yazar/okur.
    //   if (hasSave()) loadGame();   ...   saveGame();
    static bool saveGame(const std::string& slot = "kayit") { return GameData::save(slot); }
    static bool loadGame(const std::string& slot = "kayit") { return GameData::load(slot); }
    static bool hasSave(const std::string& slot = "kayit") { return GameData::saveExists(slot); }
    static bool deleteSave(const std::string& slot = "kayit") { return GameData::deleteSave(slot); }

    // ── Ses & kamera ────────────────────────────────────────────────────
    // Tek seferlik ses (volume 0..1), Efekt yolundan. Başka yol için:
    // AudioEngine::playSound(path, volume, AudioBus::UI).
    void playSound(const std::string& path, float volume = 1.f) {
        AudioEngine::playSound(path, volume);
    }
    // Dünyadaki bir noktadan çalan tek seferlik ses: kameraya uzaklığına göre
    // kısılır (maxDistance px'te sessiz) ve sağa/sola kayar.
    //   playSoundAt("patlama.wav", globalPosition());
    void playSoundAt(const std::string& path, glm::vec2 position, float volume = 1.f,
                     float maxDistance = 1000.f) {
        AudioEngine::playSoundAt(path, position, volume, AudioBus::SFX, 100.f, maxDistance);
    }
    // Bu nesnenin Ses Kaynağı bileşenini baştan çalar / durdurur.
    bool playAudio() {
        auto* a = registry ? registry->try_get<AudioSourceComponent>(entity) : nullptr;
        return a && AudioSource::play(*a);
    }
    void stopAudio() {
        if (auto* a = registry ? registry->try_get<AudioSourceComponent>(entity) : nullptr)
            AudioSource::stop(*a);
    }
    bool isAudioPlaying() const {
        const auto* a = registry ? registry->try_get<AudioSourceComponent>(entity) : nullptr;
        return a && AudioSource::isPlaying(*a);
    }
    void shakeCamera(float strength, float duration) {
        if (scene) scene->shakeCamera(strength, duration);
    }

    // ── Girdi kısayolu ──────────────────────────────────────────────────
    // Sabit tuş yerine isimli eylem kullan: Platform/InputMap.h'a bak.
    static Input::ActionRef action(const std::string& name) { return Input::action(name); }
    static float axis(const std::string& negative, const std::string& positive) {
        return Input::axis(negative, positive);
    }

private:
    // Olay dinleyicisi: script silinince sökülür; dinleyici çalışırken script
    // kendi nesnesini silerse belleği dinleyici bitene dek tutulur.
    template <typename E> void listen(std::function<void(const E&)> handler) {
        if (!scene || !handler) return;
        Scene* s = scene;
        const SignalConnection c = s->events().template on<E>(
            [this, handler = std::move(handler)](const E& ev) {
                ScriptRegistry::RunningScope running(this);
                handler(ev);
            });
        m_unsubscribe.push_back([s, c] { s->events().template off<E>(c); });
    }
    // Ana kameranın oyun görüntüsü boyutundaki görüntü-izdüşümü (çizimle aynı hesap).
    bool cameraViewProjection(glm::mat4& out) const {
        if (!scene) return false;
        const glm::vec2 size = Input::getGameViewSize();
        return size.x > 0.f && size.y > 0.f && SceneRenderer::cameraViewProjection(*scene, size.x, size.y, out);
    }
    // Temaslar yalnız bu nesnenin dinleyicilerine gelir (Scene::listenCollisions).
    void listenCollision(bool began, std::function<void(Entity)> fn) {
        if (!scene || !fn) return;
        Scene* s = scene;
        const std::uint64_t id = s->listenCollisions(
            entity, began, [this, s, fn = std::move(fn)](entt::entity other) {
                ScriptRegistry::RunningScope running(this);
                fn(Entity{ other, s });
            });
        if (id) m_unsubscribe.push_back([s, id] { s->unlistenCollisions(id); });
    }
    TweenManager::Builder guardedTween(entt::entity target) {
        std::weak_ptr<char> token = m_lifeToken;
        Script* self = this;
        return scene->tweens().on(target).wrapCallbacks(
            [self, token](std::function<void()> cb) -> std::function<void()> {
                return [self, token, cb = std::move(cb)] {
                    if (token.expired()) return;   // script silindi
                    ScriptRegistry::RunningScope running(self);
                    cb();
                };
            });
    }
    std::function<void()> guarded(std::function<void()> fn) {
        return [this, fn = std::move(fn)] {
            ScriptRegistry::RunningScope running(this);
            fn();
        };
    }
    TimerHandle trackTimer(TimerHandle handle) {
        if (handle == kInvalidTimer) return handle;
        if (m_timerHandles.size() >= 32 && scene) {   // bitmişleri ayıkla
            auto& timers = scene->timers();
            m_timerHandles.erase(std::remove_if(m_timerHandles.begin(), m_timerHandles.end(),
                                                [&](TimerHandle h) { return !timers.isActive(h); }),
                                 m_timerHandles.end());
        }
        m_timerHandles.push_back(handle);
        return handle;
    }
    void releaseSubscriptions() {
        for (auto& off : m_unsubscribe) off();
        m_unsubscribe.clear();
        if (scene)
            for (TimerHandle h : m_timerHandles) scene->cancelTimer(h);
        m_timerHandles.clear();
    }
    RigidBodyComponent* bodyOf(entt::entity e) {
        auto* rb = registry ? registry->try_get<RigidBodyComponent>(e) : nullptr;
        if (!rb) return nullptr;
        // Bu karede eklenen gövde henüz kurulmamışsa şimdi kurulur.
        if (!Physics::isValid(*rb) && scene)
            if (PhysicsWorld* physics = scene->getPhysicsWorld()) physics->createPendingBodies();
        return Physics::isValid(*rb) ? rb : nullptr;
    }

    std::vector<std::function<void()>> m_unsubscribe;
    std::vector<TimerHandle> m_timerHandles;
    // Script yaşadıkça geçerli: tween geri çağrıları buna bakar.
    std::shared_ptr<char> m_lifeToken = std::make_shared<char>(0);

    template <typename T> T* uiComponent(const std::string& name) const {
        if (!registry) return nullptr;
        const Entity e = find(name);
        return e ? registry->try_get<T>(e.getHandle()) : nullptr;
    }
    static bool boundsOf(entt::registry& reg, entt::entity e,
                         glm::vec2& outMin, glm::vec2& outMax) {
        const auto* t = reg.try_get<TransformComponent>(e);
        if (!t) return false;
        glm::vec2 size, offset{ 0.f, 0.f };
        if (const auto* bc = reg.try_get<BoxColliderComponent>(e)) {
            size = bc->size;
            offset = bc->offset;
        } else if (const auto* cc = reg.try_get<CircleColliderComponent>(e)) {
            size = glm::vec2(cc->radius * 2.f);
            offset = cc->offset;
        } else if (const auto* kc = reg.try_get<CapsuleColliderComponent>(e)) {
            const float len = std::max(kc->height, kc->radius * 2.f);
            size = kc->horizontal ? glm::vec2(len, kc->radius * 2.f) : glm::vec2(kc->radius * 2.f, len);
            offset = kc->offset;
        } else if (const auto* pc = reg.try_get<PolygonColliderComponent>(e); pc && !pc->points.empty()) {
            glm::vec2 lo = pc->points.front(), hi = lo;
            for (const glm::vec2& p : pc->points) { lo = glm::min(lo, p); hi = glm::max(hi, p); }
            size = hi - lo;
            offset = (lo + hi) * 0.5f;
        } else if (const auto* s = reg.try_get<SpriteComponent>(e)) {
            size = s->size;
        } else {
            return false;
        }
        // Ağaçtaki nesnede ebeveynin konumu ve ölçeği de hesaba katılır.
        const Hierarchy::World w = Hierarchy::world(reg, e);
        const glm::vec2 ws = w.scale();
        const glm::vec2 scale{ std::abs(ws.x), std::abs(ws.y) };
        const glm::vec2 half = size * scale * 0.5f;
        const glm::vec2 c = w.position + offset * scale;
        outMin = c - half;
        outMax = c + half;
        return true;
    }
};
