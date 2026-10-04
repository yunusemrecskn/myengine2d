#pragma once
#include "Renderer/RHI/RHITypes.h"
#include <glm/glm.hpp>
#include <cstdint>
#include <vector>

struct Line2DComponent;
struct Polygon2DComponent;

// ══════════════════════════════════════════════════════════════════════════════
//  Geometry2D — Polygon2D ve Line2D için üçgen üretimi (GPU'suz, test edilebilir)
//
//  Çıktı yerel uzaydadır (z = 0); çağıran dünya dönüşümünü uygular.
// ══════════════════════════════════════════════════════════════════════════════
namespace Geometry2D {

// Basit (kendini kesmeyen) çokgeni kulak kırpma ile üçgenler. Saat yönü ya
// da tersi fark etmez. Üçgen sayısı = nokta − 2. Dejenere çokgende false.
bool triangulate(const std::vector<glm::vec2>& polygon, std::vector<std::uint32_t>& indices);

// Çokgenin köşeleri ve indeksleri (UV: Polygon2DComponent'in doku ayarlarıyla;
// textureSize piksel, doku yoksa 1×1).
bool buildPolygon(const Polygon2DComponent& polygon, const glm::vec2& textureSize,
                  std::vector<MeshVertex>& vertices, std::vector<std::uint32_t>& indices);

// Kalın çizgi: parçalar, birleşimler (sivri/kesik/yuvarlak), uçlar
// (yok/kare/yuvarlak), renk geçişi ve doku (germe/döşeme).
void buildLine(const Line2DComponent& line, const glm::vec2& textureSize,
               std::vector<MeshVertex>& vertices, std::vector<std::uint32_t>& indices);

}  // namespace Geometry2D
