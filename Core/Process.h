#pragma once
#include <functional>
#include <string>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  Process — dış komut çalıştırma (kabuk kullanmadan)
//
//  Argümanlar tek tek verilir; boşluklu yollar (ör. "MyEngine Projeleri")
//  tırnaklama derdi olmadan geçer. Standart çıktı ve hata tek akışta,
//  satır satır onLine'a gelir (çağıran iş parçacığında). Derleyici, codesign,
//  zip ve curl çağrıları bunu kullanır.
// ══════════════════════════════════════════════════════════════════════════════
namespace Process {

struct Options {
    std::string workingDirectory;              // boşsa mevcut dizin
    std::function<void(const std::string&)> onLine;
    // Boşsa üst sürecin ortamı; doluysa çocuğun ortamının TAMAMI ("AD=değer").
    // (Windows'ta MSVC derleyicisi vcvars ortamıyla çalışır.)
    std::vector<std::string> environment;
};

// Komutu çalıştırır, bitmesini bekler. Dönen değer çıkış kodu; başlatılamazsa
// -1 (error doldurulur).
int run(const std::vector<std::string>& argv, const Options& options = {},
        std::string* error = nullptr);

// Kısayol: çıktıyı tek metin olarak döndürür (sondaki satır sonu atılır).
int capture(const std::vector<std::string>& argv, std::string& output,
            const std::vector<std::string>& environment = {});

} // namespace Process
