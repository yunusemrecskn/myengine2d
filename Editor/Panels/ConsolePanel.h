#pragma once
#include "Core/Log.h"
#include <deque>
#include <functional>
#include <mutex>
#include <utility>
#include <vector>
#include <string>

// ══════════════════════════════════════════════════════════════════════════════
//  ConsolePanel — Motor loglarını editör içinde gösteren konsol
//
//  Log::setSink kancasıyla TÜM LOG_INFO/WARN/ERROR çağrılarını yakalar:
//  texture yükleme, sahne kaydetme, fizik uyarıları... terminale bakmadan
//  editörden takip edilir. Seviye filtreleri + metin arama + otomatik kaydırma.
// ══════════════════════════════════════════════════════════════════════════════
class ConsolePanel {
public:
    void attach();                      // sink'i bağla (onInit'te BİR KEZ)
    void detach();                      // sink'i çöz (onShutdown)
    void draw(bool* open = nullptr);
    void clear();

    // Satır bir dosya konumu mu ("Scripts/Oyuncu.cpp:12:5: error: ...")?
    // open=true ise orayı açar. Konumlu satırlar tıklanabilir olur.
    std::function<bool(const std::string& message, bool open)> onLocation;

public:
    // Diğer iş parçacıklarından biriken satırları panele aktarır (her kare).
    void drainPending();

private:
    struct Entry {
        Log::Level  lvl;
        std::string msg;
        unsigned    timeMs;             // SDL_GetTicks anı
    };

    void add(Log::Level lvl, const std::string& msg);

    std::deque<Entry> m_items;
    // Başka iş parçacıklarından gelen satırlar (derleme, dışa aktarma, fizik):
    // kilitle kuyruğa girer, panel çizilirken ana iş parçacığında eklenir.
    std::mutex m_pendingMutex;
    std::vector<std::pair<Log::Level, std::string>> m_pending;

    int  m_counts[3] = { 0, 0, 0 };     // Info / Warn / Error
    bool m_show[3]   = { true, true, true };
    bool m_autoScroll = true;
    char m_filter[128] = "";

    static constexpr size_t MAX_ITEMS = 2000;
};
