#pragma once
#include <glm/glm.hpp>
#include <cstdint>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  Geometry — çizime ve fiziğe ortak saf geometri (GPU'suz, test edilebilir)
// ══════════════════════════════════════════════════════════════════════════════
namespace Geometry {

// Basit (kendini kesmeyen) çokgeni kulak kırpma ile üçgenler. Saat yönü ya
// da tersi fark etmez. Üçgen sayısı = nokta − 2. Dejenere çokgende false.
// Çizim (Polygon2D) ve fizik (çokgen çarpıştırıcı ayrıştırması) kullanır.
bool triangulate(const std::vector<glm::vec2>& polygon, std::vector<std::uint32_t>& indices);

}  // namespace Geometry
