#include <Engine.h>

// ══════════════════════════════════════════════════════════════════════════════
//  BoxScript — Oyuncu kutuya YENİ değdiğinde çarpma sesi
//
//  Temas sürdükçe ses tekrar çalmaz; ayrılıp yeniden değince çalar.
// ══════════════════════════════════════════════════════════════════════════════
struct BoxScript : Script {
    bool touching = false;

    void onUpdate(float) override {
        const bool now = overlaps("Player");
        if (now && !touching) playSound("hit.wav");
        touching = now;
    }
};

MYENGINE_REGISTER_SCRIPT(BoxScript, "Box");
