#include "Core/Geometry.h"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace Geometry {
namespace {

float cross(const glm::vec2& a, const glm::vec2& b) { return a.x * b.y - a.y * b.x; }

// Saat yönü tersine (CCW) üçgende p içeride mi (kenar dahil).
bool inTriangle(const glm::vec2& p, const glm::vec2& a, const glm::vec2& b, const glm::vec2& c) {
    return cross(b - a, p - a) >= -1e-7f && cross(c - b, p - b) >= -1e-7f &&
           cross(a - c, p - c) >= -1e-7f;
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

}  // namespace Geometry
