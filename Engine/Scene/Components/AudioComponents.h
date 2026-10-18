#pragma once
// Ses kaynağı bileşenleri. Toplayıcı: Scene/Components/Components.h
#include <glm/glm.hpp>
#include <string>
#include <vector>
#include <cstdint>
#include <memory>

// ─── AudioSource: Ses oynatma bileşeni ───────────────────────────────────
//  Nesneye bağlı ses (ortam sesi, makine uğultusu, şelale...). playOnStart
//  açıksa sahne başlayınca çalar; script playAudio()/stopAudio() ile yönetir.
//  Ses düzeyi her kare uygulanır (animasyonun "Ses düzeyi" izi de çalışır).
//  Nesne silinince sesi de durur.
struct AudioSourceRuntime;   // Audio/AudioEngine.cpp (ses kanalı, AudioVoice)
// Çalışma zamanı sesi: serileştirilmez, kopyalanmaz (ShaderMaterialSlot gibi);
// son sahibi gidince ses durur ve bırakılır.
struct AudioSourceSlot {
    std::shared_ptr<AudioSourceRuntime> ptr;
    AudioSourceSlot() = default;
    AudioSourceSlot(const AudioSourceSlot&) {}
    AudioSourceSlot& operator=(const AudioSourceSlot&) { ptr.reset(); return *this; }
    AudioSourceSlot(AudioSourceSlot&&) noexcept = default;
    AudioSourceSlot& operator=(AudioSourceSlot&&) noexcept = default;
};

struct AudioSourceComponent {
    std::string filePath;
    float       volume = 1.f;
    bool        loop = false;
    bool        playOnStart = false;

    bool started = false;              // çalışma zamanı: playOnStart denendi
    bool coverPaused = false;          // çalışma zamanı: sahne örtülünce bekletildi
    mutable AudioSourceSlot runtime;   // çalışma zamanı: miniaudio sesi
};
