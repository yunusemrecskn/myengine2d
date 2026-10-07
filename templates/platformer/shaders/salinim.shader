shader_type canvas_item;

// Sallanma (köşe aşaması): çimen, ağaç, bayrak, sarkan ip.
// Sprite'ın ALT kenarı yerinde kalır, üst kenarı rüzgârla yana yatar.
// Komşu sprite'lar dünya konumuna göre farklı fazda sallanır.

uniform float genlik : hint_range(0.0, 64.0) = 10.0;   // piksel
uniform float hiz : hint_range(0.0, 10.0) = 2.0;
uniform float faz : hint_range(0.0, 0.1) = 0.02;       // konuma göre faz kayması

void vertex() {
    // VERTEX: sprite'ın yerel konumu (merkeze göre, Y yukarı); üst kenar > 0.
    float ust = step(0.0, VERTEX.y);
    float ruzgar = sin(TIME * hiz + WORLD_POSITION.x * faz);
    VERTEX.x += ruzgar * genlik * ust;
}
