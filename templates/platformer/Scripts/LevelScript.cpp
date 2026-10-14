#include <Engine.h>

// ══════════════════════════════════════════════════════════════════════════════
//  LevelScript — Bölümün yöneticisi (sahnedeki "Level" entity'sinde)
//
//  • Bölüm başlarken skoru sıfırlar ve toplam para sayısını GameData'ya yazar
//    (HUD ve sonuç ekranı buradan okur). Paralar sahnede "coin" grubundadır:
//    adları farklıdır (Coin, Coin 2...), grup hepsini birlikte bulur.
//  • "pause" eylemi (ESC / gamepad Start) duraklatma sahnesini ÜSTE açar;
//    bölüm donar, Pause kapanınca kaldığı yerden sürer.
// ══════════════════════════════════════════════════════════════════════════════
struct LevelScript : Script {
    void onCreate() override {
        GameData::setInt("coins", 0);
        GameData::setBool("won", false);
        GameData::setInt("coinsTotal", static_cast<int>(findAllInGroup("coin").size()));
    }

    void onUpdate(float) override {
        if (action("pause").pressed()) pushScene("Pause.json");
    }
};

MYENGINE_REGISTER_SCRIPT(LevelScript, "Level");
