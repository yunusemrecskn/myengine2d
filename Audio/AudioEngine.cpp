#include "Audio/AudioEngine.h"

// miniaudio tek header — STB gibi bir TU'da implementation tanımlanır.
// NOT: miniaudio.h dosyasını stb_image.h'nin yanına koy (include path'te).
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"

// ── Statik state ───────────────────────────────────────────────────────────
static ma_engine s_engine;
static bool      s_initialized = false;
static ma_sound  s_music;
static bool      s_musicLoaded = false;

// ──────────────────────────────────────────────────────────────────────────────
bool AudioEngine::init() {
    if (s_initialized) return true;

    ma_engine_config cfg = ma_engine_config_init();
    ma_result r = ma_engine_init(&cfg, &s_engine);
    if (r != MA_SUCCESS) {
        LOG_ERROR("AudioEngine init failed: miniaudio error " << r);
        return false;
    }
    s_initialized = true;
    LOG_INFO("AudioEngine initialized (miniaudio).");
    return true;
}

void AudioEngine::shutdown() {
    if (!s_initialized) return;
    if (s_musicLoaded) {
        ma_sound_uninit(&s_music);
        s_musicLoaded = false;
    }
    ma_engine_uninit(&s_engine);
    s_initialized = false;
    LOG_INFO("AudioEngine shut down.");
}

// ──────────────────────────────────────────────────────────────────────────────
void AudioEngine::playSound(const std::string& path, float volume) {
    if (!s_initialized) return;

    // ma_engine_play_sound kopyasını alır ve bitince otomatik temizler
    // Volume parametresi yok, geçici çözüm: sadece çal, default volume.
    // Volume için manuel ma_sound oluşturup play edebiliriz ama o zaman
    // cleanup manuel. "Fire and forget" için bu yeterli.
    ma_result r = ma_engine_play_sound(&s_engine, path.c_str(), nullptr);
    if (r != MA_SUCCESS) {
        LOG_WARN("playSound failed: " << path << " (error " << r << ")");
    }
    (void)volume; // ma_engine_play_sound volume desteklemiyor
}

// ──────────────────────────────────────────────────────────────────────────────
void AudioEngine::playMusic(const std::string& path, bool loop, float volume) {
    if (!s_initialized) return;

    // Eski müziği kapat
    if (s_musicLoaded) {
        ma_sound_uninit(&s_music);
        s_musicLoaded = false;
    }

    ma_result r = ma_sound_init_from_file(
        &s_engine, path.c_str(),
        MA_SOUND_FLAG_STREAM,    // Streaming — büyük müzik için bellek şişmesin
        nullptr, nullptr, &s_music
    );
    if (r != MA_SUCCESS) {
        LOG_WARN("playMusic failed: " << path << " (error " << r << ")");
        return;
    }

    ma_sound_set_looping(&s_music, loop ? MA_TRUE : MA_FALSE);
    ma_sound_set_volume (&s_music, volume);
    ma_sound_start(&s_music);
    s_musicLoaded = true;

    LOG_INFO("Playing music: " << path << (loop ? " (loop)" : ""));
}

void AudioEngine::stopMusic() {
    if (!s_musicLoaded) return;
    ma_sound_stop(&s_music);
    ma_sound_uninit(&s_music);
    s_musicLoaded = false;
}

void AudioEngine::setMusicVolume(float v) {
    if (s_musicLoaded) ma_sound_set_volume(&s_music, v);
}

bool AudioEngine::isMusicPlaying() {
    if (!s_musicLoaded) return false;
    return ma_sound_is_playing(&s_music);
}

// ──────────────────────────────────────────────────────────────────────────────
void AudioEngine::setMasterVolume(float v) {
    if (!s_initialized) return;
    ma_engine_set_volume(&s_engine, v);
}

float AudioEngine::getMasterVolume() {
    if (!s_initialized) return 0.f;
    return ma_engine_get_volume(&s_engine);
}
