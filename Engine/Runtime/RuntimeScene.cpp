#include "Runtime/RuntimeScene.h"
#include "Scene/SceneSerializer.h"
#include "SceneRender/TilemapRenderer.h"
#include "Audio/AudioEngine.h"
#include "Core/Types.h"
#include <filesystem>

namespace {
bool g_musicEnabled = true;
}

void RuntimeScene::setMusicEnabled(bool enabled) { g_musicEnabled = enabled; }
bool RuntimeScene::musicEnabled() { return g_musicEnabled; }

RuntimeScene::RuntimeScene(std::string path, bool applyMusic)
    : Scene(std::filesystem::path(path).stem().string()), m_path(std::move(path)),
      m_applyMusic(applyMusic) {
    if (!SceneSerializer::deserialize(*this, m_path)) {
        LOG_ERROR("Sahne yüklenemedi: " << m_path);
        return;
    }
    // Sahnenin adı dosya adıdır ("level1", "GameOver"); dosyanın içindeki ad
    // editörden kalma olabilir. Script'ler world().getName() ile güvenle sorar.
    setName(std::filesystem::path(m_path).stem().string());

    // Tilemap dolu hücreleri → birleşik statik collider'lar. enablePhysics'ten
    // ÖNCE: üretilen gövdeler de fizik dünyasına katılsın.
    TilemapRenderer::generateColliders(*this);
    enablePhysics(settings().gravity);

    m_loaded = true;
}

void RuntimeScene::activate() {
    if (m_activated || !m_loaded) return;
    m_activated = true;
    if (m_applyMusic && g_musicEnabled) {
        if (!settings().music.empty())
            AudioEngine::playMusic(settings().music, true, settings().musicVolume);
        else
            AudioEngine::stopMusic();
    }
}
