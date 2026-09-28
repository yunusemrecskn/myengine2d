#include <Engine.h>

// ══════════════════════════════════════════════════════════════════════════════
//  DeathZoneScript — Oyuncu bu bölgeye düşerse oyun kaybedilir
//
//  Seviyenin altındaki görünmez sensöre takılır. Değme anında kayıp sesi,
//  kamera sarsıntısı ve kararma geçişiyle sonuç sahnesine gidilir.
// ══════════════════════════════════════════════════════════════════════════════
struct DeathZoneScript : Script {
    bool triggered = false;

    void onUpdate(float) override {
        if (triggered || !overlaps("Player")) return;
        triggered = true;
        GameData::setBool("won", false);
        playSound("lose.wav");
        shakeCamera(8.f, 0.3f);
        loadScene("GameOver.json", 0.8f);
    }
};

MYENGINE_REGISTER_SCRIPT(DeathZoneScript, "DeathZone");
