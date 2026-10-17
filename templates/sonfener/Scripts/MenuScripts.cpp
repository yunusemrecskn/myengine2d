#include "Common.h"

// ══════════════════════════════════════════════════════════════════════════════
//  Ekranlar: ana menü, ayarlar, duraklatma, oyun sonu
//
//  Bütün düğmeler arayüz sisteminden gelir (fare, klavye, gamepad). Ayarlar
//  kayıt deposunda tutulur ve hemen uygulanır.
// ══════════════════════════════════════════════════════════════════════════════
namespace {
void setDisabled(Script& s, const std::string& name, bool disabled) {
    if (Entity e = s.find(name))
        if (auto* b = s.reg().try_get<UIButtonComponent>(e.getHandle())) b->disabled = disabled;
}
// Dışa aktarılan oyunda çıkış uygulamayı kapatır; editörde oynarken
// editörü kapatmasın diye düğme gizlenir (geliştirme derlemesi F1/F12 açık).
bool canQuit() {
    Application* app = Application::get();
    return app && !app->getConfig().debugKeys;
}
}

struct MenuScript : Script {
    float t = 0.f;

    void onCreate() override {
        sf::ensureInput();
        if (hasSave()) loadGame();
        const std::string lang = GameData::getString(sf::key::lang, "auto");
        setLanguage(lang);
        sf::applyAudio(world());

        const bool canContinue = hasSave() && !GameData::getString(sf::key::level).empty();
        setDisabled(*this, "BtnDevam", !canContinue);
        if (!canQuit()) hideUI("BtnCikis");
        hideUI("AyarPanel");
        focusUI(canContinue ? "BtnDevam" : "BtnYeni");

        onClick("BtnYeni", [this] {
            accept();
            sf::resetLevelProgress("Level1.json");
            for (const char* k : { sf::key::runSparks, sf::key::runDeaths }) GameData::setInt(k, 0);
            GameData::setFloat(sf::key::runTime, 0.f);
            GameData::setInt("sf.run.sparkTotal", 0);
            saveGame();
            loadScene("Level1.json", 1.0f);
        });
        onClick("BtnDevam", [this] {
            accept();
            loadScene(GameData::getString(sf::key::level, "Level1.json"), 1.0f);
        });
        onClick("BtnAyarlar", [this] { accept(); openSettings(); });
        onClick("BtnCikis", [] { if (Application* app = Application::get()) app->quit(); });
        onClick("BtnGeri", [this] { accept(); closeSettings(); });
        onClick("BtnDil", [this] {
            accept();
            const std::string next = language() == "tr" ? "en" : "tr";
            setLanguage(next);
            GameData::setString(sf::key::lang, next);
        });
        on<UIValueChanged>([this](const UIValueChanged& e) {
            const std::string n = nameOf(Entity{ e.control, &world() });
            if (n == "SliderSes") GameData::setFloat(sf::key::master, e.value / 100.f);
            if (n == "SliderMuzik") GameData::setFloat(sf::key::music, e.value / 100.f);
            sf::applyAudio(world());
        });
        on<UIToggled>([this](const UIToggled& e) {
            if (nameOf(Entity{ e.control, &world() }) == "CheckSarsinti") {
                GameData::setBool(sf::key::shake, e.on);
                if (e.on) shakeCamera(4.f, 0.25f);
            }
        });
    }

    void onUpdate(float dt) override {
        t += dt;
        if (action("ui_cancel").pressed() && find("AyarPanel") && uiShown("AyarPanel")) closeSettings();
        // Başlık hafifçe nefes alır (dünya yazısı: parlama efekti onu da parlatır).
        if (Entity title = find("Baslik"))
            if (auto* txt = reg().try_get<TextComponent>(title.getHandle())) {
                const float k = 1.f + 0.12f * std::sin(t * 1.4f);
                txt->color = { 1.45f * k, 1.05f * k, 0.55f * k, 1.f };
            }
    }

    void openSettings() {
        hideUI("MenuPanel");
        showUI("AyarPanel");
        setUIValue("SliderSes", sf::masterVolume() * 100.f);
        setUIValue("SliderMuzik", sf::musicVolume() * 100.f);
        setUIValue("CheckSarsinti", sf::shakeEnabled() ? 1.f : 0.f);
        focusUI("SliderSes");
    }
    void closeSettings() {
        saveGame();
        hideUI("AyarPanel");
        showUI("MenuPanel");
        focusUI("BtnAyarlar");
    }
    bool uiShown(const std::string& n) {
        const Entity e = find(n);
        const auto* r = e ? reg().try_get<UIRectComponent>(e.getHandle()) : nullptr;
        return r && r->visible;
    }
    void accept() { playSound("sfx/ui_accept.wav", 0.6f); }
};
MYENGINE_REGISTER_SCRIPT(MenuScript, "Menu");

struct PauseScript : Script {
    void onCreate() override {
        AudioEngine::setMusicVolume(world().settings().musicVolume * sf::musicVolume() * 0.4f);
        focusUI("BtnDevam");
        onClick("BtnDevam", [this] { resume(); });
        onClick("BtnBastan", [this] {
            playSound("sfx/ui_accept.wav", 0.6f);
            loadScene(GameData::getString(sf::key::level, "Level1.json"), 0.5f);
        });
        onClick("BtnMenu", [this] {
            playSound("sfx/ui_accept.wav", 0.6f);
            saveGame();
            loadScene("Menu.json", 0.6f);
        });
    }
    void onUpdate(float) override {
        if (action("pause").pressed() || action("ui_cancel").pressed()) resume();
    }
    void resume() {
        playSound("sfx/ui_move.wav", 0.5f);
        AudioEngine::setMusicVolume(sf::musicVolume() * 0.5f);
        popScene();
    }
};
MYENGINE_REGISTER_SCRIPT(PauseScript, "Pause");

struct EndingScript : Script {
    float t = 0.f;
    void onCreate() override {
        sf::applyAudio(world());
        const float time = GameData::getFloat(sf::key::runTime);
        setUIText("SonSure", tr("SONUC_SURE", { sf::formatTime(time) }));
        setUIText("SonKivilcim", tr("SONUC_KIVILCIM", { std::to_string(GameData::getInt(sf::key::runSparks)),
                                                        std::to_string(GameData::getInt("sf.run.sparkTotal")) }));
        setUIText("SonOlum", tr("SONUC_OLUM", { std::to_string(GameData::getInt(sf::key::runDeaths)) }));
        GameData::setString(sf::key::level, "");   // oyun bitti: "Devam et" kapanır
        saveGame();
        hideUI("SonPanel");
        onClick("BtnSonMenu", [this] {
            playSound("sfx/ui_accept.wav", 0.6f);
            loadScene("Menu.json", 1.0f);
        });
    }
    void onUpdate(float dt) override {
        t += dt;
        if (t > 3.5f && t - dt <= 3.5f) { showUI("SonPanel"); focusUI("BtnSonMenu"); }
    }
};
MYENGINE_REGISTER_SCRIPT(EndingScript, "Ending");
