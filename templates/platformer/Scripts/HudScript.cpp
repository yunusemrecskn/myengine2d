#include <Engine.h>
#include <string>

// ══════════════════════════════════════════════════════════════════════════════
//  HudScript — Ekrana sabit para sayacı ("Coins: 3 / 5")
//
//  Ekrana sabit (screenSpace) bir Text entity'sine takılır; kamera hareket etse
//  de köşede durur. Değerleri GameData'dan okur.
// ══════════════════════════════════════════════════════════════════════════════
struct HudScript : Script {
    int shownCoins = -1, shownTotal = -1;

    void onUpdate(float) override {
        auto* text = tryGet<TextComponent>();
        if (!text) return;
        const int coins = GameData::getInt("coins");
        const int total = GameData::getInt("coinsTotal");
        if (coins == shownCoins && total == shownTotal) return;   // değişmediyse dokunma
        shownCoins = coins;
        shownTotal = total;
        text->text = "Coins: " + std::to_string(coins) + " / " + std::to_string(total);
    }
};

MYENGINE_REGISTER_SCRIPT(HudScript, "Hud");
