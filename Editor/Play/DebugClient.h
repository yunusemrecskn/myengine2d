#pragma once
#include "Runtime/DebugLink.h"
#include <functional>
#include <string>
#include <utility>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  DebugClient — editörün canlı hata ayıklama ucu (C2.8; ImGui'siz, test edilir)
//
//  127.0.0.1'de boş bir portu dinler; "Ayrı pencerede oyna" oyunu --debug-port
//  ile başlatır ve oyun buraya bağlanır (Runtime/DebugServer). Gelen mesajlar
//  bu sınıfın durumuna yazılır (sahne ağacı, izlenen nesne, performans);
//  günlük satırları onLog'a gider. Yeni bir oyun bağlanınca durum sıfırlanır.
// ══════════════════════════════════════════════════════════════════════════════
class DebugClient {
public:
    bool listen();                     // bir kez; port() oyuna verilir
    bool listening() const { return m_listener.valid(); }
    int  port() const { return m_listener.port(); }
    void update();                     // her kare: bağlantı al, oku, yaz
    bool connected() const { return m_link.connected(); }

    void watch(long long id);
    void set(long long id, const std::string& component, const nlohmann::json& value);
    void pause(bool on);
    void requestTree();

    struct Item {
        long long   id = -1;
        long long   parent = -1;
        std::string name;
        bool        enabled = true;
        bool        visible = true;
        int         depth = 0;
    };
    struct Perf {
        float fps = 0.f, ms = 0.f;
        int   draws = 0, entities = 0;
        std::vector<std::pair<std::string, float>> systems;
    };

    // ── Bağlı oyunun durumu ─────────────────────────────────────────────
    long long         pid = 0;
    std::string       title;
    std::string       sceneName;
    std::vector<Item> items;
    long long         watched = -1;
    nlohmann::json    watchedJson;       // bileşen anahtarı → değer
    bool              watchedGone = false;
    Perf              perf;
    bool              paused = false;
    bool              everConnected = false;
    std::string       lastSetError;      // son yazma reddedildiyse nedeni
    std::function<void(int level, const std::string& text)> onLog;

private:
    void handle(const nlohmann::json& message);

    LocalSocket m_listener;
    DebugLink   m_link;
};
