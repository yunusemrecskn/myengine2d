// ══════════════════════════════════════════════════════════════════════════
//  test_sonfener.cpp — Son Fener örnek oyunu uçtan uca (pencere GEREKTİRMEZ)
//
//  Oyunun script'leri bu teste derlenir (templates/sonfener/Scripts). Oyun
//  klavye olaylarıyla oynanır; oyuncunun hareket hissi (zıplama yüksekliği,
//  değişken zıplama, atılma mesafesi), kontrol noktaları, tuzaklar, düşmanlar
//  ve bölüm sonu ölçülür. Proje kökünde çalışır (ctest WORKING_DIRECTORY).
// ══════════════════════════════════════════════════════════════════════════
#include <Engine.h>
#include "Runtime/DefaultSystems.h"
#include "Scene/GameData.h"
#include "Scene/ProjectSettings.h"
#include "Common.h"
#include <SDL2/SDL.h>
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

static int g_pass = 0, g_fail = 0;
#define CHECK(cond, name) do { \
    if (cond) { g_pass++; std::printf("  [PASS] %s\n", name); } \
    else      { g_fail++; std::printf("  [FAIL] %s  (satir %d)\n", name, __LINE__); } \
} while (0)

namespace {

constexpr float kDt = 1.f / 60.f;
std::string collectedSpark;

void key(SDL_Keycode k, bool down) {
    SDL_Event e{};
    e.type = down ? SDL_KEYDOWN : SDL_KEYUP;
    e.key.keysym.sym = k;
    e.key.repeat = 0;
    Input::processEvent(e);
}

// n kare oynar. İlk karede `down` tuşlarına basılır, `up` tuşları bırakılır
// (basılı tuşlar sonraki karelerde basılı kalır).
void step(int n = 1, std::vector<SDL_Keycode> down = {}, std::vector<SDL_Keycode> up = {}) {
    for (int i = 0; i < n; ++i) {
        Input::beginFrame();
        if (i == 0) {
            for (SDL_Keycode k : up) key(k, false);
            for (SDL_Keycode k : down) key(k, true);
        }
        if (Scene* scene = SceneManager::getCurrent()) {
            // Arayüz yerleşimi normalde çizimde hesaplanır; başsız testte burada.
            UI::layout(scene->getRegistry(), { 1280.f, 720.f }, 1.f);
            scene->onUpdate(kDt);
        }
        SceneManager::update(kDt);
        SceneManager::processPending();
    }
}
void tap(SDL_Keycode k) { step(1, { k }); step(1, {}, { k }); }

Scene& scene() { return *SceneManager::getCurrent(); }
std::string currentScene() {
    Scene* s = SceneManager::getCurrent();
    return s ? s->getName() : std::string("<yok>");
}
entt::entity find(const char* tag) { return scene().findByTag(tag); }
glm::vec2 posOf(entt::entity e) { return Hierarchy::world(scene().getRegistry(), e).position; }
void teleport(entt::entity e, glm::vec2 p) {
    Hierarchy::setWorldPosition(scene().getRegistry(), e, p);
    if (auto* cb = scene().getRegistry().try_get<CharacterBodyComponent>(e)) cb->velocity = { 0.f, 0.f };
}
entt::entity player() { return find("Player"); }
bool onFloor() {
    const auto* cb = scene().getRegistry().try_get<CharacterBodyComponent>(player());
    return cb && cb->onFloor;
}
void settle(int maxFrames = 120) {
    for (int i = 0; i < maxFrames && !onFloor(); ++i) step();
    step(2);
}
std::string uiText(const char* tag) {
    const entt::entity e = find(tag);
    const auto* l = e != entt::null ? scene().getRegistry().try_get<UILabelComponent>(e) : nullptr;
    return l ? l->text : std::string();
}
bool uiVisible(const char* tag) {
    const entt::entity e = find(tag);
    const auto* r = e != entt::null ? scene().getRegistry().try_get<UIRectComponent>(e) : nullptr;
    return r && r->visible;
}

// Bir tuşu basılı tutarak oyuncunun en yüksek noktasını ölçer.
float jumpHeight(int holdFrames) {
    settle();
    const float y0 = posOf(player()).y;
    float top = y0;
    step(1, { SDLK_SPACE });
    for (int i = 1; i < 90; ++i) {
        step(1, {}, i == holdFrames ? std::vector<SDL_Keycode>{ SDLK_SPACE } : std::vector<SDL_Keycode>{});
        top = std::max(top, posOf(player()).y);
        if (i > 5 && onFloor()) break;
    }
    key(SDLK_SPACE, false);
    settle();
    return top - y0;
}

} // namespace

int main() {
    Runtime::useDefaultSystems();   // sahneler uygulamadaki sistem sırasıyla çalışır
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::printf("=== Son Fener uçtan uca ===\n");
    const std::filesystem::path saves = std::filesystem::temp_directory_path() / "sonfener_test_saves";
    std::error_code ec;
    std::filesystem::remove_all(saves, ec);
    GameData::setSaveDirectory(saves);
    InputMap::load("input.json");
    InputMap::setupDefaults();
    Localization::loadProject();
    Localization::setLanguage("tr");
    PhysicsWorld::setScriptPixelUnits(true);

    std::printf("\n[1] Menü → yeni oyun\n");
    CHECK(ProjectSettings::resolveStartScene(".") == "Menu.json", "başlangıç sahnesi menüdür");
    SceneManager::loadScene("Menu.json");
    SceneManager::processPending();
    step(2);
    CHECK(currentScene() == "Menu", "menü açılır");
    {
        const auto* b = scene().getRegistry().try_get<UIButtonComponent>(find("BtnDevam"));
        CHECK(b && b->disabled, "kayıt yokken Devam et kapalıdır");
    }
    tap(SDLK_RETURN);
    step(150);
    CHECK(currentScene() == "Level1", "Enter yeni oyunu (1. bölüm) açar");
    CHECK(GameData::getString(sf::key::level) == "Level1.json", "ilerleme 1. bölüme yazılır");

    std::printf("\n[2] Hareket hissi\n");
    CHECK(player() != entt::null, "oyuncu sahnede");
    settle();
    CHECK(onFloor(), "oyuncu zemine iner");
    const float high = jumpHeight(80);
    const float low = jumpHeight(3);
    std::printf("      zıplama: basılı %.0f px, kısa %.0f px\n", high, low);
    CHECK(high > 120.f && high < 175.f, "basılı zıplama ~4 karo (120-175 px)");
    CHECK(low > 20.f && low < high * 0.6f, "kısa basış daha alçak zıplar (değişken zıplama)");
    {
        settle();
        const float x0 = posOf(player()).x;
        step(1, { SDLK_d });
        step(44);
        step(1, {}, { SDLK_d });
        const float run = posOf(player()).x - x0;
        std::printf("      0,75 sn koşu: %.0f px\n", run);
        CHECK(run > 150.f && run < 215.f, "koşu ~270 px/sn, ivmeyle");
        settle();
        const float d0 = posOf(player()).x;
        step(1, { SDLK_LSHIFT });
        step(1, {}, { SDLK_LSHIFT });
        step(12);
        const float dash = posOf(player()).x - d0;
        std::printf("      atılma: %.0f px\n", dash);
        CHECK(dash > 85.f && dash < 160.f, "atılma ~3-4 karo");
        CHECK(!sf::player().dashing, "atılma kısa sürer");
    }

    std::printf("\n[3] Kıvılcım, meşale, diken\n");
    {
        // Koşu testi baştaki kıvılcımları toplamış olabilir: kalan herhangi biri.
        const std::vector<Entity> sparks = scene().findAllInGroup("kivilcim");
        CHECK(!sparks.empty(), "bölümde kıvılcım var");
        const int had = GameData::getInt(sf::key::sparks);
        const entt::entity spark = sparks.empty() ? entt::null : sparks.back().getHandle();
        collectedSpark = spark != entt::null ? scene().getRegistry().get<TagComponent>(spark).name : "";
        if (spark != entt::null) teleport(player(), posOf(spark) + glm::vec2(0.f, -4.f));
        step(3);
        CHECK(GameData::getInt(sf::key::sparks) == had + 1, "kıvılcım toplanır");
        CHECK(uiText("KivilcimSayi").rfind(std::to_string(had + 1) + " / ", 0) == 0, "HUD sayacı artar");

        const entt::entity torch = find("Mesale1");
        teleport(player(), posOf(torch) + glm::vec2(10.f, -18.f));
        step(3);
        CHECK(GameData::getString(sf::key::checkpoint) == "Mesale1", "meşaleye dokunmak kontrol noktası yapar");
        const auto* light = scene().getRegistry().try_get<Light2DComponent>(torch);
        CHECK(light && light->enabled, "meşalenin ışığı yanar");
        CHECK(GameData::saveExists(), "kontrol noktası kaydedilir");

        settle();
        const entt::entity spikes = find("Diken1");
        teleport(player(), posOf(spikes) + glm::vec2(0.f, 60.f));
        int flamesBefore = sf::player().flames;
        step(60);
        CHECK(sf::player().flames == flamesBefore - 1, "diken bir alev alır");
        CHECK(posOf(player()).y > posOf(spikes).y + 40.f || std::abs(posOf(player()).x - posOf(spikes).x) > 100.f,
              "dikenden sonra güvenli zemine dönülür");
    }

    std::printf("\n[4] Ölüm ve son meşaleden dönüş\n");
    {
        step(40);
        scene().events().emit(sf::HurtPlayer{ 5, posOf(player()), false });
        step(2);
        CHECK(sf::player().dead, "alevler bitince oyuncu söner");
        step(170);
        CHECK(currentScene() == "Level1", "bölüm yeniden yüklenir");
        CHECK(GameData::getInt(sf::key::deaths) == 1, "ölüm sayılır");
        step(5);
        const glm::vec2 torch = posOf(find("Mesale1"));
        CHECK(glm::distance(posOf(player()), torch) < 80.f, "oyuncu son meşalenin önünden başlar");
        CHECK(!collectedSpark.empty() && find(collectedSpark.c_str()) == entt::null,
              "toplanan kıvılcım geri gelmez");
        CHECK(sf::player().flames == 3, "alevler dolar");
    }

    std::printf("\n[5] Gölge: kovalar, atılmayla dağılır\n");
    {
        const entt::entity shade = find("Golge1");
        CHECK(shade != entt::null, "gölge var");
        const glm::vec2 sp = posOf(shade);
        teleport(player(), sp + glm::vec2(-220.f, -60.f));
        step(5);
        const float d0 = glm::distance(posOf(player()), posOf(shade));
        step(90);
        const float d1 = glm::distance(posOf(player()), posOf(shade));
        std::printf("      gölge uzaklığı: %.0f → %.0f\n", d0, d1);
        CHECK(d1 < d0 - 10.f, "gölge oyuncuya yaklaşır");
        const size_t before = scene().findAllInGroup("golge").size();
        // Gölgenin hemen solundan ona doğru atıl.
        teleport(player(), posOf(shade) + glm::vec2(-70.f, 0.f));
        step(1, { SDLK_d, SDLK_LSHIFT });
        step(1, {}, { SDLK_LSHIFT });
        step(50);
        key(SDLK_d, false);
        CHECK(scene().findAllInGroup("golge").size() == before - 1, "atılarak çarpılan gölge dağılır");
    }

    std::printf("\n[6] Duraklatma\n");
    {
        tap(SDLK_ESCAPE);
        CHECK(SceneManager::getStackSize() == 2 && currentScene() == "Pause", "Esc duraklatmayı açar");
        tap(SDLK_ESCAPE);
        step(2);
        CHECK(SceneManager::getStackSize() == 1 && currentScene() == "Level1", "Esc bölüme döner");
    }

    std::printf("\n[7] Işık Taşı ve bölüm sonu\n");
    {
        const entt::entity beacon = find("IsikTasi");
        teleport(player(), posOf(beacon) + glm::vec2(-20.f, 22.f));
        step(2);
        step(300);
        CHECK(uiVisible("SonucPanel"), "sonuç paneli açılır");
        CHECK(GameData::getString(sf::key::level) == "Level2.json", "devam noktası sonraki bölüme geçer");
        CHECK(uiText("SonucOlum").find('1') != std::string::npos, "sonuçta ölüm sayısı görünür");
    }

    std::printf("\n[8] 2. bölüm: kapı, hareketli platform, ip köprü\n");
    {
        tap(SDLK_RETURN);   // sonuç panelindeki "Devam" → 2. bölüm
        step(150);
        CHECK(currentScene() == "Level2", "Devam sonraki bölümü açar");
        step(10);
        const entt::entity door = find("Kapi1");
        const float doorY = posOf(door).y;
        const entt::entity crate = find("Sandik1");
        teleport(crate, posOf(find("Plaka1")) + glm::vec2(0.f, 20.f));
        step(90);
        CHECK(posOf(door).y > doorY + 60.f, "plakadaki sandık kapıyı açar");

        const entt::entity mover = find("Asansor1");
        teleport(player(), posOf(mover) + glm::vec2(0.f, 28.f));
        step(5);
        const float px0 = posOf(player()).x;
        step(150);
        std::printf("      platformla yol: %.0f px\n", posOf(player()).x - px0);
        CHECK(std::abs(posOf(player()).x - px0) > 60.f && onFloor(), "hareketli platform oyuncuyu taşır");

        const entt::entity plank = find("Kopru1_Tahta10");
        const float flames = static_cast<float>(sf::player().flames);
        teleport(player(), posOf(plank) + glm::vec2(0.f, 30.f));
        step(90);
        CHECK(posOf(player()).y > posOf(find("Su2")).y + 100.f && sf::player().flames == flames,
              "ip köprü oyuncuyu taşır (suya düşmez)");
        CHECK(posOf(plank).y < posOf(find("Kopru1_Sol")).y - 2.f, "köprü ağırlıkla sarkar");
    }

    std::printf("\n[9] 3. bölüm: yay, çöken taş, yükselen lav\n");
    {
        sf::resetLevelProgress("Level3.json");
        SceneManager::loadScene("Level3.json");
        SceneManager::processPending();
        step(10);
        CHECK(currentScene() == "Level3", "3. bölüm açılır");
        settle();
        const entt::entity spring = find("Yay1");
        teleport(player(), posOf(spring) + glm::vec2(0.f, 30.f));
        const float y0 = posOf(player()).y;
        float top = y0;
        for (int i = 0; i < 60; ++i) { step(); top = std::max(top, posOf(player()).y); }
        std::printf("      yay yüksekliği: %.0f px\n", top - y0);
        CHECK(top - y0 > 200.f, "yay mantarı oyuncuyu yükseğe fırlatır");

        const entt::entity slab = find("DusenPlatform1");
        const glm::vec2 home = posOf(slab);
        const glm::vec2 ground = posOf(player());
        teleport(player(), home + glm::vec2(0.f, 28.f));
        step(40);
        teleport(player(), ground);   // lava düşmeden kıyıya
        step(30);
        CHECK(posOf(slab).y < home.y - 40.f, "çatlak taş üstüne basınca çöker");
        step(240);
        CHECK(glm::distance(posOf(slab), home) < 1.f, "çöken taş bir süre sonra geri gelir");
        // Çöken taşın üstü güvenli nokta sayılmaz: lava düşen oyuncu kıyıya döner.
        teleport(player(), home + glm::vec2(0.f, 28.f));
        step(60);
        step(80);
        CHECK(posOf(player()).y > posOf(find("Lav2")).y + 40.f && !sf::player().dead,
              "çöken taştan lava düşen oyuncu güvenli zemine döner");
        settle();

        const entt::entity lava = find("YukselenLav");
        const float lavaY = posOf(lava).y;
        teleport(player(), posOf(find("Tetik1")));
        step(60);
        CHECK(posOf(lava).y > lavaY + 30.f, "tetik lavı yükseltir");
        const float flames = static_cast<float>(sf::player().flames);
        (void)flames;
        const auto& hz = scene().getRegistry().get<SpriteComponent>(lava);
        teleport(player(), posOf(lava) + glm::vec2(0.f, hz.size.y * 0.5f - 20.f));
        step(3);
        CHECK(sf::player().dead, "yükselen lav öldürür (dokunulmazlıkta bile)");
        step(170);
        CHECK(currentScene() == "Level3", "3. bölüm son meşaleden yeniden başlar");
    }

    std::printf("\n[10] Son Işık Taşı → oyun sonu → menü\n");
    {
        step(5);
        teleport(player(), posOf(find("IsikTasi")) + glm::vec2(-20.f, 22.f));
        step(300);
        CHECK(uiVisible("SonucPanel"), "son bölümün sonuç paneli açılır");
        tap(SDLK_RETURN);
        step(150);
        CHECK(currentScene() == "Ending", "oyun sonu ekranı açılır");
        step(240);
        CHECK(uiVisible("SonPanel"), "oyun sonu istatistikleri görünür");
        CHECK(GameData::getString(sf::key::level).empty(), "oyun bitince Devam et kapanır");
        tap(SDLK_RETURN);
        step(150);
        CHECK(currentScene() == "Menu", "oyun sonundan menüye dönülür");
    }

    SceneManager::clear();
    SceneManager::processPending();
    std::filesystem::remove_all(saves, ec);
    std::printf("\n=== SONUC: %d PASS / %d FAIL ===\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
