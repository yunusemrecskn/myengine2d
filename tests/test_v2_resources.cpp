#include "FakeGraphicsDevice.h"
#include "Renderer/V2/RendererContext.h"
#include "Renderer/V2/RenderWorld.h"
#include "TestHarness.h"
#include <memory>
#include <random>
#include <type_traits>

namespace {
struct PoolItemTag;
using PoolItemId=RenderV2::ResourceId<PoolItemTag>;
static_assert(sizeof(PoolItemId)==16,"resource IDs stay CPU-side and compact");
static_assert(std::is_trivially_copyable<PoolItemId>::value,"IDs can be stored in snapshots");
static_assert(!std::is_convertible<RenderV2::TextureId,RenderV2::TargetId>::value,"resource kinds cannot alias");
}
int main() {
    const TestHarness::Init harness("V2 resources");
    using namespace RenderV2;
    {
        ResourcePool<int,PoolItemTag,3> pool(101),other(202);
        const auto first=pool.insert(10);
        CHECK(first && pool.get(first) && *pool.get(first)==10,"typed ID resolves value");
        CHECK(!other.get(first),"wrong owner rejected");
        const auto erased=pool.erase(first);
        CHECK(erased && *erased==10 && !pool.get(first),"erase returns native value and invalidates ID");
        const auto second=pool.insert(20);
        CHECK(second.slot==first.slot && second.generation!=first.generation,"slot reuse increments generation");
        pool.erase(second);const auto third=pool.insert(30);pool.erase(third);
        const auto fourth=pool.insert(40);
        CHECK(fourth.slot!=first.slot,"generation exhausted slot is permanently retired");
        CHECK(!pool.get(first) && !pool.get(second) && !pool.get(third),"generation wrap cannot revive stale IDs");
        int sum=0;pool.drain([&](int value){sum+=value;});
        CHECK(sum==40 && pool.size()==0 && !pool.get(fourth),"drain releases each live resource exactly once");
        pool.drain([&](int value){sum+=value;});CHECK(sum==40,"repeated drain is idempotent");
    }
    {
        ResourcePool<int,PoolItemTag> pool(303);
        struct Live {PoolItemId id;int value;};
        std::vector<Live> live;std::vector<PoolItemId> stale;
        std::mt19937 random(20261027);
        bool correct=true;
        for(int i=0;i<20000;++i) {
            if(!live.empty() && random()%2==0) {
                const auto index=random()%live.size();const auto item=live[index];
                const auto value=pool.erase(item.id);
                correct &= value && *value==item.value && !pool.get(item.id);
                stale.push_back(item.id);live[index]=live.back();live.pop_back();
            } else live.push_back({pool.insert(i),i});
            if(i%64==0) {
                correct &= pool.size()==live.size();
                for(const auto& item:live) {const auto* value=pool.get(item.id);correct &= value && *value==item.value;}
                for(const auto id:stale) correct &= pool.get(id)==nullptr;
            }
        }
        CHECK(correct,"20000 mixed allocate/erase operations preserve values and reject every stale ID");
    }
    FakeGraphicsDevice device,otherDevice;RHI::setDevice(&device);
    {
        RendererContext first(device),second(device);
        CHECK(first.capabilities().valid && first.capabilities().maxTextureDimension==16384 && first.capabilities().backend==RenderBackend::OpenGL,
              "capabilities expose active device limits rather than infer a backend tier");
        CHECK(first.createTarget(16385,1).error==ResourceError::InvalidDescriptor,"typed target validates hardware extent before native allocation");
        auto a=first.createTarget(64,32),b=second.createTarget(64,32);
        CHECK(a && b && a.value.owner!=b.value.owner,"contexts on the same device have independent owner identities");
        CHECK(first.destroy(b.value)==ResourceError::InvalidHandle && second.counts().targets==1,
              "same-device foreign-context handle cannot delete a resource");
        const auto old=a.value;const auto physical=first.legacyTarget(old);
        CHECK(physical && first.bind(old)==ResourceError::None && device.bound==physical,"typed target adapts to actual backend");
        device.failCreate=true;const auto failed=first.createTarget(128,64);
        CHECK(!failed && failed.error==ResourceError::BackendFailure && first.legacyTarget(old)==physical,
              "allocation failure preserves existing resources and returns error");
        device.failCreate=false;
        CHECK(first.createTarget(0,64).error==ResourceError::InvalidDescriptor,"invalid target rejected before backend");
        device.bufferLimit=64;QuadInstance quad{};
        CHECK(first.createInstances(&quad,2).error==ResourceError::InvalidDescriptor,"typed instances respect physical device byte limit");
        SpriteTransform transform{};SpriteAppearance appearance{};
        SpriteStreamUpdate oversized{&transform,&appearance,3,nullptr,0,nullptr,0};
        CHECK(first.createSprites(oversized).error==ResourceError::InvalidDescriptor,"typed sprite streams respect physical device byte limit");
        device.bufferLimit=std::numeric_limits<std::ptrdiff_t>::max();
        CHECK(first.destroy(old)==ResourceError::None,"typed target destruction");
        const auto replacement=first.createTarget(32,32);
        CHECK(replacement && replacement.value.slot==old.slot && replacement.value.generation!=old.generation,
              "typed target uses generational slot reuse");
        CHECK(first.bind(old)==ResourceError::InvalidHandle && !first.legacyTarget(old),"stale target rejected at adapter boundary");
        ResourceError wrongThread=ResourceError::None,wrongShutdown=ResourceError::None,foreignConstruction=ResourceError::None;
        std::thread worker([&]{
            wrongThread=first.createTarget(1,1).error;wrongShutdown=first.shutdown();
            RendererContext foreign(device);foreignConstruction=foreign.createTarget(1,1).error;
        });worker.join();
        CHECK(wrongThread==ResourceError::WrongThread && wrongShutdown==ResourceError::WrongThread && first.counts().targets==1,
              "foreign thread cannot allocate or drain device resources");
        CHECK(foreignConstruction==ResourceError::WrongThread,"constructing a context on a worker cannot bypass device affinity");
        RHI::setDevice(&otherDevice);
        CHECK(first.status()==ResourceError::WrongDevice && first.createTarget(1,1).error==ResourceError::WrongDevice,
              "legacy bridge cannot issue commands on a different current device");
        RHI::setDevice(&device);
        CHECK(first.shutdown()==ResourceError::None && first.counts().targets==0,"context shutdown drains native targets");
        CHECK(first.status()==ResourceError::Closed && first.createTarget(1,1).error==ResourceError::Closed,"closed context cannot be reused");
        CHECK(!first.capabilities().valid,"closed context does not advertise stale device capabilities");
        second.shutdown();
    }
    {
        RendererContext context(device),foreign(device);
        const unsigned char red[]={200,30,10,255},green[]={20,180,70,255};
        TextureDesc desc;desc.width=desc.height=1;desc.pixels=red;desc.generateMipmaps=false;
        const auto texture=context.createTexture({desc,sizeof(red)});auto old=context.lease(texture.value);
        const auto oldNative=context.legacyTexture(old.value);
        CHECK(texture && old && oldNative && !foreign.legacyTexture(old.value),"a version lease resolves only in its owning context");
        desc.pixels=green;
        CHECK(context.replace(texture.value,{desc,sizeof(green)})==ResourceError::None && context.legacyTexture(texture.value)!=oldNative,
              "texture replace publishes a new version without changing the typed identity");
        auto current=context.lease(texture.value);const auto currentNative=context.legacyTexture(current.value);
        CHECK(device.textures.at(oldNative).pixels[0]==200 && device.textures.at(currentNative).pixels[0]==20,
              "old CPU readers retain the previous texture contents after replacement");
        device.failCreate=true;
        CHECK(context.replace(texture.value,{desc,sizeof(green)})==ResourceError::BackendFailure && context.legacyTexture(texture.value)==currentNative,
              "failed replacement preserves current and pinned old versions");
        device.failCreate=false;
        CHECK(context.destroy(texture.value)==ResourceError::None && !context.lease(texture.value) &&
              context.legacyTexture(old.value)==oldNative && context.legacyTexture(current.value)==currentNative,
              "logical destroy invalidates the ID immediately while leased versions remain usable");
        const auto retired=context.lifetimeStats();
        CHECK(retired.versions==2 && retired.retiredVersions==2 && retired.estimatedBytes==8 && retired.retiredEstimatedBytes==8,
              "retired pinned versions and estimated bytes remain visible in lifetime accounting");
        std::thread worker([version=std::move(old.value)]() mutable {version={};});worker.join();
        CHECK(device.textures.count(oldNative)==1 && context.lifetimeStats().pendingDeletionVersions==1,
              "last worker release queues native deletion without calling the graphics API");
        CHECK(context.collectGarbage()==ResourceError::None && !device.textures.count(oldNative) && device.textures.count(currentNative)==1,
              "owner-thread collection retires only the version whose readers finished");
        current.value={};context.collectGarbage();
        CHECK(context.lifetimeStats().versions==0 && !device.wrongThreadDelete,"all native versions are released on the owner thread");
    }
    {
        RendererContext context(device);
        const auto target=context.createTarget(4,8);auto pinned=context.lease(target.value);auto sampled=context.texture(target.value);
        const auto native=context.legacyTarget(pinned.value),color=context.legacyTexture(sampled.value);
        CHECK(pinned && sampled && context.destroy(target.value)==ResourceError::None && !context.legacyTarget(target.value) &&
              context.bind(pinned.value)==ResourceError::None,"a leased target can still be bound after its public slot is retired");
        pinned.value={};context.collectGarbage();
        CHECK(device.targets.count(native)==1 && device.textures.count(color)==1,"sampled attachment pins its entire parent target");
        sampled.value={};context.collectGarbage();
        CHECK(!device.targets.count(native) && !device.textures.count(color) && context.lifetimeStats().versions==0,
              "attachment release retires parent and color together exactly once");
    }
    {
        RendererContext context(device);QuadInstance quad{};quad.center.x=11;
        const auto buffer=context.createInstances(&quad,1);auto pinned=context.lease(buffer.value);const auto native=context.legacyInstances(pinned.value);
        quad.center.x=29;
        CHECK(context.update(buffer.value,&quad,1)==ResourceError::None && context.legacyInstances(buffer.value)!=native &&
              device.instances.at(native)[0].center.x==11 && device.instances.at(context.legacyInstances(buffer.value))[0].center.x==29,
              "updating a leased instance stream uses copy-on-write and preserves its old contents");
        pinned.value={};context.collectGarbage();const auto current=context.legacyInstances(buffer.value);quad.center.x=41;
        CHECK(context.update(buffer.value,&quad,1)==ResourceError::None && context.legacyInstances(buffer.value)==current && !device.instances.count(native),
              "unleased instance updates keep the native fast path and release the old version");
        SpriteTransform transform{};transform.center.x=7;SpriteAppearance appearance{};appearance.color=17;
        SpriteStreamUpdate update{&transform,&appearance,1,nullptr,0,nullptr,0};
        const auto sprites=context.createSprites(update);auto spriteVersion=context.lease(sprites.value);const auto oldNative=context.legacySprites(spriteVersion.value);
        transform.center.x=33;appearance.color=91;
        CHECK(context.update(sprites.value,update)==ResourceError::None && context.legacySprites(sprites.value)!=oldNative &&
              device.sprites.at(oldNative).transforms[0].center.x==7 && device.sprites.at(oldNative).appearances[0].color==17 &&
              device.sprites.at(context.legacySprites(sprites.value)).appearances[0].color==91,
              "leased split streams clone both full canonical arrays even when changed ranges are empty");
        device.failCreate=true;const auto before=context.legacySprites(sprites.value);auto currentVersion=context.lease(sprites.value);
        CHECK(context.update(sprites.value,update)==ResourceError::BackendFailure && context.legacySprites(sprites.value)==before,
              "failed copy-on-write allocation preserves the currently published sprite version");
        device.failCreate=false;
    }
    {
        RendererContext context(device);ShaderDesc desc;desc.glsl="first";std::string diagnostic;
        const auto shader=context.createShader(desc,diagnostic);auto pinned=context.lease(shader.value);const auto old=context.legacyShader(pinned.value);
        desc.glsl="second";
        CHECK(shader && pinned && context.replace(shader.value,desc,diagnostic)==ResourceError::None &&
              context.legacyShader(shader.value)!=old && device.shaders.at(old)=="first","shader reload publishes a version while old readers keep the last program");
        device.failCreate=true;const auto current=context.legacyShader(shader.value);
        CHECK(context.replace(shader.value,desc,diagnostic)==ResourceError::BackendFailure && !diagnostic.empty() && context.legacyShader(shader.value)==current,
              "failed shader reload preserves the current working program and returns its diagnostic");
        device.failCreate=false;
        CHECK(context.destroy(shader.value)==ResourceError::None && context.legacyShader(pinned.value)==old && !context.legacyShader(shader.value),
              "typed shader destruction respects pinned program versions");
    }
    {
        RendererContext context(device);TextureDesc desc;desc.width=desc.height=1;desc.generateMipmaps=false;
        const auto texture=context.createTexture({desc});const auto native=context.legacyTexture(texture.value);
        RenderWorld world;ItemData item;item.material.textureVersion=context.lease(texture.value).value;
        const auto id=world.create(item).first;item.material.textureVersion={};auto snapshot=world.freeze();
        context.destroy(texture.value);world.erase(id);context.collectGarbage();
        CHECK(device.textures.count(native)==1 && snapshot.get(id) && snapshot.get(id)->material->textureVersion,
              "an immutable snapshot pins material resources after world erase and logical texture destroy");
        std::thread reader([snapshot=std::move(snapshot)]() mutable {snapshot={};});reader.join();context.collectGarbage();
        CHECK(!device.textures.count(native) && world.size()==0 && context.lifetimeStats().versions==0,
              "dead world slots release material references and the final snapshot may retire on a worker");
    }
    {
        TextureLease survivor;TextureHandle native=0;
        {
            RendererContext context(device);TextureDesc desc;desc.width=desc.height=1;
            const auto texture=context.createTexture({desc});survivor=context.lease(texture.value).value;native=context.legacyTexture(survivor);
            CHECK(context.shutdown()==ResourceError::None && !context.legacyTexture(survivor) && !device.textures.count(native),
                  "context close releases native storage once and invalidates surviving CPU leases");
        }
        std::thread worker([version=std::move(survivor)]() mutable {version={};});worker.join();
        CHECK(!device.wrongThreadDelete,"a lease may outlive its context and release safely from a worker");
    }
    {
        RendererContext context(device);std::vector<TextureLease> pins;TextureDesc desc;desc.width=desc.height=1;desc.generateMipmaps=false;
        for(int i=0;i<512;++i) {const auto texture=context.createTexture({desc});pins.push_back(context.lease(texture.value).value);context.destroy(texture.value);}
        std::atomic<bool> start{false};std::vector<std::thread> readers;
        for(int worker=0;worker<4;++worker) {
            std::vector<TextureLease> batch;
            for(std::size_t i=worker;i<pins.size();i+=4) batch.push_back(std::move(pins[i]));
            readers.emplace_back([&start,batch=std::move(batch)]() mutable {while(!start.load(std::memory_order_acquire)) std::this_thread::yield();batch.clear();});
        }
        start.store(true,std::memory_order_release);context.shutdown();for(auto& reader:readers) reader.join();
        CHECK(context.lifetimeStats().versions==0 && !device.wrongThreadDelete,"concurrent final releases and context close cannot double-delete or use a freed retirement record");
    }
    {
        RendererContext context(device);TextureDesc desc;desc.width=desc.height=2;desc.generateMipmaps=false;
        const unsigned char padded[]={1,2,3,255,4,5,6,255,91,92,93,94,7,8,9,255,10,11,12,255};desc.pixels=padded;
        const auto texture=context.createTexture({desc,sizeof(padded),12});const auto native=context.legacyTexture(texture.value);
        const std::vector<unsigned char> packed={1,2,3,255,4,5,6,255,7,8,9,255,10,11,12,255};
        CHECK(texture && device.textures.at(native).pixels==packed,"sized texture upload copies padded rows without reading final-row padding");
        CHECK(context.createTexture({desc,sizeof(padded)-1,12}).error==ResourceError::InvalidDescriptor &&
              context.createTexture({desc,sizeof(padded),7}).error==ResourceError::InvalidDescriptor &&
              context.createTexture({desc,sizeof(padded),std::numeric_limits<std::size_t>::max()}).error==ResourceError::InvalidDescriptor,
              "short input spans, short row strides and overflowing padded row ranges are rejected before native allocation");
        CHECK(context.replace(texture.value,{desc,sizeof(padded)-1,12})==ResourceError::InvalidDescriptor && context.legacyTexture(texture.value)==native,
              "invalid sized replacement preserves the previous resource version");
        desc.pixels=reinterpret_cast<const void*>(std::uintptr_t(1));
        CHECK(context.createTexture({desc,0,12}).error==ResourceError::InvalidDescriptor,"an unsized nonnull upload is rejected without dereferencing its source");
        desc.pixels=nullptr;
        CHECK(context.createTexture({desc,1}).error==ResourceError::InvalidDescriptor && bool(context.createTexture({desc})),
              "allocation-only textures require an explicitly empty source span");
        const auto output=context.createTarget(4,8);auto targetVersion=context.lease(output.value).value;
        const auto reads=device.readbacks;
        CHECK(context.readback(output.value,127).error==ResourceError::BudgetExceeded && device.readbacks==reads,
              "readback byte budget is checked before backend read or allocation");
        const auto image=context.readback(output.value,128);
        CHECK(image && image.value.width==4 && image.value.height==8 && image.value.rowStride==16 && image.value.rgba.size()==128,
              "typed readback validates and reports a tightly packed RGBA8 result");
        device.malformedReadback=true;
        CHECK(context.readback(targetVersion,128).error==ResourceError::BackendFailure,"malformed backend readback cannot escape with a success result");
        device.malformedReadback=false;context.destroy(output.value);
        CHECK(context.readback(output.value,128).error==ResourceError::InvalidHandle && bool(context.readback(targetVersion,128)),
              "explicit readback lease remains usable after its public target identity is retired");
    }
    {
        RendererContext old(device);const auto stale=old.createTarget(8,8);
        device.shutdown();const auto fresh=device.createRenderTarget(8,8,RenderTargetFormat::RGBA8);
        RendererContext uninitialized(device);
        CHECK(uninitialized.createTarget(8,8).error==ResourceError::DeviceUnavailable,"uninitialized device cannot allocate V2 resources");
        CHECK(stale && old.status()==ResourceError::DeviceUnavailable,"device restart invalidates old context anchor");
        old.shutdown();
        CHECK(device.targets.count(fresh)==1,"old context shutdown cannot touch restarted device allocations");
        device.init(nullptr,false);
        CHECK(uninitialized.status()==ResourceError::None,"successful initialization enables the new owner epoch");
    }
    {
        auto owner=std::make_unique<FakeGraphicsDevice>();RHI::setDevice(owner.get());
        auto context=std::make_unique<RendererContext>(*owner);
        const auto target=context->createTarget(4,4);CHECK(bool(target),"outliving context setup");
        RHI::setDevice(nullptr);owner.reset();
        CHECK(context->status()==ResourceError::DeviceUnavailable,"context can safely outlive native owner");
        context.reset();
    }
    RHI::setDevice(nullptr);
    return TestHarness::finish("V2 resources");
}
