#include "Renderer/ShaderCompiler.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <regex>
#include <sstream>

#if MYENGINE_HAS_SHADER_COMPILER
// glslang ayrı dosyada (ShaderSpirv.cpp): iki kütüphanenin spirv.hpp başlıkları
// aynı koruma adını kullanır; aynı çeviri biriminde SPIRV-Cross'un yapıları
// glslang'ın tanımlarıyla derlenir ve bellek düzeni bozulur.
#include "Renderer/ShaderSpirv.h"
// Önce bağlanan hedefin kendi başlık klasörü (FetchContent/vcpkg): sistemde
// (ör. Vulkan SDK'nın /usr/local/include'u) başka sürümün başlıkları olabilir;
// kütüphaneyle uyuşmayan başlık bellek düzenini bozar.
#if __has_include(<spirv_glsl.hpp>)
#include <spirv_glsl.hpp>
#else
#include <spirv_cross/spirv_glsl.hpp>
#endif
#if defined(__APPLE__)
#if __has_include(<spirv_msl.hpp>)
#include <spirv_msl.hpp>
#else
#include <spirv_cross/spirv_msl.hpp>
#endif
#define MYENGINE_SHADER_MSL 1
#endif
#endif

namespace {

// ── Metin yardımcıları ──────────────────────────────────────────────────────
bool isIdentStart(char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_'; }
bool isIdentChar(char c)  { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

std::string trim(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

int lineOf(const std::string& s, size_t pos) {
    return 1 + static_cast<int>(std::count(s.begin(), s.begin() + static_cast<long>(pos), '\n'));
}

std::string lineError(int line, const std::string& message) {
    return "satır " + std::to_string(line) + ": " + message;
}

// Satır numaraları korunarak (yeni satırlar kalır) aralık boşlukla doldurulur.
void blank(std::string& s, size_t from, size_t to) {
    for (size_t i = from; i < to && i < s.size(); ++i)
        if (s[i] != '\n') s[i] = ' ';
}

// Yorumlar boşlukla değiştirilir (satır/sütun numaraları değişmez).
std::string stripComments(const std::string& src) {
    std::string out = src;
    size_t i = 0;
    while (i < out.size()) {
        if (out[i] == '/' && i + 1 < out.size() && out[i + 1] == '/') {
            const size_t end = out.find('\n', i);
            blank(out, i, end == std::string::npos ? out.size() : end);
            i = end == std::string::npos ? out.size() : end;
        } else if (out[i] == '/' && i + 1 < out.size() && out[i + 1] == '*') {
            size_t end = out.find("*/", i + 2);
            end = end == std::string::npos ? out.size() : end + 2;
            blank(out, i, end);
            i = end;
        } else {
            ++i;
        }
    }
    return out;
}

// Parantez derinliği 0'daki ayırıcıdan böler.
std::vector<std::string> splitTopLevel(const std::string& s, char sep) {
    std::vector<std::string> parts;
    int depth = 0;
    size_t start = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '(') ++depth;
        else if (s[i] == ')') --depth;
        else if (s[i] == sep && depth == 0) {
            parts.push_back(trim(s.substr(start, i - start)));
            start = i + 1;
        }
    }
    parts.push_back(trim(s.substr(start)));
    return parts;
}

bool parseNumber(const std::string& text, float& out) {
    const std::string t = trim(text);
    if (t.empty()) return false;
    char* end = nullptr;
    out = std::strtof(t.c_str(), &end);
    if (end == t.c_str()) return false;
    while (*end == 'f' || *end == 'F' || *end == 'u' || *end == 'U') ++end;
    return *end == '\0' && std::isfinite(out);
}

bool isValidIdentifier(const std::string& s) {
    if (s.empty() || !isIdentStart(s[0])) return false;
    return std::all_of(s.begin(), s.end(), isIdentChar);
}

// Kullanıcının tanımlayamayacağı adlar (yerleşikler ve motorun iç adları).
bool isReservedName(const std::string& name) {
    static const char* const kReserved[] = {
        "UV", "COLOR", "VERTEX_COLOR", "TEXTURE", "TEXTURE_PIXEL_SIZE", "TIME",
        "WORLD_POSITION", "SCREEN_UV", "SCREEN_PIXEL_SIZE", "PI", "TAU", "E", "main",
        "fragment", "vertex", "light", "u_Textures", "vColor", "vUV", "vTexCode",
        "vWorldPos", "vAxes", "vScreenUV", "Lighting",
    };
    for (const char* r : kReserved)
        if (name == r) return true;
    return name.rfind("_me_", 0) == 0 || name.rfind("gl_", 0) == 0;
}

const char* glslTypeName(ShaderParamType type) {
    switch (type) {
    case ShaderParamType::Vec2: return "vec2";
    case ShaderParamType::Vec3: return "vec3";
    case ShaderParamType::Vec4: return "vec4";
    case ShaderParamType::Int:  return "int";
    case ShaderParamType::Bool: return "bool";
    case ShaderParamType::Sampler: return "int";
    default:                    return "float";
    }
}

int componentCount(ShaderParamType type) {
    switch (type) {
    case ShaderParamType::Vec2: return 2;
    case ShaderParamType::Vec3: return 3;
    case ShaderParamType::Vec4: return 4;
    default:                    return 1;
    }
}

bool parseType(const std::string& name, ShaderParamType& out) {
    static const struct { const char* n; ShaderParamType t; } kTypes[] = {
        { "float", ShaderParamType::Float }, { "vec2", ShaderParamType::Vec2 },
        { "vec3", ShaderParamType::Vec3 },   { "vec4", ShaderParamType::Vec4 },
        { "int", ShaderParamType::Int },     { "bool", ShaderParamType::Bool },
        { "sampler2D", ShaderParamType::Sampler },
    };
    for (const auto& t : kTypes) {
        if (name == t.n) {
            out = t.t;
            return true;
        }
    }
    return false;
}

bool parseDefault(const std::string& expr, ShaderParamType type, glm::vec4& out) {
    const std::string e = trim(expr);
    if (type == ShaderParamType::Bool) {
        if (e == "true")  { out = glm::vec4(1.f, 0.f, 0.f, 0.f); return true; }
        if (e == "false") { out = glm::vec4(0.f);                return true; }
        return false;
    }
    const int n = componentCount(type);
    if (n == 1) {
        float v = 0.f;
        if (!parseNumber(e, v)) return false;
        out = glm::vec4(type == ShaderParamType::Int ? std::round(v) : v, 0.f, 0.f, 0.f);
        return true;
    }
    const std::string ctor = std::string(glslTypeName(type)) + "(";
    if (e.rfind(ctor, 0) != 0 || e.back() != ')') return false;
    const std::vector<std::string> args =
        splitTopLevel(e.substr(ctor.size(), e.size() - ctor.size() - 1), ',');
    if (args.size() != 1 && static_cast<int>(args.size()) != n) return false;
    out = glm::vec4(0.f);
    for (int i = 0; i < n; ++i) {
        float v = 0.f;
        if (!parseNumber(args[args.size() == 1 ? 0 : static_cast<size_t>(i)], v)) return false;
        out[i] = v;
    }
    return true;
}

// "uniform TİP AD [: ipucu, ...] [= varsayılan]" (baştaki "uniform" ve sondaki
// ';' çıkarılmış hâli).
bool parseUniform(const std::string& text, int line, ShaderParam& param, std::string& error) {
    std::string decl = text, defaultExpr;
    {
        int depth = 0;
        for (size_t i = 0; i < text.size(); ++i) {
            if (text[i] == '(') ++depth;
            else if (text[i] == ')') --depth;
            else if (text[i] == '=' && depth == 0) {
                decl = text.substr(0, i);
                defaultExpr = text.substr(i + 1);
                break;
            }
        }
    }
    std::string hints;
    if (const size_t colon = decl.find(':'); colon != std::string::npos) {
        hints = decl.substr(colon + 1);
        decl = decl.substr(0, colon);
    }

    std::istringstream words(decl);
    std::vector<std::string> tokens;
    for (std::string w; words >> w;) {
        if (w == "lowp" || w == "mediump" || w == "highp") continue;
        tokens.push_back(w);
    }
    if (tokens.size() != 2) {
        error = lineError(line, "uniform bildirimi 'uniform tip ad;' biçiminde olmalı");
        return false;
    }
    if (!parseType(tokens[0], param.type)) {
        error = lineError(line, "desteklenmeyen uniform tipi '" + tokens[0] +
                                "' (float, vec2, vec3, vec4, int, bool, sampler2D)");
        return false;
    }
    param.name = tokens[1];
    if (!isValidIdentifier(param.name)) {
        error = lineError(line, "geçersiz uniform adı '" + param.name + "' (dizi desteklenmez)");
        return false;
    }
    if (isReservedName(param.name)) {
        error = lineError(line, "'" + param.name + "' ayrılmış bir ad");
        return false;
    }

    const bool isSampler = param.type == ShaderParamType::Sampler;
    TextureFilter filter = TextureFilter::LinearMipmap;
    bool filterSet = false;
    TextureWrap wrap = TextureWrap::Clamp;
    if (!trim(hints).empty()) {
        for (const std::string& hint : splitTopLevel(hints, ',')) {
            if (hint == "source_color" || hint == "hint_color") {
                if (isSampler) continue;   // Godot: sRGB doku; burada etkisiz
                if (param.type != ShaderParamType::Vec3 && param.type != ShaderParamType::Vec4) {
                    error = lineError(line, "source_color yalnız vec3/vec4 için");
                    return false;
                }
                param.hint = ShaderParamHint::Color;
            } else if (hint.rfind("hint_range", 0) == 0) {
                const size_t open = hint.find('('), close = hint.rfind(')');
                std::vector<std::string> args;
                if (open != std::string::npos && close != std::string::npos && close > open)
                    args = splitTopLevel(hint.substr(open + 1, close - open - 1), ',');
                if ((param.type != ShaderParamType::Float && param.type != ShaderParamType::Int) ||
                    args.size() < 2 || args.size() > 3 || !parseNumber(args[0], param.rangeMin) ||
                    !parseNumber(args[1], param.rangeMax) ||
                    (args.size() == 3 && !parseNumber(args[2], param.rangeStep))) {
                    error = lineError(line, "hint_range(en_az, en_çok[, adım]) yalnız float/int için");
                    return false;
                }
                param.hint = ShaderParamHint::Range;
            } else if (isSampler && hint.rfind("filter_nearest", 0) == 0) {
                filter = TextureFilter::Nearest;
                filterSet = true;
            } else if (isSampler && hint.rfind("filter_linear", 0) == 0) {
                filter = TextureFilter::Linear;
                filterSet = true;
            } else if (isSampler && hint == "repeat_enable") {
                wrap = TextureWrap::Repeat;
            } else if (isSampler && hint == "repeat_disable") {
                wrap = TextureWrap::Clamp;
            } else if (isSampler && hint == "hint_default_white") {
                param.defaultTexel = glm::vec4(1.f);
            } else if (isSampler && hint == "hint_default_black") {
                param.defaultTexel = glm::vec4(0.f, 0.f, 0.f, 1.f);
            } else if (isSampler && hint == "hint_default_transparent") {
                param.defaultTexel = glm::vec4(0.f);
            } else if (isSampler && hint == "hint_normal") {
                param.defaultTexel = glm::vec4(0.5f, 0.5f, 1.f, 1.f);
            } else if (isSampler && hint == "hint_screen_texture") {
                param.screen = true;
                param.defaultTexel = glm::vec4(0.f, 0.f, 0.f, 1.f);
            } else {
                error = lineError(line, "bilinmeyen ya da bu tipe uymayan ipucu '" + hint + "'");
                return false;
            }
        }
    }
    if (isSampler) {
        param.sampler = makeSamplerCode(
            !filterSet ? SamplerFilter::Default
                       : (filter == TextureFilter::Nearest ? SamplerFilter::Nearest
                                                           : SamplerFilter::Linear),
            wrap);
        if (!trim(defaultExpr).empty()) {
            error = lineError(line, "doku uniform'una varsayılan değer verilemez");
            return false;
        }
        return true;
    }
    if (!trim(defaultExpr).empty() && !parseDefault(defaultExpr, param.type, param.defaultValue)) {
        error = lineError(line, "varsayılan değer çözülemedi: '" + trim(defaultExpr) + "'");
        return false;
    }
    return true;
}

bool parseRenderModes(const std::string& list, int line, ShaderInfo& info, std::string& error) {
    for (const std::string& mode : splitTopLevel(list, ',')) {
        if (mode == "unshaded") {
            info.unshaded = true;
        } else if (mode == "blend_mix" || mode == "blend_add" || mode == "blend_sub" ||
                   mode == "blend_mul" || mode == "blend_premul_alpha") {
            info.hasBlend = true;
            info.premulAlpha = mode == "blend_premul_alpha";
            info.blend = mode == "blend_add" ? BlendMode::Add
                       : mode == "blend_sub" ? BlendMode::Subtract
                       : mode == "blend_mul" ? BlendMode::Multiply
                                             : BlendMode::Mix;
        } else if (mode == "skip_vertex_transform" || mode == "world_vertex_coords") {
            // vertex() yokken etkisiz.
        } else {
            error = lineError(line, "desteklenmeyen render_mode '" + mode + "'");
            return false;
        }
    }
    return true;
}

// Doku örnekleme fonksiyonları: sampler dizisi sabit indeksle okunur (GLSL 330,
// SPIR-V'de nonuniform indeksleme olmadan taşınabilir tek yol).
void appendSlotFunctions(std::string& out) {
    auto chain = [&](const char* signature, const char* call) {
        out += signature;
        out += " {\n";
        for (int i = 0; i < 16; ++i) {
            char line[160];
            std::snprintf(line, sizeof(line), "    %sif (s == %d) return %s;\n",
                          i == 0 ? "" : "else ", i, call);
            std::string l = line;
            for (size_t p; (p = l.find('#')) != std::string::npos;)
                l.replace(p, 1, std::to_string(i));
            out += l;
        }
        out += "    return ";
        std::string fallback = call;
        for (size_t p; (p = fallback.find('#')) != std::string::npos;) fallback.replace(p, 1, "15");
        out += fallback + ";\n}\n";
    };
    chain("vec4 _me_texture(int s, vec2 uv)", "texture(u_Textures[#], uv)");
    chain("vec4 _me_textureLod(int s, vec2 uv, float lod)", "textureLod(u_Textures[#], uv, lod)");
    chain("ivec2 _me_textureSize(int s, int lod)", "textureSize(u_Textures[#], lod)");
}

// Sabit kısım: Renderer/RHI/shaders/batch.frag ile aynı arayüz ve aynı ışık
// hesabı (varsayılan shader'la piksel piksel aynı sonuç).
// Fragment aşamasının girişleri: varsayılan köşe aşamalarının çıkışları
// (Renderer/RHI/shaders/batch.vert, mesh.vert; GL/Metal eşleri) ile aynı.
const char* const kFragmentIO = R"(#version 450
layout(location = 0) in vec4 vColor;
layout(location = 1) in vec2 vUV;
layout(location = 2) flat in int vTexCode;
layout(location = 3) in vec2 vWorldPos;
layout(location = 4) flat in vec4 vAxes;
layout(location = 5) in vec2 vScreenUV;

layout(location = 0) out vec4 _me_FragColor;
)";

// Kullanıcı köşe aşaması (vertex()): girişler QuadInstance / MeshVertex
// düzeni (RHITypes.h), çıkışlar fragment girişleriyle aynı.
const char* const kVertexQuadIO = R"(#version 450
layout(location = 0) in vec3  iCenter;
layout(location = 1) in float iTexIndex;
layout(location = 2) in vec4  iAxes;
layout(location = 3) in vec4  iUVRect;
layout(location = 4) in vec4  iColor0;
layout(location = 5) in vec4  iColor1;
layout(location = 6) in vec4  iColor2;
layout(location = 7) in vec4  iColor3;
)";
const char* const kVertexMeshIO = R"(#version 450
layout(location = 0) in vec3  aPosition;
layout(location = 1) in float aTexCode;
layout(location = 2) in vec2  aUV;
layout(location = 3) in vec4  aColor;
)";
const char* const kVertexOutputs = R"(
layout(push_constant) uniform PushConstants {
    mat4  viewProjection;
    float flipY;
} pc;

layout(location = 0) out vec4 vColor;
layout(location = 1) out vec2 vUV;
layout(location = 2) flat out int vTexCode;
layout(location = 3) out vec2 vWorldPos;
layout(location = 4) flat out vec4 vAxes;
layout(location = 5) out vec2 vScreenUV;
)";

// İki aşamada ortak: dokular, ışık/parametre bloğu, sabitler ve yerleşikler.
const char* const kCommonPrelude = R"(
layout(set = 0, binding = 0) uniform sampler2D u_Textures[16];

layout(set = 1, binding = 0) uniform Lighting {
    vec4 ambient;
    vec4 info;
    vec4 lights[48];
    vec4 user[16];
    vec4 screen;
} _me_L;

const float PI  = 3.14159265358979323846;
const float TAU = 6.28318530717958647692;
const float E   = 2.71828182845904523536;

vec2  VERTEX;
vec2  UV;
vec4  COLOR;
vec4  VERTEX_COLOR;
float TIME;
vec2  WORLD_POSITION;
vec2  SCREEN_UV;
vec2  SCREEN_PIXEL_SIZE;
vec2  TEXTURE_PIXEL_SIZE;
int   _me_slot;
)";

const char* const kLighting = R"(
    if (_me_L.ambient.a > 0.5 && (vTexCode & 512) == 0) {
        const int nslot = ((vTexCode >> 4) & 31) - 1;
        vec3 n = vec3(0.0, 0.0, 1.0);
        const bool normalMapped = nslot >= 0;
        if (normalMapped) {
            const vec3 t = _me_texture(nslot, vUV).rgb * 2.0 - 1.0;
            n = normalize(vec3(vAxes.xy * t.x + vAxes.zw * t.y, t.z));
        }
        vec3 light = _me_L.ambient.rgb;
        const int count = int(_me_L.info.x);
        for (int i = 0; i < count; ++i) {
            const vec4 pr = _me_L.lights[i * 3];
            const vec4 cf = _me_L.lights[i * 3 + 1];
            const vec4 sh = _me_L.lights[i * 3 + 2];
            const vec2 d = vWorldPos - pr.xy;
            const float dist = length(d) / pr.z;
            if (dist >= 1.0) continue;
            float att = pow(1.0 - dist, cf.w);
            if (normalMapped) att *= max(dot(n, normalize(vec3(-d, pr.w))), 0.0);
            if (sh.x >= 0.0) att *= _me_shadowFactor(sh.x, d, dist, sh.y);
            light += cf.rgb * att;
        }
        c.rgb *= light;
    }
)";

const char* const kShadowFunction = R"(
float _me_shadowFactor(float row, vec2 d, float dist, float soft) {
    const float u = atan(d.y, d.x) * 0.15915494 + 0.5;
    const float v = (row + 0.5) / max(_me_L.info.z, 1.0);
    float lit = 0.0;
    for (int k = -2; k <= 2; ++k) {
        const float uu = fract(u + float(k) * soft / _me_L.info.y);
        const vec2 enc = texture(u_Textures[15], vec2(uu, v)).rg;
        const float occ = (round(enc.r * 255.0) * 256.0 + round(enc.g * 255.0)) / 65535.0;
        lit += dist <= occ + 0.004 ? 1.0 : 0.0;
    }
    return lit * 0.2;
}
)";

// texture(AD, ...) gibi çağrıları yuva tabanlı fonksiyonlara çevirir; AD başka
// bir yerde kalırsa hata.
bool rewriteTextureUses(std::string& code, const std::string& name, const std::string& slotExpr,
                        std::string& error) {
    static const char* const kFunctions[][2] = {
        { "texture", "_me_texture" },
        { "textureLod", "_me_textureLod" },
        { "textureSize", "_me_textureSize" },
    };
    for (const auto& fn : kFunctions) {
        const std::regex re(std::string("\\b") + fn[0] + "\\s*\\(\\s*" + name + "\\s*,");
        code = std::regex_replace(code, re, std::string(fn[1]) + "(" + slotExpr + ",");
    }
    const std::regex left("\\b" + name + "\\b");
    std::smatch m;
    if (std::regex_search(code, m, left)) {
        error = lineError(lineOf(code, static_cast<size_t>(m.position(0))),
                          "'" + name + "' yalnız texture(), textureLod() ve textureSize() "
                          "içinde kullanılabilir");
        return false;
    }
    return true;
}

}  // namespace

// ═══════════════════════════════════════════════════════════════════════════
//  Çözümleme
// ═══════════════════════════════════════════════════════════════════════════
bool ShaderCompiler::parse(const std::string& source, ShaderInfo& out, std::string& error) {
    out = ShaderInfo{};
    std::string code = stripComments(source);
    // CRLF dosyalar: '\r' derleyicide boşluktur ama satır hesabını bozmaz.
    std::replace(code.begin(), code.end(), '\r', ' ');

    // vertex() ve fragment() tanımlarının yeri: her aşama diğerinin
    // fonksiyonunu görmez (yalnız ortak kod iki aşamaya da girer).
    size_t vertexBegin = 0, vertexEnd = 0, fragmentBegin = 0, fragmentEnd = 0;

    // Üst düzey ifadeler: derinlik 0'da ';' ile ya da '}' ile biten parçalar.
    size_t i = 0;
    while (i < code.size()) {
        while (i < code.size() && std::isspace(static_cast<unsigned char>(code[i]))) ++i;
        if (i >= code.size()) break;
        const size_t begin = i;
        if (code[i] == '#') {   // önişlemci satırı olduğu gibi kalır
            const size_t end = code.find('\n', i);
            i = end == std::string::npos ? code.size() : end;
            continue;
        }
        int braces = 0, parens = 0;
        size_t end = code.size();
        for (; i < code.size(); ++i) {
            const char c = code[i];
            if (c == '(') ++parens;
            else if (c == ')') --parens;
            else if (c == '{') ++braces;
            else if (c == '}') {
                if (--braces == 0 && parens == 0) { end = i + 1; ++i; break; }
            } else if (c == ';' && braces == 0 && parens == 0) {
                end = i + 1;
                ++i;
                break;
            }
        }
        if (braces > 0) {
            error = lineError(lineOf(code, begin), "kapanmamış '{'");
            return false;
        }
        const int line = lineOf(code, begin);
        const std::string stmt = code.substr(begin, end - begin);
        size_t w = 0;
        while (w < stmt.size() && isIdentChar(stmt[w])) ++w;
        const std::string first = stmt.substr(0, w);
        std::string body = stmt.substr(w);
        if (!body.empty() && body.back() == ';') body.pop_back();
        body = trim(body);

        if (first == "shader_type") {
            if (body != "canvas_item") {
                error = lineError(line, "yalnız 'shader_type canvas_item;' destekleniyor");
                return false;
            }
            blank(code, begin, end);
        } else if (first == "render_mode") {
            if (!parseRenderModes(body, line, out, error)) return false;
            blank(code, begin, end);
        } else if (first == "uniform") {
            ShaderParam param;
            if (!parseUniform(body, line, param, error)) return false;
            if (out.find(param.name)) {
                error = lineError(line, "'" + param.name + "' iki kez tanımlandı");
                return false;
            }
            if (out.params.size() >= RHI::kMaxShaderParams) {
                error = lineError(line, "en çok " + std::to_string(RHI::kMaxShaderParams) +
                                        " uniform tanımlanabilir");
                return false;
            }
            if (param.type == ShaderParamType::Sampler &&
                out.textureParamCount >= kMaxTextureParams) {
                error = lineError(line, "en çok " + std::to_string(kMaxTextureParams) +
                                        " doku uniform'u tanımlanabilir");
                return false;
            }
            if (param.type == ShaderParamType::Sampler) out.textureParamCount++;
            if (param.screen) out.readsScreen = true;
            param.slot = static_cast<int>(out.params.size());
            out.params.push_back(param);
            blank(code, begin, end);
        } else if (first == "varying" || first == "global" || first == "instance" ||
                   first == "group_uniforms") {
            error = lineError(line, "'" + first + "' desteklenmiyor");
            return false;
        } else if (first == "void") {
            static const std::regex fnName("^\\s*([A-Za-z_][A-Za-z0-9_]*)\\s*\\(");
            std::smatch m;
            if (std::regex_search(body, m, fnName)) {
                const std::string name = m[1].str();
                if (name == "light") {
                    error = lineError(line, "light() desteklenmiyor (vertex() ve fragment())");
                    return false;
                }
                if (name == "fragment" || name == "vertex") {
                    bool& seen = name == "fragment" ? out.hasFragment : out.hasVertex;
                    if (seen) {
                        error = lineError(line, name + "() iki kez tanımlandı");
                        return false;
                    }
                    seen = true;
                    (name == "fragment" ? fragmentBegin : vertexBegin) = begin;
                    (name == "fragment" ? fragmentEnd : vertexEnd) = end;
                }
            }
        }
    }

    // Aşama başına kullanıcı kodu: diğer aşamanın fonksiyonu boşlukla
    // silinir (satır numaraları korunur).
    std::string fragCode = code, vertCode = code;
    if (out.hasVertex) blank(fragCode, vertexBegin, vertexEnd);
    if (out.hasFragment) blank(vertCode, fragmentBegin, fragmentEnd);
    for (std::string* stage : { &fragCode, &vertCode }) {
        if (!rewriteTextureUses(*stage, "TEXTURE", "_me_slot", error)) return false;
        for (const ShaderParam& p : out.params) {
            if (p.type == ShaderParamType::Sampler &&
                !rewriteTextureUses(*stage, p.name, "_me_tex_" + p.name, error))
                return false;
        }
    }

    // Ortak başlangıç: blok, yerleşikler, uniform değişkenleri, doku fonksiyonları.
    auto common = [&](std::string& g) {
        g += kCommonPrelude;
        for (const ShaderParam& p : out.params) {
            if (p.type == ShaderParamType::Sampler) g += "int _me_tex_" + p.name + ";\n";
            else g += std::string(glslTypeName(p.type)) + " " + p.name + ";\n";
        }
        appendSlotFunctions(g);
    };
    // main() başında yerleşiklerin ve uniform'ların ortak ataması.
    auto setup = [&](std::string& g, const std::string& stageCode) {
        g += "    TIME = _me_L.info.w;\n";
        g += "    SCREEN_PIXEL_SIZE = _me_L.screen.zw;\n";
        if (std::regex_search(stageCode, std::regex("\\bTEXTURE_PIXEL_SIZE\\b")))
            g += "    TEXTURE_PIXEL_SIZE = 1.0 / vec2(max(_me_textureSize(_me_slot, 0), ivec2(1)));\n";
        for (const ShaderParam& p : out.params) {
            const std::string u = "_me_L.user[" + std::to_string(p.slot) + "]";
            switch (p.type) {
            case ShaderParamType::Float:   g += "    " + p.name + " = " + u + ".x;\n"; break;
            case ShaderParamType::Vec2:    g += "    " + p.name + " = " + u + ".xy;\n"; break;
            case ShaderParamType::Vec3:    g += "    " + p.name + " = " + u + ".xyz;\n"; break;
            case ShaderParamType::Vec4:    g += "    " + p.name + " = " + u + ";\n"; break;
            case ShaderParamType::Int:     g += "    " + p.name + " = int(round(" + u + ".x));\n"; break;
            case ShaderParamType::Bool:    g += "    " + p.name + " = " + u + ".x > 0.5;\n"; break;
            case ShaderParamType::Sampler: g += "    _me_tex_" + p.name + " = int(" + u + ".x + 0.5);\n"; break;
            }
        }
    };

    // ── Fragment (GLSL 450) ──────────────────────────────────────────────
    {
        std::string g = kFragmentIO;
        common(g);
        if (!out.unshaded) g += kShadowFunction;
        g += "#line 1\n";   // hata satırları dosyadaki satırlarla aynı olsun
        g += fragCode;
        g += "\n\nvoid main() {\n";
        g += "    _me_slot = vTexCode & 15;\n";
        g += "    UV = vUV;\n";
        g += "    VERTEX_COLOR = vColor;\n";
        g += "    WORLD_POSITION = vWorldPos;\n";
        g += "    SCREEN_UV = vScreenUV;\n";
        setup(g, fragCode);
        // Varsayılan renk batch.frag ile aynı (mesafe alanlı yazı dahil).
        g += "    vec4 _me_tex = _me_texture(_me_slot, vUV);\n";
        g += "    vec2 _me_uvStep = fwidth(vUV);\n";
        g += "    if ((vTexCode & 1024) != 0) {\n";
        g += "        float _me_w = max(length(_me_uvStep * vec2(_me_textureSize(_me_slot, 0))) * 0.0697, 1e-4);\n";
        g += "        _me_tex = vec4(1.0, 1.0, 1.0, smoothstep(0.5 - _me_w, 0.5 + _me_w, _me_tex.a));\n";
        g += "    }\n";
        g += "    COLOR = _me_tex * vColor;\n";
        if (out.hasFragment) g += "    fragment();\n";
        g += "    vec4 c = COLOR;\n";
        if (!out.unshaded) g += kLighting;
        g += out.premulAlpha ? "    _me_FragColor = c;\n" : "    _me_FragColor = vec4(c.rgb * c.a, c.a);\n";
        g += "}\n";
        out.glsl = std::move(g);
    }

    // ── Köşe aşaması (yalnız vertex() varsa; yoksa motorun hazır aşaması) ──
    // VERTEX: quad'da sprite'ın yerel konumu (merkeze göre, ölçekli, dönüşsüz,
    // Y yukarı); çokgen/çizgide dünya konumu. UV ve COLOR fragment'a geçer.
    out.glslVertex[0].clear();
    out.glslVertex[1].clear();
    if (out.hasVertex) {
        for (int mesh = 0; mesh < 2; ++mesh) {
            std::string g = mesh ? kVertexMeshIO : kVertexQuadIO;
            g += kVertexOutputs;
            common(g);
            if (!mesh) {
                g += "const vec2 _me_local[4] = vec2[4](vec2(-0.5, -0.5), vec2(0.5, -0.5),\n"
                     "                                  vec2(0.5, 0.5), vec2(-0.5, 0.5));\n";
            }
            g += "#line 1\n";
            g += vertCode;
            g += "\n\nvoid main() {\n";
            if (mesh) {
                g += "    const int code = int(aTexCode + 0.5);\n";
                g += "    VERTEX = aPosition.xy;\n";
                g += "    UV = aUV;\n";
                g += "    COLOR = aColor;\n";
            } else {
                g += "    const int code = int(iTexIndex + 0.5);\n";
                g += "    const int vid = gl_VertexIndex & 3;\n";
                g += "    const vec2 local = _me_local[vid];\n";
                g += "    const vec2 size = vec2(length(iAxes.xy), length(iAxes.zw));\n";
                g += "    const vec2 ax = iAxes.xy / max(size.x, 1e-6);\n";
                g += "    const vec2 ay = iAxes.zw / max(size.y, 1e-6);\n";
                g += "    const vec4 colors[4] = vec4[4](iColor0, iColor1, iColor2, iColor3);\n";
                g += "    VERTEX = local * size;\n";
                g += "    UV = iUVRect.xy + iUVRect.zw * (local + 0.5);\n";
                g += "    COLOR = colors[vid];\n";
            }
            g += "    _me_slot = code & 15;\n";
            g += "    VERTEX_COLOR = COLOR;\n";
            // Köşenin vertex()'ten önceki dünya konumu (komşu sprite'lar farklı
            // fazda sallansın diye): quad'da merkez + yerel konum.
            g += mesh ? "    WORLD_POSITION = aPosition.xy;\n"
                      : "    WORLD_POSITION = iCenter.xy + ax * VERTEX.x + ay * VERTEX.y;\n";
            setup(g, vertCode);
            g += "    vertex();\n";
            g += mesh ? "    const vec2 pos = VERTEX;\n"
                      : "    const vec2 pos = iCenter.xy + ax * VERTEX.x + ay * VERTEX.y;\n";
            g += "    vColor = COLOR;\n";
            g += "    vUV = UV;\n";
            g += "    vTexCode = code;\n";
            g += "    vWorldPos = pos;\n";
            g += mesh ? "    vAxes = vec4(1.0, 0.0, 0.0, 1.0);\n"
                      : "    vAxes = vec4(ax * (iUVRect.z < 0.0 ? -1.0 : 1.0), ay * (iUVRect.w < 0.0 ? -1.0 : 1.0));\n";
            g += mesh ? "    vec4 clip = pc.viewProjection * vec4(pos, aPosition.z, 1.0);\n"
                      : "    vec4 clip = pc.viewProjection * vec4(pos, iCenter.z, 1.0);\n";
            // Batch köşe aşamalarıyla aynı: ekran koordinatı çevirmeden önce,
            // sonra Vulkan/Metal kırpma uzayı (GL'de flipY = 1, z aralığın içinde).
            g += "    vScreenUV = clip.xy / clip.w * 0.5 + 0.5;\n";
            g += "    clip.y *= pc.flipY;\n";
            g += "    clip.z = (clip.z + clip.w) * 0.5;\n";
            g += "    gl_Position = clip;\n";
            g += "}\n";
            out.glslVertex[mesh] = std::move(g);
        }
    }
    return true;
}

glm::vec4 ShaderCompiler::packParam(const ShaderParam& param, const glm::vec4& value) {
    switch (param.type) {
    case ShaderParamType::Float: return { value.x, 0.f, 0.f, 0.f };
    case ShaderParamType::Vec2:  return { value.x, value.y, 0.f, 0.f };
    case ShaderParamType::Vec3:  return { value.x, value.y, value.z, 0.f };
    case ShaderParamType::Int:   return { std::round(value.x), 0.f, 0.f, 0.f };
    case ShaderParamType::Bool:  return { value.x > 0.5f ? 1.f : 0.f, 0.f, 0.f, 0.f };
    default:                     return value;
    }
}

const char* ShaderCompiler::newShaderTemplate() {
    return R"(shader_type canvas_item;

// Godot benzeri shader: kaydettiğinde motor yeniden derler, sahnede hemen görünür.
//
// Yerleşikler   UV, COLOR (giriş: doku × renk), VERTEX_COLOR (yalnız renk),
//               TEXTURE, TEXTURE_PIXEL_SIZE, TIME, WORLD_POSITION, SCREEN_UV,
//               SCREEN_PIXEL_SIZE, PI, TAU, E
// Doku okuma    texture(TEXTURE, uv), textureLod(...), textureSize(...)
// Uniform       float, int, bool, vec2/3/4, sampler2D
// İpuçları      source_color, hint_range(en_az, en_çok[, adım]),
//               filter_nearest/linear, repeat_enable, hint_default_black,
//               hint_screen_texture (o ana kadar çizilmiş ekranın kopyası) ...
// render_mode   unshaded (ışıktan etkilenmez),
//               blend_mix / blend_add / blend_sub / blend_mul / blend_premul_alpha
// vertex()      isteğe bağlı köşe aşaması: VERTEX (sprite'ta yerel konum, Y
//               yukarı), UV, COLOR, WORLD_POSITION — örnek: shaders/salinim.shader

uniform vec4 renk : source_color = vec4(1.0);
uniform float hiz : hint_range(0.0, 10.0) = 2.0;

void fragment() {
    vec4 c = texture(TEXTURE, UV);
    float nabiz = 0.8 + 0.2 * sin(TIME * hiz);
    COLOR = c * COLOR * renk * vec4(vec3(nabiz), 1.0);
}
)";
}

// ═══════════════════════════════════════════════════════════════════════════
//  Derleme (glslang + SPIRV-Cross)
// ═══════════════════════════════════════════════════════════════════════════
#if MYENGINE_HAS_SHADER_COMPILER

namespace {

bool crossCompileGL(const std::vector<std::uint32_t>& spirv, std::string& out, std::string& error,
                    bool vertex = false) {
    try {
        spirv_cross::CompilerGLSL compiler(spirv);
        spirv_cross::CompilerGLSL::Options options = compiler.get_common_options();
        options.version = 330;
        options.es = false;
        options.vulkan_semantics = false;
        options.enable_420pack_extension = false;   // macOS GL 4.1'de yok
        // Köşe aşaması Vulkan kırpma uzayına (z ∈ [0, w]) çevirir; GL'de geri
        // alınır (flipY uniform'u GL'de 1'dir).
        if (vertex) options.vertex.fixup_clipspace = true;
        compiler.set_common_options(options);
        // Yalnız kullanılan kaynaklar: köşe aşaması dokuya bakmıyorsa 16
        // örnekleyici bildirmesin (GL köşe doku birimi sınırı).
        if (vertex) compiler.set_enabled_interface_variables(compiler.get_active_interface_variables());
        // Işık/parametre bloğu düz "uniform vec4 X[N]" dizisine çevrilir
        // (GLDevice, varsayılan programdaki gibi glUniform4fv ile yükler).
        const spirv_cross::ShaderResources resources = compiler.get_shader_resources();
        for (const spirv_cross::Resource& ubo : resources.uniform_buffers)
            compiler.flatten_buffer_block(ubo.id);
        out = compiler.compile();
        return true;
    } catch (const std::exception& e) {
        error = std::string("GLSL'e çevrilemedi: ") + e.what();
        return false;
    }
}

#if MYENGINE_SHADER_MSL
bool crossCompileMSL(const std::vector<std::uint32_t>& spirv, std::string& out, std::string& error,
                     bool vertex = false) {
    try {
        spirv_cross::CompilerMSL compiler(spirv);
        spirv_cross::CompilerMSL::Options options = compiler.get_msl_options();
        options.platform = spirv_cross::CompilerMSL::Options::macOS;
        options.set_msl_version(2, 1);
        compiler.set_msl_options(options);

        // Bağlama noktaları MetalDevice'ın varsayılan shader'ıyla aynı:
        // dokular/örnekleyiciler 0..15; fragment'ta ışık bloğu buffer(0).
        // Köşe aşamasında buffer(0) instance'lar, buffer(1) VP + flipY (push
        // constant), buffer(2) ışık/parametre bloğu (MetalDevice::bindDrawState).
        const spv::ExecutionModel stage = vertex ? spv::ExecutionModelVertex
                                                 : spv::ExecutionModelFragment;
        spirv_cross::MSLResourceBinding textures;
        textures.stage = stage;
        textures.desc_set = 0;
        textures.binding = 0;
        textures.count = 16;
        textures.msl_texture = 0;
        textures.msl_sampler = 0;
        compiler.add_msl_resource_binding(textures);
        spirv_cross::MSLResourceBinding lighting;
        lighting.stage = stage;
        lighting.desc_set = 1;
        lighting.binding = 0;
        lighting.count = 1;
        lighting.msl_buffer = vertex ? 2 : 0;
        compiler.add_msl_resource_binding(lighting);
        if (vertex) {
            spirv_cross::MSLResourceBinding push;
            push.stage = stage;
            push.desc_set = spirv_cross::kPushConstDescSet;
            push.binding = spirv_cross::kPushConstBinding;
            push.count = 1;
            push.msl_buffer = 1;
            compiler.add_msl_resource_binding(push);
        }

        compiler.rename_entry_point("main", vertex ? ShaderCompiler::kMslVertexEntry
                                                   : ShaderCompiler::kMslEntry, stage);
        out = compiler.compile();
        return true;
    } catch (const std::exception& e) {
        error = std::string("MSL'e çevrilemedi: ") + e.what();
        return false;
    }
}
#endif

}  // namespace

bool ShaderCompiler::available() { return true; }

bool ShaderCompiler::compile(const std::string& source, RenderBackend backend, CompiledShader& out,
                             std::string& error) {
    out = CompiledShader{};
    if (!parse(source, out.info, error)) return false;
    if (!ShaderSpirv::compileFragment(out.info.glsl, out.spirv, error)) return false;
    if (out.info.hasVertex) {
        for (int mesh = 0; mesh < 2; ++mesh)
            if (!ShaderSpirv::compileVertex(out.info.glslVertex[mesh], out.spirvVertex[mesh], error))
                return false;
    }
    switch (backend) {
    case RenderBackend::OpenGL:
        if (!crossCompileGL(out.spirv, out.glsl330, error)) return false;
        if (out.info.hasVertex)
            for (int mesh = 0; mesh < 2; ++mesh)
                if (!crossCompileGL(out.spirvVertex[mesh], out.glsl330Vertex[mesh], error, true))
                    return false;
        return true;
    case RenderBackend::Metal:
#if MYENGINE_SHADER_MSL
        if (!crossCompileMSL(out.spirv, out.msl, error)) return false;
        if (out.info.hasVertex)
            for (int mesh = 0; mesh < 2; ++mesh)
                if (!crossCompileMSL(out.spirvVertex[mesh], out.mslVertex[mesh], error, true))
                    return false;
        return true;
#else
        error = "Metal çevirisi bu platformda yok";
        return false;
#endif
    case RenderBackend::Vulkan:
        return true;
    }
    return true;
}

#else  // !MYENGINE_HAS_SHADER_COMPILER

bool ShaderCompiler::available() { return false; }

bool ShaderCompiler::compile(const std::string& source, RenderBackend, CompiledShader& out,
                             std::string& error) {
    out = CompiledShader{};
    if (!parse(source, out.info, error)) return false;
    error = "shader derleyicisi bu derlemede yok (glslang/SPIRV-Cross)";
    return false;
}

#endif
