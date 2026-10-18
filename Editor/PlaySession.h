#pragma once
#include "Platform/InputMap.h"

// ══════════════════════════════════════════════════════════════════════════════
//  PlaySession — editörde tek bir Oynat oturumu
//
//  Oyun, süreç genelindeki durumu değiştirebilir: ana ses düzeyi, girdi
//  eylemleri (InputMap::bind…), fare yakalama, rastgele tohum, çalan sesler.
//  Bunlar editöre ve sonraki Oynat'a sızmasın diye EditorApp Oynat'ta bir
//  PlaySession kurar; oturum yıkılınca (Durdur) her şey Oynat'tan önceki
//  haline döner. Oyun sahneleri oturumdan ÖNCE kapatılmalıdır.
//
//  Oturum sürerken editörün Duraklat düğmesi setPaused ile sesi de dondurur.
// ══════════════════════════════════════════════════════════════════════════════
class PlaySession {
public:
    PlaySession();
    ~PlaySession();
    PlaySession(const PlaySession&) = delete;
    PlaySession& operator=(const PlaySession&) = delete;

    void setPaused(bool paused);
    bool paused() const { return m_paused; }

private:
    float              m_masterVolume = 1.f;
    InputMap::Snapshot m_inputMap;
    bool               m_paused = false;
};
