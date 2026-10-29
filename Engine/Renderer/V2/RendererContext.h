#pragma once
#include "Renderer/V2/ResourceLease.h"
#include "Renderer/V2/TextureTransfer.h"
#include "RHI/GraphicsDevice.h"
#include <thread>

namespace RenderV2 {
namespace Detail {struct ResourceState;}

enum class ResourceError : std::uint8_t {
    None,Closed,DeviceUnavailable,WrongDevice,WrongThread,InvalidDescriptor,InvalidHandle,Unsupported,BudgetExceeded,BackendFailure,InvalidState
};
template<class Id> struct ResourceResult {
    Id value{};
    ResourceError error=ResourceError::None;
    explicit operator bool() const { return error==ResourceError::None && bool(value); }
};
struct RendererCapabilities {
    bool valid=false;
    RenderBackend backend=RenderBackend::OpenGL;
    std::string device;
    std::uint64_t maxBufferBytes=0;
    std::uint32_t maxTextureDimension=0,maxTargetDimension=0;
    std::size_t maxOrderedSpriteRecords=0;
    unsigned framesInFlight=0;
    bool spriteStreams=false,orderedSprites=false,indexedSprites=false,gpuCulling=false;
    RHI::ReadbackCapabilities asyncReadback{};
};
struct ReadbackPollResult {
    RHI::ReadbackState state=RHI::ReadbackState::Invalid;
    ResourceError error=ResourceError::InvalidHandle;
};
struct ReadbackStatsResult {
    RHI::ReadbackStats value{};
    ResourceError error=ResourceError::None;
    explicit operator bool() const {return error==ResourceError::None;}
};

// CPU versions remain alive while leased. Final native release is marshalled to
// the owner thread; the backend then retires any already recorded GPU uses.
// It never owns ECS pointers or changes the legacy renderer's drawing state.
class RendererContext {
public:
    explicit RendererContext(GraphicsDevice& device);
    ~RendererContext();
    RendererContext(const RendererContext&)=delete;
    RendererContext& operator=(const RendererContext&)=delete;

    ResourceResult<TextureId> createTexture(const TextureUpload& upload);
    ResourceResult<TargetId> createTarget(int width,int height,RenderTargetFormat format=RenderTargetFormat::RGBA8);
    ResourceResult<InstanceBufferId> createInstances(const QuadInstance* data,std::size_t count);
    ResourceResult<SpriteBufferId> createSprites(const SpriteStreamUpdate& update);
    ResourceResult<ShaderId> createShader(const ShaderDesc& desc,std::string& diagnostic);
    ResourceError destroy(TextureId id);
    ResourceError destroy(TargetId id);
    ResourceError destroy(InstanceBufferId id);
    ResourceError destroy(SpriteBufferId id);
    ResourceError destroy(ShaderId id);
    ResourceError replace(TextureId id,const TextureUpload& upload);
    ResourceError replace(ShaderId id,const ShaderDesc& desc,std::string& diagnostic);
    ResourceError update(InstanceBufferId id,const QuadInstance* data,std::size_t count);
    ResourceError update(SpriteBufferId id,const SpriteStreamUpdate& update);
    ResourceError bind(TargetId id);
    ResourceError bind(const TargetLease& target);

    ResourceResult<TextureLease> lease(TextureId id) const;
    ResourceResult<TargetLease> lease(TargetId id) const;
    ResourceResult<InstanceBufferLease> lease(InstanceBufferId id) const;
    ResourceResult<SpriteBufferLease> lease(SpriteBufferId id) const;
    ResourceResult<ShaderLease> lease(ShaderId id) const;
    // A sampled target attachment pins the complete target allocation. It
    // cannot be destroyed/replaced independently of its owning render target.
    ResourceResult<TextureLease> texture(TargetId id) const;
    ResourceResult<TextureLease> texture(const TargetLease& target) const;
    // Explicit capture, outside a recording frame. Validate the byte budget
    // before asking the backend to allocate/read any pixels.
    ResourceResult<ReadbackImage> readback(TargetId id,std::uint64_t maxBytes);
    ResourceResult<ReadbackImage> readback(const TargetLease& target,std::uint64_t maxBytes);
    // Owner-thread, offscreen RGBA8 only; no synchronous fallback. The ticket
    // pins the exact target version. Ready consumes it; Pending preserves both
    // the ticket and output. Cancel invalidates it immediately while the native
    // queue retains pending staging until completion. Limits/stats are shared
    // by all contexts on the device, including abandoned requests.
    ResourceResult<ReadbackTicket> enqueueReadback(TargetId id,std::uint64_t maxBytes);
    ResourceResult<ReadbackTicket> enqueueReadback(const TargetLease& target,std::uint64_t maxBytes);
    ReadbackPollResult pollReadback(ReadbackTicket ticket,ReadbackImage& output);
    ResourceError cancelReadback(ReadbackTicket ticket);
    ReadbackStatsResult readbackStats() const;
    ResourceError collectGarbage();
    struct LifetimeStats {
        std::size_t versions=0,retiredVersions=0,pendingDeletionVersions=0;
        std::uint64_t estimatedBytes=0,retiredEstimatedBytes=0;
    };
    LifetimeStats lifetimeStats() const;

    // Non-owning adapter boundary while legacy draw descriptors carry numbers.
    // Borrowed handles must only be destroyed/updated through this context.
    TextureHandle legacyTexture(TextureId id) const;
    RenderTargetHandle legacyTarget(TargetId id) const;
    InstanceBufferHandle legacyInstances(InstanceBufferId id) const;
    InstanceBufferHandle legacySprites(SpriteBufferId id) const;
    ShaderHandle legacyShader(ShaderId id) const;
    TextureHandle legacyTexture(const TextureLease& version) const;
    RenderTargetHandle legacyTarget(const TargetLease& version) const;
    InstanceBufferHandle legacyInstances(const InstanceBufferLease& version) const;
    InstanceBufferHandle legacySprites(const SpriteBufferLease& version) const;
    ShaderHandle legacyShader(const ShaderLease& version) const;
    ResourceError status() const;
    RendererCapabilities capabilities() const;
    ResourceError shutdown();
    struct Counts {std::size_t textures=0,targets=0,instances=0,sprites=0,shaders=0,readbacks=0;};
    Counts counts() const;
private:
    friend class SnapshotRenderer;
    friend class GraphExecutor;
    GraphicsDevice* activeDevice(ResourceError& error) const;
    bool owns(const std::shared_ptr<const Detail::ResourceVersion>& version) const;
    std::weak_ptr<const GraphicsDevice::ResourceOwner> m_owner;
    std::thread::id m_thread;
    bool m_closed=false;
    const std::uint64_t m_contextEpoch;
    std::shared_ptr<Detail::ResourceState> m_resources;
    ResourcePool<TextureLease,TextureTag> m_textures;
    ResourcePool<TargetLease,TargetTag> m_targets;
    ResourcePool<InstanceBufferLease,InstanceBufferTag> m_instances;
    ResourcePool<SpriteBufferLease,SpriteBufferTag> m_sprites;
    ResourcePool<ShaderLease,ShaderTag> m_shaders;
    struct ReadbackRecord {
        TargetLease target;
        RHI::ReadbackHandle native=0;
        int width=0,height=0;
        std::uint64_t bytes=0;
    };
    ResourcePool<ReadbackRecord,ReadbackTag> m_readbacks;
};
} // namespace RenderV2
