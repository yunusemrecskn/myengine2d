#include "Editor/PlaySession.h"
#include "Audio/AudioEngine.h"
#include "Platform/Input.h"
#include "Core/Random.h"

PlaySession::PlaySession()
    : m_masterVolume(AudioEngine::getMasterVolume()), m_inputMap(InputMap::snapshot()) {
    // Her Oynat taze bir rastgele diziyle başlar: önceki oturumun koyduğu
    // sabit tohum taşınmaz.
    Random::reseed();
}

PlaySession::~PlaySession() {
    AudioEngine::stopAllSounds();
    AudioEngine::setPaused(false);
    AudioEngine::setMasterVolume(m_masterVolume);
    InputMap::restore(m_inputMap);
    Input::captureMouse(false);
    Random::reseed();
}

void PlaySession::setPaused(bool paused) {
    if (paused == m_paused) return;
    m_paused = paused;
    AudioEngine::setPaused(paused);
}
