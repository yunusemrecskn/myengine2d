#pragma once

class Scene;

// Parallax katmanlarının kendiliğinden kayması (bulutlar, akan arka plan).
// Tekrar aralığı olan eksende sarılır: uzun oyunda float hassasiyeti
// kaybolmasın. Sahnenin "parallax" sistemi (çizimdeki kayma: SceneRender/Parallax).
namespace ParallaxScroll {
void update(Scene& scene, float dt);
}
