#include "Editor/ImGuiBackend/ImGuiBackend.h"
#include "Editor/ImGuiBackend/ImGuiBackendMetal.h"
#include "RHI/GraphicsDevice.h"
#include "Core/Log.h"

#include <backends/imgui_impl_sdl2.h>
#include <imgui.h>
#if MYENGINE_HAS_OPENGL
#include <backends/imgui_impl_opengl3.h>
#endif
#if MYENGINE_HAS_VULKAN
#include <backends/imgui_impl_vulkan.h>
#endif

#include <unordered_map>
#include <vector>
#include <algorithm>

namespace {

GraphicsDevice* g_device = nullptr;
RenderBackend   g_backend = RenderBackend::OpenGL;
bool            g_ready = false;

#if MYENGINE_HAS_VULKAN
// ── Vulkan: doku başına ImGui descriptor set'i ──────────────────────────────
// ImGui'nin set havuzu sabit boyutludur: sınıra gelince en uzun süredir
// kullanılmayan (GPU'da işi bitmiş) set bırakılır. Silinen ya da yerel
// nesnesi değişen dokunun set'i, onu kullanmış kareler bitince bırakılır.
constexpr std::uint32_t kPoolSize = 1024;
constexpr std::size_t   kMaxSets = kPoolSize - 16;

struct VulkanSet {
    VkDescriptorSet set = VK_NULL_HANDLE;
    TextureHandle texture=kInvalidTexture;
    std::uint64_t nativeView=0;
    std::uint64_t   lastUse = 0;   // set'i kullanan son kare (GraphicsDevice::recordingFrame)
};
std::unordered_map<TextureHandle, VulkanSet> g_sets;
std::vector<VulkanSet> g_retiredSets;
VkDevice      g_vkDevice = VK_NULL_HANDLE;
std::uint32_t g_imageCount = 0;

std::size_t liveSetCount() { return g_sets.size() + g_retiredSets.size(); }

void freeCompletedSets() {
    const std::uint64_t done = g_device->completedFrame();
    for (auto it = g_retiredSets.begin(); it != g_retiredSets.end();) {
        if (it->lastUse <= done) {
            ImGui_ImplVulkan_RemoveTexture(it->set);
            it = g_retiredSets.erase(it);
        } else {
            ++it;
        }
    }
}

bool evictOldestSet() {
    const std::uint64_t done = g_device->completedFrame();
    auto oldest = g_sets.end();
    for (auto it = g_sets.begin(); it != g_sets.end(); ++it)
        if (it->second.lastUse <= done && (oldest == g_sets.end() || it->second.lastUse < oldest->second.lastUse))
            oldest = it;
    if (oldest == g_sets.end()) return false;
    ImGui_ImplVulkan_RemoveTexture(oldest->second.set);
    g_sets.erase(oldest);
    return true;
}

bool initVulkan(GraphicsDevice& device) {
    const NativeDeviceInfo info = device.nativeInfo();
    if (!ImGui_ImplSDL2_InitForVulkan(static_cast<SDL_Window*>(info.window))) return false;
    ImGui_ImplVulkan_InitInfo vk{};
    vk.ApiVersion = VK_API_VERSION_1_3;
    vk.Instance = static_cast<VkInstance>(info.instance);
    vk.PhysicalDevice = static_cast<VkPhysicalDevice>(info.physicalDevice);
    vk.Device = static_cast<VkDevice>(info.device);
    vk.QueueFamily = info.queueFamily;
    vk.Queue = static_cast<VkQueue>(info.queue);
    // ImGui 1.92 doku descriptor'ları için SAMPLER + SAMPLED_IMAGE tiplerini
    // ayrı ayrı kullanır; DescriptorPoolSize verilince havuzu kendisi kurar.
    vk.DescriptorPool = VK_NULL_HANDLE;
    vk.DescriptorPoolSize = kPoolSize;
    vk.CheckVkResultFn = [](VkResult result) {
        if (result != VK_SUCCESS) LOG_ERROR("ImGui Vulkan: VkResult " << static_cast<int>(result));
    };
    vk.MinImageCount = info.imageCount;
    vk.ImageCount = info.imageCount;
    vk.UseDynamicRendering = true;
    vk.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
    vk.PipelineInfoMain.PipelineRenderingCreateInfo.sType =
        VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    vk.PipelineInfoMain.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
    static VkFormat format;
    format = static_cast<VkFormat>(info.backbufferFormat);
    vk.PipelineInfoMain.PipelineRenderingCreateInfo.pColorAttachmentFormats = &format;
    if (!ImGui_ImplVulkan_Init(&vk)) {
        ImGui_ImplSDL2_Shutdown();
        return false;
    }
    g_vkDevice = vk.Device;
    g_imageCount = info.imageCount;
    // Silinen ya da yerel nesnesi değişen dokunun set'i, kullanan kareler bitince bırakılır.
    device.setTextureReleasedCallback([](TextureHandle texture) {
        const auto it = g_sets.find(texture);
        if (it == g_sets.end()) return;
        VulkanSet retired = it->second;
        retired.lastUse = std::max(retired.lastUse, g_device->recordingFrame());
        g_retiredSets.push_back(retired);
        g_sets.erase(it);
    });
    return true;
}

void shutdownVulkan() {
    if (g_vkDevice) vkDeviceWaitIdle(g_vkDevice);
    for (auto& [texture, entry] : g_sets) ImGui_ImplVulkan_RemoveTexture(entry.set);
    for (VulkanSet& entry : g_retiredSets) ImGui_ImplVulkan_RemoveTexture(entry.set);
    g_sets.clear();
    g_retiredSets.clear();
    ImGui_ImplVulkan_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    g_vkDevice = VK_NULL_HANDLE;
}

void newFrameVulkan() {
    freeCompletedSets();
    // Swapchain yeniden kurulunca görüntü sayısı değişebilir.
    const std::uint32_t images = g_device->nativeInfo().imageCount;
    if (images != 0 && images != g_imageCount) {
        ImGui_ImplVulkan_SetMinImageCount(images);
        g_imageCount = images;
    }
    ImGui_ImplVulkan_NewFrame();
}

std::uint64_t textureIdVulkan(TextureHandle texture) {
    // Every UI reference pins the prospective frame, including cached sets.
    NativeTexture current;if(!g_device->nativeTexture(texture,current)) return 0;
    auto it = g_sets.find(texture);
    if (it == g_sets.end()) {
        NativeTexture native;
        if (!g_device->nativeTexture(texture, native)) return 0;
        // Havuz dolduysa ve yer açılamazsa (hepsi bu karelerde kullanıldı)
        // küçük resim bu kare çizilmez; havuz taşıp boş set dönmez.
        if (liveSetCount() >= kMaxSets && !evictOldestSet()) return 0;
        VulkanSet entry;entry.texture=texture;entry.nativeView=native.handle;
        entry.set = ImGui_ImplVulkan_AddTexture(static_cast<VkSampler>(native.sampler),
                                                reinterpret_cast<VkImageView>(native.handle),
                                                static_cast<VkImageLayout>(native.layout));
        if (!entry.set) return 0;
        it = g_sets.emplace(texture, entry).first;
    }
    it->second.lastUse = g_device->recordingFrame();   // kare dışındaysa sıradaki kare
    return reinterpret_cast<std::uint64_t>(it->second.set);
}
#endif // MYENGINE_HAS_VULKAN

#if MYENGINE_HAS_OPENGL
bool initOpenGL(GraphicsDevice& device) {
    const NativeDeviceInfo info = device.nativeInfo();
    if (!ImGui_ImplSDL2_InitForOpenGL(static_cast<SDL_Window*>(info.window), info.glContext)) return false;
#if defined(__APPLE__)
    const char* glsl = "#version 150";
#else
    const char* glsl = "#version 130";
#endif
    if (!ImGui_ImplOpenGL3_Init(glsl)) {
        ImGui_ImplSDL2_Shutdown();
        return false;
    }
    return true;
}
#endif

} // namespace

namespace ImGuiBackend {

bool init(GraphicsDevice& device) {
    if (g_ready) return true;
    g_device = &device;
    g_backend = device.nativeInfo().backend;
    switch (g_backend) {
    case RenderBackend::OpenGL:
#if MYENGINE_HAS_OPENGL
        g_ready = initOpenGL(device);
#endif
        break;
    case RenderBackend::Metal:
#if MYENGINE_HAS_METAL
        g_ready = ImGuiBackendMetal::init(device);
#endif
        break;
    case RenderBackend::Vulkan:
#if MYENGINE_HAS_VULKAN
        g_ready = initVulkan(device);
#endif
        break;
    }
    if (!g_ready) g_device = nullptr;
    return g_ready;
}

void shutdown() {
    if (!g_ready) return;
    switch (g_backend) {
    case RenderBackend::OpenGL:
#if MYENGINE_HAS_OPENGL
        ImGui_ImplOpenGL3_Shutdown();
        ImGui_ImplSDL2_Shutdown();
#endif
        break;
    case RenderBackend::Metal:
#if MYENGINE_HAS_METAL
        ImGuiBackendMetal::shutdown();
#endif
        break;
    case RenderBackend::Vulkan:
#if MYENGINE_HAS_VULKAN
        shutdownVulkan();
#endif
        break;
    }
    g_device->setTextureReleasedCallback({});
    g_device = nullptr;
    g_ready = false;
}

void newFrame() {
    if (!g_ready) return;
    switch (g_backend) {
    case RenderBackend::OpenGL:
#if MYENGINE_HAS_OPENGL
        ImGui_ImplOpenGL3_NewFrame();      // ilk karede cihaz nesnelerini kurar
        g_device->nativeStateChanged();
#endif
        break;
    case RenderBackend::Metal:
#if MYENGINE_HAS_METAL
        ImGuiBackendMetal::newFrame();
#endif
        break;
    case RenderBackend::Vulkan:
#if MYENGINE_HAS_VULKAN
        newFrameVulkan();
#endif
        break;
    }
}

void render(ImDrawData* drawData) {
    if (!g_ready || !drawData) return;
    switch (g_backend) {
    case RenderBackend::OpenGL: {
#if MYENGINE_HAS_OPENGL
        NativePass pass;
        if (!g_device->beginNativePass(pass)) return;
        ImGui_ImplOpenGL3_RenderDrawData(drawData);
        g_device->nativeStateChanged();
#endif
        break;
    }
    case RenderBackend::Metal:
#if MYENGINE_HAS_METAL
        ImGuiBackendMetal::render(*g_device, drawData);
#endif
        break;
    case RenderBackend::Vulkan: {
#if MYENGINE_HAS_VULKAN
        // ImGui 1.92 font atlases are created/updated during NewFrame and
        // layout. GetTexID() asserts until those requests have been uploaded.
        // The backend normally does this in RenderDrawData(), but our native
        // texture dependency scan must resolve them before inspecting commands.
        if (drawData->Textures)
            for (ImTextureData* texture : *drawData->Textures)
                if (texture->Status != ImTextureStatus_OK) ImGui_ImplVulkan_UpdateTexture(texture);
        NativePass pass;
        std::vector<NativeTextureRead> reads;
        // Include only descriptors actually referenced by this draw data, also
        // retaining a deleted/replaced version already embedded in a command.
        std::vector<ImTextureID> ids;
        for(const auto* list:drawData->CmdLists) for(const auto& command:list->CmdBuffer) ids.push_back(command.GetTexID());
        std::sort(ids.begin(),ids.end());ids.erase(std::unique(ids.begin(),ids.end()),ids.end());
        auto used=[&](const VulkanSet& entry) {return std::binary_search(ids.begin(),ids.end(),reinterpret_cast<ImTextureID>(entry.set));};
        for(const auto& pair:g_sets) if(used(pair.second)) reads.push_back({pair.second.texture,NativeSampleStage::Fragment,pair.second.nativeView});
        for(const auto& entry:g_retiredSets) if(used(entry)) reads.push_back({entry.texture,NativeSampleStage::Fragment,entry.nativeView});
        if(!g_device->beginNativePass(pass,reads.data(),reads.size())) return;
        ImGui_ImplVulkan_RenderDrawData(drawData, static_cast<VkCommandBuffer>(pass.commandBuffer));
        g_device->nativeStateChanged();
#endif
        break;
    }
    }
}

std::uint64_t textureId(TextureHandle texture) {
    if (!g_ready || texture == kInvalidTexture) return 0;
#if MYENGINE_HAS_VULKAN
    if (g_backend == RenderBackend::Vulkan) return textureIdVulkan(texture);
#endif
    NativeTexture native;
    return g_device->nativeTexture(texture, native) ? native.handle : 0;
}

} // namespace ImGuiBackend
