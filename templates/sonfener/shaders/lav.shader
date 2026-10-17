shader_type canvas_item;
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
