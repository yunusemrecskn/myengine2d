#include "Systems/ParticleSystem.h"
#include "Systems/GPUParticles.h"
#include "Scene/Scene.h"
#include "Scene/Hierarchy.h"
#include "Scene/SceneSerializer.h"
#include "Assets/AssetManager.h"
#include "Core/Log.h"
#include "Scene/Components/Components.h"
#include "Renderer/Renderer2D.h"
#include <cmath>
#include <random>
#include <vector>
#include <algorithm>
#include <array>
#include <memory>

// ── Hafif rastgele üreteç (tek örnek, deterministik tohum gereksiz) ────────
namespace {
    std::mt19937& rng() {
        static std::mt19937 gen{ std::random_device{}() };
        return gen;
    }
    float frand(float a, float b) {
        if (b < a) std::swap(a, b);
        std::uniform_real_distribution<float> d(a, b);
        return d(rng());
    }

    // Tek parçacık doğur — emitter parametre aralıklarından örnekle.
    void spawnOne(ParticleEmitterComponent& em, const glm::vec2& origin) {
        const size_t desiredCapacity = static_cast<size_t>(std::max(0, em.maxParticles));
        if (em.pool.empty() && em.pool.capacity() < desiredCapacity)
            em.pool.reserve(desiredCapacity);
        ParticleEmitterComponent::Particle p;
        float ang = frand(0.f, 6.2831853f);
        float rad = frand(0.f, em.spawnRadius);
        p.pos = origin + glm::vec2{ std::cos(ang) * rad, std::sin(ang) * rad };
        p.vel = { frand(em.velMin.x, em.velMax.x),
                  frand(em.velMin.y, em.velMax.y) };
        p.maxLife = std::max(0.05f, frand(em.lifeMin, em.lifeMax));
        p.life = p.maxLife;
        em.pool.push_back(p);
        em.hasEmitted = true;
    }
}

// ════════════════════════════════════════════════════════════════════════════
SystemPipeline::Work ParticleSystem::prepare(Scene& scene, float dt, bool onlyPreview) {
    GPUParticles::update(scene, dt, onlyPreview);   // GPU yayıcılarının saati
    auto& reg = scene.getRegistry();
    struct Item { entt::entity entity; ParticleEmitterComponent* emitter; };
    auto items=std::make_shared<std::vector<Item>>();
    std::size_t particles=0;

    auto view = reg.view<ParticleEmitterComponent, TransformComponent>();
    for (auto e : view) {
        auto& em = view.get<ParticleEmitterComponent>(e);
        if (onlyPreview && !em.preview) continue;
        if (!onlyPreview && reg.any_of<DisabledTag, FrozenTag>(e)) continue;   // kapalı/donuk: parçacıklar bekler

        const auto& t = view.get<TransformComponent>(e);
        // Parçacıklar dünya uzayında doğar: ağaçtaki yayıcı (ör. geminin
        // egzozu) ebeveyniyle birlikte hareket eder.
        const glm::vec2 origin = Hierarchy::hasParent(reg, e)
            ? Hierarchy::world(reg, e).position : glm::vec2{ t.position.x, t.position.y };

        // ── Yayma ────────────────────────────────────────────────────────
        if (em.emitting && em.emissionRate > 0.f) {
            em.emitAccum += em.emissionRate * dt;
            // Tam kısım int'e çevrilmeden önce havuz boyuyla sınırlanır: dev
            // (ya da NaN) yayma hızı tanımsız davranıştı (fuzz). Sığmayanlar
            // eskisi gibi atılır.
            float whole = std::floor(em.emitAccum);
            if (!(whole >= 0.f)) { whole = 0.f; em.emitAccum = 0.f; }
            em.emitAccum -= whole;
            const int burst = whole < static_cast<float>(em.maxParticles) ? static_cast<int>(whole) : em.maxParticles;
            for (int i = 0; i < burst && (int)em.pool.size() < em.maxParticles; i++)
                spawnOne(em, origin);
        }

        items->push_back({e,&em});
        particles+=em.pool.size();
    }
    SystemPipeline::Work work;
    work.items=items->size();
    work.minGrain=particles>=4096 ? 1 : std::max<std::size_t>(1,items->size());
    work.execute=[items,dt](std::size_t begin,std::size_t end) {
        for (auto index=begin;index<end;++index) {
            auto& em=*(*items)[index].emitter;
            // ── Entegrasyon + ölüm: yaşayanlar yerinde sıkıştırılır (tek geçiş).
            //    Doğum sırası korunur: yeni parçacık üstte kalır; ölen parçacığın
            //    yerine sondakini koymak yarı saydam parçacıkların çizim sırasını
            //    her karede karıştırıp titretirdi.
            size_t alive = 0;
            for (size_t i = 0; i < em.pool.size(); ++i) {
                auto p = em.pool[i];
                p.life -= dt;
                if (p.life <= 0.f) continue;
                p.vel.y += em.gravity * dt;
                p.pos += p.vel * dt;
                em.pool[alive++] = p;
            }
            em.pool.resize(alive);

        }
    };
    work.complete=[items,&scene,onlyPreview] {
        if (onlyPreview) return;
        std::vector<entt::entity> toDestroy;
        for (const auto& item : *items) {
            const auto& reg=scene.getRegistry();
            if (!reg.valid(item.entity)) continue;
            const auto* em=reg.try_get<ParticleEmitterComponent>(item.entity);
            if (em && em->autoDestroy && em->hasEmitted && !em->emitting && em->pool.empty())
                toDestroy.push_back(item.entity);
        }
        // Gather first: destruction can run callbacks and invalidate pointers.
        for (auto e : toDestroy)
            if (scene.getRegistry().valid(e)) scene.destroyEntity(Entity(e,&scene));
    };
    return work;
}

void ParticleSystem::update(Scene& scene,float dt,bool onlyPreview) {
    auto work=prepare(scene,dt,onlyPreview);
    work.execute(0,work.items);
    work.complete();
}

// ════════════════════════════════════════════════════════════════════════════
void ParticleSystem::renderLayer(entt::registry& reg, int layer) {
    // SceneRenderer katmanları 0..15 sırasıyla çağırır. Emitter view'ını her
    // katmanda baştan taramak yerine bu render dizisi için bir kez bucket'la.
    struct LayerCache {
        entt::registry* registry = nullptr;
        int expectedLayer = 0;
        std::array<std::vector<entt::entity>, 16> buckets;
    };
    static thread_local LayerCache cache;

    if (layer == 0 || cache.registry != &reg || layer != cache.expectedLayer) {
        cache.registry = &reg;
        for (auto& bucket : cache.buckets) bucket.clear();
        auto view = reg.view<ParticleEmitterComponent>();
        for (auto e : view) {
            const auto& em = view.get<ParticleEmitterComponent>(e);
            if (em.layer >= 0 && em.layer < static_cast<int>(cache.buckets.size()) &&
                !em.pool.empty() && !reg.all_of<HiddenTag>(e))
                cache.buckets[static_cast<size_t>(em.layer)].push_back(e);
        }
    }
    cache.expectedLayer = (layer + 1) % static_cast<int>(cache.buckets.size());

    if (layer < 0 || layer >= static_cast<int>(cache.buckets.size())) return;
    for (auto e : cache.buckets[static_cast<size_t>(layer)]) {
        auto& em = reg.get<ParticleEmitterComponent>(e);

        unsigned int tex = em.textureID ? em.textureID
                                        : Renderer2D::getWhiteTextureID();
        Renderer2D::setBlendMode(em.blend);
        Renderer2D::setSampler(0);
        Renderer2D::setNormalMap(0);
        Renderer2D::setUnshaded(em.unshaded);
        for (const auto& p : em.pool) {
            float t = 1.f - (p.life / p.maxLife);          // 0=doğum, 1=ölüm
            float s = em.sizeStart + (em.sizeEnd - em.sizeStart) * t;
            if (s <= 0.01f) continue;
            if (!Renderer2D::isQuadVisible(p.pos, {s, s})) continue;
            glm::vec4 c = em.colorStart + (em.colorEnd - em.colorStart) * t;
            Renderer2D::drawSpriteFast({ p.pos.x, p.pos.y, 0.f }, { s, s }, tex, c);
        }
    }
}

// ════════════════════════════════════════════════════════════════════════════
void ParticleSystem::burstInto(ParticleEmitterComponent& em,
                               const glm::vec2& origin, int count) {
    for (int i = 0; i < count && (int)em.pool.size() < em.maxParticles; i++)
        spawnOne(em, origin);
}

entt::entity ParticleSystem::spawnBurst(Scene& scene, const glm::vec2& pos,
                                        int count,
                                        const glm::vec4& colorStart,
                                        const glm::vec4& colorEnd,
                                        float speed, float life, float size) {
    BurstStyle style;
    style.speed = speed;
    style.life = life;
    style.size = size;
    return spawnBurst(scene, pos, count, colorStart, colorEnd, style);
}

entt::entity ParticleSystem::spawnBurst(Scene& scene, const glm::vec2& pos, int count,
                                        const glm::vec4& colorStart, const glm::vec4& colorEnd,
                                        const BurstStyle& style) {
    Entity e = scene.createEntity("FX_Burst");
    auto& t = e.getComponent<TransformComponent>();
    t.position = { pos.x, pos.y, 0.f };

    auto& em = e.addComponent<ParticleEmitterComponent>();
    em.emitting     = false;            // yalnız burst — sürekli yaymaz
    em.autoDestroy  = true;             // havuz boşalınca entity silinir
    em.preview      = false;            // editör önizlemesine karışmaz
    em.maxParticles = std::max(count, 8);
    em.colorStart = colorStart;
    em.colorEnd   = colorEnd;
    em.sizeStart  = style.size;
    em.sizeEnd    = style.sizeEnd;
    em.lifeMin = style.life * 0.6f;
    em.lifeMax = style.life;
    if (style.radial) {
        em.velMin = { -style.speed, -style.speed };   // her yöne
        em.velMax = {  style.speed,  style.speed };
    } else {
        em.velMin = { -style.speed,  style.speed * 0.15f };   // yukarı doğru fıskiye
        em.velMax = {  style.speed,  style.speed };
    }
    em.gravity = style.gravity;
    em.spawnRadius = 3.f;
    em.layer = style.layer;
    em.blend = style.blend;
    em.unshaded = style.unshaded;
    if (!style.texture.empty()) {
        em.texturePath = style.texture;
        em.textureID = AssetManager::loadTexture(style.texture);
    }

    burstInto(em, pos, count);
    return e.getHandle();
}

entt::entity ParticleSystem::spawnBurstPrefab(Scene& scene, const std::string& prefab,
                                              const glm::vec2& pos, int count) {
    const entt::entity e = SceneSerializer::instantiatePrefab(scene, prefab, /*announce=*/false);
    if (e == entt::null) return entt::null;
    auto& reg = scene.getRegistry();
    auto* em = reg.try_get<ParticleEmitterComponent>(e);
    if (!em) {
        LOG_WARN("spawnBurstPrefab: prefab'ın kökünde Parçacık Yayıcı yok: " << prefab);
        scene.destroyEntity(Entity{ e, &scene });
        return entt::null;
    }
    Hierarchy::setWorldPosition(reg, e, pos);
    em->emitting = false;
    em->autoDestroy = true;
    em->preview = false;
    burstInto(*em, pos, count < 0 ? em->maxParticles : count);
    return e;
}

// ════════════════════════════════════════════════════════════════════════════
int ParticleSystem::aliveCount(entt::registry& reg) {
    int n = 0;
    reg.view<ParticleEmitterComponent>().each(
        [&n](const ParticleEmitterComponent& em) { n += (int)em.pool.size(); });
    return n;
}
