#pragma once

class Scene;

// Zincir bileşenleri (C0-7, Scene/Components/PhysicsComponents.h): oyunun
// ilk karesinde halkaları ve eklemleri kurar, her kare çizgiyi halkalara
// uydurur. Sahnenin "chains.build" (fizikten önce) ve "chains.line" (fizikten
// sonra) sistemleri.
namespace ChainSystem {
void build(Scene& scene);
void updateLines(Scene& scene);
}
