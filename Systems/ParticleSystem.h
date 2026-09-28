#pragma once
#include <entt/entt.hpp>
#include <glm/glm.hpp>

class Scene;
struct ParticleEmitterComponent;

// ══════════════════════════════════════════════════════════════════════════════
//  ParticleSystem — Havuzlanmış CPU parçacık simülasyonu
//
//  • update(): tüm emitter'ları ilerletir (yayma + entegrasyon + ölüm).
//    Edit modunda EditorApp bunu onlyPreview=true ile çağırır — yalnız
//    "preview" işaretli emitter'lar canlanır, sahnenin geri kalanı donuk kalır.
//  • renderLayer(): verilen katmandaki parçacıkları Renderer2D batch'ine yazar.
//    SceneRenderer katman döngüsünün içinden çağırır; böylece
//    parçacıklar sprite katman sıralamasına doğal olarak katılır.
//  • spawnBurst(): tek seferlik patlama FX'i (coin toplama vb.) — kendi
//    kendini yok eden bir emitter entity'si oluşturur.
//
//  Performans: parçacık başına sanal çağrı / heap yok; havuz std::vector,
//  ölüm swap-pop ile O(1). 10.000 parçacık tek batch'te akar.
// ══════════════════════════════════════════════════════════════════════════════
class ParticleSystem {
public:
    // Tüm emitter'ları dt kadar ilerletir. onlyPreview=true → yalnız
    // preview bayrağı açık emitter'lar (editör EDIT modu önizlemesi).
    static void update(Scene& scene, float dt, bool onlyPreview = false);

    // Verilen katmandaki tüm canlı parçacıkları çizer.
    // Renderer2D::beginScene ↔ endScene ARASINDA çağrılmalıdır.
    static void renderLayer(entt::registry& reg, int layer);

    // pos noktasında tek seferlik patlama: autoDestroy'lu FX entity'si üretir.
    static entt::entity spawnBurst(Scene& scene, const glm::vec2& pos, int count,
                                   const glm::vec4& colorStart,
                                   const glm::vec4& colorEnd,
                                   float speed = 180.f, float life = 0.7f,
                                   float size = 8.f);

    // Bir emitter'ın havuzuna ANINDA count parçacık doldurur
    // (Inspector'daki "Patlat" test düğmesi bunu kullanır).
    static void burstInto(ParticleEmitterComponent& em, const glm::vec2& origin,
                          int count);

    // Sahnedeki toplam canlı parçacık sayısı (istatistik paneli).
    static int aliveCount(entt::registry& reg);
};
