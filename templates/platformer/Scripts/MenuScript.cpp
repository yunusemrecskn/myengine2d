#include <Engine.h>

// ══════════════════════════════════════════════════════════════════════════════
//  MenuScript — Başlangıç menüsü: onaylayınca bölüm başlar
//
//  "ui_accept" eylemi (Enter / Boşluk / gamepad A) bölüm sahnesini kararıp
//  açılarak yükler. Hangi sahneye gidileceği script'in alanıdır.
// ══════════════════════════════════════════════════════════════════════════════
struct MenuScript : Script {
    std::string firstLevel = "level1.json";

    void onUpdate(float) override {
        if (action("ui_accept").pressed()) loadScene(firstLevel, 0.6f);
    }
};

MYENGINE_REGISTER_SCRIPT(MenuScript, "Menu");
