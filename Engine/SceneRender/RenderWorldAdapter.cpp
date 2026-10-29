#include "SceneRender/RenderWorldAdapter.h"
#include "Scene/Scene.h"
#include "Scene/Hierarchy.h"
#include "Physics/PhysicsWorld.h"
#include "Renderer/QuadMath.h"
#include "Core/Log.h"
#include <algorithm>
#include <cstring>

namespace {
bool sameOrder(const RenderV2::Order& a,const RenderV2::Order& b) {
    return a.domain==b.domain && a.layer==b.layer && a.z==b.z && a.sequence==b.sequence &&
        a.ySort==b.ySort && std::memcmp(&a.y,&b.y,sizeof(float))==0;
}
// Diagnostic only: canonical dirty checks still compare exact output values.
// A raw local signature distinguishes an offending child write from a valid
// derived transform change caused by its parent or physics interpolation.
std::uint64_t sourceSignature(const TransformComponent& transform,const SpriteComponent& sprite,
                              const EntityStateComponent* state) {
    std::uint64_t hash=1469598103934665603ull;
    const auto add=[&](const auto& value) {
        const auto* bytes=reinterpret_cast<const unsigned char*>(&value);
        for(std::size_t i=0;i<sizeof(value);++i) {hash^=bytes[i];hash*=1099511628211ull;}
    };
    add(transform.position);add(transform.rotation);add(transform.scale);
    add(sprite.textureID);add(sprite.color);add(sprite.size);add(sprite.uvOffset);add(sprite.uvSize);
    add(sprite.layer);add(sprite.sortOffset);add(sprite.flipX);add(sprite.flipY);add(sprite.blend);add(sprite.filter);
    add(sprite.wrap);add(sprite.tiling);add(sprite.normalMapID);add(sprite.unshaded);
    const bool enabled=!state || state->enabled,visible=!state || state->visible;add(enabled);add(visible);
    return hash;
}
}
RenderWorldAdapter::RenderWorldAdapter(Scene& scene):m_scene(scene) {
    auto& registry=scene.getRegistry();
    m_connections.emplace_back(entt::sink{RenderChanges::journal(registry).changed}.connect<&RenderWorldAdapter::changed>(*this));
    hook<TransformComponent>();hook<SpriteComponent>();hook<RelationshipComponent>();hook<EntityStateComponent>();
    hook<HiddenTag>();hook<CanvasLayerComponent>();hook<ParallaxComponent>();hook<ShaderMaterialComponent>();
    hook<RigidBodyComponent>();hook<RenderTrackingState>();
    const auto sprites=registry.storage<SpriteComponent>().size();m_pending.reserve(sprites);m_records.reserve(sprites);
    for(auto entity:registry.view<TransformComponent,SpriteComponent>()) m_pending.insert(entity);
}
RenderWorldAdapter::~RenderWorldAdapter() {m_connections.clear();}
template<class T> void RenderWorldAdapter::hook() {
    auto& registry=m_scene.getRegistry();
    m_connections.emplace_back(registry.on_construct<T>().template connect<&RenderWorldAdapter::structural>(*this));
    m_connections.emplace_back(registry.on_destroy<T>().template connect<&RenderWorldAdapter::structural>(*this));
    m_connections.emplace_back(registry.on_update<T>().template connect<&RenderWorldAdapter::structural>(*this));
}
void RenderWorldAdapter::structural(entt::registry&,entt::entity entity) {m_pending.insert(entity);m_hierarchyDirty=true;}
void RenderWorldAdapter::changed(entt::entity entity,RenderDirty dirty) {
    m_pending.insert(entity);
    if(static_cast<unsigned>(dirty)&static_cast<unsigned>(RenderDirty::Transform)) m_hierarchyDirty=true;
}
void RenderWorldAdapter::onEntityDestroying(entt::entity entity) {
    removeRecord(entity);
    m_pending.erase(entity);m_rejected.erase(entity);m_fallbacks.erase(entity);m_hierarchyDirty=true;
}
void RenderWorldAdapter::removeRecord(entt::entity entity) {
    if(const auto it=m_records.find(entity);it!=m_records.end()) {m_world.erase(it->second.id);m_records.erase(it);}
    m_polled.erase(entity);m_related.erase(entity);m_physics.erase(entity);
}
void RenderWorldAdapter::refreshPolling(entt::entity entity,const Record& record) {
    const auto& registry=m_scene.getRegistry();const auto* tracking=registry.try_get<RenderTrackingState>(entity);
    if(record.compatibility || !tracking || tracking->mode==RenderUpdateMode::Compatibility) m_polled.insert(entity);else m_polled.erase(entity);
    if(registry.any_of<RelationshipComponent>(entity)) m_related.insert(entity);else m_related.erase(entity);
    if(registry.any_of<RigidBodyComponent>(entity)) m_physics.insert(entity);else m_physics.erase(entity);
}
RenderWorldAdapter::Extraction RenderWorldAdapter::extract(const Options& options) {
    using namespace RenderV2;
    Extraction result;auto& registry=m_scene.getRegistry();
    const bool policy=m_textureRevision!=options.textureRevision || m_ySort!=m_scene.settings().ySortLayers;
    m_textureRevision=options.textureRevision;m_ySort=m_scene.settings().ySortLayers;
    std::unordered_set<entt::entity> notified;
    if(options.verifyTracked) notified=m_pending;
    for(const auto& rejected:m_rejected) m_pending.insert(rejected.first);
    // Keep explicit work lists. A static tracked million-item world must not
    // walk a million hash nodes just to discover that no one changed.
    const auto trackingPolicy=RenderChanges::journal(registry).policyRevision;
    if(trackingPolicy!=m_trackingPolicy) {
        for(const auto& entry:m_records) refreshPolling(entry.first,entry.second);
        m_trackingPolicy=trackingPolicy;
    }
    for(const auto entity:m_polled) m_pending.insert(entity);
    if(policy || options.verifyTracked) for(const auto& entry:m_records) m_pending.insert(entry.first);
    const bool physicsActive=options.interpolatePhysics && m_scene.getPhysicsWorld();
    for(const auto entity:m_related) {
        bool inheritedCompatibility=false;unsigned depth=0;
        for(auto parent=Hierarchy::parent(registry,entity);parent!=entt::null && ++depth<=256;parent=Hierarchy::parent(registry,parent)) {
            const auto* ancestorTracking=registry.try_get<RenderTrackingState>(parent);const auto record=m_records.find(parent);
            if(!ancestorTracking || ancestorTracking->mode==RenderUpdateMode::Compatibility ||
                (record!=m_records.end() && record->second.compatibility)) {inheritedCompatibility=true;break;}
        }
        if(m_hierarchyDirty || inheritedCompatibility || physicsActive) m_pending.insert(entity);
    }
    if(options.interpolatePhysics || options.interpolatePhysics!=m_lastInterpolation)
        for(const auto entity:m_physics) m_pending.insert(entity);
    m_lastInterpolation=options.interpolatePhysics;
    // Build hierarchy ranks from ordered children, without modifying ECS. Root
    // ordering deliberately follows the legacy entity key during migration.
    std::unordered_map<entt::entity,std::uint64_t> ranks;
    struct TreeEntry {entt::entity entity;std::uint64_t root;std::uint32_t depth;};
    std::vector<TreeEntry> stack;
    for(const auto root:registry.view<RelationshipComponent>()) {
        if(Hierarchy::hasParent(registry,root) || Hierarchy::children(registry,root).empty()) continue;
        const auto rootKey=std::uint64_t(std::uint32_t(root))<<32;std::uint32_t preorder=0;
        stack.push_back({root,rootKey,0});
        while(!stack.empty()) {
            const auto next=stack.back();stack.pop_back();
            if(!registry.valid(next.entity) || ranks.count(next.entity) || next.depth>256) continue;
            ranks.emplace(next.entity,rootKey|preorder++);
            const auto& children=Hierarchy::children(registry,next.entity);
            for(auto it=children.rbegin();it!=children.rend();++it) stack.push_back({*it,rootKey,next.depth+1});
        }
    }
    std::unordered_map<entt::entity,Hierarchy::World> transforms;
    const auto world=[&](auto&& self,entt::entity entity,unsigned depth)->Hierarchy::World {
        if(depth>256 || !registry.valid(entity)) return {};
        if(const auto found=transforms.find(entity);found!=transforms.end()) return found->second;
        TransformComponent local;
        if(const auto* t=registry.try_get<TransformComponent>(entity)) local=*t;
        const auto parent=Hierarchy::parent(registry,entity);
        if(parent==entt::null && options.interpolatePhysics) {
            glm::vec3 pose;
            if(const auto* physics=m_scene.getPhysicsWorld();physics && physics->renderPose(entity,pose)) {
                local.position.x=pose.x;local.position.y=pose.y;local.rotation.z=pose.z;
            }
        }
        auto value=Hierarchy::local(local);
        if(parent!=entt::null) value=self(self,parent,depth+1)*value;
        transforms.emplace(entity,value);return value;
    };
    SceneDelta delta;std::vector<entt::entity> pending(m_pending.begin(),m_pending.end());
    std::sort(pending.begin(),pending.end(),[](auto a,auto b){return std::uint32_t(a)<std::uint32_t(b);});
    for(const auto entity:pending) {
        const auto old=m_records.find(entity);
        if(!registry.valid(entity) || !registry.all_of<TransformComponent,SpriteComponent>(entity)) {
            removeRecord(entity);m_rejected.erase(entity);if(!registry.valid(entity)) m_fallbacks.erase(entity);continue;
        }
        ++result.scanned;const auto& sprite=registry.get<SpriteComponent>(entity);const auto& local=registry.get<TransformComponent>(entity);
        std::optional<Unsupported> rejected;
        if(sprite.nineSlice) rejected=Unsupported::NineSlice;
        if(registry.any_of<ShaderMaterialComponent>(entity)) rejected=Unsupported::Material;
        bool visible=true,announced=policy;unsigned depth=0;
        for(auto ancestor=entity;ancestor!=entt::null;ancestor=Hierarchy::parent(registry,ancestor)) {
            if(++depth>256) {rejected=Unsupported::InvalidHierarchy;break;}
            announced|=notified.count(ancestor)!=0 || (options.interpolatePhysics && registry.any_of<RigidBodyComponent>(ancestor));
            if(ancestor!=entity) {
                const auto* tracking=registry.try_get<RenderTrackingState>(ancestor);const auto record=m_records.find(ancestor);
                announced|=!tracking || tracking->mode==RenderUpdateMode::Compatibility || (record!=m_records.end() && record->second.compatibility);
            }
            if(registry.any_of<CanvasLayerComponent>(ancestor)) {rejected=Unsupported::Canvas;break;}
            if(registry.any_of<ParallaxComponent>(ancestor)) rejected=Unsupported::Parallax;
            if(const auto* state=registry.try_get<EntityStateComponent>(ancestor);state && (!state->enabled || !state->visible)) visible=false;
        }
        if(local.rotation.x!=0 || local.rotation.y!=0) rejected=Unsupported::Tilt;
        if(rejected) {
            result.rejected.push_back({entity,*rejected});
            m_rejected[entity]=*rejected;
            removeRecord(entity);continue;
        }
        m_rejected.erase(entity);
        ItemData value;const auto affine=world(world,entity,0);
        value.transform.center={affine.position.x,affine.position.y,affine.z};
        value.transform.axes={affine.axisX.x*sprite.size.x,affine.axisX.y*sprite.size.x,affine.axisY.x*sprite.size.y,affine.axisY.y*sprite.size.y};
        if(!Hierarchy::hasParent(registry,entity)) {
            float angle=local.rotation.z;glm::vec3 pose;
            if(const auto* physics=options.interpolatePhysics?m_scene.getPhysicsWorld():nullptr;physics && physics->renderPose(entity,pose)) angle=pose.z;
            const auto axes=quadAxes(sprite.size*glm::vec2(local.scale),glm::radians(angle));
            value.transform.axes={axes.x.x,axes.x.y,axes.y.x,axes.y.y};
        }
        auto offset=sprite.uvOffset;auto size=sprite.wrap==TextureWrap::Clamp?sprite.uvSize:sprite.uvSize*sprite.tiling;
        if(sprite.flipX) {offset.x+=size.x;size.x=-size.x;}
        if(sprite.flipY) {offset.y+=size.y;size.y=-size.y;}
        value.material.texture=sprite.textureID;
        if(options.resolveTexture) options.resolveTexture(value.material.texture,offset,size);
        value.appearance.uvRect={offset.x,offset.y,size.x,size.y};value.appearance.color=packRGBA8(sprite.color);
        value.material.normal=sprite.normalMapID;value.material.sampler=sprite.samplerCode();value.material.blend=sprite.blend;
        value.material.unshaded=sprite.unshaded;value.visibility.visible=visible;
        value.order.layer=std::clamp(sprite.layer,0,15);value.order.sequence=ranks.count(entity)?ranks[entity]:(std::uint64_t(std::uint32_t(entity))<<32);
        value.order.y=affine.position.y+sprite.sortOffset;value.order.ySort=(m_ySort>>value.order.layer)&1;
        const auto signature=sourceSignature(local,sprite,registry.try_get<EntityStateComponent>(entity));
        if(old==m_records.end()) {
            const auto created=m_world.create(value);
            if(created.second!=WorldError::None) throw std::runtime_error("render world item capacity exhausted");
            const auto record=m_records.emplace(entity,Record{created.first,signature,m_fallbacks.count(entity)!=0}).first;
            refreshPolling(entity,record->second);++result.changed;continue;
        }
        const auto previous=m_world.get(old->second.id);Dirty dirty=Dirty::None;
        if(std::memcmp(previous->transform,&value.transform,sizeof(value.transform))) dirty=dirty|Dirty::Transform;
        if(std::memcmp(previous->appearance,&value.appearance,sizeof(value.appearance))) dirty=dirty|Dirty::Appearance;
        if(!(*previous->material==value.material)) dirty=dirty|Dirty::Material;
        if(previous->visibility->visible!=visible) dirty=dirty|Dirty::Visibility;
        if(!sameOrder(*previous->order,value.order)) dirty=dirty|Dirty::Order;
        const auto* tracking=registry.try_get<RenderTrackingState>(entity);
        const bool unannouncedRaw=signature!=old->second.sourceSignature && !notified.count(entity) && !policy;
        if(options.verifyTracked && (unannouncedRaw || (dirty!=Dirty::None && !announced)) &&
           !old->second.compatibility && tracking && tracking->mode==RenderUpdateMode::Tracked) {
            old->second.compatibility=true;++result.compatibilityFallbacks;
            m_fallbacks.insert(entity);
            LOG_WARN("V2 render notification missing for entity "<<std::uint32_t(entity)<<"; compatibility polling enabled for this item");
        }
        old->second.sourceSignature=signature;refreshPolling(entity,old->second);
        if(dirty!=Dirty::None) {
            delta.changes.push_back({old->second.id,dirty,value,false});++result.changed;
        }
    }
    const auto error=m_world.apply(delta);
    if(error!=WorldError::None) throw std::logic_error("invalid scene extraction delta");
    m_pending.clear();m_hierarchyDirty=false;
    const auto* physics=options.interpolatePhysics?m_scene.getPhysicsWorld():nullptr;
    const double interpolation=physics?physics->interpolationAlpha():0;
    if(m_snapshot.owner()!=m_world.owner() || m_snapshot.revision()!=m_world.revision() || m_snapshot.interpolationTime()!=interpolation)
        m_snapshot=m_world.freeze(interpolation);
    result.snapshot=m_snapshot;return result;
}
