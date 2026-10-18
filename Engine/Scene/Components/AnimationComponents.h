#pragma once
#include <glm/glm.hpp>
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  AnimationPlayer — anahtar kareli animasyon (Godot AnimationPlayer karşılığı)
//
//  Bir nesnede birden çok animasyon ("yuru", "zipla", "kapi_acil") bulunur.
//  Her animasyonun iz'leri vardır; iz, hedef nesnenin (oynatıcının kendisi ya
//  da adla bulunan bir çocuğu: "Kol/El") bir özelliğini zamanla değiştirir:
//  konum, açı, ölçek, renk, sprite karesi, ışık, arayüz, shader parametresi...
//  Anahtarlar arası geçiş eğrisi anahtarın kendisindedir (bir sonrakine doğru).
//
//  Olay iz'i özellik değiştirmez: zamanı gelince AnimationEvent yayar
//  (adım sesi, vuruş anı). "ses:dosya.wav" adlı olay sesi doğrudan çalar.
//
//  Özellik adları ve tipleri Systems/AnimationSystem.h'dadır.
// ══════════════════════════════════════════════════════════════════════════════

enum class AnimEase : std::uint8_t {
    Linear,
    In,       // yavaş başlar
    Out,      // yavaş biter
    InOut,
    Step,     // atlama: bir sonraki anahtara kadar aynı değer
    Back,     // hafif aşıp geri gelir
    Bounce,   // sekerek oturur
};

enum class AnimLoop : std::uint8_t { None, Loop, PingPong };

struct AnimKey {
    float       time = 0.f;
    glm::vec4   value{ 0.f };     // tipe göre x / xy / xyzw (bool, tamsayı: x)
    AnimEase    ease = AnimEase::Linear;
    std::string name;             // olay iz'inde olayın adı
};

struct AnimTrack {
    std::string target;           // "" = oynatıcının nesnesi; "Kol/El" = çocuk yolu
    std::string property;         // "position", "sprite.color", "shader:parlaklik"...
    bool        events = false;   // olay iz'i (property kullanılmaz)
    bool        enabled = true;
    std::vector<AnimKey> keys;    // zamana göre sıralı

    void sortKeys() {
        std::stable_sort(keys.begin(), keys.end(),
                         [](const AnimKey& a, const AnimKey& b) { return a.time < b.time; });
    }
};

struct AnimationClip {
    std::string name = "yeni";
    float       length = 1.f;     // saniye
    AnimLoop    loop = AnimLoop::None;
    std::vector<AnimTrack> tracks;
};

struct AnimationPlayerComponent {
    std::vector<AnimationClip> animations;
    std::string autoplay;         // sahne açılınca çalan animasyon (boşsa yok)
    float       speed = 1.f;

    // Çalışma zamanı
    int   current = -1;           // animations içindeki sıra; -1 = yok
    float time = 0.f;
    bool  playing = false;
    bool  backwards = false;      // ileri-geri modunda dönüş yolu
    bool  started = false;        // autoplay bir kez denendi
    bool  fresh = false;          // yeni başladı: 0. saniyedeki olaylar da yayılır

    int find(const std::string& name) const {
        for (size_t i = 0; i < animations.size(); ++i)
            if (animations[i].name == name) return static_cast<int>(i);
        return -1;
    }
    const AnimationClip* currentClip() const {
        return current >= 0 && current < static_cast<int>(animations.size()) ? &animations[current] : nullptr;
    }
};
