#include "Scene/SystemPipeline.h"
#include "Core/JobSystem.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <exception>
#include <mutex>

namespace {
template <typename Stages>
auto findStage(Stages& stages, const std::string& name) {
    return std::find_if(stages.begin(), stages.end(),
                        [&](const auto& s) { return s.name == name; });
}

bool intersects(const std::vector<std::string>& a, const std::vector<std::string>& b) {
    for (const auto& x : a)
        if (std::find(b.begin(), b.end(), x) != b.end()) return true;
    return false;
}

std::atomic<int>& parallelFlag() {
    // -1: henüz okunmadı. Ortam değişkeni yalnız ilk sorguda okunur.
    static std::atomic<int> flag{ -1 };
    return flag;
}

using Clock = std::chrono::steady_clock;

// Paralel dalgadaki bir sistemin çalışma kaydı.
struct WaveJob {
    const SystemPipeline::UpdateFn* update = nullptr;
    float ms = 0.f;
};

struct WaveContext {
    Scene* scene = nullptr;
    float dt = 0.f;
    std::vector<WaveJob>* jobs = nullptr;   // yalnız havuzda çalışacaklar
    std::mutex errorMutex;
    std::exception_ptr error;
};

void runJob(WaveJob& job, Scene& scene, float dt) {
    const Clock::time_point start = Clock::now();
    if (job.update && *job.update) (*job.update)(scene, dt);
    job.ms = std::chrono::duration<float, std::milli>(Clock::now() - start).count();
}

void runWaveRange(int start, int end, std::uint32_t, void* raw) {
    auto* ctx = static_cast<WaveContext*>(raw);
    for (int i = start; i < end; ++i) {
        try { runJob((*ctx->jobs)[static_cast<std::size_t>(i)], *ctx->scene, ctx->dt); }
        catch (...) {
            std::lock_guard<std::mutex> lock(ctx->errorMutex);
            if (!ctx->error) ctx->error = std::current_exception();
        }
    }
}
} // namespace

bool SystemPipeline::Access::conflictsWith(const Access& other) const {
    if (exclusive || other.exclusive) return true;
    return intersects(writes, other.writes) || intersects(writes, other.reads)
        || intersects(other.writes, reads);
}

void SystemPipeline::setParallel(bool enabled) { parallelFlag().store(enabled ? 1 : 0); }

bool SystemPipeline::parallelEnabled() {
    int v = parallelFlag().load();
    if (v < 0) {
        const char* env = std::getenv("MYENGINE_PARALLEL_SYSTEMS");
        v = (env && env[0] == '0') ? 0 : 1;
        parallelFlag().store(v);
    }
    return v == 1;
}

std::vector<int> SystemPipeline::planWaves(const std::vector<Access>& segment) {
    // Her sistem, kendisinden önce gelen ve onunla çakışan sistemlerin en
    // geç dalgasından bir sonraki dalgaya yerleşir: çakışanların kayıt sırası
    // korunur, çakışmayanlar öne kayıp birlikte çalışır.
    std::vector<int> waves(segment.size(), 0);
    for (std::size_t i = 0; i < segment.size(); ++i) {
        int wave = 0;
        for (std::size_t j = 0; j < i; ++j)
            if (segment[i].conflictsWith(segment[j])) wave = std::max(wave, waves[j] + 1);
        waves[i] = wave;
    }
    return waves;
}

void SystemPipeline::add(std::string name, UpdateFn update, Access access) {
    m_stages.push_back({ std::move(name), std::move(update), 0.f, std::move(access) });
}

bool SystemPipeline::insertBefore(const std::string& anchor, std::string name, UpdateFn update, Access access) {
    const auto it = findStage(m_stages, anchor);
    if (it == m_stages.end()) return false;
    m_stages.insert(it, { std::move(name), std::move(update), 0.f, std::move(access) });
    return true;
}

bool SystemPipeline::insertAfter(const std::string& anchor, std::string name, UpdateFn update, Access access) {
    const auto it = findStage(m_stages, anchor);
    if (it == m_stages.end()) return false;
    m_stages.insert(it + 1, { std::move(name), std::move(update), 0.f, std::move(access) });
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

bool SystemPipeline::setAccess(const std::string& name, Access access) {
    const auto it = findStage(m_stages, name);
    if (it == m_stages.end()) return false;
    it->access = std::move(access);
    return true;
}

void SystemPipeline::run(Scene& scene, float dt, std::vector<std::string>* trace) {
    const bool parallel = parallelEnabled() && JobSystem::get().workerCount() > 1;
    // İndeksle: sistem listeyi değiştirse de yineleyici geçersizleşmez. Çalışan
    // sistemin kopyası çağrılır (kendini silen sistem kendi işlevini yok etmesin).
    for (std::size_t i = 0; i < m_stages.size();) {
        // Art arda bildirimli (exclusive olmayan) sistemlerden bir parça.
        std::size_t last = i;
        if (parallel)
            while (last < m_stages.size() && !m_stages[last].access.exclusive) ++last;
        if (last - i >= 2) {
            runSegment(scene, dt, i, last, trace);
            i = last;
            continue;
        }
        const std::string name = m_stages[i].name;
        const UpdateFn update = m_stages[i].update;
        if (trace) trace->push_back(name);
        const Clock::time_point start = Clock::now();
        if (update) update(scene, dt);
        const float ms = std::chrono::duration<float, std::milli>(Clock::now() - start).count();
        if (i < m_stages.size() && m_stages[i].name == name) {
            m_stages[i].lastMs = ms;
            m_stages[i].lastWave = -1;
        }
        ++i;
    }
}

void SystemPipeline::runSegment(Scene& scene, float dt, std::size_t first, std::size_t last,
                                std::vector<std::string>* trace) {
    const std::size_t count = last - first;
    // Parça çalışırken liste değişmez (bildirimli sistem boru hattına dokunmaz),
    // yine de işlevler kopyalanır: aynı kurala uyan exclusive yol gibi.
    std::vector<UpdateFn> updates(count);
    std::vector<Access> access(count);
    for (std::size_t k = 0; k < count; ++k) {
        updates[k] = m_stages[first + k].update;
        access[k] = m_stages[first + k].access;
        if (trace) trace->push_back(m_stages[first + k].name);
    }
    for (const Access& a : access)
        if (a.prepare) a.prepare(scene);
    const std::vector<int> waves = planWaves(access);
    const int waveCount = waves.empty() ? 0 : *std::max_element(waves.begin(), waves.end()) + 1;
    std::vector<float> ms(count, 0.f);

    for (int w = 0; w < waveCount; ++w) {
        std::vector<std::size_t> onMain, onPool;
        for (std::size_t k = 0; k < count; ++k) {
            if (waves[k] != w) continue;
            (access[k].mainThread ? onMain : onPool).push_back(k);
        }
        // Havuza gidecek tek iş varsa ve ana iş parçacığında iş yoksa ayrıca
        // kuyruğa koymaya değmez: çağıranda çalışır.
        if (onMain.empty() && onPool.size() == 1) { onMain.swap(onPool); }

        std::vector<WaveJob> jobs(onPool.size());
        for (std::size_t j = 0; j < onPool.size(); ++j) jobs[j].update = &updates[onPool[j]];
        WaveContext ctx;
        ctx.scene = &scene;
        ctx.dt = dt;
        ctx.jobs = &jobs;
        JobSystem::Task* task = jobs.empty() ? nullptr
            : JobSystem::get().enqueue(&runWaveRange, &ctx, static_cast<int>(jobs.size()), 1);

        std::exception_ptr mainError;
        for (const std::size_t k : onMain) {
            WaveJob job{ &updates[k] };
            try { runJob(job, scene, dt); }
            catch (...) { if (!mainError) mainError = std::current_exception(); }
            ms[k] = job.ms;
        }
        if (task) JobSystem::get().finish(task);
        for (std::size_t j = 0; j < onPool.size(); ++j) ms[onPool[j]] = jobs[j].ms;
        if (mainError) std::rethrow_exception(mainError);
        if (ctx.error) std::rethrow_exception(ctx.error);
    }

    for (std::size_t k = 0; k < count && first + k < m_stages.size(); ++k) {
        m_stages[first + k].lastMs = ms[k];
        m_stages[first + k].lastWave = waves[k];
    }
}
