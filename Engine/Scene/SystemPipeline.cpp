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

void SystemPipeline::insertStage(std::size_t index, std::string name, UpdateFn update) {
    // Reserve identity storage first so a failed allocation cannot leave the
    // stage list and its identities out of sync.
    if(m_stageIds.capacity()<m_stages.size()+1)
        m_stageIds.reserve(std::max(m_stages.size()+1,m_stageIds.capacity()*2));
    m_stages.insert(m_stages.begin()+static_cast<std::ptrdiff_t>(index),{std::move(name),std::move(update)});
    m_stageIds.insert(m_stageIds.begin()+static_cast<std::ptrdiff_t>(index),++m_nextStageId);
}

void SystemPipeline::add(std::string name, UpdateFn update) {
    insertStage(m_stages.size(),std::move(name),std::move(update));
}

bool SystemPipeline::insertBefore(const std::string& anchor, std::string name, UpdateFn update) {
    const auto it = findStage(m_stages, anchor);
    if (it == m_stages.end()) return false;
    insertStage(static_cast<std::size_t>(it-m_stages.begin()),std::move(name),std::move(update));
    return true;
}

bool SystemPipeline::insertAfter(const std::string& anchor, std::string name, UpdateFn update) {
    const auto it = findStage(m_stages, anchor);
    if (it == m_stages.end()) return false;
    insertStage(static_cast<std::size_t>(it-m_stages.begin())+1,std::move(name),std::move(update));
    return true;
}

bool SystemPipeline::remove(const std::string& name) {
    const auto it = findStage(m_stages, name);
    if (it == m_stages.end()) return false;
    const auto index=it-m_stages.begin();
    m_stages.erase(it);
    m_stageIds.erase(m_stageIds.begin()+index);
    return true;
}

bool SystemPipeline::contains(const std::string& name) const {
    return findStage(m_stages, name) != m_stages.end();
}

void SystemPipeline::run(Scene& scene, float dt, std::vector<std::string>* trace) {
    using Clock = std::chrono::steady_clock;
    // Snapshot identities rather than indices: erasing/inserting a stage moves
    // indices. Reuse scratch capacity without sharing it with nested runs.
    thread_local std::vector<std::uint64_t> scratch;
    std::vector<std::uint64_t> order;
    order.swap(scratch);order.assign(m_stageIds.begin(),m_stageIds.end());
    for (const auto id : order) {
        const auto found=std::find(m_stageIds.begin(),m_stageIds.end(),id);
        if(found==m_stageIds.end()) continue;
        const auto index=static_cast<std::size_t>(found-m_stageIds.begin());
        const std::string name = m_stages[index].name;
        const UpdateFn update = m_stages[index].update;
        if (trace) trace->push_back(name);
        const Clock::time_point start = Clock::now();
        if (update) update(scene, dt);
        const float ms = std::chrono::duration<float, std::milli>(Clock::now() - start).count();
        const auto current=std::find(m_stageIds.begin(),m_stageIds.end(),id);
        if(current!=m_stageIds.end()) m_stages[static_cast<std::size_t>(current-m_stageIds.begin())].lastMs=ms;
    }
    order.swap(scratch);
}
