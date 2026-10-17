#include "Common.h"

// ══════════════════════════════════════════════════════════════════════════════
//  Düşmanlar
//
//  Shade (Gölge): uçan karanlık. Oyuncu yaklaşınca yol bulma ajanıyla
//  engellerin etrafından kovalar (yerçekimsiz karakter gövdesi: her yöne).
//  Yanan meşalelerin ve Işık Taşı'nın ışığından kaçar. Atılan oyuncu değerse
//  dağılır (çözülme shader'ı), atılmıyorsa oyuncuya hasar verir.
//
//  Beetle (Taş böcek): devriye gezer, duvarda ve uçurum kenarında döner.
//  Üstüne zıplanınca ezilir ve oyuncuyu sektirir; yandan değerse hasar verir.
// ══════════════════════════════════════════════════════════════════════════════
struct ShadeScript : Script {
    float aggro = 330.f;
    float speed = 105.f;

    void properties(ScriptProperties& p) override {
        p.add("aggro", aggro, 50.f, 1000.f, "Oyuncuyu fark etme uzaklığı (px)");
        p.add("speed", speed, 20.f, 400.f, "Kovalama hızı (px/sn)");
    }

    float t = 0.f, dying = -1.f, hitCooldown = 0.f;
    glm::vec2 home{ 0.f, 0.f };
    Entity eyes;
    bool chasing = false;

    void onCreate() override {
        addToGroup("golge");
        home = globalPosition();
        eyes = findChild("Gozler");
        t = Random::range(0.f, 6.f);
    }

    void onUpdate(float dt) override {
        t += dt;
        if (dying >= 0.f) { updateDying(dt); return; }
        hitCooldown -= dt;
        const sf::PlayerState& p = sf::player();
        const glm::vec2 pos = globalPosition();
        auto* agent = tryGet<NavigationAgentComponent>();

        // Işıktan kaçış: yanan meşale ya da Işık Taşı yakınsa ondan uzaklaş.
        glm::vec2 flee{ 0.f, 0.f };
        for (Entity e : findAllInGroup("isik")) {
            // Işık nesnenin kendisinde (meşale) ya da "Isik" çocuğunda (Işık Taşı).
            Entity src = e;
            const auto* l = reg().try_get<Light2DComponent>(e.getHandle());
            if (!l)
                for (const entt::entity c : Hierarchy::children(reg(), e.getHandle()))
                    if (const auto* tag = reg().try_get<TagComponent>(c); tag && tag->name == "Isik") {
                        src = Entity{ c, &world() };
                        l = reg().try_get<Light2DComponent>(c);
                    }
            if (!l || !l->enabled || l->energy <= 0.1f) continue;
            const glm::vec2 lp = sf::worldPos(*this, src);
            const float d = glm::distance(lp, pos);
            if (d < l->radius * 0.8f) flee += Math::normalizedOrZero(pos - lp) * (1.f - d / l->radius);
        }

        if (flee != glm::vec2(0.f)) {
            if (agent) { agent->followTarget.clear(); agent->stop(); }
            chasing = false;
            setVelocity(Math::normalizedOrZero(flee) * speed * 1.5f);
            moveAndSlide(dt);
        } else if (p.present && !p.dead && glm::distance(p.position, pos) < aggro) {
            if (agent && !chasing) { agent->followTarget = "Player"; agent->speed = speed; }
            chasing = true;
        } else {
            if (agent && chasing) { agent->followTarget.clear(); agent->stop(); }
            chasing = false;
            // Evinin çevresinde süzülür.
            const glm::vec2 target = home + glm::vec2(std::sin(t * 0.7f) * 30.f, std::sin(t * 1.3f) * 14.f);
            setVelocity((target - pos) * 2.f);
            moveAndSlide(dt);
        }

        // Görünüm: oyuncuya döner, gözler titrer.
        if (auto* s = sprite()) s->flipX = p.position.x < pos.x;
        if (eyes)
            if (auto* es = reg().try_get<SpriteComponent>(eyes.getHandle())) {
                es->flipX = p.position.x < pos.x;
                es->color.a = 0.75f + 0.25f * std::sin(t * 9.f);
            }

        // Temas
        if (sf::touchesPlayer(sf::boxAround(pos, { 15.f, 15.f }))) {
            if (p.dashing) dissolve();
            else if (hitCooldown <= 0.f) { hitCooldown = 0.6f; emit(sf::HurtPlayer{ 1, pos }); }
        }
    }

    void dissolve() {
        dying = 0.f;
        if (auto* agent = tryGet<NavigationAgentComponent>()) agent->stop();
        sf::burst(world(), globalPosition(), 30, { 0.75f, 0.45f, 1.f, 1.f }, { 0.2f, 0.05f, 0.35f, 0.f }, 200.f, 0.8f, 5.f, 30.f);
        sf::shake(*this, 4.f, 0.15f);
        playSound("sfx/shade_die.wav", 0.7f);
    }
    void updateDying(float dt) {
        dying += dt;
        const float k = std::min(1.f, dying / 0.6f);
        if (auto* m = tryGet<ShaderMaterialComponent>()) m->setParam("miktar", k);
        else if (auto* s = sprite()) s->color.a = 1.f - k;
        if (eyes)
            if (auto* es = reg().try_get<SpriteComponent>(eyes.getHandle())) es->color.a = 1.f - k;
        setVelocity({ 0.f, 40.f });
        moveAndSlide(dt);
        if (dying > 0.65f) destroy();
    }
};
MYENGINE_REGISTER_SCRIPT(ShadeScript, "Shade");

struct BeetleScript : Script {
    float speed = 55.f;
    int dir = -1;

    void properties(ScriptProperties& p) override {
        p.add("speed", speed, 0.f, 300.f, "Yürüme hızı (px/sn)");
        p.add("dir", dir, -1, 1, "Başlangıç yönü (-1 sol, 1 sağ)");
    }

    float t = 0.f, dead = -1.f, hitCooldown = 0.f;

    void onCreate() override {
        addToGroup("bocek");
        if (dir == 0) dir = -1;
    }

    void onUpdate(float dt) override {
        t += dt;
        if (dead >= 0.f) {
            dead += dt;
            if (auto* s = sprite()) s->color.a = std::max(0.f, 1.f - (dead - 0.8f) / 0.5f);
            if (dead > 1.3f) destroy();
            return;
        }
        hitCooldown -= dt;
        auto* cb = character();
        if (!cb) return;
        cb->velocity.x = static_cast<float>(dir) * speed;
        moveAndSlide(dt);

        // Duvar ya da uçurum: dön.
        const glm::vec2 pos = globalPosition();
        bool turn = cb->onWall && cb->wallNormal.x * static_cast<float>(dir) < 0.f;
        if (cb->onFloor && !turn) {
            const glm::vec2 from = pos + glm::vec2(static_cast<float>(dir) * 16.f, -6.f);
            const auto hit = Physics::raycastIgnoring(world(), from, from + glm::vec2(0.f, -26.f), entity,
                                                      CollisionLayer::Default | CollisionLayer::Ground);
            if (!hit) turn = true;
        }
        if (turn) dir = -dir;
        if (auto* s = sprite()) s->flipX = dir < 0;

        // Temas: üstten → ezilir; yandan → hasar.
        const sf::PlayerState& p = sf::player();
        if (sf::touchesPlayer(sf::boxAround(pos + glm::vec2(0.f, -2.f), { 18.f, 11.f }))) {
            if (p.velocity.y < 60.f && p.position.y - 14.f > pos.y) squash();
            else if (hitCooldown <= 0.f) { hitCooldown = 0.6f; emit(sf::HurtPlayer{ 1, pos }); }
        }
    }

    void squash() {
        dead = 0.f;
        emit(sf::BouncePlayer{ 560.f });
        if (auto* anim = tryGet<SpriteAnimationComponent>()) { anim->playing = false; anim->frameCount = 5; anim->currentFrame = 4; }
        if (auto* s = sprite()) {
            s->uvOffset = { 4.f / 5.f, 0.f };
            s->uvSize = { 1.f / 5.f, 1.f };
        }
        remove<SpriteAnimationComponent>();
        if (auto* cb = character()) cb->velocity = { 0.f, 0.f };
        sf::burst(world(), globalPosition(), 14, { 0.5f, 1.f, 0.9f, 1.f }, { 0.1f, 0.4f, 0.5f, 0.f }, 150.f, 0.5f, 4.f);
        sf::shake(*this, 3.f, 0.12f);
        playSound("sfx/stomp.wav", 0.7f);
    }
};
MYENGINE_REGISTER_SCRIPT(BeetleScript, "Beetle");
