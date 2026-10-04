shader_type canvas_item;

// Gri ton / sepya: hatıra sahnesi, duraklatma ekranı, devre dışı düğme.

uniform float miktar : hint_range(0.0, 1.0) = 1.0;
uniform bool sepya = false;

void fragment() {
    float l = dot(COLOR.rgb, vec3(0.2126, 0.7152, 0.0722));
    vec3 hedef = sepya ? l * vec3(1.07, 0.74, 0.43) : vec3(l);
    COLOR.rgb = mix(COLOR.rgb, hedef, miktar);
}
