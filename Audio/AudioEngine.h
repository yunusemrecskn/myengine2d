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

    // Çalan tek seferlik ses sayısı (testler ve istatistik için).
    static int   activeOneShots();

    // Tek seferlik sesleri, müziği ve ses kaynaklarını susturur (editör
    // Durdur'da: oyunun başlattığı hiçbir ses düzenlemeye taşınmaz).
    static void  stopAllSounds();

    // Bütün sesi dondurur / sürdürür (editörün Duraklat düğmesi). Yalnız o an
    // çalanlar durur ve sürdürülünce kaldıkları yerden devam eder. Duraklatma
    // sürerken başlatılan sesler (tek kare ilerletme) normal çalar.
    static void  setPaused(bool paused);
    static bool  isPaused();

    // Dosyanın süresi (saniye); okunamıyor ya da çözülemiyorsa -1. Ses
    // cihazı gerekmez (editör dosyayı denetlemek için kullanır). WAV, MP3,
    // FLAC ve OGG Vorbis çözülür.
    static float duration(const std::string& path);
};

// ── Ses kaynağı bileşeni (AudioSourceComponent) ──────────────────────────────
// Scene::onUpdate her kare update çağırır: playOnStart'ı başlatır, ses düzeyini
// uygular. Script'ler Script::playAudio / stopAudio kullanır.
struct AudioSourceComponent;
namespace AudioSource {
// Baştan çalar (dosya değiştiyse yeniden açar). Açılamazsa false.
bool play(AudioSourceComponent& source);
void stop(AudioSourceComponent& source);
// Çalıyorsa durdurur; resume kaldığı yerden sürdürür (üstüne sahne itilince
// alttaki sahnenin sesleri böyle bekler). Çalmayan kaynakta pause bir şey yapmaz.
void pause(AudioSourceComponent& source);
void resume(AudioSourceComponent& source);
bool isPaused(const AudioSourceComponent& source);
// Duraklatılmış motorda donmuş ses de çalıyor sayılır; pause ile bekleyen sayılmaz.
bool isPlaying(const AudioSourceComponent& source);
// Kare başına: playOnStart ve ses düzeyi.
void update(AudioSourceComponent& source);
}
