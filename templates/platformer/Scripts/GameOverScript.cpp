#include <Engine.h>
#include <string>

// ══════════════════════════════════════════════════════════════════════════════
//  GameOverScript — Sonuç ekranı: kazandın / kaybettin + skor
//
//  Sahnedeki "Title", "Score" metinlerini ve "Background" sprite'ını bölümün
//  GameData'ya bıraktığı sonuca göre doldurur. Onaylayınca menüye döner.
// ══════════════════════════════════════════════════════════════════════════════
struct GameOverScript : Script {
    void onCreate() override {
        const bool won = GameData::getBool("won");

        if (Entity title = find("Title"); title && title.hasComponent<TextComponent>()) {
            auto& t = title.getComponent<TextComponent>();
            t.text  = won ? "YOU WIN!" : "GAME OVER";
            t.color = won ? glm::vec4{ 0.5f, 1.f, 0.5f, 1.f } : glm::vec4{ 1.f, 0.5f, 0.5f, 1.f };
        }
        if (Entity score = find("Score"); score && score.hasComponent<TextComponent>()) {
            score.getComponent<TextComponent>().text =
                "Coins: " + std::to_string(GameData::getInt("coins")) + " / " +
                std::to_string(GameData::getInt("coinsTotal"));
        }
        if (Entity bg = find("Background"); bg && bg.hasComponent<SpriteComponent>()) {
            bg.getComponent<SpriteComponent>().color =
                won ? glm::vec4{ 0.10f, 0.20f, 0.10f, 1.f } : glm::vec4{ 0.20f, 0.08f, 0.10f, 1.f };
        }
    }

    void onUpdate(float) override {
        if (action("ui_accept").pressed()) loadScene("Menu.json", 0.6f);
    }
};

MYENGINE_REGISTER_SCRIPT(GameOverScript, "GameOver");
