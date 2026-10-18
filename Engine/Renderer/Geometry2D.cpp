#include "Renderer/Geometry2D.h"
#include "Scene/Components/Components.h"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace Geometry2D {
namespace {

constexpr float kPi = 3.14159265358979323846f;

float cross(const glm::vec2& a, const glm::vec2& b) { return a.x * b.y - a.y * b.x; }

// Saat yönü tersine (CCW) üçgende p içeride mi (kenar dahil).
bool inTriangle(const glm::vec2& p, const glm::vec2& a, const glm::vec2& b, const glm::vec2& c) {
    return cross(b - a, p - a) >= -1e-7f && cross(c - b, p - b) >= -1e-7f &&
           cross(a - c, p - c) >= -1e-7f;
}

glm::vec2 rotate(const glm::vec2& v, float radians) {
    const float c = std::cos(radians), s = std::sin(radians);
    return { v.x * c - v.y * s, v.x * s + v.y * c };
}

}  // namespace

// ═══════════════════════════════════════════════════════════════════════════
//  Çokgen üçgenleme (kulak kırpma)
// ═══════════════════════════════════════════════════════════════════════════
bool triangulate(const std::vector<glm::vec2>& poly, std::vector<std::uint32_t>& out) {
    out.clear();
    const size_t n = poly.size();
    if (n < 3) return false;
    float area2 = 0.f;
    for (size_t i = 0; i < n; ++i) area2 += cross(poly[i], poly[(i + 1) % n]);
    if (std::abs(area2) < 1e-8f) return false;

    std::vector<std::uint32_t> ring(n);
    std::iota(ring.begin(), ring.end(), 0u);
    if (area2 < 0.f) std::reverse(ring.begin(), ring.end());   // CCW'ye çevir

    size_t guard = 0;
    while (ring.size() > 3 && guard++ < n * n + 8) {
        const size_t m = ring.size();
        bool clipped = false;
        for (size_t i = 0; i < m; ++i) {
            const std::uint32_t ia = ring[(i + m - 1) % m], ib = ring[i], ic = ring[(i + 1) % m];
            const glm::vec2 &a = poly[ia], &b = poly[ib], &c = poly[ic];
            if (cross(b - a, c - b) <= 1e-9f) continue;   // içbükey ya da doğrusal köşe
            bool blocked = false;
            for (const std::uint32_t j : ring) {
                if (j == ia || j == ib || j == ic) continue;
                const glm::vec2& p = poly[j];
                if (p == a || p == b || p == c) continue;
                if (inTriangle(p, a, b, c)) { blocked = true; break; }
            }
            if (blocked) continue;
            out.insert(out.end(), { ia, ib, ic });
            ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(i));
            clipped = true;
            break;
        }
        if (clipped) continue;
        // Kulak yok: sayısal olarak doğrusal bir köşe varsa onu çıkar (üçgen
        // üretmez), yoksa çokgen kendini kesiyor demektir.
        bool removed = false;
        for (size_t i = 0; i < m; ++i) {
            const glm::vec2& a = poly[ring[(i + m - 1) % m]];
            const glm::vec2& b = poly[ring[i]];
            const glm::vec2& c = poly[ring[(i + 1) % m]];
            if (std::abs(cross(b - a, c - b)) <= 1e-6f) {
                ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(i));
                removed = true;
                break;
            }
        }
        if (!removed) return false;
    }
    if (ring.size() == 3) out.insert(out.end(), { ring[0], ring[1], ring[2] });
    return !out.empty();
}

bool buildPolygon(const Polygon2DComponent& polygon, const glm::vec2& textureSize,
                  std::vector<MeshVertex>& vertices, std::vector<std::uint32_t>& indices) {
    vertices.clear();
    if (!triangulate(polygon.points, indices)) return false;
    const glm::vec2 size = glm::max(textureSize, glm::vec2(1.f));
    const glm::vec2 scale = { std::abs(polygon.textureScale.x) > 1e-6f ? polygon.textureScale.x : 1.f,
                              std::abs(polygon.textureScale.y) > 1e-6f ? polygon.textureScale.y : 1.f };
    const float rot = -polygon.textureRotation * kPi / 180.f;
    const std::uint32_t color = packRGBA8(polygon.color);
    vertices.reserve(polygon.points.size());
    for (const glm::vec2& p : polygon.points) {
        const glm::vec2 texel = rotate(p, rot) / scale + polygon.textureOffset;
        MeshVertex v{};
        v.position = { p.x, p.y, 0.f };
        v.uv = texel / size;
        v.color = color;
        vertices.push_back(v);
    }
    return true;
}

// ═══════════════════════════════════════════════════════════════════════════
//  Kalın çizgi
// ═══════════════════════════════════════════════════════════════════════════
void buildLine(const Line2DComponent& line, const glm::vec2& textureSize,
               std::vector<MeshVertex>& vertices, std::vector<std::uint32_t>& indices) {
    vertices.clear();
    indices.clear();
    std::vector<glm::vec2> pts;
    pts.reserve(line.points.size());
    for (const glm::vec2& p : line.points)
        if (pts.empty() || glm::distance(p, pts.back()) > 1e-4f) pts.push_back(p);
    if (line.closed && pts.size() > 2 && glm::distance(pts.front(), pts.back()) <= 1e-4f)
        pts.pop_back();
    const size_t n = pts.size();
    const float h = std::max(line.width, 0.f) * 0.5f;
    if (n < 2 || h <= 0.f) return;
    const bool closed = line.closed && n >= 3;
    const size_t segCount = closed ? n : n - 1;

    std::vector<glm::vec2> dir(segCount), nrm(segCount);
    std::vector<float> len(segCount), cum(n + 1, 0.f);
    for (size_t s = 0; s < segCount; ++s) {
        const glm::vec2 e = pts[(s + 1) % n] - pts[s];
        len[s] = glm::length(e);
        dir[s] = e / len[s];
        nrm[s] = { -dir[s].y, dir[s].x };
        cum[s + 1] = cum[s] + len[s];
    }
    const float total = cum[segCount];

    const glm::vec2 tex = glm::max(textureSize, glm::vec2(1.f));
    const float tileLen = tex.x * (line.width / tex.y);
    auto u = [&](float dist) {
        if (line.textureMode == Line2DComponent::TextureMode::Tile)
            return tileLen > 0.f ? dist / tileLen : 0.f;
        return total > 0.f ? dist / total : 0.f;
    };
    auto colorAt = [&](float dist) {
        const float t = total > 0.f ? std::clamp(dist / total, 0.f, 1.f) : 0.f;
        return packRGBA8(line.gradient ? line.color + (line.endColor - line.color) * t : line.color);
    };
    // Sol (+normal) kenar v = 1 (dokunun üstü), sağ v = 0.
    auto add = [&](const glm::vec2& p, float dist, float v) {
        MeshVertex mv{};
        mv.position = { p.x, p.y, 0.f };
        mv.uv = { u(dist), v };
        mv.color = colorAt(dist);
        vertices.push_back(mv);
        return static_cast<std::uint32_t>(vertices.size() - 1);
    };
    auto tri = [&](std::uint32_t a, std::uint32_t b, std::uint32_t c) {
        indices.insert(indices.end(), { a, b, c });
    };
    // Merkez etrafında from → to yönlerinden geçen yay (yuvarlak birleşim/uç).
    auto fan = [&](const glm::vec2& center, float dist, float a0, float sweep) {
        const int steps = std::max(2, static_cast<int>(std::ceil(std::abs(sweep) / (kPi / 10.f))));
        const std::uint32_t c = add(center, dist, 0.5f);
        std::uint32_t prev = add(center + glm::vec2(std::cos(a0), std::sin(a0)) * h, dist, 0.5f);
        for (int i = 1; i <= steps; ++i) {
            const float a = a0 + sweep * static_cast<float>(i) / static_cast<float>(steps);
            const std::uint32_t cur = add(center + glm::vec2(std::cos(a), std::sin(a)) * h, dist, 0.5f);
            tri(c, prev, cur);
            prev = cur;
        }
    };

    struct Side { glm::vec2 left, right; };
    std::vector<Side> segStart(segCount), segEnd(segCount);
    using Joint = Line2DComponent::Joint;
    using Cap = Line2DComponent::Cap;

    for (size_t k = 0; k < n; ++k) {
        const glm::vec2 P = pts[k];
        const long prevSeg = k == 0 ? (closed ? static_cast<long>(segCount) - 1 : -1)
                                    : static_cast<long>(k) - 1;
        const long nextSeg = k < segCount ? static_cast<long>(k) : -1;

        if (prevSeg < 0) {   // açık çizginin başı
            const glm::vec2 d = dir[0], nn = nrm[0];
            const glm::vec2 base = line.beginCap == Cap::Box ? P - d * h : P;
            segStart[0] = { base + nn * h, base - nn * h };
            if (line.beginCap == Cap::Round)
                fan(P, 0.f, std::atan2(nn.y, nn.x), kPi);   // +n → arka → −n
            continue;
        }
        if (nextSeg < 0) {   // açık çizginin sonu
            const size_t s = static_cast<size_t>(prevSeg);
            const glm::vec2 d = dir[s], np = nrm[s];
            const glm::vec2 base = line.endCap == Cap::Box ? P + d * h : P;
            segEnd[s] = { base + np * h, base - np * h };
            if (line.endCap == Cap::Round)
                fan(P, total, std::atan2(-np.y, -np.x), kPi);   // −n → ön → +n
            continue;
        }

        // ── Birleşim ────────────────────────────────────────────────────
        const size_t sp = static_cast<size_t>(prevSeg), sn = static_cast<size_t>(nextSeg);
        const glm::vec2 np = nrm[sp], nn = nrm[sn];
        const float turn = cross(dir[sp], dir[sn]);
        const float dist = k == 0 ? 0.f : cum[k];
        if (std::abs(turn) < 1e-6f && glm::dot(dir[sp], dir[sn]) > 0.f) {   // düz devam
            segEnd[sp] = segStart[sn] = { P + np * h, P - np * h };
            continue;
        }
        const glm::vec2 sum = np + nn;
        const glm::vec2 m = glm::length(sum) > 1e-6f ? glm::normalize(sum) : dir[sp];
        const float miterLen = h / std::max(glm::dot(m, nn), 1e-3f);
        // Sağa dönüşte dış kenar sol (+n), sola dönüşte sağ (−n).
        const float outer = turn < 0.f ? 1.f : -1.f;
        // İç köşe paylaşılır; kısa parçalarda taşmasın diye sınırlanır.
        const float innerLen = std::min(miterLen, h + 0.5f * std::min(len[sp], len[sn]));
        const glm::vec2 inner = P - outer * m * innerLen;
        const glm::vec2 outerPrev = P + outer * np * h;
        const glm::vec2 outerNext = P + outer * nn * h;
        auto sides = [outer, &inner](const glm::vec2& o) {
            return outer > 0.f ? Side{ o, inner } : Side{ inner, o };
        };
        if (line.joint == Joint::Sharp && miterLen <= std::max(line.sharpLimit, 1.f) * h) {
            const glm::vec2 tip = P + outer * m * miterLen;
            segEnd[sp] = segStart[sn] = sides(tip);
            continue;
        }
        segEnd[sp] = sides(outerPrev);
        segStart[sn] = sides(outerNext);
        // İç dolgu: keskin dönüşte iç köşe merkezin GERİSİNDE kalır; parçaların
        // uç kenarları (dış köşe → iç köşe) ile merkez arasındaki iki üçgen.
        {
            const float vOuter = outer > 0.f ? 1.f : 0.f;
            const std::uint32_t c  = add(P, dist, 0.5f);
            const std::uint32_t in = add(inner, dist, 1.f - vOuter);
            tri(c, add(outerPrev, dist, vOuter), in);
            tri(c, in, add(outerNext, dist, vOuter));
        }
        if (line.joint == Joint::Round) {
            const float a0 = std::atan2(outerPrev.y - P.y, outerPrev.x - P.x);
            float a1 = std::atan2(outerNext.y - P.y, outerNext.x - P.x);
            float sweep = a1 - a0;
            while (sweep > kPi) sweep -= 2.f * kPi;
            while (sweep < -kPi) sweep += 2.f * kPi;
            fan(P, dist, a0, sweep);
        } else {   // kesik (ya da sınırı aşan sivri)
            const std::uint32_t c = add(P, dist, 0.5f);
            tri(c, add(outerPrev, dist, outer > 0.f ? 1.f : 0.f),
                add(outerNext, dist, outer > 0.f ? 1.f : 0.f));
        }
    }

    for (size_t s = 0; s < segCount; ++s) {
        const float d0 = cum[s], d1 = cum[s] + len[s];
        const std::uint32_t v0 = add(segStart[s].left, d0, 1.f);
        const std::uint32_t v1 = add(segStart[s].right, d0, 0.f);
        const std::uint32_t v2 = add(segEnd[s].right, d1, 0.f);
        const std::uint32_t v3 = add(segEnd[s].left, d1, 1.f);
        tri(v0, v1, v2);
        tri(v2, v3, v0);
    }
}

}  // namespace Geometry2D
