#pragma once
#include <glm/glm.hpp>
#include <cstdint>
#include <unordered_map>
#include <vector>

class Scene;
struct NavigationSettings;

// ══════════════════════════════════════════════════════════════════════════════
//  Navigation — yol bulma (A*)
//
//  Grid  : ızgara üzerinde A* (Godot AStarGrid2D). Sahnenin engellerinden
//          kendiliğinden kurulur (Scene::navigation()): statik fizik
//          şekilleri ve dolu tilemap hücreleri, ajan yarıçapı kadar şişirilir.
//          Izgara bütün engelleri, nesneleri, kamera sınırlarını ve ajan
//          hedeflerini (çevresinde payla) kapsar; statik engeller değişince
//          kendiliğinden yenilenir.
//          Çapraz adımlar köşe kesmez; bulunan yol görüş hattı açık ara
//          noktalar atlanarak düzleştirilir.
//  Graph : elle kurulan nokta ağı üzerinde A* (Godot AStar2D): yol ağları,
//          durak noktaları, katlar arası bağlantılar.
//
//  Script'ten:  findPath(hedef)  ·  navigateTo(hedef) (Yol Bulma Ajanı ile)
// ══════════════════════════════════════════════════════════════════════════════
namespace Navigation {

class Grid {
public:
    Grid() = default;
    // origin: (0, 0) hücresinin SOL ALT köşesi (dünya pikseli).
    Grid(const glm::vec2& origin, float cellSize, int width, int height);

    int       width() const { return m_width; }
    int       height() const { return m_height; }
    float     cellSize() const { return m_cell; }
    glm::vec2 origin() const { return m_origin; }
    bool      empty() const { return m_width <= 0 || m_height <= 0; }

    bool inside(const glm::ivec2& c) const { return c.x >= 0 && c.y >= 0 && c.x < m_width && c.y < m_height; }
    bool walkable(const glm::ivec2& c) const;
    void setWalkable(const glm::ivec2& c, bool walkable);
    // Taşınabilir engeller (C1.9): hücreyi kapatan engel sayısı. Statik
    // engellerden ayrı tutulur; engel kalkınca hücre eski haline döner.
    void addDynamicBlock(const glm::ivec2& c, int delta);
    bool dynamicallyBlocked(const glm::ivec2& c) const;
    // Hücre maliyeti (1 = normal; 3 = çamur gibi pahalı, yol kaçınır).
    void  setCost(const glm::ivec2& c, float cost);
    float cost(const glm::ivec2& c) const;

    glm::ivec2 cellAt(const glm::vec2& world) const;
    glm::vec2  cellCenter(const glm::ivec2& c) const;

    bool diagonal = true;   // çapraz adımlar (köşe kesmeden)

    // Dünya noktasından dünya noktasına yol (ilk nokta 'from', son nokta
    // hedef ya da ona en yakın geçilebilir yer). Yol yoksa boş.
    std::vector<glm::vec2> findPath(const glm::vec2& from, const glm::vec2& to,
                                    bool smooth = true) const;
    std::vector<glm::ivec2> findCellPath(const glm::ivec2& from, const glm::ivec2& to) const;
    // İki nokta arasındaki bütün hücreler geçilebilir mi?
    bool lineOfSight(const glm::vec2& a, const glm::vec2& b) const;
    // En yakın geçilebilir hücre (yoksa {-1,-1}).
    glm::ivec2 nearestWalkable(const glm::ivec2& c, int maxRadius = 64) const;

private:
    int index(const glm::ivec2& c) const { return c.y * m_width + c.x; }
    glm::vec2 m_origin{ 0.f, 0.f };
    float     m_cell = 32.f;
    int       m_width = 0, m_height = 0;
    std::vector<std::uint8_t> m_blocked;
    std::vector<std::uint16_t> m_dynamic;   // hücreyi kapatan taşınabilir engel sayısı
    std::vector<float>        m_cost;
};

class Graph {
public:
    void addPoint(int id, const glm::vec2& position, float weight = 1.f);
    void removePoint(int id);
    bool hasPoint(int id) const { return m_points.count(id) != 0; }
    glm::vec2 position(int id) const;
    void connect(int a, int b, bool bidirectional = true);
    void disconnect(int a, int b, bool bidirectional = true);
    bool connected(int a, int b) const;
    // Kapalı nokta yolda kullanılmaz (kilitli kapı).
    void setDisabled(int id, bool disabled);
    int  closestPoint(const glm::vec2& position) const;   // yoksa -1
    std::vector<int>       findPathIds(int from, int to) const;
    std::vector<glm::vec2> findPath(int from, int to) const;
    void clear() { m_points.clear(); }
    size_t size() const { return m_points.size(); }

private:
    struct Point {
        glm::vec2 position{ 0.f, 0.f };
        float weight = 1.f;
        bool disabled = false;
        std::vector<int> links;
    };
    std::unordered_map<int, Point> m_points;
};

// Sahnenin engellerinden ızgara kurar. Fizik açıksa statik şekiller (tetikler
// ve tek yönlü platformlar hariç), değilse dolu tilemap hücreleri engeldir.
Grid buildGrid(Scene& scene, const NavigationSettings& settings);

// Yol Bulma Ajanlarını yürütür (Scene::onUpdate, script'lerden sonra). Önce
// taşınabilir engelleri ızgaraya işler; yolu kesilen ajan yeniden yol arar.
void updateAgents(Scene& scene, float dt);

// Taşınabilir engeller: yalnız yerini değiştirenlerin hücreleri yenilenir.
// Herhangi bir hücre değiştiyse true.
bool updateObstacles(Scene& scene);

// Yerel kaçınma (örneklemeli RVO): istenen hıza en yakın, komşularla
// çarpışmaya en geç giden hız. Sağdan geçmeye hafif eğilimlidir (simetrik
// karşılaşmalar kilitlenmesin). Saf işlev; ajan güncellemesi ve testler kullanır.
struct AvoidanceNeighbor { glm::vec2 position; glm::vec2 velocity; float radius; };
glm::vec2 avoidVelocity(const glm::vec2& position, const glm::vec2& velocity, const glm::vec2& preferred,
                        float radius, float maxSpeed, const std::vector<AvoidanceNeighbor>& neighbors,
                        float horizon = 2.f);

} // namespace Navigation
