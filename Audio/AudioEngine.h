#pragma once
#include <string>
#include <unordered_map>
#include <memory>
#include "Core/Types.h"

// miniaudio forward declarations — header'ı .cpp'de include edeceğiz
struct ma_engine;
struct ma_sound;

// ══════════════════════════════════════════════════════════════════════════════
//  Audio Engine — miniaudio sarmalayıcı
//  Global ses motoru: müzik, SFX, 3D ses destekler.
//
//  Kullanım:
//    AudioEngine::init();
//    AudioEngine::playSound("jump.wav");            // tek seferlik
//    AudioEngine::playMusic("bgm.mp3", true);       // loop'lu müzik
//    AudioEngine::setMasterVolume(0.5f);
// ══════════════════════════════════════════════════════════════════════════════

class AudioEngine {
public:
    static bool init();
    static void shutdown();

    // ── Tek seferlik SFX ─────────────────────────────────────────────────
    // "Fire and forget" — ses çalınır, biter, otomatik temizlenir.
    static void playSound(const std::string& path, float volume = 1.f);

    // ── Müzik / uzun ses ─────────────────────────────────────────────────
    // Bir seferde tek müzik çalar. Yeni müzik başlayınca eski durur.
    static void playMusic(const std::string& path, bool loop = true, float volume = 1.f);
    static void stopMusic();
    static void setMusicVolume(float v);
    static bool isMusicPlaying();

    // ── Global kontrol ───────────────────────────────────────────────────
    static void  setMasterVolume(float v);
    static float getMasterVolume();
};
