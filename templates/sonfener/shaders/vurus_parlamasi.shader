shader_type canvas_item;

// Vuruş parlaması: hasar alınca bir an beyaza (ya da kırmızıya) döner.
// Script'te vurulunca miktar = 1 yap, sonra her karede sıfıra doğru azalt.

uniform vec4 renk : source_color = vec4(1.0, 1.0, 1.0, 1.0);
uniform float miktar : hint_range(0.0, 1.0) = 0.0;

void fragment() {
    COLOR.rgb = mix(COLOR.rgb, renk.rgb, miktar);
}
