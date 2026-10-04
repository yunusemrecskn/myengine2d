shader_type canvas_item;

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
