#pragma once
#include "Runtime/DebugLink.h"
#include <memory>
#include <string>

class Scene;

// ══════════════════════════════════════════════════════════════════════════════
//  DebugServer — oyunun canlı hata ayıklama ucu (C2.8)
//
//  Editörün "Ayrı pencerede oyna"sı oyunu --debug-port <n> ile başlatır; oyun
//  editörün yalnız 127.0.0.1'de dinlediği porta bağlanır (bayrak yoksa hiçbir
//  bağlantı açılmaz: dışa aktarılan oyun etkilenmez). Her karede:
//    → sahne ağacı (değiştikçe, saniyede 2 kez), izlenen nesnenin bileşenleri
//      (5 kez), performans (2 kez), günlük satırları
//    ← "watch" (izlenecek nesne), "set" (bileşen alanlarını yaz), "pause", "tree"
//  Mesajlar DebugLink satırlarıdır; editör tarafı Editor/Play/DebugClient.
// ══════════════════════════════════════════════════════════════════════════════
class DebugServer {
public:
    struct Stats {
        float fps = 0.f;
        float frameMs = 0.f;
        int   drawCalls = 0;
        int   entities = 0;
    };

    DebugServer();
    ~DebugServer();
    DebugServer(const DebugServer&) = delete;
    DebugServer& operator=(const DebugServer&) = delete;

    // Editörün portuna bağlanır ve kendini tanıtır; günlük satırlarını yakalamaya başlar.
    bool connect(int port, const std::string& title);
    // Gelen komutları uygular, zamanı gelen mesajları gönderir. paused, editör
    // duraklat/devam dedikçe değişir.
    void update(Scene* scene, const Stats& stats, float dt, bool& paused);
    void shutdown();
    bool connected() const { return m_link.connected(); }

    struct LogQueue;   // günlük kancasıyla paylaşılır (başka iş parçacığından yazılır)

private:
    void handle(const nlohmann::json& message, Scene* scene, bool& paused);
    void sendTree(Scene& scene);
    void sendWatched(Scene& scene);
    void sendPerf(Scene* scene, const Stats& stats);
    void flushLogs();

    DebugLink   m_link;
    long long   m_watched = -1;
    float       m_treeTimer = 1.f, m_watchTimer = 1.f, m_perfTimer = 1.f;
    std::string m_lastTree, m_lastWatched;
    std::shared_ptr<LogQueue> m_logs;
};
