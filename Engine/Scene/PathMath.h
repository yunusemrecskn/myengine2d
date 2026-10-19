#pragma once
#include <glm/glm.hpp>
#include <vector>

struct Path2DComponent;

// ══════════════════════════════════════════════════════════════════════════════
//  PathMath — yolun düzleştirilmesi ve örneklenmesi (C1.10c; aygıt gerekmez)
//
//  bake: noktaları kısa doğrulara böler (yumuşak yolda segment başına 16
//  parça, Catmull-Rom) ve her noktaya kadarki uzunluğu yazar. Noktalar,
//  kapalılık ya da yumuşaklık değişmedikçe yeniden hesaplanmaz.
// ══════════════════════════════════════════════════════════════════════════════
namespace PathMath {

// Gerekirse yeniden düzleştirir (değişiklik özetiyle). Yolun uzunluğu döner.
float bake(Path2DComponent& path);
float length(const Path2DComponent& path);   // bake edilmiş yolun uzunluğu

// distance (0..uzunluk) noktasındaki yer ve birim teğet (yerel uzay).
void sample(const Path2DComponent& path, float distance, glm::vec2& point, glm::vec2& tangent);

// Saf yardımcılar (testler): Catmull-Rom ile yumuşatılmış nokta dizisi.
std::vector<glm::vec2> smoothPoints(const std::vector<glm::vec2>& points, bool closed, int subdivisions = 16);

} // namespace PathMath
