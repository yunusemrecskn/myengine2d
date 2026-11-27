#pragma once
#include <array>
#include <cstdint>
#include <string>

// ══════════════════════════════════════════════════════════════════════════════
//  Ses veri yolları (C1.4) — karıştırıcının (mixer) aygıtsız tanımları
//
//  Her ses bir yoldan geçer: müzik Müzik'ten, playSound Efekt'ten, düğme
//  tıklaması Arayüz'den, ses kaynağı bileşeni seçtiği yoldan. Bütün yollar Ana
//  yola akar. Her yolun ses düzeyi, sessiz ve solo düğmesi, iki de efekti var:
//    · alçak geçiren süzgeç — tizleri keser, ses boğuklaşır (su altı, duvar arkası)
//    · yankı — gecikmeli tekrar + geri besleme (mağara, koridor, kuyu)
//    · oda yankısı (reverb) — Freeverb (Audio/Reverb.h): sesin duvarlardan
//      sayısız yansıması; oda boyu kuyruğun uzunluğunu, miktar düzeyini verir
//      (salon, kilise, mağara). miniaudio'da böyle bir düğüm olmadığı için
//      motorun kendi DSP'si özel bir miniaudio düğümü olarak çalışır.
//
//  Ayarlar project.json'un "audio" bölümünde durur (Ayarlar > Ses); oyun
//  içinde AudioEngine::setBusVolume / setBusMuted ... ile değiştirilir.
// ══════════════════════════════════════════════════════════════════════════════
enum class AudioBus : std::uint8_t { Master, Music, SFX, UI, Ambient };
inline constexpr int kAudioBusCount = 5;

struct AudioBusSettings {
    float volume = 1.f;          // 0..2 (1 = olduğu gibi)
    bool  muted = false;
    bool  solo = false;          // bir alt yol solo ise solo olmayanlar susar (Ana yolda yok sayılır)
    float lowPassHz = 0.f;       // alçak geçiren süzgecin kesim frekansı (Hz); 0 = kapalı
    float echoDelay = 0.25f;     // yankının gecikmesi (sn; 0.02..2)
    float echoAmount = 0.f;      // yankının geri beslemesi; 0 = kapalı, en çok 0.9
    float reverbRoom = 0.6f;     // oda yankısının oda boyu (0 küçük oda … 1 mağara)
    float reverbAmount = 0.f;    // oda yankısının düzeyi; 0 = kapalı, en çok 1

    bool operator==(const AudioBusSettings& o) const {
        return volume == o.volume && muted == o.muted && solo == o.solo &&
               lowPassHz == o.lowPassHz && echoDelay == o.echoDelay && echoAmount == o.echoAmount &&
               reverbRoom == o.reverbRoom && reverbAmount == o.reverbAmount;
    }
    bool operator!=(const AudioBusSettings& o) const { return !(*this == o); }
};
using AudioMix = std::array<AudioBusSettings, kAudioBusCount>;

namespace AudioBuses {
// JSON ve script anahtarı: "master", "music", "sfx", "ui", "ambient".
const char* key(AudioBus bus);
// Editörde görünen ad: "Ana", "Müzik", "Efekt", "Arayüz", "Ortam".
const char* label(AudioBus bus);
bool parse(const std::string& key, AudioBus& out);
// Yolun duyulan düzeyi: ses düzeyi × sessiz × solo (solo yalnız alt yollar arasında).
float effectiveVolume(const AudioMix& mix, AudioBus bus);
// Alanları geçerli aralığa çeker (NaN/sonsuz → varsayılan).
AudioBusSettings sanitized(const AudioBusSettings& settings);
}

// ── 2D konumsal ses hesapları (aygıt gerekmez) ──────────────────────────────
namespace Audio2D {
// Uzaklık zayıflaması: minDistance içinde 1, maxDistance'ta ve ötesinde 0,
// arada doğrusal (Godot AudioStreamPlayer2D, attenuation = 1).
float attenuation(float distance, float minDistance, float maxDistance);
// Sağ/sol kaydırma: dinleyiciye göre yatay fark ÷ ekranın yarım genişliği
// (−1 tam sol … 1 tam sağ). Ekran kenarındaki ses tamamen o yandan gelir.
float pan(float dx, float halfWidth);
}
