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

// ── Düzenleme (editörün eğri aracı, C3.3) ────────────────────────────────
// Segment sayısı (açık yolda nokta - 1, kapalıda nokta sayısı).
int segmentCount(const Path2DComponent& path);
// s. segmentin t (0..1) noktası: Bezier, Catmull-Rom ya da doğru.
glm::vec2 segmentPoint(const Path2DComponent& path, int segment, float t);
// Noktaya en yakın segment ve t (en yakın uzaklık döner; segment yoksa çok büyük).
float nearestOnPath(const Path2DComponent& path, glm::vec2 p, int& segment, float& t);
// s. segmentin t noktasına nokta ekler (Bezier'de eğri aynı kalır). Yeni noktanın sırası döner.
int insertPoint(Path2DComponent& path, int segment, float t);
void removePoint(Path2DComponent& path, int index);
// Tutamaçları açar: boşsa nokta kadar yer açılır; yumuşak yolda şekil korunur
// (her nokta Catmull-Rom'un teğetini alır), düz yolda bütün noktalar köşe kalır.
void ensureHandles(Path2DComponent& path);
// Noktayı yumuşat (komşularına göre teğet) / köşe yap (tutamaçlar sıfır).
void smoothPoint(Path2DComponent& path, int index);
void cornerPoint(Path2DComponent& path, int index);

} // namespace PathMath
