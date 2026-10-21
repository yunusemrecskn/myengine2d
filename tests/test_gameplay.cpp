// ══════════════════════════════════════════════════════════════════════════
//  test_gameplay.cpp — Oyun katmanı testleri (pencere/GPU GEREKTİRMEZ)
//
//  Kapsam: isimli girdi eylemleri, gruplar, zamanlayıcılar, tween'ler,
//  sinyaller/olay veriyolu, matematik yardımcıları, çarpışma katmanları,
//  fizik sorguları (ışın/örtüşme/zemin) ve kamera takip/sınır/sarsıntı.
// ══════════════════════════════════════════════════════════════════════════
#include "Platform/Input.h"
#include "TestHarness.h"
#include "Runtime/DefaultSystems.h"
#include "Platform/InputMap.h"
#include "Core/MathUtils.h"
#include "Core/Random.h"
#include "Core/Signal.h"
#include "Scene/Components/Components.h"
#include "Physics/CharacterBody.h"
#include "Physics/PhysicsHelpers.h"
#include "Physics/PhysicsQuery.h"
#include "Physics/PhysicsWorld.h"
#include "Scene/EventBus.h"
#include "Scene/GameData.h"
#include "Scene/Scene.h"
#include "Scene/SceneSerializer.h"
#include "Scene/Timers.h"
#include "Scene/TweenManager.h"
#include "Systems/Navigation.h"
#include "Systems/UISystem.h"
#include "Systems/AnimationSystem.h"
#include "Systems/GPUParticles.h"
#include "Systems/ParticleSystem.h"
#include "Scene/Hierarchy.h"
#include "Gameplay/Script.h"
#include "Gameplay/ScriptRegistry.h"
#include "SceneRender/SceneRenderer.h"

#include <SDL2/SDL.h>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include <thread>
#include <atomic>
#include <stdexcept>
#include "Core/BackgroundTasks.h"


static bool nearly(float a, float b, float eps = 0.001f) {
    return std::fabs(a - b) <= eps;
}


// ── Script yaşam döngüsü testleri için script'ler ─────────────────────────
struct TestEvent { int value; };
static int g_eventCalls = 0;
static int g_collisions = 0;
static std::string g_collidedWith;

// Kendini silen, sonra kendi değişkenine dokunan script (eskiden silinmiş
// belleği okurdu).
// A9.3: overlaps() çarpıştırıcı şeklinin sınır kutusunu kullanır.
struct OverlapProbeScript : Script {
    static bool hit;
    void onUpdate(float) override { hit = overlaps("Hedef"); }
};
bool OverlapProbeScript::hit = false;

// A9.4: quitGame() uygulamayı doğrudan kapatmaz; istek bırakır (editör oynatmayı durdurur).
struct QuitterScript : Script {
    void onUpdate(float) override { quitGame(); }
};

struct SelfDestroyScript : Script {
    int counter = 0;
    void onUpdate(float) override {
        destroy();
        counter += 1;                         // destroy'dan sonra güvenli
        if (!valid()) counter = -100;         // nesne kare sonuna dek geçerli
    }
};
// Başka script'li nesneyi döngünün ortasında hemen silen script.
struct KillerScript : Script {
    void onUpdate(float) override {
        for (Entity e : findAll("Kurban"))
            world().destroyEntity(e);
    }
};
struct VictimScript : Script {
    void onUpdate(float) override { transform().position.x += 1.f; }
};
// Olay dinleyen script: silinince dinleyici sökülmeli.
struct ListenerScript : Script {
    int seen = 0;
    void onCreate() override {
        on<TestEvent>([this](const TestEvent& e) { seen += e.value; ++g_eventCalls; });
    }
};
struct CollisionScript : Script {
    void onCreate() override {
        onCollision([this](Entity other) { ++g_collisions; g_collidedWith = nameOf(other); });
    }
};
struct TunedScript : Script {
    float hiz = 10.f;
    int   can = 3;
    bool  ucar = false;
    std::string ad = "a";
    glm::vec2 yon{ 1.f, 0.f };
    glm::vec4 renk{ 1.f };
    float seenInCreate = 0.f;
    void properties(ScriptProperties& p) override {
        p.add("hiz", hiz, 0.f, 100.f, "Hız");
        p.add("can", can, 1, 9);
        p.add("ucar", ucar);
        p.add("ad", ad);
        p.add("yon", yon);
        p.color("renk", renk);
    }
    void onCreate() override { seenInCreate = hiz; }
};

// Sahneyi n kere sabit adımla ilerletir.
static void advance(Scene& scene, float dt, int steps) {
    for (int i = 0; i < steps; ++i) scene.onUpdate(dt);
}

int main() {
    Runtime::useDefaultSystems();   // sahneler uygulamadaki sistem sırasıyla çalışır
    const TestHarness::Init harness("Oyun katmani");

    // ── 1) Matematik yardımcıları ───────────────────────────────────────
    printf("\n[1] Math\n");
    {
        CHECK(nearly(Math::moveToward(0.f, 10.f, 3.f), 3.f), "moveToward adim atar");
        CHECK(nearly(Math::moveToward(0.f, 2.f, 5.f), 2.f), "moveToward hedefi asmaz");
        CHECK(nearly(Math::moveToward(10.f, 0.f, 4.f), 6.f), "moveToward geri yonde calisir");
        // 350° → 10° arasi kisa yol +20°'dir, -340° degil.
        CHECK(nearly(Math::angleDelta(350.f, 10.f), 20.f), "angleDelta kisa yolu secer");
        CHECK(nearly(Math::lerpAngle(350.f, 10.f, 0.5f), 360.f), "lerpAngle sarmayi asar");
        CHECK(nearly(Math::remap(5.f, 0.f, 10.f, 0.f, 100.f), 50.f), "remap dogru olcekler");
        CHECK(nearly(Math::wrap(-90.f, 360.f), 270.f), "wrap negatifi sarar");
        CHECK(nearly(Math::snapped(37.f, 16.f), 32.f), "snapped izgaraya oturtur");
        CHECK(Math::normalizedOrZero({0.f, 0.f}) == glm::vec2(0.f),
              "normalizedOrZero sifirda NaN uretmez");
        CHECK(Math::aabbOverlap({0,0},{10,10},{15,0},{10,10}), "aabbOverlap kesisimi bulur");
        CHECK(!Math::aabbOverlap({0,0},{10,10},{25,0},{10,10}), "aabbOverlap ayrigi reddeder");
    }

    // ── 2) Random determinizmi ──────────────────────────────────────────
    printf("\n[2] Random\n");
    {
        Random::seed(1234);
        const int a1 = Random::range(0, 1000), a2 = Random::range(0, 1000);
        Random::seed(1234);
        const int b1 = Random::range(0, 1000), b2 = Random::range(0, 1000);
        CHECK(a1 == b1 && a2 == b2, "ayni seed ayni diziyi uretir");

        bool inRange = true;
        for (int i = 0; i < 200; ++i) {
            const float v = Random::range(-5.f, 5.f);
            if (v < -5.f || v > 5.f) inRange = false;
        }
        CHECK(inRange, "range sinirlar icinde kalir");

        bool insideCircle = true;
        for (int i = 0; i < 200; ++i)
            if (glm::length(Random::insideCircle(3.f)) > 3.0001f) insideCircle = false;
        CHECK(insideCircle, "insideCircle yaricapi asmaz");
    }

    // ── 3) İsimli girdi eylemleri ───────────────────────────────────────
    printf("\n[3] InputMap\n");
    {
        InputMap::clearAll();
        InputMap::bindKey("test_jump", SDLK_SPACE);
        InputMap::bindKey("test_left", SDLK_a);
        InputMap::bindKey("test_right", SDLK_d);
        CHECK(InputMap::hasAction("test_jump"), "eylem kaydedilir");

        // Ayni tusu iki kez baglamak yinelenen giris uretmemeli.
        InputMap::bindKey("test_jump", SDLK_SPACE);
        CHECK(InputMap::bindingsOf("test_jump")->size() == 1,
              "ayni baglama iki kez eklenmez");

        auto sendKey = [](SDL_Keycode key, bool down) {
            SDL_Event e{};
            e.type = down ? SDL_KEYDOWN : SDL_KEYUP;
            e.key.keysym.sym = key;
            e.key.repeat = 0;
            Input::processEvent(e);
        };

        Input::beginFrame();
        sendKey(SDLK_SPACE, true);
        CHECK(Input::action("test_jump").pressed(), "eylem 'bu kare basildi' verir");
        CHECK(Input::action("test_jump").held(), "eylem basili gorunur");

        Input::beginFrame();   // yeni kare: artik 'pressed' degil
        CHECK(!Input::action("test_jump").pressed(), "pressed sonraki karede duser");
        CHECK(Input::action("test_jump").held(), "held basili kaldikca surer");

        Input::beginFrame();
        sendKey(SDLK_SPACE, false);
        CHECK(Input::action("test_jump").released(), "birakma yakalanir");

        Input::beginFrame();
        sendKey(SDLK_d, true);
        CHECK(nearly(Input::axis("test_left", "test_right"), 1.f), "axis pozitif yon");
        sendKey(SDLK_a, true);
        CHECK(nearly(Input::axis("test_left", "test_right"), 0.f),
              "iki yon birlikte sifirlanir");

        // Kaydet/yukle round-trip
        Input::beginFrame();
        sendKey(SDLK_a, false); sendKey(SDLK_d, false);
        const std::string path = "test_input_map.json";
        CHECK(InputMap::save(path), "girdi haritasi kaydedilir");
        InputMap::clearAll();
        CHECK(!InputMap::hasAction("test_jump"), "clearAll temizler");
        CHECK(InputMap::load(path), "girdi haritasi yuklenir");
        CHECK(InputMap::hasAction("test_jump") &&
              InputMap::bindingsOf("test_jump")->front().code == SDLK_SPACE,
              "yuklenen baglama korunur");
        std::remove(path.c_str());

        InputMap::clearAll();
        InputMap::setupDefaults();
        CHECK(InputMap::hasAction("jump") && InputMap::hasAction("move_left"),
              "setupDefaults makul eylemleri kurar");
        bool wJumps = false, wMovesUp = false;
        for (const InputMap::Binding& b : *InputMap::bindingsOf("jump"))
            wJumps = wJumps || (b.kind == InputMap::Binding::Kind::Key && b.code == SDLK_w);
        for (const InputMap::Binding& b : *InputMap::bindingsOf("move_up"))
            wMovesUp = wMovesUp || (b.kind == InputMap::Binding::Kind::Key && b.code == SDLK_w);
        CHECK(!wJumps && wMovesUp, "varsayilanda W yalniz yukari: ziplamayla cakismaz (C0-12)");
    }

    // ── 4) Sinyaller ve olay veriyolu ───────────────────────────────────
    printf("\n[4] Signal / EventBus\n");
    {
        Signal<int> sig;
        int total = 0, onceCount = 0;
        const SignalConnection a = sig.connect([&](int v) { total += v; });
        sig.connectOnce([&](int) { ++onceCount; });

        sig.emit(5);
        sig.emit(5);
        CHECK(total == 10, "connect her yayinda calisir");
        CHECK(onceCount == 1, "connectOnce yalniz bir kez calisir");

        sig.disconnect(a);
        sig.emit(5);
        CHECK(total == 10, "disconnect dinleyiciyi susturur");

        // Yayin SIRASINDA baglanti eklemek cokmemeli.
        Signal<> reentrant;
        int calls = 0;
        reentrant.connect([&] { ++calls; reentrant.connect([&] { ++calls; }); });
        reentrant.emit();
        reentrant.emit();
        CHECK(calls >= 2, "yayin sirasinda baglanti eklemek guvenli");

        struct Damaged { int amount; };
        EventBus bus;
        int received = 0;
        bus.on<Damaged>([&](const Damaged& e) { received += e.amount; });
        bus.emit(Damaged{7});
        CHECK(received == 7, "EventBus tipli olayi tasir");

        struct Unheard { int x; };
        bus.emit(Unheard{1});   // dinleyicisi yok — cokmemeli
        CHECK(bus.listenerCount<Unheard>() == 0, "dinleyicisiz olay guvenli");
    }

    // ── 5) Zamanlayıcılar ───────────────────────────────────────────────
    printf("\n[5] Timers\n");
    {
        Scene scene("Timers");
        int oneShot = 0, repeats = 0;

        scene.after(0.5f, [&] { ++oneShot; });
        const TimerHandle repeating = scene.every(0.25f, [&] { ++repeats; });

        advance(scene, 1.f / 60.f, 20);          // ~0.33 sn
        CHECK(oneShot == 0, "tek seferlik sayac erken calismaz");
        CHECK(repeats == 1, "tekrarlayan sayac ilk periyotta calisir");

        advance(scene, 1.f / 60.f, 20);          // ~0.66 sn toplam
        CHECK(oneShot == 1, "tek seferlik sayac zamaninda calisir");

        advance(scene, 1.f / 60.f, 60);          // ~1.66 sn toplam
        CHECK(oneShot == 1, "tek seferlik sayac TEKRAR calismaz");
        CHECK(repeats >= 5, "tekrarlayan sayac calismaya devam eder");

        const int before = repeats;
        scene.cancelTimer(repeating);
        advance(scene, 1.f / 60.f, 60);
        CHECK(repeats == before, "cancel sayaci durdurur");

        // Sahibi yok edilen sayac calismamali.
        Entity owner = scene.createEntity("Gecici");
        int orphan = 0;
        scene.after(0.2f, [&] { ++orphan; }, owner.getHandle());
        scene.destroyEntity(owner);
        advance(scene, 1.f / 60.f, 30);
        CHECK(orphan == 0, "sahibi yok edilen sayac iptal olur");

        // Geri cagri icinden yeni sayac eklemek guvenli olmali.
        int chained = 0;
        scene.after(0.05f, [&] {
            ++chained;
            scene.after(0.05f, [&] { ++chained; });
        });
        advance(scene, 1.f / 60.f, 30);
        CHECK(chained == 2, "sayac icinden sayac eklenebilir");
    }

    // ── 6) Tween'ler ────────────────────────────────────────────────────
    printf("\n[6] Tween\n");
    {
        Scene scene("Tween");
        Entity e = scene.createEntity("Hedef");
        auto& t = e.getComponent<TransformComponent>();
        t.position = {0.f, 0.f, 0.f};

        bool completed = false;
        scene.tween(e.getHandle())
             .ease(Tween::Ease::Linear)
             .onComplete([&] { completed = true; })
             .moveTo({100.f, 0.f}, 1.f);

        advance(scene, 1.f / 60.f, 30);          // ~yarisi
        CHECK(t.position.x > 30.f && t.position.x < 70.f, "tween ortada ilerler");
        CHECK(!completed, "tween erken bitmez");

        advance(scene, 1.f / 60.f, 40);
        CHECK(nearly(t.position.x, 100.f, 0.5f), "tween hedefe varir");
        CHECK(completed, "onComplete cagrilir");

        // Gecikme
        Entity d = scene.createEntity("Gecikmeli");
        auto& dt2 = d.getComponent<TransformComponent>();
        dt2.position = {0.f, 0.f, 0.f};
        scene.tween(d.getHandle()).delay(0.5f).ease(Tween::Ease::Linear)
             .moveTo({50.f, 0.f}, 0.5f);
        advance(scene, 1.f / 60.f, 20);          // ~0.33 sn: hala gecikmede
        CHECK(nearly(dt2.position.x, 0.f, 0.01f), "delay tween'i bekletir");
        advance(scene, 1.f / 60.f, 70);
        CHECK(nearly(dt2.position.x, 50.f, 0.5f), "gecikmeli tween tamamlanir");

        // Sarsinti bittiginde TAM olarak eski konuma donmeli.
        Entity s = scene.createEntity("Sarsilan");
        auto& st = s.getComponent<TransformComponent>();
        st.position = {25.f, 40.f, 0.f};
        scene.tween(s.getHandle()).shake(10.f, 0.3f);
        advance(scene, 1.f / 60.f, 40);
        CHECK(nearly(st.position.x, 25.f, 0.001f) && nearly(st.position.y, 40.f, 0.001f),
              "shake bitince konum aynen geri gelir");

        // Hedef yok edilirse tween sessizce iptal olmali.
        Entity doomed = scene.createEntity("Yokolan");
        scene.tween(doomed.getHandle()).moveTo({999.f, 0.f}, 1.f);
        scene.destroyEntity(doomed);
        advance(scene, 1.f / 60.f, 10);
        CHECK(scene.tweens().activeCount() == 0, "yok edilen entity'nin tween'i temizlenir");
    }

    // ── 7) Gruplar ──────────────────────────────────────────────────────
    printf("\n[7] Gruplar\n");
    {
        Scene scene("Gruplar");
        Entity a = scene.createEntity("A");
        Entity b = scene.createEntity("B");
        Entity c = scene.createEntity("C");
        scene.addToGroup(a.getHandle(), "enemy");
        scene.addToGroup(b.getHandle(), "enemy");
        scene.addToGroup(b.getHandle(), "flying");
        scene.addToGroup(c.getHandle(), "pickup");

        CHECK(scene.findAllInGroup("enemy").size() == 2, "grup uyeleri bulunur");
        CHECK(scene.findAllInGroup("flying").size() == 1, "coklu grup uyeligi calisir");
        CHECK(scene.isInGroup(b.getHandle(), "enemy"), "isInGroup dogrular");
        CHECK(!scene.isInGroup(c.getHandle(), "enemy"), "isInGroup yanlisi eler");

        scene.addToGroup(a.getHandle(), "enemy");   // tekrar ekleme
        CHECK(scene.findAllInGroup("enemy").size() == 2, "ayni gruba iki kez eklenmez");

        scene.removeFromGroup(b.getHandle(), "enemy");
        CHECK(scene.findAllInGroup("enemy").size() == 1, "gruptan cikarma calisir");
        CHECK(scene.findFirstInGroup("pickup").isValid(), "findFirstInGroup calisir");
        CHECK(!scene.findFirstInGroup("yok").isValid(), "olmayan grup bos doner");

        // forEachInGroup icinden silmek guvenli olmali.
        Entity d = scene.createEntity("D");
        scene.addToGroup(d.getHandle(), "temizlik");
        scene.addToGroup(c.getHandle(), "temizlik");
        int visited = 0;
        scene.forEachInGroup("temizlik", [&](Entity e) {
            ++visited;
            scene.destroyEntity(e);
        });
        CHECK(visited == 2, "forEachInGroup tum uyeleri gezer");
        CHECK(scene.findAllInGroup("temizlik").empty(), "gezerken silmek guvenli");

        // Tag ile coklu arama
        Entity c1 = scene.createEntity("Coin");
        Entity c2 = scene.createEntity("Coin");
        (void)c1; (void)c2;
        CHECK(scene.findAllByTag("Coin").size() == 2, "findAllByTag hepsini bulur");
    }

    // ── 8) Fizik sorguları + çarpışma katmanları ────────────────────────
    printf("\n[8] Fizik sorgulari\n");
    {
        Scene scene("Fizik");

        // Zemin: genis statik platform, y = -20 civari (ust yuzey y = 0)
        Entity ground = scene.createEntity("Zemin");
        ground.getComponent<TransformComponent>().position = {0.f, -20.f, 0.f};
        auto& gb = ground.addComponent<RigidBodyComponent>();
        gb.type = RigidBodyComponent::BodyType::Static;
        auto& gc = ground.addComponent<BoxColliderComponent>();
        gc.size = {400.f, 40.f};
        gc.categoryBits = CollisionLayer::Ground;

        // Oyuncu: zeminin hemen ustunde (yari yukseklik 16 → merkez y = 16)
        Entity player = scene.createEntity("Oyuncu");
        player.getComponent<TransformComponent>().position = {0.f, 16.f, 0.f};
        auto& pb = player.addComponent<RigidBodyComponent>();
        pb.type = RigidBodyComponent::BodyType::Dynamic;
        pb.fixedRotation = true;
        auto& pc = player.addComponent<BoxColliderComponent>();
        pc.size = {32.f, 32.f};
        pc.categoryBits = CollisionLayer::Player;

        // Sensor bir coin oyuncunun HAVADAKI kopyasinin altinda dursun.
        Entity coin = scene.createEntity("Coin");
        coin.getComponent<TransformComponent>().position = {200.f, 100.f, 0.f};
        auto& cb = coin.addComponent<RigidBodyComponent>();
        cb.type = RigidBodyComponent::BodyType::Static;
        auto& cc = coin.addComponent<BoxColliderComponent>();
        cc.size = {22.f, 22.f};
        cc.isSensor = true;
        cc.categoryBits = CollisionLayer::Pickup;

        Entity flyer = scene.createEntity("Havadaki");
        flyer.getComponent<TransformComponent>().position = {200.f, 132.f, 0.f};
        auto& fb = flyer.addComponent<RigidBodyComponent>();
        fb.type = RigidBodyComponent::BodyType::Static;
        auto& fc = flyer.addComponent<BoxColliderComponent>();
        fc.size = {32.f, 32.f};
        fc.categoryBits = CollisionLayer::Player;

        scene.enablePhysics({0.f, -600.f});

        CHECK(Physics::isOnFloor(scene, player.getHandle()),
              "isOnFloor zemindeki oyuncuyu bulur");
        CHECK(!Physics::isOnFloor(scene, flyer.getHandle()),
              "isOnFloor havadaki nesneyi zeminde saymaz (sensor coin sayilmaz)");

        // Isin: oyuncudan asagi → zemine carpmali
        auto down = Physics::raycastIgnoring(scene, {0.f, 16.f}, {0.f, -10.f},
                                             player.getHandle());
        CHECK(down && down.entity == ground.getHandle(), "raycast zemini bulur");

        // Isin baslangic entity'sini yok sayar
        auto self = Physics::raycast(scene, {0.f, 16.f}, {0.f, -10.f});
        CHECK(self.hit, "raycast bir seye carpar");

        // Katman maskesi: yalniz Pickup arayan isin zemini gormemeli
        auto pickupOnly = Physics::raycastIgnoring(
            scene, {0.f, 16.f}, {0.f, -10.f}, player.getHandle(),
            CollisionLayer::Pickup);
        CHECK(!pickupOnly.hit, "maske istenmeyen katmani eler");

        // Ortusme sorgulari
        auto near = Physics::overlapCircle(scene, {200.f, 100.f}, 40.f);
        bool foundCoin = false;
        for (auto e : near) if (e == coin.getHandle()) foundCoin = true;
        CHECK(foundCoin, "overlapCircle yakindaki nesneyi bulur");

        auto far = Physics::overlapCircle(scene, {2000.f, 2000.f}, 20.f);
        CHECK(far.empty(), "overlapCircle uzakta bos doner");

        auto box = Physics::overlapBox(scene, {0.f, -20.f}, {50.f, 50.f});
        bool foundGround = false;
        for (auto e : box) if (e == ground.getHandle()) foundGround = true;
        CHECK(foundGround, "overlapBox zemini bulur");

        auto pickupsOnly = Physics::overlapCircle(scene, {200.f, 100.f}, 60.f,
                                                  CollisionLayer::Pickup);
        CHECK(pickupsOnly.size() == 1 && pickupsOnly.front() == coin.getHandle(),
              "overlap maskesi yalniz istenen katmani doner");
    }

    // ── 9) Kamera: takip, sınır, sarsıntı ───────────────────────────────
    printf("\n[9] Kamera\n");
    {
        Scene scene("Kamera");
        Entity player = scene.createEntity("Player");
        player.getComponent<TransformComponent>().position = {500.f, 0.f, 0.f};

        Entity camera = scene.createEntity("Kamera");
        auto& cam = camera.addComponent<CameraComponent>();
        cam.primary = true;
        cam.followTag = "Player";
        cam.followSmoothing = 0.1f;
        auto& camT = camera.getComponent<TransformComponent>();
        camT.position = {0.f, 0.f, 0.f};

        advance(scene, 1.f / 60.f, 120);
        CHECK(nearly(camT.position.x, 500.f, 1.f), "kamera hedefe yakinsar");

        // Grup adiyla da takip edilebilmeli
        cam.followTag = "hedefGrubu";
        Entity other = scene.createEntity("Diger");
        other.getComponent<TransformComponent>().position = {-300.f, 0.f, 0.f};
        scene.addToGroup(other.getHandle(), "hedefGrubu");
        advance(scene, 1.f / 60.f, 150);
        CHECK(nearly(camT.position.x, -300.f, 2.f), "kamera grup adiyla da takip eder");

        // Sinirlar
        cam.useLimits = true;
        cam.limits = {-100.f, -100.f, 100.f, 100.f};
        advance(scene, 1.f / 60.f, 60);
        CHECK(camT.position.x >= -100.f - 0.01f, "kamera sinirlarin disina cikmaz");

        // Sarsinti sonlanmali
        cam.followTag.clear();
        cam.useLimits = false;
        camT.position = {0.f, 0.f, 0.f};
        scene.shakeCamera(20.f, 0.2f);
        advance(scene, 1.f / 60.f, 5);
        CHECK(cam.shakeTimer > 0.f, "shakeCamera sarsintiyi baslatir");
        advance(scene, 1.f / 60.f, 40);
        CHECK(cam.shakeTimer <= 0.f && nearly(cam.shakeStrength, 0.f),
              "sarsinti sure sonunda biter");
    }

    // ── 10) Yeni çarpışma şekilleri, tek yönlü platform, eklemler ──────
    printf("\n[10] Sekiller ve eklemler\n");
    {
        Scene scene("Sekiller");
        auto staticBody = [&](const char* name, glm::vec2 pos) {
            Entity e = scene.createEntity(name);
            e.getComponent<TransformComponent>().position = { pos.x, pos.y, 0.f };
            e.addComponent<RigidBodyComponent>().type = RigidBodyComponent::BodyType::Static;
            return e;
        };
        auto dynamicBody = [&](const char* name, glm::vec2 pos) {
            Entity e = scene.createEntity(name);
            e.getComponent<TransformComponent>().position = { pos.x, pos.y, 0.f };
            auto& rb = e.addComponent<RigidBodyComponent>();
            rb.type = RigidBodyComponent::BodyType::Dynamic;
            rb.fixedRotation = true;
            return e;
        };
        auto pos = [](Entity e) {
            const auto& t = e.getComponent<TransformComponent>().position;
            return glm::vec2{ t.x, t.y };
        };

        // Kenar zemini (y = 0) ve üstüne düşen kapsül.
        Entity ground = staticBody("KenarZemin", { 0.f, 0.f });
        ground.addComponent<ChainColliderComponent>().points = { { -400.f, 0.f }, { 400.f, 0.f } };
        Entity capsule = dynamicBody("Kapsul", { 0.f, 100.f });
        auto& cap = capsule.addComponent<CapsuleColliderComponent>();
        cap.radius = 10.f; cap.height = 40.f;

        // İçbükey L çokgen: üçgenlere bölünür.
        Entity ell = staticBody("L", { 600.f, 0.f });
        ell.addComponent<PolygonColliderComponent>().points = {
            { 0.f, 0.f }, { 80.f, 0.f }, { 80.f, 20.f }, { 20.f, 20.f }, { 20.f, 80.f }, { 0.f, 80.f } };

        // Tek yönlü platform (y = 200) ve altından yukarı fırlayan, üstünden
        // düşen iki kutu.
        Entity platform = staticBody("Platform", { -200.f, 200.f });
        auto& pbox = platform.addComponent<BoxColliderComponent>();
        pbox.size = { 120.f, 10.f };
        pbox.oneWay = true;
        Entity riser = dynamicBody("Yukselen", { -200.f, 150.f });
        riser.getComponent<RigidBodyComponent>().gravityScale = 0.f;
        riser.addComponent<BoxColliderComponent>().size = { 16.f, 16.f };
        Entity faller = dynamicBody("Dusen", { -200.f, 260.f });
        faller.addComponent<BoxColliderComponent>().size = { 16.f, 16.f };
        faller.getComponent<RigidBodyComponent>().gravityScale = 1.f;
        // Yükselen kutu yalnız dikey gitsin; düşen kutu platformda kalmalı.

        // Menteşe (sarkaç): dünyaya, 100 px yukarıdaki noktaya.
        Entity bob = dynamicBody("Sarkac", { 1000.f, 300.f });
        bob.getComponent<RigidBodyComponent>().fixedRotation = false;
        bob.addComponent<CircleColliderComponent>().radius = 8.f;
        auto& pin = bob.addComponent<JointComponent>();
        pin.type = JointComponent::Type::Pin;
        pin.anchor = { -100.f, 100.f };     // bob'un yerel uzayında: (900, 400)

        // İp: 80 px; serbest düşen yük ipten fazla uzaklaşamaz.
        Entity hook = staticBody("Kanca", { 1400.f, 500.f });
        hook.addComponent<CircleColliderComponent>().radius = 4.f;
        Entity load = dynamicBody("Yuk", { 1400.f, 450.f });
        load.addComponent<CircleColliderComponent>().radius = 6.f;
        auto& rope = load.addComponent<JointComponent>();
        rope.type = JointComponent::Type::Rope;
        rope.connectedTo = "Kanca";
        rope.length = 80.f;

        // Ray: yalnız yatay kayar (eksen x), yerçekimi onu aşağı çekemez.
        Entity slider = dynamicBody("Kizak", { 1800.f, 300.f });
        slider.addComponent<BoxColliderComponent>().size = { 20.f, 20.f };
        auto& rail = slider.addComponent<JointComponent>();
        rail.type = JointComponent::Type::Slider;
        rail.axis = { 1.f, 0.f };
        rail.motor = true;
        rail.motorSpeed = 60.f;
        rail.maxMotorForce = 1e5f;

        scene.enablePhysics({ 0.f, -600.f });
        // Yukarı fırlat (yerçekimsiz) — tek yönlü platformdan geçmeli.
        Physics::setLinearVelocity(riser.getComponent<RigidBodyComponent>(), { 0.f, 300.f });

        const auto* lshapes = static_cast<std::vector<b2ShapeId>*>(
            ell.getComponent<PolygonColliderComponent>().runtimeShapes);
        CHECK(lshapes && lshapes->size() == 4, "icbukey cokgen ucgenlere bolunur (6 nokta = 4 ucgen)");

        float maxRope = 0.f, pinError = 0.f;
        for (int i = 0; i < 120; ++i) {
            scene.onUpdate(1.f / 60.f);
            maxRope = std::max(maxRope, glm::distance(pos(load), pos(hook)));
            pinError = std::max(pinError, std::abs(glm::distance(pos(bob), glm::vec2{ 900.f, 400.f }) -
                                                   glm::distance(glm::vec2{ 1000.f, 300.f },
                                                                 glm::vec2{ 900.f, 400.f })));
        }
        CHECK(pos(capsule).y > 15.f && pos(capsule).y < 25.f,
              "kapsul kenar zeminine oturur (merkez = yaricap + yari govde)");
        CHECK(pos(riser).y > 220.f, "alttan gelen tek yonlu platformdan gecer");
        CHECK(pos(faller).y > 205.f && pos(faller).y < 220.f, "ustten dusen tek yonlu platformda durur");
        CHECK(pinError < 2.f && pos(bob).x < 1000.f, "mentese sarkaci sabit uzaklikta sallar");
        CHECK(maxRope < 82.f && pos(load).y < 440.f, "ip yuku en cok boyu kadar birakir");
        if (!(std::abs(pos(slider).y - 300.f) < 1.f && pos(slider).x > 1820.f))
            printf("    kizak: %.2f, %.2f\n", pos(slider).x, pos(slider).y);
        CHECK(std::abs(pos(slider).y - 300.f) < 1.f && pos(slider).x > 1820.f,
              "ray yalniz eksen boyunca kayar, motor iter");

        // Serileştirme: yeni bileşenler gidip geri gelir.
        std::string text;
        SceneSerializer::serializeToString(scene, text);
        Scene copy("Kopya");
        const bool loaded = SceneSerializer::deserializeFromString(copy, text);
        auto& creg = copy.getRegistry();
        bool capsuleOk = false, chainOk = false, polyOk = false, jointOk = false, oneWayOk = false;
        for (auto [e, tag] : creg.view<TagComponent>().each()) {
            if (tag.name == "Kapsul") capsuleOk = creg.all_of<CapsuleColliderComponent>(e) &&
                                                  creg.get<CapsuleColliderComponent>(e).height == 40.f;
            if (tag.name == "KenarZemin") chainOk = creg.all_of<ChainColliderComponent>(e) &&
                                                    creg.get<ChainColliderComponent>(e).points.size() == 2;
            if (tag.name == "L") polyOk = creg.all_of<PolygonColliderComponent>(e) &&
                                          creg.get<PolygonColliderComponent>(e).points.size() == 6;
            if (tag.name == "Yuk") jointOk = creg.all_of<JointComponent>(e) &&
                                             creg.get<JointComponent>(e).type == JointComponent::Type::Rope &&
                                             creg.get<JointComponent>(e).connectedTo == "Kanca";
            if (tag.name == "Platform") oneWayOk = creg.get<BoxColliderComponent>(e).oneWay;
        }
        CHECK(loaded && capsuleOk && chainOk && polyOk && jointOk && oneWayOk,
              "kapsul, cokgen, kenar, eklem ve tek yonlu ayar kaydedilip okunur");
    }

    // ── 11) Karakter gövdesi (moveAndSlide) ─────────────────────────────
    printf("\n[11] Karakter govdesi\n");
    {
        struct World {
            Scene scene{ "Karakter" };
            Entity solid(const char* name, glm::vec2 center, glm::vec2 size, bool oneWay = false) {
                Entity e = scene.createEntity(name);
                e.getComponent<TransformComponent>().position = { center.x, center.y, 0.f };
                e.addComponent<RigidBodyComponent>().type = RigidBodyComponent::BodyType::Static;
                auto& b = e.addComponent<BoxColliderComponent>();
                b.size = size;
                b.oneWay = oneWay;
                return e;
            }
            Entity character(glm::vec2 at) {
                Entity e = scene.createEntity("Oyuncu");
                e.getComponent<TransformComponent>().position = { at.x, at.y, 0.f };
                auto& rb = e.addComponent<RigidBodyComponent>();
                rb.type = RigidBodyComponent::BodyType::Kinematic;
                rb.fixedRotation = true;
                auto& c = e.addComponent<CapsuleColliderComponent>();
                c.radius = 10.f;
                c.height = 40.f;
                e.addComponent<CharacterBodyComponent>();
                return e;
            }
            void run(Entity e, int frames, float vx = 0.f) {
                for (int i = 0; i < frames; ++i) {
                    scene.onUpdate(1.f / 60.f);
                    auto& cb = e.getComponent<CharacterBodyComponent>();
                    cb.velocity.x = vx;
                    Physics::moveAndSlide(scene, e.getHandle(), 1.f / 60.f);
                }
            }
        };
        auto pos = [](Entity e) {
            const auto& t = e.getComponent<TransformComponent>().position;
            return glm::vec2{ t.x, t.y };
        };

        {   // Düşüp zemine oturur; duvarda durur; tavana çarpar.
            World w;
            w.solid("Zemin", { 0.f, -20.f }, { 2000.f, 40.f });        // üst yüzey y = 0
            w.solid("Duvar", { 220.f, 100.f }, { 40.f, 200.f });       // sol yüzü x = 200
            w.solid("Tavan", { -300.f, 120.f }, { 200.f, 20.f });      // alt yüzü y = 110
            Entity p = w.character({ 0.f, 120.f });
            w.scene.enablePhysics({ 0.f, -800.f });
            w.run(p, 90);
            auto& cb = p.getComponent<CharacterBodyComponent>();
            CHECK(cb.onFloor && std::abs(pos(p).y - 20.f) < 1.5f && std::abs(cb.velocity.y) < 0.01f,
                  "karakter duser, zemine oturur, dusme hizi sifirlanir");
            w.run(p, 90, 240.f);
            CHECK(cb.onWall && std::abs(pos(p).x - 190.f) < 1.5f && cb.onFloor,
                  "duvara yururken durur (duvar + zemin temasi)");
            CHECK(std::abs(cb.velocity.x) < 0.01f, "duvara dogru hiz kirpilir");
            // Tavanın altına git ve zıpla.
            p.getComponent<TransformComponent>().position = { -300.f, 20.f, 0.f };
            w.run(p, 2);
            cb.velocity.y = 700.f;
            bool hitCeiling = false;
            float topY = 0.f;
            for (int i = 0; i < 40; ++i) {
                w.scene.onUpdate(1.f / 60.f);
                Physics::moveAndSlide(w.scene, p.getHandle(), 1.f / 60.f);
                hitCeiling |= cb.onCeiling;
                topY = std::max(topY, pos(p).y);
            }
            CHECK(hitCeiling && topY < 91.f, "ziplayan karakter tavana carpar, gecmez");
        }

        {   // Eğim: durunca kaymaz, yürüyünce çıkar.
            World w;
            w.solid("Zemin", { 0.f, -20.f }, { 2000.f, 40.f });
            Entity ramp = w.scene.createEntity("Rampa");
            ramp.addComponent<RigidBodyComponent>().type = RigidBodyComponent::BodyType::Static;
            ramp.addComponent<PolygonColliderComponent>().points = {
                { 100.f, 0.f }, { 400.f, 0.f }, { 400.f, 150.f } };   // ~26.6°
            Entity p = w.character({ 300.f, 140.f });
            w.scene.enablePhysics({ 0.f, -800.f });
            w.run(p, 60);
            const glm::vec2 rest = pos(p);
            w.run(p, 60);
            auto& cb = p.getComponent<CharacterBodyComponent>();
            CHECK(cb.onFloor && glm::distance(rest, pos(p)) < 0.5f && cb.floorNormal.x < -0.3f,
                  "egimde duran karakter kaymaz (zemin normali egik)");
            w.run(p, 30, 120.f);
            CHECK(pos(p).x > rest.x + 40.f && pos(p).y > rest.y + 15.f && cb.onFloor,
                  "yokus yukari yurur, zeminde kalir");
            w.run(p, 120, -150.f);
            CHECK(cb.onFloor && pos(p).x < 120.f, "yokus asagi inerken zeminden kopmaz");
        }

        {   // Tek yönlü platform: alttan zıplayıp üstüne konar.
            World w;
            w.solid("Zemin", { 0.f, -20.f }, { 2000.f, 40.f });
            w.solid("Platform", { 0.f, 80.f }, { 200.f, 10.f }, true);   // üst yüzey y = 85
            Entity p = w.character({ 0.f, 20.f });
            w.scene.enablePhysics({ 0.f, -800.f });
            w.run(p, 10);
            auto& cb = p.getComponent<CharacterBodyComponent>();
            cb.velocity.y = 600.f;
            w.run(p, 120);
            CHECK(cb.onFloor && std::abs(pos(p).y - 105.f) < 2.f,
                  "alttan zipladigi tek yonlu platformun ustune konar");
        }

        {   // Dinamik kutuyu iter.
            World w;
            w.solid("Zemin", { 0.f, -20.f }, { 2000.f, 40.f });
            Entity box = w.scene.createEntity("Kutu");
            box.getComponent<TransformComponent>().position = { 80.f, 15.f, 0.f };
            box.addComponent<RigidBodyComponent>();
            box.addComponent<BoxColliderComponent>().size = { 30.f, 30.f };
            Entity p = w.character({ 0.f, 20.f });
            w.scene.enablePhysics({ 0.f, -800.f });
            w.run(p, 10);
            const float boxStart = pos(box).x;
            w.run(p, 90, 150.f);
            CHECK(pos(box).x > boxStart + 40.f, "karakter dinamik kutuyu iter");
        }
    }

    // ── 12) Yol bulma ───────────────────────────────────────────────────
    printf("\n[12] Yol bulma\n");
    {
        using Navigation::Grid;
        // 10×10 ızgara, x = 5 sütununda y = 0..8 duvar (yalnız en üstte geçit).
        Grid g({ 0.f, 0.f }, 10.f, 10, 10);
        for (int y = 0; y < 9; ++y) g.setWalkable({ 5, y }, false);
        const auto cells = g.findCellPath({ 0, 0 }, { 9, 0 });
        bool allOpen = !cells.empty(), noCornerCut = true, viaGap = false;
        for (size_t i = 0; i < cells.size(); ++i) {
            allOpen &= g.walkable(cells[i]);
            viaGap |= cells[i] == glm::ivec2(5, 9);
            if (i > 0) {
                const glm::ivec2 d = cells[i] - cells[i - 1];
                if (d.x != 0 && d.y != 0)
                    noCornerCut &= g.walkable({ cells[i].x, cells[i - 1].y }) &&
                                   g.walkable({ cells[i - 1].x, cells[i].y });
            }
        }
        CHECK(allOpen && viaGap && noCornerCut && cells.front() == glm::ivec2(0, 0) &&
              cells.back() == glm::ivec2(9, 0), "A* duvarin etrafindan gecitten dolasir, kose kesmez");
        g.setWalkable({ 5, 9 }, false);
        CHECK(g.findCellPath({ 0, 0 }, { 9, 0 }).empty(), "gecit kapaninca yol yok");
        g.setWalkable({ 5, 9 }, true);

        Grid open({ 0.f, 0.f }, 10.f, 10, 10);
        const auto straight = open.findPath({ 5.f, 5.f }, { 95.f, 95.f });
        CHECK(straight.size() == 2, "acik alanda duzlestirilmis yol tek dogru parcasi");
        open.diagonal = false;
        const auto manhattan = open.findCellPath({ 0, 0 }, { 3, 3 });
        CHECK(manhattan.size() == 7, "capraz kapaliyken yalniz dik adimlar (6 adim)");
        CHECK(!g.lineOfSight({ 15.f, 45.f }, { 85.f, 45.f }) && open.lineOfSight({ 15.f, 45.f }, { 85.f, 45.f }),
              "gorus hatti duvarda kesilir, acikta gecer");

        Grid mud({ 0.f, 0.f }, 10.f, 7, 3);
        mud.diagonal = false;
        for (int x = 1; x < 6; ++x) mud.setCost({ x, 1 }, 10.f);   // orta sıra çamur
        const auto around = mud.findCellPath({ 0, 1 }, { 6, 1 });
        bool avoided = true;
        for (const auto& c : around) if (c.y == 1 && c.x > 0 && c.x < 6) avoided = false;
        CHECK(!around.empty() && avoided, "pahali hucrelerden kacinir");

        // Arama tamponu yeniden kullanılır: aynı sorgu aynı yolu verir; büyük ve
        // küçük ızgara arasında gidip gelmek eski aramanın izini taşımaz.
        Grid big({ 0.f, 0.f }, 10.f, 64, 64);
        for (int y = 0; y < 63; ++y) big.setWalkable({ 32, y }, false);
        const auto bigPath = big.findCellPath({ 0, 0 }, { 63, 0 });
        CHECK(!bigPath.empty() && g.findCellPath({ 0, 0 }, { 9, 0 }) == cells &&
              big.findCellPath({ 0, 0 }, { 63, 0 }) == bigPath && g.findCellPath({ 0, 0 }, { 9, 0 }) == cells,
              "A* tamponu aramalar arasinda yeniden kullanilir, sonuc degismez");
        // Ayrı iş parçacıklarında aynı anda arama (ajanların paralel yolu): sonuçlar seriyle aynı.
        {
            std::vector<std::vector<glm::ivec2>> parallel(8);
            std::vector<std::thread> threads;
            for (int t = 0; t < 8; ++t)
                threads.emplace_back([&, t] { parallel[static_cast<size_t>(t)] = big.findCellPath({ 0, t }, { 63, 63 - t }); });
            for (std::thread& th : threads) th.join();
            bool same = true;
            for (int t = 0; t < 8; ++t) same &= parallel[static_cast<size_t>(t)] == big.findCellPath({ 0, t }, { 63, 63 - t });
            CHECK(same, "es zamanli A* aramalari seri aramayla ayni yolu verir");
        }

        const auto toWall = g.findPath({ 5.f, 5.f }, { 55.f, 45.f });   // hedef duvarın içinde
        CHECK(!toWall.empty() && g.walkable(g.cellAt(toWall.back())),
              "hedef engelin icindeyse en yakin gecilebilir yere gider");

        Navigation::Graph graph;
        graph.addPoint(1, { 0.f, 0.f });
        graph.addPoint(2, { 100.f, 0.f });
        graph.addPoint(3, { 100.f, 100.f });
        graph.addPoint(4, { 0.f, 100.f });
        graph.connect(1, 2); graph.connect(2, 3); graph.connect(3, 4); graph.connect(1, 3);
        CHECK(graph.findPathIds(1, 3) == std::vector<int>({ 1, 3 }), "grafikte kisa yol (kosegen baglanti)");
        graph.setDisabled(3, true);
        CHECK(graph.findPathIds(1, 4).empty() && graph.closestPoint({ 90.f, 90.f }) != 3,
              "kapali nokta yolda ve en yakin aramasinda kullanilmaz");
        graph.setDisabled(3, false);
        graph.disconnect(1, 3);
        CHECK(graph.findPathIds(1, 3) == std::vector<int>({ 1, 2, 3 }), "baglanti kesilince dolasir");

        // Sahne: ajan ile hedef arasında statik duvar; ajan etrafından gider.
        Scene scene("YolBulma");
        Entity wall = scene.createEntity("Duvar");
        wall.getComponent<TransformComponent>().position = { 0.f, 0.f, 0.f };
        wall.addComponent<RigidBodyComponent>().type = RigidBodyComponent::BodyType::Static;
        wall.addComponent<BoxColliderComponent>().size = { 40.f, 300.f };
        Entity target = scene.createEntity("Hedef");
        target.getComponent<TransformComponent>().position = { 150.f, 0.f, 0.f };
        Entity hunter = scene.createEntity("Avci");
        hunter.getComponent<TransformComponent>().position = { -150.f, 0.f, 0.f };
        auto& hrb = hunter.addComponent<RigidBodyComponent>();
        hrb.type = RigidBodyComponent::BodyType::Kinematic;
        hrb.fixedRotation = true;
        hunter.addComponent<CircleColliderComponent>().radius = 10.f;
        hunter.addComponent<CharacterBodyComponent>().gravityScale = 0.f;
        auto& agent = hunter.addComponent<NavigationAgentComponent>();
        agent.speed = 300.f;
        agent.followTarget = "Hedef";
        scene.enablePhysics({ 0.f, 0.f });
        float maxAbsY = 0.f;
        bool touchedWall = false;
        for (int i = 0; i < 240; ++i) {
            scene.onUpdate(1.f / 60.f);
            const auto& t = hunter.getComponent<TransformComponent>().position;
            maxAbsY = std::max(maxAbsY, std::abs(t.y));
            touchedWall |= std::abs(t.x) < 30.f && std::abs(t.y) < 150.f;
        }
        const auto& hp = hunter.getComponent<TransformComponent>().position;
        const Navigation::Grid& nav = scene.navigation();
        CHECK(!nav.empty() && !nav.walkable(nav.cellAt({ 0.f, 0.f })) && nav.walkable(nav.cellAt({ -150.f, 0.f })),
              "izgara statik duvardan kurulur (ajan yaricapi kadar sisirilir)");
        if (!(glm::distance(glm::vec2(hp.x, hp.y), glm::vec2(150.f, 0.f)) < 12.f && maxAbsY > 150.f && !touchedWall))
            printf("    avci: (%.1f, %.1f) maxY %.1f duvar %d yol %zu idx %zu aktif %d bitti %d izgara %dx%d\n",
                   hp.x, hp.y, maxAbsY, (int)touchedWall, agent.path.size(), agent.index,
                   (int)agent.active, (int)agent.finished, nav.width(), nav.height());
        CHECK(glm::distance(glm::vec2(hp.x, hp.y), glm::vec2(150.f, 0.f)) < 12.f && maxAbsY > 150.f && !touchedWall,
              "ajan hedefi duvarin etrafindan dolasarak bulur");
    }

    // ── 13) Kayıt / yükleme ─────────────────────────────────────────────
    printf("\n[13] Kayit / yukleme\n");
    {
        namespace fs = std::filesystem;
        const fs::path dir = fs::temp_directory_path() / "myengine_saves_test";
        fs::remove_all(dir);
        GameData::setSaveDirectory(dir);
        GameData::clear();
        CHECK(!GameData::saveExists() && !GameData::load(), "kayit yokken yukleme basarisiz");

        GameData::setInt("altin", 42);
        GameData::setFloat("hiz", 1.5f);
        GameData::setBool("kazandi", true);
        GameData::setString("ad", "Çağrı Öz");
        CHECK(GameData::save() && GameData::saveExists() && GameData::saveTime() > 0,
              "depo diske yazilir, zamani okunur");
        GameData::clear();
        GameData::setInt("gecici", 7);
        CHECK(GameData::load() && GameData::getInt("altin") == 42 &&
              nearly(GameData::getFloat("hiz"), 1.5f) && GameData::getBool("kazandi") &&
              GameData::getString("ad") == "Çağrı Öz" && !GameData::has("gecici"),
              "yukleme depoyu kayittakiyle degistirir (turler korunur)");
        GameData::setInt("altin", 1);
        CHECK(GameData::save("yuva 2/../x") && GameData::saveSlots().size() == 2 &&
              fs::exists(dir / "yuva_2____x.json"),
              "yuva adi guvenli dosya adina cevrilir, yuvalar listelenir");
        std::ofstream(dir / "bozuk.json") << "{ bu json degil";
        GameData::setInt("altin", 9);
        CHECK(!GameData::load("bozuk") && GameData::getInt("altin") == 9,
              "bozuk kayit depoyu bozmaz");
        CHECK(GameData::deleteSave("yuva 2/../x") && !GameData::saveExists("yuva 2/../x"),
              "kayit silinir");
        GameData::clear();
        fs::remove_all(dir);
    }

    printf("\n[14] Arayuz (UI)\n");
    {
        InputMap::setupDefaults();
        UI::setReferenceSize({ 1280.f, 720.f });
        Scene scene("UI");
        auto& reg = scene.getRegistry();
        auto ui = [&](const char* name, entt::entity parent = entt::null) {
            Entity e = scene.createEntity(name);
            e.addComponent<UIRectComponent>();
            if (parent != entt::null) Hierarchy::setParent(reg, e.getHandle(), parent);
            return e;
        };
        // Çapa ve kayma
        Entity centered = ui("Orta");
        centered.getComponent<UIRectComponent>().setAnchored({ 0.5f, 0.5f }, { 200.f, 50.f });
        Entity full = ui("Tam");
        full.getComponent<UIRectComponent>().setFullRect(20.f);
        full.getComponent<UIRectComponent>().mouseFilter = UIMouseFilter::Ignore;
        Entity corner = ui("Kose", full.getHandle());
        auto& cr = corner.getComponent<UIRectComponent>();
        cr.anchorMin = cr.anchorMax = { 1.f, 1.f };   // ebeveynin sağ üstü
        cr.offsetMin = { -60.f, -30.f };
        cr.offsetMax = { 0.f, 0.f };
        cr.mouseFilter = UIMouseFilter::Ignore;
        UI::layout(reg, { 1280.f, 720.f }, 1.f);
        const auto& rc = centered.getComponent<UIRectComponent>();
        CHECK(nearly(rc.rectMin.x, 540.f) && nearly(rc.rectMin.y, 335.f) &&
              nearly(rc.rectMax.x, 740.f) && nearly(rc.rectMax.y, 385.f), "ortaya capali kutu");
        CHECK(nearly(cr.rectMax.x, 1260.f) && nearly(cr.rectMax.y, 700.f) &&
              nearly(cr.rectMin.x, 1200.f) && nearly(cr.rectMin.y, 670.f),
              "cocuk ebeveynin dikdortgenine tutunur (kenar boslugu dahil)");
        CHECK(nearly(UI::scaleFor({ 2560.f, 1440.f }), 2.f) && nearly(UI::scaleFor({ 1280.f, 1440.f }), 1.f),
              "olcek en-boy oranini korur");

        // Dikey kutu: üstten dizilir, padding ve aralık
        Entity box = ui("Kutu");
        auto& br = box.getComponent<UIRectComponent>();
        br.setAnchored({ 0.f, 0.f }, { 0.f, 0.f });
        br.offsetMin = { 100.f, 100.f };
        br.offsetMax = { 100.f, 100.f };   // içerik büyütür
        br.mouseFilter = UIMouseFilter::Ignore;
        auto& bc = box.addComponent<UIContainerComponent>();
        bc.type = UIContainerComponent::Type::VBox;
        bc.spacing = 10.f;
        bc.padding = { 5.f, 6.f, 7.f, 8.f };   // sol, üst, sağ, alt
        Entity a = ui("A", box.getHandle()); a.getComponent<UIRectComponent>().minSize = { 100.f, 30.f };
        Entity b = ui("B", box.getHandle()); b.getComponent<UIRectComponent>().minSize = { 150.f, 40.f };
        Entity hidden = ui("Gizli", box.getHandle());
        hidden.getComponent<UIRectComponent>().minSize = { 500.f, 500.f };
        hidden.getComponent<UIRectComponent>().visible = false;
        Entity c = ui("C", box.getHandle()); c.getComponent<UIRectComponent>().minSize = { 80.f, 20.f };
        UI::layout(reg, { 1280.f, 720.f }, 1.f);
        const glm::vec2 boxMin = UI::minimumSize(reg, box.getHandle(), 1.f);
        CHECK(nearly(boxMin.x, 162.f) && nearly(boxMin.y, 30.f + 40.f + 20.f + 20.f + 14.f),
              "dikey kutunun en kucuk boyutu (gizli cocuk sayilmaz)");
        const auto& ra = a.getComponent<UIRectComponent>();
        const auto& rb = b.getComponent<UIRectComponent>();
        const auto& rcc = c.getComponent<UIRectComponent>();
        CHECK(nearly(br.rectMax.y, 100.f + boxMin.y) && nearly(ra.rectMax.y, br.rectMax.y - 6.f) &&
              nearly(rb.rectMax.y, ra.rectMin.y - 10.f) && nearly(rcc.rectMin.y, br.rectMin.y + 8.f),
              "ilk cocuk ustte, aralik ve ic bosluk");
        CHECK(nearly(ra.rectMin.x, 105.f) && nearly(ra.size().x, 150.f), "cocuklar genisligi doldurur");
        CHECK(!hidden.getComponent<UIRectComponent>().shown && ra.shown, "gizli cocuk gorunmez");

        // Yatay kutu: expandX artan yeri alır; ızgara; ortala
        Entity row = ui("Satir");
        row.getComponent<UIRectComponent>().setAnchored({ 0.5f, 0.f }, { 400.f, 40.f }, { 0.f, 40.f });
        row.addComponent<UIContainerComponent>().type = UIContainerComponent::Type::HBox;
        row.getComponent<UIContainerComponent>().spacing = 0.f;
        Entity left = ui("Sol", row.getHandle()); left.getComponent<UIRectComponent>().minSize = { 100.f, 10.f };
        Entity grow = ui("Esnek", row.getHandle());
        grow.getComponent<UIRectComponent>().minSize = { 50.f, 10.f };
        grow.getComponent<UIRectComponent>().expandX = true;
        Entity grid = ui("Izgara");
        grid.getComponent<UIRectComponent>().setAnchored({ 0.f, 1.f }, { 0.f, 0.f });
        auto& gc = grid.addComponent<UIContainerComponent>();
        gc.type = UIContainerComponent::Type::Grid;
        gc.columns = 2;
        gc.spacing = 4.f;
        Entity g1 = ui("G1", grid.getHandle()); g1.getComponent<UIRectComponent>().minSize = { 30.f, 10.f };
        Entity g2 = ui("G2", grid.getHandle()); g2.getComponent<UIRectComponent>().minSize = { 50.f, 20.f };
        Entity g3 = ui("G3", grid.getHandle()); g3.getComponent<UIRectComponent>().minSize = { 40.f, 15.f };
        UI::layout(reg, { 1280.f, 720.f }, 1.f);
        CHECK(nearly(grow.getComponent<UIRectComponent>().size().x, 300.f) &&
              nearly(grow.getComponent<UIRectComponent>().rectMin.x, 540.f),
              "yatay kutuda expandX artan genisligi alir");
        const glm::vec2 gmin = UI::minimumSize(reg, grid.getHandle(), 1.f);
        CHECK(nearly(gmin.x, 40.f + 4.f + 50.f) && nearly(gmin.y, 20.f + 4.f + 15.f), "izgara en kucuk boyutu");
        CHECK(nearly(g3.getComponent<UIRectComponent>().rectMin.x, g1.getComponent<UIRectComponent>().rectMin.x) &&
              g3.getComponent<UIRectComponent>().rectMax.y < g1.getComponent<UIRectComponent>().rectMin.y,
              "izgarada ucuncu cocuk alt satirda");

        // Etkileşim: fare, tıklama, olay
        scene.destroyEntity(full);   // tam ekran (Ignore) kutu artık gerekmez
        auto& button = centered.addComponent<UIButtonComponent>();
        (void)button;
        int clicks = 0;
        scene.events().on<UIButtonPressed>([&](const UIButtonPressed& ev) {
            if (ev.button == centered.getHandle()) ++clicks;
        });
        UI::layout(reg, { 1280.f, 720.f }, 1.f);
        Input::setWindowSize({ 1280.f, 720.f });
        Input::clearGameView();
        auto mouseMove = [](float x, float y) {
            SDL_Event e{};
            e.type = SDL_MOUSEMOTION;
            e.motion.x = static_cast<int>(x);
            e.motion.y = static_cast<int>(y);
            Input::processEvent(e);
        };
        auto mouseButton = [](bool down) {
            SDL_Event e{};
            e.type = down ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
            e.button.button = SDL_BUTTON_LEFT;
            Input::processEvent(e);
        };
        auto key = [](SDL_Keycode k, bool down) {
            SDL_Event e{};
            e.type = down ? SDL_KEYDOWN : SDL_KEYUP;
            e.key.keysym.sym = k;
            Input::processEvent(e);
        };
        auto click = [&](float x, float y) {   // pencere noktası (sol üst köken)
            Input::beginFrame(); mouseMove(x, y); mouseButton(true); UI::update(scene);
            Input::beginFrame(); mouseButton(false); UI::update(scene);
        };
        Input::beginFrame(); mouseMove(640.f, 360.f); UI::update(scene);
        CHECK(centered.getComponent<UIButtonComponent>().hovered && UI::pointerOverUI(reg),
              "fare dugmenin ustunde (y asagi pencere -> y yukari UI)");
        click(640.f, 360.f);
        CHECK(clicks == 1 && centered.getComponent<UIButtonComponent>().justPressed, "tiklama olay yayar");
        Input::beginFrame(); UI::update(scene);
        CHECK(!centered.getComponent<UIButtonComponent>().justPressed, "justPressed bir kare surer");
        // Basıp dışarıda bırakmak tıklama değildir.
        Input::beginFrame(); mouseMove(640.f, 360.f); mouseButton(true); UI::update(scene);
        Input::beginFrame(); mouseMove(100.f, 100.f); mouseButton(false); UI::update(scene);
        CHECK(clicks == 1, "disarida birakilan basis tiklama sayilmaz");
        centered.getComponent<UIButtonComponent>().disabled = true;
        click(640.f, 360.f);
        CHECK(clicks == 1, "devre disi dugme basilmaz");
        centered.getComponent<UIButtonComponent>().disabled = false;
        // Üstteki panel (Stop) tıklamayı keser.
        Entity cover = ui("Ortu");
        cover.getComponent<UIRectComponent>().setFullRect();
        cover.addComponent<UIPanelComponent>();
        UI::layout(reg, { 1280.f, 720.f }, 1.f);
        click(640.f, 360.f);
        CHECK(clicks == 1 && UI::pointerOverUI(reg), "ustteki panel tiklamayi keser");
        cover.getComponent<UIRectComponent>().mouseFilter = UIMouseFilter::Ignore;
        click(640.f, 360.f);
        CHECK(clicks == 2, "Ignore panel tiklamayi gecirir");
        // Editörün Oynat görüntüsü: oyun pencerenin bir bölümünde.
        Input::setGameView({ 100.f, 50.f }, { 640.f, 360.f });
        click(100.f + 320.f, 50.f + 180.f);
        CHECK(clicks == 3, "oyun gorunumu (editor paneli) eslemesi");
        Input::clearGameView();

        // Kaydırıcı: sürükleme ve adım
        Entity sliderE = ui("Ses");
        sliderE.getComponent<UIRectComponent>().setAnchored({ 0.5f, 0.f }, { 222.f, 22.f }, { 0.f, 100.f });
        auto& slider = sliderE.addComponent<UISliderComponent>();
        slider.minValue = 0.f; slider.maxValue = 10.f; slider.step = 1.f; slider.value = 5.f;
        float lastValue = -1.f;
        scene.events().on<UIValueChanged>([&](const UIValueChanged& ev) { lastValue = ev.value; });
        UI::layout(reg, { 1280.f, 720.f }, 1.f);
        const auto& sr = sliderE.getComponent<UIRectComponent>();
        const float sy = 720.f - sr.center().y;
        Input::beginFrame(); mouseMove(sr.rectMin.x + 1.f, sy); mouseButton(true); UI::update(scene);
        CHECK(nearly(slider.value, 0.f) && nearly(lastValue, 0.f) && slider.dragging, "kaydirici basinca degisir");
        Input::beginFrame(); mouseMove(sr.rectMax.x - 1.f, sy); UI::update(scene);
        CHECK(nearly(slider.value, 10.f), "suruklerken izler");
        Input::beginFrame(); mouseMove(sr.center().x + 3.f, sy); UI::update(scene);
        CHECK(nearly(slider.value, 5.f), "adima yuvarlanir");
        Input::beginFrame(); mouseButton(false); UI::update(scene);
        CHECK(!slider.dragging, "birakinca surukleme biter");

        // Onay kutusu
        Entity checkE = ui("Tam ekran");
        checkE.getComponent<UIRectComponent>().setAnchored({ 0.5f, 0.f }, { 200.f, 30.f }, { 0.f, 200.f });
        checkE.addComponent<UICheckBoxComponent>();
        bool toggledOn = false;
        scene.events().on<UIToggled>([&](const UIToggled& ev) { toggledOn = ev.on; });
        UI::layout(reg, { 1280.f, 720.f }, 1.f);
        click(640.f, 720.f - 200.f);
        CHECK(checkE.getComponent<UICheckBoxComponent>().checked && toggledOn, "onay kutusu isaretlenir");

        // Klavye odağı: autoFocus, ok tuşu, Enter
        UI::focus(reg, entt::null);
        centered.getComponent<UIRectComponent>().autoFocus = true;
        Input::beginFrame(); UI::update(scene);
        CHECK(UI::state(reg).focused == centered.getHandle(), "acilinca odaklan");
        Input::beginFrame(); key(SDLK_DOWN, true); UI::update(scene);
        Input::beginFrame(); key(SDLK_DOWN, false); UI::update(scene);
        CHECK(UI::state(reg).focused == checkE.getHandle(), "asagi ok en yakin alttaki kontrole gecer");
        Input::beginFrame(); key(SDLK_RETURN, true); UI::update(scene);
        Input::beginFrame(); key(SDLK_RETURN, false); UI::update(scene);
        CHECK(!checkE.getComponent<UICheckBoxComponent>().checked, "Enter odaktaki kontrolu calistirir");
        Input::beginFrame(); key(SDLK_DOWN, true); UI::update(scene);
        Input::beginFrame(); key(SDLK_DOWN, false); UI::update(scene);
        Input::beginFrame(); key(SDLK_RIGHT, true); UI::update(scene);
        Input::beginFrame(); key(SDLK_RIGHT, false); UI::update(scene);
        CHECK(UI::state(reg).focused == sliderE.getHandle() && nearly(slider.value, 6.f),
              "kaydiricida sag ok degeri artirir");
        checkE.getComponent<UIRectComponent>().visible = false;
        UI::focus(reg, checkE.getHandle());
        UI::layout(reg, { 1280.f, 720.f }, 1.f);
        Input::beginFrame(); UI::update(scene);
        CHECK(UI::state(reg).focused != checkE.getHandle(), "gizlenen kontrol odagi birakir");

        // Kayıt gidiş-dönüşü
        auto& lab = sliderE.addComponent<UILabelComponent>();
        lab.text = "MENU_START"; lab.hAlign = UIAlign::End; lab.wrap = true;
        box.getComponent<UIContainerComponent>().type = UIContainerComponent::Type::Grid;
        centered.getComponent<UIButtonComponent>().normal.cornerRadius = 3.f;
        centered.getComponent<UIButtonComponent>().toggleMode = true;
        std::string text;
        SceneSerializer::serializeToString(scene, text);
        Scene copy("UI2");
        SceneSerializer::deserializeFromString(copy, text);
        bool ok = false;
        copy.getRegistry().view<UIButtonComponent, UIRectComponent>().each(
            [&](const UIButtonComponent& bb, const UIRectComponent& rr) {
                ok = bb.toggleMode && nearly(bb.normal.cornerRadius, 3.f) && rr.autoFocus &&
                     nearly(rr.offsetMax.x, 100.f);
            });
        int labels = 0, grids = 0, sliders = 0, hiddenCount = 0;
        copy.getRegistry().view<UILabelComponent>().each([&](const UILabelComponent& l) {
            labels += l.text == "MENU_START" && l.hAlign == UIAlign::End && l.wrap; });
        copy.getRegistry().view<UIContainerComponent>().each([&](const UIContainerComponent& cc) {
            grids += cc.type == UIContainerComponent::Type::Grid; });
        copy.getRegistry().view<UISliderComponent>().each([&](const UISliderComponent& ss) {
            sliders += nearly(ss.value, 6.f) && nearly(ss.step, 1.f); });
        copy.getRegistry().view<UIRectComponent>().each([&](const UIRectComponent& rr) {
            hiddenCount += !rr.visible; });
        CHECK(ok && labels == 1 && grids >= 1 && sliders == 1 && hiddenCount == 2,
              "arayuz bilesenleri kaydedilip yuklenir");
    }

    printf("\n[15] Animasyon (AnimationPlayer)\n");
    {
        using Animation::ValueType;
        AnimTrack tr;
        tr.property = "position";
        tr.keys = { { 0.f, { 0.f, 0.f, 0.f, 0.f } }, { 1.f, { 100.f, 50.f, 0.f, 0.f } },
                    { 2.f, { 100.f, 50.f, 0.f, 0.f } } };
        glm::vec4 v;
        CHECK(Animation::sample(tr, 0.5f, ValueType::Vec2, v) && nearly(v.x, 50.f) && nearly(v.y, 25.f),
              "dogrusal ara deger");
        CHECK(Animation::sample(tr, -1.f, ValueType::Vec2, v) && nearly(v.x, 0.f) &&
              Animation::sample(tr, 9.f, ValueType::Vec2, v) && nearly(v.x, 100.f), "uclarda sabit");
        tr.keys[0].ease = AnimEase::In;
        Animation::sample(tr, 0.5f, ValueType::Vec2, v);
        CHECK(v.x < 50.f && v.x > 0.f, "yavas baslayan egri");
        tr.keys[0].ease = AnimEase::Step;
        Animation::sample(tr, 0.99f, ValueType::Vec2, v);
        CHECK(nearly(v.x, 0.f), "adim egrisi bir sonraki anahtara kadar sabit");
        AnimTrack frames;
        frames.property = "sprite.frame";
        frames.keys = { { 0.f, { 0.f, 0, 0, 0 } }, { 1.f, { 8.f, 0, 0, 0 } } };
        Animation::sample(frames, 0.49f, ValueType::Int, v);
        CHECK(nearly(v.x, 3.f), "tamsayi iz asagi yuvarlanir (kare 3)");
        AnimTrack flag;
        flag.keys = { { 0.f, { 0.f, 0, 0, 0 } }, { 1.f, { 1.f, 0, 0, 0 } } };
        Animation::sample(flag, 0.9f, ValueType::Bool, v);
        CHECK(nearly(v.x, 0.f), "bool iz atlar");

        Scene scene("Anim");
        auto& reg = scene.getRegistry();
        Entity hero = scene.createEntity("Kahraman");
        Entity arm = scene.createEntity("Kol");
        Entity hand = scene.createEntity("El");
        Hierarchy::setParent(reg, arm.getHandle(), hero.getHandle());
        Hierarchy::setParent(reg, hand.getHandle(), arm.getHandle());
        hand.addComponent<SpriteComponent>();
        CHECK(Animation::resolve(reg, hero.getHandle(), "Kol/El") == hand.getHandle() &&
              Animation::resolve(reg, hand.getHandle(), "../..") == hero.getHandle() &&
              Animation::resolve(reg, hero.getHandle(), "Kol/Yok") == entt::null,
              "hedef yolu cozulur");
        CHECK(Animation::pathTo(reg, hero.getHandle(), hand.getHandle()) == "Kol/El" &&
              Animation::pathTo(reg, hero.getHandle(), hero.getHandle()).empty(), "yolun tersi");

        auto& ap = hero.addComponent<AnimationPlayerComponent>();
        AnimationClip walk;
        walk.name = "yuru";
        walk.length = 1.f;
        walk.loop = AnimLoop::None;
        AnimTrack move;
        move.property = "position";
        move.keys = { { 0.f, { 0.f, 0.f, 0, 0 } }, { 1.f, { 100.f, 0.f, 0, 0 } } };
        AnimTrack tint;
        tint.target = "Kol/El";
        tint.property = "sprite.color";
        tint.keys = { { 0.f, { 1.f, 1.f, 1.f, 1.f } }, { 1.f, { 1.f, 0.f, 0.f, 1.f } } };
        AnimTrack ev;
        ev.events = true;
        ev.keys.push_back({ 0.f, {}, AnimEase::Linear, "basla" });
        ev.keys.push_back({ 0.5f, {}, AnimEase::Linear, "adim" });
        walk.tracks = { move, tint, ev };
        ap.animations.push_back(walk);
        ap.autoplay = "yuru";
        int steps = 0, starts = 0, finishedCount = 0;
        std::string finishedName;
        scene.events().on<AnimationEvent>([&](const AnimationEvent& e) {
            if (e.name == "adim") ++steps;
            if (e.name == "basla") ++starts;
        });
        scene.events().on<AnimationFinished>([&](const AnimationFinished& e) {
            ++finishedCount; finishedName = e.animation; });
        advance(scene, 0.25f, 1);
        CHECK(ap.playing && nearly(hero.getComponent<TransformComponent>().position.x, 25.f) && starts == 1,
              "autoplay baslar, konum ilerler, 0. saniye olayi yayilir");
        CHECK(nearly(hand.getComponent<SpriteComponent>().color.g, 0.75f), "cocugun rengi de degisir");
        advance(scene, 0.25f, 1);
        CHECK(steps == 1, "olay anahtari gecilince bir kez");
        advance(scene, 0.25f, 3);
        CHECK(!ap.playing && finishedCount == 1 && finishedName == "yuru" &&
              nearly(hero.getComponent<TransformComponent>().position.x, 100.f),
              "dongusuz animasyon biter, son deger uygulanir");

        ap.animations[0].loop = AnimLoop::Loop;
        Animation::play(ap, "yuru", true);
        steps = 0;
        advance(scene, 0.2f, 15);   // 3 saniye
        CHECK(ap.playing && steps == 3, "dongude olay her turda bir kez");
        ap.animations[0].loop = AnimLoop::PingPong;
        Animation::play(ap, "yuru", true);
        advance(scene, 0.25f, 6);   // 1.5 sn: ileri gidip geri döner → t = 0.5
        CHECK(ap.backwards && nearly(ap.time, 0.5f, 0.01f) &&
              nearly(hero.getComponent<TransformComponent>().position.x, 50.f, 0.5f), "ileri-geri doner");
        CHECK(!Animation::play(ap, "yok"), "olmayan animasyon calmaz");

        // Özellikler: arayüz konumu, shader parametresi, ışık
        Entity panel = scene.createEntity("Panel");
        auto& pr = panel.addComponent<UIRectComponent>();
        pr.offsetMin = { 0.f, 0.f };
        pr.offsetMax = { 100.f, 40.f };
        CHECK(Animation::setProperty(reg, panel.getHandle(), "ui.position", { 10.f, 20.f, 0, 0 }) &&
              nearly(pr.offsetMax.x, 110.f) && nearly(pr.offsetMax.y, 60.f), "ui.position boyutu korur");
        CHECK(!Animation::hasProperty(reg, panel.getHandle(), "position"), "arayuzde donusum ozelligi yok");
        auto& mat = hand.addComponent<ShaderMaterialComponent>();
        Animation::setProperty(reg, hand.getHandle(), "shader:parlaklik", { 0.7f, 0, 0, 0 });
        CHECK(nearly(mat.params["parlaklik"].x, 0.7f) && Animation::hasProperty(reg, hand.getHandle(), "shader:parlaklik"),
              "shader parametresi canlandirilir");
        Animation::ValueType type;
        CHECK(Animation::propertyType("light.energy", type) && type == ValueType::Float &&
              !Animation::propertyType("bilinmeyen", type), "ozellik tipleri");

        // B8d: alan izleri bileşen kaydından; kimlikler ve sınırlar eskisiyle aynı.
        {
            std::vector<std::string> ids;
            for (const Animation::PropertyInfo& p : Animation::properties()) ids.push_back(p.id);
            const std::vector<std::string> expected = {
                "position", "rotation", "scale", "sprite.color", "sprite.frame", "sprite.flipX",
                "sprite.flipY", "text.color", "text.scale", "light.color", "light.energy",
                "light.radius", "light.enabled", "polygon.color", "line.color", "line.width",
                "ui.position", "ui.size", "ui.visible", "ui.color", "ui.value", "audio.volume",
                "camera.zoom", "camera.followOffset",   // C0-5: kamera kayması eklendi
                "path.progress" };                       // C1.10c: yol takipçisi
            bool all = ids.size() == expected.size();
            for (const std::string& id : expected)
                all = all && std::find(ids.begin(), ids.end(), id) != ids.end();
            CHECK(all, "animasyon ozellik kimlikleri degismedi (kayitli animasyonlar bozulmaz)");
            Entity lamp = scene.createEntity("Lamba");
            auto& light = lamp.addComponent<Light2DComponent>();
            auto& cam = lamp.addComponent<CameraComponent>();
            glm::vec4 got;
            Animation::setProperty(reg, lamp.getHandle(), "light.energy", { -2.f, 0, 0, 0 });
            Animation::setProperty(reg, lamp.getHandle(), "camera.zoom", { 0.f, 0, 0, 0 });
            Animation::setProperty(reg, lamp.getHandle(), "light.color", { 0.2f, 0.4f, 0.6f, 0.1f });
            CHECK(light.energy == 0.f && nearly(cam.zoom, 0.01f) && nearly(light.color.y, 0.4f) &&
                  Animation::getProperty(reg, lamp.getHandle(), "light.color", got) && got.w == 1.f,
                  "alan izleri sinirlari korur (enerji >= 0, yakinlik >= 0.01, renk alfasi 1)");
            CHECK(!Animation::hasProperty(reg, lamp.getHandle(), "sprite.color") &&
                  Animation::propertyLabel("light.radius") == "Işık yarıçapı",
                  "bileseni olmayan nesnede alan izi yok; ad alan tanimindan");
        }

        // Kayıt gidiş-dönüşü
        ap.animations[0].tracks[0].keys[0].ease = AnimEase::Bounce;
        std::string text;
        SceneSerializer::serializeToString(scene, text);
        Scene copy("Anim2");
        SceneSerializer::deserializeFromString(copy, text);
        bool same = false;
        copy.getRegistry().view<AnimationPlayerComponent>().each([&](const AnimationPlayerComponent& c) {
            const AnimationClip& clip = c.animations.at(0);
            same = c.autoplay == "yuru" && clip.loop == AnimLoop::PingPong && clip.tracks.size() == 3 &&
                   clip.tracks[0].keys[0].ease == AnimEase::Bounce && clip.tracks[1].target == "Kol/El" &&
                   clip.tracks[2].events && clip.tracks[2].keys[1].name == "adim" &&
                   nearly(clip.tracks[1].keys[1].value.g, 0.f);
        });
        CHECK(same, "animasyonlar kaydedilip yuklenir");
    }

    printf("\n[16] GPU parcaciklari\n");
    {
        Scene scene("GPU");
        Entity em = scene.createEntity("Yayici");
        auto& g = em.addComponent<GPUParticlesComponent>();
        g.lifetime = 2.f;
        g.preprocess = 1.5f;
        advance(scene, 0.25f, 1);
        CHECK(g.started && nearly(g.time, 1.75f), "on isitma saati ileri sarar");
        g.emitting = false;
        advance(scene, 0.25f, 1);
        CHECK(nearly(g.stopTime, 1.75f) && nearly(g.time, 2.f), "durdurulunca an kaydedilir, saat surer");
        g.emitting = true;
        advance(scene, 0.25f, 1);
        CHECK(g.stopTime < 0.f && nearly(g.time, 0.25f), "yeniden acilinca akis bastan");
        g.speedScale = 2.f;
        advance(scene, 0.25f, 1);
        CHECK(nearly(g.time, 0.75f), "hiz carpani saati hizlandirir");
        g.restart();
        CHECK(nearly(g.time, 0.f) && g.emitting, "bastan");
        g.speedMin = g.speedMax = 100.f;
        g.gravity = { 0.f, 0.f };
        g.sizeStart = g.sizeEnd = 4.f;
        CHECK(nearly(GPUParticles::reach(g), 204.f), "gorunurluk siniri: hiz * omur + boyut");
        g.damping = 2.f;
        CHECK(GPUParticles::reach(g) < 204.f, "sonum menzili kisaltir");

        g.shape = GPUParticlesComponent::Shape::Box;
        g.extents = { 300.f, 8.f };
        g.alignToVelocity = true;
        g.blend = BlendMode::Mix;
        g.amount = 12345;
        std::string text;
        SceneSerializer::serializeToString(scene, text);
        Scene copy("GPU2");
        SceneSerializer::deserializeFromString(copy, text);
        bool same = false;
        copy.getRegistry().view<GPUParticlesComponent>().each([&](const GPUParticlesComponent& c) {
            same = c.amount == 12345 && c.shape == GPUParticlesComponent::Shape::Box &&
                   nearly(c.extents.x, 300.f) && c.alignToVelocity && c.blend == BlendMode::Mix &&
                   nearly(c.damping, 2.f) && nearly(c.preprocess, 1.5f) && !c.runtime;
        });
        CHECK(same, "GPU parcaciklari kaydedilip yuklenir (calisma zamani tasinmaz)");
    }

    // ── Mantık düzeltmeleri (tarama) ────────────────────────────────────
    printf("\n[Tarama] Kamera sarsintisi, silme, olaylar, fizik, ayarlar\n");
    {
        // Sarsıntı kamerayı kaydırmaz: bitince kamera tam yerinde.
        Scene scene("Sarsinti");
        Entity cam = scene.createEntity("Kamera");
        cam.addComponent<CameraComponent>();
        cam.getComponent<TransformComponent>().position = { 100.f, 50.f, 0.f };
        scene.shakeCamera(30.f, 0.2f);
        scene.onUpdate(0.05f);
        const auto& c = cam.getComponent<CameraComponent>();
        const glm::vec3 during = cam.getComponent<TransformComponent>().position;
        CHECK(nearly(during.x, 100.f) && nearly(during.y, 50.f), "sarsinti sirasinda konum degismez");
        advance(scene, 0.05f, 10);
        CHECK(nearly(cam.getComponent<TransformComponent>().position.x, 100.f) &&
              c.shakeOffset == glm::vec2(0.f), "sarsinti bitince sapma sifir, kamera yerinde");
        glm::mat4 vp;
        CHECK(SceneRenderer::cameraViewProjection(scene, 800.f, 600.f, vp), "kamera matrisi hesaplanir");
    }
    {
        // destroy() kare sonunda siler; sonraki satırlar güvenli.
        ScriptRegistry::registerScript<SelfDestroyScript>("T_SelfDestroy", false);
        Scene scene("KendiniSil");
        Entity e = scene.createEntity("Gecici");
        ScriptRegistry::bindTo(scene.getRegistry(), e.getHandle(), "T_SelfDestroy");
        scene.onUpdate(0.016f);
        CHECK(!e.isValid(), "destroy kare sonunda nesneyi siler");
    }
    {
        // Döngü ortasında başka script'li nesneyi hemen silmek güvenli.
        ScriptRegistry::registerScript<KillerScript>("T_Killer", false);
        ScriptRegistry::registerScript<VictimScript>("T_Victim", false);
        Scene scene("Katil");
        std::vector<Entity> victims;
        for (int i = 0; i < 20; ++i) {
            Entity v = scene.createEntity("Kurban");
            ScriptRegistry::bindTo(scene.getRegistry(), v.getHandle(), "T_Victim");
            victims.push_back(v);
        }
        Entity k = scene.createEntity("Katil");
        ScriptRegistry::bindTo(scene.getRegistry(), k.getHandle(), "T_Killer");
        for (int i = 0; i < 5; ++i) {
            Entity v = scene.createEntity("Kurban");
            ScriptRegistry::bindTo(scene.getRegistry(), v.getHandle(), "T_Victim");
        }
        advance(scene, 0.016f, 3);
        CHECK(scene.findAllByTag("Kurban").empty() && k.isValid(),
              "guncelleme dongusunde baska nesneyi silmek guvenli");
    }
    {
        // Script silinince dinleyicisi kalkar.
        ScriptRegistry::registerScript<ListenerScript>("T_Listener", false);
        Scene scene("Dinleyici");
        Entity e = scene.createEntity("Dinleyen");
        ScriptRegistry::bindTo(scene.getRegistry(), e.getHandle(), "T_Listener");
        scene.onUpdate(0.016f);
        g_eventCalls = 0;
        scene.events().emit(TestEvent{ 2 });
        CHECK(g_eventCalls == 1, "script olay dinler");
        scene.destroyEntity(e);
        scene.events().emit(TestEvent{ 2 });
        CHECK(g_eventCalls == 1 && scene.events().listenerCount<TestEvent>() == 0,
              "script silinince dinleyici kalkar");
    }
    {
        // Yayın sırasında sökülen dinleyici çağrılmaz.
        Signal<int> sig;
        int bCalls = 0;
        SignalConnection b = 0;
        sig.connect([&](int) { sig.disconnect(b); });
        b = sig.connect([&](int) { ++bCalls; });
        sig.emit(1);
        CHECK(bCalls == 0, "yayin sirasinda sokulen dinleyici cagrilmaz");
    }
    {
        // Gecikmesi biten tween diğer tween'lerin süresini değiştirmez.
        Scene scene("TweenDt");
        Entity a = scene.createEntity("A");
        Entity b = scene.createEntity("B");
        a.addComponent<SpriteComponent>();
        b.addComponent<SpriteComponent>();
        scene.tween(a.getHandle()).ease(Tween::Ease::Linear).delay(0.095f).moveBy({ 100.f, 0.f }, 1.f);
        scene.tween(b.getHandle()).ease(Tween::Ease::Linear).moveBy({ 100.f, 0.f }, 1.f);
        scene.onUpdate(0.1f);
        CHECK(nearly(b.getComponent<TransformComponent>().position.x, 10.f, 0.05f),
              "gecikmesi biten tween digerlerinin suresini bozmaz");
    }
    {
        // Oyun sırasında eklenen Fizik Gövdesi kurulur ve düşer.
        Scene scene("SonradanGovde");
        scene.enablePhysics({ 0.f, -800.f });
        Entity e = scene.createEntity("Kutu");
        e.addComponent<RigidBodyComponent>().type = RigidBodyComponent::BodyType::Dynamic;
        e.addComponent<BoxColliderComponent>().size = { 16.f, 16.f };
        advance(scene, 1.f / 60.f, 30);
        CHECK(Physics::isValid(e.getComponent<RigidBodyComponent>()) &&
              e.getComponent<TransformComponent>().position.y < -10.f,
              "oyun sirasinda eklenen fizik govdesi kurulur ve duser");
    }
    {
        // Çarpışma olayı script'e gelir.
        ScriptRegistry::registerScript<CollisionScript>("T_Collision", false);
        Scene scene("Carpisma");
        scene.enablePhysics({ 0.f, -800.f });
        Entity ground = scene.createEntity("Zemin");
        ground.getComponent<TransformComponent>().position = { 0.f, -40.f, 0.f };
        ground.addComponent<RigidBodyComponent>().type = RigidBodyComponent::BodyType::Static;
        ground.addComponent<BoxColliderComponent>().size = { 400.f, 20.f };
        Entity box = scene.createEntity("Kutu");
        box.addComponent<RigidBodyComponent>().type = RigidBodyComponent::BodyType::Dynamic;
        box.addComponent<BoxColliderComponent>().size = { 16.f, 16.f };
        ScriptRegistry::bindTo(scene.getRegistry(), box.getHandle(), "T_Collision");
        g_collisions = 0;
        advance(scene, 1.f / 60.f, 60);
        CHECK(g_collisions >= 1 && g_collidedWith == "Zemin", "onCollision carpilan nesneyi verir");
    }
    {
        // Script ayarları: bildirilir, nesneye özel değer onCreate'ten önce konur.
        ScriptRegistry::registerScript<TunedScript>("T_Tuned", false);
        const auto& info = ScriptRegistry::describe("T_Tuned");
        CHECK(info.size() == 6 && info[0].name == "hiz" && nearly(info[0].value.number.x, 10.f) &&
              nearly(info[0].max, 100.f) && info[0].tip == "Hız",
              "script ayarlari varsayilanlariyla bildirilir");
        Scene scene("Ayarlar");
        Entity e = scene.createEntity("Ayarli");
        ScriptRegistry::bindTo(scene.getRegistry(), e.getHandle(), "T_Tuned");
        auto& ns = e.getComponent<NativeScriptComponent>();
        ScriptValue v; v.kind = ScriptValue::Kind::Number; v.number.x = 250.f;   // sınır 100
        ns.propertyValues["hiz"] = v;
        ScriptValue c; c.kind = ScriptValue::Kind::Number; c.number.x = 5.f;
        ns.propertyValues["can"] = c;
        ScriptValue wrong; wrong.kind = ScriptValue::Kind::String; wrong.text = "x";
        ns.propertyValues["ucar"] = wrong;                                       // tür uyuşmaz
        scene.onUpdate(0.016f);
        auto* t = static_cast<TunedScript*>(e.getComponent<NativeScriptComponent>().instance);
        CHECK(t && nearly(t->seenInCreate, 100.f) && t->can == 5 && !t->ucar,
              "ayarlar onCreate'ten once uygulanir (sinir ve tur korunur)");
        const auto live = ScriptRegistry::readProperties(e.getComponent<NativeScriptComponent>());
        CHECK(live.size() == 6 && nearly(live[1].value.number.x, 5.f), "calisan scriptin degerleri okunur");

        std::string text;
        SceneSerializer::serializeToString(scene, text);
        Scene copy("Ayarlar2");
        SceneSerializer::deserializeFromString(copy, text);
        bool kept = false;
        copy.getRegistry().view<NativeScriptComponent>().each([&](const NativeScriptComponent& n) {
            const auto it = n.propertyValues.find("can");
            kept = n.propertyValues.size() == 3 && it != n.propertyValues.end() &&
                   nearly(it->second.number.x, 5.f);
        });
        CHECK(kept, "script ayarlari sahne dosyasina yazilir ve okunur");
    }
    {
        // Script hız birimi: piksel kipinde px/sn, Box2D'ye m/sn gider.
        Scene scene("Birim");
        scene.enablePhysics({ 0.f, 0.f });
        Entity e = scene.createEntity("Govde");
        e.addComponent<RigidBodyComponent>().type = RigidBodyComponent::BodyType::Dynamic;
        e.addComponent<BoxColliderComponent>().size = { 16.f, 16.f };
        struct Probe : Script {} probe;
        probe.scene = &scene;
        probe.registry = &scene.getRegistry();
        probe.entity = e.getHandle();
        PhysicsWorld::setScriptPixelUnits(true);
        probe.setVelocity({ 192.f, 0.f });
        const glm::vec2 meters = Physics::getLinearVelocity(e.getComponent<RigidBodyComponent>());
        CHECK(nearly(meters.x, 6.f) && nearly(probe.velocity().x, 192.f),
              "piksel kipi: setVelocity px/sn, Box2D'ye m/sn gider");
        PhysicsWorld::setScriptPixelUnits(false);
        probe.setVelocity({ 6.f, 0.f });
        CHECK(nearly(Physics::getLinearVelocity(e.getComponent<RigidBodyComponent>()).x, 6.f) &&
              nearly(probe.velocity().x, 6.f), "metre kipi (eski projeler) davranisi korur");
        PhysicsWorld::setScriptPixelUnits(true);

        // Ajan dinamik gövdeyi px/sn hızıyla sürer (32 kat hızlı değil).
        Scene nav("AjanHiz");
        nav.enablePhysics({ 0.f, 0.f });
        Entity a = nav.createEntity("Ajan");
        a.addComponent<RigidBodyComponent>().type = RigidBodyComponent::BodyType::Dynamic;
        a.addComponent<CircleColliderComponent>().radius = 6.f;
        auto& agent = a.addComponent<NavigationAgentComponent>();
        agent.speed = 64.f;
        agent.navigateTo({ 400.f, 0.f });
        advance(nav, 1.f / 60.f, 30);
        const float speed = glm::length(Physics::getLinearVelocity(a.getComponent<RigidBodyComponent>()));
        CHECK(nearly(speed, 2.f, 0.05f), "yol bulma ajani hizini px/sn olarak uygular");
    }
    {
        // Fare dünya konumu: pencere ortası kamera konumudur.
        Scene scene("Fare");
        Entity cam = scene.createEntity("Kamera");
        cam.addComponent<CameraComponent>().zoom = 2.f;
        cam.getComponent<TransformComponent>().position = { 100.f, 50.f, 0.f };
        Input::setWindowSize({ 800.f, 600.f });
        SDL_Event motion{};
        motion.type = SDL_MOUSEMOTION;
        motion.motion.x = 800; motion.motion.y = 0;   // sağ üst köşe
        Input::processEvent(motion);
        struct Probe : Script {} probe;
        probe.scene = &scene;
        probe.registry = &scene.getRegistry();
        const glm::vec2 w = probe.mouseWorldPosition();
        CHECK(nearly(w.x, 300.f, 0.5f) && nearly(w.y, 200.f, 0.5f),
              "mouseWorldPosition kamera konumu ve yakinligini hesaba katar");

        // Görüş: x -100..300, y -100..200 (kamera 100,50; yakınlık 2; 800×600).
        const glm::vec2 center = probe.worldToScreen({ 100.f, 50.f });
        const glm::vec2 corner = probe.worldToScreen({ 300.f, 200.f });
        CHECK(nearly(center.x, 0.5f, 1e-3f) && nearly(center.y, 0.5f, 1e-3f) &&
              nearly(corner.x, 1.f, 1e-3f) && nearly(corner.y, 1.f, 1e-3f),
              "worldToScreen: kameranin merkezi 0.5, gorusun kosesi 1 (sol alt koken)");
        auto at = [&](const char* name, glm::vec2 p) {
            Entity e = scene.createEntity(name);
            e.getComponent<TransformComponent>().position = { p.x, p.y, 0.f };
            return e;
        };
        Entity inside = at("Icerde", { 250.f, 150.f });
        Entity outside = at("Disarida", { 500.f, 50.f });
        Entity edge = at("Kenarda", { 320.f, 50.f });
        edge.addComponent<SpriteComponent>().size = { 60.f, 60.f };
        CHECK(probe.isOnScreen(inside) && !probe.isOnScreen(outside) && probe.isOnScreen(outside, 250.f) &&
                  probe.isOnScreen(edge),
              "isOnScreen: gorus alani, pay ve sprite boyutu (merkezi disarida kalan kenar sprite'i gorunur)");
    }
    {
        // Arka plan işi: iş başka iş parçacığında, sonuç ana iş parçacığında (pump).
        const std::thread::id mainThread = std::this_thread::get_id();
        struct Probe : Script {};
        Probe probe;
        std::atomic<bool> workOnOtherThread{ false };
        int result = 0;
        bool doneOnMain = false;
        probe.runInBackground(
            [&workOnOtherThread, mainThread] {
                workOnOtherThread = std::this_thread::get_id() != mainThread;
                return 6 * 7;
            },
            [&](int v) {
                result = v;
                doneOnMain = std::this_thread::get_id() == mainThread;
            });
        const bool idle = BackgroundTasks::waitIdle(5.0);
        CHECK(idle && result == 0 && workOnOtherThread, "runInBackground: is ayri is parcaciginda, sonuc pump'tan once gelmez");
        BackgroundTasks::pump();
        CHECK(result == 42 && doneOnMain && BackgroundTasks::pending() == 0,
              "runInBackground: sonuc bir sonraki pump'ta ana is parcaciginda");

        bool lateCalled = false;
        {
            auto gone = std::make_unique<Probe>();
            gone->runInBackground([] { return 1; }, [&](int) { lateCalled = true; });
        }   // script silindi
        bool thrownDone = false;
        BackgroundTasks::run([] { throw std::runtime_error("deneme"); }, [&] { thrownDone = true; });
        BackgroundTasks::waitIdle(5.0);
        BackgroundTasks::pump();
        CHECK(!lateCalled && !thrownDone, "silinen script'in ve istisna atan isin geri cagrisi calismaz");
        int voidDone = 0;
        probe.runInBackground([] {}, [&] { ++voidDone; });
        BackgroundTasks::waitIdle(5.0);
        BackgroundTasks::shutdown();   // kapanış: bekleyen geri çağrılar atılır, havuz sonra yeniden kurulur
        BackgroundTasks::pump();
        probe.runInBackground([] {}, [&] { voidDone += 10; });
        BackgroundTasks::waitIdle(5.0);
        BackgroundTasks::pump();
        CHECK(voidDone == 10, "shutdown bekleyen geri cagrilari atar, havuz yeniden kurulur");
    }

    {
        // Çok ajan aynı karede yol ister (≥ 4: yollar iş havuzunda paralel aranır):
        // hepsi duvarın etrafından kendi hedefine varır.
        Scene scene("Suru");
        Entity wall = scene.createEntity("Duvar");
        wall.addComponent<RigidBodyComponent>().type = RigidBodyComponent::BodyType::Static;
        wall.addComponent<BoxColliderComponent>().size = { 40.f, 260.f };
        std::vector<Entity> agents;
        for (int i = 0; i < 8; ++i) {
            Entity a = scene.createEntity("Ajan" + std::to_string(i));
            a.getComponent<TransformComponent>().position = { -160.f, -105.f + 30.f * static_cast<float>(i), 0.f };
            auto& rb = a.addComponent<RigidBodyComponent>();
            rb.type = RigidBodyComponent::BodyType::Kinematic;
            rb.fixedRotation = true;
            a.addComponent<CircleColliderComponent>().radius = 6.f;
            a.addComponent<CharacterBodyComponent>().gravityScale = 0.f;
            auto& agent = a.addComponent<NavigationAgentComponent>();
            agent.speed = 400.f;
            agent.avoidance = false;
            agent.navigateTo({ 160.f, -105.f + 30.f * static_cast<float>(7 - i) });
            agents.push_back(a);
        }
        scene.enablePhysics({ 0.f, 0.f });
        for (int f = 0; f < 300; ++f) scene.onUpdate(1.f / 60.f);
        int arrived = 0;
        for (int i = 0; i < 8; ++i) {
            const auto& p = agents[static_cast<size_t>(i)].getComponent<TransformComponent>().position;
            if (glm::distance(glm::vec2(p.x, p.y), glm::vec2(160.f, -105.f + 30.f * static_cast<float>(7 - i))) < 10.f)
                ++arrived;
        }
        CHECK(arrived == 8, "8 ajan ayni karede yol ister (paralel arama), hepsi hedefine varir");
    }

    printf("\n[A1] Fizik <-> Transform esitlemesi\n");
    {
        auto bodyPos = [](Entity e) {
            const auto& rb = e.getComponent<RigidBodyComponent>();
            return PhysicsWorld::toPixelsVec(b2Body_GetPosition(Physics::getBodyId(rb)));
        };
        auto staticBox = [](Scene& s, const char* name, glm::vec2 at, glm::vec2 size) {
            Entity e = s.createEntity(name);
            e.getComponent<TransformComponent>().position = { at.x, at.y, 0.f };
            e.addComponent<RigidBodyComponent>().type = RigidBodyComponent::BodyType::Static;
            e.addComponent<BoxColliderComponent>().size = size;
            return e;
        };
        {   // Tween'lenen kök kinematik platform çarpıştırıcısını taşır ve üstündekini götürür.
            Scene scene("Platform");
            Entity platform = scene.createEntity("Platform");
            auto& rb = platform.addComponent<RigidBodyComponent>();
            rb.type = RigidBodyComponent::BodyType::Kinematic;
            platform.addComponent<BoxColliderComponent>().size = { 200.f, 20.f };   // üstü y = 10
            Entity hero = scene.createEntity("Oyuncu");
            hero.getComponent<TransformComponent>().position = { 0.f, 32.f, 0.f };
            auto& hrb = hero.addComponent<RigidBodyComponent>();
            hrb.type = RigidBodyComponent::BodyType::Kinematic;
            hrb.fixedRotation = true;
            auto& cap = hero.addComponent<CapsuleColliderComponent>();
            cap.radius = 10.f;
            cap.height = 40.f;
            hero.addComponent<CharacterBodyComponent>();
            scene.enablePhysics({ 0.f, -800.f });
            auto frame = [&](float dt) {
                scene.onUpdate(dt);
                Physics::moveAndSlide(scene, hero.getHandle(), dt);
            };
            for (int i = 0; i < 30; ++i) frame(1.f / 60.f);   // oturur
            CHECK(hero.getComponent<CharacterBodyComponent>().onFloor, "karakter platforma oturur");
            const float heroStartX = hero.getComponent<TransformComponent>().position.x;
            scene.tween(platform.getHandle()).moveBy({ 120.f, 0.f }, 1.f);
            for (int i = 0; i < 144 + 30; ++i) frame(1.f / 144.f);   // 144 Hz, ~1.2 sn
            CHECK(nearly(bodyPos(platform).x, 120.f, 0.5f),
                  "tween'lenen kok kinematik govde carpistiricisiyla birlikte gider");
            const float carried = hero.getComponent<TransformComponent>().position.x - heroStartX;
            CHECK(nearly(carried, 120.f, 6.f), "kinematik platform ustundeki karakteri tasir");
            const b2BodyId pb = Physics::getBodyId(platform.getComponent<RigidBodyComponent>());
            CHECK(b2Length(b2Body_GetLinearVelocity(pb)) < 1e-4f, "tween bitince platform durur");
        }
        {   // Script'in setPosition'ı kök statik gövdeyi ışınlar.
            Scene scene("Isinla");
            Entity wall = staticBox(scene, "Duvar", { 0.f, 0.f }, { 20.f, 20.f });
            scene.enablePhysics({ 0.f, 0.f });
            scene.onUpdate(1.f / 60.f);
            wall.getComponent<TransformComponent>().position.x = 500.f;
            scene.onUpdate(1.f / 60.f);
            CHECK(nearly(bodyPos(wall).x, 500.f, 0.01f), "Transform'a yazilan konum statik govdeyi tasir");
            // Box2D'den ışınlanan dinamik gövdede Transform gövdeye uyar.
            Entity crate = scene.createEntity("Kasa");
            crate.addComponent<RigidBodyComponent>().gravityScale = 0.f;
            crate.addComponent<BoxColliderComponent>().size = { 10.f, 10.f };
            scene.onUpdate(1.f / 60.f);
            Physics::teleport(crate.getComponent<RigidBodyComponent>(), { -300.f, 40.f });
            scene.onUpdate(1.f / 60.f);
            const auto& ct = crate.getComponent<TransformComponent>().position;
            CHECK(nearly(ct.x, -300.f, 0.01f) && nearly(ct.y, 40.f, 0.01f),
                  "Physics::teleport sonrasi Transform govdeye uyar");
        }
        {   // Aynalanmış nesnede kutu ofseti aynalanır (kökte ve X aynalı ebeveynde).
            Scene scene("Ayna");
            Entity a = staticBox(scene, "A", { 0.f, 0.f }, { 10.f, 10.f });
            a.getComponent<TransformComponent>().scale.x = -1.f;
            a.getComponent<BoxColliderComponent>().offset = { 20.f, 0.f };
            Entity parent = scene.createEntity("Ebeveyn");
            parent.getComponent<TransformComponent>().position = { 100.f, 0.f, 0.f };
            parent.getComponent<TransformComponent>().scale.x = -1.f;
            Entity child = scene.createChild(parent.getHandle(), "Cocuk");
            child.addComponent<RigidBodyComponent>().type = RigidBodyComponent::BodyType::Static;
            auto& cb = child.addComponent<BoxColliderComponent>();
            cb.size = { 4.f, 4.f };
            cb.offset = { 10.f, 5.f };
            scene.enablePhysics({ 0.f, 0.f });
            auto shapeCenter = [](Entity e) {
                const auto& col = e.getComponent<BoxColliderComponent>();
                const b2ShapeId shape = *static_cast<b2ShapeId*>(col.runtimeFixture);
                const b2Vec2 c = b2Body_GetWorldPoint(b2Shape_GetBody(shape), b2Shape_GetPolygon(shape).centroid);
                return PhysicsWorld::toPixelsVec(c);
            };
            const glm::vec2 ca = shapeCenter(a), cc = shapeCenter(child);
            CHECK(nearly(ca.x, -20.f, 0.01f) && nearly(ca.y, 0.f, 0.01f), "aynali kokte kutu ofseti aynalanir");
            CHECK(nearly(cc.x, 90.f, 0.01f) && nearly(cc.y, 5.f, 0.01f), "X aynali ebeveynde ofset dogru yerde");
        }
        {   // Sürekli kuvvet kare hızından bağımsızdır.
            auto run = [](float hz) {
                Scene scene("Kuvvet");
                Entity e = scene.createEntity("Roket");
                auto& rb = e.addComponent<RigidBodyComponent>();
                rb.gravityScale = 0.f;
                e.addComponent<BoxColliderComponent>().size = { 32.f, 32.f };
                scene.enablePhysics({ 0.f, 0.f });
                const int frames = static_cast<int>(hz);
                for (int i = 0; i < frames; ++i) {
                    scene.onUpdate(1.f / hz);
                    Physics::applyForce(e.getComponent<RigidBodyComponent>(), { 1.f, 0.f });
                }
                return Physics::getLinearVelocity(e.getComponent<RigidBodyComponent>()).x;
            };
            const float v30 = run(30.f), v60 = run(60.f), v144 = run(144.f);
            CHECK(v60 > 0.f && std::abs(v30 - v60) / v60 < 0.06f && std::abs(v144 - v60) / v60 < 0.06f,
                  "applyForce etkisi 30/60/144 Hz'de ayni");
        }
        {   // Oyun sırasında değişen çarpıştırıcı ve gövde alanları uygulanır.
            Scene scene("Alanlar");
            Entity ground = staticBox(scene, "Zemin", { 0.f, -20.f }, { 400.f, 40.f });
            Entity ball = scene.createEntity("Top");
            ball.getComponent<TransformComponent>().position = { 0.f, 40.f, 0.f };
            ball.addComponent<RigidBodyComponent>();
            ball.addComponent<CircleColliderComponent>().radius = 8.f;
            scene.enablePhysics({ 0.f, -800.f });
            advance(scene, 1.f / 60.f, 90);
            const float rest = ball.getComponent<TransformComponent>().position.y;
            CHECK(nearly(rest, 8.f, 1.f), "top zemine oturur");
            ground.getComponent<BoxColliderComponent>().isSensor = true;
            advance(scene, 1.f / 60.f, 30);
            CHECK(ball.getComponent<TransformComponent>().position.y < -20.f,
                  "oyun sirasinda sensore cevrilen zeminden top duser");
            auto& rb = ball.getComponent<RigidBodyComponent>();
            {   // Havada düşen gövdenin yerçekimi ölçeği sıfırlanınca durur.
                Scene air("Hava");
                Entity rock = air.createEntity("Kaya");
                rock.addComponent<RigidBodyComponent>();
                rock.addComponent<CircleColliderComponent>().radius = 4.f;
                air.enablePhysics({ 0.f, -800.f });
                advance(air, 1.f / 60.f, 10);
                auto& rrb = rock.getComponent<RigidBodyComponent>();
                rrb.gravityScale = 0.f;
                Physics::setLinearVelocity(rrb, { 0.f, 0.f });
                air.onUpdate(1.f / 60.f);
                const float y0 = rock.getComponent<TransformComponent>().position.y;
                advance(air, 1.f / 60.f, 30);
                CHECK(y0 < -1.f && nearly(rock.getComponent<TransformComponent>().position.y, y0, 0.01f),
                      "oyun sirasinda sifirlanan yercekimi olcegi uygulanir");
            }
            // Canlı gövdeye eklenen çarpıştırıcı gövdeyi baştan kurmaz.
            const b2BodyId before = Physics::getBodyId(rb);
            Physics::setLinearVelocity(rb, { 3.f, 0.f });
            ball.addComponent<BoxColliderComponent>().size = { 4.f, 4.f };
            scene.onUpdate(1.f / 60.f);
            const b2BodyId after = Physics::getBodyId(ball.getComponent<RigidBodyComponent>());
            CHECK(B2_ID_EQUALS(before, after) && b2Body_IsValid(after) &&
                  nearly(Physics::getLinearVelocity(ball.getComponent<RigidBodyComponent>()).x, 3.f, 0.01f) &&
                  ball.getComponent<BoxColliderComponent>().runtimeFixture != nullptr,
                  "canli govdeye eklenen carpistirici govdeyi yeniden kurmaz");
            // NaN konum Box2D'ye gitmez.
            ball.getComponent<TransformComponent>().position.x = std::nanf("");
            scene.onUpdate(1.f / 60.f);
            const b2Vec2 p = b2Body_GetPosition(after);
            CHECK(std::isfinite(p.x) && std::isfinite(p.y), "NaN konum fizik govdesine yazilmaz");
        }
        {   // Örtüşme sorgusu şeklin gerçek geometrisine bakar (AABB köşesi değil).
            Scene scene("Ortusme");
            Entity diamond = staticBox(scene, "Elmas", { 0.f, 0.f }, { 100.f, 100.f });
            diamond.getComponent<TransformComponent>().rotation.z = 45.f;
            scene.enablePhysics({ 0.f, 0.f });
            CHECK(Physics::overlapCircle(scene, { 45.f, 45.f }, 5.f).empty(),
                  "donmus kutunun AABB kosesindeki daire ortusme sayilmaz");
            CHECK(Physics::overlapCircle(scene, { 0.f, 60.f }, 5.f).size() == 1,
                  "donmus kutunun icindeki daire ortusur");
            CHECK(Physics::overlapBox(scene, { 60.f, 60.f }, { 8.f, 8.f }).empty() &&
                  Physics::overlapBox(scene, { 30.f, 0.f }, { 8.f, 8.f }).size() == 1,
                  "kutu sorgusu da kesin geometriye bakar");
        }
        {   // Eklemler: oyun sırasında eklenen kurulur; silinen hedefin adaşına bağlanmaz.
            Scene scene("Eklem");
            Entity anchor = staticBox(scene, "Kanca", { 0.f, 100.f }, { 10.f, 10.f });
            Entity bob = scene.createEntity("Sarkac");
            bob.getComponent<TransformComponent>().position = { 50.f, 100.f, 0.f };
            bob.addComponent<RigidBodyComponent>();
            bob.addComponent<CircleColliderComponent>().radius = 5.f;
            scene.enablePhysics({ 0.f, -800.f });
            scene.onUpdate(1.f / 60.f);
            bob.addComponent<JointComponent>().connectedTo = "Kanca";
            scene.onUpdate(1.f / 60.f);
            CHECK(bob.getComponent<JointComponent>().runtimeJoint != nullptr,
                  "oyun sirasinda eklenen eklem kurulur");
            scene.destroyEntity(anchor);
            scene.onUpdate(1.f / 60.f);
            staticBox(scene, "Kanca", { 300.f, 100.f }, { 10.f, 10.f });
            scene.onUpdate(1.f / 60.f);
            scene.onUpdate(1.f / 60.f);
            CHECK(bob.getComponent<JointComponent>().runtimeJoint == nullptr,
                  "silinen hedefin adasina eklem sessizce baglanmaz");
        }
        {   // Hareket eden ebeveynin dinamik çocuğu yerinde kalır; kinematik çocuğu izler.
            Scene scene("Agac");
            Entity ship = scene.createEntity("Gemi");
            Entity crate = scene.createChild(ship.getHandle(), "Kasa");
            auto& crb = crate.addComponent<RigidBodyComponent>();
            crb.gravityScale = 0.f;
            crate.addComponent<BoxColliderComponent>().size = { 10.f, 10.f };
            Entity turret = scene.createChild(ship.getHandle(), "Taret");
            turret.getComponent<TransformComponent>().position = { 0.f, 50.f, 0.f };
            turret.addComponent<RigidBodyComponent>().type = RigidBodyComponent::BodyType::Kinematic;
            turret.addComponent<BoxColliderComponent>().size = { 10.f, 10.f };
            scene.enablePhysics({ 0.f, 0.f });
            scene.onUpdate(1.f / 60.f);
            ship.getComponent<TransformComponent>().position.x = 100.f;
            scene.onUpdate(1.f / 60.f);
            const glm::vec2 crateWorld = Hierarchy::world(scene.getRegistry(), crate.getHandle()).position;
            CHECK(nearly(bodyPos(crate).x, 0.f, 0.01f) && nearly(crateWorld.x, 0.f, 0.01f),
                  "ebeveyni hareket eden dinamik cocuk yerinde kalir, cizimi govdeyle ayni");
            CHECK(nearly(bodyPos(turret).x, 100.f, 0.01f) &&
                  b2Body_GetLinearVelocity(Physics::getBodyId(turret.getComponent<RigidBodyComponent>())).x > 0.f,
                  "kinematik cocuk ebeveynini hizla izler");
        }
    }

    printf("\n[A4] Yol bulma\n");
    {
        auto pos2 = [](Entity e) {
            const auto& p = e.getComponent<TransformComponent>().position;
            return glm::vec2(p.x, p.y);
        };
        {   // Dinamik gövdeli ajan varınca durur, hedefi geçip kaymaz.
            Scene scene("Varis");
            scene.enablePhysics({ 0.f, 0.f });
            Entity a = scene.createEntity("Ajan");
            a.addComponent<RigidBodyComponent>().type = RigidBodyComponent::BodyType::Dynamic;
            a.addComponent<CircleColliderComponent>().radius = 6.f;
            auto& agent = a.addComponent<NavigationAgentComponent>();
            agent.speed = 200.f;
            agent.navigateTo({ 100.f, 0.f });
            advance(scene, 1.f / 60.f, 90);
            const glm::vec2 arrived = pos2(a);
            advance(scene, 1.f / 60.f, 60);
            CHECK(agent.finished && glm::distance(arrived, { 100.f, 0.f }) < 8.f &&
                  glm::distance(pos2(a), arrived) < 1.f,
                  "dinamik govdeli ajan varinca durur");

            // Izgaranın dışındaki hedef: ızgara genişler, ajan oraya varır.
            agent.navigateTo({ 600.f, 0.f });
            advance(scene, 1.f / 60.f, 240);
            CHECK(agent.finished && glm::distance(pos2(a), { 600.f, 0.f }) < 8.f,
                  "izgaranin disindaki hedefe gidilir (izgara genisler)");
        }
        {   // Yerçekimi altındaki dinamik ajan yalnız yatay hızı yazar: düşer.
            Scene scene("PlatformAjan");
            scene.enablePhysics({ 0.f, -800.f });
            Entity ground = scene.createEntity("Zemin");
            ground.getComponent<TransformComponent>().position = { 100.f, -20.f, 0.f };
            ground.addComponent<RigidBodyComponent>().type = RigidBodyComponent::BodyType::Static;
            ground.addComponent<BoxColliderComponent>().size = { 600.f, 20.f };
            Entity a = scene.createEntity("Ajan");
            a.getComponent<TransformComponent>().position = { 0.f, 120.f, 0.f };
            auto& arb = a.addComponent<RigidBodyComponent>();
            arb.type = RigidBodyComponent::BodyType::Dynamic;
            arb.fixedRotation = true;
            a.addComponent<CircleColliderComponent>().radius = 8.f;
            auto& agent = a.addComponent<NavigationAgentComponent>();
            agent.speed = 100.f;
            agent.navigateTo({ 200.f, 120.f });
            advance(scene, 1.f / 60.f, 60);
            CHECK(pos2(a).y < 40.f && pos2(a).x > 30.f,
                  "yercekimli dinamik ajan dikey hizi fizige birakir (duser, yurur)");
        }
        {   // İlk karede (fizik adımından önce) istenen ızgara statik engelleri görür.
            Scene scene("IlkKare");
            Entity wall = scene.createEntity("Duvar");
            wall.addComponent<RigidBodyComponent>().type = RigidBodyComponent::BodyType::Static;
            wall.addComponent<BoxColliderComponent>().size = { 40.f, 200.f };
            Entity far = scene.createEntity("Uzak");
            far.getComponent<TransformComponent>().position = { 200.f, 0.f, 0.f };
            scene.enablePhysics({ 0.f, 0.f });
            const Navigation::Grid& nav = scene.navigation();
            CHECK(!nav.walkable(nav.cellAt({ 0.f, 0.f })), "ilk karede kurulan izgara duvari gorur");

            // Duvar silinince ızgara kendiliğinden yenilenir.
            wall.removeComponent<BoxColliderComponent>();
            advance(scene, 1.f / 60.f, 20);
            const Navigation::Grid& open = scene.navigation();
            CHECK(open.walkable(open.cellAt({ 0.f, 0.f })), "statik engel silinince izgara yenilenir");

            // Oyun sırasında eklenen statik engel de ızgaraya girer.
            Entity rock = scene.createEntity("Kaya");
            rock.getComponent<TransformComponent>().position = { 100.f, 0.f, 0.f };
            rock.addComponent<RigidBodyComponent>().type = RigidBodyComponent::BodyType::Static;
            rock.addComponent<BoxColliderComponent>().size = { 40.f, 40.f };
            advance(scene, 1.f / 60.f, 20);
            const Navigation::Grid& blocked = scene.navigation();
            CHECK(!blocked.walkable(blocked.cellAt({ 100.f, 0.f })), "sonradan eklenen statik engel izgaraya girer");

            // Taşınan statik engel: eski yeri açılır, yeni yeri kapanır.
            rock.getComponent<TransformComponent>().position.y = 150.f;
            advance(scene, 1.f / 60.f, 20);
            const Navigation::Grid& moved = scene.navigation();
            CHECK(moved.walkable(moved.cellAt({ 100.f, 0.f })) && !moved.walkable(moved.cellAt({ 100.f, 150.f })),
                  "tasinan statik engel izgarada da tasinir");
        }
        {   // Kamera sınırları ızgaraya girer (o an orada nesne olmasa da).
            Scene scene("Sinir");
            Entity cam = scene.createEntity("Kamera");
            auto& c = cam.addComponent<CameraComponent>();
            c.useLimits = true;
            c.limits = { -800.f, -400.f, 800.f, 400.f };
            const Navigation::Grid& nav = scene.navigation();
            CHECK(nav.inside(nav.cellAt({ 750.f, 350.f })) && nav.inside(nav.cellAt({ -750.f, -350.f })),
                  "izgara kamera sinirlarini kapsar");
        }
    }

    {
        // A9.3: kapsüllü karakterin temas kutusu sprite değil kapsül kadar.
        ScriptRegistry::registerScript<OverlapProbeScript>("T_OverlapProbe", false);
        Scene scene("Ortusme");
        Entity hero = scene.createEntity("Kahraman");
        hero.addComponent<SpriteComponent>().size = { 96.f, 96.f };
        auto& cap = hero.addComponent<CapsuleColliderComponent>();
        cap.radius = 8.f; cap.height = 36.f;
        Entity target = scene.createEntity("Hedef");
        target.getComponent<TransformComponent>().position = { 30.f, 0.f, 0.f };
        target.addComponent<BoxColliderComponent>().size = { 10.f, 10.f };
        ScriptRegistry::bindTo(scene.getRegistry(), hero.getHandle(), "T_OverlapProbe");
        scene.onUpdate(0.016f);
        const bool farAway = OverlapProbeScript::hit;
        target.getComponent<TransformComponent>().position = { 12.f, 0.f, 0.f };
        scene.onUpdate(0.016f);
        CHECK(!farAway && OverlapProbeScript::hit, "overlaps kapsulun sinir kutusunu kullanir (sprite degil)");
    }
    {
        ScriptRegistry::registerScript<QuitterScript>("T_Quitter", false);
        Scene scene("Cikis");
        Entity e = scene.createEntity("Menu");
        SceneManager::consumeQuitRequest();
        ScriptRegistry::bindTo(scene.getRegistry(), e.getHandle(), "T_Quitter");
        scene.onUpdate(0.016f);
        const bool first = SceneManager::consumeQuitRequest();
        CHECK(first && !SceneManager::consumeQuitRequest(),
              "quitGame cikis istegi birakir, istek bir kez tuketilir");
    }

    return TestHarness::finish("Oyun katmani");
}
