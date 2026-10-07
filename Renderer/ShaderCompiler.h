#pragma once
#include "Renderer/RHI/RHITypes.h"
#include <glm/glm.hpp>
#include <cstdint>
#include <string>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  ShaderCompiler — kullanıcı shader'ları (.shader, Godot canvas_item benzeri)
//
//      shader_type canvas_item;              // isteğe bağlı
//      render_mode unshaded, blend_add;      // isteğe bağlı
//
//      uniform float hiz : hint_range(0.0, 10.0) = 2.0;
//      uniform vec4  renk : source_color = vec4(1.0, 0.5, 0.2, 1.0);
//      uniform sampler2D gurultu : filter_linear, repeat_enable;
//
//      void fragment() {
//          vec2 uv = UV + vec2(sin(UV.y * 20.0 + TIME * hiz) * 0.01, 0.0);
//          COLOR = texture(TEXTURE, uv) * renk;
//      }
//
//  vertex() (isteğe bağlı): VERTEX (quad'da sprite'ın yerel konumu — merkeze
//  göre, ölçekli, dönüşsüz, Y yukarı; çokgen/çizgide dünya konumu), UV, COLOR
//  (köşe rengi), WORLD_POSITION (köşenin dünya konumu), TIME ve uniform'lar.
//  Değiştirilen UV ve COLOR fragment'a geçer (fragment'ta VERTEX_COLOR).
//  Her aşama yalnız kendi fonksiyonunu görür; diğer üst düzey kod ikisine de girer.
//
//  Yerleşikler (fragment):
//      UV                  vec2   çizimin doku koordinatı
//      COLOR               vec4   giriş: texture(TEXTURE, UV) · köşe rengi; çıkış: sonuç
//      VERTEX_COLOR        vec4   köşe rengi (sprite rengi) — UV'yi bozup dokuyu
//                                 yeniden örnekleyen shader'lar için
//      TEXTURE             doku   texture(), textureLod(), textureSize() içinde
//      TEXTURE_PIXEL_SIZE  vec2   1 / doku boyutu
//      TIME                float  saniye (3600'de başa sarar)
//      WORLD_POSITION      vec2   pikselin dünya konumu
//      SCREEN_UV           vec2   pikselin ekrandaki yeri (0,0 = sol alt, 1,1 = sağ üst)
//      SCREEN_PIXEL_SIZE   vec2   1 / hedef boyutu
//  Ekran okuma (Godot hint_screen_texture): "uniform sampler2D ekran :
//  hint_screen_texture;" ile o ana kadar çizilmiş sahnenin kopyası okunur
//  (texture(ekran, SCREEN_UV)). Kopya karede ilk kullanımda bir kez alınır.
//      PI, TAU, E          sabitler
//  Işık: COLOR'dan sonra motorun 2D aydınlatması uygulanır (render_mode
//  unshaded kapatır). Çıkış COLOR düz (ön-çarpılmamış) alfadır; blend_premul_alpha
//  ile ön-çarpılmış kabul edilir.
//
//  Derleme hattı (üç backend aynı derlenmiş kodu çalıştırır):
//      .shader → GLSL 450 (Renderer/RHI/shaders/batch.frag'in aynısı + kullanıcı
//      kodu) → glslang → SPIR-V (Vulkan) → SPIRV-Cross → GLSL 330 (OpenGL) /
//      MSL (Metal). Hata satırları kullanıcının dosyasındaki satırlardır.
// ══════════════════════════════════════════════════════════════════════════════

enum class ShaderParamType : std::uint8_t { Float, Vec2, Vec3, Vec4, Int, Bool, Sampler };
enum class ShaderParamHint : std::uint8_t { None, Color, Range };

struct ShaderParam {
    std::string     name;
    ShaderParamType type = ShaderParamType::Float;
    ShaderParamHint hint = ShaderParamHint::None;
    glm::vec4       defaultValue{ 0.f };
    float           rangeMin = 0.f, rangeMax = 1.f, rangeStep = 0.f;
    int             slot = 0;              // LightingUniforms::user[slot]
    // Doku parametresi (Sampler): atanmamışsa beyaz (ya da siyah / düz normal)
    // doku; örnekleme kodu filter_* / repeat_* ipuçlarından.
    glm::vec4       defaultTexel{ 1.f };
    SamplerCode     sampler = 0;
    bool            screen = false;        // hint_screen_texture: ekranın kopyası
};

struct ShaderInfo {
    std::vector<ShaderParam> params;
    bool        unshaded    = false;
    bool        hasBlend    = false;       // render_mode blend_* verildi mi
    BlendMode   blend       = BlendMode::Mix;
    bool        premulAlpha = false;       // blend_premul_alpha
    bool        hasFragment = false;
    bool        hasVertex = false;         // vertex() var: kendi köşe aşaması
    bool        readsScreen = false;       // hint_screen_texture kullanılıyor
    int         textureParamCount = 0;
    std::string glsl;                      // üretilen GLSL 450 fragment (Vulkan anlamları)
    std::string glslVertex[2];             // vertex() varsa köşe aşaması: [0] quad, [1] mesh

    const ShaderParam* find(const std::string& name) const {
        for (const ShaderParam& p : params)
            if (p.name == name) return &p;
        return nullptr;
    }
};

// Bir backend için derlenmiş shader.
struct CompiledShader {
    ShaderInfo                 info;
    std::vector<std::uint32_t> spirv;      // Vulkan
    std::string                glsl330;    // OpenGL
    std::string                msl;        // Metal (giriş noktası kMslEntry)
    // vertex() varsa köşe aşaması ([0] quad, [1] mesh); yoksa boş.
    std::vector<std::uint32_t> spirvVertex[2];
    std::string                glsl330Vertex[2];
    std::string                mslVertex[2];   // giriş noktası kMslVertexEntry
};

namespace ShaderCompiler {

inline constexpr int  kMaxTextureParams = 4;
inline constexpr char kMslEntry[] = "fs_custom";
inline constexpr char kMslVertexEntry[] = "vs_custom";

// Derleyici bu derlemede var mı (glslang + SPIRV-Cross)?
bool available();

// Kaynağı çözer ve GLSL 450 metnini üretir (GPU'suz; glslang gerekmez).
// Hata: "satır N: açıklama".
bool parse(const std::string& source, ShaderInfo& out, std::string& error);

// Çözer, SPIR-V'ye derler ve backend'in diline çevirir. backend için gerekmeyen
// çıktılar boş kalabilir.
bool compile(const std::string& source, RenderBackend backend, CompiledShader& out,
             std::string& error);

// Parametrenin vec4 yuvasına yazılacak değer (int/bool: x'te sayı).
glm::vec4 packParam(const ShaderParam& param, const glm::vec4& value);

// Yeni .shader dosyasının başlangıç metni (editörün "Yeni shader" komutları).
const char* newShaderTemplate();

}  // namespace ShaderCompiler
