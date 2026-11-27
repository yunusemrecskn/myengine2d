#pragma once
#include <string>
#include <unordered_map>
#include <memory>
#include <glm/vec2.hpp>
#include "Core/Types.h"
#include "Audio/AudioMix.h"

// miniaudio forward declarations — header'ı .cpp'de include edeceğiz
struct ma_engine;
struct ma_sound;

// ══════════════════════════════════════════════════════════════════════════════
//  Audio Engine — miniaudio sarmalayıcı
//  Global ses motoru: müzik, efektler, ses kanalları, veri yolları (C1.4) ve
//  2D konumsal ses.
//
//  Kullanım:
//    AudioEngine::init();
//    AudioEngine::playSound("jump.wav");            // tek seferlik (Efekt yolu)
//    AudioEngine::playSoundAt("boom.wav", pos);     // kameraya uzaklığına göre
//    AudioEngine::playMusic("bgm.mp3", true);       // loop'lu müzik (Müzik yolu)
//    AudioEngine::setBusVolume(AudioBus::Music, 0.5f);
// ══════════════════════════════════════════════════════════════════════════════

class SessionScope;

class AudioEngine {
public:
    static bool init();
    static void shutdown();

    // ── Tek seferlik SFX ─────────────────────────────────────────────────
    // "Fire and forget" — ses çalınır, biter, otomatik temizlenir.
    static void playSound(const std::string& path, float volume = 1.f, AudioBus bus = AudioBus::SFX);
    // Dünyadaki bir noktadan: dinleyiciye (kamera) uzaklığına göre kısılır ve
    // sağa/sola kayar (Audio2D). Dinleyici yoksa playSound gibi çalar.
    static void playSoundAt(const std::string& path, glm::vec2 position, float volume = 1.f,
                            AudioBus bus = AudioBus::SFX, float minDistance = 100.f,
                            float maxDistance = 1000.f);

    // ── Müzik / uzun ses ─────────────────────────────────────────────────
    // Bir seferde tek müzik çalar. Yeni müzik başlayınca eski durur.
    static void playMusic(const std::string& path, bool loop = true, float volume = 1.f);
    static void stopMusic();
    static void setMusicVolume(float v);
    static bool isMusicPlaying();

    // ── Global kontrol ───────────────────────────────────────────────────
    // Ana yolun ses düzeyi (setBusVolume(AudioBus::Master, v) ile aynı).
    static void  setMasterVolume(float v);
    static float getMasterVolume();

    // ── Veri yolları (Audio/AudioMix.h) ──────────────────────────────────
    // Ayarlar ses aygıtı olmadan da saklanır; aygıt açılınca uygulanır.
    static void  setBusVolume(AudioBus bus, float volume);
    static float busVolume(AudioBus bus);
    static void  setBusMuted(AudioBus bus, bool muted);
    static bool  isBusMuted(AudioBus bus);
    static void  setBusSolo(AudioBus bus, bool solo);
    static bool  isBusSolo(AudioBus bus);
    // Alçak geçiren süzgeç: kesim frekansı (Hz); 0 kapatır.
    static void  setBusLowPass(AudioBus bus, float cutoffHz);
    // Yankı: gecikme (sn) ve geri besleme (0 kapatır, en çok 0.9).
    static void  setBusEcho(AudioBus bus, float delaySeconds, float amount);
    // Oda yankısı (reverb): oda boyu 0..1 ve düzey (0 kapatır, en çok 1).
    static void  setBusReverb(AudioBus bus, float room, float amount);
    static AudioBusSettings busSettings(AudioBus bus);
    static void  setBusSettings(AudioBus bus, const AudioBusSettings& settings);
    // Bütün yollar birden (proje ayarı, oturum geri yüklemesi).
    static AudioMix mix();
    static void  applyMix(const AudioMix& mix);

    // ── 2D dinleyici ─────────────────────────────────────────────────────
    // Konumsal seslerin duyulduğu nokta (sahnenin birincil kamerası; ses
    // kaynakları sistemi her kare yazar) ve ekranın yarım genişliği (dünya px).
    static void  setListener(glm::vec2 position, float halfWidth);
    static void  clearListener();
    static bool  hasListener();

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

    // Oyun oturumu (Runtime/GameSession): oturum duraklatılmamış başlar.
    // Bitince oyunun başlattığı bütün sesler susar, duraklatma kalkar; yolların
    // ayarları ve dinleyici oturumdan önceki haline döner.
    static SessionScope beginSession();

    // Dosyanın süresi (saniye); okunamıyor ya da çözülemiyorsa -1. Ses
    // cihazı gerekmez (editör dosyayı denetlemek için kullanır). WAV, MP3,
    // FLAC ve OGG Vorbis çözülür.
    static float duration(const std::string& path);
};

// ── Ses kanalı (bir nesnenin akışlı, döngüye alınabilir sesi) ───────────────
// Ses katmanı bileşen bilmez: AudioSourceComponent'i Systems/AudioSources bu
// kanallarla çalar. Son sahibi bırakınca ses durur; motor kapanırken hâlâ
// yaşayanlar kapatılır. AudioEngine::setPaused kanalları da bekletir.
struct AudioSourceRuntime;
namespace AudioVoice {
// Dosyayı akış olarak açar (uzun ortam sesleri belleğe tümüyle açılmaz).
// Motor kapalıysa ya da dosya açılamazsa nullptr.
std::shared_ptr<AudioSourceRuntime> open(const std::string& path, AudioBus bus = AudioBus::SFX);
const std::string& path(const AudioSourceRuntime& voice);
// Çalarken de değiştirilebilir: ses kaldığı yerden yeni yoldan akar.
void setBus(AudioSourceRuntime& voice, AudioBus bus);
void play(AudioSourceRuntime& voice, bool loop, float volume);   // baştan
void stop(AudioSourceRuntime& voice);
// Çalıyorsa durdurur; resume kaldığı yerden sürdürür. Çalmayan kanalda pause bir şey yapmaz.
void pause(AudioSourceRuntime& voice);
void resume(AudioSourceRuntime& voice);
bool isPaused(const AudioSourceRuntime& voice);
// Duraklatılmış motorda donmuş ses de çalıyor sayılır; pause ile bekleyen sayılmaz.
bool isPlaying(const AudioSourceRuntime& voice);
void setParams(AudioSourceRuntime& voice, bool loop, float volume);
// Konumsal kanal: dinleyiciye uzaklığa göre kısılır ve kayar. clearPosition
// kanalı yeniden konumsuz (ortada, tam düzeyde) yapar.
void setPosition(AudioSourceRuntime& voice, glm::vec2 position, float minDistance, float maxDistance);
void clearPosition(AudioSourceRuntime& voice);
// Konum ve dinleyiciden çıkan kazanç (0..1); konumsuz kanalda 1 (testler için).
float spatialGain(const AudioSourceRuntime& voice);
}
