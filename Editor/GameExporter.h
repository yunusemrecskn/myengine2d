#pragma once
#include <string>

// ══════════════════════════════════════════════════════════════════════════════
//  GameExporter — "Oyunu Dışa Aktar" (tek tıkla dağıtılabilir klasör)
//
//  Endüstri motorlarının (Godot, GameMaker...) kullandığı runtime-kopyalama
//  yaklaşımı: yeni bir exe DERLENMEZ — çalışan motor exe'sinin kendisi zaten
//  oyunun runtime'ıdır. Dışa aktarma şunları yapar:
//
//    1. Çalışan runtime'ı hedefe kopyalar: Windows .exe, Linux yürütülebilir,
//       macOS'ta ise bağımlılıkları ve Resources'ı içeren gerçek bir .app.
//    2. Exe'nin yanındaki .dll'leri kopyalar (Windows: SDL2.dll, glew32.dll).
//    3. Proje kökündeki OYUN VARLIKLARINI (json/tmj/png/wav/ttf...) klasör
//       yapısını koruyarak kopyalar — build/, vendor/, docs/ gibi geliştirme
//       klasörleri atlanır.
//    4. game_boot.json yazar: başlangıç sahnesi, pencere başlığı, çözünürlük,
//       tam ekran, menüyü atlama.
//
//  main.cpp açılışta game_boot.json görürse EDİTÖRÜ DEĞİL OYUNU başlatır —
//  aynı exe, iki kimlik. Kullanıcı klasörü zip'leyip dağıtır; oynayan kişi
//  exe'ye çift tıklar, oyun açılır. Editör asla açılmaz (boot dosyası kimlik
//  belirler, EDITOR_BUILD makrosuna bakılmaz).
// ══════════════════════════════════════════════════════════════════════════════

struct ExportOptions {
    // Boşsa geriye dönük uyumluluk için process çalışma dizini kullanılır.
    // Editör seçili proje kökünü açıkça geçirir; böylece panelde proje
    // değiştirmek dışa aktarmayı eski/motor dizinine bağlamaz.
    std::string projectRoot;
    std::string outDir   = "export/Oyunum";  // hedef klasör (göreli/mutlak)
    std::string exeName  = "Oyunum";         // exe adı (uzantısız)
    std::string scene    = "level1.json";    // başlangıç bölümü
    std::string title    = "Oyunum";         // pencere başlığı
    int  width  = 1600;
    int  height = 900;
    bool fullscreen = false;
};

class GameExporter {
public:
    // Başarıda true; summary insan-okur özet, err hata açıklaması alır.
    static bool run(const ExportOptions& opt,
                    std::string& summary, std::string& err);

    // Çalışan yürütülebilirin platformdan bağımsız tam yolu.
    static std::string selfExePath();
};
