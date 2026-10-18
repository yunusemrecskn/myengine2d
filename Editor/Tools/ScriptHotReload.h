#pragma once
#include "Editor/Tools/ScriptBuilder.h"
#include <atomic>
#include <cstdint>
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
//  Açık projenin Scripts/ klasöründeki .cpp/.h dosyalarını yarım saniyede bir
//  yoklar. Bir dosya kaydedilince (editörün kendi kod editöründe ya da harici
//  bir editörde) kısa bir bekleme sonrası script modülü arka planda derlenir
//  (ScriptBuilder). Derleme bitince onBuildSucceeded ANA iş parçacığında
//  çağrılır; editör modülü yeniden yükler. Derleyici çıktısındaki hata ve
//  uyarılar Konsol'a yazılır.
//
//  Script'ler ayrı bir modülde derlenmiyorsa (script host olmayan
//  platformlar) etkisizdir.
// ══════════════════════════════════════════════════════════════════════════════
class ScriptHotReload {
public:
    enum class State { Idle, Building, Failed, NoCompiler };

    ~ScriptHotReload();

    bool enabled() const;
    // İzlenecek proje (boş = yok). Proje değişince ilk derleme hemen başlar.
    void setProject(const std::filesystem::path& root);
    const std::filesystem::path& project() const { return m_root; }
    // Her karede ana iş parçacığında çağrılır.
    void update();
    // Değişiklik beklemeden derle (menü, komut paleti).
    void requestBuild();
    // Süren derlemenin bitmesini bekler (proje değişimi, kapanış).
    void wait();

    State state() const { return m_state; }
    const std::string& lastError() const { return m_lastError; }
    float lastBuildSeconds() const { return m_lastSeconds; }
    float buildingSeconds() const;
    bool  hasScripts() const { return m_hasScripts; }
    // Projenin (editör yapısı) modül dosyası.
    std::filesystem::path moduleFile() const;

    // Son derlemenin konumlu hata/uyarıları (kod editöründe satır işaretleri)
    // ve bu derlemede derlenen kaynaklar; her derleme sonunda sayaç artar.
    const std::vector<ScriptBuilder::Diagnostic>& diagnostics() const { return m_diagnostics; }
    const std::vector<std::filesystem::path>& compiledSources() const { return m_compiledSources; }
    std::uint64_t diagnosticsSerial() const { return m_diagnosticsSerial; }

    // relinked: modül dosyası bu derlemede yeniden yazıldı.
    std::function<void(bool relinked)> onBuildSucceeded;
    // Projede script yok: yüklü modül bırakılmalı.
    std::function<void()> onNoScripts;

private:
    using Clock = std::chrono::steady_clock;
    bool scanChanged();
    void startBuild();
    void finishBuild();
    // Derleyici yokken birkaç saniyede bir arka planda yeniden aranır: kurulum
    // bitince script'ler kendiliğinden derlenir.
    void probeToolchain(Clock::time_point now);

    std::filesystem::path m_root;
    std::map<std::string, std::filesystem::file_time_type> m_snapshot;
    bool  m_scanned = false;
    Clock::time_point m_lastScan{};
    Clock::time_point m_changeSeen{};
    bool  m_pending = false;       // değişiklik görüldü, kısa bekleme sonrası derlenecek
    State m_state = State::Idle;
    bool  m_hasScripts = false;
    bool  m_noCompilerReported = false;   // derleyici yok uyarısı bir kez

    std::thread       m_worker;
    std::mutex        m_mutex;
    std::vector<std::string> m_lines;   // derleme çıktısı (ana iş parçacığında günlüğe)
    std::atomic<bool> m_done{ false };
    ScriptBuilder::Result m_result;
    Clock::time_point m_buildStart{};
    float             m_lastSeconds = 0.f;
    std::string       m_lastError;
    std::vector<ScriptBuilder::Diagnostic> m_diagnostics;
    std::vector<std::filesystem::path>     m_compiledSources;
    std::uint64_t     m_diagnosticsSerial = 0;

    std::thread       m_probe;
    std::atomic<bool> m_probeDone{ false };
    std::atomic<bool> m_probeFound{ false };
    Clock::time_point m_lastProbe{};
};
