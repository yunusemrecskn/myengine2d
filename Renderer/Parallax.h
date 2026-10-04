#pragma once
#include <glm/glm.hpp>
#include <vector>

struct ParallaxComponent;

// ══════════════════════════════════════════════════════════════════════════════
//  Parallax — çizimde uygulanan konum kaydırması ve tekrar kopyaları
//
//  kayma = kamera merkezi · (1 − scrollScale) + autoOffset
//  repeatSize > 0 olan eksende kopyalar, görüş dikdörtgenini (extent payıyla)
//  kaplayacak k·repeatSize aralıklarına yerleştirilir (en çok kMaxCopies).
// ══════════════════════════════════════════════════════════════════════════════
namespace Parallax {

constexpr int kMaxCopies = 64;

// basePosition: nesnenin kaydırmasız dünya konumu; view = { minX, minY, maxX,
// maxY }; extent: nesnenin yarı boyutu (kopyaların kenardan taşması için pay).
// out: her kopya için eklenecek konum farkı (en az bir eleman).
void offsets(const ParallaxComponent& p, const glm::vec2& basePosition,
             const glm::vec2& cameraCenter, const glm::vec4& view, const glm::vec2& extent,
             std::vector<glm::vec2>& out);

}  // namespace Parallax
