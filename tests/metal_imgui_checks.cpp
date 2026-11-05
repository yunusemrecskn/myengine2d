// Real editor UI rendering through the legacy encoder / Metal 4 queue bridge.
#include "Editor/ImGuiBackend/ImGuiBackend.h"
#include "Platform/Window.h"
#include "RHI/GraphicsDevice.h"
#include "Renderer/Renderer2D.h"
#include <imgui.h>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <vector>

namespace {
void require(bool value,const char* message) {if(!value) throw std::runtime_error(message);}
struct UiScope {
    GraphicsDevice& device;
    bool ready=false;
    explicit UiScope(GraphicsDevice& dev):device(dev) {ImGui::CreateContext();}
    ~UiScope() {
        if(device.isFrameActive()) device.endFrame();
        device.waitIdle();
        if(ready) ImGuiBackend::shutdown();
        ImGui::DestroyContext();
    }
};
}

void metalImGuiChecks(Window& window) {
    if(window.getBackend()!=RenderBackend::Metal) return;
    auto& device=*window.getDevice();UiScope ui(device);
    auto& io=ImGui::GetIO();io.IniFilename=nullptr;io.LogFilename=nullptr;
    ui.ready=ImGuiBackend::init(device);require(ui.ready,"Metal ImGui backend init failed");
    io.Fonts->AddFontDefault();
    const auto white=Renderer2D::getWhiteTextureID();
    for(int phase=0;phase<2;++phase) {
        const unsigned char green[]={0,255,0,255},blue[]={0,0,255,255};
        TextureDesc desc;desc.width=desc.height=1;desc.pixels=green;
        desc.generateMipmaps=false;desc.filter=TextureFilter::Nearest;
        const auto handle=device.createTexture(desc);require(handle,"Metal ImGui fixture texture");
        require(device.waitIdle(),"Metal ImGui fixture drain");
        NativeTexture old;require(device.nativeTexture(handle,old),"Metal ImGui native version");
        const auto id=ImGuiBackend::textureId(handle);require(id==old.handle,"Metal ImGui texture identity changed");
        desc.pixels=blue;require(device.replaceTexture(handle,desc),"Metal ImGui replacement failed");
        device.destroyTexture(handle);
        require(device.waitIdle(),"Metal ImGui retired upload drain");

        const float width=float(window.getWidth()),height=float(window.getHeight());
        io.DisplaySize={width,height};io.DisplayFramebufferScale={float(window.getDrawableWidth())/width,float(window.getDrawableHeight())/height};
        io.DeltaTime=1.f/60;
        ImGuiBackend::newFrame();ImGui::NewFrame();
        auto* list=ImGui::GetBackgroundDrawList();
        list->PushClipRect({16,16},{80,80},true);
        list->AddImage(ImTextureRef(id),{16,16},{96,96});
        list->PopClipRect();
        list->PushClipRect({104,92},{220,112},true);
        list->AddText({104,92},IM_COL32(255,255,255,255),"Metal bridge");
        list->PopClipRect();
        ImGui::Render();

        device.requestBackbufferCapture();bool began=false;
        for(int retry=0;retry<20 && !began;++retry) {SDL_PumpEvents();began=window.beginFrame(true);if(!began) SDL_Delay(1);}
        require(began,"Metal ImGui frame begin");device.clear(0,0,0,1);
        QuadInstance quad{};quad.axes={32,0,0,32};quad.uvRect={0,0,1,1};
        quad.center={32,height-32,0};
        BatchDrawDesc draw;draw.instances=&quad;draw.quadCount=1;draw.textures=&white;draw.textureCount=1;
        draw.viewProjection=glm::ortho(0.f,width,0.f,height);
        if(phase) {
            device.setViewport(0,0,window.getDrawableWidth()/2,window.getDrawableHeight());
            std::fill(std::begin(quad.colors),std::end(quad.colors),packRGBA8({1,0,0,1}));device.submitBatch(draw);
        }
        // The declaration must accept the retired physical version, and reject
        // invented handles without converting them into Objective-C objects.
        NativePass pass;NativeTextureRead read{handle,NativeSampleStage::Fragment,old.handle};
        require(device.beginNativePass(pass,&read,1),"Metal ImGui retired native read was lost");
        auto invalid=read;invalid.nativeHandle=1;
        require(!device.beginNativePass(pass,&invalid,1),"Metal accepted an unknown native texture");
        ImGuiBackend::render(ImGui::GetDrawData());
        if(phase) {
            quad.center.x=128;
            std::fill(std::begin(quad.colors),std::end(quad.colors),packRGBA8({0,0,1,1}));device.submitBatch(draw);
        }
        window.endFrame();std::vector<unsigned char> pixels;int w=0,h=0;
        require(device.fetchCapture(pixels,w,h),"Metal ImGui capture failed");
        auto pixel=[&](float x,float y) {
            const auto px=std::min(w-1,int(std::lround(x*io.DisplayFramebufferScale.x)));
            const auto py=std::max(0,h-1-int(std::lround(y*io.DisplayFramebufferScale.y)));
            const auto offset=(size_t(py)*w+px)*4;
            return std::array<unsigned char,4>{pixels[offset],pixels[offset+1],pixels[offset+2],pixels[offset+3]};
        };
        require(pixel(32,32)==std::array<unsigned char,4>{0,255,0,255},"Metal ImGui replaced/deleted texture version or clear/load order changed");
        require(pixel(88,32)==std::array<unsigned char,4>{0,0,0,255},"Metal ImGui scissor leaked");
        if(phase) {
            require(pixel(64,32)==std::array<unsigned char,4>{0,0,255,255},"Metal post-ImGui pipeline/viewport/scissor state was not restored");
            require(pixel(128,32)==std::array<unsigned char,4>{0,0,0,255},"Metal post-ImGui draw used the UI viewport");
        }
        bool text=false;
        for(int y=92;y<112;++y) for(int x=104;x<220;++x) {const auto p=pixel(float(x),float(y));text|=p[0]!=0 || p[1]!=0 || p[2]!=0;}
        require(text,"Metal ImGui font texture did not render");
        require(device.waitIdle() && !device.hasDeviceError(),"Metal ImGui completion failed");
    }
    std::puts("PASS real Metal ImGui / UI-only capture / native old-version pin / clip+font / Metal4-legacy-Metal4 state restoration");
}
