#include "Common.h"

// ══════════════════════════════════════════════════════════════════════════════
//  Dünya nesneleri: tuzaklar, platformlar, bulmaca parçaları
// ══════════════════════════════════════════════════════════════════════════════

// ── Hazard: diken, kara su, lav, sallanan gülle ─────────────────────────────
//  respawn açıksa (diken, su) oyuncu son güvenli zemine döner; kapalıysa
//  (gülle) yalnız geri itilir. lethal: bütün alevleri alır (yükselen lav).
struct HazardScript : Script {
    glm::vec2 half{ 16.f, 8.f };
    glm::vec2 offset{ 0.f, 0.f };
    bool respawn = true;
    bool lethal = false;

    void properties(ScriptProperties& p) override {
        p.add("half", half, "Temas kutusunun yarı boyutu (px)");
        p.add("offset", offset, "Temas kutusunun kayması (px)");
        p.add("respawn", respawn, "Oyuncu son güvenli zemine döner");
        p.add("lethal", lethal, "Bütün alevleri alır");
    }

    void onUpdate(float) override {
        const glm::vec2 c = globalPosition() + offset;
        if (sf::touchesPlayer(sf::boxAround(c, half)))
            emit(sf::HurtPlayer{ lethal ? 99 : 1, c, respawn });
    }
};
MYENGINE_REGISTER_SCRIPT(HazardScript, "Hazard");

// ── Spring: yay mantarı ─────────────────────────────────────────────────────
struct SpringScript : Script {
    float power = 980.f;
    void properties(ScriptProperties& p) override { p.add("power", power, 200.f, 2000.f, "Zıplatma hızı (px/sn)"); }

    float squashT = 0.f, cooldown = 0.f;

    void onUpdate(float dt) override {
        cooldown -= dt;
        squashT = std::max(0.f, squashT - dt);
        if (auto* s = sprite()) s->uvOffset = { squashT > 0.f ? 0.5f : 0.f, 0.f };
        const sf::PlayerState& p = sf::player();
        if (cooldown <= 0.f && p.velocity.y <= 40.f &&
            sf::touchesPlayer(sf::boxAround(globalPosition() + glm::vec2(0.f, 6.f), { 14.f, 8.f }))) {
            emit(sf::BouncePlayer{ power });
            squashT = 0.18f;
            cooldown = 0.25f;
            sf::burst(world(), globalPosition() + glm::vec2(0.f, 10.f), 8, { 1.f, 0.8f, 0.6f, 1.f }, { 1.f, 0.4f, 0.3f, 0.f }, 90.f, 0.4f, 3.f);
            playSound("sfx/spring.wav", 0.6f);
        }
    }
};
MYENGINE_REGISTER_SCRIPT(SpringScript, "Spring");

// ── FallingPlatform: basınca titrer, düşer, sonra geri gelir ────────────────
//  Kinematik gövde: konumu script yazar, motor gövdeyi o konuma sürer
//  (üstündeki oyuncu platformla birlikte iner).
struct FallingPlatformScript : Script {
    float delay = 0.45f;
    void properties(ScriptProperties& p) override { p.add("delay", delay, 0.f, 3.f, "Düşmeden önce titreme (sn)"); }

    enum class State { Idle, Shaking, Falling, Gone } state = State::Idle;
    float timer = 0.f, fallSpeed = 0.f;
    glm::vec2 home{ 0.f, 0.f };
    Entity visual;

    void onCreate() override {
        home = globalPosition();
        visual = findChild("Gorsel");
        addToGroup("guvensiz");
    }

    void onUpdate(float dt) override {
        timer += dt;
        const sf::PlayerState& p = sf::player();
        switch (state) {
        case State::Idle: {
            const glm::vec2 c = globalPosition();
            const bool standing = p.onFloor && std::abs(p.position.x - c.x) < 40.f &&
                                  p.position.y > c.y && p.position.y < c.y + 34.f;
            if (standing) { state = State::Shaking; timer = 0.f; playSound("sfx/crumble.wav", 0.5f); }
            break;
        }
        case State::Shaking:
            if (visual)
                if (auto* t = reg().try_get<TransformComponent>(visual.getHandle()))
                    t->position.x = std::sin(timer * 70.f) * 1.5f;
            if (timer >= delay) { state = State::Falling; timer = 0.f; fallSpeed = 0.f; }
            break;
        case State::Falling:
            fallSpeed += 1500.f * dt;
            setGlobalPosition(globalPosition() - glm::vec2(0.f, fallSpeed * dt));
            if (auto* s = visualSprite()) s->color.a = std::max(0.f, 1.f - timer / 1.2f);
            if (timer > 1.2f) { state = State::Gone; timer = 0.f; setGlobalPosition(home - glm::vec2(0.f, 4000.f)); }
            break;
        case State::Gone:
            if (timer > 2.2f) {
                setGlobalPosition(home);
                state = State::Idle;
                timer = 0.f;
                if (visual)
                    if (auto* t = reg().try_get<TransformComponent>(visual.getHandle())) t->position.x = 0.f;
            }
            break;
        }
        if (state == State::Idle)
            if (auto* s = visualSprite()) s->color.a = std::min(1.f, s->color.a + dt * 3.f);
    }

    SpriteComponent* visualSprite() {
        return visual ? reg().try_get<SpriteComponent>(visual.getHandle()) : nullptr;
    }
};
MYENGINE_REGISTER_SCRIPT(FallingPlatformScript, "FallingPlatform");

// ── Plate + Door: basınç plakası kapıyı açar ────────────────────────────────
//  Sandık (grup "sandik") ya da üstünde duran oyuncu plakayı bastırır.
//  sticky: bir kez basılınca açık kalır.
struct DoorSignal { std::string door; bool open = false; };

struct PlateScript : Script {
    std::string door;
    bool sticky = false;
    void properties(ScriptProperties& p) override {
        p.add("door", door, "Açılacak kapının adı");
        p.add("sticky", sticky, "Bir kez basılınca açık kalır");
    }

    bool pressed = false;

    void onUpdate(float) override {
        const glm::vec2 c = globalPosition();
        const sf::Box top = sf::boxAround(c + glm::vec2(0.f, 10.f), { 14.f, 10.f });
        bool now = sf::player().onFloor && sf::touchesPlayer(top);
        for (Entity crate : findAllInGroup("sandik")) {
            const glm::vec2 cp = sf::worldPos(*this, crate);
            if (std::abs(cp.x - c.x) < 22.f && cp.y > c.y && cp.y < c.y + 30.f) now = true;
        }
        if (sticky && pressed) now = true;
        if (now == pressed) return;
        pressed = now;
        if (auto* s = sprite()) s->uvOffset = { pressed ? 0.5f : 0.f, 0.f };
        emit(DoorSignal{ door, pressed });
        playSound(pressed ? "sfx/plate_down.wav" : "sfx/plate_up.wav", 0.6f);
    }
};
MYENGINE_REGISTER_SCRIPT(PlateScript, "Plate");

struct DoorScript : Script {
    glm::vec2 openOffset{ 0.f, 96.f };
    float speed = 240.f;
    void properties(ScriptProperties& p) override {
        p.add("openOffset", openOffset, "Açıkken kayma (px)");
        p.add("speed", speed, 10.f, 1000.f, "Hız (px/sn)");
    }

    glm::vec2 closed{ 0.f, 0.f };
    bool open = false, moving = false;

    void onCreate() override {
        closed = position();
        on<DoorSignal>([this](const DoorSignal& e) {
            if (e.door != name() || e.open == open) return;
            open = e.open;
            moving = true;
            playSound("sfx/door.wav", 0.6f);
            sf::shake(*this, 2.f, 0.3f);
        });
    }

    void onUpdate(float dt) override {
        if (!moving) return;
        const glm::vec2 target = open ? closed + openOffset : closed;
        const glm::vec2 p = Math::moveToward(position(), target, speed * dt);
        setPosition(p);
        if (p == target) moving = false;
    }
};
MYENGINE_REGISTER_SCRIPT(DoorScript, "Door");

// ── Rope: çizgiyi bir nesne zincirinin üstünden geçirir ─────────────────────
//  İp köprünün halatı ve sarkacın zinciri: Line2D'nin noktaları her kare
//  sıradaki nesnelerin dünya konumuna taşınır ("Kazik1,Tahta1,...,Kazik2").
struct RopeScript : Script {
    std::string chain;
    glm::vec2 lift{ 0.f, 0.f };
    void properties(ScriptProperties& p) override {
        p.add("chain", chain, "Virgülle ayrılmış nesne adları");
        p.add("lift", lift, "Her noktaya eklenen kayma (px)");
    }

    std::vector<Entity> nodes;

    void onCreate() override {
        std::string name;
        for (char ch : chain + ",") {
            if (ch == ',') {
                if (!name.empty())
                    if (Entity e = find(name)) nodes.push_back(e);
                name.clear();
            } else if (ch != ' ') {
                name += ch;
            }
        }
    }

    void onUpdate(float) override {
        auto* line = tryGet<Line2DComponent>();
        if (!line || nodes.size() < 2) return;
        const glm::vec2 origin = globalPosition();
        line->points.clear();
        for (Entity e : nodes)
            if (e.isValid()) line->points.push_back(sf::worldPos(*this, e) + lift - origin);
    }
};
MYENGINE_REGISTER_SCRIPT(RopeScript, "Rope");

// ── Trigger: oyuncu girince bir kez olay yayar ──────────────────────────────
struct TriggerEvent { std::string name; };

struct TriggerScript : Script {
    std::string event;
    glm::vec2 half{ 32.f, 64.f };
    std::string toastKey;
    void properties(ScriptProperties& p) override {
        p.add("event", event, "Yayılacak olayın adı");
        p.add("half", half, "Alanın yarı boyutu (px)");
        p.add("toast", toastKey, "Gösterilecek bildirim (çeviri anahtarı)");
    }
    bool fired = false;
    void onUpdate(float) override {
        if (fired || !sf::touchesPlayer(sf::boxAround(globalPosition(), half))) return;
        fired = true;
        emit(TriggerEvent{ event });
        if (!toastKey.empty()) emit(sf::Toast{ toastKey });
    }
};
MYENGINE_REGISTER_SCRIPT(TriggerScript, "Trigger");

// ── RisingLava: tetiklenince yükselen lav (son bölümün kaçışı) ──────────────
struct RisingLavaScript : Script {
    std::string trigger = "lav";
    float speed = 70.f;
    float stopY = 0.f;
    void properties(ScriptProperties& p) override {
        p.add("trigger", trigger, "Başlatan tetik olayı");
        p.add("speed", speed, 0.f, 400.f, "Yükselme hızı (px/sn)");
        p.add("stopY", stopY, -20000.f, 20000.f, "Durduğu yükseklik");
    }
    bool rising = false;
    float rumble = 0.f;
    void onCreate() override {
        on<TriggerEvent>([this](const TriggerEvent& e) {
            if (e.name != trigger || rising) return;
            rising = true;
            sf::shake(*this, 6.f, 0.8f);
            playSound("sfx/rumble.wav", 0.8f);
        });
    }
    void onUpdate(float dt) override {
        if (!rising) return;
        glm::vec2 p = position();
        // Oyuncu çok gerideyse lav biraz yavaşlar: kaçış gergin ama adil.
        const float gap = sf::player().position.y - p.y;
        const float k = gap > 500.f ? 1.4f : (gap < 180.f ? 0.75f : 1.f);
        p.y = std::min(stopY, p.y + speed * k * dt);
        setPosition(p);
        rumble -= dt;
        if (rumble <= 0.f) { rumble = 1.2f; sf::shake(*this, 1.5f, 0.6f); }
        if (p.y >= stopY) rising = false;
    }
};
MYENGINE_REGISTER_SCRIPT(RisingLavaScript, "RisingLava");

// ── Hint: oyuncu yaklaşınca belirip uzaklaşınca kaybolan dünya yazısı ───────
struct HintScript : Script {
    float radius = 220.f;
    void properties(ScriptProperties& p) override { p.add("radius", radius, 20.f, 1000.f, "Görünme uzaklığı (px)"); }
    float alpha = 0.f;
    void onUpdate(float dt) override {
        const sf::PlayerState& p = sf::player();
        const bool near = p.present && glm::distance(p.position, globalPosition()) < radius;
        alpha = sf::approach(alpha, near ? 1.f : 0.f, dt * 2.5f);
        if (auto* t = tryGet<TextComponent>()) t->color.a = alpha * 0.9f;
    }
};
MYENGINE_REGISTER_SCRIPT(HintScript, "Hint");

// ── Beacon: Işık Taşı — bölüm sonu ──────────────────────────────────────────
//  Yanma sırası AnimationPlayer'daki "yan" klibindedir (kristalin rengi,
//  ışığın enerjisi/yarıçapı, huzme). Klibin olay izi "patlama" ve "bitti"
//  anlarını bildirir; script yalnız patlama efektini ve bölüm sonunu yapar.
struct BeaconScript : Script {
    bool lit = false;
    void onCreate() override {
        addToGroup("isiktasi");
        onAnimationEvent("patlama", [this] {
            if (Entity b = findChild("Patlama"))
                if (auto* g = reg().try_get<GPUParticlesComponent>(b.getHandle())) { g->emitting = true; g->restart(); }
            sf::shake(*this, 9.f, 0.6f);
            playSound("sfx/beacon.wav", 0.9f);
            addToGroup("isik");
            world().settings().environment.glowIntensity += 0.6f;
        });
        onAnimationEvent("bitti", [this] { emit(sf::BeaconLit{}); });
    }
    void onUpdate(float) override {
        if (lit) return;
        if (!sf::touchesPlayer(sf::boxAround(globalPosition() + glm::vec2(0.f, 48.f), { 40.f, 60.f }))) return;
        lit = true;
        emit(sf::LockPlayer{ true });
        emit(sf::CameraFocus{ globalPosition() + glm::vec2(0.f, 70.f), 1.35f, 0.f });
        playSound("sfx/beacon_charge.wav", 0.8f);
        playAnimation("yan");
    }
};
MYENGINE_REGISTER_SCRIPT(BeaconScript, "Beacon");
