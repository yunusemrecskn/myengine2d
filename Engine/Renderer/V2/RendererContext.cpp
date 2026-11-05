#include "Renderer/V2/RendererContext.h"
#include "RHI/BufferBounds.h"
#include "RHI/SpriteStreams.h"
#include "RHI/TextureBounds.h"
#include <cstring>
#include <limits>

namespace RenderV2 {
namespace Detail {
enum class ResourceKind : std::uint8_t { Texture, Target, Instances, Sprites, Shader };
struct ResourceRecord {
    ResourceKind kind;
    std::uint32_t native=0;
    std::uint64_t bytes=0;
    bool logical=true;
    ResourceRecord* previous=nullptr;
    ResourceRecord* next=nullptr;
    ResourceRecord* retiredNext=nullptr;
};
struct ResourceVersion {
    std::shared_ptr<ResourceState> state;
    ResourceRecord* record=nullptr;
    ResourceKind kind;
    std::uint32_t native=0,sampled=0;
    ~ResourceVersion();
};
void releaseNative(GraphicsDevice* device,ResourceKind kind,std::uint32_t handle) {
    if(!device || !handle) return;
    switch(kind) {
        case ResourceKind::Texture:device->destroyTexture(handle);break;
        case ResourceKind::Target:device->destroyRenderTarget(handle);break;
        case ResourceKind::Instances:device->destroyInstanceBuffer(handle);break;
        case ResourceKind::Sprites:device->destroySpriteBuffer(handle);break;
        case ResourceKind::Shader:device->destroyShader(handle);break;
    }
}

// Records belong to this registry, not to the last CPU reader. Retirement is
// intrusive so dropping a lease on a worker neither allocates nor calls RHI.
// close() first detaches all records under the lock; leases that outlive the
// context may then release their metadata without touching a freed record.
struct ResourceState : std::enable_shared_from_this<ResourceState> {
    ~ResourceState() {close(nullptr);}
    std::shared_ptr<const ResourceVersion> adopt(ResourceKind kind,std::uint32_t native,
                                                std::uint32_t sampled,std::uint64_t bytes) {
        auto record=std::make_unique<ResourceRecord>();record->kind=kind;record->native=native;record->bytes=bytes;
        auto version=std::make_shared<ResourceVersion>();
        version->state=shared_from_this();version->kind=kind;version->native=native;version->sampled=sampled;
        std::lock_guard<std::mutex> lock(mutex);
        if(closed) throw std::logic_error("cannot publish a resource into a closed context");
        if(bytes>std::numeric_limits<std::uint64_t>::max()-stats.estimatedBytes)
            throw std::overflow_error("resource byte accounting exhausted");
        record->next=live;if(live) live->previous=record.get();live=record.get();
        ++stats.versions;stats.estimatedBytes+=bytes;
        version->record=record.release();return version;
    }
    void retire(const std::shared_ptr<const ResourceVersion>& version) {
        if(!version) return;
        std::lock_guard<std::mutex> lock(mutex);
        if(!closed) markRetired(*version->record);
    }
    void release(ResourceRecord* record) {
        if(!record) return;
        std::lock_guard<std::mutex> lock(mutex);
        if(closed) return;
        markRetired(*record);
        record->retiredNext=retired;retired=record;++stats.pendingDeletionVersions;
        pending.store(true,std::memory_order_release);
    }
    void resize(const std::shared_ptr<const ResourceVersion>& version,std::uint64_t bytes) {
        std::lock_guard<std::mutex> lock(mutex);
        auto& record=*version->record;
        const auto remainder=stats.estimatedBytes-record.bytes;
        if(bytes>std::numeric_limits<std::uint64_t>::max()-remainder)
            throw std::overflow_error("resource byte accounting exhausted");
        stats.estimatedBytes=remainder+bytes;record.bytes=bytes;
    }
    void collect(GraphicsDevice& device) {
        if(!pending.load(std::memory_order_acquire)) return;
        ResourceRecord* list;
        {
            std::lock_guard<std::mutex> lock(mutex);list=retired;retired=nullptr;
            pending.store(false,std::memory_order_release);
            for(auto* record=list;record;record=record->retiredNext) {
                if(record->previous) record->previous->next=record->next;else live=record->next;
                if(record->next) record->next->previous=record->previous;
                --stats.versions;--stats.retiredVersions;--stats.pendingDeletionVersions;
                stats.estimatedBytes-=record->bytes;stats.retiredEstimatedBytes-=record->bytes;
            }
        }
        while(list) {
            auto* next=list->retiredNext;releaseNative(&device,list->kind,list->native);delete list;list=next;
        }
    }
    void close(GraphicsDevice* device) {
        ResourceRecord* list;
        {
            std::lock_guard<std::mutex> lock(mutex);
            if(closed) return;
            closed=true;list=live;live=retired=nullptr;stats={};pending.store(false,std::memory_order_release);
        }
        while(list) {auto* next=list->next;releaseNative(device,list->kind,list->native);delete list;list=next;}
    }
    RendererContext::LifetimeStats snapshot() const {std::lock_guard<std::mutex> lock(mutex);return stats;}
private:
    void markRetired(ResourceRecord& record) {
        if(record.logical) {record.logical=false;++stats.retiredVersions;stats.retiredEstimatedBytes+=record.bytes;}
    }
    mutable std::mutex mutex;
    bool closed=false;
    std::atomic<bool> pending{false};
    ResourceRecord* live=nullptr;
    ResourceRecord* retired=nullptr;
    RendererContext::LifetimeStats stats{};
};
ResourceVersion::~ResourceVersion() {if(state) state->release(record);}
} // namespace Detail

namespace {
using Detail::ResourceKind;
bool validTexture(const TextureUpload& upload,const GraphicsDevice& device) {
    const auto& desc=upload.descriptor;
    if(!RHI::validTextureDesc(desc,device.maxTextureDimension(),device.maxBufferBytes())) return false;
    if(!desc.pixels) return upload.dataBytes==0 && upload.rowStride==0;
    return RHI::pixelRowsFit(desc.width,desc.height,desc.channels,upload.rowStride,
        std::min<std::uint64_t>(upload.dataBytes,std::numeric_limits<std::ptrdiff_t>::max()));
}
struct PreparedTexture {
    TextureDesc descriptor;
    std::vector<unsigned char> packed;
    explicit PreparedTexture(const TextureUpload& upload):descriptor(upload.descriptor) {
        const auto rowBytes=std::size_t(descriptor.width)*descriptor.channels;
        if(!descriptor.pixels || !upload.rowStride || upload.rowStride==rowBytes) return;
        packed.resize(rowBytes*std::size_t(descriptor.height));
        for(int row=0;row<descriptor.height;++row)
            std::memcpy(packed.data()+std::size_t(row)*rowBytes,
                static_cast<const unsigned char*>(descriptor.pixels)+std::size_t(row)*upload.rowStride,rowBytes);
        descriptor.pixels=packed.data();
    }
};
bool validInstances(std::size_t count,const GraphicsDevice& device) {
    return RHI::bufferRangeFits(count?count:1,sizeof(QuadInstance),device.maxBufferBytes());
}
bool validSprites(const SpriteStreamUpdate& update,const GraphicsDevice& device) {
    return SpriteStreamHistory::validUpdate(update) && RHI::bufferRangeFits(update.count?update.count:1,32,device.maxBufferBytes());
}
bool validShader(const ShaderDesc& desc,const GraphicsDevice& device) {
    switch(device.backend()) {
        case RenderBackend::OpenGL:return desc.glsl && *desc.glsl;
        case RenderBackend::Metal:return desc.msl && *desc.msl && desc.mslEntry && *desc.mslEntry;
        case RenderBackend::Vulkan:
            if(!desc.spirv || !desc.spirvWords || !RHI::bufferRangeFits(desc.spirvWords,4,device.maxBufferBytes())) return false;
            for(unsigned i=0;i<2;++i) if(desc.spirvVertexWords[i] && (!desc.spirvVertex[i] ||
                !RHI::bufferRangeFits(desc.spirvVertexWords[i],4,device.maxBufferBytes()))) return false;
            return true;
    }
    return false;
}
std::uint64_t textureBytes(const TextureDesc& desc) {
    const auto bytes=std::uint64_t(desc.width)*std::uint64_t(desc.height)*4;
    return desc.generateMipmaps?bytes+bytes/3:bytes;
}
std::uint64_t instanceBytes(std::size_t count) {return std::uint64_t(count?count:1)*sizeof(QuadInstance);}
std::uint64_t spriteBytes(std::size_t count) {return std::uint64_t(count?count:1)*(sizeof(SpriteTransform)+sizeof(SpriteAppearance));}
ResourceError readbackError(RHI::ReadbackError error) {
    switch(error) {
        case RHI::ReadbackError::None:return ResourceError::None;
        case RHI::ReadbackError::Unsupported:return ResourceError::Unsupported;
        case RHI::ReadbackError::InvalidTarget:
        case RHI::ReadbackError::InvalidHandle:return ResourceError::InvalidHandle;
        case RHI::ReadbackError::InvalidState:return ResourceError::InvalidState;
        case RHI::ReadbackError::BudgetExceeded:return ResourceError::BudgetExceeded;
        case RHI::ReadbackError::DeviceLost:return ResourceError::DeviceUnavailable;
        case RHI::ReadbackError::BackendFailure:return ResourceError::BackendFailure;
    }
    return ResourceError::BackendFailure;
}
std::shared_ptr<const Detail::ResourceVersion> adopt(GraphicsDevice& device,const std::shared_ptr<Detail::ResourceState>& state,
                                                    ResourceKind kind,std::uint32_t native,std::uint32_t sampled,std::uint64_t bytes) {
    if(!native) return {};
    try {return state->adopt(kind,native,sampled,bytes);}
    catch(...) {Detail::releaseNative(&device,kind,native);throw;}
}
template<class Pool,class Wrap>
ResourceResult<typename Pool::Id> publish(Pool& pool,GraphicsDevice& device,const std::shared_ptr<Detail::ResourceState>& state,
                                        ResourceKind kind,std::uint32_t native,std::uint32_t sampled,std::uint64_t bytes,Wrap wrap) {
    auto version=adopt(device,state,kind,native,sampled,bytes);
    if(!version) return {{},ResourceError::BackendFailure};
    try {
        const auto id=pool.insert(wrap(version));
        if(id) return {id,ResourceError::None};
    } catch(...) {state->retire(version);version.reset();state->collect(device);throw;}
    state->retire(version);version.reset();state->collect(device);return {{},ResourceError::BackendFailure};
}
} // namespace

RendererContext::RendererContext(GraphicsDevice& device)
    :m_owner(device.resourceOwner()),m_thread(std::this_thread::get_id()),
     m_contextEpoch(RHI::nextResourceOwnerEpoch()),m_resources(std::make_shared<Detail::ResourceState>()),
     m_textures(m_contextEpoch),m_targets(m_contextEpoch),m_instances(m_contextEpoch),m_sprites(m_contextEpoch),m_shaders(m_contextEpoch),
     m_readbacks(m_contextEpoch) {}
RendererContext::~RendererContext() {shutdown();}

GraphicsDevice* RendererContext::activeDevice(ResourceError& error) const {
    if(std::this_thread::get_id()!=m_thread) {error=ResourceError::WrongThread;return nullptr;}
    if(m_closed) {error=ResourceError::Closed;return nullptr;}
    const auto owner=m_owner.lock();
    if(owner && owner->thread!=m_thread) {error=ResourceError::WrongThread;return nullptr;}
    if(!owner || !owner->ready || !owner->device || owner->device->resourceEpoch()!=owner->epoch || owner->device->hasDeviceError()) {
        error=ResourceError::DeviceUnavailable;return nullptr;
    }
    // Until the legacy GL adapter can activate its own native context, only the
    // Window-selected device may issue backend commands.
    if(owner->device!=RHI::device()) {error=ResourceError::WrongDevice;return nullptr;}
    error=ResourceError::None;return owner->device;
}
ResourceError RendererContext::status() const {ResourceError error;activeDevice(error);return error;}
bool RendererContext::owns(const std::shared_ptr<const Detail::ResourceVersion>& version) const {
    return version && version->state==m_resources;
}
RendererCapabilities RendererContext::capabilities() const {
    ResourceError error;const auto* device=activeDevice(error);if(!device) return {};
    RendererCapabilities result;result.valid=true;result.backend=device->backend();result.device=device->deviceName();
    result.maxBufferBytes=device->maxBufferBytes();result.maxTextureDimension=device->maxTextureDimension();result.maxTargetDimension=device->maxTargetDimension();
    result.maxOrderedSpriteRecords=device->maxSpriteOrderingRecords();result.framesInFlight=device->framesInFlight();
    result.spriteStreams=device->supportsSpriteStreams();result.orderedSprites=device->supportsSpriteOrdering();
    result.indexedSprites=device->supportsIndexedSprites();result.gpuCulling=device->supportsGpuCulling();
    result.asyncReadback=device->asyncReadbackCapabilities();return result;
}
ResourceError RendererContext::collectGarbage() {
    ResourceError error;auto* device=activeDevice(error);if(!device) return error;
    device->collectReadbacks();
    m_resources->collect(*device);return device->hasDeviceError()?ResourceError::BackendFailure:ResourceError::None;
}
RendererContext::LifetimeStats RendererContext::lifetimeStats() const {return m_resources->snapshot();}

ResourceResult<TextureId> RendererContext::createTexture(const TextureUpload& upload) {
    ResourceError error;auto* device=activeDevice(error);if(!device) return {{},error};
    if(!validTexture(upload,*device)) return {{},ResourceError::InvalidDescriptor};
    const PreparedTexture prepared(upload);const auto& desc=prepared.descriptor;
    m_resources->collect(*device);
    const auto native=device->createTexture(desc);
    return publish(m_textures,*device,m_resources,ResourceKind::Texture,native,native,textureBytes(desc),
                   [](auto version){return TextureLease(std::move(version));});
}
ResourceResult<TargetId> RendererContext::createTarget(int width,int height,RenderTargetFormat format) {
    ResourceError error;auto* device=activeDevice(error);if(!device) return {{},error};
    if(!RHI::validTargetDesc(width,height,format,device->maxTargetDimension())) return {{},ResourceError::InvalidDescriptor};
    m_resources->collect(*device);
    const auto native=device->createRenderTarget(width,height,format);
    const auto bytes=std::uint64_t(width)*std::uint64_t(height)*(format==RenderTargetFormat::RGBA16F?8:4);
    return publish(m_targets,*device,m_resources,ResourceKind::Target,native,native?device->renderTargetTexture(native):0,bytes,
                   [](auto version){return TargetLease(std::move(version));});
}
ResourceResult<InstanceBufferId> RendererContext::createInstances(const QuadInstance* data,std::size_t count) {
    ResourceError error;auto* device=activeDevice(error);if(!device) return {{},error};
    if(!validInstances(count,*device) || (count && !data)) return {{},ResourceError::InvalidDescriptor};
    m_resources->collect(*device);
    return publish(m_instances,*device,m_resources,ResourceKind::Instances,device->createInstanceBuffer(data,count),0,instanceBytes(count),
                   [](auto version){return InstanceBufferLease(std::move(version));});
}
ResourceResult<SpriteBufferId> RendererContext::createSprites(const SpriteStreamUpdate& update) {
    ResourceError error;auto* device=activeDevice(error);if(!device) return {{},error};
    if(!validSprites(update,*device)) return {{},ResourceError::InvalidDescriptor};
    if(!device->supportsSpriteStreams()) return {{},ResourceError::Unsupported};
    m_resources->collect(*device);
    return publish(m_sprites,*device,m_resources,ResourceKind::Sprites,device->createSpriteBuffer(update),0,spriteBytes(update.count),
                   [](auto version){return SpriteBufferLease(std::move(version));});
}
ResourceResult<ShaderId> RendererContext::createShader(const ShaderDesc& desc,std::string& diagnostic) {
    ResourceError error;auto* device=activeDevice(error);if(!device) return {{},error};
    if(!validShader(desc,*device)) return {{},ResourceError::InvalidDescriptor};
    m_resources->collect(*device);
    return publish(m_shaders,*device,m_resources,ResourceKind::Shader,device->createShader(desc,diagnostic),0,0,
                   [](auto version){return ShaderLease(std::move(version));});
}

#define RENDER_V2_DESTROY(IdType,Pool) \
ResourceError RendererContext::destroy(IdType id) { \
    ResourceError error;auto* device=activeDevice(error);if(!device) return error; \
    auto value=Pool.erase(id);if(!value) return ResourceError::InvalidHandle; \
    m_resources->retire(value->m_version);value.reset();m_resources->collect(*device);return ResourceError::None; \
}
RENDER_V2_DESTROY(TextureId,m_textures)
RENDER_V2_DESTROY(TargetId,m_targets)
RENDER_V2_DESTROY(InstanceBufferId,m_instances)
RENDER_V2_DESTROY(SpriteBufferId,m_sprites)
RENDER_V2_DESTROY(ShaderId,m_shaders)
#undef RENDER_V2_DESTROY

ResourceError RendererContext::replace(TextureId id,const TextureUpload& upload) {
    ResourceError error;auto* device=activeDevice(error);if(!device) return error;
    auto* value=m_textures.get(id);if(!value) return ResourceError::InvalidHandle;
    if(!validTexture(upload,*device)) return ResourceError::InvalidDescriptor;
    const PreparedTexture prepared(upload);const auto& desc=prepared.descriptor;
    const auto native=device->createTexture(desc);
    auto version=adopt(*device,m_resources,ResourceKind::Texture,native,native,textureBytes(desc));
    if(!version) return ResourceError::BackendFailure;
    auto next=TextureLease(std::move(version));std::swap(*value,next);
    m_resources->retire(next.m_version);next={};m_resources->collect(*device);return ResourceError::None;
}
ResourceError RendererContext::replace(ShaderId id,const ShaderDesc& desc,std::string& diagnostic) {
    ResourceError error;auto* device=activeDevice(error);if(!device) return error;
    auto* value=m_shaders.get(id);if(!value) return ResourceError::InvalidHandle;
    if(!validShader(desc,*device)) return ResourceError::InvalidDescriptor;
    auto version=adopt(*device,m_resources,ResourceKind::Shader,device->createShader(desc,diagnostic),0,0);
    if(!version) return ResourceError::BackendFailure;
    auto next=ShaderLease(std::move(version));std::swap(*value,next);
    m_resources->retire(next.m_version);next={};m_resources->collect(*device);return ResourceError::None;
}
ResourceError RendererContext::update(InstanceBufferId id,const QuadInstance* data,std::size_t count) {
    ResourceError error;auto* device=activeDevice(error);if(!device) return error;
    auto* value=m_instances.get(id);if(!value) return ResourceError::InvalidHandle;
    if(!validInstances(count,*device) || (count && !data)) return ResourceError::InvalidDescriptor;
    if(value->m_version.use_count()>1) {
        auto version=adopt(*device,m_resources,ResourceKind::Instances,device->createInstanceBuffer(data,count),0,instanceBytes(count));
        if(!version) return ResourceError::BackendFailure;
        auto next=InstanceBufferLease(std::move(version));std::swap(*value,next);m_resources->retire(next.m_version);
    } else {
        device->updateInstanceBuffer(value->m_version->native,data,count);
        if(!device->hasDeviceError()) m_resources->resize(value->m_version,instanceBytes(count));
    }
    m_resources->collect(*device);return device->hasDeviceError()?ResourceError::BackendFailure:ResourceError::None;
}
ResourceError RendererContext::update(SpriteBufferId id,const SpriteStreamUpdate& update) {
    ResourceError error;auto* device=activeDevice(error);if(!device) return error;
    auto* value=m_sprites.get(id);if(!value) return ResourceError::InvalidHandle;
    if(!validSprites(update,*device)) return ResourceError::InvalidDescriptor;
    if(value->m_version.use_count()>1) {
        // Full canonical arrays are part of SpriteStreamUpdate's contract. A
        // pinned CPU version needs a new allocation, including unchanged ranges.
        auto version=adopt(*device,m_resources,ResourceKind::Sprites,device->createSpriteBuffer(update),0,spriteBytes(update.count));
        if(!version) return ResourceError::BackendFailure;
        auto next=SpriteBufferLease(std::move(version));std::swap(*value,next);m_resources->retire(next.m_version);
    } else {
        device->updateSpriteBuffer(value->m_version->native,update);
        if(!device->hasDeviceError()) m_resources->resize(value->m_version,spriteBytes(update.count));
    }
    m_resources->collect(*device);return device->hasDeviceError()?ResourceError::BackendFailure:ResourceError::None;
}
ResourceError RendererContext::bind(TargetId id) {
    const auto version=lease(id);return version?bind(version.value):version.error;
}
ResourceError RendererContext::bind(const TargetLease& target) {
    ResourceError error;auto* device=activeDevice(error);if(!device) return error;
    const auto native=legacyTarget(target);if(!native) return ResourceError::InvalidHandle;
    device->bindRenderTarget(native);return ResourceError::None;
}

#define RENDER_V2_LEASE(IdType,LeaseType,Pool) \
ResourceResult<LeaseType> RendererContext::lease(IdType id) const { \
    const auto error=status();if(error!=ResourceError::None) return {{},error}; \
    const auto* value=Pool.get(id);return value?ResourceResult<LeaseType>{*value,ResourceError::None}:ResourceResult<LeaseType>{{},ResourceError::InvalidHandle}; \
}
RENDER_V2_LEASE(TextureId,TextureLease,m_textures)
RENDER_V2_LEASE(TargetId,TargetLease,m_targets)
RENDER_V2_LEASE(InstanceBufferId,InstanceBufferLease,m_instances)
RENDER_V2_LEASE(SpriteBufferId,SpriteBufferLease,m_sprites)
RENDER_V2_LEASE(ShaderId,ShaderLease,m_shaders)
#undef RENDER_V2_LEASE
ResourceResult<TextureLease> RendererContext::texture(TargetId id) const {
    const auto target=lease(id);return target?texture(target.value):ResourceResult<TextureLease>{{},target.error};
}
ResourceResult<TextureLease> RendererContext::texture(const TargetLease& target) const {
    const auto error=status();if(error!=ResourceError::None) return {{},error};
    if(!owns(target.m_version) || target.m_version->kind!=ResourceKind::Target || !target.m_version->sampled)
        return {{},ResourceError::InvalidHandle};
    return {TextureLease(target.m_version),ResourceError::None};
}
ResourceResult<ReadbackImage> RendererContext::readback(TargetId id,std::uint64_t maxBytes) {
    const auto pinned=lease(id);return pinned?readback(pinned.value,maxBytes):ResourceResult<ReadbackImage>{{},pinned.error};
}
ResourceResult<ReadbackImage> RendererContext::readback(const TargetLease& target,std::uint64_t maxBytes) {
    ResourceError error;auto* device=activeDevice(error);if(!device) return {{},error};
    if(device->isFrameActive()) return {{},ResourceError::InvalidState};
    const auto native=legacyTarget(target);if(!native) return {{},ResourceError::InvalidHandle};
    int width=0,height=0;
    if(!device->targetSize(native,width,height) || !RHI::validTargetDesc(width,height,RenderTargetFormat::RGBA8,device->maxTargetDimension()))
        return {{},ResourceError::BackendFailure};
    const auto bytes=std::uint64_t(width)*std::uint64_t(height)*4;
    if(bytes>maxBytes || bytes>std::uint64_t(std::numeric_limits<std::ptrdiff_t>::max())) return {{},ResourceError::BudgetExceeded};
    ReadbackImage result;
    if(!device->readRenderTarget(native,result.rgba,result.width,result.height) || device->hasDeviceError() ||
       result.width!=width || result.height!=height || result.rgba.size()!=bytes) return {{},ResourceError::BackendFailure};
    result.rowStride=std::size_t(width)*4;return {std::move(result),ResourceError::None};
}

ResourceResult<ReadbackTicket> RendererContext::enqueueReadback(TargetId id,std::uint64_t maxBytes) {
    const auto pinned=lease(id);return pinned?enqueueReadback(pinned.value,maxBytes):ResourceResult<ReadbackTicket>{{},pinned.error};
}
ResourceResult<ReadbackTicket> RendererContext::enqueueReadback(const TargetLease& target,std::uint64_t maxBytes) {
    ResourceError error;auto* device=activeDevice(error);if(!device) return {{},error};
    const auto native=legacyTarget(target);if(!native) return {{},ResourceError::InvalidHandle};
    const auto caps=device->asyncReadbackCapabilities();
    if(!caps.rgba8) return {{},ResourceError::Unsupported};
    if(device->isFrameActive() && !caps.recordingFrame) return {{},ResourceError::InvalidState};
    int width=0,height=0;
    if(!device->targetSize(native,width,height)) return {{},ResourceError::InvalidHandle};
    const auto layout=RHI::readbackLayout(width,height,1,device->maxBufferBytes());
    if(!layout) return {{},ResourceError::InvalidDescriptor};
    if(layout.outputBytes>maxBytes) return {{},ResourceError::BudgetExceeded};
    // Allocate the public slot before any GPU submission. Nothing can throw
    // between successful native publication and assigning its handle here.
    const auto ticket=m_readbacks.insert({target,0,width,height,layout.outputBytes});
    if(!ticket) return {{},ResourceError::BackendFailure};
    try {
        const auto request=device->enqueueReadback(native,maxBytes);
        if(!request) {
            m_readbacks.erase(ticket);
            return {{},request.error==RHI::ReadbackError::None?ResourceError::BackendFailure:readbackError(request.error)};
        }
        m_readbacks.get(ticket)->native=request.handle;
    } catch(...) {m_readbacks.erase(ticket);throw;}
    return {ticket,ResourceError::None};
}
ReadbackPollResult RendererContext::pollReadback(ReadbackTicket ticket,ReadbackImage& output) {
    using State=RHI::ReadbackState;
    ResourceError error;auto* device=activeDevice(error);if(!device) return {State::Failed,error};
    const auto* record=m_readbacks.get(ticket);if(!record) return {};
    RHI::ReadbackData result;const auto polled=device->pollReadback(record->native,result);
    if(polled.state==State::Pending && polled.error==RHI::ReadbackError::None) return {State::Pending,ResourceError::None};
    if(polled.state!=State::Ready || polled.error!=RHI::ReadbackError::None) {
        device->cancelReadback(record->native);m_readbacks.erase(ticket);
        return {State::Failed,polled.error==RHI::ReadbackError::None?ResourceError::BackendFailure:readbackError(polled.error)};
    }
    const bool valid=result.width==record->width && result.height==record->height &&
        result.rowStride==std::size_t(record->width)*4 && result.rgba.size()==record->bytes;
    m_readbacks.erase(ticket);
    if(!valid || device->hasDeviceError()) return {State::Failed,ResourceError::BackendFailure};
    output={std::move(result.rgba),result.width,result.height,result.rowStride};return {State::Ready,ResourceError::None};
}
ResourceError RendererContext::cancelReadback(ReadbackTicket ticket) {
    ResourceError error;auto* device=activeDevice(error);if(!device) return error;
    const auto* record=m_readbacks.get(ticket);if(!record) return ResourceError::InvalidHandle;
    const bool cancelled=device->cancelReadback(record->native);m_readbacks.erase(ticket);
    return cancelled?ResourceError::None:ResourceError::BackendFailure;
}
ReadbackStatsResult RendererContext::readbackStats() const {
    ResourceError error;const auto* device=activeDevice(error);if(!device) return {{},error};
    return {device->readbackStats(),ResourceError::None};
}

#define RENDER_V2_LEGACY(Name,Handle,IdType,LeaseType,Pool,Kind,Field) \
Handle RendererContext::Name(IdType id) const { \
    if(status()!=ResourceError::None) return 0;const auto* value=Pool.get(id);return value?Name(*value):0; \
} \
Handle RendererContext::Name(const LeaseType& value) const { \
    if(status()!=ResourceError::None || !owns(value.m_version) || value.m_version->kind!=ResourceKind::Kind) return 0; \
    return value.m_version->Field; \
}
// Target attachments deliberately use the texture resolver below.
TextureHandle RendererContext::legacyTexture(TextureId id) const {
    if(status()!=ResourceError::None) return 0;const auto* value=m_textures.get(id);return value?legacyTexture(*value):0;
}
TextureHandle RendererContext::legacyTexture(const TextureLease& value) const {
    if(status()!=ResourceError::None || !owns(value.m_version) ||
       (value.m_version->kind!=ResourceKind::Texture && value.m_version->kind!=ResourceKind::Target)) return 0;
    return value.m_version->sampled;
}
RENDER_V2_LEGACY(legacyTarget,RenderTargetHandle,TargetId,TargetLease,m_targets,Target,native)
RENDER_V2_LEGACY(legacyInstances,InstanceBufferHandle,InstanceBufferId,InstanceBufferLease,m_instances,Instances,native)
RENDER_V2_LEGACY(legacySprites,InstanceBufferHandle,SpriteBufferId,SpriteBufferLease,m_sprites,Sprites,native)
RENDER_V2_LEGACY(legacyShader,ShaderHandle,ShaderId,ShaderLease,m_shaders,Shader,native)
#undef RENDER_V2_LEGACY
RendererContext::Counts RendererContext::counts() const {
    if(std::this_thread::get_id()!=m_thread) return {};
    return {m_textures.size(),m_targets.size(),m_instances.size(),m_sprites.size(),m_shaders.size(),m_readbacks.size()};
}
ResourceError RendererContext::shutdown() {
    if(std::this_thread::get_id()!=m_thread) return ResourceError::WrongThread;
    if(m_closed) return ResourceError::None;
    ResourceError error;auto* device=activeDevice(error);m_closed=true;
    m_readbacks.drain([&](const auto& record){if(device && record.native) device->cancelReadback(record.native);});
    const auto retire=[&](const auto& value){m_resources->retire(value.m_version);};
    m_textures.drain(retire);m_targets.drain(retire);m_instances.drain(retire);m_sprites.drain(retire);m_shaders.drain(retire);
    // An expired/wrong native context must never receive GL/RHI commands. Its
    // backend still owns those allocations and releases them at device shutdown.
    m_resources->close(device);return error;
}
} // namespace RenderV2
