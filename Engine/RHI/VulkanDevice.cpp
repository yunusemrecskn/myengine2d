#include "RHI/VulkanDevice.h"
#include "Core/Log.h"
#include "RHI/shaders/batch_vert.spv.h"
#include "RHI/shaders/batch_frag.spv.h"
#include "RHI/shaders/post_vert.spv.h"
#include "RHI/shaders/post_frag.spv.h"
#include "RHI/shaders/mesh_vert.spv.h"

#include <SDL2/SDL.h>
#include <SDL2/SDL_vulkan.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>

namespace {

// Push constant düzeni — batch.vert içindeki PushConstants ile birebir aynı.
struct PushConstants {
    glm::mat4 viewProjection;
    float     flipY;
};

// Instance arenasının parça boyutu: 4 tam batch. Bir kare bunu aşarsa yeni
// parça eklenir; parçalar kalıcıdır, kare başında yalnız imleç sıfırlanır.
constexpr VkDeviceSize kInstanceChunkBytes =
    static_cast<VkDeviceSize>(4 * RHI::kMaxInstanceBytesPerBatch);

// Tek bir descriptor havuzunun set kapasitesi. Kare bunu aşarsa o kareye yeni
// havuz eklenir — eskiden 512. set'ten sonraki çizimler sessizce atılıyordu.
constexpr uint32_t kDescriptorSetsPerPool = 512;

const char* vkResultName(VkResult r) {
    switch (r) {
    case VK_SUCCESS: return "VK_SUCCESS";
    case VK_NOT_READY: return "VK_NOT_READY";
    case VK_TIMEOUT: return "VK_TIMEOUT";
    case VK_SUBOPTIMAL_KHR: return "VK_SUBOPTIMAL_KHR";
    case VK_ERROR_OUT_OF_DATE_KHR: return "VK_ERROR_OUT_OF_DATE_KHR";
    case VK_ERROR_OUT_OF_HOST_MEMORY: return "VK_ERROR_OUT_OF_HOST_MEMORY";
    case VK_ERROR_OUT_OF_DEVICE_MEMORY: return "VK_ERROR_OUT_OF_DEVICE_MEMORY";
    case VK_ERROR_INITIALIZATION_FAILED: return "VK_ERROR_INITIALIZATION_FAILED";
    case VK_ERROR_DEVICE_LOST: return "VK_ERROR_DEVICE_LOST";
    case VK_ERROR_EXTENSION_NOT_PRESENT: return "VK_ERROR_EXTENSION_NOT_PRESENT";
    case VK_ERROR_FEATURE_NOT_PRESENT: return "VK_ERROR_FEATURE_NOT_PRESENT";
    case VK_ERROR_INCOMPATIBLE_DRIVER: return "VK_ERROR_INCOMPATIBLE_DRIVER";
    case VK_ERROR_SURFACE_LOST_KHR: return "VK_ERROR_SURFACE_LOST_KHR";
    default: return "VK_ERROR(?)";
    }
}

bool vkOk(VkResult r, const char* what) {
    if (r == VK_SUCCESS) return true;
    LOG_ERROR("Vulkan: " << what << " -> " << vkResultName(r));
    return false;
}

// BlendMode → Vulkan karışım durumu (kaynak ön-çarpılmış). GL ve Metal
// backend'lerindeki tablolarla birebir aynıdır.
VkPipelineColorBlendAttachmentState blendStateFor(BlendMode mode) {
    VkPipelineColorBlendAttachmentState b{};
    b.blendEnable  = VK_TRUE;
    b.colorBlendOp = VK_BLEND_OP_ADD;
    b.alphaBlendOp = VK_BLEND_OP_ADD;
    b.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                       VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    switch (mode) {
    case BlendMode::Add:
        b.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
        b.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
        b.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        b.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        break;
    case BlendMode::Subtract:
        b.colorBlendOp        = VK_BLEND_OP_REVERSE_SUBTRACT;
        b.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
        b.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
        b.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        b.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        break;
    case BlendMode::Multiply:
        b.srcColorBlendFactor = VK_BLEND_FACTOR_DST_COLOR;
        b.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        b.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        b.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        break;
    case BlendMode::Mix:
    default:
        b.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
        b.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        b.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        b.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        break;
    }
    return b;
}

VkSamplerAddressMode addressFor(TextureWrap wrap) {
    switch (wrap) {
    case TextureWrap::Repeat: return VK_SAMPLER_ADDRESS_MODE_REPEAT;
    case TextureWrap::Mirror: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    default:                  return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    }
}

bool hasExtension(const std::vector<VkExtensionProperties>& list, const char* name) {
    for (const VkExtensionProperties& e : list)
        if (std::strcmp(e.extensionName, name) == 0) return true;
    return false;
}

}  // namespace

VulkanDevice::~VulkanDevice() { shutdown(); }

// ═══════════════════════════════════════════════════════════════════════════
//  Instance / surface / cihaz seçimi
// ═══════════════════════════════════════════════════════════════════════════
bool VulkanDevice::createInstance() {
    // MoltenVK Homebrew'da ICD'yi share/ yerine etc/ altına kurar; loader onu
    // bulamazsa hiç GPU göremez. Kullanıcı bir değer vermediyse bilinen yolu
    // biz gösteriyoruz (vkCreateInstance ortamı çağrı anında okur).
#if defined(__APPLE__)
    if (!std::getenv("VK_ICD_FILENAMES") && !std::getenv("VK_DRIVER_FILES")) {
        const char* candidates[] = {
            "/opt/homebrew/etc/vulkan/icd.d/MoltenVK_icd.json",
            "/usr/local/etc/vulkan/icd.d/MoltenVK_icd.json",
        };
        for (const char* path : candidates) {
            if (SDL_GetBasePath() == nullptr) {}  // (SDL init'i garanti)
            FILE* f = std::fopen(path, "rb");
            if (f) {
                std::fclose(f);
                setenv("VK_ICD_FILENAMES", path, 0);
                LOG_INFO("Vulkan: MoltenVK ICD kullanılıyor — " << path);
                break;
            }
        }
    }
#endif

    uint32_t sdlExtCount = 0;
    if (!SDL_Vulkan_GetInstanceExtensions(m_window, &sdlExtCount, nullptr)) {
        LOG_ERROR("SDL_Vulkan_GetInstanceExtensions: " << SDL_GetError());
        return false;
    }
    std::vector<const char*> extensions(sdlExtCount);
    if (!SDL_Vulkan_GetInstanceExtensions(m_window, &sdlExtCount, extensions.data())) {
        LOG_ERROR("SDL_Vulkan_GetInstanceExtensions: " << SDL_GetError());
        return false;
    }

    uint32_t availCount = 0;
    vkEnumerateInstanceExtensionProperties(nullptr, &availCount, nullptr);
    std::vector<VkExtensionProperties> available(availCount);
    vkEnumerateInstanceExtensionProperties(nullptr, &availCount, available.data());

    VkInstanceCreateFlags flags = 0;
    // MoltenVK tam uyumlu bir Vulkan uygulaması değildir; portability
    // enumeration olmadan fiziksel cihaz listesinde görünmez.
    if (hasExtension(available, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME)) {
        extensions.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
        flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
    }

    std::vector<const char*> layers;
    m_validation = std::getenv("MYENGINE_VK_VALIDATION") != nullptr;
    if (m_validation) {
        uint32_t layerCount = 0;
        vkEnumerateInstanceLayerProperties(&layerCount, nullptr);
        std::vector<VkLayerProperties> props(layerCount);
        vkEnumerateInstanceLayerProperties(&layerCount, props.data());
        bool found = false;
        for (const VkLayerProperties& l : props)
            if (std::strcmp(l.layerName, "VK_LAYER_KHRONOS_validation") == 0) found = true;
        if (found) {
            layers.push_back("VK_LAYER_KHRONOS_validation");
            LOG_INFO("Vulkan: doğrulama katmanı etkin.");
        } else {
            LOG_WARN("Vulkan: doğrulama katmanı bulunamadı.");
            m_validation = false;
        }
    }

    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "MyEngine2D";
    app.applicationVersion = VK_MAKE_VERSION(3, 7, 0);
    app.pEngineName = "MyEngine2D";
    app.engineVersion = VK_MAKE_VERSION(3, 7, 0);
    // Dynamic rendering 1.3 cekirdegindedir; motor bu tabani sart kosar.
    app.apiVersion = VK_API_VERSION_1_3;

    VkInstanceCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ci.flags = flags;
    ci.pApplicationInfo = &app;
    ci.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
    ci.ppEnabledExtensionNames = extensions.data();
    ci.enabledLayerCount = static_cast<uint32_t>(layers.size());
    ci.ppEnabledLayerNames = layers.empty() ? nullptr : layers.data();

    return vkOk(vkCreateInstance(&ci, nullptr, &m_instance), "vkCreateInstance");
}

bool VulkanDevice::createSurface() {
    if (!SDL_Vulkan_CreateSurface(m_window, m_instance, &m_surface)) {
        LOG_ERROR("SDL_Vulkan_CreateSurface: " << SDL_GetError());
        return false;
    }
    return true;
}

bool VulkanDevice::pickPhysicalDevice() {
    uint32_t count = 0;
    vkEnumeratePhysicalDevices(m_instance, &count, nullptr);
    if (count == 0) {
        LOG_ERROR("Vulkan: uygun GPU bulunamadı.");
        return false;
    }
    std::vector<VkPhysicalDevice> devices(count);
    vkEnumeratePhysicalDevices(m_instance, &count, devices.data());

    int bestScore = -1;
    for (VkPhysicalDevice dev : devices) {
        // Grafik + sunum yapabilen bir kuyruk ailesi şart.
        uint32_t qCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(dev, &qCount, nullptr);
        std::vector<VkQueueFamilyProperties> families(qCount);
        vkGetPhysicalDeviceQueueFamilyProperties(dev, &qCount, families.data());

        uint32_t chosen = UINT32_MAX;
        for (uint32_t i = 0; i < qCount; ++i) {
            if (!(families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)) continue;
            VkBool32 present = VK_FALSE;
            vkGetPhysicalDeviceSurfaceSupportKHR(dev, i, m_surface, &present);
            if (present) { chosen = i; break; }
        }
        if (chosen == UINT32_MAX) continue;

        // Dynamic rendering desteği zorunlu.
        VkPhysicalDeviceDynamicRenderingFeatures dyn{};
        dyn.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES;
        VkPhysicalDeviceFeatures2 feats{};
        feats.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        feats.pNext = &dyn;
        vkGetPhysicalDeviceFeatures2(dev, &feats);
        if (!dyn.dynamicRendering) continue;

        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(dev, &props);
        int score = 0;
        if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU)   score = 300;
        else if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) score = 200;
        else score = 100;

        if (score > bestScore) {
            bestScore = score;
            m_physicalDevice = dev;
            m_uboAlignment = std::max<VkDeviceSize>(props.limits.minUniformBufferOffsetAlignment, 16);
            m_queueFamily = chosen;
            m_deviceName = props.deviceName;
        }
    }

    if (m_physicalDevice == VK_NULL_HANDLE) {
        LOG_ERROR("Vulkan: dynamic rendering destekleyen GPU yok "
                  "(Vulkan 1.3 gerekir).");
        return false;
    }
    return true;
}

bool VulkanDevice::createLogicalDevice() {
    uint32_t extCount = 0;
    vkEnumerateDeviceExtensionProperties(m_physicalDevice, nullptr, &extCount, nullptr);
    std::vector<VkExtensionProperties> available(extCount);
    vkEnumerateDeviceExtensionProperties(m_physicalDevice, nullptr, &extCount,
                                         available.data());

    std::vector<const char*> extensions{VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    // MoltenVK'da zorunludur: desteklenmeyen özellikleri bildiren alt küme.
    if (hasExtension(available, "VK_KHR_portability_subset"))
        extensions.push_back("VK_KHR_portability_subset");

    const float priority = 1.f;
    VkDeviceQueueCreateInfo qci{};
    qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qci.queueFamilyIndex = m_queueFamily;
    qci.queueCount = 1;
    qci.pQueuePriorities = &priority;

    VkPhysicalDeviceDynamicRenderingFeatures dyn{};
    dyn.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES;
    dyn.dynamicRendering = VK_TRUE;

    VkPhysicalDeviceFeatures2 feats{};
    feats.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    feats.pNext = &dyn;

    VkDeviceCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    ci.pNext = &feats;
    ci.queueCreateInfoCount = 1;
    ci.pQueueCreateInfos = &qci;
    ci.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
    ci.ppEnabledExtensionNames = extensions.data();

    if (!vkOk(vkCreateDevice(m_physicalDevice, &ci, nullptr, &m_device),
              "vkCreateDevice"))
        return false;

    vkGetDeviceQueue(m_device, m_queueFamily, 0, &m_queue);

    // GPU zaman damgaları (profiler): kuyruk ailesi destekliyorsa.
    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(m_physicalDevice, &props);
    uint32_t familyCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(m_physicalDevice, &familyCount, nullptr);
    std::vector<VkQueueFamilyProperties> families(familyCount);
    vkGetPhysicalDeviceQueueFamilyProperties(m_physicalDevice, &familyCount, families.data());
    const uint32_t validBits = m_queueFamily < familyCount ? families[m_queueFamily].timestampValidBits : 0;
    if (validBits > 0 && props.limits.timestampPeriod > 0.f) {
        VkQueryPoolCreateInfo qi{};
        qi.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
        qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
        qi.queryCount = 2 * kFramesInFlight;
        if (vkCreateQueryPool(m_device, &qi, nullptr, &m_timestampPool) == VK_SUCCESS) {
            m_timestampPeriod = props.limits.timestampPeriod;
            m_timestampMask = validBits >= 64 ? ~0ull : ((1ull << validBits) - 1ull);
            m_timestampWritten.assign(kFramesInFlight, false);
        } else {
            m_timestampPool = VK_NULL_HANDLE;
        }
    }
    return true;
}

// ═══════════════════════════════════════════════════════════════════════════
//  Swapchain
// ═══════════════════════════════════════════════════════════════════════════
bool VulkanDevice::createSwapchain(bool vsync) {
    VkSurfaceCapabilitiesKHR caps{};
    if (!vkOk(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(m_physicalDevice, m_surface, &caps),
              "vkGetPhysicalDeviceSurfaceCapabilitiesKHR"))
        return false;

    // Pencere sıfır boyutlu (simge durumunda) — swapchain kurulamaz.
    if (caps.currentExtent.width == 0 || caps.currentExtent.height == 0)
        return false;

    uint32_t formatCount = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(m_physicalDevice, m_surface, &formatCount, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(formatCount);
    vkGetPhysicalDeviceSurfaceFormatsKHR(m_physicalDevice, m_surface, &formatCount,
                                         formats.data());
    if (formats.empty()) return false;

    VkSurfaceFormatKHR chosen = formats[0];
    for (const VkSurfaceFormatKHR& f : formats) {
        // sRGB DEĞİL, UNORM istiyoruz: motorun renkleri (ve GL/Metal yolları)
        // doğrusal-olmayan dönüşüm uygulamaz; sRGB seçmek görüntüyü açardı.
        if ((f.format == VK_FORMAT_B8G8R8A8_UNORM ||
             f.format == VK_FORMAT_R8G8B8A8_UNORM) &&
            f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            chosen = f;
            break;
        }
    }

    uint32_t presentModeCount = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(m_physicalDevice, m_surface,
                                              &presentModeCount, nullptr);
    std::vector<VkPresentModeKHR> presentModes(presentModeCount);
    vkGetPhysicalDeviceSurfacePresentModesKHR(m_physicalDevice, m_surface,
                                              &presentModeCount, presentModes.data());
    // FIFO her zaman desteklenir (vsync açık). Vsync kapalıyken MAILBOX,
    // yoksa IMMEDIATE tercih edilir.
    VkPresentModeKHR presentMode = VK_PRESENT_MODE_FIFO_KHR;
    if (!vsync) {
        for (VkPresentModeKHR m : presentModes)
            if (m == VK_PRESENT_MODE_MAILBOX_KHR) { presentMode = m; break; }
        if (presentMode == VK_PRESENT_MODE_FIFO_KHR)
            for (VkPresentModeKHR m : presentModes)
                if (m == VK_PRESENT_MODE_IMMEDIATE_KHR) { presentMode = m; break; }
    }

    VkExtent2D extent = caps.currentExtent;
    if (extent.width == UINT32_MAX) {
        int w = 0, h = 0;
        SDL_Vulkan_GetDrawableSize(m_window, &w, &h);
        extent.width  = std::clamp(static_cast<uint32_t>(w),
                                   caps.minImageExtent.width, caps.maxImageExtent.width);
        extent.height = std::clamp(static_cast<uint32_t>(h),
                                   caps.minImageExtent.height, caps.maxImageExtent.height);
    }

    uint32_t imageCount = caps.minImageCount + 1;
    if (caps.maxImageCount > 0 && imageCount > caps.maxImageCount)
        imageCount = caps.maxImageCount;

    VkSwapchainCreateInfoKHR ci{};
    ci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    ci.surface = m_surface;
    ci.minImageCount = imageCount;
    ci.imageFormat = chosen.format;
    ci.imageColorSpace = chosen.colorSpace;
    ci.imageExtent = extent;
    ci.imageArrayLayers = 1;
    // TRANSFER_SRC: ekran görüntüsü / readRenderTarget için.
    ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.preTransform = caps.currentTransform;
    ci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    ci.presentMode = presentMode;
    ci.clipped = VK_TRUE;
    ci.oldSwapchain = VK_NULL_HANDLE;

    if (!vkOk(vkCreateSwapchainKHR(m_device, &ci, nullptr, &m_swapchain),
              "vkCreateSwapchainKHR"))
        return false;

    m_swapchainFormat = chosen.format;
    m_swapchainExtent = extent;

    uint32_t actual = 0;
    vkGetSwapchainImagesKHR(m_device, m_swapchain, &actual, nullptr);
    m_swapchainImages.resize(actual);
    vkGetSwapchainImagesKHR(m_device, m_swapchain, &actual, m_swapchainImages.data());

    m_swapchainViews.resize(actual);
    for (uint32_t i = 0; i < actual; ++i) {
        VkImageViewCreateInfo vci{};
        vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        vci.image = m_swapchainImages[i];
        vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vci.format = m_swapchainFormat;
        vci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        vci.subresourceRange.levelCount = 1;
        vci.subresourceRange.layerCount = 1;
        if (!vkOk(vkCreateImageView(m_device, &vci, nullptr, &m_swapchainViews[i]),
                  "vkCreateImageView(swapchain)"))
            return false;
    }

    // Sunum semaforu GÖRÜNTÜ başına olmalı: aynı semaforu iki kare için tekrar
    // kullanmak, sunumu henüz bitmemiş bir görüntüde yeniden sinyal beklemeye
    // yol açar (doğrulama katmanı bunu hata olarak bildirir).
    m_renderFinished.resize(actual);
    for (uint32_t i = 0; i < actual; ++i) {
        VkSemaphoreCreateInfo sci{};
        sci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        if (!vkOk(vkCreateSemaphore(m_device, &sci, nullptr, &m_renderFinished[i]),
                  "vkCreateSemaphore(renderFinished)"))
            return false;
    }

    m_swapchainDirty = false;
    return true;
}

void VulkanDevice::destroySwapchain() {
    for (VkSemaphore s : m_renderFinished)
        if (s) vkDestroySemaphore(m_device, s, nullptr);
    m_renderFinished.clear();

    for (VkImageView v : m_swapchainViews)
        if (v) vkDestroyImageView(m_device, v, nullptr);
    m_swapchainViews.clear();
    m_swapchainImages.clear();

    if (m_swapchain) {
        vkDestroySwapchainKHR(m_device, m_swapchain, nullptr);
        m_swapchain = VK_NULL_HANDLE;
    }
}

bool VulkanDevice::recreateSwapchain() {
    if (m_device) vkDeviceWaitIdle(m_device);
    destroySwapchain();
    return createSwapchain(m_vsync);
}

// ═══════════════════════════════════════════════════════════════════════════
//  Komut / senkronizasyon kaynakları
// ═══════════════════════════════════════════════════════════════════════════
bool VulkanDevice::createCommandResources() {
    VkCommandPoolCreateInfo pci{};
    pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pci.queueFamilyIndex = m_queueFamily;
    if (!vkOk(vkCreateCommandPool(m_device, &pci, nullptr, &m_commandPool),
              "vkCreateCommandPool"))
        return false;

    m_commandBuffers.resize(kFramesInFlight);
    VkCommandBufferAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ai.commandPool = m_commandPool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = kFramesInFlight;
    if (!vkOk(vkAllocateCommandBuffers(m_device, &ai, m_commandBuffers.data()),
              "vkAllocateCommandBuffers"))
        return false;

    m_imageAvailable.resize(kFramesInFlight);
    m_inFlight.resize(kFramesInFlight);
    m_frames.clear();
    m_frames.resize(kFramesInFlight);

    for (uint32_t i = 0; i < kFramesInFlight; ++i) {
        VkSemaphoreCreateInfo sci{};
        sci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        if (!vkOk(vkCreateSemaphore(m_device, &sci, nullptr, &m_imageAvailable[i]),
                  "vkCreateSemaphore(imageAvailable)"))
            return false;

        VkFenceCreateInfo fci{};
        fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        // İlk karede beklemeyi bloke etmemek için sinyalli başlar.
        fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        if (!vkOk(vkCreateFence(m_device, &fci, nullptr, &m_inFlight[i]),
                  "vkCreateFence"))
            return false;

        // Her kare bir havuzla başlar; gerektikçe allocateBatchSet büyütür.
        VkDescriptorPool pool = createBatchDescriptorPool();
        if (!pool) return false;
        m_frames[i].descriptorPools.push_back(pool);
    }
    return true;
}

VkDescriptorPool VulkanDevice::createBatchDescriptorPool() const {
    VkDescriptorPoolSize sizes[2]{};
    sizes[0].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    sizes[0].descriptorCount = kDescriptorSetsPerPool *
                               static_cast<uint32_t>(RHI::kMaxBatchTextures);
    sizes[1].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;   // aydınlatma blokları
    sizes[1].descriptorCount = 64;
    VkDescriptorPoolCreateInfo dpi{};
    dpi.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    dpi.maxSets = kDescriptorSetsPerPool;
    dpi.poolSizeCount = 2;
    dpi.pPoolSizes = sizes;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    if (!vkOk(vkCreateDescriptorPool(m_device, &dpi, nullptr, &pool),
              "vkCreateDescriptorPool"))
        return VK_NULL_HANDLE;
    return pool;
}

// ═══════════════════════════════════════════════════════════════════════════
//  Pipeline kaynakları
// ═══════════════════════════════════════════════════════════════════════════
bool VulkanDevice::createPipelineResources() {
    // Fragment shader'ındaki u_Textures[16] dizisi.
    VkDescriptorSetLayoutBinding binding{};
    binding.binding = 0;
    binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    binding.descriptorCount = static_cast<uint32_t>(RHI::kMaxBatchTextures);
    // Köşe aşaması da görür: kullanıcı shader'ının vertex()'i dokuya bakabilir.
    binding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo dli{};
    dli.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    dli.bindingCount = 1;
    dli.pBindings = &binding;
    if (!vkOk(vkCreateDescriptorSetLayout(m_device, &dli, nullptr, &m_setLayout),
              "vkCreateDescriptorSetLayout"))
        return false;

    // Set 1: fragment shader'ın aydınlatma bloğu (dinamik ofsetli uniform).
    VkDescriptorSetLayoutBinding lightingBinding{};
    lightingBinding.binding = 0;
    lightingBinding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    lightingBinding.descriptorCount = 1;
    // vertex() de TIME ve parametreleri bu bloktan okur.
    lightingBinding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo ldli{};
    ldli.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    ldli.bindingCount = 1;
    ldli.pBindings = &lightingBinding;
    if (!vkOk(vkCreateDescriptorSetLayout(m_device, &ldli, nullptr, &m_lightingSetLayout),
              "vkCreateDescriptorSetLayout(lighting)"))
        return false;

    VkPushConstantRange pcr{};
    pcr.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    pcr.offset = 0;
    pcr.size = sizeof(PushConstants);

    const VkDescriptorSetLayout batchLayouts[2] = { m_setLayout, m_lightingSetLayout };
    VkPipelineLayoutCreateInfo pli{};
    pli.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pli.setLayoutCount = 2;
    pli.pSetLayouts = batchLayouts;
    pli.pushConstantRangeCount = 1;
    pli.pPushConstantRanges = &pcr;
    if (!vkOk(vkCreatePipelineLayout(m_device, &pli, nullptr, &m_pipelineLayout),
              "vkCreatePipelineLayout"))
        return false;

    auto makeModule = [this](const uint32_t* code, size_t bytes,
                             VkShaderModule& out) {
        VkShaderModuleCreateInfo ci{};
        ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        ci.codeSize = bytes;
        ci.pCode = code;
        return vkOk(vkCreateShaderModule(m_device, &ci, nullptr, &out),
                    "vkCreateShaderModule");
    };
    if (!makeModule(kBatchVertSPIRV, sizeof(kBatchVertSPIRV), m_vertModule)) return false;
    if (!makeModule(kBatchFragSPIRV, sizeof(kBatchFragSPIRV), m_fragModule)) return false;
    if (!makeModule(kMeshVertSPIRV, sizeof(kMeshVertSPIRV), m_meshVertModule)) return false;

    // Tek quad'ın 6 indeksi (0,1,2, 2,3,0) — instanced çizimde bütün
    // batch'ler paylaşır; köşeyi shader index değerinden seçer.
    const VkDeviceSize indexBytes = sizeof(RHI::kQuadIndices);
    if (!createBuffer(indexBytes, VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                      m_indexBuffer))
        return false;
    std::memcpy(m_indexBuffer.mapped, RHI::kQuadIndices, indexBytes);

    // ── Tam ekran geçişi: binding 0 ve 1 = iki doku ──────────────────────
    VkDescriptorSetLayoutBinding postBindings[2]{};
    for (uint32_t i = 0; i < 2; ++i) {
        postBindings[i].binding = i;
        postBindings[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        postBindings[i].descriptorCount = 1;
        postBindings[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    VkDescriptorSetLayoutCreateInfo pdli{};
    pdli.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    pdli.bindingCount = 2;
    pdli.pBindings = postBindings;
    if (!vkOk(vkCreateDescriptorSetLayout(m_device, &pdli, nullptr, &m_postSetLayout),
              "vkCreateDescriptorSetLayout(post)"))
        return false;
    VkPushConstantRange ppcr{};
    ppcr.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    ppcr.size = sizeof(PostUniforms);
    VkPipelineLayoutCreateInfo ppli{};
    ppli.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    ppli.setLayoutCount = 1;
    ppli.pSetLayouts = &m_postSetLayout;
    ppli.pushConstantRangeCount = 1;
    ppli.pPushConstantRanges = &ppcr;
    if (!vkOk(vkCreatePipelineLayout(m_device, &ppli, nullptr, &m_postPipelineLayout),
              "vkCreatePipelineLayout(post)"))
        return false;
    if (!makeModule(kPostVertSPIRV, sizeof(kPostVertSPIRV), m_postVertModule)) return false;
    if (!makeModule(kPostFragSPIRV, sizeof(kPostFragSPIRV), m_postFragModule)) return false;
    return true;
}

VkShaderModule VulkanDevice::fragmentModuleFor(ShaderHandle shader) const {
    if (shader == kDefaultShader || shader > m_shaderModules.size()) return VK_NULL_HANDLE;
    return m_shaderModules[shader - 1];
}

VkShaderModule VulkanDevice::vertexModuleFor(ShaderHandle shader, bool mesh) const {
    if (shader == kDefaultShader || shader > m_vertexModules.size()) return VK_NULL_HANDLE;
    return m_vertexModules[shader - 1][mesh ? 1 : 0];
}

VkPipeline VulkanDevice::pipelineFor(VkFormat format, BlendMode blendMode, ShaderHandle shader) {
    for (const PipelineEntry& entry : m_pipelines)
        if (entry.format == format && entry.blend == blendMode && entry.shader == shader)
            return entry.pipeline;
    const VkShaderModule fragment = fragmentModuleFor(shader);
    if (shader != kDefaultShader && !fragment) return pipelineFor(format, blendMode);
    VkPipeline pipeline =
        createBatchPipeline(format, blendMode, false, fragment ? fragment : m_fragModule,
                            vertexModuleFor(shader, false));
    if (pipeline) m_pipelines.push_back({ format, blendMode, shader, pipeline });
    return pipeline;
}

VkPipeline VulkanDevice::meshPipelineFor(VkFormat format, BlendMode blendMode,
                                         ShaderHandle shader) {
    for (const PipelineEntry& entry : m_meshPipelines)
        if (entry.format == format && entry.blend == blendMode && entry.shader == shader)
            return entry.pipeline;
    const VkShaderModule fragment = fragmentModuleFor(shader);
    if (shader != kDefaultShader && !fragment) return meshPipelineFor(format, blendMode);
    VkPipeline pipeline =
        createBatchPipeline(format, blendMode, true, fragment ? fragment : m_fragModule,
                            vertexModuleFor(shader, true));
    if (pipeline) m_meshPipelines.push_back({ format, blendMode, shader, pipeline });
    return pipeline;
}

// ═══════════════════════════════════════════════════════════════════════════
//  Kullanıcı shader'ları — SPIR-V fragment; köşe aşaması, set düzeni ve push
//  constant varsayılan batch pipeline'ıyla aynıdır.
// ═══════════════════════════════════════════════════════════════════════════
ShaderHandle VulkanDevice::createShader(const ShaderDesc& desc, std::string& error) {
    if (!desc.spirv || desc.spirvWords == 0) {
        error = "Vulkan için SPIR-V yok";
        return kDefaultShader;
    }
    VkShaderModuleCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    ci.codeSize = desc.spirvWords * sizeof(std::uint32_t);
    ci.pCode = desc.spirv;
    VkShaderModule module = VK_NULL_HANDLE;
    if (vkCreateShaderModule(m_device, &ci, nullptr, &module) != VK_SUCCESS) {
        error = "vkCreateShaderModule başarısız";
        return kDefaultShader;
    }
    std::array<VkShaderModule, 2> vertex{ VK_NULL_HANDLE, VK_NULL_HANDLE };
    if (desc.hasVertex()) {
        for (int mesh = 0; mesh < 2; ++mesh) {
            VkShaderModuleCreateInfo vci{};
            vci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
            vci.codeSize = desc.spirvVertexWords[mesh] * sizeof(std::uint32_t);
            vci.pCode = desc.spirvVertex[mesh];
            if (!desc.spirvVertex[mesh] || desc.spirvVertexWords[mesh] == 0 ||
                vkCreateShaderModule(m_device, &vci, nullptr, &vertex[mesh]) != VK_SUCCESS) {
                for (VkShaderModule v : vertex)
                    if (v) vkDestroyShaderModule(m_device, v, nullptr);
                vkDestroyShaderModule(m_device, module, nullptr);
                error = "vkCreateShaderModule (köşe aşaması) başarısız";
                return kDefaultShader;
            }
        }
    }
    ShaderHandle handle = kDefaultShader;
    m_vertexModules.resize(m_shaderModules.size(), { VK_NULL_HANDLE, VK_NULL_HANDLE });
    for (size_t i = 0; i < m_shaderModules.size(); ++i) {
        if (!m_shaderModules[i]) {
            m_shaderModules[i] = module;
            m_vertexModules[i] = vertex;
            handle = static_cast<ShaderHandle>(i + 1);
            break;
        }
    }
    if (handle == kDefaultShader) {
        m_shaderModules.push_back(module);
        m_vertexModules.push_back(vertex);
        handle = static_cast<ShaderHandle>(m_shaderModules.size());
    }
    // Sürücü (MoltenVK: SPIR-V → MSL) hatası çizim anında değil şimdi çıksın.
    if (!pipelineFor(m_swapchainFormat, BlendMode::Mix, handle) ||
        !meshPipelineFor(m_swapchainFormat, BlendMode::Mix, handle)) {
        destroyShader(handle);
        error = "Vulkan pipeline oluşturulamadı";
        return kDefaultShader;
    }
    return handle;
}

void VulkanDevice::destroyShader(ShaderHandle shader) {
    if (shader == kDefaultShader || shader > m_shaderModules.size() ||
        !m_shaderModules[shader - 1])
        return;
    // Pipeline'ları bu kare yuvası yeniden başlarken (GPU bitirince) sil.
    std::vector<VkPipeline>& deferred = m_frames[m_frame].deferredPipelines;
    auto drop = [&](std::vector<PipelineEntry>& list) {
        for (const PipelineEntry& e : list) {
            if (e.shader != shader) continue;
            if (m_frameActive) deferred.push_back(e.pipeline);
            else {
                vkDeviceWaitIdle(m_device);
                vkDestroyPipeline(m_device, e.pipeline, nullptr);
            }
        }
        list.erase(std::remove_if(list.begin(), list.end(),
                                  [&](const PipelineEntry& e) { return e.shader == shader; }),
                   list.end());
    };
    drop(m_pipelines);
    drop(m_meshPipelines);
    // Modül yalnız pipeline kurarken gerekir; mevcut pipeline'ları etkilemez.
    vkDestroyShaderModule(m_device, m_shaderModules[shader - 1], nullptr);
    m_shaderModules[shader - 1] = VK_NULL_HANDLE;
    if (shader <= m_vertexModules.size()) {
        for (VkShaderModule& v : m_vertexModules[shader - 1]) {
            if (v) vkDestroyShaderModule(m_device, v, nullptr);
            v = VK_NULL_HANDLE;
        }
    }
    resetBindingState();
}

// Batch (instanced quad) ya da mesh (üçgen listesi) pipeline'ı: fragment
// shader, set düzeni ve push constant ortak; köşe girdisi farklı.
VkPipeline VulkanDevice::createBatchPipeline(VkFormat format, BlendMode blendMode, bool mesh,
                                             VkShaderModule fragment, VkShaderModule vertex) {
    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vertex ? vertex : (mesh ? m_meshVertModule : m_vertModule);
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragment;
    stages[1].pName = "main";

    // Quad başına bir instance: veri instance hızında ilerler, köşeyi shader
    // gl_VertexIndex'ten üretir.
    VkVertexInputBindingDescription bindingDesc{};
    bindingDesc.binding = 0;
    bindingDesc.stride = sizeof(QuadInstance);
    bindingDesc.inputRate = VK_VERTEX_INPUT_RATE_INSTANCE;

    // Offset'ler RHITypes.h'daki static_assert'lerle kilitlenmiştir. Renkler
    // RGBA8 normalize okunur (GL ve Metal'deki normalize formatlarla aynı).
    const auto colorOffset = [](uint32_t corner) {
        return static_cast<uint32_t>(offsetof(QuadInstance, colors) +
                                     corner * sizeof(std::uint32_t));
    };
    VkVertexInputAttributeDescription attrs[8]{};
    attrs[0] = {0, 0, VK_FORMAT_R32G32B32_SFLOAT,    offsetof(QuadInstance, center)};
    attrs[1] = {1, 0, VK_FORMAT_R32_SFLOAT,          offsetof(QuadInstance, texIndex)};
    attrs[2] = {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(QuadInstance, axes)};
    attrs[3] = {3, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(QuadInstance, uvRect)};
    for (uint32_t c = 0; c < 4; ++c)
        attrs[4 + c] = {4 + c, 0, VK_FORMAT_R8G8B8A8_UNORM, colorOffset(c)};

    VkPipelineVertexInputStateCreateInfo vertexInput{};
    vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertexInput.vertexBindingDescriptionCount = 1;
    vertexInput.pVertexBindingDescriptions = &bindingDesc;
    vertexInput.vertexAttributeDescriptionCount = 8;
    vertexInput.pVertexAttributeDescriptions = attrs;

    // Mesh: köşe başına MeshVertex (RHITypes.h).
    VkVertexInputBindingDescription meshBinding{};
    meshBinding.binding = 0;
    meshBinding.stride = sizeof(MeshVertex);
    meshBinding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
    VkVertexInputAttributeDescription meshAttrs[4]{};
    meshAttrs[0] = {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(MeshVertex, position)};
    meshAttrs[1] = {1, 0, VK_FORMAT_R32_SFLOAT,       offsetof(MeshVertex, texCode)};
    meshAttrs[2] = {2, 0, VK_FORMAT_R32G32_SFLOAT,    offsetof(MeshVertex, uv)};
    meshAttrs[3] = {3, 0, VK_FORMAT_R8G8B8A8_UNORM,   offsetof(MeshVertex, color)};
    if (mesh) {
        vertexInput.pVertexBindingDescriptions = &meshBinding;
        vertexInput.vertexAttributeDescriptionCount = 4;
        vertexInput.pVertexAttributeDescriptions = meshAttrs;
    }

    VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
    inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo viewportState{};
    viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewportState.viewportCount = 1;
    viewportState.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo raster{};
    raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    // Yüz eleme KAPALI: shader Y'yi çevirdiğinde sarım yönü değişir; 2D'de
    // eleme zaten gereksizdir ve GL yolu da elemiyor.
    raster.cullMode = VK_CULL_MODE_NONE;
    raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    raster.lineWidth = 1.f;

    VkPipelineMultisampleStateCreateInfo multisample{};
    multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    const VkPipelineColorBlendAttachmentState blend = blendStateFor(blendMode);

    VkPipelineColorBlendStateCreateInfo blendState{};
    blendState.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    blendState.attachmentCount = 1;
    blendState.pAttachments = &blend;

    const VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT,
                                            VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{};
    dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamicStates;

    // Dynamic rendering: pipeline hangi renk formatına yazacağını burada bildirir.
    VkPipelineRenderingCreateInfo renderingInfo{};
    renderingInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    renderingInfo.colorAttachmentCount = 1;
    renderingInfo.pColorAttachmentFormats = &format;

    VkGraphicsPipelineCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    ci.pNext = &renderingInfo;
    ci.stageCount = 2;
    ci.pStages = stages;
    ci.pVertexInputState = &vertexInput;
    ci.pInputAssemblyState = &inputAssembly;
    ci.pViewportState = &viewportState;
    ci.pRasterizationState = &raster;
    ci.pMultisampleState = &multisample;
    ci.pColorBlendState = &blendState;
    ci.pDynamicState = &dynamic;
    ci.layout = m_pipelineLayout;
    ci.renderPass = VK_NULL_HANDLE;   // dynamic rendering

    VkPipeline pipeline = VK_NULL_HANDLE;
    if (!vkOk(vkCreateGraphicsPipelines(m_device, VK_NULL_HANDLE, 1, &ci, nullptr,
                                        &pipeline),
              "vkCreateGraphicsPipelines"))
        return VK_NULL_HANDLE;
    return pipeline;
}

VkPipeline VulkanDevice::postPipelineFor(VkFormat format, bool additive) {
    for (const PostPipelineEntry& entry : m_postPipelines)
        if (entry.format == format && entry.additive == additive) return entry.pipeline;

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = m_postVertModule;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = m_postFragModule;
    stages[1].pName = "main";

    VkPipelineVertexInputStateCreateInfo vertexInput{};   // köşe tamponu yok
    vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
    inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewportState{};
    viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewportState.viewportCount = 1;
    viewportState.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster{};
    raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = VK_CULL_MODE_NONE;
    raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    raster.lineWidth = 1.f;
    VkPipelineMultisampleStateCreateInfo multisample{};
    multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState blend{};
    blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                           VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    if (additive) {
        blend.blendEnable = VK_TRUE;
        blend.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
        blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
        blend.colorBlendOp = VK_BLEND_OP_ADD;
        blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blend.alphaBlendOp = VK_BLEND_OP_ADD;
    }
    VkPipelineColorBlendStateCreateInfo blendState{};
    blendState.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    blendState.attachmentCount = 1;
    blendState.pAttachments = &blend;
    const VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{};
    dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamicStates;
    VkPipelineRenderingCreateInfo renderingInfo{};
    renderingInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    renderingInfo.colorAttachmentCount = 1;
    renderingInfo.pColorAttachmentFormats = &format;

    VkGraphicsPipelineCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    ci.pNext = &renderingInfo;
    ci.stageCount = 2;
    ci.pStages = stages;
    ci.pVertexInputState = &vertexInput;
    ci.pInputAssemblyState = &inputAssembly;
    ci.pViewportState = &viewportState;
    ci.pRasterizationState = &raster;
    ci.pMultisampleState = &multisample;
    ci.pColorBlendState = &blendState;
    ci.pDynamicState = &dynamic;
    ci.layout = m_postPipelineLayout;

    VkPipeline pipeline = VK_NULL_HANDLE;
    if (!vkOk(vkCreateGraphicsPipelines(m_device, VK_NULL_HANDLE, 1, &ci, nullptr, &pipeline),
              "vkCreateGraphicsPipelines(post)"))
        return VK_NULL_HANDLE;
    m_postPipelines.push_back({ format, additive, pipeline });
    return pipeline;
}

VkSampler VulkanDevice::samplerFor(const Texture& tex, SamplerCode code) {
    const TextureFilter filter = resolveSamplerFilter(code, tex.filter);
    const TextureWrap   wrap   = samplerWrapOf(code);
    const size_t index = (static_cast<size_t>(filter) * 3 + static_cast<size_t>(wrap)) * 2 +
                         (tex.mips ? 1 : 0);
    if (index >= kSamplerSlots) return tex.sampler;
    if (m_samplers[index]) return m_samplers[index];

    VkSamplerCreateInfo sci{};
    sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sci.addressModeU = addressFor(wrap);
    sci.addressModeV = addressFor(wrap);
    sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    // Tek seviyeli dokuda mip seçimi etkisizdir; çok seviyelide zincir kullanılır.
    sci.maxLod = tex.mips ? VK_LOD_CLAMP_NONE : 0.f;
    sci.mipmapMode = tex.mips ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    switch (filter) {
    case TextureFilter::Nearest:
        sci.minFilter = sci.magFilter = VK_FILTER_NEAREST;
        sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        sci.maxLod = 0.f;
        break;
    case TextureFilter::Linear:
        sci.minFilter = sci.magFilter = VK_FILTER_LINEAR;
        break;
    case TextureFilter::LinearMipmap:
        sci.minFilter = VK_FILTER_LINEAR;
        sci.magFilter = VK_FILTER_NEAREST;
        break;
    }
    if (!vkOk(vkCreateSampler(m_device, &sci, nullptr, &m_samplers[index]), "vkCreateSampler"))
        return tex.sampler;
    return m_samplers[index];
}

// ═══════════════════════════════════════════════════════════════════════════
//  Bellek / buffer / komut yardımcıları
// ═══════════════════════════════════════════════════════════════════════════
uint32_t VulkanDevice::findMemoryType(uint32_t typeBits,
                                      VkMemoryPropertyFlags props) const {
    VkPhysicalDeviceMemoryProperties mem{};
    vkGetPhysicalDeviceMemoryProperties(m_physicalDevice, &mem);
    for (uint32_t i = 0; i < mem.memoryTypeCount; ++i) {
        if ((typeBits & (1u << i)) &&
            (mem.memoryTypes[i].propertyFlags & props) == props)
            return i;
    }
    return UINT32_MAX;
}

bool VulkanDevice::createBuffer(VkDeviceSize size, VkBufferUsageFlags usage,
                                VkMemoryPropertyFlags props, Buffer& out) const {
    VkBufferCreateInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bi.size = size;
    bi.usage = usage;
    bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (!vkOk(vkCreateBuffer(m_device, &bi, nullptr, &out.buffer), "vkCreateBuffer"))
        return false;

    VkMemoryRequirements req{};
    vkGetBufferMemoryRequirements(m_device, out.buffer, &req);

    const uint32_t type = findMemoryType(req.memoryTypeBits, props);
    if (type == UINT32_MAX) {
        LOG_ERROR("Vulkan: uygun bellek tipi bulunamadı.");
        return false;
    }

    VkMemoryAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = type;
    if (!vkOk(vkAllocateMemory(m_device, &ai, nullptr, &out.memory), "vkAllocateMemory"))
        return false;
    if (!vkOk(vkBindBufferMemory(m_device, out.buffer, out.memory, 0),
              "vkBindBufferMemory"))
        return false;

    out.size = size;
    if (props & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) {
        if (!vkOk(vkMapMemory(m_device, out.memory, 0, size, 0, &out.mapped),
                  "vkMapMemory"))
            return false;
    }
    return true;
}

void VulkanDevice::destroyBuffer(Buffer& buffer) const {
    if (buffer.mapped) { vkUnmapMemory(m_device, buffer.memory); buffer.mapped = nullptr; }
    if (buffer.buffer) { vkDestroyBuffer(m_device, buffer.buffer, nullptr); buffer.buffer = VK_NULL_HANDLE; }
    if (buffer.memory) { vkFreeMemory(m_device, buffer.memory, nullptr); buffer.memory = VK_NULL_HANDLE; }
    buffer.size = 0;
}

VkCommandBuffer VulkanDevice::beginOneShot() const {
    VkCommandBufferAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ai.commandPool = m_commandPool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    if (vkAllocateCommandBuffers(m_device, &ai, &cmd) != VK_SUCCESS) return VK_NULL_HANDLE;

    VkCommandBufferBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cmd, &bi);
    return cmd;
}

void VulkanDevice::endOneShot(VkCommandBuffer cmd) const {
    if (!cmd) return;
    vkEndCommandBuffer(cmd);
    VkSubmitInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    vkQueueSubmit(m_queue, 1, &si, VK_NULL_HANDLE);
    // Tek seferlik yüklemeler nadirdir; basitlik için kuyruğun boşalmasını bekle.
    vkQueueWaitIdle(m_queue);
    vkFreeCommandBuffers(m_device, m_commandPool, 1, &cmd);
}

void VulkanDevice::transitionImage(VkCommandBuffer cmd, VkImage image,
                                   VkImageLayout from, VkImageLayout to,
                                   uint32_t mipLevels) const {
    VkImageMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.oldLayout = from;
    barrier.newLayout = to;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    barrier.subresourceRange.levelCount = mipLevels;
    barrier.subresourceRange.layerCount = 1;

    // 2D motorun ihtiyaç duyduğu geçişler sınırlıdır; her biri için doğru
    // erişim maskesi ve pipeline aşaması seçiliyor.
    VkPipelineStageFlags srcStage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    VkPipelineStageFlags dstStage = VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;

    switch (from) {
    case VK_IMAGE_LAYOUT_UNDEFINED:
        barrier.srcAccessMask = 0;
        srcStage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
        break;
    case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        srcStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        break;
    case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        srcStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        break;
    case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
        barrier.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
        srcStage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        break;
    case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
        barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        srcStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        break;
    case VK_IMAGE_LAYOUT_PRESENT_SRC_KHR:
        barrier.srcAccessMask = 0;
        srcStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        break;
    default:
        barrier.srcAccessMask = 0;
        break;
    }

    switch (to) {
    case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        dstStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        break;
    case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        dstStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        break;
    case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
        barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        dstStage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        break;
    case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
        barrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
                                VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        dstStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        break;
    case VK_IMAGE_LAYOUT_PRESENT_SRC_KHR:
        barrier.dstAccessMask = 0;
        dstStage = VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
        break;
    default:
        barrier.dstAccessMask = 0;
        break;
    }

    vkCmdPipelineBarrier(cmd, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &barrier);
}

// ═══════════════════════════════════════════════════════════════════════════
//  init / shutdown
// ═══════════════════════════════════════════════════════════════════════════
bool VulkanDevice::init(SDL_Window* window, bool vsync) {
    m_window = window;
    m_vsync  = vsync;

    if (!createInstance())        return false;
    if (!createSurface())         return false;
    if (!pickPhysicalDevice())    return false;
    if (!createLogicalDevice())   return false;
    if (!createSwapchain(vsync))  return false;
    if (!createCommandResources())return false;
    if (!createPipelineResources())return false;

    m_clearValue.color = {{0.f, 0.f, 0.f, 1.f}};
    setViewport(0, 0, static_cast<int>(m_swapchainExtent.width),
                static_cast<int>(m_swapchainExtent.height));

    LOG_INFO("RHI: Vulkan — " << m_deviceName << " ("
             << m_swapchainExtent.width << "x" << m_swapchainExtent.height
             << ", " << m_swapchainImages.size() << " swapchain görüntüsü)");
    return true;
}

void VulkanDevice::shutdown() {
    if (!m_device) {
        if (m_surface)  { vkDestroySurfaceKHR(m_instance, m_surface, nullptr); m_surface = VK_NULL_HANDLE; }
        if (m_instance) { vkDestroyInstance(m_instance, nullptr); m_instance = VK_NULL_HANDLE; }
        m_window = nullptr;
        return;
    }

    vkDeviceWaitIdle(m_device);
    collectRetiredTextures(/*all=*/true);

    for (Texture& t : m_textures) {
        if (t.sampler) vkDestroySampler(m_device, t.sampler, nullptr);
        if (t.view)    vkDestroyImageView(m_device, t.view, nullptr);
        if (t.image)   vkDestroyImage(m_device, t.image, nullptr);
        if (t.memory)  vkFreeMemory(m_device, t.memory, nullptr);
    }
    m_textures.clear();
    m_textureGen.clear();
    m_targets.clear();

    for (FrameResources& frame : m_frames) {
        for (Buffer& b : frame.instanceChunks) destroyBuffer(b);
        for (Buffer& b : frame.deferredFree) destroyBuffer(b);
        for (VkPipeline p : frame.deferredPipelines) vkDestroyPipeline(m_device, p, nullptr);
        frame.deferredPipelines.clear();
        for (auto& chunk : frame.uboChunks) destroyBuffer(chunk.buffer);
        destroyBuffer(frame.staging);
    }
    for (RetainedBuffer& rb : m_retained) destroyBuffer(rb.buffer);
    m_retained.clear();
    destroyBuffer(m_indexBuffer);

    for (const PipelineEntry& entry : m_pipelines)
        vkDestroyPipeline(m_device, entry.pipeline, nullptr);
    m_pipelines.clear();
    for (const PostPipelineEntry& entry : m_postPipelines)
        vkDestroyPipeline(m_device, entry.pipeline, nullptr);
    m_postPipelines.clear();
    for (const PipelineEntry& entry : m_meshPipelines)
        vkDestroyPipeline(m_device, entry.pipeline, nullptr);
    m_meshPipelines.clear();
    for (VkShaderModule module : m_shaderModules)
        if (module) vkDestroyShaderModule(m_device, module, nullptr);
    m_shaderModules.clear();
    for (const auto& pair : m_vertexModules)
        for (VkShaderModule module : pair)
            if (module) vkDestroyShaderModule(m_device, module, nullptr);
    m_vertexModules.clear();
    if (m_meshVertModule) vkDestroyShaderModule(m_device, m_meshVertModule, nullptr);
    m_meshVertModule = VK_NULL_HANDLE;
    if (m_postVertModule)     vkDestroyShaderModule(m_device, m_postVertModule, nullptr);
    if (m_postFragModule)     vkDestroyShaderModule(m_device, m_postFragModule, nullptr);
    if (m_postPipelineLayout) vkDestroyPipelineLayout(m_device, m_postPipelineLayout, nullptr);
    if (m_postSetLayout)      vkDestroyDescriptorSetLayout(m_device, m_postSetLayout, nullptr);
    m_postVertModule = m_postFragModule = VK_NULL_HANDLE;
    m_postPipelineLayout = VK_NULL_HANDLE;
    m_postSetLayout = VK_NULL_HANDLE;
    for (VkSampler& smp : m_samplers)
        if (smp) { vkDestroySampler(m_device, smp, nullptr); smp = VK_NULL_HANDLE; }

    if (m_vertModule)     vkDestroyShaderModule(m_device, m_vertModule, nullptr);
    if (m_fragModule)     vkDestroyShaderModule(m_device, m_fragModule, nullptr);
    if (m_pipelineLayout) vkDestroyPipelineLayout(m_device, m_pipelineLayout, nullptr);
    if (m_setLayout)      vkDestroyDescriptorSetLayout(m_device, m_setLayout, nullptr);
    if (m_lightingSetLayout) vkDestroyDescriptorSetLayout(m_device, m_lightingSetLayout, nullptr);
    m_lightingSetLayout = VK_NULL_HANDLE;
    m_vertModule = m_fragModule = VK_NULL_HANDLE;
    m_pipelineLayout = VK_NULL_HANDLE;
    m_setLayout = VK_NULL_HANDLE;

    for (FrameResources& frame : m_frames)
        for (VkDescriptorPool p : frame.descriptorPools)
            if (p) vkDestroyDescriptorPool(m_device, p, nullptr);
    m_frames.clear();
    for (VkSemaphore s : m_imageAvailable)
        if (s) vkDestroySemaphore(m_device, s, nullptr);
    m_imageAvailable.clear();
    for (VkFence f : m_inFlight)
        if (f) vkDestroyFence(m_device, f, nullptr);
    m_inFlight.clear();

    destroySwapchain();

    if (m_commandPool) { vkDestroyCommandPool(m_device, m_commandPool, nullptr); m_commandPool = VK_NULL_HANDLE; }
    if (m_timestampPool) vkDestroyQueryPool(m_device, m_timestampPool, nullptr);
    m_timestampPool = VK_NULL_HANDLE;
    vkDestroyDevice(m_device, nullptr);
    m_device = VK_NULL_HANDLE;

    if (m_surface)  { vkDestroySurfaceKHR(m_instance, m_surface, nullptr); m_surface = VK_NULL_HANDLE; }
    if (m_instance) { vkDestroyInstance(m_instance, nullptr); m_instance = VK_NULL_HANDLE; }
    m_window = nullptr;
}

void VulkanDevice::onResize(int, int) {
    // Gerçek yeniden kurulum bir sonraki beginFrame'de yapılır: pencere
    // sürüklenirken her olayda swapchain kurmak hem yavaş hem gereksizdir.
    m_swapchainDirty = true;
}

// ═══════════════════════════════════════════════════════════════════════════
//  Kare yaşam döngüsü
// ═══════════════════════════════════════════════════════════════════════════
bool VulkanDevice::beginFrame() {
    if (m_frameActive) return true;
    if (m_swapchainDirty && !recreateSwapchain()) return false;

    vkWaitForFences(m_device, 1, &m_inFlight[m_frame], VK_TRUE, UINT64_MAX);

    // Swapchain görüntüsü normalde ilk ekran çiziminde alınır (acquireImage):
    // MoltenVK'da alma, pencere sunucusu bir yüzey bırakana kadar bekletir;
    // geç almak o ana kadarki CPU işini bu bekleyişle örtüştürür. Önceki
    // karede alınamadıysa burada denenir; yine olmazsa kare atlanır.
    m_imageAcquired = false;
    m_acquireFailed = false;
    if (m_lastFrameNoImage) {
        const VkResult acquired = vkAcquireNextImageKHR(m_device, m_swapchain, UINT64_MAX,
                                                        m_imageAvailable[m_frame],
                                                        VK_NULL_HANDLE, &m_imageIndex);
        if (acquired == VK_ERROR_OUT_OF_DATE_KHR) {
            recreateSwapchain();
            return false;
        }
        if (acquired != VK_SUCCESS && acquired != VK_SUBOPTIMAL_KHR) {
            LOG_ERROR("vkAcquireNextImageKHR -> " << vkResultName(acquired));
            return false;
        }
        m_imageAcquired = true;
    }

    // Fence'i ancak kareyi gerçekten göndereceğimizden emin olunca sıfırla;
    // erken sıfırlamak, atlanan bir karede kilitlenmeye yol açar.
    vkResetFences(m_device, 1, &m_inFlight[m_frame]);
    ++m_frameSerial;
    collectRetiredTextures(/*all=*/false);

    // Bu karenin GPU işi bitti (fence) → havuzlar, set önbelleği ve instance
    // arenası güvenle baştan kullanılabilir.
    FrameResources& frame = m_frames[m_frame];
    for (VkDescriptorPool pool : frame.descriptorPools)
        vkResetDescriptorPool(m_device, pool, 0);
    frame.activePool       = 0;
    frame.setsInActivePool = 0;
    frame.setCache.clear();
    frame.chunkIndex  = 0;
    frame.chunkOffset = 0;
    for (Buffer& b : frame.deferredFree) destroyBuffer(b);
    frame.deferredFree.clear();
    for (VkPipeline p : frame.deferredPipelines) vkDestroyPipeline(m_device, p, nullptr);
    frame.deferredPipelines.clear();
    for (auto& chunk : frame.uboChunks) chunk.set = VK_NULL_HANDLE;   // havuz sıfırlandı
    frame.uboChunk  = 0;
    frame.uboOffset = 0;
    frame.lightingCache.clear();
    frame.stagingOffset = 0;

    m_cmd = m_commandBuffers[m_frame];
    vkResetCommandBuffer(m_cmd, 0);
    VkCommandBufferBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (!vkOk(vkBeginCommandBuffer(m_cmd, &bi), "vkBeginCommandBuffer")) return false;

    if (m_timestampPool) {
        const uint32_t first = m_frame * 2;
        if (m_timestampWritten[m_frame]) {   // bu yuvanın önceki karesi bitti (fence beklendi)
            std::uint64_t ticks[2] = {};
            if (vkGetQueryPoolResults(m_device, m_timestampPool, first, 2, sizeof(ticks), ticks,
                                      sizeof(std::uint64_t), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
                const std::uint64_t t0 = ticks[0] & m_timestampMask, t1 = ticks[1] & m_timestampMask;
                if (t1 >= t0) m_gpuFrameMs = static_cast<float>(static_cast<double>(t1 - t0) * m_timestampPeriod / 1.0e6);
            }
            m_timestampWritten[m_frame] = false;
        }
        vkCmdResetQueryPool(m_cmd, m_timestampPool, first, 2);   // dinamik çizim henüz başlamadı
        vkCmdWriteTimestamp(m_cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, m_timestampPool, first);
        m_timestampStarted = true;
    }

    m_frameActive      = true;
    m_renderingActive  = false;
    m_pendingClear     = false;
    m_swapchainTouched = false;
    m_currentTarget    = kDefaultRenderTarget;
    resetBindingState();   // yeni komut buffer'ı: hiçbir şey bağlı değil
    setViewport(0, 0, static_cast<int>(m_swapchainExtent.width),
                static_cast<int>(m_swapchainExtent.height));
    return true;
}

void VulkanDevice::endFrame() {
    if (!m_frameActive) return;

    flushPendingClear();
    endRendering();

    // Backbuffer'a hiç yazılmadıysa görüntünün içeriği tanımsızdır; boş bir
    // temizleme pass'i ile geçerli hale getir.
    if (!m_swapchainTouched && acquireImage()) {
        bindRenderTarget(kDefaultRenderTarget);
        m_pendingClear = true;
        ensureRendering();
        endRendering();
    }

    // Ekran görüntüsü sunumdan ÖNCE kopyalanır: sunulan görüntü sunum
    // motorunundur, içeriği artık garanti değildir.
    Buffer capture{};
    const bool capturing = m_captureRequested && m_imageAcquired;
    const uint32_t cw = m_swapchainExtent.width, ch = m_swapchainExtent.height;
    if (capturing &&
        !createBuffer(static_cast<VkDeviceSize>(cw) * ch * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                      capture))
        capture = Buffer{};
    if (m_imageAcquired) {
        VkImage image = m_swapchainImages[m_imageIndex];
        if (capture.buffer) {
            transitionImage(m_cmd, image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            VkBufferImageCopy copy{};
            copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            copy.imageSubresource.layerCount = 1;
            copy.imageExtent = { cw, ch, 1 };
            vkCmdCopyImageToBuffer(m_cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                   capture.buffer, 1, &copy);
            transitionImage(m_cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                            VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
        } else {
            transitionImage(m_cmd, image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                            VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
        }
    }
    if (m_timestampPool && m_timestampStarted) {
        vkCmdWriteTimestamp(m_cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, m_timestampPool, m_frame * 2 + 1);
        m_timestampWritten[m_frame] = true;
        m_timestampStarted = false;
    }
    vkEndCommandBuffer(m_cmd);

    // Görüntü alınamadıysa (pencere gizli) iş yine gönderilir — offscreen
    // hedefler güncellenir ve fence sinyallenir — ama sunum yapılmaz.
    const VkPipelineStageFlags waitStage =
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.waitSemaphoreCount = m_imageAcquired ? 1u : 0u;
    si.pWaitSemaphores = &m_imageAvailable[m_frame];
    si.pWaitDstStageMask = &waitStage;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &m_cmd;
    si.signalSemaphoreCount = m_imageAcquired ? 1u : 0u;
    si.pSignalSemaphores = &m_renderFinished[m_imageIndex];
    vkQueueSubmit(m_queue, 1, &si, m_inFlight[m_frame]);

    if (m_imageAcquired) {
        VkPresentInfoKHR pi{};
        pi.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
        pi.waitSemaphoreCount = 1;
        pi.pWaitSemaphores = &m_renderFinished[m_imageIndex];
        pi.swapchainCount = 1;
        pi.pSwapchains = &m_swapchain;
        pi.pImageIndices = &m_imageIndex;

        const VkResult presented = vkQueuePresentKHR(m_queue, &pi);
        if (presented == VK_ERROR_OUT_OF_DATE_KHR || presented == VK_SUBOPTIMAL_KHR)
            m_swapchainDirty = true;
    }
    m_lastFrameNoImage = !m_imageAcquired;

    if (capturing) {
        m_captureRequested = false;
        m_captureData.clear();
        if (capture.buffer) {
            vkWaitForFences(m_device, 1, &m_inFlight[m_frame], VK_TRUE, UINT64_MAX);
            convertReadback(static_cast<const uint8_t*>(capture.mapped), static_cast<int>(cw),
                            static_cast<int>(ch), m_swapchainFormat, /*flipRows=*/true,
                            m_captureData);
            m_captureWidth = static_cast<int>(cw);
            m_captureHeight = static_cast<int>(ch);
            destroyBuffer(capture);
        }
    }

    m_frame = (m_frame + 1) % kFramesInFlight;
    m_frameActive = false;
    m_cmd = VK_NULL_HANDLE;
}

bool VulkanDevice::fetchCapture(std::vector<unsigned char>& outRGBA,
                                int& outWidth, int& outHeight) {
    if (m_captureData.empty()) return false;
    outRGBA.swap(m_captureData);
    m_captureData.clear();
    outWidth = m_captureWidth;
    outHeight = m_captureHeight;
    return true;
}

// ═══════════════════════════════════════════════════════════════════════════
//  Tembel dynamic-rendering pass yönetimi
// ═══════════════════════════════════════════════════════════════════════════
VkImageView VulkanDevice::targetImageView(RenderTargetHandle target) const {
    if (target == kDefaultRenderTarget)
        return m_imageIndex < m_swapchainViews.size() ? m_swapchainViews[m_imageIndex]
                                                      : VK_NULL_HANDLE;
    const Texture* tex = lookupTexture(renderTargetTexture(target));
    return tex ? tex->view : VK_NULL_HANDLE;
}

VkFormat VulkanDevice::targetFormat(RenderTargetHandle target) const {
    if (target == kDefaultRenderTarget) return m_swapchainFormat;
    const Texture* tex = lookupTexture(renderTargetTexture(target));
    return tex ? tex->format : VK_FORMAT_R8G8B8A8_UNORM;
}

void VulkanDevice::targetExtent(RenderTargetHandle target,
                                uint32_t& w, uint32_t& h) const {
    if (target == kDefaultRenderTarget) {
        w = m_swapchainExtent.width;
        h = m_swapchainExtent.height;
        return;
    }
    const size_t index = target - 1;
    if (index < m_targets.size() && m_targets[index].inUse) {
        w = static_cast<uint32_t>(m_targets[index].width);
        h = static_cast<uint32_t>(m_targets[index].height);
    } else {
        w = h = 0;
    }
}

bool VulkanDevice::acquireImage() {
    if (m_imageAcquired) return true;
    if (!m_frameActive || m_acquireFailed) return false;
    const auto waitStart = std::chrono::steady_clock::now();
    const VkResult acquired = vkAcquireNextImageKHR(m_device, m_swapchain, UINT64_MAX,
                                                    m_imageAvailable[m_frame],
                                                    VK_NULL_HANDLE, &m_imageIndex);
    m_drawableWaitMs += std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - waitStart).count();
    if (acquired == VK_SUCCESS || acquired == VK_SUBOPTIMAL_KHR) {
        if (acquired == VK_SUBOPTIMAL_KHR) m_swapchainDirty = true;   // sonraki karede kur
        m_imageAcquired = true;
        return true;
    }
    // Kare ortasında swapchain yeniden kurulamaz (komut buffer'ı kayıtta):
    // bu karede ekrana çizim atlanır, sonraki beginFrame yeniden kurar.
    if (acquired == VK_ERROR_OUT_OF_DATE_KHR) m_swapchainDirty = true;
    else LOG_ERROR("vkAcquireNextImageKHR -> " << vkResultName(acquired));
    m_acquireFailed = true;
    return false;
}

void VulkanDevice::ensureRendering() {
    if (m_renderingActive || !m_frameActive) return;
    if (m_currentTarget == kDefaultRenderTarget && !acquireImage()) return;

    VkImageView view = targetImageView(m_currentTarget);
    if (!view) return;

    uint32_t w = 0, h = 0;
    targetExtent(m_currentTarget, w, h);
    if (w == 0 || h == 0) return;

    bool useClear = m_pendingClear;

    if (m_currentTarget == kDefaultRenderTarget) {
        if (!m_swapchainTouched) {
            // Edinildiği andan itibaren içerik tanımsızdır: LOAD anlamsızdır,
            // ilk pass mutlaka CLEAR ile açılmalıdır.
            transitionImage(m_cmd, m_swapchainImages[m_imageIndex],
                            VK_IMAGE_LAYOUT_UNDEFINED,
                            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            useClear = true;
            m_swapchainTouched = true;
        }
    } else {
        Texture* tex = lookupTexture(renderTargetTexture(m_currentTarget));
        if (!tex) return;
        if (tex->layout != VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL) {
            transitionImage(m_cmd, tex->image, tex->layout,
                            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            tex->layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        }
    }

    VkRenderingAttachmentInfo color{};
    color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    color.imageView = view;
    color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.loadOp = useClear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    color.clearValue = m_clearValue;

    VkRenderingInfo info{};
    info.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    info.renderArea.offset = {0, 0};
    info.renderArea.extent = {w, h};
    info.layerCount = 1;
    info.colorAttachmentCount = 1;
    info.pColorAttachments = &color;

    vkCmdBeginRendering(m_cmd, &info);
    vkCmdSetViewport(m_cmd, 0, 1, &m_viewport);
    vkCmdSetScissor(m_cmd, 0, 1, &m_scissor);

    m_renderingActive = true;
    m_pendingClear = false;
    // Yeni rendering kapsamı: bağlama izini sıfırla (MoltenVK her kapsamı ayrı
    // bir Metal encoder'a çevirir; ilk batch her şeyi yeniden bağlar).
    resetBindingState();
}

void VulkanDevice::endRendering() {
    if (!m_renderingActive) return;
    vkCmdEndRendering(m_cmd);
    m_renderingActive = false;

    // Offscreen hedef çizim bittiğinde örneklenebilir olmalı (ImGui::Image).
    if (m_currentTarget != kDefaultRenderTarget) {
        if (Texture* tex = lookupTexture(renderTargetTexture(m_currentTarget))) {
            transitionImage(m_cmd, tex->image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            tex->layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        }
    }
}

void VulkanDevice::flushPendingClear() {
    if (!m_pendingClear || m_renderingActive || !m_frameActive) return;
    ensureRendering();
    endRendering();
}

void VulkanDevice::bindRenderTarget(RenderTargetHandle target) {
    if (m_frameActive) flushPendingClear();
    endRendering();
    m_currentTarget = target;

    uint32_t w = 0, h = 0;
    targetExtent(target, w, h);
    if (w > 0 && h > 0)
        setViewport(0, 0, static_cast<int>(w), static_cast<int>(h));
}

void VulkanDevice::clear(float r, float g, float b, float a) {
    endRendering();
    m_clearValue.color = {{r, g, b, a}};
    m_pendingClear = true;
}

void VulkanDevice::setViewport(int x, int y, int width, int height) {
    m_viewport.x = static_cast<float>(x);
    m_viewport.y = static_cast<float>(y);
    m_viewport.width = static_cast<float>(width);
    m_viewport.height = static_cast<float>(height);
    m_viewport.minDepth = 0.f;
    m_viewport.maxDepth = 1.f;
    m_scissor.offset = {x, y};
    m_scissor.extent = {static_cast<uint32_t>(std::max(width, 0)),
                        static_cast<uint32_t>(std::max(height, 0))};
    if (m_renderingActive) {
        vkCmdSetViewport(m_cmd, 0, 1, &m_viewport);
        vkCmdSetScissor(m_cmd, 0, 1, &m_scissor);
    }
}

// Pencere hedefi y'si aşağı (flipY = -1); ekran dışı hedefler GL düzeninde
// saklanır (satır 0 = alt): orada sol alt köken doğrudan kullanılır.
void VulkanDevice::setScissor(int x, int y, int width, int height) {
    uint32_t tw = 0, th = 0;
    targetExtent(m_currentTarget, tw, th);
    if (m_currentTarget == kDefaultRenderTarget) y = static_cast<int>(th) - (y + height);
    const int x0 = std::clamp(x, 0, static_cast<int>(tw)), y0 = std::clamp(y, 0, static_cast<int>(th));
    const int x1 = std::clamp(x + std::max(width, 0), 0, static_cast<int>(tw));
    const int y1 = std::clamp(y + std::max(height, 0), 0, static_cast<int>(th));
    m_scissor.offset = { x0, y0 };
    m_scissor.extent = { static_cast<uint32_t>(x1 - x0), static_cast<uint32_t>(y1 - y0) };
    if (m_renderingActive) vkCmdSetScissor(m_cmd, 0, 1, &m_scissor);
}

void VulkanDevice::clearScissor() {
    m_scissor.offset = { static_cast<int32_t>(m_viewport.x), static_cast<int32_t>(m_viewport.y) };
    m_scissor.extent = { static_cast<uint32_t>(std::max(m_viewport.width, 0.f)),
                         static_cast<uint32_t>(std::max(m_viewport.height, 0.f)) };
    if (m_renderingActive) vkCmdSetScissor(m_cmd, 0, 1, &m_scissor);
}

// ═══════════════════════════════════════════════════════════════════════════
//  Doku
// ═══════════════════════════════════════════════════════════════════════════
VulkanDevice::Texture* VulkanDevice::lookupTexture(TextureHandle handle) {
    const size_t index = RHI::handleIndex(handle);
    if (index >= m_textures.size() || !m_textures[index].inUse ||
        m_textureGen[index] != RHI::handleGeneration(handle))
        return nullptr;   // yok ya da bayat (yuvası başka dokuya verilmiş)
    return &m_textures[index];
}

const VulkanDevice::Texture* VulkanDevice::lookupTexture(TextureHandle handle) const {
    return const_cast<VulkanDevice*>(this)->lookupTexture(handle);
}

TextureHandle VulkanDevice::storeTexture(const Texture& tex) {
    for (size_t i = 0; i < m_textures.size(); ++i) {
        if (!m_textures[i].inUse) {
            m_textures[i] = tex;
            m_textureGen[i] = (m_textureGen[i] + 1) & RHI::kHandleGenerationMask;
            return RHI::packHandle(i, m_textureGen[i]);
        }
    }
    if (m_textures.size() >= RHI::kHandleIndexMask) return kInvalidTexture;
    m_textures.push_back(tex);
    m_textureGen.push_back(0);
    return RHI::packHandle(m_textures.size() - 1, 0);
}

TextureHandle VulkanDevice::createTexture(const TextureDesc& desc) {
    if (desc.width <= 0 || desc.height <= 0 || !m_device) return kInvalidTexture;

    const int w = desc.width, h = desc.height;

    // Vulkan 1/2/3 kanalli yüklemeyi GL gibi genisletmez; CPU'da RGBA8'e cevir.
    std::vector<uint8_t> converted;
    const uint8_t* src = static_cast<const uint8_t*>(desc.pixels);
    const uint8_t* pixels = src;
    if (desc.channels != 4) {
        converted.resize(static_cast<size_t>(w) * h * 4);
        for (size_t i = 0, n = static_cast<size_t>(w) * h; i < n; ++i) {
            uint8_t r = 255, g = 255, b = 255, a = 255;
            if (src) {
                switch (desc.channels) {
                case 1: r = g = b = src[i]; break;
                case 2: r = g = b = src[i * 2]; a = src[i * 2 + 1]; break;
                case 3: r = src[i * 3]; g = src[i * 3 + 1]; b = src[i * 3 + 2]; break;
                default: break;
                }
            }
            converted[i * 4 + 0] = r; converted[i * 4 + 1] = g;
            converted[i * 4 + 2] = b; converted[i * 4 + 3] = a;
        }
        pixels = converted.data();
    }

    // Mipmap üretimi blit gerektirir; format desteklemiyorsa tek seviye kalır.
    VkFormatProperties formatProps{};
    vkGetPhysicalDeviceFormatProperties(m_physicalDevice, VK_FORMAT_R8G8B8A8_UNORM,
                                        &formatProps);
    const bool canBlit =
        (formatProps.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) &&
        (formatProps.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT);
    const bool wantMips = desc.generateMipmaps &&
                          desc.filter == TextureFilter::LinearMipmap &&
                          canBlit && w > 1 && h > 1;
    uint32_t mipLevels = 1;
    if (wantMips) {
        int maxDim = std::max(w, h);
        while (maxDim > 1) { maxDim >>= 1; ++mipLevels; }
    }

    Texture tex;
    tex.width = w;
    tex.height = h;
    tex.format = VK_FORMAT_R8G8B8A8_UNORM;
    tex.filter = desc.filter;
    tex.mips   = mipLevels > 1;

    VkImageCreateInfo ici{};
    ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.format = tex.format;
    ici.extent = {static_cast<uint32_t>(w), static_cast<uint32_t>(h), 1};
    ici.mipLevels = mipLevels;
    ici.arrayLayers = 1;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (!vkOk(vkCreateImage(m_device, &ici, nullptr, &tex.image), "vkCreateImage"))
        return kInvalidTexture;

    VkMemoryRequirements req{};
    vkGetImageMemoryRequirements(m_device, tex.image, &req);
    VkMemoryAllocateInfo mai{};
    mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = findMemoryType(req.memoryTypeBits,
                                         VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (mai.memoryTypeIndex == UINT32_MAX ||
        !vkOk(vkAllocateMemory(m_device, &mai, nullptr, &tex.memory), "vkAllocateMemory(image)"))
        return kInvalidTexture;
    vkBindImageMemory(m_device, tex.image, tex.memory, 0);

    // Piksel yüklemesi: staging buffer → image, ardından mip zinciri.
    Buffer staging{};
    const VkDeviceSize imageBytes = static_cast<VkDeviceSize>(w) * h * 4;
    if (pixels) {
        if (!createBuffer(imageBytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                              VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, staging))
            return kInvalidTexture;
        std::memcpy(staging.mapped, pixels, imageBytes);
    }

    VkCommandBuffer cmd = beginOneShot();
    transitionImage(cmd, tex.image, VK_IMAGE_LAYOUT_UNDEFINED,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, mipLevels);
    if (pixels) {
        VkBufferImageCopy copy{};
        copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        copy.imageSubresource.layerCount = 1;
        copy.imageExtent = {static_cast<uint32_t>(w), static_cast<uint32_t>(h), 1};
        vkCmdCopyBufferToImage(cmd, staging.buffer, tex.image,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    }

    if (mipLevels > 1) {
        int mipW = w, mipH = h;
        for (uint32_t level = 1; level < mipLevels; ++level) {
            // Kaynak seviyeyi TRANSFER_SRC'ye al, bir alt seviyeye yarıya indir.
            VkImageMemoryBarrier b{};
            b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            b.image = tex.image;
            b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            b.subresourceRange.baseMipLevel = level - 1;
            b.subresourceRange.levelCount = 1;
            b.subresourceRange.layerCount = 1;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                 VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr,
                                 0, nullptr, 1, &b);

            VkImageBlit blit{};
            blit.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            blit.srcSubresource.mipLevel = level - 1;
            blit.srcSubresource.layerCount = 1;
            blit.srcOffsets[1] = {mipW, mipH, 1};
            blit.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            blit.dstSubresource.mipLevel = level;
            blit.dstSubresource.layerCount = 1;
            blit.dstOffsets[1] = {std::max(mipW / 2, 1), std::max(mipH / 2, 1), 1};
            vkCmdBlitImage(cmd, tex.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           tex.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                           1, &blit, VK_FILTER_LINEAR);

            // Biten kaynak seviyeyi son haline (shader read) çevir.
            b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            b.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                 VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr,
                                 0, nullptr, 1, &b);

            mipW = std::max(mipW / 2, 1);
            mipH = std::max(mipH / 2, 1);
        }
        // Son seviye hâlâ TRANSFER_DST; onu da örneklenebilir yap.
        VkImageMemoryBarrier last{};
        last.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        last.image = tex.image;
        last.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        last.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        last.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        last.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        last.srcQueueFamilyIndex = last.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        last.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        last.subresourceRange.baseMipLevel = mipLevels - 1;
        last.subresourceRange.levelCount = 1;
        last.subresourceRange.layerCount = 1;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr,
                             0, nullptr, 1, &last);
    } else {
        transitionImage(cmd, tex.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 1);
    }
    endOneShot(cmd);
    tex.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    if (staging.buffer) {
        Buffer tmp = staging;
        destroyBuffer(tmp);
    }

    VkImageViewCreateInfo vci{};
    vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vci.image = tex.image;
    vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vci.format = tex.format;
    vci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vci.subresourceRange.levelCount = mipLevels;
    vci.subresourceRange.layerCount = 1;
    if (!vkOk(vkCreateImageView(m_device, &vci, nullptr, &tex.view), "vkCreateImageView"))
        return kInvalidTexture;

    VkSamplerCreateInfo sci{};
    sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.maxLod = static_cast<float>(mipLevels);
    switch (desc.filter) {
    case TextureFilter::Nearest:
        sci.minFilter = sci.magFilter = VK_FILTER_NEAREST;
        sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        break;
    case TextureFilter::Linear:
        sci.minFilter = sci.magFilter = VK_FILTER_LINEAR;
        sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        break;
    case TextureFilter::LinearMipmap:
        // GL/Metal yolu ile aynı: küçültmede trilinear, büyütmede nearest.
        sci.minFilter = VK_FILTER_LINEAR;
        sci.magFilter = VK_FILTER_NEAREST;
        sci.mipmapMode = mipLevels > 1 ? VK_SAMPLER_MIPMAP_MODE_LINEAR
                                       : VK_SAMPLER_MIPMAP_MODE_NEAREST;
        break;
    }
    if (!vkOk(vkCreateSampler(m_device, &sci, nullptr, &tex.sampler), "vkCreateSampler"))
        return kInvalidTexture;

    tex.inUse = true;
    const TextureHandle handle = storeTexture(tex);
    trackTexture(handle, w, h, wantMips);
    return handle;
}

void VulkanDevice::destroyTexture(TextureHandle texture) {
    Texture* tex = lookupTexture(texture);
    if (!tex) return;
    notifyTextureReleased(texture);
    // Önbellekteki set'ler bu dokunun view'ına bakıyor olabilir; aynı tanıtıcı
    // yeni bir dokuya verilirse bayat set kullanılmasın.
    for (FrameResources& frame : m_frames) frame.setCache.clear();
    m_boundSet = VK_NULL_HANDLE;
    // Kaynaklar hemen silinmez: kaydedilmekte olan kare (ya da kare dışında
    // kurulan arayüz çizimi, ImGui::Image ile bir sonraki kare) ve uçuştaki
    // kareler onu kullanıyor olabilir. vkDeviceWaitIdle yalnız GÖNDERİLMİŞ
    // işi bekler; kaydedilen komut tamponunu korumaz.
    RetiredTexture retired;
    retired.lastFrame = m_frameSerial + (m_frameActive ? 0 : 1);
    retired.texture = *tex;
    m_retiredTextures.push_back(retired);
    *tex = Texture{};
    untrackTexture(texture);
}

bool VulkanDevice::replaceTexture(TextureHandle texture, const TextureDesc& desc) {
    if (!lookupTexture(texture)) return false;
    // Yeni doku geçici bir yuvada kurulur, sonra eski yuvaya taşınır: tanıtıcı
    // (ve nesli) aynı kalır. Eski kaynaklar destroyTexture'daki gibi, onları
    // kullanmış olabilecek kareler bitince silinir.
    const TextureHandle temp = createTexture(desc);
    Texture* fresh = lookupTexture(temp);
    if (!fresh) return false;
    Texture moved = *fresh;
    *fresh = Texture{};                       // geçici yuva boşalır
    Texture* slot = lookupTexture(texture);   // createTexture vektörü büyütmüş olabilir
    if (!slot) { releaseTexture(moved); return false; }
    notifyTextureReleased(texture);   // yerel nesne (image view) değişti
    for (FrameResources& frame : m_frames) frame.setCache.clear();
    m_boundSet = VK_NULL_HANDLE;
    RetiredTexture retired;
    retired.lastFrame = m_frameSerial + (m_frameActive ? 0 : 1);
    retired.texture = *slot;
    m_retiredTextures.push_back(retired);
    *slot = moved;
    moveTextureTracking(temp, texture);
    return true;
}

void VulkanDevice::releaseTexture(Texture& tex) {
    if (tex.sampler) vkDestroySampler(m_device, tex.sampler, nullptr);
    if (tex.view)    vkDestroyImageView(m_device, tex.view, nullptr);
    if (tex.image)   vkDestroyImage(m_device, tex.image, nullptr);
    if (tex.memory)  vkFreeMemory(m_device, tex.memory, nullptr);
    tex = Texture{};
}

void VulkanDevice::collectRetiredTextures(bool all) {
    // beginFrame'de bu yuvanın fence'i beklendi: (seri - kFramesInFlight) ve
    // öncesindeki bütün kareler bitti (fence önceki gönderimleri de kapsar).
    auto done = [&](const RetiredTexture& r) {
        return all || r.lastFrame + kFramesInFlight <= m_frameSerial;
    };
    for (RetiredTexture& r : m_retiredTextures)
        if (done(r)) releaseTexture(r.texture);
    m_retiredTextures.erase(std::remove_if(m_retiredTextures.begin(), m_retiredTextures.end(), done),
                            m_retiredTextures.end());
}

bool VulkanDevice::getTextureSize(TextureHandle texture, int& w, int& h) const {
    const Texture* tex = lookupTexture(texture);
    if (!tex) return false;
    w = tex->width;
    h = tex->height;
    return w > 0 && h > 0;
}

// ═══════════════════════════════════════════════════════════════════════════
//  Offscreen render hedefi
// ═══════════════════════════════════════════════════════════════════════════
RenderTargetHandle VulkanDevice::createRenderTarget(int width, int height,
                                                    RenderTargetFormat format) {
    if (width <= 0 || height <= 0 || !m_device) return kDefaultRenderTarget;

    Texture tex;
    tex.width = width;
    tex.height = height;
    tex.format = format == RenderTargetFormat::RGBA16F ? VK_FORMAT_R16G16B16A16_SFLOAT
                                                      : VK_FORMAT_R8G8B8A8_UNORM;
    tex.filter = TextureFilter::Linear;
    tex.isRenderTarget = true;

    VkImageCreateInfo ici{};
    ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.format = tex.format;
    ici.extent = {static_cast<uint32_t>(width), static_cast<uint32_t>(height), 1};
    ici.mipLevels = 1;
    ici.arrayLayers = 1;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (!vkOk(vkCreateImage(m_device, &ici, nullptr, &tex.image), "vkCreateImage(RT)"))
        return kDefaultRenderTarget;

    VkMemoryRequirements req{};
    vkGetImageMemoryRequirements(m_device, tex.image, &req);
    VkMemoryAllocateInfo mai{};
    mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = findMemoryType(req.memoryTypeBits,
                                         VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (mai.memoryTypeIndex == UINT32_MAX ||
        !vkOk(vkAllocateMemory(m_device, &mai, nullptr, &tex.memory), "vkAllocateMemory(RT)"))
        return kDefaultRenderTarget;
    vkBindImageMemory(m_device, tex.image, tex.memory, 0);

    // Örneklenebilir düzende başlat: ilk çizimden önce ImGui okuyabilir.
    VkCommandBuffer cmd = beginOneShot();
    transitionImage(cmd, tex.image, VK_IMAGE_LAYOUT_UNDEFINED,
                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    endOneShot(cmd);
    tex.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkImageViewCreateInfo vci{};
    vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vci.image = tex.image;
    vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vci.format = tex.format;
    vci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vci.subresourceRange.levelCount = 1;
    vci.subresourceRange.layerCount = 1;
    if (!vkOk(vkCreateImageView(m_device, &vci, nullptr, &tex.view), "vkCreateImageView(RT)"))
        return kDefaultRenderTarget;

    VkSamplerCreateInfo sci{};
    sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sci.minFilter = sci.magFilter = VK_FILTER_LINEAR;
    sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (!vkOk(vkCreateSampler(m_device, &sci, nullptr, &tex.sampler), "vkCreateSampler(RT)"))
        return kDefaultRenderTarget;

    tex.inUse = true;

    RenderTarget entry;
    entry.color = storeTexture(tex);
    entry.width = width;
    entry.height = height;
    entry.inUse = true;

    for (size_t i = 0; i < m_targets.size(); ++i) {
        if (!m_targets[i].inUse) {
            m_targets[i] = entry;
            trackTarget(static_cast<RenderTargetHandle>(i + 1), width, height, format);
            return static_cast<RenderTargetHandle>(i + 1);
        }
    }
    m_targets.push_back(entry);
    trackTarget(static_cast<RenderTargetHandle>(m_targets.size()), width, height, format);
    return static_cast<RenderTargetHandle>(m_targets.size());
}

void VulkanDevice::destroyRenderTarget(RenderTargetHandle target) {
    if (target == kDefaultRenderTarget) return;
    const size_t index = target - 1;
    if (index >= m_targets.size()) return;
    destroyTexture(m_targets[index].color);
    m_targets[index] = RenderTarget{};
    untrackTarget(target);
    if (m_currentTarget == target) bindRenderTarget(kDefaultRenderTarget);
}

TextureHandle VulkanDevice::renderTargetTexture(RenderTargetHandle target) const {
    if (target == kDefaultRenderTarget) return kInvalidTexture;
    const size_t index = target - 1;
    if (index >= m_targets.size() || !m_targets[index].inUse) return kInvalidTexture;
    return m_targets[index].color;
}

// ═══════════════════════════════════════════════════════════════════════════
//  Çizim
// ═══════════════════════════════════════════════════════════════════════════
void VulkanDevice::resetBindingState() {
    m_boundPipeline      = VK_NULL_HANDLE;
    m_boundSet           = VK_NULL_HANDLE;
    m_boundLightingSet   = VK_NULL_HANDLE;
    m_boundLightingOffset = 0;
    m_boundVertexBuffer  = VK_NULL_HANDLE;
    m_boundVertexOffset  = 0;
    m_indexBufferBound   = false;
    m_pushConstantsValid = false;
}

// Karenin havuzlarından bir set ayırır. Etkin havuz dolunca (sayaçla ya da
// sürücü OUT_OF_POOL_MEMORY / FRAGMENTED_POOL döndürünce) sıradaki havuza
// geçer, yoksa yenisini oluşturur — hiçbir çizim atılmaz.
VkDescriptorSet VulkanDevice::allocateBatchSet(FrameResources& frame,
                                               VkDescriptorSetLayout layout) {
    if (!layout) layout = m_setLayout;
    for (;;) {
        if (frame.setsInActivePool >= kDescriptorSetsPerPool) {
            ++frame.activePool;
            frame.setsInActivePool = 0;
        }
        const bool freshPool = (frame.activePool == frame.descriptorPools.size());
        if (freshPool) {
            VkDescriptorPool pool = createBatchDescriptorPool();
            if (!pool) return VK_NULL_HANDLE;
            frame.descriptorPools.push_back(pool);
        }

        VkDescriptorSetAllocateInfo dai{};
        dai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        dai.descriptorPool = frame.descriptorPools[frame.activePool];
        dai.descriptorSetCount = 1;
        dai.pSetLayouts = &layout;
        VkDescriptorSet set = VK_NULL_HANDLE;
        const VkResult r = vkAllocateDescriptorSets(m_device, &dai, &set);
        if (r == VK_SUCCESS) {
            ++frame.setsInActivePool;
            return set;
        }
        // Yeni açılmış boş bir havuz da ayıramıyorsa sorun kapasite değildir.
        if (freshPool || (r != VK_ERROR_OUT_OF_POOL_MEMORY &&
                          r != VK_ERROR_FRAGMENTED_POOL)) {
            vkOk(r, "vkAllocateDescriptorSets");
            return VK_NULL_HANDLE;
        }
        frame.setsInActivePool = kDescriptorSetsPerPool;   // → sıradaki havuz
    }
}

// Karenin instance arenasından bytes kadar yer ayırır (bump allocator).
bool VulkanDevice::allocateInstances(FrameResources& frame, VkDeviceSize bytes,
                                     VkBuffer& outBuffer, VkDeviceSize& outOffset,
                                     void*& outPtr) {
    if (bytes > kInstanceChunkBytes) return false;   // kMaxQuadsPerBatch aşılamaz
    if (frame.chunkIndex < frame.instanceChunks.size() &&
        frame.chunkOffset + bytes > frame.instanceChunks[frame.chunkIndex].size) {
        ++frame.chunkIndex;
        frame.chunkOffset = 0;
    }
    if (frame.chunkIndex == frame.instanceChunks.size()) {
        Buffer chunk{};
        if (!createBuffer(kInstanceChunkBytes,
                          VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                              VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, chunk)) {
            destroyBuffer(chunk);
            return false;
        }
        frame.instanceChunks.push_back(chunk);
    }
    Buffer& chunk = frame.instanceChunks[frame.chunkIndex];
    outBuffer = chunk.buffer;
    outOffset = frame.chunkOffset;
    outPtr    = static_cast<unsigned char*>(chunk.mapped) + frame.chunkOffset;
    frame.chunkOffset += bytes;   // bytes = N × 64 → hizalama korunur
    return true;
}

void VulkanDevice::submitBatch(const BatchDrawDesc& desc) {
    if (!m_frameActive || desc.quadCount == 0 || !desc.instances) return;

    ensureRendering();
    if (!m_renderingActive) return;

    const size_t quadCount = std::min(desc.quadCount, RHI::kMaxQuadsPerBatch);
    FrameResources& frame = m_frames[m_frame];

    // ── Instance verisi: karenin arenasından ─────────────────────────────
    const VkDeviceSize bytes =
        static_cast<VkDeviceSize>(quadCount * sizeof(QuadInstance));
    VkBuffer     instanceBuffer = VK_NULL_HANDLE;
    VkDeviceSize instanceOffset = 0;
    void*        dst = nullptr;
    if (!allocateInstances(frame, bytes, instanceBuffer, instanceOffset, dst)) return;
    std::memcpy(dst, desc.instances, static_cast<size_t>(bytes));

    drawInstances(instanceBuffer, instanceOffset, quadCount, desc.textures, desc.textureCount,
                  desc.samplers, desc.blend, desc.viewProjection, desc.lighting,
                  desc.lightingRevision, desc.shader);
}

void VulkanDevice::drawInstances(VkBuffer instanceBuffer, VkDeviceSize instanceOffset,
                                 size_t quadCount, const TextureHandle* textures,
                                 size_t textureCount, const SamplerCode* samplers,
                                 BlendMode blend, const glm::mat4& viewProjection,
                                 const LightingUniforms* lighting,
                                 std::uint64_t lightingRevision, ShaderHandle shader) {
    VkPipeline pipeline = pipelineFor(targetFormat(m_currentTarget), blend, shader);
    if (!pipeline) return;
    if (!bindDrawState(pipeline, instanceBuffer, instanceOffset, textures, textureCount,
                       samplers, viewProjection, lighting, lightingRevision))
        return;
    if (!m_indexBufferBound) {
        vkCmdBindIndexBuffer(m_cmd, m_indexBuffer.buffer, 0, VK_INDEX_TYPE_UINT32);
        m_indexBufferBound = true;
    }
    // 6 indeks × quadCount instance: köşeleri vertex shader üretir.
    vkCmdDrawIndexed(m_cmd, 6, static_cast<uint32_t>(quadCount), 0, 0, 0);
}

void VulkanDevice::submitMesh(const MeshDrawDesc& desc) {
    if (!m_frameActive || !desc.vertices || !desc.indices || desc.vertexCount == 0 ||
        desc.indexCount < 3)
        return;
    ensureRendering();
    if (!m_renderingActive) return;
    VkPipeline pipeline = meshPipelineFor(targetFormat(m_currentTarget), desc.blend, desc.shader);
    if (!pipeline) return;
    FrameResources& frame = m_frames[m_frame];
    const VkDeviceSize vbytes = desc.vertexCount * sizeof(MeshVertex);
    const VkDeviceSize ibytes = desc.indexCount * sizeof(std::uint32_t);
    VkBuffer vbuf = VK_NULL_HANDLE, ibuf = VK_NULL_HANDLE;
    VkDeviceSize voff = 0, ioff = 0;
    void* vdst = nullptr;
    void* idst = nullptr;
    if (!allocateInstances(frame, vbytes, vbuf, voff, vdst)) return;
    std::memcpy(vdst, desc.vertices, static_cast<size_t>(vbytes));
    if (!allocateInstances(frame, ibytes, ibuf, ioff, idst)) return;
    std::memcpy(idst, desc.indices, static_cast<size_t>(ibytes));
    if (!bindDrawState(pipeline, vbuf, voff, desc.textures, desc.textureCount, desc.samplers,
                       desc.viewProjection, desc.lighting, desc.lightingRevision))
        return;
    vkCmdBindIndexBuffer(m_cmd, ibuf, ioff, VK_INDEX_TYPE_UINT32);
    m_indexBufferBound = false;   // quad yolu kendi indeks tamponunu yeniden bağlar
    vkCmdDrawIndexed(m_cmd, static_cast<uint32_t>(desc.indexCount), 1, 0, 0, 0);
}

bool VulkanDevice::bindDrawState(VkPipeline pipeline, VkBuffer instanceBuffer,
                                 VkDeviceSize instanceOffset, const TextureHandle* textures,
                                 size_t textureCount, const SamplerCode* samplers,
                                 const glm::mat4& viewProjection,
                                 const LightingUniforms* lighting,
                                 std::uint64_t lightingRevision) {
    FrameResources& frame = m_frames[m_frame];

    // ── Doku descriptor set'i (kare içi önbellekli) ───────────────────────
    // Kullanılmayan slot'lar da geçerli bir dokuya bakmalı; slot 0 (beyaz)
    // fallback olarak kullanılır — GL/Metal yollarıyla aynı davranış.
    const TextureHandle fallback =
        (textureCount > 0 && lookupTexture(textures[0]))
            ? textures[0] : kInvalidTexture;
    if (fallback == kInvalidTexture) return false;   // beyaz doku bile yoksa çizecek bir şey yok

    TextureSetKey key;
    for (size_t i = 0; i < RHI::kMaxBatchTextures; ++i) {
        const TextureHandle h = (i < textureCount) ? textures[i] : kInvalidTexture;
        const bool valid = lookupTexture(h) != nullptr;
        key.handles[i]  = valid ? h : fallback;
        key.samplers[i] = (valid && samplers) ? samplers[i] : 0;
    }

    VkDescriptorSet set = VK_NULL_HANDLE;
    const auto cached = frame.setCache.find(key);
    if (cached != frame.setCache.end()) {
        set = cached->second;
    } else {
        set = allocateBatchSet(frame);
        if (!set) {
            LOG_WARN("Vulkan: batch descriptor set'i ayrılamadı; batch atlandı.");
            return false;
        }
        VkDescriptorImageInfo images[RHI::kMaxBatchTextures]{};
        for (size_t i = 0; i < RHI::kMaxBatchTextures; ++i) {
            const Texture* tex = lookupTexture(key.handles[i]);   // anahtar geçerli
            images[i].sampler = key.samplers[i] ? samplerFor(*tex, key.samplers[i])
                                                : tex->sampler;
            images[i].imageView = tex->view;
            images[i].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        }
        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = set;
        write.dstBinding = 0;
        write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        write.descriptorCount = static_cast<uint32_t>(RHI::kMaxBatchTextures);
        write.pImageInfo = images;
        vkUpdateDescriptorSets(m_device, 1, &write, 0, nullptr);
        frame.setCache.emplace(key, set);
    }

    PushConstants pc{};
    pc.viewProjection = viewProjection;
    // Vulkan NDC'sinde +Y aşağıdır → swapchain'de çevir. Offscreen hedefte
    // çevirmemek, doku satır düzenini GL ile aynı yapar (editör viewport'u
    // her backend'de aynı UV'lerle doğru görünür).
    pc.flipY = (m_currentTarget == kDefaultRenderTarget) ? -1.f : 1.f;

    // ── Yalnız değişen durumu bağla ───────────────────────────────────────
    if (pipeline != m_boundPipeline) {
        vkCmdBindPipeline(m_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        m_boundPipeline = pipeline;
    }
    if (set != m_boundSet) {
        vkCmdBindDescriptorSets(m_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                m_pipelineLayout, 0, 1, &set, 0, nullptr);
        m_boundSet = set;
    }
    VkDescriptorSet lightingSet = VK_NULL_HANDLE;
    uint32_t lightingOffset = 0;
    if (!lightingBlock(lighting, lightingRevision, lightingSet, lightingOffset)) return false;
    if (lightingSet != m_boundLightingSet || lightingOffset != m_boundLightingOffset) {
        vkCmdBindDescriptorSets(m_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelineLayout, 1, 1,
                                &lightingSet, 1, &lightingOffset);
        m_boundLightingSet = lightingSet;
        m_boundLightingOffset = lightingOffset;
    }
    if (instanceBuffer != m_boundVertexBuffer || instanceOffset != m_boundVertexOffset) {
        vkCmdBindVertexBuffers(m_cmd, 0, 1, &instanceBuffer, &instanceOffset);
        m_boundVertexBuffer = instanceBuffer;
        m_boundVertexOffset = instanceOffset;
    }
    if (!m_pushConstantsValid || pc.flipY != m_lastFlipY ||
        pc.viewProjection != m_lastViewProjection) {
        vkCmdPushConstants(m_cmd, m_pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT, 0,
                           sizeof(pc), &pc);
        m_lastViewProjection = pc.viewProjection;
        m_lastFlipY = pc.flipY;
        m_pushConstantsValid = true;
    }
    return true;
}

// ═══════════════════════════════════════════════════════════════════════════
//  Tam ekran geçiş (post-processing)
// ═══════════════════════════════════════════════════════════════════════════
void VulkanDevice::drawFullscreen(const FullscreenDesc& desc) {
    if (!m_frameActive) return;
    ensureRendering();
    if (!m_renderingActive) return;
    VkPipeline pipeline = postPipelineFor(targetFormat(m_currentTarget), desc.additive);
    if (!pipeline) return;

    FrameResources& frame = m_frames[m_frame];
    VkDescriptorSet set = allocateBatchSet(frame, m_postSetLayout);
    if (!set) return;
    VkDescriptorImageInfo images[2]{};
    for (int i = 0; i < 2; ++i) {
        const TextureHandle handle = desc.textures[i] ? desc.textures[i] : desc.textures[0];
        const Texture* tex = lookupTexture(handle);
        if (!tex) return;
        images[i].sampler = tex->sampler;
        images[i].imageView = tex->view;
        images[i].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }
    VkWriteDescriptorSet writes[2]{};
    for (uint32_t i = 0; i < 2; ++i) {
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = set;
        writes[i].dstBinding = i;
        writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[i].descriptorCount = 1;
        writes[i].pImageInfo = &images[i];
    }
    vkUpdateDescriptorSets(m_device, 2, writes, 0, nullptr);

    PostUniforms pc{};
    for (int i = 0; i < 4; ++i) pc.params[i] = desc.params[i];
    pc.pass  = static_cast<float>(desc.pass);
    // Batch ile aynı: swapchain'de çevir, offscreen hedefte GL satır düzeni.
    pc.flipY = (m_currentTarget == kDefaultRenderTarget) ? -1.f : 1.f;

    vkCmdBindPipeline(m_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    vkCmdBindDescriptorSets(m_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_postPipelineLayout, 0, 1,
                            &set, 0, nullptr);
    vkCmdPushConstants(m_cmd, m_postPipelineLayout,
                       VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                       sizeof(pc), &pc);
    vkCmdDraw(m_cmd, 3, 1, 0, 0);
    // Batch yolu pipeline, set ve push constant'ı yeniden bağlasın.
    resetBindingState();
}

// ═══════════════════════════════════════════════════════════════════════════
//  Aydınlatma bloğu ve kare içi doku yükleme
// ═══════════════════════════════════════════════════════════════════════════
bool VulkanDevice::lightingBlock(const LightingUniforms* lighting, std::uint64_t revision,
                                 VkDescriptorSet& outSet, uint32_t& outOffset) {
    FrameResources& frame = m_frames[m_frame];
    const std::uint64_t key = lighting ? revision : 0;
    const auto found = frame.lightingCache.find(key);
    if (found != frame.lightingCache.end()) {
        outSet = found->second.first;
        outOffset = found->second.second;
        return true;
    }
    constexpr VkDeviceSize kChunkBytes = 64 * 1024;
    const VkDeviceSize stride =
        (sizeof(LightingUniforms) + m_uboAlignment - 1) / m_uboAlignment * m_uboAlignment;
    if (frame.uboChunk < frame.uboChunks.size() && frame.uboOffset + stride > kChunkBytes) {
        ++frame.uboChunk;
        frame.uboOffset = 0;
    }
    if (frame.uboChunk == frame.uboChunks.size()) {
        FrameResources::UboChunk chunk;
        if (!createBuffer(kChunkBytes, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                              VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, chunk.buffer)) {
            destroyBuffer(chunk.buffer);
            return false;
        }
        frame.uboChunks.push_back(chunk);
    }
    FrameResources::UboChunk& chunk = frame.uboChunks[frame.uboChunk];
    if (!chunk.set) {
        chunk.set = allocateBatchSet(frame, m_lightingSetLayout);
        if (!chunk.set) return false;
        VkDescriptorBufferInfo info{};
        info.buffer = chunk.buffer.buffer;
        info.offset = 0;
        info.range = sizeof(LightingUniforms);
        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = chunk.set;
        write.dstBinding = 0;
        write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
        write.descriptorCount = 1;
        write.pBufferInfo = &info;
        vkUpdateDescriptorSets(m_device, 1, &write, 0, nullptr);
    }
    static const LightingUniforms kUnlit{ { 1.f, 1.f, 1.f, 0.f }, { 0.f, 0.f, 0.f, 0.f }, {} };
    std::memcpy(static_cast<unsigned char*>(chunk.buffer.mapped) + frame.uboOffset,
                lighting ? lighting : &kUnlit, sizeof(LightingUniforms));
    outSet = chunk.set;
    outOffset = static_cast<uint32_t>(frame.uboOffset);
    frame.uboOffset += stride;
    frame.lightingCache.emplace(key, std::make_pair(outSet, outOffset));
    return true;
}

void VulkanDevice::recordTextureUpload(VkCommandBuffer cmd, Texture& tex, VkBuffer staging,
                                       VkDeviceSize offset) {
    transitionImage(cmd, tex.image, tex.layout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkBufferImageCopy copy{};
    copy.bufferOffset = offset;
    copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    copy.imageSubresource.layerCount = 1;
    copy.imageExtent = { static_cast<uint32_t>(tex.width), static_cast<uint32_t>(tex.height), 1 };
    vkCmdCopyBufferToImage(cmd, staging, tex.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    transitionImage(cmd, tex.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    tex.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
}

// Kare içindeyse kopya karenin komut buffer'ına eklenir (açık rendering
// kapsamı kapatılır; sonraki çizim LOAD ile yeniden açar) — GPU sırası korunur.
// Kare dışındaysa tek seferlik bir komut buffer'ı ile yüklenir.
void VulkanDevice::updateTexture(TextureHandle texture, const void* rgbaPixels) {
    Texture* tex = lookupTexture(texture);
    if (!tex || !rgbaPixels || tex->isRenderTarget) return;
    const VkDeviceSize bytes = static_cast<VkDeviceSize>(tex->width) * tex->height * 4;
    if (!m_frameActive) {
        Buffer staging{};
        if (!createBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                              VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, staging)) {
            destroyBuffer(staging);
            return;
        }
        std::memcpy(staging.mapped, rgbaPixels, static_cast<size_t>(bytes));
        VkCommandBuffer cmd = beginOneShot();
        recordTextureUpload(cmd, *tex, staging.buffer, 0);
        endOneShot(cmd);
        destroyBuffer(staging);
        return;
    }
    FrameResources& frame = m_frames[m_frame];
    if (frame.stagingOffset + bytes > frame.staging.size) {
        // Bu karede kaydedilmiş kopyalar eski tamponu okuyor olabilir: ertele.
        deferDestroy(frame.staging);
        const VkDeviceSize size = std::max<VkDeviceSize>(bytes * 4, 256 * 1024);
        if (!createBuffer(size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                              VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, frame.staging)) {
            destroyBuffer(frame.staging);
            return;
        }
        frame.stagingOffset = 0;
    }
    std::memcpy(static_cast<unsigned char*>(frame.staging.mapped) + frame.stagingOffset,
                rgbaPixels, static_cast<size_t>(bytes));
    endRendering();
    recordTextureUpload(m_cmd, *tex, frame.staging.buffer, frame.stagingOffset);
    frame.stagingOffset += (bytes + 15) & ~VkDeviceSize(15);
}

// ═══════════════════════════════════════════════════════════════════════════
//  Kalıcı instance tamponları
// ═══════════════════════════════════════════════════════════════════════════
// Silme ve güncelleme ertelenir: tamponu okuyan kareler henüz bitmemiş
// olabilir. Bu kare yuvası bir sonraki sefer başladığında (fence beklendikten
// sonra) daha önce gönderilen BÜTÜN kareler bitmiştir → güvenle silinir.
void VulkanDevice::deferDestroy(Buffer& buffer) {
    if (!buffer.buffer) return;
    if (m_frames.empty()) { destroyBuffer(buffer); return; }
    m_frames[m_frame].deferredFree.push_back(buffer);
    buffer = Buffer{};
}

InstanceBufferHandle VulkanDevice::createInstanceBuffer(const QuadInstance* data, size_t count) {
    if (!m_device) return kInvalidInstanceBuffer;
    RetainedBuffer rb;
    const VkDeviceSize bytes = static_cast<VkDeviceSize>(std::max<size_t>(count, 1) *
                                                         sizeof(QuadInstance));
    if (!createBuffer(bytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, rb.buffer)) {
        destroyBuffer(rb.buffer);
        return kInvalidInstanceBuffer;
    }
    if (data) std::memcpy(rb.buffer.mapped, data, count * sizeof(QuadInstance));
    rb.count = data ? count : 0;
    for (size_t i = 0; i < m_retained.size(); ++i) {
        if (!m_retained[i].buffer.buffer) {
            m_retained[i] = rb;
            return static_cast<InstanceBufferHandle>(i + 1);
        }
    }
    m_retained.push_back(rb);
    return static_cast<InstanceBufferHandle>(m_retained.size());
}

void VulkanDevice::updateInstanceBuffer(InstanceBufferHandle buffer, const QuadInstance* data,
                                        size_t count) {
    if (buffer == kInvalidInstanceBuffer || buffer > m_retained.size()) return;
    RetainedBuffer& rb = m_retained[buffer - 1];
    if (!rb.buffer.buffer) return;
    Buffer fresh{};
    const VkDeviceSize bytes = static_cast<VkDeviceSize>(std::max<size_t>(count, 1) *
                                                         sizeof(QuadInstance));
    if (!createBuffer(bytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, fresh)) {
        destroyBuffer(fresh);
        return;
    }
    if (data) std::memcpy(fresh.mapped, data, count * sizeof(QuadInstance));
    deferDestroy(rb.buffer);
    rb.buffer = fresh;
    rb.count = data ? count : 0;
}

void VulkanDevice::destroyInstanceBuffer(InstanceBufferHandle buffer) {
    if (buffer == kInvalidInstanceBuffer || buffer > m_retained.size()) return;
    RetainedBuffer& rb = m_retained[buffer - 1];
    deferDestroy(rb.buffer);
    rb = RetainedBuffer{};
}

void VulkanDevice::submitRetained(const RetainedDrawDesc& desc) {
    if (!m_frameActive || desc.buffer == kInvalidInstanceBuffer ||
        desc.buffer > m_retained.size())
        return;
    const RetainedBuffer& rb = m_retained[desc.buffer - 1];
    if (!rb.buffer.buffer || desc.count == 0 || desc.first >= rb.count) return;
    ensureRendering();
    if (!m_renderingActive) return;
    const size_t count = std::min(desc.count, rb.count - desc.first);
    drawInstances(rb.buffer.buffer,
                  static_cast<VkDeviceSize>(desc.first * sizeof(QuadInstance)), count,
                  desc.textures, desc.textureCount, desc.samplers, desc.blend,
                  desc.viewProjection, desc.lighting, desc.lightingRevision, desc.shader);
}

// ═══════════════════════════════════════════════════════════════════════════
//  Geri okuma
// ═══════════════════════════════════════════════════════════════════════════
bool VulkanDevice::readRenderTarget(RenderTargetHandle target,
                                    std::vector<unsigned char>& outRGBA,
                                    int& outWidth, int& outHeight) {
    if (!m_device) return false;

    VkImage image = VK_NULL_HANDLE;
    VkImageLayout current = VK_IMAGE_LAYOUT_UNDEFINED;
    VkFormat format = VK_FORMAT_R8G8B8A8_UNORM;
    int w = 0, h = 0;

    if (target == kDefaultRenderTarget) {
        if (m_swapchainImages.empty()) return false;
        image = m_swapchainImages[m_imageIndex];
        current = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        format = m_swapchainFormat;
        w = static_cast<int>(m_swapchainExtent.width);
        h = static_cast<int>(m_swapchainExtent.height);
    } else {
        Texture* tex = lookupTexture(renderTargetTexture(target));
        if (!tex) return false;
        image = tex->image;
        current = tex->layout;
        format = tex->format;
        w = tex->width;
        h = tex->height;
    }
    if (w <= 0 || h <= 0) return false;
    // Geri okuma 8 bitlik hedefler içindir (HDR ara hedefler okunmaz).
    if (format == VK_FORMAT_R16G16B16A16_SFLOAT) return false;

    // Önceki kareye ait GPU işi bitmiş olmalı.
    vkDeviceWaitIdle(m_device);

    Buffer staging{};
    const VkDeviceSize bytes = static_cast<VkDeviceSize>(w) * h * 4;
    if (!createBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, staging))
        return false;

    VkCommandBuffer cmd = beginOneShot();
    transitionImage(cmd, image, current, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkBufferImageCopy copy{};
    copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    copy.imageSubresource.layerCount = 1;
    copy.imageExtent = {static_cast<uint32_t>(w), static_cast<uint32_t>(h), 1};
    vkCmdCopyImageToBuffer(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           staging.buffer, 1, &copy);
    transitionImage(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, current);
    endOneShot(cmd);

    // Swapchain'de shader Y'yi çevirir; satır 0 üsttür → ters kopyala.
    convertReadback(static_cast<const uint8_t*>(staging.mapped), w, h, format,
                    /*flipRows=*/target == kDefaultRenderTarget, outRGBA);
    destroyBuffer(staging);
    outWidth = w;
    outHeight = h;
    return true;
}

// RHI sözleşmesi: satır 0 = ALT satır (GL düzeni). Offscreen hedefte Y
// çevrilmediği için satır düzeni zaten GL ile aynıdır (düz kopya); swapchain
// görüntüsünde flipRows. BGRA biçimde kırmızı/mavi yer değiştirir.
void VulkanDevice::convertReadback(const uint8_t* src, int w, int h, VkFormat format,
                                   bool flipRows, std::vector<unsigned char>& out) {
    out.resize(static_cast<size_t>(w) * h * 4);
    const size_t rowBytes = static_cast<size_t>(w) * 4;
    const bool swapRB = (format == VK_FORMAT_B8G8R8A8_UNORM ||
                         format == VK_FORMAT_B8G8R8A8_SRGB);
    for (int y = 0; y < h; ++y) {
        const int srcRow = flipRows ? (h - 1 - y) : y;
        const uint8_t* s = src + static_cast<size_t>(srcRow) * rowBytes;
        uint8_t* d = out.data() + static_cast<size_t>(y) * rowBytes;
        if (!swapRB) {
            std::memcpy(d, s, rowBytes);
        } else {
            for (int x = 0; x < w; ++x) {
                d[x * 4 + 0] = s[x * 4 + 2];
                d[x * 4 + 1] = s[x * 4 + 1];
                d[x * 4 + 2] = s[x * 4 + 0];
                d[x * 4 + 3] = s[x * 4 + 3];
            }
        }
    }
}

// ═══════════════════════════════════════════════════════════════════════════
//  Yerel erişim (editörün arayüz arka ucu)
// ═══════════════════════════════════════════════════════════════════════════
NativeDeviceInfo VulkanDevice::nativeInfo() const {
    NativeDeviceInfo info;
    info.backend = RenderBackend::Vulkan;
    info.window = m_window;
    info.instance = m_instance;
    info.physicalDevice = m_physicalDevice;
    info.device = m_device;
    info.queue = m_queue;
    info.queueFamily = m_queueFamily;
    info.backbufferFormat = static_cast<std::uint32_t>(m_swapchainFormat);
    info.imageCount = static_cast<std::uint32_t>(m_swapchainImages.size());
    return info;
}

bool VulkanDevice::beginNativePass(NativePass& out) {
    if (!m_frameActive) return false;
    ensureRendering();
    if (!m_renderingActive) return false;
    out.commandBuffer = m_cmd;
    return true;
}

void VulkanDevice::nativeStateChanged() {
    // Dış kod aynı komut tamponuna kendi pipeline'ını, set'lerini, buffer'larını
    // ve viewport/scissor'ını yazdı: izi sıfırla, dinamik durumu geri yükle.
    resetBindingState();
    if (m_frameActive && m_cmd) {
        vkCmdSetViewport(m_cmd, 0, 1, &m_viewport);
        vkCmdSetScissor(m_cmd, 0, 1, &m_scissor);
    }
}

bool VulkanDevice::nativeTexture(TextureHandle texture, NativeTexture& out) const {
    const Texture* tex = lookupTexture(texture);
    if (!tex || !tex->view) return false;
    out = NativeTexture{};
    out.handle = reinterpret_cast<std::uint64_t>(tex->view);
    out.sampler = tex->sampler;
    out.layout = static_cast<std::uint32_t>(VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    return true;
}

