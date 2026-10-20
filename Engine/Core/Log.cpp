#include "Core/Log.h"
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <atomic>
#include <mutex>

// ── Sink deposu (tek çeviri birimi) ─────────────────────────────────────────
namespace {
    Log::Sink     g_sink;   // boş = yalnız terminale yaz
    std::atomic<bool> g_console{ true };
    std::mutex    g_fileMutex;
    std::ofstream g_file;

    const char* prefix(Log::Level lvl) {
        switch (lvl) {
        case Log::Level::Info:  return "[INFO]  ";
        case Log::Level::Warn:  return "[WARN]  ";
        case Log::Level::Error: return "[ERROR] ";
        }
        return "";
    }
}

namespace Log {

    void write(Level lvl, const std::string& msg) {
        if (!g_console.load(std::memory_order_relaxed)) {}
        else if (lvl == Level::Error) std::cerr << prefix(lvl) << msg << "\n";
        else std::cout << prefix(lvl) << msg << "\n";
        {
            std::lock_guard<std::mutex> lock(g_fileMutex);
            if (g_file.is_open()) {
                const std::time_t now =
                    std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
                std::tm local{};
#if defined(_WIN32)
                localtime_s(&local, &now);
#else
                localtime_r(&now, &local);
#endif
                char stamp[16];
                std::strftime(stamp, sizeof(stamp), "%H:%M:%S ", &local);
                g_file << stamp << prefix(lvl) << msg << '\n';
                // Hata satırları hemen diske: çökmeden önceki son mesaj kaybolmasın.
                if (lvl == Level::Error) g_file.flush();
            }
        }
        if (g_sink) g_sink(lvl, msg);
    }

    void setSink(Sink s) { g_sink = std::move(s); }

    void setConsole(bool enabled) { g_console.store(enabled, std::memory_order_relaxed); }

    bool openFile(const std::string& path) {
        std::lock_guard<std::mutex> lock(g_fileMutex);
        if (g_file.is_open()) g_file.close();
        namespace fs = std::filesystem;
        std::error_code ec;
        const fs::path file = fs::u8path(path);
        fs::create_directories(file.parent_path(), ec);
        // Bir önceki oturumun günlüğü .1 olarak saklanır (çökme sonrası bakılabilsin).
        if (fs::exists(file, ec)) {
            fs::path previous = file;
            previous += ".1";
            fs::remove(previous, ec);
            fs::rename(file, previous, ec);
        }
        g_file.open(file, std::ios::out | std::ios::trunc);
        return g_file.is_open();
    }

    void closeFile() {
        std::lock_guard<std::mutex> lock(g_fileMutex);
        if (g_file.is_open()) g_file.close();
    }
}
