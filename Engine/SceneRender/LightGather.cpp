#include "SceneRender/LightGather.h"
#include "Scene/Components/Components.h"
#include "Scene/Hierarchy.h"
#include "Scene/Autotile.h"
#include <algorithm>
#include <cstring>
#include <unordered_map>

namespace LightGather {
namespace {

using Lighting2D::Segment;

// Gölge düşüren tilemap'lerin dış kenarları (yerel uzay), karo dizisi
// değişmedikçe yeniden üretilmez. Kullanılmayan girdiler her kurulumda atılır.
struct OutlineCache {
    std::uint64_t        hash = 0;
    std::vector<Segment> local;
    bool                 touched = false;
};
std::unordered_map<const TilemapComponent*, OutlineCache> g_outlines;

// Gölge düşüren hücreler: dolu ve karo ayarında gölgesi kapatılmamış (C3.1).
std::uint64_t hashTilemap(const TilemapComponent& tm, const std::vector<int>& tiles) {
    std::uint64_t h = 1469598103934665603ull;
    auto mix = [&h](std::uint64_t v) { h ^= v; h *= 1099511628211ull; };
    mix(static_cast<std::uint64_t>(tm.width));
    mix(static_cast<std::uint64_t>(tm.height));
    std::uint32_t cellBits = 0;
    static_assert(sizeof(cellBits) == sizeof(tm.cellSize));
    std::memcpy(&cellBits, &tm.cellSize, sizeof(cellBits));
    mix(cellBits);
    for (const int gid : tiles) mix(static_cast<std::uint32_t>(gid > 0 ? 1 : 0));
    return h;
}

glm::vec2 worldPosition(const entt::registry& reg, entt::entity e, const TransformComponent& t) {
    return Hierarchy::hasParent(reg, e) ? Hierarchy::world(reg, e).position
                                        : glm::vec2{ t.position.x, t.position.y };
}

}  // namespace

bool build(entt::registry& reg, const glm::vec4& view, const glm::vec3& ambient,
           Lighting2D::Frame& out) {
    static std::vector<Lighting2D::Light> lights;
    lights.clear();
    const bool finiteView = std::isfinite(view.x) && std::abs(view.x) < 1e30f &&
                            std::isfinite(view.z) && std::abs(view.z) < 1e30f;
    reg.view<TransformComponent, Light2DComponent>().each(
        [&](entt::entity e, const TransformComponent& t, const Light2DComponent& l) {
            if (!l.enabled || l.radius <= 0.f || l.energy <= 0.f || reg.all_of<HiddenTag>(e)) return;
            const glm::vec2 pos = worldPosition(reg, e, t);
            if (finiteView && (pos.x + l.radius < view.x || pos.x - l.radius > view.z ||
                               pos.y + l.radius < view.y || pos.y - l.radius > view.w))
                return;
            Lighting2D::Light light;
            light.position = pos;
            light.radius = l.radius;
            light.height = l.height;
            light.energy = l.energy;
            light.color = l.color;
            light.falloff = l.falloff;
            light.shadows = l.shadows;
            light.shadowSoftness = l.shadowSoftness;
            light.layerMask = l.layerMask;
            lights.push_back(light);
        });
    Lighting2D::selectLights(lights, view);
    if (lights.empty() && ambient == glm::vec3(1.f)) return false;

    // ── Engelleyiciler (yalnız gölge düşüren ışık varsa) ────────────────
    static std::vector<Segment> segments;
    segments.clear();
    if (Lighting2D::anyShadows(lights)) {
        reg.view<TransformComponent, LightOccluder2DComponent>().each(
            [&](entt::entity e, const TransformComponent&, const LightOccluder2DComponent& occ) {
                const size_t n = occ.points.size();
                if (n < 2 || reg.all_of<HiddenTag>(e)) return;
                const Hierarchy::World w = Hierarchy::world(reg, e);
                const bool closed = occ.closed && n > 2;
                const size_t edges = closed ? n : n - 1;
                // Kapalı çokgende iç bölge solda kalsın: saat yönündeyse (dünya
                // uzayında, aynalama dahil) kenarlar ters çevrilir.
                float area2 = 0.f;
                for (size_t i = 0; i < n; ++i) {
                    const glm::vec2 p = w.apply(occ.points[i]);
                    const glm::vec2 q = w.apply(occ.points[(i + 1) % n]);
                    area2 += p.x * q.y - q.x * p.y;
                }
                const bool frontLit = closed && occ.frontLit;
                for (size_t i = 0; i < edges; ++i) {
                    glm::vec2 a = w.apply(occ.points[i]);
                    glm::vec2 b = w.apply(occ.points[(i + 1) % n]);
                    if (area2 < 0.f) std::swap(a, b);
                    segments.push_back({ a, b, frontLit });
                }
            });
        for (auto& entry : g_outlines) entry.second.touched = false;
        reg.view<TransformComponent, TilemapComponent>().each(
            [&](entt::entity e, const TransformComponent& t, const TilemapComponent& tm) {
                if (!tm.castShadows || reg.all_of<HiddenTag>(e)) return;
                OutlineCache& cache = g_outlines[&tm];
                cache.touched = true;
                // Gölgesi kapatılmış karolar (çimen, süs) boş sayılır.
                static std::vector<int> casting;
                const std::vector<int>* tiles = &tm.tiles;
                if (const Autotile::Tileset& set = Autotile::tilesetFor(tm.tilesetPath); set.anyShadowless()) {
                    casting.resize(tm.tiles.size());
                    for (size_t i = 0; i < tm.tiles.size(); ++i)
                        casting[i] = tm.tiles[i] > 0 && set.info(tm.tiles[i]).shadow ? tm.tiles[i] : 0;
                    tiles = &casting;
                }
                const std::uint64_t h = hashTilemap(tm, *tiles);
                if (h != cache.hash || cache.local.empty()) {
                    Lighting2D::tilemapOutline(*tiles, tm.width, tm.height, std::max(1.f, tm.cellSize),
                                   cache.local);
                    cache.hash = h;
                }
                const glm::vec2 origin = worldPosition(reg, e, t);   // sol üst köşe
                for (const Segment& s : cache.local)
                    segments.push_back({ s.a + origin, s.b + origin, s.frontLit });
            });
        for (auto it = g_outlines.begin(); it != g_outlines.end();)
            it = it->second.touched ? std::next(it) : g_outlines.erase(it);
    }
    return Lighting2D::build(lights, segments, ambient, out);
}

}  // namespace LightGather
