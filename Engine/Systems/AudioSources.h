#pragma once
#include <glm/vec2.hpp>

class Scene;
struct AudioSourceComponent;

// ══════════════════════════════════════════════════════════════════════════════
//  Ses kaynağı bileşeni (AudioSourceComponent) — nesneye bağlı ses
//
//  Sahnenin "audio_sources" sistemi her kare updateScene çağırır: dinleyiciyi
//  birincil kameraya koyar, playOnStart'ı başlatır, ses düzeyini, veri yolunu
//  ve konumu uygular. Script'ler Script::playAudio / stopAudio kullanır. Çalan
//  ses, ses katmanının bileşensiz kanalıdır (AudioVoice).
// ══════════════════════════════════════════════════════════════════════════════
namespace AudioSource {
// Baştan çalar (dosya değiştiyse yeniden açar). Açılamazsa false.
bool play(AudioSourceComponent& source);
void stop(AudioSourceComponent& source);
// Çalıyorsa durdurur; resume kaldığı yerden sürdürür. Çalmayan kaynakta pause bir şey yapmaz.
void pause(AudioSourceComponent& source);
void resume(AudioSourceComponent& source);
bool isPaused(const AudioSourceComponent& source);
// Duraklatılmış motorda donmuş ses de çalıyor sayılır; pause ile bekleyen sayılmaz.
bool isPlaying(const AudioSourceComponent& source);
// Kare başına: playOnStart, ses düzeyi, veri yolu ve (konumsalsa) dünya konumu.
void update(AudioSourceComponent& source, glm::vec2 worldPosition);
// Sahnenin bütün kaynakları + dinleyici (birincil kamera). "audio_sources" sistemi.
void updateScene(Scene& scene);
// Sahne örtülünce (üstüne sahne itildi) o an çalan kaynakları bekletir, açılınca
// yalnız onları sürdürür. Scene::setCovered kancası (Runtime/DefaultSystems kurar).
void setSceneCovered(Scene& scene, bool covered);
}
