#pragma once
#include <entt/entt.hpp>
#include <vector>

class Scene;

// ══════════════════════════════════════════════════════════════════════════════
//  ScriptSystem — sahnedeki C++ script'lerinin yaşam döngüsü (Faz B6)
//
//  Sahnenin boru hattında iki sistem olarak çalışır (Runtime/DefaultSystems):
//  "scripts.start" fizikten ÖNCE yeni script'leri kurar (onCreate'te kurulan
//  çarpışma dinleyicisi ilk temasları da duyar), "scripts.update" her script'in
//  onUpdate'ini çağırır. Kurulamayan (onCreate istisna atan, fabrikası boş
//  dönen) script bir daha denenmez.
// ══════════════════════════════════════════════════════════════════════════════
namespace ScriptSystem {

// Henüz başlamamış bütün script'leri kurar ve onCreate'lerini çağırır.
void startPending(Scene& scene);
// Yalnız verilen nesnelerin script'lerini başlatır (spawn yeni nesnenin
// script'ini hemen başlatır; ilk onUpdate sonraki karededir).
void start(Scene& scene, const std::vector<entt::entity>& entities);
// Script'i (gerekirse adıyla bağlayıp) kurar; çalışan bir örneği varsa true.
bool start(Scene& scene, entt::entity entity);
// Bu karenin listesindeki her script'in onUpdate'i (gerekirse önce başlatılır;
// ilk güncellemeden önce onReady).
void update(Scene& scene, float dt);
// Sabit fizik adımından önce onFixedUpdate (PhysicsWorld adım kancası).
void fixedUpdate(Scene& scene, float fixedDt);
// Bütün güncellemelerden ve animasyondan sonra onLateUpdate.
void lateUpdate(Scene& scene, float dt);

} // namespace ScriptSystem
