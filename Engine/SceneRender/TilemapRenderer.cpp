#include "SceneRender/TilemapRenderer.h"
#include "Renderer/Renderer2D.h"
#include "RHI/GraphicsDevice.h"
#include "Scene/Scene.h"
#include "Scene/Hierarchy.h"
#include "Scene/Components/Components.h"
#include "Scene/Autotile.h"
#include "Core/Log.h"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <vector>

namespace {
    void addCulledCells(int* counter, size_t amount) {
        if (!counter || amount == 0) return;
        const int room = std::numeric_limits<int>::max() - *counter;
        *counter += static_cast<int>(std::min(amount, static_cast<size_t>(std::max(0, room))));
    }
}

// ════════════════════════════════════════════════════════════════════════════
//  ÇİZİM — GPU'da kalıcı parçalar (Godot'taki "quadrant" gibi)
//
//  Harita kChunk × kChunk hücrelik parçalara bölünür. Her parçanın quad'ları
//  haritanın YEREL uzayında bir kez üretilip kalıcı bir instance tamponuna
//  yüklenir; sonraki karelerde yalnız tek bir çizim çağrısıdır. Haritanın
//  konumu VP'ye eklenen bir matrisle uygulanır: harita taşınınca yeniden
//  yükleme gerekmez.
//
//  Değişiklik algılama: görünür parçaların karo dizisinin 64 bitlik özeti her
//  kare hesaplanır (parça başına 1024 tamsayı — mikrosaniyeler). Özet
//  değişen parça yeniden üretilir; böylece editörde boyama, script'ten
//  set() ya da tiles[] üzerine doğrudan yazma hiçbir ek çağrı gerektirmez.
//  Yerleşimi etkileyen ayarlar (boyut, hücre, karo seti ızgarası, renk tonu)
//  değişince önbellek baştan kurulur.
// ════════════════════════════════════════════════════════════════════════════
struct TilemapRenderCache {
    static constexpr int kChunk = 32;

    struct Chunk {
        InstanceBufferHandle buffer = kInvalidInstanceBuffer;
        std::size_t          count  = 0;
        std::uint64_t        hash   = 0;
        bool                 built  = false;
    };

    GraphicsDevice* device = nullptr;
    std::uint64_t deviceEpoch = 0;
    int   width = 0, height = 0, columns = 0, rows = 0;
    float cell = 0.f;
    glm::vec4 tint{ 0.f };
    int   chunksX = 0, chunksY = 0;
    // Parçaların üretildiği harita konumu: karolar dünya uzayında saklanır
    // (batch shader ışığı ve WORLD_POSITION'ı instance konumundan hesaplar).
    glm::vec3 origin{ 0.f };
    std::vector<Chunk> chunks;

    ~TilemapRenderCache() { release(); }

    void release() {
        // Cihaz kapandıysa (ya da değiştiyse) tamponlar onunla birlikte gitti.
        if (device && device == RHI::device() && deviceEpoch == device->resourceEpoch())
            for (Chunk& c : chunks)
                if (c.buffer != kInvalidInstanceBuffer) device->destroyInstanceBuffer(c.buffer);
        chunks.clear();
    }

    bool matches(const TilemapComponent& tm, float cellSize) const {
        return device && device == RHI::device() && deviceEpoch == device->resourceEpoch() && width == tm.width && height == tm.height &&
               columns == std::max(1, tm.tilesetColumns) &&
               rows == std::max(1, tm.tilesetRows) && cell == cellSize && tint == tm.tint;
    }

    void reset(const TilemapComponent& tm, float cellSize) {
        release();
        device  = RHI::device();
        deviceEpoch = device ? device->resourceEpoch() : 0;
        width   = tm.width;
        height  = tm.height;
        columns = std::max(1, tm.tilesetColumns);
        rows    = std::max(1, tm.tilesetRows);
        cell    = cellSize;
        tint    = tm.tint;
        chunksX = (width + kChunk - 1) / kChunk;
        chunksY = (height + kChunk - 1) / kChunk;
        chunks.assign(static_cast<std::size_t>(chunksX) * static_cast<std::size_t>(chunksY),
                      Chunk{});
    }
};

namespace {

// Animasyonlu karolar (C3.1): karo → bu karedeki karesi. Boşsa animasyon yok.
// Özet de çizilen kareden alınır; böylece kare değişince yalnız animasyonlu
// karo taşıyan parçalar yeniden kurulur.
struct FrameMap {
    const std::vector<int>* table = nullptr;
    int operator()(int gid) const {
        return table && gid > 0 && gid < static_cast<int>(table->size()) ? (*table)[gid] : gid;
    }
};

// Parçanın karo dizisinin özeti (FNV-1a, 64 bit).
std::uint64_t hashChunk(const TilemapComponent& tm, int c0, int r0, int c1, int r1, FrameMap frame) {
    std::uint64_t h = 1469598103934665603ull;
    for (int r = r0; r < r1; ++r) {
        const int* row = tm.tiles.data() + static_cast<std::size_t>(r) * tm.width;
        for (int c = c0; c < c1; ++c) {
            h ^= static_cast<std::uint32_t>(frame(row[c]));
            h *= 1099511628211ull;
        }
    }
    return h;
}

// Parçanın quad'larını DÜNYA uzayında üretir (harita sol-üst köşesi =
// cache.origin; satırlar aşağı doğru). Yerel uzayda üretip model matrisiyle
// çizmek ışığı yanlış yerde hesaplatırdı: batch shader'ı aydınlatma ve
// kullanıcı shader'larının WORLD_POSITION'ı için instance konumunu kullanır.
void buildChunk(const TilemapComponent& tm, const TilemapRenderCache& cache,
                int c0, int r0, int c1, int r1, FrameMap frame, std::vector<QuadInstance>& out) {
    out.clear();
    const int cols = cache.columns, rows = cache.rows;
    const glm::vec2 uvCell{ 1.f / static_cast<float>(cols), 1.f / static_cast<float>(rows) };
    const int maxIdx = cols * rows;
    const float cell = cache.cell;
    const std::uint32_t color = packRGBA8(tm.tint);
    for (int r = r0; r < r1; ++r) {
        const int* row = tm.tiles.data() + static_cast<std::size_t>(r) * tm.width;
        for (int c = c0; c < c1; ++c) {
            if (row[c] <= 0) continue;
            const int gid = frame(row[c]);
            if (gid <= 0) continue;
            const int idx = (gid - 1) % maxIdx;              // taşan gid'i sarmala
            // stbi flip-on-load açık → v=0 görselin ALTI. Görsel satır r
            // (0 = tileset'in en üstü) v ∈ [(rows-1-r)/rows, (rows-r)/rows].
            const int visRow = idx / cols;
            QuadInstance q;
            q.center   = { cache.origin.x + (c + 0.5f) * cell,
                           cache.origin.y - (r + 0.5f) * cell, cache.origin.z };
            q.texIndex = 0.f;
            q.axes     = { cell, 0.f, 0.f, cell };
            q.uvRect   = { (idx % cols) * uvCell.x, (rows - 1 - visRow) * uvCell.y,
                           uvCell.x, uvCell.y };
            q.colors[0] = q.colors[1] = q.colors[2] = q.colors[3] = color;
            out.push_back(q);
        }
    }
}

}  // namespace

void TilemapRenderer::renderMap(const TransformComponent& t, const TilemapComponent& tm,
                                const glm::vec4& camAABB, int* culledOut) {
    if (tm.width <= 0 || tm.height <= 0) return;
    const size_t totalCells = static_cast<size_t>(tm.width) *
                              static_cast<size_t>(tm.height);
    if (tm.tiles.size() < totalCells) return;   // bozuk veri
    GraphicsDevice* dev = RHI::device();
    if (!dev) return;

    const float cell = std::max(1.f, tm.cellSize);
    const glm::vec2 origin{ t.position.x, t.position.y };   // sol-üst köşe
    // Karışım modu çağıranındır (SceneRenderer: Mix ya da materyalin render_mode'u).
    const SamplerCode sampler = makeSamplerCode(tm.filter, TextureWrap::Clamp);
    // Not: karolar her zaman ışıktan etkilenir (parça instance'larının doku
    // kodu 0 = yuva 0, normal map yok, gölgelenir).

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
    const int c0 = cellIndex(std::floor((camAABB.x - origin.x) / cell), tm.width - 1);
    const int c1 = cellIndex(std::ceil((camAABB.z - origin.x) / cell) - 1.f, tm.width - 1);
    const int r0 = cellIndex(std::floor((origin.y - camAABB.w) / cell), tm.height - 1);
    const int r1 = cellIndex(std::ceil((origin.y - camAABB.y) / cell) - 1.f, tm.height - 1);

    // ── Parça önbelleği ──────────────────────────────────────────────────
    auto& slot = tm.renderCache.cache;
    if (!slot) slot = std::make_shared<TilemapRenderCache>();
    TilemapRenderCache& cache = *slot;
    if (!cache.matches(tm, cell)) cache.reset(tm, cell);
    const glm::vec3 worldOrigin{ origin.x, origin.y, t.position.z };
    if (cache.origin != worldOrigin) {   // harita taşındı: parçalar yeniden kurulur
        cache.origin = worldOrigin;
        for (TilemapRenderCache::Chunk& c : cache.chunks) c.built = false;
    }

    // Animasyonlu karoların bu karedeki kareleri (shader TIME saatiyle).
    FrameMap frame;
    static std::vector<int> frameTable;
    if (const Autotile::Tileset& set = Autotile::tilesetFor(tm.tilesetPath); set.anyAnimated()) {
        const int maxGid = std::max(1, tm.tilesetColumns) * std::max(1, tm.tilesetRows);
        frameTable.resize(static_cast<size_t>(maxGid) + 1);
        for (int g = 0; g <= maxGid; ++g) frameTable[static_cast<size_t>(g)] = g;
        const double now = Renderer2D::getShaderTime();
        for (const auto& [g, info] : set.tiles)
            if (info.animated() && g > 0 && g <= maxGid) frameTable[static_cast<size_t>(g)] = set.frameAt(g, now);
        frame.table = &frameTable;
    }

    constexpr int K = TilemapRenderCache::kChunk;
    const int cx0 = c0 / K, cx1 = c1 / K, cy0 = r0 / K, cy1 = r1 / K;
    const unsigned int tex = tm.tilesetTexture ? tm.tilesetTexture
                                               : Renderer2D::getWhiteTextureID();
    const glm::mat4 model(1.f);   // karolar zaten dünya uzayında
    static std::vector<QuadInstance> scratch;
    size_t drawnCells = 0;
    for (int cy = cy0; cy <= cy1; ++cy) {
        for (int cx = cx0; cx <= cx1; ++cx) {
            const int pc0 = cx * K, pr0 = cy * K;
            const int pc1 = std::min(pc0 + K, tm.width), pr1 = std::min(pr0 + K, tm.height);
            drawnCells += static_cast<size_t>(pc1 - pc0) * static_cast<size_t>(pr1 - pr0);
            TilemapRenderCache::Chunk& chunk =
                cache.chunks[static_cast<size_t>(cy) * cache.chunksX + cx];
            const std::uint64_t hash = hashChunk(tm, pc0, pr0, pc1, pr1, frame);
            if (!chunk.built || hash != chunk.hash) {
                buildChunk(tm, cache, pc0, pr0, pc1, pr1, frame, scratch);
                if (chunk.buffer == kInvalidInstanceBuffer)
                    chunk.buffer = dev->createInstanceBuffer(scratch.data(), scratch.size());
                else
                    dev->updateInstanceBuffer(chunk.buffer, scratch.data(), scratch.size());
                chunk.count = scratch.size();
                chunk.hash  = hash;
                chunk.built = true;
            }
            if (chunk.count > 0)
                Renderer2D::drawRetained(chunk.buffer, 0, chunk.count, tex, sampler, model);
        }
    }

    // Hiç incelenmeyen (görünür parçaların dışında kalan) hücre sayısı — O(1).
    addCulledCells(culledOut, totalCells - std::min(totalCells, drawnCells));
}

// ════════════════════════════════════════════════════════════════════════════
//  COLLIDER ÜRETİMİ — greedy rectangle meshing
// ════════════════════════════════════════════════════════════════════════════
namespace {
// Haritanın dolu hücrelerinden birleşik statik collider'lar (haritanın çocukları).
// Karonun şekli karo setinin ayarıdır (Autotile::TileInfo, C3.1): dolu karolar
// iki boyutta birleşir; tek yönlü ve yarım karolar satır boyunca; rampalar
// hücre başına üçgendir.
int buildColliders(Scene& scene, entt::entity mapEnt) {
    using Autotile::TileShape;
    auto& reg = scene.getRegistry();
    int made = 0;
    // Üretilen collider'lara TilemapComponent eklenmediğinden bu storage
    // değişmez; büyük tile dizisini gereksiz yere kopyalamaya gerek yok.
    const TilemapComponent& tm = reg.get<TilemapComponent>(mapEnt);
    const float cell = std::max(1.f, tm.cellSize);
    const int W = tm.width, H = tm.height;

    const Autotile::Tileset& set = Autotile::tilesetFor(tm.tilesetPath);
    std::vector<TileShape> shapes((size_t)W * H, TileShape::None);
    for (int r = 0; r < H; r++)
        for (int c = 0; c < W; c++)
            if (const int g = tm.at(c, r); g > 0)
                shapes[(size_t)r * W + c] = set.tiles.empty() ? TileShape::Full : set.info(g).shape;
    auto shapeAt = [&](int c, int r) { return shapes[(size_t)r * W + c]; };

    std::vector<uint8_t> used((size_t)W * H, 0);
    auto solid = [&](int c, int r) { return shapeAt(c, r) == TileShape::Full; };
    auto taken = [&](int c, int r) { return used[(size_t)r * W + c] != 0; };

    // Collider haritanın ÇOCUĞUDUR ve yerel koordinattadır: harita (ya da
    // haritanın bağlı olduğu nesne) hareket ederse çarpışma alanları da onunla
    // gider. Ad sabittir (script'ler buna bakabilir); "tilemap" grubu da
    // verilir: inGroup(diger, "tilemap") zemine değmeyi ada bakmadan söyler.
    auto makeBody = [&](glm::vec2 center) {
        Entity col = scene.createChild(mapEnt, "TilemapCollider");
        scene.addToGroup(col.getHandle(), "tilemap");
        col.getComponent<TransformComponent>().position = { center.x, center.y, 0.f };
        col.addComponent<RigidBodyComponent>().type = RigidBodyComponent::BodyType::Static;
        made++;
        return col;
    };
    auto makeBox = [&](glm::vec2 center, glm::vec2 size, bool oneWay) {
        auto& bc = makeBody(center).addComponent<BoxColliderComponent>();
        bc.size     = size;
        bc.friction = 0.6f;
        bc.oneWay   = oneWay;
    };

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
            makeBox({ (c + rw * 0.5f) * cell, -(r + rh * 0.5f) * cell }, { rw * cell, rh * cell }, false);
        }
    }

    // Tek yönlü ve yarım karolar: aynı şekilli komşular satırda tek kutu.
    // Tek yönlü platform hücrenin üst dörtte biridir (içinden geçerken karakter
    // yukarı itilmesin).
    for (int r = 0; r < H; r++) {
        for (int c = 0; c < W;) {
            const TileShape sh = shapeAt(c, r);
            if (sh != TileShape::OneWay && sh != TileShape::HalfTop && sh != TileShape::HalfBottom) { ++c; continue; }
            int rw = 1;
            while (c + rw < W && shapeAt(c + rw, r) == sh) rw++;
            const float h = sh == TileShape::OneWay ? std::max(2.f, cell * 0.25f) : cell * 0.5f;
            const float top = -r * cell, bottom = -(r + 1) * cell;
            const float cy = sh == TileShape::HalfBottom ? bottom + h * 0.5f : top - h * 0.5f;
            makeBox({ (c + rw * 0.5f) * cell, cy }, { rw * cell, h }, sh == TileShape::OneWay);
            c += rw;
        }
    }

    // Rampalar: hücre başına üçgen (yerel uzay, hücre merkezine göre).
    const float half = cell * 0.5f;
    for (int r = 0; r < H; r++) {
        for (int c = 0; c < W; c++) {
            const TileShape sh = shapeAt(c, r);
            if (sh != TileShape::SlopeRight && sh != TileShape::SlopeLeft) continue;
            auto& pc = makeBody({ (c + 0.5f) * cell, -(r + 0.5f) * cell }).addComponent<PolygonColliderComponent>();
            pc.points = sh == TileShape::SlopeRight
                ? std::vector<glm::vec2>{ { -half, -half }, { half, -half }, { half, half } }
                : std::vector<glm::vec2>{ { -half, -half }, { half, -half }, { -half, half } };
            pc.friction = 0.6f;
        }
    }
    return made;
}
} // namespace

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
    for (auto mapEnt : maps) made += buildColliders(scene, mapEnt);
    if (made > 0)
        LOG_INFO("Tilemap: " << made << " birlesik statik collider uretildi (greedy mesh).");
    return made;
}

int TilemapRenderer::rebuildColliders(Scene& scene, entt::entity map) {
    auto& reg = scene.getRegistry();
    if (!reg.valid(map)) return 0;
    for (const entt::entity child : Hierarchy::children(reg, map)) {
        const auto* tag = reg.try_get<TagComponent>(child);
        const auto* groups = reg.try_get<GroupComponent>(child);
        if (tag && tag->name == "TilemapCollider" && groups && groups->has("tilemap"))
            scene.queueDestroy(child);
    }
    const auto* tm = reg.try_get<TilemapComponent>(map);
    if (!tm || !tm->generateColliders || tm->width <= 0 || tm->height <= 0 ||
        tm->tiles.size() < static_cast<size_t>(tm->width) * static_cast<size_t>(tm->height))
        return 0;
    return buildColliders(scene, map);
}
