#pragma once
#include "Renderer/RHI/RHITypes.h"
#include <glm/glm.hpp>
#include <cstdint>
#include <memory>
#include <string>

// ══════════════════════════════════════════════════════════════════════════════
//  GPU parçacıkları (Godot GPUParticles2D karşılığı)
//
//  CPU'daki Parçacık Yayıcı her parçacığı her kare yeniden hesaplar; bu bileşen
//  ise parçacıkları GPU'da kalıcı bir tamponda tutar ve konum, renk, boyut ve
//  dönüşü köşe shader'ında zamandan hesaplar (Systems/GPUParticles). Kare
//  başına CPU işi neredeyse yoktur: on binlerce parçacık (yağmur, kar, büyü,
//  patlama) tek çizimle.
//
//  Her parçacığın doğuş zamanı ve rastgele değerleri sırasından ve tur
//  numarasından türer; yaşam bitince yeni turda başka yönde doğar. Bu yüzden
//  parçacıklar yayıcının yerel uzayındadır: yayıcı hareket edince birlikte
//  hareket ederler (iz bırakan duman için CPU yayıcısı uygundur).
// ══════════════════════════════════════════════════════════════════════════════
struct GPUParticlesRuntime;   // tampon + materyal (Systems/GPUParticles.cpp)

struct GPUParticlesComponent {
    enum class Shape : std::uint8_t { Point, Circle, Box };

    bool  emitting = true;
    int   amount = 2000;              // aynı anda en çok parçacık
    float lifetime = 1.5f;            // saniye
    float explosiveness = 0.f;        // 0 = sürekli akış, 1 = hepsi aynı anda
    bool  oneShot = false;            // tek tur yayar, sonra durur
    float preprocess = 0.f;           // açılışta ileri sarılan süre (dolu başlasın)
    float speedScale = 1.f;
    int   seed = 0;

    // Çıkış yeri (yayıcının yerel uzayında)
    Shape     shape = Shape::Point;
    glm::vec2 extents{ 24.f, 24.f };  // daire: x = yarıçap; kutu: yarı genişlik, yarı yükseklik

    // Hareket
    float     direction = 90.f;       // derece (90 = yukarı)
    float     spread = 20.f;          // ± derece
    float     speedMin = 120.f, speedMax = 220.f;   // px/sn
    glm::vec2 gravity{ 0.f, -250.f }; // px/sn²
    float     damping = 0.f;          // hız sönümü (1/sn)
    float     spinMin = 0.f, spinMax = 0.f;         // derece/sn
    bool      alignToVelocity = false;               // doku hız yönüne döner (kıvılcım, yağmur)

    // Görünüm (doğumdan ölüme doğrusal)
    float     sizeStart = 10.f, sizeEnd = 2.f;
    float     sizeRandom = 0.f;       // 0..1: boyutun rastgele küçülme payı
    float     aspect = 1.f;           // genişlik / yükseklik (hıza hizalıda uzunluk: yağmur çizgisi)
    glm::vec4 colorStart{ 1.f, 0.85f, 0.3f, 1.f };
    glm::vec4 colorEnd{ 1.f, 0.25f, 0.05f, 0.f };
    std::string  texturePath;         // boş = yumuşak daire
    unsigned int textureID = 0;
    int       layer = 8;
    BlendMode blend = BlendMode::Add;
    bool      unshaded = true;
    bool      preview = true;         // editörde canlı önizleme

    // Çalışma zamanı (kaydedilmez)
    float time = 0.f;                 // yayma saati (saniye)
    float stopTime = -1.f;            // emitting kapandığı an (yaşayanlar tamamlar)
    bool  started = false;
    std::shared_ptr<GPUParticlesRuntime> runtime;

    // Yeniden başlat (tek seferlik patlamayı yeniden oynat).
    void restart() { time = 0.f; stopTime = -1.f; emitting = true; started = true; }
};
