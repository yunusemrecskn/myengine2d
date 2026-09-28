#pragma once
#include <string>
#include "Scene/Scene.h"

// ══════════════════════════════════════════════════════════════════════════════
//  Scene Serializer (v3)
//
//  Sahnenin entity'lerini ve component'lerini JSON'a kaydeder / yükler.
//  v3 ile eklendi:
//    • Tilemap ve ParticleEmitter component'leri de serialize edilir.
//    • serializeToString / deserializeFromString — editörün UNDO/REDO
//      sistemi anlık görüntüleri (snapshot) bellekte JSON metni olarak tutar.
//    • duplicateEntity — entity'yi TÜM component'leriyle kopyalar (Ctrl+D).
//    • saveEntityAsPrefab / instantiatePrefab — tek entity'lik .prefab.json
//      dosyaları: bir kez kur, istediğin sahnede yeniden üret.
//
//  Desteklenen component'ler: Tag, Transform, Sprite, Camera, Text, AudioSource,
//  RigidBody, BoxCollider, CircleCollider, SpriteAnimation, Script(isim),
//  Tilemap, ParticleEmitter. (Script'in kendisi değil adı yazılır; yüklemede
//  ScriptRegistry aynı sınıfı yeniden bağlar.)
// ══════════════════════════════════════════════════════════════════════════════

class SceneSerializer {
public:
    // ── Dosya tabanlı ────────────────────────────────────────────────────
    static bool serialize(Scene& scene, const std::string& path);
    // Mevcut entity'ler TEMİZLENMEZ. Girdi önce geçici sahnede tamamen
    // doğrulanır; hata halinde canlı sahneye hiçbir entity eklenmez.
    static bool deserialize(Scene& scene, const std::string& path);

    // ── Bellek tabanlı (editör geçmişi / undo-redo) ─────────────────────
    static bool serializeToString(Scene& scene, std::string& out);
    static bool deserializeFromString(Scene& scene, const std::string& jsonText);

    // ── Entity araçları ─────────────────────────────────────────────────
    // src'yi tüm component'leriyle kopyalar; kopyanın adı "(kopya)" alır,
    // konumu hafifçe kaydırılır, Camera.primary kapatılır (iki primary olmasın).
    // Başarısızsa entt::null döner.
    static entt::entity duplicateEntity(Scene& scene, entt::entity src);

    // Tek entity'yi .prefab.json olarak diske yazar.
    static bool saveEntityAsPrefab(Scene& scene, entt::entity e,
                                   const std::string& path);

    // .prefab.json dosyasından sahneye yeni bir entity üretir.
    // (Esnek: düz entity nesnesi ya da sahne dosyasının ilk entity'si de kabul.)
    static entt::entity instantiatePrefab(Scene& scene, const std::string& path);
};
