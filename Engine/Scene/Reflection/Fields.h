#pragma once
#include <glm/glm.hpp>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <type_traits>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  Bileşen alanları (Faz B8b) — yansıma
//
//  Bir alanın JSON anahtarı (üye adından farklı olabilir: nearPlane → "near"),
//  türü, erişimi, yazma kuralı ve yükleme sınırı. Sahne dosyası kaydı/yüklemesi
//  bunlardan genel olarak üretilir (SceneSerializer); Inspector ve animasyon da
//  ileride aynı tanımları kullanır. Tanım:
//
//      MYENGINE_FIELD(Light2DComponent, energy, "energy").clampOnLoad(0.f)
// ══════════════════════════════════════════════════════════════════════════════
// UInt16: bit maskesi (çarpışma katmanı); dosyada tam sayı.
enum class FieldType : std::uint8_t { Bool, Int, UInt16, Float, Vec2, Vec3, Vec4, String, Enum, Points };
// Always: her zaman yazılır. IfNotDefault: bileşenin varsayılanından farklıysa
// (eski sahne dosyaları kaydedilince değişmesin diye sonradan eklenen alanlar).
enum class FieldWrite : std::uint8_t { Always, IfNotDefault };

struct EnumName {
    int         value;
    const char* name;   // sahne dosyasındaki ad ("mix", "Kinematic"); okurken harf duyarsız
};

struct FieldInfo {
    const char* member = "";          // C++ üye adı
    const char* key = "";             // JSON anahtarı
    FieldType   type = FieldType::Float;
    FieldWrite  write = FieldWrite::Always;
    void* (*access)(void* component) = nullptr;
    // Enum: alt türün boyutu, ad tablosu ve hata iletisindeki adı ("blend mode").
    std::uint8_t          enumSize = 0;
    std::vector<EnumName> enums;
    const char*           enumWhat = "value";
    // Yükleme sınırı: okunan sayı (vektörde her bileşen) bu aralığa çekilir.
    float loadMin = -std::numeric_limits<float>::infinity();
    float loadMax = std::numeric_limits<float>::infinity();
    // Animasyon hedefi (Faz B8d): AnimationPlayer izi bu alanı sürebilir. Ad
    // editörün "İz ekle" menüsündedir; yazılan değer [max(animMin, loadMin),
    // loadMax] aralığına çekilir.
    const char* animLabel = nullptr;   // nullptr: canlandırılamaz
    float animMin = -std::numeric_limits<float>::infinity();

    FieldInfo& ifNotDefault() { write = FieldWrite::IfNotDefault; return *this; }
    FieldInfo& clampOnLoad(float lo, float hi = std::numeric_limits<float>::infinity()) {
        loadMin = lo;
        loadMax = hi;
        return *this;
    }
    FieldInfo& animatable(const char* label, float min = -std::numeric_limits<float>::infinity()) {
        animLabel = label;
        animMin = min;
        return *this;
    }
    FieldInfo& names(std::vector<EnumName> table, const char* what) {
        enums = std::move(table);
        enumWhat = what;
        return *this;
    }

    // Enum değeri, alt türün boyutundan bağımsız olarak int.
    int getEnum(const void* component) const {
        std::int64_t v = 0;
        std::memcpy(&v, access(const_cast<void*>(component)), enumSize);   // küçük uçlu
        if (enumSize < sizeof(v) && (v >> (enumSize * 8 - 1)) & 1) v -= std::int64_t(1) << (enumSize * 8);
        return static_cast<int>(v);
    }
    void setEnum(void* component, int value) const {
        const std::int64_t v = value;
        std::memcpy(access(component), &v, enumSize);
    }
};

namespace Reflect {

template <typename T> struct MemberOf;
template <typename C, typename T> struct MemberOf<T C::*> {
    using Class = C;
    using Type = T;
};

// C bileşenin kendisidir; üye bir taban sınıftan gelebilir (ShaderMaterialComponent).
template <typename C, auto Member> void* access(void* component) {
    return &(static_cast<C*>(component)->*Member);
}

template <typename T> constexpr FieldType typeOf() {
    if constexpr (std::is_same_v<T, bool>) return FieldType::Bool;
    else if constexpr (std::is_same_v<T, int>) return FieldType::Int;
    else if constexpr (std::is_same_v<T, std::uint16_t>) return FieldType::UInt16;
    else if constexpr (std::is_same_v<T, float>) return FieldType::Float;
    else if constexpr (std::is_same_v<T, glm::vec2>) return FieldType::Vec2;
    else if constexpr (std::is_same_v<T, glm::vec3>) return FieldType::Vec3;
    else if constexpr (std::is_same_v<T, glm::vec4>) return FieldType::Vec4;
    else if constexpr (std::is_same_v<T, std::string>) return FieldType::String;
    else if constexpr (std::is_same_v<T, std::vector<glm::vec2>>) return FieldType::Points;
    else {
        static_assert(std::is_enum_v<T>, "desteklenmeyen alan türü");
        return FieldType::Enum;
    }
}

template <typename C, auto Member> FieldInfo field(const char* key, const char* member) {
    using T = typename MemberOf<decltype(Member)>::Type;
    FieldInfo f;
    f.member = member;
    f.key = key;
    f.type = typeOf<T>();
    f.access = &access<C, Member>;
    if constexpr (std::is_enum_v<T>) f.enumSize = static_cast<std::uint8_t>(sizeof(T));
    return f;
}

}  // namespace Reflect

#define MYENGINE_FIELD(Class, member, key) Reflect::field<Class, &Class::member>(key, #member)
