#include <Engine.h>
#include <chrono>
#include <thread>
// v5.0 yönlendiricileri: eski yolları include eden kullanıcı script'leri derlenmeli.
#include "ECS/Script.h"
#include "ECS/Components.h"
#include "Core/Input.h"
#include "Scene/SceneManager.h"

// ══════════════════════════════════════════════════════════════════════════════
//  KitchenSink — script SDK'sının geniş kesiti (Faz B0 güvenlik ağı)
//
//  tests/test_scripts.cpp bu dosyayı ÜRETİLEN SDK'ya karşı bir kullanıcı
//  projesindeymiş gibi derler, modülü oyun gibi yükler (bütün semboller
//  açılışta çözülmeli) ve bir sahnede çalıştırır. Başlıklar taşınınca (B5),
//  statikler bağlama toplanınca (B9) ya da bir API değişince burada kırılır.
//  Script'in yaptığı her adım tamamlanınca GameData'ya "kitchen_sink" = 1 yazar.
//
//  Yeni bir genel API eklendiğinde buraya da bir çağrısı eklenir.
// ══════════════════════════════════════════════════════════════════════════════
struct KitchenSinkEvent { int value = 0; };

struct KitchenSink : Script {
    float speed = 120.f;
    int   lives = 3;
    bool  flying = false;
    int   frames = 0;
    int   timerFired = 0;
    int   eventValue = 0;
    int   collisions = 0;

    void properties(ScriptProperties& p) override {
        p.add("speed", speed, 0.f, 600.f, "hız");
        p.add("lives", lives, 1, 20);
        p.add("flying", flying);
    }

    void onCreate() override {
        // Dönüşüm ve hiyerarşi
        setPosition({ 10.f, 20.f });
        translate({ 1.f, 1.f });
        setRotation(15.f);
        setGlobalPosition(globalPosition() + glm::vec2(0.f, 1.f));
        (void)rotation();
        (void)globalRotation();
        Entity child = createChild("KitchenChild");
        (void)findChild("KitchenChild");
        (void)children();
        (void)child.getComponent<TransformComponent>();
        child.addComponent<PathFollow2DComponent>().speed = 0.f;   // ebeveyni yol değil: yerinde kalır

        // Arama ve gruplar
        addToGroup("kitchen");
        (void)inGroup("kitchen");
        (void)findInGroup("kitchen");
        (void)findAllInGroup("kitchen");
        (void)find("KitchenTarget");
        (void)findAll("KitchenTarget");
        removeFromGroup("kitchen");
        addToGroup("kitchen");

        // Geometri yardımcıları
        Entity target = find("KitchenTarget");
        (void)distanceTo(target);
        (void)directionTo(glm::vec2(100.f, 0.f));
        (void)isNear(target, 1000.f);
        moveToward(glm::vec2(12.f, 22.f), 0.5f);

        // Zamanlayıcı, tween, olaylar
        after(0.01f, [this] { ++timerFired; });
        every(0.02f, [this] { ++timerFired; });
        runInBackground([] { return 2 + 3; }, [this](int v) { timerFired += v * 0; });
        runInBackground([] {});
        tween().ease(Tween::Ease::InOutSine).moveBy({ 0.f, 4.f }, 0.1f);
        tween().propertyTo("sprite.color", glm::vec4(1.f, 1.f, 1.f, 0.9f), 0.1f);
        on<KitchenSinkEvent>([this](const KitchenSinkEvent& e) { eventValue = e.value; });
        emit(KitchenSinkEvent{ 7 });
        onCollision([this](Entity) { ++collisions; });
        onCollisionEnd([](Entity) {});

        // Fizik
        setVelocity({ 1.f, 0.f });
        (void)velocity();
        applyImpulse({ 0.f, 0.1f });
        applyForce({ 0.f, 1.f });
        applyTorque(0.1f);
        (void)Physics::raycast(*scene, { -500.f, 0.f }, { 500.f, 0.f });
        (void)Physics::overlapCircle(*scene, { 0.f, 0.f }, 50.f);
        (void)overlaps("KitchenTarget");

        // Girdi
        (void)Input::isKeyHeld(SDLK_SPACE);
        (void)Input::action("jump").pressed();
        (void)Input::axis("move_left", "move_right");
        (void)mouseWorldPosition();
        (void)worldToScreen(glm::vec2(0.f, 0.f));
        (void)isOnScreen(16.f);
        (void)InputMap::hasAction("jump");
        InputMap::Binding binding;
        if (Input::pressedBinding(binding)) InputMap::rebind("kitchen_action", binding);
        (void)InputMap::bindingsFor("jump", InputMap::Device::Gamepad);
        (void)InputMap::isDefault("jump");
        (void)Input::touchCount();
        (void)Input::getGameTouch(0);
        Input::setVirtualAction("kitchen_action", 0.f);

        // Veri, rastgele, matematik, çeviri, günlük
        GameData::setVersion(1);
        (void)GameData::loadedVersion();
        (void)GameData::saveVersion("kitchen");
        GameData::setInt("kitchen_coins", 3);
        GameData::addInt("kitchen_coins", 1);
        (void)GameData::getInt("kitchen_coins");
        GameData::setString("kitchen_name", "mutfak");
        (void)Random::range(0, 10);
        (void)Random::chance(0.5f);
        (void)Math::wrap(370.f, 360.f);
        (void)Math::moveToward(glm::vec2(0.f), glm::vec2(10.f), 1.f);
        (void)tr("kitchen.key");
        (void)language();
        LOG_INFO("KitchenSink onCreate");

        // Ses (cihaz yoksa sessizce hiçbir şey yapmaz), parçacık, kamera, yol bulma
        playSound("yok.wav", 0.5f);
        (void)AudioEngine::isMusicPlaying();
        ParticleSystem::spawnBurst(*scene, globalPosition(), 4, { 1.f, 1.f, 1.f, 1.f },
                                   { 1.f, 1.f, 1.f, 0.f });
        shakeCamera(2.f, 0.1f);
        (void)findPath({ 50.f, 0.f });
        navigateTo({ 50.f, 0.f });
        stopNavigation();
        (void)navigationFinished();

        // Karo haritası ve otomatik karo (terrain); kendinde harita yok: 0 collider
        TilemapComponent harita;
        harita.width = harita.height = 4;
        harita.ensureSize();
        const Autotile::Terrain kaya = Autotile::sidesSequential("Kaya", 1);
        const glm::ivec2 hucre = harita.cellAt(globalPosition(), globalPosition());
        Autotile::paintRect(harita, 0, 0, 2, 2, kaya);
        Autotile::erase(harita, hucre.x, hucre.y, kaya);
        Autotile::paintCells(harita, Autotile::floodRegion(harita, 3, 3), kaya);
        (void)Autotile::tilesetFor("yok.png").find("Kaya");
        (void)Autotile::tileProperty(harita, 0, 0, "tur", "yok");
        (void)Autotile::tileNumber(harita, 0, 0, "hasar");
        (void)Autotile::tileInfo(harita, 0, 0).blocks();
        (void)TilemapRenderer::rebuildColliders(world(), entity);

        // Animasyon durum makinesi (ağaç yoksa etkisiz)
        setAnimParam("hiz", 3.f);
        setAnimFlag("yerde", true);
        fireAnimTrigger("saldir");
        (void)animParam("hiz");
        (void)animState();
        travelAnimState("Bekle");
        onAnimationState([](const std::string&, const std::string&) {});

        // Sprite kareleri (klipsiz nesne: false)
        (void)playFrames("kos");
        (void)playFrames(self(), "kos", true);
        (void)currentFrames();
        (void)framesFinished();

        // Patlama görünümü ve oyuncu ayarları
        BurstStyle kivilcim;
        kivilcim.blend = BlendMode::Add;
        kivilcim.unshaded = true;
        (void)spawnBurst(globalPosition(), 4, glm::vec4(1.f, 0.6f, 0.2f, 1.f), kivilcim);
        (void)Settings::getFloat("kitchen_volume", 1.f);

        // Ses veri yolları ve konumsal ses (C1.4)
        AudioEngine::setBusVolume(AudioBus::Music, AudioEngine::busVolume(AudioBus::Music));
        (void)AudioEngine::isBusMuted(AudioBus::SFX);
        (void)AudioEngine::busSettings(AudioBus::Ambient);
        AudioEngine::playSound("yok.wav", 0.5f, AudioBus::UI);
        playSoundAt("yok.wav", globalPosition());

        // Arayüz kaydırma (C1.8a; nesne yoksa bir şey yapmaz)
        scrollUI("KitchenList", { 0.f, 10.f });
        scrollUIToEnd("KitchenList");
        (void)uiScroll("KitchenList");
        onTextSubmitted("KitchenEdit", [](const std::string&) {});
        onTextChanged("KitchenEdit", [](const std::string&) {});
        (void)uiText("KitchenEdit");
        (void)isTypingText();
        onItemSelected("KitchenDrop", [](int, const std::string&) {});
        onTabChanged("KitchenTabs", [](int) {});
        setUISelected("KitchenDrop", (std::max)(0, uiSelected("KitchenDrop")));

        // Sahne yöneticisi (istek kuyruğa girer; test sonra temizler)
        (void)SceneManager::getStackSize();
        (void)SceneManager::currentScenePath();
    }

    void onUpdate(float dt) override {
        ++frames;
        translate({ speed * dt * 0.01f, 0.f });
        if (frames == 3 && timerFired > 0 && eventValue == 7 && valid() && has<TransformComponent>() &&
            scriptOf<KitchenSink>(self()) == this)   // modülde dynamic_cast
            GameData::setInt("kitchen_sink", 1);
    }

    void onDestroy() override {
        GameData::setInt("kitchen_sink_destroyed", 1);
        // The queued function and its destructor live in this native module.
        // Module unload must join it before releasing the library.
        BackgroundTasks::run([] {
            std::this_thread::sleep_for(std::chrono::milliseconds(40));
            GameData::setBool("kitchen_async_finished", true);
        }, [] { GameData::setBool("kitchen_async_callback", true); });
    }
    // C1.1 / C1.2 yaşam döngüsü kancaları ve durum API'si
    void onReady() override { (void)isEnabled(); (void)isVisible(); (void)isGamePaused(); }
    void onFixedUpdate(float) override { applyForce({ 0.f, 0.f }); }
    void onLateUpdate(float) override {}
    void onEnable() override {}
    void onDisable() override {}
};
MYENGINE_REGISTER_SCRIPT(KitchenSink, "KitchenSink");
