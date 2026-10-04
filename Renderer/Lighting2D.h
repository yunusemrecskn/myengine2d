#pragma once
#include "Renderer/RHI/RHITypes.h"
#include <entt/entt.hpp>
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
};

// Sahnenin bu karedeki aydınlatmasını kurar. viewAABB = { minX, minY, maxX,
// maxY }. Aydınlatma gereksizse (ışık yok, ortam ışığı beyaz) false döner.
bool build(entt::registry& reg, const glm::vec4& viewAABB, const glm::vec3& ambient,
           Frame& out);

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
void buildShadowRow(const glm::vec2& light, float radius, const std::vector<Segment>& segments,
                    std::vector<float>& bins);
// Tilemap'in dolu hücrelerinin dış kenarları (komşusu boş olan kenarlar,
// aynı doğrudaki ve aynı yöne bakan ardışık kenarlar birleştirilir),
// haritanın yerel uzayında (sol üst köşe 0,0; satırlar aşağı). Kenarlar dolu
// taraf solda kalacak yöndedir ve frontLit açıktır (duvar yüzü aydınlık).
void tilemapOutline(const std::vector<int>& tiles, int width, int height, float cell,
                    std::vector<Segment>& out);

}  // namespace Lighting2D
