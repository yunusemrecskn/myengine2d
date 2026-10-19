#pragma once
#include <entt/entt.hpp>
#include <string>

class Scene;

// ══════════════════════════════════════════════════════════════════════════════
//  Persist — kalıcı nesnelerin kayda yazılması ve geri konması (C1.12)
//  (bileşen: Scene/Components/SaveComponents.h PersistComponent)
//
//  "persist" sistemi karenin başında (script'ler başlamadan) yeni nesnelere
//  kayıttaki durumu uygular: yok edilmişse siler, değilse dönüşümü ve seçilen
//  bileşenleri (yansımayla) yazar. Sahnenin Persist servisi oyunda yok
//  edilen nesneyi kaydeder ve sahne kapanırken kalanların durumunu GameData'ya
//  yazar; GameData::save'den hemen önce canlı sahnelerinki de yazılır.
//  GameData yüklenince ya da temizlenince (generation) kapanan sahne eski
//  durumu yazmaz: "yükle → sahneyi aç" doğru çalışır.
// ══════════════════════════════════════════════════════════════════════════════
namespace Persist {

constexpr const char* kKeyPrefix = "persist:";

void update(Scene& scene, float dt);

// Nesnenin kayıttaki kimliği (id ya da sahne ağacındaki yolu) ve GameData anahtarı.
std::string entityId(const entt::registry& reg, entt::entity e);
std::string keyOf(const Scene& scene, const std::string& id);
// Canlı sahnelerin kalıcı nesnelerini şimdi yazar (GameData::save bunu çağırır).
void captureAll();

} // namespace Persist
