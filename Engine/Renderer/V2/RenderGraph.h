#pragma once
#include "Renderer/V2/RendererContext.h"
#include <functional>
#include <string>

namespace RenderV2 {
struct GraphTextureTag;struct PassTag;
// Generation encodes the logical version. next() preserves the physical image;
// readers of an older version must finish before the next version overwrites it.
using GraphTexture=ResourceId<GraphTextureTag>;
using PassId=ResourceId<PassTag>;
enum class Access : std::uint8_t { Sample, ColorWrite, CopyRead, CopyWrite, StorageRead, StorageWrite, Present, Readback };
enum class LoadOp : std::uint8_t { Discard, Clear, Load };
enum class StoreOp : std::uint8_t { Store, Discard };
struct GraphTextureDesc {
    std::string name;
    int width=0,height=0;
    RenderTargetFormat format=RenderTargetFormat::RGBA8;
    TargetId imported{};
    bool backbuffer=false;
    bool transient=true;
    bool initialContent=false;
    // Choose an ID resolved at execution time or a pinned allocation version.
    // A compiled plan owns copies of explicit leases and may outlive the IDs.
    TargetLease importedVersion{};
};
struct TextureUse {
    GraphTexture texture{};
    Access access=Access::Sample;
    LoadOp load=LoadOp::Discard;
    StoreOp store=StoreOp::Store;
    glm::vec4 clear{0};
};
struct GraphPassDesc {
    std::string name;
    std::vector<TextureUse> uses;
    std::vector<PassId> after;
};
enum class GraphError : std::uint8_t {
    None, InvalidTexture, InvalidPass, InvalidDescriptor, MultipleWriters, MissingProducer,
    Feedback, DiscardedContent, InvalidLoad, Cycle, MultipleColorOutputs, InvalidBackbuffer
};
struct GraphDiagnostic {GraphError error=GraphError::None;std::string message;PassId pass{};GraphTexture texture{};};

class CompiledRenderPlan {
public:
    struct Barrier {
        GraphTexture texture;
        Access before=Access::Sample,after=Access::Sample;
        PassId source{};
        bool alias=false;
    };
    struct Step {PassId id;GraphPassDesc pass;std::vector<Barrier> barriers;};
    struct Resource {
        GraphTextureDesc desc;
        std::size_t physical=std::numeric_limits<std::size_t>::max();
        std::size_t first=std::numeric_limits<std::size_t>::max(),last=0;
        std::uint64_t bytes=0;
    };
    struct Physical {int width=0,height=0;RenderTargetFormat format=RenderTargetFormat::RGBA8;std::uint64_t bytes=0;};
    const std::vector<Step>& steps() const {return m_steps;}
    const std::vector<Resource>& resources() const {return m_resources;}
    const std::vector<Physical>& physicalTargets() const {return m_physical;}
    std::uint64_t transientBytes() const {return m_transientBytes;}
    std::uint64_t key() const {return m_key;}
private:
    friend class RenderGraph;
    std::uint64_t m_key=0,m_transientBytes=0;
    std::vector<Step> m_steps;
    std::vector<Resource> m_resources;
    std::vector<Physical> m_physical;
};
struct GraphCompileResult {
    std::shared_ptr<const CompiledRenderPlan> plan;
    GraphDiagnostic diagnostic{};
    explicit operator bool() const {return bool(plan);}
};

class RenderGraph {
public:
    RenderGraph();
    GraphTexture texture(GraphTextureDesc desc);
    GraphTexture next(GraphTexture previous);
    PassId pass(GraphPassDesc desc);
    GraphCompileResult compile() const;
private:
    struct Resource {GraphTextureDesc desc;std::uint32_t versions=1;};
    bool valid(GraphTexture texture) const;
    const std::uint64_t m_owner;
    std::uint64_t m_revision=0;
    std::vector<Resource> m_resources;
    std::vector<GraphPassDesc> m_passes;
    mutable std::uint64_t m_compiledRevision=~std::uint64_t(0);
    mutable GraphCompileResult m_compiled;
};

enum class GraphExecuteError : std::uint8_t { None, ContextUnavailable, ImportUnavailable, ImportAlias, UnsupportedAccess, BudgetExceeded, AllocationFailed, CallbackFailed };
class GraphExecutor {
public:
    struct Binding {GraphTexture texture;TextureHandle sampled=0;RenderTargetHandle target=0;Access access;};
    struct PassExecution {const CompiledRenderPlan::Step& step;const std::vector<Binding>& bindings;};
    using ExecutePass=std::function<bool(const PassExecution&)>;
    explicit GraphExecutor(RendererContext& context,std::uint64_t transientBudget=256u*1024u*1024u);
    ~GraphExecutor();
    GraphExecutor(const GraphExecutor&)=delete;
    GraphExecutor& operator=(const GraphExecutor&)=delete;
    GraphExecuteError execute(const CompiledRenderPlan& plan,const ExecutePass& executePass);
    std::size_t retainedTargets() const {return m_targets.size();}
private:
    RendererContext& m_context;
    const std::uint64_t m_budget;
    std::uint64_t m_key=0;
    std::vector<TargetId> m_targets;
};
} // namespace RenderV2
