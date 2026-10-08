#pragma once
#include <glm/glm.hpp>
#include <cstdint>
#include <memory>
#include <string>

// ══════════════════════════════════════════════════════════════════════════════
//  Alt görüntü (Godot SubViewport karşılığı): sahneyi bir dokuya çizer
//
//  Mini harita, bölünmüş ekran, dikiz aynası, güvenlik kamerası ekranı, portal.
//  Görüntü her kare (ya da bir kez) ana sahneden önce kendi dokusuna çizilir;
//  bir sprite ya da arayüz resmi o dokuyu gösterir: görseli "viewport:<nesne
//  adı>" olarak seçilir (Inspector'daki "Arayüzde göster" düğmesi kurar).
//
//  Görüntü, kamerası seçildiyse o kameranın konumundan ve yakınlığından bakar;
//  seçilmediyse bu nesnenin konumundan (oyuncunun çocuğu yapılırsa onu izler).
//  Kendi dokusunu gösteren nesneleri çizmez (geri besleme olmasın).
// ══════════════════════════════════════════════════════════════════════════════
struct SubViewportRuntime;   // hedef doku (Systems/SubViewports.cpp)

struct SubViewportComponent {
    enum class Update : std::uint8_t { Always, Once, Disabled };
    enum class Background : std::uint8_t { Scene, Transparent, Color };

    glm::ivec2 size{ 320, 180 };      // piksel
    std::string camera;               // kamera nesnesinin adı (boş = bu nesnenin konumu)
    float      zoom = 0.35f;          // kamera seçilmediyse (küçük = daha geniş alan)
    Update     update = Update::Always;
    Background background = Background::Scene;
    glm::vec4  clearColor{ 0.05f, 0.06f, 0.09f, 1.f };
    bool       postEffects = false;   // sahnenin ekran efektleri (parlama, renk ayarı)
    bool       drawUI = false;        // arayüz de çizilsin (mini haritada kapalı)

    // Çalışma zamanı (kaydedilmez)
    std::shared_ptr<SubViewportRuntime> runtime;
    bool rendered = false;            // Once: bir kez çizildi

    // "Once" kipinde yeniden çizdirir (ör. harita değişti).
    void refresh() { rendered = false; }
};
