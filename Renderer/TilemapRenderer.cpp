#include "Renderer/TilemapRenderer.h"
#include "Renderer/Renderer2D.h"
#include "Scene/Scene.h"
#include "ECS/Components.h"
#include "Core/Log.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace {
    void addCulledCells(int* counter, size_t amount) {
        if (!counter || amount == 0) return;
        const int room = std::numeric_limits<int>::max() - *counter;
        *counter += static_cast<int>(std::min(amount, static_cast<size_t>(std::max(0, room))));
    }
}

// ════════════════════════════════════════════════════════════════════════════
//  ÇİZİM
// ════════════════════════════════════════════════════════════════════════════
void TilemapRenderer::renderMap(const TransformComponent& t, const TilemapComponent& tm,
                                const glm::vec4& camAABB, int* culledOut) {
    if (tm.width <= 0 || tm.height <= 0) return;
    const size_t totalCells = static_cast<size_t>(tm.width) *
                              static_cast<size_t>(tm.height);
    if (tm.tiles.size() < totalCells) return;   // bozuk veri

    const float cell = std::max(1.f, tm.cellSize);
    const glm::vec2 origin{ t.position.x, t.position.y };   // sol-üst köşe
    Renderer2D::setBlendMode(BlendMode::Mix);
    Renderer2D::setSampler(makeSamplerCode(tm.filter, TextureWrap::Clamp));

    // Clamp tek başına yeterli değildir: kamera haritanın tamamen dışında
    // olsa bile en yakın kenar hücresini görünürmüş gibi seçer. Önce dünya
    // AABB'leri gerçekten kesişiyor mu kontrol et.
    const float mapMinX = origin.x;
    const float mapMaxX = origin.x + static_cast<float>(tm.width) * cell;
    const float mapMinY = origin.y - static_cast<float>(tm.height) * cell;
    const float mapMaxY = origin.y;
    if (camAABB.z <= mapMinX || camAABB.x >= mapMaxX ||
        camAABB.w <= mapMinY || camAABB.y >= mapMaxY) {
        addCulledCells(culledOut, totalCells);
        return;
    }

    // ── Görünür hücre aralığı ────────────────────────────────────────────
    // x: origin.x + c*cell .. origin.x + (c+1)*cell
    // y: origin.y - (r+1)*cell .. origin.y - r*cell   (satır 0 en üstte)
    // Hücre indeksi int'e çevrilmeden ÖNCE float'ta kırpılır: çok geniş ya da
    // sonsuz bir görüş kutusunda (dev zoom-out, culling kapalı) taşan float →
    // int dönüşümü tanımsız davranıştır.
    auto cellIndex = [](float v, int maxIndex) {
        if (!(v > 0.f)) return 0;                       // NaN dahil
        if (v >= static_cast<float>(maxIndex)) return maxIndex;
        return static_cast<int>(v);
    };
    int c0 = cellIndex(std::floor((camAABB.x - origin.x) / cell), tm.width - 1);
    int c1 = cellIndex(std::ceil((camAABB.z - origin.x) / cell) - 1.f, tm.width - 1);
    int r0 = cellIndex(std::floor((origin.y - camAABB.w) / cell), tm.height - 1);
    int r1 = cellIndex(std::ceil((origin.y - camAABB.y) / cell) - 1.f, tm.height - 1);

    unsigned int tex = tm.tilesetTexture ? tm.tilesetTexture
                                         : Renderer2D::getWhiteTextureID();
    const int cols = std::max(1, tm.tilesetColumns);
    const int rows = std::max(1, tm.tilesetRows);
    const glm::vec2 uvCell{ 1.f / (float)cols, 1.f / (float)rows };
    const int maxIdx = cols * rows;

    for (int r = r0; r <= r1; r++) {
        const int rowBase = r * tm.width;
        for (int c = c0; c <= c1; c++) {
            int gid = tm.tiles[(size_t)rowBase + c];
            if (gid <= 0) continue;
            int idx = (gid - 1) % maxIdx;               // taşan gid'i sarmala
            // stbi flip-on-load açık → GL'de v=0 görselin ALTI'dır.
            // Görsel satır r (0 = tileset'in EN ÜSTÜ) şu banda düşer:
            //   v ∈ [(rows-1-r)/rows , (rows-r)/rows]
            // Quad'ın alt kenarı uvOffset.y'yi örneklediği için:
            int visRow = idx / cols;
            glm::vec2 uvOff{ (idx % cols) * uvCell.x,
                             (rows - 1 - visRow) * uvCell.y };
            glm::vec3 center{ origin.x + (c + 0.5f) * cell,
                              origin.y - (r + 0.5f) * cell,
                              t.position.z };
            Renderer2D::drawSpriteFast(center, { cell, cell },
                                       tex, tm.tint, uvOff, uvCell);
        }
    }

    // Tam haritayı yalnız istatistik üretmek için taramak culling kazancını
    // yok ediyordu. Bunun yerine gerçekten hiç incelenmeyen hücre sayısını
    // O(1) hesapla.
    const size_t visibleCells = static_cast<size_t>(c1 - c0 + 1) *
                                static_cast<size_t>(r1 - r0 + 1);
    addCulledCells(culledOut, totalCells - visibleCells);
}

// ════════════════════════════════════════════════════════════════════════════
//  COLLIDER ÜRETİMİ — greedy rectangle meshing
// ════════════════════════════════════════════════════════════════════════════
int TilemapRenderer::generateColliders(Scene& scene) {
    auto& reg = scene.getRegistry();

    // Önce hedef entity'leri topla — iterasyon sırasında createEntity yapmak
    // yerine (entt storage'ı büyüyebilir) iki fazlı çalışıyoruz.
    std::vector<entt::entity> maps;
    reg.view<TransformComponent, TilemapComponent>().each(
        [&](entt::entity e, const TransformComponent&, const TilemapComponent& tm) {
            const size_t expected = tm.width > 0 && tm.height > 0
                ? static_cast<size_t>(tm.width) * static_cast<size_t>(tm.height)
                : 0;
            if (tm.generateColliders && expected > 0 && tm.tiles.size() >= expected)
                maps.push_back(e);
        });

    int made = 0;
    for (auto mapEnt : maps) {
        // Üretilen collider'lara TilemapComponent eklenmediğinden bu storage
        // değişmez; büyük tile dizisini gereksiz yere kopyalamaya gerek yok.
        const TilemapComponent& tm = reg.get<TilemapComponent>(mapEnt);
        const float cell = std::max(1.f, tm.cellSize);
        const int W = tm.width, H = tm.height;

        std::vector<uint8_t> used((size_t)W * H, 0);
        auto solid = [&](int c, int r) { return tm.at(c, r) > 0; };
        auto taken = [&](int c, int r) { return used[(size_t)r * W + c] != 0; };

        for (int r = 0; r < H; r++) {
            for (int c = 0; c < W; c++) {
                if (!solid(c, r) || taken(c, r)) continue;

                // 1) Satırda sağa doğru uzat
                int rw = 1;
                while (c + rw < W && solid(c + rw, r) && !taken(c + rw, r)) rw++;

                // 2) Aşağı doğru, tüm şerit doluysa uzat
                int rh = 1;
                bool grow = true;
                while (grow && r + rh < H) {
                    for (int cc = c; cc < c + rw; cc++)
                        if (!solid(cc, r + rh) || taken(cc, r + rh)) { grow = false; break; }
                    if (grow) rh++;
                }

                // 3) İşaretle + collider entity üret
                for (int rr = r; rr < r + rh; rr++)
                    for (int cc = c; cc < c + rw; cc++)
                        used[(size_t)rr * W + cc] = 1;

                // Collider haritanın ÇOCUĞUDUR ve yerel koordinattadır: harita
                // (ya da haritanın bağlı olduğu nesne) hareket ederse çarpışma
                // alanları da onunla gider.
                Entity col = scene.createChild(mapEnt, "TilemapCollider");
                auto& ct = col.getComponent<TransformComponent>();
                ct.position = { (c + rw * 0.5f) * cell, -(r + rh * 0.5f) * cell, 0.f };
                auto& rb = col.addComponent<RigidBodyComponent>();
                rb.type = RigidBodyComponent::BodyType::Static;
                auto& bc = col.addComponent<BoxColliderComponent>();
                bc.size     = { rw * cell, rh * cell };
                bc.friction = 0.6f;
                made++;
            }
        }
    }

    if (made > 0)
        LOG_INFO("Tilemap: " << made << " birlesik statik collider uretildi (greedy mesh).");
    return made;
}
