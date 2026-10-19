#include "Runtime/GameSession.h"
#include "Runtime/SceneManager.h"
#include "Audio/AudioEngine.h"
#include "Platform/Input.h"
#include "Platform/InputMap.h"
#include "Scene/GameData.h"
#include "Scene/PlayerInput.h"
#include "Core/Localization.h"
#include "Core/Random.h"

GameSession::GameSession(const Options& options) {
    m_scopes.reserve(8);
    m_scopes.push_back(Random::beginSession());
    m_scopes.push_back(GameData::beginSession(options.saveDirectory));
    m_scopes.push_back(Localization::beginSession());
    m_scopes.push_back(InputMap::beginSession());
    m_scopes.push_back(PlayerInput::beginSession());   // oyuncunun tuş ayarları (kayıt klasöründen)
    m_scopes.push_back(Input::beginSession());
    m_scopes.push_back(AudioEngine::beginSession());
    m_scopes.push_back(SceneManager::beginSession());   // ilk bitirilen
}

GameSession::~GameSession() { end(); }

void GameSession::end() {
    // Ters sırayla: sahneler oturumun sesleri ve verisi hâlâ yerindeyken kapanır.
    for (auto it = m_scopes.rbegin(); it != m_scopes.rend(); ++it) it->end();
    m_scopes.clear();
    m_paused = false;
}

void GameSession::setPaused(bool paused) {
    if (paused == m_paused || !active()) return;
    m_paused = paused;
    AudioEngine::setPaused(paused);
}
