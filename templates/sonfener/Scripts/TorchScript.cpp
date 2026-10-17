#include "Common.h"

// ══════════════════════════════════════════════════════════════════════════════
//  Torch — meşale: kontrol noktası
//
//  Oyuncu değince yanar: ışığı açılır, alevi belirir, ilerleme kaydedilir.
//  Yanan meşale "isik" grubuna girer; Gölgeler bu gruptaki ışıklardan kaçar.
//  Meşalenin adı kontrol noktasının kimliğidir (bölümde tekil olmalı).
// ══════════════════════════════════════════════════════════════════════════════
struct TorchScript : Script {
    bool lit = false;
    float t = 0.f, ignite = 0.f;
    Entity flame, halo;

    void onCreate() override {
        addToGroup("mesale");
        flame = findChild("Alev");
        halo = findChild("Hale");
        t = Random::range(0.f, 10.f);
        setLit(sf::listHas(sf::key::lit, name()));
    }

    void onUpdate(float dt) override {
        t += dt;
        if (!lit) {
            if (sf::touchesPlayer(sf::boxAround(globalPosition() + glm::vec2(0.f, -14.f), { 20.f, 30.f }))) light();
            return;
        }
        ignite = std::max(0.f, ignite - dt * 1.5f);
        if (auto* l = tryGet<Light2DComponent>()) {
            l->energy = 1.4f + std::sin(t * 11.f) * 0.07f + std::sin(t * 27.f) * 0.04f + ignite * 1.5f;
            l->radius = 300.f + std::sin(t * 7.f) * 6.f + ignite * 120.f;
        }
    }

    void light() {
        setLit(true);
        ignite = 1.f;
        sf::listAdd(sf::key::lit, name());
        emit(sf::CheckpointLit{ name() });
        sf::burst(world(), globalPosition(), 26,
                  { 1.f, 0.85f, 0.4f, 1.f }, { 1.f, 0.3f, 0.05f, 0.f }, 140.f, 0.9f, 4.f, 60.f);
        playSound("sfx/torch.wav", 0.7f);
    }

    void setLit(bool on) {
        lit = on;
        if (auto* l = tryGet<Light2DComponent>()) l->enabled = on;
        for (Entity e : { flame, halo })
            if (e)
                if (auto* s = reg().try_get<SpriteComponent>(e.getHandle())) s->color.a = on ? (e == halo ? 0.35f : 1.f) : 0.f;
        if (on) addToGroup("isik");
    }
};
MYENGINE_REGISTER_SCRIPT(TorchScript, "Torch");
