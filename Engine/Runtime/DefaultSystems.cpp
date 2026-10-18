#include "Runtime/DefaultSystems.h"
#include "Scene/Scene.h"
#include "Physics/PhysicsWorld.h"
#include "Systems/AnimationSystem.h"
#include "Systems/Navigation.h"
#include "Systems/ParallaxScroll.h"
#include "Systems/ParticleSystem.h"
#include "Systems/SpriteAnimationSystem.h"
#include "Systems/UISystem.h"
#include "Gameplay/ScriptSystem.h"
#include "Systems/AudioSources.h"
#include "Systems/ChainSystem.h"

namespace Runtime {

void installDefaultSystems(Scene& scene) {
    SystemPipeline& systems = scene.systems();
    systems.clear();
    // Arayüz girdisi (fare, odak): script'ler bu karenin tıklamalarını görür.
    systems.add("ui", [](Scene& s, float) { UI::update(s); });
    // Yeni script'ler fizikten ÖNCE başlar: onCreate'te kurulan çarpışma
    // dinleyicileri sahnenin (ve yeni nesnenin) ilk temaslarını kaçırmaz.
    systems.add("scripts.start", [](Scene& s, float) { ScriptSystem::startPending(s); });
    // Zincirlerin halkaları ilk karede, fizik adımından önce kurulur.
    systems.add("chains.build", [](Scene& s, float) { ChainSystem::build(s); });
    systems.add("physics", [](Scene& s, float dt) {
        if (PhysicsWorld* world = s.getPhysicsWorld()) world->step(dt);
    });
    systems.add("chains.line", [](Scene& s, float) { ChainSystem::updateLines(s); });
    systems.add("parallax", &ParallaxScroll::update);
    systems.add("scripts.update", &ScriptSystem::update);
    // Yol bulma ajanları script'lerin bu karede verdiği hedeflere yürür.
    systems.add("navigation", &Navigation::updateAgents);
    systems.add("sprite_animation", &SpriteAnimationSystem::update);
    systems.add("particles", [](Scene& s, float dt) { ParticleSystem::update(s, dt, /*onlyPreview=*/false); });
    // Ses kaynakları: "başlangıçta çal" ve ses düzeyi.
    systems.add("audio_sources", [](Scene& s, float) {
        s.getRegistry().view<AudioSourceComponent>().each([](AudioSourceComponent& a) { AudioSource::update(a); });
    });
    // Sahne servisleri script'lerden SONRA: aynı karede kurulan bir
    // zamanlayıcı/tween hemen bir kare ilerlemiş olmasın.
    systems.add("timers", [](Scene& s, float dt) { s.timers().update(dt, &s.getRegistry()); });
    systems.add("tweens", [](Scene& s, float dt) { s.tweens().update(dt, s.getRegistry()); });
    // Animasyonlar script'lerden sonra: aynı özelliği ikisi de değiştirirse animasyon kazanır.
    systems.add("animation", &Animation::update);
    // Kamera takibi/sınırları/sarsıntısı.
    systems.add("cameras", [](Scene& s, float dt) { s.updateCameras(dt); });
    // Bu karede queueDestroy ile silinmesi istenenler.
    systems.add("destroy_queue", [](Scene& s, float) { s.flushDestroyQueue(); });
}

void useDefaultSystems() {
    Scene::setDefaultSystems(&installDefaultSystems);
    // Üstüne sahne itilen sahnenin çalan sesleri bekler.
    Scene::setCoverHandler(&AudioSource::setSceneCovered);
    // Tween'ler AnimationPlayer'ın özellik adlarını kullanır.
    TweenManager::setPropertyAccess(&Animation::getProperty, &Animation::setProperty);
}

} // namespace Runtime
