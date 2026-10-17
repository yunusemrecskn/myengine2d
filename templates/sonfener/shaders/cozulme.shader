shader_type canvas_item;

// Çözülme: düşman ölünce yok olma, ışınlanma, büyü efekti.
// Script'ten "miktar"ı 0'dan 1'e doğru artır:
//     entity.getComponent<ShaderMaterialComponent>().setParam("miktar", t);

uniform sampler2D gurultu : filter_linear, repeat_enable;
uniform float miktar : hint_range(0.0, 1.0) = 0.35;
uniform float kenar_kalinligi : hint_range(0.0, 0.2) = 0.06;
uniform vec4 kenar_rengi : source_color = vec4(1.0, 0.55, 0.1, 1.0);
uniform float olcek : hint_range(0.1, 8.0) = 1.0;

void fragment() {
    float n = texture(gurultu, UV * olcek).r;
    float esik = miktar * (1.0 + 2.0 * kenar_kalinligi) - kenar_kalinligi;
    float gorunur = step(esik, n);
    float kenar = 1.0 - smoothstep(esik, esik + kenar_kalinligi, n);
    COLOR.rgb = mix(COLOR.rgb, kenar_rengi.rgb, kenar * gorunur);
    COLOR.a *= gorunur;
}
