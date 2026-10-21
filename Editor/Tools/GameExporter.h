#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>
#include "Audio/AudioMix.h"
#include "Core/ScreenFit.h"

// ══════════════════════════════════════════════════════════════════════════════
//  GameExporter — "Oyunu Dışa Aktar" (tek dosya oyun)
//
//  Endüstri motorlarının (Godot, GameMaker...) yaklaşımı: oyun için yeni bir
//  motor DERLENMEZ; motorla gelen hazır oyun çalıştırıcısı (MyEnginePlayer)
//  kopyalanır ve projenin içeriği ona eklenir:
//
//    macOS   Oyun.app (tek dosya gibi taşınır) + paylaşım için Oyun-macOS.zip
//              Contents/MacOS/Oyun                 çalıştırıcı (editörsüz)
//              Contents/Resources/game.pak         bütün varlıklar + açılış ayarı
//              Contents/Frameworks/GameScripts.dylib  projenin script'leri (Release)
//              Contents/Resources/AppIcon.icns     projenin ikonu (varsa)
//              Info.plist (ad, kimlik, sürüm), ad-hoc imza
//    Windows Oyun.exe (paket .exe'nin sonuna eklenir) + yanında DLL'ler
//
//  Varlıklar: proje kökündeki oyun dosyaları (json/tmj/png/wav/ttf/shader...)
//  klasör yapısını koruyarak pakete girer; build/, export/, .myengine/ gibi
//  klasörler ve kaynak kod girmez. Başlangıç sahnesi proje içinde olmalıdır.
// ══════════════════════════════════════════════════════════════════════════════

struct ExportOptions {
    // Boşsa geriye dönük uyumluluk için process çalışma dizini kullanılır.
    std::string projectRoot;
    std::string outDir   = "export/Oyunum";  // hedef klasör (göreli: proje köküne göre)
    std::string exeName  = "Oyunum";         // uygulama/dosya adı (uzantısız)
    std::string scene    = "level1.json";    // başlangıç sahnesi
    std::string title    = "Oyunum";         // pencere başlığı
    int  width  = 1600;
    int  height = 900;
    bool fullscreen = false;
    std::string version  = "1.0.0";          // oyunun sürümü
    std::string bundleId;                    // boşsa com.myengine.<ad>
    std::string icon;                        // proje içi PNG (boşsa motorun ikonu)
    std::string language = "auto";           // çeviri dili ("auto" = oyuncunun sistem dili)
    std::string renderer = "auto";           // çizim arka ucu ("auto", "metal", "opengl", "vulkan")
    std::string scriptUnits = "pixels";      // Script hız birimi ("pixels" / "meters")
    bool interpolation = true;               // fizik interpolasyonu (proje ayarı)
    AudioMix audio{};                        // ses veri yolları (proje ayarı)
    ScreenScaling screen{};                  // ekran ölçekleme (taban = width × height)
    int  windowWidth = 0, windowHeight = 0;  // açılış penceresi; 0 = taban
    bool zip = true;                         // macOS: paylaşım için .zip de üret
    bool atlas = true;                       // küçük sprite görsellerini atlasa paketle (C3.4b)
    // İlerleme ve derleme çıktısı (arka plan iş parçacığından çağrılabilir).
    std::function<void(const std::string&)> onLine;
};

struct ExportReport {
    std::filesystem::path app;     // oynanacak dosya (.app / .exe)
    std::filesystem::path zip;     // paylaşılacak dosya (boşsa yok)
    int           assets = 0;
    std::uint64_t packBytes = 0;
    bool          scripts = false; // script modülü eklendi
    int           atlasSprites = 0; // atlasa paketlenen görsel
    int           atlasPages = 0;
};

struct ProjectInfo;

class GameExporter {
public:
    // Projenin ayarlarından (project.json) dışa aktarma seçenekleri: oyun
    // penceresi, başlangıç sahnesi, çizim arka ucu, script hız birimi, fizik
    // interpolasyonu, ses yolları, ekran ölçekleme. Editörün dışa aktarma
    // penceresi ve komut satırı (--export) aynı kaynağı kullanır; pencere
    // kendi alanlarını sonra üstüne yazar.
    static ExportOptions optionsFromProject(const std::string& projectRoot, const ProjectInfo& info);

    // Başarıda true; summary insan-okur özet, err hata açıklaması alır.
    static bool run(const ExportOptions& opt, std::string& summary, std::string& err,
                    ExportReport* report = nullptr);

    // Pakete girecek varlıklar: (paketteki yol, diskteki dosya).
    static std::vector<std::pair<std::string, std::filesystem::path>>
    collectAssets(const std::filesystem::path& projectRoot,
                  const std::filesystem::path& excludeDir = {});

    // Çalışan yürütülebilirin platformdan bağımsız tam yolu.
    static std::string selfExePath();
    // Motorla gelen oyun çalıştırıcısı (macOS: MyEnginePlayer.app). Yoksa boş.
    static std::filesystem::path playerTemplate();

    // Klasörü içindekilerle birlikte zip'e yazar ("<klasör>/..." adlarıyla;
    // adlar UTF-8). Windows'un tar.exe'si sistem kod sayfası dışındaki
    // (Türkçe karakterli) yolları açamadığı için dış araç kullanılmaz.
    static bool writeZip(const std::filesystem::path& zip, const std::filesystem::path& folder,
                         std::string& error);
};
