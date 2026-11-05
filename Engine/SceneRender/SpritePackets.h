#pragma once
#include "Scene/SceneService.h"
#include "Scene/Components/CoreComponents.h"
#include "Scene/Components/RenderComponents.h"
#include "RHI/RHITypes.h"
#include <array>
#include <memory>
#include <vector>

namespace Hierarchy { struct World; }
class GraphicsDevice;
class Scene;
struct RenderMetrics;

// Scene-owned, order-preserving retained sprite packets. No ECS addresses
// survive render(). Public component writes are detected by value.
class SpritePackets final : public SceneService {
public:
    struct Item {
        const TransformComponent* transform;
        const SpriteComponent* sprite;
        const Hierarchy::World* world;
    };
    SpritePackets();
    ~SpritePackets() override;
    void render(int layer, const std::vector<Item>& items, const glm::vec4& bounds, bool gpuVisibility,std::size_t span=0);
    void finishLayer(int layer,std::size_t spans);
    bool prepareRoots(Scene& scene,const glm::vec4& bounds,bool deferredVisibility,RenderMetrics* metrics,int* culled);
    void renderRoots(int layer);
private:
    void refreshDevice();
    struct Layer;
    struct RootCache;
    GraphicsDevice* m_device = nullptr;
    std::uint64_t m_deviceEpoch = 0;
    std::array<std::vector<std::unique_ptr<Layer>>, 16> m_layers;
    std::unique_ptr<RootCache> m_roots;
};
