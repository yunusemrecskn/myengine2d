#pragma once
#include <atomic>
#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  ScriptHotReload — script değişince derle ve yeniden yükle (Live Coding)
//
//  Scripts/ klasöründeki .cpp/.h dosyalarını yarım saniyede bir yoklar.
//  Bir dosya kaydedilince (editörün kendi kod editöründe ya da harici bir
//  editörde) kısa bir bekleme sonrası yalnız script modülü arka planda
//  derlenir (cmake --build --target GameScripts). Derleme başarılıysa
//  onBuildSucceeded ANA iş parçacığında çağrılır; editör modülü yeniden
//  yükler. Derleme çıktısındaki hata ve uyarılar Konsol'a yazılır.
//
//  Script'ler ayrı bir modülde derlenmiyorsa (Release, Windows) etkisizdir.
// ══════════════════════════════════════════════════════════════════════════════
class ScriptHotReload {
public:
    enum class State { Idle, Building, Failed };

    ~ScriptHotReload();

    bool enabled() const;
    // Her karede ana iş parçacığında çağrılır.
    void update();
    // Değişiklik beklemeden derle (menü, komut paleti).
    void requestBuild();

    State state() const { return m_state; }
    const std::string& lastError() const { return m_lastError; }
    float lastBuildSeconds() const { return m_lastSeconds; }
    float buildingSeconds() const;

    std::function<void()> onBuildSucceeded;

private:
    bool scanChanged();
    void startBuild();
    void finishBuild();

    using Clock = std::chrono::steady_clock;
    std::map<std::string, std::filesystem::file_time_type> m_snapshot;
    bool  m_scanned = false;
    Clock::time_point m_lastScan{};
    Clock::time_point m_changeSeen{};
    bool  m_pending = false;       // değişiklik görüldü, kısa bekleme sonrası derlenecek
    State m_state = State::Idle;

    std::thread       m_worker;
    std::mutex        m_mutex;
    std::vector<std::string> m_lines;   // derleme çıktısı (ana iş parçacığında günlüğe)
    std::atomic<bool> m_done{ false };
    int               m_exitCode = 0;
    Clock::time_point m_buildStart{};
    float             m_lastSeconds = 0.f;
    std::string       m_lastError;
};
