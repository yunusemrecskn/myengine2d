#include "Scene/RenderChanges.h"
#include "Scene/TweenManager.h"
#include "Core/Random.h"
#include "Core/SafeCall.h"
#include "Scene/Components/Components.h"
#include "Core/Log.h"
#include <algorithm>

namespace {
TweenManager::PropertyGetter s_getProperty = nullptr;
TweenManager::PropertySetter s_setProperty = nullptr;
} // namespace

void TweenManager::setPropertyAccess(PropertyGetter get, PropertySetter set) {
    s_getProperty = get;
    s_setProperty = set;
}

// ═══════════════════════════════════════════════════════════════════════════
//  Builder — akıcı kurulum
// ═══════════════════════════════════════════════════════════════════════════
TweenHandle TweenManager::Builder::build(Target target, const glm::vec4& to,
                                         float duration, bool relative,
                                         bool useAlphaOnly, std::string property) {
    Track t;
    t.property  = std::move(property);
    t.entity    = m_entity;
    t.target    = target;
    t.to        = to;
    t.duration  = duration > 0.f ? duration : 0.0001f;
    t.delay     = m_delay > 0.f ? m_delay : 0.f;
    t.ease      = m_ease;
    t.loopsLeft = m_loops;
    t.pingPong  = m_pingPong;
    t.relative  = relative;
    t.alphaOnly = useAlphaOnly;
    t.onComplete = m_wrap && m_onComplete ? m_wrap(m_onComplete) : m_onComplete;
    return m_owner->addTrack(std::move(t));
}

TweenHandle TweenManager::Builder::moveTo(const glm::vec2& target, float duration) {
    return build(Target::Position, {target.x, target.y, 0.f, 0.f}, duration);
}
TweenHandle TweenManager::Builder::moveBy(const glm::vec2& delta, float duration) {
    return build(Target::Position, {delta.x, delta.y, 0.f, 0.f}, duration,
                 /*relative*/ true);
}
TweenHandle TweenManager::Builder::scaleTo(const glm::vec2& target, float duration) {
    return build(Target::Scale, {target.x, target.y, 0.f, 0.f}, duration);
}
TweenHandle TweenManager::Builder::rotateTo(float degrees, float duration) {
    return build(Target::RotationZ, {degrees, 0.f, 0.f, 0.f}, duration);
}
TweenHandle TweenManager::Builder::colorTo(const glm::vec4& color, float duration) {
    return build(Target::SpriteColor, color, duration);
}
TweenHandle TweenManager::Builder::fadeTo(float alpha, float duration) {
    return build(Target::SpriteColor, {0.f, 0.f, 0.f, alpha}, duration,
                 /*relative*/ false, /*useAlphaOnly*/ true);
}
TweenHandle TweenManager::Builder::shake(float strength, float duration) {
    return build(Target::Shake, {strength, 0.f, 0.f, 0.f}, duration);
}
TweenHandle TweenManager::Builder::propertyTo(const std::string& property, float value, float duration) {
    return build(Target::Property, { value, 0.f, 0.f, 0.f }, duration, false, false, property);
}
TweenHandle TweenManager::Builder::propertyTo(const std::string& property, const glm::vec2& value,
                                              float duration) {
    return build(Target::Property, { value.x, value.y, 0.f, 0.f }, duration, false, false, property);
}
TweenHandle TweenManager::Builder::propertyTo(const std::string& property, const glm::vec3& color,
                                              float duration) {
    return build(Target::Property, { color, 1.f }, duration, false, false, property);
}
TweenHandle TweenManager::Builder::propertyTo(const std::string& property, const glm::vec4& value,
                                              float duration) {
    return build(Target::Property, value, duration, false, false, property);
}

// ═══════════════════════════════════════════════════════════════════════════
//  Yönetim
// ═══════════════════════════════════════════════════════════════════════════
TweenHandle TweenManager::addTrack(Track track) {
    track.handle = ++m_nextHandle;
    m_tracks.push_back(std::move(track));
    return m_nextHandle;
}

void TweenManager::cancel(TweenHandle handle) {
    if (handle == kInvalidTween) return;
    for (Track& t : m_tracks)
        if (t.handle == handle) { t.alive = false; return; }
}

void TweenManager::cancelAllOn(entt::entity entity) {
    for (Track& t : m_tracks)
        if (t.entity == entity) t.alive = false;
}

void TweenManager::clear() { m_tracks.clear(); }

bool TweenManager::isActive(TweenHandle handle) const {
    if (handle == kInvalidTween) return false;
    for (const Track& t : m_tracks)
        if (t.handle == handle) return t.alive;
    return false;
}

size_t TweenManager::activeCount() const {
    size_t n = 0;
    for (const Track& t : m_tracks) if (t.alive) ++n;
    return n;
}

// Başlangıç değerini tween GERÇEKTEN başlarken yakalıyoruz (gecikme sonrası).
// Böylece bekleme süresince entity başka bir sebeple hareket ederse tween
// oradan devam eder, eski bir konuma zıplamaz.
void TweenManager::captureFrom(Track& track, entt::registry& registry) {
    switch (track.target) {
    case Target::Position:
    case Target::Shake: {
        if (auto* tr = registry.try_get<TransformComponent>(track.entity))
            track.from = {tr->position.x, tr->position.y, tr->position.z, 0.f};
        break;
    }
    case Target::Scale: {
        if (auto* tr = registry.try_get<TransformComponent>(track.entity))
            track.from = {tr->scale.x, tr->scale.y, tr->scale.z, 0.f};
        break;
    }
    case Target::RotationZ: {
        if (auto* tr = registry.try_get<TransformComponent>(track.entity))
            track.from = {tr->rotation.z, 0.f, 0.f, 0.f};
        break;
    }
    case Target::SpriteColor: {
        if (auto* sp = registry.try_get<SpriteComponent>(track.entity))
            track.from = sp->color;
        break;
    }
    case Target::Property:
        if (!s_getProperty || !s_getProperty(registry, track.entity, track.property, track.from)) {
            LOG_WARN("Tween: nesnede '" << track.property << "' özelliği yok");
            track.alive = false;
        }
        break;
    }

    if (track.relative) track.to = track.from + track.to;
    // fadeTo yalnız alfayı değiştirir; rgb başlangıç renginde kalmalı.
    if (track.alphaOnly) {
        track.to.x = track.from.x;
        track.to.y = track.from.y;
        track.to.z = track.from.z;
    }
    track.started = true;
}

void TweenManager::applyValue(const Track& track, entt::registry& registry, float t) {
    const float k = Tween::apply(track.ease, t);
    RenderChanges::mark(registry,track.entity);

    switch (track.target) {
    case Target::Position: {
        if (auto* tr = registry.try_get<TransformComponent>(track.entity)) {
            tr->position.x = Tween::lerp(track.from.x, track.to.x, k);
            tr->position.y = Tween::lerp(track.from.y, track.to.y, k);
        }
        break;
    }
    case Target::Scale: {
        if (auto* tr = registry.try_get<TransformComponent>(track.entity)) {
            tr->scale.x = Tween::lerp(track.from.x, track.to.x, k);
            tr->scale.y = Tween::lerp(track.from.y, track.to.y, k);
        }
        break;
    }
    case Target::RotationZ: {
        if (auto* tr = registry.try_get<TransformComponent>(track.entity))
            tr->rotation.z = Tween::lerp(track.from.x, track.to.x, k);
        break;
    }
    case Target::SpriteColor: {
        if (auto* sp = registry.try_get<SpriteComponent>(track.entity))
            sp->color = Tween::lerp(track.from, track.to, k);
        break;
    }
    case Target::Property:
        if (s_setProperty) s_setProperty(registry, track.entity, track.property, Tween::lerp(track.from, track.to, k));
        break;
    case Target::Shake: {
        if (auto* tr = registry.try_get<TransformComponent>(track.entity)) {
            // Genlik süre boyunca sönümlenir; bitişte tam olarak 0 olur.
            const float amplitude = track.to.x * (1.f - t);
            const glm::vec2 offset = Random::insideCircle(amplitude);
            tr->position.x = track.from.x + offset.x;
            tr->position.y = track.from.y + offset.y;
        }
        break;
    }
    }
}

// Sarsıntı bittiğinde entity TAM OLARAK eski konumuna dönmeli; aksi halde
// arka arkaya sarsıntılar nesneyi yavaşça kaydırır.
void TweenManager::restoreShake(const Track& track, entt::registry& registry) {
    if (track.target != Target::Shake) return;
    RenderChanges::mark(registry,track.entity,RenderDirty::Transform);
    if (auto* tr = registry.try_get<TransformComponent>(track.entity)) {
        tr->position.x = track.from.x;
        tr->position.y = track.from.y;
    }
}

void TweenManager::update(float dt, entt::registry& registry) {
    if (m_tracks.empty()) return;

    // Geri çağrılar yeni tween ekleyebilir; dizinin yeniden tahsisi
    // referansları bozmasın diye indeksle ve boyutu başta sabitleyerek dön.
    // Geri çağrı clear() ile listeyi boşaltabilir: boyut her turda da denetlenir.
    const size_t count = m_tracks.size();
    for (size_t i = 0; i < count && i < m_tracks.size(); ++i) {
        Track& track = m_tracks[i];
        if (!track.alive) continue;

        // Hedef entity yok edildiyse tween'in yapacak bir şeyi kalmaz.
        if (!registry.valid(track.entity)) { track.alive = false; continue; }
        // Hedef kapalı ya da donuksa (duraklatma) tween bekler (C1.1).
        if (registry.any_of<DisabledTag, FrozenTag>(track.entity)) continue;

        // Bu tween'in bu karedeki ilerlemesi (ortak dt'ye dokunulmaz: gecikmesi
        // biten tween sonraki tween'lerin süresini değiştirmemeli).
        float step = dt;
        if (track.delay > 0.f) {
            track.delay -= dt;
            if (track.delay > 0.f) continue;
            step = -track.delay;    // gecikmeden artan süreyi tween'e aktar
            track.delay = 0.f;
        }
        if (!track.started) {
            captureFrom(track, registry);
            if (!track.alive) continue;   // özellik yok
        }

        track.elapsed += step;
        float t = Tween::clamp01(track.elapsed / track.duration);
        applyValue(track, registry, track.reversed ? 1.f - t : t);

        if (t < 1.f) continue;

        // ── Tur bitti ────────────────────────────────────────────────────
        const bool repeat = track.loopsLeft != 0;
        if (repeat) {
            if (track.loopsLeft > 0) --track.loopsLeft;
            track.elapsed = 0.f;
            if (track.pingPong) track.reversed = !track.reversed;
            continue;
        }

        restoreShake(track, registry);
        track.alive = false;
        if (track.onComplete) {
            std::function<void()> cb = track.onComplete;
            safeCall("Tween onComplete", cb);
        }
    }

    m_tracks.erase(std::remove_if(m_tracks.begin(), m_tracks.end(),
                                  [](const Track& t) { return !t.alive; }),
                   m_tracks.end());
}
