#pragma once
#include "SceneRender/SceneRenderer.h"
#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <string>

class Scene;

// ══════════════════════════════════════════════════════════════════════════════
//  SubViewports — alt görüntülerin çizimi ve gösterimi (C1.10d)
//  (bileşen: Scene/Components/RenderComponents.h SubViewportComponent)
//
//  SceneRenderer ana sahneyi çizmeden önce renderAll çağırır: her görüntü
//  kendi hedefine çizilir, sonra çağıranın hedefi geri bağlanır. Doku
//  "viewport:<nesnenin adı>" sanal yoluyla AssetManager'a yazılır; böylece
//  materyal dokuları da onu bulur. bindDisplays bu yolu kullanan sprite,
//  çokgen ve arayüz resimlerinin tanıtıcısını her kare tazeler (boyut
//  değişince hedef yeniden kurulur, tanıtıcı değişir).
//
//  Geri besleme: görüntü çizilirken Renderer2D::setFeedbackGuard kendi
//  dokusunu saydamla değiştirir. İç içe çizim yoktur.
// ══════════════════════════════════════════════════════════════════════════════
namespace SubViewports {

constexpr const char* kPrefix = "viewport:";
bool isDisplayPath(const std::string& path);

// base: ana çizimin seçenekleri (parallax, shader saati).
void renderAll(Scene& scene, const SceneRenderer::Options& base);
void bindDisplays(entt::registry& reg);
// Görüntünün bakışı: adı verilen kamera ya da nesnenin konumu + zoom (editör çerçevesi).
glm::mat4 viewProjection(entt::registry& reg, entt::entity viewport);

} // namespace SubViewports
