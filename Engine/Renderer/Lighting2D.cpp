#include "Renderer/Lighting2D.h"
#include "RHI/GraphicsDevice.h"
#include "Core/JobSystem.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <new>

namespace Lighting2D {
namespace {

constexpr float kPi = 3.14159265358979323846f;

TextureHandle   g_shadowTexture = kInvalidTexture;
GraphicsDevice* g_shadowDevice  = nullptr;
std::uint64_t g_shadowDeviceEpoch=0;
std::vector<unsigned char> g_uploadedPixels;
bool g_uploadCacheValid=false;
ShadowStats g_shadowStats;
struct ShadowJob {glm::vec2 pos;float radius;int row;};
struct ShadowCache {
    std::vector<ShadowJob> jobs;
    std::vector<Segment> segments;
    std::vector<unsigned char> pixels;
    bool valid=false;
} g_shadowCache;

bool sameJob(const ShadowJob& a,const ShadowJob& b) {
    return a.row==b.row && !std::memcmp(&a.pos,&b.pos,sizeof(a.pos)) && !std::memcmp(&a.radius,&b.radius,sizeof(a.radius));
}
bool sameSegment(const Segment& a,const Segment& b) {
    return !std::memcmp(&a.a,&b.a,sizeof(a.a)) && !std::memcmp(&a.b,&b.b,sizeof(a.b)) && a.frontLit==b.frontLit;
}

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
    const float radiusSq = radius * radius;

    for (const Segment& seg : segments) {
        const glm::vec2 a = seg.a - light;
        const glm::vec2 b = seg.b - light;
        const glm::vec2 e = b - a;
        // Işığa bakan yüz (dışa normal = e'nin sağı, ışık o tarafta) atlanır.
        if (seg.frontLit && glm::dot(glm::vec2(e.y, -e.x), -a) > 0.f) continue;
        // Işık çemberine hiç değmeyen kenar atlanır (en yakın nokta testi).
        const float ee = glm::dot(e, e);
        const float tClosest = ee > 0.f ? std::clamp(-glm::dot(a, e) / ee, 0.f, 1.f) : 0.f;
        const glm::vec2 closest = a + e * tClosest;
        if (glm::dot(closest, closest) >= radiusSq) continue;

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
void selectLights(std::vector<Light>& lights, const glm::vec4& view) {
    const bool finiteView = std::isfinite(view.x) && std::isfinite(view.z) &&
                            std::abs(view.x) < 1e30f && std::abs(view.z) < 1e30f;
    const glm::vec2 center = finiteView ? glm::vec2((view.x + view.z) * 0.5f,
                                                    (view.y + view.w) * 0.5f)
                                        : glm::vec2(0.f);
    lights.erase(std::remove_if(lights.begin(), lights.end(), [&](const Light& l) {
        if (l.radius <= 0.f || l.energy <= 0.f) return true;
        const glm::vec2 p = l.position;
        return p.x + l.radius < view.x || p.x - l.radius > view.z ||
               p.y + l.radius < view.y || p.y - l.radius > view.w;
    }), lights.end());
    // Fazla ışık varsa görüş merkezine en yakın olanlar.
    if (lights.size() > RHI::kMaxLights) {
        auto score = [&](const Light& l) { const glm::vec2 d = l.position - center; return glm::dot(d, d); };
        std::partial_sort(lights.begin(), lights.begin() + RHI::kMaxLights, lights.end(),
                          [&](const Light& a, const Light& b) { return score(a) < score(b); });
        lights.resize(RHI::kMaxLights);
    }
}

const LightingUniforms& uniformsForLayer(Frame& f, int layer) {
    if (layer < 0 || layer > 15) return f.uniforms;
    const std::uint16_t bit = static_cast<std::uint16_t>(1u << layer);
    bool all = true;
    for (int i = 0; i < f.lightCount && all; ++i) all = (f.masks[i] & bit) != 0;
    if (all) return f.uniforms;
    LightingUniforms& u = f.layerUniforms[layer];
    if (!(f.layerReady & bit)) {
        u = f.uniforms;
        int n = 0;
        for (int i = 0; i < f.lightCount; ++i)
            if (f.masks[i] & bit) u.lights[n++] = f.uniforms.lights[i];
        u.info.x = static_cast<float>(n);
        f.layerReady |= bit;
    }
    return u;
}

bool anyShadows(const std::vector<Light>& lights) {
    return std::any_of(lights.begin(), lights.end(), [](const Light& l) { return l.shadows; });
}

bool shadowCacheEnabled() {
    const auto value=std::getenv("MYENGINE_SHADOW_CACHE");
    return !value || std::strcmp(value,"0");
}
ShadowStats shadowStats() {return g_shadowStats;}

bool build(const std::vector<Light>& candidates, const std::vector<Segment>& segments,
           const glm::vec3& ambient, Frame& out) {
    if (candidates.empty() && ambient == glm::vec3(1.f)) return false;

    // ── Uniform'lar ve gölge satırları ───────────────────────────────────
    out.uniforms = LightingUniforms{};
    out.uniforms.ambient = glm::vec4(ambient, 1.f);
    out.lightCount = static_cast<int>(candidates.size());
    out.shadowRows = 0;
    out.layerReady = 0;
    out.shadowPixels.resize(static_cast<size_t>(RHI::kShadowBins) * RHI::kMaxLights * 4);

    static std::vector<ShadowJob> jobs;
    jobs.clear();
    for (size_t i = 0; i < candidates.size(); ++i) {
        const Light& l = candidates[i];
        out.masks[i] = l.layerMask;
        LightGPU& g = out.uniforms.lights[i];
        g.posRadius    = { l.position.x, l.position.y, l.radius, std::max(l.height, 1.f) };
        g.colorFalloff = { l.color * l.energy, std::max(l.falloff, 0.01f) };
        g.shadow       = { -1.f, std::max(l.shadowSoftness, 0.f), 0.f, 0.f };
        if (l.shadows) {
            g.shadow.x = static_cast<float>(out.shadowRows);
            jobs.push_back({ l.position, l.radius, out.shadowRows });
            ++out.shadowRows;
        }
    }
    out.uniforms.info = { static_cast<float>(candidates.size()),
                          static_cast<float>(RHI::kShadowBins),
                          static_cast<float>(RHI::kMaxLights), 0.f };

    const bool cache=shadowCacheEnabled();
    if(!cache) g_shadowCache.valid=false;
    if(jobs.empty()) return true;
    const size_t activeBytes=jobs.size()*RHI::kShadowBins*4;
    if(cache && g_shadowCache.valid && jobs.size()==g_shadowCache.jobs.size() &&
       segments.size()==g_shadowCache.segments.size() &&
       std::equal(jobs.begin(),jobs.end(),g_shadowCache.jobs.begin(),sameJob) &&
       std::equal(segments.begin(),segments.end(),g_shadowCache.segments.begin(),sameSegment)) {
        // Only active rows belong to this build. Preserve the caller's unused
        // tail exactly, including when alternating scenes or Frame objects.
        std::copy(g_shadowCache.pixels.begin(),g_shadowCache.pixels.end(),out.shadowPixels.begin());
        g_shadowStats.rowsReused+=jobs.size();
        return true;
    }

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
    g_shadowStats.rowsBuilt+=jobs.size();
    // One bounded entry, compared by exact float bits and explicit bools;
    // never accept a hash collision or depend on ECS/component addresses.
    g_shadowCache.valid=false;
    if(cache && segments.size()<=65536 && jobs.size()<=RHI::kMaxLights) try {
        g_shadowCache.jobs.assign(jobs.begin(),jobs.end());
        g_shadowCache.segments.assign(segments.begin(),segments.end());
        g_shadowCache.pixels.assign(out.shadowPixels.begin(),out.shadowPixels.begin()+activeBytes);
        g_shadowCache.valid=true;
    } catch(const std::bad_alloc&) {g_shadowCache.valid=false;}
    return true;
}

unsigned int uploadShadows(const Frame& frame) {
    GraphicsDevice* dev = RHI::device();
    if (!dev || frame.shadowRows == 0) return kInvalidTexture;
    const bool cache=shadowCacheEnabled();
    if(!cache) g_uploadCacheValid=false;
    const size_t activeBytes=static_cast<size_t>(frame.shadowRows)*RHI::kShadowBins*4;
    const bool sameDevice=g_shadowDevice==dev && g_shadowDeviceEpoch==dev->resourceEpoch();
    if(cache && sameDevice && g_shadowTexture && g_uploadCacheValid &&
       activeBytes<=frame.shadowPixels.size() && activeBytes<=g_uploadedPixels.size() &&
       std::equal(frame.shadowPixels.begin(),frame.shadowPixels.begin()+activeBytes,g_uploadedPixels.begin())) {
        ++g_shadowStats.uploadSkips;return g_shadowTexture;
    }
    if (g_shadowTexture == kInvalidTexture || !sameDevice) {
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
        g_shadowDeviceEpoch=dev->resourceEpoch();
    } else dev->updateTexture(g_shadowTexture, frame.shadowPixels.data());
    g_uploadCacheValid=false;
    if(g_shadowTexture && !dev->hasDeviceError()) {
        ++g_shadowStats.uploads;
        if(cache) try {g_uploadedPixels=frame.shadowPixels;g_uploadCacheValid=true;}
        catch(const std::bad_alloc&) {g_uploadCacheValid=false;}
    }
    return g_shadowTexture;
}

void shutdown() {
    if (g_shadowTexture != kInvalidTexture && g_shadowDevice && g_shadowDevice == RHI::device())
        g_shadowDevice->destroyTexture(g_shadowTexture);
    g_shadowTexture = kInvalidTexture;
    g_shadowDevice = nullptr;
    g_shadowDeviceEpoch=0;g_uploadedPixels.clear();g_uploadCacheValid=false;
    g_shadowCache=ShadowCache{};g_shadowStats={};
}

}  // namespace Lighting2D
