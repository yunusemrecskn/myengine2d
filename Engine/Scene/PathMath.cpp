#include "Scene/PathMath.h"
#include "Scene/Components/PathComponents.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace PathMath {

namespace {
std::uint64_t keyOf(const Path2DComponent& p) {
    std::uint64_t h = 1469598103934665603ull;
    auto mix = [&h](std::uint64_t v) { h ^= v; h *= 1099511628211ull; };
    mix(p.closed ? 3u : 5u);
    mix(p.smooth ? 7u : 11u);
    mix(p.points.size());
    for (const glm::vec2& v : p.points) {
        std::uint32_t bits[2];
        std::memcpy(bits, &v, sizeof(bits));
        mix(bits[0]);
        mix(bits[1]);
    }
    return h;
}

glm::vec2 catmull(const glm::vec2& p0, const glm::vec2& p1, const glm::vec2& p2, const glm::vec2& p3, float t) {
    const float t2 = t * t, t3 = t2 * t;
    return 0.5f * ((2.f * p1) + (-p0 + p2) * t + (2.f * p0 - 5.f * p1 + 4.f * p2 - p3) * t2 +
                   (-p0 + 3.f * p1 - 3.f * p2 + p3) * t3);
}
} // namespace

std::vector<glm::vec2> smoothPoints(const std::vector<glm::vec2>& pts, bool closed, int subdivisions) {
    const int n = static_cast<int>(pts.size());
    if (n < 3) {
        std::vector<glm::vec2> out = pts;
        if (closed && n == 2) out.push_back(pts.front());
        return out;
    }
    subdivisions = std::max(1, subdivisions);
    auto at = [&](int i) {
        if (closed) return pts[static_cast<std::size_t>(((i % n) + n) % n)];
        return pts[static_cast<std::size_t>(std::clamp(i, 0, n - 1))];
    };
    std::vector<glm::vec2> out;
    const int segments = closed ? n : n - 1;
    for (int s = 0; s < segments; ++s)
        for (int k = 0; k < subdivisions; ++k)
            out.push_back(catmull(at(s - 1), at(s), at(s + 1), at(s + 2), static_cast<float>(k) / subdivisions));
    out.push_back(closed ? pts.front() : pts.back());
    return out;
}

float bake(Path2DComponent& p) {
    const std::uint64_t key = keyOf(p);
    if (key == p.bakedKey && !p.baked.empty()) return p.distances.back();
    p.bakedKey = key;
    if (p.smooth) {
        p.baked = smoothPoints(p.points, p.closed);
    } else {
        p.baked = p.points;
        if (p.closed && p.points.size() >= 2) p.baked.push_back(p.points.front());
    }
    if (p.baked.empty()) p.baked.push_back(glm::vec2(0.f));
    p.distances.assign(p.baked.size(), 0.f);
    for (std::size_t i = 1; i < p.baked.size(); ++i)
        p.distances[i] = p.distances[i - 1] + glm::distance(p.baked[i - 1], p.baked[i]);
    return p.distances.back();
}

float length(const Path2DComponent& p) { return p.distances.empty() ? 0.f : p.distances.back(); }

void sample(const Path2DComponent& p, float distance, glm::vec2& point, glm::vec2& tangent) {
    tangent = { 1.f, 0.f };
    if (p.baked.empty()) { point = glm::vec2(0.f); return; }
    if (p.baked.size() == 1) { point = p.baked.front(); return; }
    const float total = p.distances.back();
    distance = std::clamp(distance, 0.f, total);
    // İlk uzunluğu distance'tan büyük olan noktanın öncesi.
    auto it = std::upper_bound(p.distances.begin(), p.distances.end(), distance);
    std::size_t i = static_cast<std::size_t>(std::max<std::ptrdiff_t>(1, it - p.distances.begin()));
    i = std::min(i, p.baked.size() - 1);
    const glm::vec2 a = p.baked[i - 1], b = p.baked[i];
    const float segment = p.distances[i] - p.distances[i - 1];
    const float t = segment > 1e-6f ? (distance - p.distances[i - 1]) / segment : 0.f;
    point = a + (b - a) * t;
    const glm::vec2 d = b - a;
    const float len = glm::length(d);
    if (len > 1e-6f) tangent = d / len;
}

} // namespace PathMath
