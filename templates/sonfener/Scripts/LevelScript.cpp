#include "Common.h"

// ══════════════════════════════════════════════════════════════════════════════
//  Level — bölümün yöneticisi
//
//  • Bölüme ilk girişte ilerlemeyi sıfırlar; ölüp yeniden yüklenince son
//    meşalenin önünden başlatır (kayıt: GameData, "kayit" yuvası).
//  • HUD: alevler, kıvılcım sayacı, bölüm adı, bildirimler, kararma perdesi.
//  • Duraklatma (pause eylemi → Pause.json üstüne açılır), düşme sınırı.
//  • Işık Taşı yanınca sonuç panelini gösterir, sonraki bölüme geçer.
// ══════════════════════════════════════════════════════════════════════════════
struct LevelScript : Script {
    std::string next = "Menu.json";
    float killY = -2000.f;

    void properties(ScriptProperties& p) override {
        p.add("next", next, "Sonraki sahne");
        p.add("killY", killY, -20000.f, 20000.f, "Bu yüksekliğin altına düşen oyuncu geri döner");
    }

    std::string file;
    bool started = false, finished = false;
    int sparkTotal = 0;
    float bannerT = 0.f, toastT = -1.f, fadeT = -1.f, deathT = -1.f, fallCooldown = 0.f;

    void onCreate() override {
        sf::ensureInput();
        sf::applyAudio(world());
        file = SceneManager::currentScenePath();
        if (GameData::getString(sf::key::level) != file) {
            sf::resetLevelProgress(file);
            saveGame();
        }
        hideUI("SonucPanel");
        sf::setPanelAlpha(*this, "Perde", 1.f);   // açılışta karanlıktan belirir
        fadeT = 0.35f;
        sf::setLabelAlpha(*this, "BolumAdi", 0.f);
        sf::setLabelAlpha(*this, "BolumAlt", 0.f);
        sf::setLabelAlpha(*this, "Bildirim", 0.f);

        on<sf::FlamesChanged>([this](const sf::FlamesChanged& e) { showFlames(e.flames, e.maxFlames); });
        on<sf::SparkCollected>([this](const sf::SparkCollected&) {
            GameData::addInt(sf::key::sparks, 1);
            updateSparks();
        });
        on<sf::CheckpointLit>([this](const sf::CheckpointLit& e) {
            GameData::setString(sf::key::checkpoint, e.id);
            GameData::setFloat(sf::key::time, GameData::getFloat(sf::key::time));
            saveGame();
            toast("BILDIRIM_MESALE");
        });
        on<sf::Toast>([this](const sf::Toast& e) { toast(e.key); });
        on<sf::PlayerRespawning>([this](const sf::PlayerRespawning&) { fadeT = 0.f; });
        on<sf::PlayerDied>([this](const sf::PlayerDied&) {
            GameData::addInt(sf::key::deaths, 1);
            saveGame();
            deathT = 0.f;
        });
        on<sf::BeaconLit>([this](const sf::BeaconLit&) { finish(); });
        onClick("SonucDevam", [this] {
            playSound("sfx/ui_accept.wav", 0.6f);
            loadScene(next, 0.9f);
        });
    }

    void onUpdate(float dt) override {
        if (!started) start();
        if (!finished && !sf::player().dead) GameData::setFloat(sf::key::time, GameData::getFloat(sf::key::time) + dt);

        // Bölüm adı: belirir, durur, kaybolur.
        bannerT += dt;
        const float a = bannerT < 0.8f ? bannerT / 0.8f : (bannerT < 3.2f ? 1.f : std::max(0.f, 1.f - (bannerT - 3.2f) / 1.f));
        sf::setLabelAlpha(*this, "BolumAdi", a);
        sf::setLabelAlpha(*this, "BolumAlt", a * 0.8f);

        if (toastT >= 0.f) {
            toastT += dt;
            const float t = toastT < 0.3f ? toastT / 0.3f : std::max(0.f, 1.f - (toastT - 2.f) / 0.5f);
            sf::setLabelAlpha(*this, "Bildirim", t);
            if (toastT > 2.6f) toastT = -1.f;
        }

        // Kararma perdesi: dönüşte kısa siyah, açılışta yavaş belirme.
        if (fadeT >= 0.f) {
            fadeT += dt;
            float alpha;
            if (fadeT < 0.25f) alpha = fadeT / 0.25f;
            else if (fadeT < 0.4f) alpha = 1.f;
            else alpha = std::max(0.f, 1.f - (fadeT - 0.4f) / 0.4f);
            sf::setPanelAlpha(*this, "Perde", alpha);
            if (fadeT > 0.8f) { fadeT = -1.f; sf::setPanelAlpha(*this, "Perde", 0.f); }
        }

        // Ölüm: kısa bekleme, son meşaleden yeniden.
        if (deathT >= 0.f) {
            deathT += dt;
            if (deathT > 1.5f) { deathT = -100.f; reloadScene(0.6f); }
            return;
        }
        if (finished) return;

        const sf::PlayerState& p = sf::player();
        fallCooldown -= dt;
        if (p.present && !p.dead && p.position.y < killY && fallCooldown <= 0.f) {
            fallCooldown = 1.f;
            emit(sf::HurtPlayer{ 1, p.position, true });
        }
        if (action("pause").pressed() && !p.dead) {
            playSound("sfx/ui_move.wav", 0.5f);
            pushScene("Pause.json");
        }
    }

    // İlk karede (bütün nesnelerin onCreate'i bittikten sonra) çalışır.
    void start() {
        started = true;
        // Toplanmış kıvılcımlar kendini silmiştir; toplam = kalan + toplanan.
        sparkTotal = static_cast<int>(findAllInGroup("kivilcim").size()) + GameData::getInt(sf::key::sparks);
        updateSparks();
        const std::string cp = GameData::getString(sf::key::checkpoint);
        if (!cp.empty()) {
            if (Entity torch = find(cp); torch)
                if (Entity pl = find("Player"); pl)
                    Hierarchy::setWorldPosition(reg(), pl.getHandle(), sf::worldPos(*this, torch) + glm::vec2(28.f, -18.f));
            bannerT = 2.6f;   // kontrol noktasından dönüşte bölüm adı kısa görünür
        }
    }

    void finish() {
        finished = true;
        const float time = GameData::getFloat(sf::key::time);
        const int sparks = GameData::getInt(sf::key::sparks);
        const int deaths = GameData::getInt(sf::key::deaths);
        GameData::addInt(sf::key::runSparks, sparks);
        GameData::addInt(sf::key::runDeaths, deaths);
        GameData::setFloat(sf::key::runTime, GameData::getFloat(sf::key::runTime) + time);
        GameData::setInt("sf.run.sparkTotal", GameData::getInt("sf.run.sparkTotal") + sparkTotal);
        sf::resetLevelProgress(next);   // "Devam et" artık sonraki bölümden açar
        saveGame();
        setUIText("SonucSure", tr("SONUC_SURE", { sf::formatTime(time) }));
        setUIText("SonucKivilcim", tr("SONUC_KIVILCIM", { std::to_string(sparks), std::to_string(sparkTotal) }));
        setUIText("SonucOlum", tr("SONUC_OLUM", { std::to_string(deaths) }));
        after(0.6f, [this] {
            showUI("SonucPanel");
            focusUI("SonucDevam");
            playSound("sfx/ui_accept.wav", 0.5f);
        });
    }

    void showFlames(int flames, int maxFlames) {
        for (int i = 1; i <= std::max(3, maxFlames); ++i)
            showUI("Alev" + std::to_string(i) + "Dolu", i <= flames);
    }
    void updateSparks() {
        setUIText("KivilcimSayi", std::to_string(GameData::getInt(sf::key::sparks)) + " / " + std::to_string(sparkTotal));
    }
    void toast(const std::string& key) {
        setUIText("Bildirim", key);
        toastT = 0.f;
    }
};
MYENGINE_REGISTER_SCRIPT(LevelScript, "Level");
