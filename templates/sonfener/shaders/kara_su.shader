shader_type canvas_item;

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
