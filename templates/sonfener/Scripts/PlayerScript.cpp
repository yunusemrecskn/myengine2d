#include "Common.h"
#include <deque>

// ══════════════════════════════════════════════════════════════════════════════
//  Player — fener bekçisi
//
//  Kontrol hissi için kullanılan teknikler:
//   • İvmeli koşu: yerde hızlı döner, havada biraz daha az söz geçer.
//   • Değişken zıplama: tuş erken bırakılırsa zıplama kısalır; tepede kısa
//     bir süzülme, düşerken ağır yerçekimi (kararlı, okunur zıplama eğrisi).
//   • Coyote time + zıplama tamponu: kenardan geç basılan ya da yere değmeden
//     erken basılan zıplama yine kabul edilir.
//   • Duvar: duvara doğru basarken yavaş kayar, duvardan zıplar.
//   • Atılma: 8 yön, havada bir hak; yere ya da duvara değince dolar. Atılan
//     fener parlar ve değdiği Gölgeleri dağıtır.
//
//  Görsel ayrı bir çocuk nesnededir (Gorsel): ezilip uzama yalnız sprite'ı
//  ölçekler, çarpışma kapsülü değişmez. Fener çocuğu ışığı taşır; ışığın
//  yarıçapı kalan aleve göre küçülür (fener = can).
// ══════════════════════════════════════════════════════════════════════════════
namespace {
constexpr int kFrames = 15;
enum Frame { Idle0 = 0, Idle1 = 1, Run0 = 2, Jump = 8, Fall = 9, Wall = 10, Dash = 11,
             Hurt = 12, Land = 13, Blink = 14 };
constexpr int kScarfPoints = 6;
}

struct PlayerScript : Script {
    // ── Ayarlar (Inspector'da canlı değiştirilebilir) ───────────────────
    float runSpeed = 270.f;
    float groundAccel = 2600.f;
    float groundDecel = 3200.f;
    float airAccel = 1900.f;
    float jumpSpeed = 700.f;
    float fallGravity = 1.75f;
    float maxFall = 920.f;
    float wallSlideSpeed = 120.f;
    float wallJumpX = 330.f;
    float wallJumpY = 650.f;
    float dashSpeed = 660.f;
    float dashTime = 0.15f;
    int   maxFlames = 3;

    void properties(ScriptProperties& p) override {
        p.add("runSpeed", runSpeed, 50.f, 600.f, "Koşu hızı (px/sn)");
        p.add("jumpSpeed", jumpSpeed, 200.f, 1400.f, "Zıplama hızı (px/sn)");
        p.add("fallGravity", fallGravity, 1.f, 4.f, "Düşerken yerçekimi çarpanı");
        p.add("dashSpeed", dashSpeed, 200.f, 1400.f, "Atılma hızı (px/sn)");
        p.add("dashTime", dashTime, 0.05f, 0.5f, "Atılma süresi (sn)");
        p.add("maxFlames", maxFlames, 1, 6, "Alev (can) sayısı");
    }

    // ── Durum ───────────────────────────────────────────────────────────
    static constexpr float kCoyote = 0.10f;
    static constexpr float kBuffer = 0.12f;
    static constexpr float kWallCoyote = 0.08f;
    float coyoteT = 0.f, bufferT = 0.f, wallCoyoteT = 0.f, controlLockT = 0.f;
    float dashT = 0.f, dashCooldownT = 0.f, invulnT = 0.f, hurtT = 0.f, respawnT = -1.f;
    float airTime = 0.f, lifeTime = 0.f, safeTimer = 0.f, idleTimer = 0.f, blinkT = 0.f;
    float flare = 0.f;            // atılma parlaması (0..1)
    float lastRespawn = -100.f;
    glm::vec2 startPos{ 0.f, 0.f };
    float landSquash = 0.f;       // iniş/zıplama ezilmesi (-1 uzar, +1 ezilir)
    float lanternAngle = 0.f, lanternSpin = 0.f;
    bool  canDash = true, jumpCut = false, wasOnFloor = false, dead = false, locked = false;
    int   facing = 1, lastWallDir = 0, flames = 3;
    glm::vec2 dashDir{ 1.f, 0.f };
    glm::vec2 respawnAt{ 0.f, 0.f };
    std::deque<std::pair<float, glm::vec2>> safeHistory;
    glm::vec2 scarf[kScarfPoints];
    glm::vec2 scarfPrev[kScarfPoints];

    Entity visual, lantern, scarfLine, trail, dust;

    void onCreate() override {
        addToGroup("player");
        sf::ensureInput();
        visual = findChild("Gorsel");
        lantern = findChild("Fener");
        scarfLine = findChild("Atki");
        trail = findChild("Iz");
        dust = findChild("Toz");
        flames = maxFlames;
        const glm::vec2 p = globalPosition();
        for (int i = 0; i < kScarfPoints; ++i) scarf[i] = scarfPrev[i] = p + glm::vec2(-4.f * i, 10.f);
        safeHistory.push_back({ 0.f, p });
        startPos = p;

        on<sf::HurtPlayer>([this](const sf::HurtPlayer& e) { hurt(e); });
        on<sf::BouncePlayer>([this](const sf::BouncePlayer& e) { bounce(e.speed); });
        on<sf::HealPlayer>([this](const sf::HealPlayer& e) {
            flames = std::min(maxFlames, flames + e.amount);
            emit(sf::FlamesChanged{ flames, maxFlames });
        });
        on<sf::LockPlayer>([this](const sf::LockPlayer& e) {
            locked = e.locked;
            if (locked) { dashT = 0.f; setVelocity({ 0.f, 0.f }); }
        });
        publish();
        emit(sf::FlamesChanged{ flames, maxFlames });
    }

    void onDestroy() override { sf::player().present = false; }

    // ── Kare ────────────────────────────────────────────────────────────
    void onUpdate(float dt) override {
        dt = std::min(dt, 1.f / 30.f);
        lifeTime += dt;
        auto* cb = character();
        if (!cb) return;

        if (dead) { updateDead(dt, *cb); publish(); return; }
        if (respawnT >= 0.f) { updateRespawn(dt, *cb); publish(); return; }

        tickTimers(dt);
        const bool onFloor = cb->onFloor;
        float inputX = locked ? 0.f : axis("move_left", "move_right");
        float inputY = locked ? 0.f : axis("move_down", "move_up");
        if (std::abs(inputX) < 0.3f) inputX = 0.f;
        if (std::abs(inputY) < 0.3f) inputY = 0.f;

        // Zemin, duvar ve haklar
        if (onFloor) {
            coyoteT = kCoyote;
            if (dashT <= 0.f) canDash = true;
        }
        int wallDir = 0;   // -1 solda duvar, +1 sağda duvar
        if (!onFloor && cb->onWall) wallDir = cb->wallNormal.x > 0.f ? -1 : 1;
        if (wallDir != 0) { wallCoyoteT = kWallCoyote; lastWallDir = wallDir; }
        if (!locked && action("jump").pressed()) bufferT = kBuffer;

        glm::vec2 v = cb->velocity;

        // ── Atılma ──────────────────────────────────────────────────────
        if (!locked && action("dash").pressed() && canDash && dashCooldownT <= 0.f) startDash(inputX, inputY, v);
        if (dashT > 0.f) {
            dashT -= dt;
            v = dashDir * dashSpeed;
            cb->gravityScale = 0.f;
            if (dashT <= 0.f || (cb->onWall && std::abs(dashDir.x) > 0.5f)) endDash(v);
            cb->velocity = v;
            moveAndSlide(dt);
            afterMove(dt, *cb, inputX);
            return;
        }

        // ── Yatay hareket ───────────────────────────────────────────────
        const float target = inputX * runSpeed;
        float accel;
        if (onFloor) accel = (target != 0.f && (v.x == 0.f || (target > 0.f) == (v.x > 0.f))) ? groundAccel : groundDecel;
        else accel = airAccel;
        if (controlLockT > 0.f) accel *= 0.25f;   // duvar zıplamasından hemen sonra yön kilidi
        v.x = sf::approach(v.x, target, accel * dt);

        // ── Zıplama ─────────────────────────────────────────────────────
        if (bufferT > 0.f) {
            if (coyoteT > 0.f) {
                v.y = jumpSpeed + std::max(0.f, cb->platformVelocity.y);
                coyoteT = 0.f; bufferT = 0.f; jumpCut = true;
                landSquash = -0.35f;
                puff(8);
                playSound("sfx/jump.wav", 0.55f);
            } else if (wallCoyoteT > 0.f && lastWallDir != 0) {
                v.x = -lastWallDir * wallJumpX;
                v.y = wallJumpY;
                facing = -lastWallDir;
                controlLockT = 0.16f;
                wallCoyoteT = 0.f; bufferT = 0.f; jumpCut = true;
                landSquash = -0.3f;
                puff(6, glm::vec2(lastWallDir * 10.f, 0.f));
                playSound("sfx/jump.wav", 0.5f);
            }
        }
        // Tuş bırakılınca yükseliş kesilir (değişken zıplama).
        if (jumpCut && v.y > 0.f && !action("jump").held()) { v.y *= 0.45f; jumpCut = false; }
        if (v.y <= 0.f) jumpCut = false;

        // ── Yerçekimi şekli ─────────────────────────────────────────────
        float g = 1.f;
        if (v.y < 0.f) g = fallGravity;
        else if (std::abs(v.y) < 70.f && action("jump").held()) g = 0.55f;   // tepede süzülme
        cb->gravityScale = g;

        // Duvarda kayma
        const bool wallSlide = wallDir != 0 && inputX * static_cast<float>(wallDir) > 0.f && v.y < 0.f;
        if (wallSlide) {
            v.y = std::max(v.y, -wallSlideSpeed);
            if (static_cast<int>(lifeTime * 20.f) % 3 == 0) puff(1, glm::vec2(wallDir * 9.f, 6.f));
        }
        v.y = std::max(v.y, -maxFall);
        if (inputX != 0.f && controlLockT <= 0.f) facing = inputX > 0.f ? 1 : -1;

        cb->velocity = v;
        moveAndSlide(dt);
        afterMove(dt, *cb, inputX, wallSlide);
    }

    // ── Atılma ──────────────────────────────────────────────────────────
    void startDash(float inputX, float inputY, glm::vec2& v) {
        glm::vec2 dir{ inputX, inputY };
        if (dir.x == 0.f && dir.y == 0.f) dir.x = static_cast<float>(facing);
        dashDir = glm::normalize(dir);
        dashT = dashTime;
        canDash = false;
        flare = 1.f;
        landSquash = -0.4f;
        v = dashDir * dashSpeed;
        if (trail) setEmittingOf(trail, true);
        sf::shake(*this, 3.f, 0.12f);
        playSound("sfx/dash.wav", 0.6f);
    }
    void endDash(glm::vec2& v) {
        dashT = 0.f;
        dashCooldownT = 0.12f;
        v *= 0.42f;
        if (dashDir.y > 0.f) v.y *= 0.7f;
        if (trail) setEmittingOf(trail, false);
    }

    // ── Hareket sonrası: iniş, güvenli nokta, görsel ────────────────────
    void afterMove(float dt, CharacterBodyComponent& cb, float inputX, bool wallSlide = false) {
        const bool onFloor = cb.onFloor;
        if (!onFloor) airTime += dt;
        if (onFloor && !wasOnFloor && airTime > 0.12f) {
            const float impact = std::min(1.f, airTime / 0.8f);
            landSquash = 0.25f + 0.3f * impact;
            puff(4 + static_cast<int>(impact * 8.f));
            if (impact > 0.75f) sf::shake(*this, 2.5f, 0.1f);
            playSound("sfx/land.wav", 0.35f + 0.3f * impact);
        }
        if (onFloor) airTime = 0.f;
        wasOnFloor = onFloor;

        // Son güvenli zemin (diken/çukurdan dönüş noktası): hareketli
        // platformda değil, hasar sonrasında değil.
        safeTimer -= dt;
        if (onFloor && cb.platformVelocity == glm::vec2(0.f) && hurtT <= 0.f && safeTimer <= 0.f &&
            !onUnsafeFloor()) {
            safeTimer = 0.1f;
            safeHistory.push_back({ lifeTime, globalPosition() });
            while (safeHistory.size() > 40) safeHistory.pop_front();
        }
        updateVisual(dt, cb, inputX, wallSlide);
        publish();
    }

    // ── Hasar, ölüm, dönüş ──────────────────────────────────────────────
    void hurt(const sf::HurtPlayer& e) {
        if (dead || respawnT >= 0.f) return;
        // Dokunulmazlık yalnız sıradan darbeleri yutar: tuzak dönüşü ve
        // öldürücü hasar (yükselen lav) her zaman işler.
        const bool lethal = e.amount >= maxFlames;
        if (invulnT > 0.f && !e.respawn && !lethal) return;
        flames -= e.amount;
        emit(sf::FlamesChanged{ std::max(0, flames), maxFlames });
        invulnT = 1.3f;
        hurtT = 0.35f;
        dashT = 0.f;
        if (trail) setEmittingOf(trail, false);
        sf::shake(*this, 7.f, 0.3f);
        playSound("sfx/hurt.wav", 0.7f);
        const glm::vec2 p = globalPosition();
        sf::burst(world(), p, 14, { 1.f, 0.6f, 0.25f, 1.f }, { 0.6f, 0.1f, 0.05f, 0.f }, 220.f, 0.5f, 4.f);
        if (flames <= 0) { die(); return; }
        if (e.respawn) {
            // Diken, çukur, kara su: kısa kararma, son güvenli zemine dönüş.
            // Dönüşten hemen sonra yine düşüldüyse (güvenli nokta da tehlikeli
            // çıktı) son meşaleye dönülür: oyuncu döngüye girmez.
            respawnT = 0.f;
            respawnAt = lifeTime - lastRespawn < 1.5f ? checkpointPosition() : safePosition();
            lastRespawn = lifeTime;
            emit(sf::PlayerRespawning{});
            return;
        }
        const float side = p.x >= e.from.x ? 1.f : -1.f;
        if (auto* cb = character()) cb->velocity = { side * 280.f, 360.f };
        controlLockT = 0.2f;
    }
    void die() {
        dead = true;
        dashT = 0.f;
        respawnT = 0.f;
        const glm::vec2 p = globalPosition();
        sf::burst(world(), p, 40, { 1.f, 0.85f, 0.4f, 1.f }, { 0.4f, 0.2f, 0.6f, 0.f }, 320.f, 1.1f, 6.f, -40.f);
        sf::shake(*this, 10.f, 0.45f);
        playSound("sfx/die.wav", 0.8f);
        emit(sf::PlayerDied{});
    }
    void updateDead(float dt, CharacterBodyComponent& cb) {
        respawnT += dt;
        cb.velocity = { 0.f, 0.f };
        if (auto* s = visualSprite()) {
            s->color.a = std::max(0.f, 1.f - respawnT * 2.5f);
            setFrame(Hurt);
        }
        if (auto* l = light()) l->energy = std::max(0.f, l->energy - dt * 1.5f);
    }
    glm::vec2 safePosition() const {
        // En az 0,6 sn önceki güvenli nokta: çukurun tam kenarına dönülmez.
        for (auto it = safeHistory.rbegin(); it != safeHistory.rend(); ++it)
            if (lifeTime - it->first >= 0.6f) return it->second;
        return safeHistory.empty() ? globalPosition() : safeHistory.front().second;
    }
    // Ayağın altındaki zemin "guvensiz" grubunda mı (çöken taş, hareketli
    // platform)? Orası dönüş noktası olamaz: zemin kaybolabilir.
    bool onUnsafeFloor() {
        const auto hit = raycast({ 0.f, -1.f }, 30.f, CollisionLayer::Default | CollisionLayer::Ground);
        return hit && inGroup(Entity{ hit.entity, &world() }, "guvensiz");
    }
    glm::vec2 checkpointPosition() {
        const std::string cp = GameData::getString(sf::key::checkpoint);
        if (Entity torch = cp.empty() ? Entity{} : find(cp))
            return sf::worldPos(*this, torch) + glm::vec2(28.f, -18.f);
        return startPos;
    }
    void updateRespawn(float dt, CharacterBodyComponent& cb) {
        respawnT += dt;
        cb.velocity = { 0.f, 0.f };
        if (respawnT >= 0.3f && respawnT - dt < 0.3f) {
            setGlobalPosition(respawnAt);
            for (int i = 0; i < kScarfPoints; ++i) scarf[i] = scarfPrev[i] = respawnAt;
            safeHistory.clear();
            safeHistory.push_back({ lifeTime, respawnAt });
        }
        if (auto* s = visualSprite()) { setFrame(Hurt); s->color.a = respawnT < 0.3f ? 1.f - respawnT / 0.3f : 1.f; }
        if (respawnT >= 0.55f) { respawnT = -1.f; invulnT = 1.f; }
    }
    void bounce(float speed) {
        if (dead) return;
        if (auto* cb = character()) cb->velocity.y = speed;
        dashT = 0.f;
        if (trail) setEmittingOf(trail, false);
        canDash = true;
        jumpCut = false;
        landSquash = -0.45f;
    }

    // ── Görsel: kare, ezilme, fener, atkı ───────────────────────────────
    void updateVisual(float dt, CharacterBodyComponent& cb, float inputX, bool wallSlide) {
        SpriteComponent* s = visualSprite();
        if (!s) return;
        const glm::vec2 v = cb.velocity;
        int frame = Idle0;
        if (hurtT > 0.f) frame = Hurt;
        else if (dashT > 0.f) frame = Dash;
        else if (wallSlide) frame = Wall;
        else if (!cb.onFloor) frame = v.y > 80.f ? Jump : Fall;
        else if (std::abs(v.x) > 30.f && inputX != 0.f) {
            const int step = static_cast<int>(lifeTime * (8.f + std::abs(v.x) / 60.f)) % 6;
            frame = Run0 + step;
            if (step == 0 || step == 3) { if (idleTimer > 0.05f) puff(1); idleTimer = 0.f; }
        } else {
            idleTimer += dt;
            blinkT -= dt;
            if (blinkT <= -0.12f) blinkT = 2.5f + Random::range(0.f, 2.f);
            frame = blinkT < 0.f ? Blink : (static_cast<int>(idleTimer * 1.6f) % 2 ? Idle1 : Idle0);
            if (landSquash > 0.2f) frame = Land;
        }
        setFrame(frame);
        s->flipX = (wallSlide ? -facing : facing) < 0;

        // Hasar sonrası yanıp sönme
        s->color.a = (invulnT > 0.f && static_cast<int>(invulnT * 14.f) % 2 == 0) ? 0.35f : 1.f;

        // Ezilip uzama (yalnız görsel)
        landSquash = sf::damp(landSquash, 0.f, 12.f, dt);
        if (auto* t = reg().try_get<TransformComponent>(visual.getHandle())) {
            const float k = landSquash;
            t->scale = { 1.f + k * 0.5f, 1.f - k * 0.6f, 1.f };
            t->position.y = 4.f - k * 10.f;
        }
        updateLantern(dt, v);
        updateScarf(dt);
    }

    void updateLantern(float dt, glm::vec2 v) {
        if (!lantern) return;
        // Sarkaç: hızın tersine yatar, yaylı geri döner.
        const float targetAngle = std::clamp(-v.x * 0.06f, -35.f, 35.f) + std::clamp(v.y * 0.015f, -10.f, 10.f) * static_cast<float>(facing);
        lanternSpin += (targetAngle - lanternAngle) * 60.f * dt;
        lanternSpin *= std::exp(-6.f * dt);
        lanternAngle += lanternSpin * dt * 10.f;
        if (auto* t = reg().try_get<TransformComponent>(lantern.getHandle())) {
            t->position.x = 15.f * static_cast<float>(facing);
            t->position.y = -1.f - landSquash * 4.f;
            t->rotation.z = lanternAngle;
        }
        flare = std::max(0.f, flare - dt * 2.5f);
        if (auto* l = light()) {
            const float base = 170.f + 55.f * static_cast<float>(std::max(0, flames));
            const float flick = std::sin(lifeTime * 13.f) * 3.f + std::sin(lifeTime * 31.f) * 2.f
                              + (flames <= 1 ? std::sin(lifeTime * 47.f) * 10.f : 0.f);
            l->radius = base + flick + flare * 90.f;
            l->energy = 1.5f + flare * 1.3f + (flames <= 1 ? std::sin(lifeTime * 23.f) * 0.15f : 0.f);
        }
    }

    void updateScarf(float dt) {
        if (!scarfLine) return;
        auto* line = reg().try_get<Line2DComponent>(scarfLine.getHandle());
        if (!line) return;
        const glm::vec2 root = globalPosition();
        const glm::vec2 anchor = root + glm::vec2(-3.f * static_cast<float>(facing), 9.f + std::min(0.f, -landSquash * 6.f));
        const float seg = 4.5f;
        scarf[0] = anchor;
        scarfPrev[0] = anchor;
        const float wave = std::sin(lifeTime * 9.f);
        for (int i = 1; i < kScarfPoints; ++i) {
            const glm::vec2 cur = scarf[i];
            glm::vec2 vel = (scarf[i] - scarfPrev[i]) * 0.86f;
            vel += glm::vec2(-static_cast<float>(facing) * 18.f, -30.f + wave * 12.f * i * 0.25f) * dt;
            scarfPrev[i] = cur;
            scarf[i] = cur + vel;
            glm::vec2 d = scarf[i] - scarf[i - 1];
            const float len = glm::length(d);
            if (len > 0.001f) scarf[i] = scarf[i - 1] + d * (seg / len);
        }
        line->points.resize(kScarfPoints);
        for (int i = 0; i < kScarfPoints; ++i) line->points[i] = scarf[i] - root;
        // Atılma hakkı varken kehribar, harcanınca soğuk mavi (oyuncuya ipucu).
        const glm::vec4 ready{ 1.f, 0.62f, 0.22f, 1.f };
        const glm::vec4 spent{ 0.35f, 0.5f, 0.85f, 1.f };
        line->color = canDash ? ready : spent;
        line->endColor = line->color * glm::vec4(0.7f, 0.7f, 0.7f, 0.9f);
    }

    // ── Yardımcılar ─────────────────────────────────────────────────────
    void tickTimers(float dt) {
        coyoteT -= dt; bufferT -= dt; wallCoyoteT -= dt; controlLockT -= dt;
        dashCooldownT -= dt; invulnT -= dt; hurtT -= dt;
    }
    SpriteComponent* visualSprite() {
        return visual ? reg().try_get<SpriteComponent>(visual.getHandle()) : nullptr;
    }
    Light2DComponent* light() {
        return lantern ? reg().try_get<Light2DComponent>(lantern.getHandle()) : nullptr;
    }
    void setFrame(int frame) {
        if (auto* s = visualSprite()) {
            s->uvOffset = { static_cast<float>(frame) / kFrames, 0.f };
            s->uvSize = { 1.f / kFrames, 1.f };
        }
    }
    void setEmittingOf(Entity e, bool on) {
        if (auto* p = reg().try_get<ParticleEmitterComponent>(e.getHandle())) p->emitting = on;
    }
    void puff(int count, glm::vec2 offset = { 0.f, 0.f }) {
        if (!dust) return;
        if (auto* em = reg().try_get<ParticleEmitterComponent>(dust.getHandle()))
            ParticleSystem::burstInto(*em, globalPosition() + glm::vec2(0.f, -19.f) + offset, count);
    }
    void publish() {
        sf::PlayerState& st = sf::player();
        st.present = true;
        st.position = globalPosition();
        st.velocity = velocity();
        st.dashing = dashT > 0.f;
        st.invulnerable = invulnT > 0.f || respawnT >= 0.f;
        st.dead = dead;
        st.onFloor = character() && character()->onFloor;
        st.facing = facing;
        st.flames = flames;
    }
};
MYENGINE_REGISTER_SCRIPT(PlayerScript, "Player");
