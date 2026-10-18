#pragma once
#include "Core/SessionScope.h"
#include <filesystem>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  GameSession — tek bir oyun oturumu (Faz B9b)
//
//  Oyun, oturuma ait durumu değiştirir: sahne yığını, GameData değerleri,
//  rastgele tohum, girdi bağlamaları ve fare modu, dil, çalan sesler ve ana
//  ses düzeyi. Editör her Oynat'ta taze bir GameSession kurar; oturum
//  yıkılınca (Durdur) bunların hepsi Oynat'tan önceki haline döner ve oyundan
//  editöre ya da sonraki Oynat'a hiçbir şey sızmaz.
//
//  Kurulurken modüllerin beginSession()'ları sırayla çağrılır; bitişte ters
//  sırayla geri yüklenir: önce oyunun sahneleri (oturum hâlâ etkinken; script
//  onDestroy'ları oyunun durumunu görür), sonra sesler, girdi, dil, GameData
//  ve en son rastgele üreteç.
//
//  Süreç düzeyindeki durum (GPU, doku önbelleği, ses aygıtı, script modülü ve
//  kayıtlı script/sahne fabrikaları) oturuma ait değildir.
// ══════════════════════════════════════════════════════════════════════════════
class GameSession {
public:
    struct Options {
        // GameData::save klasörü (boşsa değişmez).
        std::filesystem::path saveDirectory;
    };

    explicit GameSession(const Options& options = {});
    ~GameSession();   // end()
    GameSession(const GameSession&) = delete;
    GameSession& operator=(const GameSession&) = delete;

    // Oturumu bitirir (bir kez): sahneler kapanır, durum geri gelir.
    void end();
    bool active() const { return !m_scopes.empty(); }

    // Editörün Duraklat düğmesi: oturumun seslerini dondurur / sürdürür.
    void setPaused(bool paused);
    bool paused() const { return m_paused; }

private:
    std::vector<SessionScope> m_scopes;
    bool m_paused = false;
};
