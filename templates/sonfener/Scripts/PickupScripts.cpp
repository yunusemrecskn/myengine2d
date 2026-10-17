#include "Common.h"

// ══════════════════════════════════════════════════════════════════════════════
//  Spark (kıvılcım) ve Ember (kor) — toplanabilirler
//
//  Kıvılcım: bölümün "skoru"; yakındaki oyuncuya doğru çekilir (mıknatıs).
//  Kor: bir alev geri verir; alevler zaten doluysa toplanmaz (kaynak olarak
//  saklanır). İkisi de adıyla kaydedilir: ölüp dönünce yeniden çıkmazlar.
// ══════════════════════════════════════════════════════════════════════════════
struct SparkScript : Script {
    glm::vec2 home{ 0.f, 0.f };
    float t = 0.f;
    bool pulled = false;

    void onCreate() override {
        if (sf::listHas(sf::key::collected, name())) { destroy(); return; }
        addToGroup("kivilcim");
        home = globalPosition();
        t = Random::range(0.f, 6.28f);
    }

    void onUpdate(float dt) override {
        t += dt;
        const sf::PlayerState& p = sf::player();
        const float d = p.present && !p.dead ? glm::distance(p.position, globalPosition()) : 1e9f;
        if (d < 80.f) pulled = true;
        if (pulled && p.present) {
            setGlobalPosition(sf::damp(globalPosition(), p.position, 9.f, dt));
        } else {
            setGlobalPosition(home + glm::vec2(0.f, std::sin(t * 2.6f) * 4.f));
        }
        if (d < 22.f) collect();
    }

    void collect() {
        sf::listAdd(sf::key::collected, name());
        emit(sf::SparkCollected{});
        sf::burst(world(), globalPosition(), 10, { 1.f, 0.95f, 0.6f, 1.f }, { 1.f, 0.6f, 0.1f, 0.f }, 110.f, 0.45f, 3.f, 0.f);
        playSound("sfx/spark.wav", 0.45f);
        destroy();
    }
};
MYENGINE_REGISTER_SCRIPT(SparkScript, "Spark");

struct EmberScript : Script {
    glm::vec2 home{ 0.f, 0.f };
    float t = 0.f;

    void onCreate() override {
        if (sf::listHas(sf::key::collected, name())) { destroy(); return; }
        home = globalPosition();
    }

    void onUpdate(float dt) override {
        t += dt;
        setGlobalPosition(home + glm::vec2(0.f, std::sin(t * 2.f) * 5.f));
        const sf::PlayerState& p = sf::player();
        if (!sf::touchesPlayer(sf::boxAround(globalPosition(), { 12.f, 14.f }))) return;
        if (p.flames >= 3) return;   // alevler doluysa yerinde kalır
        sf::listAdd(sf::key::collected, name());
        emit(sf::HealPlayer{ 1 });
        emit(sf::Toast{ "BILDIRIM_KOR" });
        sf::burst(world(), globalPosition(), 24, { 1.f, 0.7f, 0.3f, 1.f }, { 1.f, 0.2f, 0.05f, 0.f }, 150.f, 0.8f, 5.f, 80.f);
        playSound("sfx/heal.wav", 0.7f);
        destroy();
    }
};
MYENGINE_REGISTER_SCRIPT(EmberScript, "Ember");
