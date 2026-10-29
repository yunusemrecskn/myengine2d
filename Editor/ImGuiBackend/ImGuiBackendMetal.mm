#include "Editor/ImGuiBackend/ImGuiBackendMetal.h"
#include "RHI/GraphicsDevice.h"

#import <Metal/Metal.h>
#include <backends/imgui_impl_metal.h>
#include <backends/imgui_impl_sdl2.h>
#include <imgui.h>

namespace {
// ImGui_ImplMetal_NewFrame pass tanımından yalnız piksel biçimini okur; yüzey
// henüz alınmamış olabilir (geç alma), aynı biçimde 1×1 bir doku yeter.
id<MTLTexture> g_formatProbe = nil;
}

namespace ImGuiBackendMetal {

bool init(GraphicsDevice& device) {
    const NativeDeviceInfo info = device.nativeInfo();
    id<MTLDevice> mtl = (__bridge id<MTLDevice>)info.device;
    if (!mtl || !ImGui_ImplSDL2_InitForMetal(static_cast<SDL_Window*>(info.window))) return false;
    if (!ImGui_ImplMetal_Init(mtl)) {
        ImGui_ImplSDL2_Shutdown();
        return false;
    }
    MTLTextureDescriptor* probe = [MTLTextureDescriptor
        texture2DDescriptorWithPixelFormat:static_cast<MTLPixelFormat>(info.backbufferFormat)
                                     width:1 height:1 mipmapped:NO];
    probe.usage = MTLTextureUsageRenderTarget;
    probe.storageMode = MTLStorageModePrivate;
    g_formatProbe = [mtl newTextureWithDescriptor:probe];
    if(!g_formatProbe) {
        ImGui_ImplMetal_Shutdown();
        ImGui_ImplSDL2_Shutdown();
        return false;
    }
    return true;
}

void shutdown() {
    ImGui_ImplMetal_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    g_formatProbe = nil;
}

void newFrame() {
    @autoreleasepool {
        MTLRenderPassDescriptor* desc = [MTLRenderPassDescriptor renderPassDescriptor];
        desc.colorAttachments[0].texture = g_formatProbe;
        ImGui_ImplMetal_NewFrame(desc);
    }
}

void render(GraphicsDevice& device, ImDrawData* drawData) {
    NativePass pass;
    if (!device.beginNativePass(pass)) return;
    ImGui_ImplMetal_RenderDrawData(drawData, (__bridge id<MTLCommandBuffer>)pass.commandBuffer,
                                   (__bridge id<MTLRenderCommandEncoder>)pass.encoder);
    device.nativeStateChanged();   // ImGui aynı encoder'a kendi PSO/buffer/dokularını bağladı
}

} // namespace ImGuiBackendMetal
