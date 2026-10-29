#include "FakeGraphicsDevice.h"
#include "Renderer/V2/RendererContext.h"
#include "TestHarness.h"
#include <limits>
#include <thread>

int main() {
    const TestHarness::Init harness("Async readback");
    using namespace RenderV2;
    using State=RHI::ReadbackState;
    const auto padded=RHI::readbackLayout(13,7,256);
    CHECK(padded && padded.rowStride==256 && padded.storageBytes==1792 && padded.outputBytes==364,
          "padded native staging and tight caller output have independent byte counts");
    CHECK(!RHI::readbackLayout(0,7,1) && !RHI::readbackLayout(13,-1,1) && !RHI::readbackLayout(1,1,0) &&
          !RHI::readbackLayout(13,7,256,1791) && !RHI::readbackLayout(1,2,std::numeric_limits<std::uint64_t>::max()),
          "invalid, overflowing or physically oversized layouts are rejected");
    {
        RHI::ReadbackQueue<int> queue;queue.configure({1792,2});
        const auto first=queue.reserve(padded,364);
        CHECK(first && queue.stats().stagingBytes==1792 && queue.stats().peakStagingBytes==1792,
              "the entire padded buffer is charged before native allocation");
        queue.submitted(first.handle);queue.abandon(first.handle);
        CHECK(queue.reserve(RHI::readbackLayout(1,1,1),4).error==RHI::ReadbackError::BudgetExceeded &&
              queue.stats().abandoned==1 && queue.stats().cancelled==1,
              "cancelling pending GPU work cannot immediately reuse its staging budget");
        queue.erase(first.handle,[](auto&){});
        const auto second=queue.reserve(padded,364);queue.erase(second.handle,[](auto&){});
        CHECK(second && second.handle!=first.handle && !queue.get(first.handle) && queue.stats().stagingBytes==0,
              "completed storage can be reused while old native handles stay invalid");
        unsigned releases=0;
        try {
            const auto request=queue.reserve(padded,364);
            RHI::ReadbackReservation rollback(queue,request.handle,[&](auto&){++releases;});
            throw std::bad_alloc();
        } catch(const std::bad_alloc&) {}
        CHECK(releases==1 && queue.empty() && queue.stats().stagingBytes==0 && queue.stats().failed==1,
              "allocation exceptions before submission release native storage and reserved budget");
        queue.configure({4096,1});const auto request=queue.reserve(padded,364);
        CHECK(queue.reserve(RHI::readbackLayout(1,1,1),4).error==RHI::ReadbackError::BudgetExceeded &&
              !queue.configure({4096,2}),"request count and live configuration limits are independent of bytes");
        queue.erase(request.handle,[](auto&){});queue.configure({0,0});
        CHECK(queue.reserve(padded,364).error==RHI::ReadbackError::Unsupported,"zero quotas explicitly disable async readback");
    }
    FakeGraphicsDevice device;RHI::setDevice(&device);device.asyncQueue.configure({256,2});
    {
        RendererContext context(device),other(device);const auto target=context.createTarget(4,4);
        const auto native=context.legacyTarget(target.value);
        auto& pixels=device.textures.at(device.colors.at(native)).pixels;
        for(std::size_t i=0;i<pixels.size();++i) pixels[i]=static_cast<unsigned char>(i*17);
        const auto expected=pixels;const auto reads=device.readbacks;
        CHECK(context.capabilities().asyncReadback.rgba8 && !context.capabilities().asyncReadback.recordingFrame,
              "native async capabilities and device-wide quotas reach the typed boundary");
        CHECK(context.enqueueReadback(target.value,63).error==ResourceError::BudgetExceeded && device.asyncSubmissions==0,
              "caller byte budget is checked before native submission");
        device.beginFrame(false);
        CHECK(context.enqueueReadback(target.value,64).error==ResourceError::InvalidState &&
              context.readback(target.value,64).error==ResourceError::InvalidState,"recording-frame readback rejects explicit unsupported state");
        device.endFrame();
        const auto request=context.enqueueReadback(target.value,64);ReadbackImage output{{91},1,1,4};
        CHECK(request && context.counts().readbacks==1 && context.pollReadback(request.value,output).state==State::Pending && output.rgba==std::vector<unsigned char>{91},
              "Pending leaves caller output intact and keeps its typed ticket live");
        CHECK(other.pollReadback(request.value,output).error==ResourceError::InvalidHandle && other.cancelReadback(request.value)==ResourceError::InvalidHandle,
              "tickets cannot resolve or cancel through a foreign context on the same device");
        ResourceError workerError=ResourceError::None;
        std::thread worker([&]{workerError=context.pollReadback(request.value,output).error;});worker.join();
        CHECK(workerError==ResourceError::WrongThread,"polling cannot call native APIs on a worker");
        context.destroy(target.value);context.collectGarbage();
        CHECK(device.targets.count(native)==1,"the ticket pins its exact target after public identity destruction");
        device.completeReadbacks();
        CHECK(context.pollReadback(request.value,output).state==State::Ready && output.rgba==expected && output.rowStride==16 &&
              output.width==4 && output.height==4,"Ready returns and validates the exact submitted image");
        CHECK(context.pollReadback(request.value,output).error==ResourceError::InvalidHandle && context.counts().readbacks==0,
              "Ready consumes the ticket and duplicate polling is invalid");
        context.collectGarbage();
        CHECK(!device.targets.count(native) && device.readbacks==reads && device.idleCalls==0,
              "completion releases the target without synchronous readback or hidden device waits");
        const auto stats=context.readbackStats();
        CHECK(stats && stats.value.live==0 && stats.value.stagingBytes==0 && stats.value.deliveredBytes==64,
              "device-wide async accounting reports delivery and retirement");
    }
    {
        device.asyncQueue.configure({64,1});RendererContext context(device);const auto target=context.createTarget(4,4);
        const auto request=context.enqueueReadback(target.value,64);
        CHECK(request && context.cancelReadback(request.value)==ResourceError::None && context.counts().readbacks==0,
              "cancel invalidates the public ticket immediately");
        CHECK(context.enqueueReadback(target.value,64).error==ResourceError::BudgetExceeded && device.readbackStats().stagingBytes==64,
              "abandoned native storage still counts against device limits across new requests");
        device.completeReadbacks();context.collectGarbage();const auto next=context.enqueueReadback(target.value,64);
        CHECK(next && next.value!=request.value && context.cancelReadback(request.value)==ResourceError::InvalidHandle,
              "slot reuse increments the generation and cannot revive a cancelled ticket");
        context.shutdown();CHECK(device.readbackStats().abandoned==1 && context.counts().readbacks==0,
              "context close abandons pending native work without waiting or freeing staging early");
        device.completeReadbacks();device.collectReadbacks();
        CHECK(device.readbackStats().live==0 && device.idleCalls==0,"the device can collect after its submitting context has closed");
    }
    {
        RendererContext context(device);const auto target=context.createTarget(4,4);
        device.failAsyncReadback=true;
        CHECK(context.enqueueReadback(target.value,64).error==ResourceError::BackendFailure &&
              context.counts().readbacks==0 && device.readbackStats().live==0,"failed native encoding rolls back both public and native reservations");
        device.failAsyncReadback=false;device.throwAsyncReadback=true;bool caught=false;
        try {context.enqueueReadback(target.value,64);} catch(const std::bad_alloc&) {caught=true;}
        CHECK(caught && context.counts().readbacks==0 && device.readbackStats().stagingBytes==0,
              "native allocation exceptions cannot leak a public ticket or native budget");
        device.throwAsyncReadback=false;device.malformedReadback=true;
        const auto request=context.enqueueReadback(target.value,64);device.completeReadbacks();ReadbackImage output{{31},1,1,4};
        CHECK(context.pollReadback(request.value,output).error==ResourceError::BackendFailure && output.rgba==std::vector<unsigned char>{31} &&
              context.counts().readbacks==0,"malformed completion data is consumed without altering caller output");
        device.malformedReadback=false;device.asyncReadbacks=false;const auto reads=device.readbacks;
        CHECK(context.enqueueReadback(target.value,64).error==ResourceError::Unsupported && device.readbacks==reads,
              "unsupported capability never falls back to a synchronous capture");device.asyncReadbacks=true;
        const auto hdr=context.createTarget(4,4,RenderTargetFormat::RGBA16F);
        CHECK(context.enqueueReadback(hdr.value,128).error==ResourceError::Unsupported,"HDR readback remains explicit unsupported capability");
    }
    {
        RendererContext context(device);const auto target=context.createTarget(4,4);const auto request=context.enqueueReadback(target.value,64);
        device.shutdown();device.init(nullptr,false);ReadbackImage output;
        CHECK(request && context.pollReadback(request.value,output).error==ResourceError::DeviceUnavailable,
              "device epoch changes cannot revive old context tickets");context.shutdown();
        CHECK(context.counts().readbacks==0,"expired owner shutdown releases ticket metadata without touching a new native epoch");
    }
    RHI::setDevice(nullptr);return TestHarness::finish("Async readback");
}
