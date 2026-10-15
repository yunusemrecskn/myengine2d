#include "Systems/AnimationSystem.h"
#include "ECS/Components.h"
#include "Scene/Scene.h"
#include "Scene/Hierarchy.h"
#include "Audio/AudioEngine.h"
#include "Core/Tween.h"
#include <algorithm>
#include <cmath>

namespace Animation {
namespace {

using VT = ValueType;

constexpr const char* kShaderPrefix = "shader:";

bool isShader(const std::string& id) { return id.rfind(kShaderPrefix, 0) == 0; }

const std::string& tagOf(const entt::registry& reg, entt::entity e) {
    static const std::string empty;
    const auto* t = reg.try_get<TagComponent>(e);
    return t ? t->name : empty;
}

}  // namespace

// ══════════════════════════════════════════════════════════════════════════════
//  Özellikler
// ══════════════════════════════════════════════════════════════════════════════
const std::vector<PropertyInfo>& properties() {
    static const std::vector<PropertyInfo> list = {
        { "position",       "Konum",            "Dönüşüm",   VT::Vec2 },
        { "rotation",       "Açı",              "Dönüşüm",   VT::Float },
        { "scale",          "Ölçek",            "Dönüşüm",   VT::Vec2 },
        { "sprite.color",   "Sprite rengi",     "Sprite",    VT::Color },
        { "sprite.frame",   "Sprite karesi",    "Sprite",    VT::Int },
        { "sprite.flipX",   "Yatay çevir",      "Sprite",    VT::Bool },
        { "sprite.flipY",   "Dikey çevir",      "Sprite",    VT::Bool },
        { "text.color",     "Metin rengi",      "Metin",     VT::Color },
        { "text.scale",     "Metin ölçeği",     "Metin",     VT::Float },
        { "light.color",    "Işık rengi",       "Işık",      VT::Color },
        { "light.energy",   "Işık gücü",        "Işık",      VT::Float },
        { "light.radius",   "Işık yarıçapı",    "Işık",      VT::Float },
        { "light.enabled",  "Işık açık",        "Işık",      VT::Bool },
        { "polygon.color",  "Çokgen rengi",     "Şekil",     VT::Color },
        { "line.color",     "Çizgi rengi",      "Şekil",     VT::Color },
        { "line.width",     "Çizgi kalınlığı",  "Şekil",     VT::Float },
        { "ui.position",    "Arayüz konumu",    "Arayüz",    VT::Vec2 },
        { "ui.size",        "Arayüz boyutu",    "Arayüz",    VT::Vec2 },
        { "ui.visible",     "Arayüz görünür",   "Arayüz",    VT::Bool },
        { "ui.color",       "Arayüz rengi",     "Arayüz",    VT::Color },
        { "ui.value",       "Arayüz değeri",    "Arayüz",    VT::Float },
        { "audio.volume",   "Ses düzeyi",       "Ses",       VT::Float },
        { "camera.zoom",    "Kamera yakınlığı", "Kamera",    VT::Float },
    };
    return list;
}

bool propertyType(const std::string& id, ValueType& out) {
    if (isShader(id)) { out = VT::Color; return true; }
    for (const PropertyInfo& p : properties())
        if (id == p.id) { out = p.type; return true; }
    return false;
}

std::string propertyLabel(const std::string& id) {
    if (isShader(id)) return "Shader: " + id.substr(std::char_traits<char>::length(kShaderPrefix));
    for (const PropertyInfo& p : properties())
        if (id == p.id) return p.label;
    return id;
}

bool hasProperty(const entt::registry& reg, entt::entity e, const std::string& id) {
    glm::vec4 unused;
    return getProperty(reg, e, id, unused);
}

bool getProperty(const entt::registry& reg, entt::entity e, const std::string& id, glm::vec4& out) {
    if (!reg.valid(e)) return false;
    out = glm::vec4(0.f);
    if (id == "position" || id == "rotation" || id == "scale") {
        const auto* t = reg.try_get<TransformComponent>(e);
        if (!t || reg.all_of<UIRectComponent>(e)) return false;   // arayüzün yeri UIRect'te
        if (id == "position") out = { t->position.x, t->position.y, 0.f, 0.f };
        else if (id == "rotation") out.x = t->rotation.z;
        else out = { t->scale.x, t->scale.y, 0.f, 0.f };
        return true;
    }
    if (id.rfind("sprite.", 0) == 0) {
        const auto* s = reg.try_get<SpriteComponent>(e);
        if (!s) return false;
        if (id == "sprite.color") { out = s->color; return true; }
        if (id == "sprite.flipX") { out.x = s->flipX ? 1.f : 0.f; return true; }
        if (id == "sprite.flipY") { out.x = s->flipY ? 1.f : 0.f; return true; }
        if (id == "sprite.frame") {
            const auto* a = reg.try_get<SpriteAnimationComponent>(e);
            if (!a) return false;
            out.x = static_cast<float>(a->currentFrame);
            return true;
        }
        return false;
    }
    if (id.rfind("text.", 0) == 0) {
        const auto* t = reg.try_get<TextComponent>(e);
        if (!t) return false;
        if (id == "text.color") { out = t->color; return true; }
        if (id == "text.scale") { out.x = t->scale; return true; }
        return false;
    }
    if (id.rfind("light.", 0) == 0) {
        const auto* l = reg.try_get<Light2DComponent>(e);
        if (!l) return false;
        if (id == "light.color") { out = glm::vec4(l->color, 1.f); return true; }
        if (id == "light.energy") { out.x = l->energy; return true; }
        if (id == "light.radius") { out.x = l->radius; return true; }
        if (id == "light.enabled") { out.x = l->enabled ? 1.f : 0.f; return true; }
        return false;
    }
    if (id == "polygon.color") {
        const auto* p = reg.try_get<Polygon2DComponent>(e);
        if (!p) return false;
        out = p->color;
        return true;
    }
    if (id == "line.color" || id == "line.width") {
        const auto* l = reg.try_get<Line2DComponent>(e);
        if (!l) return false;
        if (id == "line.color") out = l->color; else out.x = l->width;
        return true;
    }
    if (id.rfind("ui.", 0) == 0) {
        const auto* r = reg.try_get<UIRectComponent>(e);
        if (!r) return false;
        if (id == "ui.position") { out = { r->offsetMin.x, r->offsetMin.y, 0.f, 0.f }; return true; }
        if (id == "ui.size") {
            const glm::vec2 size = r->offsetMax - r->offsetMin;
            out = { size.x, size.y, 0.f, 0.f };
            return true;
        }
        if (id == "ui.visible") { out.x = r->visible ? 1.f : 0.f; return true; }
        if (id == "ui.color") {
            if (const auto* im = reg.try_get<UIImageComponent>(e)) { out = im->color; return true; }
            if (const auto* l = reg.try_get<UILabelComponent>(e)) { out = l->color; return true; }
            if (const auto* p = reg.try_get<UIPanelComponent>(e)) { out = p->style.color; return true; }
            if (const auto* b = reg.try_get<UIButtonComponent>(e)) { out = b->textColor; return true; }
            return false;
        }
        if (id == "ui.value") {
            if (const auto* pb = reg.try_get<UIProgressBarComponent>(e)) { out.x = pb->value; return true; }
            if (const auto* sl = reg.try_get<UISliderComponent>(e)) { out.x = sl->value; return true; }
            return false;
        }
        return false;
    }
    if (id == "audio.volume") {
        const auto* a = reg.try_get<AudioSourceComponent>(e);
        if (!a) return false;
        out.x = a->volume;
        return true;
    }
    if (id == "camera.zoom") {
        const auto* c = reg.try_get<CameraComponent>(e);
        if (!c) return false;
        out.x = c->zoom;
        return true;
    }
    if (isShader(id)) {
        const auto* m = reg.try_get<ShaderMaterialComponent>(e);
        if (!m) return false;
        const auto it = m->params.find(id.substr(std::char_traits<char>::length(kShaderPrefix)));
        out = it != m->params.end() ? it->second : glm::vec4(0.f);
        return true;
    }
    return false;
}

bool setProperty(entt::registry& reg, entt::entity e, const std::string& id, const glm::vec4& v) {
    if (!reg.valid(e)) return false;
    const bool on = v.x > 0.5f;
    if (id == "position" || id == "rotation" || id == "scale") {
        auto* t = reg.try_get<TransformComponent>(e);
        if (!t || reg.all_of<UIRectComponent>(e)) return false;
        if (id == "position") { t->position.x = v.x; t->position.y = v.y; }
        else if (id == "rotation") t->rotation.z = v.x;
        else { t->scale.x = v.x; t->scale.y = v.y; }
        return true;
    }
    if (id.rfind("sprite.", 0) == 0) {
        auto* s = reg.try_get<SpriteComponent>(e);
        if (!s) return false;
        if (id == "sprite.color") s->color = v;
        else if (id == "sprite.flipX") s->flipX = on;
        else if (id == "sprite.flipY") s->flipY = on;
        else if (id == "sprite.frame") {
            auto* a = reg.try_get<SpriteAnimationComponent>(e);
            if (!a) return false;
            a->currentFrame = std::clamp(static_cast<int>(v.x), 0, std::max(0, a->frameCount - 1));
            // UV hemen güncellensin (sprite animasyon adımı bu karede geçti).
            if (a->columns > 0 && a->rows > 0) {
                const int col = a->currentFrame % a->columns, row = a->currentFrame / a->columns;
                s->uvOffset = { col / static_cast<float>(a->columns), row / static_cast<float>(a->rows) };
                s->uvSize = { 1.f / a->columns, 1.f / a->rows };
            }
        } else return false;
        return true;
    }
    if (id.rfind("text.", 0) == 0) {
        auto* t = reg.try_get<TextComponent>(e);
        if (!t) return false;
        if (id == "text.color") t->color = v;
        else if (id == "text.scale") t->scale = v.x;
        else return false;
        return true;
    }
    if (id.rfind("light.", 0) == 0) {
        auto* l = reg.try_get<Light2DComponent>(e);
        if (!l) return false;
        if (id == "light.color") l->color = glm::vec3(v);
        else if (id == "light.energy") l->energy = std::max(0.f, v.x);
        else if (id == "light.radius") l->radius = std::max(0.f, v.x);
        else if (id == "light.enabled") l->enabled = on;
        else return false;
        return true;
    }
    if (id == "polygon.color") {
        auto* p = reg.try_get<Polygon2DComponent>(e);
        if (!p) return false;
        p->color = v;
        return true;
    }
    if (id == "line.color" || id == "line.width") {
        auto* l = reg.try_get<Line2DComponent>(e);
        if (!l) return false;
        if (id == "line.color") l->color = v; else l->width = std::max(0.f, v.x);
        return true;
    }
    if (id.rfind("ui.", 0) == 0) {
        auto* r = reg.try_get<UIRectComponent>(e);
        if (!r) return false;
        if (id == "ui.position") {
            const glm::vec2 d = glm::vec2(v) - r->offsetMin;
            r->offsetMin += d;
            r->offsetMax += d;
        } else if (id == "ui.size") {
            r->offsetMax = r->offsetMin + glm::max(glm::vec2(v), glm::vec2(0.f));
        } else if (id == "ui.visible") {
            r->visible = on;
        } else if (id == "ui.color") {
            if (auto* im = reg.try_get<UIImageComponent>(e)) im->color = v;
            else if (auto* l = reg.try_get<UILabelComponent>(e)) l->color = v;
            else if (auto* p = reg.try_get<UIPanelComponent>(e)) p->style.color = v;
            else if (auto* b = reg.try_get<UIButtonComponent>(e)) b->textColor = v;
            else return false;
        } else if (id == "ui.value") {
            if (auto* pb = reg.try_get<UIProgressBarComponent>(e)) pb->value = v.x;
            else if (auto* sl = reg.try_get<UISliderComponent>(e)) sl->value = v.x;
            else return false;
        } else {
            return false;
        }
        return true;
    }
    if (id == "audio.volume") {
        auto* a = reg.try_get<AudioSourceComponent>(e);
        if (!a) return false;
        a->volume = std::max(0.f, v.x);
        return true;
    }
    if (id == "camera.zoom") {
        auto* c = reg.try_get<CameraComponent>(e);
        if (!c) return false;
        c->zoom = std::max(0.01f, v.x);
        return true;
    }
    if (isShader(id)) {
        auto* m = reg.try_get<ShaderMaterialComponent>(e);
        if (!m) return false;
        m->setParam(id.substr(std::char_traits<char>::length(kShaderPrefix)), v);
        return true;
    }
    return false;
}

// ══════════════════════════════════════════════════════════════════════════════
//  Yollar
// ══════════════════════════════════════════════════════════════════════════════
entt::entity resolve(const entt::registry& reg, entt::entity player, const std::string& path) {
    entt::entity e = player;
    size_t start = 0;
    while (e != entt::null && start < path.size()) {
        size_t slash = path.find('/', start);
        if (slash == std::string::npos) slash = path.size();
        const std::string part = path.substr(start, slash - start);
        start = slash + 1;
        if (part.empty() || part == ".") continue;
        if (part == "..") { e = Hierarchy::parent(reg, e); continue; }
        entt::entity found = entt::null;
        for (entt::entity c : Hierarchy::children(reg, e))
            if (tagOf(reg, c) == part) { found = c; break; }
        e = found;
    }
    return e;
}

std::string pathTo(const entt::registry& reg, entt::entity player, entt::entity target) {
    if (target == player) return {};
    std::vector<std::string> parts;
    for (entt::entity e = target; e != entt::null; e = Hierarchy::parent(reg, e)) {
        if (e == player) {
            std::string out;
            for (auto it = parts.rbegin(); it != parts.rend(); ++it) out += (out.empty() ? "" : "/") + *it;
            return out;
        }
        parts.push_back(tagOf(reg, e));
    }
    return "?";
}

// ══════════════════════════════════════════════════════════════════════════════
//  Örnekleme
// ══════════════════════════════════════════════════════════════════════════════
float ease(AnimEase e, float t) {
    t = std::clamp(t, 0.f, 1.f);
    switch (e) {
    case AnimEase::In:     return Tween::apply(Tween::Ease::InCubic, t);
    case AnimEase::Out:    return Tween::apply(Tween::Ease::OutCubic, t);
    case AnimEase::InOut:  return Tween::apply(Tween::Ease::InOutCubic, t);
    case AnimEase::Step:   return t >= 1.f ? 1.f : 0.f;
    case AnimEase::Back:   return Tween::apply(Tween::Ease::OutBack, t);
    case AnimEase::Bounce: return Tween::apply(Tween::Ease::OutBounce, t);
    default:               return t;
    }
}

bool sample(const AnimTrack& track, float t, ValueType type, glm::vec4& out) {
    const auto& keys = track.keys;
    if (keys.empty()) return false;
    if (t <= keys.front().time) { out = keys.front().value; return true; }
    if (t >= keys.back().time) { out = keys.back().value; return true; }
    // İlk anahtardan sonraki ilk anahtar (sıralı): ikili arama.
    const auto it = std::upper_bound(keys.begin(), keys.end(), t,
                                     [](float time, const AnimKey& k) { return time < k.time; });
    const AnimKey& b = *it;
    const AnimKey& a = *(it - 1);
    if (type == ValueType::Bool || a.ease == AnimEase::Step || b.time <= a.time) {
        out = a.value;
        return true;
    }
    const float u = ease(a.ease, (t - a.time) / (b.time - a.time));
    out = a.value + (b.value - a.value) * u;
    if (type == ValueType::Int) out.x = std::floor(out.x + 1e-4f);
    return true;
}

// ══════════════════════════════════════════════════════════════════════════════
//  Oynatma
// ══════════════════════════════════════════════════════════════════════════════
bool play(AnimationPlayerComponent& player, const std::string& name, bool restart) {
    const int index = player.find(name);
    if (index < 0) return false;
    if (index == player.current && player.playing && !restart) return true;   // zaten çalıyor
    player.current = index;
    player.time = 0.f;
    player.backwards = false;
    player.playing = true;
    player.fresh = true;
    return true;
}

void stop(AnimationPlayerComponent& player, bool resetToStart) {
    player.playing = false;
    if (resetToStart) player.time = 0.f;
}

void apply(entt::registry& reg, entt::entity e, const AnimationClip& clip, float time) {
    for (const AnimTrack& track : clip.tracks) {
        if (!track.enabled || track.events || track.keys.empty()) continue;
        ValueType type;
        if (!propertyType(track.property, type)) continue;
        const entt::entity target = resolve(reg, e, track.target);
        if (target == entt::null) continue;
        glm::vec4 value;
        if (sample(track, time, type, value)) setProperty(reg, target, track.property, value);
    }
}

void update(Scene& scene, float dt) {
    entt::registry& reg = scene.getRegistry();
    auto view = reg.view<AnimationPlayerComponent>();
    if (view.empty()) return;
    std::vector<AnimationEvent> events;
    std::vector<AnimationFinished> finished;

    for (entt::entity e : view) {
        auto& ap = view.get<AnimationPlayerComponent>(e);
        if (!ap.started) {
            ap.started = true;
            if (!ap.autoplay.empty() && !ap.playing) play(ap, ap.autoplay, true);
        }
        const AnimationClip* clip = ap.currentClip();
        if (!clip || !ap.playing) continue;
        const float length = std::max(clip->length, 1e-4f);
        const float step = dt * ap.speed;
        float prev = ap.time;
        float t = prev;
        bool wrapped = false, ended = false;
        // Olay aralığı: (from, to]; dönüşte [to, from). Yeni başlamışsa 0 da dahil.
        const bool fresh = ap.fresh;
        const bool wasBackwards = ap.backwards;
        ap.fresh = false;

        if (clip->loop == AnimLoop::PingPong) {
            t += ap.backwards ? -step : step;
            if (t >= length) { t = length - (t - length); ap.backwards = true; wrapped = true; }
            else if (t < 0.f) { t = -t; ap.backwards = false; wrapped = true; }   // tam 0: henüz dönülmedi (hız 0'da her kare olay yayılmasın)
            t = std::clamp(t, 0.f, length);
        } else if (clip->loop == AnimLoop::Loop) {
            t += step;
            if (t >= length || t < 0.f) { t = std::fmod(t, length); if (t < 0.f) t += length; wrapped = true; }
        } else {
            t += step;
            if (step >= 0.f && t >= length) { t = length; ended = true; }
            if (step < 0.f && t <= 0.f) { t = 0.f; ended = true; }
        }

        // Olay iz'leri: bu karede geçilen anahtarlar.
        auto crossed = [&](float k) {
            if (fresh && k <= 0.f) return true;
            if (clip->loop == AnimLoop::PingPong) {
                if (!wrapped) return wasBackwards ? (k < prev && k >= t) : (k > prev && k <= t);
                // Uçtan dönülen kare: uca giden ve uçtan dönen iki parça.
                return wasBackwards ? (k < prev || k <= t) : (k > prev || k >= t);
            }
            if (step >= 0.f) return wrapped ? (k > prev || k <= t) : (k > prev && k <= t);
            return wrapped ? (k < prev || k >= t) : (k < prev && k >= t);
        };
        for (const AnimTrack& track : clip->tracks) {
            if (!track.events || !track.enabled) continue;
            for (const AnimKey& key : track.keys)
                if (crossed(key.time)) events.push_back({ e, clip->name, key.name });
        }

        ap.time = t;
        apply(reg, e, *clip, t);
        if (ended) {
            ap.playing = false;
            finished.push_back({ e, clip->name });
        }
    }

    for (const AnimationEvent& ev : events) {
        // "ses:dosya.wav": sesi doğrudan çalar (script gerekmez).
        if (ev.name.rfind("ses:", 0) == 0) AudioEngine::playSound(ev.name.substr(4));
        if (reg.valid(ev.player)) scene.events().emit(ev);
    }
    for (const AnimationFinished& ev : finished)
        if (reg.valid(ev.player)) scene.events().emit(ev);
}

}  // namespace Animation
