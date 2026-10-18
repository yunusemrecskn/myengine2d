#include "Core/JobSystem.h"
#include "Core/Log.h"
#include <algorithm>
#include <cstdlib>

#if defined(__APPLE__)
  #include <sys/sysctl.h>
#endif

// Görev: [0, itemCount) aralığı chunkCount parçaya EŞİT dağıtılır (parça
// boyları en fazla 1 farklı, hepsi >= minRange). nextChunk dağıtım imleci,
// doneChunks biten parça sayısı; refs görevi elinde tutan havuz iş parçacığı
// sayısıdır — görev nesnesi ancak hiçbir iş parçacığı ona bakmıyorken yeniden
// kullanılır (aksi halde bayat işaretçi yeni bir görevin parçasını kapabilirdi).
struct JobSystem::Task {
    TaskFn fn = nullptr;
    void*  context = nullptr;
    int    itemCount = 0;
    int    chunkCount = 0;
    std::atomic<int> nextChunk{ 0 };
    std::atomic<int> doneChunks{ 0 };
    int    refs = 0;   // m_mutex altında
};

namespace {

thread_local std::uint32_t t_workerIndex = 0;

std::uint32_t defaultWorkerCount() {
    if (const char* env = std::getenv("MYENGINE_WORKERS")) {
        const int n = std::atoi(env);
        if (n >= 1) return static_cast<std::uint32_t>(std::min(n, 64));
    }
#if defined(__APPLE__)
    // Yalnız performans çekirdekleri: verimlilik çekirdekleri adım adım
    // eşitlenen çözücüde en yavaş işçi olur ve herkesi bekletir.
    int perf = 0;
    size_t len = sizeof(perf);
    if (sysctlbyname("hw.perflevel0.physicalcpu", &perf, &len, nullptr, 0) == 0 && perf > 0)
        return static_cast<std::uint32_t>(std::min(perf, 8));
#endif
    const unsigned hc = std::thread::hardware_concurrency();
    return std::clamp<std::uint32_t>(hc / 2, 1u, 8u);
}

}  // namespace

JobSystem& JobSystem::get() {
    static JobSystem instance(defaultWorkerCount());
    return instance;
}

std::uint32_t JobSystem::currentWorkerIndex() { return t_workerIndex; }

JobSystem::JobSystem(std::uint32_t workers) {
    workers = std::max<std::uint32_t>(1, workers);
    m_threads.reserve(workers - 1);
    for (std::uint32_t i = 1; i < workers; ++i)
        m_threads.emplace_back([this, i] { workerLoop(i); });
    LOG_INFO("JobSystem: " << workers << " işçi (ana iş parçacığı dahil)");
}

JobSystem::~JobSystem() {
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_stop = true;
    }
    m_wake.notify_all();
    for (std::thread& t : m_threads)
        if (t.joinable()) t.join();
}

JobSystem::Task* JobSystem::acquireTask() {
    if (m_free.empty()) {
        m_pool.push_back(std::make_unique<Task>());
        return m_pool.back().get();
    }
    Task* task = m_free.back();
    m_free.pop_back();
    return task;
}

void JobSystem::releaseTask(Task* task) { m_free.push_back(task); }

JobSystem::Task* JobSystem::enqueue(TaskFn fn, void* context, int itemCount, int minRange) {
    if (!fn || itemCount <= 0) return nullptr;
    if (m_threads.empty()) {
        fn(0, itemCount, t_workerIndex, context);
        return nullptr;
    }
    minRange = std::max(1, minRange);
    // İşçi başına ~4 parça: biri yavaş kalırsa diğerleri kalanı paylaşır.
    const int maxChunks = static_cast<int>(workerCount()) * 4;
    const int chunks = std::clamp(itemCount / minRange, 1, maxChunks);

    Task* task = nullptr;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        task = acquireTask();
        task->fn = fn;
        task->context = context;
        task->itemCount = itemCount;
        task->chunkCount = chunks;
        task->nextChunk.store(0, std::memory_order_relaxed);
        task->doneChunks.store(0, std::memory_order_relaxed);
        task->refs = 0;
        m_queue.push_back(task);
    }
    if (chunks == 1) m_wake.notify_one();
    else             m_wake.notify_all();
    return task;
}

bool JobSystem::runOneChunk(Task& task, std::uint32_t workerIndex) {
    const int chunk = task.nextChunk.fetch_add(1, std::memory_order_acq_rel);
    if (chunk >= task.chunkCount) return false;
    const auto n = static_cast<long long>(task.itemCount);
    const int start = static_cast<int>(n * chunk / task.chunkCount);
    const int end   = static_cast<int>(n * (chunk + 1) / task.chunkCount);
    task.fn(start, end, workerIndex, task.context);
    if (task.doneChunks.fetch_add(1, std::memory_order_acq_rel) + 1 == task.chunkCount) {
        // Kilit altında bildir: bekleyen tam koşulu kontrol edip uyumak üzereyse
        // bildirimi kaçırmasın.
        std::lock_guard<std::mutex> lock(m_mutex);
        m_done.notify_all();
    }
    return true;
}

void JobSystem::workerLoop(std::uint32_t workerIndex) {
    t_workerIndex = workerIndex;
    for (;;) {
        Task* task = nullptr;
        {
            std::unique_lock<std::mutex> lock(m_mutex);
            for (;;) {
                // Bütün parçaları dağıtılmış görevler kuyrukta bekletilmez.
                while (!m_queue.empty() &&
                       m_queue.front()->nextChunk.load(std::memory_order_acquire) >=
                           m_queue.front()->chunkCount)
                    m_queue.pop_front();
                if (!m_queue.empty()) {
                    task = m_queue.front();
                    ++task->refs;
                    break;
                }
                if (m_stop) return;
                m_wake.wait(lock);
            }
        }
        while (runOneChunk(*task, workerIndex)) {}
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            --task->refs;
            if (task->refs == 0) m_done.notify_all();
        }
    }
}

void JobSystem::finish(Task* task) {
    if (!task) return;
    // Kalan parçaları beklemek yerine kendin çalıştır.
    while (runOneChunk(*task, t_workerIndex)) {}

    std::unique_lock<std::mutex> lock(m_mutex);
    m_done.wait(lock, [task] {
        return task->doneChunks.load(std::memory_order_acquire) == task->chunkCount &&
               task->refs == 0;
    });
    // Hiçbir havuz iş parçacığı almadıysa görev hâlâ kuyrukta olabilir.
    const auto it = std::find(m_queue.begin(), m_queue.end(), task);
    if (it != m_queue.end()) m_queue.erase(it);
    releaseTask(task);
}

void JobSystem::parallelFor(TaskFn fn, void* context, int itemCount, int minRange) {
    finish(enqueue(fn, context, itemCount, minRange));
}
