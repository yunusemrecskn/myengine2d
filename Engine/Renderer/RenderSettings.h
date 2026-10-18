#pragma once
#include <glm/glm.hpp>

// ══════════════════════════════════════════════════════════════════════════════
//  Çizim ayarları — sahne dosyasına yazılır (SceneSettings::environment), ama
//  türü çizim katmanındadır: PostProcess ve sahne çizimi sahneyi tanımadan okur.
// ══════════════════════════════════════════════════════════════════════════════
// ── Görüntü ortamı (Godot'taki WorldEnvironment'ın 2D karşılığı) ──────────
// Arka plan rengi ve sahnenin üstüne uygulanan ekran efektleri. Efektlerden
// biri açıksa sahne HDR bir ara hedefe çizilir ve tam ekran geçişlerle
// (Renderer/PostProcess) pencereye birleştirilir; ekrana sabit metinler (HUD)
// efektlerden SONRA çizilir, etkilenmez.
struct EnvironmentSettings {
    glm::vec4 background = { 0.10f, 0.10f, 0.15f, 1.f };   // ekranın temizlendiği renk
    // Ortam ışığı (Godot CanvasModulate): ışıksız yerlerin rengi. Beyaz ve
    // sahnede ışık yoksa aydınlatma tamamen kapalıdır (ek maliyet yok).
    glm::vec3 ambientLight = { 1.f, 1.f, 1.f };

    // Parlama (glow / bloom): eşiği aşan parlak yerler çevresine taşar.
    // HDR ara hedef sayesinde üst üste binen toplamalı (Add) çizimler 1'i
    // aşar — ateş, ışık, büyü efektleri en çok onlar parlar.
    bool  glow = false;
    float glowIntensity = 0.8f;
    float glowThreshold = 0.8f;
    float glowSpread    = 1.f;      // 0.5 dar .. 2 geniş

    // Renk ayarı
    bool      adjust = false;
    float     brightness = 1.f;
    float     contrast   = 1.f;
    float     saturation = 1.f;
    glm::vec3 tint = { 1.f, 1.f, 1.f };

    // Vinyet: kenarlar karartılır (ya da renklendirilir).
    bool      vignette = false;
    float     vignetteIntensity  = 0.45f;
    float     vignetteSmoothness = 0.6f;
    glm::vec3 vignetteColor = { 0.f, 0.f, 0.f };

    bool postEnabled() const { return glow || adjust || vignette; }

    bool operator==(const EnvironmentSettings& o) const {
        return background == o.background && ambientLight == o.ambientLight && glow == o.glow &&
               glowIntensity == o.glowIntensity && glowThreshold == o.glowThreshold &&
               glowSpread == o.glowSpread && adjust == o.adjust &&
               brightness == o.brightness && contrast == o.contrast &&
               saturation == o.saturation && tint == o.tint && vignette == o.vignette &&
               vignetteIntensity == o.vignetteIntensity &&
               vignetteSmoothness == o.vignetteSmoothness && vignetteColor == o.vignetteColor;
    }
    bool operator!=(const EnvironmentSettings& o) const { return !(*this == o); }
};
