#include "Systems/Navigation.h"
#include "Scene/Components/Components.h"
#include "Physics/CharacterBody.h"
#include "Physics/PhysicsHelpers.h"
#include "Physics/PhysicsWorld.h"
#include "Scene/Autotile.h"
#include "Scene/Hierarchy.h"
#include "Scene/Scene.h"
#include "Core/Log.h"
#include "Core/JobSystem.h"
#include <box2d/box2d.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <functional>
#include <queue>
#include <utility>

namespace {
// Sahnenin yol bulma servisi (Scene::navigation; dosyanın sonunda).
struct NavigationState : SceneService {
    std::unique_ptr<Navigation::Grid> grid;
    std::uint64_t version = 0;   // kurulduğu andaki statik geometri sürümü
    double        builtAt = 0.0; // kurulduğu andaki sahne saati
    std::uint64_t serial = 0;    // her yeniden kurulumda artar: engeller yeniden işlenir
};
}

namespace Navigation {

// ════════════════════════════════════════════════════════════════════════════
//  Grid
// ════════════════════════════════════════════════════════════════════════════
Grid::Grid(const glm::vec2& origin, float cellSize, int width, int height)
    : m_origin(origin), m_cell(std::max(1.f, cellSize)),
      m_width(std::max(0, width)), m_height(std::max(0, height)),
      m_blocked(static_cast<size_t>(m_width) * static_cast<size_t>(m_height), 0),
      m_dynamic(static_cast<size_t>(m_width) * static_cast<size_t>(m_height), 0),
      m_cost(static_cast<size_t>(m_width) * static_cast<size_t>(m_height), 1.f) {}

bool Grid::walkable(const glm::ivec2& c) const {
    if (!inside(c)) return false;
    const size_t i = static_cast<size_t>(index(c));
    return m_blocked[i] == 0 && m_dynamic[i] == 0;
}

void Grid::addDynamicBlock(const glm::ivec2& c, int delta) {
    if (!inside(c)) return;
    std::uint16_t& n = m_dynamic[static_cast<size_t>(index(c))];
    n = static_cast<std::uint16_t>(std::clamp(static_cast<int>(n) + delta, 0, 65535));
}

bool Grid::dynamicallyBlocked(const glm::ivec2& c) const {
    return inside(c) && m_dynamic[static_cast<size_t>(index(c))] != 0;
}

void Grid::setWalkable(const glm::ivec2& c, bool value) {
    if (inside(c)) m_blocked[static_cast<size_t>(index(c))] = value ? 0 : 1;
}

void Grid::setCost(const glm::ivec2& c, float value) {
    // Sezgisel tahmin adım başına en az 1 varsayar: 1'in altı A*'ı bozar.
    if (inside(c)) m_cost[static_cast<size_t>(index(c))] = std::max(1.f, value);
}

float Grid::cost(const glm::ivec2& c) const {
    return inside(c) ? m_cost[static_cast<size_t>(index(c))] : 1.f;
}

namespace {
// Hücre koordinatı: dev ya da NaN değer int'e taşmasın (tanımsız davranış);
// ızgaranın çok dışında bir hücre olur.
int toCell(float v) {
    constexpr float kLimit = 1.0e9f;
    if (!(v > -kLimit)) return -1000000000;   // NaN da buraya
    if (v > kLimit) return 1000000000;
    return static_cast<int>(std::floor(v));
}
} // namespace

glm::ivec2 Grid::cellAt(const glm::vec2& world) const {
    const glm::vec2 p = (world - m_origin) / m_cell;
    return { toCell(p.x), toCell(p.y) };
}

glm::vec2 Grid::cellCenter(const glm::ivec2& c) const {
    return m_origin + (glm::vec2(c) + 0.5f) * m_cell;
}

glm::ivec2 Grid::nearestWalkable(const glm::ivec2& start, int maxRadius) const {
    if (empty()) return { -1, -1 };
    const glm::ivec2 c{ std::clamp(start.x, 0, m_width - 1), std::clamp(start.y, 0, m_height - 1) };
    if (walkable(c)) return c;
    // Halka halka: aynı halkadaki geçilebilir hücrelerden en yakını.
    for (int r = 1; r <= maxRadius; ++r) {
        glm::ivec2 best{ -1, -1 };
        int bestDistance = INT32_MAX;
        for (int dy = -r; dy <= r; ++dy) {
            for (int dx = -r; dx <= r; ++dx) {
                if (std::max(std::abs(dx), std::abs(dy)) != r) continue;
                const glm::ivec2 n = c + glm::ivec2(dx, dy);
                if (!walkable(n)) continue;
                const int d = dx * dx + dy * dy;
                if (d < bestDistance) { bestDistance = d; best = n; }
            }
        }
        if (best.x >= 0) return best;
    }
    return { -1, -1 };
}

namespace {
// A*'ın çalışma tamponu: iş parçacığı başına bir tane, aramalar arasında
// yeniden kullanılır. Hücrenin g/ebeveyn değeri yalnız damgası bu aramanın
// nesliyse geçerlidir: arama ızgaranın tamamını sıfırlamaz, yalnız gezdiği
// hücreler kadar sürer (eskiden her arama ızgara boyu dizi ayırıp dolduruyordu;
// 256×256 harita ≈ 600 KB). Yol arayan ajanlar paralel çalışabilir.
struct SearchScratch {
    std::vector<float>         g;
    std::vector<int>           parent;
    std::vector<std::uint32_t> seen, closed;   // damga = arama nesli
    std::vector<std::pair<float, int>> open;   // ikili yığın (en küçük f üstte)
    std::uint32_t              generation = 0;

    std::uint32_t begin(std::size_t cells) {
        if (seen.size() < cells) {
            g.resize(cells);
            parent.resize(cells);
            seen.assign(cells, 0u);
            closed.assign(cells, 0u);
        }
        if (++generation == 0) {   // 2^32 aramada bir: damgalar sıfırlanır
            std::fill(seen.begin(), seen.end(), 0u);
            std::fill(closed.begin(), closed.end(), 0u);
            generation = 1;
        }
        open.clear();
        return generation;
    }
};
thread_local SearchScratch t_search;
} // namespace

std::vector<glm::ivec2> Grid::findCellPath(const glm::ivec2& from, const glm::ivec2& to) const {
    if (!walkable(from) || !walkable(to)) return {};
    if (from == to) return { from };
    const size_t n = static_cast<size_t>(m_width) * static_cast<size_t>(m_height);
    SearchScratch& s = t_search;
    const std::uint32_t gen = s.begin(n);
    auto heuristic = [this, &to](const glm::ivec2& c) {
        const float dx = static_cast<float>(std::abs(c.x - to.x));
        const float dy = static_cast<float>(std::abs(c.y - to.y));
        return diagonal ? (dx + dy) + (1.41421356f - 2.f) * std::min(dx, dy) : dx + dy;
    };
    auto gOf = [&](int i) { return s.seen[static_cast<size_t>(i)] == gen ? s.g[static_cast<size_t>(i)] : FLT_MAX; };
    const auto byCost = std::greater<std::pair<float, int>>();
    auto push = [&](float f, int i) {
        s.open.emplace_back(f, i);
        std::push_heap(s.open.begin(), s.open.end(), byCost);
    };
    const int start = index(from), goal = index(to);
    s.seen[static_cast<size_t>(start)] = gen;
    s.g[static_cast<size_t>(start)] = 0.f;
    s.parent[static_cast<size_t>(start)] = -1;
    push(heuristic(from), start);
    static const glm::ivec2 kSteps[8] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 },
                                          { 1, 1 }, { 1, -1 }, { -1, 1 }, { -1, -1 } };
    const int stepCount = diagonal ? 8 : 4;
    bool reached = false;
    while (!s.open.empty()) {
        std::pop_heap(s.open.begin(), s.open.end(), byCost);
        const int current = s.open.back().second;
        s.open.pop_back();
        if (s.closed[static_cast<size_t>(current)] == gen) continue;
        s.closed[static_cast<size_t>(current)] = gen;
        if (current == goal) { reached = true; break; }
        const glm::ivec2 c{ current % m_width, current / m_width };
        const float gCurrent = s.g[static_cast<size_t>(current)];
        for (int k = 0; k < stepCount; ++k) {
            const glm::ivec2 next = c + kSteps[k];
            if (!walkable(next)) continue;
            const bool diagonalStep = k >= 4;
            // Köşe kesme yok: çapraz adımın iki dik komşusu da açık olmalı.
            if (diagonalStep && (!walkable({ next.x, c.y }) || !walkable({ c.x, next.y }))) continue;
            const int ni = index(next);
            if (s.closed[static_cast<size_t>(ni)] == gen) continue;
            const float step = (diagonalStep ? 1.41421356f : 1.f) * 0.5f * (cost(c) + cost(next));
            const float candidate = gCurrent + step;
            if (candidate < gOf(ni)) {
                s.seen[static_cast<size_t>(ni)] = gen;
                s.g[static_cast<size_t>(ni)] = candidate;
                s.parent[static_cast<size_t>(ni)] = current;
                push(candidate + heuristic(next), ni);
            }
        }
    }
    if (!reached) return {};
    std::vector<glm::ivec2> path;
    for (int i = goal; i >= 0; i = s.parent[static_cast<size_t>(i)]) {
        path.push_back({ i % m_width, i / m_width });
        if (i == start) break;
    }
    std::reverse(path.begin(), path.end());
    return path;
}

bool Grid::lineOfSight(const glm::vec2& a, const glm::vec2& b) const {
    const glm::vec2 p0 = (a - m_origin) / m_cell, p1 = (b - m_origin) / m_cell;
    glm::ivec2 c{ toCell(p0.x), toCell(p0.y) };
    const glm::ivec2 e{ toCell(p1.x), toCell(p1.y) };
    if (!walkable(c) || !walkable(e)) return false;
    const glm::vec2 d = p1 - p0;
    const int sx = d.x > 0.f ? 1 : (d.x < 0.f ? -1 : 0);
    const int sy = d.y > 0.f ? 1 : (d.y < 0.f ? -1 : 0);
    float tMaxX = sx != 0 ? (sx > 0 ? (c.x + 1 - p0.x) : (p0.x - c.x)) / std::abs(d.x) : FLT_MAX;
    float tMaxY = sy != 0 ? (sy > 0 ? (c.y + 1 - p0.y) : (p0.y - c.y)) / std::abs(d.y) : FLT_MAX;
    const float tDeltaX = sx != 0 ? 1.f / std::abs(d.x) : FLT_MAX;
    const float tDeltaY = sy != 0 ? 1.f / std::abs(d.y) : FLT_MAX;
    int guard = std::abs(e.x - c.x) + std::abs(e.y - c.y) + 2;
    while (c != e && guard-- > 0) {
        if (std::abs(tMaxX - tMaxY) < 1e-5f) {
            // Tam köşeden geçiş: iki komşu da açık olmalı (duvar köşesinden sızmaz).
            if (!walkable({ c.x + sx, c.y }) || !walkable({ c.x, c.y + sy })) return false;
            c.x += sx; c.y += sy;
            tMaxX += tDeltaX; tMaxY += tDeltaY;
        } else if (tMaxX < tMaxY) {
            c.x += sx; tMaxX += tDeltaX;
        } else {
            c.y += sy; tMaxY += tDeltaY;
        }
        if (!walkable(c)) return false;
    }
    return true;
}

std::vector<glm::vec2> Grid::findPath(const glm::vec2& from, const glm::vec2& to, bool smooth) const {
    if (empty()) return {};
    const glm::ivec2 a = nearestWalkable(cellAt(from));
    const glm::ivec2 targetCell = cellAt(to);
    const bool exactTarget = walkable(targetCell);
    const glm::ivec2 b = exactTarget ? targetCell : nearestWalkable(targetCell);
    if (a.x < 0 || b.x < 0) return {};
    const std::vector<glm::ivec2> cells = findCellPath(a, b);
    if (cells.empty()) return {};

    std::vector<glm::vec2> points{ from };
    for (size_t i = 1; i < cells.size(); ++i) points.push_back(cellCenter(cells[i]));
    if (exactTarget) {
        if (points.size() > 1) points.back() = to;
        else points.push_back(to);
    } else if (points.size() == 1) {
        points.push_back(cellCenter(b));
    }
    if (!smooth || points.size() <= 2) return points;

    // Düzleştirme: görüş hattı açık olan en uzak noktaya doğrudan git.
    std::vector<glm::vec2> out{ points.front() };
    size_t i = 0;
    while (i + 1 < points.size()) {
        size_t j = points.size() - 1;
        while (j > i + 1 && !lineOfSight(points[i], points[j])) --j;
        out.push_back(points[j]);
        i = j;
    }
    return out;
}

// ════════════════════════════════════════════════════════════════════════════
//  Graph
// ════════════════════════════════════════════════════════════════════════════
void Graph::addPoint(int id, const glm::vec2& position, float weight) {
    Point& p = m_points[id];
    p.position = position;
    p.weight = std::max(1.f, weight);
}

void Graph::removePoint(int id) {
    if (!m_points.erase(id)) return;
    for (auto& [other, p] : m_points)
        p.links.erase(std::remove(p.links.begin(), p.links.end(), id), p.links.end());
}

glm::vec2 Graph::position(int id) const {
    const auto it = m_points.find(id);
    return it == m_points.end() ? glm::vec2{ 0.f, 0.f } : it->second.position;
}

void Graph::connect(int a, int b, bool bidirectional) {
    if (a == b || !hasPoint(a) || !hasPoint(b)) return;
    auto add = [this](int from, int to) {
        auto& links = m_points[from].links;
        if (std::find(links.begin(), links.end(), to) == links.end()) links.push_back(to);
    };
    add(a, b);
    if (bidirectional) add(b, a);
}

void Graph::disconnect(int a, int b, bool bidirectional) {
    auto remove = [this](int from, int to) {
        const auto it = m_points.find(from);
        if (it == m_points.end()) return;
        auto& links = it->second.links;
        links.erase(std::remove(links.begin(), links.end(), to), links.end());
    };
    remove(a, b);
    if (bidirectional) remove(b, a);
}

bool Graph::connected(int a, int b) const {
    const auto it = m_points.find(a);
    return it != m_points.end() &&
           std::find(it->second.links.begin(), it->second.links.end(), b) != it->second.links.end();
}

void Graph::setDisabled(int id, bool disabled) {
    const auto it = m_points.find(id);
    if (it != m_points.end()) it->second.disabled = disabled;
}

int Graph::closestPoint(const glm::vec2& position) const {
    int best = -1;
    float bestDistance = FLT_MAX;
    for (const auto& [id, p] : m_points) {
        if (p.disabled) continue;
        const float d = glm::distance(p.position, position);
        if (d < bestDistance || (d == bestDistance && id < best)) { bestDistance = d; best = id; }
    }
    return best;
}

std::vector<int> Graph::findPathIds(int from, int to) const {
    const auto fromIt = m_points.find(from), toIt = m_points.find(to);
    if (fromIt == m_points.end() || toIt == m_points.end() ||
        fromIt->second.disabled || toIt->second.disabled) return {};
    std::unordered_map<int, float> g{ { from, 0.f } };
    std::unordered_map<int, int> parent;
    std::unordered_map<int, bool> closed;
    using Node = std::pair<float, int>;
    std::priority_queue<Node, std::vector<Node>, std::greater<Node>> open;
    open.push({ glm::distance(fromIt->second.position, toIt->second.position), from });
    while (!open.empty()) {
        const int current = open.top().second;
        open.pop();
        if (closed[current]) continue;
        closed[current] = true;
        if (current == to) break;
        const Point& cp = m_points.at(current);
        for (int next : cp.links) {
            const auto it = m_points.find(next);
            if (it == m_points.end() || it->second.disabled || closed[next]) continue;
            const float candidate = g[current] +
                glm::distance(cp.position, it->second.position) * it->second.weight;
            const auto old = g.find(next);
            if (old == g.end() || candidate < old->second) {
                g[next] = candidate;
                parent[next] = current;
                open.push({ candidate + glm::distance(it->second.position, toIt->second.position), next });
            }
        }
    }
    if (from != to && parent.find(to) == parent.end()) return {};
    std::vector<int> path{ to };
    while (path.back() != from) path.push_back(parent[path.back()]);
    std::reverse(path.begin(), path.end());
    return path;
}

std::vector<glm::vec2> Graph::findPath(int from, int to) const {
    std::vector<glm::vec2> out;
    for (int id : findPathIds(from, to)) out.push_back(m_points.at(id).position);
    return out;
}

// ════════════════════════════════════════════════════════════════════════════
//  Sahneden ızgara
// ════════════════════════════════════════════════════════════════════════════
namespace {

constexpr int kMaxCells = 1024;   // eksen başına

struct Bounds {
    glm::vec2 min{ FLT_MAX }, max{ -FLT_MAX };
    bool any = false;
    void add(const glm::vec2& a, const glm::vec2& b) {
        min = glm::min(min, glm::min(a, b));
        max = glm::max(max, glm::max(a, b));
        any = true;
    }
};

struct OverlapContext { bool blocked = false; };

bool overlapCallback(b2ShapeId shape, void* context) {
    if (b2Shape_IsSensor(shape) || PhysicsWorld::isOneWayShape(shape)) return true;
    if (b2Body_GetType(b2Shape_GetBody(shape)) != b2_staticBody) return true;
    static_cast<OverlapContext*>(context)->blocked = true;
    return false;
}

} // namespace

Grid buildGrid(Scene& scene, const NavigationSettings& settings) {
    auto& reg = scene.getRegistry();
    const float cell = std::max(2.f, settings.cellSize);
    const float radius = std::max(0.f, settings.agentRadius);
    PhysicsWorld* pw = scene.getPhysicsWorld();
    constexpr float kPpm = PhysicsWorld::PIXELS_PER_METER;

    // Sınırlar: engeller ve ajanlar.
    Bounds bounds;
    std::vector<b2AABB> obstacles;
    if (pw) {
        std::vector<b2ShapeId> shapes;
        for (auto [e, rb] : reg.view<RigidBodyComponent>().each()) {
            if (!rb.runtimeBody) continue;
            const b2BodyId body = *static_cast<b2BodyId*>(rb.runtimeBody);
            if (!b2Body_IsValid(body) || b2Body_GetType(body) != b2_staticBody) continue;
            shapes.resize(static_cast<size_t>(b2Body_GetShapeCount(body)));
            const int count = b2Body_GetShapes(body, shapes.data(), static_cast<int>(shapes.size()));
            for (int i = 0; i < count; ++i) {
                if (b2Shape_IsSensor(shapes[i]) || PhysicsWorld::isOneWayShape(shapes[i])) continue;
                const b2AABB box = b2Shape_GetAABB(shapes[i]);
                obstacles.push_back(box);
                bounds.add({ box.lowerBound.x * kPpm, box.lowerBound.y * kPpm },
                           { box.upperBound.x * kPpm, box.upperBound.y * kPpm });
            }
        }
    }
    struct TileRect { glm::vec2 min, max; };
    std::vector<TileRect> tileRects;
    for (auto [e, tm] : reg.view<TilemapComponent>().each()) {
        const glm::vec2 topLeft = Hierarchy::world(reg, e).position;
        const glm::vec2 size{ tm.width * tm.cellSize, tm.height * tm.cellSize };
        bounds.add(topLeft - glm::vec2(0.f, size.y), topLeft + glm::vec2(size.x, 0.f));
        if (pw) continue;   // fizik açıkken dolu hücreler zaten statik şekil
        // Karo ayarında çarpışması olmayan ya da tek yönlü karolar engel değildir (C3.1).
        const Autotile::Tileset& set = Autotile::tilesetFor(tm.tilesetPath);
        for (int r = 0; r < tm.height; ++r)
            for (int c = 0; c < tm.width; ++c)
                if (const int gid = tm.at(c, r); gid != 0 && set.info(gid).blocks())
                    tileRects.push_back({ topLeft + glm::vec2(c * tm.cellSize, -(r + 1) * tm.cellSize),
                                          topLeft + glm::vec2((c + 1) * tm.cellSize, -r * tm.cellSize) });
    }
    // Bütün nesnelerin konumları: hedefler (oyuncu, eşyalar, kapılar) de
    // ızgaranın içinde kalsın.
    for (auto [e, t] : reg.view<TransformComponent>().each()) {
        const glm::vec2 p = Hierarchy::world(reg, e).position;
        bounds.add(p, p);
    }
    // Kamera sınırları seviyenin kendisidir: kurulum anında orada nesne
    // olmasa da sonradan gidilecek yerler ızgaraya girer.
    for (auto [e, cam] : reg.view<CameraComponent>().each())
        if (cam.useLimits) bounds.add({ cam.limits.x, cam.limits.y }, { cam.limits.z, cam.limits.w });
    // Ajanların gittiği yerler (boş alandaki bir nokta da olabilir).
    for (auto [e, agent] : reg.view<NavigationAgentComponent>().each())
        if (agent.active) bounds.add(agent.target, agent.target);
    if (!bounds.any) return {};

    const glm::vec2 margin(cell * 4.f + radius);
    glm::vec2 lo = bounds.min - margin, hi = bounds.max + margin;
    // Hücre sayısı int'e çevrilmeden sınırlanır: dev (ya da NaN) bir sahne
    // ölçüsü tanımsız davranıştı (fuzz: 6e28 px'lik nesne konumu).
    auto cellCount = [&](float span) {
        const float n = std::ceil(span / cell);
        if (n >= 1.f && n <= static_cast<float>(kMaxCells)) return static_cast<int>(n);
        return n < 1.f ? 1 : kMaxCells + 1;
    };
    int width = cellCount(hi.x - lo.x);
    int height = cellCount(hi.y - lo.y);
    if (width > kMaxCells || height > kMaxCells) {
        LOG_WARN("Yol bulma ızgarası çok büyük (" << width << "×" << height
                 << " hücre); " << kMaxCells << "'e kırpıldı. Hücre boyunu büyütün.");
        width = std::min(width, kMaxCells);
        height = std::min(height, kMaxCells);
    }
    Grid grid(lo, cell, width, height);
    grid.diagonal = settings.diagonal;

    // Hücre, merkezindeki ajan dairesi (yarıçap; en az yarım hücre) bir
    // engele değiyorsa kapalıdır.
    const float probe = std::max(radius, cell * 0.5f);
    auto cellRange = [&](glm::vec2 mn, glm::vec2 mx) {
        const glm::ivec2 a = grid.cellAt(mn - glm::vec2(probe)), b = grid.cellAt(mx + glm::vec2(probe));
        return std::make_pair(glm::max(a, glm::ivec2(0)),
                              glm::min(b, glm::ivec2(width - 1, height - 1)));
    };
    if (pw) {
        const b2WorldId world = pw->getWorldId();
        for (const b2AABB& box : obstacles) {
            const auto [a, b] = cellRange({ box.lowerBound.x * kPpm, box.lowerBound.y * kPpm },
                                          { box.upperBound.x * kPpm, box.upperBound.y * kPpm });
            for (int y = a.y; y <= b.y; ++y) {
                for (int x = a.x; x <= b.x; ++x) {
                    if (!grid.walkable({ x, y })) continue;
                    const glm::vec2 c = grid.cellCenter({ x, y });
                    const b2Vec2 center{ c.x / kPpm, c.y / kPpm };
                    const b2ShapeProxy proxy = b2MakeProxy(&center, 1, probe / kPpm);
                    OverlapContext ctx;
                    b2World_OverlapShape(world, &proxy, b2DefaultQueryFilter(), overlapCallback, &ctx);
                    if (ctx.blocked) grid.setWalkable({ x, y }, false);
                }
            }
        }
    } else {
        for (const TileRect& t : tileRects) {
            const auto [a, b] = cellRange(t.min, t.max);
            for (int y = a.y; y <= b.y; ++y) {
                for (int x = a.x; x <= b.x; ++x) {
                    const glm::vec2 c = grid.cellCenter({ x, y });
                    const glm::vec2 nearest = glm::clamp(c, t.min, t.max);
                    if (glm::distance(nearest, c) < probe) grid.setWalkable({ x, y }, false);
                }
            }
        }
    }
    return grid;
}

// ════════════════════════════════════════════════════════════════════════════
//  Taşınabilir engeller
// ════════════════════════════════════════════════════════════════════════════
bool updateObstacles(Scene& scene) {
    auto& reg = scene.getRegistry();
    auto view = reg.view<NavigationObstacleComponent>();
    if (view.empty()) return false;
    NavigationState* nav = scene.findService<NavigationState>();
    if (!nav || !nav->grid) return false;   // ızgara kurulunca (Scene::navigation) işlenir
    Grid& grid = *nav->grid;
    const float probe = std::max(scene.settings().navigation.agentRadius, grid.cellSize() * 0.5f);
    bool changed = false;
    for (auto [e, ob] : view.each()) {
        const bool fresh = ob.gridSerial != nav->serial;   // ızgara yeniden kuruldu: eski hücreler yok
        const bool active = ob.enabled && !reg.all_of<DisabledTag>(e);
        glm::vec4 shape{ 0.f };
        if (active) {
            const Hierarchy::World w = Hierarchy::world(reg, e);
            const glm::vec2 scale{ glm::length(w.axisX), glm::length(w.axisY) };
            const glm::vec2 half = ob.radius > 0.f ? glm::vec2(ob.radius * std::max(scale.x, scale.y))
                                                    : ob.size * 0.5f * scale;
            shape = { w.position, half };
        }
        if (!fresh && shape == ob.appliedShape && (active || ob.cells.empty())) continue;
        // Eski hücreler bırakılır, yenileri kapatılır.
        if (!fresh)
            for (const glm::ivec2& c : ob.cells) grid.addDynamicBlock(c, -1);
        ob.cells.clear();
        if (active) {
            const glm::vec2 center{ shape.x, shape.y }, half{ shape.z, shape.w };
            const glm::ivec2 a = glm::max(grid.cellAt(center - half - glm::vec2(probe)), glm::ivec2(0));
            const glm::ivec2 b = glm::min(grid.cellAt(center + half + glm::vec2(probe)),
                                          glm::ivec2(grid.width() - 1, grid.height() - 1));
            for (int y = a.y; y <= b.y; ++y)
                for (int x = a.x; x <= b.x; ++x) {
                    const glm::vec2 c = grid.cellCenter({ x, y });
                    const bool hit = ob.radius > 0.f ? glm::distance(c, center) < half.x + probe
                                                     : glm::distance(glm::clamp(c, center - half, center + half), c) < probe;
                    if (!hit) continue;
                    grid.addDynamicBlock({ x, y }, +1);
                    ob.cells.push_back({ x, y });
                }
        }
        ob.appliedShape = shape;
        ob.gridSerial = nav->serial;
        changed = true;
    }
    return changed;
}

// ════════════════════════════════════════════════════════════════════════════
//  Yerel kaçınma (örneklemeli RVO)
// ════════════════════════════════════════════════════════════════════════════
namespace {
// İki daire bu bağıl hızla kaç saniyede değer (değmeyecekse sonsuz; zaten
// iç içeyse 0).
float timeToCollision(const glm::vec2& p, const glm::vec2& v, float r) {
    const float c = glm::dot(p, p) - r * r;
    if (c < 0.f) return 0.f;
    const float a = glm::dot(v, v), b = glm::dot(p, v);
    if (a < 1e-6f || b <= 0.f) return FLT_MAX;
    const float disc = b * b - a * c;
    if (disc < 0.f) return FLT_MAX;
    return (b - std::sqrt(disc)) / a;
}
} // namespace

glm::vec2 avoidVelocity(const glm::vec2& position, const glm::vec2& velocity, const glm::vec2& preferred,
                        float radius, float maxSpeed, const std::vector<AvoidanceNeighbor>& neighbors, float horizon) {
    if (neighbors.empty() || maxSpeed <= 0.f) return preferred;
    // Aday hızlar: istenen hız, 16 yönde tam ve yarım hız, durmak.
    std::vector<glm::vec2> candidates{ preferred, glm::vec2(0.f) };
    constexpr int kDirections = 16;
    for (int k = 0; k < kDirections; ++k) {
        const float a = static_cast<float>(k) * 6.2831853f / kDirections;
        const glm::vec2 d{ std::cos(a), std::sin(a) };
        candidates.push_back(d * maxSpeed);
        candidates.push_back(d * maxSpeed * 0.5f);
    }
    const float weight = radius * 4.f;   // çarpışma zamanının cezası (px)
    float best = FLT_MAX;
    glm::vec2 choice = preferred;
    for (const glm::vec2& v : candidates) {
        float tc = FLT_MAX;
        for (const AvoidanceNeighbor& n : neighbors) {
            // Karşılıklı: iki ajan da kaçıştığından bağıl hız 2v − v_kendi − v_komşu.
            const glm::vec2 rel = 2.f * v - velocity - n.velocity;
            tc = std::min(tc, timeToCollision(n.position - position, rel, radius + n.radius));
        }
        float penalty = glm::distance(v, preferred);
        if (tc < horizon) penalty += weight / std::max(tc, 1e-3f);
        // Sağdan geçme eğilimi: istenen yönün soluna kayan adaya küçük ceza.
        if (preferred.x * v.y - preferred.y * v.x > 1e-3f) penalty += maxSpeed * 0.02f;
        if (penalty < best) { best = penalty; choice = v; }
    }
    return choice;
}

// ════════════════════════════════════════════════════════════════════════════
//  Yol Bulma Ajanları
// ════════════════════════════════════════════════════════════════════════════
namespace {
bool fallsUnderGravity(Scene& scene, const RigidBodyComponent& rb) {
    const PhysicsWorld* pw = scene.getPhysicsWorld();
    if (!pw || rb.gravityScale == 0.f) return false;
    return std::abs(b2World_GetGravity(pw->getWorldId()).y) > 1e-4f;
}
} // namespace

void updateAgents(Scene& scene, float dt) {
    auto& reg = scene.getRegistry();
    auto view = reg.view<NavigationAgentComponent>();
    if (view.empty() || !(dt > 0.f)) return;
    // Önce bütün ajanların yeni yolları (ızgara bir kez kurulur).
    std::vector<entt::entity> agents(view.begin(), view.end());
    // Taşınabilir engeller ızgaraya; yolu artık kapalı hücreden geçen ajan yeniden yol arar.
    (void)scene.navigation();
    if (updateObstacles(scene)) {
        const Grid& grid = scene.navigation();
        for (const entt::entity e : agents) {
            auto& agent = reg.get<NavigationAgentComponent>(e);
            if (!agent.active || agent.path.empty()) continue;
            const size_t from = agent.index > 0 ? agent.index - 1 : 0;
            for (size_t i = from; i + 1 < agent.path.size() && !agent.pathDirty; ++i)
                if (!grid.lineOfSight(agent.path[i], agent.path[i + 1])) agent.pathDirty = true;
        }
        // Ulaşılamayan hedefe giden yol açılmış olabilir.
        for (const entt::entity e : agents) {
            auto& agent = reg.get<NavigationAgentComponent>(e);
            if (agent.finished && !agent.active && agent.path.empty() && agent.followTarget.empty()) {
                agent.active = true;
                agent.finished = false;
                agent.pathDirty = true;
            }
        }
    }
    // Kaçınma için bu karenin başındaki konumlar ve son hızlar.
    struct Snapshot { entt::entity e; glm::vec2 position; glm::vec2 velocity; float radius; };
    std::vector<Snapshot> snapshot;
    for (const entt::entity e : agents) {
        if (!reg.valid(e) || reg.any_of<DisabledTag, FrozenTag>(e)) continue;
        const auto& agent = reg.get<NavigationAgentComponent>(e);
        snapshot.push_back({ e, Hierarchy::world(reg, e).position, agent.velocity, agent.radius });
    }
    // 1) Hedefler (sıralı): takip edilen nesnenin konumu, yol isteyen ajanlar.
    struct PathRequest { NavigationAgentComponent* agent; glm::vec2 from, to; std::vector<glm::vec2> path; };
    std::vector<PathRequest> requests;
    for (const entt::entity e : agents) {
        if (!reg.valid(e) || reg.any_of<DisabledTag, FrozenTag>(e)) continue;   // kapalı/donuk ajan yürümez
        auto& agent = reg.get<NavigationAgentComponent>(e);
        const glm::vec2 pos = Hierarchy::world(reg, e).position;

        // Takip edilen nesne: hedef onun konumu, aralıklarla tazelenir.
        if (!agent.followTarget.empty()) {
            const entt::entity target = scene.findByTagOrGroup(agent.followTarget);
            if (target != entt::null && target != e) {
                agent.timer += dt;
                const glm::vec2 tp = Hierarchy::world(reg, target).position;
                // Ulaşılamayan hedef (active=false, finished=true) her karede
                // değil, tazeleme aralığında yeniden denenir: A* ızgaranın
                // tamamını tarar, her kare çalışması oyunu yavaşlatırdı.
                if ((!agent.active && !agent.finished) || agent.timer >= agent.repathInterval) {
                    agent.target = tp;
                    agent.active = true;
                    agent.finished = false;
                    agent.pathDirty = true;
                }
            }
        }
        if (!agent.active || !agent.pathDirty) continue;
        // Hedef ızgaranın dışındaysa ızgara onu da kapsayacak biçimde
        // yeniden kurulur (en büyük boyuta varmadıysa); yoksa yol
        // ızgaranın kenarında biterdi.
        const Grid& current = scene.navigation();
        if (!current.inside(current.cellAt(agent.target)) &&
            current.width() < kMaxCells && current.height() < kMaxCells)
            scene.invalidateNavigation();
        requests.push_back({ &agent, pos, agent.target, {} });
    }

    // 2) Yollar: aramalar birbirinden bağımsızdır (ızgara salt okunur, A*'ın
    //    tamponu iş parçacığı başına): çok ajan aynı karede yol isterse iş
    //    havuzunda paralel aranır.
    if (!requests.empty()) {
        const Grid& grid = scene.navigation();   // gerekiyorsa burada bir kez yeniden kurulur
        struct Context { const Grid* grid; std::vector<PathRequest>* requests; } ctx{ &grid, &requests };
        auto search = [](int start, int end, std::uint32_t, void* p) {
            const auto* c = static_cast<const Context*>(p);
            for (int i = start; i < end; ++i) {
                PathRequest& r = (*c->requests)[static_cast<std::size_t>(i)];
                r.path = c->grid->findPath(r.from, r.to);
            }
        };
        if (requests.size() >= 4) JobSystem::get().parallelFor(search, &ctx, static_cast<int>(requests.size()), 1);
        else search(0, static_cast<int>(requests.size()), 0, &ctx);
        for (PathRequest& r : requests) {
            NavigationAgentComponent& agent = *r.agent;
            agent.path = std::move(r.path);
            agent.index = agent.path.size() > 1 ? 1 : 0;
            agent.pathDirty = false;
            agent.timer = 0.f;
            if (agent.path.empty()) {   // ulaşılamaz
                agent.active = false;
                agent.finished = true;
            }
        }
    }

    // 3) Hareket (sıralı).
    for (const entt::entity e : agents) {
        if (!reg.valid(e) || reg.any_of<DisabledTag, FrozenTag>(e)) continue;
        auto& agent = reg.get<NavigationAgentComponent>(e);
        if (!agent.active || agent.path.empty()) continue;
        const glm::vec2 pos = Hierarchy::world(reg, e).position;

        // Ara noktaları geç; sonuncuya varınca dur.
        const float pass = std::max(agent.arriveDistance, scene.navigation().cellSize() * 0.5f);
        while (agent.index + 1 < agent.path.size() &&
               glm::distance(pos, agent.path[agent.index]) <= pass)
            ++agent.index;
        const glm::vec2 next = agent.path[agent.index];
        agent.nextPoint = next;
        const float remaining = glm::distance(pos, next);
        const bool last = agent.index + 1 >= agent.path.size();
        auto* cb = reg.try_get<CharacterBodyComponent>(e);
        auto* rb = cb ? nullptr : reg.try_get<RigidBodyComponent>(e);
        if (rb && (rb->type != RigidBodyComponent::BodyType::Dynamic || !Physics::isValid(*rb))) rb = nullptr;
        // Yerçekimi altındaki dinamik gövde (platform oyunu): ajan yalnız yatay
        // hızı yazar, düşüşü ve zıplamayı fizik yönetir.
        const bool rbFalls = rb && fallsUnderGravity(scene, *rb);
        if (last && remaining <= agent.arriveDistance) {
            agent.velocity = { 0.f, 0.f };
            agent.finished = true;
            agent.active = !agent.followTarget.empty();   // takipte beklemeye devam
            if (agent.autoMove && cb) {
                cb->velocity = cb->gravityScale != 0.f ? glm::vec2{ 0.f, cb->velocity.y } : glm::vec2{ 0.f };
                Physics::moveAndSlide(scene, e, dt);
            } else if (agent.autoMove && rb) {
                // Varınca durur: yoksa gövde son hızıyla hedefi geçip kayardı.
                const glm::vec2 v = Physics::getLinearVelocity(*rb);
                Physics::setLinearVelocity(*rb, rbFalls ? glm::vec2{ 0.f, v.y } : glm::vec2{ 0.f });
            }
            continue;
        }
        if (!agent.autoMove) continue;
        glm::vec2 dir = remaining > 1e-4f ? (next - pos) / remaining : glm::vec2{ 0.f };
        float speed = agent.speed;
        // Yerel kaçınma: yerçekimsiz hareketlerde istenen hız komşulara göre düzeltilir.
        const bool platformer = (cb && cb->gravityScale != 0.f) || rbFalls;
        if (agent.avoidance && !platformer) {
            std::vector<AvoidanceNeighbor> neighbors;
            const float range = agent.radius * 2.f + agent.speed * 2.f;
            for (const Snapshot& o : snapshot)
                if (o.e != e && glm::distance(o.position, pos) < range + o.radius)
                    neighbors.push_back({ o.position, o.velocity, o.radius });
            // Son ara noktaya yaklaşırken yavaşlar (hedefi geçip dönmesin).
            const float preferredSpeed = last ? std::min(agent.speed, remaining / std::max(dt, 1e-4f)) : agent.speed;
            const glm::vec2 v = avoidVelocity(pos, agent.velocity, dir * preferredSpeed, agent.radius, agent.speed, neighbors);
            speed = glm::length(v);
            dir = speed > 1e-4f ? v / speed : glm::vec2(0.f);
        }
        agent.velocity = dir * speed;
        if (cb) {
            // Platform karakterinde yalnız yatay (yerçekimi dikeyi yönetir).
            if (cb->gravityScale != 0.f) cb->velocity.x = dir.x * speed;
            else cb->velocity = dir * speed;
            Physics::moveAndSlide(scene, e, dt);
        } else if (rb) {
            // Ajanın hızı px/sn; Box2D metre/sn ister.
            const glm::vec2 v = dir * (speed / PhysicsWorld::PIXELS_PER_METER);
            Physics::setLinearVelocity(*rb, rbFalls ? glm::vec2{ v.x, Physics::getLinearVelocity(*rb).y } : v);
        } else {
            // Kaçınırken yön ara noktadan sapabilir: adım boyu kalan yolla sınırlanmaz.
            const float step = agent.avoidance ? speed * dt : std::min(speed * dt, remaining);
            Hierarchy::setWorldPosition(reg, e, pos + dir * step);
        }
    }
}

} // namespace Navigation

// ══════════════════════════════════════════════════════════════════════════════
//  Scene'in yol bulma üyeleri (Faz B7): ızgara sahnenin servisidir.
// ══════════════════════════════════════════════════════════════════════════════

const Navigation::Grid& Scene::navigation() {
    // Bekleyen gövdeler önce kurulur: ilk karede (script'in onCreate'i fizik
    // adımından önce çalışır) istenen ızgara da sahnenin engellerini görür.
    PhysicsWorld* world = getPhysicsWorld();
    if (world) world->createPendingBodies();
    const std::uint64_t version = world ? world->staticGeometryVersion() : 0;
    NavigationState* nav = findService<NavigationState>();
    if (!nav) nav = &setService(std::make_unique<NavigationState>());
    // Statik engeller değişince (kapı silindi, duvar taşındı) ızgara
    // kendiliğinden yenilenir. Sürekli değişen geometri (her kare taşınan
    // statik gövde) onu her istekte değil, en çok kNavigationAutoRebuild
    // saniyede bir kurdurur; invalidateNavigation() hemen kurdurur.
    constexpr double kNavigationAutoRebuild = 0.25;
    const bool geometryChanged = version != nav->version &&
                                 m_time - nav->builtAt >= kNavigationAutoRebuild;
    if (!nav->grid || m_navigationDirty || geometryChanged) {
        nav->grid = std::make_unique<Navigation::Grid>(Navigation::buildGrid(*this, m_settings.navigation));
        m_navigationDirty = false;
        nav->version = version;
        nav->builtAt = m_time;
        ++nav->serial;
        Navigation::updateObstacles(*this);   // yeni ızgaraya taşınabilir engeller hemen
    }
    return *nav->grid;
}

const Navigation::Grid* Scene::builtNavigation() const {
    if (m_navigationDirty) return nullptr;
    const NavigationState* nav = findService<NavigationState>();
    return nav ? nav->grid.get() : nullptr;
}
