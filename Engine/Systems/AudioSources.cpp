#include "Systems/AudioSources.h"
#include "Audio/AudioEngine.h"
#include "Scene/Scene.h"
#include "Scene/Hierarchy.h"
#include "Platform/Input.h"
#include <algorithm>

namespace AudioSource {

bool play(AudioSourceComponent& a) {
    if (a.filePath.empty()) return false;
    auto& rt = a.runtime.ptr;
    if (!rt || AudioVoice::path(*rt) != a.filePath) {
        rt.reset();
        rt = AudioVoice::open(a.filePath, a.bus);
        if (!rt) return false;
    }
    AudioVoice::setBus(*rt, a.bus);
    AudioVoice::play(*rt, a.loop, a.volume);
    return true;
}

void stop(AudioSourceComponent& a) {
    if (a.runtime.ptr) AudioVoice::stop(*a.runtime.ptr);
}

void pause(AudioSourceComponent& a) {
    if (a.runtime.ptr) AudioVoice::pause(*a.runtime.ptr);
}

void resume(AudioSourceComponent& a) {
    if (a.runtime.ptr) AudioVoice::resume(*a.runtime.ptr);
}

bool isPaused(const AudioSourceComponent& a) {
    return a.runtime.ptr && AudioVoice::isPaused(*a.runtime.ptr);
}

bool isPlaying(const AudioSourceComponent& a) {
    return a.runtime.ptr && AudioVoice::isPlaying(*a.runtime.ptr);
}

void update(AudioSourceComponent& a, glm::vec2 worldPosition) {
    // Konum sesten önce: playOnStart ilk karede doğru düzeyde başlasın.
    auto place = [&] {
        if (!a.runtime.ptr) return;
        if (a.positional) AudioVoice::setPosition(*a.runtime.ptr, worldPosition, a.minDistance, a.maxDistance);
        else AudioVoice::clearPosition(*a.runtime.ptr);
    };
    if (!a.started) {
        a.started = true;
        if (a.playOnStart && a.positional && !a.filePath.empty()) {
            a.runtime.ptr = AudioVoice::open(a.filePath, a.bus);
            place();
        }
        if (a.playOnStart) play(a);
    }
    if (!a.runtime.ptr) return;
    AudioVoice::setBus(*a.runtime.ptr, a.bus);
    place();
    AudioVoice::setParams(*a.runtime.ptr, a.loop, a.volume);
}

void updateScene(Scene& scene) {
    entt::registry& reg = scene.getRegistry();
    // Dinleyici: birincil kamera (yoksa önceki dinleyici kalır; üstteki
    // kamerasız arayüz sahnesi alttakinin dinleyicisini silmesin).
    if (const entt::entity cam = scene.getPrimaryCamera(); cam != entt::null) {
        const float zoom = std::max(0.01f, reg.get<CameraComponent>(cam).zoom);
        const glm::vec2 view = Input::getGameViewSize();
        AudioEngine::setListener(Hierarchy::world(reg, cam).position, view.x * 0.5f / zoom);
    }
    // Kapalı ya da donuk nesnenin sesi kendiliğinden başlamaz (C1.1).
    reg.view<AudioSourceComponent>(entt::exclude<DisabledTag, FrozenTag>).each(
        [&](entt::entity e, AudioSourceComponent& a) {
            update(a, a.positional ? Hierarchy::world(reg, e).position : glm::vec2(0.f));
        });
}

void setSceneCovered(Scene& scene, bool covered) {
    scene.getRegistry().view<AudioSourceComponent>().each([covered](AudioSourceComponent& a) {
        if (covered) {
            // Yalnız o an çalanlar bekletilir: zaten susmuş ya da script'in kendi
            // duraklattığı ses, sahne açılınca kendiliğinden başlamaz.
            a.coverPaused = false;
            if (!isPlaying(a)) return;
            pause(a);
            a.coverPaused = isPaused(a);
        } else if (a.coverPaused) {
            a.coverPaused = false;
            resume(a);
        }
    });
}

} // namespace AudioSource
