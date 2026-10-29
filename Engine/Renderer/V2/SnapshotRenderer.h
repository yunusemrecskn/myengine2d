#pragma once
#include "Renderer/V2/RenderWorld.h"
#include "Renderer/V2/RendererContext.h"

namespace RenderV2 {
struct ViewTag;
using ViewId=ResourceId<ViewTag>;
struct RenderView {
    glm::mat4 viewProjection{1};
    FrameSnapshot::Query visibility{};
    const LightingUniforms* lighting=nullptr;
    std::uint64_t lightingRevision=0;
    TextureHandle shadow=0;
    TextureLease shadowVersion{};
    // Target-pixel scissor rectangles (lower-left origin); clip0 means none.
    std::vector<glm::ivec4> clips;
};
enum class DrawError : std::uint8_t { None, ContextUnavailable, InvalidView, InvalidResource, UnsupportedMaterial, InvalidGeometry, AllocationFailed };
struct DrawResult {
    DrawError error=DrawError::None;
    std::size_t visible=0,draws=0,transformBytes=0,appearanceBytes=0,meshBytes=0;
    explicit operator bool() const {return error==DrawError::None;}
};

// Explicit, device-owned execution boundary. The caller has begun a frame and
// bound its target. No ECS access or global Renderer2D state is used here.
// Context must outlive this executor. Each view has its own materialized epochs;
// skipping a view for several snapshots cannot lose canonical changes.
class SnapshotRenderer {
public:
    explicit SnapshotRenderer(RendererContext& context);
    ~SnapshotRenderer();
    SnapshotRenderer(const SnapshotRenderer&)=delete;
    SnapshotRenderer& operator=(const SnapshotRenderer&)=delete;
    ViewId createView();
    bool destroyView(ViewId view);
    DrawResult draw(ViewId view,const FrameSnapshot& snapshot,const RenderView& options);
private:
    struct Cache;
    void release(Cache& cache);
    RendererContext& m_context;
    TextureId m_white{};
    ResourcePool<std::unique_ptr<Cache>,ViewTag> m_views;
};
} // namespace RenderV2
