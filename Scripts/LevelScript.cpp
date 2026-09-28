#include <Engine.h>

// ══════════════════════════════════════════════════════════════════════════════
//  LevelScript — Bölümün yöneticisi (sahnedeki "Level" entity'sinde)
//
//  • Bölüm başlarken skoru sıfırlar ve toplam para sayısını GameData'ya yazar
//    (HUD ve sonuç ekranı buradan okur).
//  • "pause" eylemi (ESC / gamepad Start) duraklatma sahnesini ÜSTE açar;
//    bölüm donar, Pause kapanınca kaldığı yerden sürer.
// ══════════════════════════════════════════════════════════════════════════════
struct LevelScript : Script {
    void onCreate() override {
        GameData::setInt("coins", 0);
        GameData::setBool("won", false);
        GameData::setInt("coinsTotal", static_cast<int>(findAll("Coin").size()));
    }

    void onUpdate(float) override {
        if (action("pause").pressed()) pushScene("Pause.json");
    }
};

MYENGINE_REGISTER_SCRIPT(LevelScript, "Level");
