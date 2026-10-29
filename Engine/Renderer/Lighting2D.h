#pragma once
#include "RHI/RHITypes.h"
#include <glm/glm.hpp>
#include <cstdint>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  Lighting2D — 2D ışıklar ve gölgeler (Godot PointLight2D + LightOccluder2D +
//  CanvasModulate)
//
//  Her karede, çizimden önce:
//    1) Kameranın gördüğü ışıklar toplanır (en çok RHI::kMaxLights; görüş
//       merkezine en yakın olanlar öncelikli).
//    2) Gölge düşüren her ışık için KUTUPSAL bir gölge haritası satırı kurulur:
//       ışığın çevresi kShadowBins açıya bölünür; her açıda ışından en yakın
//       engelleyici kenarına olan uzaklık (yarıçapa oranla) 16 bit saklanır.
//       Engelleyiciler: LightOccluder2D çokgenleri ve castShadows açık
//       tilemap'lerin dolu hücrelerinin dış kenarları.
//    3) Batch shader'ı her pikselde bu verilerle ışığı hesaplar (RHITypes.h).
//
//  Gölge haritası CPU'da kurulur: üç backend'de birebir aynı sonuç, ek GPU
//  geçişi yok. Kenar başına yalnız kapsadığı açılar taranır.
// ══════════════════════════════════════════════════════════════════════════════
namespace Lighting2D {

struct Frame {
    LightingUniforms uniforms;
    // kShadowBins × kMaxLights RGBA8 (satır = ışık; R yüksek, G düşük bayt).
    std::vector<unsigned char> shadowPixels;
    int lightCount = 0;
    int shadowRows = 0;
    // Işıkların aydınlattığı çizim katmanları (C1.10; bit = katman 0..15) ve
    // gerekince katman başına süzülmüş uniform'lar (uniformsForLayer).
    std::uint16_t    masks[RHI::kMaxLights]{};
    LightingUniforms layerUniforms[16];
    std::uint16_t    layerReady = 0;
};

// Bir nokta ışık (dünya uzayı). Sahnedeki Light2D bileşenlerini
// SceneRender/LightGather toplar; çekirdek sahne bilmez.
struct Light {
    glm::vec2 position{ 0.f };
    float     radius = 0.f;
    float     height = 1.f;
    float     energy = 1.f;
    glm::vec3 color{ 1.f };
    float     falloff = 1.f;
    bool      shadows = false;
    float     shadowSoftness = 0.f;
    std::uint16_t layerMask = 0xFFFF;   // aydınlattığı çizim katmanları
};

// Görüşe girmeyen (ya da yarıçapı/enerjisi 0) ışıkları atar; fazlaysa görüş
// merkezine en yakın RHI::kMaxLights ışık kalır. viewAABB = { minX, minY, maxX, maxY }.
void selectLights(std::vector<Light>& lights, const glm::vec4& viewAABB);
bool anyShadows(const std::vector<Light>& lights);

// Exact-content cache diagnostics; keeps the public uniform/frame layout intact.
struct ShadowStats {std::uint64_t rowsBuilt=0,rowsReused=0,uploads=0,uploadSkips=0;};
bool shadowCacheEnabled();
ShadowStats shadowStats();



// Çizim katmanının (0..15) ışıkları: bütün ışıklar o katmanı aydınlatıyorsa
// karenin kendi uniform'ları, değilse maskesi uyanlarla süzülmüş kopya (gölge
// satırları aynı kalır).
const LightingUniforms& uniformsForLayer(Frame& frame, int layer);

// Gölge haritasını GPU'ya yükler ve dokusunu döndürür (cihaz yoksa 0).
unsigned int uploadShadows(const Frame& frame);

// Bütün GPU kaynaklarını bırakır (Renderer2D::shutdown çağırır).
void shutdown();

// ── Test edilebilir çekirdek ────────────────────────────────────────────────
// Engelleyici kenar (dünya uzayı). frontLit: kenar a→b yönünde iç bölge
// SOLDA kalacak biçimde verilmiştir; ışığa bakan (dışa dönük normali ışığa
// yönelen) böyle bir kenar gölge düşürmez.
struct Segment {
    glm::vec2 a{ 0.f }, b{ 0.f };
    bool      frontLit = false;
};
// light'tan bakınca her açı kutusunda en yakın kenarın uzaklığı / radius
// (1 = engel yok). bins.size() açı kutusu sayısıdır; açı kutusu b'nin merkezi
// θ = (b + 0.5) / n · 2π − π (shader: u = atan(y, x) / 2π + 0.5).
// Seçilmiş ışıklar (selectLights) ve engelleyici kenarlarla bu karenin
// aydınlatmasını kurar. Aydınlatma gereksizse (ışık yok, ortam ışığı beyaz) false.
bool build(const std::vector<Light>& lights, const std::vector<Segment>& segments,
           const glm::vec3& ambient, Frame& out);
void buildShadowRow(const glm::vec2& light, float radius, const std::vector<Segment>& segments,
                    std::vector<float>& bins);
// Tilemap'in dolu hücrelerinin dış kenarları (komşusu boş olan kenarlar,
// aynı doğrudaki ve aynı yöne bakan ardışık kenarlar birleştirilir),
// haritanın yerel uzayında (sol üst köşe 0,0; satırlar aşağı). Kenarlar dolu
// taraf solda kalacak yöndedir ve frontLit açıktır (duvar yüzü aydınlık).
void tilemapOutline(const std::vector<int>& tiles, int width, int height, float cell,
                    std::vector<Segment>& out);

}  // namespace Lighting2D
