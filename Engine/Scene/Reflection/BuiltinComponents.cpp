#include "Scene/Reflection/ComponentRegistry.h"
#include "Scene/Reflection/JsonFields.h"
#include "Scene/Components/Components.h"
#include "Scene/Scene.h"
#include "Assets/AssetManager.h"
#include "Core/Log.h"
#include <algorithm>
#include <cmath>

// ══════════════════════════════════════════════════════════════════════════════
//  Yerleşik bileşenlerin kaydı (Faz B8)
//
//  Her bileşen burada bir kez tanımlanır: sahne dosyasındaki anahtarı, yükleme
//  sırası ve alanları (describe<T>). Alanlara sığmayan kısımlar (UI kutu
//  stilleri, shader parametreleri, animasyon izleri, script özellikleri)
//  afterWrite/afterRead ya da özel write/read kancalarıdır. Serializer bu
//  listeyi dolaşır; yeni bileşen = buraya bir girdi.
// ══════════════════════════════════════════════════════════════════════════════
using namespace SceneJson;

namespace {

// ── Animasyon adları ───────────────────────────────────────────────────────
const char* easeName(AnimEase e) {
    switch (e) {
    case AnimEase::In:     return "in";
    case AnimEase::Out:    return "out";
    case AnimEase::InOut:  return "inout";
    case AnimEase::Step:   return "step";
    case AnimEase::Back:   return "back";
    case AnimEase::Bounce: return "bounce";
    default:               return "linear";
    }
}
AnimEase readEase(const json& object, const std::string& ctx) {
    const std::string v = readString(object, "ease", "linear", ctx);
    for (AnimEase e : { AnimEase::Linear, AnimEase::In, AnimEase::Out, AnimEase::InOut,
                        AnimEase::Step, AnimEase::Back, AnimEase::Bounce })
        if (sameName(v, easeName(e))) return e;
    schemaError(ctx + ".ease", "unknown ease '" + v + "'");
}
const char* loopName(AnimLoop l) {
    return l == AnimLoop::Loop ? "loop" : (l == AnimLoop::PingPong ? "pingpong" : "none");
}

// ── Arayüz kutu stili (UIStyle) ─────────────────────────────────────────────
json uiStyleToJson(const UIStyle& s) {
    json j = {
        {"color", json::array({ s.color.r, s.color.g, s.color.b, s.color.a })},
        {"borderColor", json::array({ s.borderColor.r, s.borderColor.g, s.borderColor.b, s.borderColor.a })},
        {"borderWidth", s.borderWidth},
        {"cornerRadius", s.cornerRadius},
    };
    if (!s.texturePath.empty()) {
        j["texturePath"] = s.texturePath;
        j["slice"] = json::array({ s.slice.x, s.slice.y, s.slice.z, s.slice.w });
    }
    return j;
}
UIStyle readUIStyle(const json& parent, const char* key, const UIStyle& fallback,
                    const std::string& ctx) {
    const json* j = optionalObject(parent, key, ctx);
    if (!j) return fallback;
    const std::string c = ctx + "." + key;
    UIStyle s = fallback;
    s.color = readOptionalVector<4>(*j, "color", s.color, c);
    s.borderColor = readOptionalVector<4>(*j, "borderColor", s.borderColor, c);
    s.borderWidth = std::max(0.f, readFloat(*j, "borderWidth", s.borderWidth, c));
    s.cornerRadius = std::max(0.f, readFloat(*j, "cornerRadius", s.cornerRadius, c));
    s.texturePath = readString(*j, "texturePath", s.texturePath, c);
    s.slice = glm::max(readOptionalVector<4>(*j, "slice", s.slice, c), glm::vec4(0.f));
    s.textureID = s.texturePath.empty() ? 0u : AssetManager::loadTexture(s.texturePath);
    return s;
}


// Shader materyali: parametre yalnız x ise tek sayı, değilse 4'lü dizi.
void shaderParamsToJson(const ShaderMaterial& m, json& out) {
    if (!m.params.empty()) {
        json params = json::object();
        for (const auto& [name, v] : m.params)
            params[name] = (v.y == 0.f && v.z == 0.f && v.w == 0.f) ? json(v.x) : vec4ToJson(v);
        out["params"] = params;
    }
    if (!m.textures.empty()) out["textures"] = m.textures;
}
void readShaderParams(const json& jm, ShaderMaterial& m) {
    const std::string ctx = "entity.ShaderMaterial";
    if (const auto* params = optionalObject(jm, "params", ctx)) {
        for (auto it = params->begin(); it != params->end(); ++it) {
            const std::string pctx = ctx + ".params." + it.key();
            glm::vec4 v(0.f);
            if (it->is_number()) {
                v.x = it->get<float>();
            } else if (it->is_array() && !it->empty() && it->size() <= 4) {
                for (std::size_t i = 0; i < it->size(); ++i) {
                    if (!(*it)[i].is_number()) schemaError(pctx, "expected numbers");
                    v[static_cast<glm::length_t>(i)] = (*it)[i].get<float>();
                }
            } else {
                schemaError(pctx, "expected a number or an array of 1-4 numbers");
            }
            if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z) ||
                !std::isfinite(v.w))
                schemaError(pctx, "must be finite");
            m.params[it.key()] = v;
        }
    }
    if (const auto* textures = optionalObject(jm, "textures", ctx)) {
        for (auto it = textures->begin(); it != textures->end(); ++it) {
            if (!it->is_string()) schemaError(ctx + ".textures." + it.key(), "expected a string");
            m.textures[it.key()] = it->get<std::string>();
        }
    }
    ++m.revision;
}

// AnimationPlayer klipleri ve izleri
json animationsToJson(const std::vector<AnimationClip>& animations) {
    json anims = json::array();
    for (const AnimationClip& clip : animations) {
        json tracks = json::array();
        for (const AnimTrack& track : clip.tracks) {
            json keys = json::array();
            for (const AnimKey& key : track.keys) {
                json jk = { {"t", key.time} };
                if (track.events) jk["name"] = key.name;
                else {
                    jk["v"] = vec4ToJson(key.value);
                    if (key.ease != AnimEase::Linear) jk["ease"] = easeName(key.ease);
                }
                keys.push_back(std::move(jk));
            }
            json jt = { {"target", track.target}, {"keys", std::move(keys)} };
            if (track.events) jt["events"] = true;
            else jt["property"] = track.property;
            if (!track.enabled) jt["enabled"] = false;
            tracks.push_back(std::move(jt));
        }
        anims.push_back({ {"name", clip.name}, {"length", clip.length},
                          {"loop", loopName(clip.loop)}, {"tracks", std::move(tracks)} });
    }
    return anims;
}
void readAnimations(const json& ja, std::vector<AnimationClip>& animations) {
    const std::string ctx = "entity.AnimationPlayer";
    const auto it = ja.find("animations");
    if (it == ja.end()) return;
    if (!it->is_array()) schemaError(ctx + ".animations", "expected an array");
    for (size_t i = 0; i < it->size(); ++i) {
        const std::string actx = ctx + ".animations[" + std::to_string(i) + "]";
        const json& jclip = requireObject((*it)[i], actx);
        AnimationClip clip;
        clip.name = readString(jclip, "name", clip.name, actx);
        clip.length = std::max(0.01f, readFloat(jclip, "length", clip.length, actx));
        const std::string loop = readString(jclip, "loop", "none", actx);
        if (sameName(loop, "loop")) clip.loop = AnimLoop::Loop;
        else if (sameName(loop, "pingpong")) clip.loop = AnimLoop::PingPong;
        else if (sameName(loop, "none")) clip.loop = AnimLoop::None;
        else schemaError(actx + ".loop", "unknown loop mode '" + loop + "'");
        if (const auto jt = jclip.find("tracks"); jt != jclip.end()) {
            if (!jt->is_array()) schemaError(actx + ".tracks", "expected an array");
            for (size_t k = 0; k < jt->size(); ++k) {
                const std::string tctx = actx + ".tracks[" + std::to_string(k) + "]";
                const json& jtrack = requireObject((*jt)[k], tctx);
                AnimTrack track;
                track.target = readString(jtrack, "target", "", tctx);
                track.events = readBool(jtrack, "events", false, tctx);
                track.property = readString(jtrack, "property", "", tctx);
                track.enabled = readBool(jtrack, "enabled", true, tctx);
                if (const auto jk = jtrack.find("keys"); jk != jtrack.end()) {
                    if (!jk->is_array()) schemaError(tctx + ".keys", "expected an array");
                    for (size_t n = 0; n < jk->size(); ++n) {
                        const std::string kctx = tctx + ".keys[" + std::to_string(n) + "]";
                        const json& jkey = requireObject((*jk)[n], kctx);
                        AnimKey key;
                        key.time = std::max(0.f, readFloat(jkey, "t", 0.f, kctx));
                        key.value = readOptionalVector<4>(jkey, "v", key.value, kctx);
                        key.ease = readEase(jkey, kctx);
                        key.name = readString(jkey, "name", "", kctx);
                        track.keys.push_back(std::move(key));
                    }
                }
                track.sortKeys();
                clip.tracks.push_back(std::move(track));
            }
        }
        animations.push_back(std::move(clip));
    }
}

// Script
void writeScript([[maybe_unused]] entt::registry& reg, entt::entity e, json& ej) {
    // NativeScript — ad ve nesneye özel ayarlar (script henüz seçilmemişse ad boş)
    if (reg.all_of<NativeScriptComponent>(e)) {
        auto& ns = reg.get<NativeScriptComponent>(e);
        json script = { {"name", ns.scriptName} };
        if (!ns.propertyValues.empty()) {
            json props = json::object();
            for (const auto& [key, value] : ns.propertyValues) {
                switch (value.kind) {
                case ScriptValue::Kind::Bool:   props[key] = value.number.x > 0.5f; break;
                case ScriptValue::Kind::Number: props[key] = value.number.x; break;
                case ScriptValue::Kind::String: props[key] = value.text; break;
                case ScriptValue::Kind::Vec2:   props[key] = { value.number.x, value.number.y }; break;
                case ScriptValue::Kind::Vec4:
                    props[key] = { value.number.x, value.number.y, value.number.z, value.number.w };
                    break;
                }
            }
            script["properties"] = std::move(props);
        }
        ej["Script"] = std::move(script);
    }
}
void readScript([[maybe_unused]] Scene& scene, Entity e, const json& ej) {
    [[maybe_unused]] auto& reg = scene.getRegistry();
    // NativeScript — yalnız ad yüklenir; script ilk başlatılışında adıyla
    // bağlanır (Gameplay/ScriptSystem). Ad boşsa script henüz seçilmemiştir.
    if (const auto* js = optionalObject(ej, "Script", "entity")) {
        if (!js->contains("name"))
            schemaError("entity.Script", "missing script name");
        const std::string sname = readString(*js, "name", {}, "entity.Script");
        reg.emplace_or_replace<NativeScriptComponent>(e.getHandle()).scriptName = sname;
        if (const auto it = js->find("properties"); it != js->end()) {
            if (!it->is_object()) schemaError("entity.Script.properties", "expected an object");
            auto& ns = reg.get_or_emplace<NativeScriptComponent>(e.getHandle());
            for (const auto& [key, value] : it->items()) {
                ScriptValue v;
                if (value.is_boolean()) {
                    v.kind = ScriptValue::Kind::Bool;
                    v.number.x = value.get<bool>() ? 1.f : 0.f;
                } else if (value.is_number()) {
                    v.kind = ScriptValue::Kind::Number;
                    v.number.x = value.get<float>();
                } else if (value.is_string()) {
                    v.kind = ScriptValue::Kind::String;
                    v.text = value.get<std::string>();
                } else if (value.is_array() && (value.size() == 2 || value.size() == 4) &&
                           std::all_of(value.begin(), value.end(),
                                       [](const json& n) { return n.is_number(); })) {
                    v.kind = value.size() == 2 ? ScriptValue::Kind::Vec2 : ScriptValue::Kind::Vec4;
                    for (std::size_t i = 0; i < value.size(); ++i) v.number[static_cast<int>(i)] = value[i].get<float>();
                } else {
                    continue;   // bilinmeyen biçim: o ayar varsayılanda kalır
                }
                ns.propertyValues[key] = std::move(v);
            }
        }
    }
}

// Sahne dosyasındaki ad tabloları (genel alanların enum'ları).
std::vector<EnumName> blendNames() {
    return { { int(BlendMode::Mix), "mix" }, { int(BlendMode::Add), "add" },
             { int(BlendMode::Subtract), "subtract" }, { int(BlendMode::Multiply), "multiply" } };
}

std::vector<EnumName> filterNames() {
    return { { int(SamplerFilter::Default), "default" }, { int(SamplerFilter::Nearest), "nearest" },
             { int(SamplerFilter::Linear), "linear" } };
}
std::vector<EnumName> wrapNames() {
    return { { int(TextureWrap::Clamp), "clamp" }, { int(TextureWrap::Repeat), "repeat" },
             { int(TextureWrap::Mirror), "mirror" } };
}

} // namespace

namespace ComponentRegistry {

std::vector<ComponentInfo> builtins() {
    // Sıra yükleme sırasıdır: fizik gövdesi çarpıştırıcılardan önce kurulur,
    // script en sona yakın bağlanır. Yazılan JSON'da anahtarlar sıralıdır.
    std::vector<ComponentInfo> out;
    int order = 0;
    // Etkin / görünür / işleme modu (C1.1): yalnız varsayılandan farklıysa bulunur.
    // "Bileşen ekle" menüsünde yoktur (adı yok); Inspector başlığından değişir.
    out.push_back(describe<EntityStateComponent>("State", order += 10, {
        MYENGINE_FIELD(EntityStateComponent, enabled, "enabled").ifNotDefault(),
        MYENGINE_FIELD(EntityStateComponent, visible, "visible").ifNotDefault(),
        MYENGINE_FIELD(EntityStateComponent, processMode, "processMode").names({
            { int(ProcessMode::Inherit), "inherit" }, { int(ProcessMode::Pausable), "pausable" },
            { int(ProcessMode::Always), "always" }, { int(ProcessMode::WhenPaused), "whenPaused" },
            { int(ProcessMode::Disabled), "disabled" } }, "process mode").ifNotDefault(),
    }));
    {
        ComponentInfo info = describe<SpriteComponent>("Sprite", order += 10, {
            MYENGINE_FIELD(SpriteComponent, texturePath, "texturePath"),
            MYENGINE_FIELD(SpriteComponent, color, "color").animatable("Sprite rengi"),
            MYENGINE_FIELD(SpriteComponent, size, "size"),
            MYENGINE_FIELD(SpriteComponent, uvOffset, "uvOffset"),
            MYENGINE_FIELD(SpriteComponent, uvSize, "uvSize"),
            MYENGINE_FIELD(SpriteComponent, layer, "layer"),
            MYENGINE_FIELD(SpriteComponent, flipX, "flipX").animatable("Yatay çevir"),
            MYENGINE_FIELD(SpriteComponent, flipY, "flipY").animatable("Dikey çevir"),
            // Malzeme ayarları yalnız varsayılandan farklıysa yazılır: eski sahne
            // dosyaları kaydedilince değişmez.
            MYENGINE_FIELD(SpriteComponent, blend, "blend").names(blendNames(), "blend mode").ifNotDefault(),
            MYENGINE_FIELD(SpriteComponent, filter, "filter").names(filterNames(), "texture filter").ifNotDefault(),
            MYENGINE_FIELD(SpriteComponent, wrap, "wrap").names(wrapNames(), "texture wrap").ifNotDefault(),
            MYENGINE_FIELD(SpriteComponent, tiling, "tiling").ifNotDefault(),
            MYENGINE_FIELD(SpriteComponent, normalMapPath, "normalMap").ifNotDefault(),
            MYENGINE_FIELD(SpriteComponent, unshaded, "unshaded").ifNotDefault(),
            MYENGINE_FIELD(SpriteComponent, sortOffset, "sortOffset").ifNotDefault(),
        });
        // "nineSlice" iki alanı taşır: anahtar varsa dokuz parça açık, değeri kenar payları.
        info.afterWrite = [](const void* c, json& out) {
            const auto& s = *static_cast<const SpriteComponent*>(c);
            if (s.nineSlice) out["nineSlice"] = vec4ToJson(s.sliceMargins);
        };
        info.afterRead = [](Scene&, Entity, void* c, const json& object) {
            auto& s = *static_cast<SpriteComponent*>(c);
            if (object.contains("nineSlice")) {
                s.nineSlice = true;
                s.sliceMargins = readOptionalVector<4>(object, "nineSlice", s.sliceMargins, "entity.Sprite");
            }
            if (!s.texturePath.empty()) s.textureID = AssetManager::loadTexture(s.texturePath);
            if (!s.normalMapPath.empty()) s.normalMapID = AssetManager::loadTexture(s.normalMapPath);
        };
        info.menu("Görünüm", "Sprite", "sprite", "sprite görsel resim image").entityIcon(30);
        info.animation("sprite", "Sprite");
        out.push_back(std::move(info));
    }
    out.push_back(describe<Light2DComponent>("Light2D", order += 10, {
        MYENGINE_FIELD(Light2DComponent, color, "color").animatable("Işık rengi"),
        MYENGINE_FIELD(Light2DComponent, energy, "energy").clampOnLoad(0.f).animatable("Işık gücü"),
        MYENGINE_FIELD(Light2DComponent, radius, "radius").clampOnLoad(0.f).animatable("Işık yarıçapı"),
        MYENGINE_FIELD(Light2DComponent, falloff, "falloff").clampOnLoad(0.01f),
        MYENGINE_FIELD(Light2DComponent, height, "height").clampOnLoad(0.f),
        MYENGINE_FIELD(Light2DComponent, shadows, "shadows"),
        MYENGINE_FIELD(Light2DComponent, shadowSoftness, "shadowSoftness").clampOnLoad(0.f),
        MYENGINE_FIELD(Light2DComponent, enabled, "enabled").animatable("Işık açık"),
        MYENGINE_FIELD(Light2DComponent, layerMask, "layerMask").ifNotDefault(),
    }).menu("Işık", "Işık 2D", "light", "light ışık lamba aydınlatma gölge").entityIcon(60)
      .animation("light", "Işık"));
    out.push_back(describe<CanvasLayerComponent>("CanvasLayer", order += 10, {
        MYENGINE_FIELD(CanvasLayerComponent, layer, "layer"),
        MYENGINE_FIELD(CanvasLayerComponent, followCamera, "followCamera").ifNotDefault(),
    }).menu("Görünüm", "Tuval Katmanı", "layers", "canvas layer tuval katman hud ekran sabit ön plan"));
    {
        using Update = SubViewportComponent::Update;
        using Background = SubViewportComponent::Background;
        out.push_back(describe<SubViewportComponent>("SubViewport", order += 10, {
            MYENGINE_FIELD(SubViewportComponent, width, "width").clampOnLoad(1.f, 4096.f),
            MYENGINE_FIELD(SubViewportComponent, height, "height").clampOnLoad(1.f, 4096.f),
            MYENGINE_FIELD(SubViewportComponent, camera, "camera").ifNotDefault(),
            MYENGINE_FIELD(SubViewportComponent, zoom, "zoom").clampOnLoad(0.001f),
            MYENGINE_FIELD(SubViewportComponent, update, "update").names({
                { int(Update::Always), "always" }, { int(Update::Once), "once" },
                { int(Update::Disabled), "disabled" } }, "viewport update").ifNotDefault(),
            MYENGINE_FIELD(SubViewportComponent, background, "background").names({
                { int(Background::Scene), "scene" }, { int(Background::Transparent), "transparent" },
                { int(Background::Color), "color" } }, "viewport background").ifNotDefault(),
            MYENGINE_FIELD(SubViewportComponent, clearColor, "clearColor").ifNotDefault(),
            MYENGINE_FIELD(SubViewportComponent, postEffects, "postEffects").ifNotDefault(),
            MYENGINE_FIELD(SubViewportComponent, drawUI, "drawUI").ifNotDefault(),
        }).menu("Görünüm", "Alt Görüntü", "camera", "subviewport viewport alt görüntü mini harita ayna ekran render doku"));
    }
    out.push_back(describe<ParallaxComponent>("Parallax", order += 10, {
        MYENGINE_FIELD(ParallaxComponent, scrollScale, "scrollScale"),
        MYENGINE_FIELD(ParallaxComponent, repeatSize, "repeatSize").clampOnLoad(0.f),
        MYENGINE_FIELD(ParallaxComponent, autoScroll, "autoScroll"),
        MYENGINE_FIELD(ParallaxComponent, relative, "relative").ifNotDefault(),
    }).menu("Görünüm", "Parallax", "move", "parallax arka plan katman derinlik kayma"));
    {
        ComponentInfo info = describe<ShaderMaterialComponent>("ShaderMaterial", order += 10, {
            MYENGINE_FIELD(ShaderMaterialComponent, shaderPath, "shader"),
        });
        info.afterWrite = [](const void* c, json& out) {
            shaderParamsToJson(*static_cast<const ShaderMaterialComponent*>(c), out);
        };
        info.afterRead = [](Scene&, Entity, void* c, const json& object) {
            readShaderParams(object, *static_cast<ShaderMaterialComponent*>(c));
        };
        info.menu("Görünüm", "Shader Materyali", "shader", "shader materyal material efekt dalga parlama");
        out.push_back(std::move(info));
    }
    {
        ComponentInfo info = describe<Polygon2DComponent>("Polygon2D", order += 10, {
            MYENGINE_FIELD(Polygon2DComponent, points, "points"),
            MYENGINE_FIELD(Polygon2DComponent, color, "color").animatable("Çokgen rengi"),
            MYENGINE_FIELD(Polygon2DComponent, texturePath, "texturePath"),
            MYENGINE_FIELD(Polygon2DComponent, textureOffset, "textureOffset"),
            MYENGINE_FIELD(Polygon2DComponent, textureScale, "textureScale"),
            MYENGINE_FIELD(Polygon2DComponent, textureRotation, "textureRotation"),
            MYENGINE_FIELD(Polygon2DComponent, layer, "layer"),
            MYENGINE_FIELD(Polygon2DComponent, blend, "blend").names(blendNames(), "blend mode"),
            MYENGINE_FIELD(Polygon2DComponent, filter, "filter").names(filterNames(), "texture filter"),
            MYENGINE_FIELD(Polygon2DComponent, wrap, "wrap").names(wrapNames(), "texture wrap"),
            MYENGINE_FIELD(Polygon2DComponent, unshaded, "unshaded"),
        });
        info.afterRead = [](Scene&, Entity, void* c, const json&) {
            auto& p = *static_cast<Polygon2DComponent*>(c);
            if (!p.texturePath.empty()) p.textureID = AssetManager::loadTexture(p.texturePath);
        };
        info.menu("Görünüm", "Çokgen", "polygon", "polygon çokgen şekil arazi").entityIcon(20);
        info.animation("polygon", "Şekil");
        out.push_back(std::move(info));
    }
    {
        using Joint = Line2DComponent::Joint;
        using Cap = Line2DComponent::Cap;
        const std::vector<EnumName> caps = { { int(Cap::None), "none" }, { int(Cap::Box), "box" },
                                             { int(Cap::Round), "round" } };
        ComponentInfo info = describe<Line2DComponent>("Line2D", order += 10, {
            MYENGINE_FIELD(Line2DComponent, points, "points"),
            MYENGINE_FIELD(Line2DComponent, width, "width").clampOnLoad(0.f).animatable("Çizgi kalınlığı"),
            MYENGINE_FIELD(Line2DComponent, color, "color").animatable("Çizgi rengi"),
            MYENGINE_FIELD(Line2DComponent, gradient, "gradient"),
            MYENGINE_FIELD(Line2DComponent, endColor, "endColor"),
            MYENGINE_FIELD(Line2DComponent, joint, "joint").names({ { int(Joint::Sharp), "sharp" },
                { int(Joint::Bevel), "bevel" }, { int(Joint::Round), "round" } }, "joint"),
            MYENGINE_FIELD(Line2DComponent, beginCap, "beginCap").names(caps, "cap"),
            MYENGINE_FIELD(Line2DComponent, endCap, "endCap").names(caps, "cap"),
            MYENGINE_FIELD(Line2DComponent, closed, "closed"),
            MYENGINE_FIELD(Line2DComponent, sharpLimit, "sharpLimit").clampOnLoad(1.f),
            MYENGINE_FIELD(Line2DComponent, texturePath, "texturePath"),
            MYENGINE_FIELD(Line2DComponent, textureMode, "textureMode").names({
                { int(Line2DComponent::TextureMode::Stretch), "stretch" },
                { int(Line2DComponent::TextureMode::Tile), "tile" } }, "texture mode"),
            MYENGINE_FIELD(Line2DComponent, layer, "layer"),
            MYENGINE_FIELD(Line2DComponent, blend, "blend").names(blendNames(), "blend mode"),
            MYENGINE_FIELD(Line2DComponent, unshaded, "unshaded"),
        });
        info.afterRead = [](Scene&, Entity, void* c, const json&) {
            auto& l = *static_cast<Line2DComponent*>(c);
            if (!l.texturePath.empty()) l.textureID = AssetManager::loadTexture(l.texturePath);
        };
        info.menu("Görünüm", "Çizgi", "line", "line çizgi yol ip lazer").entityIcon(10);
        info.animation("line", "Şekil");
        out.push_back(std::move(info));
    }
    out.push_back(describe<LightOccluder2DComponent>("LightOccluder2D", order += 10, {
        MYENGINE_FIELD(LightOccluder2DComponent, points, "points"),
        MYENGINE_FIELD(LightOccluder2DComponent, closed, "closed"),
        MYENGINE_FIELD(LightOccluder2DComponent, frontLit, "frontLit"),
    }).menu("Işık", "Işık Engelleyici", "box", "occluder gölge engel duvar"));
    out.push_back(describe<CameraComponent>("Camera", order += 10, {
        MYENGINE_FIELD(CameraComponent, zoom, "zoom").animatable("Kamera yakınlığı", 0.01f),
        MYENGINE_FIELD(CameraComponent, nearPlane, "near"),
        MYENGINE_FIELD(CameraComponent, farPlane, "far"),
        MYENGINE_FIELD(CameraComponent, primary, "primary"),
        MYENGINE_FIELD(CameraComponent, followTag, "followTag"),
        MYENGINE_FIELD(CameraComponent, followOffset, "followOffset").animatable("Kamera kayması"),
        MYENGINE_FIELD(CameraComponent, followSmoothing, "followSmoothing"),
        MYENGINE_FIELD(CameraComponent, lookAhead, "lookAhead").ifNotDefault(),
        MYENGINE_FIELD(CameraComponent, lookAheadSpeed, "lookAheadSpeed").clampOnLoad(1.f).ifNotDefault(),
        MYENGINE_FIELD(CameraComponent, lookAheadSmoothing, "lookAheadSmoothing").clampOnLoad(0.f).ifNotDefault(),
        MYENGINE_FIELD(CameraComponent, deadZone, "deadZone").clampOnLoad(0.f).ifNotDefault(),
        MYENGINE_FIELD(CameraComponent, useLimits, "useLimits"),
        MYENGINE_FIELD(CameraComponent, limits, "limits"),
    }).menu("Görünüm", "Kamera", "camera", "camera").entityIcon(80).animation("camera", "Kamera"));
    {
        ComponentInfo info = describe<TextComponent>("Text", order += 10, {
            MYENGINE_FIELD(TextComponent, text, "text"),
            MYENGINE_FIELD(TextComponent, fontPath, "fontPath"),
            MYENGINE_FIELD(TextComponent, fontSize, "fontSize"),
            MYENGINE_FIELD(TextComponent, color, "color").animatable("Metin rengi"),
            MYENGINE_FIELD(TextComponent, scale, "scale").animatable("Metin ölçeği"),
            MYENGINE_FIELD(TextComponent, layer, "layer"),
            MYENGINE_FIELD(TextComponent, centered, "centered"),
            MYENGINE_FIELD(TextComponent, screenSpace, "screenSpace"),
            MYENGINE_FIELD(TextComponent, anchor, "anchor"),
            MYENGINE_FIELD(TextComponent, unshaded, "unshaded").ifNotDefault(),
            MYENGINE_FIELD(TextComponent, rich, "rich").ifNotDefault(),
            MYENGINE_FIELD(TextComponent, wrapWidth, "wrapWidth").ifNotDefault().clampOnLoad(0.f),
        });
        info.afterRead = [](Scene&, Entity, void* c, const json&) {
            auto& t = *static_cast<TextComponent*>(c);
            if (!t.fontPath.empty()) t.font = AssetManager::loadFont(t.fontPath, t.fontSize);
        };
        info.menu("Görünüm", "Metin", "text", "text yazı font").entityIcon(40);
        info.animation("text", "Metin");
        out.push_back(std::move(info));
    }
    // ── Arayüz. Kutu stilleri (UIStyle) iç içe nesnedir: kancayla yazılır. ──
    const std::vector<EnumName> aligns = { { int(UIAlign::Begin), "begin" },
                                           { int(UIAlign::Center), "center" },
                                           { int(UIAlign::End), "end" } };
    out.push_back(describe<UIRectComponent>("UIRect", order += 10, {
        MYENGINE_FIELD(UIRectComponent, anchorMin, "anchorMin"),
        MYENGINE_FIELD(UIRectComponent, anchorMax, "anchorMax"),
        MYENGINE_FIELD(UIRectComponent, offsetMin, "offsetMin"),
        MYENGINE_FIELD(UIRectComponent, offsetMax, "offsetMax"),
        MYENGINE_FIELD(UIRectComponent, minSize, "minSize").clampOnLoad(0.f).ifNotDefault(),
        MYENGINE_FIELD(UIRectComponent, expandX, "expandX").ifNotDefault(),
        MYENGINE_FIELD(UIRectComponent, expandY, "expandY").ifNotDefault(),
        MYENGINE_FIELD(UIRectComponent, visible, "visible").ifNotDefault(),
        MYENGINE_FIELD(UIRectComponent, mouseFilter, "mouseFilter").names({
            { int(UIMouseFilter::Stop), "stop" }, { int(UIMouseFilter::Pass), "pass" },
            { int(UIMouseFilter::Ignore), "ignore" } }, "mouse filter").ifNotDefault(),
        MYENGINE_FIELD(UIRectComponent, autoFocus, "autoFocus").ifNotDefault(),
        MYENGINE_FIELD(UIRectComponent, tooltip, "tooltip").ifNotDefault(),
    }).menu("Arayüz", "Arayüz Yerleşimi", "ui-panel", "ui arayüz rect kutu çapa anchor").entityIcon(92));
    {
        ComponentInfo info = describe<UIPanelComponent>("UIPanel", order += 10, {});
        info.afterWrite = [](const void* c, json& out) {
            out["style"] = uiStyleToJson(static_cast<const UIPanelComponent*>(c)->style);
        };
        info.afterRead = [](Scene&, Entity, void* c, const json& object) {
            auto& p = *static_cast<UIPanelComponent*>(c);
            p.style = readUIStyle(object, "style", p.style, "entity.UIPanel");
        };
        info.menu("Arayüz", "Panel", "ui-panel", "ui panel zemin pencere kart").entityIcon(93);
        out.push_back(std::move(info));
    }
    out.push_back(describe<UILabelComponent>("UILabel", order += 10, {
        MYENGINE_FIELD(UILabelComponent, text, "text"),
        MYENGINE_FIELD(UILabelComponent, fontPath, "fontPath"),
        MYENGINE_FIELD(UILabelComponent, fontSize, "fontSize").clampOnLoad(1.f),
        MYENGINE_FIELD(UILabelComponent, color, "color"),
        MYENGINE_FIELD(UILabelComponent, hAlign, "hAlign").names(aligns, "alignment"),
        MYENGINE_FIELD(UILabelComponent, vAlign, "vAlign").names(aligns, "alignment"),
        MYENGINE_FIELD(UILabelComponent, wrap, "wrap"),
        MYENGINE_FIELD(UILabelComponent, rich, "rich").ifNotDefault(),
        MYENGINE_FIELD(UILabelComponent, fit, "fit").ifNotDefault(),
    }).menu("Arayüz", "Etiket", "text", "ui label etiket yazı").entityIcon(94));
    {
        ComponentInfo info = describe<UIImageComponent>("UIImage", order += 10, {
            MYENGINE_FIELD(UIImageComponent, texturePath, "texturePath"),
            MYENGINE_FIELD(UIImageComponent, color, "color"),
            MYENGINE_FIELD(UIImageComponent, keepAspect, "keepAspect"),
        });
        info.afterRead = [](Scene&, Entity, void* c, const json&) {
            auto& im = *static_cast<UIImageComponent*>(c);
            if (!im.texturePath.empty()) im.textureID = AssetManager::loadTexture(im.texturePath);
        };
        info.menu("Arayüz", "Arayüz Resmi", "ui-image", "ui image resim ikon logo").entityIcon(95);
        out.push_back(std::move(info));
    }
    {
        ComponentInfo info = describe<UIButtonComponent>("UIButton", order += 10, {
            MYENGINE_FIELD(UIButtonComponent, text, "text"),
            MYENGINE_FIELD(UIButtonComponent, fontPath, "fontPath"),
            MYENGINE_FIELD(UIButtonComponent, fontSize, "fontSize").clampOnLoad(1.f),
            MYENGINE_FIELD(UIButtonComponent, textColor, "textColor"),
            MYENGINE_FIELD(UIButtonComponent, focusColor, "focusColor"),
            MYENGINE_FIELD(UIButtonComponent, disabled, "disabled"),
            MYENGINE_FIELD(UIButtonComponent, toggleMode, "toggleMode"),
            MYENGINE_FIELD(UIButtonComponent, toggled, "toggled"),
            MYENGINE_FIELD(UIButtonComponent, clickSound, "clickSound").ifNotDefault(),
            MYENGINE_FIELD(UIButtonComponent, action, "action").ifNotDefault(),
        });
        info.afterWrite = [](const void* c, json& out) {
            const auto& b = *static_cast<const UIButtonComponent*>(c);
            out["normal"] = uiStyleToJson(b.normal);
            out["hover"] = uiStyleToJson(b.hover);
            out["pressed"] = uiStyleToJson(b.pressed);
            out["disabledStyle"] = uiStyleToJson(b.disabledStyle);
        };
        info.afterRead = [](Scene&, Entity, void* c, const json& object) {
            auto& b = *static_cast<UIButtonComponent*>(c);
            const std::string ctx = "entity.UIButton";
            b.normal = readUIStyle(object, "normal", b.normal, ctx);
            b.hover = readUIStyle(object, "hover", b.hover, ctx);
            b.pressed = readUIStyle(object, "pressed", b.pressed, ctx);
            b.disabledStyle = readUIStyle(object, "disabledStyle", b.disabledStyle, ctx);
        };
        info.menu("Arayüz", "Düğme", "ui-button", "ui button düğme buton tıkla").entityIcon(100);
        out.push_back(std::move(info));
    }
    {
        ComponentInfo info = describe<UIProgressBarComponent>("UIProgressBar", order += 10, {
            MYENGINE_FIELD(UIProgressBarComponent, value, "value"),
            MYENGINE_FIELD(UIProgressBarComponent, minValue, "min"),
            MYENGINE_FIELD(UIProgressBarComponent, maxValue, "max"),
            MYENGINE_FIELD(UIProgressBarComponent, fillColor, "fillColor"),
            MYENGINE_FIELD(UIProgressBarComponent, vertical, "vertical"),
            MYENGINE_FIELD(UIProgressBarComponent, showPercent, "showPercent"),
            MYENGINE_FIELD(UIProgressBarComponent, fontPath, "fontPath"),
            MYENGINE_FIELD(UIProgressBarComponent, fontSize, "fontSize").clampOnLoad(1.f),
            MYENGINE_FIELD(UIProgressBarComponent, textColor, "textColor"),
        });
        info.afterWrite = [](const void* c, json& out) {
            out["background"] = uiStyleToJson(static_cast<const UIProgressBarComponent*>(c)->background);
        };
        info.afterRead = [](Scene&, Entity, void* c, const json& object) {
            auto& pb = *static_cast<UIProgressBarComponent*>(c);
            pb.background = readUIStyle(object, "background", pb.background, "entity.UIProgressBar");
        };
        info.menu("Arayüz", "İlerleme Çubuğu", "ui-progress", "ui progress bar can yükleme çubuk").entityIcon(97);
        out.push_back(std::move(info));
    }
    out.push_back(describe<UISliderComponent>("UISlider", order += 10, {
        MYENGINE_FIELD(UISliderComponent, value, "value"),
        MYENGINE_FIELD(UISliderComponent, minValue, "min"),
        MYENGINE_FIELD(UISliderComponent, maxValue, "max"),
        MYENGINE_FIELD(UISliderComponent, step, "step").clampOnLoad(0.f),
        MYENGINE_FIELD(UISliderComponent, trackColor, "trackColor"),
        MYENGINE_FIELD(UISliderComponent, fillColor, "fillColor"),
        MYENGINE_FIELD(UISliderComponent, knobColor, "knobColor"),
        MYENGINE_FIELD(UISliderComponent, disabled, "disabled"),
    }).menu("Arayüz", "Kaydırıcı", "ui-slider", "ui slider kaydırıcı ses değer").entityIcon(99));
    out.push_back(describe<UICheckBoxComponent>("UICheckBox", order += 10, {
        MYENGINE_FIELD(UICheckBoxComponent, text, "text"),
        MYENGINE_FIELD(UICheckBoxComponent, fontPath, "fontPath"),
        MYENGINE_FIELD(UICheckBoxComponent, fontSize, "fontSize").clampOnLoad(1.f),
        MYENGINE_FIELD(UICheckBoxComponent, textColor, "textColor"),
        MYENGINE_FIELD(UICheckBoxComponent, boxColor, "boxColor"),
        MYENGINE_FIELD(UICheckBoxComponent, checkColor, "checkColor"),
        MYENGINE_FIELD(UICheckBoxComponent, checked, "checked"),
        MYENGINE_FIELD(UICheckBoxComponent, disabled, "disabled"),
    }).menu("Arayüz", "Onay Kutusu", "ui-check", "ui checkbox onay kutusu seçenek").entityIcon(98));
    {
        using Shape = GPUParticlesComponent::Shape;
        ComponentInfo info = describe<GPUParticlesComponent>("GPUParticles", order += 10, {
            MYENGINE_FIELD(GPUParticlesComponent, emitting, "emitting"),
            MYENGINE_FIELD(GPUParticlesComponent, amount, "amount").clampOnLoad(1.f, 200000.f),
            MYENGINE_FIELD(GPUParticlesComponent, lifetime, "lifetime").clampOnLoad(0.01f),
            MYENGINE_FIELD(GPUParticlesComponent, explosiveness, "explosiveness").clampOnLoad(0.f, 1.f),
            MYENGINE_FIELD(GPUParticlesComponent, oneShot, "oneShot"),
            MYENGINE_FIELD(GPUParticlesComponent, preprocess, "preprocess").clampOnLoad(0.f),
            MYENGINE_FIELD(GPUParticlesComponent, speedScale, "speedScale"),
            MYENGINE_FIELD(GPUParticlesComponent, seed, "seed"),
            MYENGINE_FIELD(GPUParticlesComponent, shape, "shape").names({ { int(Shape::Point), "point" },
                { int(Shape::Circle), "circle" }, { int(Shape::Box), "box" } }, "shape"),
            MYENGINE_FIELD(GPUParticlesComponent, extents, "extents"),
            MYENGINE_FIELD(GPUParticlesComponent, direction, "direction"),
            MYENGINE_FIELD(GPUParticlesComponent, spread, "spread"),
            MYENGINE_FIELD(GPUParticlesComponent, speedMin, "speedMin"),
            MYENGINE_FIELD(GPUParticlesComponent, speedMax, "speedMax"),
            MYENGINE_FIELD(GPUParticlesComponent, gravity, "gravity"),
            MYENGINE_FIELD(GPUParticlesComponent, damping, "damping").clampOnLoad(0.f),
            MYENGINE_FIELD(GPUParticlesComponent, spinMin, "spinMin"),
            MYENGINE_FIELD(GPUParticlesComponent, spinMax, "spinMax"),
            MYENGINE_FIELD(GPUParticlesComponent, alignToVelocity, "alignToVelocity"),
            MYENGINE_FIELD(GPUParticlesComponent, sizeStart, "sizeStart"),
            MYENGINE_FIELD(GPUParticlesComponent, sizeEnd, "sizeEnd"),
            MYENGINE_FIELD(GPUParticlesComponent, sizeRandom, "sizeRandom").clampOnLoad(0.f, 1.f),
            MYENGINE_FIELD(GPUParticlesComponent, aspect, "aspect").clampOnLoad(0.01f, 100.f),
            MYENGINE_FIELD(GPUParticlesComponent, colorStart, "colorStart"),
            MYENGINE_FIELD(GPUParticlesComponent, colorEnd, "colorEnd"),
            MYENGINE_FIELD(GPUParticlesComponent, texturePath, "texturePath"),
            MYENGINE_FIELD(GPUParticlesComponent, layer, "layer").clampOnLoad(0.f, 15.f),
            MYENGINE_FIELD(GPUParticlesComponent, blend, "blend").names(blendNames(), "blend mode"),
            MYENGINE_FIELD(GPUParticlesComponent, unshaded, "unshaded"),
            MYENGINE_FIELD(GPUParticlesComponent, preview, "preview"),
        });
        info.afterRead = [](Scene&, Entity, void* c, const json&) {
            auto& gp = *static_cast<GPUParticlesComponent*>(c);
            if (!gp.texturePath.empty()) gp.textureID = AssetManager::loadTexture(gp.texturePath);
        };
        info.menu("Görünüm", "GPU Parçacıkları", "spark",
                  "gpu particles parçacık yağmur kar ateş patlama binlerce").entityIcon(50);
        out.push_back(std::move(info));
    }
    {
        ComponentInfo info = describe<AnimationPlayerComponent>("AnimationPlayer", order += 10, {
            MYENGINE_FIELD(AnimationPlayerComponent, autoplay, "autoplay"),
            MYENGINE_FIELD(AnimationPlayerComponent, speed, "speed"),
        });
        info.afterWrite = [](const void* c, json& out) {
            out["animations"] = animationsToJson(static_cast<const AnimationPlayerComponent*>(c)->animations);
        };
        info.afterRead = [](Scene&, Entity, void* c, const json& object) {
            readAnimations(object, static_cast<AnimationPlayerComponent*>(c)->animations);
        };
        info.menu("Görünüm", "Animasyon Oynatıcı", "play",
                  "animation player zaman çizelgesi timeline anahtar kare keyframe");
        out.push_back(std::move(info));
    }
    out.push_back(describe<UILineEditComponent>("UILineEdit", order += 10, {
        MYENGINE_FIELD(UILineEditComponent, text, "text"),
        MYENGINE_FIELD(UILineEditComponent, placeholder, "placeholder"),
        MYENGINE_FIELD(UILineEditComponent, fontPath, "fontPath"),
        MYENGINE_FIELD(UILineEditComponent, fontSize, "fontSize").clampOnLoad(1.f),
        MYENGINE_FIELD(UILineEditComponent, textColor, "textColor").ifNotDefault(),
        MYENGINE_FIELD(UILineEditComponent, placeholderColor, "placeholderColor").ifNotDefault(),
        MYENGINE_FIELD(UILineEditComponent, boxColor, "boxColor").ifNotDefault(),
        MYENGINE_FIELD(UILineEditComponent, borderColor, "borderColor").ifNotDefault(),
        MYENGINE_FIELD(UILineEditComponent, focusColor, "focusColor").ifNotDefault(),
        MYENGINE_FIELD(UILineEditComponent, cornerRadius, "cornerRadius").clampOnLoad(0.f).ifNotDefault(),
        MYENGINE_FIELD(UILineEditComponent, maxLength, "maxLength").clampOnLoad(0.f).ifNotDefault(),
        MYENGINE_FIELD(UILineEditComponent, secret, "secret").ifNotDefault(),
        MYENGINE_FIELD(UILineEditComponent, disabled, "disabled").ifNotDefault(),
    }).menu("Arayüz", "Metin Kutusu", "text", "ui line edit input metin kutusu yazı girişi isim parola").entityIcon(98));
    out.push_back(describe<UIThemeComponent>("UITheme", order += 10, {
        MYENGINE_FIELD(UIThemeComponent, themePath, "themePath"),
    }).menu("Arayüz", "Arayüz Teması", "ui-panel", "ui theme tema stil görünüm yazı tipi renk").entityIcon(91));
    out.push_back(describe<UIDropdownComponent>("UIDropdown", order += 10, {
        MYENGINE_FIELD(UIDropdownComponent, items, "items"),
        MYENGINE_FIELD(UIDropdownComponent, selected, "selected"),
        MYENGINE_FIELD(UIDropdownComponent, fontPath, "fontPath"),
        MYENGINE_FIELD(UIDropdownComponent, fontSize, "fontSize").clampOnLoad(1.f),
        MYENGINE_FIELD(UIDropdownComponent, textColor, "textColor").ifNotDefault(),
        MYENGINE_FIELD(UIDropdownComponent, boxColor, "boxColor").ifNotDefault(),
        MYENGINE_FIELD(UIDropdownComponent, hoverColor, "hoverColor").ifNotDefault(),
        MYENGINE_FIELD(UIDropdownComponent, listColor, "listColor").ifNotDefault(),
        MYENGINE_FIELD(UIDropdownComponent, highlightColor, "highlightColor").ifNotDefault(),
        MYENGINE_FIELD(UIDropdownComponent, cornerRadius, "cornerRadius").clampOnLoad(0.f).ifNotDefault(),
        MYENGINE_FIELD(UIDropdownComponent, disabled, "disabled").ifNotDefault(),
    }).menu("Arayüz", "Açılır Liste", "ui-button", "ui dropdown option açılır liste seçenek zorluk").entityIcon(98));
    out.push_back(describe<UITabsComponent>("UITabs", order += 10, {
        MYENGINE_FIELD(UITabsComponent, current, "current").ifNotDefault(),
        MYENGINE_FIELD(UITabsComponent, fontPath, "fontPath"),
        MYENGINE_FIELD(UITabsComponent, fontSize, "fontSize").clampOnLoad(1.f),
        MYENGINE_FIELD(UITabsComponent, textColor, "textColor").ifNotDefault(),
        MYENGINE_FIELD(UITabsComponent, tabColor, "tabColor").ifNotDefault(),
        MYENGINE_FIELD(UITabsComponent, activeColor, "activeColor").ifNotDefault(),
        MYENGINE_FIELD(UITabsComponent, hoverColor, "hoverColor").ifNotDefault(),
        MYENGINE_FIELD(UITabsComponent, tabHeight, "tabHeight").clampOnLoad(8.f).ifNotDefault(),
    }).menu("Arayüz", "Sekmeler", "ui-layout", "ui tabs sekme sayfa tab container ayarlar").entityIcon(96));
    out.push_back(describe<UIScrollComponent>("UIScroll", order += 10, {
        MYENGINE_FIELD(UIScrollComponent, vertical, "vertical"),
        MYENGINE_FIELD(UIScrollComponent, horizontal, "horizontal"),
        MYENGINE_FIELD(UIScrollComponent, wheelStep, "wheelStep").clampOnLoad(1.f).ifNotDefault(),
        MYENGINE_FIELD(UIScrollComponent, barWidth, "barWidth").clampOnLoad(0.f).ifNotDefault(),
        MYENGINE_FIELD(UIScrollComponent, barColor, "barColor").ifNotDefault(),
        MYENGINE_FIELD(UIScrollComponent, followFocus, "followFocus").ifNotDefault(),
    }).menu("Arayüz", "Kaydırma Kutusu", "ui-layout", "ui scroll kaydır liste kaydırma kutusu").entityIcon(97));
    {
        using Type = UIContainerComponent::Type;
        out.push_back(describe<UIContainerComponent>("UIContainer", order += 10, {
            MYENGINE_FIELD(UIContainerComponent, type, "type").names({ { int(Type::VBox), "vbox" },
                { int(Type::HBox), "hbox" }, { int(Type::Grid), "grid" },
                { int(Type::Center), "center" }, { int(Type::Margin), "margin" } }, "container type"),
            MYENGINE_FIELD(UIContainerComponent, spacing, "spacing").clampOnLoad(0.f),
            MYENGINE_FIELD(UIContainerComponent, padding, "padding").clampOnLoad(0.f),
            MYENGINE_FIELD(UIContainerComponent, columns, "columns").clampOnLoad(1.f),
            MYENGINE_FIELD(UIContainerComponent, align, "align").names(aligns, "alignment"),
        }).menu("Arayüz", "Kapsayıcı", "ui-layout", "ui container vbox hbox grid kutu dizi").entityIcon(96));
    }
    out.push_back(describe<AudioSourceComponent>("AudioSource", order += 10, {
        MYENGINE_FIELD(AudioSourceComponent, filePath, "filePath"),
        MYENGINE_FIELD(AudioSourceComponent, volume, "volume").animatable("Ses düzeyi", 0.f),
        MYENGINE_FIELD(AudioSourceComponent, loop, "loop"),
        MYENGINE_FIELD(AudioSourceComponent, playOnStart, "playOnStart"),
        MYENGINE_FIELD(AudioSourceComponent, bus, "bus").names({
            { int(AudioBus::Master), "master" }, { int(AudioBus::Music), "music" },
            { int(AudioBus::SFX), "sfx" }, { int(AudioBus::UI), "ui" },
            { int(AudioBus::Ambient), "ambient" } }, "audio bus").ifNotDefault(),
        MYENGINE_FIELD(AudioSourceComponent, positional, "positional").ifNotDefault(),
        MYENGINE_FIELD(AudioSourceComponent, minDistance, "minDistance").ifNotDefault().clampOnLoad(0.f),
        MYENGINE_FIELD(AudioSourceComponent, maxDistance, "maxDistance").ifNotDefault().clampOnLoad(0.f),
    }).menu("Ses", "Ses Kaynağı", "sound", "audio sound müzik").entityIcon(5).animation("audio", "Ses"));
    out.push_back(describe<RigidBodyComponent>("RigidBody", order += 10, {
        MYENGINE_FIELD(RigidBodyComponent, type, "type").names({
            { int(RigidBodyComponent::BodyType::Static), "Static" },
            { int(RigidBodyComponent::BodyType::Dynamic), "Dynamic" },
            { int(RigidBodyComponent::BodyType::Kinematic), "Kinematic" } }, "body type"),
        MYENGINE_FIELD(RigidBodyComponent, gravityScale, "gravityScale"),
        MYENGINE_FIELD(RigidBodyComponent, fixedRotation, "fixedRotation"),
        MYENGINE_FIELD(RigidBodyComponent, linearDamping, "linearDamping"),
        MYENGINE_FIELD(RigidBodyComponent, angularDamping, "angularDamping"),
        MYENGINE_FIELD(RigidBodyComponent, bullet, "bullet"),
        MYENGINE_FIELD(RigidBodyComponent, canSleep, "canSleep"),
    }).menu("Fizik", "Fizik Gövdesi", "box", "rigidbody physics gövde"));
    out.push_back(describe<BoxColliderComponent>("BoxCollider", order += 10, {
        MYENGINE_FIELD(BoxColliderComponent, offset, "offset"),
        MYENGINE_FIELD(BoxColliderComponent, size, "size"),
        MYENGINE_FIELD(BoxColliderComponent, density, "density"),
        MYENGINE_FIELD(BoxColliderComponent, friction, "friction"),
        MYENGINE_FIELD(BoxColliderComponent, restitution, "restitution"),
        MYENGINE_FIELD(BoxColliderComponent, isSensor, "isSensor"),
        MYENGINE_FIELD(BoxColliderComponent, categoryBits, "category"),
        MYENGINE_FIELD(BoxColliderComponent, maskBits, "mask"),
        MYENGINE_FIELD(BoxColliderComponent, oneWay, "oneWay").ifNotDefault(),
    }).menu("Fizik", "Kutu Çarpıştırıcı", "box", "box collider çarpışma"));
    out.push_back(describe<CircleColliderComponent>("CircleCollider", order += 10, {
        MYENGINE_FIELD(CircleColliderComponent, offset, "offset"),
        MYENGINE_FIELD(CircleColliderComponent, radius, "radius"),
        MYENGINE_FIELD(CircleColliderComponent, density, "density"),
        MYENGINE_FIELD(CircleColliderComponent, friction, "friction"),
        MYENGINE_FIELD(CircleColliderComponent, restitution, "restitution"),
        MYENGINE_FIELD(CircleColliderComponent, isSensor, "isSensor"),
        MYENGINE_FIELD(CircleColliderComponent, categoryBits, "category"),
        MYENGINE_FIELD(CircleColliderComponent, maskBits, "mask"),
    }).menu("Fizik", "Daire Çarpıştırıcı", "crosshair", "circle collider çarpışma"));
    out.push_back(describe<CapsuleColliderComponent>("CapsuleCollider", order += 10, {
        MYENGINE_FIELD(CapsuleColliderComponent, offset, "offset"),
        MYENGINE_FIELD(CapsuleColliderComponent, radius, "radius"),
        MYENGINE_FIELD(CapsuleColliderComponent, height, "height"),
        MYENGINE_FIELD(CapsuleColliderComponent, horizontal, "horizontal"),
        MYENGINE_FIELD(CapsuleColliderComponent, density, "density"),
        MYENGINE_FIELD(CapsuleColliderComponent, friction, "friction"),
        MYENGINE_FIELD(CapsuleColliderComponent, restitution, "restitution"),
        MYENGINE_FIELD(CapsuleColliderComponent, isSensor, "isSensor"),
        MYENGINE_FIELD(CapsuleColliderComponent, categoryBits, "category"),
        MYENGINE_FIELD(CapsuleColliderComponent, maskBits, "mask"),
    }).menu("Fizik", "Kapsül Çarpıştırıcı", "capsule", "capsule kapsül karakter collider çarpışma"));
    out.push_back(describe<PolygonColliderComponent>("PolygonCollider", order += 10, {
        MYENGINE_FIELD(PolygonColliderComponent, points, "points"),
        MYENGINE_FIELD(PolygonColliderComponent, density, "density"),
        MYENGINE_FIELD(PolygonColliderComponent, friction, "friction"),
        MYENGINE_FIELD(PolygonColliderComponent, restitution, "restitution"),
        MYENGINE_FIELD(PolygonColliderComponent, isSensor, "isSensor"),
        MYENGINE_FIELD(PolygonColliderComponent, oneWay, "oneWay"),
        MYENGINE_FIELD(PolygonColliderComponent, categoryBits, "category"),
        MYENGINE_FIELD(PolygonColliderComponent, maskBits, "mask"),
    }).menu("Fizik", "Çokgen Çarpıştırıcı", "polygon", "polygon çokgen collider çarpışma şekil"));
    out.push_back(describe<ChainColliderComponent>("ChainCollider", order += 10, {
        MYENGINE_FIELD(ChainColliderComponent, points, "points"),
        MYENGINE_FIELD(ChainColliderComponent, closed, "closed"),
        MYENGINE_FIELD(ChainColliderComponent, friction, "friction"),
        MYENGINE_FIELD(ChainColliderComponent, restitution, "restitution"),
        MYENGINE_FIELD(ChainColliderComponent, oneWay, "oneWay"),
        MYENGINE_FIELD(ChainColliderComponent, categoryBits, "category"),
        MYENGINE_FIELD(ChainColliderComponent, maskBits, "mask"),
    }).menu("Fizik", "Kenar Çarpıştırıcı", "line", "chain edge kenar zincir arazi zemin collider"));
    out.push_back(describe<NavigationAgentComponent>("NavigationAgent", order += 10, {
        MYENGINE_FIELD(NavigationAgentComponent, speed, "speed"),
        MYENGINE_FIELD(NavigationAgentComponent, arriveDistance, "arriveDistance"),
        MYENGINE_FIELD(NavigationAgentComponent, repathInterval, "repathInterval"),
        MYENGINE_FIELD(NavigationAgentComponent, autoMove, "autoMove"),
        MYENGINE_FIELD(NavigationAgentComponent, followTarget, "followTarget"),
        MYENGINE_FIELD(NavigationAgentComponent, avoidance, "avoidance").ifNotDefault(),
        MYENGINE_FIELD(NavigationAgentComponent, radius, "radius").ifNotDefault().clampOnLoad(0.f),
    }).menu("Davranış", "Yol Bulma Ajanı", "move", "navigation yol bulma pathfinding ajan kovala takip a*"));
    out.push_back(describe<NavigationObstacleComponent>("NavigationObstacle", order += 10, {
        MYENGINE_FIELD(NavigationObstacleComponent, size, "size"),
        MYENGINE_FIELD(NavigationObstacleComponent, radius, "radius").ifNotDefault().clampOnLoad(0.f),
        MYENGINE_FIELD(NavigationObstacleComponent, enabled, "enabled").ifNotDefault(),
    }).menu("Davranış", "Yol Bulma Engeli", "box", "navigation obstacle engel yol bulma kapı sandık"));
    out.push_back(describe<PersistComponent>("Persist", order += 10, {
        MYENGINE_FIELD(PersistComponent, id, "id").ifNotDefault(),
        MYENGINE_FIELD(PersistComponent, transform, "transform").ifNotDefault(),
        MYENGINE_FIELD(PersistComponent, components, "components").ifNotDefault(),
        MYENGINE_FIELD(PersistComponent, removal, "removal").ifNotDefault(),
    }).menu("Davranış", "Kalıcı (kayda girer)", "box", "persist save kayıt kalıcı sandık kapı toplanan altın"));
    {
        ComponentInfo info = describe<Path2DComponent>("Path2D", order += 10, {
            MYENGINE_FIELD(Path2DComponent, points, "points"),
            MYENGINE_FIELD(Path2DComponent, closed, "closed").ifNotDefault(),
            MYENGINE_FIELD(Path2DComponent, smooth, "smooth").ifNotDefault(),
        });
        // Bezier tutamaçları (C3.3): yalnız varsa, nokta başına [giriş.x, giriş.y, çıkış.x, çıkış.y].
        info.afterWrite = [](const void* c, json& out) {
            const auto& path = *static_cast<const Path2DComponent*>(c);
            if (!path.hasHandles()) return;
            json handles = json::array();
            for (const glm::vec4& h : path.handles) handles.push_back(vec4ToJson(h));
            out["handles"] = std::move(handles);
        };
        info.afterRead = [](Scene&, Entity, void* c, const json& object) {
            auto& path = *static_cast<Path2DComponent*>(c);
            const auto it = object.find("handles");
            if (it == object.end()) return;
            if (!it->is_array()) schemaError("entity.Path2D.handles", "expected an array");
            for (size_t i = 0; i < it->size(); ++i)
                path.handles.push_back(readVector<4>((*it)[i], "entity.Path2D.handles[" + std::to_string(i) + "]"));
            if (path.handles.size() != path.points.size()) path.handles.clear();   // eşleşmeyen: düz/yumuşak yol
        };
        info.menu("Davranış", "Yol", "line", "path yol rota devriye eğri hareketli platform ray");
        out.push_back(std::move(info));
    }
    {
        using EndMode = PathFollow2DComponent::EndMode;
        out.push_back(describe<PathFollow2DComponent>("PathFollow2D", order += 10, {
            MYENGINE_FIELD(PathFollow2DComponent, progress, "progress").animatable("Yol ilerlemesi"),
            MYENGINE_FIELD(PathFollow2DComponent, speed, "speed"),
            MYENGINE_FIELD(PathFollow2DComponent, endMode, "endMode").names({
                { int(EndMode::Loop), "loop" }, { int(EndMode::PingPong), "pingPong" },
                { int(EndMode::Stop), "stop" } }, "path end mode").ifNotDefault(),
            MYENGINE_FIELD(PathFollow2DComponent, rotate, "rotate").ifNotDefault(),
            MYENGINE_FIELD(PathFollow2DComponent, offset, "offset").ifNotDefault(),
            MYENGINE_FIELD(PathFollow2DComponent, path, "path").ifNotDefault(),
        }).menu("Davranış", "Yol Takipçisi", "move", "path follow yol takip rota devriye platform ilerle")
          .animation("path", "Yol"));
    }
    // İki kemikli IK: üst kemik nesnesine eklenir, zincir sahne ağacından okunur.
    out.push_back(describe<TwoBoneIKComponent>("TwoBoneIK", order += 10, {
        MYENGINE_FIELD(TwoBoneIKComponent, target, "target").ifNotDefault(),
        MYENGINE_FIELD(TwoBoneIKComponent, targetPosition, "targetPosition").animatable("IK hedefi"),
        MYENGINE_FIELD(TwoBoneIKComponent, joint, "joint").ifNotDefault(),
        MYENGINE_FIELD(TwoBoneIKComponent, tip, "tip").ifNotDefault(),
        MYENGINE_FIELD(TwoBoneIKComponent, flip, "flip").ifNotDefault(),
        MYENGINE_FIELD(TwoBoneIKComponent, weight, "weight").clampOnLoad(0.f, 1.f).animatable("IK ağırlığı"),
        MYENGINE_FIELD(TwoBoneIKComponent, enabled, "enabled").ifNotDefault(),
    }).menu("Davranış", "İki kemikli IK (kol/bacak)", "joint",
            "ik inverse kinematics ters kinematik kol bacak kemik iskelet uzan hedef skeleton bone")
      .animation("ik", "IK"));
    out.push_back(describe<CharacterBodyComponent>("CharacterBody", order += 10, {
        MYENGINE_FIELD(CharacterBodyComponent, gravityScale, "gravityScale"),
        MYENGINE_FIELD(CharacterBodyComponent, floorMaxAngle, "floorMaxAngle"),
        MYENGINE_FIELD(CharacterBodyComponent, floorSnap, "floorSnap"),
        MYENGINE_FIELD(CharacterBodyComponent, stopOnSlope, "stopOnSlope"),
        MYENGINE_FIELD(CharacterBodyComponent, pushForce, "pushForce"),
    }).menu("Fizik", "Karakter Gövdesi", "capsule", "character karakter oyuncu move slide yürüme platform"));
    {
        using T = JointComponent::Type;
        out.push_back(describe<JointComponent>("Joint", order += 10, {
            MYENGINE_FIELD(JointComponent, type, "type").names({ { int(T::Pin), "pin" },
                { int(T::Spring), "spring" }, { int(T::Rope), "rope" }, { int(T::Slider), "slider" },
                { int(T::Weld), "weld" }, { int(T::Wheel), "wheel" } }, "joint type"),
            MYENGINE_FIELD(JointComponent, connectedTo, "connectedTo"),
            MYENGINE_FIELD(JointComponent, anchor, "anchor"),
            MYENGINE_FIELD(JointComponent, connectedAnchor, "connectedAnchor"),
            MYENGINE_FIELD(JointComponent, collideConnected, "collideConnected"),
            MYENGINE_FIELD(JointComponent, useLimits, "useLimits"),
            MYENGINE_FIELD(JointComponent, lower, "lower"),
            MYENGINE_FIELD(JointComponent, upper, "upper"),
            MYENGINE_FIELD(JointComponent, motor, "motor"),
            MYENGINE_FIELD(JointComponent, motorSpeed, "motorSpeed"),
            MYENGINE_FIELD(JointComponent, maxMotorForce, "maxMotorForce"),
            MYENGINE_FIELD(JointComponent, length, "length"),
            MYENGINE_FIELD(JointComponent, stiffness, "stiffness"),
            MYENGINE_FIELD(JointComponent, damping, "damping"),
            MYENGINE_FIELD(JointComponent, axis, "axis"),
        }).menu("Fizik", "Eklem", "joint", "joint eklem menteşe yay ip ray tekerlek kaynak"));
    }
    out.push_back(describe<JointChainComponent>("JointChain", order += 10, {
        MYENGINE_FIELD(JointChainComponent, end, "end"),
        MYENGINE_FIELD(JointChainComponent, links, "links").clampOnLoad(1.f, 200.f),
        MYENGINE_FIELD(JointChainComponent, slack, "slack").clampOnLoad(0.f, 2.f),
        MYENGINE_FIELD(JointChainComponent, thickness, "thickness").clampOnLoad(1.f),
        MYENGINE_FIELD(JointChainComponent, density, "density").clampOnLoad(0.f),
        MYENGINE_FIELD(JointChainComponent, startAttach, "startAttach").ifNotDefault(),
        MYENGINE_FIELD(JointChainComponent, endAttach, "endAttach").ifNotDefault(),
        MYENGINE_FIELD(JointChainComponent, endFree, "endFree"),
        MYENGINE_FIELD(JointChainComponent, linkTexture, "linkTexture").ifNotDefault(),
        MYENGINE_FIELD(JointChainComponent, linkPrefab, "linkPrefab").ifNotDefault(),
        MYENGINE_FIELD(JointChainComponent, line, "line"),
        MYENGINE_FIELD(JointChainComponent, lineWidth, "lineWidth").clampOnLoad(0.f),
        MYENGINE_FIELD(JointChainComponent, lineColor, "lineColor"),
        MYENGINE_FIELD(JointChainComponent, layer, "layer"),
    }).menu("Fizik", "Zincir / İp köprü", "joint", "chain rope bridge zincir ip köprü halka sarkaç"));
    {
        // Aralık dışı değerler düzeltilir: tek bir alan bütün sahneyi açılmaz yapmasın.
        ComponentInfo info = describe<SpriteAnimationComponent>("SpriteAnimation", order += 10, {
            MYENGINE_FIELD(SpriteAnimationComponent, frameCount, "frameCount").clampOnLoad(1.f),
            MYENGINE_FIELD(SpriteAnimationComponent, currentFrame, "currentFrame"),
            MYENGINE_FIELD(SpriteAnimationComponent, fps, "fps").clampOnLoad(0.f),
            MYENGINE_FIELD(SpriteAnimationComponent, loop, "loop"),
            MYENGINE_FIELD(SpriteAnimationComponent, playing, "playing"),
            MYENGINE_FIELD(SpriteAnimationComponent, columns, "columns").clampOnLoad(1.f),
            MYENGINE_FIELD(SpriteAnimationComponent, rows, "rows").clampOnLoad(1.f),
            MYENGINE_FIELD(SpriteAnimationComponent, clip, "clip").ifNotDefault(),
            MYENGINE_FIELD(SpriteAnimationComponent, margin, "margin").clampOnLoad(0.f).ifNotDefault(),
            MYENGINE_FIELD(SpriteAnimationComponent, spacing, "spacing").clampOnLoad(0.f).ifNotDefault(),
        });
        // Adlı klipler (C0-2): klipsiz bileşende anahtar yazılmaz.
        info.afterWrite = [](const void* c, json& out) {
            const auto& a = *static_cast<const SpriteAnimationComponent*>(c);
            if (a.clips.empty()) return;
            json clips = json::array();
            for (const SpriteClip& clip : a.clips)
                clips.push_back({ {"name", clip.name}, {"frames", clip.frames},
                                  {"fps", clip.fps}, {"loop", clip.loop} });
            out["clips"] = std::move(clips);
        };
        info.afterRead = [](Scene&, Entity, void* c, const json& object) {
            auto& a = *static_cast<SpriteAnimationComponent*>(c);
            a.currentFrame = std::clamp(a.currentFrame, 0, a.frameCount - 1);
            a.clips.clear();
            const auto it = object.find("clips");
            if (it == object.end()) return;
            if (!it->is_array()) schemaError("entity.SpriteAnimation.clips", "expected an array");
            for (const json& jc : *it) {
                const std::string ctx = "entity.SpriteAnimation.clips";
                requireObject(jc, ctx);
                SpriteClip clip;
                clip.name = readString(jc, "name", clip.name, ctx);
                clip.frames = readIntArray(jc, "frames", ctx);
                for (int& f : clip.frames) f = std::max(0, f);
                clip.fps = std::max(0.f, readFloat(jc, "fps", clip.fps, ctx));
                clip.loop = readBool(jc, "loop", clip.loop, ctx);
                a.clips.push_back(std::move(clip));
            }
        };
        info.menu("Görünüm", "Animasyon", "play", "animation sprite sheet kare");
        out.push_back(std::move(info));
    }
    {
        // Özel kancalar: ad zorunlu, özellikler türünü dosyadan alır.
        ComponentInfo info = describe<NativeScriptComponent>("Script", order += 10, {});
        info.write = &writeScript;
        info.read = &readScript;
        info.menu("Davranış", "Script", "code", "script kod davranış");
        out.push_back(std::move(info));
    }
    {
        // Karolar alan tanımına sığmaz: boyu haritanın boyutuna uydurulur.
        ComponentInfo info = describe<TilemapComponent>("Tilemap", order += 10, {
            MYENGINE_FIELD(TilemapComponent, tilesetPath, "tilesetPath"),
            MYENGINE_FIELD(TilemapComponent, tilesetColumns, "tilesetColumns").clampOnLoad(1.f),
            MYENGINE_FIELD(TilemapComponent, tilesetRows, "tilesetRows").clampOnLoad(1.f),
            MYENGINE_FIELD(TilemapComponent, width, "width").clampOnLoad(1.f),
            MYENGINE_FIELD(TilemapComponent, height, "height").clampOnLoad(1.f),
            MYENGINE_FIELD(TilemapComponent, cellSize, "cellSize"),
            MYENGINE_FIELD(TilemapComponent, layer, "layer"),
            MYENGINE_FIELD(TilemapComponent, tint, "tint"),
            MYENGINE_FIELD(TilemapComponent, generateColliders, "generateColliders"),
            MYENGINE_FIELD(TilemapComponent, filter, "filter").names(filterNames(), "texture filter").ifNotDefault(),
            MYENGINE_FIELD(TilemapComponent, castShadows, "castShadows").ifNotDefault(),
        });
        info.afterWrite = [](const void* c, json& out) {
            out["tiles"] = static_cast<const TilemapComponent*>(c)->tiles;   // vector<int> → JSON dizisi
        };
        info.afterRead = [](Scene&, Entity e, void* c, const json& object) {
            auto& tm = *static_cast<TilemapComponent*>(c);
            constexpr std::size_t maxTileCount = 16u * 1024u * 1024u;
            if (tm.cellSize <= 0.f) tm.cellSize = 32.f;
            const auto tileCount = static_cast<std::size_t>(tm.width)
                                 * static_cast<std::size_t>(tm.height);
            if (tileCount > maxTileCount)
                schemaError("entity.Tilemap", "tile count exceeds safety limit");

            tm.tiles = readIntArray(object, "tiles", "entity.Tilemap");
            // Boş dizi "henüz boyanmamış harita"dır. Boyu uymayan dizi (elle
            // düzenlenmiş dosya) kırpılır ya da boş hücrelerle tamamlanır.
            if (!tm.tiles.empty() && tm.tiles.size() != tileCount)
                LOG_WARN("Tilemap '" << e.getComponent<TagComponent>().name << "': hücre sayısı " << tm.tiles.size()
                         << ", beklenen " << tileCount << " — fazlası atıldı / eksiği boş");
            tm.tiles.resize(tileCount, 0);
            if (!tm.tilesetPath.empty())
                tm.tilesetTexture = AssetManager::loadTexture(tm.tilesetPath);
        };
        info.menu("Efekt ve harita", "Tilemap", "grid", "tilemap karo harita").entityIcon(70);
        out.push_back(std::move(info));
    }
    {
        ComponentInfo info = describe<ParticleEmitterComponent>("ParticleEmitter", order += 10, {
            MYENGINE_FIELD(ParticleEmitterComponent, emitting, "emitting"),
            MYENGINE_FIELD(ParticleEmitterComponent, emissionRate, "emissionRate").clampOnLoad(0.f),
            MYENGINE_FIELD(ParticleEmitterComponent, maxParticles, "maxParticles").clampOnLoad(0.f, 1000000.f),
            MYENGINE_FIELD(ParticleEmitterComponent, spawnRadius, "spawnRadius"),
            MYENGINE_FIELD(ParticleEmitterComponent, lifeMin, "lifeMin").clampOnLoad(0.f),
            MYENGINE_FIELD(ParticleEmitterComponent, lifeMax, "lifeMax"),
            MYENGINE_FIELD(ParticleEmitterComponent, velMin, "velMin"),
            MYENGINE_FIELD(ParticleEmitterComponent, velMax, "velMax"),
            MYENGINE_FIELD(ParticleEmitterComponent, gravity, "gravity"),
            MYENGINE_FIELD(ParticleEmitterComponent, sizeStart, "sizeStart"),
            MYENGINE_FIELD(ParticleEmitterComponent, sizeEnd, "sizeEnd"),
            MYENGINE_FIELD(ParticleEmitterComponent, colorStart, "colorStart"),
            MYENGINE_FIELD(ParticleEmitterComponent, colorEnd, "colorEnd"),
            MYENGINE_FIELD(ParticleEmitterComponent, texturePath, "texturePath"),
            MYENGINE_FIELD(ParticleEmitterComponent, layer, "layer"),
            MYENGINE_FIELD(ParticleEmitterComponent, preview, "preview"),
            MYENGINE_FIELD(ParticleEmitterComponent, autoDestroy, "autoDestroy"),
            MYENGINE_FIELD(ParticleEmitterComponent, blend, "blend").names(blendNames(), "blend mode").ifNotDefault(),
            MYENGINE_FIELD(ParticleEmitterComponent, unshaded, "unshaded").ifNotDefault(),
        });
        info.afterRead = [](Scene&, Entity, void* c, const json&) {
            auto& p = *static_cast<ParticleEmitterComponent*>(c);
            p.lifeMax = std::max(p.lifeMin, p.lifeMax);
            if (!p.texturePath.empty()) p.textureID = AssetManager::loadTexture(p.texturePath);
        };
        info.menu("Efekt ve harita", "Parçacık Yayıcı", "spark", "particle efekt ateş").entityIcon(50);
        out.push_back(std::move(info));
    }
    {
        // Animasyon durum makinesi (C3.2): geçişler durum adlarıyla yazılır ("*" = herhangi biri).
        ComponentInfo info = describe<AnimationTreeComponent>("AnimationTree", order += 10, {
            MYENGINE_FIELD(AnimationTreeComponent, start, "start"),
            MYENGINE_FIELD(AnimationTreeComponent, active, "active").ifNotDefault(),
        });
        info.afterWrite = [](const void* c, json& out) {
            const auto& tree = *static_cast<const AnimationTreeComponent*>(c);
            json params = json::array(), states = json::array(), transitions = json::array();
            for (const AnimParam& p : tree.params)
                params.push_back({ {"name", p.name}, {"type", animParamTypeName(p.type)}, {"value", p.value} });
            for (const AnimState& st : tree.states) {
                json js = { {"name", st.name}, {"animation", st.animation}, {"pos", vec2ToJson(st.position)} };
                if (st.speed != 1.f) js["speed"] = st.speed;
                if (!st.blendParam.empty()) {
                    json points = json::array();
                    for (const AnimBlendPoint& bp : st.points) points.push_back({ {"at", bp.at}, {"animation", bp.animation} });
                    js["blend"] = st.blendParam;
                    js["points"] = std::move(points);
                }
                states.push_back(std::move(js));
            }
            auto stateName = [&](int i) -> std::string {
                return i >= 0 && i < static_cast<int>(tree.states.size()) ? tree.states[static_cast<size_t>(i)].name : "*";
            };
            for (const AnimTransition& tr : tree.transitions) {
                if (tr.to < 0 || tr.to >= static_cast<int>(tree.states.size())) continue;
                json conditions = json::array();
                for (const AnimCondition& cond : tr.conditions) {
                    json jc = { {"param", cond.param}, {"op", animCompareName(cond.op)} };
                    if (cond.op != AnimCompare::IsTrue && cond.op != AnimCompare::IsFalse) jc["value"] = cond.value;
                    conditions.push_back(std::move(jc));
                }
                json jt = { {"from", stateName(tr.from)}, {"to", stateName(tr.to)}, {"fade", tr.fade} };
                if (!conditions.empty()) jt["conditions"] = std::move(conditions);
                if (tr.atEnd) jt["atEnd"] = true;
                transitions.push_back(std::move(jt));
            }
            out["params"] = std::move(params);
            out["states"] = std::move(states);
            out["transitions"] = std::move(transitions);
        };
        info.afterRead = [](Scene&, Entity, void* c, const json& object) {
            auto& tree = *static_cast<AnimationTreeComponent*>(c);
            const std::string ctx = "entity.AnimationTree";
            auto array = [&](const char* key) -> const json* {
                const auto it = object.find(key);
                if (it == object.end()) return nullptr;
                if (!it->is_array()) schemaError(ctx + "." + key, "expected an array");
                return &*it;
            };
            if (const json* params = array("params"))
                for (size_t i = 0; i < params->size(); ++i) {
                    const std::string pctx = ctx + ".params[" + std::to_string(i) + "]";
                    const json& jp = requireObject((*params)[i], pctx);
                    AnimParam p;
                    p.name = readString(jp, "name", "", pctx);
                    const std::string type = readString(jp, "type", "bool", pctx);
                    if (!animParamTypeFromName(type, p.type)) schemaError(pctx + ".type", "unknown parameter type '" + type + "'");
                    p.value = readFloat(jp, "value", 0.f, pctx);
                    tree.params.push_back(std::move(p));
                }
            if (const json* states = array("states"))
                for (size_t i = 0; i < states->size(); ++i) {
                    const std::string sctx = ctx + ".states[" + std::to_string(i) + "]";
                    const json& js = requireObject((*states)[i], sctx);
                    AnimState st;
                    st.name = readString(js, "name", st.name, sctx);
                    st.animation = readString(js, "animation", "", sctx);
                    st.speed = readFloat(js, "speed", 1.f, sctx);
                    st.position = readOptionalVector<2>(js, "pos", st.position, sctx);
                    st.blendParam = readString(js, "blend", "", sctx);
                    if (const auto pts = js.find("points"); pts != js.end()) {
                        if (!pts->is_array()) schemaError(sctx + ".points", "expected an array");
                        for (size_t k = 0; k < pts->size(); ++k) {
                            const std::string bctx = sctx + ".points[" + std::to_string(k) + "]";
                            const json& jb = requireObject((*pts)[k], bctx);
                            st.points.push_back({ readFloat(jb, "at", 0.f, bctx), readString(jb, "animation", "", bctx) });
                        }
                        std::stable_sort(st.points.begin(), st.points.end(),
                                         [](const AnimBlendPoint& a, const AnimBlendPoint& b) { return a.at < b.at; });
                    }
                    tree.states.push_back(std::move(st));
                }
            if (const json* transitions = array("transitions"))
                for (size_t i = 0; i < transitions->size(); ++i) {
                    const std::string tctx = ctx + ".transitions[" + std::to_string(i) + "]";
                    const json& jt = requireObject((*transitions)[i], tctx);
                    AnimTransition tr;
                    const std::string from = readString(jt, "from", "*", tctx);
                    tr.from = from == "*" ? -1 : tree.findState(from);
                    tr.to = tree.findState(readString(jt, "to", "", tctx));
                    if ((from != "*" && tr.from < 0) || tr.to < 0) continue;   // silinmiş durum: geçiş atılır
                    tr.fade = std::max(0.f, readFloat(jt, "fade", tr.fade, tctx));
                    tr.atEnd = readBool(jt, "atEnd", false, tctx);
                    if (const auto conds = jt.find("conditions"); conds != jt.end()) {
                        if (!conds->is_array()) schemaError(tctx + ".conditions", "expected an array");
                        for (size_t k = 0; k < conds->size(); ++k) {
                            const std::string cctx = tctx + ".conditions[" + std::to_string(k) + "]";
                            const json& jc = requireObject((*conds)[k], cctx);
                            AnimCondition cond;
                            cond.param = readString(jc, "param", "", cctx);
                            const std::string op = readString(jc, "op", "true", cctx);
                            if (!animCompareFromName(op, cond.op)) schemaError(cctx + ".op", "unknown comparison '" + op + "'");
                            cond.value = readFloat(jc, "value", 0.f, cctx);
                            tr.conditions.push_back(std::move(cond));
                        }
                    }
                    tree.transitions.push_back(std::move(tr));
                }
        };
        info.menu("Görünüm", "Animasyon Ağacı", "play",
                  "animation tree state machine durum makinesi geçiş blend karışım");
        out.push_back(std::move(info));
    }
    return out;
}

} // namespace ComponentRegistry
