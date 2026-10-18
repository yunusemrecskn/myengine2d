#include "Renderer/Lighting2D.h"
#include "RHI/GraphicsDevice.h"
#include "Core/JobSystem.h"
#include "Scene/Components/Components.h"
#include "Scene/Hierarchy.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <unordered_map>

namespace Lighting2D {
namespace {

constexpr float kPi = 3.14159265358979323846f;

TextureHandle   g_shadowTexture = kInvalidTexture;
GraphicsDevice* g_shadowDevice  = nullptr;

// Açı kutusu merkezlerinin yön tablosu (shader'daki eşlemeyle aynı).
const std::array<glm::vec2, RHI::kShadowBins>& binDirections() {
    static const auto table = [] {
        std::array<glm::vec2, RHI::kShadowBins> t{};
        for (int b = 0; b < RHI::kShadowBins; ++b) {
            const float theta = (static_cast<float>(b) + 0.5f) /
                                static_cast<float>(RHI::kShadowBins) * 2.f * kPi - kPi;
            t[static_cast<size_t>(b)] = { std::cos(theta), std::sin(theta) };
        }
        return t;
    }();
    return table;
}

// Gölge düşüren tilemap'lerin dış kenarları (yerel uzay), karo dizisi
// değişmedikçe yeniden üretilmez. Kullanılmayan girdiler her kurulumda atılır.
struct OutlineCache {
    std::uint64_t        hash = 0;
    std::vector<Segment> local;
    bool                 touched = false;
};
std::unordered_map<const TilemapComponent*, OutlineCache> g_outlines;

std::uint64_t hashTilemap(const TilemapComponent& tm) {
    std::uint64_t h = 1469598103934665603ull;
    auto mix = [&h](std::uint64_t v) { h ^= v; h *= 1099511628211ull; };
    mix(static_cast<std::uint64_t>(tm.width));
    mix(static_cast<std::uint64_t>(tm.height));
    std::uint32_t cellBits = 0;
    static_assert(sizeof(cellBits) == sizeof(tm.cellSize));
    std::memcpy(&cellBits, &tm.cellSize, sizeof(cellBits));
    mix(cellBits);
    for (const int gid : tm.tiles) mix(static_cast<std::uint32_t>(gid > 0 ? 1 : 0));
    return h;
}

glm::vec2 worldPosition(const entt::registry& reg, entt::entity e, const TransformComponent& t) {
    return Hierarchy::hasParent(reg, e) ? Hierarchy::world(reg, e).position
                                        : glm::vec2{ t.position.x, t.position.y };
}

}  // namespace

// ═══════════════════════════════════════════════════════════════════════════
//  Kutupsal gölge haritası
// ═══════════════════════════════════════════════════════════════════════════
void buildShadowRow(const glm::vec2& light, float radius, const std::vector<Segment>& segments,
                    std::vector<float>& bins) {
    std::fill(bins.begin(), bins.end(), 1.f);
    const int n = static_cast<int>(bins.size());
    if (n == 0 || radius <= 0.f) return;
    const float invR = 1.f / radius;
    const float binW = 2.f * kPi / static_cast<float>(n);
    const bool useTable = n == RHI::kShadowBins;
    const auto& table = binDirections();

    for (const Segment& seg : segments) {
        const glm::vec2 a = seg.a - light;
        const glm::vec2 b = seg.b - light;
        const glm::vec2 e = b - a;
        // Işığa bakan yüz (dışa normal = e'nin sağı, ışık o tarafta) atlanır.
        if (seg.frontLit && glm::dot(glm::vec2(e.y, -e.x), -a) > 0.f) continue;
        // Işık çemberine hiç değmeyen kenar atlanır (en yakın nokta testi).
        const float ee = glm::dot(e, e);
        const float tClosest = ee > 0.f ? std::clamp(-glm::dot(a, e) / ee, 0.f, 1.f) : 0.f;
        if (glm::length(a + e * tClosest) >= radius) continue;

        // Kenarın ışıktan görünen açı aralığı (kısa yay; ışık kenarın üstünde
        // değilse π'den küçüktür).
        const float ta = std::atan2(a.y, a.x);
        float span = std::atan2(b.y, b.x) - ta;
        while (span > kPi) span -= 2.f * kPi;
        while (span <= -kPi) span += 2.f * kPi;
        const float start = span >= 0.f ? ta : ta + span;
        const float len = std::abs(span);
        const int b0 = static_cast<int>(std::ceil((start + kPi) / binW - 0.5f));
        const int b1 = static_cast<int>(std::floor((start + len + kPi) / binW - 0.5f));

        for (int raw = b0; raw <= b1; ++raw) {
            const int bin = ((raw % n) + n) % n;
            glm::vec2 dir;
            if (useTable) {
                dir = table[static_cast<size_t>(bin)];
            } else {
                const float theta = (static_cast<float>(bin) + 0.5f) * binW - kPi;
                dir = { std::cos(theta), std::sin(theta) };
            }
            // Işın t·dir ile kenar a + s·e'nin kesişimi.
            const float denom = dir.x * e.y - dir.y * e.x;
            if (std::abs(denom) < 1e-9f) continue;
            const float t = (a.x * e.y - a.y * e.x) / denom;
            const float s = (a.x * dir.y - a.y * dir.x) / denom;
            if (t <= 0.f || s < -1e-4f || s > 1.f + 1e-4f) continue;
            float& slot = bins[static_cast<size_t>(bin)];
            slot = std::min(slot, t * invR);
        }
    }
}

void tilemapOutline(const std::vector<int>& tiles, int width, int height, float cell,
                    std::vector<Segment>& out) {
    out.clear();
    if (width <= 0 || height <= 0 ||
        tiles.size() < static_cast<size_t>(width) * static_cast<size_t>(height))
        return;
    auto solid = [&](int c, int r) {
        return c >= 0 && r >= 0 && c < width && r < height &&
               tiles[static_cast<size_t>(r) * width + c] > 0;
    };
    // Yerel uzayda y yukarı: satır r'nin üst kenarı y = -r·cell. Kenar yönü,
    // dolu taraf SOLDA kalacak biçimde seçilir (frontLit için).
    auto emit = [&](glm::vec2 a, glm::vec2 b, bool reversed) {
        out.push_back(reversed ? Segment{ b, a, true } : Segment{ a, b, true });
    };
    // Yatay kenarlar: satır r-1 (üstte) ile r (altta) arasında.
    for (int r = 0; r <= height; ++r) {
        int runStart = -1;
        int runKind = 0;   // +1: dolu üstte, -1: dolu altta
        for (int c = 0; c <= width; ++c) {
            int kind = 0;
            if (c < width) {
                const bool above = solid(c, r - 1), below = solid(c, r);
                kind = above == below ? 0 : (above ? 1 : -1);
            }
            if (runStart >= 0 && kind != runKind) {
                const float y = -static_cast<float>(r) * cell;
                // a→b sağa giderken sol = yukarı: dolu üstteyse olduğu gibi.
                emit({ runStart * cell, y }, { c * cell, y }, runKind < 0);
                runStart = -1;
            }
            if (kind != 0 && runStart < 0) { runStart = c; runKind = kind; }
        }
    }
    // Dikey kenarlar: sütun c-1 (solda) ile c (sağda) arasında.
    for (int c = 0; c <= width; ++c) {
        int runStart = -1;
        int runKind = 0;   // +1: dolu solda, -1: dolu sağda
        for (int r = 0; r <= height; ++r) {
            int kind = 0;
            if (r < height) {
                const bool left = solid(c - 1, r), right = solid(c, r);
                kind = left == right ? 0 : (left ? 1 : -1);
            }
            if (runStart >= 0 && kind != runKind) {
                const float x = static_cast<float>(c) * cell;
                // a→b aşağı giderken (y azalır) sol = doğu (+x): dolu sağdaysa olduğu gibi.
                emit({ x, -runStart * cell }, { x, -r * cell }, runKind > 0);
                runStart = -1;
            }
            if (kind != 0 && runStart < 0) { runStart = r; runKind = kind; }
        }
    }
}

// ═══════════════════════════════════════════════════════════════════════════
//  Kare kurulumu
// ═══════════════════════════════════════════════════════════════════════════
bool build(entt::registry& reg, const glm::vec4& view, const glm::vec3& ambient, Frame& out) {
    struct Candidate {
        glm::vec2               pos;
        const Light2DComponent* light;
        float                   score;
    };
    static std::vector<Candidate> candidates;
    candidates.clear();
    const bool finiteView = std::isfinite(view.x) && std::isfinite(view.z) &&
                            std::abs(view.x) < 1e30f && std::abs(view.z) < 1e30f;
    const glm::vec2 center = finiteView ? glm::vec2((view.x + view.z) * 0.5f,
                                                    (view.y + view.w) * 0.5f)
                                        : glm::vec2(0.f);
    reg.view<TransformComponent, Light2DComponent>().each(
        [&](entt::entity e, const TransformComponent& t, const Light2DComponent& l) {
            if (!l.enabled || l.radius <= 0.f || l.energy <= 0.f) return;
            const glm::vec2 p = worldPosition(reg, e, t);
            if (p.x + l.radius < view.x || p.x - l.radius > view.z ||
                p.y + l.radius < view.y || p.y - l.radius > view.w)
                return;
            const glm::vec2 d = p - center;
            candidates.push_back({ p, &l, glm::dot(d, d) });
        });

    const bool ambientWhite = ambient == glm::vec3(1.f);
    if (candidates.empty() && ambientWhite) return false;

    // Fazla ışık varsa görüş merkezine en yakın olanlar.
    if (candidates.size() > RHI::kMaxLights) {
        std::partial_sort(candidates.begin(), candidates.begin() + RHI::kMaxLights,
                          candidates.end(),
                          [](const Candidate& a, const Candidate& b) { return a.score < b.score; });
        candidates.resize(RHI::kMaxLights);
    }

    // ── Engelleyiciler (yalnız gölge düşüren ışık varsa) ────────────────
    static std::vector<Segment> segments;
    segments.clear();
    const bool anyShadow = std::any_of(candidates.begin(), candidates.end(),
                                       [](const Candidate& c) { return c.light->shadows; });
    if (anyShadow) {
        reg.view<TransformComponent, LightOccluder2DComponent>().each(
            [&](entt::entity e, const TransformComponent&, const LightOccluder2DComponent& occ) {
                const size_t n = occ.points.size();
                if (n < 2) return;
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
                if (!tm.castShadows) return;
                OutlineCache& cache = g_outlines[&tm];
                cache.touched = true;
                const std::uint64_t h = hashTilemap(tm);
                if (h != cache.hash || cache.local.empty()) {
                    tilemapOutline(tm.tiles, tm.width, tm.height, std::max(1.f, tm.cellSize),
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

    // ── Uniform'lar ve gölge satırları ───────────────────────────────────
    out.uniforms = LightingUniforms{};
    out.uniforms.ambient = glm::vec4(ambient, 1.f);
    out.lightCount = static_cast<int>(candidates.size());
    out.shadowRows = 0;
    out.shadowPixels.resize(static_cast<size_t>(RHI::kShadowBins) * RHI::kMaxLights * 4);

    struct ShadowJob {
        glm::vec2 pos;
        float     radius;
        int       row;
    };
    static std::vector<ShadowJob> jobs;
    jobs.clear();
    for (size_t i = 0; i < candidates.size(); ++i) {
        const Candidate& c = candidates[i];
        const Light2DComponent& l = *c.light;
        LightGPU& g = out.uniforms.lights[i];
        g.posRadius    = { c.pos.x, c.pos.y, l.radius, std::max(l.height, 1.f) };
        g.colorFalloff = { l.color * l.energy, std::max(l.falloff, 0.01f) };
        g.shadow       = { -1.f, std::max(l.shadowSoftness, 0.f), 0.f, 0.f };
        if (l.shadows) {
            g.shadow.x = static_cast<float>(out.shadowRows);
            jobs.push_back({ c.pos, l.radius, out.shadowRows });
            ++out.shadowRows;
        }
    }
    out.uniforms.info = { static_cast<float>(candidates.size()),
                          static_cast<float>(RHI::kShadowBins),
                          static_cast<float>(RHI::kMaxLights), 0.f };

    // Gölge satırları birbirinden bağımsız: ışık başına paralel.
    struct Context {
        const std::vector<ShadowJob>* jobs;
        const std::vector<Segment>*   segments;
        unsigned char*                pixels;
    } ctx{ &jobs, &segments, out.shadowPixels.data() };
    JobSystem::get().parallelFor(
        [](int start, int end, std::uint32_t, void* p) {
            const auto* c = static_cast<const Context*>(p);
            std::vector<float> bins(static_cast<size_t>(RHI::kShadowBins));
            for (int j = start; j < end; ++j) {
                const ShadowJob& job = (*c->jobs)[static_cast<size_t>(j)];
                buildShadowRow(job.pos, job.radius, *c->segments, bins);
                unsigned char* row = c->pixels + static_cast<size_t>(job.row) *
                                                     RHI::kShadowBins * 4;
                for (int b = 0; b < RHI::kShadowBins; ++b) {
                    const auto v = static_cast<std::uint16_t>(
                        std::clamp(bins[static_cast<size_t>(b)], 0.f, 1.f) * 65535.f + 0.5f);
                    row[b * 4 + 0] = static_cast<unsigned char>(v >> 8);
                    row[b * 4 + 1] = static_cast<unsigned char>(v & 0xFF);
                    row[b * 4 + 2] = 0;
                    row[b * 4 + 3] = 255;
                }
            }
        },
        &ctx, static_cast<int>(jobs.size()), 1);
    return true;
}

unsigned int uploadShadows(const Frame& frame) {
    GraphicsDevice* dev = RHI::device();
    if (!dev || frame.shadowRows == 0) return kInvalidTexture;
    if (g_shadowTexture == kInvalidTexture || g_shadowDevice != dev) {
        TextureDesc desc;
        desc.pixels = frame.shadowPixels.data();
        desc.width = RHI::kShadowBins;
        desc.height = static_cast<int>(RHI::kMaxLights);
        desc.channels = 4;
        desc.filter = TextureFilter::Nearest;   // kodlanmış uzaklık: aradeğerlenmemeli
        desc.generateMipmaps = false;
        desc.debugName = "light2d_shadows";
        g_shadowTexture = dev->createTexture(desc);
        g_shadowDevice = dev;
        return g_shadowTexture;
    }
    dev->updateTexture(g_shadowTexture, frame.shadowPixels.data());
    return g_shadowTexture;
}

void shutdown() {
    if (g_shadowTexture != kInvalidTexture && g_shadowDevice && g_shadowDevice == RHI::device())
        g_shadowDevice->destroyTexture(g_shadowTexture);
    g_shadowTexture = kInvalidTexture;
    g_shadowDevice = nullptr;
    g_outlines.clear();
}

}  // namespace Lighting2D
