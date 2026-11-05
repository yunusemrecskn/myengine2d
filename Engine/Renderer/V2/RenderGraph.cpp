#include "Renderer/V2/RenderGraph.h"
#include "RHI/BufferBounds.h"
#include <algorithm>
#include <queue>
#include <set>
#include <tuple>

namespace RenderV2 {
namespace {
bool writes(Access access) {return access==Access::ColorWrite || access==Access::CopyWrite || access==Access::StorageWrite;}
bool compatible(const GraphTextureDesc& a,const CompiledRenderPlan::Physical& b) {
    return a.width==b.width && a.height==b.height && a.format==b.format;
}
}
RenderGraph::RenderGraph():m_owner(RHI::nextResourceOwnerEpoch()) {}
bool RenderGraph::valid(GraphTexture texture) const {
    return texture.owner==m_owner && texture.slot<m_resources.size() && texture.generation && texture.generation<=m_resources[texture.slot].versions;
}
GraphTexture RenderGraph::texture(GraphTextureDesc desc) {
    if(m_resources.size()>=GraphTexture::invalidSlot) return {};
    const auto slot=static_cast<std::uint32_t>(m_resources.size());m_resources.push_back({std::move(desc),1});++m_revision;
    return {m_owner,slot,1};
}
GraphTexture RenderGraph::next(GraphTexture previous) {
    if(!valid(previous) || previous.generation!=m_resources[previous.slot].versions || previous.generation==std::numeric_limits<std::uint32_t>::max()) return {};
    ++m_resources[previous.slot].versions;++m_revision;return {m_owner,previous.slot,previous.generation+1};
}
PassId RenderGraph::pass(GraphPassDesc desc) {
    if(m_passes.size()>=PassId::invalidSlot) return {};
    const auto slot=static_cast<std::uint32_t>(m_passes.size());m_passes.push_back(std::move(desc));++m_revision;return {m_owner,slot,1};
}
GraphCompileResult RenderGraph::compile() const {
    if(m_compiledRevision==m_revision) return m_compiled;
    const auto fail=[&](GraphError error,std::string message,PassId pass=PassId{},GraphTexture texture=GraphTexture{}) {
        m_compiledRevision=m_revision;m_compiled={{},{error,std::move(message),pass,texture}};return m_compiled;
    };
    struct Use {std::size_t pass;TextureUse use;bool implicit=false;};
    std::vector<std::vector<std::vector<Use>>> uses(m_resources.size());
    auto plan=std::make_shared<CompiledRenderPlan>();plan->m_key=RHI::nextResourceOwnerEpoch();
    std::set<std::tuple<std::uint64_t,std::uint32_t,std::uint32_t>> imported;bool backbuffer=false;
    std::set<TargetLease> importedVersions;
    for(std::size_t r=0;r<m_resources.size();++r) {
        const auto& resource=m_resources[r];const auto& desc=resource.desc;
        const std::uint64_t bpp=desc.format==RenderTargetFormat::RGBA16F?8:4;
        if(desc.width<=0 || desc.height<=0 || (desc.format!=RenderTargetFormat::RGBA8 && desc.format!=RenderTargetFormat::RGBA16F) ||
           !RHI::bufferRangeFits(std::uint64_t(desc.width)*std::uint64_t(desc.height),bpp,std::numeric_limits<std::uint64_t>::max()) ||
           (desc.imported && desc.importedVersion) || (desc.backbuffer && (desc.imported || desc.importedVersion)) ||
           ((desc.imported || desc.importedVersion || desc.backbuffer) && desc.transient) ||
           (!desc.imported && !desc.importedVersion && !desc.backbuffer && desc.initialContent))
            return fail(GraphError::InvalidDescriptor,"invalid texture descriptor: "+desc.name);
        uses[r].resize(resource.versions);
        if(desc.imported && !imported.emplace(desc.imported.owner,desc.imported.slot,desc.imported.generation).second)
            return fail(GraphError::InvalidDescriptor,"import a physical target once and use logical versions: "+desc.name);
        if(desc.importedVersion && !importedVersions.insert(desc.importedVersion).second)
            return fail(GraphError::InvalidDescriptor,"duplicate pinned target import: "+desc.name);
        if(desc.backbuffer) {if(backbuffer) return fail(GraphError::InvalidDescriptor,"duplicate backbuffer import");backbuffer=true;}
        CompiledRenderPlan::Resource compiled;compiled.desc=desc;compiled.bytes=std::uint64_t(desc.width)*std::uint64_t(desc.height)*bpp;
        plan->m_resources.push_back(std::move(compiled));
    }
    std::vector<std::set<std::size_t>> edges(m_passes.size());
    const auto edge=[&](std::size_t a,std::size_t b) {if(a!=b) edges[a].insert(b);};
    for(std::size_t p=0;p<m_passes.size();++p) {
        const auto passId=PassId{m_owner,static_cast<std::uint32_t>(p),1};const auto& pass=m_passes[p];
        std::set<std::uint32_t> readers,writers;unsigned colors=0;
        for(const auto dependency:pass.after) {
            if(dependency.owner!=m_owner || dependency.generation!=1 || dependency.slot>=m_passes.size()) return fail(GraphError::InvalidPass,"foreign pass dependency",passId);
            if(dependency.slot==p) return fail(GraphError::Cycle,"pass depends on itself: "+pass.name,passId);
            edge(dependency.slot,p);
        }
        for(const auto& use:pass.uses) {
            if(!valid(use.texture)) return fail(GraphError::InvalidTexture,"foreign or invalid texture in "+pass.name,passId,use.texture);
            const auto& resource=m_resources[use.texture.slot];
            if(resource.desc.backbuffer && use.access!=Access::ColorWrite && use.access!=Access::Present)
                return fail(GraphError::InvalidBackbuffer,"backbuffer is only a color output/present resource",passId,use.texture);
            if(use.access==Access::ColorWrite) ++colors;
            if(use.access!=Access::ColorWrite && use.load!=LoadOp::Discard) return fail(GraphError::InvalidLoad,"load operation requires a color attachment",passId,use.texture);
            if(writes(use.access)) writers.insert(use.texture.slot);else readers.insert(use.texture.slot);
            uses[use.texture.slot][use.texture.generation-1].push_back({p,use,false});
            if(use.access==Access::ColorWrite && use.load==LoadOp::Load) {
                if(use.texture.generation==1) {
                    if(!resource.desc.initialContent) return fail(GraphError::InvalidLoad,"attachment load has no prior content",passId,use.texture);
                } else {
                    TextureUse previous=use;--previous.texture.generation;previous.access=Access::Sample;
                    uses[use.texture.slot][use.texture.generation-2].push_back({p,previous,true});
                }
            }
        }
        if(colors>1) return fail(GraphError::MultipleColorOutputs,"the current 2D executor accepts one color output per pass",passId);
        for(const auto resource:writers) if(readers.count(resource))
            return fail(GraphError::Feedback,"pass samples/copies a physical image it writes; use explicit history: "+pass.name,passId,{m_owner,resource,1});
    }
    for(std::size_t r=0;r<uses.size();++r) {
        std::optional<std::size_t> lastWriter;std::vector<std::size_t> readers;
        for(std::size_t version=0;version<uses[r].size();++version) {
            const auto texture=GraphTexture{m_owner,static_cast<std::uint32_t>(r),static_cast<std::uint32_t>(version+1)};
            std::optional<std::size_t> writer;StoreOp store=StoreOp::Store;
            for(const auto& use:uses[r][version]) if(!use.implicit && writes(use.use.access)) {
                if(writer) return fail(GraphError::MultipleWriters,"each logical version must have one writer",{m_owner,static_cast<std::uint32_t>(use.pass),1},texture);
                writer=use.pass;store=use.use.store;
            }
            if(writer) {
                if(lastWriter) edge(*lastWriter,*writer);
                for(const auto read:readers) edge(read,*writer);
                readers.clear();lastWriter=writer;
            }
            for(const auto& use:uses[r][version]) if(use.implicit || !writes(use.use.access)) {
                if(!writer && !(version==0 && m_resources[r].desc.initialContent))
                    return fail(GraphError::MissingProducer,"read has no producer: "+m_resources[r].desc.name,{m_owner,static_cast<std::uint32_t>(use.pass),1},texture);
                if(writer && store==StoreOp::Discard) return fail(GraphError::DiscardedContent,"read follows discarded attachment content",{m_owner,static_cast<std::uint32_t>(use.pass),1},texture);
                if(writer) edge(*writer,use.pass);
                readers.push_back(use.pass);
            }
        }
    }
    std::vector<std::size_t> indegree(m_passes.size(),0);
    for(const auto& list:edges) for(const auto next:list) ++indegree[next];
    std::priority_queue<std::size_t,std::vector<std::size_t>,std::greater<std::size_t>> ready;
    for(std::size_t i=0;i<indegree.size();++i) if(!indegree[i]) ready.push(i);
    std::vector<std::size_t> order;
    while(!ready.empty()) {const auto p=ready.top();ready.pop();order.push_back(p);for(const auto next:edges[p]) if(!--indegree[next]) ready.push(next);}
    if(order.size()!=m_passes.size()) return fail(GraphError::Cycle,"resource versions and explicit dependencies form a cycle");
    for(std::size_t index=0;index<order.size();++index) {
        const auto p=order[index];plan->m_steps.push_back({{m_owner,static_cast<std::uint32_t>(p),1},m_passes[p],{}});
        for(const auto& use:m_passes[p].uses) {
            auto& resource=plan->m_resources[use.texture.slot];resource.first=std::min(resource.first,index);resource.last=std::max(resource.last,index);
        }
    }
    std::vector<std::size_t> resources(m_resources.size());
    for(std::size_t i=0;i<resources.size();++i) resources[i]=i;
    std::stable_sort(resources.begin(),resources.end(),[&](auto a,auto b){return plan->m_resources[a].first<plan->m_resources[b].first;});
    std::vector<std::size_t> availableAfter;std::vector<bool> reusable;
    for(const auto r:resources) {
        auto& resource=plan->m_resources[r];
        if(resource.desc.imported || resource.desc.importedVersion || resource.desc.backbuffer || resource.first==std::numeric_limits<std::size_t>::max()) continue;
        std::size_t physical=plan->m_physical.size();
        if(resource.desc.transient) for(std::size_t i=0;i<plan->m_physical.size();++i)
            if(reusable[i] && availableAfter[i]<resource.first && compatible(resource.desc,plan->m_physical[i])) {physical=i;break;}
        if(physical==plan->m_physical.size()) {
            plan->m_physical.push_back({resource.desc.width,resource.desc.height,resource.desc.format,resource.bytes});
            availableAfter.push_back(resource.last);reusable.push_back(resource.desc.transient);
            if(resource.bytes>std::numeric_limits<std::uint64_t>::max()-plan->m_transientBytes)
                return fail(GraphError::InvalidDescriptor,"physical target byte count overflows");
            plan->m_transientBytes+=resource.bytes;
        } else availableAfter[physical]=resource.last;
        resource.physical=physical;
    }
    struct Previous {bool valid=false;Access access=Access::Sample;PassId pass{};std::uint32_t resource=0;};
    std::vector<Previous> previous(m_resources.size()+plan->m_physical.size());
    for(auto& step:plan->m_steps) for(const auto& use:step.pass.uses) {
        const auto& resource=plan->m_resources[use.texture.slot];
        const auto slot=resource.physical==std::numeric_limits<std::size_t>::max()?use.texture.slot:m_resources.size()+resource.physical;
        auto& old=previous[slot];
        if(old.valid && (writes(old.access) || writes(use.access) || old.resource!=use.texture.slot))
            step.barriers.push_back({use.texture,old.access,use.access,old.pass,old.resource!=use.texture.slot});
        old={true,use.access,step.id,use.texture.slot};
    }
    m_compiledRevision=m_revision;m_compiled={std::move(plan),{}};return m_compiled;
}

GraphExecutor::GraphExecutor(RendererContext& context,std::uint64_t budget):m_context(context),m_budget(budget) {}
GraphExecutor::~GraphExecutor() {for(const auto target:m_targets) m_context.destroy(target);}
GraphExecuteError GraphExecutor::execute(const CompiledRenderPlan& plan,const ExecutePass& executePass) {
    ResourceError error;auto* device=m_context.activeDevice(error);if(!device) return GraphExecuteError::ContextUnavailable;
    m_context.collectGarbage();
    if(plan.transientBytes()>m_budget) return GraphExecuteError::BudgetExceeded;
    for(const auto& step:plan.steps()) for(const auto& use:step.pass.uses)
        if(use.access==Access::StorageRead || use.access==Access::StorageWrite || use.access==Access::CopyRead || use.access==Access::CopyWrite)
            return GraphExecuteError::UnsupportedAccess;
    // Resolve once, before any callbacks. Later public-ID retirement cannot
    // silently turn another pass into a backbuffer draw. Explicit plan leases
    // also remain valid when the caller retired the ID before execution.
    std::vector<TargetLease> versions(plan.resources().size());
    std::vector<RenderTargetHandle> targets(plan.resources().size());
    std::set<RenderTargetHandle> imports;
    for(std::size_t i=0;i<plan.resources().size();++i) {
        const auto& resource=plan.resources()[i];
        if(!resource.desc.imported && !resource.desc.importedVersion && !resource.desc.backbuffer) continue;
        if(!resource.desc.backbuffer) {
            if(resource.desc.importedVersion) versions[i]=resource.desc.importedVersion;
            else {const auto pinned=m_context.lease(resource.desc.imported);if(pinned) versions[i]=pinned.value;}
            targets[i]=m_context.legacyTarget(versions[i]);
        }
        const auto native=targets[i];
        int width=0,height=0;
        if((!resource.desc.backbuffer && !native) || !device->targetSize(native,width,height) || width!=resource.desc.width || height!=resource.desc.height)
            return GraphExecuteError::ImportUnavailable;
        // An ID and a lease can refer to the same physical target through two
        // descriptors. Detect that alias before drawing, even across versions.
        if(!resource.desc.backbuffer && !imports.insert(native).second) return GraphExecuteError::ImportAlias;
    }
    if(m_key!=plan.key()) {
        std::vector<TargetId> next;
        for(const auto& desc:plan.physicalTargets()) {
            const auto target=m_context.createTarget(desc.width,desc.height,desc.format);
            if(!target) {for(const auto allocated:next) m_context.destroy(allocated);return GraphExecuteError::AllocationFailed;}
            next.push_back(target.value);
        }
        for(const auto target:m_targets) m_context.destroy(target);
        m_targets=std::move(next);m_key=plan.key();
    }
    for(std::size_t i=0;i<plan.resources().size();++i) {
        const auto& resource=plan.resources()[i];
        if(resource.desc.imported || resource.desc.importedVersion || resource.desc.backbuffer ||
           resource.first==std::numeric_limits<std::size_t>::max()) continue;
        const auto pinned=m_context.lease(m_targets[resource.physical]);if(!pinned) return GraphExecuteError::AllocationFailed;
        versions[i]=pinned.value;targets[i]=m_context.legacyTarget(versions[i]);
    }
    const auto previous=device->currentRenderTarget();
    struct Restore {GraphicsDevice& device;RenderTargetHandle previous;~Restore(){device.bindRenderTarget(previous);}} restore{*device,previous};
    for(const auto& step:plan.steps()) {
        std::vector<Binding> bindings;bindings.reserve(step.pass.uses.size());
        for(const auto& use:step.pass.uses) {
            const auto& resource=plan.resources()[use.texture.slot];
            const auto target=targets[use.texture.slot];
            const auto sampled=resource.desc.backbuffer?0:device->renderTargetTexture(target);
            bindings.push_back({use.texture,sampled,target,use.access});
            if(use.access==Access::ColorWrite) {
                device->bindRenderTarget(target);
                if(use.load==LoadOp::Clear) device->clear(use.clear.r,use.clear.g,use.clear.b,use.clear.a);
            }
        }
        // RHI's existing texture/target transition tracking implements native
        // barriers. The plan records hazards/alias boundaries explicitly;
        // backend load/store discard optimizations are a separate integration.
        if(executePass && !executePass({step,bindings})) return GraphExecuteError::CallbackFailed;
        if(m_context.status()!=ResourceError::None) return GraphExecuteError::ContextUnavailable;
        if(device->hasDeviceError()) return GraphExecuteError::CallbackFailed;
    }
    return GraphExecuteError::None;
}
} // namespace RenderV2
