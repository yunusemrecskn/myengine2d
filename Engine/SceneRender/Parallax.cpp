#include "SceneRender/Parallax.h"
#include "Scene/Components/Components.h"
#include <cmath>

namespace Parallax {

void offsets(const ParallaxComponent& p, const glm::vec2& basePosition,
             const glm::vec2& cameraCenter, const glm::vec4& view, const glm::vec2& extent,
             std::vector<glm::vec2>& out) {
    out.clear();
    // Kendi konumuna göre: kamera nesnenin üstündeyken kayma sıfır.
    const glm::vec2 anchor = p.relative ? basePosition : glm::vec2(0.f);
    const glm::vec2 shift = (cameraCenter - anchor) * (glm::vec2(1.f) - p.scrollScale) + p.autoOffset;
    const glm::vec2 pos = basePosition + shift;
    const bool finiteView = std::isfinite(view.x) && std::isfinite(view.z) &&
                            std::abs(view.x) < 1e30f && std::abs(view.z) < 1e30f;
    // Eksen başına kopya aralığı: [kMin, kMax] (tekrar yoksa yalnız 0).
    auto range = [&](float repeat, float lo, float hi, float p0, float ext, int& kMin, int& kMax) {
        kMin = kMax = 0;
        if (repeat <= 0.f || !finiteView) return;
        kMin = static_cast<int>(std::floor((lo - ext - p0) / repeat));
        kMax = static_cast<int>(std::ceil((hi + ext - p0) / repeat));
    };
    int xMin, xMax, yMin, yMax;
    range(p.repeatSize.x, view.x, view.z, pos.x, extent.x, xMin, xMax);
    range(p.repeatSize.y, view.y, view.w, pos.y, extent.y, yMin, yMax);
    for (int ky = yMin; ky <= yMax; ++ky) {
        for (int kx = xMin; kx <= xMax; ++kx) {
            if (static_cast<int>(out.size()) >= kMaxCopies) return;
            out.push_back(shift + glm::vec2(kx * p.repeatSize.x, ky * p.repeatSize.y));
        }
    }
}

}  // namespace Parallax
