#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  JobSystem — motorun ortak iş parçacığı havuzu (paralel-for)
//
//  Ağır, bağımsız parçalara bölünebilen işler (Box2D çözücüsü, binlerce
//  sprite'ın instance üretimi) birden çok çekirdeğe dağıtılır. Tek bir global
//  havuz vardır; ilk kullanımda kurulur.
//
//  İşçi sayısı = çağıran iş parçacığı + havuz iş parçacıkları. Varsayılan:
//  Apple Silicon'da PERFORMANS çekirdeği sayısı (verimlilik çekirdekleri
//  senkron çözücülerde yavaşlatır), diğer platformlarda mantıksal çekirdeklerin
//  yarısı (hyper-threading'i saymamak için), en fazla 8.
//  MYENGINE_WORKERS=1 çok iş parçacığını tamamen kapatır.
//
//  Kullanım:
//      auto* task = JobSystem::get().enqueue(fn, ctx, itemCount, minRange);
//      ... (çağıran başka iş yapabilir)
//      JobSystem::get().finish(task);   // bitene kadar bekler / kendisi de çalışır
//
//  fn(start, end, workerIndex, ctx): [start, end) aralığını işler. workerIndex
//  çalıştıran iş parçacığının numarasıdır: çağıran (ana) iş parçacığı 0, havuz
//  iş parçacıkları 1..workerCount-1. Aynı anda iki iş parçacığı aynı numarayı
//  kullanmaz — iş parçacığı başına önbellek/tampon için güvenle kullanılabilir.
// ══════════════════════════════════════════════════════════════════════════════
class JobSystem {
public:
    using TaskFn = void (*)(int start, int end, std::uint32_t workerIndex, void* context);

    struct Task;   // opak

    static JobSystem& get();

    // Toplam işçi sayısı (çağıran dahil). 1 ise her şey çağıranda seri çalışır.
    std::uint32_t workerCount() const { return static_cast<std::uint32_t>(m_threads.size()) + 1; }

    // [0, itemCount) aralığını en az minRange'lik parçalara bölüp kuyruğa koyar.
    // Havuz yoksa iş hemen çağıranda çalıştırılır ve nullptr döner (finish
    // gerekmez). Döndürülen görev finish ile mutlaka bitirilmelidir.
    Task* enqueue(TaskFn fn, void* context, int itemCount, int minRange);

    // Görev bitene kadar bekler. Görevin henüz alınmamış parçalarını çağıran
    // iş parçacığı kendisi çalıştırır (başka görevlere el atmaz: Box2D'nin
    // çözücüsü bekleyen işçi görevlerinin sırasına güvenir).
    void finish(Task* task);

    // Kolaylık: kuyruğa koy + bitir (çağıran da çalışır).
    void parallelFor(TaskFn fn, void* context, int itemCount, int minRange);

    // Çağıran iş parçacığının işçi numarası (havuz dışı iş parçacığı → 0).
    static std::uint32_t currentWorkerIndex();

    ~JobSystem();
    JobSystem(const JobSystem&) = delete;
    JobSystem& operator=(const JobSystem&) = delete;

private:
    explicit JobSystem(std::uint32_t workers);
    void workerLoop(std::uint32_t workerIndex);
    // Görevin bir parçasını al ve çalıştır; parça kalmadıysa false.
    bool runOneChunk(Task& task, std::uint32_t workerIndex);
    Task* acquireTask();
    void  releaseTask(Task* task);

    std::vector<std::thread> m_threads;
    std::mutex               m_mutex;
    std::condition_variable  m_wake;      // işçileri uyandırır (yeni iş / kapanış)
    std::condition_variable  m_done;      // finish bekleyenleri uyandırır
    std::deque<Task*>        m_queue;     // parçası kalmış görevler (FIFO)
    std::vector<std::unique_ptr<Task>> m_pool;   // görev nesneleri (yeniden kullanılır)
    std::vector<Task*>       m_free;
    bool                     m_stop = false;
};
