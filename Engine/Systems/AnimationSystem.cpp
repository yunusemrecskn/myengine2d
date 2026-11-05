#include "Scene/RenderChanges.h"
#include "Systems/AnimationSystem.h"
#include "Systems/SpriteAnimationSystem.h"
#include "Scene/Components/Components.h"
#include "Scene/Reflection/ComponentRegistry.h"
#include "Scene/Scene.h"
#include "Scene/Hierarchy.h"
#include "Audio/AudioEngine.h"
#include "Core/Tween.h"
#include <algorithm>
#include <cmath>
#include <deque>
#include <unordered_map>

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

// ── Alan izleri (Faz B8d) ────────────────────────────────────────────────────
// Bileşen kaydındaki canlandırılabilir alanlar ("light.energy"): kimlik →
// bileşen + alan. Kayıt değişirse (oyun bileşen eklerse) yeniden kurulur.
struct FieldTrack {
    const ComponentInfo* component = nullptr;
    const FieldInfo*     field = nullptr;
};

struct FieldTracks {
    std::size_t builtFrom = 0;
    std::unordered_map<std::string, FieldTrack> byId;
    std::vector<PropertyInfo> list;     // properties() sırasıyla
    std::deque<std::string>   strings;  // list'teki kimlik ve grup adlarının sahibi
};

ValueType valueTypeOf(FieldType type) {
    switch (type) {
    case FieldType::Bool:  return VT::Bool;
    case FieldType::Int:   return VT::Int;
    case FieldType::Vec2:  return VT::Vec2;
    case FieldType::Vec3:
    case FieldType::Vec4:  return VT::Color;
    default:               return VT::Float;
    }
}

const char* keep(FieldTracks& t, std::string text) {
    t.strings.push_back(std::move(text));
    return t.strings.back().c_str();
}

// Özel izler: birden çok bileşene ya da yan etkiye dokunanlar (dönüşüm,
// sprite karesinin UV'si, arayüz) alan tanımına sığmaz.
void addCustom(FieldTracks& t, const char* group) {
    const std::string g = group;
    if (g == "Dönüşüm") {
        t.list.push_back({ "position", "Konum", "Dönüşüm", VT::Vec2 });
        t.list.push_back({ "rotation", "Açı", "Dönüşüm", VT::Float });
        t.list.push_back({ "scale", "Ölçek", "Dönüşüm", VT::Vec2 });
    } else if (g == "Sprite") {
        t.list.push_back({ "sprite.frame", "Sprite karesi", "Sprite", VT::Int });
    } else if (g == "Arayüz") {
        t.list.push_back({ "ui.position", "Arayüz konumu", "Arayüz", VT::Vec2 });
        t.list.push_back({ "ui.size", "Arayüz boyutu", "Arayüz", VT::Vec2 });
        t.list.push_back({ "ui.visible", "Arayüz görünür", "Arayüz", VT::Bool });
        t.list.push_back({ "ui.color", "Arayüz rengi", "Arayüz", VT::Color });
        t.list.push_back({ "ui.value", "Arayüz değeri", "Arayüz", VT::Float });
    }
}

FieldTracks& fieldTracks() {
    static FieldTracks tracks;
    const auto& all = ComponentRegistry::all();
    if (tracks.builtFrom == all.size() && !tracks.list.empty()) return tracks;
    tracks = {};
    tracks.builtFrom = all.size();
    addCustom(tracks, "Dönüşüm");
    for (const ComponentInfo& info : all) {
        if (info.animPrefix.empty()) continue;
        const char* group = keep(tracks, info.animGroup);
        for (const FieldInfo& f : info.fields) {
            if (!f.animLabel) continue;
            std::string id = info.animPrefix + "." + f.key;
            tracks.byId[id] = { &info, &f };
            tracks.list.push_back({ keep(tracks, std::move(id)), f.animLabel, group, valueTypeOf(f.type) });
        }
        if (info.animPrefix == "sprite") addCustom(tracks, "Sprite");
    }
    addCustom(tracks, "Arayüz");
    return tracks;
}

const FieldTrack* findFieldTrack(const std::string& id) {
    const FieldTracks& tracks = fieldTracks();
    const auto it = tracks.byId.find(id);
    return it == tracks.byId.end() ? nullptr : &it->second;
}

bool readField(const FieldInfo& f, const void* component, glm::vec4& out) {
    const void* p = f.access(const_cast<void*>(component));
    switch (f.type) {
    case FieldType::Bool:  out.x = *static_cast<const bool*>(p) ? 1.f : 0.f; return true;
    case FieldType::Int:   out.x = static_cast<float>(*static_cast<const int*>(p)); return true;
    case FieldType::Float: out.x = *static_cast<const float*>(p); return true;
    case FieldType::Vec2:  out = glm::vec4(*static_cast<const glm::vec2*>(p), 0.f, 0.f); return true;
    case FieldType::Vec3:  out = glm::vec4(*static_cast<const glm::vec3*>(p), 1.f); return true;
    case FieldType::Vec4:  out = *static_cast<const glm::vec4*>(p); return true;
    default:               return false;
    }
}

bool writeField(const FieldInfo& f, void* component, const glm::vec4& v) {
    void* p = f.access(component);
    const float lo = std::max(f.animMin, f.loadMin);
    auto clampValue = [&](float x) { return std::clamp(x, lo, f.loadMax); };
    switch (f.type) {
    case FieldType::Bool:  *static_cast<bool*>(p) = v.x > 0.5f; return true;
    case FieldType::Int:   *static_cast<int*>(p) = static_cast<int>(clampValue(v.x)); return true;
    case FieldType::Float: *static_cast<float*>(p) = clampValue(v.x); return true;
    case FieldType::Vec2:  *static_cast<glm::vec2*>(p) = glm::vec2(v); return true;
    case FieldType::Vec3:  *static_cast<glm::vec3*>(p) = glm::vec3(v); return true;
    case FieldType::Vec4:  *static_cast<glm::vec4*>(p) = v; return true;
    default:               return false;
    }
}

}  // namespace

// ══════════════════════════════════════════════════════════════════════════════
//  Özellikler
// ══════════════════════════════════════════════════════════════════════════════
// Alan izleri bileşen kaydından (ComponentInfo::animPrefix, FieldInfo::animLabel);
// dönüşüm, sprite karesi ve arayüz özel izlerdir.
const std::vector<PropertyInfo>& properties() { return fieldTracks().list; }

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
    if (const FieldTrack* track = findFieldTrack(id)) {
        const void* component = track->component->find(const_cast<entt::registry&>(reg), e);
        return component && readField(*track->field, component, out);
    }
    if (id == "position" || id == "rotation" || id == "scale") {
        const auto* t = reg.try_get<TransformComponent>(e);
        if (!t || reg.all_of<UIRectComponent>(e)) return false;   // arayüzün yeri UIRect'te
        if (id == "position") out = { t->position.x, t->position.y, 0.f, 0.f };
        else if (id == "rotation") out.x = t->rotation.z;
        else out = { t->scale.x, t->scale.y, 0.f, 0.f };
        return true;
    }
    if (id == "sprite.frame") {
        const auto* a = reg.try_get<SpriteAnimationComponent>(e);
        if (!a || !reg.all_of<SpriteComponent>(e)) return false;
        out.x = static_cast<float>(a->currentFrame);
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
    RenderChanges::mark(reg,e);
    const bool on = v.x > 0.5f;
    if (const FieldTrack* track = findFieldTrack(id)) {
        void* component = track->component->find(reg, e);
        return component && writeField(*track->field, component, v);
    }
    if (id == "position" || id == "rotation" || id == "scale") {
        auto* t = reg.try_get<TransformComponent>(e);
        if (!t || reg.all_of<UIRectComponent>(e)) return false;
        if (id == "position") { t->position.x = v.x; t->position.y = v.y; }
        else if (id == "rotation") t->rotation.z = v.x;
        else { t->scale.x = v.x; t->scale.y = v.y; }
        return true;
    }
    if (id == "sprite.frame") {
        auto* s = reg.try_get<SpriteComponent>(e);
        auto* a = reg.try_get<SpriteAnimationComponent>(e);
        if (!s || !a) return false;
        a->currentFrame = std::clamp(static_cast<int>(v.x), 0, std::max(0, a->frameCount - 1));
        // UV hemen güncellensin (sprite animasyon adımı bu karede geçti).
        if (a->columns > 0 && a->rows > 0) {
            SpriteAnimationSystem::syncSheetSize(*a, *s);
            a->frameUV(a->currentFrame, s->uvOffset, s->uvSize);
        }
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
        if (reg.any_of<DisabledTag, FrozenTag>(e)) continue;   // kapalı/donuk: animasyon bekler (C1.1)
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
