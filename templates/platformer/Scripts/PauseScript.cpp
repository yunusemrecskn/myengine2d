#include <Engine.h>

// ══════════════════════════════════════════════════════════════════════════════
//  PauseScript — Duraklatma ekranı (bölümün ÜSTÜNE açılan sahne)
//
//  "pause" eylemi (ESC / gamepad Start) ekranı kapatır ve bölüm kaldığı
//  yerden sürer; Q menüye döner (bölüm de kapanır).
// ══════════════════════════════════════════════════════════════════════════════
struct PauseScript : Script {
    void onUpdate(float) override {
        if (action("pause").pressed()) popScene();
        else if (Input::isKeyPressed(SDLK_q)) loadScene("Menu.json", 0.4f);
    }
};

MYENGINE_REGISTER_SCRIPT(PauseScript, "Pause");
