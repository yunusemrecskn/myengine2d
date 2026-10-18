#pragma once
// CPU parçacık yayıcı bileşenleri. Toplayıcı: Scene/Components/Components.h
#include "RHI/RHITypes.h"   // BlendMode, SamplerFilter, TextureWrap
#include <glm/glm.hpp>
#include <string>
#include <vector>
#include <cstdint>

// ─── ParticleEmitter: CPU parçacık yayıcı ────────────────────────────────
//  Havuzlanmış (pooled) parçacıklar component içinde yaşar; ParticleSystem
//  her frame ilerletir, Renderer2D batch'ine tek tek quad olarak yazılır
//  (10.000 parçacık ≈ 1-2 draw call). Runtime alanları serialize edilmez.
struct ParticleEmitterComponent {
    // Yayma
    bool  emitting     = true;
    float emissionRate = 40.f;         // parçacık / saniye
    int   maxParticles = 512;
    float spawnRadius  = 4.f;          // çıkış noktası dağılımı (px)

    // Yaşam süresi (saniye, min..max arası rastgele)
    float lifeMin = 0.6f, lifeMax = 1.2f;

    // Başlangıç hızı aralığı (px/sn) — her eksen min..max arası rastgele
    glm::vec2 velMin = { -40.f,  60.f };
    glm::vec2 velMax = {  40.f, 140.f };
    float gravity = -300.f;            // px/sn² (y eksenine uygulanır)

    // Görsel (doğum → ölüm arası lineer geçiş)
    float sizeStart = 10.f, sizeEnd = 0.f;
    glm::vec4 colorStart = { 1.f, 0.8f, 0.2f, 1.f };
    glm::vec4 colorEnd   = { 1.f, 0.2f, 0.f, 0.f };

    std::string  texturePath;          // boş = dokusuz (beyaz quad)
    unsigned int textureID = 0;
    int layer = 8;
    BlendMode blend = BlendMode::Mix;  // ateş/kıvılcım için Add parlak görünür
    bool unshaded = false;             // ışıktan etkilenmez (ateş, büyü efektleri)

    // Editör / FX
    bool preview     = true;           // EDIT modunda canlı önizleme
    bool autoDestroy = false;          // emitting=false + havuz boş → entity yok edilir

    // ── Runtime (serialize edilmez) ─────────────────────────────────────
    struct Particle {
        glm::vec2 pos{ 0.f, 0.f };
        glm::vec2 vel{ 0.f, 0.f };
        float life = 0.f;              // kalan süre
        float maxLife = 1.f;
    };
    std::vector<Particle> pool;
    float emitAccum = 0.f;
    // En az bir parçacık doğdu mu: autoDestroy yalnız yaymış ve sönmüş
    // yayıcıyı toplar (yayması kapalı bekleyen, sonra tetiklenecek efekt kalır).
    bool  hasEmitted = false;
};
