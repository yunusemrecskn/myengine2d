#include "Common.h"

// ══════════════════════════════════════════════════════════════════════════════
//  Camera — oyuncuyu öne bakarak izler
//
//  Takibi motorun kendisi yapar (Kamera bileşeni → followTag "Player",
//  yumuşatma, bölüm sınırları). Bu script yalnız izleme ofsetini kaydırır:
//  koşulan yöne doğru biraz önü, hızlı düşerken aşağıyı gösterir. Işık Taşı
//  yanarken CameraFocus olayıyla bir noktaya kayıp yakınlaşır.
// ══════════════════════════════════════════════════════════════════════════════
struct CameraScript : Script {
    float lookAhead = 80.f;
    float lookDown = 90.f;

    void properties(ScriptProperties& p) override {
        p.add("lookAhead", lookAhead, 0.f, 300.f, "Koşu yönünde öne bakma (px)");
        p.add("lookDown", lookDown, 0.f, 300.f, "Düşerken aşağı bakma (px)");
    }

    glm::vec2 offset{ 0.f, 0.f };
    float baseZoom = 1.f;
    bool focusing = false;
    float focusT = 0.f;
    sf::CameraFocus focus;
    std::string followTag;

    void onCreate() override {
        if (auto* cam = tryGet<CameraComponent>()) {
            baseZoom = cam->zoom;
            followTag = cam->followTag;
        }
        on<sf::CameraFocus>([this](const sf::CameraFocus& e) {
            focus = e;
            focusing = true;
            focusT = 0.f;
        });
    }

    void onUpdate(float dt) override {
        auto* cam = tryGet<CameraComponent>();
        if (!cam) return;
        if (focusing) {
            focusT += dt;
            cam->followTag.clear();
            setGlobalPosition(sf::damp(globalPosition(), focus.point, 3.f, dt));
            cam->zoom = sf::damp(cam->zoom, focus.zoom, 2.5f, dt);
            if (focus.duration > 0.f && focusT >= focus.duration) {
                focusing = false;
                cam->followTag = followTag;
            }
            return;
        }
        const sf::PlayerState& p = sf::player();
        glm::vec2 target{ 0.f, 20.f };
        if (p.present && !p.dead) {
            const float speed = std::min(1.f, std::abs(p.velocity.x) / 270.f);
            target.x = static_cast<float>(p.facing) * lookAhead * (0.35f + 0.65f * speed);
            if (p.velocity.y < -520.f) target.y = -lookDown;
        }
        offset = sf::damp(offset, target, 2.2f, dt);
        cam->followOffset = offset;
        cam->zoom = sf::damp(cam->zoom, baseZoom, 3.f, dt);
    }
};
MYENGINE_REGISTER_SCRIPT(CameraScript, "Camera");
