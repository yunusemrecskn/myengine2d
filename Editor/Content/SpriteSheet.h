#pragma once
#include <glm/glm.hpp>
#include <string>
#include <utility>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  SpriteSheet — sprite sayfası dilimleme (C3.4; ImGui'siz, test edilir)
//
//  Izgara SpriteAnimation'ınkiyle aynıdır: sütun × satır, kenar boşluğu ve
//  kareler arası aralık (piksel). Kare boyu görselden türetilir:
//      kare = (görsel - 2·boşluk - (n-1)·aralık) / n
//  detect saydam şeritlerden ızgarayı tahmin eder; rowClips her satırın dolu
//  karelerinden birer klip önerir ("satir1", "satir2"...).
// ══════════════════════════════════════════════════════════════════════════════
namespace SpriteSheet {

struct Image {
    int width = 0, height = 0;
    std::vector<unsigned char> rgba;   // satır 0 = görselin üstü
    unsigned char alpha(int x, int y) const {
        return rgba[(static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 4 + 3];
    }
};

struct Grid {
    int columns = 1, rows = 1;
    glm::vec2 margin{ 0.f, 0.f };
    glm::vec2 spacing{ 0.f, 0.f };
};

bool load(const std::string& path, Image& out);

// Kare piksel boyu ve karenin dikdörtgeni (x, y, w, h; üstten).
glm::vec2  cellSize(const Grid& grid, glm::vec2 sheet);
glm::vec4  cellRect(const Grid& grid, glm::vec2 sheet, int frame);
// Kare boyundan ızgara (sığan kadar kare).
Grid fromCellSize(glm::vec2 sheet, glm::vec2 cell, glm::vec2 margin = {}, glm::vec2 spacing = {});

// Saydam ayraç şeritlerinden ızgara tahmini. Görsel saydamlık içermiyorsa false.
bool detect(const Image& image, Grid& out);
// Karede görünür piksel yok mu (alfa ≤ 8)?
bool cellEmpty(const Image& image, const Grid& grid, int frame);
// Her satırın dolu kareleri (boş satır atlanır).
std::vector<std::pair<std::string, std::vector<int>>> rowClips(const Image& image, const Grid& grid);

} // namespace SpriteSheet
