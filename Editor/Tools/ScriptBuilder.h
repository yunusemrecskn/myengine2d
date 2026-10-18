#pragma once
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  ScriptBuilder — projenin C++ script'lerini derler (CMake gerekmez)
//
//  <proje>/Scripts/**/*.cpp → <proje>/.myengine/build/<yapı>/GameScripts.dylib
//
//  Derleyici doğrudan çağrılır (macOS: Xcode Komut Satırı Araçları'nın
//  clang++'ı). Başlıklar ve bayraklar motorun "script SDK"sından gelir:
//  geliştirmede kaynak ağacı (CMake'in yazdığı script_sdk.txt), paketlenmiş
//  uygulamada Resources/engine/sdk. Böylece son kullanıcı motorun kaynak
//  kodu olmadan kendi script'lerini yazar.
//
//  Artımlı: yalnız kaynağı ya da include ettiği bir başlık değişen dosyalar
//  yeniden derlenir (derleyicinin -MD bağımlılık dosyaları); bayraklar ya da
//  derleyici değişirse hepsi. Dosyalar paralel derlenir.
//
//  Modül motor sembollerini çalışan uygulamadan alır (editör ve dışa
//  aktarılan oyun motoru dışa açık sembollerle içerir).
// ══════════════════════════════════════════════════════════════════════════════
namespace ScriptBuilder {

enum class Config { Debug, Release };

struct Sdk {
    std::filesystem::path   file;             // okunduğu dosya
    std::string             version;
    std::string             std = "c++17";
    std::string             deploymentTarget; // macOS: -mmacosx-version-min
    std::vector<std::string> archs;           // macOS: -arch (boşsa derleyicinin varsayılanı)
    std::vector<std::string> includeDirs;     // -I
    std::vector<std::string> systemDirs;      // -isystem
    std::vector<std::string> defines;         // -D
    std::vector<std::string> options;         // ek derleme bayrakları (MSVC: /MD gibi)
    std::vector<std::string> linkOptions;
    std::vector<std::string> libs;            // bağlanacak kütüphaneler (Windows: .lib)
};

struct Toolchain {
    std::string compiler;   // mutlak yol (clang++ / cl.exe)
    std::string linker;     // MSVC: link.exe (clang'da derleyici bağlar)
    std::string sysroot;    // macOS SDK
    std::string version;    // "Apple clang version 17..." / "Microsoft (R) C/C++ ..."
    bool        msvc = false;
    std::vector<std::string> environment;   // MSVC: vcvars64 ortamı
};

// SDK dosyasının yeri ve okunması. Bulunamazsa false + error.
std::filesystem::path sdkFile();
bool loadSdk(Sdk& out, std::string& error);
// Satır biçimi (test ve paketleme için): "anahtar değer" satırları.
bool parseSdk(const std::string& text, const std::filesystem::path& baseDir, Sdk& out,
              std::string& error);

// Derleyiciyi bulur (sonuç önbelleğe alınır; bulunamazsa her çağrıda yeniden
// denenir — kullanıcı kurulumdan sonra editörü kapatmak zorunda kalmaz).
bool findToolchain(Toolchain& out, std::string& error);
// macOS: Xcode Komut Satırı Araçları kurulum penceresini açar; Windows:
// Visual Studio Build Tools indirme sayfasını açar.
void requestToolchainInstall();
// Derleyici kurulumunu anlatan kısa metin (platforma göre).
const char* toolchainHint();
// Bu platformda script derlenebilir mi (uygulama modül yükleyebiliyor mu)?
bool supported();

// Projedeki script kaynakları (Scripts/ altında, köke göreli değil mutlak).
std::vector<std::filesystem::path> findSources(const std::filesystem::path& projectRoot);
std::filesystem::path buildDirectory(const std::filesystem::path& projectRoot, Config config);
std::filesystem::path defaultModulePath(const std::filesystem::path& projectRoot, Config config);
// Modül dosyasının adı (GameScripts.dylib / .dll / .so).
const char* moduleFileName();

struct Request {
    std::filesystem::path projectRoot;
    Config                config = Config::Debug;
    std::filesystem::path output;            // boşsa defaultModulePath
    std::vector<std::string> archs;          // boşsa SDK'nınki
};

struct Result {
    bool ok = false;
    bool noScripts = false;        // projede .cpp yok (modül de yok)
    bool toolchainMissing = false;
    int  sourceCount = 0;
    int  compiled = 0;             // bu derlemede derlenen dosya sayısı
    std::vector<std::filesystem::path> compiledSources;   // derlenmeye çalışılan kaynaklar
    bool linked = false;
    std::filesystem::path module;
    std::string error;             // kısa özet (ilk hata satırı)
};

using LineSink = std::function<void(const std::string&)>;

// Derler (bloklar; arka plan iş parçacığında çağrılır). Satırlar sink'e
// proje köküne göreli yollarla gelir: "Scripts/Oyuncu.cpp:12:5: error: ...".
Result build(const Request& request, const LineSink& sink = {});

// Hiçbir şey derlemeden: modül güncel mi? (Proje açılırken beklemeden yüklemek için.)
bool upToDate(const Request& request);

// ── Hata konumları (kod editöründe satır işaretleri) ────────────────────────
struct Diagnostic {
    enum class Severity { Error, Warning, Note };
    std::filesystem::path file;    // mutlak (proje köküne göre çözülmüş) ya da boş
    int line = 0;                  // 1 tabanlı; 0: konumsuz (bağlayıcı)
    int column = 0;                // 1 tabanlı; 0: bilinmiyor
    Severity severity = Severity::Error;
    std::string message;           // "use of undeclared identifier 'x'"
    // Hata başka bir dosyadaysa (script'in başlığı, motor başlığı): onu
    // içeren proje dosyasındaki konum ("In file included from", "requested here").
    std::filesystem::path originFile;
    int originLine = 0, originColumn = 0;
};

// Derleyici satırı → konum: "Scripts/Oyuncu.cpp:12:5: error: ..." (clang ve
// ortak biçime çevrilmiş MSVC "error C2065: ..."). Göreli yol projectRoot'a
// göre çözülür. Not satırları Severity::Note olur. Konum yoksa false.
bool parseDiagnostic(const std::string& line, const std::filesystem::path& projectRoot,
                     Diagnostic& out);
// Satır listesinden konumlu hatalar; notlar bir önceki hatanın iletisine eklenir.
std::vector<Diagnostic> parseDiagnostics(const std::vector<std::string>& lines,
                                         const std::filesystem::path& projectRoot);

// Kaydedilmemiş metni derlemeden denetler: derleyici yalnız sözdizimi ve
// anlam denetimi yapar (nesne/modül üretmez). Bloklar (arka planda çağrılır).
struct CheckResult {
    bool ran = false;              // derleyici çalıştı (sonuç geçerli)
    bool toolchainMissing = false;
    std::vector<Diagnostic> diagnostics;   // source dosyasındakiler ve diğerleri
    std::string error;
};
CheckResult checkSyntax(const std::filesystem::path& projectRoot,
                        const std::filesystem::path& source, const std::string& text);

// Modülün derlendiği motor sürümü (modülün yanındaki engine.txt; yoksa boş).
// Başka bir motor sürümüyle derlenmiş modül yüklenmemelidir (ABI değişmiş olabilir).
std::string moduleEngineVersion(const std::filesystem::path& module);
void writeModuleEngineVersion(const std::filesystem::path& module);
// Modül var ve bu motorla derlenmiş mi?
bool moduleCompatible(const std::filesystem::path& module);

} // namespace ScriptBuilder
