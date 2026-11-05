#include "Runtime/DefaultSystems.h"
#include "Scene/Scene.h"
#include "Physics/PhysicsWorld.h"
#include "Systems/AnimationSystem.h"
#include "Systems/AnimationTree.h"
#include "Systems/Navigation.h"
#include "Systems/ParallaxScroll.h"
#include "Systems/ParticleSystem.h"
#include "Systems/SpriteAnimationSystem.h"
#include "Systems/UISystem.h"
#include "Gameplay/ScriptSystem.h"
#include "Systems/AudioSources.h"
#include "Systems/ChainSystem.h"
#include "Systems/PathFollow.h"
#include "Systems/Persist.h"

namespace Runtime {

void installDefaultSystems(Scene& scene) {
    SystemPipeline& systems = scene.systems();
    systems.clear();
    // Etkin/görünür/işleme modu etiketleri (C1.1): sonraki sistemler bunlara bakar.
    systems.add("states", [](Scene& s, float) { s.refreshEntityStates(); });
    // Kalıcı nesneler (C1.12): kayıttaki durum script'ler başlamadan uygulanır.
    systems.add("persist", &Persist::update);
    // Arayüz girdisi (fare, odak): script'ler bu karenin tıklamalarını görür.
    systems.add("ui", [](Scene& s, float) { UI::update(s); });
    // Yeni script'ler fizikten ÖNCE başlar: onCreate'te kurulan çarpışma
    // dinleyicileri sahnenin (ve yeni nesnenin) ilk temaslarını kaçırmaz.
    systems.add("scripts.start", [](Scene& s, float) { ScriptSystem::startPending(s); });
    // Zincirlerin halkaları ilk karede, fizik adımından önce kurulur.
    systems.add("chains.build", [](Scene& s, float) { ChainSystem::build(s); });
    // Yol takipçileri fizikten önce: yolu izleyen kinematik platform bu adımda
    // hız kazanır ve üstündekini taşır.
    systems.add("paths", &PathFollow::update);
    systems.add("physics", [](Scene& s, float dt) {
        // Oyun duraklatıldıysa dünya ilerlemez (gövdeler yerinde bekler).
        if (PhysicsWorld* world = s.getPhysicsWorld(); world && !s.isPaused()) world->step(dt);
    });
    systems.add("chains.line", [](Scene& s, float) { ChainSystem::updateLines(s); });
    systems.add("parallax", &ParallaxScroll::update);
    systems.add("scripts.update", &ScriptSystem::update);
    // Yol bulma ajanları script'lerin bu karede verdiği hedeflere yürür.
    systems.add("navigation", &Navigation::updateAgents);
    // Animasyon durum makineleri: script'lerin bu karede yazdığı parametrelerle
    // geçişler; yeni durumun animasyonu aşağıdaki sistemlerde aynı karede oynar.
    systems.add("animation_tree", &AnimationTree::update);
    systems.addPrepared("sprite_animation",
        {{"AssetManager"}, {"SpriteAnimationComponent", "SpriteComponent"}},
        &SpriteAnimationSystem::prepare);
    systems.addPrepared("particles",
        {{"TransformComponent", "RelationshipComponent"}, {"ParticleEmitterComponent", "GPUParticlesComponent"}},
        [](Scene& s,float dt) { return ParticleSystem::prepare(s,dt,false); });
    // Ses kaynakları: "başlangıçta çal", ses düzeyi, veri yolu, konum; dinleyici = kamera.
    systems.add("audio_sources", [](Scene& s, float) { AudioSource::updateScene(s); });
    // Sahne servisleri script'lerden SONRA: aynı karede kurulan bir
    // zamanlayıcı/tween hemen bir kare ilerlemiş olmasın.
    systems.add("timers", [](Scene& s, float dt) { s.timers().update(dt, &s.getRegistry()); });
    systems.add("tweens", [](Scene& s, float dt) { s.tweens().update(dt, s.getRegistry()); });
    // Animasyonlar script'lerden sonra: aynı özelliği ikisi de değiştirirse animasyon kazanır.
    systems.add("animation", &Animation::update);
    // Çapraz geçiş ve 1D karışım: uygulanmış değerlerin üstüne ikinci animasyon.
    systems.add("animation_tree.blend", &AnimationTree::blend);
    // Script'lerin onLateUpdate'i: hareket ve animasyon bitti, kamera henüz değil.
    systems.add("scripts.late", &ScriptSystem::lateUpdate);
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
    // Sabit fizik adımından önce script'lerin onFixedUpdate'i (C1.2).
    PhysicsWorld::setSubstepHook(&ScriptSystem::fixedUpdate);
    // Kamera takibi interpolasyonlu fizik pozunu izler (titremesin).
    Scene::setRenderPoseProvider([](Scene& scene, entt::entity e, glm::vec2& out) {
        glm::vec3 pose;
        PhysicsWorld* world = scene.getPhysicsWorld();
        if (!world || !world->renderPose(e, pose)) return false;
        out = { pose.x, pose.y };
        return true;
    });
}

} // namespace Runtime
