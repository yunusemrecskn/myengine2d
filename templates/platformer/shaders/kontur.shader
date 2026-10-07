shader_type canvas_item;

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
