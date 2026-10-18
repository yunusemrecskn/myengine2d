#include "Systems/AudioSources.h"
#include "Audio/AudioEngine.h"
#include "Scene/Scene.h"

namespace AudioSource {

bool play(AudioSourceComponent& a) {
    if (a.filePath.empty()) return false;
    auto& rt = a.runtime.ptr;
    if (!rt || AudioVoice::path(*rt) != a.filePath) {
        rt.reset();
        rt = AudioVoice::open(a.filePath);
        if (!rt) return false;
    }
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

void update(AudioSourceComponent& a) {
    if (!a.started) {
        a.started = true;
        if (a.playOnStart) play(a);
    }
    if (a.runtime.ptr) AudioVoice::setParams(*a.runtime.ptr, a.loop, a.volume);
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
