#include "SceneRender/RenderWorldAdapter.h"
#include "Scene/Scene.h"
#include "Scene/Hierarchy.h"
#include "TestHarness.h"
#include <cstring>

namespace {
RenderV2::FrameSnapshot::Query all() {RenderV2::FrameSnapshot::Query query;query.cull=false;return query;}
}
int main() {
    const TestHarness::Init harness("render extraction");Scene scene;
    const auto a=scene.createEntity("root").getHandle();const auto b=scene.createEntity("child").getHandle();
    auto& registry=scene.getRegistry();registry.emplace<SpriteComponent>(a).size={20,12};registry.emplace<SpriteComponent>(b).size={8,8};
    registry.get<TransformComponent>(a).position={40,20,0};registry.get<TransformComponent>(a).scale={2,3,1};
    registry.get<TransformComponent>(b).position={4,6,0};Hierarchy::setParent(registry,b,a,false);
    RenderWorldAdapter adapter(scene);RenderWorldAdapter::Options options;options.interpolatePhysics=false;
    const auto initial=adapter.extract(options);const auto list=initial.snapshot.visible(all());
    CHECK(list.items.size()==2 && initial.rejected.empty(),"hierarchical sprites are extracted without a global fast-path gate");
    const auto rootId=list.items[0],childId=list.items[1];
    CHECK(initial.snapshot.get(rootId)->transform->center==glm::vec3(40,20,0) &&
          initial.snapshot.get(childId)->transform->center==glm::vec3(48,38,0),"read-only extraction composes parent affine transform");
    const auto beforeRoot=registry.get<TransformComponent>(a),beforeChild=registry.get<TransformComponent>(b);
    const auto unchanged=adapter.extract(options);
    CHECK(unchanged.changed==0 && unchanged.snapshot.revision()==initial.snapshot.revision(),"static compatibility extraction emits no delta (including explicit sequence zero)");
    CHECK(std::memcmp(&beforeRoot,&registry.get<TransformComponent>(a),sizeof(beforeRoot))==0 &&
          std::memcmp(&beforeChild,&registry.get<TransformComponent>(b),sizeof(beforeChild))==0,"extraction leaves ECS transforms untouched");
    registry.get<TransformComponent>(a).position.x+=10;
    const auto moved=adapter.extract(options);
    CHECK(moved.snapshot.get(childId)->transform->center.x==58 && initial.snapshot.get(childId)->transform->center.x==48,
          "raw parent movement updates child and preserves old snapshot");
    RenderChanges::setMode(registry,a,RenderUpdateMode::Tracked);RenderChanges::setMode(registry,b,RenderUpdateMode::Tracked);
    adapter.extract(options);registry.get<TransformComponent>(a).position.y+=7;
    RenderChanges::mark(registry,a,RenderDirty::Transform);
    // Simulate the other renderer consuming its queue before extraction.
    RenderChanges::journal(registry).pending.clear();registry.get<RenderTrackingState>(a).dirty=RenderDirty::None;
    const auto notified=adapter.extract(options);
    CHECK(notified.snapshot.get(childId)->transform->center.y==45,"independent delta subscriber survives legacy queue consumption and propagates ancestor changes");
    const auto staticTracked=adapter.extract(options);
    CHECK(staticTracked.scanned==0 && staticTracked.changed==0,"static tracked extraction skips component reads");
    registry.get<SpriteComponent>(b).color.r=.2f;options.verifyTracked=true;
    const auto missing=adapter.extract(options);
    CHECK(missing.compatibilityFallbacks==1 && missing.changed==1,"unnotified tracked write falls back only for the offending item");
    options.verifyTracked=false;registry.get<SpriteComponent>(b).color.g=.3f;
    const auto recovered=adapter.extract(options);
    CHECK(recovered.scanned==1 && recovered.changed==1 && registry.get<RenderTrackingState>(b).mode==RenderUpdateMode::Tracked,
          "fallback polling remains local and extraction does not mutate ECS tracking policy");
    registry.get<SpriteComponent>(b).nineSlice=true;
    const auto unsupported=adapter.extract(options);
    CHECK(unsupported.rejected.size()==1 && unsupported.snapshot.size()==1,"unsupported item is explicit and leaves neighboring items in the world");
    CHECK(adapter.extract(options).rejected.size()==1,"unsupported item is reported on every extraction until resolved");
    registry.get<SpriteComponent>(b).nineSlice=false;const auto supported=adapter.extract(options);
    CHECK(supported.rejected.empty() && supported.snapshot.size()==2,"compatibility writes can restore a formerly unsupported item");
    registry.get<SpriteComponent>(b).color.a=.45f;
    CHECK(adapter.extract(options).changed==1,"offender fallback survives unsupported-item removal and reconstruction");
    const auto third=scene.createEntity("new").getHandle();registry.emplace<SpriteComponent>(third);const auto added=adapter.extract(options);
    CHECK(added.snapshot.size()==3,"component construction adds one stable world item");
    registry.remove<SpriteComponent>(third);const auto removed=adapter.extract(options);
    CHECK(removed.snapshot.size()==2 && added.snapshot.size()==3,"component destruction removes one world item without invalidating snapshots");
    registry.emplace<EntityStateComponent>(a).visible=false;
    CHECK(adapter.extract(options).snapshot.visible(all()).items.empty(),"hidden parent masks its whole subtree without mutating HiddenTag");
    registry.get<EntityStateComponent>(a).visible=true;RenderChanges::mark(registry,a,RenderDirty::All);
    CHECK(adapter.extract(options).snapshot.visible(all()).items.size()==2,"visibility notification restores parent and child");
    RenderChanges::setMode(registry,a,RenderUpdateMode::Compatibility);adapter.extract(options);
    registry.get<TransformComponent>(a).position.y+=9;
    const auto inherited=adapter.extract(options);const auto inheritedItems=inherited.snapshot.visible(all());
    CHECK(inherited.snapshot.get(inheritedItems.items[1])->transform->center.y==54,
          "raw compatibility parent edits propagate to tracked descendants");
    {
        Scene derived;auto& reg=derived.getRegistry();const auto parent=derived.createEntity("compat parent").getHandle();
        const auto child=derived.createChild(parent,"tracked child").getHandle();reg.emplace<SpriteComponent>(child);
        RenderChanges::setMode(reg,child,RenderUpdateMode::Tracked);RenderWorldAdapter pure(derived);
        RenderWorldAdapter::Options checked;checked.interpolatePhysics=false;checked.verifyTracked=true;pure.extract(checked);
        reg.get<TransformComponent>(parent).position.x=17;
        const auto inheritedChange=pure.extract(checked);
        CHECK(inheritedChange.compatibilityFallbacks==0 && inheritedChange.changed==1,
              "debug validation distinguishes a compatible ancestor update from an offending child write");
        reg.get<SpriteComponent>(child).color.r=.2f;RenderChanges::mark(reg,parent,RenderDirty::Transform);
        const auto localViolation=pure.extract(checked);
        CHECK(localViolation.compatibilityFallbacks==1,"a simultaneous announced ancestor change cannot hide an unnotified local appearance write");
    }
    {
        Scene batch;auto& reg=batch.getRegistry();
        std::vector<entt::entity> entities;
        for(int i=0;i<300;++i) {
            const auto e=batch.createEntity("bulk").getHandle();reg.emplace<SpriteComponent>(e);
            RenderChanges::setMode(reg,e,RenderUpdateMode::Tracked);entities.push_back(e);
        }
        RenderWorldAdapter adapter(batch);RenderWorldAdapter::Options bulkOptions;bulkOptions.interpolatePhysics=false;
        adapter.extract(bulkOptions);
        auto& journal=RenderChanges::journal(reg);journal.pending.clear();
        for(auto e:entities) {auto& state=reg.get<RenderTrackingState>(e);state.dirty=RenderDirty::None;state.queued=false;}
        for(auto e:entities) reg.get<TransformComponent>(e).position.x=7;
        RenderChanges::markRange(reg,entities.data(),entities.size(),RenderDirty::Transform);
        RenderChanges::markMatching<SpriteComponent>(reg,RenderDirty::Appearance);
        CHECK(journal.pending.size()==entities.size(),"bulk overlapping notifications queue each entity once");
        CHECK(reg.get<RenderTrackingState>(entities[0]).dirty==(RenderDirty::Transform|RenderDirty::Appearance),"bulk notifications merge dirty flags");
        journal.pending.clear(); // legacy consumption must not consume independent subscribers
        const auto changed=adapter.extract(bulkOptions);
        CHECK(changed.changed==entities.size(),"bulk notifications reach independent extraction subscribers");
        CHECK(adapter.extract(bulkOptions).changed==0,"bulk changes do not create perpetual updates");
        const auto dead=entities.back();batch.destroyEntity(Entity(dead,&batch));
        RenderChanges::markRange(reg,&dead,1);RenderChanges::markRange(reg,nullptr,100);
        CHECK(adapter.extract(bulkOptions).snapshot.size()==entities.size()-1,"bulk ignores dead handles and null spans");
    }
    return TestHarness::finish("render extraction");
}
