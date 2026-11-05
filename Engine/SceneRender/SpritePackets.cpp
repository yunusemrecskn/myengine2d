#include "SceneRender/SpritePackets.h"
#include "SceneRender/YSort.h"
#include "RHI/IndexedTextures.h"
#include <unordered_set>
#include "Scene/Hierarchy.h"
#include "Scene/Scene.h"
#include "Scene/RenderChanges.h"
#include "Renderer/RenderMetrics.h"
#include "RHI/SpriteStreams.h"
#include "Core/Log.h"
#include <chrono>
#include <numeric>
#include <type_traits>
#include "Renderer/Renderer2D.h"
#include "Renderer/QuadMath.h"
#include "RHI/GraphicsDevice.h"
#include <algorithm>
#include <cstring>
#include <limits>
#include "Core/JobSystem.h"
#include <atomic>

namespace {
// Only scalar/GLM fields with 4-byte alignment; every byte is initialized.
struct Snapshot {
    glm::vec3 position{};
    float rotation = 0;
    glm::vec4 axes{};
    glm::vec4 color{};
    glm::vec2 size{}, uvOffset{}, uvSize{}, tiling{};
    std::uint32_t texture = 0, sampler = 0, blend = 0, flags = 0;
};
static_assert(sizeof(Snapshot) == 96, "snapshot must not contain padding");
// Compare the contiguous appearance block without materializing a 96-byte
// snapshot on every unchanged frame. The string/path is deliberately excluded.
static_assert(offsetof(SpriteComponent, uvSize) + sizeof(glm::vec2) -
              offsetof(SpriteComponent, color) == 40, "sprite appearance block");
bool matches(const Snapshot& old, const TransformComponent& t, const SpriteComponent& s) {
    return std::memcmp(&t.position, &old.position, sizeof(glm::vec3)) == 0 &&
        std::memcmp(&t.rotation.z, &old.rotation, sizeof(float)) == 0 &&
        std::memcmp(&t.scale.x,&old.axes.x,sizeof(float)) == 0 &&
        std::memcmp(&t.scale.y,&old.axes.w,sizeof(float)) == 0 &&
        std::memcmp(&s.color, &old.color, 40) == 0 &&
        (s.wrap == TextureWrap::Clamp ? old.tiling == glm::vec2(1) : std::memcmp(&s.tiling,&old.tiling,sizeof(glm::vec2)) == 0) &&
        s.textureID == old.texture && s.samplerCode() == old.sampler &&
        static_cast<std::uint32_t>(s.blend) == old.blend &&
        ((s.flipX ? 1u : 0u) | (s.flipY ? 2u : 0u) | (s.unshaded ? 512u : 0u)) == old.flags;
}
// Repeated geometry (e.g. animated sprites sharing size/angle) needs one
// sin/cos per run, without quantizing angles or changing component semantics.
struct GeometryCache {
    glm::vec4 axes{}, result{};
    glm::vec2 size{};
    float rotation = 0;
    bool valid = false;
    glm::vec4 get(const Snapshot& v) {
        if (valid && axes == v.axes && size == v.size && rotation == v.rotation) return result;
        axes = v.axes; size = v.size; rotation = v.rotation; valid = true;
        result = {axes.x * size.x, axes.y * size.x, axes.z * size.y, axes.w * size.y};
        if (rotation != 0) {
            const auto a = quadAxes({axes.x * size.x, axes.w * size.y}, glm::radians(rotation));
            result = {a.x.x, a.x.y, a.y.x, a.y.y};
        }
        return result;
    }
};
Snapshot snapshot(const SpritePackets::Item& item) {
    const auto& t = *item.transform;
    const auto& s = *item.sprite;
    Snapshot v{};
    v.position = t.position;
    v.rotation = t.rotation.z;
    v.axes = {t.scale.x, 0, 0, t.scale.y};
    if (item.world) {
        const auto& w = *item.world;
        v.position = {w.position.x, w.position.y, w.z};
        v.axes = {w.axisX.x, w.axisX.y, w.axisY.x, w.axisY.y};
        v.rotation = 0;
    }
    v.color = s.color; v.size = s.size; v.uvOffset = s.uvOffset; v.uvSize = s.uvSize;
    v.tiling = s.wrap == TextureWrap::Clamp ? glm::vec2(1) : s.tiling;
    v.texture = s.textureID; v.sampler = s.samplerCode();
    v.blend = static_cast<std::uint32_t>(s.blend);
    v.flags = (s.flipX ? 1u : 0u) | (s.flipY ? 2u : 0u) | (s.unshaded ? 512u : 0u);
    return v;
}
QuadInstance instance(const Snapshot& v, TextureHandle& texture, GeometryCache& geometry) {
    QuadInstance q{};
    q.center = v.position;
    q.axes = geometry.get(v);
    glm::vec2 off = v.uvOffset, size = v.uvSize * v.tiling;
    if (v.flags & 1) { off.x += size.x; size.x = -size.x; }
    if (v.flags & 2) { off.y += size.y; size.y = -size.y; }
    texture = v.texture;
    Renderer2D::resolveSpriteTexture(texture, off, size);
    q.uvRect = {off.x, off.y, size.x, size.y};
    q.colors[0] = q.colors[1] = q.colors[2] = q.colors[3] = packRGBA8(v.color);
    return q;
}
}

struct SpritePackets::Layer {
    struct Packet {
        size_t first = 0, count = 0, slots = 1;
        std::uint16_t textureMask = 0;
        BlendMode blend = BlendMode::Mix;
        std::array<TextureHandle, RHI::kMaxBatchTextures> textures{};
        std::array<SamplerCode, RHI::kMaxBatchTextures> samplers{};
        InstanceBufferHandle buffer = kInvalidInstanceBuffer;
        glm::vec4 bounds{};
        bool dirty = true;
    };
    std::vector<Snapshot> snapshots;
    std::vector<QuadInstance> instances;
    std::vector<TextureHandle> resolved;
    std::vector<Packet> packets;
    std::uint64_t textureRevision = 0;
    void updateBounds(Packet& p) const {
        glm::vec2 mn(std::numeric_limits<float>::max()), mx(std::numeric_limits<float>::lowest());
        for (size_t i = p.first; i < p.first + p.count; ++i) {
            const auto& q = instances[i];
            const glm::vec2 ext = (glm::abs(glm::vec2(q.axes)) + glm::abs(glm::vec2(q.axes.z, q.axes.w))) * .5f;
            mn = glm::min(mn, glm::vec2(q.center) - ext);
            mx = glm::max(mx, glm::vec2(q.center) + ext);
        }
        p.bounds = {mn.x, mn.y, mx.x, mx.y};
    }
};


struct SpritePackets::RootCache {
    using Clock=std::chrono::steady_clock;
    struct Record {
        entt::entity entity=entt::null;
        Snapshot data{};
        TextureHandle resolved=0;
        int layer=0;
        float sortOffset=0,radius=0;
        bool initialized=false,eligible=true,spriteEligible=true,visible=true;
        std::uint64_t geometryEpoch=0,appearanceEpoch=0;
    };
    struct LargeTextures {
        std::array<TextureHandle,IndexedTextures::Count> textures{};
        std::array<SamplerCode,IndexedTextures::Count> samplers{};
    };
    struct Packet {
        size_t first=0,count=0,slots=1;
        BlendMode blend=BlendMode::Mix;
        std::uint16_t mask=0;
        std::array<TextureHandle,RHI::kMaxBatchTextures> textures{};
        std::array<SamplerCode,RHI::kMaxBatchTextures> samplers{};
        std::vector<SpriteTransform> transforms;
        std::vector<SpriteAppearance> appearances;
        std::vector<InstanceRange> transformRanges,appearanceRanges;
        glm::vec4 bounds{};
        InstanceBufferHandle buffer=0;
        InstanceBufferHandle orderBuffer=0;
        std::vector<QuadInstance> orderBlocks;
        bool uploadOrder=false;
        std::unique_ptr<LargeTextures> large;
    };
    struct DrawLayer {
        std::vector<size_t> order;
        std::vector<Packet> packets;
        std::uint64_t packedEpoch=0;
        bool rebuild=true,changed=true,indexed=false,geometryChanged=true,codesChanged=true;
    };
    Scene& scene;
    GraphicsDevice* device;
    std::uint64_t deviceEpoch;
    std::vector<entt::scoped_connection> connections;
    std::vector<Record> records;
    // Rendering data is cold during unchanged-frame polling. Keep it out of
    // the hot record stride, avoiding untouched quad data during CPU scans.
    std::vector<QuadInstance> quads;
    std::vector<SpriteTransform> canonicalTransforms;
    std::vector<SpriteAppearance> canonicalAppearances;
    InstanceBufferHandle canonicalBuffer=0;
    std::uint64_t canonicalEpoch=0,canonicalDataEpoch=0;
    bool canonicalReset=true,directStreams=false;
    struct alignas(64) CanonicalRanges {
        std::vector<InstanceRange> transforms,appearances;
    };
    std::vector<CanonicalRanges> canonicalRanges;
    std::vector<InstanceRange> canonicalTransformRanges,canonicalAppearanceRanges;
    // Sparse entity index -> record + 1. Check the full entity (generation too)
    // before using it; pending notifications must not find a recycled entity.
    std::vector<std::uint32_t> lookup;
    std::vector<size_t> compatibility,work;
    std::array<DrawLayer,16> layers;
    std::array<std::vector<size_t>,16> candidateOrders;
    std::uint64_t epoch=0,textureRevision=0,policyRevision=0;
    std::uint16_t ySort=0;
    bool topology=true,haveView=false,deferred=false,indexedAllowed=false,orderAllowed=false;
    glm::vec4 view{};
    size_t culled=0;
    RenderMetrics* metrics=nullptr;
    explicit RootCache(Scene& owner,GraphicsDevice* graphics):scene(owner),device(graphics),deviceEpoch(graphics->resourceEpoch()) {
        hook<TransformComponent>();hook<SpriteComponent>();hook<HiddenTag>();hook<RelationshipComponent>();
        hook<CanvasLayerComponent>();hook<ParallaxComponent>();hook<ShaderMaterialComponent>();
        hook<Polygon2DComponent>();hook<Line2DComponent>();
    }
    ~RootCache() {
        connections.clear();
        if(device==RHI::device() && deviceEpoch==device->resourceEpoch()) {
            for(auto& layer:layers) for(auto& p:layer.packets) {
                device->destroySpriteBuffer(p.buffer);device->destroyInstanceBuffer(p.orderBuffer);
            }
            device->destroySpriteBuffer(canonicalBuffer);
        }
    }
    void invalidate(entt::registry&,entt::entity) {topology=true;}
    template<class T> void hook() {
        auto& reg=scene.getRegistry();
        connections.emplace_back(reg.on_construct<T>().template connect<&RootCache::invalidate>(*this));
        connections.emplace_back(reg.on_destroy<T>().template connect<&RootCache::invalidate>(*this));
    }
    Clock::time_point start() const {return metrics?Clock::now():Clock::time_point{};}
    double elapsed(Clock::time_point t) const {return metrics?std::chrono::duration<double,std::milli>(Clock::now()-t).count():0;}
    bool prepare(const glm::vec4& bounds,bool defer,RenderMetrics* output,int* culledOut) {
        metrics=output; ++epoch;
        auto& reg=scene.getRegistry();
        auto& journal=RenderChanges::journal(reg);
        const auto t0=start();
        const bool allowIndexed=device->supportsIndexedSprites() && IndexedTextures::enabled();
        if(allowIndexed!=indexedAllowed) {topology=true;indexedAllowed=allowIndexed;}
        const char* orderMode=std::getenv("MYENGINE_GPU_ORDER");
        // Same-binary M4 measurements favor ordinary instance streams for the
        // current moving Y-sort workload. Vertex pulling remains an explicit
        // experiment until the V2 workload policy can select it by measured cost.
        const bool allowOrder=device->supportsSpriteOrdering() && orderMode && orderMode[0]=='1' && orderMode[1]=='\0';
        if(allowOrder!=orderAllowed) {topology=true;orderAllowed=allowOrder;}
        const bool rebuild=topology || policyRevision!=journal.policyRevision;
        if(rebuild) {
            canonicalReset=true;
            records.clear();lookup.clear();compatibility.clear();
            for(auto entity:reg.view<TransformComponent,SpriteComponent>(entt::exclude<HiddenTag>)) {
                Record r;r.entity=entity;records.push_back(r);
            }
            std::sort(records.begin(),records.end(),[](const auto& a,const auto& b){return static_cast<std::uint32_t>(a.entity)<static_cast<std::uint32_t>(b.entity);});
            quads.resize(records.size());
            for(size_t i=0;i<records.size();++i) {
                const auto index=entt::to_entity(records[i].entity);
                if(index>=lookup.size()) lookup.resize(static_cast<size_t>(index)+1,0);
                lookup[index]=static_cast<std::uint32_t>(i+1);
                const auto* tracked=reg.try_get<RenderTrackingState>(records[i].entity);
                if(!tracked || tracked->mode==RenderUpdateMode::Compatibility) compatibility.push_back(i);
            }
            topology=false;policyRevision=journal.policyRevision;
        }
        const bool wasDirect=directStreams;
        directStreams=orderAllowed && records.size()>=4096 && records.size()<=device->maxSpriteOrderingRecords() &&
            std::none_of(layers.begin(),layers.end(),[](const auto& layer){return layer.indexed;});
        if(directStreams) {
            canonicalTransforms.resize(records.size());canonicalAppearances.resize(records.size());
            // Switching back from ordinary/indexed packets must materialize
            // all changes consumed since the previous canonical submission.
            if(!wasDirect && !rebuild) for(size_t i=0;i<records.size();++i) {
                canonicalTransforms[i].center=quads[i].center;canonicalTransforms[i].axes=quads[i].axes;
                canonicalAppearances[i].uvRect=quads[i].uvRect;canonicalAppearances[i].color=quads[i].colors[0];
            }
        }
        const bool atlas=textureRevision!=Renderer2D::textureViewRevision();
        textureRevision=Renderer2D::textureViewRevision();
        const bool cameraChanged=!haveView || view!=bounds || deferred!=defer;
        view=bounds;deferred=defer;haveView=true;
        work.clear();
        bool verifyTracked=false;
#ifndef NDEBUG
        verifyTracked=true;
#endif
        const bool allRecords=rebuild || atlas || verifyTracked || compatibility.size()==records.size() ||
            (!journal.pending.empty() && journal.pending.size()>=records.size()/2);
        if(!allRecords) {
            work.assign(compatibility.begin(),compatibility.end());
        }
        for(const auto entity:journal.pending) {
            const auto index=entt::to_entity(entity);
            const auto record=index<lookup.size()?lookup[index]:0;
            if(record && records[record-1].entity==entity) {
                if(!allRecords) {
                    const auto* tracked=reg.try_get<RenderTrackingState>(entity);
                    if(tracked && tracked->mode==RenderUpdateMode::Tracked) work.push_back(record-1);
                }
            } else if(auto* state=reg.try_get<RenderTrackingState>(entity)) {
                state->dirty=RenderDirty::None;state->queued=false;
            }
        }
        if(metrics) metrics->gatherMs+=elapsed(t0);
        // Borrow pools only for this preparation call. Resolving registry type
        // maps per sprite obscures memory access and dominates sparse scenes.
        auto& transforms=reg.storage<TransformComponent>();
        auto& sprites=reg.storage<SpriteComponent>();
        auto& trackingStates=reg.storage<RenderTrackingState>();
        struct Prepare {
            RootCache* cache; bool atlas,verify,linear;
            const std::remove_reference_t<decltype(transforms)>* transforms;
            const std::remove_reference_t<decltype(sprites)>* sprites;
            std::remove_reference_t<decltype(trackingStates)>* tracking;
            std::uint16_t ySort;
            bool orderStreams,direct;
            std::atomic<unsigned> changedLayers{0},batchLayers{0},geometryLayers{0},codeLayers{0};
            std::atomic<bool> order{false},geometry{false},bad{false},policy{false};
            std::atomic<std::uint64_t> scanned{0},changed{0};
        } ctx{this,atlas,verifyTracked,allRecords,&transforms,&sprites,
              trackingStates.empty()?nullptr:&trackingStates,scene.settings().ySortLayers,
              orderAllowed && (scene.settings().ySortLayers!=0 || directStreams),directStreams};
        const auto tc=start();
        auto update=[](int first,int last,std::uint32_t,void* data) {
            auto& ctx=*static_cast<Prepare*>(data);auto& cache=*ctx.cache;
            GeometryCache geometry;unsigned changedLayers=0,batchLayers=0,geometryLayers=0,codeLayers=0;std::uint64_t scanned=0,changed=0;
            bool geometryChanged=false,orderChanged=false,bad=false,policyChanged=false;
            for(int wi=first;wi<last;++wi) {
                const auto recordIndex=ctx.linear?static_cast<size_t>(wi):cache.work[static_cast<size_t>(wi)];
                auto& r=cache.records[recordIndex];
                auto* tracking=ctx.tracking && ctx.tracking->contains(r.entity)?&ctx.tracking->get(r.entity):nullptr;
                const bool notified=tracking && tracking->dirty!=RenderDirty::None;
                const bool tracked=tracking && tracking->mode==RenderUpdateMode::Tracked;
                if(tracked && r.initialized && !notified && !ctx.verify && !ctx.atlas) {
                    if(tracking->queued) tracking->queued=false;
                    continue;
                }
                Snapshot next{};int layer=r.layer;float sortOffset=r.sortOffset;bool eligible=r.eligible;
                bool spriteEligible=r.spriteEligible;
                if(!tracked || notified || !r.initialized || ctx.verify) {
                    const auto& transform=ctx.transforms->get(r.entity);
                    const auto& sprite=ctx.sprites->get(r.entity);
                    if(!tracked && r.initialized && !ctx.atlas) {
                        const bool supported=!sprite.nineSlice && !sprite.normalMapID &&
                            transform.rotation.x==0 && transform.rotation.y==0;
                        if(supported==r.eligible && std::clamp(sprite.layer,0,15)==r.layer &&
                           sprite.sortOffset==r.sortOffset && matches(r.data,transform,sprite)) {
                            ++scanned;
                            if(!supported) bad=true;
                            continue;
                        }
                    }
                    if(tracked && r.initialized && !ctx.verify && tracking->dirty==RenderDirty::Transform) {
                        next=r.data;
                        next.position=transform.position;next.rotation=transform.rotation.z;
                        next.axes={transform.scale.x,0,0,transform.scale.y};
                        eligible=r.spriteEligible && transform.rotation.x==0 && transform.rotation.y==0;
                    } else {
                        next=snapshot({&transform,&sprite,nullptr});
                        layer=std::clamp(sprite.layer,0,15);sortOffset=sprite.sortOffset;
                        spriteEligible=!sprite.nineSlice && !sprite.normalMapID;
                        eligible=spriteEligible && transform.rotation.x==0 && transform.rotation.y==0;
                    }
                    ++scanned;
                } else next=r.data;
                const bool equal=r.initialized && std::memcmp(&next,&r.data,sizeof(next))==0 && layer==r.layer && sortOffset==r.sortOffset && eligible==r.eligible;
                if(ctx.verify && tracked && r.initialized && !notified && !equal) {
                    tracking->mode=RenderUpdateMode::Compatibility;policyChanged=true;
                    if(!tracking->warned) {tracking->warned=true;LOG_WARN("Tracked render write without notification; entity restored to Compatibility: "<<static_cast<std::uint32_t>(r.entity));}
                }
                if(tracking && (notified || tracking->queued)) {tracking->dirty=RenderDirty::None;tracking->queued=false;}
                if(!eligible) bad=true;
                if(equal && !ctx.atlas) continue;
                ++changed;
                const bool transform=!r.initialized || std::memcmp(&next.position,&r.data.position,32)!=0 || next.size!=r.data.size;
                const bool appearance=!r.initialized || ctx.atlas || std::memcmp(&next.color,&r.data.color,64)!=0;
                if(!r.initialized || layer!=r.layer || sortOffset!=r.sortOffset ||
                   (((ctx.ySort>>layer)&1u) && next.position.y!=r.data.position.y)) orderChanged=true;
                if(!r.initialized || next.texture!=r.data.texture || next.sampler!=r.data.sampler || next.blend!=r.data.blend || ctx.atlas)
                    batchLayers|=(1u<<layer)|(1u<<r.layer);
                changedLayers|=(1u<<layer)|(1u<<r.layer);
                if(ctx.orderStreams) {
                    if(transform) geometryLayers|=(1u<<layer)|(1u<<r.layer);
                    if(!r.initialized || ((next.flags^r.data.flags)&512u)) codeLayers|=(1u<<layer)|(1u<<r.layer);
                }
                if(appearance) {
                    cache.quads[recordIndex]=instance(next,r.resolved,geometry);r.appearanceEpoch=cache.epoch;
                    if(ctx.direct) {
                        const auto& q=cache.quads[recordIndex];auto& t=cache.canonicalTransforms[recordIndex];auto& a=cache.canonicalAppearances[recordIndex];
                        t.center=q.center;t.axes=q.axes;a.uvRect=q.uvRect;a.color=q.colors[0];
                    }
                } else if(transform) {
                    if(ctx.direct) {auto& t=cache.canonicalTransforms[recordIndex];t.center=next.position;t.axes=geometry.get(next);}
                    else {auto& quad=cache.quads[recordIndex];quad.center=next.position;quad.axes=geometry.get(next);}
                }
                if(transform) {r.geometryEpoch=cache.epoch;geometryChanged=true;}
                if(transform) {
                    r.radius=std::max(std::abs(next.size.x*next.axes.x),std::abs(next.size.y*next.axes.w))*.70715f;
                    std::memcpy(&r.data,&next,32);
                }
                if(appearance) std::memcpy(reinterpret_cast<unsigned char*>(&r.data)+32,
                                           reinterpret_cast<const unsigned char*>(&next)+32,64);
                r.layer=layer;r.sortOffset=sortOffset;r.eligible=eligible;r.spriteEligible=spriteEligible;r.initialized=true;
            }
            // Publish once per job: a shared atomic for each moving sprite
            // serializes otherwise independent workers on the same cache line.
            if(geometryChanged) ctx.geometry.store(true,std::memory_order_relaxed);
            if(orderChanged) ctx.order.store(true,std::memory_order_relaxed);
            if(bad) ctx.bad.store(true,std::memory_order_relaxed);
            if(policyChanged) ctx.policy.store(true,std::memory_order_relaxed);
            ctx.changedLayers.fetch_or(changedLayers);ctx.batchLayers.fetch_or(batchLayers);
            if(geometryLayers) ctx.geometryLayers.fetch_or(geometryLayers,std::memory_order_relaxed);
            if(codeLayers) ctx.codeLayers.fetch_or(codeLayers,std::memory_order_relaxed);
            ctx.scanned.fetch_add(scanned);ctx.changed.fetch_add(changed);
        };
        const auto workCount=static_cast<int>(allRecords?records.size():work.size());
        if(workCount>=16384) JobSystem::get().parallelFor(update,&ctx,workCount,4096);
        else update(0,workCount,0,&ctx);
        journal.pending.clear();
        if(ctx.policy.load()) ++journal.policyRevision;
        if(metrics) {metrics->cacheMs+=elapsed(tc);metrics->scannedRecords+=ctx.scanned.load();metrics->changedRecords+=ctx.changed.load();}
        // The immediate fallback may consume changes without updating packets.
        // Rebuild on return, including tracked records with no new notification.
        if(ctx.bad.load()) {topology=true;return false;}
        if(rebuild || atlas || ctx.changedLayers.load()) canonicalDataEpoch=epoch;
        bool visibilityChanged=false;
        const auto tv=start();
        if(defer) {
            // Dense scenes retain all records and reject whole packets in draw().
            // Motion alone cannot change their retained visibility.
            culled=0;
            if(cameraChanged || rebuild) for(auto& r:records) {
                visibilityChanged|=!r.visible;r.visible=true;
            }
        } else if(cameraChanged || ctx.geometry.load() || rebuild) {
            culled=0;
            for(auto& r:records) {
                const bool visible=!(r.data.position.x+r.radius<bounds.x || r.data.position.y+r.radius<bounds.y ||
                    r.data.position.x-r.radius>bounds.z || r.data.position.y-r.radius>bounds.w);
                visibilityChanged|=visible!=r.visible;r.visible=visible;culled+=!visible;
            }
        }
        if(culledOut) *culledOut+=static_cast<int>(culled);
        if(metrics) metrics->cullMs+=elapsed(tv);
        const auto to=start();
        const bool sortModeChanged=ySort!=scene.settings().ySortLayers;
        if(rebuild || ctx.order.load() || visibilityChanged || sortModeChanged) {
            for(auto& o:candidateOrders) o.clear();
            for(size_t i=0;i<records.size();++i) if(records[i].visible) candidateOrders[static_cast<size_t>(records[i].layer)].push_back(i);
            ySort=scene.settings().ySortLayers;
            static std::vector<YSort::Entry> s_layerSort,s_radixScratch;
            for(size_t layer=0;layer<16;++layer) {
                auto& layerOrder = candidateOrders[layer];
                if(((ySort>>layer)&1u) && layerOrder.size() > 1) {
                    s_layerSort.resize(layerOrder.size());
                    for(size_t i=0;i<layerOrder.size();++i) {
                        const size_t rec = layerOrder[i];
                        s_layerSort[i] = { records[rec].data.position.y + records[rec].sortOffset, static_cast<uint32_t>(rec) };
                    }
                    YSort::sort(s_layerSort,s_radixScratch,YSort::configuredMode());
                    for(size_t i=0;i<layerOrder.size();++i) {
                        layerOrder[i] = s_layerSort[i].index;
                    }
                }
                if(rebuild || sortModeChanged || layerOrder!=layers[layer].order) {layers[layer].order=layerOrder;layers[layer].rebuild=true;if(metrics) ++metrics->rebuiltOrders;}
            }
        }
        for(size_t layer=0;layer<16;++layer) {
            // Preparation is allowed without submission. Keep dirty state
            // until this layer actually consumes it, including static views.
            layers[layer].changed|=((ctx.changedLayers.load()>>layer)&1u)!=0;
            layers[layer].geometryChanged|=((ctx.geometryLayers.load()>>layer)&1u)!=0;
            layers[layer].codesChanged|=((ctx.codeLayers.load()>>layer)&1u)!=0;
            layers[layer].rebuild|=((ctx.batchLayers.load()>>layer)&1u)!=0;
        }
        if(metrics) metrics->orderMs+=elapsed(to);
        return true;
    }
    static void range(std::vector<InstanceRange>& ranges,size_t index,size_t count) {
        if(ranges.size()==1 && ranges[0].first==0 && ranges[0].count==count) return;
        if(!ranges.empty() && ranges.back().first+ranges.back().count==index) ++ranges.back().count;
        else if(ranges.size()<=32) ranges.push_back({index,1});
        if(ranges.size()>32) ranges={{0,count}};
    }
    void prepareCanonical() {
        if(canonicalEpoch==epoch) return;
        // Epochs cover all prepared views, including a hidden layer whose
        // changes have not yet reached the GPU. Static frames need no scan.
        if(canonicalBuffer && !canonicalReset && canonicalEpoch>=canonicalDataEpoch) {canonicalEpoch=epoch;return;}
        const auto canonicalStart=start();
        const auto previousEpoch=canonicalEpoch;
        canonicalEpoch=epoch;
        const bool full=canonicalReset || canonicalTransforms.size()!=records.size();
        canonicalTransforms.resize(records.size());canonicalAppearances.resize(records.size());
        canonicalRanges.resize(JobSystem::get().workerCount());
        for(auto& ranges:canonicalRanges) {ranges.transforms.clear();ranges.appearances.clear();}
        // CPU-only frames/views may have consumed component changes since the
        // last ordered draw. Replay all newer records, not just this epoch.
        struct PrepareCanonical {RootCache* cache;bool full;std::uint64_t previousEpoch;} ctx{this,full,previousEpoch};
        auto prepare=[](int first,int last,std::uint32_t worker,void* data) {
            auto& ctx=*static_cast<PrepareCanonical*>(data);auto& cache=*ctx.cache;
            auto& dirty=cache.canonicalRanges[worker];
            for(size_t i=static_cast<size_t>(first);i<static_cast<size_t>(last);++i) {
                if(ctx.full || cache.records[i].geometryEpoch>ctx.previousEpoch) {
                    if(!cache.directStreams) {
                        cache.canonicalTransforms[i].center=cache.quads[i].center;
                        cache.canonicalTransforms[i].axes=cache.quads[i].axes;
                    }
                    range(dirty.transforms,i,cache.records.size());
                }
                if(ctx.full || cache.records[i].appearanceEpoch>ctx.previousEpoch) {
                    if(!cache.directStreams) {
                        cache.canonicalAppearances[i].uvRect=cache.quads[i].uvRect;
                        cache.canonicalAppearances[i].color=cache.quads[i].colors[0];
                    }
                    range(dirty.appearances,i,cache.records.size());
                }
            }
        };
        if(records.size()>=16384) JobSystem::get().parallelFor(prepare,&ctx,static_cast<int>(records.size()),4096);
        else prepare(0,static_cast<int>(records.size()),0,&ctx);
        auto& transforms=canonicalTransformRanges;auto& appearances=canonicalAppearanceRanges;
        transforms.clear();appearances.clear();
        for(const auto& dirty:canonicalRanges) {
            transforms.insert(transforms.end(),dirty.transforms.begin(),dirty.transforms.end());
            appearances.insert(appearances.end(),dirty.appearances.begin(),dirty.appearances.end());
        }
        SpriteStreamHistory::coalesce(transforms,records.size());
        SpriteStreamHistory::coalesce(appearances,records.size());
        if(metrics) metrics->packMs+=elapsed(canonicalStart);
        const auto uploadStart=start();
        if(!canonicalBuffer || !transforms.empty() || !appearances.empty()) {
            SpriteStreamUpdate update{canonicalTransforms.data(),canonicalAppearances.data(),records.size(),
                transforms.data(),transforms.size(),appearances.data(),appearances.size()};
            if(!canonicalBuffer) canonicalBuffer=device->createSpriteBuffer(update);
            else device->updateSpriteBuffer(canonicalBuffer,update);
        }
        canonicalReset=false;
        if(metrics) metrics->uploadMs+=elapsed(uploadStart);
    }
    void draw(size_t layerIndex) {
        auto& layer=layers[layerIndex];const auto tp=start();
        const bool rebuild=layer.rebuild;
        if(rebuild) {
            auto previous=std::move(layer.packets);layer.packets.clear();
            const auto white=Renderer2D::getWhiteTextureID();
            layer.indexed=false;
            if(indexedAllowed) {
                std::unordered_set<std::uint64_t> materials;unsigned blend=~0u;size_t run=0;
                for(auto index:layer.order) {
                    const auto& r=records[index];
                    if(blend!=r.data.blend || run==RHI::kMaxQuadsPerBatch) {materials.clear();materials.insert(std::uint64_t(white)<<8);blend=r.data.blend;run=0;}
                    ++run;const auto texture=r.resolved?r.resolved:white;
                    materials.insert((std::uint64_t(texture)<<8)|r.data.sampler);
                    if(materials.size()>RHI::kShadowTextureSlot) {layer.indexed=true;break;}
                }
            }
            for(size_t i=0;i<layer.order.size();++i) {
                const auto& r=records[layer.order[i]];const auto texture=r.resolved?r.resolved:white;
                auto add=[&] {Packet p;p.first=i;p.blend=static_cast<BlendMode>(r.data.blend);p.textures.fill(white);if(layer.indexed) {p.large=std::make_unique<LargeTextures>();p.large->textures.fill(white);}layer.packets.push_back(std::move(p));};
                if(layer.packets.empty() || layer.packets.back().count==RHI::kMaxQuadsPerBatch || layer.packets.back().blend!=static_cast<BlendMode>(r.data.blend)) add();
                auto slotFor=[&](const Packet& p) {const auto* textures=p.large?p.large->textures.data():p.textures.data();const auto* samplers=p.large?p.large->samplers.data():p.samplers.data();size_t slot=0;while(slot<p.slots && (textures[slot]!=texture || samplers[slot]!=r.data.sampler)) ++slot;return slot;};
                size_t slot=slotFor(layer.packets.back());if(slot==(layer.indexed?IndexedTextures::Shadow:RHI::kShadowTextureSlot)) {add();slot=slotFor(layer.packets.back());}
                auto& p=layer.packets.back();if(slot==p.slots) {(p.large?p.large->textures.data():p.textures.data())[slot]=texture;(p.large?p.large->samplers.data():p.samplers.data())[slot]=static_cast<SamplerCode>(r.data.sampler);++p.slots;}
                if(!layer.indexed) p.mask|=static_cast<std::uint16_t>(1u<<slot);++p.count;
                SpriteAppearance appearance;appearance.texIndex=static_cast<float>(slot|(r.data.flags&512));p.appearances.push_back(appearance);
            }
            for(size_t i=0;i<previous.size();++i) {
                if(i<layer.packets.size()) {
                    layer.packets[i].buffer=previous[i].buffer;
                    layer.packets[i].orderBuffer=previous[i].orderBuffer;
                } else {
                    device->destroySpriteBuffer(previous[i].buffer);
                    device->destroyInstanceBuffer(previous[i].orderBuffer);
                }
            }
            for(auto& p:layer.packets) {p.transforms.resize(p.count);p.transformRanges.reserve(33);p.appearanceRanges.reserve(33);}
        }
        const bool ordered=orderAllowed &&
            !layer.indexed && (directStreams || (((scene.settings().ySortLayers>>layerIndex)&1u) && layer.order.size()>=4096)) &&
            records.size()<=device->maxSpriteOrderingRecords();
        if(ordered) {
            if(metrics) metrics->packMs+=elapsed(tp);
            prepareCanonical();
            const auto orderStart=start();
            struct PrepareOrder {RootCache* cache;DrawLayer* layer;bool rebuild;} ctx{this,&layer,rebuild};
            auto prepare=[](int first,int last,std::uint32_t,void* data) {
                auto& ctx=*static_cast<PrepareOrder*>(data);auto& cache=*ctx.cache;auto& layer=*ctx.layer;
                for(int pi=first;pi<last;++pi) {
                    auto& p=layer.packets[static_cast<size_t>(pi)];
                    p.uploadOrder=ctx.rebuild || layer.codesChanged || !p.orderBuffer;
                    const bool bounds=ctx.rebuild || layer.geometryChanged || !p.orderBuffer;
                    if(!p.uploadOrder && !bounds) continue;
                    if(p.uploadOrder) p.orderBlocks.resize(RHI::packedOrderBlocks(p.count));
                    glm::vec2 low(std::numeric_limits<float>::max()),high(std::numeric_limits<float>::lowest());
                    for(size_t i=0;i<p.count;++i) {
                        const auto record=layer.order[p.first+i];
                        if(p.uploadOrder) {
                            const uint32_t pair[2]={static_cast<uint32_t>(record),
                                (static_cast<uint32_t>(p.appearances[i].texIndex)&15u)|(cache.records[record].data.flags&512u)};
                            std::memcpy(reinterpret_cast<unsigned char*>(&p.orderBlocks[i/8])+(i%8)*8,pair,sizeof(pair));
                        }
                        if(bounds) {
                            const auto center=cache.directStreams?cache.canonicalTransforms[record].center:cache.quads[record].center;
                            const auto axes=cache.directStreams?cache.canonicalTransforms[record].axes:cache.quads[record].axes;
                            const glm::vec2 ext=(glm::abs(glm::vec2(axes))+glm::abs(glm::vec2(axes.z,axes.w)))*.5f;
                            low=glm::min(low,glm::vec2(center)-ext);high=glm::max(high,glm::vec2(center)+ext);
                        }
                    }
                    if(bounds) p.bounds={low.x,low.y,high.x,high.y};
                }
            };
            if(layer.order.size()>=16384) JobSystem::get().parallelFor(prepare,&ctx,static_cast<int>(layer.packets.size()),1);
            else prepare(0,static_cast<int>(layer.packets.size()),0,&ctx);
            if(metrics) metrics->packMs+=elapsed(orderStart);
            for(auto& p:layer.packets) {
                if(p.uploadOrder) {
                    const auto uploadStart=start();
                    if(!p.orderBuffer) p.orderBuffer=device->createInstanceBuffer(p.orderBlocks.data(),p.orderBlocks.size());
                    else device->updateInstanceBuffer(p.orderBuffer,p.orderBlocks.data(),p.orderBlocks.size());
                    if(metrics) metrics->uploadMs+=elapsed(uploadStart);
                }
                if(p.bounds.z<view.x || p.bounds.w<view.y || p.bounds.x>view.z || p.bounds.y>view.w) continue;
                const auto encodeStart=start();
                Renderer2D::drawPacket(canonicalBuffer,p.count,p.textures.data(),p.samplers.data(),p.blend,p.mask,nullptr,true,p.orderBuffer);
                if(metrics) metrics->encodeMs+=elapsed(encodeStart);
            }
            layer.rebuild=layer.changed=layer.geometryChanged=layer.codesChanged=false;return;
        }
        if(directStreams) {
            // A material change can switch this layer to indexed packets during
            // draw(). Restore current geometry before taking that fallback.
            for(const auto index:layer.order) {quads[index].center=canonicalTransforms[index].center;quads[index].axes=canonicalTransforms[index].axes;}
        }
        struct Pack {RootCache* cache;DrawLayer* layer;bool all;} ctx{this,&layer,rebuild};
        if(rebuild || layer.changed) {
            auto pack=[](int first,int last,std::uint32_t,void* data) {
                auto& ctx=*static_cast<Pack*>(data);auto& cache=*ctx.cache;
                for(int pi=first;pi<last;++pi) {
                    auto& p=ctx.layer->packets[static_cast<size_t>(pi)];p.transformRanges.clear();p.appearanceRanges.clear();
                    size_t transformStart=p.count,appearanceStart=p.count;
                    float minX=std::numeric_limits<float>::max(),minY=minX;
                    float maxX=std::numeric_limits<float>::lowest(),maxY=maxX;
                    auto closeRange=[&](std::vector<InstanceRange>& ranges,size_t& first,size_t end) {
                        if(first==p.count) return;
                        if(ranges.size()<33) ranges.push_back({first,end-first});
                        first=p.count;
                    };
                    for(size_t i=0;i<p.count;++i) {
                        const auto recordIndex=ctx.layer->order[p.first+i];
                        const auto& r=cache.records[recordIndex];const auto& quad=cache.quads[recordIndex];
                        if(ctx.all || r.geometryEpoch>ctx.layer->packedEpoch) {
                            p.transforms[i].center=quad.center;p.transforms[i].axes=quad.axes;
                            if(transformStart==p.count) transformStart=i;
                        } else closeRange(p.transformRanges,transformStart,i);
                        if(ctx.all || r.appearanceEpoch>ctx.layer->packedEpoch) {
                            auto& a=p.appearances[i];a.uvRect=quad.uvRect;a.color=quad.colors[0];
                            a.texIndex=static_cast<float>((static_cast<unsigned>(a.texIndex)&(p.large?255u:15u))|(r.data.flags&512));
                            if(appearanceStart==p.count) appearanceStart=i;
                        } else closeRange(p.appearanceRanges,appearanceStart,i);
                        const auto& t=p.transforms[i];
                        const float ex=(std::abs(t.axes.x)+std::abs(t.axes.z))*.5f;
                        const float ey=(std::abs(t.axes.y)+std::abs(t.axes.w))*.5f;
                        minX=std::min(minX,t.center.x-ex);minY=std::min(minY,t.center.y-ey);
                        maxX=std::max(maxX,t.center.x+ex);maxY=std::max(maxY,t.center.y+ey);
                    }
                    closeRange(p.transformRanges,transformStart,p.count);
                    closeRange(p.appearanceRanges,appearanceStart,p.count);
                    if(p.transformRanges.size()>32) p.transformRanges={{0,p.count}};
                    if(p.appearanceRanges.size()>32) p.appearanceRanges={{0,p.count}};
                    if(!p.transformRanges.empty()) p.bounds={minX,minY,maxX,maxY};
                }
            };
            if(layer.order.size()>=16384) JobSystem::get().parallelFor(pack,&ctx,static_cast<int>(layer.packets.size()),1);
            else pack(0,static_cast<int>(layer.packets.size()),0,&ctx);
        }
        if(metrics) metrics->packMs+=elapsed(tp);
        for(auto& p:layer.packets) {
            if(rebuild || (layer.changed && (!p.transformRanges.empty() || !p.appearanceRanges.empty()))) {
                const auto tu=start();
                SpriteStreamUpdate update{p.transforms.data(),p.appearances.data(),p.count,p.transformRanges.data(),p.transformRanges.size(),p.appearanceRanges.data(),p.appearanceRanges.size()};
                if(!p.buffer) p.buffer=device->createSpriteBuffer(update);else device->updateSpriteBuffer(p.buffer,update);
                if(metrics) metrics->uploadMs+=elapsed(tu);
            }
            if(p.bounds.z<view.x || p.bounds.w<view.y || p.bounds.x>view.z || p.bounds.y>view.w) continue;
            const auto te=start();
            if(p.large) Renderer2D::drawIndexedPacket(p.buffer,p.count,p.large->textures.data(),p.large->samplers.data(),p.blend);
            else Renderer2D::drawPacket(p.buffer,p.count,p.textures.data(),p.samplers.data(),p.blend,p.mask,nullptr,true);
            if(metrics) metrics->encodeMs+=elapsed(te);
        }
        layer.packedEpoch=epoch;
        layer.rebuild=layer.changed=layer.geometryChanged=layer.codesChanged=false;
    }
};

bool SpritePackets::prepareRoots(Scene& scene,const glm::vec4& bounds,bool deferredVisibility,RenderMetrics* metrics,int* culled) {
    refreshDevice();
    auto& reg=scene.getRegistry();
    if(!m_device || !m_device->supportsSpriteStreams() || reg.storage<SpriteComponent>().size()<256 ||
       !reg.storage<RelationshipComponent>().empty() || !reg.storage<CanvasLayerComponent>().empty() ||
       !reg.storage<ParallaxComponent>().empty() || !reg.storage<ShaderMaterialComponent>().empty() ||
       !reg.storage<Polygon2DComponent>().empty() || !reg.storage<Line2DComponent>().empty()) return false;
    if(!m_roots) m_roots=std::make_unique<RootCache>(scene,m_device);
    return m_roots->prepare(bounds,deferredVisibility,metrics,culled);
}
void SpritePackets::renderRoots(int layer) {if(m_roots) m_roots->draw(static_cast<size_t>(layer));}


SpritePackets::SpritePackets() { refreshDevice(); }
void SpritePackets::refreshDevice() {
    auto* device=RHI::device();
    const auto epoch=device?device->resourceEpoch():0;
    if(device==m_device && epoch==m_deviceEpoch) return;
    m_roots.reset();
    for(auto& layer:m_layers) layer.clear();
    m_device=device;m_deviceEpoch=epoch;
}
SpritePackets::~SpritePackets() {
    if (!m_device || m_device != RHI::device() || m_deviceEpoch != m_device->resourceEpoch()) return;
    for (auto& layer : m_layers) for(auto& span:layer) if(span)
        for (auto& p : span->packets) m_device->destroyInstanceBuffer(p.buffer);
}

void SpritePackets::finishLayer(int layerIndex,std::size_t spans) {
    refreshDevice();auto& layer=m_layers[static_cast<std::size_t>(layerIndex)];
    for(auto i=spans;i<layer.size();++i) if(layer[i] && m_device)
        for(auto& packet:layer[i]->packets) m_device->destroyInstanceBuffer(packet.buffer);
    if(spans<layer.size()) layer.resize(spans);
}
void SpritePackets::render(int layerIndex, const std::vector<Item>& items, const glm::vec4& bounds, bool gpuVisibility,std::size_t span) {
    refreshDevice();
    if(!m_device) return;
    auto& spans=m_layers[static_cast<size_t>(layerIndex)];
    if(span>=spans.size()) spans.resize(span+1);
    auto& ptr = spans[span];
    if (!ptr) ptr = std::make_unique<Layer>();
    auto& layer = *ptr;
    bool topology = layer.snapshots.size() != items.size();
    const bool atlasChanged = layer.textureRevision != Renderer2D::textureViewRevision();
    layer.textureRevision = Renderer2D::textureViewRevision();
    layer.snapshots.resize(items.size());
    layer.instances.resize(items.size());
    layer.resolved.resize(items.size());
    const bool preparedPackets = !topology && !atlasChanged && !layer.packets.empty();
    struct Prepare {
        Layer* layer;
        const std::vector<Item>* items;
        bool rebuild, atlasChanged, packets;
        std::atomic<bool> topology{false};
    } prepare{&layer, &items, topology, atlasChanged, preparedPackets};
    auto work = [](int first, int last, std::uint32_t, void* data) {
        auto& ctx = *static_cast<Prepare*>(data);
        auto& cache = *ctx.layer;
        bool topologyChanged = false;
        GeometryCache geometry;
        auto update = [&](size_t i) {
            const Snapshot next = snapshot((*ctx.items)[i]);
            const auto& old = cache.snapshots[i];
            if (!ctx.rebuild && !ctx.atlasChanged && std::memcmp(&next, &old, sizeof(next)) == 0) return false;
            topologyChanged |= next.texture != old.texture || next.sampler != old.sampler || next.blend != old.blend;
            auto& quad = cache.instances[i];
            // A transform write does not invalidate UVs, atlas lookup, packed
            // corner colors or texture slots. Preserve their exact bits.
            if (!ctx.rebuild && !ctx.atlasChanged &&
                std::memcmp(&next.color, &old.color, sizeof(Snapshot) - offsetof(Snapshot, color)) == 0) {
                quad.center = next.position;
                if (next.rotation != old.rotation || next.axes != old.axes)
                    quad.axes = geometry.get(next);
            } else {
                const float slot = quad.texIndex;
                quad = instance(next, cache.resolved[i], geometry);
                quad.texIndex = static_cast<float>((static_cast<int>(slot) & 15) | (next.flags & 512));
            }
            cache.snapshots[i] = next;
            return true;
        };
        if (ctx.packets) {
            // Independent packets own disjoint snapshots and bounds. Workers
            // perform the dirty bounds reduction too; GPU calls stay on main.
            for (int index = first; index < last; ++index) {
                auto& p = cache.packets[static_cast<size_t>(index)];
                p.dirty = false;
                for (size_t i = p.first; i < p.first + p.count; ++i) p.dirty |= update(i);
                if (p.dirty) cache.updateBounds(p);
            }
        } else {
            for (size_t i = static_cast<size_t>(first); i < static_cast<size_t>(last); ++i) update(i);
        }
        if (topologyChanged) ctx.topology.store(true, std::memory_order_relaxed);
    };
    const int workCount = static_cast<int>(preparedPackets ? layer.packets.size() : items.size());
    if (items.size() >= 16384)
        JobSystem::get().parallelFor(work, &prepare, workCount, preparedPackets ? 1 : 4096);
    else work(0, workCount, 0, &prepare);
    topology |= prepare.topology.load(std::memory_order_relaxed);
    topology |= atlasChanged;
    if (topology || layer.packets.empty()) {
        std::vector<Layer::Packet> previous = std::move(layer.packets);
        layer.packets.clear();
        const auto white = Renderer2D::getWhiteTextureID();
        for (size_t i = 0; i < items.size(); ++i) {
            const auto& snap = layer.snapshots[i];
            const auto texture = layer.resolved[i] ? layer.resolved[i] : white;
            const auto sampler = static_cast<SamplerCode>(snap.sampler);
            auto newPacket = [&] {
                Layer::Packet p;
                p.first = i; p.blend = static_cast<BlendMode>(snap.blend);
                p.textures.fill(white);
                layer.packets.push_back(p);
            };
            if (layer.packets.empty() || layer.packets.back().count == RHI::kMaxQuadsPerBatch ||
                layer.packets.back().blend != static_cast<BlendMode>(snap.blend)) newPacket();
            auto findSlot = [&](const Layer::Packet& p) {
                size_t slot = 0;
                while (slot < p.slots && (p.textures[slot] != texture || p.samplers[slot] != sampler)) ++slot;
                return slot;
            };
            size_t slot = findSlot(layer.packets.back());
            if (slot == RHI::kShadowTextureSlot) { newPacket(); slot = findSlot(layer.packets.back()); }
            auto& p = layer.packets.back();
            if (slot == p.slots) { p.textures[slot] = texture; p.samplers[slot] = sampler; ++p.slots; }
            ++p.count;
            p.textureMask |= static_cast<std::uint16_t>(1u << slot);
            layer.instances[i].texIndex = static_cast<float>(slot | (snap.flags & 512));
        }
        // Retain allocation capacity across re-batching; updates are versioned by the backend.
        for (size_t i = 0; i < previous.size(); ++i) {
            if (i < layer.packets.size()) layer.packets[i].buffer = previous[i].buffer;
            else m_device->destroyInstanceBuffer(previous[i].buffer);
        }
        for (auto& p : layer.packets) layer.updateBounds(p);
    }
    for (auto& p : layer.packets) {
        if (p.dirty || !p.buffer) {
            const auto* data = layer.instances.data() + p.first;
            if (!p.buffer) p.buffer = m_device->createInstanceBuffer(data, p.count);
            else m_device->updateInstanceBuffer(p.buffer, data, p.count);
        }
        if (p.bounds.z < bounds.x || p.bounds.w < bounds.y || p.bounds.x > bounds.z || p.bounds.y > bounds.w) continue;
        const bool partial = p.bounds.x < bounds.x || p.bounds.y < bounds.y || p.bounds.z > bounds.z || p.bounds.w > bounds.w;
        Renderer2D::drawPacket(p.buffer, p.count, p.textures.data(), p.samplers.data(), p.blend, p.textureMask,
                               gpuVisibility && partial && p.count >= 4096 ? &bounds : nullptr);
    }
}
