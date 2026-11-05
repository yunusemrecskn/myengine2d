#pragma once
// Internal Objective-C++ command execution. No Metal types cross the RHI ABI.
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#include <array>
#include <atomic>
#include <cstring>
#include <cstdlib>
#include <functional>
#include <memory>
#include <vector>

#if __has_include(<Metal/MTL4CommandQueue.h>)
#define MYENGINE_HAS_METAL4_SDK 1
#else
#define MYENGINE_HAS_METAL4_SDK 0
#endif

namespace MetalNative {
using Completion=std::function<void(bool,double)>;

#if MYENGINE_HAS_METAL4_SDK
// Completion callbacks may arrive in a different order from GPU execution.
// Publish the frame only after every segment has delivered its feedback.
struct CompletionGroup {
    std::atomic<unsigned> pending{0};
    std::atomic<bool> closed{false},delivered{false},failed{false};
    std::atomic<double> first{0},last{0};
    Completion callback;
    void sample(bool error,double start,double end) {
        if(error) failed.store(true);
        if(start>0 && end>=start) {
            auto value=first.load();while((!value || start<value) && !first.compare_exchange_weak(value,start)) {}
            value=last.load();while(end>value && !last.compare_exchange_weak(value,end)) {}
        }
        pending.fetch_sub(1);deliver();
    }
    void deliver() {
        if(!closed.load() || pending.load() || delivered.exchange(true)) return;
        auto done=std::move(callback);
        const double a=first.load(),b=last.load();
        if(done) done(failed.load(),a>0 && b>=a?(b-a)*1000:-1);
    }
    void close(Completion done) {callback=std::move(done);closed.store(true);deliver();}
};

class API_AVAILABLE(macos(26.0)) Metal4Stream {
    struct Frame {
        id<MTL4CommandAllocator> allocator=nil;
        id<MTLResidencySet> residency=nil;
        NSHashTable* pins=nil;
        NSHashTable* residentPins=nil;
        std::vector<id<MTLAllocation>> allocations;
        bool residencyDirty=false;
        std::vector<id<MTLBuffer>> constants;
        size_t chunk=0,offset=0;
        std::array<id<MTL4ArgumentTable>,3> tables{};
        std::shared_ptr<CompletionGroup> completion;
    };
    id<MTLDevice> m_device=nil;
    id<MTLCommandQueue> m_legacyQueue=nil;
    id<MTL4CommandQueue> m_queue=nil;
    id<MTL4CommandBuffer> m_command=nil;
    id<MTLCommandBuffer> m_legacy=nil;
    id<MTLEvent> m_event=nil;
    std::array<Frame,3> m_frames;
    Frame* m_frame=nullptr;
    uint64_t m_value=0;
    enum class Queue {None,Modern,Legacy};
    Queue m_previous=Queue::None;
    std::shared_ptr<std::atomic<bool>> m_error=std::make_shared<std::atomic<bool>>(false);
    bool m_timestamps=false;
    bool m_allStages=false;
    bool m_eagerEvents=false;
    uint64_t m_submissions=0;
    id<MTL4CommandBuffer> m_reusable=nil;
    id<MTLResidencySet> m_persistentResidency=nil;
    NSHashTable* m_persistentPins=nil;
    bool m_persistentDirty=false;

    void flushModern() {
        if(!m_command) return;
        // The slot's prior GPU work has completed. Preserve unchanged native
        // residency entries; retire only allocations unused by this frame.
        auto& f=*m_frame;
        for(auto it=f.allocations.begin();it!=f.allocations.end();) {
            if(![f.pins containsObject:*it] || [m_persistentPins containsObject:*it]) {
                [f.residency removeAllocation:*it];[f.residentPins removeObject:*it];
                it=f.allocations.erase(it);f.residencyDirty=true;
            } else ++it;
        }
        if(f.residencyDirty) {[f.residency commit];f.residencyDirty=false;}
        if(m_persistentDirty) {[m_persistentResidency commit];m_persistentDirty=false;}
        [m_command useResidencySet:m_frame->residency];
        [m_command endCommandBuffer];
        auto group=m_frame->completion;auto error=m_error;const bool timing=m_timestamps;
        group->pending.fetch_add(1);
        auto options=[MTL4CommitOptions new];
        [options addFeedbackHandler:^(id<MTL4CommitFeedback> feedback) {
            if(feedback.error) error->store(true);
            group->sample(bool(feedback.error),timing?feedback.GPUStartTime:0,timing?feedback.GPUEndTime:0);
        }];
        id<MTL4CommandBuffer> commands[]={m_command};
        [m_queue commit:commands count:1 options:options];
        ++m_submissions;
        // A cross-queue signal is needed only when work actually switches
        // queues. Keep redundant synchronization commands out of the frame loop.
        if(m_eagerEvents) [m_queue signalEvent:m_event value:++m_value];
        m_command=nil;m_previous=Queue::Modern;
    }
    void flushLegacy() {
        if(!m_legacy) return;
        [m_legacy encodeSignalEvent:m_event value:++m_value];
        auto group=m_frame->completion;auto error=m_error;const bool timing=m_timestamps;
        group->pending.fetch_add(1);
        [m_legacy addCompletedHandler:^(id<MTLCommandBuffer> command) {
            const bool failed=command.status==MTLCommandBufferStatusError;
            if(failed) error->store(true);
            group->sample(failed,timing?command.GPUStartTime:0,timing?command.GPUEndTime:0);
        }];
        [m_legacy commit];++m_submissions;m_legacy=nil;m_previous=Queue::Legacy;
    }
public:
    bool init(id<MTLDevice> device,id<MTLCommandQueue> legacyQueue,CAMetalLayer* layer) {
        m_device=device;m_legacyQueue=legacyQueue;m_queue=[device newMTL4CommandQueue];m_event=[device newEvent];
        m_reusable=[device newCommandBuffer];
        if(const auto mode=std::getenv("MYENGINE_METAL_BARRIER")) {
            if(std::strcmp(mode,"all") && std::strcmp(mode,"stages")) return false;
            m_allStages=!std::strcmp(mode,"all");
        }
        if(const auto mode=std::getenv("MYENGINE_METAL_EAGER_EVENTS")) {
            if(std::strcmp(mode,"0") && std::strcmp(mode,"1")) return false;
            m_eagerEvents=!std::strcmp(mode,"1");
        }
        if(!m_queue || !m_event || !m_reusable) return false;
        auto persistentDesc=[MTLResidencySetDescriptor new];persistentDesc.initialCapacity=128;
        m_persistentResidency=[device newResidencySetWithDescriptor:persistentDesc error:nil];
        m_persistentPins=[NSHashTable hashTableWithOptions:NSPointerFunctionsStrongMemory|NSPointerFunctionsObjectPointerPersonality];
        if(!m_persistentResidency || !m_persistentPins) return false;
        [m_queue addResidencySet:m_persistentResidency];
        if(layer.residencySet) [m_queue addResidencySet:layer.residencySet];
        for(auto& frame:m_frames) {
            frame.allocator=[device newCommandAllocator];
            auto desc=[MTLResidencySetDescriptor new];desc.initialCapacity=512;
            frame.residency=[device newResidencySetWithDescriptor:desc error:nil];
            frame.pins=[NSHashTable hashTableWithOptions:NSPointerFunctionsStrongMemory|NSPointerFunctionsObjectPointerPersonality];
            frame.residentPins=[NSHashTable hashTableWithOptions:NSPointerFunctionsStrongMemory|NSPointerFunctionsObjectPointerPersonality];
            auto tableDesc=[MTL4ArgumentTableDescriptor new];tableDesc.maxBufferBindCount=8;
            tableDesc.maxTextureBindCount=16;tableDesc.maxSamplerStateBindCount=16;tableDesc.initializeBindings=YES;
            for(auto& table:frame.tables) table=[device newArgumentTableWithDescriptor:tableDesc error:nil];
            if(!frame.allocator || !frame.residency || !frame.pins || !frame.residentPins || !frame.tables[0] || !frame.tables[1] || !frame.tables[2]) return false;
        }
        return true;
    }
    bool failed() const {return m_error->load();}
    uint64_t submissions() const {return m_submissions;}
    bool begin(size_t slot,bool timestamps) try {
        if(failed()) return false;
        m_frame=&m_frames[slot];m_timestamps=timestamps;
        [m_frame->allocator reset];
        [m_frame->pins removeAllObjects];
        m_frame->chunk=m_frame->offset=0;
        m_frame->completion=std::make_shared<CompletionGroup>();
        return true;
    } catch(const std::bad_alloc&) {m_error->store(true);return false;}
    void pin(id object) try {
        if(!object || [m_frame->pins containsObject:object]) return;
        [m_frame->pins addObject:object];
        if([object conformsToProtocol:@protocol(MTLAllocation)] &&
           ![m_persistentPins containsObject:object] && ![m_frame->residentPins containsObject:object]) {
            m_frame->allocations.push_back((id<MTLAllocation>)object);
            [m_frame->residentPins addObject:object];
            [m_frame->residency addAllocation:(id<MTLAllocation>)object];
            m_frame->residencyDirty=true;
        }
    }
    catch(const std::bad_alloc&) {m_error->store(true);}
    // Only immutable built-ins which already live until device shutdown.
    // User shaders, textures, streaming versions and exported targets stay in
    // completion-owned frame sets and can be retired independently.
    void persist(id object) {
        if(!object || [m_persistentPins containsObject:object]) return;
        [m_persistentPins addObject:object];
        if([object conformsToProtocol:@protocol(MTLAllocation)]) {
            [m_persistentResidency addAllocation:(id<MTLAllocation>)object];m_persistentDirty=true;
        }
    }
    uint64_t constants(const void* bytes,size_t length) try {
        auto& f=*m_frame;size_t offset=(f.offset+255)&~size_t(255);
        while(f.chunk<f.constants.size() && (offset>f.constants[f.chunk].length || length>f.constants[f.chunk].length-offset)) {++f.chunk;offset=0;}
        if(f.chunk==f.constants.size()) {
            auto buffer=[m_device newBufferWithLength:std::max<size_t>(65536,length) options:MTLResourceStorageModeShared];
            if(!buffer) {m_error->store(true);return 0;}
            f.constants.push_back(buffer);
        }
        auto buffer=f.constants[f.chunk];pin(buffer);
        std::memcpy(static_cast<char*>(buffer.contents)+offset,bytes,length);f.offset=offset+length;
        return buffer.gpuAddress+offset;
    } catch(const std::bad_alloc&) {m_error->store(true);return 0;}
    bool modern() {
        flushLegacy();
        if(m_command) return true;
        if(m_previous==Queue::Legacy) [m_queue waitForEvent:m_event value:m_value];
        m_command=m_reusable;
        if(!m_command) {m_error->store(true);return false;}
        [m_command beginCommandBufferWithAllocator:m_frame->allocator];
        return true;
    }
    id<MTLCommandBuffer> legacy() {
        flushModern();
        if(!m_legacy) {
            m_legacy=[m_legacyQueue commandBuffer];
            if(m_previous==Queue::Modern && m_legacy) {
                if(!m_eagerEvents) [m_queue signalEvent:m_event value:++m_value];
                [m_legacy encodeWaitForEvent:m_event value:m_value];
            }
            if(!m_legacy) m_error->store(true);
        }
        return m_legacy;
    }
    // External upload/readback commands retain their own native resources.
    void prepareExternal(id<MTLCommandBuffer> command) {
        flushModern();flushLegacy();
        if(m_previous==Queue::Modern) {
            if(!m_eagerEvents) [m_queue signalEvent:m_event value:++m_value];
            [command encodeWaitForEvent:m_event value:m_value];
        }
    }
    void submitExternal(id<MTLCommandBuffer> command) {
        [command encodeSignalEvent:m_event value:++m_value];
        [command commit];++m_submissions;m_previous=Queue::Legacy;
    }
    id<MTL4RenderCommandEncoder> render(MTLRenderPassDescriptor* source) {
        if(!modern()) return nil;
        auto desc=[MTL4RenderPassDescriptor new];desc.colorAttachments[0]=source.colorAttachments[0];
        pin(source.colorAttachments[0].texture);
        auto encoder=[m_command renderCommandEncoderWithDescriptor:desc];
        // Preserve render attachment RAW/WAR/WAW ordering while permitting
        // the next frame's geometry to overlap previous fragment work.
        if(encoder) [encoder barrierAfterQueueStages:MTLStageVertex|MTLStageFragment|MTLStageDispatch|MTLStageBlit
            beforeStages:m_allStages?MTLStageAll:MTLStageFragment visibilityOptions:MTL4VisibilityOptionDevice];
        else m_error->store(true);
        return encoder;
    }
    id<MTL4ComputeCommandEncoder> compute() {
        if(!modern()) return nil;
        auto encoder=[m_command computeCommandEncoder];
        if(encoder) {
            // Compute may read a preceding attachment or buffer. The consumer
            // barrier affects dispatch work, preserving render-stage overlap.
            [encoder barrierAfterQueueStages:MTLStageVertex|MTLStageFragment|MTLStageDispatch|MTLStageBlit
                beforeStages:MTLStageDispatch visibilityOptions:MTL4VisibilityOptionDevice];
            [encoder setArgumentTable:table(2)];
        } else m_error->store(true);
        return encoder;
    }
    id<MTL4ComputeCommandEncoder> transfer() {
        if(!modern()) return nil;
        auto encoder=[m_command computeCommandEncoder];
        if(encoder) [encoder barrierAfterQueueStages:MTLStageVertex|MTLStageFragment|MTLStageDispatch|MTLStageBlit
            beforeStages:MTLStageBlit visibilityOptions:MTL4VisibilityOptionDevice];
        else m_error->store(true);
        return encoder;
    }
    id<MTL4ArgumentTable> table(unsigned stage) {return m_frame->tables[stage];}
    void acquire(id<CAMetalDrawable> drawable) {
        if(modern()) {[m_queue waitForDrawable:drawable];pin(drawable.texture);pin(drawable);}
    }
    void finish(id<CAMetalDrawable> drawable,Completion done) {
        if(m_legacy) {
            if(drawable) [m_legacy presentDrawable:drawable];
            flushLegacy();
        } else {
            flushModern();
            if(drawable) {[m_queue signalDrawable:drawable];[drawable present];}
        }
        if(failed()) m_frame->completion->failed.store(true);
        m_frame->completion->close(std::move(done));
    }
    void drain() {
        flushModern();flushLegacy();
        auto fence=[m_legacyQueue commandBuffer];
        if(!fence) {m_error->store(true);return;}
        if(m_previous==Queue::Modern) {
            if(!m_eagerEvents) [m_queue signalEvent:m_event value:++m_value];
            [fence encodeWaitForEvent:m_event value:m_value];
        }
        [fence commit];[fence waitUntilCompleted];
        if(fence.status==MTLCommandBufferStatusError) m_error->store(true);
        m_previous=Queue::None;
    }
    void abort() {m_command=nil;m_legacy=nil;drain();}
};
#endif

// Metal 4 exposes copies/mip generation in the Blit stage of its compute
// encoder. Keep frame transfers in the same command buffer and residency set.
class TransferEncoder {
    id<MTLBlitCommandEncoder> m_legacy=nil;
#if MYENGINE_HAS_METAL4_SDK
    id<MTL4ComputeCommandEncoder> m_modern=nil;
    Metal4Stream* m_stream=nullptr;
#endif
public:
    TransferEncoder()=default;
    TransferEncoder(id<MTLBlitCommandEncoder> encoder):m_legacy(encoder) {}
#if MYENGINE_HAS_METAL4_SDK
    TransferEncoder(Metal4Stream& stream):m_modern(stream.transfer()),m_stream(&stream) {}
#endif
    explicit operator bool() const {
#if MYENGINE_HAS_METAL4_SDK
        if(m_modern) return true;
#endif
        return m_legacy!=nil;
    }
    void upload(id<MTLBuffer> source,NSUInteger offset,NSUInteger stride,MTLSize size,id<MTLTexture> target) {
#if MYENGINE_HAS_METAL4_SDK
        if(m_modern) {
            m_stream->pin(source);m_stream->pin(target);
            if(!m_stream->failed()) [m_modern copyFromBuffer:source sourceOffset:offset sourceBytesPerRow:stride
                sourceBytesPerImage:0 sourceSize:size toTexture:target destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0,0,0)];
            return;
        }
#endif
        [m_legacy copyFromBuffer:source sourceOffset:offset sourceBytesPerRow:stride sourceBytesPerImage:0
            sourceSize:size toTexture:target destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0,0,0)];
    }
    void read(id<MTLTexture> source,MTLSize size,id<MTLBuffer> target,NSUInteger stride) {
#if MYENGINE_HAS_METAL4_SDK
        if(m_modern) {
            m_stream->pin(source);m_stream->pin(target);
            if(!m_stream->failed()) [m_modern copyFromTexture:source sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0)
                sourceSize:size toBuffer:target destinationOffset:0 destinationBytesPerRow:stride destinationBytesPerImage:0];
            return;
        }
#endif
        [m_legacy copyFromTexture:source sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0)
            sourceSize:size toBuffer:target destinationOffset:0 destinationBytesPerRow:stride destinationBytesPerImage:0];
    }
    void mipmaps(id<MTLTexture> texture) {
#if MYENGINE_HAS_METAL4_SDK
        if(m_modern) {
            m_stream->pin(texture);
            [m_modern barrierAfterEncoderStages:MTLStageBlit beforeEncoderStages:MTLStageBlit visibilityOptions:MTL4VisibilityOptionDevice];
            if(!m_stream->failed()) [m_modern generateMipmapsForTexture:texture];
            return;
        }
#endif
        [m_legacy generateMipmapsForTexture:texture];
    }
    void end() {
#if MYENGINE_HAS_METAL4_SDK
        if(m_modern) {
            [m_modern barrierAfterStages:MTLStageBlit beforeQueueStages:MTLStageAll visibilityOptions:MTL4VisibilityOptionDevice];
            [m_modern endEncoding];m_modern=nil;
        }
#endif
        [m_legacy endEncoding];m_legacy=nil;
    }
};

class ComputeEncoder {
    id<MTLComputeCommandEncoder> m_legacy=nil;
#if MYENGINE_HAS_METAL4_SDK
    id<MTL4ComputeCommandEncoder> m_modern=nil;
    Metal4Stream* m_stream=nullptr;
    bool m_vertexOutput=false;
#endif
public:
    ComputeEncoder()=default;
    ComputeEncoder(id<MTLComputeCommandEncoder> encoder):m_legacy(encoder) {}
#if MYENGINE_HAS_METAL4_SDK
    ComputeEncoder(Metal4Stream& stream,bool vertexOutput):m_modern(stream.compute()),m_stream(&stream),m_vertexOutput(vertexOutput) {}
#endif
    explicit operator bool() const {
#if MYENGINE_HAS_METAL4_SDK
        if(m_modern) return true;
#endif
        return m_legacy!=nil;
    }
    void pipeline(id<MTLComputePipelineState> value) {
#if MYENGINE_HAS_METAL4_SDK
        if(m_modern) {m_stream->pin(value);[m_modern setComputePipelineState:value];return;}
#endif
        [m_legacy setComputePipelineState:value];
    }
    void buffer(id<MTLBuffer> value,NSUInteger offset,unsigned index) {
#if MYENGINE_HAS_METAL4_SDK
        if(m_modern) {m_stream->pin(value);[m_stream->table(2) setAddress:value.gpuAddress+offset atIndex:index];return;}
#endif
        [m_legacy setBuffer:value offset:offset atIndex:index];
    }
    void texture(id<MTLTexture> value,unsigned index) {
#if MYENGINE_HAS_METAL4_SDK
        if(m_modern) {m_stream->pin(value);[m_stream->table(2) setTexture:value.gpuResourceID atIndex:index];return;}
#endif
        [m_legacy setTexture:value atIndex:index];
    }
    void bytes(const void* value,size_t length,unsigned index) {
#if MYENGINE_HAS_METAL4_SDK
        if(m_modern) {
            const auto address=m_stream->constants(value,length);
            if(address) [m_stream->table(2) setAddress:address atIndex:index];
            return;
        }
#endif
        [m_legacy setBytes:value length:length atIndex:index];
    }
    void dispatch(MTLSize groups,MTLSize threads) {
#if MYENGINE_HAS_METAL4_SDK
        if(m_modern) {if(!m_stream->failed()) [m_modern dispatchThreadgroups:groups threadsPerThreadgroup:threads];return;}
#endif
        [m_legacy dispatchThreadgroups:groups threadsPerThreadgroup:threads];
    }
    void bufferBarrier() {
#if MYENGINE_HAS_METAL4_SDK
        if(m_modern) {
            [m_modern barrierAfterEncoderStages:MTLStageDispatch beforeEncoderStages:MTLStageDispatch
                visibilityOptions:MTL4VisibilityOptionDevice];return;
        }
#endif
        [m_legacy memoryBarrierWithScope:MTLBarrierScopeBuffers];
    }
    void end() {
#if MYENGINE_HAS_METAL4_SDK
        if(m_modern) {
            // Culling produces both vertex input and indirect draw arguments;
            // bloom produces fragment inputs. Do not stall future geometry for
            // a compute pass whose outputs are only sampled by fragments.
            const auto stages=MTLStageFragment|(m_vertexOutput?MTLStageVertex:0);
            [m_modern barrierAfterStages:MTLStageDispatch beforeQueueStages:stages
                visibilityOptions:MTL4VisibilityOptionDevice];
            [m_modern endEncoding];m_modern=nil;
        }
#endif
        [m_legacy endEncoding];m_legacy=nil;
    }
};

class RenderEncoder {
    id<MTLRenderCommandEncoder> m_legacy=nil;
    std::array<id<MTLBuffer>,8> m_vertexBuffers{};
#if MYENGINE_HAS_METAL4_SDK
    id<MTL4RenderCommandEncoder> m_modern=nil;
    Metal4Stream* m_stream=nullptr;
    void bytes(const void* data,size_t length,unsigned index,unsigned stage) {
        const auto address=m_stream->constants(data,length);
        if(address) [m_stream->table(stage) setAddress:address atIndex:index];
    }
#endif
public:
    RenderEncoder()=default;
    RenderEncoder(id<MTLRenderCommandEncoder> encoder):m_legacy(encoder) {}
#if MYENGINE_HAS_METAL4_SDK
    RenderEncoder(Metal4Stream& stream,MTLRenderPassDescriptor* desc):m_modern(stream.render(desc)),m_stream(&stream) {
        if(m_modern) {
            [m_modern setArgumentTable:stream.table(0) atStages:MTLRenderStageVertex];
            [m_modern setArgumentTable:stream.table(1) atStages:MTLRenderStageFragment];
        }
    }
#endif
    explicit operator bool() const {
#if MYENGINE_HAS_METAL4_SDK
        if(m_modern) return true;
#endif
        return m_legacy!=nil;
    }
    id<MTLRenderCommandEncoder> native() const {return m_legacy;}
    void end() {
#if MYENGINE_HAS_METAL4_SDK
        [m_modern endEncoding];m_modern=nil;
#endif
        [m_legacy endEncoding];m_legacy=nil;
    }
    void pipeline(id<MTLRenderPipelineState> pso) {
#if MYENGINE_HAS_METAL4_SDK
        if(m_modern) {m_stream->pin(pso);[m_modern setRenderPipelineState:pso];return;}
#endif
        [m_legacy setRenderPipelineState:pso];
    }
    void viewport(MTLViewport value) {
#if MYENGINE_HAS_METAL4_SDK
        if(m_modern) {[m_modern setViewport:value];return;}
#endif
        [m_legacy setViewport:value];
    }
    void scissor(MTLScissorRect value) {
#if MYENGINE_HAS_METAL4_SDK
        if(m_modern) {[m_modern setScissorRect:value];return;}
#endif
        [m_legacy setScissorRect:value];
    }
    void buffer(id<MTLBuffer> value,NSUInteger offset,unsigned index,unsigned stage) {
        if(!stage) m_vertexBuffers[index]=value;
#if MYENGINE_HAS_METAL4_SDK
        if(m_modern) {m_stream->pin(value);[m_stream->table(stage) setAddress:value.gpuAddress+offset atIndex:index];return;}
#endif
        if(stage) [m_legacy setFragmentBuffer:value offset:offset atIndex:index];
        else [m_legacy setVertexBuffer:value offset:offset atIndex:index];
    }
    void vertexOffset(NSUInteger offset,unsigned index) {buffer(m_vertexBuffers[index],offset,index,0);}
    void vertexBytes(const void* value,NSUInteger length,unsigned index) {
#if MYENGINE_HAS_METAL4_SDK
        if(m_modern) {bytes(value,length,index,0);return;}
#endif
        [m_legacy setVertexBytes:value length:length atIndex:index];
    }
    void fragmentBytes(const void* value,NSUInteger length,unsigned index) {
#if MYENGINE_HAS_METAL4_SDK
        if(m_modern) {bytes(value,length,index,1);return;}
#endif
        [m_legacy setFragmentBytes:value length:length atIndex:index];
    }
    void texture(id<MTLTexture> value,unsigned index,unsigned stage=1) {
#if MYENGINE_HAS_METAL4_SDK
        if(m_modern) {
            m_stream->pin(value);
            if(!stage) [m_modern barrierAfterQueueStages:MTLStageFragment|MTLStageDispatch|MTLStageBlit
                beforeStages:MTLStageVertex visibilityOptions:MTL4VisibilityOptionDevice];
            [m_stream->table(stage) setTexture:value.gpuResourceID atIndex:index];return;
        }
#endif
        if(stage) [m_legacy setFragmentTexture:value atIndex:index];else [m_legacy setVertexTexture:value atIndex:index];
    }
    void sampler(id<MTLSamplerState> value,unsigned index,unsigned stage=1) {
#if MYENGINE_HAS_METAL4_SDK
        if(m_modern) {m_stream->pin(value);[m_stream->table(stage) setSamplerState:value.gpuResourceID atIndex:index];return;}
#endif
        if(stage) [m_legacy setFragmentSamplerState:value atIndex:index];else [m_legacy setVertexSamplerState:value atIndex:index];
    }
    void textures(id<MTLTexture> const* values,NSRange range,unsigned stage=1) {
#if MYENGINE_HAS_METAL4_SDK
        if(m_modern) {for(NSUInteger i=0;i<range.length;++i) texture(values[i],unsigned(range.location+i),stage);return;}
#endif
        if(stage) [m_legacy setFragmentTextures:values withRange:range];else [m_legacy setVertexTextures:values withRange:range];
    }
    void samplers(id<MTLSamplerState> const* values,NSRange range,unsigned stage=1) {
#if MYENGINE_HAS_METAL4_SDK
        if(m_modern) {for(NSUInteger i=0;i<range.length;++i) sampler(values[i],unsigned(range.location+i),stage);return;}
#endif
        if(stage) [m_legacy setFragmentSamplerStates:values withRange:range];else [m_legacy setVertexSamplerStates:values withRange:range];
    }
    void resources(id<MTLResource> const* values,NSUInteger count,MTLResourceUsage usage,MTLRenderStages stages) {
#if MYENGINE_HAS_METAL4_SDK
        if(m_modern) {for(NSUInteger i=0;i<count;++i) m_stream->pin(values[i]);return;}
#endif
        [m_legacy useResources:values count:count usage:usage stages:stages];
    }
    void indexed(MTLPrimitiveType type,NSUInteger count,MTLIndexType indexType,id<MTLBuffer> indices,NSUInteger offset,NSUInteger instances=1) {
#if MYENGINE_HAS_METAL4_SDK
        if(m_modern) {if(m_stream->failed()) return;m_stream->pin(indices);[m_modern drawIndexedPrimitives:type indexCount:count indexType:indexType indexBuffer:indices.gpuAddress+offset indexBufferLength:indices.length-offset instanceCount:instances];return;}
#endif
        [m_legacy drawIndexedPrimitives:type indexCount:count indexType:indexType indexBuffer:indices indexBufferOffset:offset instanceCount:instances];
    }
    void indirect(MTLPrimitiveType type,MTLIndexType indexType,id<MTLBuffer> indices,NSUInteger offset,id<MTLBuffer> args,NSUInteger argsOffset) {
#if MYENGINE_HAS_METAL4_SDK
        if(m_modern) {if(m_stream->failed()) return;m_stream->pin(indices);m_stream->pin(args);[m_modern drawIndexedPrimitives:type indexType:indexType indexBuffer:indices.gpuAddress+offset indexBufferLength:indices.length-offset indirectBuffer:args.gpuAddress+argsOffset];return;}
#endif
        [m_legacy drawIndexedPrimitives:type indexType:indexType indexBuffer:indices indexBufferOffset:offset indirectBuffer:args indirectBufferOffset:argsOffset];
    }
    void primitives(MTLPrimitiveType type,NSUInteger start,NSUInteger count) {
#if MYENGINE_HAS_METAL4_SDK
        if(m_modern) {if(m_stream->failed()) return;[m_modern drawPrimitives:type vertexStart:start vertexCount:count];return;}
#endif
        [m_legacy drawPrimitives:type vertexStart:start vertexCount:count];
    }
};
}
