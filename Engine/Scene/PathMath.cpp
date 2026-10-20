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
    mix(p.handles.size());
    for (const glm::vec4& v : p.handles) {
        std::uint32_t bits[4];
        std::memcpy(bits, &v, sizeof(bits));
        for (std::uint32_t b : bits) mix(b);
    }
    return h;
}

glm::vec2 bezier(const glm::vec2& c0, const glm::vec2& c1, const glm::vec2& c2, const glm::vec2& c3, float t) {
    const float u = 1.f - t;
    return u * u * u * c0 + 3.f * u * u * t * c1 + 3.f * u * t * t * c2 + t * t * t * c3;
}

glm::vec2 handleIn(const Path2DComponent& p, std::size_t i) { return { p.handles[i].x, p.handles[i].y }; }
glm::vec2 handleOut(const Path2DComponent& p, std::size_t i) { return { p.handles[i].z, p.handles[i].w }; }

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
    if (p.hasHandles() && p.points.size() >= 2) {
        // Bezier: tutamaçsız (iki ucu da köşe) segment düz kalır.
        p.baked.clear();
        const int segments = segmentCount(p);
        for (int s = 0; s < segments; ++s) {
            const std::size_t a = static_cast<std::size_t>(s), b = (a + 1) % p.points.size();
            const bool straight = handleOut(p, a) == glm::vec2(0.f) && handleIn(p, b) == glm::vec2(0.f);
            const int parts = straight ? 1 : 16;
            for (int k = 0; k < parts; ++k) p.baked.push_back(segmentPoint(p, s, static_cast<float>(k) / parts));
        }
        p.baked.push_back(p.closed ? p.points.front() : p.points.back());
    } else if (p.smooth) {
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

int segmentCount(const Path2DComponent& p) {
    const int n = static_cast<int>(p.points.size());
    if (n < 2) return 0;
    return p.closed ? n : n - 1;
}

glm::vec2 segmentPoint(const Path2DComponent& p, int s, float t) {
    const int n = static_cast<int>(p.points.size());
    if (n == 0) return glm::vec2(0.f);
    if (n == 1) return p.points.front();
    s = std::clamp(s, 0, segmentCount(p) - 1);
    t = std::clamp(t, 0.f, 1.f);
    const std::size_t a = static_cast<std::size_t>(s), b = (a + 1) % static_cast<std::size_t>(n);
    if (p.hasHandles())
        return bezier(p.points[a], p.points[a] + handleOut(p, a), p.points[b] + handleIn(p, b), p.points[b], t);
    if (p.smooth && n >= 3) {
        auto at = [&](int i) {
            if (p.closed) return p.points[static_cast<std::size_t>(((i % n) + n) % n)];
            return p.points[static_cast<std::size_t>(std::clamp(i, 0, n - 1))];
        };
        return catmull(at(s - 1), at(s), at(s + 1), at(s + 2), t);
    }
    return p.points[a] + (p.points[b] - p.points[a]) * t;
}

float nearestOnPath(const Path2DComponent& p, glm::vec2 q, int& segment, float& t) {
    float best = 1e30f;
    segment = -1;
    t = 0.f;
    const int segments = segmentCount(p);
    for (int s = 0; s < segments; ++s) {
        constexpr int kSteps = 32;
        glm::vec2 prev = segmentPoint(p, s, 0.f);
        for (int k = 1; k <= kSteps; ++k) {
            const float t1 = static_cast<float>(k) / kSteps;
            const glm::vec2 cur = segmentPoint(p, s, t1);
            const glm::vec2 d = cur - prev;
            const float len2 = glm::dot(d, d);
            const float u = len2 > 1e-12f ? std::clamp(glm::dot(q - prev, d) / len2, 0.f, 1.f) : 0.f;
            const float dist = glm::distance(q, prev + d * u);
            if (dist < best) {
                best = dist;
                segment = s;
                t = (static_cast<float>(k - 1) + u) / kSteps;
            }
            prev = cur;
        }
    }
    return best;
}

int insertPoint(Path2DComponent& p, int s, float t) {
    const int segments = segmentCount(p);
    if (segments == 0) {
        p.points.push_back(p.points.empty() ? glm::vec2(0.f) : p.points.back() + glm::vec2(64.f, 0.f));
        if (p.hasHandles() || !p.handles.empty()) p.handles.resize(p.points.size(), glm::vec4(0.f));
        return static_cast<int>(p.points.size()) - 1;
    }
    s = std::clamp(s, 0, segments - 1);
    t = std::clamp(t, 0.f, 1.f);
    const std::size_t a = static_cast<std::size_t>(s), b = (a + 1) % p.points.size();
    const std::size_t at = a + 1;   // kapalı yolun son segmentinde sona eklenir
    if (p.hasHandles()) {
        // de Casteljau: eğri iki parçaya bölünür, şekli değişmez.
        const glm::vec2 c0 = p.points[a], c1 = c0 + handleOut(p, a), c3 = p.points[b], c2 = c3 + handleIn(p, b);
        const glm::vec2 q0 = glm::mix(c0, c1, t), q1 = glm::mix(c1, c2, t), q2 = glm::mix(c2, c3, t);
        const glm::vec2 r0 = glm::mix(q0, q1, t), r1 = glm::mix(q1, q2, t), m = glm::mix(r0, r1, t);
        p.handles[a].z = q0.x - c0.x; p.handles[a].w = q0.y - c0.y;
        p.handles[b].x = q2.x - c3.x; p.handles[b].y = q2.y - c3.y;
        p.points.insert(p.points.begin() + static_cast<std::ptrdiff_t>(at), m);
        p.handles.insert(p.handles.begin() + static_cast<std::ptrdiff_t>(at), glm::vec4(r0 - m, r1 - m));
    } else {
        const glm::vec2 m = segmentPoint(p, s, t);
        p.points.insert(p.points.begin() + static_cast<std::ptrdiff_t>(at), m);
        p.handles.clear();
    }
    return static_cast<int>(at);
}

void removePoint(Path2DComponent& p, int index) {
    if (index < 0 || index >= static_cast<int>(p.points.size())) return;
    const bool handles = p.hasHandles();
    p.points.erase(p.points.begin() + index);
    if (handles) p.handles.erase(p.handles.begin() + index);
    else p.handles.clear();
}

void smoothPoint(Path2DComponent& p, int index) {
    const int n = static_cast<int>(p.points.size());
    if (index < 0 || index >= n || n < 2) return;
    if (!p.hasHandles()) p.handles.assign(p.points.size(), glm::vec4(0.f));
    const std::size_t i = static_cast<std::size_t>(index);
    const bool first = index == 0 && !p.closed, last = index == n - 1 && !p.closed;
    const glm::vec2 prev = p.points[static_cast<std::size_t>(first ? index : (index - 1 + n) % n)];
    const glm::vec2 next = p.points[static_cast<std::size_t>(last ? index : (index + 1) % n)];
    // Catmull-Rom teğeti: (sonraki - önceki) / 2; Bezier kontrol noktası teğetin
    // üçte biri. Uçta önceki/sonraki noktanın kendisidir (smoothPoints'teki gibi).
    const glm::vec2 tangent = (next - prev) / 6.f;
    p.handles[i] = glm::vec4(-tangent, tangent);
}

void cornerPoint(Path2DComponent& p, int index) {
    if (index < 0 || index >= static_cast<int>(p.points.size())) return;
    if (!p.hasHandles()) p.handles.assign(p.points.size(), glm::vec4(0.f));
    p.handles[static_cast<std::size_t>(index)] = glm::vec4(0.f);
}

void ensureHandles(Path2DComponent& p) {
    if (p.hasHandles()) return;
    p.handles.assign(p.points.size(), glm::vec4(0.f));
    if (p.smooth && p.points.size() >= 3)
        for (int i = 0; i < static_cast<int>(p.points.size()); ++i) smoothPoint(p, i);
}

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
