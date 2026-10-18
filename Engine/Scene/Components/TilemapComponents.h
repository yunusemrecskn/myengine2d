#pragma once
// Tilemap (ızgara tabanlı harita) bileşenleri. Toplayıcı: Scene/Components/Components.h
#include "RHI/RHITypes.h"   // BlendMode, SamplerFilter, TextureWrap
#include <glm/glm.hpp>
#include <string>
#include <vector>
#include <cstdint>
#include <memory>
#include <algorithm>
#include <cmath>

// ─── Tilemap: Izgara tabanlı harita ──────────────────────────────────────
//  • transform.position = haritanın SOL-ÜST köşesi (Tiled ile aynı köken).
//    Hücreler +x yönünde sağa, -y yönünde aşağı dizilir.
//  • tiles: width*height eleman, satır-major, satır 0 = EN ÜST satır.
//    0 = boş hücre, 1..N = tileset'teki kare (1 tabanlı gid).
//  • Çizim TilemapRenderer'da yapılır ve KAMERA DIŞI HÜCRELER ATLANIR
//    (frustum culling) — 10.000 hücrelik harita bile yalnız görüneni çizer.
//  • generateColliders=true ise Play başlarken dolu hücrelerden greedy
//    birleştirme ile az sayıda STATİK Box2D collider üretilir.
// Tilemap'in GPU'daki parça önbelleği (SceneRender/TilemapRenderer.cpp). Çalışma
// zamanı verisidir: serileştirilmez ve kopyalanmaz — kopyalanan (çoğaltılan,
// prefab'dan örneklenen) harita kendi önbelleğini sıfırdan kurar.
struct TilemapRenderCache;
struct TilemapCacheSlot {
    std::shared_ptr<TilemapRenderCache> cache;
    TilemapCacheSlot() = default;
    TilemapCacheSlot(const TilemapCacheSlot&) {}
    TilemapCacheSlot& operator=(const TilemapCacheSlot&) { cache.reset(); return *this; }
    TilemapCacheSlot(TilemapCacheSlot&&) noexcept = default;
    TilemapCacheSlot& operator=(TilemapCacheSlot&&) noexcept = default;
};

struct TilemapComponent {
    std::string  tilesetPath;          // tileset dokusu (serialization)
    unsigned int tilesetTexture = 0;   // GL handle (runtime)
    int  tilesetColumns = 1;           // tileset görselindeki sütun sayısı
    int  tilesetRows    = 1;           // tileset görselindeki satır sayısı

    int   width  = 16;                 // harita genişliği (hücre)
    int   height = 8;                  // harita yüksekliği (hücre)
    float cellSize = 32.f;             // bir hücrenin dünya boyutu (px)
    std::vector<int> tiles;            // gid dizisi (yukarıya bak)

    int       layer = 0;               // çizim katmanı (sprite'larla aynı uzay)
    glm::vec4 tint  = { 1.f, 1.f, 1.f, 1.f };
    bool      generateColliders = true;
    // Karo dokusunun filtresi. Pixel-art tileset'lerde "keskin" karo
    // kenarlarında komşu karodan renk sızmasını da önler.
    SamplerFilter filter = SamplerFilter::Default;
    // Dolu hücrelerin dış kenarları ışıkları keser (duvar gölgeleri).
    bool castShadows = false;

    // Çizim önbelleği (çalışma zamanı): karolar 32×32'lik parçalar halinde
    // GPU'da tutulur, yalnız değişen parça yeniden yüklenir.
    mutable TilemapCacheSlot renderCache;

    void ensureSize() {
        if ((int)tiles.size() != width * height)
            tiles.assign((size_t)width * (size_t)height, 0);
    }
    int at(int c, int r) const {
        if (c < 0 || r < 0 || c >= width || r >= height) return 0;
        size_t i = (size_t)r * (size_t)width + (size_t)c;
        return i < tiles.size() ? tiles[i] : 0;
    }
    void set(int c, int r, int gid) {
        if (c < 0 || r < 0 || c >= width || r >= height) return;
        ensureSize();
        tiles[(size_t)r * (size_t)width + (size_t)c] = gid;
    }
    // Dünya noktasının hücresi (x = sütun, y = satır). topLeft haritanın dünya
    // konumudur (Hierarchy::world). Harita dışında da döner; at/set dışarıyı yok sayar.
    glm::ivec2 cellAt(const glm::vec2& topLeft, const glm::vec2& world) const {
        const float cell = std::max(1.f, cellSize);
        return { (int)std::floor((world.x - topLeft.x) / cell), (int)std::floor((topLeft.y - world.y) / cell) };
    }
    // Mevcut içeriği koruyarak yeniden boyutlandırır.
    void resize(int w, int h) {
        w = std::max(1, w); h = std::max(1, h);
        std::vector<int> nt((size_t)w * (size_t)h, 0);
        for (int r = 0; r < std::min(h, height); r++)
            for (int c = 0; c < std::min(w, width); c++)
                nt[(size_t)r * w + c] = at(c, r);
        width = w; height = h; tiles = std::move(nt);
    }
};
