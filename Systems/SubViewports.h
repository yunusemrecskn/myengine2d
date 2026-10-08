#pragma once
#include <entt/entt.hpp>
#include <string>

class Scene;

// ══════════════════════════════════════════════════════════════════════════════
//  SubViewports — alt görüntülerin çizimi ve gösterimi
//  (bileşen: ECS/SubViewportComponent.h)
//
//  SceneRenderer, ana sahneyi çizmeden önce renderAll çağırır: her görüntü
//  kendi hedefine çizilir, sonra çağıranın hedefi geri bağlanır. Ardından
//  bindDisplays "viewport:<ad>" görselli sprite ve arayüz resimlerine dokuyu
//  bağlar. İç içe görüntü çizilmez (görüntünün içinde başka görüntü yalnız
//  dokusuyla, bir önceki kareden görünür).
// ══════════════════════════════════════════════════════════════════════════════
namespace SubViewports {

constexpr const char* kPrefix = "viewport:";
bool isViewportPath(const std::string& path);

// Görüntüleri çizer (sahnede yoksa hiçbir şey yapmaz).
void renderAll(Scene& scene);
// "viewport:<ad>" görselli sprite / arayüz resimlerine dokuyu yazar.
void bindDisplays(entt::registry& reg);
// Adı verilen görüntünün dokusu (yoksa 0).
unsigned int texture(const entt::registry& reg, const std::string& name);
// Şu an bir görüntü mü çiziliyor (iç içe çizim ve geri besleme koruması).
bool rendering();
// Çizilmekte olan görüntünün dokusu (onu gösteren nesneler atlanır; yoksa 0).
unsigned int excludedTexture();

}  // namespace SubViewports
