#pragma once
#include "Core/Tween.h"
#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  TweenManager — Entity özelliklerini zaman içinde animasyonlar
//
//  Godot'un `create_tween().tween_property(...)` akışının karşılığı. Bir
//  değeri elle her karede ilerletmek yerine ne olacağını tek satırda söylersin:
//
//      scene.tween(coin).ease(Tween::Ease::OutBack).moveBy({0, 40}, 0.35f);
//      scene.tween(kapi).delay(0.2f).onComplete([&]{ ac(); }).fadeTo(0.f, 0.5f);
//      scene.tween(oyuncu).shake(6.f, 0.25f);      // hasar geri bildirimi
//      scene.tween(fener).propertyTo("light.energy", 0.f, 1.f);   // herhangi bir özellik
//
//  Tween'ler sahneye aittir: oyun duraklayınca donar, sahne değişince silinir,
//  hedef entity yok edilirse kendiliğinden iptal olur.
// ══════════════════════════════════════════════════════════════════════════════

using TweenHandle = std::uint32_t;
inline constexpr TweenHandle kInvalidTween = 0;

class TweenManager {
public:
    // Hangi özelliğin animasyonlanacağı.
    enum class Target {
        Position,      // TransformComponent::position (x,y)
        Scale,         // TransformComponent::scale (x,y)
        RotationZ,     // TransformComponent::rotation.z (derece)
        SpriteColor,   // SpriteComponent::color (rgba)
        Shake,         // pozisyona geçici sarsıntı, bitince eski yerine döner
        Property,      // adıyla bir özellik (AnimationPlayer izleriyle aynı adlar)
    };

    // Adıyla özellik okuma/yazma: alt katman özellikleri bilmez, Runtime kurar
    // (Animation::getProperty/setProperty). Değer vec4'tedir: sayı x, vec2 xy, renk xyzw.
    using PropertyGetter = bool (*)(const entt::registry&, entt::entity, const std::string&, glm::vec4&);
    using PropertySetter = bool (*)(entt::registry&, entt::entity, const std::string&, const glm::vec4&);
    static void setPropertyAccess(PropertyGetter get, PropertySetter set);

    // Akıcı kurulum: scene.tween(e).ease(...).delay(...).moveTo(...)
    class Builder {
    public:
        Builder(TweenManager* owner, entt::entity entity)
            : m_owner(owner), m_entity(entity) {}

        Builder& ease(Tween::Ease e)        { m_ease = e;  return *this; }
        Builder& delay(float seconds)       { m_delay = seconds; return *this; }
        // times: tekrar sayısı, -1 = sonsuz.
        Builder& loop(int times = -1)       { m_loops = times; return *this; }
        // Her tekrarda ileri-geri oynatır (nefes alma, yüzme efektleri).
        Builder& pingPong(bool on = true)   { m_pingPong = on; return *this; }
        Builder& onComplete(std::function<void()> cb) {
            m_onComplete = std::move(cb); return *this;
        }
        // Geri çağrıyı saran işlev (Script kullanır: script silinince
        // onComplete ölü nesneye dokunmasın diye bir yaşam denetimi ekler).
        using CallbackWrap = std::function<std::function<void()>(std::function<void()>)>;
        Builder& wrapCallbacks(CallbackWrap wrap) { m_wrap = std::move(wrap); return *this; }

        // ── Bitirici komutlar: tween'i oluşturur ve handle döndürür ──────
        TweenHandle moveTo(const glm::vec2& target, float duration);
        TweenHandle moveBy(const glm::vec2& delta, float duration);
        TweenHandle scaleTo(const glm::vec2& target, float duration);
        TweenHandle rotateTo(float degrees, float duration);
        TweenHandle colorTo(const glm::vec4& color, float duration);
        TweenHandle fadeTo(float alpha, float duration);
        // Sarsıntı: `strength` piksel genlik, süre sonunda tam olarak eski
        // konuma döner (kalıcı kayma bırakmaz).
        TweenHandle shake(float strength, float duration);
        // Herhangi bir canlandırılabilir özellik; adlar AnimationPlayer'ın "İz
        // ekle" listesindekilerle aynıdır: "light.energy", "light.color",
        // "ui.color", "ui.position", "camera.zoom", "audio.volume",
        // "shader:parlaklik"... Nesnede özellik yoksa tween hiçbir şey yapmadan biter.
        TweenHandle propertyTo(const std::string& property, float value, float duration);
        TweenHandle propertyTo(const std::string& property, const glm::vec2& value, float duration);
        TweenHandle propertyTo(const std::string& property, const glm::vec3& color, float duration);
        TweenHandle propertyTo(const std::string& property, const glm::vec4& value, float duration);

    private:
        TweenHandle build(Target target, const glm::vec4& to, float duration,
                          bool relative = false, bool useAlphaOnly = false,
                          std::string property = {});

        TweenManager* m_owner;
        entt::entity  m_entity;
        Tween::Ease   m_ease = Tween::Ease::OutCubic;
        float m_delay = 0.f;
        int   m_loops = 0;
        bool  m_pingPong = false;
        std::function<void()> m_onComplete;
        CallbackWrap m_wrap;
    };

    Builder on(entt::entity entity) { return Builder(this, entity); }

    void cancel(TweenHandle handle);
    void cancelAllOn(entt::entity entity);
    void clear();
    bool isActive(TweenHandle handle) const;
    size_t activeCount() const;

    // Scene::onUpdate her karede çağırır.
    void update(float dt, entt::registry& registry);

private:
    struct Track {
        TweenHandle  handle = kInvalidTween;
        entt::entity entity = entt::null;
        Target target = Target::Position;
        glm::vec4 from{0.f}, to{0.f};
        float duration = 1.f;
        float elapsed  = 0.f;
        float delay    = 0.f;
        Tween::Ease ease = Tween::Ease::OutCubic;
        int   loopsLeft = 0;
        bool  pingPong  = false;
        bool  reversed  = false;
        bool  relative  = false;   // to = başlangıca göre delta
        bool  alphaOnly = false;   // yalnız rengin alfa bileşenini oynat
        bool  started   = false;   // gecikme bitti, `from` yakalandı
        bool  alive     = true;
        std::string property;      // Target::Property
        std::function<void()> onComplete;
    };

    void captureFrom(Track& track, entt::registry& registry);
    void applyValue(const Track& track, entt::registry& registry, float t);
    void restoreShake(const Track& track, entt::registry& registry);

    friend class Builder;
    TweenHandle addTrack(Track track);

    std::vector<Track> m_tracks;
    TweenHandle m_nextHandle = kInvalidTween;
};
