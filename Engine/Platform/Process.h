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
//  zip ve curl çağrıları bunu kullanır. Windows'ta yalın adla verilen program
//  ("curl.exe") yalnız sistem klasörlerinde ve PATH'te aranır, çalışma
//  klasöründe aranmaz.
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

// Programı başlatır ve BEKLEMEZ: çağıran kapansa da çalışmaya devam eder
// (editörü yeniden başlatmak, oyunu ayrı pencerede açmak). Başlatılamazsa false.
bool launchDetached(const std::vector<std::string>& argv, std::string* error = nullptr);

// Süreç açılışında bir kez (Windows): DLL'ler ve yalın adla çağrılan
// programlar çalışma klasöründe aranmaz. Editörün çalışma klasörü açık
// projedir; projeye konmuş sahte bir DLL ya da "curl.exe" çalışmamalı.
// Diğer sistemlerde bir şey yapmaz.
void hardenSearchPaths();

// Bu sürecin kimliği (hata ayıklayıcıyı iliştirmek için; C2.8).
long currentId();
// Bu sürecin ortamı ("AD=değer"); Options::environment'a süzülerek verilir.
std::vector<std::string> currentEnvironment();

} // namespace Process
