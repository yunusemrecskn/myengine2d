#include "Renderer/V2/RenderGraph.h"
#include "FakeGraphicsDevice.h"
#include "TestHarness.h"
#include <algorithm>

using namespace RenderV2;
namespace {
GraphTextureDesc target(const char* name,int size=64) {GraphTextureDesc result;result.name=name;result.width=result.height=size;return result;}
TextureUse color(GraphTexture texture,LoadOp load=LoadOp::Clear,StoreOp store=StoreOp::Store) {return {texture,Access::ColorWrite,load,store,{.1f,.2f,.3f,1}};}
TextureUse sample(GraphTexture texture) {return {texture,Access::Sample};}
}
int main() {
    const TestHarness::Init harness("render graph");
    {
        RenderGraph graph;const auto a=graph.texture(target("A")),b=graph.texture(target("B"));
        // Declare the consumer first: logical producers determine the schedule.
        const auto consumer=graph.pass({"consumer",{sample(a),color(b)},{}});
        const auto producer=graph.pass({"producer",{color(a)},{}});
        const auto result=graph.compile();
        CHECK(result && result.plan->steps()[0].id==producer && result.plan->steps()[1].id==consumer,"producer order is independent of pass declaration order");
        CHECK(result.plan->physicalTargets().size()==2,"overlapping input/output lifetimes cannot alias");
        CHECK(result.plan->steps()[1].barriers.size()==1 && result.plan->steps()[1].barriers[0].before==Access::ColorWrite &&
              result.plan->steps()[1].barriers[0].after==Access::Sample,"render-to-sample hazard is recorded in compiled plan");
        CHECK(graph.compile().plan==result.plan,"unchanged graph reuses immutable compiled plan");
        graph.pass({"extra",{sample(b)},{}});
        CHECK(graph.compile().plan!=result.plan && result.plan->steps().size()==2,"graph edits invalidate cache without mutating old plan");
    }
    {
        RenderGraph graph;const auto a=graph.texture(target("A"));
        graph.pass({"write0",{color(a)},{}});const auto a1=graph.next(a);
        graph.pass({"write1",{color(a1,LoadOp::Load)},{}});
        const auto oldRead=graph.pass({"old reader",{sample(a)},{}});
        const auto result=graph.compile();
        CHECK(result && result.plan->steps()[1].id==oldRead,"readers of an old version run before the physical image is overwritten");
        CHECK(!graph.next(a),"next version can only extend the current physical version");
        CHECK(result.plan->physicalTargets().size()==1,"logical versions share one physical target");
    }
    {
        RenderGraph graph;const auto a=graph.texture(target("A")),b=graph.texture(target("B")),c=graph.texture(target("C",128));
        const auto p0=graph.pass({"a write",{color(a)},{}});const auto p1=graph.pass({"a read",{sample(a)},{p0}});
        const auto p2=graph.pass({"b write",{color(b)},{p1}});graph.pass({"b read",{sample(b)},{p2}});
        graph.pass({"large",{color(c)},{p2}});const auto result=graph.compile();
        CHECK(result && result.plan->resources()[a.slot].physical==result.plan->resources()[b.slot].physical,"nonoverlapping equal-size transient targets are reused");
        CHECK(result.plan->resources()[a.slot].physical!=result.plan->resources()[c.slot].physical,"different-size targets cannot reuse storage");
        bool alias=false;for(const auto& step:result.plan->steps()) for(const auto& barrier:step.barriers) alias|=barrier.alias;
        CHECK(alias && result.plan->transientBytes()==(64u*64u+128u*128u)*4u,"alias boundary and actual physical byte budget are reported");
    }
    {
        RenderGraph graph,foreign;const auto a=foreign.texture(target("foreign"));graph.pass({"bad",{sample(a)},{}});
        CHECK(graph.compile().diagnostic.error==GraphError::InvalidTexture,"foreign graph texture rejected");
    }
    {
        RenderGraph graph;const auto a=graph.texture(target("undefined"));graph.pass({"read",{sample(a)},{}});
        CHECK(graph.compile().diagnostic.error==GraphError::MissingProducer,"undefined transient reads rejected");
    }
    {
        RenderGraph graph;const auto a=graph.texture(target("duplicate writers"));graph.pass({"one",{color(a)},{}});graph.pass({"two",{color(a)},{}});
        CHECK(graph.compile().diagnostic.error==GraphError::MultipleWriters,"two writers require separate logical versions");
    }
    {
        RenderGraph graph;const auto a=graph.texture(target("discarded"));graph.pass({"write",{color(a,LoadOp::Clear,StoreOp::Discard)},{}});graph.pass({"read",{sample(a)},{}});
        CHECK(graph.compile().diagnostic.error==GraphError::DiscardedContent,"read after discarded store rejected");
    }
    {
        RenderGraph graph;const auto a=graph.texture(target("load"));graph.pass({"load",{color(a,LoadOp::Load)},{}});
        CHECK(graph.compile().diagnostic.error==GraphError::InvalidLoad,"load requires initialized prior content");
    }
    {
        RenderGraph graph;const auto a=graph.texture(target("feedback")),a1=graph.next(a);
        graph.pass({"feedback",{sample(a),color(a1)},{}});
        CHECK(graph.compile().diagnostic.error==GraphError::Feedback,"sampling a different version of the same written image is still illegal feedback");
    }
    {
        RenderGraph graph;const auto a=graph.texture(target("cycleA")),b=graph.texture(target("cycleB"));
        graph.pass({"A",{sample(b),color(a)},{}});graph.pass({"B",{sample(a),color(b)},{}});
        CHECK(graph.compile().diagnostic.error==GraphError::Cycle,"resource dependency cycle rejected");
    }
    {
        RenderGraph graph;auto desc=target("duplicate import");desc.imported={100,1,1};desc.transient=false;desc.initialContent=true;
        graph.texture(desc);graph.texture(desc);
        CHECK(graph.compile().diagnostic.error==GraphError::InvalidDescriptor,"duplicate physical imports cannot hide a feedback hazard");
    }
    {
        RenderGraph graph;auto desc=target("backbuffer");desc.transient=false;desc.backbuffer=true;desc.initialContent=true;
        const auto image=graph.texture(desc);graph.pass({"sample window",{sample(image)},{}});
        CHECK(graph.compile().diagnostic.error==GraphError::InvalidBackbuffer,"backbuffer cannot be sampled as an ordinary image");
    }
    {
        FakeGraphicsDevice device;RHI::setDevice(&device);RendererContext context(device);
        const auto imported=context.createTarget(64,64);GraphExecutor executor(context);
        RenderGraph graph;const auto a=graph.texture(target("transient"));auto desc=target("output");desc.imported=imported.value;desc.transient=false;
        const auto output=graph.texture(desc);graph.pass({"clear",{color(a)},{}});graph.pass({"copy",{sample(a),color(output)},{}});
        const auto plan=graph.compile().plan;int calls=0;
        CHECK(executor.execute(*plan,[&](const GraphExecutor::PassExecution& execution){++calls;return !execution.bindings.empty();})==GraphExecuteError::None && calls==2,
              "compiled passes execute with resolved owned targets");
        CHECK(executor.retainedTargets()==1 && context.counts().targets==2,"executor owns only physical transient targets");
        CHECK(executor.execute(*plan,[&](const auto&){return false;})==GraphExecuteError::CallbackFailed && device.currentRenderTarget()==0,"failed pass restores caller target");
        GraphExecutor tiny(context,8);
        CHECK(tiny.execute(*plan,{})==GraphExecuteError::BudgetExceeded && tiny.retainedTargets()==0,"memory budget rejects graph before allocating or drawing");
        context.destroy(imported.value);calls=0;
        CHECK(executor.execute(*plan,[&](const auto&){++calls;return true;})==GraphExecuteError::ImportUnavailable && calls==0,
              "retired imported target rejects whole graph before drawing");
        RHI::setDevice(nullptr);
    }
    {
        FakeGraphicsDevice device;RHI::setDevice(&device);
        {
            RendererContext context(device);const auto imported=context.createTarget(64,64);
            auto pinned=context.lease(imported.value);const auto native=context.legacyTarget(pinned.value);
            RenderGraph graph;auto desc=target("pinned import");desc.transient=false;desc.importedVersion=pinned.value;
            const auto image=graph.texture(desc);graph.pass({"write",{color(image)},{}});graph.pass({"read",{sample(image)},{}});
            const auto plan=graph.compile();context.destroy(imported.value);GraphExecutor executor(context);int calls=0;
            CHECK(plan && executor.execute(*plan.plan,[&](const auto& pass){++calls;return pass.bindings[0].target==native;})==GraphExecuteError::None && calls==2,
                  "compiled plan leases keep an imported allocation valid after its public ID is retired");
            RenderGraph duplicate;duplicate.texture(desc);duplicate.texture(desc);
            CHECK(duplicate.compile().diagnostic.error==GraphError::InvalidDescriptor,"duplicate leases cannot hide a physical graph feedback hazard");
        }
        RHI::setDevice(nullptr);
    }
    {
        FakeGraphicsDevice device;RHI::setDevice(&device);
        {
            RendererContext context(device);const auto imported=context.createTarget(64,64);const auto native=context.legacyTarget(imported.value);
            RenderGraph graph;auto desc=target("resolved once");desc.transient=false;desc.imported=imported.value;
            const auto image=graph.texture(desc);graph.pass({"write",{color(image)},{}});graph.pass({"read",{sample(image)},{}});
            const auto plan=graph.compile();GraphExecutor executor(context);int calls=0;
            CHECK(executor.execute(*plan.plan,[&](const auto& pass){
                ++calls;if(calls==1) context.destroy(imported.value);
                return pass.bindings[0].target==native && device.targets.count(native)==1;
            })==GraphExecuteError::None && calls==2,"one execution pins every resolved import across callback-driven public-ID destruction");
            context.collectGarbage();
            CHECK(!device.targets.count(native) && executor.execute(*plan.plan,{})==GraphExecuteError::ImportUnavailable,
                  "temporary execution pins release at completion and the next run rejects a retired ID");
        }
        RHI::setDevice(nullptr);
    }
    {
        FakeGraphicsDevice device;RHI::setDevice(&device);
        {
            RendererContext context(device),foreign(device);const auto imported=context.createTarget(64,64);
            RenderGraph graph;auto byId=target("ID alias");byId.transient=false;byId.imported=imported.value;
            auto byLease=target("lease alias");byLease.transient=false;byLease.initialContent=true;byLease.importedVersion=context.lease(imported.value).value;
            const auto a=graph.texture(byId),b=graph.texture(byLease);graph.pass({"hidden feedback",{color(a),sample(b)},{}});
            const auto plan=graph.compile();GraphExecutor executor(context);int calls=0;
            CHECK(plan && executor.execute(*plan.plan,[&](const auto&){++calls;return true;})==GraphExecuteError::ImportAlias && calls==0,
                  "mixed ID/lease aliases are rejected before any graph draw");
            const auto targetId=foreign.createTarget(64,64);byLease.importedVersion=foreign.lease(targetId.value).value;
            RenderGraph invalid;const auto texture=invalid.texture(byLease);invalid.pass({"foreign",{color(texture)},{}});
            CHECK(executor.execute(*invalid.compile().plan,{})==GraphExecuteError::ImportUnavailable,"foreign-context graph lease cannot resolve on the same device");
        }
        RHI::setDevice(nullptr);
    }
    return TestHarness::finish("render graph");
}
