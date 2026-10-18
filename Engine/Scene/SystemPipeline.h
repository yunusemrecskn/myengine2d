#pragma once
#include <functional>
#include <string>
#include <vector>

class Scene;

// ══════════════════════════════════════════════════════════════════════════════
//  SystemPipeline — sahnenin kare başına çalıştırdığı sistemler (Faz B6)
//
//  Scene::onUpdate sistemleri kayıt sırasıyla çalıştırır. Sahne katmanı hangi
//  sistemlerin var olduğunu bilmez: varsayılan sırayı üst katman kurar
//  (Runtime/DefaultSystems.cpp). Oyun ya da araç kendi sistemini bir başkasının
//  önüne/arkasına ekleyebilir. Her sistemin son süresi profiler'da görünür.
// ══════════════════════════════════════════════════════════════════════════════
class SystemPipeline {
public:
    using UpdateFn = std::function<void(Scene&, float dt)>;
    struct Stage {
        std::string name;
        UpdateFn    update;
        float       lastMs = 0.f;   // son çalışmanın süresi (profiler)
    };

    void add(std::string name, UpdateFn update);
    // `anchor` adlı sistemin önüne/arkasına ekler; öyle bir sistem yoksa false.
    bool insertBefore(const std::string& anchor, std::string name, UpdateFn update);
    bool insertAfter(const std::string& anchor, std::string name, UpdateFn update);
    bool remove(const std::string& name);
    bool contains(const std::string& name) const;
    void clear() { m_stages.clear(); }

    // Sistemleri sırayla çalıştırır; trace verilirse adlarını çağrı sırasıyla ekler.
    // Bir sistem çalışırken liste değişirse (ekleme/silme) kalanlar güvenle sürer.
    void run(Scene& scene, float dt, std::vector<std::string>* trace);

    const std::vector<Stage>& stages() const { return m_stages; }
    bool empty() const { return m_stages.empty(); }

private:
    std::vector<Stage> m_stages;
};
