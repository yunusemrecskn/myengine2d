#pragma once
#include <entt/entt.hpp>
#include <glm/glm.hpp>

class Scene;
struct GPUParticlesComponent;

// ══════════════════════════════════════════════════════════════════════════════
//  GPUParticles — GPU parçacıklarının saati ve çizimi (bileşen:
//  Scene/Components/GPUParticlesComponent.h)
//
//  Parçacıklar kalıcı bir instance tamponundadır (her biri yalnız sırasını
//  taşır). Motorun yerleşik .shader'ı ("builtin:gpu_particles.shader")
//  vertex() aşamasında her parçacığın o anki konumunu, rengini, boyutunu ve
//  açısını zamandan hesaplar; üç backend aynı derlenmiş kodu çalıştırır.
// ══════════════════════════════════════════════════════════════════════════════
namespace GPUParticles {

// Yerleşik shader'ın kaynağı (test ve araçlar için).
const char* shaderSource();

// Yayıcı saatlerini ilerletir (ParticleSystem::update çağırır; editörde
// yalnız önizlemesi açık olanlar).
void update(Scene& scene, float dt, bool onlyPreview);

// Bu katmandaki GPU parçacıklarını çizer (SceneRenderer, beginScene içinde).
void renderLayer(entt::registry& reg, int layer);

// Parçacıkların yayıcıdan en çok uzaklığı (yerel uzay; görünürlük sınırı).
float reach(const GPUParticlesComponent& p);

}  // namespace GPUParticles
