#pragma once
#include <entt/entt.hpp>
#include <glm/glm.hpp>

class Scene;

// ══════════════════════════════════════════════════════════════════════════════
//  TilemapRenderer — Tilemap çizimi + fizik collider üretimi
//
//  ÇİZİM (frustum culling'li):
//    Kameranın gördüğü dünya dikdörtgeninden görünür hücre aralığı (c0..c1,
//    r0..r1) hesaplanır ve YALNIZ o hücreler batch'e yazılır. 200×200'lük
//    bir haritada (40.000 hücre) ekranda ~600 hücre varsa 600 quad çizilir;
//    kalan 39.400 hücre CPU/GPU'ya hiç dokunmaz.
//
//  COLLIDER ÜRETİMİ (greedy meshing):
//    Dolu (gid>0) hücreler, önce satır boyunca sonra dikeyde birleştirilerek
//    EN AZ SAYIDA dikdörtgene indirgenir; her dikdörtgen tek bir statik Box2D
//    gövdesi olur. 1000 dolu hücrelik bir zemin tipik olarak 10-30 collider'a
//    iner — hem fizik hızlanır hem "iki kutu arasındaki dikiş yerine takılma"
//    (ghost collision) sorunu kökten azalır.
// ══════════════════════════════════════════════════════════════════════════════
struct TransformComponent;
struct TilemapComponent;

class TilemapRenderer {
public:
    // camAABB = { minX, minY, maxX, maxY } (dünya uzayı).
    // Tek bir tilemap'in görünür hücrelerini çizer. Katman sırası çağıranın
    // işidir: SceneRenderer tilemap'leri karede bir kez katmanlara kovalar.
    // culledOut != nullptr ise görüş dikdörtgeninin dışında kalıp içeriğine
    // hiç bakılmayan hücre sayısı üstüne eklenir (istatistik paneli için).
    static void renderMap(const TransformComponent& transform,
                          const TilemapComponent& tilemap,
                          const glm::vec4& camAABB, int* culledOut = nullptr);

    // generateColliders=true olan tilemap'lerin dolu hücrelerinden statik
    // collider entity'leri üretir ("TilemapCollider" tag'li, sprite'sız).
    // Play kopyasında, Scene::enablePhysics'ten ÖNCE çağrılmalıdır.
    // Dönen değer: üretilen collider sayısı.
    static int generateColliders(Scene& scene);
    // Tek haritanın collider'larını yeniden üretir: oyun sırasında karo
    // değiştiren script'ler içindir (kazılan zemin, kırılan duvar). Eskiler
    // kare sonunda silinir, yeniler hemen eklenir.
    static int rebuildColliders(Scene& scene, entt::entity map);
};
