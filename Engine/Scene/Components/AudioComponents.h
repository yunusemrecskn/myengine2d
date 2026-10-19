#pragma once
// Ses kaynağı bileşenleri. Toplayıcı: Scene/Components/Components.h
#include <glm/glm.hpp>
#include <string>
#include <vector>
#include <cstdint>
#include <memory>
#include "Audio/AudioMix.h"

// ─── AudioSource: Ses oynatma bileşeni ───────────────────────────────────
//  Nesneye bağlı ses (ortam sesi, makine uğultusu, şelale...). playOnStart
//  açıksa sahne başlayınca çalar; script playAudio()/stopAudio() ile yönetir.
//  Ses düzeyi her kare uygulanır (animasyonun "Ses düzeyi" izi de çalışır).
//  Nesne silinince sesi de durur. Ses seçilen veri yolundan akar (C1.4);
//  konumsal ise kameraya uzaklığına göre kısılır ve sağa/sola kayar.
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
    AudioBus    bus = AudioBus::SFX;   // hangi veri yolundan (Ayarlar > Ses)
    // 2D konumsal ses: minDistance içinde tam düzey, maxDistance'ta sessiz (px).
    bool        positional = false;
    float       minDistance = 100.f;
    float       maxDistance = 1000.f;

    bool started = false;              // çalışma zamanı: playOnStart denendi
    bool coverPaused = false;          // çalışma zamanı: sahne örtülünce bekletildi
    mutable AudioSourceSlot runtime;   // çalışma zamanı: miniaudio sesi
};
