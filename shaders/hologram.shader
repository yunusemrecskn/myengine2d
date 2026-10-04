shader_type canvas_item;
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
