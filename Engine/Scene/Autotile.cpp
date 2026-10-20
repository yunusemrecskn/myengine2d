#include "Scene/Autotile.h"
#include "Scene/Components/TilemapComponents.h"
#include "Core/FileUtil.h"
#include "Core/VirtualFS.h"
#include "nlohmann/json.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <unordered_map>

namespace Autotile {
namespace {

// Blob bitleri: K, KD, D, GD, G, GB, B, KB.
constexpr int N = 1, NE = 2, E = 4, SE = 8, S = 16, SW = 32, W = 64, NW = 128;

std::vector<int> buildBlobMasks() {
    std::vector<int> out;
    for (int m = 0; m < 256; ++m) {
        // Köşe yalnız iki yanındaki kenar doluysa geçerlidir.
        if ((m & NE) && !((m & N) && (m & E))) continue;
        if ((m & SE) && !((m & S) && (m & E))) continue;
        if ((m & SW) && !((m & S) && (m & W))) continue;
        if ((m & NW) && !((m & N) && (m & W))) continue;
        out.push_back(m);
    }
    return out;   // 47
}

// Hücre konumundan kararlı bir sayı: çeşit seçimi yeniden boyamada değişmez.
std::uint32_t cellHash(int col, int row) {
    std::uint32_t h = static_cast<std::uint32_t>(col) * 73856093u ^ static_cast<std::uint32_t>(row) * 19349663u;
    h ^= h >> 13;
    h *= 0x5bd1e995u;
    return h ^ (h >> 15);
}

void restoreRegion(TilemapComponent& map, int col0, int row0, int col1, int row1, const Terrain& terrain) {
    for (int r = row0; r <= row1; ++r)
        for (int c = col0; c <= col1; ++c) {
            if (c < 0 || r < 0 || c >= map.width || r >= map.height) continue;
            const int gid = map.at(c, r);
            if (!terrain.contains(gid)) continue;
            const int mask = maskAt(map, c, r, terrain);
            // Elle konan dolu karo, dolu kaldıkça yerinde kalır.
            if (mask == fullMask(terrain.mode) &&
                std::find(terrain.extraFull.begin(), terrain.extraFull.end(), gid) != terrain.extraFull.end())
                continue;
            map.set(c, r, terrain.tileFor(mask, c, r));
        }
}

int anyTile(const Terrain& terrain) {
    for (const auto& [mask, gids] : terrain.tiles)
        if (!gids.empty()) return gids.front();
    return 0;
}

} // namespace

bool Terrain::contains(int gid) const {
    if (gid <= 0) return false;
    for (const auto& [mask, gids] : tiles)
        if (std::find(gids.begin(), gids.end(), gid) != gids.end()) return true;
    return std::find(extraFull.begin(), extraFull.end(), gid) != extraFull.end();
}

int Terrain::tileFor(int mask, int col, int row) const {
    auto pick = [&](int m) -> int {
        const auto it = tiles.find(m);
        if (it == tiles.end() || it->second.empty()) return 0;
        return it->second[cellHash(col, row) % it->second.size()];
    };
    if (const int gid = pick(mask)) return gid;
    if (mode == Mode::Blob)
        if (const int gid = pick(mask & (N | E | S | W))) return gid;   // köşesiz hali
    if (const int gid = pick(fullMask(mode))) return gid;
    return anyTile(*this);
}

const Terrain* Tileset::find(const std::string& name) const {
    for (const Terrain& t : terrains)
        if (t.name == name) return &t;
    return nullptr;
}

Terrain* Tileset::find(const std::string& name) {
    for (Terrain& t : terrains)
        if (t.name == name) return &t;
    return nullptr;
}

namespace {
const TileInfo& defaultTile() {
    static const TileInfo d;
    return d;
}
constexpr const char* kShapeNames[] = { "full", "none", "oneway", "halfTop", "halfBottom",
                                        "slopeRight", "slopeLeft" };
static_assert(sizeof(kShapeNames) / sizeof(kShapeNames[0]) == static_cast<size_t>(TileShape::COUNT));
} // namespace

const char* shapeName(TileShape shape) {
    const int i = static_cast<int>(shape);
    return i >= 0 && i < static_cast<int>(TileShape::COUNT) ? kShapeNames[i] : "full";
}

TileShape shapeFromName(const std::string& name) {
    for (int i = 0; i < static_cast<int>(TileShape::COUNT); ++i)
        if (name == kShapeNames[i]) return static_cast<TileShape>(i);
    return TileShape::Full;
}

const TileInfo& Tileset::info(int gid) const {
    const auto it = tiles.find(gid);
    return it == tiles.end() ? defaultTile() : it->second;
}

bool Tileset::anyAnimated() const {
    return std::any_of(tiles.begin(), tiles.end(), [](const auto& t) { return t.second.animated(); });
}

bool Tileset::anyShadowless() const {
    return std::any_of(tiles.begin(), tiles.end(), [](const auto& t) { return !t.second.shadow; });
}

int Tileset::frameAt(int gid, double seconds) const {
    const TileInfo& t = info(gid);
    if (!t.animated() || !(seconds >= 0.0)) return gid;   // NaN dahil
    const double step = std::floor(seconds * static_cast<double>(t.fps));
    const auto n = static_cast<long long>(t.frames.size());
    return t.frames[static_cast<size_t>(static_cast<long long>(std::fmod(step, 1e15)) % n)];
}

void Tileset::prune() {
    for (auto it = tiles.begin(); it != tiles.end();)
        it = it->second.isDefault() ? tiles.erase(it) : std::next(it);
}

const std::vector<int>& masks(Mode mode) {
    static const std::vector<int> sides = [] {
        std::vector<int> out;
        for (int m = 0; m < 16; ++m) out.push_back(m);
        return out;
    }();
    static const std::vector<int> blob = buildBlobMasks();
    return mode == Mode::Sides ? sides : blob;
}

int fullMask(Mode mode) { return mode == Mode::Sides ? 15 : 255; }

const char* modeName(Mode mode) { return mode == Mode::Sides ? "sides" : "blob"; }

Terrain sidesSequential(const std::string& name, int firstGid) {
    Terrain t;
    t.name = name;
    t.mode = Mode::Sides;
    for (int m = 0; m < 16; ++m) t.tiles[m] = { firstGid + m };
    return t;
}

int maskAt(const TilemapComponent& map, int col, int row, const Terrain& terrain) {
    auto is = [&](int c, int r) {
        if (c < 0 || r < 0 || c >= map.width || r >= map.height) return terrain.outsideIsTerrain;
        return terrain.contains(map.at(c, r));
    };
    // Satır 0 en üsttedir: kuzey r-1.
    const bool n = is(col, row - 1), e = is(col + 1, row), s = is(col, row + 1), w = is(col - 1, row);
    if (terrain.mode == Mode::Sides) return (n ? 1 : 0) | (e ? 2 : 0) | (s ? 4 : 0) | (w ? 8 : 0);
    int m = (n ? N : 0) | (e ? E : 0) | (s ? S : 0) | (w ? W : 0);
    if (n && e && is(col + 1, row - 1)) m |= NE;
    if (s && e && is(col + 1, row + 1)) m |= SE;
    if (s && w && is(col - 1, row + 1)) m |= SW;
    if (n && w && is(col - 1, row - 1)) m |= NW;
    return m;
}

void paintRect(TilemapComponent& map, int col0, int row0, int col1, int row1, const Terrain& terrain) {
    const int placeholder = anyTile(terrain);
    if (!placeholder) return;
    if (col0 > col1) std::swap(col0, col1);
    if (row0 > row1) std::swap(row0, row1);
    map.ensureSize();
    // Önce bölge terrain olur (geçici karo), sonra bölge ve çevresi yeniden seçilir.
    for (int r = row0; r <= row1; ++r)
        for (int c = col0; c <= col1; ++c)
            if (!terrain.contains(map.at(c, r))) map.set(c, r, placeholder);
    restoreRegion(map, col0 - 1, row0 - 1, col1 + 1, row1 + 1, terrain);
}

void eraseRect(TilemapComponent& map, int col0, int row0, int col1, int row1, const Terrain& terrain) {
    if (col0 > col1) std::swap(col0, col1);
    if (row0 > row1) std::swap(row0, row1);
    map.ensureSize();
    for (int r = row0; r <= row1; ++r)
        for (int c = col0; c <= col1; ++c) map.set(c, r, 0);
    restoreRegion(map, col0 - 1, row0 - 1, col1 + 1, row1 + 1, terrain);
}

void paint(TilemapComponent& map, int col, int row, const Terrain& terrain) {
    paintRect(map, col, row, col, row, terrain);
}

void erase(TilemapComponent& map, int col, int row, const Terrain& terrain) {
    eraseRect(map, col, row, col, row, terrain);
}

void refresh(TilemapComponent& map, const Terrain& terrain) {
    map.ensureSize();
    restoreRegion(map, 0, 0, map.width - 1, map.height - 1, terrain);
}

// ── Araç bölgeleri ───────────────────────────────────────────────────────────
std::vector<Cell> lineCells(int col0, int row0, int col1, int row1) {
    // Bresenham: her adımda en az bir eksende bir hücre.
    std::vector<Cell> out;
    const int dc = std::abs(col1 - col0), dr = -std::abs(row1 - row0);
    const int sc = col0 < col1 ? 1 : -1, sr = row0 < row1 ? 1 : -1;
    int err = dc + dr;
    for (int c = col0, r = row0;;) {
        out.push_back({ c, r });
        if (c == col1 && r == row1) break;
        const int e2 = 2 * err;
        if (e2 >= dr) { err += dr; c += sc; }
        if (e2 <= dc) { err += dc; r += sr; }
    }
    return out;
}

std::vector<Cell> floodRegion(const TilemapComponent& map, int col, int row, const Terrain* terrain) {
    std::vector<Cell> out;
    if (col < 0 || row < 0 || col >= map.width || row >= map.height) return out;
    const int seed = map.at(col, row);
    const bool inTerrain = terrain && terrain->contains(seed);
    auto same = [&](int gid) { return inTerrain ? terrain->contains(gid) : gid == seed; };

    std::vector<char> seen(static_cast<std::size_t>(map.width) * static_cast<std::size_t>(map.height), 0);
    auto visit = [&](int c, int r, std::vector<Cell>& stack) {
        if (c < 0 || r < 0 || c >= map.width || r >= map.height) return;
        char& s = seen[static_cast<std::size_t>(r) * static_cast<std::size_t>(map.width) + static_cast<std::size_t>(c)];
        if (s || !same(map.at(c, r))) return;
        s = 1;
        stack.push_back({ c, r });
    };
    std::vector<Cell> stack;
    visit(col, row, stack);
    while (!stack.empty()) {
        const Cell cell = stack.back();
        stack.pop_back();
        out.push_back(cell);
        visit(cell.col, cell.row - 1, stack);
        visit(cell.col + 1, cell.row, stack);
        visit(cell.col, cell.row + 1, stack);
        visit(cell.col - 1, cell.row, stack);
    }
    return out;
}

namespace {
// Hücrelerin kapsadığı dikdörtgen, bir hücre payla (yeniden seçilecek çevre).
void restoreAround(TilemapComponent& map, const std::vector<Cell>& cells, const Terrain& terrain) {
    int col0 = cells.front().col, row0 = cells.front().row, col1 = col0, row1 = row0;
    for (const Cell& c : cells) {
        col0 = std::min(col0, c.col); col1 = std::max(col1, c.col);
        row0 = std::min(row0, c.row); row1 = std::max(row1, c.row);
    }
    restoreRegion(map, col0 - 1, row0 - 1, col1 + 1, row1 + 1, terrain);
}
} // namespace

void paintCells(TilemapComponent& map, const std::vector<Cell>& cells, const Terrain& terrain) {
    const int placeholder = anyTile(terrain);
    if (!placeholder || cells.empty()) return;
    map.ensureSize();
    for (const Cell& c : cells)
        if (!terrain.contains(map.at(c.col, c.row))) map.set(c.col, c.row, placeholder);
    restoreAround(map, cells, terrain);
}

void eraseCells(TilemapComponent& map, const std::vector<Cell>& cells, const Terrain& terrain) {
    if (cells.empty()) return;
    map.ensureSize();
    for (const Cell& c : cells) map.set(c.col, c.row, 0);
    restoreAround(map, cells, terrain);
}

// ── Dosya ────────────────────────────────────────────────────────────────────
std::string sidecarPath(const std::string& tilesetImage) {
    if (tilesetImage.empty()) return {};
    std::filesystem::path p = std::filesystem::u8path(tilesetImage);
    p.replace_extension(".tileset.json");
    return p.generic_u8string();
}

bool load(const std::string& tilesetImage, Tileset& out, std::string* error) {
    out = {};
    const std::string path = sidecarPath(tilesetImage);
    std::string text;
    if (path.empty() || !VirtualFS::readFile(path, text)) return false;
    try {
        const nlohmann::json doc = nlohmann::json::parse(text);
        const nlohmann::json terrains = doc.value("terrains", nlohmann::json::array());
        for (const nlohmann::json& jt : terrains) {
            Terrain t;
            t.name = jt.value("name", std::string("Terrain"));
            t.mode = jt.value("mode", std::string("sides")) == "blob" ? Mode::Blob : Mode::Sides;
            t.outsideIsTerrain = jt.value("outsideIsTerrain", true);
            const std::vector<int>& valid = masks(t.mode);
            // Yerel kopya: geçici nesnenin items()'ı üzerinde dönmek tanımsızdır.
            const nlohmann::json tiles = jt.value("tiles", nlohmann::json::object());
            for (const auto& [key, value] : tiles.items()) {
                const int mask = std::stoi(key);
                if (std::find(valid.begin(), valid.end(), mask) == valid.end()) continue;
                std::vector<int> gids;
                for (const nlohmann::json& g : value)
                    if (g.is_number_integer() && g.get<int>() > 0) gids.push_back(g.get<int>());
                if (!gids.empty()) t.tiles[mask] = std::move(gids);
            }
            for (const nlohmann::json& g : jt.value("extraFull", nlohmann::json::array()))
                if (g.is_number_integer() && g.get<int>() > 0) t.extraFull.push_back(g.get<int>());
            out.terrains.push_back(std::move(t));
        }
        const nlohmann::json tiles = doc.value("tiles", nlohmann::json::object());
        for (const auto& [key, jt] : tiles.items()) {
            const int gid = std::atoi(key.c_str());
            if (gid <= 0 || !jt.is_object()) continue;
            TileInfo info;
            info.shape = shapeFromName(jt.value("shape", std::string("full")));
            info.shadow = jt.value("shadow", true);
            for (const nlohmann::json& g : jt.value("frames", nlohmann::json::array()))
                if (g.is_number_integer() && g.get<int>() > 0) info.frames.push_back(g.get<int>());
            info.fps = jt.value("fps", 8.f);
            if (!std::isfinite(info.fps) || info.fps < 0.f) info.fps = 8.f;
            const nlohmann::json props = jt.value("props", nlohmann::json::object());
            for (const auto& [name, value] : props.items()) {
                if (value.is_string()) info.props[name] = value.get<std::string>();
                else if (value.is_primitive() && !value.is_null()) info.props[name] = value.dump();
            }
            if (!info.isDefault()) out.tiles[gid] = std::move(info);
        }
        return true;
    } catch (const std::exception& ex) {
        if (error) *error = path + ": " + ex.what();
        out = {};
        return false;
    }
}

namespace {
std::mutex& cacheMutex() {
    static std::mutex m;
    return m;
}
std::unordered_map<std::string, Tileset>& cache() {
    static std::unordered_map<std::string, Tileset> c;
    return c;
}
} // namespace

bool save(const std::string& tilesetImage, const Tileset& tileset, std::string* error) {
    const std::string path = sidecarPath(tilesetImage);
    if (path.empty()) {
        if (error) *error = "Karo görseli seçilmemiş";
        return false;
    }
    nlohmann::json terrains = nlohmann::json::array();
    for (const Terrain& t : tileset.terrains) {
        nlohmann::json tiles = nlohmann::json::object();
        for (const auto& [mask, gids] : t.tiles) tiles[std::to_string(mask)] = gids;
        nlohmann::json jt = { {"name", t.name}, {"mode", modeName(t.mode)}, {"tiles", tiles} };
        if (!t.outsideIsTerrain) jt["outsideIsTerrain"] = false;
        if (!t.extraFull.empty()) jt["extraFull"] = t.extraFull;
        terrains.push_back(std::move(jt));
    }
    nlohmann::json doc = { {"format", 1}, {"terrains", terrains} };
    nlohmann::json tiles = nlohmann::json::object();
    for (const auto& [gid, info] : tileset.tiles) {
        if (gid <= 0 || info.isDefault()) continue;
        nlohmann::json jt = nlohmann::json::object();
        if (info.shape != TileShape::Full) jt["shape"] = shapeName(info.shape);
        if (!info.shadow) jt["shadow"] = false;
        if (info.animated()) {
            jt["frames"] = info.frames;
            jt["fps"] = info.fps;
        }
        if (!info.props.empty()) jt["props"] = info.props;
        tiles[std::to_string(gid)] = std::move(jt);
    }
    if (!tiles.empty()) doc["tiles"] = std::move(tiles);
    if (!FileUtil::writeFileAtomically(std::filesystem::u8path(path), doc.dump(2) + "\n")) {
        if (error) *error = path + " yazılamadı";
        return false;
    }
    std::lock_guard<std::mutex> lock(cacheMutex());
    cache()[tilesetImage] = tileset;
    return true;
}

const Tileset& tilesetFor(const std::string& tilesetImage) {
    std::lock_guard<std::mutex> lock(cacheMutex());
    auto it = cache().find(tilesetImage);
    if (it == cache().end()) {
        Tileset loaded;
        load(tilesetImage, loaded);
        it = cache().emplace(tilesetImage, std::move(loaded)).first;
    }
    return it->second;
}

const TileInfo& tileInfo(const TilemapComponent& map, int col, int row) {
    const int gid = map.at(col, row);
    if (gid <= 0) return defaultTile();
    return tilesetFor(map.tilesetPath).info(gid);
}

std::string tileProperty(const TilemapComponent& map, int col, int row, const std::string& key,
                         const std::string& fallback) {
    const TileInfo& info = tileInfo(map, col, row);
    const auto it = info.props.find(key);
    return it == info.props.end() ? fallback : it->second;
}

float tileNumber(const TilemapComponent& map, int col, int row, const std::string& key, float fallback) {
    const std::string text = tileProperty(map, col, row, key);
    if (text.empty()) return fallback;
    char* end = nullptr;
    const float value = std::strtof(text.c_str(), &end);
    return end != text.c_str() && std::isfinite(value) ? value : fallback;
}

} // namespace Autotile
