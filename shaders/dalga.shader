shader_type canvas_item;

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
