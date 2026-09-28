#include <Engine.h>

// ══════════════════════════════════════════════════════════════════════════════
//  CoinScript — Dönen, süzülen ve oyuncu değince toplanan para
//
//  Toplama kuralı tamamen buradadır; motor coin diye bir şey bilmez. Oyuncu
//  paraya değince sayaç GameData'da artar (sahneler arası yaşar), ses ve
//  parçacık patlaması çıkar. Son para da toplanınca oyun kazanılır ve sonuç
//  sahnesine geçilir.
// ══════════════════════════════════════════════════════════════════════════════
struct CoinScript : Script {
    float spinSpeed = 180.f;   // derece / saniye
    float spin = 0.f;
    bool  collected = false;

    void onCreate() override {
        addToGroup("pickup");
        addToGroup("coin");   // kalan paralar bu gruptan sayılır
        // Yukarı-aşağı süzülme: sonsuz, ileri-geri, yumuşak. Her coin rastgele
        // bir gecikmeyle başlar ki hepsi aynı anda hareket edip mekanik görünmesin.
        tween().delay(Random::range(0.f, 0.8f))
               .ease(Tween::Ease::InOutSine)
               .loop()
               .pingPong()
               .moveBy({0.f, 6.f}, 0.9f);
    }

    void onUpdate(float dt) override {
        spin += spinSpeed * dt;
        setRotation(Math::wrap(spin, 360.f));

        if (!collected && overlaps("Player")) collect();
    }

    void collect() {
        collected = true;
        GameData::addInt("coins", 1);
        playSound("coin.wav");
        ParticleSystem::spawnBurst(world(), position(), 26,
                                   { 1.f, 0.92f, 0.35f, 1.f }, { 1.f, 0.55f, 0.f, 0.f },
                                   220.f, 0.55f, 7.f);

        // Toplanan para gruptan HEMEN çıkar: aynı karede toplanıp henüz
        // silinmemiş paralar "kalan" sayılmaz. Grup boşaldıysa son paraydı.
        removeFromGroup("coin");
        if (findAllInGroup("coin").empty()) {
            GameData::setBool("won", true);
            playSound("win.wav");
            loadScene("GameOver.json", 0.8f);
        }
        // Silme kare sonunda: script kendi güncellemesinin ortasında yok olmasın.
        destroyAfter(0.f);
    }
};

// Motor bu satır sayesinde script'i kendisi tanır; başka hiçbir yere
// kayıt eklemek gerekmez.
MYENGINE_REGISTER_SCRIPT(CoinScript, "Coin");
