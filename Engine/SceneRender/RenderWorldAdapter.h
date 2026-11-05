#pragma once
#include "Renderer/V2/RenderWorld.h"
#include "Scene/SceneService.h"
#include "Scene/RenderChanges.h"
#include <functional>
#include <unordered_map>
#include <unordered_set>

class Scene;
// Scene-owned extraction boundary. Reads ECS values and physics render poses;
// never temporarily overwrites transforms, component caches or texture bindings.
// Unsupported features are returned explicitly for migration/local adapters.
class RenderWorldAdapter final : public SceneService {
public:
    enum class Unsupported : std::uint8_t { NineSlice, Material, Parallax, Canvas, Tilt, InvalidHierarchy };
    struct Rejected {entt::entity entity;Unsupported reason;};
    struct Options {
        bool interpolatePhysics=true;
        bool verifyTracked=false;
        std::uint64_t textureRevision=0;
        std::function<void(TextureHandle&,glm::vec2&,glm::vec2&)> resolveTexture;
    };
    struct Extraction {
        RenderV2::FrameSnapshot snapshot;
        std::vector<Rejected> rejected;
        std::size_t scanned=0,changed=0,compatibilityFallbacks=0;
    };
    explicit RenderWorldAdapter(Scene& scene);
    ~RenderWorldAdapter() override;
    Extraction extract(const Options& options);
    void onEntityDestroying(entt::entity entity) override;
private:
    struct Record {RenderV2::ItemId id{};std::uint64_t sourceSignature=0;bool compatibility=false;};
    void changed(entt::entity entity,RenderDirty dirty);
    void structural(entt::registry&,entt::entity entity);
    void refreshPolling(entt::entity entity,const Record& record);
    void removeRecord(entt::entity entity);
    template<class T> void hook();
    Scene& m_scene;
    RenderV2::RenderWorld m_world;
    std::unordered_map<entt::entity,Record> m_records;
    std::unordered_map<entt::entity,Unsupported> m_rejected;
    std::unordered_set<entt::entity> m_pending;
    std::unordered_set<entt::entity> m_polled,m_related,m_physics;
    std::unordered_set<entt::entity> m_fallbacks;
    RenderV2::FrameSnapshot m_snapshot;
    std::vector<entt::scoped_connection> m_connections;
    std::uint64_t m_textureRevision=0;
    std::uint16_t m_ySort=0;
    std::uint64_t m_trackingPolicy=~std::uint64_t(0);
    bool m_lastInterpolation=true;
    bool m_hierarchyDirty=true;
};
