#include "Scene/SystemPipeline.h"
#include <algorithm>
#include <chrono>

namespace {
template <typename Stages>
auto findStage(Stages& stages, const std::string& name) {
    return std::find_if(stages.begin(), stages.end(),
                        [&](const auto& s) { return s.name == name; });
}
}

void SystemPipeline::add(std::string name, UpdateFn update) {
    m_stages.push_back({ std::move(name), std::move(update) });
}

bool SystemPipeline::insertBefore(const std::string& anchor, std::string name, UpdateFn update) {
    const auto it = findStage(m_stages, anchor);
    if (it == m_stages.end()) return false;
    m_stages.insert(it, { std::move(name), std::move(update) });
    return true;
}

bool SystemPipeline::insertAfter(const std::string& anchor, std::string name, UpdateFn update) {
    const auto it = findStage(m_stages, anchor);
    if (it == m_stages.end()) return false;
    m_stages.insert(it + 1, { std::move(name), std::move(update) });
    return true;
}

bool SystemPipeline::remove(const std::string& name) {
    const auto it = findStage(m_stages, name);
    if (it == m_stages.end()) return false;
    m_stages.erase(it);
    return true;
}

bool SystemPipeline::contains(const std::string& name) const {
    return findStage(m_stages, name) != m_stages.end();
}

void SystemPipeline::run(Scene& scene, float dt, std::vector<std::string>* trace) {
    using Clock = std::chrono::steady_clock;
    // İndeksle: sistem listeyi değiştirse de yineleyici geçersizleşmez. Çalışan
    // sistemin kopyası çağrılır (kendini silen sistem kendi işlevini yok etmesin).
    for (std::size_t i = 0; i < m_stages.size(); ++i) {
        const std::string name = m_stages[i].name;
        const UpdateFn update = m_stages[i].update;
        if (trace) trace->push_back(name);
        const Clock::time_point start = Clock::now();
        if (update) update(scene, dt);
        const float ms = std::chrono::duration<float, std::milli>(Clock::now() - start).count();
        if (i < m_stages.size() && m_stages[i].name == name) m_stages[i].lastMs = ms;
    }
}
