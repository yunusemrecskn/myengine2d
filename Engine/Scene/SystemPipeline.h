#pragma once
#include <functional>
#include <cstdint>
#include <string>
#include <vector>

class Scene;

// ══════════════════════════════════════════════════════════════════════════════
//  SystemPipeline — sahnenin kare başına çalıştırdığı sistemler (Faz B6)
//
//  Scene::onUpdate bağımlı sistemleri sırayla, uygun işleri paralel çalıştırır. Sahne katmanı hangi
//  sistemlerin var olduğunu bilmez: varsayılan sırayı üst katman kurar
//  (Runtime/DefaultSystems.cpp). Oyun ya da araç kendi sistemini bir başkasının
//  önüne/arkasına ekleyebilir. Her sistemin son süresi profiler'da görünür.
// ══════════════════════════════════════════════════════════════════════════════
class SystemPipeline {
public:
    using UpdateFn = std::function<void(Scene&, float dt)>;
    // prepare/complete run on the owner thread. execute may only touch captured,
    // stable data: no registry structure, callbacks, GPU or pipeline mutations.
    struct Work {
        std::size_t items = 0;
        std::size_t minGrain = 256;
        std::function<void(std::size_t, std::size_t)> execute;
        std::function<void()> complete;
    };
    struct Access {
        std::vector<std::string> reads, writes;
    };
    using PrepareFn = std::function<Work(Scene&, float)>;
    struct Stage {
        std::string name;
        UpdateFn    update;
        float       lastMs = 0.f;   // son çalışmanın süresi (profiler)
        Access access;
        PrepareFn prepare;
    };

    // Adjacent prepared stages form conflict-free waves. Regular stages are
    // full barriers. Access names cover ALL shared mutable data, not just ECS.
    void addPrepared(std::string name, Access access, PrepareFn prepare);
    void setParallelEnabled(bool enabled) { checkMutable(); m_parallelEnabled = enabled; }
    bool parallelEnabled() const { return m_parallelEnabled; }
    std::size_t lastParallelJobs() const { return m_lastParallelJobs; }

    void add(std::string name, UpdateFn update);
    // `anchor` adlı sistemin önüne/arkasına ekler; öyle bir sistem yoksa false.
    bool insertBefore(const std::string& anchor, std::string name, UpdateFn update);
    bool insertAfter(const std::string& anchor, std::string name, UpdateFn update);
    bool remove(const std::string& name);
    bool contains(const std::string& name) const;
    void clear();

    // Sistemleri erişim çakışmalarına göre çalıştırır; trace kayıt sırasını korur.
    // Silinen sistemler atlanır; eklenenler sonraki run'da çalışır. Liste
    // değişikliği kalan sistemleri atlatmaz ya da aynı sistemi tekrarlatmaz.
    void run(Scene& scene, float dt, std::vector<std::string>* trace);

    const std::vector<Stage>& stages() const { return m_stages; }
    bool empty() const { return m_stages.empty(); }

private:
    void insertStage(std::size_t index, std::string name, UpdateFn update);
    void checkMutable() const;
    bool m_preparedActive = false;
    bool m_parallelEnabled = true;
    std::size_t m_lastParallelJobs = 0;
    std::vector<Stage> m_stages;
    std::vector<std::uint64_t> m_stageIds;
    std::uint64_t m_nextStageId=0;
};
