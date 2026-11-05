#include "Editor/Content/SpriteSheet.h"
#include "stb/stb_image.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace SpriteSheet {
namespace {

constexpr unsigned char kVisible = 8;   // bu alfanın altı boş sayılır

// Dolu şeritler: [başlangıç, bitiş).
std::vector<std::pair<int, int>> runs(const std::vector<bool>& filled) {
    std::vector<std::pair<int, int>> out;
    for (int i = 0, n = static_cast<int>(filled.size()); i < n;) {
        if (!filled[static_cast<size_t>(i)]) { ++i; continue; }
        int j = i;
        while (j < n && filled[static_cast<size_t>(j)]) ++j;
        out.emplace_back(i, j);
        i = j;
    }
    return out;
}

// Bir eksende kare sayısı, kenar boşluğu ve aralık.
void axis(const std::vector<bool>& filled, int size, int& count, float& margin, float& spacing) {
    count = 1;
    margin = spacing = 0.f;
    const auto r = runs(filled);
    if (r.size() < 2) return;
    const int n = static_cast<int>(r.size());
    const int width = r[0].second - r[0].first, gap = r[1].first - r[0].second;
    bool uniform = true;
    for (int i = 0; i < n && uniform; ++i) {
        uniform = std::abs((r[static_cast<size_t>(i)].second - r[static_cast<size_t>(i)].first) - width) <= 1;
        if (i + 1 < n) uniform = uniform && std::abs((r[static_cast<size_t>(i + 1)].first - r[static_cast<size_t>(i)].second) - gap) <= 1;
    }
    if (uniform) {
        // Kareleri dolduran çizimler: şerit = kare, aradaki boşluk = aralık.
        count = n;
        spacing = static_cast<float>(gap);
        margin = std::max(0.f, (size - n * width - (n - 1) * gap) * 0.5f);
        return;
    }
    // Kareye sığmayan / ortalanmış çizimler: şerit merkezlerinin adımı kare boyudur.
    const float first = (r.front().first + r.front().second) * 0.5f;
    const float last = (r.back().first + r.back().second) * 0.5f;
    const float period = (last - first) / static_cast<float>(n - 1);
    const int guess = period > 0.f ? static_cast<int>(std::lround(size / period)) : n;
    count = guess >= n && std::fabs(guess * period - size) <= size * 0.1f ? guess : n;
}

} // namespace

bool load(const std::string& path, Image& out) {
    int w = 0, h = 0, n = 0;
    // Motor dokuları çevirerek yükler (global ayar); aynı ayarla yüklenip satırlar
    // burada geri çevrilir: ayarı değiştirmek eşzamanlı bir doku yüklemesini bozardı.
    stbi_set_flip_vertically_on_load_thread(true);
    unsigned char* data = stbi_load(path.c_str(), &w, &h, &n, 4);
    if (!data) return false;
    out.width = w;
    out.height = h;
    const size_t row = static_cast<size_t>(w) * 4;
    out.rgba.resize(row * static_cast<size_t>(h));
    for (int y = 0; y < h; ++y)
        std::copy_n(data + static_cast<size_t>(h - 1 - y) * row, row, out.rgba.data() + static_cast<size_t>(y) * row);
    stbi_image_free(data);
    return true;
}

glm::vec2 cellSize(const Grid& g, glm::vec2 sheet) {
    const int cols = std::max(1, g.columns), rows = std::max(1, g.rows);
    return { std::max(1.f, (sheet.x - 2.f * g.margin.x - (cols - 1) * g.spacing.x) / cols),
             std::max(1.f, (sheet.y - 2.f * g.margin.y - (rows - 1) * g.spacing.y) / rows) };
}

glm::vec4 cellRect(const Grid& g, glm::vec2 sheet, int frame) {
    const int cols = std::max(1, g.columns), rows = std::max(1, g.rows);
    const int col = frame % cols, row = (frame / cols) % rows;
    const glm::vec2 cell = cellSize(g, sheet);
    return { g.margin.x + col * (cell.x + g.spacing.x), g.margin.y + row * (cell.y + g.spacing.y), cell.x, cell.y };
}

Grid fromCellSize(glm::vec2 sheet, glm::vec2 cell, glm::vec2 margin, glm::vec2 spacing) {
    Grid g;
    g.margin = margin;
    g.spacing = spacing;
    cell = glm::max(cell, glm::vec2(1.f));
    g.columns = std::max(1, static_cast<int>((sheet.x - 2.f * margin.x + spacing.x) / (cell.x + spacing.x) + 1e-3f));
    g.rows = std::max(1, static_cast<int>((sheet.y - 2.f * margin.y + spacing.y) / (cell.y + spacing.y) + 1e-3f));
    return g;
}

bool detect(const Image& image, Grid& out) {
    if (image.width <= 0 || image.height <= 0) return false;
    std::vector<bool> cols(static_cast<size_t>(image.width), false), rows(static_cast<size_t>(image.height), false);
    bool anyEmpty = false;
    for (int y = 0; y < image.height; ++y)
        for (int x = 0; x < image.width; ++x) {
            const bool on = image.alpha(x, y) > kVisible;
            anyEmpty |= !on;
            if (on) { cols[static_cast<size_t>(x)] = true; rows[static_cast<size_t>(y)] = true; }
        }
    if (!anyEmpty) return false;   // saydamlık yok: ayraç bulunamaz
    Grid g;
    axis(cols, image.width, g.columns, g.margin.x, g.spacing.x);
    axis(rows, image.height, g.rows, g.margin.y, g.spacing.y);
    if (g.columns == 1 && g.rows == 1) return false;
    out = g;
    return true;
}

bool cellEmpty(const Image& image, const Grid& g, int frame) {
    const glm::vec4 r = cellRect(g, { static_cast<float>(image.width), static_cast<float>(image.height) }, frame);
    const int x0 = std::clamp(static_cast<int>(r.x), 0, image.width), x1 = std::clamp(static_cast<int>(r.x + r.z), 0, image.width);
    const int y0 = std::clamp(static_cast<int>(r.y), 0, image.height), y1 = std::clamp(static_cast<int>(r.y + r.w), 0, image.height);
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x)
            if (image.alpha(x, y) > kVisible) return false;
    return true;
}

std::vector<std::pair<std::string, std::vector<int>>> rowClips(const Image& image, const Grid& g) {
    std::vector<std::pair<std::string, std::vector<int>>> out;
    const int cols = std::max(1, g.columns), rows = std::max(1, g.rows);
    for (int r = 0; r < rows; ++r) {
        std::vector<int> frames;
        for (int c = 0; c < cols; ++c)
            if (!cellEmpty(image, g, r * cols + c)) frames.push_back(r * cols + c);
        if (!frames.empty()) out.emplace_back("satir" + std::to_string(r + 1), std::move(frames));
    }
    return out;
}

} // namespace SpriteSheet
