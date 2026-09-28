#pragma once
#include "Core/Log.h"
#include <deque>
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

private:
    struct Entry {
        Log::Level  lvl;
        std::string msg;
        unsigned    timeMs;             // SDL_GetTicks anı
    };

    void add(Log::Level lvl, const std::string& msg);

    std::deque<Entry> m_items;
    int  m_counts[3] = { 0, 0, 0 };     // Info / Warn / Error
    bool m_show[3]   = { true, true, true };
    bool m_autoScroll = true;
    char m_filter[128] = "";

    static constexpr size_t MAX_ITEMS = 2000;
};
