#include <Engine.h>
#include <cmath>

// ══════════════════════════════════════════════════════════════════════════════
//  MenuLogoScript — Menü logosu nabız (pulse) animasyonu
//
//  Tween easing kütüphanesini kullanır: ham sin yerine easeInOutSine ile
//  daha yumuşak bir nabız. (Tween kütüphanesinin canlı kullanım örneği.)
// ══════════════════════════════════════════════════════════════════════════════
struct MenuLogoScript : NativeScriptComponent::ScriptBase {
    float t = 0.f;

    void onUpdate(float dt) override {
        t += dt;
        // 0..1 arası ileri-geri salınan bir faz üret, easing uygula
        float phase = (std::sin(t * 3.f) + 1.f) * 0.5f;        // 0..1
        float eased = Tween::easeInOutQuad(phase);             // yumuşatılmış
        float s = Tween::lerp(0.94f, 1.10f, eased);            // ölçek aralığı
        auto& tr = registry->get<TransformComponent>(entity);
        tr.scale = { s, s, 1.f };
    }
};

// Motor bu satır sayesinde script'i kendisi tanır; başka hiçbir yere
// kayıt eklemek gerekmez.
MYENGINE_REGISTER_SCRIPT(MenuLogoScript, "MenuLogo");
