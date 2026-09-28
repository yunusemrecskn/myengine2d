#include "Core/Log.h"
#include <iostream>

// ── Sink deposu (tek çeviri birimi) ─────────────────────────────────────────
namespace {
    Log::Sink g_sink;   // boş = yalnız terminale yaz
}

namespace Log {

    void write(Level lvl, const std::string& msg) {
        switch (lvl) {
        case Level::Info:  std::cout << "[INFO]  " << msg << "\n"; break;
        case Level::Warn:  std::cout << "[WARN]  " << msg << "\n"; break;
        case Level::Error: std::cerr << "[ERROR] " << msg << "\n"; break;
        }
        if (g_sink) g_sink(lvl, msg);
    }

    void setSink(Sink s) { g_sink = std::move(s); }
}
