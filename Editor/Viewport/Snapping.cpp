#include "Editor/Viewport/Snapping.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace Snapping {

Box unite(const Box& a, const Box& b) { return { glm::min(a.min, b.min), glm::max(a.max, b.max) }; }

Box bounds(glm::vec2 center, glm::vec2 size, float rotationDeg) {
    const float r = glm::radians(rotationDeg);
    const float c = std::abs(std::cos(r)), s = std::abs(std::sin(r));
    const glm::vec2 half = glm::abs(size) * 0.5f;
    const glm::vec2 extent(half.x * c + half.y * s, half.x * s + half.y * c);
    return { center - extent, center + extent };
}

Result align(const Box& moving, const std::vector<Box>& targets, const std::vector<Line>& guides, float threshold) {
    Result result;
    for (int axis = 0; axis < 2; ++axis) {
        const float mine[3] = { moving.min[axis], (moving.min[axis] + moving.max[axis]) * 0.5f, moving.max[axis] };
        float best = threshold;
        float bestShift = 0.f, bestAt = 0.f;
        bool found = false;
        const auto consider = [&](float at) {
            for (const float m : mine) {
                const float distance = std::abs(at - m);
                // Eşitlikte önceki kalır: aynı noktada iki hedef çizgiyi titretmez.
                if (distance < best || (!found && distance <= threshold)) {
                    best = distance;
                    bestShift = at - m;
                    bestAt = at;
                    found = true;
                }
            }
        };
        for (const Box& t : targets) {
            consider(t.min[axis]);
            consider((t.min[axis] + t.max[axis]) * 0.5f);
            consider(t.max[axis]);
        }
        for (const Line& g : guides)
            if (g.vertical == (axis == 0)) consider(g.at);
        if (found) {
            result.offset[axis] = bestShift;
            result.lines.push_back({ axis == 0, bestAt });
        }
    }
    return result;
}

float rulerStep(float zoom, float minPixels) {
    if (zoom <= 0.f) return 100.f;
    const float raw = minPixels / zoom;
    const float magnitude = std::pow(10.f, std::floor(std::log10(raw)));
    for (const float m : { 1.f, 2.f, 5.f, 10.f })
        if (m * magnitude >= raw) return m * magnitude;
    return 10.f * magnitude;
}

std::string rulerLabel(float value, float step) {
    char buffer[32];
    if (std::abs(value) < step * 0.01f) value = 0.f;
    if (std::abs(value) >= 10000.f) std::snprintf(buffer, sizeof(buffer), "%gk", std::round(value / 100.f) / 10.f);
    else if (step >= 1.f) std::snprintf(buffer, sizeof(buffer), "%.0f", value);
    else std::snprintf(buffer, sizeof(buffer), "%g", std::round(value / step) * step);
    return buffer;
}

} // namespace Snapping
