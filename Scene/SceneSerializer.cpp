#include "Scene/SceneSerializer.h"
#include "Scene/Hierarchy.h"
#include "ECS/Components.h"
#include "ECS/ScriptRegistry.h"
#include "Assets/AssetManager.h"
#include "Core/Types.h"
#include "nlohmann/json.hpp"
#include <fstream>
#include <sstream>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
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
    if (it == object.end()) return fallback;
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
                                             const std::string& context) {
    if (!value.is_array() || value.size() != N)
        schemaError(context, "expected an array of exactly " + std::to_string(N)
                             + " numbers");

    glm::vec<N, float, glm::defaultp> result{};
    for (std::size_t index = 0; index < N; ++index) {
        if (!value[index].is_number())
            schemaError(context + "[" + std::to_string(index) + "]",
                        "expected a number");
        result[index] = value[index].get<float>();
        if (!std::isfinite(result[index]))
            schemaError(context + "[" + std::to_string(index) + "]",
                        "must be finite");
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
                              : readVector<N>(*it, context + "." + key);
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
        file << value.dump(2);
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

} // namespace

// ══════════════════════════════════════════════════════════════════════════════
//  ENTITY → JSON  (tek entity'nin tüm component'leri)
//  serialize(), duplicateEntity() ve saveEntityAsPrefab() bu tek fonksiyonu
//  paylaşır — yeni component desteği yalnız BURAYA ve entityFromJson'a eklenir.
// ══════════════════════════════════════════════════════════════════════════════
static json entityToJson(entt::registry& reg, entt::entity e) {
    json ej;

    // Tag
    if (reg.all_of<TagComponent>(e))
        ej["Tag"] = { {"name", reg.get<TagComponent>(e).name} };

    // Gruplar — boş liste yazmıyoruz ki sahne dosyaları gereksiz şişmesin.
    if (const auto* gc = reg.try_get<GroupComponent>(e); gc && !gc->groups.empty())
        ej["Groups"] = gc->groups;

    // Transform
    if (reg.all_of<TransformComponent>(e)) {
        auto& t = reg.get<TransformComponent>(e);
        ej["Transform"] = {
            {"position", vec3ToJson(t.position)},
            {"rotation", vec3ToJson(t.rotation)},
            {"scale",    vec3ToJson(t.scale)},
        };
    }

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
    }

    // Camera
    if (reg.all_of<CameraComponent>(e)) {
        auto& c = reg.get<CameraComponent>(e);
        ej["Camera"] = {
            {"zoom", c.zoom},
            {"near", c.nearPlane},
            {"far",  c.farPlane},
            {"primary", c.primary},
            {"followTag", c.followTag},
            {"followOffset", vec2ToJson(c.followOffset)},
            {"followSmoothing", c.followSmoothing},
            {"useLimits", c.useLimits},
            {"limits", vec4ToJson(c.limits)},
        };
    }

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
    }

    // AudioSource — runtimeHandle yalnızca AudioEngine'e aittir, yazılmaz.
    if (reg.all_of<AudioSourceComponent>(e)) {
        auto& audio = reg.get<AudioSourceComponent>(e);
        ej["AudioSource"] = {
            {"filePath",    audio.filePath},
            {"volume",      audio.volume},
            {"loop",        audio.loop},
            {"playOnStart", audio.playOnStart},
        };
    }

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
        };
    }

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
    }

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

    // NativeScript — sadece isim serialize edilir
    if (reg.all_of<NativeScriptComponent>(e)) {
        auto& ns = reg.get<NativeScriptComponent>(e);
        if (!ns.scriptName.empty())
            ej["Script"] = { {"name", ns.scriptName} };
    }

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
    }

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
    }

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
static Entity entityFromJson(Scene& scene, const json& ej) {
    requireObject(ej, "entity");

    std::string name = "Entity";
    if (const auto* tag = optionalObject(ej, "Tag", "entity"))
        name = readString(*tag, "name", name, "entity.Tag");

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
        if (!s.texturePath.empty())
            s.textureID = AssetManager::loadTexture(s.texturePath);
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

    // Camera
    if (const auto* jc = optionalObject(ej, "Camera", "entity")) {
        auto& c = e.addComponent<CameraComponent>();
        c.zoom = readFloat(*jc, "zoom", c.zoom, "entity.Camera");
        c.nearPlane = readFloat(*jc, "near", c.nearPlane, "entity.Camera");
        c.farPlane = readFloat(*jc, "far", c.farPlane, "entity.Camera");
        c.primary = readBool(*jc, "primary", c.primary, "entity.Camera");
        c.followTag = readString(*jc, "followTag", c.followTag, "entity.Camera");
        c.followOffset = readOptionalVector<2>(*jc, "followOffset",
                                               c.followOffset, "entity.Camera");
        c.followSmoothing = readFloat(*jc, "followSmoothing",
                                      c.followSmoothing, "entity.Camera");
        c.useLimits = readBool(*jc, "useLimits", c.useLimits, "entity.Camera");
        c.limits = readOptionalVector<4>(*jc, "limits", c.limits, "entity.Camera");
    }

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
        if (!t.fontPath.empty())
            t.font = AssetManager::loadFont(t.fontPath, t.fontSize);
    }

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

    // RigidBody
    if (const auto* jr = optionalObject(ej, "RigidBody", "entity")) {
        auto& rb = e.addComponent<RigidBodyComponent>();
        const std::string ts = readString(*jr, "type", "Dynamic",
                                          "entity.RigidBody");
        if (ts == "Static")         rb.type = RigidBodyComponent::BodyType::Static;
        else if (ts == "Kinematic") rb.type = RigidBodyComponent::BodyType::Kinematic;
        else if (ts == "Dynamic")   rb.type = RigidBodyComponent::BodyType::Dynamic;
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
    }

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
    }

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
        if (a.frameCount < 1 || a.columns < 1 || a.rows < 1)
            schemaError("entity.SpriteAnimation",
                        "frameCount, columns and rows must be positive");
        if (a.currentFrame < 0 || a.currentFrame >= a.frameCount)
            schemaError("entity.SpriteAnimation.currentFrame",
                        "must be inside frameCount");
    }

    // NativeScript — ScriptRegistry üzerinden isimle rebind
    if (const auto* js = optionalObject(ej, "Script", "entity")) {
        if (!js->contains("name"))
            schemaError("entity.Script", "missing script name");
        const std::string sname = readString(*js, "name", {}, "entity.Script");
        if (sname.empty()) schemaError("entity.Script.name", "must not be empty");
        ScriptRegistry::bindTo(reg, e.getHandle(), sname);
    }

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

        constexpr std::size_t maxTileCount = 16u * 1024u * 1024u;
        if (tm.width < 1 || tm.height < 1 || tm.tilesetColumns < 1
            || tm.tilesetRows < 1 || tm.cellSize <= 0.f) {
            schemaError("entity.Tilemap", "dimensions and cellSize must be positive");
        }
        const auto tileCount = static_cast<std::size_t>(tm.width)
                             * static_cast<std::size_t>(tm.height);
        if (tileCount > maxTileCount)
            schemaError("entity.Tilemap", "tile count exceeds safety limit");

        const bool hasTiles = jt->contains("tiles");
        tm.tiles = readIntArray(*jt, "tiles", "entity.Tilemap");
        // Eski sahnelerde boş dizi, "henüz boyutlandırılmamış tamamen boş
        // harita" anlamında kullanılıyordu; onu kabul edip sıfırlarla doldur.
        // Boş olmayan dizilerdeyse kısmi/taşkın veriyi reddet.
        if (hasTiles && !tm.tiles.empty() && tm.tiles.size() != tileCount)
            schemaError("entity.Tilemap.tiles", "array length must equal width * height");
        if (!hasTiles || tm.tiles.empty()) tm.tiles.assign(tileCount, 0);
        if (!tm.tilesetPath.empty())
            tm.tilesetTexture = AssetManager::loadTexture(tm.tilesetPath);
    }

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
        if (p.maxParticles < 0 || p.maxParticles > 1000000)
            schemaError("entity.ParticleEmitter.maxParticles",
                        "must be between 0 and 1000000");
        if (p.lifeMin < 0.f || p.lifeMax < p.lifeMin)
            schemaError("entity.ParticleEmitter",
                        "life range must satisfy 0 <= lifeMin <= lifeMax");
        if (!p.texturePath.empty())
            p.textureID = AssetManager::loadTexture(p.texturePath);
    }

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
static json settingsToJson(const SceneSettings& s) {
    return {
        {"gravity", {s.gravity.x, s.gravity.y}},
        {"music", s.music},
        {"musicVolume", s.musicVolume},
    };
}

static SceneSettings settingsFromJson(const json& in) {
    requireObject(in, "scene.settings");
    SceneSettings s;
    s.gravity = readOptionalVector<2>(in, "gravity", s.gravity, "scene.settings");
    s.music = readString(in, "music", s.music, "scene.settings");
    s.musicVolume = std::clamp(readFloat(in, "musicVolume", s.musicVolume,
                                         "scene.settings"), 0.f, 1.f);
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

static std::unordered_set<std::uint32_t> captureEntities(entt::registry& registry) {
    std::unordered_set<std::uint32_t> entities;
    const auto& storage = registry.storage<entt::entity>();
    entities.reserve(storage.size());
    for (const auto entity : storage) {
        if (registry.valid(entity))
            entities.insert(static_cast<std::uint32_t>(entity));
    }
    return entities;
}

static void rollbackNewEntities(Scene& scene,
                                const std::unordered_set<std::uint32_t>& before) {
    auto& registry = scene.getRegistry();
    std::vector<entt::entity> added;
    for (const auto entity : registry.storage<entt::entity>()) {
        if (registry.valid(entity)
            && before.count(static_cast<std::uint32_t>(entity)) == 0u) {
            added.push_back(entity);
        }
    }
    for (const auto entity : added)
        scene.destroyEntity(Entity{entity, &scene});
}

// Parse + tüm component inşası önce geçici bir sahnede tamamlanır.
// Böylece bozuk bir entity, canlı sahneye kendinden önceki entity'leri eklemiş
// halde bırakamaz. Başarılı commit sırasında beklenmedik bir exception
// olursa yalnızca bu işlemin eklediği handle'lar geri alınır.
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
        return false;
    }
    catch (...) {
        LOG_ERROR(operation << ": unknown scene conversion error");
        return false;
    }

    auto& registry = scene.getRegistry();
    const auto before = captureEntities(registry);
    try {
        for (const auto& entityJson : normalized["entities"])
            entityFromJson(scene, entityJson);
        if (hasName) scene.setName(stagedName);
        if (hasSettings) scene.settings() = stagedSettings;
        return true;
    }
    catch (const std::exception& ex) {
        rollbackNewEntities(scene, before);
        LOG_ERROR(operation << " commit: " << ex.what());
        return false;
    }
    catch (...) {
        rollbackNewEntities(scene, before);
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
    std::ifstream file(path);
    if (!file) {
        LOG_ERROR("Scene file not found: " << path);
        return false;
    }
    json in;
    try { file >> in; }
    catch (const std::exception& ex) {
        LOG_ERROR("JSON parse error: " << ex.what());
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
    try { out = sceneToJson(scene).dump(); }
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

    const auto before = captureEntities(scene.getRegistry());
    try {
        return entityFromJson(scene, normalized).getHandle();
    }
    catch (const std::exception& ex) {
        rollbackNewEntities(scene, before);
        LOG_ERROR(operation << " commit: " << ex.what());
        return entt::null;
    }
    catch (...) {
        rollbackNewEntities(scene, before);
        LOG_ERROR(operation << " commit: unknown error");
        return entt::null;
    }
}

entt::entity SceneSerializer::duplicateEntity(Scene& scene, entt::entity src) {
    auto& reg = scene.getRegistry();
    if (!reg.valid(src)) return entt::null;

    json ej;
    try { ej = entityToJson(reg, src); }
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

bool SceneSerializer::saveEntityAsPrefab(Scene& scene, entt::entity e,
                                         const std::string& path) {
    auto& reg = scene.getRegistry();
    if (!reg.valid(e)) return false;

    json out;
    out["prefab"] = true;
    try { out["entity"] = entityToJson(reg, e); }
    catch (const std::exception& ex) {
        LOG_ERROR("saveEntityAsPrefab: " << ex.what());
        return false;
    }

    if (!writeJsonAtomically(out, path, "prefab")) return false;
    LOG_INFO("Prefab kaydedildi: " << path);
    return true;
}

entt::entity SceneSerializer::instantiatePrefab(Scene& scene,
                                                const std::string& path) {
    std::ifstream file(path);
    if (!file) {
        LOG_ERROR("Prefab bulunamadı: " << path);
        return entt::null;
    }
    json in;
    try { file >> in; }
    catch (const std::exception& ex) {
        LOG_ERROR("Prefab parse: " << ex.what());
        return entt::null;
    }

    // Esnek kabul: {"entity":{...}} | sahne dosyasının ilk entity'si | düz nesne
    const json* obj = nullptr;
    try {
        requireObject(in, "prefab");
        if (in.contains("entity")) {
            obj = &in["entity"];
        }
        else if (in.contains("entities")) {
            if (!in["entities"].is_array())
                schemaError("prefab.entities", "expected an array");
            if (in["entities"].empty())
                schemaError("prefab.entities", "array is empty");
            obj = &in["entities"][0];
        }
        else {
            obj = &in;
        }
    }
    catch (const std::exception& ex) {
        LOG_ERROR("Prefab schema: " << ex.what());
        return entt::null;
    }

    const entt::entity entity = addEntityTransactional(scene, *obj,
                                                        "Prefab schema");
    if (entity == entt::null) return entt::null;
    LOG_INFO("Prefab örneği oluşturuldu: " << path);
    return entity;
}
