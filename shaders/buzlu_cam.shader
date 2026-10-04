shader_type canvas_item;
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
