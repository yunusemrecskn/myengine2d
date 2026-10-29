#include "Renderer/V2/SnapshotRenderer.h"
#include "RHI/BufferBounds.h"
#include <algorithm>
#include <cstring>

namespace RenderV2 {
namespace {
struct Packet {
    std::vector<ItemId> items;
    std::vector<FrameSnapshot::PageVersions> versions;
    MaterialBinding material{};
    bool mesh=false,ordinary=true,ready=false;
    std::array<TextureHandle,RHI::kMaxBatchTextures> textures{};
    std::array<SamplerCode,RHI::kMaxBatchTextures> samplers{};
    std::vector<float> codes;
    std::vector<SpriteTransform> transforms;
    std::vector<SpriteAppearance> appearances;
    std::vector<QuadInstance> quads;
    std::vector<MeshVertex> vertices;
    std::vector<std::uint32_t> indices;
    // A packet can contain several materials/textures. Keeping only the first
    // material's lease would leave the other cached slots dangling.
    std::vector<TextureLease> leases;
    SpriteBufferId sprites{};
    InstanceBufferId instances{};
    std::uint16_t mask=0;
    std::size_t slots=1;
};
bool pipelineMatches(const MaterialBinding& a,const MaterialBinding& b) {
    return a.blend==b.blend && a.shader==b.shader && a.clip==b.clip &&
        (!a.shader || a.revision==b.revision);
}
int slot(Packet& packet,TextureHandle texture,SamplerCode sampler,const TextureLease& lease) {
    if(!texture) return 0;
    auto index=packet.slots;
    for(std::size_t i=1;i<packet.slots;++i) if(packet.textures[i]==texture && packet.samplers[i]==sampler) {index=i;break;}
    if(index==packet.slots && packet.slots>=RHI::kShadowTextureSlot) return -1;
    if(lease && std::find(packet.leases.begin(),packet.leases.end(),lease)==packet.leases.end()) packet.leases.push_back(lease);
    if(index==packet.slots) {++packet.slots;packet.textures[index]=texture;packet.samplers[index]=sampler;}
    return int(index);
}
void appendRange(std::vector<InstanceRange>& ranges,std::size_t index) {
    if(!ranges.empty() && ranges.back().first+ranges.back().count==index) ++ranges.back().count;
    else ranges.push_back({index,1});
}
bool sameTopology(const Packet& a,const Packet& b) {
    return b.ready && a.items==b.items && a.mesh==b.mesh && a.ordinary==b.ordinary && a.textures==b.textures && a.samplers==b.samplers &&
        a.codes==b.codes && pipelineMatches(a.material,b.material);
}
}
struct SnapshotRenderer::Cache {
    std::vector<Packet> packets;
    FrameSnapshot::Query query{};
    std::uint64_t owner=0,revision=0;
    std::size_t visible=0;
    bool prepared=false;
};
SnapshotRenderer::SnapshotRenderer(RendererContext& context):m_context(context),m_views(RHI::nextResourceOwnerEpoch()) {
    const std::uint32_t white=0xffffffffu;TextureDesc desc;desc.width=desc.height=1;desc.pixels=&white;
    desc.filter=TextureFilter::Nearest;desc.generateMipmaps=false;
    const auto created=context.createTexture({desc,sizeof(white)});if(created) m_white=created.value;
}
SnapshotRenderer::~SnapshotRenderer() {m_views.drain([&](auto& cache){release(*cache);});if(m_white) m_context.destroy(m_white);}
ViewId SnapshotRenderer::createView() {
    if(m_context.status()!=ResourceError::None || !m_white) return {};
    return m_views.insert(std::make_unique<Cache>());
}
void SnapshotRenderer::release(Cache& cache) {
    for(auto& packet:cache.packets) {
        if(packet.sprites) m_context.destroy(packet.sprites);
        if(packet.instances) m_context.destroy(packet.instances);
    }
    cache.packets.clear();
}
bool SnapshotRenderer::destroyView(ViewId view) {
    if(m_context.status()!=ResourceError::None) return false;
    auto cache=m_views.erase(view);if(!cache) return false;
    release(**cache);return true;
}
DrawResult SnapshotRenderer::draw(ViewId id,const FrameSnapshot& snapshot,const RenderView& options) {
    DrawResult result;ResourceError error;auto* device=m_context.activeDevice(error);
    if(!device) {result.error=DrawError::ContextUnavailable;return result;}
    auto* cache=m_views.get(id);if(!cache) {result.error=DrawError::InvalidView;return result;}
    m_context.collectGarbage();
    const auto white=m_context.legacyTexture(m_white);
    const auto shadow=options.shadowVersion?m_context.legacyTexture(options.shadowVersion):options.shadow;
    if(options.shadowVersion && (!shadow || (options.shadow && options.shadow!=shadow))) {result.error=DrawError::InvalidResource;return result;}
    auto& state=**cache;
    const bool cached=state.prepared && state.owner==snapshot.owner() && state.revision==snapshot.revision() &&
        state.query.mask==options.visibility.mask && state.query.cull==options.visibility.cull &&
        (!state.query.cull || (state.query.bounds.min==options.visibility.bounds.min && state.query.bounds.max==options.visibility.bounds.max));
    if(!cached) {
        const auto retainedPacketCap=std::max<std::size_t>(1,device->maxRetainedSpritesPerDraw());
        const auto visible=snapshot.visible(options.visibility);result.visible=visible.items.size();
        std::vector<Packet> packets;
        // Preflight the entire visible list before issuing any draws. Unsupported
        // screen feedback or invalid clip/geometry must not yield a partial image.
        for(const auto itemId:visible.items) {
            const auto item=snapshot.get(itemId);if(!item) {result.error=DrawError::InvalidGeometry;return result;}
            const auto& material=*item->material;
            if(material.readsScreen || material.shader || material.shaderVersion || material.clip>options.clips.size()) {
                // Custom material parameter/reflection and screen history belong to
                // the graph/material executor. Never silently use the base shader.
                result.error=DrawError::UnsupportedMaterial;return result;
            }
            const auto texture=material.textureVersion?m_context.legacyTexture(material.textureVersion):material.texture;
            const auto normal=material.normalVersion?m_context.legacyTexture(material.normalVersion):material.normal;
            if((material.textureVersion && (!texture || (material.texture && material.texture!=texture))) ||
               (material.normalVersion && (!normal || (material.normal && material.normal!=normal)))) {
                result.error=DrawError::InvalidResource;return result;
            }
            const bool mesh=item->kind!=ItemKind::Sprite;
            if(mesh) {
                const auto& geometry=*item->geometry;
                if(!geometry || geometry->vertices.size()>RHI::kMaxMeshVertices || geometry->indices.size()>RHI::kMaxMeshIndices ||
                   geometry->indices.size()%3 || std::any_of(geometry->indices.begin(),geometry->indices.end(),
                     [&](auto index){return index>=geometry->vertices.size();})) {
                    result.error=DrawError::InvalidGeometry;return result;
                }
            }
            if(packets.empty() || packets.back().mesh!=mesh || mesh ||
               !pipelineMatches(packets.back().material,material) || packets.back().items.size()>=retainedPacketCap) {
                packets.emplace_back();packets.back().material=material;packets.back().mesh=mesh;
                packets.back().textures.fill(white);
                packets.back().textures[RHI::kShadowTextureSlot]=shadow?shadow:white;
            }
            auto* packet=&packets.back();
            // Reserve atomically: failure may have added a base slot. Reset only
            // the candidate packet's table before retrying on a new packet.
            const auto oldSlots=packet->slots;
            const auto oldLeases=packet->leases.size();
            int base=slot(*packet,texture,material.sampler,material.textureVersion);
            int normalSlot=normal?slot(*packet,normal,material.sampler,material.normalVersion):-1;
            if(base<0 || (normal && normalSlot<0)) {
                for(auto i=oldSlots;i<packet->slots;++i) {packet->textures[i]=white;packet->samplers[i]=0;}
                packet->slots=oldSlots;
                packet->leases.resize(oldLeases);
                packets.emplace_back();packet=&packets.back();packet->material=material;packet->mesh=mesh;
                packet->textures.fill(white);packet->textures[RHI::kShadowTextureSlot]=shadow?shadow:white;
                base=slot(*packet,texture,material.sampler,material.textureVersion);
                normalSlot=normal?slot(*packet,normal,material.sampler,material.normalVersion):-1;
            }
            packet->items.push_back(itemId);packet->codes.push_back(packTexCode(base,normalSlot,material.unshaded));
            packet->ordinary&=!normal;
            packet->mask|=std::uint16_t(1u<<base);
        }
        auto& old=(*cache)->packets;
        for(std::size_t i=0;i<packets.size();++i) {
            auto& packet=packets[i];const bool reuse=i<old.size() && sameTopology(packet,old[i]);
            if(reuse) {
                packet.versions=std::move(old[i].versions);packet.transforms=std::move(old[i].transforms);
                packet.appearances=std::move(old[i].appearances);packet.quads=std::move(old[i].quads);
                packet.vertices=std::move(old[i].vertices);packet.indices=std::move(old[i].indices);
                packet.sprites=old[i].sprites;old[i].sprites={};packet.instances=old[i].instances;old[i].instances={};
            }
            const auto count=packet.items.size();
            if(packet.mesh) {
                const auto item=snapshot.get(packet.items[0]);const auto version=snapshot.pageVersions(item->id.slot/FrameSnapshot::pageSize);
                const bool dirty=!reuse || packet.versions[0].transform!=version.transform || packet.versions[0].topology!=version.topology;
                if(dirty) {
                    const auto& geometry=**item->geometry;packet.vertices=geometry.vertices;packet.indices=geometry.indices;
                    const auto& transform=*item->transform;
                    for(auto& vertex:packet.vertices) {
                        const auto local=vertex.position;
                        const auto pos=glm::vec2(transform.center)+glm::vec2(transform.axes)*local.x+
                            glm::vec2(transform.axes.z,transform.axes.w)*local.y;
                        vertex.position={pos.x,pos.y,transform.center.z+local.z};vertex.texCode=packet.codes[0];
                    }
                    result.meshBytes+=packet.vertices.size()*sizeof(MeshVertex)+packet.indices.size()*sizeof(std::uint32_t);
                }
                packet.versions={version};packet.ready=true;continue;
            }
            packet.transforms.resize(count);packet.appearances.resize(count);
            std::vector<InstanceRange> transformRanges,appearanceRanges;
            for(std::size_t j=0;j<count;++j) {
                const auto item=snapshot.get(packet.items[j]);const auto version=snapshot.pageVersions(item->id.slot/FrameSnapshot::pageSize);
                if(!reuse || packet.versions[j].transform!=version.transform) {packet.transforms[j]=*item->transform;appendRange(transformRanges,j);}
                if(!reuse || packet.versions[j].appearance!=version.appearance) {
                    packet.appearances[j]=*item->appearance;packet.appearances[j].texIndex=packet.codes[j];appendRange(appearanceRanges,j);
                }
            }
            if(device->supportsSpriteStreams() && packet.ordinary) {
                const SpriteStreamUpdate update{packet.transforms.data(),packet.appearances.data(),count,
                    transformRanges.data(),transformRanges.size(),appearanceRanges.data(),appearanceRanges.size()};
                if(!packet.sprites) {const auto created=m_context.createSprites(update);if(created) packet.sprites=created.value;}
                else if((!transformRanges.empty() || !appearanceRanges.empty()) && m_context.update(packet.sprites,update)!=ResourceError::None) {
                    result.error=DrawError::AllocationFailed;break;
                }
                if(!packet.sprites) {result.error=DrawError::AllocationFailed;break;}
            } else {
                if(!reuse || !transformRanges.empty() || !appearanceRanges.empty()) {
                    packet.quads.resize(count);
                    for(std::size_t j=0;j<count;++j) {
                        auto& quad=packet.quads[j];quad.center=packet.transforms[j].center;quad.axes=packet.transforms[j].axes;
                        quad.uvRect=packet.appearances[j].uvRect;quad.texIndex=packet.codes[j];
                        std::fill(std::begin(quad.colors),std::end(quad.colors),packet.appearances[j].color);
                    }
                    if(!packet.instances) {const auto created=m_context.createInstances(packet.quads.data(),count);if(created) packet.instances=created.value;}
                    else if(m_context.update(packet.instances,packet.quads.data(),count)!=ResourceError::None) {result.error=DrawError::AllocationFailed;break;}
                }
                if(!packet.instances) {result.error=DrawError::AllocationFailed;break;}
            }
            if(device->hasDeviceError()) {result.error=DrawError::AllocationFailed;break;}
            for(const auto range:transformRanges) result.transformBytes+=range.count*sizeof(SpriteTransform);
            for(const auto range:appearanceRanges) result.appearanceBytes+=range.count*sizeof(SpriteAppearance);
            packet.versions.resize(count);
            for(std::size_t j=0;j<count;++j) packet.versions[j]=snapshot.pageVersions(packet.items[j].slot/FrameSnapshot::pageSize);
            packet.ready=true;
        }
        // Old packet resources were either transferred above or retired here. On
        // failure retain new allocations in the cache for deterministic cleanup.
        state.prepared=false;release(**cache);old=std::move(packets);
        if(result.error!=DrawError::None) return result;
        state.owner=snapshot.owner();state.revision=snapshot.revision();state.query=options.visibility;state.visible=result.visible;state.prepared=true;
    }
    result.visible=state.visible;
    for(const auto& packet:state.packets) if(packet.material.clip>options.clips.size()) {result.error=DrawError::UnsupportedMaterial;return result;}
    for(auto& packet:state.packets) {
        packet.textures[RHI::kShadowTextureSlot]=shadow?shadow:white;
        if(packet.material.clip) {
            const auto clip=options.clips[packet.material.clip-1];device->setScissor(clip.x,clip.y,clip.z,clip.w);
        } else device->clearScissor();
        if(packet.mesh) {
            MeshDrawDesc desc;desc.vertices=packet.vertices.data();desc.vertexCount=packet.vertices.size();
            desc.indices=packet.indices.data();desc.indexCount=packet.indices.size();desc.textures=packet.textures.data();
            desc.samplers=packet.samplers.data();desc.textureCount=RHI::kMaxBatchTextures;desc.blend=packet.material.blend;
            desc.viewProjection=options.viewProjection;desc.lighting=options.lighting;desc.lightingRevision=options.lightingRevision;
            device->submitMesh(desc);
        } else {
            RetainedDrawDesc desc;desc.buffer=packet.sprites?m_context.legacySprites(packet.sprites):m_context.legacyInstances(packet.instances);
            desc.count=packet.items.size();desc.textures=packet.textures.data();desc.samplers=packet.samplers.data();
            desc.textureCount=RHI::kMaxBatchTextures;desc.textureMask=packet.mask;desc.blend=packet.material.blend;
            desc.viewProjection=options.viewProjection;desc.lighting=options.lighting;desc.lightingRevision=options.lightingRevision;
            desc.ordinarySprite=packet.ordinary;
            if(packet.sprites) device->submitSpriteBuffer(desc);else device->submitRetained(desc);
        }
        ++result.draws;
    }
    device->clearScissor();return result;
}
} // namespace RenderV2
