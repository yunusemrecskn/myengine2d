#include "Scene/Reflection/JsonFields.h"
#include "Scene/Scene.h"
#include <algorithm>
#include <cctype>
#include <stdexcept>

namespace SceneJson {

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

namespace {

// ── Genel alan kaydı/yüklemesi (Faz B8b) ─────────────────────────────────────
// describe<T> ile tanımlanan bileşenler: her alan türüne göre yazılır/okunur.
// Okuma eski elle yazılmış bloklarla aynı denetimleri yapar (aynı hata iletileri).
json fieldToJson(const FieldInfo& f, const void* component) {
    const void* p = f.access(const_cast<void*>(component));
    switch (f.type) {
    case FieldType::Bool:   return *static_cast<const bool*>(p);
    case FieldType::Int:    return *static_cast<const int*>(p);
    case FieldType::UInt16: return static_cast<int>(*static_cast<const std::uint16_t*>(p));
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
    case FieldType::UInt16: {
        auto& v = *static_cast<std::uint16_t*>(p);
        v = static_cast<std::uint16_t>(readInt(object, f.key, v, ctx));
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

} // namespace

bool fieldEquals(const FieldInfo& f, const void* a, const void* b) {
    const void* pa = f.access(const_cast<void*>(a));
    const void* pb = f.access(const_cast<void*>(b));
    switch (f.type) {
    case FieldType::Bool:   return *static_cast<const bool*>(pa) == *static_cast<const bool*>(pb);
    case FieldType::Int:    return *static_cast<const int*>(pa) == *static_cast<const int*>(pb);
    case FieldType::UInt16: return *static_cast<const std::uint16_t*>(pa) == *static_cast<const std::uint16_t*>(pb);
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

void copyField(const FieldInfo& f, void* dst, const void* src) {
    void* pd = f.access(dst);
    const void* ps = f.access(const_cast<void*>(src));
    switch (f.type) {
    case FieldType::Bool:   *static_cast<bool*>(pd) = *static_cast<const bool*>(ps); break;
    case FieldType::Int:    *static_cast<int*>(pd) = *static_cast<const int*>(ps); break;
    case FieldType::UInt16: *static_cast<std::uint16_t*>(pd) = *static_cast<const std::uint16_t*>(ps); break;
    case FieldType::Float:  *static_cast<float*>(pd) = *static_cast<const float*>(ps); break;
    case FieldType::Vec2:   *static_cast<glm::vec2*>(pd) = *static_cast<const glm::vec2*>(ps); break;
    case FieldType::Vec3:   *static_cast<glm::vec3*>(pd) = *static_cast<const glm::vec3*>(ps); break;
    case FieldType::Vec4:   *static_cast<glm::vec4*>(pd) = *static_cast<const glm::vec4*>(ps); break;
    case FieldType::String: *static_cast<std::string*>(pd) = *static_cast<const std::string*>(ps); break;
    case FieldType::Points:
        *static_cast<std::vector<glm::vec2>*>(pd) = *static_cast<const std::vector<glm::vec2>*>(ps);
        break;
    case FieldType::Enum:   f.setEnum(dst, f.getEnum(src)); break;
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
    // Var olan bileşenin üstüne okunur (kalıcı nesne, C1.12); yoksa kurulur.
    void* component = info.find(scene.getRegistry(), e.getHandle());
    if (!component) component = info.emplace(scene.getRegistry(), e.getHandle());
    const std::string ctx = "entity." + info.key;
    for (const FieldInfo& f : info.fields) readField(f, *object, component, ctx);
    if (info.afterRead) info.afterRead(scene, e, component, *object);
}

} // namespace SceneJson
