#pragma once
#include <sstream>
#include <string>
#include <functional>

// ══════════════════════════════════════════════════════════════════════════════
//  Log — Seviyeli loglama + editör konsolu kancası
//
//  v3: Makrolar artık Log::write üzerinden akar. Varsayılan davranış eskisiyle
//  BİREBİR aynıdır (stdout/stderr'e prefix'li satır). Fark: Log::setSink ile
//  bir dinleyici bağlanabilir — editörün Konsol paneli bunu kullanır ve tüm
//  motor loglarını (INFO/WARN/ERROR) canlı olarak panelde gösterir.
//
//  Kullanım (değişmedi):
//      LOG_INFO("Texture yüklendi: " << path);
//      LOG_ERROR("Dosya bulunamadı: " << path);
// ══════════════════════════════════════════════════════════════════════════════
namespace Log {
    enum class Level { Info = 0, Warn = 1, Error = 2 };

    using Sink = std::function<void(Level, const std::string&)>;

    // Mesajı yazar: her zaman stdout/stderr'e, ayrıca bağlıysa sink'e.
    void write(Level lvl, const std::string& msg);

    // Editör konsolu gibi bir dinleyici bağla/çöz (nullptr = çöz).
    void setSink(Sink s);

    // false: stdout/stderr'e yazılmaz (dosya ve sink sürer). Fuzz sürücüsü
    // her geçersiz girdinin hata satırını terminale dökmesin diye kapatır.
    void setConsole(bool enabled);

    // Satırları ayrıca bir dosyaya yazar (saatli). Varsa önceki dosya ".1"
    // olarak saklanır. Son kullanıcının günlüğü: PlatformPaths::logDirectory().
    bool openFile(const std::string& path);
    void closeFile();
}

#define LOG_INFO(msg)  do { std::ostringstream _log_ss; _log_ss << msg; ::Log::write(::Log::Level::Info,  _log_ss.str()); } while(0)
#define LOG_WARN(msg)  do { std::ostringstream _log_ss; _log_ss << msg; ::Log::write(::Log::Level::Warn,  _log_ss.str()); } while(0)
#define LOG_ERROR(msg) do { std::ostringstream _log_ss; _log_ss << msg; ::Log::write(::Log::Level::Error, _log_ss.str()); } while(0)
