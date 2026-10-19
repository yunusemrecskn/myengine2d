#pragma once
#include "Scene/Reflection/ComponentRegistry.h"
#include "nlohmann/json.hpp"
#include <glm/glm.hpp>
#include <cmath>
#include <string>
#include <vector>

class Scene;
class Entity;

// ══════════════════════════════════════════════════════════════════════════════
//  Sahne dosyası JSON yardımcıları (Faz B8c'de serializer'dan ayrıldı)
//
//  Okuma denetimlidir: yanlış türde bir değer "entity.Sprite.size: expected an
//  array of exactly 2 numbers" gibi bağlamlı bir istisna atar; yükleme bunu
//  yakalar ve sahneyi değiştirmeden döner. Serializer ve bileşen kancaları
//  (BuiltinComponents) aynı yardımcıları kullanır.
// ══════════════════════════════════════════════════════════════════════════════
namespace SceneJson {
using json = nlohmann::json;

// Dosyadaki ad değerleri ("linear", "Kinematic", "hbox"…) büyük/küçük harfe
// duyarsız okunur. Yazarken her zaman kanonik ad kullanılır.
bool sameName(const std::string& value, const char* name);
[[noreturn]] void schemaError(const std::string& context, const std::string& message);

const json& requireObject(const json& value, const std::string& context);
// Anahtar yoksa nullptr; varsa nesne olmalı.
const json* optionalObject(const json& parent, const char* key, const std::string& context);

// Anahtar yoksa fallback döner.
std::string readString(const json& object, const char* key, const std::string& fallback,
                       const std::string& context);
bool readBool(const json& object, const char* key, bool fallback, const std::string& context);
float readFloat(const json& object, const char* key, float fallback, const std::string& context);
int readInt(const json& object, const char* key, int fallback, const std::string& context);
std::vector<int> readIntArray(const json& object, const char* key, const std::string& context);

inline json vec2ToJson(const glm::vec2& v) { return json::array({ v.x, v.y }); }
inline json vec3ToJson(const glm::vec3& v) { return json::array({ v.x, v.y, v.z }); }
inline json vec4ToJson(const glm::vec4& v) { return json::array({ v.x, v.y, v.z, v.w }); }
json pointsToJson(const std::vector<glm::vec2>& points);
// Anahtar varsa out'un yerine geçer.
void readPoints(const json& object, const char* key, std::vector<glm::vec2>& out,
                const std::string& context);

template<std::size_t N>
inline glm::vec<N, float, glm::defaultp> readVector(const json& value,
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
inline glm::vec<N, float, glm::defaultp> readOptionalVector(
    const json& object, const char* key,
    const glm::vec<N, float, glm::defaultp>& fallback,
    const std::string& context) {
    const auto it = object.find(key);
    return it == object.end() ? fallback
                              : readVector<N>(*it, context + "." + key, fallback);
}

// Alan tanımlı bileşenin (describe<T>) genel kaydı ve yüklemesi: bileşen
// varsa entityJson[info.key] yazılır / anahtar varsa bileşen kurulup okunur.
void writeFields(const ComponentInfo& info, entt::registry& reg, entt::entity e, json& entityJson);
// Aynı türden iki bileşenin bir alanı: eşit mi / kopyala (çoklu düzenleme, C2.1).
bool fieldEquals(const FieldInfo& f, const void* a, const void* b);
void copyField(const FieldInfo& f, void* dst, const void* src);
void readFields(const ComponentInfo& info, Scene& scene, Entity e, const json& entityJson);

} // namespace SceneJson
