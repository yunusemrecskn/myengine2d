#pragma once

class Scene;
struct AudioSourceComponent;

// ══════════════════════════════════════════════════════════════════════════════
//  Ses kaynağı bileşeni (AudioSourceComponent) — nesneye bağlı ses
//
//  Sahnenin "audio_sources" sistemi her kare update çağırır: playOnStart'ı
//  başlatır, ses düzeyini uygular. Script'ler Script::playAudio / stopAudio
//  kullanır. Çalan ses, ses katmanının bileşensiz kanalıdır (AudioVoice).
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
// Kare başına: playOnStart ve ses düzeyi.
void update(AudioSourceComponent& source);
// Sahne örtülünce (üstüne sahne itildi) o an çalan kaynakları bekletir, açılınca
// yalnız onları sürdürür. Scene::setCovered kancası (Runtime/DefaultSystems kurar).
void setSceneCovered(Scene& scene, bool covered);
}
