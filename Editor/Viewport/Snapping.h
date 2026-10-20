#pragma once
#include <glm/glm.hpp>
#include <string>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  Snapping — sahne görünümünde hizalama (C2.7; ImGui'siz, test edilir)
//
//  Sürüklenen seçimin kutusu diğer nesnelerin kenarlarına ve merkezlerine,
//  kılavuz çizgilerine eşik içinde oturur (Godot'nun akıllı kenetlemesi gibi);
//  eksen başına en yakın hiza seçilir ve çizilecek çizgi döner. Cetvelin
//  çentik adımı da buradadır.
// ══════════════════════════════════════════════════════════════════════════════
namespace Snapping {

struct Box {
    glm::vec2 min{ 0.f }, max{ 0.f };   // eksen hizalı, dünya birimi
};
struct Line {
    bool  vertical = true;   // dikey: x = at; yatay: y = at
    float at = 0.f;
};
struct Result {
    glm::vec2 offset{ 0.f };     // taşınan kutuya eklenecek kayma
    std::vector<Line> lines;     // oturulan hizalar (çizilir)
};

Box unite(const Box& a, const Box& b);
// Merkez, boyut ve dönüşle verilen dikdörtgenin eksen hizalı sınırı.
Box bounds(glm::vec2 center, glm::vec2 size, float rotationDeg);
// moving kutusunun sol/orta/sağ ve alt/orta/üst çizgilerini hedeflerin aynı
// çizgilerine ve kılavuzlara threshold (dünya birimi) içinde oturtur.
Result align(const Box& moving, const std::vector<Box>& targets, const std::vector<Line>& guides, float threshold);

// Cetvel çentiği: 1, 2, 5 × 10^n dünya birimi; ekranda en az minPixels aralık.
float rulerStep(float zoom, float minPixels);
// Çentik yazısı: "-128", "0", "2.5", "1.5k".
std::string rulerLabel(float value, float step);

} // namespace Snapping
