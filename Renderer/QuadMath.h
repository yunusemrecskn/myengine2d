#pragma once
#include <glm/glm.hpp>
#include <cmath>

// ══════════════════════════════════════════════════════════════════════════════
//  QuadMath — Merkez-pivotlu 2D quad'ın afin tanımı
//
//  Bir sprite quad'ı iki eksen vektörüyle tam olarak tanımlanır:
//      köşe = merkez + eksenX · lx + eksenY · ly      (lx, ly ∈ {-0.5, +0.5})
//
//  Eksenler genişlik/yükseklik ve dönüşü içerir. Bu, eski
//      translate(merkez) · rotateZ(θ) · scale(w, h) · translate(-0.5)
//  matris yolunun aynısıdır, ama tek bir sin/cos ile ve matris kurmadan.
//  Negatif boyut (aynalama) doğal olarak desteklenir.
// ══════════════════════════════════════════════════════════════════════════════

struct QuadAxes {
    glm::vec2 x;   // yerel X ekseni × genişlik
    glm::vec2 y;   // yerel Y ekseni × yükseklik
};

// signedSize: dünya boyutu (ölçek dahil, negatif = aynalı), rotRad: Z dönüşü.
inline QuadAxes quadAxes(const glm::vec2& signedSize, float rotRad) {
    const float c = std::cos(rotRad);
    const float s = std::sin(rotRad);
    return { {  c * signedSize.x, s * signedSize.x },
             { -s * signedSize.y, c * signedSize.y } };
}

// Köşe sırası BL, BR, TR, TL — Renderer2D'nin yerel (0,0)→(1,1) sırasıyla aynı.
inline void quadCorners(const glm::vec2& center, const QuadAxes& axes, glm::vec2 out[4]) {
    const glm::vec2 hx = axes.x * 0.5f;
    const glm::vec2 hy = axes.y * 0.5f;
    out[0] = center - hx - hy;
    out[1] = center + hx - hy;
    out[2] = center + hx + hy;
    out[3] = center - hx + hy;
}
