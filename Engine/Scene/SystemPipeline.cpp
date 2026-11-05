#include "Scene/SystemPipeline.h"
#include <algorithm>
#include <chrono>
#include "Core/JobSystem.h"
#include <exception>
#include <limits>
#include <stdexcept>

namespace {
template <typename Stages>
auto findStage(Stages& stages, const std::string& name) {
    return std::find_if(stages.begin(), stages.end(),
                        [&](const auto& s) { return s.name == name; });
}
}

void SystemPipeline::insertStage(std::size_t index, std::string name, UpdateFn update) {
    checkMutable();
    // Reserve identity storage first so a failed allocation cannot leave the
    // stage list and its identities out of sync.
    if(m_stageIds.capacity()<m_stages.size()+1)
        m_stageIds.reserve(std::max(m_stages.size()+1,m_stageIds.capacity()*2));
    m_stages.insert(m_stages.begin()+static_cast<std::ptrdiff_t>(index),{std::move(name),std::move(update),0.f,{},{}});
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
    checkMutable();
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

void SystemPipeline::checkMutable() const {
    if (m_preparedActive) throw std::logic_error("Pipeline mutation during prepared work");
}
void SystemPipeline::clear() {
    checkMutable(); m_stages.clear(); m_stageIds.clear();
}
void SystemPipeline::addPrepared(std::string name, Access access, PrepareFn prepare) {
    if (!prepare) throw std::invalid_argument("Prepared stage needs a prepare callback");
    add(std::move(name), {});
    m_stages.back().access = std::move(access);
    m_stages.back().prepare = std::move(prepare);
}

void SystemPipeline::run(Scene& scene, float dt, std::vector<std::string>* trace) {
    checkMutable();
    using Clock = std::chrono::steady_clock;
    const auto order = m_stageIds;
    m_lastParallelJobs = 0;
    auto locate = [&](std::uint64_t id) {
        return std::find(m_stageIds.begin(), m_stageIds.end(), id);
    };
    auto record = [&](std::uint64_t id, float ms) {
        auto it = locate(id);
        if (it != m_stageIds.end()) m_stages[it-m_stageIds.begin()].lastMs = ms;
    };
    auto overlaps = [](const auto& a, const auto& b) {
        for (const auto& key : a)
            if (std::find(b.begin(), b.end(), key) != b.end()) return true;
        return false;
    };
    struct Pending {
        std::uint64_t id;
        Stage stage;
        Work work;
        std::vector<float> times;
        std::vector<std::exception_ptr> errors;
        JobSystem::Task* task = nullptr;
        float ownerMs = 0;
        Clock::time_point submitted;
    };
    for (std::size_t cursor=0; cursor<order.size();) {
        auto it = locate(order[cursor]);
        if (it == m_stageIds.end()) { ++cursor; continue; }
        const Stage stage = m_stages[it-m_stageIds.begin()];
        if (!stage.prepare) {
            ++cursor;
            if (trace) trace->push_back(stage.name);
            const auto start = Clock::now();
            if (stage.update) stage.update(scene, dt);
            record(order[cursor-1], std::chrono::duration<float,std::milli>(Clock::now()-start).count());
            continue;
        }
        std::vector<Pending> wave;
        while (cursor<order.size()) {
            it = locate(order[cursor]);
            if (it == m_stageIds.end()) { ++cursor; continue; }
            const Stage candidate = m_stages[it-m_stageIds.begin()];
            if (!candidate.prepare) break;
            bool conflict = false;
            for (const auto& prior : wave) {
                const auto& a=prior.stage.access; const auto& b=candidate.access;
                conflict |= overlaps(a.writes,b.reads) || overlaps(a.writes,b.writes) || overlaps(a.reads,b.writes);
            }
            if (conflict) break;
            Pending pending{}; pending.id=order[cursor++]; pending.stage=candidate;
            wave.push_back(std::move(pending));
        }
        m_preparedActive = true;
        try {
            // Prepare the whole wave before any worker starts. All pointers and
            // task contexts remain stable until every submitted task is joined.
            for (auto& job : wave) {
                if (trace) trace->push_back(job.stage.name);
                const auto start=Clock::now();
                job.work=job.stage.prepare(scene,dt);
                if (job.work.items > static_cast<std::size_t>(std::numeric_limits<int>::max()))
                    throw std::length_error("Prepared work exceeds JobSystem range");
                job.ownerMs=std::chrono::duration<float,std::milli>(Clock::now()-start).count();
                const auto workers=JobSystem::get().workerCount();
                job.times.resize(workers); job.errors.resize(workers);
            }
            auto execute = +[](int begin,int end,std::uint32_t worker,void* context) {
                auto& job=*static_cast<Pending*>(context);
                try { job.work.execute(static_cast<std::size_t>(begin),static_cast<std::size_t>(end)); }
                catch (...) { job.errors[worker]=std::current_exception(); }
                job.times[worker]=std::chrono::duration<float,std::milli>(Clock::now()-job.submitted).count();
            };
            for (auto& job : wave) {
                if (!job.work.execute || !job.work.items) continue;
                job.submitted=Clock::now();
                const auto grain=std::max<std::size_t>(1,job.work.minGrain);
                if (m_parallelEnabled && JobSystem::get().workerCount()>1 && job.work.items/grain>=2) {
                    job.task=JobSystem::get().enqueue(execute,&job,static_cast<int>(job.work.items),
                        static_cast<int>(std::min<std::size_t>(grain,std::numeric_limits<int>::max())));
                    ++m_lastParallelJobs;
                } else execute(0,static_cast<int>(job.work.items),JobSystem::currentWorkerIndex(),&job);
            }
            for (auto& job : wave) { JobSystem::get().finish(job.task); job.task=nullptr; }
            for (auto& job : wave)
                for (auto& error : job.errors) if (error) std::rethrow_exception(error);
        } catch (...) {
            for (auto& job : wave) if (job.task) JobSystem::get().finish(job.task);
            m_preparedActive=false;
            throw;
        }
        m_preparedActive=false;
        // Commit in registration order, after the full wave has joined.
        for (auto& job : wave) {
            const auto start=Clock::now();
            if (job.work.complete) job.work.complete();
            const float compute=*std::max_element(job.times.begin(),job.times.end());
            record(job.id, job.ownerMs+compute+std::chrono::duration<float,std::milli>(Clock::now()-start).count());
        }
    }
}
