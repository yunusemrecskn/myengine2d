#include "Scene/SceneSerializer.h"
#include "Scene/Reflection/ComponentRegistry.h"
#include "Scene/Hierarchy.h"
#include "Scene/Components/Components.h"
#include "Assets/AssetManager.h"
#include "Core/VirtualFS.h"
#include "Core/Types.h"
#include "nlohmann/json.hpp"
#include <fstream>
#include <sstream>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <unordered_map>
#include <stdexcept>
#include <system_error>
#include <unordered_set>

#ifdef _WIN32
#  define NOMINMAX
#  include <Windows.h>
#endif

using json = nlohmann::json;

// ══════════════════════════════════════════════════════════════════════════════
//  GLM <-> JSON helpers
// ══════════════════════════════════════════════════════════════════════════════
static json vec2ToJson(const glm::vec2& v) { return json::array({ v.x, v.y }); }
static json vec3ToJson(const glm::vec3& v) { return json::array({ v.x, v.y, v.z }); }
static json vec4ToJson(const glm::vec4& v) { return json::array({ v.x, v.y, v.z, v.w }); }

namespace {

// Dosyadaki ad değerleri ("linear", "Kinematic", "hbox"…) büyük/küçük harfe
// duyarsız okunur: elle ya da araçla yazılmış "In" bütün sahneyi düşürmesin.
// Yazarken her zaman kanonik ad kullanılır.
bool sameName(const std::string& value, const char* name) {
    std::size_t i = 0;
    for (; name[i] != '\0'; ++i) {
        if (i >= value.size()) return false;
        if (std::tolower(static_cast<unsigned char>(value[i])) !=
            std::tolower(static_cast<unsigned char>(name[i]))) return false;
    }
    return i == value.size();
}

[[noreturn]] void schemaError(const std::string& context,
                              const std::string& message) {
    throw std::runtime_error(context + ": " + message);
}

const json& requireObject(const json& value, const std::string& context) {
    if (!value.is_object()) schemaError(context, "expected an object");
    return value;
}

const json* optionalObject(const json& parent, const char* key,
                           const std::string& context) {
    const auto it = parent.find(key);
    if (it == parent.end()) return nullptr;
    if (!it->is_object()) schemaError(context + "." + key, "expected an object");
    return &*it;
}

std::string readString(const json& object, const char* key,
                       const std::string& fallback,
                       const std::string& context) {
    const auto it = object.find(key);
    if (it == object.end()) return fallback;
    if (!it->is_string()) schemaError(context + "." + key, "expected a string");
    return it->get<std::string>();
}

bool readBool(const json& object, const char* key, bool fallback,
              const std::string& context) {
    const auto it = object.find(key);
    if (it == object.end()) return fallback;
    if (!it->is_boolean()) schemaError(context + "." + key, "expected a boolean");
    return it->get<bool>();
}

float readFloat(const json& object, const char* key, float fallback,
                const std::string& context) {
    const auto it = object.find(key);
    // null: eski sürümlerin NaN/sonsuz değerleri böyle yazılırdı; sahne
    // açılmaz hale gelmesin, alan varsayılanına döner.
    if (it == object.end() || it->is_null()) return fallback;
    if (!it->is_number()) schemaError(context + "." + key, "expected a number");
    const float value = it->get<float>();
    if (!std::isfinite(value)) schemaError(context + "." + key, "must be finite");
    return value;
}

int readInt(const json& object, const char* key, int fallback,
            const std::string& context) {
    const auto it = object.find(key);
    if (it == object.end()) return fallback;
    if (!it->is_number_integer() && !it->is_number_unsigned())
        schemaError(context + "." + key, "expected an integer");
    try {
        return it->get<int>();
    }
    catch (const std::exception&) {
        schemaError(context + "." + key, "integer is out of range");
    }
}

template<std::size_t N>
glm::vec<N, float, glm::defaultp> readVector(const json& value,
                                             const std::string& context,
                                             const glm::vec<N, float, glm::defaultp>& fallback = {}) {
    if (!value.is_array() || value.size() != N)
        schemaError(context, "expected an array of exactly " + std::to_string(N)
                             + " numbers");

    glm::vec<N, float, glm::defaultp> result{};
    for (std::size_t index = 0; index < N; ++index) {
        if (value[index].is_null()) {   // eski NaN/sonsuz kaydı
            result[static_cast<glm::length_t>(index)] = fallback[static_cast<glm::length_t>(index)];
            continue;
        }
        if (!value[index].is_number())
            schemaError(context + "[" + std::to_string(index) + "]",
                        "expected a number");
        const float component = value[index].get<float>();
        if (!std::isfinite(component))
            schemaError(context + "[" + std::to_string(index) + "]",
                        "must be finite");
        result[static_cast<glm::length_t>(index)] = component;
    }
    return result;
}

template<std::size_t N>
glm::vec<N, float, glm::defaultp> readOptionalVector(
    const json& object, const char* key,
    const glm::vec<N, float, glm::defaultp>& fallback,
    const std::string& context) {
    const auto it = object.find(key);
    return it == object.end() ? fallback
                              : readVector<N>(*it, context + "." + key, fallback);
}

// ── Malzeme ayarları (adlar sahne dosyasında okunur kalsın) ──────────────
const char* blendName(BlendMode m) {
    switch (m) {
    case BlendMode::Add:      return "add";
    case BlendMode::Subtract: return "subtract";
    case BlendMode::Multiply: return "multiply";
    default:                  return "mix";
    }
}
const char* filterName(SamplerFilter f) {
    switch (f) {
    case SamplerFilter::Nearest: return "nearest";
    case SamplerFilter::Linear:  return "linear";
    default:                     return "default";
    }
}
const char* wrapName(TextureWrap w) {
    switch (w) {
    case TextureWrap::Repeat: return "repeat";
    case TextureWrap::Mirror: return "mirror";
    default:                  return "clamp";
    }
}

BlendMode readBlend(const json& object, const char* key, BlendMode fallback,
                    const std::string& context) {
    const std::string v = readString(object, key, "", context);
    if (v.empty()) return fallback;
    if (sameName(v, "mix"))      return BlendMode::Mix;
    if (sameName(v, "add"))      return BlendMode::Add;
    if (sameName(v, "subtract")) return BlendMode::Subtract;
    if (sameName(v, "multiply")) return BlendMode::Multiply;
    schemaError(context + "." + key, "unknown blend mode '" + v + "'");
}
SamplerFilter readFilter(const json& object, const char* key, SamplerFilter fallback,
                         const std::string& context) {
    const std::string v = readString(object, key, "", context);
    if (v.empty()) return fallback;
    if (sameName(v, "default")) return SamplerFilter::Default;
    if (sameName(v, "nearest")) return SamplerFilter::Nearest;
    if (sameName(v, "linear"))  return SamplerFilter::Linear;
    schemaError(context + "." + key, "unknown texture filter '" + v + "'");
}
TextureWrap readWrap(const json& object, const char* key, TextureWrap fallback,
                     const std::string& context) {
    const std::string v = readString(object, key, "", context);
    if (v.empty()) return fallback;
    if (sameName(v, "clamp"))  return TextureWrap::Clamp;
    if (sameName(v, "repeat")) return TextureWrap::Repeat;
    if (sameName(v, "mirror")) return TextureWrap::Mirror;
    schemaError(context + "." + key, "unknown texture wrap '" + v + "'");
}

json pointsToJson(const std::vector<glm::vec2>& points) {
    json out = json::array();
    for (const glm::vec2& p : points) out.push_back(json::array({ p.x, p.y }));
    return out;
}

void readPoints(const json& object, const char* key, std::vector<glm::vec2>& out,
                const std::string& context) {
    const auto it = object.find(key);
    if (it == object.end()) return;
    if (!it->is_array()) schemaError(context + "." + key, "expected an array");
    out.clear();
    for (std::size_t i = 0; i < it->size(); ++i)
        out.push_back(readVector<2>((*it)[i], context + "." + key + "[" + std::to_string(i) + "]"));
}

const char* physicsJointName(JointComponent::Type t) {
    switch (t) {
    case JointComponent::Type::Spring: return "spring";
    case JointComponent::Type::Rope:   return "rope";
    case JointComponent::Type::Slider: return "slider";
    case JointComponent::Type::Weld:   return "weld";
    case JointComponent::Type::Wheel:  return "wheel";
    default:                           return "pin";
    }
}
JointComponent::Type readPhysicsJoint(const json& o, const char* key, JointComponent::Type fallback,
                                      const std::string& ctx) {
    const std::string v = readString(o, key, "", ctx);
    if (v.empty()) return fallback;
    if (sameName(v, "pin"))    return JointComponent::Type::Pin;
    if (sameName(v, "spring")) return JointComponent::Type::Spring;
    if (sameName(v, "rope"))   return JointComponent::Type::Rope;
    if (sameName(v, "slider")) return JointComponent::Type::Slider;
    if (sameName(v, "weld"))   return JointComponent::Type::Weld;
    if (sameName(v, "wheel"))  return JointComponent::Type::Wheel;
    schemaError(ctx + "." + key, "unknown joint type '" + v + "'");
}

const char* jointName(Line2DComponent::Joint j) {
    switch (j) {
    case Line2DComponent::Joint::Bevel: return "bevel";
    case Line2DComponent::Joint::Round: return "round";
    default:                            return "sharp";
    }
}
const char* capName(Line2DComponent::Cap c) {
    switch (c) {
    case Line2DComponent::Cap::Box:   return "box";
    case Line2DComponent::Cap::Round: return "round";
    default:                          return "none";
    }
}
Line2DComponent::Joint readJoint(const json& o, const char* key, Line2DComponent::Joint fallback,
                                 const std::string& ctx) {
    const std::string v = readString(o, key, "", ctx);
    if (v.empty()) return fallback;
    if (sameName(v, "sharp")) return Line2DComponent::Joint::Sharp;
    if (sameName(v, "bevel")) return Line2DComponent::Joint::Bevel;
    if (sameName(v, "round")) return Line2DComponent::Joint::Round;
    schemaError(ctx + "." + key, "unknown joint '" + v + "'");
}
Line2DComponent::Cap readCap(const json& o, const char* key, Line2DComponent::Cap fallback,
                             const std::string& ctx) {
    const std::string v = readString(o, key, "", ctx);
    if (v.empty()) return fallback;
    if (sameName(v, "none"))  return Line2DComponent::Cap::None;
    if (sameName(v, "box"))   return Line2DComponent::Cap::Box;
    if (sameName(v, "round")) return Line2DComponent::Cap::Round;
    schemaError(ctx + "." + key, "unknown cap '" + v + "'");
}

std::vector<int> readIntArray(const json& object, const char* key,
                              const std::string& context) {
    const auto it = object.find(key);
    if (it == object.end()) return {};
    if (!it->is_array()) schemaError(context + "." + key, "expected an array");

    std::vector<int> values;
    values.reserve(it->size());
    for (std::size_t index = 0; index < it->size(); ++index) {
        const auto& item = (*it)[index];
        if (!item.is_number_integer() && !item.is_number_unsigned())
            schemaError(context + "." + key + "[" + std::to_string(index) + "]",
                        "expected an integer");
        values.push_back(item.get<int>());
    }
    return values;
}

// Kaydedilecek ağaçtaki NaN/sonsuz sayılar 0 olur. JSON bunları yazamaz
// (null'a dönüşür); bir nesnenin bozuk değeri bütün sahneyi okunmaz yapmasın.
void sanitizeNumbers(json& value) {
    if (value.is_number_float()) {
        if (!std::isfinite(value.get<double>())) value = 0.0;
    } else if (value.is_structured()) {
        for (auto& child : value) sanitizeNumbers(child);
    }
}

// Temp dosya hedefle aynı klasördedir; POSIX rename bu sayede atomiktir.
std::filesystem::path temporaryPathFor(const std::filesystem::path& target) {
    static std::atomic<unsigned long long> counter{0};
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    auto temporary = target;
    temporary += ".tmp." + std::to_string(stamp) + "."
              + std::to_string(counter.fetch_add(1, std::memory_order_relaxed));
    return temporary;
}

bool replaceFile(const std::filesystem::path& temporary,
                 const std::filesystem::path& target,
                 std::error_code& error) {
#ifdef _WIN32
    if (::MoveFileExW(temporary.c_str(), target.c_str(),
                      MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        error.clear();
        return true;
    }
    error = std::error_code(static_cast<int>(::GetLastError()),
                            std::system_category());
    return false;
#else
    std::filesystem::rename(temporary, target, error);
    return !error;
#endif
}

bool writeJsonAtomically(const json& value, const std::string& path,
                         const char* description) {
    namespace fs = std::filesystem;
    const fs::path target(path);
    const fs::path temporary = temporaryPathFor(target);

    try {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        if (!file) {
            LOG_ERROR("Failed to open temporary " << description
                      << " file for writing: " << temporary.string());
            return false;
        }
        file << value.dump(2, ' ', false, json::error_handler_t::replace);
        file.flush();
        if (!file) {
            file.close();
            std::error_code ignored;
            fs::remove(temporary, ignored);
            LOG_ERROR("Failed while writing " << description << ": " << path);
            return false;
        }
        file.close();

        std::error_code error;
        if (!replaceFile(temporary, target, error)) {
            const auto replaceError = error;
            std::error_code ignored;
            fs::remove(temporary, ignored);
            LOG_ERROR("Failed to replace " << description << " file: " << path
                      << " (" << replaceError.message() << ")");
            return false;
        }
        return true;
    }
    catch (const std::exception& ex) {
        std::error_code ignored;
        fs::remove(temporary, ignored);
        LOG_ERROR("Failed to save " << description << ": " << ex.what());
        return false;
    }
}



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

// ── Arayüz (UI) adları ve stil ─────────────────────────────────────────────
const char* alignName(UIAlign a) {
    return a == UIAlign::Center ? "center" : (a == UIAlign::End ? "end" : "begin");
}
UIAlign readAlign(const json& object, const char* key, UIAlign fallback, const std::string& ctx) {
    const std::string v = readString(object, key, alignName(fallback), ctx);
    if (sameName(v, "begin")) return UIAlign::Begin;
    if (sameName(v, "center")) return UIAlign::Center;
    if (sameName(v, "end")) return UIAlign::End;
    schemaError(ctx + "." + key, "unknown alignment '" + v + "'");
}
const char* mouseFilterName(UIMouseFilter f) {
    return f == UIMouseFilter::Pass ? "pass" : (f == UIMouseFilter::Ignore ? "ignore" : "stop");
}
UIMouseFilter readMouseFilter(const json& object, const char* key, UIMouseFilter fallback,
                              const std::string& ctx) {
    const std::string v = readString(object, key, mouseFilterName(fallback), ctx);
    if (sameName(v, "stop")) return UIMouseFilter::Stop;
    if (sameName(v, "pass")) return UIMouseFilter::Pass;
    if (sameName(v, "ignore")) return UIMouseFilter::Ignore;
    schemaError(ctx + "." + key, "unknown mouse filter '" + v + "'");
}
const char* containerName(UIContainerComponent::Type t) {
    switch (t) {
    case UIContainerComponent::Type::HBox:   return "hbox";
    case UIContainerComponent::Type::Grid:   return "grid";
    case UIContainerComponent::Type::Center: return "center";
    case UIContainerComponent::Type::Margin: return "margin";
    default:                                 return "vbox";
    }
}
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

} // namespace

// ══════════════════════════════════════════════════════════════════════════════
//  ENTITY → JSON  (tek entity'nin tüm component'leri)
//  serialize(), duplicateEntity() ve saveEntityAsPrefab() bu tek fonksiyonu
//  paylaşır — yeni component desteği yalnız BURAYA ve entityFromJson'a eklenir.
// ══════════════════════════════════════════════════════════════════════════════
static bool prefabRootHasGroups(const std::string& source);

// ══════════════════════════════════════════════════════════════════════════════
//  BİLEŞEN KANCALARI (Faz B8a): her bileşenin kaydı ve yüklenmesi. Sırayı ve
//  listeyi ComponentRegistry tutar; entityToJson/entityFromJson onu dolaşır.
// ══════════════════════════════════════════════════════════════════════════════
namespace {

// Sprite
void writeSprite([[maybe_unused]] entt::registry& reg, entt::entity e, json& ej) {
    // Sprite
    if (reg.all_of<SpriteComponent>(e)) {
        auto& s = reg.get<SpriteComponent>(e);
        ej["Sprite"] = {
            {"texturePath", s.texturePath},
            {"color",    vec4ToJson(s.color)},
            {"size",     vec2ToJson(s.size)},
            {"uvOffset", vec2ToJson(s.uvOffset)},
            {"uvSize",   vec2ToJson(s.uvSize)},
            {"layer",    s.layer},
            {"flipX",    s.flipX},
            {"flipY",    s.flipY},
        };
        // Malzeme ayarları yalnız varsayılandan farklıysa yazılır: eski sahne
        // dosyaları kaydedilince değişmez.
        json& js = ej["Sprite"];
        if (s.blend != BlendMode::Mix)              js["blend"]  = blendName(s.blend);
        if (s.filter != SamplerFilter::Default)     js["filter"] = filterName(s.filter);
        if (s.wrap != TextureWrap::Clamp)           js["wrap"]   = wrapName(s.wrap);
        if (s.tiling != glm::vec2(1.f, 1.f))        js["tiling"] = vec2ToJson(s.tiling);
        if (!s.normalMapPath.empty())               js["normalMap"] = s.normalMapPath;
        if (s.nineSlice)                            js["nineSlice"] = vec4ToJson(s.sliceMargins);
        if (s.unshaded)                             js["unshaded"] = true;
    }
}
void readSprite([[maybe_unused]] Scene& scene, Entity e, const json& ej) {
    [[maybe_unused]] auto& reg = scene.getRegistry();
    // Sprite
    if (const auto* js = optionalObject(ej, "Sprite", "entity")) {
        auto& s = e.addComponent<SpriteComponent>();
        s.texturePath = readString(*js, "texturePath", s.texturePath,
                                   "entity.Sprite");
        s.color = readOptionalVector<4>(*js, "color", s.color, "entity.Sprite");
        s.size = readOptionalVector<2>(*js, "size", s.size, "entity.Sprite");
        s.uvOffset = readOptionalVector<2>(*js, "uvOffset", s.uvOffset,
                                           "entity.Sprite");
        s.uvSize = readOptionalVector<2>(*js, "uvSize", s.uvSize,
                                         "entity.Sprite");
        s.layer = readInt(*js, "layer", s.layer, "entity.Sprite");
        s.flipX = readBool(*js, "flipX", s.flipX, "entity.Sprite");
        s.flipY = readBool(*js, "flipY", s.flipY, "entity.Sprite");
        s.blend  = readBlend(*js, "blend", s.blend, "entity.Sprite");
        s.filter = readFilter(*js, "filter", s.filter, "entity.Sprite");
        s.wrap   = readWrap(*js, "wrap", s.wrap, "entity.Sprite");
        s.tiling = readOptionalVector<2>(*js, "tiling", s.tiling, "entity.Sprite");
        s.normalMapPath = readString(*js, "normalMap", s.normalMapPath, "entity.Sprite");
        s.unshaded = readBool(*js, "unshaded", s.unshaded, "entity.Sprite");
        if (js->contains("nineSlice")) {
            s.nineSlice = true;
            s.sliceMargins = readOptionalVector<4>(*js, "nineSlice", s.sliceMargins, "entity.Sprite");
        }
        if (!s.texturePath.empty())
            s.textureID = AssetManager::loadTexture(s.texturePath);
        if (!s.normalMapPath.empty())
            s.normalMapID = AssetManager::loadTexture(s.normalMapPath);
    }
}

// ShaderMaterial
void writeShaderMaterial([[maybe_unused]] entt::registry& reg, entt::entity e, json& ej) {
    // Shader materyali: parametre yalnız x ise tek sayı, değilse 4'lü dizi.
    if (reg.all_of<ShaderMaterialComponent>(e)) {
        const auto& m = reg.get<ShaderMaterialComponent>(e);
        json jm = { {"shader", m.shaderPath} };
        if (!m.params.empty()) {
            json params = json::object();
            for (const auto& [name, v] : m.params)
                params[name] = (v.y == 0.f && v.z == 0.f && v.w == 0.f) ? json(v.x) : vec4ToJson(v);
            jm["params"] = params;
        }
        if (!m.textures.empty()) jm["textures"] = m.textures;
        ej["ShaderMaterial"] = jm;
    }
}
void readShaderMaterial([[maybe_unused]] Scene& scene, Entity e, const json& ej) {
    [[maybe_unused]] auto& reg = scene.getRegistry();
    // Shader materyali
    if (const auto* jm = optionalObject(ej, "ShaderMaterial", "entity")) {
        auto& m = e.addComponent<ShaderMaterialComponent>();
        const std::string ctx = "entity.ShaderMaterial";
        m.shaderPath = readString(*jm, "shader", m.shaderPath, ctx);
        if (const auto* params = optionalObject(*jm, "params", ctx)) {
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
        if (const auto* textures = optionalObject(*jm, "textures", ctx)) {
            for (auto it = textures->begin(); it != textures->end(); ++it) {
                if (!it->is_string()) schemaError(ctx + ".textures." + it.key(), "expected a string");
                m.textures[it.key()] = it->get<std::string>();
            }
        }
        ++m.revision;
    }
}

// Polygon2D
void writePolygon2D([[maybe_unused]] entt::registry& reg, entt::entity e, json& ej) {
    // Polygon2D
    if (reg.all_of<Polygon2DComponent>(e)) {
        const auto& p = reg.get<Polygon2DComponent>(e);
        ej["Polygon2D"] = {
            {"points",          pointsToJson(p.points)},
            {"color",           vec4ToJson(p.color)},
            {"texturePath",     p.texturePath},
            {"textureOffset",   vec2ToJson(p.textureOffset)},
            {"textureScale",    vec2ToJson(p.textureScale)},
            {"textureRotation", p.textureRotation},
            {"layer",           p.layer},
            {"blend",           blendName(p.blend)},
            {"filter",          filterName(p.filter)},
            {"wrap",            wrapName(p.wrap)},
            {"unshaded",        p.unshaded},
        };
    }
}
void readPolygon2D([[maybe_unused]] Scene& scene, Entity e, const json& ej) {
    [[maybe_unused]] auto& reg = scene.getRegistry();
    // Polygon2D
    if (const auto* jp = optionalObject(ej, "Polygon2D", "entity")) {
        auto& p = e.addComponent<Polygon2DComponent>();
        const std::string ctx = "entity.Polygon2D";
        readPoints(*jp, "points", p.points, ctx);
        p.color = readOptionalVector<4>(*jp, "color", p.color, ctx);
        p.texturePath = readString(*jp, "texturePath", p.texturePath, ctx);
        p.textureOffset = readOptionalVector<2>(*jp, "textureOffset", p.textureOffset, ctx);
        p.textureScale = readOptionalVector<2>(*jp, "textureScale", p.textureScale, ctx);
        p.textureRotation = readFloat(*jp, "textureRotation", p.textureRotation, ctx);
        p.layer = readInt(*jp, "layer", p.layer, ctx);
        p.blend = readBlend(*jp, "blend", p.blend, ctx);
        p.filter = readFilter(*jp, "filter", p.filter, ctx);
        p.wrap = readWrap(*jp, "wrap", p.wrap, ctx);
        p.unshaded = readBool(*jp, "unshaded", p.unshaded, ctx);
        if (!p.texturePath.empty()) p.textureID = AssetManager::loadTexture(p.texturePath);
    }
}

// Line2D
void writeLine2D([[maybe_unused]] entt::registry& reg, entt::entity e, json& ej) {
    // Line2D
    if (reg.all_of<Line2DComponent>(e)) {
        const auto& l = reg.get<Line2DComponent>(e);
        ej["Line2D"] = {
            {"points",      pointsToJson(l.points)},
            {"width",       l.width},
            {"color",       vec4ToJson(l.color)},
            {"gradient",    l.gradient},
            {"endColor",    vec4ToJson(l.endColor)},
            {"joint",       jointName(l.joint)},
            {"beginCap",    capName(l.beginCap)},
            {"endCap",      capName(l.endCap)},
            {"closed",      l.closed},
            {"sharpLimit",  l.sharpLimit},
            {"texturePath", l.texturePath},
            {"textureMode", l.textureMode == Line2DComponent::TextureMode::Tile ? "tile" : "stretch"},
            {"layer",       l.layer},
            {"blend",       blendName(l.blend)},
            {"unshaded",    l.unshaded},
        };
    }
}
void readLine2D([[maybe_unused]] Scene& scene, Entity e, const json& ej) {
    [[maybe_unused]] auto& reg = scene.getRegistry();
    // Line2D
    if (const auto* jl = optionalObject(ej, "Line2D", "entity")) {
        auto& l = e.addComponent<Line2DComponent>();
        const std::string ctx = "entity.Line2D";
        readPoints(*jl, "points", l.points, ctx);
        l.width = std::max(0.f, readFloat(*jl, "width", l.width, ctx));
        l.color = readOptionalVector<4>(*jl, "color", l.color, ctx);
        l.gradient = readBool(*jl, "gradient", l.gradient, ctx);
        l.endColor = readOptionalVector<4>(*jl, "endColor", l.endColor, ctx);
        l.joint = readJoint(*jl, "joint", l.joint, ctx);
        l.beginCap = readCap(*jl, "beginCap", l.beginCap, ctx);
        l.endCap = readCap(*jl, "endCap", l.endCap, ctx);
        l.closed = readBool(*jl, "closed", l.closed, ctx);
        l.sharpLimit = std::max(1.f, readFloat(*jl, "sharpLimit", l.sharpLimit, ctx));
        l.texturePath = readString(*jl, "texturePath", l.texturePath, ctx);
        const std::string mode = readString(*jl, "textureMode", "stretch", ctx);
        if (sameName(mode, "tile")) l.textureMode = Line2DComponent::TextureMode::Tile;
        else if (sameName(mode, "stretch")) l.textureMode = Line2DComponent::TextureMode::Stretch;
        else schemaError(ctx + ".textureMode", "unknown texture mode '" + mode + "'");
        l.layer = readInt(*jl, "layer", l.layer, ctx);
        l.blend = readBlend(*jl, "blend", l.blend, ctx);
        l.unshaded = readBool(*jl, "unshaded", l.unshaded, ctx);
        if (!l.texturePath.empty()) l.textureID = AssetManager::loadTexture(l.texturePath);
    }
}

// Text
void writeText([[maybe_unused]] entt::registry& reg, entt::entity e, json& ej) {
    // Text
    if (reg.all_of<TextComponent>(e)) {
        auto& t = reg.get<TextComponent>(e);
        ej["Text"] = {
            {"text",     t.text},
            {"fontPath", t.fontPath},
            {"fontSize", t.fontSize},
            {"color",    vec4ToJson(t.color)},
            {"scale",    t.scale},
            {"layer",    t.layer},
            {"centered", t.centered},
            {"screenSpace", t.screenSpace},
            {"anchor",   {t.anchor.x, t.anchor.y}},
        };
        if (t.unshaded) ej["Text"]["unshaded"] = true;
    }
}
void readText([[maybe_unused]] Scene& scene, Entity e, const json& ej) {
    [[maybe_unused]] auto& reg = scene.getRegistry();
    // Text
    if (const auto* jt = optionalObject(ej, "Text", "entity")) {
        auto& t = e.addComponent<TextComponent>();
        t.text = readString(*jt, "text", t.text, "entity.Text");
        t.fontPath = readString(*jt, "fontPath", t.fontPath, "entity.Text");
        t.fontSize = readFloat(*jt, "fontSize", t.fontSize, "entity.Text");
        t.color = readOptionalVector<4>(*jt, "color", t.color, "entity.Text");
        t.scale = readFloat(*jt, "scale", t.scale, "entity.Text");
        t.layer = readInt(*jt, "layer", t.layer, "entity.Text");
        t.centered = readBool(*jt, "centered", t.centered, "entity.Text");
        t.screenSpace = readBool(*jt, "screenSpace", t.screenSpace, "entity.Text");
        t.anchor = readOptionalVector<2>(*jt, "anchor", t.anchor, "entity.Text");
        t.unshaded = readBool(*jt, "unshaded", t.unshaded, "entity.Text");
        if (!t.fontPath.empty())
            t.font = AssetManager::loadFont(t.fontPath, t.fontSize);
    }
}

// UIRect
void writeUIRect([[maybe_unused]] entt::registry& reg, entt::entity e, json& ej) {
    // Arayüz (UI)
    if (const auto* r = reg.try_get<UIRectComponent>(e)) {
        json jr = {
            {"anchorMin", vec2ToJson(r->anchorMin)},
            {"anchorMax", vec2ToJson(r->anchorMax)},
            {"offsetMin", vec2ToJson(r->offsetMin)},
            {"offsetMax", vec2ToJson(r->offsetMax)},
        };
        if (r->minSize != glm::vec2(0.f)) jr["minSize"] = vec2ToJson(r->minSize);
        if (r->expandX) jr["expandX"] = true;
        if (r->expandY) jr["expandY"] = true;
        if (!r->visible) jr["visible"] = false;
        if (r->mouseFilter != UIMouseFilter::Stop) jr["mouseFilter"] = mouseFilterName(r->mouseFilter);
        if (r->autoFocus) jr["autoFocus"] = true;
        ej["UIRect"] = jr;
    }
}
void readUIRect([[maybe_unused]] Scene& scene, Entity e, const json& ej) {
    [[maybe_unused]] auto& reg = scene.getRegistry();
    // Arayüz (UI)
    if (const auto* jr = optionalObject(ej, "UIRect", "entity")) {
        auto& r = e.addComponent<UIRectComponent>();
        const std::string ctx = "entity.UIRect";
        r.anchorMin = readOptionalVector<2>(*jr, "anchorMin", r.anchorMin, ctx);
        r.anchorMax = readOptionalVector<2>(*jr, "anchorMax", r.anchorMax, ctx);
        r.offsetMin = readOptionalVector<2>(*jr, "offsetMin", r.offsetMin, ctx);
        r.offsetMax = readOptionalVector<2>(*jr, "offsetMax", r.offsetMax, ctx);
        r.minSize = glm::max(readOptionalVector<2>(*jr, "minSize", r.minSize, ctx), glm::vec2(0.f));
        r.expandX = readBool(*jr, "expandX", r.expandX, ctx);
        r.expandY = readBool(*jr, "expandY", r.expandY, ctx);
        r.visible = readBool(*jr, "visible", r.visible, ctx);
        r.mouseFilter = readMouseFilter(*jr, "mouseFilter", r.mouseFilter, ctx);
        r.autoFocus = readBool(*jr, "autoFocus", r.autoFocus, ctx);
    }
}

// UIPanel
void writeUIPanel([[maybe_unused]] entt::registry& reg, entt::entity e, json& ej) {
    if (const auto* p = reg.try_get<UIPanelComponent>(e))
        ej["UIPanel"] = { {"style", uiStyleToJson(p->style)} };
}
void readUIPanel([[maybe_unused]] Scene& scene, Entity e, const json& ej) {
    [[maybe_unused]] auto& reg = scene.getRegistry();
    if (const auto* jp = optionalObject(ej, "UIPanel", "entity")) {
        auto& p = e.addComponent<UIPanelComponent>();
        p.style = readUIStyle(*jp, "style", p.style, "entity.UIPanel");
    }
}

// UILabel
void writeUILabel([[maybe_unused]] entt::registry& reg, entt::entity e, json& ej) {
    if (const auto* l = reg.try_get<UILabelComponent>(e)) {
        ej["UILabel"] = {
            {"text", l->text}, {"fontPath", l->fontPath}, {"fontSize", l->fontSize},
            {"color", vec4ToJson(l->color)}, {"hAlign", alignName(l->hAlign)},
            {"vAlign", alignName(l->vAlign)}, {"wrap", l->wrap},
        };
    }
}
void readUILabel([[maybe_unused]] Scene& scene, Entity e, const json& ej) {
    [[maybe_unused]] auto& reg = scene.getRegistry();
    if (const auto* jl = optionalObject(ej, "UILabel", "entity")) {
        auto& l = e.addComponent<UILabelComponent>();
        const std::string ctx = "entity.UILabel";
        l.text = readString(*jl, "text", l.text, ctx);
        l.fontPath = readString(*jl, "fontPath", l.fontPath, ctx);
        l.fontSize = std::max(1.f, readFloat(*jl, "fontSize", l.fontSize, ctx));
        l.color = readOptionalVector<4>(*jl, "color", l.color, ctx);
        l.hAlign = readAlign(*jl, "hAlign", l.hAlign, ctx);
        l.vAlign = readAlign(*jl, "vAlign", l.vAlign, ctx);
        l.wrap = readBool(*jl, "wrap", l.wrap, ctx);
    }
}

// UIImage
void writeUIImage([[maybe_unused]] entt::registry& reg, entt::entity e, json& ej) {
    if (const auto* im = reg.try_get<UIImageComponent>(e)) {
        ej["UIImage"] = { {"texturePath", im->texturePath}, {"color", vec4ToJson(im->color)},
                          {"keepAspect", im->keepAspect} };
    }
}
void readUIImage([[maybe_unused]] Scene& scene, Entity e, const json& ej) {
    [[maybe_unused]] auto& reg = scene.getRegistry();
    if (const auto* ji = optionalObject(ej, "UIImage", "entity")) {
        auto& im = e.addComponent<UIImageComponent>();
        const std::string ctx = "entity.UIImage";
        im.texturePath = readString(*ji, "texturePath", im.texturePath, ctx);
        im.color = readOptionalVector<4>(*ji, "color", im.color, ctx);
        im.keepAspect = readBool(*ji, "keepAspect", im.keepAspect, ctx);
        if (!im.texturePath.empty()) im.textureID = AssetManager::loadTexture(im.texturePath);
    }
}

// UIButton
void writeUIButton([[maybe_unused]] entt::registry& reg, entt::entity e, json& ej) {
    if (const auto* b = reg.try_get<UIButtonComponent>(e)) {
        json jb = {
            {"text", b->text}, {"fontPath", b->fontPath}, {"fontSize", b->fontSize},
            {"textColor", vec4ToJson(b->textColor)},
            {"normal", uiStyleToJson(b->normal)}, {"hover", uiStyleToJson(b->hover)},
            {"pressed", uiStyleToJson(b->pressed)}, {"disabledStyle", uiStyleToJson(b->disabledStyle)},
            {"focusColor", vec4ToJson(b->focusColor)},
            {"disabled", b->disabled}, {"toggleMode", b->toggleMode}, {"toggled", b->toggled},
        };
        if (!b->clickSound.empty()) jb["clickSound"] = b->clickSound;
        ej["UIButton"] = jb;
    }
}
void readUIButton([[maybe_unused]] Scene& scene, Entity e, const json& ej) {
    [[maybe_unused]] auto& reg = scene.getRegistry();
    if (const auto* jb = optionalObject(ej, "UIButton", "entity")) {
        auto& b = e.addComponent<UIButtonComponent>();
        const std::string ctx = "entity.UIButton";
        b.text = readString(*jb, "text", b.text, ctx);
        b.fontPath = readString(*jb, "fontPath", b.fontPath, ctx);
        b.fontSize = std::max(1.f, readFloat(*jb, "fontSize", b.fontSize, ctx));
        b.textColor = readOptionalVector<4>(*jb, "textColor", b.textColor, ctx);
        b.normal = readUIStyle(*jb, "normal", b.normal, ctx);
        b.hover = readUIStyle(*jb, "hover", b.hover, ctx);
        b.pressed = readUIStyle(*jb, "pressed", b.pressed, ctx);
        b.disabledStyle = readUIStyle(*jb, "disabledStyle", b.disabledStyle, ctx);
        b.focusColor = readOptionalVector<4>(*jb, "focusColor", b.focusColor, ctx);
        b.disabled = readBool(*jb, "disabled", b.disabled, ctx);
        b.toggleMode = readBool(*jb, "toggleMode", b.toggleMode, ctx);
        b.toggled = readBool(*jb, "toggled", b.toggled, ctx);
        b.clickSound = readString(*jb, "clickSound", b.clickSound, ctx);
    }
}

// UIProgressBar
void writeUIProgressBar([[maybe_unused]] entt::registry& reg, entt::entity e, json& ej) {
    if (const auto* pb = reg.try_get<UIProgressBarComponent>(e)) {
        ej["UIProgressBar"] = {
            {"value", pb->value}, {"min", pb->minValue}, {"max", pb->maxValue},
            {"background", uiStyleToJson(pb->background)}, {"fillColor", vec4ToJson(pb->fillColor)},
            {"vertical", pb->vertical}, {"showPercent", pb->showPercent},
            {"fontPath", pb->fontPath}, {"fontSize", pb->fontSize},
            {"textColor", vec4ToJson(pb->textColor)},
        };
    }
}
void readUIProgressBar([[maybe_unused]] Scene& scene, Entity e, const json& ej) {
    [[maybe_unused]] auto& reg = scene.getRegistry();
    if (const auto* jp = optionalObject(ej, "UIProgressBar", "entity")) {
        auto& pb = e.addComponent<UIProgressBarComponent>();
        const std::string ctx = "entity.UIProgressBar";
        pb.value = readFloat(*jp, "value", pb.value, ctx);
        pb.minValue = readFloat(*jp, "min", pb.minValue, ctx);
        pb.maxValue = readFloat(*jp, "max", pb.maxValue, ctx);
        pb.background = readUIStyle(*jp, "background", pb.background, ctx);
        pb.fillColor = readOptionalVector<4>(*jp, "fillColor", pb.fillColor, ctx);
        pb.vertical = readBool(*jp, "vertical", pb.vertical, ctx);
        pb.showPercent = readBool(*jp, "showPercent", pb.showPercent, ctx);
        pb.fontPath = readString(*jp, "fontPath", pb.fontPath, ctx);
        pb.fontSize = std::max(1.f, readFloat(*jp, "fontSize", pb.fontSize, ctx));
        pb.textColor = readOptionalVector<4>(*jp, "textColor", pb.textColor, ctx);
    }
}

// UISlider
void writeUISlider([[maybe_unused]] entt::registry& reg, entt::entity e, json& ej) {
    if (const auto* sl = reg.try_get<UISliderComponent>(e)) {
        ej["UISlider"] = {
            {"value", sl->value}, {"min", sl->minValue}, {"max", sl->maxValue}, {"step", sl->step},
            {"trackColor", vec4ToJson(sl->trackColor)}, {"fillColor", vec4ToJson(sl->fillColor)},
            {"knobColor", vec4ToJson(sl->knobColor)}, {"disabled", sl->disabled},
        };
    }
}
void readUISlider([[maybe_unused]] Scene& scene, Entity e, const json& ej) {
    [[maybe_unused]] auto& reg = scene.getRegistry();
    if (const auto* js = optionalObject(ej, "UISlider", "entity")) {
        auto& sl = e.addComponent<UISliderComponent>();
        const std::string ctx = "entity.UISlider";
        sl.value = readFloat(*js, "value", sl.value, ctx);
        sl.minValue = readFloat(*js, "min", sl.minValue, ctx);
        sl.maxValue = readFloat(*js, "max", sl.maxValue, ctx);
        sl.step = std::max(0.f, readFloat(*js, "step", sl.step, ctx));
        sl.trackColor = readOptionalVector<4>(*js, "trackColor", sl.trackColor, ctx);
        sl.fillColor = readOptionalVector<4>(*js, "fillColor", sl.fillColor, ctx);
        sl.knobColor = readOptionalVector<4>(*js, "knobColor", sl.knobColor, ctx);
        sl.disabled = readBool(*js, "disabled", sl.disabled, ctx);
    }
}

// UICheckBox
void writeUICheckBox([[maybe_unused]] entt::registry& reg, entt::entity e, json& ej) {
    if (const auto* cb = reg.try_get<UICheckBoxComponent>(e)) {
        ej["UICheckBox"] = {
            {"text", cb->text}, {"fontPath", cb->fontPath}, {"fontSize", cb->fontSize},
            {"textColor", vec4ToJson(cb->textColor)}, {"boxColor", vec4ToJson(cb->boxColor)},
            {"checkColor", vec4ToJson(cb->checkColor)}, {"checked", cb->checked},
            {"disabled", cb->disabled},
        };
    }
}
void readUICheckBox([[maybe_unused]] Scene& scene, Entity e, const json& ej) {
    [[maybe_unused]] auto& reg = scene.getRegistry();
    if (const auto* jc = optionalObject(ej, "UICheckBox", "entity")) {
        auto& cb = e.addComponent<UICheckBoxComponent>();
        const std::string ctx = "entity.UICheckBox";
        cb.text = readString(*jc, "text", cb.text, ctx);
        cb.fontPath = readString(*jc, "fontPath", cb.fontPath, ctx);
        cb.fontSize = std::max(1.f, readFloat(*jc, "fontSize", cb.fontSize, ctx));
        cb.textColor = readOptionalVector<4>(*jc, "textColor", cb.textColor, ctx);
        cb.boxColor = readOptionalVector<4>(*jc, "boxColor", cb.boxColor, ctx);
        cb.checkColor = readOptionalVector<4>(*jc, "checkColor", cb.checkColor, ctx);
        cb.checked = readBool(*jc, "checked", cb.checked, ctx);
        cb.disabled = readBool(*jc, "disabled", cb.disabled, ctx);
    }
}

// GPUParticles
void writeGPUParticles([[maybe_unused]] entt::registry& reg, entt::entity e, json& ej) {
    if (const auto* gp = reg.try_get<GPUParticlesComponent>(e)) {
        static const char* shapes[] = { "point", "circle", "box" };
        ej["GPUParticles"] = {
            {"emitting", gp->emitting}, {"amount", gp->amount}, {"lifetime", gp->lifetime},
            {"explosiveness", gp->explosiveness}, {"oneShot", gp->oneShot},
            {"preprocess", gp->preprocess}, {"speedScale", gp->speedScale}, {"seed", gp->seed},
            {"shape", shapes[static_cast<int>(gp->shape)]}, {"extents", vec2ToJson(gp->extents)},
            {"direction", gp->direction}, {"spread", gp->spread},
            {"speedMin", gp->speedMin}, {"speedMax", gp->speedMax},
            {"gravity", vec2ToJson(gp->gravity)}, {"damping", gp->damping},
            {"spinMin", gp->spinMin}, {"spinMax", gp->spinMax}, {"alignToVelocity", gp->alignToVelocity},
            {"sizeStart", gp->sizeStart}, {"sizeEnd", gp->sizeEnd}, {"sizeRandom", gp->sizeRandom}, {"aspect", gp->aspect},
            {"colorStart", vec4ToJson(gp->colorStart)}, {"colorEnd", vec4ToJson(gp->colorEnd)},
            {"texturePath", gp->texturePath}, {"layer", gp->layer}, {"blend", blendName(gp->blend)},
            {"unshaded", gp->unshaded}, {"preview", gp->preview},
        };
    }
}
void readGPUParticles([[maybe_unused]] Scene& scene, Entity e, const json& ej) {
    [[maybe_unused]] auto& reg = scene.getRegistry();
    if (const auto* jg = optionalObject(ej, "GPUParticles", "entity")) {
        auto& gp = e.addComponent<GPUParticlesComponent>();
        const std::string ctx = "entity.GPUParticles";
        gp.emitting = readBool(*jg, "emitting", gp.emitting, ctx);
        gp.amount = std::clamp(readInt(*jg, "amount", gp.amount, ctx), 1, 200000);
        gp.lifetime = std::max(0.01f, readFloat(*jg, "lifetime", gp.lifetime, ctx));
        gp.explosiveness = std::clamp(readFloat(*jg, "explosiveness", gp.explosiveness, ctx), 0.f, 1.f);
        gp.oneShot = readBool(*jg, "oneShot", gp.oneShot, ctx);
        gp.preprocess = std::max(0.f, readFloat(*jg, "preprocess", gp.preprocess, ctx));
        gp.speedScale = readFloat(*jg, "speedScale", gp.speedScale, ctx);
        gp.seed = readInt(*jg, "seed", gp.seed, ctx);
        const std::string shape = readString(*jg, "shape", "point", ctx);
        if (sameName(shape, "point")) gp.shape = GPUParticlesComponent::Shape::Point;
        else if (sameName(shape, "circle")) gp.shape = GPUParticlesComponent::Shape::Circle;
        else if (sameName(shape, "box")) gp.shape = GPUParticlesComponent::Shape::Box;
        else schemaError(ctx + ".shape", "unknown shape '" + shape + "'");
        gp.extents = readOptionalVector<2>(*jg, "extents", gp.extents, ctx);
        gp.direction = readFloat(*jg, "direction", gp.direction, ctx);
        gp.spread = readFloat(*jg, "spread", gp.spread, ctx);
        gp.speedMin = readFloat(*jg, "speedMin", gp.speedMin, ctx);
        gp.speedMax = readFloat(*jg, "speedMax", gp.speedMax, ctx);
        gp.gravity = readOptionalVector<2>(*jg, "gravity", gp.gravity, ctx);
        gp.damping = std::max(0.f, readFloat(*jg, "damping", gp.damping, ctx));
        gp.spinMin = readFloat(*jg, "spinMin", gp.spinMin, ctx);
        gp.spinMax = readFloat(*jg, "spinMax", gp.spinMax, ctx);
        gp.alignToVelocity = readBool(*jg, "alignToVelocity", gp.alignToVelocity, ctx);
        gp.sizeStart = readFloat(*jg, "sizeStart", gp.sizeStart, ctx);
        gp.sizeEnd = readFloat(*jg, "sizeEnd", gp.sizeEnd, ctx);
        gp.sizeRandom = std::clamp(readFloat(*jg, "sizeRandom", gp.sizeRandom, ctx), 0.f, 1.f);
        gp.aspect = std::clamp(readFloat(*jg, "aspect", gp.aspect, ctx), 0.01f, 100.f);
        gp.colorStart = readOptionalVector<4>(*jg, "colorStart", gp.colorStart, ctx);
        gp.colorEnd = readOptionalVector<4>(*jg, "colorEnd", gp.colorEnd, ctx);
        gp.texturePath = readString(*jg, "texturePath", gp.texturePath, ctx);
        gp.layer = std::clamp(readInt(*jg, "layer", gp.layer, ctx), 0, 15);
        gp.blend = readBlend(*jg, "blend", gp.blend, ctx);
        gp.unshaded = readBool(*jg, "unshaded", gp.unshaded, ctx);
        gp.preview = readBool(*jg, "preview", gp.preview, ctx);
        if (!gp.texturePath.empty()) gp.textureID = AssetManager::loadTexture(gp.texturePath);
    }
}

// AnimationPlayer
void writeAnimationPlayer([[maybe_unused]] entt::registry& reg, entt::entity e, json& ej) {
    if (const auto* ap = reg.try_get<AnimationPlayerComponent>(e)) {
        json anims = json::array();
        for (const AnimationClip& clip : ap->animations) {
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
        ej["AnimationPlayer"] = { {"autoplay", ap->autoplay}, {"speed", ap->speed},
                                  {"animations", std::move(anims)} };
    }
}
void readAnimationPlayer([[maybe_unused]] Scene& scene, Entity e, const json& ej) {
    [[maybe_unused]] auto& reg = scene.getRegistry();
    if (const auto* ja = optionalObject(ej, "AnimationPlayer", "entity")) {
        auto& ap = e.addComponent<AnimationPlayerComponent>();
        const std::string ctx = "entity.AnimationPlayer";
        ap.autoplay = readString(*ja, "autoplay", ap.autoplay, ctx);
        ap.speed = readFloat(*ja, "speed", ap.speed, ctx);
        if (const auto it = ja->find("animations"); it != ja->end()) {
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
                ap.animations.push_back(std::move(clip));
            }
        }
    }
}

// UIContainer
void writeUIContainer([[maybe_unused]] entt::registry& reg, entt::entity e, json& ej) {
    if (const auto* c = reg.try_get<UIContainerComponent>(e)) {
        ej["UIContainer"] = {
            {"type", containerName(c->type)}, {"spacing", c->spacing},
            {"padding", vec4ToJson(c->padding)}, {"columns", c->columns},
            {"align", alignName(c->align)},
        };
    }
}
void readUIContainer([[maybe_unused]] Scene& scene, Entity e, const json& ej) {
    [[maybe_unused]] auto& reg = scene.getRegistry();
    if (const auto* jc = optionalObject(ej, "UIContainer", "entity")) {
        auto& c = e.addComponent<UIContainerComponent>();
        const std::string ctx = "entity.UIContainer";
        const std::string type = readString(*jc, "type", containerName(c.type), ctx);
        if (sameName(type, "vbox")) c.type = UIContainerComponent::Type::VBox;
        else if (sameName(type, "hbox")) c.type = UIContainerComponent::Type::HBox;
        else if (sameName(type, "grid")) c.type = UIContainerComponent::Type::Grid;
        else if (sameName(type, "center")) c.type = UIContainerComponent::Type::Center;
        else if (sameName(type, "margin")) c.type = UIContainerComponent::Type::Margin;
        else schemaError(ctx + ".type", "unknown container type '" + type + "'");
        c.spacing = std::max(0.f, readFloat(*jc, "spacing", c.spacing, ctx));
        c.padding = glm::max(readOptionalVector<4>(*jc, "padding", c.padding, ctx), glm::vec4(0.f));
        c.columns = std::max(1, readInt(*jc, "columns", c.columns, ctx));
        c.align = readAlign(*jc, "align", c.align, ctx);
    }
}

// AudioSource
void writeAudioSource([[maybe_unused]] entt::registry& reg, entt::entity e, json& ej) {
    // AudioSource — çalışma zamanı sesi (runtime) yalnızca AudioEngine'e aittir, yazılmaz.
    if (reg.all_of<AudioSourceComponent>(e)) {
        auto& audio = reg.get<AudioSourceComponent>(e);
        ej["AudioSource"] = {
            {"filePath",    audio.filePath},
            {"volume",      audio.volume},
            {"loop",        audio.loop},
            {"playOnStart", audio.playOnStart},
        };
    }
}
void readAudioSource([[maybe_unused]] Scene& scene, Entity e, const json& ej) {
    [[maybe_unused]] auto& reg = scene.getRegistry();
    // AudioSource
    if (const auto* ja = optionalObject(ej, "AudioSource", "entity")) {
        auto& audio = e.addComponent<AudioSourceComponent>();
        audio.filePath = readString(*ja, "filePath", audio.filePath,
                                    "entity.AudioSource");
        audio.volume = readFloat(*ja, "volume", audio.volume,
                                 "entity.AudioSource");
        audio.loop = readBool(*ja, "loop", audio.loop, "entity.AudioSource");
        audio.playOnStart = readBool(*ja, "playOnStart", audio.playOnStart,
                                     "entity.AudioSource");
    }
}

// RigidBody
void writeRigidBody([[maybe_unused]] entt::registry& reg, entt::entity e, json& ej) {
    // RigidBody
    if (reg.all_of<RigidBodyComponent>(e)) {
        auto& rb = reg.get<RigidBodyComponent>(e);
        const char* typeStr = "Dynamic";
        switch (rb.type) {
        case RigidBodyComponent::BodyType::Static:    typeStr = "Static";    break;
        case RigidBodyComponent::BodyType::Dynamic:   typeStr = "Dynamic";   break;
        case RigidBodyComponent::BodyType::Kinematic: typeStr = "Kinematic"; break;
        }
        ej["RigidBody"] = {
            {"type",          typeStr},
            {"gravityScale",  rb.gravityScale},
            {"fixedRotation", rb.fixedRotation},
            {"linearDamping", rb.linearDamping},
            {"angularDamping",rb.angularDamping},
            {"bullet",        rb.bullet},
            {"canSleep",      rb.canSleep},
        };
    }
}
void readRigidBody([[maybe_unused]] Scene& scene, Entity e, const json& ej) {
    [[maybe_unused]] auto& reg = scene.getRegistry();
    // RigidBody
    if (const auto* jr = optionalObject(ej, "RigidBody", "entity")) {
        auto& rb = e.addComponent<RigidBodyComponent>();
        const std::string ts = readString(*jr, "type", "Dynamic",
                                          "entity.RigidBody");
        if (sameName(ts, "Static"))         rb.type = RigidBodyComponent::BodyType::Static;
        else if (sameName(ts, "Kinematic")) rb.type = RigidBodyComponent::BodyType::Kinematic;
        else if (sameName(ts, "Dynamic"))   rb.type = RigidBodyComponent::BodyType::Dynamic;
        else schemaError("entity.RigidBody.type", "unknown body type '" + ts + "'");
        rb.gravityScale = readFloat(*jr, "gravityScale", rb.gravityScale,
                                    "entity.RigidBody");
        rb.fixedRotation = readBool(*jr, "fixedRotation", rb.fixedRotation,
                                    "entity.RigidBody");
        rb.linearDamping = readFloat(*jr, "linearDamping", rb.linearDamping,
                                     "entity.RigidBody");
        rb.angularDamping = readFloat(*jr, "angularDamping", rb.angularDamping,
                                      "entity.RigidBody");
        rb.bullet = readBool(*jr, "bullet", rb.bullet, "entity.RigidBody");
        rb.canSleep = readBool(*jr, "canSleep", rb.canSleep, "entity.RigidBody");
    }
}

// BoxCollider
void writeBoxCollider([[maybe_unused]] entt::registry& reg, entt::entity e, json& ej) {
    // BoxCollider
    if (reg.all_of<BoxColliderComponent>(e)) {
        auto& bc = reg.get<BoxColliderComponent>(e);
        ej["BoxCollider"] = {
            {"offset",     vec2ToJson(bc.offset)},
            {"size",       vec2ToJson(bc.size)},
            {"density",    bc.density},
            {"friction",   bc.friction},
            {"restitution",bc.restitution},
            {"isSensor",   bc.isSensor},
            {"category",   static_cast<int>(bc.categoryBits)},
            {"mask",       static_cast<int>(bc.maskBits)},
        };
        if (bc.oneWay) ej["BoxCollider"]["oneWay"] = true;
    }
}
void readBoxCollider([[maybe_unused]] Scene& scene, Entity e, const json& ej) {
    [[maybe_unused]] auto& reg = scene.getRegistry();
    // BoxCollider
    if (const auto* jb = optionalObject(ej, "BoxCollider", "entity")) {
        auto& bc = e.addComponent<BoxColliderComponent>();
        bc.offset = readOptionalVector<2>(*jb, "offset", bc.offset,
                                          "entity.BoxCollider");
        bc.size = readOptionalVector<2>(*jb, "size", bc.size,
                                        "entity.BoxCollider");
        bc.density = readFloat(*jb, "density", bc.density, "entity.BoxCollider");
        bc.friction = readFloat(*jb, "friction", bc.friction,
                                "entity.BoxCollider");
        bc.restitution = readFloat(*jb, "restitution", bc.restitution,
                                   "entity.BoxCollider");
        bc.isSensor = readBool(*jb, "isSensor", bc.isSensor,
                               "entity.BoxCollider");
        bc.categoryBits = static_cast<std::uint16_t>(
            readInt(*jb, "category", bc.categoryBits, "entity.BoxCollider"));
        bc.maskBits = static_cast<std::uint16_t>(
            readInt(*jb, "mask", bc.maskBits, "entity.BoxCollider"));
        bc.oneWay = readBool(*jb, "oneWay", bc.oneWay, "entity.BoxCollider");
    }
}

// CircleCollider
void writeCircleCollider([[maybe_unused]] entt::registry& reg, entt::entity e, json& ej) {
    // CircleCollider
    if (reg.all_of<CircleColliderComponent>(e)) {
        auto& cc = reg.get<CircleColliderComponent>(e);
        ej["CircleCollider"] = {
            {"offset",     vec2ToJson(cc.offset)},
            {"radius",     cc.radius},
            {"density",    cc.density},
            {"friction",   cc.friction},
            {"restitution",cc.restitution},
            {"isSensor",   cc.isSensor},
            {"category",   static_cast<int>(cc.categoryBits)},
            {"mask",       static_cast<int>(cc.maskBits)},
        };
    }
}
void readCircleCollider([[maybe_unused]] Scene& scene, Entity e, const json& ej) {
    [[maybe_unused]] auto& reg = scene.getRegistry();
    // CircleCollider
    if (const auto* jc = optionalObject(ej, "CircleCollider", "entity")) {
        auto& cc = e.addComponent<CircleColliderComponent>();
        cc.offset = readOptionalVector<2>(*jc, "offset", cc.offset,
                                          "entity.CircleCollider");
        cc.radius = readFloat(*jc, "radius", cc.radius, "entity.CircleCollider");
        cc.density = readFloat(*jc, "density", cc.density,
                               "entity.CircleCollider");
        cc.friction = readFloat(*jc, "friction", cc.friction,
                                "entity.CircleCollider");
        cc.restitution = readFloat(*jc, "restitution", cc.restitution,
                                   "entity.CircleCollider");
        cc.isSensor = readBool(*jc, "isSensor", cc.isSensor,
                               "entity.CircleCollider");
        cc.categoryBits = static_cast<std::uint16_t>(
            readInt(*jc, "category", cc.categoryBits, "entity.CircleCollider"));
        cc.maskBits = static_cast<std::uint16_t>(
            readInt(*jc, "mask", cc.maskBits, "entity.CircleCollider"));
    }
}

// CapsuleCollider
void writeCapsuleCollider([[maybe_unused]] entt::registry& reg, entt::entity e, json& ej) {
    // CapsuleCollider
    if (const auto* c = reg.try_get<CapsuleColliderComponent>(e)) {
        ej["CapsuleCollider"] = {
            {"offset", vec2ToJson(c->offset)}, {"radius", c->radius}, {"height", c->height},
            {"horizontal", c->horizontal}, {"density", c->density}, {"friction", c->friction},
            {"restitution", c->restitution}, {"isSensor", c->isSensor},
            {"category", static_cast<int>(c->categoryBits)}, {"mask", static_cast<int>(c->maskBits)},
        };
    }
}
void readCapsuleCollider([[maybe_unused]] Scene& scene, Entity e, const json& ej) {
    [[maybe_unused]] auto& reg = scene.getRegistry();
    // CapsuleCollider
    if (const auto* jc = optionalObject(ej, "CapsuleCollider", "entity")) {
        auto& c = e.addComponent<CapsuleColliderComponent>();
        const std::string ctx = "entity.CapsuleCollider";
        c.offset = readOptionalVector<2>(*jc, "offset", c.offset, ctx);
        c.radius = readFloat(*jc, "radius", c.radius, ctx);
        c.height = readFloat(*jc, "height", c.height, ctx);
        c.horizontal = readBool(*jc, "horizontal", c.horizontal, ctx);
        c.density = readFloat(*jc, "density", c.density, ctx);
        c.friction = readFloat(*jc, "friction", c.friction, ctx);
        c.restitution = readFloat(*jc, "restitution", c.restitution, ctx);
        c.isSensor = readBool(*jc, "isSensor", c.isSensor, ctx);
        c.categoryBits = static_cast<std::uint16_t>(readInt(*jc, "category", c.categoryBits, ctx));
        c.maskBits = static_cast<std::uint16_t>(readInt(*jc, "mask", c.maskBits, ctx));
    }
}

// PolygonCollider
void writePolygonCollider([[maybe_unused]] entt::registry& reg, entt::entity e, json& ej) {
    // PolygonCollider
    if (const auto* c = reg.try_get<PolygonColliderComponent>(e)) {
        ej["PolygonCollider"] = {
            {"points", pointsToJson(c->points)}, {"density", c->density},
            {"friction", c->friction}, {"restitution", c->restitution},
            {"isSensor", c->isSensor}, {"oneWay", c->oneWay},
            {"category", static_cast<int>(c->categoryBits)}, {"mask", static_cast<int>(c->maskBits)},
        };
    }
}
void readPolygonCollider([[maybe_unused]] Scene& scene, Entity e, const json& ej) {
    [[maybe_unused]] auto& reg = scene.getRegistry();
    // PolygonCollider
    if (const auto* jp = optionalObject(ej, "PolygonCollider", "entity")) {
        auto& c = e.addComponent<PolygonColliderComponent>();
        const std::string ctx = "entity.PolygonCollider";
        readPoints(*jp, "points", c.points, ctx);
        c.density = readFloat(*jp, "density", c.density, ctx);
        c.friction = readFloat(*jp, "friction", c.friction, ctx);
        c.restitution = readFloat(*jp, "restitution", c.restitution, ctx);
        c.isSensor = readBool(*jp, "isSensor", c.isSensor, ctx);
        c.oneWay = readBool(*jp, "oneWay", c.oneWay, ctx);
        c.categoryBits = static_cast<std::uint16_t>(readInt(*jp, "category", c.categoryBits, ctx));
        c.maskBits = static_cast<std::uint16_t>(readInt(*jp, "mask", c.maskBits, ctx));
    }
}

// ChainCollider
void writeChainCollider([[maybe_unused]] entt::registry& reg, entt::entity e, json& ej) {
    // ChainCollider
    if (const auto* c = reg.try_get<ChainColliderComponent>(e)) {
        ej["ChainCollider"] = {
            {"points", pointsToJson(c->points)}, {"closed", c->closed},
            {"friction", c->friction}, {"restitution", c->restitution}, {"oneWay", c->oneWay},
            {"category", static_cast<int>(c->categoryBits)}, {"mask", static_cast<int>(c->maskBits)},
        };
    }
}
void readChainCollider([[maybe_unused]] Scene& scene, Entity e, const json& ej) {
    [[maybe_unused]] auto& reg = scene.getRegistry();
    // ChainCollider
    if (const auto* jp = optionalObject(ej, "ChainCollider", "entity")) {
        auto& c = e.addComponent<ChainColliderComponent>();
        const std::string ctx = "entity.ChainCollider";
        readPoints(*jp, "points", c.points, ctx);
        c.closed = readBool(*jp, "closed", c.closed, ctx);
        c.friction = readFloat(*jp, "friction", c.friction, ctx);
        c.restitution = readFloat(*jp, "restitution", c.restitution, ctx);
        c.oneWay = readBool(*jp, "oneWay", c.oneWay, ctx);
        c.categoryBits = static_cast<std::uint16_t>(readInt(*jp, "category", c.categoryBits, ctx));
        c.maskBits = static_cast<std::uint16_t>(readInt(*jp, "mask", c.maskBits, ctx));
    }
}

// NavigationAgent
void writeNavigationAgent([[maybe_unused]] entt::registry& reg, entt::entity e, json& ej) {
    // NavigationAgent
    if (const auto* a = reg.try_get<NavigationAgentComponent>(e)) {
        ej["NavigationAgent"] = {
            {"speed", a->speed}, {"arriveDistance", a->arriveDistance},
            {"repathInterval", a->repathInterval}, {"autoMove", a->autoMove},
            {"followTarget", a->followTarget},
        };
    }
}
void readNavigationAgent([[maybe_unused]] Scene& scene, Entity e, const json& ej) {
    [[maybe_unused]] auto& reg = scene.getRegistry();
    // NavigationAgent
    if (const auto* ja = optionalObject(ej, "NavigationAgent", "entity")) {
        auto& a = e.addComponent<NavigationAgentComponent>();
        const std::string ctx = "entity.NavigationAgent";
        a.speed = readFloat(*ja, "speed", a.speed, ctx);
        a.arriveDistance = readFloat(*ja, "arriveDistance", a.arriveDistance, ctx);
        a.repathInterval = readFloat(*ja, "repathInterval", a.repathInterval, ctx);
        a.autoMove = readBool(*ja, "autoMove", a.autoMove, ctx);
        a.followTarget = readString(*ja, "followTarget", a.followTarget, ctx);
    }
}

// CharacterBody
void writeCharacterBody([[maybe_unused]] entt::registry& reg, entt::entity e, json& ej) {
    // CharacterBody
    if (const auto* c = reg.try_get<CharacterBodyComponent>(e)) {
        ej["CharacterBody"] = {
            {"gravityScale", c->gravityScale}, {"floorMaxAngle", c->floorMaxAngle},
            {"floorSnap", c->floorSnap}, {"stopOnSlope", c->stopOnSlope}, {"pushForce", c->pushForce},
        };
    }
}
void readCharacterBody([[maybe_unused]] Scene& scene, Entity e, const json& ej) {
    [[maybe_unused]] auto& reg = scene.getRegistry();
    // CharacterBody
    if (const auto* jc = optionalObject(ej, "CharacterBody", "entity")) {
        auto& c = e.addComponent<CharacterBodyComponent>();
        const std::string ctx = "entity.CharacterBody";
        c.gravityScale = readFloat(*jc, "gravityScale", c.gravityScale, ctx);
        c.floorMaxAngle = readFloat(*jc, "floorMaxAngle", c.floorMaxAngle, ctx);
        c.floorSnap = readFloat(*jc, "floorSnap", c.floorSnap, ctx);
        c.stopOnSlope = readBool(*jc, "stopOnSlope", c.stopOnSlope, ctx);
        c.pushForce = readFloat(*jc, "pushForce", c.pushForce, ctx);
    }
}

// Joint
void writeJoint([[maybe_unused]] entt::registry& reg, entt::entity e, json& ej) {
    // Joint
    if (const auto* j = reg.try_get<JointComponent>(e)) {
        ej["Joint"] = {
            {"type", physicsJointName(j->type)}, {"connectedTo", j->connectedTo},
            {"anchor", vec2ToJson(j->anchor)}, {"connectedAnchor", vec2ToJson(j->connectedAnchor)},
            {"collideConnected", j->collideConnected}, {"useLimits", j->useLimits},
            {"lower", j->lower}, {"upper", j->upper}, {"motor", j->motor},
            {"motorSpeed", j->motorSpeed}, {"maxMotorForce", j->maxMotorForce},
            {"length", j->length}, {"stiffness", j->stiffness}, {"damping", j->damping},
            {"axis", vec2ToJson(j->axis)},
        };
    }
}
void readJoint([[maybe_unused]] Scene& scene, Entity e, const json& ej) {
    [[maybe_unused]] auto& reg = scene.getRegistry();
    // Joint
    if (const auto* jj = optionalObject(ej, "Joint", "entity")) {
        auto& j = e.addComponent<JointComponent>();
        const std::string ctx = "entity.Joint";
        j.type = readPhysicsJoint(*jj, "type", j.type, ctx);
        j.connectedTo = readString(*jj, "connectedTo", j.connectedTo, ctx);
        j.anchor = readOptionalVector<2>(*jj, "anchor", j.anchor, ctx);
        j.connectedAnchor = readOptionalVector<2>(*jj, "connectedAnchor", j.connectedAnchor, ctx);
        j.collideConnected = readBool(*jj, "collideConnected", j.collideConnected, ctx);
        j.useLimits = readBool(*jj, "useLimits", j.useLimits, ctx);
        j.lower = readFloat(*jj, "lower", j.lower, ctx);
        j.upper = readFloat(*jj, "upper", j.upper, ctx);
        j.motor = readBool(*jj, "motor", j.motor, ctx);
        j.motorSpeed = readFloat(*jj, "motorSpeed", j.motorSpeed, ctx);
        j.maxMotorForce = readFloat(*jj, "maxMotorForce", j.maxMotorForce, ctx);
        j.length = readFloat(*jj, "length", j.length, ctx);
        j.stiffness = readFloat(*jj, "stiffness", j.stiffness, ctx);
        j.damping = readFloat(*jj, "damping", j.damping, ctx);
        j.axis = readOptionalVector<2>(*jj, "axis", j.axis, ctx);
    }
}

// SpriteAnimation
void writeSpriteAnimation([[maybe_unused]] entt::registry& reg, entt::entity e, json& ej) {
    // SpriteAnimation
    if (reg.all_of<SpriteAnimationComponent>(e)) {
        auto& a = reg.get<SpriteAnimationComponent>(e);
        ej["SpriteAnimation"] = {
            {"frameCount",   a.frameCount},
            {"currentFrame", a.currentFrame},
            {"fps",          a.fps},
            {"loop",         a.loop},
            {"playing",      a.playing},
            {"columns",      a.columns},
            {"rows",         a.rows},
        };
    }
}
void readSpriteAnimation([[maybe_unused]] Scene& scene, Entity e, const json& ej) {
    [[maybe_unused]] auto& reg = scene.getRegistry();
    // SpriteAnimation
    if (const auto* ja = optionalObject(ej, "SpriteAnimation", "entity")) {
        auto& a = e.addComponent<SpriteAnimationComponent>();
        a.frameCount = readInt(*ja, "frameCount", a.frameCount,
                               "entity.SpriteAnimation");
        a.currentFrame = readInt(*ja, "currentFrame", a.currentFrame,
                                 "entity.SpriteAnimation");
        a.fps = readFloat(*ja, "fps", a.fps, "entity.SpriteAnimation");
        a.loop = readBool(*ja, "loop", a.loop, "entity.SpriteAnimation");
        a.playing = readBool(*ja, "playing", a.playing,
                             "entity.SpriteAnimation");
        a.columns = readInt(*ja, "columns", a.columns,
                            "entity.SpriteAnimation");
        a.rows = readInt(*ja, "rows", a.rows, "entity.SpriteAnimation");
        // Aralık dışı değerler düzeltilir: tek bir alan bütün sahneyi açılmaz yapmasın.
        a.frameCount = std::max(1, a.frameCount);
        a.columns = std::max(1, a.columns);
        a.rows = std::max(1, a.rows);
        a.currentFrame = std::clamp(a.currentFrame, 0, a.frameCount - 1);
        a.fps = std::max(0.f, a.fps);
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

// Tilemap
void writeTilemap([[maybe_unused]] entt::registry& reg, entt::entity e, json& ej) {
    // Tilemap (v3)
    if (reg.all_of<TilemapComponent>(e)) {
        auto& tm = reg.get<TilemapComponent>(e);
        ej["Tilemap"] = {
            {"tilesetPath",       tm.tilesetPath},
            {"tilesetColumns",    tm.tilesetColumns},
            {"tilesetRows",       tm.tilesetRows},
            {"width",             tm.width},
            {"height",            tm.height},
            {"cellSize",          tm.cellSize},
            {"layer",             tm.layer},
            {"tint",              vec4ToJson(tm.tint)},
            {"generateColliders", tm.generateColliders},
            {"tiles",             tm.tiles},          // vector<int> → JSON dizisi
        };
        if (tm.filter != SamplerFilter::Default)
            ej["Tilemap"]["filter"] = filterName(tm.filter);
        if (tm.castShadows)
            ej["Tilemap"]["castShadows"] = true;
    }
}
void readTilemap([[maybe_unused]] Scene& scene, Entity e, const json& ej) {
    [[maybe_unused]] auto& reg = scene.getRegistry();
    // Tilemap (v3)
    if (const auto* jt = optionalObject(ej, "Tilemap", "entity")) {
        auto& tm = e.addComponent<TilemapComponent>();
        tm.tilesetPath = readString(*jt, "tilesetPath", tm.tilesetPath,
                                    "entity.Tilemap");
        tm.tilesetColumns = readInt(*jt, "tilesetColumns", tm.tilesetColumns,
                                    "entity.Tilemap");
        tm.tilesetRows = readInt(*jt, "tilesetRows", tm.tilesetRows,
                                 "entity.Tilemap");
        tm.width = readInt(*jt, "width", tm.width, "entity.Tilemap");
        tm.height = readInt(*jt, "height", tm.height, "entity.Tilemap");
        tm.cellSize = readFloat(*jt, "cellSize", tm.cellSize, "entity.Tilemap");
        tm.layer = readInt(*jt, "layer", tm.layer, "entity.Tilemap");
        tm.tint = readOptionalVector<4>(*jt, "tint", tm.tint, "entity.Tilemap");
        tm.generateColliders = readBool(*jt, "generateColliders",
                                        tm.generateColliders, "entity.Tilemap");
        tm.filter = readFilter(*jt, "filter", tm.filter, "entity.Tilemap");
        tm.castShadows = readBool(*jt, "castShadows", tm.castShadows, "entity.Tilemap");

        constexpr std::size_t maxTileCount = 16u * 1024u * 1024u;
        tm.width = std::max(1, tm.width);
        tm.height = std::max(1, tm.height);
        tm.tilesetColumns = std::max(1, tm.tilesetColumns);
        tm.tilesetRows = std::max(1, tm.tilesetRows);
        if (tm.cellSize <= 0.f) tm.cellSize = 32.f;
        const auto tileCount = static_cast<std::size_t>(tm.width)
                             * static_cast<std::size_t>(tm.height);
        if (tileCount > maxTileCount)
            schemaError("entity.Tilemap", "tile count exceeds safety limit");

        tm.tiles = readIntArray(*jt, "tiles", "entity.Tilemap");
        // Boş dizi "henüz boyanmamış harita"dır. Boyu uymayan dizi (elle
        // düzenlenmiş dosya) kırpılır ya da boş hücrelerle tamamlanır.
        if (!tm.tiles.empty() && tm.tiles.size() != tileCount)
            LOG_WARN("Tilemap '" << e.getComponent<TagComponent>().name << "': hücre sayısı " << tm.tiles.size()
                     << ", beklenen " << tileCount << " — fazlası atıldı / eksiği boş");
        tm.tiles.resize(tileCount, 0);
        if (!tm.tilesetPath.empty())
            tm.tilesetTexture = AssetManager::loadTexture(tm.tilesetPath);
    }
}

// ParticleEmitter
void writeParticleEmitter([[maybe_unused]] entt::registry& reg, entt::entity e, json& ej) {
    // ParticleEmitter (v3) — runtime havuzu YAZILMAZ
    if (reg.all_of<ParticleEmitterComponent>(e)) {
        auto& p = reg.get<ParticleEmitterComponent>(e);
        ej["ParticleEmitter"] = {
            {"emitting",     p.emitting},
            {"emissionRate", p.emissionRate},
            {"maxParticles", p.maxParticles},
            {"spawnRadius",  p.spawnRadius},
            {"lifeMin",      p.lifeMin},
            {"lifeMax",      p.lifeMax},
            {"velMin",       vec2ToJson(p.velMin)},
            {"velMax",       vec2ToJson(p.velMax)},
            {"gravity",      p.gravity},
            {"sizeStart",    p.sizeStart},
            {"sizeEnd",      p.sizeEnd},
            {"colorStart",   vec4ToJson(p.colorStart)},
            {"colorEnd",     vec4ToJson(p.colorEnd)},
            {"texturePath",  p.texturePath},
            {"layer",        p.layer},
            {"preview",      p.preview},
            {"autoDestroy",  p.autoDestroy},
        };
        if (p.blend != BlendMode::Mix)
            ej["ParticleEmitter"]["blend"] = blendName(p.blend);
        if (p.unshaded)
            ej["ParticleEmitter"]["unshaded"] = true;
    }
}
void readParticleEmitter([[maybe_unused]] Scene& scene, Entity e, const json& ej) {
    [[maybe_unused]] auto& reg = scene.getRegistry();
    // ParticleEmitter (v3)
    if (const auto* jp = optionalObject(ej, "ParticleEmitter", "entity")) {
        auto& p = e.addComponent<ParticleEmitterComponent>();
        p.emitting = readBool(*jp, "emitting", p.emitting,
                              "entity.ParticleEmitter");
        p.emissionRate = readFloat(*jp, "emissionRate", p.emissionRate,
                                   "entity.ParticleEmitter");
        p.maxParticles = readInt(*jp, "maxParticles", p.maxParticles,
                                 "entity.ParticleEmitter");
        p.spawnRadius = readFloat(*jp, "spawnRadius", p.spawnRadius,
                                  "entity.ParticleEmitter");
        p.lifeMin = readFloat(*jp, "lifeMin", p.lifeMin,
                              "entity.ParticleEmitter");
        p.lifeMax = readFloat(*jp, "lifeMax", p.lifeMax,
                              "entity.ParticleEmitter");
        p.velMin = readOptionalVector<2>(*jp, "velMin", p.velMin,
                                         "entity.ParticleEmitter");
        p.velMax = readOptionalVector<2>(*jp, "velMax", p.velMax,
                                         "entity.ParticleEmitter");
        p.gravity = readFloat(*jp, "gravity", p.gravity,
                              "entity.ParticleEmitter");
        p.sizeStart = readFloat(*jp, "sizeStart", p.sizeStart,
                                "entity.ParticleEmitter");
        p.sizeEnd = readFloat(*jp, "sizeEnd", p.sizeEnd,
                              "entity.ParticleEmitter");
        p.colorStart = readOptionalVector<4>(*jp, "colorStart", p.colorStart,
                                             "entity.ParticleEmitter");
        p.colorEnd = readOptionalVector<4>(*jp, "colorEnd", p.colorEnd,
                                           "entity.ParticleEmitter");
        p.texturePath = readString(*jp, "texturePath", p.texturePath,
                                   "entity.ParticleEmitter");
        p.layer = readInt(*jp, "layer", p.layer, "entity.ParticleEmitter");
        p.preview = readBool(*jp, "preview", p.preview,
                             "entity.ParticleEmitter");
        p.autoDestroy = readBool(*jp, "autoDestroy", p.autoDestroy,
                                 "entity.ParticleEmitter");
        p.blend = readBlend(*jp, "blend", p.blend, "entity.ParticleEmitter");
        p.unshaded = readBool(*jp, "unshaded", p.unshaded, "entity.ParticleEmitter");
        p.maxParticles = std::clamp(p.maxParticles, 0, 1000000);
        p.lifeMin = std::max(0.f, p.lifeMin);
        p.lifeMax = std::max(p.lifeMin, p.lifeMax);
        p.emissionRate = std::max(0.f, p.emissionRate);
        if (!p.texturePath.empty())
            p.textureID = AssetManager::loadTexture(p.texturePath);
    }
}

// ── Genel alan kaydı/yüklemesi (Faz B8b) ─────────────────────────────────────
// describe<T> ile tanımlanan bileşenler: her alan türüne göre yazılır/okunur.
// Okuma, elle yazılmış bloklarla aynı denetimleri yapar (aynı hata iletileri).
json fieldToJson(const FieldInfo& f, const void* component) {
    const void* p = f.access(const_cast<void*>(component));
    switch (f.type) {
    case FieldType::Bool:   return *static_cast<const bool*>(p);
    case FieldType::Int:    return *static_cast<const int*>(p);
    case FieldType::Float:  return *static_cast<const float*>(p);
    case FieldType::Vec2:   return vec2ToJson(*static_cast<const glm::vec2*>(p));
    case FieldType::Vec3:   return vec3ToJson(*static_cast<const glm::vec3*>(p));
    case FieldType::Vec4:   return vec4ToJson(*static_cast<const glm::vec4*>(p));
    case FieldType::String: return *static_cast<const std::string*>(p);
    case FieldType::Points: return pointsToJson(*static_cast<const std::vector<glm::vec2>*>(p));
    case FieldType::Enum: {
        const int value = f.getEnum(component);
        for (const EnumName& n : f.enums)
            if (n.value == value) return n.name;
        return f.enums.empty() ? json() : json(f.enums.front().name);
    }
    }
    return {};
}

bool fieldEquals(const FieldInfo& f, const void* a, const void* b) {
    const void* pa = f.access(const_cast<void*>(a));
    const void* pb = f.access(const_cast<void*>(b));
    switch (f.type) {
    case FieldType::Bool:   return *static_cast<const bool*>(pa) == *static_cast<const bool*>(pb);
    case FieldType::Int:    return *static_cast<const int*>(pa) == *static_cast<const int*>(pb);
    case FieldType::Float:  return *static_cast<const float*>(pa) == *static_cast<const float*>(pb);
    case FieldType::Vec2:   return *static_cast<const glm::vec2*>(pa) == *static_cast<const glm::vec2*>(pb);
    case FieldType::Vec3:   return *static_cast<const glm::vec3*>(pa) == *static_cast<const glm::vec3*>(pb);
    case FieldType::Vec4:   return *static_cast<const glm::vec4*>(pa) == *static_cast<const glm::vec4*>(pb);
    case FieldType::String: return *static_cast<const std::string*>(pa) == *static_cast<const std::string*>(pb);
    case FieldType::Points:
        return *static_cast<const std::vector<glm::vec2>*>(pa) == *static_cast<const std::vector<glm::vec2>*>(pb);
    case FieldType::Enum:   return f.getEnum(a) == f.getEnum(b);
    }
    return false;
}

template <int N>
void clampVector(glm::vec<N, float, glm::defaultp>& v, const FieldInfo& f) {
    for (int i = 0; i < N; ++i) v[i] = std::clamp(v[i], f.loadMin, f.loadMax);
}

void readField(const FieldInfo& f, const json& object, void* component, const std::string& ctx) {
    void* p = f.access(component);
    switch (f.type) {
    case FieldType::Bool: {
        auto& v = *static_cast<bool*>(p);
        v = readBool(object, f.key, v, ctx);
        break;
    }
    case FieldType::Int: {
        auto& v = *static_cast<int*>(p);
        v = readInt(object, f.key, v, ctx);
        if (std::isfinite(f.loadMin)) v = std::max(v, static_cast<int>(f.loadMin));
        if (std::isfinite(f.loadMax)) v = std::min(v, static_cast<int>(f.loadMax));
        break;
    }
    case FieldType::Float: {
        auto& v = *static_cast<float*>(p);
        v = std::clamp(readFloat(object, f.key, v, ctx), f.loadMin, f.loadMax);
        break;
    }
    case FieldType::Vec2: {
        auto& v = *static_cast<glm::vec2*>(p);
        v = readOptionalVector<2>(object, f.key, v, ctx);
        clampVector<2>(v, f);
        break;
    }
    case FieldType::Vec3: {
        auto& v = *static_cast<glm::vec3*>(p);
        v = readOptionalVector<3>(object, f.key, v, ctx);
        clampVector<3>(v, f);
        break;
    }
    case FieldType::Vec4: {
        auto& v = *static_cast<glm::vec4*>(p);
        v = readOptionalVector<4>(object, f.key, v, ctx);
        clampVector<4>(v, f);
        break;
    }
    case FieldType::String: {
        auto& v = *static_cast<std::string*>(p);
        v = readString(object, f.key, v, ctx);
        break;
    }
    case FieldType::Points:
        readPoints(object, f.key, *static_cast<std::vector<glm::vec2>*>(p), ctx);
        break;
    case FieldType::Enum: {
        const std::string v = readString(object, f.key, "", ctx);
        if (v.empty()) break;   // yok ya da boş: varsayılan kalır
        bool found = false;
        for (const EnumName& n : f.enums)
            if (sameName(v, n.name)) {
                f.setEnum(component, n.value);
                found = true;
                break;
            }
        if (!found) schemaError(ctx + "." + f.key, std::string("unknown ") + f.enumWhat + " '" + v + "'");
        break;
    }
    }
}

void writeFields(const ComponentInfo& info, entt::registry& reg, entt::entity e, json& ej) {
    const void* component = info.find(reg, e);
    if (!component) return;
    json out = json::object();
    for (const FieldInfo& f : info.fields) {
        if (f.write == FieldWrite::IfNotDefault && fieldEquals(f, component, info.defaults)) continue;
        out[f.key] = fieldToJson(f, component);
    }
    if (info.afterWrite) info.afterWrite(component, out);
    ej[info.key] = std::move(out);
}

void readFields(const ComponentInfo& info, Scene& scene, Entity e, const json& ej) {
    const json* object = optionalObject(ej, info.key.c_str(), "entity");
    if (!object) return;
    void* component = info.emplace(scene.getRegistry(), e.getHandle());
    const std::string ctx = "entity." + info.key;
    for (const FieldInfo& f : info.fields) readField(f, *object, component, ctx);
    if (info.afterRead) info.afterRead(scene, e, component);
}

void registerBuiltinComponents() {
    // Sıra yükleme sırasıdır: fizik gövdesi çarpıştırıcılardan önce kurulur,
    // script en sona yakın bağlanır. Yazılan JSON'da anahtarlar sıralıdır.
    int order = 0;
    ComponentRegistry::add({ "Sprite", order += 10, &writeSprite, &readSprite });
    ComponentRegistry::add(describe<Light2DComponent>("Light2D", order += 10, {
        MYENGINE_FIELD(Light2DComponent, color, "color"),
        MYENGINE_FIELD(Light2DComponent, energy, "energy").clampOnLoad(0.f),
        MYENGINE_FIELD(Light2DComponent, radius, "radius").clampOnLoad(0.f),
        MYENGINE_FIELD(Light2DComponent, falloff, "falloff").clampOnLoad(0.01f),
        MYENGINE_FIELD(Light2DComponent, height, "height").clampOnLoad(0.f),
        MYENGINE_FIELD(Light2DComponent, shadows, "shadows"),
        MYENGINE_FIELD(Light2DComponent, shadowSoftness, "shadowSoftness").clampOnLoad(0.f),
        MYENGINE_FIELD(Light2DComponent, enabled, "enabled"),
    }));
    ComponentRegistry::add(describe<ParallaxComponent>("Parallax", order += 10, {
        MYENGINE_FIELD(ParallaxComponent, scrollScale, "scrollScale"),
        MYENGINE_FIELD(ParallaxComponent, repeatSize, "repeatSize").clampOnLoad(0.f),
        MYENGINE_FIELD(ParallaxComponent, autoScroll, "autoScroll"),
    }));
    ComponentRegistry::add({ "ShaderMaterial", order += 10, &writeShaderMaterial, &readShaderMaterial });
    ComponentRegistry::add({ "Polygon2D", order += 10, &writePolygon2D, &readPolygon2D });
    ComponentRegistry::add({ "Line2D", order += 10, &writeLine2D, &readLine2D });
    ComponentRegistry::add(describe<LightOccluder2DComponent>("LightOccluder2D", order += 10, {
        MYENGINE_FIELD(LightOccluder2DComponent, points, "points"),
        MYENGINE_FIELD(LightOccluder2DComponent, closed, "closed"),
        MYENGINE_FIELD(LightOccluder2DComponent, frontLit, "frontLit"),
    }));
    ComponentRegistry::add(describe<CameraComponent>("Camera", order += 10, {
        MYENGINE_FIELD(CameraComponent, zoom, "zoom"),
        MYENGINE_FIELD(CameraComponent, nearPlane, "near"),
        MYENGINE_FIELD(CameraComponent, farPlane, "far"),
        MYENGINE_FIELD(CameraComponent, primary, "primary"),
        MYENGINE_FIELD(CameraComponent, followTag, "followTag"),
        MYENGINE_FIELD(CameraComponent, followOffset, "followOffset"),
        MYENGINE_FIELD(CameraComponent, followSmoothing, "followSmoothing"),
        MYENGINE_FIELD(CameraComponent, useLimits, "useLimits"),
        MYENGINE_FIELD(CameraComponent, limits, "limits"),
    }));
    ComponentRegistry::add({ "Text", order += 10, &writeText, &readText });
    ComponentRegistry::add({ "UIRect", order += 10, &writeUIRect, &readUIRect });
    ComponentRegistry::add({ "UIPanel", order += 10, &writeUIPanel, &readUIPanel });
    ComponentRegistry::add({ "UILabel", order += 10, &writeUILabel, &readUILabel });
    ComponentRegistry::add({ "UIImage", order += 10, &writeUIImage, &readUIImage });
    ComponentRegistry::add({ "UIButton", order += 10, &writeUIButton, &readUIButton });
    ComponentRegistry::add({ "UIProgressBar", order += 10, &writeUIProgressBar, &readUIProgressBar });
    ComponentRegistry::add({ "UISlider", order += 10, &writeUISlider, &readUISlider });
    ComponentRegistry::add({ "UICheckBox", order += 10, &writeUICheckBox, &readUICheckBox });
    ComponentRegistry::add({ "GPUParticles", order += 10, &writeGPUParticles, &readGPUParticles });
    ComponentRegistry::add({ "AnimationPlayer", order += 10, &writeAnimationPlayer, &readAnimationPlayer });
    ComponentRegistry::add({ "UIContainer", order += 10, &writeUIContainer, &readUIContainer });
    ComponentRegistry::add({ "AudioSource", order += 10, &writeAudioSource, &readAudioSource });
    ComponentRegistry::add({ "RigidBody", order += 10, &writeRigidBody, &readRigidBody });
    ComponentRegistry::add({ "BoxCollider", order += 10, &writeBoxCollider, &readBoxCollider });
    ComponentRegistry::add({ "CircleCollider", order += 10, &writeCircleCollider, &readCircleCollider });
    ComponentRegistry::add({ "CapsuleCollider", order += 10, &writeCapsuleCollider, &readCapsuleCollider });
    ComponentRegistry::add({ "PolygonCollider", order += 10, &writePolygonCollider, &readPolygonCollider });
    ComponentRegistry::add({ "ChainCollider", order += 10, &writeChainCollider, &readChainCollider });
    ComponentRegistry::add({ "NavigationAgent", order += 10, &writeNavigationAgent, &readNavigationAgent });
    ComponentRegistry::add({ "CharacterBody", order += 10, &writeCharacterBody, &readCharacterBody });
    ComponentRegistry::add({ "Joint", order += 10, &writeJoint, &readJoint });
    ComponentRegistry::add({ "SpriteAnimation", order += 10, &writeSpriteAnimation, &readSpriteAnimation });
    ComponentRegistry::add({ "Script", order += 10, &writeScript, &readScript });
    ComponentRegistry::add({ "Tilemap", order += 10, &writeTilemap, &readTilemap });
    ComponentRegistry::add({ "ParticleEmitter", order += 10, &writeParticleEmitter, &readParticleEmitter });
}

// Kayıt ilk kullanımda bir kez kurulur.
const std::vector<ComponentInfo>& components() {
    static const bool registered = (registerBuiltinComponents(), true);
    (void)registered;
    return ComponentRegistry::all();
}

} // namespace

static json entityToJson(entt::registry& reg, entt::entity e) {
    json ej;
    const auto* instance = reg.try_get<PrefabInstanceComponent>(e);

    // Tag
    if (reg.all_of<TagComponent>(e))
        ej["Tag"] = { {"name", reg.get<TagComponent>(e).name} };

    // Gruplar — boş liste yazmıyoruz ki sahne dosyaları gereksiz şişmesin.
    // Ancak prefab kökünün grupları örnekte silindiyse boş liste yazılır;
    // yoksa yüklemede prefab'ın grupları geri gelirdi.
    if (const auto* gc = reg.try_get<GroupComponent>(e); gc && !gc->groups.empty())
        ej["Groups"] = gc->groups;
    else if (instance && prefabRootHasGroups(instance->source))
        ej["Groups"] = json::array();

    // Transform
    if (reg.all_of<TransformComponent>(e)) {
        auto& t = reg.get<TransformComponent>(e);
        ej["Transform"] = {
            {"position", vec3ToJson(t.position)},
            {"rotation", vec3ToJson(t.rotation)},
            {"scale",    vec3ToJson(t.scale)},
        };
    }

    // Prefab örneği: kaynaktan gelen her şey (bileşenler, alt ağaç) dosyaya
    // YAZILMAZ; yalnız kaynak yolu ve örneğe sonradan eklenen çocuklar.
    if (instance) {
        ej["Prefab"] = { {"source", instance->source} };
        json extra = json::array();
        for (const entt::entity child : Hierarchy::children(reg, e))
            if (reg.valid(child) && !reg.all_of<PrefabPartComponent>(child))
                extra.push_back(entityToJson(reg, child));
        if (!extra.empty()) ej["Children"] = std::move(extra);
        return ej;
    }

    // Bileşenler (ComponentRegistry sırasıyla).
    for (const ComponentInfo& component : components())
        if (component.write) component.write(reg, e, ej);
        else if (component.find) writeFields(component, reg, e, ej);

    // Sahne ağacı: çocuklar ebeveynin içinde, sıralarıyla (dönüşümleri yerel).
    const auto& kids = Hierarchy::children(reg, e);
    if (!kids.empty()) {
        json children = json::array();
        for (const entt::entity child : kids)
            if (reg.valid(child)) children.push_back(entityToJson(reg, child));
        if (!children.empty()) ej["Children"] = std::move(children);
    }

    return ej;
}

// ══════════════════════════════════════════════════════════════════════════════
//  JSON → ENTITY
// ══════════════════════════════════════════════════════════════════════════════
static Entity instantiateSource(Scene& scene, const std::string& source,
                                const std::string& fallbackName);

static Entity entityFromJson(Scene& scene, const json& ej) {
    requireObject(ej, "entity");
    // İç içe "Children" derinliği sınırlı: bozuk/kötü niyetli bir dosya
    // özyinelemeyle yığını taşırıp editörü kapatmasın.
    static thread_local int depth = 0;
    struct DepthGuard { DepthGuard() { ++depth; } ~DepthGuard() { --depth; } } guard;
    if (depth > 256) schemaError("entity.Children", "hierarchy is nested too deeply");

    std::string name = "Entity";
    if (const auto* tag = optionalObject(ej, "Tag", "entity"))
        name = readString(*tag, "name", name, "entity.Tag");

    // ── Prefab örneği: alt ağaç kaynaktan, üstüne kökün ad/dönüşüm/grupları
    //    ve örneğe eklenmiş çocuklar.
    if (const auto* jp = optionalObject(ej, "Prefab", "entity")) {
        const std::string source = readString(*jp, "source", "", "entity.Prefab");
        if (source.empty()) schemaError("entity.Prefab.source", "expected a file path");
        Entity e = instantiateSource(scene, source, name);
        auto& reg = scene.getRegistry();
        if (ej.contains("Tag")) reg.get<TagComponent>(e.getHandle()).name = name;
        if (const auto* jt = optionalObject(ej, "Transform", "entity")) {
            auto& t = e.getComponent<TransformComponent>();
            t.position = readOptionalVector<3>(*jt, "position", t.position, "entity.Transform");
            t.rotation = readOptionalVector<3>(*jt, "rotation", t.rotation, "entity.Transform");
            t.scale = readOptionalVector<3>(*jt, "scale", t.scale, "entity.Transform");
        }
        if (const auto it = ej.find("Groups"); it != ej.end()) {
            if (!it->is_array()) schemaError("entity.Groups", "expected an array of strings");
            auto& gc = reg.get_or_emplace<GroupComponent>(e.getHandle());
            gc.groups.clear();
            for (const json& item : *it) {
                if (!item.is_string()) schemaError("entity.Groups", "expected an array of strings");
                gc.add(item.get<std::string>());
            }
        }
        if (const auto it = ej.find("Children"); it != ej.end()) {
            if (!it->is_array()) schemaError("entity.Children", "expected an array");
            for (const auto& cj : *it) {
                const Entity child = entityFromJson(scene, cj);
                Hierarchy::setParent(reg, child.getHandle(), e.getHandle(), /*keepWorld=*/false);
            }
        }
        return e;
    }

    Entity e = scene.createEntity(name);
    auto& reg = scene.getRegistry();

    // Transform (createEntity default ekler, override et)
    if (const auto* jt = optionalObject(ej, "Transform", "entity")) {
        auto& t = e.getComponent<TransformComponent>();
        t.position = readOptionalVector<3>(*jt, "position", t.position,
                                           "entity.Transform");
        t.rotation = readOptionalVector<3>(*jt, "rotation", t.rotation,
                                           "entity.Transform");
        t.scale = readOptionalVector<3>(*jt, "scale", t.scale,
                                        "entity.Transform");
    }

    // Gruplar
    if (ej.contains("Groups")) {
        const json& jg = ej["Groups"];
        if (!jg.is_array())
            schemaError("entity.Groups", "expected an array of strings");
        auto& gc = e.addComponent<GroupComponent>();
        for (const json& item : jg) {
            if (!item.is_string())
                schemaError("entity.Groups", "expected an array of strings");
            gc.add(item.get<std::string>());
        }
    }

    // Bileşenler (ComponentRegistry sırasıyla).
    for (const ComponentInfo& component : components())
        if (component.read) component.read(scene, e, ej);
        else if (component.emplace) readFields(component, scene, e, ej);

    // Çocuklar (iç içe). Dönüşümleri dosyada zaten yereldir.
    if (const auto it = ej.find("Children"); it != ej.end()) {
        if (!it->is_array()) schemaError("entity.Children", "expected an array");
        for (const auto& cj : *it) {
            const Entity child = entityFromJson(scene, cj);
            Hierarchy::setParent(reg, child.getHandle(), e.getHandle(), /*keepWorld=*/false);
        }
    }

    return e;
}

// ══════════════════════════════════════════════════════════════════════════════
//  SAHNE ↔ JSON (ortak çekirdek)
// ══════════════════════════════════════════════════════════════════════════════
static json environmentToJson(const EnvironmentSettings& e) {
    return {
        {"background", vec4ToJson(e.background)},
        {"ambientLight", vec3ToJson(e.ambientLight)},
        {"glow", {
            {"enabled", e.glow}, {"intensity", e.glowIntensity},
            {"threshold", e.glowThreshold}, {"spread", e.glowSpread},
        }},
        {"adjust", {
            {"enabled", e.adjust}, {"brightness", e.brightness}, {"contrast", e.contrast},
            {"saturation", e.saturation}, {"tint", vec3ToJson(e.tint)},
        }},
        {"vignette", {
            {"enabled", e.vignette}, {"intensity", e.vignetteIntensity},
            {"smoothness", e.vignetteSmoothness}, {"color", vec3ToJson(e.vignetteColor)},
        }},
    };
}

static EnvironmentSettings environmentFromJson(const json& in) {
    const std::string ctx = "scene.settings.environment";
    requireObject(in, ctx);
    EnvironmentSettings e;
    e.background = readOptionalVector<4>(in, "background", e.background, ctx);
    e.ambientLight = readOptionalVector<3>(in, "ambientLight", e.ambientLight, ctx);
    if (const auto* g = optionalObject(in, "glow", ctx)) {
        e.glow          = readBool(*g, "enabled", e.glow, ctx + ".glow");
        e.glowIntensity = std::clamp(readFloat(*g, "intensity", e.glowIntensity, ctx + ".glow"), 0.f, 10.f);
        e.glowThreshold = std::clamp(readFloat(*g, "threshold", e.glowThreshold, ctx + ".glow"), 0.f, 10.f);
        e.glowSpread    = std::clamp(readFloat(*g, "spread", e.glowSpread, ctx + ".glow"), 0.1f, 4.f);
    }
    if (const auto* a = optionalObject(in, "adjust", ctx)) {
        e.adjust     = readBool(*a, "enabled", e.adjust, ctx + ".adjust");
        e.brightness = std::clamp(readFloat(*a, "brightness", e.brightness, ctx + ".adjust"), 0.f, 8.f);
        e.contrast   = std::clamp(readFloat(*a, "contrast", e.contrast, ctx + ".adjust"), 0.f, 8.f);
        e.saturation = std::clamp(readFloat(*a, "saturation", e.saturation, ctx + ".adjust"), 0.f, 8.f);
        e.tint       = readOptionalVector<3>(*a, "tint", e.tint, ctx + ".adjust");
    }
    if (const auto* v = optionalObject(in, "vignette", ctx)) {
        e.vignette           = readBool(*v, "enabled", e.vignette, ctx + ".vignette");
        e.vignetteIntensity  = std::clamp(readFloat(*v, "intensity", e.vignetteIntensity, ctx + ".vignette"), 0.f, 1.f);
        e.vignetteSmoothness = std::clamp(readFloat(*v, "smoothness", e.vignetteSmoothness, ctx + ".vignette"), 0.f, 1.f);
        e.vignetteColor      = readOptionalVector<3>(*v, "color", e.vignetteColor, ctx + ".vignette");
    }
    return e;
}

static json settingsToJson(const SceneSettings& s) {
    json out = {
        {"gravity", {s.gravity.x, s.gravity.y}},
        {"music", s.music},
        {"musicVolume", s.musicVolume},
    };
    // Varsayılan ortam yazılmaz: eski sahne dosyaları kaydedilince değişmez.
    if (s.environment != EnvironmentSettings{})
        out["environment"] = environmentToJson(s.environment);
    if (s.navigation != NavigationSettings{})
        out["navigation"] = { {"cellSize", s.navigation.cellSize},
                              {"agentRadius", s.navigation.agentRadius},
                              {"diagonal", s.navigation.diagonal} };
    return out;
}

static SceneSettings settingsFromJson(const json& in) {
    requireObject(in, "scene.settings");
    SceneSettings s;
    s.gravity = readOptionalVector<2>(in, "gravity", s.gravity, "scene.settings");
    s.music = readString(in, "music", s.music, "scene.settings");
    s.musicVolume = std::clamp(readFloat(in, "musicVolume", s.musicVolume,
                                         "scene.settings"), 0.f, 1.f);
    if (in.contains("environment"))
        s.environment = environmentFromJson(in["environment"]);
    if (const auto* jn = optionalObject(in, "navigation", "scene.settings")) {
        const std::string ctx = "scene.settings.navigation";
        s.navigation.cellSize = std::clamp(readFloat(*jn, "cellSize", s.navigation.cellSize, ctx), 2.f, 1024.f);
        s.navigation.agentRadius = std::max(0.f, readFloat(*jn, "agentRadius", s.navigation.agentRadius, ctx));
        s.navigation.diagonal = readBool(*jn, "diagonal", s.navigation.diagonal, ctx);
    }
    return s;
}

static json sceneToJson(Scene& scene) {
    auto& reg = scene.getRegistry();
    json out;
    out["name"]     = scene.getName();
    out["settings"] = settingsToJson(scene.settings());
    out["entities"] = json::array();

    // ÖNEMLİ: entt view'ları TERS oluşturma sırasında iterasyon yapar.
    // Doğrudan yazsaydık her kaydet→yükle→kaydet döngüsü entity dizisini
    // ters çevirirdi (dosyada diff gürültüsü + undo sonrası sahte fark).
    // Handle'a göre artan sıralama oluşturma sırasını verir ve çıktıyı
    // BAYT-KARARLI yapar: serialize(deserialize(s)) == s.
    // Yalnız kökler yazılır; çocuklar ebeveynlerinin içinde ("Children").
    for (auto e : Hierarchy::roots(reg))
        out["entities"].push_back(entityToJson(reg, e));
    sanitizeNumbers(out);
    return out;
}

static void populateScene(Scene& scene, const json& in) {
    requireObject(in, "scene");
    const auto entitiesIt = in.find("entities");
    if (entitiesIt == in.end()) schemaError("scene", "missing 'entities' array");
    if (!entitiesIt->is_array()) schemaError("scene.entities", "expected an array");

    // v3: sahne adını da geri yükle — round-trip'in son eksik parçası.
    // (EditorHistory bayt-karşılaştırması için serialize(deserialize(s)) == s
    //  olmalı; ad geri gelmeyince her undo sonrası hayalet fark doğuyordu.)
    if (in.contains("name"))
        scene.setName(readString(in, "name", scene.getName(), "scene"));
    // Ayarsız eski sahne dosyaları varsayılanlarla açılır.
    if (in.contains("settings"))
        scene.settings() = settingsFromJson(in["settings"]);

    for (const auto& ej : *entitiesIt)
        entityFromJson(scene, ej);
}

namespace {
// Bir işlemin sahneye eklediği nesneleri kaydeder; işlem yarıda kalırsa
// yalnız onlar geri alınır. Bütün sahneyi önce/sonra taramak yerine EnTT'nin
// oluşturma sinyalini dinler: büyük sahnede spawn O(sahne) olmaz. İç içe
// kayıtlar (prefab içinde prefab) birbirinden bağımsızdır.
class CreationLog {
public:
    explicit CreationLog(Scene& scene) : m_scene(scene) {
        scene.getRegistry().on_construct<entt::entity>().connect<&CreationLog::add>(*this);
    }
    ~CreationLog() {
        m_scene.getRegistry().on_construct<entt::entity>().disconnect<&CreationLog::add>(*this);
    }
    CreationLog(const CreationLog&) = delete;
    CreationLog& operator=(const CreationLog&) = delete;

    void rollback() {
        auto& reg = m_scene.getRegistry();
        // Ebeveyn silinince çocukları da gider; sonraki kayıtlar geçersizdir.
        for (const entt::entity e : m_created)
            if (reg.valid(e)) m_scene.destroyEntity(Entity{ e, &m_scene });
        m_created.clear();
    }

private:
    void add(entt::registry&, entt::entity e) { m_created.push_back(e); }
    Scene& m_scene;
    std::vector<entt::entity> m_created;
};
} // namespace

// ══════════════════════════════════════════════════════════════════════════════
//  PREFAB ÖRNEKLERİ (iç içe sahneler)
// ══════════════════════════════════════════════════════════════════════════════
namespace {
// Şu an kurulmakta olan kaynaklar: bir prefab kendini (doğrudan ya da dolaylı)
// içerirse sonsuz özyineleme yerine yer tutucu kurulur.
std::vector<std::string>& loadingSources() {
    static thread_local std::vector<std::string> stack;
    return stack;
}
constexpr std::size_t kMaxPrefabDepth = 16;

Entity makePlaceholder(Scene& scene, const std::string& source, const std::string& name) {
    Entity e = scene.createEntity(name);
    auto& inst = e.addComponent<PrefabInstanceComponent>();
    inst.source = source;
    inst.missing = true;
    return e;
}

// Kök örnek olur; altındaki (başka bir örneğe ait olmayan) nesneler parçası.
// İç içe örneğin parçaları kendi köküne bağlı kalır: bağlantı koparılınca
// iç örnek yine örnek olarak kalsın diye.
void markInstance(entt::registry& reg, entt::entity root, const std::string& source) {
    reg.remove<PrefabPartComponent>(root);
    auto& inst = reg.emplace_or_replace<PrefabInstanceComponent>(root);
    inst.source = source;
    inst.missing = false;
    std::vector<entt::entity> subtree;
    Hierarchy::collectSubtree(reg, root, subtree);
    for (std::size_t i = 1; i < subtree.size(); ++i)
        if (!reg.all_of<PrefabPartComponent>(subtree[i]))
            reg.emplace<PrefabPartComponent>(subtree[i]).instanceRoot = root;
}
} // namespace

// Ayrıştırılmış prefab önbellekte: oyunda aynı prefab sık örneklenir
// (mermi, efekt). Paketli oyunda dosya değişmez; editörde checkStamp ise
// değişiklik zamanı farklıysa yeniden okunur. Okunamazsa nullptr.
static const json* prefabSource(const std::string& source, bool checkStamp) {
    struct CachedSource { json doc; std::filesystem::file_time_type stamp{}; bool stamped = false; };
    static std::unordered_map<std::string, CachedSource> cache;
    auto cached = cache.find(source);
    std::error_code stampEc;
    const bool packed = VirtualFS::mounted();
    if (cached != cache.end() && (packed || !checkStamp)) return &cached->second.doc;
    const auto stamp = packed ? std::filesystem::file_time_type{}
                              : std::filesystem::last_write_time(std::filesystem::u8path(source), stampEc);
    if (cached != cache.end() && !stampEc && cached->second.stamped && cached->second.stamp == stamp)
        return &cached->second.doc;
    std::string text;
    if (!VirtualFS::readFile(source, text)) {
        LOG_WARN("Prefab kaynağı bulunamadı: " << source);
        if (cached != cache.end()) cache.erase(cached);
        return nullptr;
    }
    CachedSource entry;
    try { entry.doc = json::parse(text); }
    catch (const std::exception& ex) {
        LOG_ERROR("Prefab okunamadı: " << source << " (" << ex.what() << ")");
        if (cached != cache.end()) cache.erase(cached);
        return nullptr;
    }
    entry.stamp = stamp;
    entry.stamped = !packed && !stampEc;
    return &cache.insert_or_assign(source, std::move(entry)).first->second.doc;
}

// Prefab kaynağının kökü grup taşıyor mu (örnekte gruplar silindiyse bunu
// dosyaya yazmak için). Birden çok köklü prefab'ın ortak kökü grupsuzdur.
static bool prefabRootHasGroups(const std::string& source) {
    const json* doc = prefabSource(source, /*checkStamp=*/false);
    if (!doc || !doc->is_object()) return false;
    const json* root = doc;
    if (const auto it = doc->find("entity"); it != doc->end()) root = &*it;
    else if (const auto list = doc->find("entities"); list != doc->end()) {
        if (!list->is_array() || list->size() != 1) return false;
        root = &(*list)[0];
    }
    if (!root->is_object()) return false;
    const auto groups = root->find("Groups");
    return groups != root->end() && groups->is_array() && !groups->empty();
}

// Kaynağı okuyup sahnede kurar. Kök PrefabInstance, altındaki her nesne
// PrefabPart alır. Açılamayan kaynak sahneyi bozmaz: referansı koruyan bir
// yer tutucu kurulur (kaydedince kaynak yolu kaybolmaz).
static Entity instantiateSource(Scene& scene, const std::string& source,
                                const std::string& fallbackName) {
    auto& stack = loadingSources();
    if (std::find(stack.begin(), stack.end(), source) != stack.end() ||
        stack.size() >= kMaxPrefabDepth) {
        LOG_ERROR("Prefab kendini içeriyor ya da çok derin: " << source);
        return makePlaceholder(scene, source, fallbackName);
    }

    const json* doc = prefabSource(source, /*checkStamp=*/true);
    if (!doc) return makePlaceholder(scene, source, fallbackName);
    const json& in = *doc;

    auto& reg = scene.getRegistry();
    CreationLog created(scene);
    stack.push_back(source);
    Entity root;
    try {
        const json* rootJson = nullptr;
        const json* entities = nullptr;
        requireObject(in, "prefab");
        if (in.contains("entity")) rootJson = &in.at("entity");       // eski biçim
        else if (in.contains("entities")) {
            if (!in.at("entities").is_array()) schemaError("prefab.entities", "expected an array");
            entities = &in.at("entities");
            if (entities->size() == 1) rootJson = &(*entities)[0];
        } else rootJson = &in;

        if (rootJson) {
            root = entityFromJson(scene, *rootJson);
        } else {
            // Birden çok kök (bütün bir sahne): dosya adında ortak bir kök.
            std::string stem = std::filesystem::path(source).stem().string();
            if (stem.size() > 7 && stem.compare(stem.size() - 7, 7, ".prefab") == 0)
                stem.resize(stem.size() - 7);
            root = scene.createEntity(stem.empty() ? fallbackName : stem);
            for (const auto& ej : *entities) {
                const Entity child = entityFromJson(scene, ej);
                Hierarchy::setParent(reg, child.getHandle(), root.getHandle(), false);
            }
        }
    }
    catch (const std::exception& ex) {
        stack.pop_back();
        created.rollback();
        LOG_ERROR("Prefab kurulamadı: " << source << " (" << ex.what() << ")");
        return makePlaceholder(scene, source, fallbackName);
    }
    stack.pop_back();

    markInstance(reg, root.getHandle(), source);
    return root;
}


// Parse + tüm component inşası önce geçici bir sahnede tamamlanır.
// Böylece bozuk bir entity, canlı sahneye kendinden önceki entity'leri eklemiş
// halde bırakamaz. Başarılı commit sırasında beklenmedik bir exception
// olursa yalnızca bu işlemin eklediği handle'lar geri alınır.
// Son başarısız sahne okumasının nedeni (editör durum çubuğunda gösterir).
static std::string s_lastError;

const std::string& SceneSerializer::lastError() { return s_lastError; }

static bool appendSceneTransactional(Scene& scene, const json& input,
                                     const char* operation) {
    json normalized;
    const bool hasName = input.is_object() && input.contains("name");
    const bool hasSettings = input.is_object() && input.contains("settings");
    std::string stagedName;
    SceneSettings stagedSettings;

    try {
        Scene staging(scene.getName());
        populateScene(staging, input);
        stagedName = staging.getName();
        stagedSettings = staging.settings();
        normalized = sceneToJson(staging);
    }
    catch (const std::exception& ex) {
        LOG_ERROR(operation << ": " << ex.what());
        s_lastError = ex.what();
        return false;
    }
    catch (...) {
        LOG_ERROR(operation << ": unknown scene conversion error");
        s_lastError = "unknown scene conversion error";
        return false;
    }

    CreationLog created(scene);
    try {
        for (const auto& entityJson : normalized["entities"])
            entityFromJson(scene, entityJson);
        if (hasName) scene.setName(stagedName);
        if (hasSettings) scene.settings() = stagedSettings;
        return true;
    }
    catch (const std::exception& ex) {
        created.rollback();
        LOG_ERROR(operation << " commit: " << ex.what());
        return false;
    }
    catch (...) {
        created.rollback();
        LOG_ERROR(operation << " commit: unknown error");
        return false;
    }
}

// ══════════════════════════════════════════════════════════════════════════════
//  DOSYA TABANLI API
// ══════════════════════════════════════════════════════════════════════════════
bool SceneSerializer::serialize(Scene& scene, const std::string& path) {
    json out;
    try {
        out = sceneToJson(scene);
    }
    catch (const std::exception& ex) {
        LOG_ERROR("Scene serialization failed: " << ex.what());
        return false;
    }
    if (!writeJsonAtomically(out, path, "scene")) return false;

    LOG_INFO("Scene serialized: " << path << " (" << out["entities"].size() << " entities)");
    return true;
}

bool SceneSerializer::deserialize(Scene& scene, const std::string& path) {
    s_lastError.clear();
    std::string text;
    if (!VirtualFS::readFile(path, text)) {
        LOG_ERROR("Scene file not found: " << path);
        s_lastError = "file not found";
        return false;
    }
    json in;
    try { in = json::parse(text); }
    catch (const std::exception& ex) {
        LOG_ERROR("JSON parse error: " << ex.what());
        s_lastError = ex.what();
        return false;
    }
    if (!appendSceneTransactional(scene, in, "Scene deserialization failed"))
        return false;
    LOG_INFO("Scene deserialized: " << path << " ("
             << in["entities"].size() << " entities)");
    return true;
}

// ══════════════════════════════════════════════════════════════════════════════
//  BELLEK TABANLI API (undo/redo anlık görüntüleri)
//  dump() indent'siz üretilir — hem hızlı hem karşılaştırması ucuz.
// ══════════════════════════════════════════════════════════════════════════════
bool SceneSerializer::serializeToString(Scene& scene, std::string& out) {
    try { out = sceneToJson(scene).dump(-1, ' ', false, json::error_handler_t::replace); }
    catch (const std::exception& ex) {
        LOG_ERROR("serializeToString: " << ex.what());
        return false;
    }
    return true;
}

bool SceneSerializer::deserializeFromString(Scene& scene, const std::string& jsonText) {
    json in;
    try { in = json::parse(jsonText); }
    catch (const std::exception& ex) {
        LOG_ERROR("deserializeFromString parse: " << ex.what());
        return false;
    }
    return appendSceneTransactional(scene, in,
                                    "deserializeFromString failed");
}

// ══════════════════════════════════════════════════════════════════════════════
//  ENTITY ARAÇLARI — çoğaltma & prefab
// ══════════════════════════════════════════════════════════════════════════════
static entt::entity addEntityTransactional(Scene& scene, const json& input,
                                           const char* operation) {
    json normalized;
    try {
        Scene staging("Entity validation");
        entityFromJson(staging, input);
        normalized = sceneToJson(staging)["entities"].at(0);
    }
    catch (const std::exception& ex) {
        LOG_ERROR(operation << ": " << ex.what());
        return entt::null;
    }

    CreationLog created(scene);
    try {
        return entityFromJson(scene, normalized).getHandle();
    }
    catch (const std::exception& ex) {
        created.rollback();
        LOG_ERROR(operation << " commit: " << ex.what());
        return entt::null;
    }
    catch (...) {
        created.rollback();
        LOG_ERROR(operation << " commit: unknown error");
        return entt::null;
    }
}

entt::entity SceneSerializer::duplicateEntity(Scene& scene, entt::entity src) {
    auto& reg = scene.getRegistry();
    if (!reg.valid(src)) return entt::null;

    json ej;
    try { ej = entityToJson(reg, src); sanitizeNumbers(ej); }
    catch (const std::exception& ex) {
        LOG_ERROR("duplicateEntity: " << ex.what());
        return entt::null;
    }

    const entt::entity h = addEntityTransactional(scene, ej, "duplicateEntity");
    if (h == entt::null) return entt::null;

    // Kopya, kaynağın kardeşi olarak hemen arkasına yerleşir (alt ağacıyla).
    if (const entt::entity parent = Hierarchy::parent(reg, src); parent != entt::null) {
        const auto& siblings = Hierarchy::children(reg, parent);
        const auto at = std::find(siblings.begin(), siblings.end(), src);
        const int index = at == siblings.end() ? -1
                                               : static_cast<int>(at - siblings.begin()) + 1;
        Hierarchy::setParent(reg, h, parent, /*keepWorld=*/false, index);
    }

    // Kopyayı ayırt edilir yap: isim + hafif konum kayması
    if (auto* tag = reg.try_get<TagComponent>(h))
        tag->name += " (kopya)";
    if (auto* t = reg.try_get<TransformComponent>(h)) {
        t->position.x += 24.f;
        t->position.y -= 24.f;
    }
    // İki primary kamera kaosuna izin verme
    if (auto* cam = reg.try_get<CameraComponent>(h))
        cam->primary = false;

    return h;
}

namespace {
// Kaynak yolları proje köküne (çalışma dizinine) göreli saklanır: proje
// başka bir makineye taşınınca da çözülür.
std::string projectRelative(const std::string& path) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const std::string cwd = fs::current_path(ec).generic_string();
    // spawn aynı yolu sık çevirir; weakly_canonical her seferinde diske sorar.
    static std::unordered_map<std::string, std::string> cache;
    static std::string cacheCwd;
    if (cwd != cacheCwd) { cache.clear(); cacheCwd = cwd; }
    if (const auto it = cache.find(path); it != cache.end()) return it->second;

    std::string result = path;
    const fs::path absolute = fs::weakly_canonical(path, ec);
    const fs::path root = fs::weakly_canonical(fs::path(cwd), ec);
    if (!ec && !absolute.empty() && !root.empty()) {
        const fs::path rel = absolute.lexically_relative(root);
        if (!rel.empty() && !rel.is_absolute() && *rel.begin() != "..") result = rel.generic_string();
    }
    if (cache.size() > 1024) cache.clear();
    cache.emplace(path, result);
    return result;
}

} // namespace

bool SceneSerializer::saveEntityAsPrefab(Scene& scene, entt::entity e,
                                         const std::string& path) {
    auto& reg = scene.getRegistry();
    if (!reg.valid(e)) return false;
    if (reg.all_of<PrefabPartComponent>(e)) {
        LOG_ERROR("Bir prefab örneğinin parçası ayrıca prefab yapılamaz; önce bağlantıyı koparın.");
        return false;
    }

    json root;
    try { root = entityToJson(reg, e); sanitizeNumbers(root); }
    catch (const std::exception& ex) {
        LOG_ERROR("saveEntityAsPrefab: " << ex.what());
        return false;
    }
    // Kök prefab'ın orijininde durur; örnekler kendi konumlarına yerleşir.
    if (root.contains("Transform")) root["Transform"]["position"] = json::array({ 0.f, 0.f, 0.f });

    std::string name = std::filesystem::path(path).stem().string();
    if (name.size() > 7 && name.compare(name.size() - 7, 7, ".prefab") == 0) name.resize(name.size() - 7);
    json out;
    out["name"] = name;
    out["prefab"] = true;
    out["entities"] = json::array({ root });
    if (!writeJsonAtomically(out, path, "prefab")) return false;

    // Nesne artık bu prefab'ın örneği: alt ağacı dosyadan gelir.
    markInstance(reg, e, projectRelative(path));
    LOG_INFO("Prefab kaydedildi: " << path);
    return true;
}

entt::entity SceneSerializer::instantiatePrefab(Scene& scene, const std::string& path, bool announce) {
    // Geçici sahnede doğrulama yapılmaz: instantiateSource hatada kendi
    // eklediklerini geri alır ve yer tutucu kurar. Prefab bir kez kurulur.
    entt::entity entity = entt::null;
    try {
        entity = instantiateSource(scene, projectRelative(path), "Entity").getHandle();
    }
    catch (const std::exception& ex) {
        LOG_ERROR("Prefab: " << ex.what());
        return entt::null;
    }
    auto& reg = scene.getRegistry();
    if (const auto* inst = reg.try_get<PrefabInstanceComponent>(entity); inst && inst->missing) {
        scene.destroyEntity(Entity{ entity, &scene });
        LOG_ERROR("Prefab açılamadı: " << path);
        return entt::null;
    }
    if (announce) LOG_INFO("Prefab örneği oluşturuldu: " << path);
    return entity;
}

bool SceneSerializer::unpackPrefab(Scene& scene, entt::entity instanceRoot) {
    auto& reg = scene.getRegistry();
    if (!reg.valid(instanceRoot) || !reg.all_of<PrefabInstanceComponent>(instanceRoot))
        return false;
    std::vector<entt::entity> subtree;
    Hierarchy::collectSubtree(reg, instanceRoot, subtree);
    for (std::size_t i = 1; i < subtree.size(); ++i) {
        const auto* part = reg.try_get<PrefabPartComponent>(subtree[i]);
        if (part && part->instanceRoot == instanceRoot) reg.remove<PrefabPartComponent>(subtree[i]);
    }
    reg.remove<PrefabInstanceComponent>(instanceRoot);
    return true;
}

entt::entity SceneSerializer::outermostInstance(const entt::registry& reg, entt::entity e) {
    for (int guard = 0; guard < 64 && reg.valid(e); ++guard) {
        const auto* part = reg.try_get<PrefabPartComponent>(e);
        if (!part || !reg.valid(part->instanceRoot)) return e;
        e = part->instanceRoot;
    }
    return e;
}
