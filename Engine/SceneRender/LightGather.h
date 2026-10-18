#pragma once
#include "Renderer/Lighting2D.h"
#include <entt/entt.hpp>
#include <glm/glm.hpp>

// Sahnenin ışıklarını (Light2D), engelleyicilerini (LightOccluder2D) ve gölge
// düşüren tilemap kenarlarını toplayıp aydınlatma çekirdeğine (Renderer/Lighting2D)
// verir. viewAABB = { minX, minY, maxX, maxY }. Aydınlatma gereksizse (ışık yok,
// ortam ışığı beyaz) false döner.
namespace LightGather {
bool build(entt::registry& reg, const glm::vec4& viewAABB, const glm::vec3& ambient,
           Lighting2D::Frame& out);
}
