#pragma once
#include "Renderer/V2/ResourcePool.h"
#include <memory>

namespace RenderV2 {
struct TextureTag;struct TargetTag;struct InstanceBufferTag;struct SpriteBufferTag;struct ShaderTag;
using TextureId=ResourceId<TextureTag>;
using TargetId=ResourceId<TargetTag>;
using InstanceBufferId=ResourceId<InstanceBufferTag>;
using SpriteBufferId=ResourceId<SpriteBufferTag>;
using ShaderId=ResourceId<ShaderTag>;

namespace Detail {struct ResourceVersion;}
class RendererContext;

// An immutable resource version, independent of the public pool slot. Copies
// may cross CPU threads and outlive a snapshot/world/context. The last release
// only queues retirement; it never calls a graphics API on the releasing thread.
// A nonempty lease is not a device-readiness check: only its owning live context
// may resolve it. Closing that context invalidates all native access at once.
template<class Tag> class ResourceLease {
public:
    ResourceLease()=default;
    explicit operator bool() const {return bool(m_version);}
    friend bool operator==(const ResourceLease& a,const ResourceLease& b) {return a.m_version==b.m_version;}
    friend bool operator!=(const ResourceLease& a,const ResourceLease& b) {return !(a==b);}
    friend bool operator<(const ResourceLease& a,const ResourceLease& b) {return a.m_version.owner_before(b.m_version);}
private:
    friend class RendererContext;
    explicit ResourceLease(std::shared_ptr<const Detail::ResourceVersion> version):m_version(std::move(version)) {}
    std::shared_ptr<const Detail::ResourceVersion> m_version;
};
using TextureLease=ResourceLease<TextureTag>;
using TargetLease=ResourceLease<TargetTag>;
using InstanceBufferLease=ResourceLease<InstanceBufferTag>;
using SpriteBufferLease=ResourceLease<SpriteBufferTag>;
using ShaderLease=ResourceLease<ShaderTag>;
} // namespace RenderV2
