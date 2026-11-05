// GPU integration tests: run explicitly on a machine with a graphics session.
// Every retained/indirect result is compared against the immediate reference
// path on the same backend, including changes made by direct component writes.
#include "Platform/Window.h"
#include "RHI/GraphicsDevice.h"
#include "RHI/IndexedTextures.h"
#if MYENGINE_HAS_METAL
#include "RHI/MetalDevice.h"
#endif
#if MYENGINE_HAS_VULKAN
#include "RHI/VulkanDevice.h"
#endif
#include "Renderer/Renderer2D.h"
#include "Renderer/Lighting2D.h"
#include "Renderer/Framebuffer.h"
#include "Renderer/ScreenCapture.h"
#include "Renderer/ShaderLibrary.h"
#include "Renderer/ShaderCompiler.h"
#include "Renderer/V2/RendererContext.h"
#include "Renderer/V2/RenderWorld.h"
#include "Renderer/V2/SnapshotRenderer.h"
#include "Renderer/V2/RenderGraph.h"
#include "SceneRender/RenderWorldAdapter.h"
#include "Runtime/DefaultSystems.h"
#include "Assets/AssetManager.h"
#include "Scene/Scene.h"
#include "Scene/Hierarchy.h"
#include "SceneRender/SceneRenderer.h"
#include "SceneRender/SpritePackets.h"
#include "Core/Log.h"
#include "TestHarness.h"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <vector>
#include <filesystem>
void imguiFontChecks(Window& window);
#if MYENGINE_HAS_METAL
void metalImGuiChecks(Window& window);
std::vector<std::uint16_t> metalReadHalfTexture(GraphicsDevice&,TextureHandle);
#endif

namespace {
constexpr int kSize = 256;
std::atomic<bool> loggedError{false};
bool expectedNativeFailure=false;
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
// SDL_setenv updates the Windows process environment but not the CRT table
// used by std::getenv in the renderer. Keep both views in sync, and verify
// every switch so reference/optimized and fault-injection checks exercise
// the requested paths on Windows as well as POSIX.
void setTestEnv(const char* name, const char* value, int overwrite) {
    if (!overwrite && std::getenv(name)) return;
#if defined(_WIN32)
    require(_putenv_s(name, value)==0, "CRT test environment update failed");
#endif
    require(SDL_setenv(name,value,1)==0, "SDL test environment update failed");
    const char* actual=std::getenv(name);
    require(actual ? std::strcmp(actual,value)==0 : value[0]=='\0',
            "renderer cannot see requested test environment value");
}
struct RendererScope {
    bool active=true;
    void close() {if(active) {AssetManager::shutdown();Renderer2D::shutdown();active=false;}}
    ~RendererScope() {close();}
};
using Pixels = std::vector<unsigned char>;
Pixels draw(Window& window, Framebuffer& target, Scene& scene, bool reference,
            const glm::mat4& camera = glm::ortho(-128.f,128.f,-128.f,128.f)) {
    setTestEnv("MYENGINE_RENDER_REFERENCE", reference ? "1" : "0", 1);
    require(window.beginFrame(false), "beginFrame failed");
    Renderer2D::resetStats();
    target.bind();
    Renderer2D::clear(.12f,.13f,.18f,1.f);
    SceneRenderer::Options options;
    options.overrideViewProj = &camera;
    options.shaderTime = 1.f;
    require(SceneRenderer::render(scene,kSize,kSize,options), "scene did not render");
    target.unbind();
    window.endFrame();
    Pixels pixels;
    int w=0,h=0;
    require(window.getDevice()->readRenderTarget(target.getHandle(),pixels,w,h), "readback failed");
    require(w==kSize && h==kSize, "wrong readback dimensions");
    require(!window.getDevice()->hasDeviceError() && !loggedError.load(), "GPU/validation error");
    return pixels;
}
void same(const Pixels& expected, const Pixels& actual, const char* label) {
    require(expected.size()==actual.size(), "pixel dimensions differ");
    int delta=0;
    for(size_t i=0;i<actual.size();++i) delta=std::max(delta,std::abs(int(actual[i])-int(expected[i])));
    if(delta>0) {
        std::fprintf(stderr,"%s: max channel delta %d\n",label,delta);
        ScreenCapture::writePNG((std::filesystem::temp_directory_path()/"render-expected.png").u8string(),expected,kSize,kSize);
        ScreenCapture::writePNG((std::filesystem::temp_directory_path()/"render-actual.png").u8string(),actual,kSize,kSize);
        throw std::runtime_error("retained/indirect output differs from reference");
    }
    std::printf("PASS %s\n",label);
}
void check(Window& window, Framebuffer& target, Scene& scene, const char* label) {
    const auto expected=draw(window,target,scene,true);
    same(expected,draw(window,target,scene,false),label);
    same(expected,draw(window,target,scene,false),"unchanged retained frame");
}
void populate(Scene& scene, int count, TextureHandle texture, std::vector<Entity>& entities) {
    entities.clear(); entities.reserve(count);
    for(int i=0;i<count;++i) {
        auto e=scene.createEntity("sprite");
        auto& t=e.getComponent<TransformComponent>();
        t.position={float((i*73)%1024-512),float((i*131)%1024-512),0.f};
        t.rotation.z=float(i%5)*15.f;
        t.scale={i%3==0?-1.f:1.f, .75f+float(i%3)*.25f,1.f};
        auto& s=e.addComponent<SpriteComponent>();
        s.textureID=texture;
        s.size={float(3+i%27),float(3+(i*5)%27)};
        s.color={.15f+float(i%3)*.3f,.2f+float(i%5)*.15f,.8f,float(i%3+1)*.2f};
        s.layer=1;
        entities.push_back(e);
    }
}
void contextChecks(Window& window) {
    using namespace RenderV2;
    auto& dev=*window.getDevice();const auto initial=dev.resourceStats();
    RendererContext context(dev);
    const unsigned char green[]={40,200,80,255};
    TextureDesc image;image.width=image.height=1;image.channels=4;image.pixels=green;image.filter=TextureFilter::Nearest;
    const auto texture=context.createTexture({image,sizeof(green)});
    const auto target=context.createTarget(kSize,kSize);
    require(bool(texture) && bool(target),"V2 texture/target creation failed");
    QuadInstance quad{};quad.axes={160,0,0,160};quad.uvRect={0,0,1,1};
    for(auto& color:quad.colors) color=packRGBA8(glm::vec4(1));
    const auto instances=context.createInstances(&quad,1);require(bool(instances),"V2 instances creation failed");
    SpriteTransform transform{};transform.axes=quad.axes;
    SpriteAppearance appearance{};appearance.uvRect=quad.uvRect;appearance.color=quad.colors[0];
    InstanceRange range{0,1};SpriteStreamUpdate update{&transform,&appearance,1,&range,1,&range,1};
    const auto sprites=context.createSprites(update);require(bool(sprites),"V2 sprites creation failed");
    auto capture=[&](int mode) {
        require(window.beginFrame(false),"V2 begin frame failed");
        require(context.bind(target.value)==ResourceError::None,"V2 target binding failed");
        dev.clear(0,0,0,1);const auto tex=context.legacyTexture(texture.value);
        const auto camera=glm::ortho(-128.f,128.f,-128.f,128.f);
        if(mode==0) {
            BatchDrawDesc draw;draw.instances=&quad;draw.quadCount=1;draw.textures=&tex;
            draw.textureCount=1;draw.viewProjection=camera;dev.submitBatch(draw);
        } else {
            RetainedDrawDesc draw;draw.buffer=mode==1?context.legacyInstances(instances.value):context.legacySprites(sprites.value);
            draw.count=1;draw.textures=&tex;draw.textureCount=1;draw.viewProjection=camera;
            if(mode==1) dev.submitRetained(draw);else dev.submitSpriteBuffer(draw);
        }
        window.endFrame();Pixels pixels;int width=0,height=0;
        require(dev.readRenderTarget(context.legacyTarget(target.value),pixels,width,height),"V2 target readback failed");
        require(width==kSize && height==kSize,"V2 target dimensions wrong");return pixels;
    };
    const auto reference=capture(0);const auto center=(kSize/2*kSize+kSize/2)*4;
    require(reference[center]==40 && reference[center+1]==200 && reference[center+2]==80,"V2 sample did not render the expected color");
    same(reference,capture(1),"V2 typed resources / retained legacy adapter");
    same(reference,capture(2),"V2 typed resources / sprite legacy adapter");
    require(context.destroy(texture.value)==ResourceError::None && !context.legacyTexture(texture.value),"V2 stale texture remained visible");
    const auto replacement=context.createTexture({image,sizeof(green)});
    require(replacement && replacement.value!=texture.value,"V2 texture generation did not change");
    require(context.replace(texture.value,{image,sizeof(green)})==ResourceError::InvalidHandle,"V2 stale replace accepted");
    require(context.shutdown()==ResourceError::None,"V2 shutdown failed");
    const auto final=dev.resourceStats();
    require(final.textures==initial.textures && final.targets==initial.targets,"V2 shutdown leaked logical resources");
    require(!dev.hasDeviceError(),"V2 resource adapter corrupted backend");
    std::printf("PASS V2 context: typed identity / native adapters / generation / lifetime\n");
}

void resourceVersionChecks(Window& window,Framebuffer& target) {
    using namespace RenderV2;auto& device=*window.getDevice();RendererContext context(device);
    SnapshotRenderer renderer(context);const auto firstView=renderer.createView(),secondView=renderer.createView();
    const unsigned char colors[4][4]={{210,30,40,255},{10,50,220,255},{20,190,60,255},{220,170,10,255}};
    TextureDesc desc;desc.width=desc.height=1;desc.filter=TextureFilter::Nearest;desc.generateMipmaps=false;
    desc.pixels=colors[0];const auto left=context.createTexture({desc,sizeof(colors[0])});
    desc.pixels=colors[1];const auto right=context.createTexture({desc,sizeof(colors[1])});
    require(bool(left) && bool(right),"leased texture fixture allocation failed");
    const TextureHandle oldNative[]={context.legacyTexture(left.value),context.legacyTexture(right.value)};
    RenderWorld world;ItemData item;item.transform.axes={70,0,0,70};item.appearance.uvRect={0,0,1,1};
    item.transform.center.x=-48;item.material.textureVersion=context.lease(left.value).value;const auto a=world.create(item).first;
    item.transform.center.x=48;item.material.textureVersion=context.lease(right.value).value;const auto b=world.create(item).first;
    auto old=world.freeze();RenderView options;options.viewProjection=glm::ortho(-128.f,128.f,-128.f,128.f);options.visibility.cull=false;
    auto read=[&] {Pixels pixels;int w=0,h=0;require(device.readRenderTarget(target.getHandle(),pixels,w,h),"leased resource capture failed");return pixels;};
    auto render=[&](ViewId view,const FrameSnapshot& snapshot) {
        require(window.beginFrame(false),"leased snapshot begin failed");target.bind();device.clear(0,0,0,1);
        require(bool(renderer.draw(view,snapshot,options)),"leased snapshot rejected after replace/destroy");
        target.unbind();window.endFrame();return read();
    };
    const auto initial=render(firstView,old);const auto leftPixel=(128*kSize+80)*4,rightPixel=(128*kSize+176)*4;
    require(std::equal(colors[0],colors[0]+4,initial.begin()+leftPixel) && std::equal(colors[1],colors[1]+4,initial.begin()+rightPixel),
            "leased snapshot initial colors are wrong");
    desc.pixels=colors[2];require(context.replace(left.value,{desc,sizeof(colors[2])})==ResourceError::None,"leased texture replace failed");
    desc.pixels=colors[3];require(context.replace(right.value,{desc,sizeof(colors[3])})==ResourceError::None,"second leased texture replace failed");
    item.transform.center.x=-48;item.material.textureVersion=context.lease(left.value).value;world.update(a,item,Dirty::Material);
    item.transform.center.x=48;item.material.textureVersion=context.lease(right.value).value;world.update(b,item,Dirty::Material);
    item.material.textureVersion={};auto current=world.freeze();
    const TextureHandle newNative[]={context.legacyTexture(left.value),context.legacyTexture(right.value)};
    context.destroy(left.value);context.destroy(right.value);
    const auto updated=render(secondView,current);
    require(std::equal(colors[2],colors[2]+4,updated.begin()+leftPixel) && std::equal(colors[3],colors[3]+4,updated.begin()+rightPixel),
            "new snapshot did not use the new immutable texture versions");
    for(int frame=0;frame<8;++frame) {
        same(initial,render(firstView,old),"leased old snapshot survives texture replace/destroy");
        same(updated,render(secondView,current),"leased current snapshot survives public ID retirement");
    }
    // Packets must pin every slot, including a second texture in the same draw,
    // after the caller drops the snapshots that originally supplied the leases.
    world.erase(a);world.erase(b);old={};current={};context.collectGarbage();int w=0,h=0;
    for(const auto texture:oldNative) require(device.getTextureSize(texture,w,h),"cached packet lost an old texture version");
    for(const auto texture:newNative) require(device.getTextureSize(texture,w,h),"cached packet lost a current texture version");
    renderer.destroyView(firstView);renderer.destroyView(secondView);context.collectGarbage();
    for(const auto texture:oldNative) require(!device.getTextureSize(texture,w,h),"old texture survived its final packet release");
    for(const auto texture:newNative) require(!device.getTextureSize(texture,w,h),"current texture survived its final packet release");

    const auto invalidView=renderer.createView();RendererContext foreign(device);desc.pixels=colors[0];
    const auto foreignTexture=foreign.createTexture({desc,sizeof(colors[0])});item.material.textureVersion=foreign.lease(foreignTexture.value).value;
    world.create(item);auto invalid=world.freeze();
    require(window.beginFrame(false),"foreign lease frame failed");target.bind();device.clear(0,0,0,1);
    const auto rejected=renderer.draw(invalidView,invalid,options);
    require(rejected.error==DrawError::InvalidResource && rejected.draws==0,"foreign-context texture lease bypassed snapshot preflight");
    target.unbind();window.endFrame();

    QuadInstance quad{};quad.center.x=-48;quad.axes={70,0,0,70};quad.uvRect={0,0,1,1};
    std::fill(std::begin(quad.colors),std::end(quad.colors),packRGBA8({.8f,.2f,.1f,1}));const auto before=quad;
    const auto instances=context.createInstances(&quad,1);auto oldInstances=context.lease(instances.value).value;
    SpriteTransform transform{};transform.center=quad.center;transform.axes=quad.axes;
    SpriteAppearance appearance{};appearance.uvRect=quad.uvRect;appearance.color=quad.colors[0];
    SpriteStreamUpdate streams{&transform,&appearance,1,nullptr,0,nullptr,0};
    const auto sprites=context.createSprites(streams);auto oldSprites=context.lease(sprites.value).value;
    quad.center.x=48;std::fill(std::begin(quad.colors),std::end(quad.colors),packRGBA8({.1f,.3f,.8f,1}));
    transform.center=quad.center;appearance.color=quad.colors[0];
    require(context.update(instances.value,&quad,1)==ResourceError::None && context.update(sprites.value,streams)==ResourceError::None,
            "leased stream copy-on-write update failed");
    auto newInstances=context.lease(instances.value).value;auto newSprites=context.lease(sprites.value).value;
    context.destroy(instances.value);context.destroy(sprites.value);
    std::array<TextureHandle,RHI::kMaxBatchTextures> textures;textures.fill(Renderer2D::getWhiteTextureID());
    std::array<SamplerCode,RHI::kMaxBatchTextures> samplers{};
    auto streamCapture=[&](int path,bool latest,ShaderHandle shader=0) {
        require(window.beginFrame(false),"leased stream frame failed");target.bind();device.clear(0,0,0,1);
        if(path==0) {
            BatchDrawDesc draw;draw.instances=latest?&quad:&before;draw.quadCount=1;draw.textures=textures.data();draw.samplers=samplers.data();
            draw.textureCount=textures.size();draw.viewProjection=options.viewProjection;draw.shader=shader;device.submitBatch(draw);
        } else {
            RetainedDrawDesc draw;draw.buffer=path==1?context.legacyInstances(latest?newInstances:oldInstances):context.legacySprites(latest?newSprites:oldSprites);
            draw.count=1;draw.textures=textures.data();draw.samplers=samplers.data();draw.textureCount=textures.size();draw.viewProjection=options.viewProjection;
            if(path==1) device.submitRetained(draw);else device.submitSpriteBuffer(draw);
        }
        target.unbind();window.endFrame();return read();
    };
    for(const bool latest:{false,true}) {
        const auto expected=streamCapture(0,latest);
        same(expected,streamCapture(1,latest),"leased instance stream copy-on-write preserves old/new pixels");
        same(expected,streamCapture(2,latest),"leased split stream copy-on-write preserves old/new pixels");
    }
    // Compile outside frame execution. Hot reload creates a new native program;
    // existing leases can still submit the previous program after logical erase.
    if(ShaderCompiler::available()) {
        CompiledShader first,second;std::string diagnostic;
        require(ShaderCompiler::compile("render_mode unshaded; void fragment(){COLOR=vec4(1.0,0.0,0.0,1.0);}",device.backend(),first,diagnostic),"first leased shader compile failed");
        require(ShaderCompiler::compile("render_mode unshaded; void fragment(){COLOR=vec4(0.0,1.0,0.0,1.0);}",device.backend(),second,diagnostic),"second leased shader compile failed");
        const auto descriptor=[](const CompiledShader& code) {
            ShaderDesc result;result.spirv=code.spirv.data();result.spirvWords=code.spirv.size();result.glsl=code.glsl330.c_str();
            result.msl=code.msl.c_str();result.mslEntry=ShaderCompiler::kMslEntry;return result;
        };
        const auto shader=context.createShader(descriptor(first),diagnostic);require(bool(shader),"typed shader creation failed");
        auto oldShader=context.lease(shader.value).value;
        require(context.replace(shader.value,descriptor(second),diagnostic)==ResourceError::None,"typed shader reload failed");
        auto newShader=context.lease(shader.value).value;context.destroy(shader.value);
        const auto red=streamCapture(0,true,context.legacyShader(oldShader)),green=streamCapture(0,true,context.legacyShader(newShader));
        require(red[rightPixel]==255 && red[rightPixel+1]==0 && green[rightPixel]==0 && green[rightPixel+1]==255,
                "leased shader reload did not preserve both old and new programs");
    }
    std::printf("PASS immutable texture/target/stream/shader leases and snapshot ownership\n");
}

void targetStateChecks(Window& window) {
    auto& device=*window.getDevice();
    Framebuffer target;
    require(target.create(64,64),"target-state fixture allocation failed");
    const std::uint32_t white=0xffffffffu;
    TextureDesc texture;texture.width=texture.height=1;texture.pixels=&white;
    texture.filter=TextureFilter::Nearest;texture.generateMipmaps=false;
    const auto color=device.createTexture(texture);require(color,"target-state white texture failed");
    QuadInstance quad{};quad.axes={2,0,0,2};quad.uvRect={0,0,1,1};
    std::fill(std::begin(quad.colors),std::end(quad.colors),0xff0000ffu);
    BatchDrawDesc draw;draw.instances=&quad;draw.quadCount=1;draw.textures=&color;draw.textureCount=1;
    draw.viewProjection=glm::ortho(-1.f,1.f,-1.f,1.f);
    auto read=[&] {
        Pixels pixels;int width=0,height=0;
        require(device.readRenderTarget(target.getHandle(),pixels,width,height),"target-state readback failed");
        require(width==64 && height==64,"target-state readback dimensions changed");return pixels;
    };
    auto clipped=[&](int x,int y,int width,int height,bool resetViewport=false) {
        require(window.beginFrame(false),"target-state clipped frame failed");target.bind();device.clear(0,1,0,1);
        device.setScissor(x,y,width,height);
        if(resetViewport) device.setViewport(0,0,64,64);
        device.submitBatch(draw);device.clearScissor();target.unbind();window.endFrame();return read();
    };
    const auto reference=clipped(8,8,16,16);
    require(reference==clipped(8,8,16,16,true),"setViewport discarded the active scissor");
    require(clipped(10,10,54,54)==clipped(10,10,std::numeric_limits<int>::max(),std::numeric_limits<int>::max()),
            "oversized scissor overflowed instead of clipping to the target");
    const auto empty=clipped(0,0,0,0);
    require(empty==clipped(std::numeric_limits<int>::min(),0,std::numeric_limits<int>::max(),64),
            "fully outside scissor did not remain empty");
    require(window.beginFrame(false),"target-state lifetime frame failed");
    Framebuffer doomed;require(doomed.create(16,16),"doomed target allocation failed");
    doomed.bind();device.clear(1,0,0,1);doomed.destroy();
    require(device.currentRenderTarget()==kDefaultRenderTarget,"destroyed target remained bound");
    target.bind();target.unbind();window.endFrame();
    require(empty==read(),"destroying a bound target leaked its pending clear to another target");
    device.destroyTexture(color);
    require(!device.hasDeviceError(),"target-state checks poisoned the device");
    std::puts("PASS viewport preserves clip / oversized scissor / bound target pending-clear retirement");
}

void sizedTransferChecks(Window& window) {
    using namespace RenderV2;auto& device=*window.getDevice();RendererContext context(device);
    const unsigned char padded[]={210,30,40,255,10,50,220,255,91,92,93,94,20,190,60,255,220,170,10,255};
    const unsigned char packed[]={210,30,40,255,10,50,220,255,20,190,60,255,220,170,10,255};
    TextureDesc desc;desc.width=desc.height=2;desc.pixels=padded;desc.filter=TextureFilter::Nearest;desc.generateMipmaps=false;
    const auto a=context.createTexture({desc,sizeof(padded),12});desc.pixels=packed;
    const auto b=context.createTexture({desc,sizeof(packed)});const auto output=context.createTarget(2,2);
    require(bool(a) && bool(b) && bool(output),"sized transfer fixture allocation failed");
    const auto before=context.legacyTexture(a.value);desc.pixels=padded;
    require(context.replace(a.value,{desc,sizeof(padded)-1,12})==ResourceError::InvalidDescriptor && context.legacyTexture(a.value)==before,
            "short upload span altered the valid texture version");
    auto capture=[&](TextureId texture) {
        require(window.beginFrame(false),"sized transfer frame failed");require(context.bind(output.value)==ResourceError::None,"sized target bind failed");
        device.clear(0,0,0,1);FullscreenDesc copy;copy.textures[0]=copy.textures[1]=context.legacyTexture(texture);copy.overwritesTarget=true;
        device.drawFullscreen(copy);window.endFrame();auto result=context.readback(output.value,16);
        require(bool(result) && result.value.width==2 && result.value.height==2 && result.value.rowStride==8 && result.value.rgba.size()==16,
                "typed readback shape, row stride or size invalid");return std::move(result.value.rgba);
    };
    const auto expected=capture(b.value);require(expected==capture(a.value),"padded-row sized upload differs from tightly packed input");
    require(context.readback(output.value,15).error==ResourceError::BudgetExceeded,"undersized capture budget accepted");
    auto pinned=context.lease(output.value).value;context.destroy(output.value);
    require(context.readback(output.value,16).error==ResourceError::InvalidHandle,"stale typed capture target accepted");
    auto result=context.readback(pinned,16);require(bool(result),"leased capture target lost after ID destruction");
    require(expected==result.value.rgba,"typed readback lost pixels after target ID retirement");
    std::printf("PASS sized padded texture upload / byte budget / leased RGBA8 readback\n");
}

void asyncReadbackChecks(Window& window) {
    using namespace RenderV2;using State=RHI::ReadbackState;
    auto& device=*window.getDevice();RendererContext context(device);
    constexpr int width=13,height=7;constexpr std::uint64_t bytes=width*height*4;
    const auto caps=context.capabilities().asyncReadback;
    require(caps.rgba8 && !caps.rgba16f && !caps.backbuffer && !caps.recordingFrame,"unexpected async readback capabilities");
    require(device.readbackStats().live==0,"async fixture inherited outstanding requests");
    Pixels a(bytes),b(bytes);
    for(int y=0;y<height;++y) for(int x=0;x<width;++x) {
        const auto p=std::size_t(y*width+x)*4;
        a[p]=static_cast<unsigned char>(x*13);a[p+1]=static_cast<unsigned char>(y*29);a[p+2]=static_cast<unsigned char>((x+y)*11);a[p+3]=255;
        b[p]=255-a[p];b[p+1]=255-a[p+1];b[p+2]=255-a[p+2];b[p+3]=255;
    }
    TextureDesc desc;desc.width=width;desc.height=height;desc.pixels=a.data();desc.filter=TextureFilter::Nearest;desc.generateMipmaps=false;
    const auto first=context.createTexture({desc,a.size()});desc.pixels=b.data();const auto second=context.createTexture({desc,b.size()});
    const auto target=context.createTarget(width,height);require(bool(first) && bool(second) && bool(target),"async fixture allocation failed");
    auto version=context.lease(target.value).value;
    const auto render=[&](TextureId texture) {
        require(window.beginFrame(false),"async source frame failed");require(context.bind(version)==ResourceError::None,"async source bind failed");
        device.clear(0,0,0,1);FullscreenDesc copy;copy.textures[0]=copy.textures[1]=context.legacyTexture(texture);copy.overwritesTarget=true;
        device.drawFullscreen(copy);window.endFrame();
    };
    render(first.value);const auto referenceA=context.readback(version,bytes);require(bool(referenceA),"async reference A capture failed");
    render(second.value);const auto referenceB=context.readback(version,bytes);require(bool(referenceB),"async reference B capture failed");
    require(referenceA.value.rgba!=referenceB.value.rgba,"async fixture images must be distinct");
    require(context.enqueueReadback(version,bytes-1).error==ResourceError::BudgetExceeded,"async output byte budget ignored");
    require(device.enqueueReadback(0,bytes).error==RHI::ReadbackError::InvalidTarget,"async backbuffer accepted despite capability");
    require(window.beginFrame(false),"async invalid-state frame failed");
    require(context.enqueueReadback(version,bytes).error==ResourceError::InvalidState,"async capture accepted during frame recording");window.endFrame();
    // Enqueue before the next draw, then consume in reverse order. The first
    // ticket must capture the earlier contents even when the target is reused.
    render(first.value);const auto one=context.enqueueReadback(version,bytes);require(bool(one),"first native async submission failed");
    render(second.value);const auto two=context.enqueueReadback(version,bytes);require(bool(two),"second native async submission failed");
    RendererContext foreign(device);ReadbackImage sentinel{{91},1,1,4};
    require(foreign.pollReadback(one.value,sentinel).error==ResourceError::InvalidHandle,"foreign context accepted readback ticket");
    context.destroy(target.value);version={};context.collectGarbage();
    const auto finish=[&](ReadbackTicket ticket,const Pixels& expected) {
        ReadbackImage image{{37},1,1,4};const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
        for(;;) {
            const auto status=context.pollReadback(ticket,image);
            require(status.error==ResourceError::None,"native async poll failed");
            if(status.state==State::Ready) break;
            require(status.state==State::Pending && image.rgba==Pixels{37},"Pending changed async output");
            require(std::chrono::steady_clock::now()<deadline,"async completion timed out without a device wait");SDL_Delay(1);
        }
        require(image.width==width && image.height==height && image.rowStride==width*4 && image.rgba==expected,
                "async image extent, padded stride, orientation or submission contents differ");
        require(context.pollReadback(ticket,image).error==ResourceError::InvalidHandle,"consumed async ticket accepted twice");
    };
    finish(two.value,referenceB.value.rgba);finish(one.value,referenceA.value.rgba);context.collectGarbage();
    require(context.counts().readbacks==0 && device.readbackStats().stagingBytes==0,"completed native staging was not retired");
    const auto hdr=context.createTarget(width,height,RenderTargetFormat::RGBA16F);require(bool(hdr),"async HDR fixture missing");
    require(context.enqueueReadback(hdr.value,bytes*2).error==ResourceError::Unsupported,"async HDR accepted without advertised capability");
    const auto live=context.createTarget(width,height);version=context.lease(live.value).value;render(first.value);
    std::vector<ReadbackTicket> requests;requests.reserve(caps.limits.requests);
    for(std::uint32_t i=0;i<caps.limits.requests;++i) {
        const auto request=context.enqueueReadback(version,bytes);require(bool(request),"async native request quota failed early");requests.push_back(request.value);
    }
    require(context.enqueueReadback(version,bytes).error==ResourceError::BudgetExceeded,"async native count limit exceeded");
    for(const auto ticket:requests) require(context.cancelReadback(ticket)==ResourceError::None,"async native cancellation failed");
    require(context.counts().readbacks==0,"cancelled async tickets remained public");
    const auto collect=[&] {
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
        while(device.readbackStats().live) {
            device.collectReadbacks();require(std::chrono::steady_clock::now()<deadline,"abandoned async staging did not retire");SDL_Delay(1);
        }
        require(!device.readbackStats().stagingBytes,"async byte accounting did not reach zero");
    };
    collect();
    {
        RendererContext closing(device);const auto temporary=closing.createTarget(width,height);
        require(window.beginFrame(false),"async closing source frame failed");require(closing.bind(temporary.value)==ResourceError::None,"async closing target bind failed");
        device.clear(.25f,.5f,.75f,1);window.endFrame();
        require(bool(closing.enqueueReadback(temporary.value,bytes)),"async closing submission failed");
        require(closing.shutdown()==ResourceError::None,"async context close failed");
    }
    collect();
    // Raw RHI clients may retire the public target immediately after enqueue.
    // Reusing its slot must not release or change already submitted copy work.
    const auto raw=device.createRenderTarget(width,height);require(raw!=0,"raw async target allocation failed");
    require(window.beginFrame(false),"raw async frame failed");device.bindRenderTarget(raw);device.clear(.25f,.5f,.75f,1);window.endFrame();
    const auto rawRequest=device.enqueueReadback(raw,bytes);require(bool(rawRequest),"raw async submission failed");device.destroyRenderTarget(raw);
    const auto replacement=device.createRenderTarget(width,height);require(replacement!=0 && replacement!=raw,"raw target identity reused");
    require(window.beginFrame(false),"raw replacement frame failed");device.bindRenderTarget(replacement);device.clear(1,0,0,1);window.endFrame();
    RHI::ReadbackData rawImage;const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
    for(;;) {
        const auto status=device.pollReadback(rawRequest.handle,rawImage);
        require(status.error==RHI::ReadbackError::None,"raw target retirement lost its pending capture");
        if(status.state==State::Ready) break;
        require(status.state==State::Pending && std::chrono::steady_clock::now()<deadline,"raw async capture timed out");SDL_Delay(1);
    }
    require(rawImage.rgba.size()==bytes,"raw async capture size differs");
    for(std::size_t p=0;p<rawImage.rgba.size();p+=4)
        require(rawImage.rgba[p]==64 && rawImage.rgba[p+1]==128 && rawImage.rgba[p+2]==191 && rawImage.rgba[p+3]==255,
                "retiring and replacing the source changed the submitted capture");
    device.destroyRenderTarget(replacement);require(!device.hasDeviceError() && !loggedError.load(),"async readback GPU/validation error");
    std::printf("PASS asynchronous RGBA8 readback / padded rows / submission order / pinned target / quotas / cancel / close\n");
}

void staleHandleChecks(Window& window,Framebuffer& target) {
    auto& dev=*window.getDevice();
    const unsigned char green[]={40,200,80,255};
    TextureDesc image;image.width=image.height=1;image.channels=4;image.pixels=green;image.filter=TextureFilter::Nearest;
    const auto oldTexture=dev.createTexture(image);require(oldTexture!=0,"old test texture missing");
    dev.destroyTexture(oldTexture);
    const auto texture=dev.createTexture(image);require(texture && texture!=oldTexture,"texture ID reused");
    int width=0,height=0;NativeTexture native;
    require(!dev.getTextureSize(oldTexture,width,height) && !dev.nativeTexture(oldTexture,native),"stale texture resolved");
    require(!dev.replaceTexture(oldTexture,image),"stale texture replacement accepted");
    dev.updateTexture(oldTexture,green);dev.destroyTexture(oldTexture);
    require(dev.getTextureSize(texture,width,height) && width==1 && height==1,"stale texture destroyed new occupant");
    const auto oldTarget=dev.createRenderTarget(8,8,RenderTargetFormat::RGBA8);
    require(oldTarget!=0,"old test target missing");dev.destroyRenderTarget(oldTarget);
    const auto freshTarget=dev.createRenderTarget(8,8,RenderTargetFormat::RGBA8);
    require(freshTarget && freshTarget!=oldTarget,"render target ID reused");
    require(!dev.targetSize(oldTarget,width,height) && !dev.renderTargetTexture(oldTarget),"stale target resolved");
    dev.destroyRenderTarget(oldTarget);dev.destroyRenderTarget(texture);dev.destroyTexture(freshTarget);
    require(dev.targetSize(freshTarget,width,height) && dev.getTextureSize(texture,width,height),"wrong resource kind accepted");

    QuadInstance quad{};quad.axes={160,0,0,160};quad.uvRect={0,0,1,1};
    for(auto& color:quad.colors) color=packRGBA8(glm::vec4(1));
    auto poisoned=quad;for(auto& color:poisoned.colors) color=packRGBA8({1,0,0,1});
    const auto oldRetained=dev.createInstanceBuffer(&quad,1);require(oldRetained!=0,"old test buffer missing");
    dev.destroyInstanceBuffer(oldRetained);
    const auto retained=dev.createInstanceBuffer(&quad,1);require(retained && retained!=oldRetained,"retained ID reused");
    dev.updateInstanceBuffer(oldRetained,&poisoned,1);dev.destroyInstanceBuffer(oldRetained);
    SpriteTransform transform{};transform.axes=quad.axes;
    SpriteAppearance appearance{};appearance.uvRect=quad.uvRect;appearance.color=quad.colors[0];
    InstanceRange range{0,1};SpriteStreamUpdate update{&transform,&appearance,1,&range,1,&range,1};
    const auto oldSprite=dev.createSpriteBuffer(update);require(oldSprite!=0,"old test sprite buffer missing");
    dev.destroySpriteBuffer(oldSprite);
    const auto sprite=dev.createSpriteBuffer(update);require(sprite && sprite!=oldSprite,"sprite ID reused");
    auto badAppearance=appearance;badAppearance.color=packRGBA8({1,0,0,1});
    auto badUpdate=update;badUpdate.appearances=&badAppearance;
    dev.updateSpriteBuffer(oldSprite,badUpdate);dev.destroySpriteBuffer(oldSprite);
    dev.updateInstanceBuffer(sprite,&poisoned,1);dev.updateSpriteBuffer(retained,badUpdate);

    auto capture=[&](int mode,ShaderHandle shader=0) {
        require(window.beginFrame(false),"handle test begin failed");target.bind();dev.clear(0,0,0,1);
        const auto camera=glm::ortho(-128.f,128.f,-128.f,128.f);
        if(mode==0) {
            BatchDrawDesc draw;draw.instances=&quad;draw.quadCount=1;draw.textures=&texture;draw.textureCount=1;
            draw.viewProjection=camera;draw.shader=shader;dev.submitBatch(draw);
        } else {
            RetainedDrawDesc draw;draw.buffer=mode==1?retained:sprite;draw.count=1;draw.textures=&texture;
            draw.textureCount=1;draw.viewProjection=camera;draw.shader=shader;
            if(mode==1) dev.submitRetained(draw);else dev.submitSpriteBuffer(draw);
        }
        window.endFrame();Pixels pixels;int w=0,h=0;
        require(dev.readRenderTarget(target.getHandle(),pixels,w,h),"handle test readback failed");return pixels;
    };
    const auto expected=capture(0);
    same(expected,capture(1),"stale retained buffer and wrong-kind writes are rejected");
    same(expected,capture(2),"stale sprite buffer and wrong-kind writes are rejected");
    ShaderLibrary::registerSource("builtin:stale_old.shader",R"(shader_type canvas_item;
render_mode unshaded;
void fragment() { COLOR = vec4(0.25, 0.75, 0.5, 1.0); })");
    ShaderLibrary::registerSource("builtin:stale_new.shader",R"(shader_type canvas_item;
render_mode unshaded;
void fragment() { COLOR = vec4(0.25, 0.75, 0.5, 1.0); })");
    const auto* oldShaderEntry=ShaderLibrary::load("builtin:stale_old.shader");
    require(oldShaderEntry && oldShaderEntry->handle,"old test shader missing");
    const auto oldShader=oldShaderEntry->handle;dev.destroyShader(oldShader);
    const auto* shaderEntry=ShaderLibrary::load("builtin:stale_new.shader");
    require(shaderEntry && shaderEntry->handle && shaderEntry->handle!=oldShader,"shader ID reused");
    const auto shader=shaderEntry->handle;const auto colored=capture(0,shader);
    require(colored!=expected,"custom shader did not change image");
    dev.destroyShader(oldShader);same(colored,capture(0,shader),"stale shader cannot delete new pipeline");
    dev.destroyShader(shader);dev.destroySpriteBuffer(sprite);dev.destroyInstanceBuffer(retained);
    dev.destroyRenderTarget(freshTarget);dev.destroyTexture(texture);
    require(!dev.hasDeviceError(),"invalid handle corrupted device state");
    std::printf("PASS resource identity: texture / target / retained / sprite / shader / wrong kind\n");
}

void packetChecks(Window& window, Framebuffer& target) {
    const unsigned char rgba[16]={255,40,100,255,20,180,255,255,100,250,80,255,220,180,60,255};
    const auto texture=Renderer2D::createTexture(rgba,2,2,4,TextureFilter::Nearest);
    require(texture!=0,"texture creation failed");
    std::vector<Entity> entities;
    {
        Scene scene("mixed retained spans");std::vector<Entity> first,second;
        populate(scene,600,texture,first);const auto shape=scene.createEntity("one polygon");
        auto& polygon=scene.getRegistry().emplace<Polygon2DComponent>(shape.getHandle());polygon.layer=1;polygon.color={.1f,.9f,.3f,.5f};
        populate(scene,600,texture,second);
        for(auto* group:{&first,&second}) for(std::size_t i=0;i<group->size();++i)
            (*group)[i].getComponent<TransformComponent>().position={float(i%20)*8-80,float(i/20%20)*8-80,0};
        check(window,target,scene,"mixed mesh preserves neighboring retained sprite spans");
        require(window.getDevice()->frameCounters().retainedDraws>=2,"one mesh disabled neighboring retained sprite runs");
        for(int i=0;i<400;++i) scene.getRegistry().remove<SpriteComponent>(first[i].getHandle());
        check(window,target,scene,"mixed span removal retires unused packet caches");
        scene.getRegistry().remove<Polygon2DComponent>(shape.getHandle());
        check(window,target,scene,"mixed spans return to root canonical path without stale packets");
    }
    for(int count: {4095,4096,8193,10000,10001,16385}) {
        Scene scene("stable order");
        populate(scene,count,texture,entities);
        check(window,target,scene,"stable alpha compaction / partial workgroup / packet boundary");
        if (count >= 4096 && window.getDevice()->supportsGpuCulling())
            require(window.getDevice()->frameCounters().gpuCullDraws > 0,"indirect culling path was not exercised");
    }
    {
        Scene scene("CPU culling override");
        populate(scene,10001,texture,entities);
        setTestEnv("MYENGINE_GPU_CULLING","0",1);
        const auto view=glm::ortho(-450.f,450.f,-450.f,450.f);
        const auto expected=draw(window,target,scene,true,view);
        same(expected,draw(window,target,scene,false,view),"CPU visibility override");
        require(window.getDevice()->frameCounters().gpuCullDraws==0,"CPU override still dispatched GPU culling");
        require(Renderer2D::getStats().quadCount>4096 && Renderer2D::getStats().quadCount<10001,
                "CPU override did not exercise a partially visible large packet");
        setTestEnv("MYENGINE_GPU_CULLING","2",1);
        same(expected,draw(window,target,scene,false,view),"coarse packet and raster clipping");
        require(window.getDevice()->frameCounters().gpuCullDraws==0 && Renderer2D::getStats().quadCount==10001,
                "coarse override did not preserve all candidates without compute");
        setTestEnv("MYENGINE_GPU_CULLING","1",1);
    }
    {
        Scene scene("direct writes");
        constexpr int dynamicCount = 20003; // multiple packets and parallel preparation
        populate(scene,dynamicCount,texture,entities);
        check(window,target,scene,"initial retained packets");
        for(int phase=0;phase<3;++phase) {
            for(int i=0;i<dynamicCount;++i) {
                auto& t=entities[i].getComponent<TransformComponent>();
                t.position.x += phase==1 ? -13.f : 7.f;
                t.position.y += float(i%3-1)*2.f;
                t.rotation.z = phase==0 ? 12.5f : float(i%7)*-9.25f;
                if(phase==2) t.scale.x = -t.scale.x;
            }
            check(window,target,scene,"transform-only dirty packets / parallel bounds");
            require(window.getDevice()->frameCounters().uploadBytes==0,
                    "unchanged frame re-uploaded retained geometry");
        }
        for(int i=0;i<dynamicCount;i+=7) {
            auto& t=entities[i].getComponent<TransformComponent>();
            auto& s=entities[i].getComponent<SpriteComponent>();
            t.position.x+=90.f; t.rotation.z+=17.f; t.scale.x=-t.scale.x;
            s.flipX=!s.flipX; s.flipY=i%2; s.uvSize={.5f,1.f};
            s.color.a=.65f; s.unshaded=i%3;
        }
        check(window,target,scene,"direct transform/color/UV/flip writes");
        scene.settings().ySortLayers=1u<<1;
        check(window,target,scene,"Y-sort with retained packets");
        for(int i=0;i<dynamicCount;i+=19) {
            auto& s=entities[i].getComponent<SpriteComponent>();
            s.blend=BlendMode::Add; s.filter=SamplerFilter::Linear;
        }
        check(window,target,scene,"blend and sampler re-batching");
        auto parent=scene.createEntity("parent");
        for(int i=0;i<300;++i) Hierarchy::setParent(scene.getRegistry(),entities[i].getHandle(),parent.getHandle(),false);
        parent.getComponent<TransformComponent>().position={30.f,-20.f,0};
        parent.getComponent<TransformComponent>().rotation.z=27.f;
        check(window,target,scene,"hierarchy world transforms");
        parent.addComponent<EntityStateComponent>().visible=false;
        check(window,target,scene,"hidden subtree invalidation");
        scene.destroyEntity(parent);
        for(int i=500;i<550;++i) scene.destroyEntity(entities[i]);
        check(window,target,scene,"entity removal and packet rebuild");
        TextureDesc desc;
        const unsigned char blue[4]={20,80,240,255};
        desc.pixels=blue;desc.width=desc.height=1;desc.channels=4;desc.filter=TextureFilter::Nearest;
        require(window.getDevice()->replaceTexture(texture,desc),"texture replacement failed");
        check(window,target,scene,"same-handle physical texture replacement");
    }
    Renderer2D::destroyTexture(texture);
}
void trackedChecks(Window& window,Framebuffer& target) {
    const unsigned char pixel[16]={255,40,100,255,20,180,255,255,100,250,80,255,220,180,60,255};
    const auto texture=Renderer2D::createTexture(pixel,2,2,4,TextureFilter::Nearest);
    Scene scene("mixed tracked and compatible");std::vector<Entity> entities;
    populate(scene,20003,texture,entities);
    setTestEnv("MYENGINE_GPU_CULLING","2",1);
    for(size_t i=0;i<entities.size();i+=2) scene.setRenderUpdateMode(entities[i].getHandle(),RenderUpdateMode::Tracked);
    check(window,target,scene,"mixed update modes / initial split streams");
    for(size_t i=0;i<entities.size();i+=200) {auto edit=scene.editTransform(entities[i].getHandle());edit->position.x+=25;edit->rotation.z+=11;}
    const auto expected=draw(window,target,scene,true);
    same(expected,draw(window,target,scene,false),"partial tracked transforms / stream versions");
    require(window.getDevice()->frameCounters().appearanceBytes==0,"transform-only change uploaded appearance data");
    same(expected,draw(window,target,scene,false),"unchanged split streams");
    require(window.getDevice()->frameCounters().uploadBytes==0,"unchanged split frame uploaded data");
    for(auto e:entities) {auto edit=scene.editTransform(e.getHandle());edit->position.x+=110;edit->position.y-=35;}
    check(window,target,scene,"all records moving with retained dense visibility");
    setTestEnv("MYENGINE_GPU_CULLING","0",1);
    check(window,target,scene,"dense-to-CPU visibility transition after motion");
    setTestEnv("MYENGINE_GPU_CULLING","2",1);
    check(window,target,scene,"CPU-to-dense visibility restores culled records");
    const auto shiftedView=glm::ortho(-250.f,6.f,-80.f,176.f);
    same(draw(window,target,scene,true,shiftedView),draw(window,target,scene,false,shiftedView),
         "dense camera change after motion");
    {
        auto transform=scene.editTransform(entities[4].getHandle());
        transform->position={0,0,0};transform->rotation={0,0,0};transform->scale={1,1,1};
        auto sprite=scene.editSprite(entities[4].getHandle());
        sprite->size={64,64};sprite->color={1,1,1,1};sprite->nineSlice=true;sprite->sliceMargins={1,1,1,1};
    }
    check(window,target,scene,"tracked nine-slice fallback persists without notifications");
    {auto edit=scene.editTransform(entities[4].getHandle());edit->position.x=40;}
    check(window,target,scene,"tracked motion while special sprite fallback is active");
    {auto edit=scene.editSprite(entities[4].getHandle());edit->nineSlice=false;edit->flipX=true;}
    check(window,target,scene,"return from fallback rebuilds cached stream data");
    for(size_t i=0;i<entities.size();i+=2)
        require(scene.getRegistry().get<RenderTrackingState>(entities[i].getHandle()).mode==RenderUpdateMode::Tracked,
                "legitimate topology/fallback rebuild downgraded a tracked entity");
    for(size_t i=1;i<entities.size();i+=199) {auto& sp=entities[i].getComponent<SpriteComponent>();sp.color={.8f,.2f,.4f,.6f};sp.layer=2;}
    check(window,target,scene,"compatibility color/layer writes beside tracked sprites");
    scene.settings().ySortLayers=(1u<<1)|(1u<<2);check(window,target,scene,"cached stable Y-sort invalidation");
#ifndef NDEBUG
    auto missed=entities[100].getHandle();
    scene.getRegistry().get<TransformComponent>(missed).position.y+=37;
    check(window,target,scene,"unnotified tracked write falls back safely in debug");
    require(scene.getRegistry().get<RenderTrackingState>(missed).mode==RenderUpdateMode::Compatibility,
            "debug tracked violation did not return to compatibility");
#endif
    auto removed=entities[600].getHandle();scene.destroyEntity(entities[600]);
    auto replacement=scene.createEntity("replacement");replacement.addComponent<SpriteComponent>().size={17,21};
    (void)removed;check(window,target,scene,"generation-safe record removal and replacement");
    setTestEnv("MYENGINE_GPU_CULLING","1",1);Renderer2D::destroyTexture(texture);
}
void shadowCacheChecks(Window& window,Framebuffer& target) {
    const char* old=SDL_getenv("MYENGINE_SHADOW_CACHE");
    struct Restore {std::string value;~Restore(){setTestEnv("MYENGINE_SHADOW_CACHE",value.c_str(),1);}} restore{old?old:""};
    Scene scene("Exact shadow reuse");std::vector<Entity> entities;
    populate(scene,64,Renderer2D::getWhiteTextureID(),entities);
    auto light=scene.createEntity("cache light");light.getComponent<TransformComponent>().position={31,-17,0};
    auto& lc=light.addComponent<Light2DComponent>();lc.radius=193;lc.shadows=true;lc.energy=.73f;
    auto occluder=scene.createEntity("cache occluder");auto& oc=occluder.addComponent<LightOccluder2DComponent>();
    oc.points={{-13,-91},{-13,91},{17,91},{17,-91}};oc.frontLit=false;
    scene.settings().environment.ambientLight={.17f,.23f,.31f};
    for(int phase=0;phase<9;++phase) {
        setTestEnv("MYENGINE_SHADOW_CACHE","1",1);
        draw(window,target,scene,false); // prime the exact key and native bytes
        switch(phase) {
            case 1:light.getComponent<TransformComponent>().position.x+=19;break;
            case 2:lc.radius+=21;break;
            case 3:oc.points[0].x-=37;break;
            case 4:oc.frontLit=true;break;
            case 5:lc.color={.37f,.61f,.83f};lc.height+=13;lc.shadowSoftness=.75f;break;
            case 6:scene.settings().environment.ambientLight={.09f,.11f,.13f};break;
            case 7:lc.shadows=false;break;
            case 8:lc.shadows=true;break;
        }
        const auto cached=draw(window,target,scene,false);
        const auto before=Lighting2D::shadowStats();
        same(cached,draw(window,target,scene,false),"unchanged cached shadow image");
        const auto after=Lighting2D::shadowStats();
        if(lc.shadows) require(after.rowsReused>before.rowsReused && after.uploadSkips>before.uploadSkips && after.uploads==before.uploads,
                              "unchanged shadow was rebuilt or uploaded");
        setTestEnv("MYENGINE_SHADOW_CACHE","0",1);
        same(cached,draw(window,target,scene,false),"shadow cache exact: light motion/radius/color/softness, occluder geometry/front face, ambient, enable");
    }
    std::puts("PASS exact shadow row/upload reuse and raw component invalidation");
}

void orderingChecks(Window& window,Framebuffer& target) {
    auto& dev=*window.getDevice();
    const unsigned char pixels[]={255,80,100,255,40,200,255,255,180,250,60,255,220,80,50,255};
    const auto texture=Renderer2D::createTexture(pixels,2,2,4,TextureFilter::Nearest);
    Scene scene("GPU resident order");std::vector<Entity> entities;populate(scene,10003,texture,entities);
    scene.settings().ySortLayers=1u<<1;
    setTestEnv("MYENGINE_GPU_CULLING","2",1);setTestEnv("MYENGINE_GPU_ORDER","1",1);
    check(window,target,scene,"GPU resident stable order / partial block / alpha");
    if(dev.supportsSpriteOrdering()) require(dev.frameCounters().gpuOrderDraws>0,"ordered sprite path was not exercised");
    for(auto entity:entities) entity.getComponent<TransformComponent>().position.y+=3.f;
    const auto translated=draw(window,target,scene,true);
    same(translated,draw(window,target,scene,false),"uniform Y motion keeps stable order");
    if(dev.supportsSpriteOrdering()) {
        require(dev.frameCounters().gpuOrderDraws>0,"uniform motion lost ordered path");
        require(dev.frameCounters().uploadBytes==entities.size()*sizeof(SpriteTransform),
                "uniform motion uploaded unchanged order or appearance data");
    }
    for(size_t i=0;i<entities.size();i+=13) entities[i].getComponent<SpriteComponent>().unshaded=true;
    check(window,target,scene,"order codes change independently of geometry");
    for(size_t i=0;i<entities.size();++i) {
        auto& t=entities[i].getComponent<TransformComponent>();t.position.y+=float(int(i%13)-6)*11.f;
        if(i%3==0) entities[i].getComponent<SpriteComponent>().flipX=true;
    }
    check(window,target,scene,"GPU canonical motion / appearance / order crossing");
    for(size_t i=0;i<entities.size();i+=97) {
        scene.destroyEntity(entities[i]);auto e=scene.createEntity("order replacement");
        e.getComponent<TransformComponent>().position={float(i%127),float(i%43),0};
        auto& sprite=e.addComponent<SpriteComponent>();sprite.textureID=texture;sprite.layer=1;sprite.size={13,27};sprite.color.a=.4f;
        entities[i]=e;
    }
    check(window,target,scene,"GPU order generation reuse / same canonical count");
    // Preparation may run for views/layers which are not submitted. Their
    // dirty epochs must survive later static frames and reach the next draw.
    auto* packets=scene.findService<SpritePackets>();require(packets!=nullptr,"canonical packet service missing");
    for(int frame=0;frame<3;++frame) {
        for(size_t i=0;i<entities.size();i+=7) {
            entities[i].getComponent<TransformComponent>().position.x+=2;
            entities[i].getComponent<SpriteComponent>().color.g=.15f*float(frame+1);
        }
        require(packets->prepareRoots(scene,{-128,-128,128,128},true,nullptr,nullptr),"CPU-only canonical preparation failed");
    }
    check(window,target,scene,"canonical changes survive unsubmitted views and a later unchanged frame");
    setTestEnv("MYENGINE_GPU_ORDER","0",1);
    check(window,target,scene,"GPU order to legacy stream transition");
    require(dev.frameCounters().gpuOrderDraws==0,"order disable ignored");
    for(int frame=0;frame<3;++frame) {
        for(size_t i=0;i<entities.size();i+=11) {
            entities[i].getComponent<TransformComponent>().position.x-=3;
            entities[i].getComponent<SpriteComponent>().color.b=.2f*float(frame+1);
        }
        require(packets->prepareRoots(scene,{-128,-128,128,128},true,nullptr,nullptr),"CPU-only legacy preparation failed");
    }
    check(window,target,scene,"legacy packet changes survive unsubmitted views and a later unchanged frame");
    setTestEnv("MYENGINE_GPU_ORDER","1",1);
    check(window,target,scene,"legacy stream to GPU order transition");
    scene.settings().ySortLayers=0;
    check(window,target,scene,"GPU order to unsorted layer transition");
    for(auto entity:entities) {
        entity.getComponent<TransformComponent>().position.x+=31.f;
        auto& sprite=entity.getComponent<SpriteComponent>();sprite.color.r=1.f-sprite.color.r;
    }
    check(window,target,scene,"unsorted frames consume transform and appearance changes");
    scene.settings().ySortLayers=1u<<1;
    check(window,target,scene,"GPU order resumes after dormant canonical changes");
    setTestEnv("MYENGINE_GPU_CULLING","1",1);setTestEnv("MYENGINE_GPU_ORDER","1",1);
    Renderer2D::destroyTexture(texture);
}

void streamVersionChecks(Window& window,Framebuffer& target) {
    auto& dev=*window.getDevice();
    std::vector<SpriteTransform> t(3),oldT;std::vector<SpriteAppearance> a(3),oldA;
    for(size_t i=0;i<3;++i) {t[i].center={-50.f+float(i)*45,-20,0};t[i].axes={28,0,0,28};a[i].uvRect={0,0,1,1};a[i].color=packRGBA8({.2f+float(i)*.2f,.4f,.7f,.6f});}
    SpriteStreamUpdate update{t.data(),a.data(),t.size()};auto buffer=dev.createSpriteBuffer(update);require(buffer!=0,"split allocation failed");
    std::array<TextureHandle,RHI::kMaxBatchTextures> textures;textures.fill(Renderer2D::getWhiteTextureID());
    std::array<SamplerCode,RHI::kMaxBatchTextures> samplers{};
    const auto vp=glm::ortho(-128.f,128.f,-128.f,128.f);
    for(int frame=0;frame<80;++frame) {
        const InstanceRange tr{0,1},ar{1,1};t[0].center.x=-50.f+float(frame%5);
        if(frame%7==0) a[1].color=packRGBA8({.7f,.2f+float(frame%3)*.1f,.1f,.5f});
        update.transformRanges=&tr;update.transformRangeCount=1;update.appearanceRanges=&ar;update.appearanceRangeCount=frame%7==0;
        dev.updateSpriteBuffer(buffer,update);oldT=t;oldA=a;
        require(window.beginFrame(false),"split frame begin failed");target.bind();Renderer2D::clear(.12f,.13f,.18f,1);Renderer2D::beginScene(vp);
        Renderer2D::drawPacket(buffer,3,textures.data(),samplers.data(),BlendMode::Mix,1,nullptr,true);
        const InstanceRange second{2,1};t[2].center.y=20;
        update.transformRanges=&second;update.appearanceRangeCount=0;dev.updateSpriteBuffer(buffer,update);
        Renderer2D::drawPacket(buffer,3,textures.data(),samplers.data(),BlendMode::Mix,1,nullptr,true);
        Renderer2D::endScene();target.unbind();window.endFrame();
    }
    dev.destroySpriteBuffer(buffer);require(dev.waitIdle(),"split retirement failed");
    Pixels actual,expected;int w=0,h=0;require(dev.readRenderTarget(target.getHandle(),actual,w,h),"split readback failed");
    require(window.beginFrame(false),"split reference begin failed");target.bind();Renderer2D::clear(.12f,.13f,.18f,1);Renderer2D::beginScene(vp);
    auto reference=[&](const auto& transforms,const auto& appearance) {
        for(size_t i=0;i<transforms.size();++i) {
            const auto color=appearance[i].color;
            glm::vec4 rgba{float(color&255u)/255.f,float((color>>8)&255u)/255.f,float((color>>16)&255u)/255.f,float(color>>24)/255.f};
            Renderer2D::drawSpriteAxes(transforms[i].center,glm::vec2(transforms[i].axes),{transforms[i].axes.z,transforms[i].axes.w},textures[0],rgba,{0,0},{1,1});
        }
    };
    reference(oldT,oldA);reference(t,a);Renderer2D::endScene();target.unbind();window.endFrame();
    require(dev.readRenderTarget(target.getHandle(),expected,w,h),"split reference read failed");
    same(expected,actual,"independent stream version replay / same-frame writes / retirement");
}

void bufferChecks(Window& window, Framebuffer& target) {
    auto& dev=*window.getDevice();
    QuadInstance q{};
    q.center={0,0,0};q.axes={80,0,0,80};q.uvRect={0,0,1,1};
    q.colors[0]=q.colors[1]=q.colors[2]=q.colors[3]=0xff3020d0u;
    const auto retained=dev.createInstanceBuffer(&q,1);
    require(retained!=0,"retained allocation failed");
    const auto vp=glm::ortho(-128.f,128.f,-128.f,128.f);
    // Update after a recorded draw and between submitted frames. No readback
    // until the end: multiple frames and versions really remain in flight.
    for(int frame=0;frame<32;++frame) {
        q.center={-24.f+float(frame%3)*4.f,-12.f,0};
        q.colors[0]=q.colors[1]=q.colors[2]=q.colors[3]=packRGBA8({.8f,.2f,.1f,.6f});
        dev.updateInstanceBuffer(retained,&q,1);
        require(window.beginFrame(false),"buffer test begin failed");
        target.bind();Renderer2D::clear(.12f,.13f,.18f,1);
        Renderer2D::beginScene(vp);
        Renderer2D::drawRetained(retained,0,1,Renderer2D::getWhiteTextureID(),0,glm::mat4(1));
        q.center.y=16.f;
        q.colors[0]=q.colors[1]=q.colors[2]=q.colors[3]=packRGBA8({.1f,.3f,.8f,.5f});
        dev.updateInstanceBuffer(retained,&q,1);
        Renderer2D::drawRetained(retained,0,1,Renderer2D::getWhiteTextureID(),0,glm::mat4(1));
        Renderer2D::endScene();target.unbind();window.endFrame();
    }
    dev.destroyInstanceBuffer(retained); // outside a frame, while latest work can be in flight
    require(dev.waitIdle(),"buffer retirement drain failed");
    require(!dev.hasDeviceError(),"buffer version validation failed");
    Pixels actual,expected; int width=0,height=0;
    require(dev.readRenderTarget(target.getHandle(),actual,width,height),"version test readback failed");
    require(window.beginFrame(false),"version reference frame failed");
    target.bind();Renderer2D::clear(.12f,.13f,.18f,1);Renderer2D::beginScene(vp);
    Renderer2D::drawSpriteFast({-20.f,-12.f,0},{80,80},Renderer2D::getWhiteTextureID(),{.8f,.2f,.1f,.6f});
    Renderer2D::drawSpriteFast({-20.f,16.f,0},{80,80},Renderer2D::getWhiteTextureID(),{.1f,.3f,.8f,.5f});
    Renderer2D::endScene();target.unbind();window.endFrame();
    require(dev.readRenderTarget(target.getHandle(),expected,width,height),"version reference readback failed");
    same(expected,actual,"recorded draws retain their own buffer version");
    std::printf("PASS in-flight retained updates and destruction\n");
}

void textureSafetyChecks(Window& window,Framebuffer& target) {
    using namespace RenderV2;auto& device=*window.getDevice();RendererContext context(device);
    const auto caps=context.capabilities();
    require(caps.valid && caps.maxTargetDimension>=kSize && caps.maxTextureDimension>=caps.maxTargetDimension,"invalid active device texture capabilities");
    TextureDesc desc;desc.width=desc.height=1;desc.filter=TextureFilter::Nearest;desc.generateMipmaps=false;
    const unsigned char grayAlpha[]={70,255};desc.channels=2;desc.pixels=grayAlpha;
    const auto texture=device.createTexture(desc);require(texture!=0,"gray-alpha texture failed");
    const auto capture=[&] {
        require(window.beginFrame(false),"texture safety frame failed");target.bind();Renderer2D::clear(0,0,0,1);
        Renderer2D::beginScene(glm::ortho(-128.f,128.f,-128.f,128.f));Renderer2D::drawSpriteFast({0,0,0},{256,256},texture,{1,1,1,1});
        Renderer2D::endScene();target.unbind();window.endFrame();Pixels pixels;int w=0,h=0;
        require(device.readRenderTarget(target.getHandle(),pixels,w,h),"texture safety readback failed");return pixels;
    };
    const auto gray=capture();const auto center=(kSize/2*kSize+kSize/2)*4;
    require(gray[center]==70 && gray[center+1]==70 && gray[center+2]==70 && gray[center+3]==255,"gray-alpha source expansion differs across backends");
    const unsigned char rgba[]={30,90,170,255};device.updateTexture(texture,rgba);const auto updated=capture();
    require(updated[center]==30 && updated[center+1]==90 && updated[center+2]==170,"RGBA update of original gray-alpha allocation lost color channels");
    desc.channels=4;desc.pixels=rgba;
    require(device.replaceTexture(texture,desc),"texture transactional replacement failed");same(updated,capture(),"gray-alpha to RGBA replacement preserves public handle and resets sampling");
    auto invalid=desc;invalid.channels=5;
    require(!device.createTexture(invalid) && !device.replaceTexture(texture,invalid),"invalid channel count accepted");
    invalid=desc;invalid.width=int(caps.maxTextureDimension)+1;
    require(!device.createTexture(invalid) && !device.replaceTexture(texture,invalid),"hardware texture extent exceeded");
    require(!device.createRenderTarget(int(caps.maxTargetDimension)+1,1) &&
            !device.createRenderTarget(1,1,static_cast<RenderTargetFormat>(255)),"invalid target descriptor accepted");
    require(!device.replaceTexture(target.getColorTexture(),desc),"borrowed render-target attachment replaced independently of its target");
    same(updated,capture(),"failed texture replacement preserves existing color and dimensions");
    device.destroyTexture(texture);
}

void extractionChecks(Window& window,Framebuffer& target) {
    using namespace RenderV2;Scene scene;std::vector<Entity> entities;populate(scene,768,Renderer2D::getWhiteTextureID(),entities);
    scene.settings().ySortLayers=2;
    auto& registry=scene.getRegistry();
    // One hierarchy must not exclude the remaining sprites from extraction.
    Hierarchy::setParent(registry,entities[1].getHandle(),entities[0].getHandle(),false);
    registry.get<TransformComponent>(entities[0].getHandle()).position={-20,10,0};
    registry.get<TransformComponent>(entities[1].getHandle()).position={12,6,0};
    RenderWorldAdapter adapter(scene);RenderWorldAdapter::Options extract;extract.interpolatePhysics=false;
    extract.resolveTexture=[](auto& texture,auto& offset,auto& size){Renderer2D::resolveSpriteTexture(texture,offset,size);};
    RendererContext context(*window.getDevice());SnapshotRenderer renderer(context);const auto view=renderer.createView();
    RenderView options;options.viewProjection=glm::ortho(-128.f,128.f,-128.f,128.f);
    options.visibility.bounds={{-128,-128},{128,128}};
    for(int frame=0;frame<4;++frame) {
        const auto expected=draw(window,target,scene,true);
        const auto extraction=adapter.extract(extract);require(extraction.rejected.empty(),"ordinary sprite extraction rejected scene features");
        const auto saved=registry.get<TransformComponent>(entities[0].getHandle());
        require(window.beginFrame(false),"extracted snapshot frame failed");target.bind();Renderer2D::clear(.12f,.13f,.18f,1);
        require(bool(renderer.draw(view,extraction.snapshot,options)),"extracted snapshot render failed");target.unbind();window.endFrame();
        Pixels actual;int w=0,h=0;require(window.getDevice()->readRenderTarget(target.getHandle(),actual,w,h),"extracted snapshot readback failed");
        same(expected,actual,"read-only ECS extraction / hierarchy / Y-sort / snapshot GPU parity");
        require(std::memcmp(&saved,&registry.get<TransformComponent>(entities[0].getHandle()),sizeof(saved))==0,"snapshot rendering changed ECS transform");
        registry.get<TransformComponent>(entities[0].getHandle()).position.x+=5;
        registry.get<SpriteComponent>(entities[400].getHandle()).color.b=float(frame)/4;
        extract.textureRevision=Renderer2D::textureViewRevision();
    }
}

void graphChecks(Window& window,Framebuffer& target) {
    using namespace RenderV2;auto& device=*window.getDevice();RendererContext context(device);
    const auto outA=context.createTarget(kSize,kSize),outB=context.createTarget(kSize,kSize);
    require(bool(outA) && bool(outB),"graph outputs failed");
    RenderGraph graph;GraphTextureDesc transient;transient.name="first clear";transient.width=transient.height=kSize;
    const auto a=graph.texture(transient);transient.name="second clear";const auto b=graph.texture(transient);
    auto imported=transient;imported.transient=false;imported.imported=outA.value;imported.name="out A";const auto outputA=graph.texture(imported);
    imported.imported=outB.value;imported.name="out B";const auto outputB=graph.texture(imported);
    const auto clearA=graph.pass({"clear A",{{a,Access::ColorWrite,LoadOp::Clear,StoreOp::Store,{.25f,.5f,.75f,1}}},{}});
    const auto copyA=graph.pass({"copy A",{{a,Access::Sample},{outputA,Access::ColorWrite}},{clearA}});
    const auto clearB=graph.pass({"clear B",{{b,Access::ColorWrite,LoadOp::Clear,StoreOp::Store,{.75f,.25f,.5f,1}}},{copyA}});
    graph.pass({"copy B",{{b,Access::Sample},{outputB,Access::ColorWrite}},{clearB}});
    const auto compiled=graph.compile();require(bool(compiled) && compiled.plan->physicalTargets().size()==1,"graph did not reuse nonoverlapping physical target");
    GraphExecutor executor(context);
    for(int frame=0;frame<16;++frame) {
        require(window.beginFrame(false),"graph frame failed");target.bind();
        const auto result=executor.execute(*compiled.plan,[&](const GraphExecutor::PassExecution& pass){
            for(const auto& binding:pass.bindings) if(binding.access==Access::Sample) {
                FullscreenDesc copy;copy.textures[0]=copy.textures[1]=binding.sampled;copy.overwritesTarget=true;device.drawFullscreen(copy);
            }
            return true;
        });
        require(result==GraphExecuteError::None && device.currentRenderTarget()==target.getHandle(),"graph failed or did not restore caller target");
        target.unbind();window.endFrame();
    }
    for(const auto id:{outA.value,outB.value}) {
        Pixels actual;int w=0,h=0;require(device.readRenderTarget(context.legacyTarget(id),actual,w,h),"graph readback failed");
        require(window.beginFrame(false),"graph reference frame failed");target.bind();
        const auto color=id==outA.value?glm::vec4(.25f,.5f,.75f,1):glm::vec4(.75f,.25f,.5f,1);
        device.clear(color.r,color.g,color.b,color.a);target.unbind();window.endFrame();
        Pixels expected;require(device.readRenderTarget(target.getHandle(),expected,w,h),"graph reference readback failed");
        same(expected,actual,"graph render/sample/reuse barriers and imported output");
    }
    require(executor.retainedTargets()==1,"graph physical pool leaked targets across frames");
    // A plan can own an import version; ID-based imports are pinned for the
    // whole execution as well, rather than looked up after each callback.
    auto pinnedA=context.lease(outA.value).value;const auto nativeA=context.legacyTarget(pinnedA);
    RenderGraph pinnedGraph;auto pinnedDesc=transient;pinnedDesc.transient=false;pinnedDesc.importedVersion=context.lease(outB.value).value;
    const auto pinnedB=pinnedGraph.texture(pinnedDesc);pinnedDesc.importedVersion={};pinnedDesc.imported=outA.value;
    const auto importedA=pinnedGraph.texture(pinnedDesc);
    pinnedGraph.pass({"pinned clear",{{pinnedB,Access::ColorWrite,LoadOp::Clear,StoreOp::Store,{.125f,.625f,.875f,1}}},{}});
    pinnedGraph.pass({"copy after ID retirement",{{pinnedB,Access::Sample},{importedA,Access::ColorWrite}},{}});
    const auto pinnedPlan=pinnedGraph.compile();require(bool(pinnedPlan),"pinned graph did not compile");context.destroy(outB.value);
    require(window.beginFrame(false),"pinned graph frame failed");target.bind();int calls=0;
    require(executor.execute(*pinnedPlan.plan,[&](const auto& pass) {
        if(++calls==1) context.destroy(outA.value);
        for(const auto& binding:pass.bindings) if(binding.access==Access::Sample) {
            FullscreenDesc copy;copy.textures[0]=copy.textures[1]=binding.sampled;copy.overwritesTarget=true;device.drawFullscreen(copy);
        }
        return true;
    })==GraphExecuteError::None && calls==2,"graph import was lost after public ID retirement");
    target.unbind();window.endFrame();Pixels actual,expected;int w=0,h=0;
    require(device.readRenderTarget(nativeA,actual,w,h),"leased graph output capture failed");
    require(window.beginFrame(false),"leased graph reference frame failed");target.bind();device.clear(.125f,.625f,.875f,1);target.unbind();window.endFrame();
    require(device.readRenderTarget(target.getHandle(),expected,w,h),"leased graph reference capture failed");
    same(expected,actual,"graph pins explicit versions and imports retired between passes");
}

void snapshotChecks(Window& window,Framebuffer& target) {
    using namespace RenderV2;
    RendererContext context(*window.getDevice());SnapshotRenderer renderer(context);
    const auto view=renderer.createView(),dormant=renderer.createView();
    require(bool(view) && bool(dormant),"snapshot view creation failed");
    RenderWorld world;std::vector<ItemId> ids;std::vector<ItemData> source;
    auto geometry=std::make_shared<RenderV2::Geometry>();
    geometry->vertices={{{-25,-25,0},0,{0,0},0x9f20c040,0},{{25,-25,0},0,{1,0},0x9f20c040,0},{{0,30,0},0,{.5f,1},0x9f20c040,0}};
    geometry->indices={0,1,2};
    for(int i=0;i<321;++i) {
        ItemData item;item.transform.center={float((i%20)*12-115),float((i/20)*12-95),0};item.transform.axes={22,0,0,22};
        item.appearance.uvRect={0,0,1,1};item.appearance.color=packRGBA8({.7f,.2f,float(i%7)/8,.65f});
        item.material.texture=Renderer2D::getWhiteTextureID();
        if(i>=250) item.material.clip=1;
        if(i==160) {
            item.kind=RenderV2::ItemKind::Mesh;item.geometry=geometry;item.transform.center={0,0,0};item.transform.axes={1,0,0,1};
            item.visibility.automaticQuadBounds=false;item.visibility.bounds={{-25,-25},{25,30}};
        }
        ids.push_back(world.create(item).first);source.push_back(item);
    }
    const auto initial=world.freeze();const auto original=source;
    RenderView options;options.viewProjection=glm::ortho(-128.f,128.f,-128.f,128.f);
    options.visibility.bounds={{-128,-128},{128,128}};options.clips={{30,30,170,150}};
    auto read=[&]{Pixels pixels;int w=0,h=0;require(window.getDevice()->readRenderTarget(target.getHandle(),pixels,w,h),"snapshot readback failed");return pixels;};
    auto render=[&](ViewId selected,const FrameSnapshot& snapshot) {
        require(window.beginFrame(false),"snapshot frame failed");target.bind();Renderer2D::clear(.12f,.13f,.18f,1);
        const auto result=renderer.draw(selected,snapshot,options);require(bool(result),"snapshot draw rejected valid content");
        target.unbind();window.endFrame();return std::make_pair(read(),result);
    };
    auto reference=[&](const std::vector<ItemData>& values) {
        require(window.beginFrame(false),"snapshot reference frame failed");target.bind();Renderer2D::clear(.12f,.13f,.18f,1);
        Renderer2D::beginScene(options.viewProjection);
        for(const auto& item:values) {
            Renderer2D::flush();
            if(item.material.clip) window.getDevice()->setScissor(30,30,170,150);else window.getDevice()->clearScissor();
            if(item.kind==RenderV2::ItemKind::Mesh) {
                Renderer2D::drawMesh(geometry->vertices.data(),geometry->vertices.size(),geometry->indices.data(),geometry->indices.size(),item.material.texture);
            } else {
                const auto color=item.appearance.color;
                const glm::vec4 rgba{float(color&255)/255,float((color>>8)&255)/255,float((color>>16)&255)/255,float(color>>24)/255};
                Renderer2D::drawSpriteAxes(item.transform.center,glm::vec2(item.transform.axes),{item.transform.axes.z,item.transform.axes.w},item.material.texture,rgba);
            }
        }
        Renderer2D::endScene();window.getDevice()->clearScissor();target.unbind();window.endFrame();return read();
    };
    const auto expectedInitial=reference(original);const auto first=render(view,initial);
    same(expectedInitial,first.first,"snapshot mixed sprite/mesh/clip draw");
    require(first.second.draws==4,"one mixed mesh must split only its neighboring sprite spans");
    render(dormant,initial);
    const auto staticFrame=render(view,initial);
    require(staticFrame.second.transformBytes==0 && staticFrame.second.appearanceBytes==0,"static snapshot repacked/uploaded unchanged streams");
    for(int frame=0;frame<5;++frame) {
        source[40].transform.center.x+=3;source[40].appearance.color^=0x33u;
        require(world.update(ids[40],source[40],Dirty::Transform|Dirty::Appearance)==WorldError::None,"snapshot update failed");
        render(view,world.freeze());
    }
    const auto current=world.freeze();const auto expectedCurrent=reference(source);
    const auto resumed=render(dormant,current);
    same(expectedCurrent,resumed.first,"snapshot dormant view replays all missed transform and appearance changes");
    same(expectedInitial,render(view,initial).first,"snapshot renderer can materialize an older immutable snapshot");
    // Rejection is transactional with respect to drawing, even if the invalid
    // material comes last in a long otherwise valid visible list.
    auto unsupported=source.back();unsupported.material.readsScreen=true;world.update(ids.back(),unsupported,Dirty::Material);
    require(window.beginFrame(false),"invalid snapshot frame failed");target.bind();Renderer2D::clear(.12f,.13f,.18f,1);
    require(renderer.draw(view,world.freeze(),options).error==DrawError::UnsupportedMaterial,"screen feedback must require an explicit graph history binding");
    target.unbind();window.endFrame();const auto rejected=read();
    for(std::size_t i=4;i<rejected.size();i+=4) require(std::equal(rejected.begin(),rejected.begin()+4,rejected.begin()+i),"invalid snapshot drew a partial frame");
    require(renderer.destroyView(view) && renderer.destroyView(dormant) && !renderer.destroyView(view),"snapshot view destruction/generation failed");
    require(context.counts().instances==0 && context.counts().sprites==0,"snapshot view leaked retained buffers");
    std::printf("PASS snapshot stream cache / local mixed spans / dormant views / preflight\n");
}

void postFilterChecks(Window& window) {
    auto& dev=*window.getDevice();
    for(const auto size:{glm::ivec2{12,10},glm::ivec2{128,72}}) {
        Pixels pattern(static_cast<size_t>(size.x*size.y*4));
        for(size_t i=0;i<pattern.size();++i) pattern[i]=i%4==3?255:static_cast<unsigned char>((i*73+i/7*37)%256);
        TextureDesc desc;desc.pixels=pattern.data();desc.width=size.x;desc.height=size.y;
        desc.channels=4;desc.filter=TextureFilter::Linear;desc.generateMipmaps=false;
        auto texture=dev.createTexture(desc);require(texture!=0,"post pattern creation failed");
        Framebuffer target;require(target.create(size.x/2,size.y/2,RenderTargetFormat::RGBA16F),"post target failed");
        Framebuffer capture;require(capture.create(size.x/2,size.y/2),"post capture target failed");
        auto render=[&](PostPass pass) {
            require(window.beginFrame(false),"post filter frame failed");target.bind();
            FullscreenDesc post;post.pass=pass;post.textures[0]=texture;post.overwritesTarget=true;
            post.params[0]={1.f/size.x,1.f/size.y,.5f,.25f};dev.drawFullscreen(post);
            capture.bind();FullscreenDesc copy;copy.textures[0]=target.getColorTexture();copy.overwritesTarget=true;
            dev.drawFullscreen(copy);
            target.unbind();window.endFrame();Pixels pixels;int w=0,h=0;
            require(dev.readRenderTarget(capture.getHandle(),pixels,w,h),"post filter readback failed");return pixels;
        };
        for(const auto pair:{std::pair{PostPass::Prefilter,PostPass::Prefilter2x},std::pair{PostPass::Downsample,PostPass::Downsample2x}}) {
            auto a=render(pair.first),b=render(pair.second);require(a.size()==b.size(),"post filter sizes differ");
            int delta=0;for(size_t i=0;i<a.size();++i) delta=std::max(delta,std::abs(int(a[i])-int(b[i])));
            require(delta<=1,"aligned post filter exceeds existing 1/255 post tolerance");
        }
        dev.destroyTexture(texture);
    }
    std::printf("PASS aligned 2:1 post filters / linear reference / HDR targets\n");
}

void lightGridChecks(Window& window,Framebuffer& target) {
    Scene scene("light grid parity");
    const unsigned char pixel[]={180,110,230,255};
    const auto normal=Renderer2D::createTexture(pixel,1,1,4,TextureFilter::Nearest);
    std::vector<Entity> sprites,lights;populate(scene,400,Renderer2D::getWhiteTextureID(),sprites);
    for(size_t i=0;i<sprites.size();++i) {
        auto& sp=sprites[i].getComponent<SpriteComponent>();sp.layer=int(i%2);sp.normalMapID=i%3==0?normal:0;sp.unshaded=i%11==0;
        sprites[i].getComponent<TransformComponent>().position*=.3f;
    }
    for(int i=0;i<32;++i) {
        auto e=scene.createEntity("light");e.getComponent<TransformComponent>().position={float(i%8)*28.f-98.f,float(i/8)*55.f-82.f,0};
        auto& l=e.addComponent<Light2DComponent>();l.radius=39.f;l.energy=.6f;l.color={.3f+float(i%3)*.2f,.5f,.7f};
        l.shadows=i%5==0;l.layerMask=i%3==0?1:i%3==1?2:3;lights.push_back(e);
    }
    auto occ=scene.createEntity("occluder");occ.addComponent<LightOccluder2DComponent>().points={{-30,-4},{30,-4},{30,4},{-30,4}};
    scene.settings().environment.ambientLight={.1f,.15f,.2f};
    for(int frame=0;frame<4;++frame) {
        // General normal-mapped path first; retained sprite packets afterward.
        if(frame==2) for(auto e:sprites) e.getComponent<SpriteComponent>().normalMapID=0;
        for(size_t i=0;i<lights.size();++i) {
            lights[i].getComponent<TransformComponent>().position.x+=float(int(i%3)-1)*3.5f;
            if(frame==3) lights[i].getComponent<Light2DComponent>().radius=1000.f;
        }
        const auto camera=glm::ortho(-128.f,128.f,-128.f,128.f)*glm::rotate(glm::mat4(1),.07f*frame,glm::vec3(0,0,1));
        setTestEnv("MYENGINE_TILED_LIGHTS","0",1);auto expected=draw(window,target,scene,false,camera);
        setTestEnv("MYENGINE_TILED_LIGHTS","1",1);same(expected,draw(window,target,scene,false,camera),"light grid exact: motion / normals / shadows / layers / alpha / rotated camera / overlap fallback");
    }
    setTestEnv("MYENGINE_TILED_LIGHTS","1",1);Renderer2D::destroyTexture(normal);
}

void metalFailureChecks(Window& window) {
    if(window.getBackend()!=RenderBackend::Metal) return;
    auto& dev=*window.getDevice();
    const unsigned char green[]={40,200,80,255};
    TextureDesc desc;desc.width=desc.height=1;desc.channels=4;desc.pixels=green;
    desc.filter=TextureFilter::Nearest;desc.generateMipmaps=false;
    const auto stable=dev.createTexture(desc);require(stable,"Metal fault fixture texture");
    const auto initial=dev.resourceStats();
    unsigned operations=0;
    for(const char* fault:{"texture.create","upload.buffer","upload.command","upload.encoder",
                          "texture.sampler","texture.metadata","texture.handle"}) {
        for(bool replace:{false,true}) {
            // Exercise an actual new upload command even when asset-loading
            // copies normally share an outside-frame submission.
            require(dev.waitIdle(),"Metal fault boundary drain");
            setTestEnv("MYENGINE_METAL_FAIL",fault,1);
            require(replace?!dev.replaceTexture(stable,desc):!dev.createTexture(desc),"Metal failed texture was published");
            require(!*SDL_getenv("MYENGINE_METAL_FAIL"),"Metal texture fault was not exercised");
            require(!dev.hasDeviceError(),"recoverable Metal texture failure poisoned device");
            const auto stats=dev.resourceStats();
            require(stats.textures==initial.textures && stats.textureBytes==initial.textureBytes,"Metal texture failure leaked accounting");
            ++operations;
        }
    }
    for(const char* fault:{"texture.create","texture.sampler","texture.metadata","texture.handle","target.metadata","target.handle"}) {
        setTestEnv("MYENGINE_METAL_FAIL",fault,1);
        require(!dev.createRenderTarget(16,16,RenderTargetFormat::RGBA8),"Metal failed target was published");
        require(!*SDL_getenv("MYENGINE_METAL_FAIL"),"Metal target fault was not exercised");
        const auto stats=dev.resourceStats();
        require(stats.textures==initial.textures && stats.targets==initial.targets && stats.targetBytes==initial.targetBytes,
                "Metal target failure leaked accounting");++operations;
    }
    QuadInstance q{};q.axes={16,0,0,16};q.uvRect={0,0,1,1};
    std::fill(std::begin(q.colors),std::end(q.colors),0xffffffffu);
    for(const char* fault:{"buffer.metadata","buffer.handle"}) {
        setTestEnv("MYENGINE_METAL_FAIL",fault,1);
        require(!dev.createInstanceBuffer(&q,1),"Metal failed retained buffer was published");
        require(!*SDL_getenv("MYENGINE_METAL_FAIL"),"Metal retained fault was not exercised");++operations;
    }
    require(dev.waitIdle() && !dev.hasDeviceError(),"Metal fault drain failed");
    Framebuffer target;require(target.create(16,16),"Metal recovery target");
    require(window.beginFrame(false),"Metal recovery frame");target.bind();dev.clear(0,0,0,1);
    BatchDrawDesc draw;draw.instances=&q;draw.quadCount=1;draw.textures=&stable;draw.textureCount=1;
    draw.viewProjection=glm::ortho(-8.f,8.f,-8.f,8.f);dev.submitBatch(draw);
    target.unbind();window.endFrame();Pixels pixels;int w=0,h=0;
    require(dev.readRenderTarget(target.getHandle(),pixels,w,h),"Metal recovery readback");
    const size_t center=(8*16+8)*4;
    require(std::equal(green,green+4,pixels.begin()+center),"Metal recovery changed existing texture content");
    dev.destroyTexture(stable);
    std::printf("PASS Metal texture/replace/target/buffer rollback and recovery: %u faults\n",operations);
}

void metalReadbackChecks(Window& window) {
    if(window.getBackend()!=RenderBackend::Metal) return;
    auto& device=*window.getDevice();
    Framebuffer target;require(target.create(13,7),"Metal readback fault fixture failed");
    Pixels pixels={1,2,3};int width=91,height=92;
    require(window.beginFrame(false),"Metal readback fault frame failed");target.bind();device.clear(0,1,0,1);
    require(!device.readRenderTarget(target.getHandle(),pixels,width,height),"Metal accepted synchronous readback during recording");
    require(pixels==Pixels({1,2,3}) && width==91 && height==92,"recording readback changed output");
    target.unbind();window.endFrame();
    for(const char* fault:{"readback.buffer","readback.command","readback.encoder","readback.complete"}) {
        setTestEnv("MYENGINE_METAL_FAIL",fault,1);
        require(!device.readRenderTarget(target.getHandle(),pixels,width,height),"Metal failed readback reported success");
        require(!*SDL_getenv("MYENGINE_METAL_FAIL"),"Metal readback fault was not exercised");
        require(pixels==Pixels({1,2,3}) && width==91 && height==92,"failed Metal readback changed output");
        require(!device.hasDeviceError(),"recoverable Metal readback fault poisoned the device");
    }
    require(device.readRenderTarget(target.getHandle(),pixels,width,height),"Metal readback did not recover");
    require(width==13 && height==7 && pixels.size()==13*7*4,"Metal recovery readback dimensions differ");
    for(size_t i=0;i<pixels.size();i+=4)
        require(pixels[i]==0 && pixels[i+1]==255 && pixels[i+2]==0 && pixels[i+3]==255,"Metal recovery readback lost rendered pixels");
    std::puts("PASS Metal synchronous readback rejects recording / allocation+encoder+completion failure preserves output");
}

void metalUploadChecks(Window& window) {
    if(window.getBackend()!=RenderBackend::Metal) return;
    auto& dev=*window.getDevice();const auto initial=dev.resourceStats();
    struct Image {TextureHandle texture=0;std::array<unsigned char,4> color{};};
    std::vector<Image> images;
    TextureDesc desc;desc.width=desc.height=1;desc.channels=4;
    desc.filter=TextureFilter::Nearest;desc.generateMipmaps=false;
    std::array<unsigned char,4> source{};
    for(unsigned i=0;i<130;++i) {
        source={static_cast<unsigned char>(i&1?255:0),static_cast<unsigned char>(i&2?255:0),255,255};
        desc.pixels=source.data();
        Image image;image.color=source;image.texture=dev.createTexture(desc);
        require(image.texture,"Metal burst upload creation failed");
        source.fill(0); // create/update must own the caller's bytes immediately.
        if(i%3==0) {
            image.color={0,255,0,255};source=image.color;
            dev.updateTexture(image.texture,source.data());source.fill(0);
        }
        if(i%5==0) {
            image.color={255,0,0,255};source=image.color;
            require(dev.replaceTexture(image.texture,desc),"Metal burst replacement failed");source.fill(0);
        }
        if(i%7==0) {dev.destroyTexture(image.texture);image.texture=0;image.color={0,0,0,255};}
        images.push_back(image);
    }
    Framebuffer target;require(target.create(kSize,kSize),"Metal burst target");
    QuadInstance q{};q.axes={16,0,0,16};q.uvRect={0,0,1,1};
    std::fill(std::begin(q.colors),std::end(q.colors),0xffffffffu);
    BatchDrawDesc draw;draw.instances=&q;draw.quadCount=1;draw.textureCount=1;
    draw.viewProjection=glm::ortho(0.f,float(kSize),0.f,float(kSize));
    require(window.beginFrame(false),"Metal burst frame");target.bind();dev.clear(0,0,0,1);
    for(size_t i=0;i<images.size();++i) if(images[i].texture) {
        q.center={float(i%16)*16+8,float(i/16)*16+8,0};
        draw.textures=&images[i].texture;dev.submitBatch(draw);
    }
    target.unbind();window.endFrame();Pixels pixels;int w=0,h=0;
    require(dev.readRenderTarget(target.getHandle(),pixels,w,h),"Metal burst readback");
    for(size_t i=0;i<images.size();++i) {
        const auto offset=((i/16*16+8)*kSize+i%16*16+8)*4;
        require(std::equal(images[i].color.begin(),images[i].color.end(),pixels.begin()+offset),"Metal burst lost upload/version order or borrowed caller memory");
        dev.destroyTexture(images[i].texture);
    }
    // Cross the byte limit as well as the copy-count limit. Commands must keep
    // these resources alive even when their handles retire before submission.
    std::vector<unsigned char> large(1025*1024*4,255);
    desc.width=1025;desc.height=1024;desc.pixels=large.data();
    const auto first=dev.createTexture(desc),second=dev.createTexture(desc);
    require(first && second,"Metal large upload boundary failed");
    dev.destroyTexture(first);dev.destroyTexture(second);
    desc.width=desc.height=1;desc.pixels=source.data();source={0,255,0,255};
    const auto old=dev.createTexture(desc);require(old,"Metal frame upload fixture");
    require(window.beginFrame(false),"Metal frame upload begin");target.bind();dev.clear(0,0,0,1);
    q.center={8,8,0};draw.textures=&old;dev.submitBatch(draw);
    source={0,0,255,255};const auto fresh=dev.createTexture(desc);source.fill(0);
    require(fresh,"Metal in-frame create failed");
    q.center.x=24;draw.textures=&fresh;dev.submitBatch(draw);
    target.unbind();window.endFrame();
#if MYENGINE_HAS_METAL
    const auto transfers=metalFrameDiagnostics(dev);
    if(transfers.nativeTransfers) require(transfers.transferEncoders==1 && dev.frameCounters().queueSubmits==1,
        "Metal4 in-frame upload switched to a legacy queue or lost transfer accounting");
#endif
    // This update stays pending until readback; it must not reorder either draw.
    source={255,0,0,255};dev.updateTexture(old,source.data());source.fill(0);
    require(dev.readRenderTarget(target.getHandle(),pixels,w,h),"Metal frame upload readback");
    const std::array<unsigned char,4> green{0,255,0,255},blue{0,0,255,255};
    require(std::equal(green.begin(),green.end(),pixels.begin()+(8*kSize+8)*4),"Metal upload reordered a preceding draw");
    require(std::equal(blue.begin(),blue.end(),pixels.begin()+(8*kSize+24)*4),"Metal in-frame upload did not precede its draw");
    dev.destroyTexture(old);dev.destroyTexture(fresh);target.destroy();
    require(dev.waitIdle(),"Metal upload final drain");
    const auto end=dev.resourceStats();
    require(end.textures==initial.textures && end.targets==initial.targets && end.textureBytes==initial.textureBytes && end.targetBytes==initial.targetBytes,
            "Metal upload burst leaked resource accounting");
    std::puts("PASS Metal batched upload ownership / count+byte boundaries / replace+destroy / frame ordering / readback flush");
}

void solidTextureChecks(Window& window,Framebuffer& target) {
    auto& dev=*window.getDevice();const unsigned char white[]={255,255,255,255},red[]={255,0,0,255};
    const auto texture=Renderer2D::createTexture(white,1,1,4,TextureFilter::Nearest);
    std::array<TextureHandle,RHI::kMaxBatchTextures> textures;textures.fill(Renderer2D::getWhiteTextureID());textures[1]=texture;
    std::array<SamplerCode,RHI::kMaxBatchTextures> samplers{};
    SpriteTransform transform;transform.center={-64,0,0};transform.axes={32,0,0,32};
    SpriteAppearance appearance;appearance.color=0xffffffffu;appearance.uvRect={0,0,1,1};appearance.texIndex=1;
    SpriteStreamUpdate update{&transform,&appearance,1};auto buffer=dev.createSpriteBuffer(update);
    const InstanceRange range{0,1};update.transformRanges=&range;update.transformRangeCount=1;
    const auto vp=glm::ortho(-128.f,128.f,-128.f,128.f);
    require(window.beginFrame(false),"solid texture frame failed");target.bind();Renderer2D::clear(.12f,.13f,.18f,1);Renderer2D::beginScene(vp);
    Renderer2D::drawPacket(buffer,1,textures.data(),samplers.data(),BlendMode::Mix,2,nullptr,true);
    dev.updateTexture(texture,red);transform.center.x=0;dev.updateSpriteBuffer(buffer,update);
    Renderer2D::drawPacket(buffer,1,textures.data(),samplers.data(),BlendMode::Mix,2,nullptr,true);
    TextureDesc desc;desc.pixels=white;desc.width=desc.height=1;desc.filter=TextureFilter::Nearest;desc.generateMipmaps=false;
    require(dev.replaceTexture(texture,desc),"solid texture replacement failed");transform.center.x=64;dev.updateSpriteBuffer(buffer,update);
    Renderer2D::drawPacket(buffer,1,textures.data(),samplers.data(),BlendMode::Mix,2,nullptr,true);
    Renderer2D::destroyTexture(texture);dev.destroySpriteBuffer(buffer);Renderer2D::endScene();target.unbind();window.endFrame();
    Pixels actual,expected;int w=0,h=0;require(dev.readRenderTarget(target.getHandle(),actual,w,h),"solid texture read failed");
    require(window.beginFrame(false),"solid texture reference failed");target.bind();Renderer2D::clear(.12f,.13f,.18f,1);Renderer2D::beginScene(vp);
    Renderer2D::drawQuad({-64,0,0},{32,32},{1,1,1,1});Renderer2D::drawQuad({0,0,0},{32,32},{1,0,0,1});Renderer2D::drawQuad({64,0,0},{32,32},{1,1,1,1});
    Renderer2D::endScene();target.unbind();window.endFrame();require(dev.readRenderTarget(target.getHandle(),expected,w,h),"solid texture reference read failed");
    same(expected,actual,"solid white specialization / in-frame upload invalidation / replacement / destruction");
}

void indexedSpriteChecks(Window& window,Framebuffer& target) {
    auto& dev=*window.getDevice();
    const bool indexed=dev.supportsIndexedSprites();
    setTestEnv("MYENGINE_GPU_CULLING","2",1);
    std::vector<TextureHandle> textures;
    for(int i=0;i<270;++i) {
        const unsigned char pixels[]={static_cast<unsigned char>(20+(i*47)%230),static_cast<unsigned char>(20+(i*71)%230),
            static_cast<unsigned char>(20+(i*97)%230),255,240,120,60,140,40,200,220,190,180,40,200,255};
        textures.push_back(Renderer2D::createTexture(pixels,2,2,4,TextureFilter::Nearest));
        require(textures.back()!=0,"indexed texture creation failed");
    }
    {
        Scene scene("indexed textures and stable order");std::vector<Entity> entities;
        populate(scene,1080,textures[0],entities);
        for(size_t i=0;i<entities.size();++i) {
            entities[i].getComponent<TransformComponent>().position*=.2f;
            auto& sp=entities[i].getComponent<SpriteComponent>();sp.textureID=textures[i%textures.size()];
            sp.unshaded=i%7==0;
            sp.filter=i%3==0?SamplerFilter::Linear:SamplerFilter::Nearest;
            sp.wrap=i%2==0?TextureWrap::Mirror:TextureWrap::Repeat;sp.tiling={1.5f,2.f};
        }
        for(int phase=0;phase<6;++phase) {
            if(phase==1) for(auto e:entities) {e.getComponent<TransformComponent>().position.x+=.75f;e.getComponent<TransformComponent>().rotation.z+=11.f;}
            if(phase==2) scene.settings().ySortLayers=1u<<1;
            if(phase==3) for(size_t i=0;i<entities.size();++i) {
                auto& sp=entities[i].getComponent<SpriteComponent>();sp.layer=i<540?1:2;
                sp.blend=(i/135)%2?BlendMode::Add:BlendMode::Mix;
            }
            if(phase==4) {
                for(int i=0;i<32;++i) {
                    auto e=scene.createEntity("indexed light");e.getComponent<TransformComponent>().position={float(i%8)*28.f-98.f,float(i/8)*55.f-82.f,0};
                    auto& l=e.addComponent<Light2DComponent>();l.radius=39;l.energy=.6f;l.shadows=i%5==0;l.layerMask=6;
                }
                scene.settings().environment.ambientLight={.1f,.15f,.2f};
                auto e=scene.createEntity("indexed occluder");e.addComponent<LightOccluder2DComponent>().points={{-30,-4},{30,-4},{30,4},{-30,4}};
            }
            if(phase==5) for(size_t i=0;i<entities.size();i+=5) entities[i].getComponent<SpriteComponent>().normalMapID=textures[0];
            setTestEnv("MYENGINE_BINDLESS","0",1);auto expected=draw(window,target,scene,!indexed);
            const auto oldDraws=Renderer2D::getStats().drawCalls;
            setTestEnv("MYENGINE_BINDLESS","1",1);same(expected,draw(window,target,scene,false),"indexed exact: 270 textures / sampler pairs / movement / Y sort / blend / layers / tiled lights / shadows / normal fallback");
            if(phase==0 && indexed) require(Renderer2D::getStats().drawCalls<oldDraws/4,"indexed draw reduction not exercised");
            same(expected,draw(window,target,scene,false),"indexed cached unchanged frame");
        }
    }
    if(!indexed) {
        for(auto texture:textures) Renderer2D::destroyTexture(texture);
        std::puts("PASS classic fallback: 270 textures / samplers / order / lights / normal maps, immediate reference");
        return;
    }
    // Exercise descriptor-pool rollover (>64), eviction (>128), physical replacement,
    // stale generation fallback, and two independent buffer versions within a frame.
    std::array<TextureHandle,IndexedTextures::Count> table;table.fill(Renderer2D::getWhiteTextureID());
    std::array<SamplerCode,IndexedTextures::Count> samplers{};
    SpriteTransform transform;transform.center={-64,0,0};transform.axes={32,0,0,32};
    SpriteAppearance appearance;appearance.color=0xffffffffu;appearance.uvRect={0,0,1,1};appearance.texIndex=200;
    SpriteStreamUpdate update{&transform,&appearance,1};auto buffer=dev.createSpriteBuffer(update);
    const InstanceRange transformRange{0,1};update.transformRanges=&transformRange;update.transformRangeCount=1;
    const auto vp=glm::ortho(-128.f,128.f,-128.f,128.f);
    const unsigned char red[]={255,0,0,255},green[]={0,255,0,255};
    for(int frame=0;frame<6;++frame) {
        const auto texture=Renderer2D::createTexture(red,1,1,4,TextureFilter::Nearest);table[200]=texture;
        transform.center.x=-64;dev.updateSpriteBuffer(buffer,update);
        require(window.beginFrame(false),"indexed lifetime frame failed");target.bind();Renderer2D::clear(.12f,.13f,.18f,1);Renderer2D::beginScene(vp);
        for(unsigned variant=0;variant<130;++variant) {
            for(unsigned bit=0;bit<8;++bit) samplers[bit+1]=variant&(1u<<bit)?makeSamplerCode(SamplerFilter::Nearest,TextureWrap::Clamp):0;
            Renderer2D::drawIndexedPacket(buffer,1,table.data(),samplers.data(),BlendMode::Mix);
        }
        TextureDesc desc;desc.pixels=green;desc.width=desc.height=1;desc.filter=TextureFilter::Nearest;desc.generateMipmaps=false;
        require(dev.replaceTexture(texture,desc),"indexed physical replacement failed");
        transform.center.x=0;dev.updateSpriteBuffer(buffer,update);
        Renderer2D::drawIndexedPacket(buffer,1,table.data(),samplers.data(),BlendMode::Mix);
        Renderer2D::destroyTexture(texture);
        transform.center.x=64;dev.updateSpriteBuffer(buffer,update);
        Renderer2D::drawIndexedPacket(buffer,1,table.data(),samplers.data(),BlendMode::Mix);
        // Switch back to a legacy pipeline in the same rendering scope.
        Renderer2D::drawQuad({0,64,0},{32,32},{.2f,.4f,.6f,1});
        Renderer2D::endScene();target.unbind();window.endFrame();
    }
    dev.destroySpriteBuffer(buffer);require(dev.waitIdle(),"indexed resource retirement failed");
    Pixels actual,expected;int w=0,h=0;require(dev.readRenderTarget(target.getHandle(),actual,w,h),"indexed lifetime read failed");
    require(window.beginFrame(false),"indexed lifetime reference failed");target.bind();Renderer2D::clear(.12f,.13f,.18f,1);Renderer2D::beginScene(vp);
    Renderer2D::drawQuad({-64,0,0},{32,32},{1,0,0,1});Renderer2D::drawQuad({0,0,0},{32,32},{0,1,0,1});
    Renderer2D::drawQuad({64,0,0},{32,32},{1,1,1,1});Renderer2D::drawQuad({0,64,0},{32,32},{.2f,.4f,.6f,1});
    Renderer2D::endScene();target.unbind();window.endFrame();require(dev.readRenderTarget(target.getHandle(),expected,w,h),"indexed reference read failed");
    same(expected,actual,"indexed pool rollover / eviction / in-flight replacement / stale handles / stream versions / legacy switch");
    for(auto texture:textures) Renderer2D::destroyTexture(texture);
    setTestEnv("MYENGINE_GPU_CULLING","1",1);
}

void fusedBloomChecks(Window& window) {
    auto& dev=*window.getDevice();
#if MYENGINE_HAS_METAL
    const char* mode=std::getenv("MYENGINE_METAL_BLOOM");
    struct RestoreBloom {bool present;std::string value;~RestoreBloom(){if(present) setTestEnv("MYENGINE_METAL_BLOOM",value.c_str(),1);else unsetenv("MYENGINE_METAL_BLOOM");}} restore{mode!=nullptr,mode?mode:""};
#endif
    for(const auto size:{glm::ivec2{128,96},glm::ivec2{120,72},glm::ivec2{36,20}}) {
        Framebuffer source;require(source.create(size.x,size.y,RenderTargetFormat::RGBA16F),"bloom HDR source failed");
        Framebuffer expected[4],actual[4],capture[4],exact[4];BloomDownsampleDesc desc;desc.source=source.getColorTexture();desc.threshold=.7f;desc.knee=.35f;
        int w=size.x,h=size.y;
        while(desc.levels<4 && w%2==0 && h%2==0) {
            w/=2;h/=2;const auto i=desc.levels++;
            require(expected[i].create(w,h,RenderTargetFormat::RGBA16F) && actual[i].create(w,h,RenderTargetFormat::RGBA16F,true) && capture[i].create(w,h),"bloom levels failed");
            if(dev.backend()==RenderBackend::Metal) require(exact[i].create(w,h,RenderTargetFormat::RGBA16F),"exact raster bloom target failed");
            desc.targets[i]=actual[i].getHandle();
        }
        // Repeated reuse tests compute -> raster -> compute hazards and descriptor lifetime.
        for(int frame=0;frame<3;++frame) {
            require(window.beginFrame(false),"bloom frame failed");source.bind();Renderer2D::clear(.1f,.2f,.3f,1);
            Renderer2D::beginScene(glm::ortho(0.f,float(size.x),0.f,float(size.y)));
            for(int y=0;y<size.y;y+=4) for(int x=0;x<size.x;x+=4)
                Renderer2D::drawQuad({float(x)+2,float(y)+2,0},{4,4},{float((x+y+frame)%17)*.22f,float((x*3+y)%19)*.15f,float((x+y*3)%23)*.12f,1});
            Renderer2D::endScene();
            for(unsigned i=0;i<desc.levels;++i) {
                expected[i].bind();FullscreenDesc d;d.pass=i?PostPass::Downsample2x:PostPass::Prefilter2x;
                d.textures[0]=i?expected[i-1].getColorTexture():desc.source;d.params[0]={0,0,desc.threshold,desc.knee};d.overwritesTarget=true;dev.drawFullscreen(d);
            }
            source.bind();const auto bound=dev.currentRenderTarget();
#if MYENGINE_HAS_METAL
            if(dev.backend()==RenderBackend::Metal) setTestEnv("MYENGINE_METAL_BLOOM","compute",1);
#endif
            const bool fused=dev.downsampleBloom(desc);
            require(dev.currentRenderTarget()==bound,"fused bloom changed current target");
            if(dev.backend()==RenderBackend::OpenGL) {require(!fused,"unexpected GL compute path");window.endFrame();break;}
            require(fused,"native fused bloom unavailable");
#if MYENGINE_HAS_METAL
            if(dev.backend()==RenderBackend::Metal) {
                auto raster=desc;for(unsigned i=0;i<desc.levels;++i) raster.targets[i]=exact[i].getHandle();
                setTestEnv("MYENGINE_METAL_BLOOM","raster",1);
                require(dev.downsampleBloom(raster),"exact raster bloom unavailable");
                require(dev.currentRenderTarget()==bound,"raster bloom changed current target");
                setTestEnv("MYENGINE_METAL_BLOOM","compute",1);
            }
#endif
            // Unsupported extents and aliases must reject without touching output/state.
            auto invalid=desc;invalid.targets[0]=source.getHandle();require(!dev.downsampleBloom(invalid),"bloom source alias accepted");
            invalid=desc;invalid.targets[1]=invalid.targets[0];require(!dev.downsampleBloom(invalid),"bloom output alias accepted");
            window.endFrame();
            auto read=[&](Framebuffer& level,unsigned i) {
                require(window.beginFrame(false),"bloom capture frame failed");capture[i].bind();
                FullscreenDesc d;d.pass=PostPass::Composite;d.textures[0]=d.textures[1]=level.getColorTexture();
                d.params[1]={.125f,1,1,1};d.params[2]={1,1,1,1};d.overwritesTarget=true;dev.drawFullscreen(d);window.endFrame();
                Pixels pixels;int cw=0,ch=0;require(dev.readRenderTarget(capture[i].getHandle(),pixels,cw,ch),"bloom capture failed");return pixels;
            };
#if MYENGINE_HAS_METAL
            if(dev.backend()==RenderBackend::Metal) for(unsigned i=0;i<desc.levels;++i)
                require(metalReadHalfTexture(dev,actual[i].getColorTexture())==metalReadHalfTexture(dev,exact[i].getColorTexture()),
                        "raster bloom differs in raw half bits from compute reference");
#endif
            for(unsigned i=0;i<desc.levels;++i) {
                const auto a=read(expected[i],i),b=read(actual[i],i);require(a.size()==b.size(),"bloom image size mismatch");
                int delta=0;for(size_t j=0;j<a.size();++j) delta=std::max(delta,std::abs(int(a[j])-int(b[j])));
                if(delta>1) std::fprintf(stderr,"fused bloom %dx%d level %u delta %d\n",size.x,size.y,i,delta);
                require(delta<=1,"fused bloom differs from sequential HDR reference");
            }
        }
    }
#if MYENGINE_HAS_METAL
    if(dev.backend()==RenderBackend::Metal) std::puts("PASS Metal compute/raster bloom: raw FP16 bit equality / 2-3-4 levels / partial extents / repeated reuse");
#endif
    std::printf("PASS HDR pyramid: %s\n",dev.backend()==RenderBackend::OpenGL?"explicit raster fallback":"fused 2-3-4 levels / partial groups / reuse / alias rejection");
}

void vertexTargetChecks(Window& window,Framebuffer& target) {
    auto& dev=*window.getDevice();
    ShaderLibrary::registerSource("builtin:render_vertex_target.shader",R"(
shader_type canvas_item;
render_mode unshaded;
void vertex() { COLOR = texture(TEXTURE, vec2(0.5)); }
void fragment() { COLOR = VERTEX_COLOR; }
)");
    ShaderMaterialComponent material;material.setShader("builtin:render_vertex_target.shader");
    const auto* resolved=ShaderLibrary::resolve(material);require(resolved!=nullptr,"vertex target shader failed");
    Framebuffer source;require(source.create(32,32),"vertex source target failed");
    QuadInstance quad{};quad.axes={80,0,0,80};quad.uvRect={0,0,1,1};
    for(auto& color:quad.colors) color=0xffffffffu;
    const auto retained=dev.createInstanceBuffer(&quad,1);require(retained!=0,"vertex retained buffer failed");
    const auto vp=glm::ortho(-128.f,128.f,-128.f,128.f);
    for(int path=0;path<3;++path) {
        const glm::vec4 color{float(64+path*32)/255.f,128.f/255.f,192.f/255.f,1};
        require(window.beginFrame(false),"vertex source frame failed");
        source.bind();dev.clear(color.r,color.g,color.b,1);target.bind();Renderer2D::clear(.12f,.13f,.18f,1);
        Renderer2D::beginScene(vp);Renderer2D::setShader(&resolved->state);
        if(path==0) Renderer2D::drawSpriteFast({0,0,0},{80,80},source.getColorTexture(),{1,1,1,1});
        else if(path==1) Renderer2D::drawRetained(retained,0,1,source.getColorTexture(),0,glm::mat4(1));
        else {
            const MeshVertex vertices[]={{{-40,-40,0},0,{0,0},0xffffffffu,0},{{40,-40,0},0,{1,0},0xffffffffu,0},
                                         {{40,40,0},0,{1,1},0xffffffffu,0},{{-40,40,0},0,{0,1},0xffffffffu,0}};
            const std::uint32_t indices[]={0,1,2,2,3,0};
            Renderer2D::drawMesh(vertices,4,indices,6,source.getColorTexture());
        }
        Renderer2D::setShader(nullptr);Renderer2D::endScene();target.unbind();window.endFrame();
        Pixels actual,expected;int w=0,h=0;require(dev.readRenderTarget(target.getHandle(),actual,w,h),"vertex target readback failed");
        require(window.beginFrame(false),"vertex reference frame failed");target.bind();Renderer2D::clear(.12f,.13f,.18f,1);
        Renderer2D::beginScene(vp);Renderer2D::drawQuad({0,0,0},{80,80},color);Renderer2D::endScene();target.unbind();window.endFrame();
        require(dev.readRenderTarget(target.getHandle(),expected,w,h),"vertex reference readback failed");
        same(expected,actual,"render target vertex sampling / transient-retained-mesh synchronization");
    }
    dev.destroyInstanceBuffer(retained);
}
// Independent fresh-texture reference: a stale mip chain can pass backend
// parity when every backend has the same bug. Check outside and inside a frame.
void spriteColorPrecisionChecks(Window& window,Framebuffer& target) {
    auto& dev=*window.getDevice();if(!dev.supportsSpriteStreams()) return;
    constexpr size_t count=256*256;
    std::vector<SpriteTransform> transforms(count);std::vector<SpriteAppearance> appearances(count);
    std::vector<QuadInstance> quads(count);
    for(size_t i=0;i<count;++i) {
        const auto c=std::uint32_t(i%256),alpha=std::uint32_t(i/256);
        const auto word=c|(((c*37)&255)<<8)|((255-c)<<16)|(alpha<<24);
        auto& t=transforms[i];t.center={float(i%256)+.5f,float(i/256)+.5f,0};t.axes={1,0,0,1};
        auto& appearance=appearances[i];appearance.uvRect={.17f,.23f,1.7f,1.3f};appearance.color=word;
        auto& q=quads[i];q.center=t.center;q.axes=t.axes;q.uvRect=appearance.uvRect;q.texIndex=0;
        std::fill(std::begin(q.colors),std::end(q.colors),word);
    }
    const SpriteStreamUpdate update{transforms.data(),appearances.data(),count};
    const auto buffer=dev.createSpriteBuffer(update);require(buffer,"precision sprite buffer failed");
    const unsigned char pixels[]={255,200,101,255,27,193,221,137,121,54,251,202,211,99,9,174};
    TextureDesc textureDesc;textureDesc.width=textureDesc.height=2;textureDesc.pixels=pixels;
    textureDesc.filter=TextureFilter::Linear;textureDesc.generateMipmaps=false;
    const auto texture=dev.createTexture(textureDesc);require(texture,"precision texture failed");
    const auto vp=glm::ortho(0.f,256.f,0.f,256.f);
    LightingUniforms lighting;lighting.ambient={.37f,.59f,.83f,1};
    const SamplerCode sampler=makeSamplerCode(SamplerFilter::Linear,TextureWrap::Repeat);
    const auto capture=[&](bool retained,TextureHandle image,const glm::vec4& background,const LightingUniforms* lights) {
        require(window.beginFrame(false),"precision frame failed");target.bind();dev.clear(background.r,background.g,background.b,background.a);
        const size_t cap=retained?std::max<size_t>(1,dev.maxRetainedSpritesPerDraw()):RHI::kMaxQuadsPerBatch;
        for(size_t first=0;first<count;first+=cap) {
            const auto n=std::min(cap,count-first);
            if(retained) {
                RetainedDrawDesc draw;draw.buffer=buffer;draw.first=first;draw.count=n;draw.textures=&image;draw.textureCount=1;
                draw.samplers=&sampler;draw.viewProjection=vp;draw.lighting=lights;draw.textureMask=1;dev.submitSpriteBuffer(draw);
            } else {
                BatchDrawDesc draw;draw.instances=quads.data()+first;draw.quadCount=n;draw.textures=&image;draw.textureCount=1;
                draw.samplers=&sampler;draw.viewProjection=vp;draw.lighting=lights;draw.textureMask=1;dev.submitBatch(draw);
            }
        }
        target.unbind();window.endFrame();Pixels pixels;int w=0,h=0;
        require(dev.readRenderTarget(target.getHandle(),pixels,w,h),"precision readback failed");return pixels;
    };
    for(const auto image:{Renderer2D::getWhiteTextureID(),texture})
        for(const auto background:{glm::vec4(0),glm::vec4(.12f,.13f,.18f,.7f)})
            for(const auto* lights:{static_cast<const LightingUniforms*>(nullptr),static_cast<const LightingUniforms*>(&lighting)}) {
                const auto expected=capture(false,image,background,lights);
                same(expected,capture(true,image,background,lights),"65536 color/alpha combinations / sampled texture / lighting / blended background");
            }
    dev.destroySpriteBuffer(buffer);dev.destroyTexture(texture);
    std::puts("PASS sprite color precision: 256 channel values x256 alpha, white/filtered texture, lighting/background");
}

void solidSpriteChecks(Window& window,Framebuffer& target) {
    auto& dev=*window.getDevice();if(!dev.supportsSpriteStreams()) return;
    std::vector<SpriteTransform> transforms(8);std::vector<SpriteAppearance> appearances(8);
    for(size_t i=0;i<transforms.size();++i) {
        transforms[i].center={float(i%4)*59-88.5f,float(i/4)*91-45.5f,0};
        transforms[i].axes=i%2?glm::vec4(-37,13,7,43):glm::vec4(43,-7,13,37);
        appearances[i].uvRect={-.3f,.1f,10000,-10000};
        appearances[i].color=packRGBA8({float(i+1)/9.f,.37f,.71f,float(i+1)/9.f});
    }
    size_t count=4;
    SpriteStreamUpdate update{transforms.data(),appearances.data(),count};
    const auto buffer=dev.createSpriteBuffer(update);require(buffer,"solid sprite buffer failed");
    const unsigned char white[]={255,255,255,255},tinted[]={91,203,47,157};
    TextureDesc textureDesc;textureDesc.width=textureDesc.height=1;textureDesc.pixels=white;
    textureDesc.generateMipmaps=false;textureDesc.filter=TextureFilter::Nearest;
    const auto texture=dev.createTexture(textureDesc);require(texture,"solid sprite texture failed");
    const auto capture=[&](bool retained,BlendMode blend,bool replaceDuringFrame,bool projective) {
        require(window.beginFrame(false),"solid sprite frame failed");target.bind();dev.clear(.12f,.13f,.18f,.7f);
        auto vp=glm::ortho(-128.f,128.f,-128.f,128.f);if(projective) vp[0][3]=.001f;
        for(size_t first=0;first<count;first+=2) {
            if(replaceDuringFrame && first==2) dev.updateTexture(texture,tinted);
            const auto n=std::min<size_t>(2,count-first);
            if(retained) {
                RetainedDrawDesc draw;draw.buffer=buffer;draw.first=first;draw.count=n;draw.textures=&texture;
                draw.textureCount=1;draw.textureMask=1;draw.viewProjection=vp;draw.blend=blend;dev.submitSpriteBuffer(draw);
            } else {
                QuadInstance quads[2]{};
                for(size_t i=0;i<n;++i) {
                    const auto index=first+i;auto& q=quads[i];q.center=transforms[index].center;q.axes=transforms[index].axes;
                    q.uvRect=appearances[index].uvRect;q.texIndex=appearances[index].texIndex;
                    std::fill(std::begin(q.colors),std::end(q.colors),appearances[index].color);
                }
                BatchDrawDesc draw;draw.instances=quads;draw.quadCount=n;draw.textures=&texture;
                draw.textureCount=1;draw.textureMask=1;draw.viewProjection=vp;draw.blend=blend;dev.submitBatch(draw);
            }
        }
        target.unbind();window.endFrame();Pixels pixels;int w=0,h=0;
        require(dev.readRenderTarget(target.getHandle(),pixels,w,h),"solid sprite readback failed");
        if(replaceDuringFrame) dev.updateTexture(texture,white);
        return pixels;
    };
    Pixels ordinary;
    for(int phase=0;phase<8;++phase) {
        InstanceRange range{0,count};
        if(phase==1 || phase==2) {appearances[1].texIndex=phase==1?packTexCode(0,-1,false,true):0;range={1,1};}
        if(phase==4) dev.updateTexture(texture,tinted);
        if(phase==5) dev.updateTexture(texture,white);
        if(phase==6) {count=8;range={0,count};appearances[7].texIndex=packTexCode(0,-1,false,true);}
        if(phase==7) {count=4;range={0,count};}
        update.count=count;update.transformRanges=&range;update.transformRangeCount=1;
        update.appearanceRanges=&range;update.appearanceRangeCount=1;dev.updateSpriteBuffer(buffer,update);
        for(const auto blend:{BlendMode::Mix,BlendMode::Add,BlendMode::Subtract,BlendMode::Multiply})
            for(const bool projective:{false,true}) {
                const auto expected=capture(false,blend,phase==5,projective);
                same(expected,capture(true,blend,phase==5,projective),"solid sprite / SDF partial update / resize / blend / in-frame texture change / projection");
                if(blend==BlendMode::Mix && !projective) {
                    if(phase==0) ordinary=expected;
                    if(phase==1) require(expected!=ordinary,"white-texture SDF fixture does not expose derivatives");
                }
            }
    }
    dev.destroySpriteBuffer(buffer);dev.destroyTexture(texture);
}

void unknownLightingRevisionChecks(Window& window,Framebuffer& target) {
    auto& dev=*window.getDevice();
    const auto white=Renderer2D::getWhiteTextureID();
    const auto render=[&](bool unknown) {
        require(window.beginFrame(false),"lighting revision frame failed");target.bind();dev.clear(0,0,0,1);
        QuadInstance quad{};quad.axes={64,0,0,64};quad.uvRect={0,0,1,1};
        std::fill(std::begin(quad.colors),std::end(quad.colors),0xffffffffu);
        BatchDrawDesc draw;draw.instances=&quad;draw.quadCount=1;draw.textures=&white;draw.textureCount=1;
        draw.viewProjection=glm::ortho(-128.f,128.f,-128.f,128.f);
        LightingUniforms lighting;lighting.ambient={1,0,0,1};draw.lighting=&lighting;
        quad.center={-48,0,0};draw.lightingRevision=unknown?0:10001;dev.submitBatch(draw);
        lighting.ambient={0,1,0,1};quad.center={48,0,0};draw.lightingRevision=unknown?0:10002;dev.submitBatch(draw);
        target.unbind();window.endFrame();Pixels pixels;int w=0,h=0;
        require(dev.readRenderTarget(target.getHandle(),pixels,w,h),"lighting revision readback failed");return pixels;
    };
    same(render(false),render(true),"revision0 must not alias different lighting blocks");
    std::puts("PASS unknown lighting revision / two distinct uniforms in one frame");
}

void mipUpdateChecks(Window& window,Framebuffer& target) {
    auto& dev=*window.getDevice();
    Pixels red(64*64*4),green(red.size());
    for(size_t i=0;i<red.size();i+=4) {red[i]=red[i+3]=255;green[i+1]=green[i+3]=255;}
    TextureDesc desc;desc.width=desc.height=64;desc.filter=TextureFilter::LinearMipmap;desc.generateMipmaps=true;
    desc.pixels=red.data();const auto updated=dev.createTexture(desc);require(updated,"mip fixture create failed");
    desc.pixels=green.data();const auto fresh=dev.createTexture(desc);require(fresh,"mip reference create failed");
    const auto drawTexture=[&](TextureHandle texture,bool updateInFrame) {
        require(window.beginFrame(false),"mip frame failed");target.bind();dev.clear(0,0,0,1);
        if(updateInFrame) dev.updateTexture(texture,green.data());
        Renderer2D::beginScene(glm::ortho(-128.f,128.f,-128.f,128.f));
        Renderer2D::drawSpriteFast({0,0,0},{8,8},texture);Renderer2D::endScene();
        target.unbind();window.endFrame();Pixels result;int w=0,h=0;
        require(dev.readRenderTarget(target.getHandle(),result,w,h),"mip readback failed");return result;
    };
    const auto reference=drawTexture(fresh,false);
    require(drawTexture(updated,false)!=reference,"mip fixture does not expose old color");
    dev.updateTexture(updated,green.data());same(reference,drawTexture(updated,false),"outside-frame mip update");
    dev.updateTexture(updated,red.data());same(reference,drawTexture(updated,true),"in-frame mip update");
    dev.destroyTexture(updated);dev.destroyTexture(fresh);
    std::puts("PASS fresh-texture mip reference / outside and inside frame updates");
}

void nativeReadChecks(Window& window,Framebuffer& target) {
    if(window.getBackend()==RenderBackend::OpenGL) return;
    auto& dev=*window.getDevice();
    const auto color=dev.renderTargetTexture(target.getHandle());
    require(window.beginFrame(false),"native declaration frame");target.bind();dev.clear(.2f,.3f,.4f,1);
    // End the target pass, then prepare sampling without relying on eager transitions.
    target.unbind();NativePass pass;NativeTexture native;
    require(dev.nativeTexture(color,native),"native view unavailable");
    const NativeTextureRead read{color,NativeSampleStage::VertexAndFragment,native.handle};
    // Native passes on offscreen targets avoid any dependency on WSI availability.
    Framebuffer output;require(output.create(kSize,kSize),"native destination");output.bind();
    require(dev.beginNativePass(pass,&read,1),"explicit native read failed");dev.nativeStateChanged();
    const auto feedback=NativeTextureRead{dev.renderTargetTexture(output.getHandle()),NativeSampleStage::Fragment};
    require(!dev.beginNativePass(pass,&feedback,1),"native feedback was accepted");
    output.unbind();window.endFrame();require(dev.waitIdle(),"native declaration completion");
    std::puts("PASS explicit native sampling declaration / feedback rejection");
}

void vulkanFailureChecks(Window& window) {
    if(window.getBackend()!=RenderBackend::Vulkan) return;
    auto& dev=*window.getDevice();
    const std::uint32_t pixel=0xff00ff00;TextureDesc desc;desc.width=desc.height=1;desc.pixels=&pixel;
    desc.filter=TextureFilter::Nearest;desc.generateMipmaps=false;
    const auto stable=dev.createTexture(desc);require(stable,"fault fixture texture failed");
    require(dev.waitIdle(),"fault fixture drain failed");
    const auto before=dev.resourceStats();
    for(const char* fault:{"image.create","image.allocate","image.bind","image.view","image.sampler","texture.metadata",
                          "buffer.create","buffer.bind","buffer.metadata","command.allocate","command.begin","command.end","fence.create"}) {
        expectedNativeFailure=true;setTestEnv("MYENGINE_VK_FAIL",fault,1);
        const auto created=dev.createTexture(desc);
        const bool replaced=dev.replaceTexture(stable,desc);
        setTestEnv("MYENGINE_VK_FAIL","",1);expectedNativeFailure=false;
        require(!created && !replaced,"injected create/replace failure published a texture");
        int w=0,h=0;require(dev.getTextureSize(stable,w,h) && w==1 && h==1,"failed replace destroyed old texture");
        require(!dev.hasDeviceError(),"recoverable allocation failure poisoned the device");
        const auto after=dev.resourceStats();require(after.textures==before.textures && after.textureBytes==before.textureBytes,"texture metadata rollback failed");
    }
    for(const char* fault:{"image.create","image.allocate","image.bind","image.view","image.sampler","texture.metadata","target.metadata"}) {
        expectedNativeFailure=true;setTestEnv("MYENGINE_VK_FAIL",fault,1);
        const auto target=dev.createRenderTarget(32,32,RenderTargetFormat::RGBA8);
        setTestEnv("MYENGINE_VK_FAIL","",1);expectedNativeFailure=false;
        require(!target,"injected target failure published a target");
        require(dev.resourceStats().targets==before.targets,"target stats leaked on failure");
    }
    for(const char* fault:{"buffer.allocate","buffer.map"}) {
        expectedNativeFailure=true;setTestEnv("MYENGINE_VK_FAIL",fault,1);
        const auto buffer=dev.createInstanceBuffer(nullptr,40000); // larger than pooled pages
        setTestEnv("MYENGINE_VK_FAIL","",1);expectedNativeFailure=false;
        require(!buffer,"injected buffer allocation/map failure published a buffer");
    }
    dev.destroyTexture(stable);
    require(!loggedError.load(),"unexpected validation error during fault injection");
    std::puts("PASS Vulkan create/replace/target/buffer failure rollback: 35 injected operations");
}

void swapchainFailureChecks(Window& window,Framebuffer& target) {
    if(window.getBackend()!=RenderBackend::Vulkan) return;
    auto& dev=*window.getDevice();
    std::vector<const char*> faults={"swapchain.capabilities","swapchain.formats.count","swapchain.formats",
        "swapchain.modes.count","swapchain.modes","swapchain.create","swapchain.metadata","swapchain.images.count",
        "swapchain.images","swapchain.view","swapchain.view.late","swapchain.semaphore","swapchain.semaphore.late","swapchain.publish"};
#if MYENGINE_HAS_VULKAN
    if(static_cast<VulkanDevice&>(dev).usesPresentFences()) {faults.push_back("swapchain.fence");faults.push_back("swapchain.fence.late");}
#endif
    for(const char* fault:faults) {
        require(dev.waitIdle(),"swapchain fault initial drain");
        dev.onResize(window.getDrawableWidth(),window.getDrawableHeight());
        expectedNativeFailure=true;setTestEnv("MYENGINE_VK_FAIL",fault,1);
        const bool began=window.beginFrame(true);
        setTestEnv("MYENGINE_VK_FAIL","",1);expectedNativeFailure=false;
        if(began) window.endFrame();
        require(!began && !dev.isFrameActive() && !dev.hasDeviceError(),"swapchain allocation failure was not recoverable");
        // A failed WSI recreation must not take offscreen rendering down.
        require(window.beginFrame(false),"offscreen unavailable while WSI dirty");
        target.bind();dev.clear(.25f,.5f,.75f,1);target.unbind();window.endFrame();
        Pixels offscreen;int width=0,height=0;
        require(dev.readRenderTarget(target.getHandle(),offscreen,width,height),"offscreen read after WSI failure");
        require(!offscreen.empty() && offscreen[0]==64 && offscreen[1]==128 && offscreen[2]==191,"WSI failure changed offscreen content");
        dev.requestBackbufferCapture();bool recovered=false;
        for(int retry=0;retry<20 && !recovered;++retry) {
            SDL_PumpEvents();window.refreshSize();recovered=window.beginFrame(true);
            if(!recovered) SDL_Delay(1);
        }
        require(recovered,"swapchain did not recover after allocation failure");
        dev.clear(.25f,.5f,.75f,1);window.endFrame();Pixels pixels;
        require(dev.fetchCapture(pixels,width,height) && width==window.getDrawableWidth() && height==window.getDrawableHeight(),"recreated swapchain capture unavailable");
        require(!pixels.empty() && pixels[0]==64 && pixels[1]==128 && pixels[2]==191 && pixels[3]==255,"recreated swapchain capture changed color");
        require(!loggedError.load() && !dev.hasDeviceError(),"swapchain rollback validation error");
    }
    require(window.beginFrame(true),"out-of-date fixture frame");dev.clear(.25f,.5f,.75f,1);
    setTestEnv("MYENGINE_VK_FAIL","present.out_of_date",1);window.endFrame();setTestEnv("MYENGINE_VK_FAIL","",1);
    require(!dev.hasDeviceError(),"enqueued out-of-date present poisoned device");
    require(window.beginFrame(true),"enqueued out-of-date present did not recreate");dev.clear(.25f,.5f,.75f,1);window.endFrame();
    require(!loggedError.load() && dev.waitIdle(),"out-of-date present retirement validation error");
    std::printf("PASS swapchain transaction / offscreen availability / recovery capture: %zu faults; queued out-of-date retirement\n",faults.size());
}

void terminalVulkanFailure(Window& window,const std::string& fault) {
    require(window.getBackend()==RenderBackend::Vulkan,"terminal fault requires Vulkan");
    auto& dev=*window.getDevice();expectedNativeFailure=true;
    if(fault=="queue.submit") {
        TextureDesc desc;const std::uint32_t white=0xffffffff;desc.width=desc.height=1;desc.pixels=&white;
        setTestEnv("MYENGINE_VK_FAIL",fault.c_str(),1);
        require(!dev.createTexture(desc),"failed upload submit published a texture");
    } else if(fault=="descriptor.reset" || fault=="command.reset") {
        setTestEnv("MYENGINE_VK_FAIL",fault.c_str(),1);require(!window.beginFrame(false),"failed pool reset began frame");
    } else if(fault=="present.queue" || fault=="present.wait" || fault=="present.reset") {
        if(fault!="present.queue") {
#if MYENGINE_HAS_VULKAN
            require(static_cast<VulkanDevice&>(dev).usesPresentFences(),"present fence fault requires maintenance1");
#endif
        }
        const auto attempts=std::max<std::uint32_t>(dev.nativeInfo().imageCount+2,4);
        for(std::uint32_t frame=0;frame<attempts && !dev.hasDeviceError();++frame) {
            require(window.beginFrame(true),"present fault frame begin");dev.clear(.25f,.5f,.75f,1);
            // Leave real pending presents before failing recycle/queueing.
            if(frame>=2) setTestEnv("MYENGINE_VK_FAIL",fault.c_str(),1);
            window.endFrame();
        }
    } else {
        require(fault=="frame.end" || fault=="frame.reset" || fault=="frame.submit","unknown terminal fault");
        require(window.beginFrame(true),"terminal fault frame begin");dev.clear(0,0,0,1);
        setTestEnv("MYENGINE_VK_FAIL",fault.c_str(),1);window.endFrame();
        require(dev.frameCounters().queueSubmits==0,"failed frame submitted or presented");
    }
    setTestEnv("MYENGINE_VK_FAIL","",1);expectedNativeFailure=false;
    require(dev.hasDeviceError() && !dev.isFrameActive(),"terminal failure did not close the frame/device");
    require(!window.beginFrame(false),"terminal failure continued into fence wait");
    require(!loggedError.load(),"terminal failure produced validation error");
    std::printf("PASS Vulkan terminal failure without present/deadlock: %s\n",fault.c_str());
}

void windowChecks(Window& window, Framebuffer& target) {
    auto& dev = *window.getDevice();
    for (const auto size : {glm::ivec2{320,240}, glm::ivec2{480,320}, glm::ivec2{320,240}}) {
        SDL_SetWindowSize(window.getSDLWindow(),size.x,size.y);
        SDL_PumpEvents();window.refreshSize();
        dev.requestBackbufferCapture();
        bool began = false;
        for (int retry = 0; retry < 10 && !began; ++retry) {
            SDL_PumpEvents();window.refreshSize();began = window.beginFrame(true);
            if (!began) SDL_Delay(1);
        }
        require(began,"resized window did not resume");
        Renderer2D::clear(0,0,0,1);
        Renderer2D::beginScene(glm::ortho(-128.f,128.f,-128.f,128.f));
        Renderer2D::drawQuad({0,0,0},{256,256},{.25f,.5f,.75f,1});
        Renderer2D::endScene();window.endFrame();
        Pixels pixels;int width=0,height=0;
        require(dev.fetchCapture(pixels,width,height),"window capture failed");
        require(width==window.getDrawableWidth() && height==window.getDrawableHeight(),"resize capture dimensions differ");
        for (const auto point : {glm::ivec2{width/2,height/2},glm::ivec2{0,0},glm::ivec2{width-1,height-1}}) {
            const size_t offset=(static_cast<size_t>(point.y)*width+point.x)*4;
            require(pixels[offset]==64 && pixels[offset+1]==128 && pixels[offset+2]==191 && pixels[offset+3]==255,
                    "resized backbuffer was not fully rendered");
        }
        require(!dev.hasDeviceError() && !loggedError.load(),"window validation error");
    }
    SDL_MinimizeWindow(window.getSDLWindow());SDL_PumpEvents();
    Scene empty("offscreen while minimized");
    const auto pixels=draw(window,target,empty,false);
    require(!pixels.empty(),"offscreen rendering failed while minimized");
    SDL_RestoreWindow(window.getSDLWindow());SDL_PumpEvents();window.refreshSize();
    dev.requestBackbufferCapture();
    bool restored = false;
    for (int retry = 0; retry < 30 && !restored; ++retry) {
        SDL_PumpEvents();window.refreshSize();restored = window.beginFrame(true);
        if (!restored) SDL_Delay(10);
    }
    require(restored,"restored window did not resume presentation");
    Renderer2D::clear(.25f,.5f,.75f,1);
    window.endFrame();
    Pixels restoredPixels;int restoredWidth=0,restoredHeight=0;
    require(dev.fetchCapture(restoredPixels,restoredWidth,restoredHeight),"restored capture failed");
    require(!restoredPixels.empty() && restoredPixels[0]==64 && restoredPixels[1]==128 && restoredPixels[2]==191,
            "restored backbuffer contents differ");
    require(dev.waitIdle(),"window lifecycle drain failed");
    require(!dev.hasDeviceError() && !loggedError.load(),"restore validation error");
    std::printf("PASS window present / capture / resize / minimized offscreen / restore\n");
}

}
int main(int argc,char** argv) {
    const TestHarness::Init harness("Render correctness");
    if(argc!=2 && argc!=3) {std::fprintf(stderr,"usage: MyEngineRenderTests <opengl|metal|vulkan>\n");return 2;}
    try {
        RenderBackend backend;
        require(RHI::parseBackend(argv[1],backend),"unknown backend");
        require(RHI::isBackendAvailable(backend),"backend not compiled");
        Log::setSink([](Log::Level level,const std::string& message){
            if(level==Log::Level::Error && (!expectedNativeFailure || message.find("Vulkan validation:")!=std::string::npos)) loggedError.store(true);
        });
        Runtime::useDefaultSystems();AssetManager::init();
        Window window;
        require(window.init("Render correctness",320,240,false,false,backend,false),"backend initialization failed");
        require(window.getBackend()==backend,"wrong backend");
        require(!window.getDevice()->configure({FrameDepth::One,false}),"live frame depth change accepted");
        setTestEnv("MYENGINE_GPU_CULLING","1",1);
        Renderer2D::init();RendererScope rendererScope;
        if(argc==3) {
            terminalVulkanFailure(window,argv[2]);rendererScope.close();window.shutdown();
            require(!loggedError.load(),"terminal fault shutdown validation error");return 0;
        }
        vulkanFailureChecks(window);
        metalFailureChecks(window);
        metalReadbackChecks(window);
        metalUploadChecks(window);
        Framebuffer target;
        require(target.create(kSize,kSize),"target creation failed");
        contextChecks(window);
        resourceVersionChecks(window,target);
        targetStateChecks(window);
        sizedTransferChecks(window);
        asyncReadbackChecks(window);
        textureSafetyChecks(window,target);
        extractionChecks(window,target);
        graphChecks(window,target);
        snapshotChecks(window,target);
        staleHandleChecks(window,target);
        packetChecks(window,target);
        trackedChecks(window,target);
        orderingChecks(window,target);
        shadowCacheChecks(window,target);
        streamVersionChecks(window,target);
        bufferChecks(window,target);
        postFilterChecks(window);
        fusedBloomChecks(window);
        lightGridChecks(window,target);
        indexedSpriteChecks(window,target);
        solidTextureChecks(window,target);
        vertexTargetChecks(window,target);
        spriteColorPrecisionChecks(window,target);
        solidSpriteChecks(window,target);
        unknownLightingRevisionChecks(window,target);
        mipUpdateChecks(window,target);
        nativeReadChecks(window,target);
        imguiFontChecks(window);
#if MYENGINE_HAS_METAL
        metalImGuiChecks(window);
#endif
        windowChecks(window,target);
        swapchainFailureChecks(window,target);
        require(window.getDevice()->waitIdle(),"GPU drain failed");
        require(!loggedError.load(),"render/validation logged an error");
        const bool culling=window.getDevice()->supportsGpuCulling();
        rendererScope.close();window.shutdown();
        require(!loggedError.load(),"renderer/device shutdown validation error");
        std::printf("PASS render correctness (%s, GPU culling %s)\n",argv[1],culling?"enabled":"unavailable");
        return 0;
    } catch(const std::exception& e) {std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}
}
