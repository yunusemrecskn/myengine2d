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
//
//  Paralel zamanlama (İP-13): bir sistem hangi verileri okuyup yazdığını
//  (`Access`) bildirirse, art arda gelen ve birbiriyle çakışmayan bildirimli
//  sistemler aynı "dalgada" JobSystem üzerinde birlikte çalışır. Çakışma: biri
//  bir kaynağı yazarken öteki onu okur ya da yazar. Çakışan sistemler kayıt
//  sırasını korur (sonraki, öncekinin dalgasından sonraki dalgaya düşer).
//  Bildirimsiz sistem (varsayılan) `exclusive`tir: tek başına, eskisi gibi
//  sırasında çalışır; oyunun eklediği sistemler bu yüzden hiç etkilenmez.
//  `mainThread` sistem (GL/ses gibi ana iş parçacığına bağlı çağrılar) dalgada
//  çağıran iş parçacığında çalışır, ötekiler havuzda. Bildirimli sistem
//  boru hattını değiştirmemeli ve nesne oluşturup silmemelidir (kuyruğa koyar).
//  MYENGINE_PARALLEL_SYSTEMS=0 ya da setParallel(false) her şeyi seri çalıştırır.
// ══════════════════════════════════════════════════════════════════════════════
class SystemPipeline {
public:
    using UpdateFn = std::function<void(Scene&, float dt)>;

    struct Access {
        std::vector<std::string> reads;    // ör. "Transform", "Camera"
        std::vector<std::string> writes;   // ör. "Sprite", "ParticleEmitter"
        bool exclusive  = true;            // true: hiçbir sistemle birlikte çalışmaz
        bool mainThread = false;           // dalgada çağıran iş parçacığında çalışır
        // Paralel parçadan önce ana iş parçacığında, seri çağrılır: sistemin
        // kullandığı bileşen havuzlarını kurar (EnTT havuzu ilk sorguda
        // oluşturur; bu, aynı anda okuyan başka sistemle yarışırdı).
        std::function<void(Scene&)> prepare;

        static Access shared(std::vector<std::string> reads, std::vector<std::string> writes,
                             bool mainThread = false, std::function<void(Scene&)> prepare = {}) {
            Access a;
            a.reads = std::move(reads);
            a.writes = std::move(writes);
            a.exclusive = false;
            a.mainThread = mainThread;
            a.prepare = std::move(prepare);
            return a;
        }
        // İki sistem aynı anda çalışırsa veri yarışı olur mu?
        bool conflictsWith(const Access& other) const;
    };

    struct Stage {
        std::string name;
        UpdateFn    update;
        float       lastMs = 0.f;   // son çalışmanın süresi (profiler)
        Access      access{};
        int         lastWave = -1;  // son karede paralel dalga numarası (-1: tek başına)
    };

    void add(std::string name, UpdateFn update, Access access = {});
    // `anchor` adlı sistemin önüne/arkasına ekler; öyle bir sistem yoksa false.
    bool insertBefore(const std::string& anchor, std::string name, UpdateFn update, Access access = {});
    bool insertAfter(const std::string& anchor, std::string name, UpdateFn update, Access access = {});
    bool remove(const std::string& name);
    bool contains(const std::string& name) const;
    bool setAccess(const std::string& name, Access access);
    void clear() { m_stages.clear(); }

    // Sistemleri çalıştırır; trace verilirse adlarını KAYIT sırasıyla ekler
    // (paralel dalgada da: iz belirlenimci kalır). Bir exclusive sistem çalışırken
    // liste değişirse (ekleme/silme) kalanlar güvenle sürer.
    void run(Scene& scene, float dt, std::vector<std::string>* trace);

    // Paralel zamanlama açık mı (varsayılan: açık, ortam değişkeni kapatabilir).
    // Havuzda tek işçi varsa (MYENGINE_WORKERS=1) dalgalar yine seri çalışır.
    static void setParallel(bool enabled);
    static bool parallelEnabled();

    // Art arda bildirimli sistemlerin dalga numaraları (test/profiler için):
    // dönüş[i] = stages[first + i]'nin dalgası.
    static std::vector<int> planWaves(const std::vector<Access>& segment);

    const std::vector<Stage>& stages() const { return m_stages; }
    bool empty() const { return m_stages.empty(); }

private:
    void runSegment(Scene& scene, float dt, std::size_t first, std::size_t last,
                    std::vector<std::string>* trace);
    std::vector<Stage> m_stages;
};
