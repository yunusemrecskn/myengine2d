#include <Engine.h>
#include <cmath>

// ══════════════════════════════════════════════════════════════════════════════
//  PlayerScript — Platformer oyuncu kontrolcüsü
//
//  Motorun oyun katmanının vitrini. Dikkat edilecekler:
//
//   • `Script`ten türer → registry/entity ile uğraşmadan kısa yazılır.
//   • Sabit tuş YOK: `axis("move_left","move_right")` ve `action("jump")`
//     isimli eylemlerdir; klavye + gamepad + tuş değiştirme bedava gelir.
//   • Zemin tespiti `isOnFloor()` ile Box2D'nin uzamsal sorgusundan gelir;
//     eskiden bu iş her karede TÜM entity'leri elle dolaşarak yapılıyordu.
//   • Coyote time: platformdan yeni düşmüşken kısa süre daha zıplayabilirsin
//     (oyuncuya "adil" hissi veren klasik teknik).
// ══════════════════════════════════════════════════════════════════════════════
struct PlayerScript : Script {
    float moveSpeed = 192.f;    // px/sn
    float jumpSpeed = 448.f;    // px/sn (~125 px zıplama yüksekliği, g = -800 px/sn²)

    // Inspector'da nesne başına ayarlanır (oyunu durdurmadan da).
    void properties(ScriptProperties& p) override {
        p.add("moveSpeed", moveSpeed, 0.f, 600.f, "Yürüme hızı (px/sn)");
        p.add("jumpSpeed", jumpSpeed, 0.f, 1200.f, "Zıplama hızı (px/sn)");
    }

    // Zeminden ayrıldıktan sonra zıplamanın hâlâ kabul edildiği süre.
    static constexpr float COYOTE_TIME = 0.10f;
    float coyoteTimer = 0.f;

    // Zıplama tuşuna zeminden hemen ÖNCE basıldıysa, yere değince zıpla.
    static constexpr float JUMP_BUFFER = 0.10f;
    float jumpBuffer = 0.f;

    void onCreate() override {
        // Diğer sistemler oyuncuyu ada değil GRUBA göre bulabilsin.
        addToGroup("player");
    }

    void onUpdate(float dt) override {
        if (!has<RigidBodyComponent>()) return;

        // ── Yatay hareket ────────────────────────────────────────────────
        const float direction = axis("move_left", "move_right");
        setVelocityX(direction * moveSpeed);

        if (auto* s = sprite(); s && std::abs(direction) > 0.01f)
            s->flipX = direction < 0.f;

        // Yürüyüş animasyonu: hareket varken oynat, dururken ilk karede dur.
        if (auto* anim = tryGet<SpriteAnimationComponent>()) {
            const bool moving = std::abs(direction) > 0.01f;
            anim->playing = moving;
            if (!moving) anim->currentFrame = 0;
        }

        // ── Zıplama ──────────────────────────────────────────────────────
        coyoteTimer = isOnFloor() ? COYOTE_TIME : std::max(0.f, coyoteTimer - dt);
        jumpBuffer  = action("jump").pressed() ? JUMP_BUFFER
                                               : std::max(0.f, jumpBuffer - dt);

        if (jumpBuffer > 0.f && coyoteTimer > 0.f) {
            setVelocityY(jumpSpeed);
            coyoteTimer = 0.f;
            jumpBuffer  = 0.f;
            playSound("jump.wav");
        }

        // Tuş erken bırakılırsa zıplamayı kısalt — yükseklik kontrolü oyuncuda.
        if (!action("jump").held() && velocity().y > 0.f)
            setVelocityY(velocity().y * 0.55f);
    }
};

// Motor bu satır sayesinde script'i kendisi tanır; başka hiçbir yere
// kayıt eklemek gerekmez.
MYENGINE_REGISTER_SCRIPT(PlayerScript, "Player");
