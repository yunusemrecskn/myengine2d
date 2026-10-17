shader_type canvas_item;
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
