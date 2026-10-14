// ══════════════════════════════════════════════════════════════════════════
//  test_demo_game.cpp — Örnek oyunun uçtan uca akışı (pencere GEREKTİRMEZ)
//
//  Motor oyunu tanımaz: bütün kurallar Scripts/ altındaki script'lerde, akış
//  sahne dosyalarında (Menu → level1 → GameOver, üstüne Pause). Bu test aynı
//  script'lerle derlenir ve oyunu klavye olaylarıyla baştan sona oynatır.
//  Proje kökünde çalışır (ctest WORKING_DIRECTORY).
// ══════════════════════════════════════════════════════════════════════════
#include <Engine.h>
#include "Scene/GameData.h"
#include "Scene/ProjectSettings.h"
#include <SDL2/SDL.h>
#include <cstdio>
#include <string>
#include <vector>

static int g_pass = 0, g_fail = 0;
#define CHECK(cond, name) do { \
    if (cond) { g_pass++; std::printf("  [PASS] %s\n", name); } \
    else      { g_fail++; std::printf("  [FAIL] %s  (satir %d)\n", name, __LINE__); } \
} while (0)

namespace {

constexpr float kDt = 1.f / 60.f;

// Bir kare: girdi → sahne güncellemesi → geçiş → bekleyen sahne işlemleri
// (Application::run ile aynı sıra). key != 0 ise ilk karede tuşa basılır ve
// o karenin sonunda bırakılır (bir sonraki basış yeni bir basış sayılsın).
void step(int frames = 1, SDL_Keycode key = 0) {
    for (int i = 0; i < frames; ++i) {
        Input::beginFrame();
        if (i == 0 && key != 0) {
            SDL_Event down{};
            down.type = SDL_KEYDOWN;
            down.key.keysym.sym = key;
            down.key.repeat = 0;
            Input::processEvent(down);
        }
        if (Scene* scene = SceneManager::getCurrent()) scene->onUpdate(kDt);
        SceneManager::update(kDt);
        SceneManager::processPending();
        if (i == 0 && key != 0) {
            SDL_Event up{};
            up.type = SDL_KEYUP;
            up.key.keysym.sym = key;
            Input::processEvent(up);
        }
    }
}

std::string currentScene() {
    Scene* s = SceneManager::getCurrent();
    return s ? s->getName() : std::string("<yok>");
}

std::string textOf(const char* tag) {
    Scene* s = SceneManager::getCurrent();
    if (!s) return {};
    const entt::entity e = s->findByTag(tag);
    const auto* t = e != entt::null ? s->getRegistry().try_get<TextComponent>(e) : nullptr;
    return t ? t->text : std::string{};
}

// Tetiği oyuncunun üstüne taşır (oyuncu fizikle hareket eder; tetik statik).
void moveOntoPlayer(Scene& scene, entt::entity target) {
    auto& reg = scene.getRegistry();
    const entt::entity player = scene.findByTag("Player");
    if (player == entt::null || !reg.valid(target)) return;
    const auto& p = reg.get<TransformComponent>(player).position;
    reg.get<TransformComponent>(target).position = { p.x, p.y, 0.f };
}

} // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);   // takılan test CI günlüğünde görünsün
    std::printf("=== Örnek oyun uçtan uca ===\n");
    InputMap::setupDefaults();   // ui_accept, pause, move_*, jump

    std::printf("\n[1] Başlangıç sahnesi\n");
    const std::string start = ProjectSettings::resolveStartScene(".");
    CHECK(start == "Menu.json", "project.json başlangıç sahnesi menüdür");
    SceneManager::loadScene(start);
    SceneManager::processPending();
    step();
    CHECK(currentScene() == "Menu", "menü açılır");

    std::printf("\n[2] Menü → bölüm (Enter, kararma geçişi)\n");
    step(1, SDLK_RETURN);
    CHECK(SceneManager::isTransitioning(), "Enter geçişi başlatır");
    step(60);
    CHECK(currentScene() == "level1", "bölüm açılır");
    step(2);
    CHECK(GameData::getInt("coins", -1) == 0 && GameData::getInt("coinsTotal") == 5,
          "bölüm skoru sıfırlar ve 5 parayı sayar");
    CHECK(textOf("CoinCounter") == "Coins: 0 / 5", "HUD sayacı gösterilir");

    std::printf("\n[3] Duraklatma (ESC üstüne açar, ESC kapatır)\n");
    step(1, SDLK_ESCAPE);
    CHECK(SceneManager::getStackSize() == 2 && currentScene() == "Pause",
          "duraklatma sahnesi bölümün üstüne açılır");
    step(1);
    step(1, SDLK_ESCAPE);
    CHECK(SceneManager::getStackSize() == 1 && currentScene() == "level1",
          "ESC bölüme geri döner");

    std::printf("\n[4] Para toplama ve kazanma\n");
    if (currentScene() != "level1") {
        CHECK(false, "bölüm açık değil; kalan adımlar çalıştırılamaz");
        std::printf("\n=== SONUC: %d PASS / %d FAIL ===\n", g_pass, g_fail);
        return 1;
    }
    {
        Scene& level = *SceneManager::getCurrent();
        std::vector<Entity> coins = level.findAllInGroup("coin");
        CHECK(coins.size() == 5, "bölümde 5 para var");
        if (coins.empty()) return 1;
        moveOntoPlayer(level, coins.front().getHandle());
        step(2);
        CHECK(GameData::getInt("coins") == 1, "oyuncu paraya değince toplanır");
        CHECK(level.findAllInGroup("coin").size() == 4, "toplanan para sahneden silinir");
        CHECK(textOf("CoinCounter") == "Coins: 1 / 5", "HUD sayacı güncellenir");
        for (Entity c : level.findAllInGroup("coin")) {
            moveOntoPlayer(level, c.getHandle());
            step(1);
        }
        CHECK(GameData::getInt("coins") == 5 && GameData::getBool("won"),
              "son para oyunu kazandırır");
        CHECK(SceneManager::isTransitioning(), "kazanınca sonuç sahnesine geçiş başlar");
    }
    step(90);
    CHECK(currentScene() == "GameOver", "sonuç sahnesi açılır");
    CHECK(textOf("Title") == "YOU WIN!" && textOf("Score") == "Coins: 5 / 5",
          "sonuç ekranı kazanmayı ve skoru gösterir");

    std::printf("\n[5] Sonuç → menü → bölüm, sonra düşüp kaybetme\n");
    step(1, SDLK_RETURN);
    step(60);
    CHECK(currentScene() == "Menu", "Enter menüye döner");
    step(1, SDLK_RETURN);
    step(60);
    CHECK(currentScene() == "level1" && GameData::getInt("coins", -1) == 0,
          "yeni oyun skoru sıfırdan başlar");
    {
        Scene& level = *SceneManager::getCurrent();
        moveOntoPlayer(level, level.findByTag("DeathZone"));
        step(1);
        CHECK(!GameData::getBool("won", true) && SceneManager::isTransitioning(),
              "ölüm bölgesi oyunu kaybettirir");
    }
    step(90);
    CHECK(currentScene() == "GameOver" && textOf("Title") == "GAME OVER",
          "kayıpta sonuç ekranı GAME OVER der");

    SceneManager::clear();
    SceneManager::processPending();
    std::printf("\n=== SONUC: %d PASS / %d FAIL ===\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
