#pragma once
#include "RHI/RHITypes.h"
#include "Core/Geometry.h"
#include <glm/glm.hpp>
#include <cstdint>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  Geometry2D — çokgen ve kalın çizgi için üçgen üretimi (GPU'suz, test edilebilir)
//
//  Bileşen bilmez: nokta listesi ve stil alır (Polygon2D/Line2D bileşenlerinin
//  style() yardımcısı verir). Çıktı yerel uzaydadır (z = 0); çağıran dünya
//  dönüşümünü uygular.
// ══════════════════════════════════════════════════════════════════════════════
namespace Geometry2D {

using Geometry::triangulate;   // Core/Geometry (fizik de kullanır)

enum class LineJoint : std::uint8_t { Sharp = 0, Bevel, Round };
enum class LineCap   : std::uint8_t { None = 0, Box, Round };
enum class LineTextureMode : std::uint8_t { Stretch = 0, Tile };

// Çokgenin rengi ve doku yerleşimi (doku pikseli, derece).
struct PolygonStyle {
    glm::vec4 color = { 1.f, 1.f, 1.f, 1.f };
    glm::vec2 textureOffset = { 0.f, 0.f };
    glm::vec2 textureScale = { 1.f, 1.f };
    float     textureRotation = 0.f;
};

struct LineStyle {
    float     width = 8.f;
    glm::vec4 color = { 1.f, 1.f, 1.f, 1.f };
    bool      gradient = false;                 // başlangıç → bitiş rengi
    glm::vec4 endColor = { 1.f, 1.f, 1.f, 1.f };
    LineJoint joint = LineJoint::Sharp;
    LineCap   beginCap = LineCap::None;
    LineCap   endCap = LineCap::None;
    bool      closed = false;
    float     sharpLimit = 2.f;                 // sivri köşe en fazla genişlik × bu kadar uzar
    LineTextureMode textureMode = LineTextureMode::Stretch;
};

// Çokgenin köşeleri ve indeksleri (textureSize piksel, doku yoksa 1×1).
bool buildPolygon(const std::vector<glm::vec2>& points, const PolygonStyle& style,
                  const glm::vec2& textureSize,
                  std::vector<MeshVertex>& vertices, std::vector<std::uint32_t>& indices);

// Kalın çizgi: parçalar, birleşimler (sivri/kesik/yuvarlak), uçlar
// (yok/kare/yuvarlak), renk geçişi ve doku (germe/döşeme).
void buildLine(const std::vector<glm::vec2>& points, const LineStyle& style,
               const glm::vec2& textureSize,
               std::vector<MeshVertex>& vertices, std::vector<std::uint32_t>& indices);

}  // namespace Geometry2D
