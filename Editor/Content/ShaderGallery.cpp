#include "Editor/Content/ShaderGallery.h"
#include "Core/FileUtil.h"
#include "Renderer/ScreenCapture.h"
#include <cmath>
#include <cstdint>

namespace ShaderGallery {

namespace {

const char* const k_gri_ton = R"SHADER(shader_type canvas_item;

// Gri ton / sepya: hatıra sahnesi, duraklatma ekranı, devre dışı düğme.

uniform float miktar : hint_range(0.0, 1.0) = 1.0;
uniform bool sepya = false;

void fragment() {
    float l = dot(COLOR.rgb, vec3(0.2126, 0.7152, 0.0722));
    vec3 hedef = sepya ? l * vec3(1.07, 0.74, 0.43) : vec3(l);
    COLOR.rgb = mix(COLOR.rgb, hedef, miktar);
}
)SHADER";

const char* const k_vurus_parlamasi = R"SHADER(shader_type canvas_item;

// Vuruş parlaması: hasar alınca bir an beyaza (ya da kırmızıya) döner.
// Script'te vurulunca miktar = 1 yap, sonra her karede sıfıra doğru azalt.

uniform vec4 renk : source_color = vec4(1.0, 1.0, 1.0, 1.0);
uniform float miktar : hint_range(0.0, 1.0) = 0.0;

void fragment() {
    COLOR.rgb = mix(COLOR.rgb, renk.rgb, miktar);
}
)SHADER";

const char* const k_hologram = R"SHADER(shader_type canvas_item;
render_mode unshaded, blend_add;

// Hologram: tarama çizgileri, titreme ve toplamalı parıltı (ışıktan etkilenmez).

uniform vec4 renk : source_color = vec4(0.3, 0.9, 1.0, 1.0);
uniform float cizgi_sikligi : hint_range(10.0, 400.0) = 120.0;
uniform float hiz : hint_range(0.0, 10.0) = 2.0;

void fragment() {
    float a = texture(TEXTURE, UV).a;
    float tarama = 0.6 + 0.4 * sin(UV.y * cizgi_sikligi - TIME * hiz * 6.0);
    float titreme = 0.85 + 0.15 * sin(TIME * 23.0) * sin(TIME * 7.0);
    float parlaklik = dot(COLOR.rgb, vec3(0.333));
    COLOR = vec4(renk.rgb * (0.4 + parlaklik) * tarama * titreme, a * renk.a);
}
)SHADER";

const char* const k_kontur = R"SHADER(shader_type canvas_item;

// Kontur (dış çizgi): seçili nesne, toplanabilir eşya vurgusu.
// Çizgi görselin içine, saydam piksellerin üstüne çizilir: görselin
// kenarında birkaç piksel saydam pay olmalı.

uniform vec4 renk : source_color = vec4(1.0, 0.9, 0.2, 1.0);
uniform float kalinlik : hint_range(0.0, 8.0) = 2.0;    // doku pikseli
uniform bool nabiz = true;                               // kalınlık zamanla atar

void fragment() {
    float k = kalinlik * (nabiz ? 0.75 + 0.25 * sin(TIME * 6.0) : 1.0);
    vec2 d = TEXTURE_PIXEL_SIZE * k;
    float a = texture(TEXTURE, UV).a;
    float komsu = 0.0;
    komsu = max(komsu, texture(TEXTURE, UV + vec2( d.x, 0.0)).a);
    komsu = max(komsu, texture(TEXTURE, UV + vec2(-d.x, 0.0)).a);
    komsu = max(komsu, texture(TEXTURE, UV + vec2(0.0,  d.y)).a);
    komsu = max(komsu, texture(TEXTURE, UV + vec2(0.0, -d.y)).a);
    komsu = max(komsu, texture(TEXTURE, UV + d * 0.7071).a);
    komsu = max(komsu, texture(TEXTURE, UV - d * 0.7071).a);
    komsu = max(komsu, texture(TEXTURE, UV + vec2(d.x, -d.y) * 0.7071).a);
    komsu = max(komsu, texture(TEXTURE, UV + vec2(-d.x, d.y) * 0.7071).a);
    float cizgi = clamp(komsu - a, 0.0, 1.0);
    COLOR = mix(COLOR, vec4(renk.rgb, renk.a), cizgi);
}
)SHADER";

const char* const k_dalga = R"SHADER(shader_type canvas_item;

// Dalgalanma: bayrak, su yüzeyi, sıcak hava titremesi.
// Görselin kenarlarında saydam pay bırakırsan dalga taşmaz.

uniform float genlik : hint_range(0.0, 0.1) = 0.02;     // UV birimi (0.02 = görselin %2'si)
uniform float frekans : hint_range(0.0, 40.0) = 12.0;
uniform float hiz : hint_range(0.0, 10.0) = 3.0;
uniform bool dikey = false;                              // açıkken yukarı-aşağı dalgalanır

void fragment() {
    vec2 uv = UV;
    if (dikey) {
        uv.y += sin(uv.x * frekans + TIME * hiz) * genlik;
    } else {
        uv.x += sin(uv.y * frekans + TIME * hiz) * genlik;
    }
    COLOR = texture(TEXTURE, uv) * VERTEX_COLOR;
}
)SHADER";

const char* const k_salinim = R"SHADER(shader_type canvas_item;

// Sallanma (köşe aşaması): çimen, ağaç, bayrak, sarkan ip.
// Sprite'ın ALT kenarı yerinde kalır, üst kenarı rüzgârla yana yatar.
// Komşu sprite'lar dünya konumuna göre farklı fazda sallanır.

uniform float genlik : hint_range(0.0, 64.0) = 10.0;   // piksel
uniform float hiz : hint_range(0.0, 10.0) = 2.0;
uniform float faz : hint_range(0.0, 0.1) = 0.02;       // konuma göre faz kayması

void vertex() {
    // VERTEX: sprite'ın yerel konumu (merkeze göre, Y yukarı); üst kenar > 0.
    float ust = step(0.0, VERTEX.y);
    float ruzgar = sin(TIME * hiz + WORLD_POSITION.x * faz);
    VERTEX.x += ruzgar * genlik * ust;
}
)SHADER";

const char* const k_cozulme = R"SHADER(shader_type canvas_item;

// Çözülme: düşman ölünce yok olma, ışınlanma, büyü efekti.
// Script'ten "miktar"ı 0'dan 1'e doğru artır:
//     entity.getComponent<ShaderMaterialComponent>().setParam("miktar", t);

uniform sampler2D gurultu : filter_linear, repeat_enable;
uniform float miktar : hint_range(0.0, 1.0) = 0.35;
uniform float kenar_kalinligi : hint_range(0.0, 0.2) = 0.06;
uniform vec4 kenar_rengi : source_color = vec4(1.0, 0.55, 0.1, 1.0);
uniform float olcek : hint_range(0.1, 8.0) = 1.0;

void fragment() {
    float n = texture(gurultu, UV * olcek).r;
    float esik = miktar * (1.0 + 2.0 * kenar_kalinligi) - kenar_kalinligi;
    float gorunur = step(esik, n);
    float kenar = 1.0 - smoothstep(esik, esik + kenar_kalinligi, n);
    COLOR.rgb = mix(COLOR.rgb, kenar_rengi.rgb, kenar * gorunur);
    COLOR.a *= gorunur;
}
)SHADER";

const char* const k_su = R"SHADER(shader_type canvas_item;

// Su: akan gürültüyle kırılan görüntü ve su rengi (göl, nehir, cam arkası).

uniform sampler2D gurultu : filter_linear, repeat_enable;
uniform vec2 akis = vec2(0.04, 0.02);                    // gürültünün kayma hızı (UV/sn)
uniform float siddet : hint_range(0.0, 0.1) = 0.02;
uniform vec4 su_rengi : source_color = vec4(0.65, 0.85, 1.0, 1.0);

void fragment() {
    vec2 g = UV * 0.8 + TIME * akis;
    vec2 n = vec2(texture(gurultu, g).r, texture(gurultu, g + vec2(0.37, 0.61)).r) - 0.5;
    vec2 uv = UV + n * siddet * 2.0;
    COLOR = texture(TEXTURE, uv) * VERTEX_COLOR * su_rengi;
}
)SHADER";

const char* const k_lav = R"SHADER(shader_type canvas_item;
render_mode unshaded;

// Lav: akan gürültüyle kaynayan yüzey, parlak çatlaklar, köşe aşamasında
// dalgalanan üst kenar. Işıktan etkilenmez (kendisi ışık kaynağıdır).

uniform sampler2D gurultu : filter_linear, repeat_enable;
uniform float olcek : hint_range(0.0005, 0.02) = 0.007;   // dünya pikseli başına gürültü
uniform float akis : hint_range(0.0, 1.0) = 0.06;
uniform float dalga : hint_range(0.0, 16.0) = 5.0;         // üst kenar dalgası (px)
uniform vec4 sicak : source_color = vec4(1.0, 0.85, 0.35, 1.0);
uniform vec4 koyu : source_color = vec4(0.55, 0.08, 0.02, 1.0);

void vertex() {
    float ust = step(0.0, VERTEX.y);
    VERTEX.y += (sin(TIME * 1.7 + WORLD_POSITION.x * 0.025) * 0.6
               + sin(TIME * 2.9 + WORLD_POSITION.x * 0.061) * 0.4) * dalga * ust;
}

void fragment() {
    vec2 p = WORLD_POSITION * olcek;
    float a = texture(gurultu, p + vec2(TIME * akis, TIME * akis * 0.4)).r;
    float b = texture(gurultu, p * 2.3 - vec2(TIME * akis * 0.7, 0.0)).r;
    float n = a * 0.65 + b * 0.35;
    float catlak = smoothstep(0.55, 0.75, n);
    vec3 renk = mix(koyu.rgb, sicak.rgb, catlak);
    // Yüzeye yakın daha parlak (UV.y = 1 üst kenar).
    float yuzey = smoothstep(0.85, 1.0, UV.y);
    renk = mix(renk, vec3(1.6, 1.25, 0.6), yuzey * 0.8);
    COLOR = vec4(renk * (1.0 + catlak * 0.45), 1.0) * VERTEX_COLOR;
}
)SHADER";

const char* const k_kara_su = R"SHADER(shader_type canvas_item;

// Kara su: koyu, hafif dalgalanan derinlik; yüzeyde ışığı yakalayan ince
// parıltı çizgisi. Işıktan etkilenir: fenerin ışığı yüzeyde parlar.

uniform sampler2D gurultu : filter_linear, repeat_enable;
uniform float olcek : hint_range(0.001, 0.05) = 0.01;
uniform vec4 parilti : source_color = vec4(0.55, 0.95, 1.0, 1.0);

void fragment() {
    vec2 p = WORLD_POSITION * olcek;
    float n = texture(gurultu, p + vec2(TIME * 0.03, TIME * 0.01)).r;
    float m = texture(gurultu, p * 1.7 - vec2(TIME * 0.02, 0.0)).r;
    vec4 c = texture(TEXTURE, UV) * VERTEX_COLOR;
    float dalgacik = smoothstep(0.62, 0.7, n * 0.6 + m * 0.4) * 0.35;
    float yuzey = smoothstep(0.965, 1.0, UV.y + (n - 0.5) * 0.02);
    c.rgb += parilti.rgb * (dalgacik * (1.0 - UV.y * 0.5) + yuzey * 1.2);
    COLOR = c;
}
)SHADER";

const char* const k_buzlu_cam = R"SHADER(shader_type canvas_item;
render_mode unshaded;

// Buzlu cam: arkasını bulanıklaştıran yarı saydam panel (menü, diyalog kutusu).

uniform sampler2D ekran : hint_screen_texture, filter_linear;
uniform float bulaniklik : hint_range(0.0, 8.0) = 3.0;     // piksel
uniform vec4 renk : source_color = vec4(0.85, 0.92, 1.0, 1.0);

void fragment() {
    vec2 px = SCREEN_PIXEL_SIZE * bulaniklik;
    vec3 c = vec3(0.0);
    float toplam = 0.0;
    for (int y = -2; y <= 2; ++y) {
        for (int x = -2; x <= 2; ++x) {
            float w = 1.0 / (1.0 + float(x * x + y * y));
            c += texture(ekran, SCREEN_UV + vec2(float(x), float(y)) * px).rgb * w;
            toplam += w;
        }
    }
    float kenar = texture(TEXTURE, UV).a;            // doku verilirse biçimi o belirler
    COLOR = vec4(c / toplam * renk.rgb, kenar * VERTEX_COLOR.a);
}
)SHADER";

const char* const k_isi_titremesi = R"SHADER(shader_type canvas_item;
render_mode unshaded;

// Isı titremesi: ateş, egzoz, çöl havası. Sprite'ın kapladığı alanda arkadaki
// ekran gürültüyle dalgalanır; üstte etki azalır.

uniform sampler2D ekran : hint_screen_texture, filter_linear;
uniform sampler2D gurultu : filter_linear, repeat_enable;
uniform float siddet : hint_range(0.0, 0.03) = 0.006;
uniform float hiz : hint_range(0.0, 3.0) = 0.6;

void fragment() {
    vec2 g = UV * vec2(1.0, 0.5) + vec2(0.0, -TIME * hiz);
    vec2 n = vec2(texture(gurultu, g).r, texture(gurultu, g + vec2(0.43, 0.17)).r) - 0.5;
    float azalma = UV.y * (1.0 - UV.y) * 4.0;      // kenarlarda sıfır
    vec2 uv = SCREEN_UV + n * siddet * azalma;
    COLOR = vec4(texture(ekran, uv).rgb, VERTEX_COLOR.a);
}
)SHADER";

const char* const k_sok_dalgasi = R"SHADER(shader_type canvas_item;
render_mode unshaded;

// Şok dalgası: patlama, darbe, büyü halkası. Arkadaki ekranı halka biçiminde
// kırar. Sprite'ı (dokusuz da olur) etkinin merkezine koy; "ilerleme"yi
// script'ten 0 → 1 artırırken sprite'ı büyütebilirsin.
// Ekran okuyan shader'lar ışıktan etkilenmemeli (unshaded): kopya zaten aydınlık.

uniform sampler2D ekran : hint_screen_texture, filter_linear;
uniform float ilerleme : hint_range(0.0, 1.0) = 0.5;
uniform float guc : hint_range(0.0, 0.2) = 0.05;
uniform float kalinlik : hint_range(0.01, 0.5) = 0.12;

void fragment() {
    vec2 d = UV - 0.5;
    float r = length(d) * 2.0;                      // 0 merkez, 1 kenar
    float halka = 1.0 - smoothstep(0.0, kalinlik, abs(r - ilerleme));
    float sonum = 1.0 - ilerleme;                   // genişledikçe zayıflar
    vec2 yon = d / max(length(d), 1e-4);
    vec2 uv = SCREEN_UV - yon * halka * guc * sonum;
    vec3 c = texture(ekran, uv).rgb;
    COLOR = vec4(c + halka * sonum * 0.08, step(r, 1.0));
}
)SHADER";

} // namespace

const std::vector<Effect>& effects() {
    static const std::vector<Effect> kEffects = {
        { "gri_ton", "Gri ton / sepya", "Renk", "Hatıra sahnesi, duraklatma ekranı, devre dışı görünüm.", k_gri_ton, false },
        { "vurus_parlamasi", "Vuruş parlaması", "Renk", "Hasar alınca bir an beyaza (ya da kırmızıya) döner: \"miktar\".", k_vurus_parlamasi, false },
        { "hologram", "Hologram", "Renk", "Tarama çizgileri, titreme ve toplamalı parıltı.", k_hologram, false },
        { "kontur", "Kontur", "Renk", "Seçili nesne ya da toplanabilir eşya için dış çizgi.", k_kontur, false },
        { "dalga", "Dalgalanma", "Hareket", "Bayrak, su yüzeyi, sıcak hava titremesi.", k_dalga, false },
        { "salinim", "Rüzgârda sallanma", "Hareket", "Çimen, ağaç, sarkan ip: alt kenar yerinde, üst kenar yatar.", k_salinim, false },
        { "cozulme", "Çözülme", "Geçiş", "Yok olma, ışınlanma, büyü: \"miktar\"ı 0 → 1 artır.", k_cozulme, true },
        { "su", "Su", "Yüzey", "Akan gürültüyle kırılan görüntü ve su rengi.", k_su, true },
        { "lav", "Lav", "Yüzey", "Kaynayan yüzey, parlak çatlaklar; ışıktan etkilenmez.", k_lav, true },
        { "kara_su", "Kara su", "Yüzey", "Koyu derinlik ve ışığı yakalayan yüzey parıltısı.", k_kara_su, true },
        { "buzlu_cam", "Buzlu cam", "Ekran", "Arkasını bulanıklaştıran yarı saydam panel (menü, diyalog).", k_buzlu_cam, false },
        { "isi_titremesi", "Isı titremesi", "Ekran", "Ateş, egzoz, çöl havası: arkadaki ekran dalgalanır.", k_isi_titremesi, true },
        { "sok_dalgasi", "Şok dalgası", "Ekran", "Patlama ya da darbe halkası: \"ilerleme\"yi 0 → 1 artır.", k_sok_dalgasi, false },
    };
    return kEffects;
}

const Effect* find(const std::string& id) {
    for (const Effect& e : effects())
        if (id == e.id) return &e;
    return nullptr;
}

std::vector<unsigned char> noiseTexture(int size) {
    // Birkaç oktav değer gürültüsü; kafes her oktavda kenarda sarar (döşenir).
    const auto lattice = [](int x, int y, int period, std::uint32_t seed) {
        x = ((x % period) + period) % period;
        y = ((y % period) + period) % period;
        std::uint32_t h = static_cast<std::uint32_t>(x) * 374761393u + static_cast<std::uint32_t>(y) * 668265263u + seed;
        h = (h ^ (h >> 13)) * 1274126177u;
        return static_cast<float>((h ^ (h >> 16)) & 0xffffu) / 65535.f;
    };
    const auto smooth = [](float t) { return t * t * (3.f - 2.f * t); };
    std::vector<unsigned char> rgba(static_cast<std::size_t>(size) * size * 4);
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            float value = 0.f, weight = 0.f, amplitude = 1.f;
            for (int octave = 0, period = 8; octave < 4; ++octave, period *= 2, amplitude *= 0.5f) {
                const float fx = static_cast<float>(x) * period / size, fy = static_cast<float>(y) * period / size;
                const int ix = static_cast<int>(std::floor(fx)), iy = static_cast<int>(std::floor(fy));
                const float tx = smooth(fx - ix), ty = smooth(fy - iy);
                const std::uint32_t seed = 0x9e3779b9u * static_cast<std::uint32_t>(octave + 1);
                const float a = lattice(ix, iy, period, seed), b = lattice(ix + 1, iy, period, seed);
                const float c = lattice(ix, iy + 1, period, seed), d = lattice(ix + 1, iy + 1, period, seed);
                value += amplitude * (a + (b - a) * tx + (c - a) * ty + (a - b - c + d) * tx * ty);
                weight += amplitude;
            }
            const auto v = static_cast<unsigned char>(std::lround(value / weight * 255.f));
            unsigned char* p = &rgba[(static_cast<std::size_t>(y) * size + x) * 4];
            p[0] = p[1] = p[2] = v;
            p[3] = 255;
        }
    return rgba;
}

bool install(const std::filesystem::path& projectRoot, const Effect& effect, Installed& out, std::string* error) {
    namespace fs = std::filesystem;
    const auto fail = [&](const std::string& why) {
        if (error) *error = why;
        return false;
    };
    std::error_code ec;
    const fs::path dir = projectRoot / "shaders";
    fs::create_directories(dir, ec);
    out = Installed{};
    for (int n = 1; n < 100 && out.shaderPath.empty(); ++n) {
        const std::string name = std::string(effect.id) + (n == 1 ? "" : "_" + std::to_string(n)) + ".shader";
        const fs::path path = dir / name;
        if (fs::exists(path, ec)) {
            std::string existing;
            if (FileUtil::readFile(path, existing) && existing == effect.source) out.shaderPath = "shaders/" + name;
            continue;   // kullanıcının değiştirdiği dosyaya dokunulmaz
        }
        std::string writeError;
        if (!FileUtil::writeFileAtomically(path, effect.source, &writeError)) return fail("Yazılamadı: " + writeError);
        out.shaderPath = "shaders/" + name;
    }
    if (out.shaderPath.empty()) return fail("shaders/ klasöründe uygun ad bulunamadı");
    if (effect.noise) {
        const fs::path noise = dir / "gurultu.png";
        if (!fs::exists(noise, ec) && !ScreenCapture::writePNG(noise.string(), noiseTexture(256), 256, 256))
            return fail("Gürültü dokusu yazılamadı");
        out.noisePath = "shaders/gurultu.png";
    }
    return true;
}

} // namespace ShaderGallery
