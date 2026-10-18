shader_type canvas_item;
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
