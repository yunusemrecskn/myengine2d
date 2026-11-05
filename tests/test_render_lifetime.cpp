#include "FakeGraphicsDevice.h"
#include "Renderer/Framebuffer.h"
#include "RHI/BufferBounds.h"
#include "RHI/SpriteStreams.h"
#include "RHI/ResourceSlots.h"
#include "TestHarness.h"
#include "RHI/TextureBounds.h"
#include "RHI/ScissorBounds.h"
#include <limits>
#include <new>

int main() {
    const TestHarness::Init harness("render lifetime and bounds");
    using Status=GraphicsDevice::FrameStatus;
    FakeGraphicsDevice first,second;
    RHI::setDevice(&first);
    {
        Framebuffer fb;
        CHECK(fb.create(64,32),"initial framebuffer allocation");
        const auto original=fb.getHandle(),texture=fb.getColorTexture();
        fb.bind();
        first.failCreate=true;
        CHECK(!fb.resize(128,64),"allocation failure is reported");
        CHECK(fb.isValid() && fb.getHandle()==original && fb.getColorTexture()==texture,
              "failed resize keeps the previous resource");
        CHECK(fb.getWidth()==64 && fb.getHeight()==32 && first.bound==original && first.destroyed==0,
              "failed resize keeps dimensions, binding and ownership");
        CHECK(!fb.create(0,32) && !fb.resize(-1,32) && fb.getHandle()==original,
              "invalid dimensions cannot destroy a valid framebuffer");
        first.failCreate=false;
        CHECK(fb.resize(128,64) && fb.getHandle()!=original && first.destroyed==1,
              "successful resize retires exactly the old target");
        CHECK(first.bound==fb.getHandle(),"resizing a bound framebuffer keeps it bound");
        RHI::setDevice(&second);
        const auto secondTarget=second.createRenderTarget(32,32,RenderTargetFormat::RGBA8);
        second.bindRenderTarget(secondTarget);
        const auto binds=second.binds;
        CHECK(!fb.isValid() && fb.getColorTexture()==0 && fb.getHandle()==0,"foreign device rejects old framebuffer");
        fb.bind(); fb.unbind(); fb.destroy();
        CHECK(second.targets.count(secondTarget)==1 && second.binds==binds && second.destroyed==0,
              "foreign framebuffer cannot bind or delete a colliding target");
    }
    RHI::setDevice(&first);
    {
        Framebuffer fb;
        CHECK(fb.create(16,16),"framebuffer before same-device restart");
        const auto epoch=first.resourceEpoch();
        first.shutdown();
        const auto fresh=first.createRenderTarget(16,16,RenderTargetFormat::RGBA8);
        CHECK(epoch!=first.resourceEpoch() && !fb.isValid(),"shutdown invalidates resource epoch");
        fb.destroy();
        CHECK(first.targets.count(fresh)==1,"stale target cannot delete a reused slot after restart");
    }
    {
        alignas(FakeGraphicsDevice) unsigned char storage[sizeof(FakeGraphicsDevice)];
        auto* a=new(storage) FakeGraphicsDevice;
        RHI::setDevice(a);
        Framebuffer fb;
        CHECK(fb.create(8,8),"framebuffer before placement reuse");
        const auto epoch=a->resourceEpoch();
        a->~FakeGraphicsDevice();
        auto* b=new(storage) FakeGraphicsDevice;
        RHI::setDevice(b);
        const auto fresh=b->createRenderTarget(8,8,RenderTargetFormat::RGBA8);
        CHECK(b->resourceEpoch()!=epoch && !fb.isValid(),"device address reuse cannot revive old resources");
        fb.destroy();
        CHECK(b->targets.count(fresh)==1 && b->destroyed==0,"ABA owner cannot destroy new device resource");
        RHI::setDevice(nullptr);
        b->~FakeGraphicsDevice();
    }
    CHECK(first.beginFrameStatus(false)==Status::Ready,"ready frame status");
    first.frameAvailable=false;
    CHECK(first.beginFrameStatus(false)==Status::TemporarilyUnavailable,"unavailable frame is transient");
    first.failDuringBegin=true;
    CHECK(first.beginFrameStatus(false)==Status::DeviceLost,"device failure during begin is permanent");
    const auto begins=first.begins;
    CHECK(first.beginFrameStatus(false)==Status::DeviceLost && first.begins==begins,"lost device is not retried");
    constexpr auto max=std::numeric_limits<std::uint64_t>::max();
    {
        constexpr auto high=std::numeric_limits<int>::max(),low=std::numeric_limits<int>::min();
        const auto huge=RHI::clippedScissor(10,20,high,high,64,64);
        CHECK(huge.x==10 && huge.y==20 && huge.width==54 && huge.height==44,"oversized scissor clips without signed overflow");
        const auto flipped=RHI::clippedScissor(10,20,high,high,64,64,true);
        CHECK(flipped.x==10 && flipped.y==0 && flipped.width==54 && flipped.height==44,"backbuffer scissor flip uses wide arithmetic");
        const auto outside=RHI::clippedScissor(low,low,high,high,64,64,true);
        CHECK(outside.width==0 && outside.height==0,"extreme outside scissor remains empty after flip");
        const auto negative=RHI::clippedScissor(10,20,-1,-1,64,64,true);
        CHECK(negative.width==0 && negative.height==0,"negative scissor extents stay empty");
    }
    CHECK(RHI::bufferRangeFits(4,32,128) && !RHI::bufferRangeFits(5,32,128),"exact storage range boundary");
    CHECK(!RHI::bufferRangeFits(max,32,max) && !RHI::bufferRangeFits(1,1,64,65),"multiplication and offset overflow rejected");
    CHECK(RHI::bufferRangeFits(0,32,0) && !RHI::bufferRangeFits(1,0,max),"zero count versus zero stride");
    CHECK(RHI::packedOrderBlocks(std::numeric_limits<size_t>::max())>0,"packed count rounds without overflow");
    CHECK(RHI::spriteOrderingLimit(128)==4,"device limit converted to logical records");
    CHECK(RHI::grownBufferCapacity(257,256,300)==257,"rounded growth cannot exceed device allocation limit");
    CHECK(RHI::grownBufferCapacity(300,256,299)==0,"oversized allocation is rejected");
    CHECK(RHI::grownBufferCapacity(max-1,4096,max)==max-1,"capacity growth cannot overflow");
    bool windows=true;
    for(std::uint64_t alignment:{16u,32u,64u,256u,4096u}) for(std::uint64_t first=0;first<1025;++first) {
        const auto view=RHI::storageWindow(first,123,64,alignment,65536,1024*1024);
        windows &= bool(view) && view.offset%alignment==0 && view.offset%64==0 &&
            view.offset+view.first*64==first*64 && view.range==(view.first+123)*64 &&
            view.range<=65536 && view.offset+view.range<=1024*1024;
    }
    CHECK(windows,"5125 culling descriptor windows preserve alignment, index origin and bounds");
    CHECK(!RHI::storageWindow(max,2,64,256,max,max) && !RHI::storageWindow(3,10,64,256,640,4096),
          "culling window rejects overflow and alignment prefix exceeding descriptor range");
    SpriteTransform t{};SpriteAppearance a{};
    SpriteStreamUpdate tooLarge{&t,&a,std::numeric_limits<size_t>::max(),nullptr,0,nullptr,0};
    CHECK(!SpriteStreamHistory::validUpdate(tooLarge),"unaddressable sprite stream rejected before allocation");
    {
        RHI::ResourceSlots textures,buffers,restarted;
        const auto old=textures.create(3);
        CHECK(old && textures.index(old)==3,"legacy handle resolves the owner slot");
        CHECK(!textures.create(3),"cannot assign two public handles to the same live slot");
        CHECK(buffers.index(old)==RHI::ResourceSlots::invalid,"wrong resource kind rejected");
        CHECK(textures.erase(old) && !textures.erase(old),"double deletion rejected");
        auto fresh=textures.create(3);
        CHECK(fresh!=old && textures.index(old)==RHI::ResourceSlots::invalid,"slot reuse cannot revive stale handle");
        for(int i=0;i<20000;++i) {
            textures.erase(fresh);fresh=textures.create(3);
        }
        CHECK(fresh && textures.index(old)==RHI::ResourceSlots::invalid,"texture identity survives more than 12-bit generation wrap");
        textures.clear();
        const auto other=restarted.create(3);
        CHECK(other!=fresh && restarted.index(fresh)==RHI::ResourceSlots::invalid,"new device table cannot revive previous ID");
        RHI::LegacyHandleSequence last(std::numeric_limits<std::uint32_t>::max()-1ull);
        CHECK(last.next()==std::numeric_limits<std::uint32_t>::max()-1u && last.next()==0 && last.next()==0,
              "legacy ID exhaustion preserves cache sentinel and fails closed without wrap");
    }
    {
        CHECK(RHI::textureExtentFits(16384,16384,16384,4) && !RHI::textureExtentFits(16385,1,16384,4),"texture dimensions enforce usable device ceiling");
        CHECK(!RHI::textureExtentFits(0,4,16384,4) && !RHI::textureExtentFits(-1,4,16384,4),"invalid texture extents rejected before arithmetic");
        CHECK(RHI::pixelRowsFit(3,2,4,16,28) && !RHI::pixelRowsFit(3,2,4,16,27),"padded rows require exact final-row byte coverage");
        CHECK(!RHI::pixelRowsFit(3,2,4,11,24) && !RHI::pixelRowsFit(UINT64_MAX,2,4,0,UINT64_MAX),"short strides and multiplication overflow rejected");
        CHECK(!RHI::pixelRowsFit(1,UINT64_MAX,4,UINT64_MAX,UINT64_MAX),"row-span overflow rejected");
        RHI::ResourceSlots slots;const auto id=slots.create(2),other=slots.create(4);
        CHECK(slots.remap(id,3) && slots.index(id)==3 && slots.handle(2)==0 && slots.handle(3)==id,"transactional native replacement preserves public identity");
        CHECK(!slots.remap(id,4) && slots.index(id)==3 && slots.index(other)==4,"native remap collision preserves both resources");
    }
    RHI::setDevice(nullptr);
    return TestHarness::finish("Render lifetime");
}
