#pragma once
#include <entt/entt.hpp>
#include <glm/glm.hpp>

class Scene;
struct Path2DComponent;
struct PathFollow2DComponent;

// Yol takipçileri (C1.10c, Scene/Components/PathComponents.h): speed'i olanı
// yol boyunca yürütür, hepsini progress'teki noktaya yerleştirir. Sahnenin
// "paths" sistemi; fizikten önce çalışır (kinematik platform yolu izlerken
// üstündekini taşır).
namespace PathFollow {

void update(Scene& scene, float dt);

// Takipçinin izlediği yol nesnesi: path adı doluysa o ad, boşsa Path2D'li
// ebeveyn. Bulunamazsa entt::null.
entt::entity findPath(Scene& scene, entt::entity follower);

// progress + offset.x noktası (endMode'a göre sarılır ya da sınırlanır) ve
// orada yola dik offset.y kaydırması; yolun yerel uzayında. Yol gerekirse
// yeniden düzleştirilir.
void locate(Path2DComponent& path, const PathFollow2DComponent& follow, glm::vec2& point, glm::vec2& tangent);

} // namespace PathFollow
