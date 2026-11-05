#include "RHI/VulkanDevice.h"
#include "RHI/ScissorBounds.h"
#include "RHI/TextureBounds.h"
#include "RHI/BufferBounds.h"
#include "RHI/GpuCulling.h"
#include "RHI/TiledLights.h"
#include "RHI/shaders/cull_comp.spv.h"
#include "RHI/shaders/bloom_comp.spv.h"
#include "Core/Log.h"
#include "RHI/shaders/batch_vert.spv.h"
#include "RHI/shaders/sprite_vert.spv.h"
#include "RHI/shaders/sprite_flat_vert.spv.h"
#include "RHI/shaders/sprite_flat_frag.spv.h"
#include "RHI/shaders/sprite_packed_vert.spv.h"
#include "RHI/shaders/sprite_packed_frag.spv.h"
#include "RHI/shaders/solid_sprite_vert.spv.h"
#include "RHI/shaders/solid_sprite_frag.spv.h"
#include "RHI/shaders/sprite_pull_flat_vert.spv.h"
#include "RHI/shaders/sprite_pull_packed_vert.spv.h"
#include "RHI/shaders/sprite_pull_vert.spv.h"
#include "RHI/shaders/sprite_pull_io_vert.spv.h"
#include "RHI/shaders/batch_frag.spv.h"
#include "RHI/shaders/batch_half_frag.spv.h"
#include "RHI/shaders/indexed_frag.spv.h"
#include "RHI/shaders/indexed_half_frag.spv.h"
#include "RHI/shaders/post_vert.spv.h"
#include "RHI/shaders/post_frag.spv.h"
#include "RHI/shaders/mesh_vert.spv.h"
#include "RHI/shaders/batch_io_vert.spv.h"
#include "RHI/shaders/sprite_io_vert.spv.h"
#include "RHI/shaders/mesh_io_vert.spv.h"
#include "RHI/shaders/batch_io_frag.spv.h"
#include "RHI/shaders/batch_io_half_frag.spv.h"
#include "RHI/shaders/indexed_io_frag.spv.h"
#include "RHI/shaders/indexed_io_half_frag.spv.h"

#include <SDL2/SDL.h>
#include <SDL2/SDL_vulkan.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <iterator>
#include <new>
#include <utility>
#if defined(__APPLE__) && __has_include(<MoltenVK/mvk_private_api.h>)
#include <MoltenVK/mvk_private_api.h>
#define MYENGINE_MVK_DIAGNOSTICS 1
#include <dlfcn.h>
#include <mach-o/dyld.h>
#endif

namespace {

#if defined(VK_KHR_swapchain_maintenance1)
#define MYENGINE_PRESENT_FENCES 1
using PresentMaintenanceFeatures=VkPhysicalDeviceSwapchainMaintenance1FeaturesKHR;
using PresentFenceInfo=VkSwapchainPresentFenceInfoKHR;
constexpr auto kPresentMaintenanceType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SWAPCHAIN_MAINTENANCE_1_FEATURES_KHR;
constexpr auto kPresentFenceType=VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_FENCE_INFO_KHR;
#elif defined(VK_EXT_swapchain_maintenance1)
#define MYENGINE_PRESENT_FENCES 1
using PresentMaintenanceFeatures=VkPhysicalDeviceSwapchainMaintenance1FeaturesEXT;
using PresentFenceInfo=VkSwapchainPresentFenceInfoEXT;
constexpr auto kPresentMaintenanceType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SWAPCHAIN_MAINTENANCE_1_FEATURES_EXT;
constexpr auto kPresentFenceType=VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_FENCE_INFO_EXT;
#endif

// Count/data can race with WSI changes. Never use an incomplete enumeration
// as a fully populated image/format array; retry with fresh capacity.
template<class T,class Query> VkResult enumerateVulkan(std::vector<T>& values,Query query) {
    for(unsigned attempt=0;attempt<4;++attempt) {
        uint32_t count=0;auto result=query(&count,nullptr);
        if(result!=VK_SUCCESS) return result;
        if(!count) return VK_ERROR_INITIALIZATION_FAILED;
        values.resize(count);result=query(&count,values.data());
        if(result==VK_INCOMPLETE) continue;
        if(result!=VK_SUCCESS) return result;
        values.resize(count);return count?VK_SUCCESS:VK_ERROR_INITIALIZATION_FAILED;
    }
    return VK_INCOMPLETE;
}

bool presentEnqueued(VkResult result) {
    // WSI rejection still queues semaphore waits and presentation fences.
    // Allocation failure leaves them untouched; waiting that fence would hang.
    switch(result) {
    case VK_SUCCESS:case VK_SUBOPTIMAL_KHR:case VK_ERROR_OUT_OF_DATE_KHR:case VK_ERROR_SURFACE_LOST_KHR:return true;
#if defined(VK_EXT_full_screen_exclusive)
    case VK_ERROR_FULL_SCREEN_EXCLUSIVE_MODE_LOST_EXT:return true;
#endif
#if defined(VK_EXT_present_timing)
    case VK_ERROR_PRESENT_TIMING_QUEUE_FULL_EXT:return true;
#endif
    default:return false;
    }
}

template<class F> class ScopeExit {
public:
    explicit ScopeExit(F action):m_action(std::move(action)) {}
    ScopeExit(const ScopeExit&)=delete;
    ~ScopeExit() noexcept {if(m_active) m_action();}
    void release() noexcept {m_active=false;}
private:
    F m_action;
    bool m_active=true;
};
template<class F> ScopeExit(F)->ScopeExit<F>;

// Deterministic, opt-in driver failure injection. It fails BEFORE calling the
// native function, so an injected allocation failure cannot leak a live handle.
template<class F> VkResult vkAttempt(const char* operation,F action) {
    const char* failure=std::getenv("MYENGINE_VK_FAIL");
    if(failure && std::strcmp(failure,operation)==0) return VK_ERROR_OUT_OF_HOST_MEMORY;
    return action();
}
void metadataAttempt(const char* operation) {
    const char* failure=std::getenv("MYENGINE_VK_FAIL");
    if(failure && std::strcmp(failure,operation)==0) throw std::bad_alloc();
}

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
VKAPI_ATTR VkBool32 VKAPI_CALL VulkanDevice::validationMessage(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
    VkDebugUtilsMessageTypeFlagsEXT, const VkDebugUtilsMessengerCallbackDataEXT* data, void* owner) {
    if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
        static_cast<VulkanDevice*>(owner)->deviceError();
        LOG_ERROR("Vulkan validation: " << data->pMessage);
    } else LOG_WARN("Vulkan validation: " << data->pMessage);
    return VK_FALSE;
}

void VulkanDevice::destroyDebugMessenger() {
    if (!m_debugMessenger) return;
    auto destroy = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(m_instance, "vkDestroyDebugUtilsMessengerEXT"));
    if (destroy) destroy(m_instance, m_debugMessenger, nullptr);
    m_debugMessenger = VK_NULL_HANDLE;
}

bool VulkanDevice::createInstance() {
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
#if defined(MYENGINE_PRESENT_FENCES)
    const auto addExtension=[&](const char* name) {
        if(std::none_of(extensions.begin(),extensions.end(),[&](const char* value){return std::strcmp(name,value)==0;})) extensions.push_back(name);
    };
    if(hasExtension(available,VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME)) {
#if defined(VK_KHR_surface_maintenance1)
        if(hasExtension(available,VK_KHR_SURFACE_MAINTENANCE_1_EXTENSION_NAME)) {
            addExtension(VK_KHR_SURFACE_MAINTENANCE_1_EXTENSION_NAME);m_surfaceMaintenanceKhr=true;
        }
#endif
#if defined(VK_EXT_surface_maintenance1)
        if(hasExtension(available,VK_EXT_SURFACE_MAINTENANCE_1_EXTENSION_NAME)) {
            addExtension(VK_EXT_SURFACE_MAINTENANCE_1_EXTENSION_NAME);m_surfaceMaintenanceExt=true;
        }
#endif
        if(m_surfaceMaintenanceExt || m_surfaceMaintenanceKhr) addExtension(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME);
    }
#endif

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
            LOG_ERROR("Vulkan: istenen doğrulama katmanı bulunamadı.");
            return false;
        }
    }

    VkDebugUtilsMessengerCreateInfoEXT debug{};
    debug.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
    debug.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    debug.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    debug.pfnUserCallback = validationMessage; debug.pUserData = this;
    if (m_validation) {
        if (!hasExtension(available, VK_EXT_DEBUG_UTILS_EXTENSION_NAME)) { LOG_ERROR("VK_EXT_debug_utils unavailable"); return false; }
        extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    }
    const void* instanceChain=m_validation?&debug:nullptr;
#if defined(__APPLE__) && defined(VK_EXT_layer_settings)
    // Per-instance settings avoid process-global environment mutations. Driver
    // mode leaves MoltenVK settings to the caller; classic/indexed are explicit
    // descriptor tiers with truthful capability queries and ordinary fallbacks.
    VkBool32 argumentBuffers=VK_TRUE;
    VkLayerSettingEXT descriptorSetting{};
    VkLayerSettingsCreateInfoEXT settings{};
    const char* descriptorMode=std::getenv("MYENGINE_VK_DESCRIPTOR_MODE");
    if(descriptorMode && (std::strcmp(descriptorMode,"classic")==0 || std::strcmp(descriptorMode,"indexed")==0)) {
        if(hasExtension(available,VK_EXT_LAYER_SETTINGS_EXTENSION_NAME)) {
            argumentBuffers=std::strcmp(descriptorMode,"indexed")==0?VK_TRUE:VK_FALSE;
            descriptorSetting.pLayerName="MoltenVK";
            descriptorSetting.pSettingName="MVK_CONFIG_USE_METAL_ARGUMENT_BUFFERS";
            descriptorSetting.type=VK_LAYER_SETTING_TYPE_BOOL32_EXT;
            descriptorSetting.valueCount=1;descriptorSetting.pValues=&argumentBuffers;
            settings.sType=VK_STRUCTURE_TYPE_LAYER_SETTINGS_CREATE_INFO_EXT;
            settings.pNext=instanceChain;settings.settingCount=1;settings.pSettings=&descriptorSetting;
            instanceChain=&settings;extensions.push_back(VK_EXT_LAYER_SETTINGS_EXTENSION_NAME);
            m_argumentBuffersOverride=argumentBuffers?1:0;
            LOG_INFO("Vulkan instance descriptor tier: " << descriptorMode << " (VK_EXT_layer_settings)");
        } else LOG_WARN("Vulkan descriptor tier request unavailable: VK_EXT_layer_settings is not advertised");
    } else if(descriptorMode && std::strcmp(descriptorMode,"driver")!=0)
        LOG_WARN("Ignoring MYENGINE_VK_DESCRIPTOR_MODE: expected driver/classic/indexed");
#endif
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
    ci.pNext = instanceChain;
    ci.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
    ci.ppEnabledExtensionNames = extensions.data();
    ci.enabledLayerCount = static_cast<uint32_t>(layers.size());
    ci.ppEnabledLayerNames = layers.empty() ? nullptr : layers.data();

    if (!vkOk(vkCreateInstance(&ci, nullptr, &m_instance), "vkCreateInstance")) return false;
    if (m_validation) {
        auto create = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(m_instance, "vkCreateDebugUtilsMessengerEXT"));
        if (!create || !vkOk(create(m_instance, &debug, nullptr, &m_debugMessenger), "debug messenger")) return false;
    }
    return !hasDeviceError();
}

bool VulkanDevice::createSurface() {
    if (!SDL_Vulkan_CreateSurface(m_window, m_instance, &m_surface)) {
        LOG_ERROR("SDL_Vulkan_CreateSurface: " << SDL_GetError());
        return false;
    }
    return true;
}

bool VulkanDevice::pickPhysicalDevice() {
    std::vector<VkPhysicalDevice> devices;
    if(!vkOk(enumerateVulkan(devices,[&](uint32_t* count,VkPhysicalDevice* values){
        return vkEnumeratePhysicalDevices(m_instance,count,values);}),"physical device enumeration")) return false;

    int bestScore = -1;
    for (VkPhysicalDevice dev : devices) {
        VkPhysicalDeviceProperties props{};vkGetPhysicalDeviceProperties(dev,&props);
        if(props.apiVersion<VK_API_VERSION_1_3) continue;
        // Grafik + sunum yapabilen bir kuyruk ailesi şart.
        uint32_t qCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(dev, &qCount, nullptr);
        std::vector<VkQueueFamilyProperties> families(qCount);
        vkGetPhysicalDeviceQueueFamilyProperties(dev, &qCount, families.data());

        uint32_t chosen = UINT32_MAX;
        for (uint32_t i = 0; i < qCount; ++i) {
            if (!(families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)) continue;
            VkBool32 present = VK_FALSE;
            if(!vkOk(vkGetPhysicalDeviceSurfaceSupportKHR(dev,i,m_surface,&present),"surface queue support")) continue;
            if (present) { chosen = i; break; }
        }
        if (chosen == UINT32_MAX) continue;

        // Dynamic rendering desteği zorunlu.
        VkPhysicalDeviceDynamicRenderingFeatures dyn{};
        dyn.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES;
        VkPhysicalDeviceShaderFloat16Int8Features half{};
        half.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES;
        dyn.pNext = &half;
        VkPhysicalDeviceDescriptorIndexingFeatures indexed{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES};
        VkPhysicalDevice16BitStorageFeatures io16{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES};
        half.pNext=&io16;io16.pNext=&indexed;
        VkPhysicalDeviceSynchronization2Features sync2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES};
        indexed.pNext=&sync2;
#if defined(MYENGINE_PRESENT_FENCES)
        std::vector<VkExtensionProperties> deviceExtensions;
        if(!vkOk(enumerateVulkan(deviceExtensions,[&](uint32_t* size,VkExtensionProperties* values){
            return vkEnumerateDeviceExtensionProperties(dev,nullptr,size,values);}),"device extension enumeration")) continue;
        std::uint8_t presentMode=0;
#if defined(VK_EXT_swapchain_maintenance1)
        if(m_surfaceMaintenanceExt && hasExtension(deviceExtensions,VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME)) presentMode=1;
#endif
#if defined(VK_KHR_swapchain_maintenance1)
        if(m_surfaceMaintenanceKhr && hasExtension(deviceExtensions,VK_KHR_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME)) presentMode=2;
#endif
        if(const char* disabled=std::getenv("MYENGINE_VK_NO_PRESENT_FENCES")) {
            if(std::strcmp(disabled,"1")==0) presentMode=0;
            else if(std::strcmp(disabled,"0")!=0) LOG_WARN("Ignoring MYENGINE_VK_NO_PRESENT_FENCES: expected 0/1");
        }
        PresentMaintenanceFeatures presentMaintenance{};presentMaintenance.sType=kPresentMaintenanceType;
        if(presentMode) sync2.pNext=&presentMaintenance;
#endif
        VkPhysicalDeviceFeatures2 feats{};
        feats.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        feats.pNext = &dyn;
        vkGetPhysicalDeviceFeatures2(dev, &feats);
        if (!dyn.dynamicRendering) continue;

        VkPhysicalDeviceDescriptorIndexingProperties indexingLimits{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_PROPERTIES};
        VkPhysicalDeviceMaintenance3Properties allocationLimits{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_3_PROPERTIES};
        indexingLimits.pNext=&allocationLimits;
        VkPhysicalDeviceProperties2 props2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
        props2.pNext = &indexingLimits;
        vkGetPhysicalDeviceProperties2(dev,&props2);
        int score = 0;
        if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU)   score = 300;
        else if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) score = 200;
        else score = 100;

        if (score > bestScore) {
            bestScore = score;
            m_physicalDevice = dev;
#if defined(MYENGINE_PRESENT_FENCES)
            m_presentFenceMode=presentMaintenance.swapchainMaintenance1?presentMode:0;
#endif
            m_uboAlignment = std::max<VkDeviceSize>(props.limits.minUniformBufferOffsetAlignment, 16);
            m_queueFamily = chosen;
            m_computeSupported = (families[chosen].queueFlags & VK_QUEUE_COMPUTE_BIT) != 0 &&
                                 props.limits.maxComputeWorkGroupInvocations >= 256 && props.limits.maxComputeWorkGroupSize[0] >= 256;
            // LegacyColor requires exact image parity. Mixed alpha/mesh spans
            // expose 1/255 differences in the half-arithmetic variant, so it is
            // an explicit experiment rather than an automatic device tier.
            const char* halfMode=std::getenv("MYENGINE_VK_FLOAT16");
            m_float16 = half.shaderFloat16 && halfMode && std::strcmp(halfMode,"1")==0 && !std::getenv("MYENGINE_VK_NO_FLOAT16");
            const char* ioMode=std::getenv("MYENGINE_VK_HALF_IO");
            m_halfIO=m_float16 && io16.storageInputOutput16 && ioMode && ioMode[0]=='1';
            m_sync2=sync2.synchronization2 && !std::getenv("MYENGINE_VK_NO_SYNC2");
            const bool ordinaryIndexed=props.limits.maxPerStageDescriptorSamplers>=IndexedTextures::Count &&
                props.limits.maxPerStageDescriptorSampledImages>=IndexedTextures::Count &&
                props.limits.maxDescriptorSetSamplers>=IndexedTextures::Count &&
                props.limits.maxDescriptorSetSampledImages>=IndexedTextures::Count &&
                props.limits.maxPerStageResources>=IndexedTextures::Count+1;
            const bool updateAfterBind=feats.features.shaderSampledImageArrayDynamicIndexing &&
                indexed.shaderSampledImageArrayNonUniformIndexing && indexed.descriptorBindingSampledImageUpdateAfterBind &&
                indexingLimits.maxPerStageDescriptorUpdateAfterBindSamplers >= IndexedTextures::Count &&
                indexingLimits.maxPerStageDescriptorUpdateAfterBindSampledImages >= IndexedTextures::Count &&
                indexingLimits.maxDescriptorSetUpdateAfterBindSamplers >= IndexedTextures::Count &&
                indexingLimits.maxDescriptorSetUpdateAfterBindSampledImages >= IndexedTextures::Count &&
                indexingLimits.maxPerStageUpdateAfterBindResources >= IndexedTextures::Count+1;
            const bool nonUniform=feats.features.shaderSampledImageArrayDynamicIndexing && indexed.shaderSampledImageArrayNonUniformIndexing;
            m_indexedSupported=nonUniform && (ordinaryIndexed || updateAfterBind);
            m_indexedUpdateAfterBind=m_indexedSupported && !ordinaryIndexed;
            if(const char* mode=std::getenv("MYENGINE_VK_INDEXED_MODE")) {
                if(std::strcmp(mode,"off")==0) m_indexedSupported=m_indexedUpdateAfterBind=false;
                else if(std::strcmp(mode,"uab")==0) {m_indexedSupported=updateAfterBind;m_indexedUpdateAfterBind=updateAfterBind;}
                else if(std::strcmp(mode,"immutable")==0) {m_indexedSupported=nonUniform && ordinaryIndexed;m_indexedUpdateAfterBind=false;}
            }
            LOG_INFO("Vulkan descriptor limits: ordinary=" << props.limits.maxPerStageDescriptorSamplers
                << "/" << props.limits.maxPerStageDescriptorSampledImages << ", update-after-bind="
                << indexingLimits.maxPerStageDescriptorUpdateAfterBindSamplers << "/"
                << indexingLimits.maxPerStageDescriptorUpdateAfterBindSampledImages);
            m_deviceLocalStreams=props.deviceType==VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
            if(const char* mode=std::getenv("MYENGINE_VK_DEVICE_LOCAL_STREAMS")) {
                if(mode[0]=='0' || mode[0]=='1') m_deviceLocalStreams=mode[0]=='1';
            }
            m_orderedSupported=props.limits.maxPerStageDescriptorStorageBuffers>=3 && props.limits.maxDescriptorSetStorageBuffers>=3;
            m_maxStorageBufferRange = props.limits.maxStorageBufferRange;
            m_maxTextureDimension=props.limits.maxImageDimension2D;
            m_maxTargetDimension=std::min({m_maxTextureDimension,props.limits.maxFramebufferWidth,props.limits.maxFramebufferHeight});
            m_storageBufferAlignment=std::max<VkDeviceSize>(props.limits.minStorageBufferOffsetAlignment,sizeof(QuadInstance));
            m_maxBufferAllocationSize=std::min<std::uint64_t>(allocationLimits.maxMemoryAllocationSize,std::numeric_limits<std::ptrdiff_t>::max());
            m_maxCullGroups=props.limits.maxComputeWorkGroupCount[0];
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

void VulkanDevice::logRuntimeConfiguration() {
    VkPhysicalDeviceDriverProperties driver{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
    VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};properties.pNext=&driver;
    vkGetPhysicalDeviceProperties2(m_physicalDevice,&properties);
    const auto api=properties.properties.apiVersion;
    m_pipelineConfigKey=std::string(driver.driverName)+"|"+driver.driverInfo+"|instance-arguments:"+std::to_string(m_argumentBuffersOverride);
    LOG_INFO("Vulkan runtime: api=" << VK_VERSION_MAJOR(api) << "." << VK_VERSION_MINOR(api) << "." << VK_VERSION_PATCH(api)
        << ", driver=" << driver.driverName << " " << driver.driverInfo << ", synchronization2=" << m_sync2
        << ", indexed=" << (m_indexedSupported?(m_indexedUpdateAfterBind?"update-after-bind256":"immutable256"):"off"));
#if MYENGINE_MVK_DIAGNOSTICS
    // The loader may return a generic physical-device trampoline for unknown
    // extension names. Resolve this GLOBAL diagnostic only in the already
    // loaded ICD image; never pass loader handles to private ICD device APIs.
    void* module=nullptr;
    for(std::uint32_t i=0;i<_dyld_image_count();++i) {
        const char* path=_dyld_get_image_name(i);
        if(path && (std::strstr(path,"libMoltenVK.dylib") || std::strstr(path,"MoltenVK.framework/"))) {
            module=dlopen(path,RTLD_NOW|RTLD_NOLOAD);if(module) break;
        }
    }
    ScopeExit closeModule([&]{if(module) dlclose(module);});
    const auto get=module?reinterpret_cast<PFN_vkGetMoltenVKConfigurationMVK>(dlsym(module,"vkGetMoltenVKConfigurationMVK")):nullptr;
    MVKConfiguration config{};size_t bytes=sizeof(config);
    if(get) {
        const auto result=get(VK_NULL_HANDLE,&config,&bytes);
        if((result==VK_SUCCESS || result==VK_INCOMPLETE) && bytes>=offsetof(MVKConfiguration,useMetalArgumentBuffers)+sizeof(config.useMetalArgumentBuffers)) {
            const std::uint32_t values[]={config.shaderConversionFlipVertexY,config.synchronousQueueSubmits,
                std::uint32_t(config.prefillMetalCommandBuffers),config.maxActiveMetalCommandBuffersPerQueue,
                std::uint32_t(config.fastMathEnabled),std::uint32_t(config.semaphoreSupportStyle),
                config.useCommandPooling,std::uint32_t(config.useMTLHeap),config.useMetalArgumentBuffers};
            for(auto value:values) m_pipelineConfigKey+="|"+std::to_string(value);
            LOG_INFO("MoltenVK global config: synchronousSubmits=" << config.synchronousQueueSubmits
                << ", prefill=" << config.prefillMetalCommandBuffers << ", argumentBuffers=" << config.useMetalArgumentBuffers
                << ", instanceArgumentBuffers=" << m_argumentBuffersOverride
                << ", devicePrefill=" << (m_indexedUpdateAfterBind?0:config.prefillMetalCommandBuffers));
            if(m_indexedUpdateAfterBind && config.prefillMetalCommandBuffers)
                LOG_WARN("MoltenVK prefill is ineffective while sampled-image update-after-bind is enabled");
            return;
        }
    }
    LOG_INFO("MoltenVK global configuration query unavailable; requested environment is not proof of effective configuration");
#endif
}

bool VulkanDevice::createLogicalDevice() {
    m_framesInFlight = resolveFrameDepth(3);
    m_readbacks.configure(readbackLimits());
    if(m_spriteColorMode && (m_float16 || m_halfIO)) {
        LOG_WARN("Vulkan sprite color experiment requires FP32 IO/arithmetic; keeping the requested half path");
        m_spriteColorMode=0;
    }
    if(m_solidSprites && (m_float16 || m_halfIO)) {
        LOG_WARN("Vulkan solid sprite experiment requires FP32 IO/arithmetic; keeping the requested half path");
        m_solidSprites=false;
    }
    if(const char* value=std::getenv("MYENGINE_VK_TIMESTAMP_INTERVAL")) {
        char* end=nullptr;const long interval=std::strtol(value,&end,10);
        if(end!=value && *end=='\0' && interval>=0 && interval<=1024) m_timestampInterval=static_cast<unsigned>(interval);
    }
    if (!gpuTimestampsEnabled()) m_timestampInterval = 0;
    uint32_t extCount = 0;
    vkEnumerateDeviceExtensionProperties(m_physicalDevice, nullptr, &extCount, nullptr);
    std::vector<VkExtensionProperties> available(extCount);
    vkEnumerateDeviceExtensionProperties(m_physicalDevice, nullptr, &extCount,
                                         available.data());

    std::vector<const char*> extensions{VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    // MoltenVK'da zorunludur: desteklenmeyen özellikleri bildiren alt küme.
    if (hasExtension(available, "VK_KHR_portability_subset"))
        extensions.push_back("VK_KHR_portability_subset");
#if defined(MYENGINE_PRESENT_FENCES)
    if(m_presentFenceMode) extensions.push_back(m_presentFenceMode==2?"VK_KHR_swapchain_maintenance1":"VK_EXT_swapchain_maintenance1");
#endif

    const float priority = 1.f;
    VkDeviceQueueCreateInfo qci{};
    qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qci.queueFamilyIndex = m_queueFamily;
    qci.queueCount = 1;
    qci.pQueuePriorities = &priority;

    VkPhysicalDeviceDynamicRenderingFeatures dyn{};
    dyn.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES;
    dyn.dynamicRendering = VK_TRUE;
    VkPhysicalDeviceShaderFloat16Int8Features half{};
    half.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES;
    half.shaderFloat16 = m_float16 ? VK_TRUE : VK_FALSE;
    dyn.pNext = &half;
    VkPhysicalDeviceDescriptorIndexingFeatures indexed{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES};
    indexed.shaderSampledImageArrayNonUniformIndexing = m_indexedSupported;
    indexed.descriptorBindingSampledImageUpdateAfterBind = m_indexedUpdateAfterBind;
    VkPhysicalDevice16BitStorageFeatures io16{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES};
    io16.storageInputOutput16=m_halfIO;
    half.pNext=&io16;io16.pNext=&indexed;
    VkPhysicalDeviceSynchronization2Features sync2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES};
    sync2.synchronization2=m_sync2;indexed.pNext=&sync2;
#if defined(MYENGINE_PRESENT_FENCES)
    PresentMaintenanceFeatures presentMaintenance{};presentMaintenance.sType=kPresentMaintenanceType;
    presentMaintenance.swapchainMaintenance1=m_presentFenceMode!=0;
    if(m_presentFenceMode) sync2.pNext=&presentMaintenance;
#endif

    VkPhysicalDeviceFeatures2 feats{};
    feats.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    feats.pNext = &dyn;
    feats.features.shaderSampledImageArrayDynamicIndexing = m_indexedSupported;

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
    m_queueTimeline.reset(resourceEpoch(),m_queueFamily);
    logRuntimeConfiguration();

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
        qi.queryCount = 2 * m_framesInFlight;
        if (vkCreateQueryPool(m_device, &qi, nullptr, &m_timestampPool) == VK_SUCCESS) {
            m_timestampPeriod = props.limits.timestampPeriod;
            m_timestampMask = validBits >= 64 ? ~0ull : ((1ull << validBits) - 1ull);
            m_timestampWritten.assign(m_framesInFlight, false);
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
    // Recreate drains and destroys the old chain first. Passing oldSwapchain
    // cannot provide rollback: Vulkan retires it even if creation fails.
    if(m_swapchain) return false;
    VkSwapchainKHR candidate=VK_NULL_HANDLE;
    std::vector<VkImage> images;
    std::vector<VkImageView> views;
    std::vector<VkSemaphore> semaphores;
    std::vector<VkFence> fences;
    std::vector<std::uint8_t> pending;
    ScopeExit rollback([&]{
        for(auto fence:fences) if(fence) vkDestroyFence(m_device,fence,nullptr);
        for(auto semaphore:semaphores) if(semaphore) vkDestroySemaphore(m_device,semaphore,nullptr);
        for(auto view:views) if(view) vkDestroyImageView(m_device,view,nullptr);
        if(candidate) vkDestroySwapchainKHR(m_device,candidate,nullptr);
    });
    try {
        VkSurfaceCapabilitiesKHR caps{};
        if(!vkOk(vkAttempt("swapchain.capabilities",[&]{return vkGetPhysicalDeviceSurfaceCapabilitiesKHR(m_physicalDevice,m_surface,&caps);}),"surface capabilities")) return false;
        if(!caps.currentExtent.width || !caps.currentExtent.height || !caps.maxImageExtent.width || !caps.maxImageExtent.height) return false;
        std::vector<VkSurfaceFormatKHR> formats;
        if(!vkOk(enumerateVulkan(formats,[&](uint32_t* count,VkSurfaceFormatKHR* data){
            return vkAttempt(data?"swapchain.formats":"swapchain.formats.count",[&]{return vkGetPhysicalDeviceSurfaceFormatsKHR(m_physicalDevice,m_surface,count,data);});}),"surface formats")) return false;
        VkSurfaceFormatKHR chosen{};bool found=false;
        for(const auto& format:formats) {
            if((format.format==VK_FORMAT_B8G8R8A8_UNORM || format.format==VK_FORMAT_R8G8B8A8_UNORM ||
                (formats.size()==1 && format.format==VK_FORMAT_UNDEFINED)) && format.colorSpace==VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
                chosen=format;if(chosen.format==VK_FORMAT_UNDEFINED) chosen.format=VK_FORMAT_B8G8R8A8_UNORM;
                found=true;break;
            }
        }
        if(!found) {LOG_ERROR("Vulkan surface lacks a supported RGBA8/BGRA8 UNORM format");return false;}
        std::vector<VkPresentModeKHR> modes;
        if(!vkOk(enumerateVulkan(modes,[&](uint32_t* count,VkPresentModeKHR* data){
            return vkAttempt(data?"swapchain.modes":"swapchain.modes.count",[&]{return vkGetPhysicalDeviceSurfacePresentModesKHR(m_physicalDevice,m_surface,count,data);});}),"surface present modes")) return false;
        VkPresentModeKHR mode=VK_PRESENT_MODE_FIFO_KHR;
        if(!vsync) {
            if(std::find(modes.begin(),modes.end(),VK_PRESENT_MODE_IMMEDIATE_KHR)!=modes.end()) mode=VK_PRESENT_MODE_IMMEDIATE_KHR;
            else if(std::find(modes.begin(),modes.end(),VK_PRESENT_MODE_MAILBOX_KHR)!=modes.end()) mode=VK_PRESENT_MODE_MAILBOX_KHR;
        }
        VkExtent2D extent=caps.currentExtent;
        if(extent.width==UINT32_MAX || extent.height==UINT32_MAX) {
            int width=0,height=0;SDL_Vulkan_GetDrawableSize(m_window,&width,&height);
            if(width<=0 || height<=0) return false;
            extent.width=std::clamp(static_cast<uint32_t>(width),caps.minImageExtent.width,caps.maxImageExtent.width);
            extent.height=std::clamp(static_cast<uint32_t>(height),caps.minImageExtent.height,caps.maxImageExtent.height);
        }
        if(caps.minImageCount==UINT32_MAX || !(caps.supportedUsageFlags&VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)) return false;
        uint32_t count=caps.minImageCount+1;
        if(caps.maxImageCount) count=std::min(count,caps.maxImageCount);
        VkCompositeAlphaFlagBitsKHR alpha=VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        bool alphaFound=false;
        for(auto value:{VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR,VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR})
            if(caps.supportedCompositeAlpha&value) {alpha=value;alphaFound=true;break;}
        if(!alphaFound) return false;
        const bool transferSource=(caps.supportedUsageFlags&VK_IMAGE_USAGE_TRANSFER_SRC_BIT)!=0;
        VkSwapchainCreateInfoKHR info{};info.sType=VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
        info.surface=m_surface;info.minImageCount=count;info.imageFormat=chosen.format;info.imageColorSpace=chosen.colorSpace;
        info.imageExtent=extent;info.imageArrayLayers=1;info.imageSharingMode=VK_SHARING_MODE_EXCLUSIVE;
        info.imageUsage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|(transferSource?VK_IMAGE_USAGE_TRANSFER_SRC_BIT:0);
        info.preTransform=caps.currentTransform;info.compositeAlpha=alpha;info.presentMode=mode;
        // Backbuffer capture is public API. A clipped swapchain permits
        // undefined pixels under occlusion even when copied before present.
        info.clipped=VK_FALSE;info.oldSwapchain=VK_NULL_HANDLE;
        if(!vkOk(vkAttempt("swapchain.create",[&]{return vkCreateSwapchainKHR(m_device,&info,nullptr,&candidate);}),"create swapchain")) return false;
        metadataAttempt("swapchain.metadata");
        if(!vkOk(enumerateVulkan(images,[&](uint32_t* size,VkImage* data){
            return vkAttempt(data?"swapchain.images":"swapchain.images.count",[&]{return vkGetSwapchainImagesKHR(m_device,candidate,size,data);});}),"swapchain images")) return false;
        views.resize(images.size());semaphores.resize(images.size());
        if(m_presentFenceMode) {fences.resize(images.size());pending.resize(images.size());}
        for(size_t index=0;index<images.size();++index) {
            VkImageViewCreateInfo view{};view.sType=VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            view.image=images[index];view.viewType=VK_IMAGE_VIEW_TYPE_2D;view.format=chosen.format;
            view.subresourceRange.aspectMask=VK_IMAGE_ASPECT_COLOR_BIT;view.subresourceRange.levelCount=1;view.subresourceRange.layerCount=1;
            if(!vkOk(vkAttempt(index==1?"swapchain.view.late":"swapchain.view",[&]{return vkCreateImageView(m_device,&view,nullptr,&views[index]);}),"swapchain view")) return false;
            VkSemaphoreCreateInfo semaphore{};semaphore.sType=VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
            if(!vkOk(vkAttempt(index==1?"swapchain.semaphore.late":"swapchain.semaphore",[&]{return vkCreateSemaphore(m_device,&semaphore,nullptr,&semaphores[index]);}),"present semaphore")) return false;
            if(m_presentFenceMode) {
                VkFenceCreateInfo fence{};fence.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
                if(!vkOk(vkAttempt(index==1?"swapchain.fence.late":"swapchain.fence",[&]{return vkCreateFence(m_device,&fence,nullptr,&fences[index]);}),"present fence")) return false;
            }
        }
        std::string name=mode==VK_PRESENT_MODE_IMMEDIATE_KHR?"immediate":mode==VK_PRESENT_MODE_MAILBOX_KHR?"mailbox":"fifo";
        if(!transferSource) LOG_WARN("Vulkan surface does not support backbuffer capture (TRANSFER_SRC)");
        metadataAttempt("swapchain.publish");
        // Publish only after every owned native object and metadata allocation
        // succeeds. Rollback never touches a previously published chain.
        m_swapchain=candidate;m_swapchainFormat=chosen.format;m_swapchainExtent=extent;
        m_swapchainImages.swap(images);m_swapchainViews.swap(views);m_renderFinished.swap(semaphores);
        m_presentFences.swap(fences);m_presentPending.swap(pending);m_presentationMode=std::move(name);
        m_swapchainTransferSource=transferSource;m_imageIndex=0;m_imageAcquired=false;m_acquireFailed=false;
        m_swapchainDirty=false;m_lastFrameNoImage=false;candidate=VK_NULL_HANDLE;rollback.release();
        return true;
    } catch(const std::bad_alloc&) {
        LOG_ERROR("Vulkan swapchain metadata allocation failed");return false;
    }
}

bool VulkanDevice::preparePresentFence() {
    if(!m_presentFenceMode) return true;
    const auto index=m_imageIndex;
    if(index>=m_presentFences.size() || index>=m_presentPending.size()) {deviceError();return false;}
    const auto fence=m_presentFences[index];
    if(m_presentPending[index]) {
        if(!vkOk(vkAttempt("present.wait",[&]{return vkWaitForFences(m_device,1,&fence,VK_TRUE,UINT64_MAX);}),"present fence recycle wait")) {deviceError();return false;}
        m_presentPending[index]=0;
    }
    if(!vkOk(vkAttempt("present.reset",[&]{return vkResetFences(m_device,1,&fence);}),"present fence reset")) {deviceError();return false;}
    return true;
}

bool VulkanDevice::waitPresentations() {
    for(size_t index=0;index<m_presentFences.size();++index) if(m_presentPending[index]) {
        // Not fault-injected: shutdown must still drain earlier real presents
        // after an injected frame error. Never wait a fence for an OOM reject.
        const auto fence=m_presentFences[index];
        if(!vkOk(vkWaitForFences(m_device,1,&fence,VK_TRUE,UINT64_MAX),"present lifetime wait")) {deviceError();return false;}
        m_presentPending[index]=0;
    }
    return true;
}

void VulkanDevice::destroySwapchain() {
    for(auto fence:m_presentFences) if(fence) vkDestroyFence(m_device,fence,nullptr);
    m_presentFences.clear();m_presentPending.clear();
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
    m_swapchainDirty=true;
    int width=0,height=0;SDL_Vulkan_GetDrawableSize(m_window,&width,&height);
    if(width<=0 || height<=0) return false;
    if(m_device && !vkOk(vkDeviceWaitIdle(m_device),"swapchain drain")) {deviceError();return false;}
    m_queueTimeline.complete(m_queueTimeline.latest());collectTransfers();
    if(!waitPresentations()) return false;
    destroySwapchain();
    return createSwapchain(m_vsync);
}

// ═══════════════════════════════════════════════════════════════════════════
//  Komut / senkronizasyon kaynakları
// ═══════════════════════════════════════════════════════════════════════════
bool VulkanDevice::createCommandResources() {
    VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pci.flags=VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;pci.queueFamilyIndex=m_queueFamily;
    if(!vkOk(vkCreateCommandPool(m_device,&pci,nullptr,&m_uploadPool),"upload command pool")) return false;
    m_commandBuffers.resize(m_framesInFlight);
    m_imageAvailable.resize(m_framesInFlight);
    m_inFlight.resize(m_framesInFlight);
    m_frames.clear();
    m_frames.resize(m_framesInFlight);

    for (uint32_t i = 0; i < m_framesInFlight; ++i) {
        if(!vkOk(vkCreateCommandPool(m_device,&pci,nullptr,&m_frames[i].commandPool),"frame command pool")) return false;
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ai.commandPool=m_frames[i].commandPool;ai.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;ai.commandBufferCount=1;
        if(!vkOk(vkAllocateCommandBuffers(m_device,&ai,&m_commandBuffers[i]),"frame command allocation")) return false;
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
        m_frames[i].descriptorPools.reserve(1);
        VkDescriptorPool pool = createBatchDescriptorPool();
        if (!pool) return false;
        m_frames[i].descriptorPools.push_back(pool);
    }
    return true;
}

VkDescriptorPool VulkanDevice::createBatchDescriptorPool() const {
    VkDescriptorPoolSize sizes[4]{};
    sizes[0].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    sizes[0].descriptorCount = kDescriptorSetsPerPool *
                               static_cast<uint32_t>(RHI::kMaxBatchTextures);
    sizes[1].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;   // aydınlatma blokları
    sizes[1].descriptorCount = 64;
    sizes[2].type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    sizes[2].descriptorCount = kDescriptorSetsPerPool * 4;
    sizes[3].type = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    sizes[3].descriptorCount = kDescriptorSetsPerPool * 4;
    VkDescriptorPoolCreateInfo dpi{};
    dpi.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    dpi.maxSets = kDescriptorSetsPerPool;
    dpi.poolSizeCount = 4;
    dpi.pPoolSizes = sizes;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    if (!vkOk(vkAttempt("descriptor.pool",[&]{return vkCreateDescriptorPool(m_device,&dpi,nullptr,&pool);}),
              "vkCreateDescriptorPool"))
        return VK_NULL_HANDLE;
    return pool;
}

// ═══════════════════════════════════════════════════════════════════════════
//  Pipeline kaynakları
// ═══════════════════════════════════════════════════════════════════════════
void VulkanDevice::createPipelineCache() {
    namespace fs = std::filesystem;
    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(m_physicalDevice, &props);
    fs::path directory;
    if (const char* path = std::getenv("MYENGINE_PIPELINE_CACHE_DIR"); path && *path) directory = fs::u8path(path);
    else if (char* path = SDL_GetPrefPath("MyEngine2D", "RenderCache")) { directory = fs::u8path(path); SDL_free(path); }
    std::uint64_t sourceHash = 1469598103934665603ull;
    auto hash = [&](const uint32_t* data, size_t bytes) {
        for (size_t i = 0; i < bytes / sizeof(uint32_t); ++i) { sourceHash ^= data[i]; sourceHash *= 1099511628211ull; }
    };
    hash(kIndexedFragSPIRV,sizeof(kIndexedFragSPIRV)); hash(kIndexedHalfFragSPIRV,sizeof(kIndexedHalfFragSPIRV));
    hash(kBatchIoVertSPIRV,sizeof(kBatchIoVertSPIRV));hash(kSpriteIoVertSPIRV,sizeof(kSpriteIoVertSPIRV));hash(kMeshIoVertSPIRV,sizeof(kMeshIoVertSPIRV));hash(kBatchIoFragSPIRV,sizeof(kBatchIoFragSPIRV));hash(kBatchIoHalfFragSPIRV,sizeof(kBatchIoHalfFragSPIRV));hash(kIndexedIoFragSPIRV,sizeof(kIndexedIoFragSPIRV));hash(kIndexedIoHalfFragSPIRV,sizeof(kIndexedIoHalfFragSPIRV));
    hash(kSpriteVertSPIRV,sizeof(kSpriteVertSPIRV));
    hash(kSpritePullVertSPIRV,sizeof(kSpritePullVertSPIRV));hash(kSpritePullIoVertSPIRV,sizeof(kSpritePullIoVertSPIRV));
    hash(kBloomCompSPIRV,sizeof(kBloomCompSPIRV));
    hash(kSpriteFlatVertSPIRV,sizeof(kSpriteFlatVertSPIRV));hash(kSpriteFlatFragSPIRV,sizeof(kSpriteFlatFragSPIRV));
    hash(kSpritePackedVertSPIRV,sizeof(kSpritePackedVertSPIRV));hash(kSpritePackedFragSPIRV,sizeof(kSpritePackedFragSPIRV));
    hash(kSpritePullFlatVertSPIRV,sizeof(kSpritePullFlatVertSPIRV));hash(kSpritePullPackedVertSPIRV,sizeof(kSpritePullPackedVertSPIRV));
    hash(kSolidSpriteVertSPIRV,sizeof(kSolidSpriteVertSPIRV));hash(kSolidSpriteFragSPIRV,sizeof(kSolidSpriteFragSPIRV));
    for(unsigned char byte:m_pipelineConfigKey) {sourceHash^=byte;sourceHash*=1099511628211ull;}
    const uint32_t features[]={15u,m_float16,m_halfIO,m_indexedSupported,m_indexedUpdateAfterBind,m_sync2,m_spriteColorMode,m_solidSprites};
    hash(features,sizeof(features));
    for(const char* option:{"MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS","MVK_CONFIG_PREFILL_METAL_COMMAND_BUFFERS","MVK_CONFIG_USE_METAL_ARGUMENT_BUFFERS","MVK_CONFIG_FAST_MATH_ENABLED"}) {
        if(const char* value=std::getenv(option)) while(*value) {sourceHash^=static_cast<unsigned char>(*value++);sourceHash*=1099511628211ull;}
        sourceHash^=0xff;sourceHash*=1099511628211ull;
    }
    hash(kBatchVertSPIRV, sizeof(kBatchVertSPIRV)); hash(kBatchFragSPIRV, sizeof(kBatchFragSPIRV));
    hash(kBatchHalfFragSPIRV, sizeof(kBatchHalfFragSPIRV));
    hash(kMeshVertSPIRV, sizeof(kMeshVertSPIRV)); hash(kPostVertSPIRV, sizeof(kPostVertSPIRV));
    hash(kPostFragSPIRV, sizeof(kPostFragSPIRV)); hash(kCullCompSPIRV, sizeof(kCullCompSPIRV));
    std::ostringstream name;
    name << std::hex << props.vendorID << '-' << props.deviceID << '-' << props.driverVersion << '-' << sourceHash << '-';
    for (auto byte : props.pipelineCacheUUID) { name.width(2); name.fill('0'); name << static_cast<unsigned>(byte); }
    name << ".vkcache";
    std::vector<char> data;
    std::error_code error;
    if (!directory.empty()) {
        fs::create_directories(directory, error);
        if (!error) {
            m_pipelineCachePath = (directory / name.str()).u8string();
            const auto bytes = fs::file_size(fs::u8path(m_pipelineCachePath), error);
            if (!error && bytes >= sizeof(VkPipelineCacheHeaderVersionOne) && bytes <= 32 * 1024 * 1024) {
                std::ifstream in(fs::u8path(m_pipelineCachePath), std::ios::binary);
                data.assign(std::istreambuf_iterator<char>(in), {});
                VkPipelineCacheHeaderVersionOne header{};
                if (data.size() >= sizeof(header)) std::memcpy(&header, data.data(), sizeof(header));
                if (in.bad() || header.headerSize < sizeof(header) || header.headerSize > data.size() ||
                    header.headerVersion != VK_PIPELINE_CACHE_HEADER_VERSION_ONE || header.vendorID != props.vendorID ||
                    header.deviceID != props.deviceID || std::memcmp(header.pipelineCacheUUID, props.pipelineCacheUUID, VK_UUID_SIZE) != 0)
                    data.clear();
            }
        }
    }
    VkPipelineCacheCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
    info.initialDataSize = data.size(); info.pInitialData = data.empty() ? nullptr : data.data();
    if (vkCreatePipelineCache(m_device, &info, nullptr, &m_pipelineCache) != VK_SUCCESS && !data.empty()) {
        info.initialDataSize = 0; info.pInitialData = nullptr;
        vkCreatePipelineCache(m_device, &info, nullptr, &m_pipelineCache);
    }
    // A cache is optional: a driver/cache failure cannot prevent rendering.
}

void VulkanDevice::savePipelineCache() {
    if (!m_pipelineCache || m_pipelineCachePath.empty()) return;
    size_t bytes = 0;
    if (vkGetPipelineCacheData(m_device, m_pipelineCache, &bytes, nullptr) != VK_SUCCESS || bytes > 32 * 1024 * 1024) return;
    std::vector<char> data(bytes);
    if (vkGetPipelineCacheData(m_device, m_pipelineCache, &bytes, data.data()) != VK_SUCCESS) return;
    namespace fs = std::filesystem;
    const fs::path target = fs::u8path(m_pipelineCachePath);
    const fs::path temporary = target.u8string() + "." + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".tmp";
    std::ofstream out(temporary, std::ios::binary);
    out.write(data.data(), static_cast<std::streamsize>(bytes)); out.close();
    std::error_code error;
    if (out) fs::rename(temporary, target, error);
    else error = std::make_error_code(std::errc::io_error);
    if (error) fs::remove(temporary, error);
}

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
    if (!createBuffer(sizeof(TiledLights::Block), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, m_unlitUniforms)) return false;
    const TiledLights::Block unlit{};
    std::memcpy(m_unlitUniforms.mapped, &unlit, sizeof(unlit));
    m_unlitPool = createBatchDescriptorPool();
    if (!m_unlitPool) return false;
    VkDescriptorSetAllocateInfo unlitAlloc{};
    unlitAlloc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    unlitAlloc.descriptorPool = m_unlitPool; unlitAlloc.descriptorSetCount = 1; unlitAlloc.pSetLayouts = &m_lightingSetLayout;
    if (!vkOk(vkAllocateDescriptorSets(m_device, &unlitAlloc, &m_unlitSet), "unlit descriptor")) return false;
    VkDescriptorBufferInfo unlitInfo{m_unlitUniforms.buffer,0,sizeof(TiledLights::Block)};
    VkWriteDescriptorSet unlitWrite{};
    unlitWrite.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    unlitWrite.dstSet = m_unlitSet; unlitWrite.dstBinding = 0; unlitWrite.descriptorCount = 1;
    unlitWrite.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC; unlitWrite.pBufferInfo = &unlitInfo;
    vkUpdateDescriptorSets(m_device,1,&unlitWrite,0,nullptr);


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

    if(m_indexedSupported) {
        VkDescriptorSetLayoutBinding indexedBinding{0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            static_cast<uint32_t>(IndexedTextures::Count),VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
        const VkDescriptorBindingFlags flags=m_indexedUpdateAfterBind?VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT:0;
        VkDescriptorSetLayoutBindingFlagsCreateInfo flagsInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO};
        flagsInfo.bindingCount=1; flagsInfo.pBindingFlags=&flags;
        VkDescriptorSetLayoutCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        info.pNext=&flagsInfo; info.flags=m_indexedUpdateAfterBind?VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT:0;
        info.bindingCount=1; info.pBindings=&indexedBinding;
        if(!vkOk(vkCreateDescriptorSetLayout(m_device,&info,nullptr,&m_indexedSetLayout),"indexed set layout")) return false;
        const VkDescriptorSetLayout layouts[]={m_indexedSetLayout,m_lightingSetLayout};
        pli.pSetLayouts=layouts;
        if(!vkOk(vkCreatePipelineLayout(m_device,&pli,nullptr,&m_indexedLayout),"indexed pipeline layout")) return false;
    }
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
    if(m_halfIO) {
        if(!makeModule(kBatchIoVertSPIRV,sizeof(kBatchIoVertSPIRV),m_ioVertModule) ||
           !makeModule(kMeshIoVertSPIRV,sizeof(kMeshIoVertSPIRV),m_ioMeshVertModule) ||
           !makeModule(kSpriteIoVertSPIRV,sizeof(kSpriteIoVertSPIRV),m_spriteVertModule) ||
           !makeModule(kBatchIoFragSPIRV,sizeof(kBatchIoFragSPIRV),m_fragModule) ||
           !makeModule(kBatchIoHalfFragSPIRV,sizeof(kBatchIoHalfFragSPIRV),m_halfFragModule)) return false;
        if(m_indexedSupported && (!makeModule(kIndexedIoFragSPIRV,sizeof(kIndexedIoFragSPIRV),m_indexedFrag) ||
           !makeModule(kIndexedIoHalfFragSPIRV,sizeof(kIndexedIoHalfFragSPIRV),m_indexedHalfFrag))) return false;
    } else {
        if(!makeModule(kSpriteVertSPIRV,sizeof(kSpriteVertSPIRV),m_spriteVertModule)) return false;
        if(!makeModule(kBatchFragSPIRV,sizeof(kBatchFragSPIRV),m_fragModule)) return false;
        if(m_float16 && !makeModule(kBatchHalfFragSPIRV,sizeof(kBatchHalfFragSPIRV),m_halfFragModule)) return false;
        if(m_indexedSupported) {
            if(!makeModule(kIndexedFragSPIRV,sizeof(kIndexedFragSPIRV),m_indexedFrag)) return false;
            if(m_float16 && !makeModule(kIndexedHalfFragSPIRV,sizeof(kIndexedHalfFragSPIRV),m_indexedHalfFrag)) return false;
        }
    }
    if(m_spriteColorMode) {
        const bool packed=m_spriteColorMode==2;
        if(!makeModule(packed?kSpritePackedVertSPIRV:kSpriteFlatVertSPIRV,
            packed?sizeof(kSpritePackedVertSPIRV):sizeof(kSpriteFlatVertSPIRV),m_spriteColorVert) ||
           !makeModule(packed?kSpritePackedFragSPIRV:kSpriteFlatFragSPIRV,
            packed?sizeof(kSpritePackedFragSPIRV):sizeof(kSpriteFlatFragSPIRV),m_spriteColorFrag)) return false;
    }
    if(m_solidSprites && (!makeModule(kSolidSpriteVertSPIRV,sizeof(kSolidSpriteVertSPIRV),m_solidSpriteVert) ||
        !makeModule(kSolidSpriteFragSPIRV,sizeof(kSolidSpriteFragSPIRV),m_solidSpriteFrag))) return false;
    if(!makeModule(kMeshVertSPIRV,sizeof(kMeshVertSPIRV),m_meshVertModule)) return false;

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
    if (shader == kDefaultShader || m_shaderSlots.index(shader) >= m_shaderModules.size()) return VK_NULL_HANDLE;
    return m_shaderModules[m_shaderSlots.index(shader)];
}

VkShaderModule VulkanDevice::vertexModuleFor(ShaderHandle shader, bool mesh) const {
    if (shader == kDefaultShader || m_shaderSlots.index(shader) >= m_vertexModules.size()) return VK_NULL_HANDLE;
    return m_vertexModules[m_shaderSlots.index(shader)][mesh ? 1 : 0];
}

VkPipeline VulkanDevice::pipelineFor(VkFormat format, BlendMode blendMode, ShaderHandle shader, std::uint8_t variant) {
    if (shader == kDefaultShader && variant) {
        for (const auto& p : m_fastPipelines)
            if (p.format == format && p.blend == blendMode && p.variant == variant) return p.pipeline;
        m_fastPipelines.reserve(m_fastPipelines.size()+1);
        const auto pipeline = createBatchPipeline(format, blendMode, false, m_halfFragModule ? m_halfFragModule : m_fragModule, VK_NULL_HANDLE, variant);
        if (pipeline) m_fastPipelines.push_back({format, blendMode, variant, pipeline});
        return pipeline;
    }
    for (const PipelineEntry& entry : m_pipelines)
        if (entry.format == format && entry.blend == blendMode && entry.shader == shader)
            return entry.pipeline;
    const VkShaderModule fragment = fragmentModuleFor(shader);
    if (shader != kDefaultShader && !fragment) return pipelineFor(format, blendMode);
    m_pipelines.reserve(m_pipelines.size()+1);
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
    m_meshPipelines.reserve(m_meshPipelines.size()+1);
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
ShaderHandle VulkanDevice::createShader(const ShaderDesc& desc,std::string& error) {
    if(!m_device || hasDeviceError() || !desc.spirv || !desc.spirvWords) {error="Vulkan için SPIR-V yok";return kDefaultShader;}
    VkShaderModule fragment=VK_NULL_HANDLE;std::array<VkShaderModule,2> vertex{};
    ScopeExit nativeRollback([&]{
        for(auto module:vertex) if(module) vkDestroyShaderModule(m_device,module,nullptr);
        if(fragment) vkDestroyShaderModule(m_device,fragment,nullptr);
    });
    try {
        VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        info.codeSize=desc.spirvWords*sizeof(std::uint32_t);info.pCode=desc.spirv;
        if(!vkOk(vkAttempt("shader.module",[&]{return vkCreateShaderModule(m_device,&info,nullptr,&fragment);}),"custom fragment")) {error="fragment oluşturulamadı";return kDefaultShader;}
        if(desc.hasVertex()) for(unsigned i=0;i<2;++i) {
            info.codeSize=desc.spirvVertexWords[i]*sizeof(std::uint32_t);info.pCode=desc.spirvVertex[i];
            if(!info.pCode || !info.codeSize || !vkOk(vkAttempt(i?"shader.vertex.mesh":"shader.vertex",[&]{return vkCreateShaderModule(m_device,&info,nullptr,&vertex[i]);}),"custom vertex")) {error="vertex oluşturulamadı";return kDefaultShader;}
        }
        size_t index=0;while(index<m_shaderModules.size() && m_shaderModules[index]) ++index;
        m_shaderModules.resize(std::max(m_shaderModules.size(),index+1),VK_NULL_HANDLE);
        m_vertexModules.resize(m_shaderModules.size());
        metadataAttempt("shader.metadata");
        const auto handle=m_shaderSlots.create(index);if(!handle) {error="shader handle sınırı";return kDefaultShader;}
        ScopeExit publicationRollback([&]{
            for(auto* list:{&m_pipelines,&m_meshPipelines}) {
                for(const auto& entry:*list) if(entry.shader==handle) vkDestroyPipeline(m_device,entry.pipeline,nullptr);
                list->erase(std::remove_if(list->begin(),list->end(),[&](const auto& entry){return entry.shader==handle;}),list->end());
            }
            m_shaderModules[index]=VK_NULL_HANDLE;m_vertexModules[index]={};m_shaderSlots.erase(handle);
        });
        m_shaderModules[index]=fragment;m_vertexModules[index]=vertex;
        if(!pipelineFor(m_swapchainFormat,BlendMode::Mix,handle)) {error="Vulkan pipeline oluşturulamadı";return kDefaultShader;}
        metadataAttempt("shader.mesh.metadata");
        if(!meshPipelineFor(m_swapchainFormat,BlendMode::Mix,handle)) {error="Vulkan mesh pipeline oluşturulamadı";return kDefaultShader;}
        publicationRollback.release();nativeRollback.release();return handle;
    } catch(const std::bad_alloc&) {error="shader metadata ayrılamadı";return kDefaultShader;}
}

void VulkanDevice::destroyShader(ShaderHandle shader) {
    if (shader == kDefaultShader || m_shaderSlots.index(shader) >= m_shaderModules.size() ||
        !m_shaderModules[m_shaderSlots.index(shader)])
        return;
    // Pin recorded uses separately from real submissions; no per-pipeline idle.
    size_t count=0;
    for(const auto* list:{&m_pipelines,&m_meshPipelines}) for(const auto& p:*list) count+=p.shader==shader;
    m_retiredPipelines.reserve(m_retiredPipelines.size()+count);
    auto drop = [&](std::vector<PipelineEntry>& list) {
        for (const PipelineEntry& e : list) {
            if (e.shader != shader) continue;
            m_retiredPipelines.push_back({e.pipeline,m_frameSerial,m_queueTimeline.latest()});
        }
        list.erase(std::remove_if(list.begin(), list.end(),
                                  [&](const PipelineEntry& e) { return e.shader == shader; }),
                   list.end());
    };
    drop(m_pipelines);
    drop(m_meshPipelines);
    // Modül yalnız pipeline kurarken gerekir; mevcut pipeline'ları etkilemez.
    vkDestroyShaderModule(m_device, m_shaderModules[m_shaderSlots.index(shader)], nullptr);
    m_shaderModules[m_shaderSlots.index(shader)] = VK_NULL_HANDLE;
    if (m_shaderSlots.index(shader) < m_vertexModules.size()) {
        for (VkShaderModule& v : m_vertexModules[m_shaderSlots.index(shader)]) {
            if (v) vkDestroyShaderModule(m_device, v, nullptr);
            v = VK_NULL_HANDLE;
        }
    }
    resetBindingState();
    m_shaderSlots.erase(shader);
}

// Batch (instanced quad) ya da mesh (üçgen listesi) pipeline'ı: fragment
// shader, set düzeni ve push constant ortak; köşe girdisi farklı.
VkPipeline VulkanDevice::createBatchPipeline(VkFormat format, BlendMode blendMode, bool mesh,
                                             VkShaderModule fragment, VkShaderModule vertex, std::uint8_t variant, bool sprite, VkPipelineLayout layout) {
    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    // Custom fragments retain their float32 vertex interface. Only matching
    // built-in stages opt into the queried 16-bit inter-stage contract.
    const bool colorSprite=sprite && m_spriteColorMode && fragment==m_spriteColorFrag;
    const bool solidSprite=sprite && m_solidSprites && fragment==m_solidSpriteFrag;
    const bool builtin=solidSprite || colorSprite || fragment==m_fragModule || fragment==m_halfFragModule || fragment==m_indexedFrag || fragment==m_indexedHalfFrag;
    const bool pulling=(variant&128u)!=0;
    variant&=127u;
    stages[0].module = pulling ? (colorSprite?m_spriteColorPull:m_pullVertModule) : vertex ? vertex : sprite ? (solidSprite?m_solidSpriteVert:colorSprite?m_spriteColorVert:m_spriteVertModule) :
        mesh ? (builtin && m_halfIO?m_ioMeshVertModule:m_meshVertModule) : (builtin && m_halfIO?m_ioVertModule:m_vertModule);
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragment;
    stages[1].pName = "main";
    const std::uint32_t constants[3] = {variant ? 1u : 0u, variant >= 2 && variant < 18 ? static_cast<std::uint32_t>(variant - 2) : 16u,variant==18?1u:0u};
    const VkSpecializationMapEntry entries[3] = {{0,0,4},{1,4,4},{2,8,4}};
    VkSpecializationInfo specialization{};
    specialization.mapEntryCount = 3; specialization.pMapEntries = entries;
    specialization.dataSize = sizeof(constants); specialization.pData = constants;
    if (variant && !solidSprite) stages[1].pSpecializationInfo = &specialization;
    if (variant && !solidSprite && !mesh && !vertex) stages[0].pSpecializationInfo = &specialization;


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

    VkVertexInputBindingDescription spriteBindings[2]={{0,32,VK_VERTEX_INPUT_RATE_INSTANCE},{1,32,VK_VERTEX_INPUT_RATE_INSTANCE}};
    if(sprite) {
        vertexInput.vertexAttributeDescriptionCount=5;
        vertexInput.vertexBindingDescriptionCount=2;
        vertexInput.pVertexBindingDescriptions=spriteBindings;
        attrs[0].offset=0; attrs[2].offset=16;
        attrs[1].binding=1; attrs[1].offset=20;
        attrs[3].binding=1; attrs[3].offset=0;
        if(solidSprite || (colorSprite && m_spriteColorMode==2)) attrs[4].format=VK_FORMAT_R32_UINT;
        for(uint32_t c=0;c<4;++c) { attrs[4+c].binding=1; attrs[4+c].offset=16; }
        if(solidSprite) {
            attrs[1]=attrs[2];attrs[2]=attrs[4];
            vertexInput.vertexAttributeDescriptionCount=3;
        }
    }

    if(pulling) {vertexInput.vertexAttributeDescriptionCount=0;vertexInput.vertexBindingDescriptionCount=0;}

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
    ci.layout = layout ? layout : m_pipelineLayout;
    ci.renderPass = VK_NULL_HANDLE;   // dynamic rendering

    ++m_frameCounters.pipelineCreations;
    VkPipeline pipeline = VK_NULL_HANDLE;
    if (!vkOk(vkAttempt("pipeline.create",[&]{return vkCreateGraphicsPipelines(m_device,m_pipelineCache,1,&ci,nullptr,&pipeline);}),
              "vkCreateGraphicsPipelines"))
        return VK_NULL_HANDLE;
    return pipeline;
}

VkPipeline VulkanDevice::postPipelineFor(VkFormat format,bool additive,PostPass pass,std::uint32_t features) {
    for (const PostPipelineEntry& entry : m_postPipelines)
        if (entry.format == format && entry.additive == additive && entry.pass==pass && entry.features==features) return entry.pipeline;

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = m_postVertModule;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = m_postFragModule;
    stages[1].pName = "main";
    const std::uint32_t values[2]={static_cast<std::uint32_t>(pass),features};
    const VkSpecializationMapEntry entries[2]={{7,0,4},{8,4,4}};
    VkSpecializationInfo specialization{2,entries,sizeof(values),values};
    stages[1].pSpecializationInfo=&specialization;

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

    m_postPipelines.reserve(m_postPipelines.size()+1);
    ++m_frameCounters.pipelineCreations;
    VkPipeline pipeline = VK_NULL_HANDLE;
    if (!vkOk(vkAttempt("pipeline.create",[&]{return vkCreateGraphicsPipelines(m_device,m_pipelineCache,1,&ci,nullptr,&pipeline);}),
              "vkCreateGraphicsPipelines(post)"))
        return VK_NULL_HANDLE;
    m_postPipelines.push_back({ format, additive, pass, features, pipeline });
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
    if (!vkOk(vkAttempt("sampler.create",[&]{return vkCreateSampler(m_device,&sci,nullptr,&m_samplers[index]);}),"vkCreateSampler")) {
        deviceError();return VK_NULL_HANDLE;
    }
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
                                VkMemoryPropertyFlags props, Buffer& out, bool allowPooling) const {
    if(!size || size>maxBufferBytes() || out.buffer || out.memory) return false;
    Buffer candidate{};
    ScopeExit rollback([&]{destroyBuffer(candidate);});
    try {
    metadataAttempt("buffer.metadata");
    ++m_frameCounters.bufferAllocations;
    VkBufferCreateInfo bi{};
    bi.sType=VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;bi.size=size;
    bi.usage=usage;bi.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
    if(!vkOk(vkAttempt("buffer.create",[&]{return vkCreateBuffer(m_device,&bi,nullptr,&candidate.buffer);}),"vkCreateBuffer")) return false;
    auto fail=[&] {destroyBuffer(candidate);return false;};
    VkMemoryDedicatedRequirements dedicated{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_REQUIREMENTS};
    VkMemoryRequirements2 requirements{VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2};requirements.pNext=&dedicated;
    VkBufferMemoryRequirementsInfo2 info{VK_STRUCTURE_TYPE_BUFFER_MEMORY_REQUIREMENTS_INFO_2};info.buffer=candidate.buffer;
    vkGetBufferMemoryRequirements2(m_device,&info,&requirements);
    const auto& req=requirements.memoryRequirements;
    if(req.size>maxBufferBytes()) return fail();
    auto type=findMemoryType(req.memoryTypeBits,props);
    if(type==UINT32_MAX) {LOG_ERROR("Vulkan: uygun bellek tipi bulunamadı.");return fail();}
    // Prefer zero-copy device-local host memory when the physical memory
    // capabilities expose it, rather than assuming all host heaps are equal.
    if((props&VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) && !m_deviceLocalStreams) {
        const auto local=findMemoryType(req.memoryTypeBits,props|VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if(local!=UINT32_MAX) type=local;
    }
    const VkDeviceSize pageSize=std::min<VkDeviceSize>(2u*1024u*1024u,maxBufferBytes());
    const bool pooled=allowPooling && m_bufferPooling && !dedicated.requiresDedicatedAllocation &&
        (props&VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) && (props&VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) && req.size<=pageSize;
    if(pooled) {
        size_t index=0;VkDeviceSize offset=BufferRanges::invalid;
        for(;index<m_bufferPages.size();++index) {
            auto& page=m_bufferPages[index];
            if(page.memory && page.type==type) {
                offset=page.ranges.allocate(req.size,req.alignment);
                if(offset!=BufferRanges::invalid) break;
            }
        }
        if(index<m_bufferPages.size()) ++m_frameCounters.bufferPoolHits;
        if(index==m_bufferPages.size()) {
            metadataAttempt("buffer.metadata");
            m_bufferPages.reserve(m_bufferPages.size()+1);
            BufferPage page;page.type=type;page.size=pageSize;page.ranges=BufferRanges(pageSize);
            offset=page.ranges.allocate(req.size,req.alignment);
            if(offset==BufferRanges::invalid) return fail();
            ScopeExit pageRollback([&]{
                if(page.mapped) vkUnmapMemory(m_device,page.memory);
                if(page.memory) vkFreeMemory(m_device,page.memory,nullptr);
            });
            VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            allocation.allocationSize=pageSize;allocation.memoryTypeIndex=type;
            if(!vkOk(vkAttempt("buffer.allocate",[&]{return vkAllocateMemory(m_device,&allocation,nullptr,&page.memory);}),"buffer page allocation")) return fail();
            if(!vkOk(vkAttempt("buffer.map",[&]{return vkMapMemory(m_device,page.memory,0,pageSize,0,&page.mapped);}),"buffer page map")) return fail();
            ++m_frameCounters.deviceMemoryAllocations;
            m_bufferReservedBytes+=pageSize;
            for(index=0;index<m_bufferPages.size() && m_bufferPages[index].memory;++index) {}
            if(index==m_bufferPages.size()) m_bufferPages.push_back(std::move(page));
            else m_bufferPages[index]=std::move(page);
            pageRollback.release();
        }
        auto& page=m_bufferPages[index];++page.live;
        candidate.page=static_cast<uint32_t>(index);candidate.allocationOffset=offset;candidate.allocationSize=req.size;
        candidate.memory=page.memory;candidate.mapped=static_cast<unsigned char*>(page.mapped)+offset;
        if(!vkOk(vkAttempt("buffer.bind",[&]{return vkBindBufferMemory(m_device,candidate.buffer,candidate.memory,offset);}),"bind pooled buffer")) return fail();
    } else {
        VkMemoryDedicatedAllocateInfo allocationTarget{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO};allocationTarget.buffer=candidate.buffer;
        VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocation.allocationSize=req.size;allocation.memoryTypeIndex=type;
        if(dedicated.requiresDedicatedAllocation) allocation.pNext=&allocationTarget;
        if(!vkOk(vkAttempt("buffer.allocate",[&]{return vkAllocateMemory(m_device,&allocation,nullptr,&candidate.memory);}),"vkAllocateMemory")) return fail();
        ++m_frameCounters.deviceMemoryAllocations;
        candidate.allocationSize=req.size;m_bufferReservedBytes+=req.size;
        if(!vkOk(vkAttempt("buffer.bind",[&]{return vkBindBufferMemory(m_device,candidate.buffer,candidate.memory,0);}),"vkBindBufferMemory")) return fail();
        if(props&VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)
            if(!vkOk(vkAttempt("buffer.map",[&]{return vkMapMemory(m_device,candidate.memory,0,size,0,&candidate.mapped);}),"vkMapMemory")) return fail();
    }
    candidate.size=size;
    candidate.bindingRevision=++m_bufferBindingRevision;
    out=candidate;rollback.release();return true;
    } catch(const std::bad_alloc&) {LOG_WARN("Vulkan: buffer metadata allocation failed");return false;}
}

void VulkanDevice::destroyBuffer(Buffer& buffer) const {
    if(buffer.buffer) vkDestroyBuffer(m_device,buffer.buffer,nullptr);
    if(buffer.page!=UINT32_MAX) {
        auto& page=m_bufferPages[buffer.page];
        if(!page.ranges.release(buffer.allocationOffset,buffer.allocationSize)) LOG_ERROR("Vulkan buffer pool: invalid release");
        --page.live;
        // Keep one empty page per memory type, bounding idle storage after churn.
        if(!page.live) for(size_t i=0;i<m_bufferPages.size();++i) {
            const auto& other=m_bufferPages[i];
            if(i!=buffer.page && other.memory && !other.live && other.type==page.type) {
                vkUnmapMemory(m_device,page.memory);vkFreeMemory(m_device,page.memory,nullptr);
                m_bufferReservedBytes-=page.size;page=BufferPage{};break;
            }
        }
    } else if(buffer.memory) {
        if(buffer.mapped) vkUnmapMemory(m_device,buffer.memory);
        vkFreeMemory(m_device,buffer.memory,nullptr);
        m_bufferReservedBytes-=buffer.allocationSize;
    }
    buffer=Buffer{};
}

VkCommandBuffer VulkanDevice::beginOneShot() {
    if(hasDeviceError()) return VK_NULL_HANDLE;
    collectTransfers();
    if(m_transfers.size()>=64) {
        auto& oldest=m_transfers.front();
        if(oldest.poisoned || !vkOk(vkWaitForFences(m_device,1,&oldest.fence,VK_TRUE,UINT64_MAX),"upload budget completion")) {deviceError();return VK_NULL_HANDLE;}
        m_queueTimeline.complete(oldest.completion);collectTransfers();
    }
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool=m_uploadPool;ai.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;ai.commandBufferCount=1;
    VkCommandBuffer cmd=VK_NULL_HANDLE;
    if(!vkOk(vkAttempt("command.allocate",[&]{return vkAllocateCommandBuffers(m_device,&ai,&cmd);}),"upload command allocation")) return VK_NULL_HANDLE;
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};bi.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if(!vkOk(vkAttempt("command.begin",[&]{return vkBeginCommandBuffer(cmd,&bi);}),"upload command begin")) {
        vkFreeCommandBuffers(m_device,m_uploadPool,1,&cmd);return VK_NULL_HANDLE;
    }
    return cmd;
}

void VulkanDevice::releaseTransfer(TransferJob& job) {
    if(job.command) vkFreeCommandBuffers(m_device,m_uploadPool,1,&job.command);
    if(job.fence) vkDestroyFence(m_device,job.fence,nullptr);
    destroyBuffer(job.staging);job={};
}

void VulkanDevice::collectTransfers(bool all) {
    for(auto it=m_transfers.begin();it!=m_transfers.end();) {
        auto& job=*it;
        if(!all && job.poisoned) {++it;continue;}
        const auto status=all || m_queueTimeline.ready(job.completion)?VK_SUCCESS:vkGetFenceStatus(m_device,job.fence);
        if(status==VK_NOT_READY) {++it;continue;}
        if(status!=VK_SUCCESS) {vkOk(status,"upload fence status");job.poisoned=true;deviceError();++it;continue;}
        m_queueTimeline.complete(job.completion);
        releaseTransfer(job);it=m_transfers.erase(it);
    }
}

bool VulkanDevice::endOneShot(VkCommandBuffer cmd,Buffer* staging,bool wait) {
    if(!cmd) return false;
    ScopeExit commandRollback([&]{vkFreeCommandBuffers(m_device,m_uploadPool,1,&cmd);});
    if(!vkOk(vkAttempt("command.end",[&]{return vkEndCommandBuffer(cmd);}),"upload command end")) return false;
    // Allocate the ownership node before submitting anything. All resources
    // remain owned even if the driver reports an uncertain submission failure.
    try {m_transfers.emplace_back();} catch(const std::bad_alloc&) {return false;}
    auto it=std::prev(m_transfers.end());auto& job=*it;
    ScopeExit jobRollback([&]{releaseTransfer(job);m_transfers.erase(it);});
    VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    if(!vkOk(vkAttempt("fence.create",[&]{return vkCreateFence(m_device,&fence,nullptr,&job.fence);}),"upload fence")) return false;
    job.command=cmd;commandRollback.release();
    if(staging) {job.staging=*staging;*staging={};}
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&job.command;
    const auto result=vkAttempt("queue.submit",[&]{return vkQueueSubmit(m_queue,1,&submit,job.fence);});
    if(!vkOk(result,"upload submit")) {
        job.poisoned=true;jobRollback.release();deviceError();return false;
    }
    job.completion=m_queueTimeline.submitted();
    ++m_frameCounters.queueSubmits;m_frameCounters.stagingBytes+=job.staging.size;
    jobRollback.release();
    // Explicit readback waits for this copy only. Uploads never drain the queue.
    if(wait) {
        if(!vkOk(vkWaitForFences(m_device,1,&job.fence,VK_TRUE,UINT64_MAX),"copy completion")) {
            job.poisoned=true;deviceError();return false;
        }
        m_queueTimeline.complete(job.completion);
        if(staging) {*staging=job.staging;job.staging={};}
        collectTransfers();
    }
    return true;
}

void VulkanDevice::imageBarriers(VkCommandBuffer cmd,VkPipelineStageFlags src,VkPipelineStageFlags dst,
                                  std::uint32_t count,const VkImageMemoryBarrier* barriers) const {
    if(!cmd || !count) return;
    m_frameCounters.imageBarriers+=count;
    for(std::uint32_t i=0;i<count;++i) m_frameCounters.layoutTransitions+=barriers[i].oldLayout!=barriers[i].newLayout;
    if(m_sync2) {
        // Call sites batch at most32 contiguous mip/image dependencies.
        std::array<VkImageMemoryBarrier2,32> converted{};
        for(std::uint32_t first=0;first<count;first+=converted.size()) {
            const auto used=std::min<std::uint32_t>(count-first,converted.size());
            for(std::uint32_t i=0;i<used;++i) {
                const auto& old=barriers[first+i];auto& b=converted[i];
                b={VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
                b.srcStageMask=src;b.dstStageMask=dst;b.srcAccessMask=old.srcAccessMask;b.dstAccessMask=old.dstAccessMask;
                b.oldLayout=old.oldLayout;b.newLayout=old.newLayout;
                b.srcQueueFamilyIndex=old.srcQueueFamilyIndex;b.dstQueueFamilyIndex=old.dstQueueFamilyIndex;
                b.image=old.image;b.subresourceRange=old.subresourceRange;
            }
            VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
            dependency.imageMemoryBarrierCount=used;dependency.pImageMemoryBarriers=converted.data();
            vkCmdPipelineBarrier2(cmd,&dependency);
        }
    } else vkCmdPipelineBarrier(cmd,src,dst,0,0,nullptr,0,nullptr,count,barriers);
}

void VulkanDevice::useTexture(VkCommandBuffer cmd,Texture& texture,VkImageLayout layout,
                               VkPipelineStageFlags stages,VkAccessFlags access,std::uint32_t firstMip,std::uint32_t count) {
    if(!cmd || firstMip>=texture.mipLevels) return;
    if(m_frameActive && cmd==m_cmd) texture.recordedFrame=m_frameSerial;
    if(!count) count=texture.mipLevels-firstMip;
    count=std::min(count,texture.mipLevels-firstMip);
    bool alreadyVisible=(access==VK_ACCESS_SHADER_READ_BIT);
    for(std::uint32_t i=firstMip;alreadyVisible && i<firstMip+count;++i) {
        const auto& state=texture.states[i];
        alreadyVisible=state.layout==layout && (!state.writerAccess || !(stages&~state.visibleStages));
    }
    if(alreadyVisible) {
        for(std::uint32_t i=firstMip;i<firstMip+count;++i) texture.states[i].readerStages|=stages;
        return;
    }
    std::array<VkImageMemoryBarrier,32> barriers{};std::uint32_t used=0;
    VkPipelineStageFlags sources=0;
    for(std::uint32_t i=firstMip;i<firstMip+count;++i) {
        const auto dependency=RHI::useVulkanImage(texture.states[i],layout,stages,access);
        if(!dependency.needed) continue;
        sources|=dependency.sourceStage;
        if(used && barriers[used-1].oldLayout==dependency.oldLayout &&
           barriers[used-1].srcAccessMask==dependency.sourceAccess &&
           barriers[used-1].subresourceRange.baseMipLevel+barriers[used-1].subresourceRange.levelCount==i) {
            ++barriers[used-1].subresourceRange.levelCount;continue;
        }
        auto& barrier=barriers[used++];barrier={VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        barrier.oldLayout=dependency.oldLayout;barrier.newLayout=layout;
        barrier.srcAccessMask=dependency.sourceAccess;barrier.dstAccessMask=access;
        barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        barrier.image=texture.image;barrier.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,i,1,0,1};
    }
    imageBarriers(cmd,sources,stages,used,barriers.data());
    texture.layout=texture.states[0].layout;
}

void VulkanDevice::hostReadBarrier(VkCommandBuffer cmd,const Buffer& buffer) const {
    VkBufferMemoryBarrier host{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
    host.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;host.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
    host.srcQueueFamilyIndex=host.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    host.buffer=buffer.buffer;host.size=VK_WHOLE_SIZE;
    vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,nullptr,1,&host,0,nullptr);
}

void VulkanDevice::transitionImage(VkCommandBuffer cmd, VkImage image,
                                   VkImageLayout from, VkImageLayout to,
                                   uint32_t mipLevels,VkPipelineStageFlags shaderStages) const {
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
        srcStage = shaderStages;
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
        dstStage = shaderStages;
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

    // An acquired swapchain image must wait at the semaphore wait stage even
    // when oldLayout is UNDEFINED (discarding contents does not remove WSI use).
    if (m_imageAcquired && m_imageIndex < m_swapchainImages.size() &&
        image == m_swapchainImages[m_imageIndex] && to == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL)
        srcStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    imageBarriers(cmd,srcStage,dstStage,1,&barrier);
}

// ═══════════════════════════════════════════════════════════════════════════
//  init / shutdown
// ═══════════════════════════════════════════════════════════════════════════
bool VulkanDevice::init(SDL_Window* window, bool vsync) {
    if(const char* solid=std::getenv("MYENGINE_VK_SOLID_SPRITES")) {
        if(std::strcmp(solid,"1")==0) m_solidSprites=true;
        else if(std::strcmp(solid,"0")!=0) LOG_WARN("Ignoring MYENGINE_VK_SOLID_SPRITES: expected 0/1");
    }
    if(const char* color=std::getenv("MYENGINE_VK_SPRITE_COLOR")) {
        if(std::strcmp(color,"flat")==0) m_spriteColorMode=1;
        else if(std::strcmp(color,"packed")==0) m_spriteColorMode=2;
        else if(std::strcmp(color,"interpolated")!=0) LOG_WARN("Ignoring MYENGINE_VK_SPRITE_COLOR: expected interpolated/flat/packed");
    }
    const char* poolMode=std::getenv("MYENGINE_VK_BUFFER_POOL");
    m_bufferPooling=!poolMode || poolMode[0]!='0';
    m_window = window;
    m_vsync  = vsync;
    if(const char* cap=std::getenv("MYENGINE_VK_RETAINED_PACKET_CAP")) {
        char* end=nullptr;const auto value=std::strtoul(cap,&end,10);
        if(*cap && !*end && (value==10000 || value==25000 || value==50000 || value==100000)) m_retainedPacketCap=value;
        else LOG_WARN("Ignoring MYENGINE_VK_RETAINED_PACKET_CAP: expected 10000/25000/50000/100000");
    }

    if (!createInstance())        return false;
    if (!createSurface())         return false;
    if (!pickPhysicalDevice())    return false;
    if (!createLogicalDevice())   return false;
    if (!createSwapchain(vsync))  return false;
    if (!createCommandResources())return false;
    createPipelineCache();
    if (!createPipelineResources())return false;
    if (m_computeSupported && !createCullingResources()) return false;

    m_clearValue.color = {{0.f, 0.f, 0.f, 1.f}};
    setViewport(0, 0, static_cast<int>(m_swapchainExtent.width),
                static_cast<int>(m_swapchainExtent.height));
    clearScissor();

    for (const auto format : {m_swapchainFormat, VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R16G16B16A16_SFLOAT}) {
        for (auto blend : {BlendMode::Mix, BlendMode::Add, BlendMode::Subtract, BlendMode::Multiply}) {
            for (std::uint8_t variant = 0; variant < 4; ++variant)
                if (!pipelineFor(format, blend, kDefaultShader, variant)) return false;
        }
    }
    const char* solidMode=std::getenv("MYENGINE_VK_SOLID_TEXTURE");
    m_solidTextures=!solidMode || solidMode[0]!='0';
    LOG_INFO("Vulkan ordinary sprite color IO: " << (m_spriteColorMode==2?"packed uint / FP32 decode":m_spriteColorMode==1?"flat FP32":"interpolated"));
    LOG_INFO("Vulkan solid texture specialization: " << (m_solidTextures?"enabled":"disabled"));
    LOG_INFO("Vulkan minimal solid sprite shader: " << (m_solidSprites?"enabled":"disabled"));
    LOG_INFO("Vulkan 16-bit color IO: " << (m_halfIO?"enabled":"float32 fallback"));
    LOG_INFO("Vulkan GPU timestamp interval: " << m_timestampInterval);
    LOG_INFO("Vulkan frames in flight: " << m_framesInFlight);
    LOG_INFO("Vulkan present completion: " << (m_presentFenceMode==2?"KHR maintenance1 fences":m_presentFenceMode==1?"EXT maintenance1 fences":"legacy device-idle fallback"));
    LOG_INFO("Vulkan indexed sprites: " << (m_indexedSupported ? "256 textures" : "unsupported"));
    LOG_INFO("Vulkan unlit FP16: " << (m_float16 ? "enabled" : "disabled"));
    LOG_INFO("RHI: Vulkan — " << m_deviceName << " ("
             << m_swapchainExtent.width << "x" << m_swapchainExtent.height
             << ", " << m_swapchainImages.size() << " swapchain görüntüsü)");
    markResourceOwnerReady();
    return true;
}

void VulkanDevice::shutdown() {
    invalidateResourceOwners();
    if (!m_device) {
        if (m_surface)  { vkDestroySurfaceKHR(m_instance, m_surface, nullptr); m_surface = VK_NULL_HANDLE; }
        if (m_instance) { destroyDebugMessenger(); vkDestroyInstance(m_instance, nullptr); m_instance = VK_NULL_HANDLE; }
        m_window = nullptr;
        return;
    }

    if(!vkOk(vkDeviceWaitIdle(m_device),"shutdown wait")) deviceError();
    waitPresentations();
    m_queueTimeline.complete(m_queueTimeline.latest());
    collectTransfers(true);
    m_readbacks.clearAfterIdle([&](auto& job){releaseReadback(job);});
    if(m_readbackPool) {vkDestroyCommandPool(m_device,m_readbackPool,nullptr);m_readbackPool=VK_NULL_HANDLE;}
    savePipelineCache();
    collectRetiredTextures(/*all=*/true);
    collectRetiredBuffers(true);

    for (Texture& t : m_textures) {
        if (t.sampler) vkDestroySampler(m_device, t.sampler, nullptr);
        if (t.view)    vkDestroyImageView(m_device, t.view, nullptr);
        if (t.image)   vkDestroyImage(m_device, t.image, nullptr);
        if (t.memory)  vkFreeMemory(m_device, t.memory, nullptr);
    }
    m_textures.clear();
    m_targets.clear();

    for (FrameResources& frame : m_frames) {
        for (auto& cull : frame.cullBuffers) {
            destroyBuffer(cull.output); destroyBuffer(cull.scratch); destroyBuffer(cull.args);
        }
        for (Buffer& b : frame.instanceChunks) destroyBuffer(b);
        for (Buffer& b : frame.deferredFree) destroyBuffer(b);
        for (VkPipeline p : frame.deferredPipelines) vkDestroyPipeline(m_device, p, nullptr);
        frame.deferredPipelines.clear();
        for (auto& chunk : frame.uboChunks) destroyBuffer(chunk.buffer);
        destroyBuffer(frame.staging);
    }
    for (RetainedBuffer& rb : m_retained) {
        destroyBuffer(rb.buffer);
        for (auto& v : rb.previous) destroyBuffer(v.buffer);
    }
    m_retained.clear();
    for(auto& sprite:m_sprites) for(auto* stream:{&sprite.transforms,&sprite.appearances}) for(auto& version:stream->versions) destroyBuffer(version.buffer);
    m_sprites.clear();
    destroyBuffer(m_indexBuffer);
    destroyBuffer(m_unlitUniforms);
    if (m_unlitPool) vkDestroyDescriptorPool(m_device,m_unlitPool,nullptr);
    m_unlitPool = VK_NULL_HANDLE; m_unlitSet = VK_NULL_HANDLE;

    if (m_cullPipeline) vkDestroyPipeline(m_device, m_cullPipeline, nullptr);
    if (m_cullLayout) vkDestroyPipelineLayout(m_device, m_cullLayout, nullptr);
    if (m_cullSetLayout) vkDestroyDescriptorSetLayout(m_device, m_cullSetLayout, nullptr);
    m_cullPipeline = VK_NULL_HANDLE; m_cullLayout = VK_NULL_HANDLE; m_cullSetLayout = VK_NULL_HANDLE;
    for (const PipelineEntry& entry : m_pipelines)
        vkDestroyPipeline(m_device, entry.pipeline, nullptr);
    m_pipelines.clear();
    for (auto& p : m_fastPipelines) vkDestroyPipeline(m_device, p.pipeline, nullptr);
    for(auto& p:m_spritePipelines) vkDestroyPipeline(m_device,p.pipeline,nullptr);
    for(auto module:{m_spriteColorVert,m_spriteColorFrag,m_spriteColorPull}) if(module) vkDestroyShaderModule(m_device,module,nullptr);
    m_spriteColorVert=m_spriteColorFrag=m_spriteColorPull=VK_NULL_HANDLE;
    for(auto module:{m_solidSpriteVert,m_solidSpriteFrag}) if(module) vkDestroyShaderModule(m_device,module,nullptr);
    m_solidSpriteVert=m_solidSpriteFrag=VK_NULL_HANDLE;
    if(m_pullVertModule) vkDestroyShaderModule(m_device,m_pullVertModule,nullptr);
    if(m_pullLayout) vkDestroyPipelineLayout(m_device,m_pullLayout,nullptr);
    if(m_pullSetLayout) vkDestroyDescriptorSetLayout(m_device,m_pullSetLayout,nullptr);
    m_pullVertModule=VK_NULL_HANDLE;m_pullLayout=VK_NULL_HANDLE;m_pullSetLayout=VK_NULL_HANDLE;
    m_spritePipelines.clear();
    for(auto& p:m_indexedPipelines) vkDestroyPipeline(m_device,p.pipeline,nullptr);
    m_indexedPipelines.clear();
    if(m_indexedFrag) vkDestroyShaderModule(m_device,m_indexedFrag,nullptr);
    if(m_indexedHalfFrag) vkDestroyShaderModule(m_device,m_indexedHalfFrag,nullptr);
    if(m_indexedLayout) vkDestroyPipelineLayout(m_device,m_indexedLayout,nullptr);
    if(m_indexedSetLayout) vkDestroyDescriptorSetLayout(m_device,m_indexedSetLayout,nullptr);
    m_indexedFrag=m_indexedHalfFrag=VK_NULL_HANDLE;
    m_indexedLayout=VK_NULL_HANDLE; m_indexedSetLayout=VK_NULL_HANDLE; m_indexedSupported=false;
    m_fastPipelines.clear();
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
    if(m_bloomPipeline) vkDestroyPipeline(m_device,m_bloomPipeline,nullptr);
    if(m_bloomLayout) vkDestroyPipelineLayout(m_device,m_bloomLayout,nullptr);
    if(m_bloomSetLayout) vkDestroyDescriptorSetLayout(m_device,m_bloomSetLayout,nullptr);
    m_bloomPipeline=VK_NULL_HANDLE;m_bloomLayout=VK_NULL_HANDLE;m_bloomSetLayout=VK_NULL_HANDLE;m_bloomAttempted=false;
    for (VkSampler& smp : m_samplers)
        if (smp) { vkDestroySampler(m_device, smp, nullptr); smp = VK_NULL_HANDLE; }

    if (m_vertModule)     vkDestroyShaderModule(m_device, m_vertModule, nullptr);
    if(m_spriteVertModule) vkDestroyShaderModule(m_device,m_spriteVertModule,nullptr);
    if(m_ioVertModule) vkDestroyShaderModule(m_device,m_ioVertModule,nullptr);
    if(m_ioMeshVertModule) vkDestroyShaderModule(m_device,m_ioMeshVertModule,nullptr);
    m_ioVertModule=m_ioMeshVertModule=VK_NULL_HANDLE;
    m_spriteVertModule=VK_NULL_HANDLE;
    if (m_fragModule)     vkDestroyShaderModule(m_device, m_fragModule, nullptr);
    if (m_halfFragModule) vkDestroyShaderModule(m_device, m_halfFragModule, nullptr);
    m_halfFragModule = VK_NULL_HANDLE;
    if (m_pipelineLayout) vkDestroyPipelineLayout(m_device, m_pipelineLayout, nullptr);
    if (m_setLayout)      vkDestroyDescriptorSetLayout(m_device, m_setLayout, nullptr);
    if (m_lightingSetLayout) vkDestroyDescriptorSetLayout(m_device, m_lightingSetLayout, nullptr);
    m_lightingSetLayout = VK_NULL_HANDLE;
    m_vertModule = m_fragModule = VK_NULL_HANDLE;
    m_pipelineLayout = VK_NULL_HANDLE;
    m_setLayout = VK_NULL_HANDLE;

    for (FrameResources& frame : m_frames) {
        if(frame.commandPool) vkDestroyCommandPool(m_device,frame.commandPool,nullptr);
        for (VkDescriptorPool p : frame.descriptorPools) if (p) vkDestroyDescriptorPool(m_device, p, nullptr);
        for (VkDescriptorPool p : frame.indexedPools) if(p) vkDestroyDescriptorPool(m_device,p,nullptr);
        for (VkDescriptorPool p : frame.persistentPools) if (p) vkDestroyDescriptorPool(m_device, p, nullptr);
    }
    m_frames.clear();
    for (VkSemaphore s : m_imageAvailable)
        if (s) vkDestroySemaphore(m_device, s, nullptr);
    m_imageAvailable.clear();
    for (VkFence f : m_inFlight)
        if (f) vkDestroyFence(m_device, f, nullptr);
    m_inFlight.clear();

    destroySwapchain();

    if(m_uploadPool) {vkDestroyCommandPool(m_device,m_uploadPool,nullptr);m_uploadPool=VK_NULL_HANDLE;}
    m_commandBuffers.clear();
    if (m_timestampPool) vkDestroyQueryPool(m_device, m_timestampPool, nullptr);
    m_timestampPool = VK_NULL_HANDLE;
    if (m_pipelineCache) vkDestroyPipelineCache(m_device, m_pipelineCache, nullptr);
    m_pipelineCache = VK_NULL_HANDLE;
    for(auto& page:m_bufferPages) if(page.memory) {
        if(page.live) LOG_ERROR("Vulkan buffer pool: live allocation during shutdown");
        vkUnmapMemory(m_device,page.memory);vkFreeMemory(m_device,page.memory,nullptr);
    }
    m_bufferPages.clear();m_bufferReservedBytes=0;
    vkDestroyDevice(m_device, nullptr);
    m_device = VK_NULL_HANDLE;

    if (m_surface)  { vkDestroySurfaceKHR(m_instance, m_surface, nullptr); m_surface = VK_NULL_HANDLE; }
    if (m_instance) { destroyDebugMessenger(); vkDestroyInstance(m_instance, nullptr); m_instance = VK_NULL_HANDLE; }
    m_window = nullptr;
    m_retainedSlots.clear();m_spriteSlots.clear();m_targetSlots.clear();m_shaderSlots.clear();m_textureSlots.clear();
}

void VulkanDevice::onResize(int, int) {
    // Gerçek yeniden kurulum bir sonraki beginFrame'de yapılır: pencere
    // sürüklenirken her olayda swapchain kurmak hem yavaş hem gereksizdir.
    m_swapchainDirty = true;
}

// ═══════════════════════════════════════════════════════════════════════════
//  Kare yaşam döngüsü
// ═══════════════════════════════════════════════════════════════════════════
bool VulkanDevice::beginFrame(bool present) {
    if (hasDeviceError()) return false;
    if (m_frameActive) return true;
    collectReadbacks();if(hasDeviceError()) return false;
    // Offscreen work remains available while the window is minimized or WSI
    // recreation is deferred. Only presentation needs a fresh swapchain.
    if (present && m_swapchainDirty && !recreateSwapchain()) return false;

    const auto slotStart = measurementStart();
    if (!vkOk(vkWaitForFences(m_device, 1, &m_inFlight[m_frame], VK_TRUE, UINT64_MAX), "frame fence")) {
        deviceError(); return false;
    }

    const double slotWait = measurementElapsed(slotStart);
    m_completedSerial = std::max(m_completedSerial, m_frames[m_frame].serial);
    m_queueTimeline.complete(m_frames[m_frame].completion);
    collectTransfers();
    collectRetiredBuffers(false);

    // Swapchain görüntüsü normalde ilk ekran çiziminde alınır (acquireImage):
    // MoltenVK'da alma, pencere sunucusu bir yüzey bırakana kadar bekletir;
    // geç almak o ana kadarki CPU işini bu bekleyişle örtüştürür. Önceki
    // karede alınamadıysa burada denenir; yine olmazsa kare atlanır.
    m_imageAcquired = false;
    m_acquireFailed = false;
    if (present && m_lastFrameNoImage) {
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
    startMeasuredFrame(present);
    m_frameCounters.slotWaitMs = slotWait;
    for(const auto& job:m_transfers) m_frameCounters.stagingBytes+=job.staging.size;
    for(const auto& retired:m_retiredBuffers) m_frameCounters.retiredBytes+=retired.buffer.allocationSize;
    for(const auto& retired:m_retiredTextures) m_frameCounters.retiredBytes+=VkDeviceSize(retired.texture.width)*retired.texture.height*(retired.texture.format==VK_FORMAT_R16G16B16A16_SFLOAT?8:4);
    ++m_frameSerial;
    collectRetiredTextures(/*all=*/false);

    // Bu karenin GPU işi bitti (fence) → havuzlar, set önbelleği ve instance
    // arenası güvenle baştan kullanılabilir.
    FrameResources& frame = m_frames[m_frame];
    for (VkDescriptorPool pool : frame.descriptorPools)
        if(!vkOk(vkAttempt("descriptor.reset",[&]{return vkResetDescriptorPool(m_device,pool,0);}),"reset descriptor pool")) {deviceError();return false;}
    frame.activePool       = 0;
    frame.setsInActivePool = 0;
    // This slot's fence completed. Persistent sets survive ordinary frames;
    // physical texture replacement and bounded-cache eviction recycle pools here.
    if (frame.textureRevision != m_textureBindingRevision || frame.setCache.size()+frame.postSetCache.size()+frame.bloomSetCache.size()+frame.orderSetCache.size() >= 4096) {
        for (auto pool : frame.persistentPools) if(!vkOk(vkResetDescriptorPool(m_device,pool,0),"reset persistent pool")) {deviceError();return false;}
        frame.persistentPool = 0; frame.persistentSets = 0;
        frame.setCache.clear();frame.postSetCache.clear();frame.bloomSetCache.clear();
        frame.orderSetCache.clear();
        for (auto& cull : frame.cullBuffers) { cull.set = VK_NULL_HANDLE; cull.source = VK_NULL_HANDLE; }
        frame.textureRevision = m_textureBindingRevision;
    }
    if(frame.indexedRevision != m_textureBindingRevision || frame.indexedCache.size()>128) {
        for(auto pool:frame.indexedPools) if(!vkOk(vkResetDescriptorPool(m_device,pool,0),"reset indexed pool")) {deviceError();return false;}
        frame.indexedPool=0; frame.indexedSets=0; frame.indexedCache.clear();
        frame.indexedRevision=m_textureBindingRevision;
    }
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
    frame.cullIndex = 0;

    m_cmd = m_commandBuffers[m_frame];
    if (!vkOk(vkAttempt("command.reset",[&]{return vkResetCommandPool(m_device,frame.commandPool,0);}), "reset frame command pool")) { deviceError(); return false; }
    VkCommandBufferBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (!vkOk(vkBeginCommandBuffer(m_cmd, &bi), "vkBeginCommandBuffer")) { deviceError(); return false; }

    if (m_timestampPool) {
        const uint32_t first = m_frame * 2;
        collectTimestamp(m_frame);

        m_timestampStarted=false;
        if(m_timestampInterval && frameNumber()%m_timestampInterval==0) {
            vkCmdResetQueryPool(m_cmd,m_timestampPool,first,2);
            vkCmdWriteTimestamp(m_cmd,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,m_timestampPool,first);
            m_timestampStarted=true;
        }
    }

    frame.serial = frameNumber();
    m_frameActive      = true;
    m_renderingActive  = false;
    m_pendingClear     = false;
    m_swapchainTouched = false;
    m_currentTarget    = kDefaultRenderTarget;
    resetBindingState();   // yeni komut buffer'ı: hiçbir şey bağlı değil
    setViewport(0, 0, static_cast<int>(m_swapchainExtent.width),
                static_cast<int>(m_swapchainExtent.height));
    clearScissor();
    return true;
}

void VulkanDevice::collectTimestamp(uint32_t slot) {
    if (!m_timestampPool || !m_timestampWritten[slot]) return;
    std::uint64_t ticks[2] = {};
    const VkResult result = vkGetQueryPoolResults(m_device, m_timestampPool, slot * 2, 2,
        sizeof(ticks), ticks, sizeof(std::uint64_t), VK_QUERY_RESULT_64_BIT);
    if (result != VK_SUCCESS) { if (result != VK_NOT_READY) deviceError(); return; }
    const auto delta = (ticks[1] - ticks[0]) & m_timestampMask;
    m_gpuFrameMs = static_cast<float>(static_cast<double>(delta) * m_timestampPeriod / 1.0e6);
    completeMeasuredFrame(m_frames[slot].serial, m_gpuFrameMs);
    m_timestampWritten[slot] = false;
}

bool VulkanDevice::waitIdle() {
    if (m_frameActive || !m_device) return false;
    if (!vkOk(vkDeviceWaitIdle(m_device), "waitIdle")) {deviceError();return false;}
    m_queueTimeline.complete(m_queueTimeline.latest());collectTransfers();
    m_completedSerial = m_frameSerial;
    collectReadbacks();
    collectRetiredBuffers(false);collectRetiredTextures(false);
    for (uint32_t i = 0; i < m_framesInFlight; ++i) collectTimestamp(i);
    return !hasDeviceError();
}

void VulkanDevice::endFrame() {
    if (!m_frameActive) return;
    ScopeExit closeFrame([&]{m_frameActive=false;m_renderingActive=false;m_cmd=VK_NULL_HANDLE;});
    if(hasDeviceError()) return;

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
    auto& frame=m_frames[m_frame];
    if(m_captureRequested) frame.deferredFree.reserve(frame.deferredFree.size()+1);
    ScopeExit captureRollback([&]{
        if(capture.buffer && hasDeviceError()) {frame.deferredFree.push_back(capture);capture={};}
        else destroyBuffer(capture);
    });
    if(m_captureRequested && m_imageAcquired && !m_swapchainTransferSource) {m_captureRequested=false;m_captureData.clear();}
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
            hostReadBarrier(m_cmd,capture);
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
    double presentRecycleMs=0;
    if(m_imageAcquired && m_presentFenceMode) {
        const auto presentRecycleStart=measurementStart();
        if(!preparePresentFence()) {if(m_timestampPool) m_timestampWritten[m_frame]=false;return;}
        presentRecycleMs=measurementElapsed(presentRecycleStart);
    }
    if(!vkOk(vkAttempt("frame.end",[&]{return vkEndCommandBuffer(m_cmd);}),"end frame command buffer")) {
        if(m_timestampPool) m_timestampWritten[m_frame]=false;deviceError();return;
    }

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
    si.pSignalSemaphores = m_imageAcquired?&m_renderFinished[m_imageIndex]:nullptr;
    const auto submitStart = measurementStart();
    if(!vkOk(vkAttempt("frame.reset",[&]{return vkResetFences(m_device,1,&m_inFlight[m_frame]);}),"reset frame fence") ||
       !vkOk(vkAttempt("frame.submit",[&]{return vkQueueSubmit(m_queue,1,&si,m_inFlight[m_frame]);}),"frame submit")) {
        if(m_timestampPool) m_timestampWritten[m_frame]=false;
        deviceError();return;
    }
    frame.completion=m_queueTimeline.submitted();++m_frameCounters.queueSubmits;

    m_frameCounters.submitMs = measurementElapsed(submitStart);
    if (m_imageAcquired) {
        const auto presentStart = measurementStart();
        VkPresentInfoKHR pi{};
        pi.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
        pi.waitSemaphoreCount = 1;
        pi.pWaitSemaphores = &m_renderFinished[m_imageIndex];
        pi.swapchainCount = 1;
        pi.pSwapchains = &m_swapchain;
        pi.pImageIndices = &m_imageIndex;

#if defined(MYENGINE_PRESENT_FENCES)
        PresentFenceInfo presentFence{};presentFence.sType=kPresentFenceType;
        if(m_presentFenceMode) {presentFence.swapchainCount=1;presentFence.pFences=&m_presentFences[m_imageIndex];pi.pNext=&presentFence;}
#endif
        VkResult presented=vkAttempt("present.queue",[&]{return vkQueuePresentKHR(m_queue,&pi);});
        // Exercise the enqueued-rejection path without inventing a signal:
        // the actual present is queued successfully before returning OUT_OF_DATE.
        if(const char* fault=std::getenv("MYENGINE_VK_FAIL");presented==VK_SUCCESS && fault && std::strcmp(fault,"present.out_of_date")==0)
            presented=VK_ERROR_OUT_OF_DATE_KHR;
        if(m_presentFenceMode) m_presentPending[m_imageIndex]=presentEnqueued(presented);
        m_frameCounters.presentMs=measurementElapsed(presentStart)+presentRecycleMs;
        if (presented == VK_ERROR_OUT_OF_DATE_KHR || presented == VK_SUBOPTIMAL_KHR)
            m_swapchainDirty = true;
        else if (!vkOk(presented, "present")) deviceError();
    }
    m_lastFrameNoImage = m_presentFrame && !m_imageAcquired;

    if (capturing) {
        m_captureRequested = false;
        m_captureData.clear();
        if (capture.buffer) {
            if (!vkOk(vkWaitForFences(m_device, 1, &m_inFlight[m_frame], VK_TRUE, UINT64_MAX), "frame fence")) {
                deviceError();
                return;
            }
            convertReadback(static_cast<const uint8_t*>(capture.mapped), static_cast<int>(cw),
                            static_cast<int>(ch), m_swapchainFormat, /*flipRows=*/true,
                            m_captureData);
            m_captureWidth = static_cast<int>(cw);
            m_captureHeight = static_cast<int>(ch);
            destroyBuffer(capture);
        }
    }

    m_frame = (m_frame + 1) % m_framesInFlight;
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
    const size_t index = m_targetSlots.index(target);
    if (index < m_targets.size() && m_targets[index].inUse) {
        w = static_cast<uint32_t>(m_targets[index].width);
        h = static_cast<uint32_t>(m_targets[index].height);
    } else {
        w = h = 0;
    }
}

bool VulkanDevice::acquireImage() {
    if (!m_presentFrame) return false;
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

void VulkanDevice::ensureRendering(bool discard) {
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
        useTexture(m_cmd,*tex,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_ACCESS_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);

    }

    VkRenderingAttachmentInfo color{};
    color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    color.imageView = view;
    color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    const bool coversTarget=discard && m_viewport.x==0 && m_viewport.y==0 && m_viewport.width==w && m_viewport.height==h &&
        m_scissor.offset.x==0 && m_scissor.offset.y==0 && m_scissor.extent.width==w && m_scissor.extent.height==h;
    color.loadOp = useClear ? VK_ATTACHMENT_LOAD_OP_CLEAR : coversTarget ? VK_ATTACHMENT_LOAD_OP_DONT_CARE : VK_ATTACHMENT_LOAD_OP_LOAD;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    color.clearValue = m_clearValue;

    VkRenderingInfo info{};
    info.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    info.renderArea.offset = {0, 0};
    info.renderArea.extent = {w, h};
    info.layerCount = 1;
    info.colorAttachmentCount = 1;
    info.pColorAttachments = &color;

    ++m_frameCounters.renderPasses;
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

    // Keep the attachment layout. Its next actual consumer requests visibility;
    // ending an encoder is not, by itself, a sampling dependency.
}

void VulkanDevice::flushPendingClear() {
    if (!m_pendingClear || m_renderingActive || !m_frameActive) return;
    ensureRendering();
    endRendering();
}

bool VulkanDevice::prepareTextureReads(const TextureHandle* textures,std::size_t count,
                                       VkPipelineStageFlags stages,bool conservative) {
    if(!m_frameActive || (!textures && !conservative)) return count==0;
    const auto attachment=renderTargetTexture(m_currentTarget);
    auto textureAt=[&](size_t i)->Texture* {
        if(textures) return lookupTexture(textures[i]);
        if(i<m_textures.size()) return m_textures[i].inUse?&m_textures[i]:nullptr;
        i-=m_textures.size();return i<m_retiredTextures.size()?&m_retiredTextures[i].texture:nullptr;
    };
    bool needed=false;
    for(size_t i=0;i<count;++i) {
        if(textures && i && textures[i]==textures[i-1]) continue;
        if(textures && attachment && textures[i]==attachment) {
            if(conservative) continue;
            LOG_ERROR("Vulkan: sampling the current render attachment is unsupported");deviceError();return false;
        }
        auto* tex=textureAt(i);if(!tex || (conservative && tex==lookupTexture(attachment))) continue;
        for(std::uint32_t mip=0;mip<tex->mipLevels;++mip) {
            const auto& state=tex->states[mip];
            needed|=state.layout!=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL ||
                (state.writerAccess && (stages&~state.visibleStages));
        }
    }
    if(needed) endRendering();
    for(size_t i=0;i<count;++i) {
        if(textures && i && textures[i]==textures[i-1]) continue;
        auto* tex=textureAt(i);if(!tex || (conservative && tex==lookupTexture(attachment))) continue;
        useTexture(m_cmd,*tex,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,stages,VK_ACCESS_SHADER_READ_BIT);
    }
    return true;
}

void VulkanDevice::bindRenderTarget(RenderTargetHandle target) {
    if (m_frameActive) flushPendingClear();
    endRendering();
    m_currentTarget = target;

    uint32_t w = 0, h = 0;
    targetExtent(target, w, h);
    if (w > 0 && h > 0)
        setViewport(0, 0, static_cast<int>(w), static_cast<int>(h));
    clearScissor();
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
    if (m_renderingActive) {
        vkCmdSetViewport(m_cmd, 0, 1, &m_viewport);
    }
}

// Pencere hedefi y'si aşağı (flipY = -1); ekran dışı hedefler GL düzeninde
// saklanır (satır 0 = alt): orada sol alt köken doğrudan kullanılır.
void VulkanDevice::setScissor(int x, int y, int width, int height) {
    uint32_t tw = 0, th = 0;
    targetExtent(m_currentTarget, tw, th);
    const auto clip=RHI::clippedScissor(x,y,width,height,int(tw),int(th),m_currentTarget==kDefaultRenderTarget);
    m_scissor.offset = {clip.x,clip.y};
    m_scissor.extent = {uint32_t(clip.width),uint32_t(clip.height)};
    if (m_renderingActive) vkCmdSetScissor(m_cmd, 0, 1, &m_scissor);
}

void VulkanDevice::clearScissor() {
    uint32_t width=0,height=0;targetExtent(m_currentTarget,width,height);
    m_scissor.offset = {0,0};
    m_scissor.extent = {width,height};
    if (m_renderingActive) vkCmdSetScissor(m_cmd, 0, 1, &m_scissor);
}

// ═══════════════════════════════════════════════════════════════════════════
//  Doku
// ═══════════════════════════════════════════════════════════════════════════
VulkanDevice::Texture* VulkanDevice::lookupTexture(TextureHandle handle) {
    const size_t index = m_textureSlots.index(handle);
    if (index >= m_textures.size() || !m_textures[index].inUse)
        return nullptr;   // yok ya da bayat (yuvası başka dokuya verilmiş)
    return &m_textures[index];
}

const VulkanDevice::Texture* VulkanDevice::lookupTexture(TextureHandle handle) const {
    return const_cast<VulkanDevice*>(this)->lookupTexture(handle);
}

TextureHandle VulkanDevice::storeTexture(const Texture& tex) {
    metadataAttempt("texture.metadata");
    size_t index=0;
    while(index<m_textures.size() && m_textures[index].image) ++index;
    if(index==m_textures.size()) m_textures.emplace_back();
    // No native ownership is published until the handle table succeeds.
    const auto handle=m_textureSlots.create(index);
    if(handle) m_textures[index]=tex;
    return handle;
}

TextureHandle VulkanDevice::createTexture(const TextureDesc& desc) {
    if(!m_device || hasDeviceError() || !RHI::validTextureDesc(desc,maxTextureDimension(),maxBufferBytes())) return kInvalidTexture;
    try {
        const int w=desc.width,h=desc.height;
        std::vector<std::uint8_t> converted;
        const auto* source=static_cast<const std::uint8_t*>(desc.pixels);
        const auto* pixels=source;
        if(desc.channels!=4) {
            converted.resize(std::size_t(w)*h*4,255);
            if(source) for(size_t i=0;i<std::size_t(w)*h;++i) {
                if(desc.channels<=2) converted[i*4]=converted[i*4+1]=converted[i*4+2]=source[i*desc.channels];
                else for(unsigned c=0;c<3;++c) converted[i*4+c]=source[i*3+c];
                if(desc.channels==2) converted[i*4+3]=source[i*2+1];
            }
            pixels=converted.data();
        }
        VkFormatProperties properties{};
        vkGetPhysicalDeviceFormatProperties(m_physicalDevice,VK_FORMAT_R8G8B8A8_UNORM,&properties);
        constexpr VkFormatFeatureFlags blit=VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT|VK_FORMAT_FEATURE_BLIT_SRC_BIT|VK_FORMAT_FEATURE_BLIT_DST_BIT;
        const bool wantMips=desc.generateMipmaps && desc.filter==TextureFilter::LinearMipmap &&
            (properties.optimalTilingFeatures&blit)==blit && (w>1 || h>1);
        Texture tex;tex.width=w;tex.height=h;tex.filter=desc.filter;
        if(wantMips) for(auto dimension=std::max(w,h);dimension>1;dimension>>=1) ++tex.mipLevels;
        tex.mips=tex.mipLevels>1;
        tex.solidWhite=w==1 && h==1 && pixels && pixels[0]==255 && pixels[1]==255 && pixels[2]==255 && pixels[3]==255;
        ScopeExit textureRollback([&]{releaseTexture(tex);});
        VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        image.imageType=VK_IMAGE_TYPE_2D;image.format=tex.format;image.extent={std::uint32_t(w),std::uint32_t(h),1};
        image.mipLevels=tex.mipLevels;image.arrayLayers=1;image.samples=VK_SAMPLE_COUNT_1_BIT;
        image.tiling=VK_IMAGE_TILING_OPTIMAL;image.usage=VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        if(!vkOk(vkAttempt("image.create",[&]{return vkCreateImage(m_device,&image,nullptr,&tex.image);}),"texture image")) return kInvalidTexture;
        VkMemoryRequirements requirements{};vkGetImageMemoryRequirements(m_device,tex.image,&requirements);
        VkMemoryAllocateInfo memory{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};memory.allocationSize=requirements.size;
        memory.memoryTypeIndex=findMemoryType(requirements.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if(memory.memoryTypeIndex==UINT32_MAX || !vkOk(vkAttempt("image.allocate",[&]{return vkAllocateMemory(m_device,&memory,nullptr,&tex.memory);}),"texture memory")) return kInvalidTexture;
        if(!vkOk(vkAttempt("image.bind",[&]{return vkBindImageMemory(m_device,tex.image,tex.memory,0);}),"texture bind")) return kInvalidTexture;
        VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        view.image=tex.image;view.viewType=VK_IMAGE_VIEW_TYPE_2D;view.format=tex.format;
        view.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,tex.mipLevels,0,1};
        if(!vkOk(vkAttempt("image.view",[&]{return vkCreateImageView(m_device,&view,nullptr,&tex.view);}),"texture view")) return kInvalidTexture;
        VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        sampler.addressModeU=sampler.addressModeV=sampler.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sampler.maxLod=float(tex.mipLevels-1);
        sampler.minFilter=desc.filter==TextureFilter::Nearest?VK_FILTER_NEAREST:VK_FILTER_LINEAR;
        sampler.magFilter=desc.filter==TextureFilter::Linear?VK_FILTER_LINEAR:VK_FILTER_NEAREST;
        sampler.mipmapMode=tex.mips?VK_SAMPLER_MIPMAP_MODE_LINEAR:VK_SAMPLER_MIPMAP_MODE_NEAREST;
        if(!vkOk(vkAttempt("image.sampler",[&]{return vkCreateSampler(m_device,&sampler,nullptr,&tex.sampler);}),"texture sampler")) return kInvalidTexture;
        Buffer staging{};ScopeExit stagingRollback([&]{destroyBuffer(staging);});
        const VkDeviceSize bytes=VkDeviceSize(w)*h*4;
        if(pixels) {
            if(!createBuffer(bytes,VK_BUFFER_USAGE_TRANSFER_SRC_BIT,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,staging)) return kInvalidTexture;
            std::memcpy(staging.mapped,pixels,std::size_t(bytes));
        }
        tex.inUse=true;
        const auto handle=storeTexture(tex);
        if(!handle) return kInvalidTexture;
        bool keepNative=false;
        // Keep the slot index separately: erasing the public handle invalidates lookup.
        const auto index=m_textureSlots.index(handle);
        ScopeExit slotRollback([&]{
            m_textureSlots.erase(handle);untrackTexture(handle);
            if(keepNative) m_textures[index].inUse=false;
            else m_textures[index]={};
        });
        trackTexture(handle,w,h,wantMips);
        VkCommandBuffer cmd=beginOneShot();if(!cmd) return kInvalidTexture;
        if(pixels) recordTextureUpload(cmd,tex,staging.buffer,0);
        else useTexture(cmd,tex,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_VERTEX_SHADER_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,VK_ACCESS_SHADER_READ_BIT);
        if(!endOneShot(cmd,&staging)) {
            if(hasDeviceError()) {keepNative=true;textureRollback.release();}
            return kInvalidTexture;
        }
        tex.inUse=true;m_textures[index]=tex;
        slotRollback.release();textureRollback.release();return handle;
    } catch(const std::bad_alloc&) {LOG_WARN("Vulkan: texture metadata allocation failed");return kInvalidTexture;}
}

void VulkanDevice::destroyTexture(TextureHandle texture) {
    ++m_textureBindingRevision;
    Texture* tex = lookupTexture(texture);
    if (!tex) return;
    m_retiredTextures.reserve(m_retiredTextures.size()+1);
    notifyTextureReleased(texture);
    // Önbellekteki set'ler bu dokunun view'ına bakıyor olabilir; aynı tanıtıcı
    // yeni bir dokuya verilirse bayat set kullanılmasın.
    for (FrameResources& frame : m_frames) {frame.setCache.clear();frame.postSetCache.clear();}
    m_boundSet = VK_NULL_HANDLE;
    // Kaynaklar hemen silinmez: kaydedilmekte olan kare (ya da kare dışında
    // kurulan arayüz çizimi, ImGui::Image ile bir sonraki kare) ve uçuştaki
    // kareler onu kullanıyor olabilir. vkDeviceWaitIdle yalnız GÖNDERİLMİŞ
    // işi bekler; kaydedilen komut tamponunu korumaz.
    RetiredTexture retired;
    retired.lastFrame = tex->recordedFrame;
    retired.texture = *tex;
    retired.completion=m_queueTimeline.latest();retired.handle=texture;
    m_retiredTextures.push_back(retired);
    *tex = Texture{};
    m_textureSlots.erase(texture);
    untrackTexture(texture);
}

bool VulkanDevice::replaceTexture(TextureHandle texture, const TextureDesc& desc) {
    ++m_textureBindingRevision;
    if (!lookupTexture(texture) || lookupTexture(texture)->isRenderTarget) return false;
    try {m_retiredTextures.reserve(m_retiredTextures.size()+1);} catch(const std::bad_alloc&) {return false;}
    // Yeni doku geçici bir yuvada kurulur, sonra eski yuvaya taşınır: tanıtıcı
    // (ve nesli) aynı kalır. Eski kaynaklar destroyTexture'daki gibi, onları
    // kullanmış olabilecek kareler bitince silinir.
    const TextureHandle temp = createTexture(desc);
    Texture* fresh = lookupTexture(temp);
    if (!fresh) return false;
    Texture moved = *fresh;
    *fresh = Texture{};
    m_textureSlots.erase(temp);                       // geçici yuva boşalır
    Texture* slot = lookupTexture(texture);   // createTexture vektörü büyütmüş olabilir
    if (!slot) { releaseTexture(moved); return false; }
    notifyTextureReleased(texture);   // yerel nesne (image view) değişti
    for (FrameResources& frame : m_frames) {frame.setCache.clear();frame.postSetCache.clear();}
    m_boundSet = VK_NULL_HANDLE;
    RetiredTexture retired;
    retired.lastFrame = slot->recordedFrame;
    retired.texture = *slot;
    retired.completion=m_queueTimeline.latest();retired.handle=texture;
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
    // Retire against observed completion, independent of queue depth.
    auto done = [&](const RetiredTexture& r) {
        return all || (!hasDeviceError() && m_queueTimeline.ready(r.completion,r.lastFrame,m_completedSerial));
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
    return createRenderTargetWithUsage(width,height,format,false);
}
RenderTargetHandle VulkanDevice::createRenderTargetWithUsage(int width,int height,RenderTargetFormat format,bool storage) {
    if(!m_device || hasDeviceError() || !RHI::validTargetDesc(width,height,format,maxTargetDimension())) return kDefaultRenderTarget;
    try {
        Texture tex;tex.width=width;tex.height=height;tex.filter=TextureFilter::Linear;tex.isRenderTarget=true;
        tex.format=format==RenderTargetFormat::RGBA16F?VK_FORMAT_R16G16B16A16_SFLOAT:VK_FORMAT_R8G8B8A8_UNORM;
        ScopeExit nativeRollback([&]{releaseTexture(tex);});
        VkFormatProperties properties{};vkGetPhysicalDeviceFormatProperties(m_physicalDevice,tex.format,&properties);
        tex.storage=storage && format==RenderTargetFormat::RGBA16F && (properties.optimalTilingFeatures&VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT);
        VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        image.imageType=VK_IMAGE_TYPE_2D;image.format=tex.format;image.extent={std::uint32_t(width),std::uint32_t(height),1};
        image.mipLevels=image.arrayLayers=1;image.samples=VK_SAMPLE_COUNT_1_BIT;image.tiling=VK_IMAGE_TILING_OPTIMAL;
        image.usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        if(tex.storage) image.usage|=VK_IMAGE_USAGE_STORAGE_BIT;
        if(!vkOk(vkAttempt("image.create",[&]{return vkCreateImage(m_device,&image,nullptr,&tex.image);}),"RT image")) return kDefaultRenderTarget;
        VkMemoryRequirements requirements{};vkGetImageMemoryRequirements(m_device,tex.image,&requirements);
        VkMemoryAllocateInfo memory{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};memory.allocationSize=requirements.size;
        memory.memoryTypeIndex=findMemoryType(requirements.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if(memory.memoryTypeIndex==UINT32_MAX || !vkOk(vkAttempt("image.allocate",[&]{return vkAllocateMemory(m_device,&memory,nullptr,&tex.memory);}),"RT memory")) return kDefaultRenderTarget;
        if(!vkOk(vkAttempt("image.bind",[&]{return vkBindImageMemory(m_device,tex.image,tex.memory,0);}),"RT bind")) return kDefaultRenderTarget;
        VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};view.image=tex.image;view.viewType=VK_IMAGE_VIEW_TYPE_2D;view.format=tex.format;
        view.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        if(!vkOk(vkAttempt("image.view",[&]{return vkCreateImageView(m_device,&view,nullptr,&tex.view);}),"RT view")) return kDefaultRenderTarget;
        VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};sampler.minFilter=sampler.magFilter=VK_FILTER_LINEAR;
        sampler.addressModeU=sampler.addressModeV=sampler.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        if(!vkOk(vkAttempt("image.sampler",[&]{return vkCreateSampler(m_device,&sampler,nullptr,&tex.sampler);}),"RT sampler")) return kDefaultRenderTarget;
        tex.inUse=true;const auto color=storeTexture(tex);if(!color) return kDefaultRenderTarget;
        const auto colorIndex=m_textureSlots.index(color);
        ScopeExit colorRollback([&]{m_textureSlots.erase(color);m_textures[colorIndex]={};});
        metadataAttempt("target.metadata");
        size_t index=0;while(index<m_targets.size() && m_targets[index].inUse) ++index;
        if(index==m_targets.size()) m_targets.emplace_back();
        const auto handle=m_targetSlots.create(index);if(!handle) return kDefaultRenderTarget;
        ScopeExit targetRollback([&]{m_targetSlots.erase(handle);untrackTarget(handle);});
        trackTarget(handle,width,height,format);
        m_targets[index]={color,width,height,true};
        targetRollback.release();colorRollback.release();nativeRollback.release();return handle;
    } catch(const std::bad_alloc&) {LOG_WARN("Vulkan: target metadata allocation failed");return kDefaultRenderTarget;}
}

void VulkanDevice::destroyRenderTarget(RenderTargetHandle target) {
    if (target == kDefaultRenderTarget) return;
    const size_t index = m_targetSlots.index(target);
    if (index >= m_targets.size()) return;
    // Flush/end the bound target before invalidating its attachment metadata.
    if (m_currentTarget == target) bindRenderTarget(kDefaultRenderTarget);
    destroyTexture(m_targets[index].color);
    m_targets[index] = RenderTarget{};
    m_targetSlots.erase(target);
    untrackTarget(target);
}

TextureHandle VulkanDevice::renderTargetTexture(RenderTargetHandle target) const {
    if (target == kDefaultRenderTarget) return kInvalidTexture;
    const size_t index = m_targetSlots.index(target);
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
            frame.descriptorPools.reserve(frame.descriptorPools.size()+1);
            VkDescriptorPool pool = createBatchDescriptorPool();
            if (!pool) {deviceError();return VK_NULL_HANDLE;}
            frame.descriptorPools.push_back(pool);
        }

        VkDescriptorSetAllocateInfo dai{};
        dai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        dai.descriptorPool = frame.descriptorPools[frame.activePool];
        dai.descriptorSetCount = 1;
        dai.pSetLayouts = &layout;
        VkDescriptorSet set = VK_NULL_HANDLE;
        const VkResult r=vkAttempt("descriptor.allocate",[&]{return vkAllocateDescriptorSets(m_device,&dai,&set);});
        if (r == VK_SUCCESS) {
            ++frame.setsInActivePool;
            return set;
        }
        // Yeni açılmış boş bir havuz da ayıramıyorsa sorun kapasite değildir.
        if (freshPool || (r != VK_ERROR_OUT_OF_POOL_MEMORY &&
                          r != VK_ERROR_FRAGMENTED_POOL)) {
            vkOk(r,"vkAllocateDescriptorSets");deviceError();return VK_NULL_HANDLE;
        }
        frame.setsInActivePool = kDescriptorSetsPerPool;   // → sıradaki havuz
    }
}

// Karenin instance arenasından bytes kadar yer ayırır (bump allocator).
VkDescriptorSet VulkanDevice::allocatePersistentSet(FrameResources& frame, VkDescriptorSetLayout layout) {
    for (;;) {
        if (frame.persistentSets >= kDescriptorSetsPerPool) { ++frame.persistentPool; frame.persistentSets = 0; }
        const bool fresh = frame.persistentPool == frame.persistentPools.size();
        if (fresh) {
            frame.persistentPools.reserve(frame.persistentPools.size()+1);
            auto pool = createBatchDescriptorPool();
            if (!pool) {deviceError();return VK_NULL_HANDLE;}
            frame.persistentPools.push_back(pool);
        }
        VkDescriptorSetAllocateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        info.descriptorPool = frame.persistentPools[frame.persistentPool];
        info.descriptorSetCount = 1; info.pSetLayouts = &layout;
        VkDescriptorSet set = VK_NULL_HANDLE;
        const auto result=vkAttempt("descriptor.allocate",[&]{return vkAllocateDescriptorSets(m_device,&info,&set);});
        if (result == VK_SUCCESS) { ++frame.persistentSets; return set; }
        if (fresh || (result != VK_ERROR_OUT_OF_POOL_MEMORY && result != VK_ERROR_FRAGMENTED_POOL)) {
            vkOk(result,"persistent descriptor set");deviceError();return VK_NULL_HANDLE;
        }
        frame.persistentSets = kDescriptorSetsPerPool;
    }
}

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
        frame.instanceChunks.reserve(frame.instanceChunks.size()+1);
        Buffer chunk{};
        if (!createBuffer(kInstanceChunkBytes,
                          VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                              VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, chunk)) {
            destroyBuffer(chunk);deviceError();return false;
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

InstanceAllocation VulkanDevice::allocateInstances(size_t count) {
    if (!m_frameActive || !count || count > RHI::kMaxQuadsPerBatch) return {};
    VkBuffer buffer = VK_NULL_HANDLE; VkDeviceSize offset = 0; void* data = nullptr;
    if (!allocateInstances(m_frames[m_frame], count * sizeof(QuadInstance), buffer, offset, data)) return {};
    return {static_cast<QuadInstance*>(data), (uint64_t)buffer, static_cast<size_t>(offset), count};
}

void VulkanDevice::submitAllocatedBatch(const BatchDrawDesc& desc, const InstanceAllocation& allocation) {
    if (!m_frameActive || !allocation.data || !desc.quadCount || desc.quadCount > allocation.capacity) return;
    VkBuffer buffer = (VkBuffer)allocation.token;
    auto& frame = m_frames[m_frame];
    if (frame.chunkIndex < frame.instanceChunks.size() && frame.instanceChunks[frame.chunkIndex].buffer == buffer &&
        frame.chunkOffset == allocation.offset + allocation.capacity * sizeof(QuadInstance))
        frame.chunkOffset = allocation.offset + desc.quadCount * sizeof(QuadInstance);
    if(!prepareTextureReads(desc.textures,desc.textureCount,desc.shader==kDefaultShader?
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT:VK_PIPELINE_STAGE_VERTEX_SHADER_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT)) return;
    ensureRendering();
    if (!m_renderingActive) return;
    m_frameCounters.uploadBytes += desc.quadCount * sizeof(QuadInstance);
    ++m_frameCounters.transientDraws;
    drawInstances(buffer, allocation.offset, desc.quadCount, desc.textures, desc.textureCount, desc.samplers,
                  desc.blend, desc.viewProjection, desc.lighting, desc.lightingRevision, desc.shader, desc.textureMask);
}

void VulkanDevice::submitBatch(const BatchDrawDesc& desc) {
    ++m_frameCounters.transientDraws;
    m_frameCounters.uploadBytes += desc.quadCount * sizeof(QuadInstance);
    if (!m_frameActive || desc.quadCount == 0 || !desc.instances) return;

    if(!prepareTextureReads(desc.textures,desc.textureCount,desc.shader==kDefaultShader?
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT:VK_PIPELINE_STAGE_VERTEX_SHADER_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT)) return;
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
                  desc.lightingRevision, desc.shader, desc.textureMask);
}

void VulkanDevice::drawInstances(VkBuffer instanceBuffer, VkDeviceSize instanceOffset,
                                 size_t quadCount, const TextureHandle* textures,
                                 size_t textureCount, const SamplerCode* samplers,
                                 BlendMode blend, const glm::mat4& viewProjection,
                                 const LightingUniforms* lighting,
                                 std::uint64_t lightingRevision, ShaderHandle shader, std::uint16_t textureMask) {
    VkPipeline pipeline = pipelineFor(targetFormat(m_currentTarget), blend, shader, specializedVariant(lighting,textureMask,textures,textureCount));
    if (!pipeline) {deviceError();return;}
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
    if(!prepareTextureReads(desc.textures,desc.textureCount,desc.shader==kDefaultShader?
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT:VK_PIPELINE_STAGE_VERTEX_SHADER_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT)) return;
    ensureRendering();
    if (!m_renderingActive) return;
    VkPipeline pipeline = meshPipelineFor(targetFormat(m_currentTarget), desc.blend, desc.shader);
    if (!pipeline) {deviceError();return;}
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
    m_frameCounters.uploadBytes += vbytes + ibytes;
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
    key.revision = m_textureBindingRevision;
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
        ++m_frameCounters.descriptorHits;
    } else {
        set = frame.setCache.size() < 4096 ? allocatePersistentSet(frame, m_setLayout) : allocateBatchSet(frame);
        if (!set) {
            deviceError();return false;
        }
        VkDescriptorImageInfo images[RHI::kMaxBatchTextures]{};
        for (size_t i = 0; i < RHI::kMaxBatchTextures; ++i) {
            const Texture* tex = lookupTexture(key.handles[i]);   // anahtar geçerli
            images[i].sampler = key.samplers[i] ? samplerFor(*tex, key.samplers[i])
                                                : tex->sampler;
            if(!images[i].sampler) {deviceError();return false;}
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
        ++m_frameCounters.descriptorWrites;
        if(frame.setCache.size()<4096) try {
            metadataAttempt("descriptor.metadata");frame.setCache.emplace(key,set);
        } catch(const std::bad_alloc&) {
            // The pool owns this valid set. Binding it uncached preserves the
            // requested image when optional CPU cache metadata cannot grow.
        }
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
bool VulkanDevice::createBloomPipeline() {
    if(m_bloomAttempted) return m_bloomPipeline!=VK_NULL_HANDLE;
    m_bloomAttempted=true;
    if(!m_computeSupported) return false;
    VkDescriptorSetLayoutBinding bindings[5]{};
    for(unsigned i=0;i<5;++i) {
        bindings[i].binding=i;bindings[i].descriptorCount=1;
        bindings[i].descriptorType=i?VK_DESCRIPTOR_TYPE_STORAGE_IMAGE:VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        bindings[i].stageFlags=VK_SHADER_STAGE_COMPUTE_BIT;
    }
    VkDescriptorSetLayoutCreateInfo setInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    setInfo.bindingCount=5;setInfo.pBindings=bindings;
    if(!vkOk(vkCreateDescriptorSetLayout(m_device,&setInfo,nullptr,&m_bloomSetLayout),"bloom set layout")) return false;
    VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT,0,16};
    VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layout.setLayoutCount=1;layout.pSetLayouts=&m_bloomSetLayout;
    layout.pushConstantRangeCount=1;layout.pPushConstantRanges=&range;
    if(!vkOk(vkCreatePipelineLayout(m_device,&layout,nullptr,&m_bloomLayout),"bloom layout")) return false;
    VkShaderModuleCreateInfo moduleInfo{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    moduleInfo.codeSize=sizeof(kBloomCompSPIRV);moduleInfo.pCode=kBloomCompSPIRV;
    VkShaderModule module=VK_NULL_HANDLE;
    if(!vkOk(vkCreateShaderModule(m_device,&moduleInfo,nullptr,&module),"bloom shader")) return false;
    VkComputePipelineCreateInfo pipeline{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    pipeline.stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    pipeline.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;pipeline.stage.module=module;pipeline.stage.pName="main";
    pipeline.layout=m_bloomLayout;
    const auto result=vkCreateComputePipelines(m_device,m_pipelineCache,1,&pipeline,nullptr,&m_bloomPipeline);
    vkDestroyShaderModule(m_device,module,nullptr);
    return vkOk(result,"bloom pipeline");
}

bool VulkanDevice::downsampleBloom(const BloomDownsampleDesc& desc) {
    if(!m_frameActive || desc.levels<2 || desc.levels>4) return false;
    Texture* input=lookupTexture(desc.source);
    if(!input || input->format!=VK_FORMAT_R16G16B16A16_SFLOAT) return false;
    Texture* targets[4];int width=input->width,height=input->height;
    TextureSetKey key;key.revision=m_textureBindingRevision;key.handles[0]=desc.source;
    for(unsigned i=0;i<desc.levels;++i) {
        if(!desc.targets[i] || width%2 || height%2) return false;
        const auto handle=renderTargetTexture(desc.targets[i]);auto* t=lookupTexture(handle);
        width/=2;height/=2;
        if(!t || t==input || !t->storage || t->format!=VK_FORMAT_R16G16B16A16_SFLOAT || t->width!=width || t->height!=height) return false;
        for(unsigned j=0;j<i;++j) if(t==targets[j]) return false;
        targets[i]=t;key.handles[i+1]=handle;
    }
    if(!createBloomPipeline()) return false;
    auto& frame=m_frames[m_frame];VkDescriptorSet set=VK_NULL_HANDLE;
    const auto cached=frame.bloomSetCache.find(key);
    if(cached!=frame.bloomSetCache.end()) {set=cached->second;++m_frameCounters.descriptorHits;}
    else {
        const bool persistent=frame.setCache.size()+frame.postSetCache.size()+frame.bloomSetCache.size()<4096;
        set=persistent?allocatePersistentSet(frame,m_bloomSetLayout):allocateBatchSet(frame,m_bloomSetLayout);
        if(!set) return false;
        VkDescriptorImageInfo images[5]{};VkWriteDescriptorSet writes[5]{};
        for(unsigned i=0;i<5;++i) {
            const auto* t=i?targets[std::min(i-1,desc.levels-1)]:input;
            images[i].imageView=t->view;images[i].sampler=i?VK_NULL_HANDLE:t->sampler;
            images[i].imageLayout=i?VK_IMAGE_LAYOUT_GENERAL:VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            writes[i].sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;writes[i].dstSet=set;writes[i].dstBinding=i;
            writes[i].descriptorCount=1;writes[i].pImageInfo=&images[i];
            writes[i].descriptorType=i?VK_DESCRIPTOR_TYPE_STORAGE_IMAGE:VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        }
        vkUpdateDescriptorSets(m_device,5,writes,0,nullptr);m_frameCounters.descriptorWrites+=5;
        if(persistent) frame.bloomSetCache.emplace(key,set);
    }
    flushPendingClear();endRendering();
    useTexture(m_cmd,*input,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_ACCESS_SHADER_READ_BIT);
    for(unsigned i=0;i<desc.levels;++i)
        useTexture(m_cmd,*targets[i],VK_IMAGE_LAYOUT_GENERAL,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_ACCESS_SHADER_WRITE_BIT);
    vkCmdBindPipeline(m_cmd,VK_PIPELINE_BIND_POINT_COMPUTE,m_bloomPipeline);
    vkCmdBindDescriptorSets(m_cmd,VK_PIPELINE_BIND_POINT_COMPUTE,m_bloomLayout,0,1,&set,0,nullptr);
    struct Params { std::uint32_t levels;float threshold,knee;std::uint32_t pad; } pc{desc.levels,desc.threshold,desc.knee,0};
    vkCmdPushConstants(m_cmd,m_bloomLayout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(pc),&pc);
    vkCmdDispatch(m_cmd,(targets[0]->width+7)/8,(targets[0]->height+7)/8,1);
    resetBindingState();
    return true;
}

void VulkanDevice::drawFullscreen(const FullscreenDesc& desc) {
    if (!m_frameActive || !prepareTextureReads(desc.textures,2,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT)) return;
    ensureRendering(desc.overwritesTarget && !desc.additive);
    if (!m_renderingActive) return;
    const std::uint32_t features=(desc.params[0].y>.5f?1u:0u)|(desc.params[1].w>.5f?2u:0u)|(desc.params[3].w>.5f?4u:0u);
    VkPipeline pipeline = postPipelineFor(targetFormat(m_currentTarget), desc.additive,desc.pass,features);
    if (!pipeline) {deviceError();return;}

    FrameResources& frame = m_frames[m_frame];
    TextureSetKey key;key.revision=m_textureBindingRevision;
    key.handles[0]=desc.textures[0];key.handles[1]=desc.textures[1]?desc.textures[1]:desc.textures[0];
    VkDescriptorSet set=VK_NULL_HANDLE;
    const auto cached=frame.postSetCache.find(key);
    if(cached!=frame.postSetCache.end()) {set=cached->second;++m_frameCounters.descriptorHits;}
    else {
    set=frame.postSetCache.size()+frame.setCache.size()<4096 ? allocatePersistentSet(frame,m_postSetLayout) : allocateBatchSet(frame,m_postSetLayout);
    if(!set) return;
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
    m_frameCounters.descriptorWrites += 2;
    if(frame.postSetCache.size()+frame.setCache.size()<4096) frame.postSetCache.emplace(key,set);
    }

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
    if (!lighting) { outSet = m_unlitSet; outOffset = 0; return outSet != VK_NULL_HANDLE; }

    FrameResources& frame = m_frames[m_frame];
    const std::uint64_t key = lighting ? revision : 0;
    const auto found = revision ? frame.lightingCache.find(key) : frame.lightingCache.end();
    if (found != frame.lightingCache.end()) {
        outSet = found->second.first;
        outOffset = found->second.second;
        return true;
    }
    constexpr VkDeviceSize kChunkBytes = 64 * 1024;
    const VkDeviceSize stride =
        (sizeof(TiledLights::Block) + m_uboAlignment - 1) / m_uboAlignment * m_uboAlignment;
    if (frame.uboChunk < frame.uboChunks.size() && frame.uboOffset + stride > kChunkBytes) {
        ++frame.uboChunk;
        frame.uboOffset = 0;
    }
    if (frame.uboChunk == frame.uboChunks.size()) {
        frame.uboChunks.reserve(frame.uboChunks.size()+1);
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
        info.range = sizeof(TiledLights::Block);
        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = chunk.set;
        write.dstBinding = 0;
        write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
        write.descriptorCount = 1;
        write.pBufferInfo = &info;
        vkUpdateDescriptorSets(m_device, 1, &write, 0, nullptr);
        ++m_frameCounters.descriptorWrites;
    }
    static const LightingUniforms kUnlit{ { 1.f, 1.f, 1.f, 0.f }, { 0.f, 0.f, 0.f, 0.f }, {} };
    const auto block=TiledLights::build(lighting ? *lighting : kUnlit);
    std::memcpy(static_cast<unsigned char*>(chunk.buffer.mapped) + frame.uboOffset,&block,sizeof(block));
    outSet = chunk.set;
    outOffset = static_cast<uint32_t>(frame.uboOffset);
    frame.uboOffset += stride;
    if(revision) frame.lightingCache.emplace(key, std::make_pair(outSet, outOffset));
    return true;
}

void VulkanDevice::finishTextureUpload(VkCommandBuffer cmd,Texture& tex) {
    int width=tex.width,height=tex.height;
    for(std::uint32_t mip=1;mip<tex.mipLevels;++mip) {
        useTexture(cmd,tex,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_TRANSFER_READ_BIT,mip-1,1);
        useTexture(cmd,tex,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_TRANSFER_WRITE_BIT,mip,1);
        VkImageBlit blit{};blit.srcSubresource={VK_IMAGE_ASPECT_COLOR_BIT,mip-1,0,1};
        blit.dstSubresource={VK_IMAGE_ASPECT_COLOR_BIT,mip,0,1};
        blit.srcOffsets[1]={width,height,1};blit.dstOffsets[1]={std::max(width/2,1),std::max(height/2,1),1};
        vkCmdBlitImage(cmd,tex.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,tex.image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&blit,VK_FILTER_LINEAR);
        width=std::max(width/2,1);height=std::max(height/2,1);
    }
    useTexture(cmd,tex,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_PIPELINE_STAGE_VERTEX_SHADER_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,VK_ACCESS_SHADER_READ_BIT);
}

void VulkanDevice::recordTextureUpload(VkCommandBuffer cmd,Texture& tex,VkBuffer staging,VkDeviceSize offset) {
    useTexture(cmd,tex,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_TRANSFER_WRITE_BIT,0,1);
    VkBufferImageCopy copy{};copy.bufferOffset=offset;copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
    copy.imageExtent={std::uint32_t(tex.width),std::uint32_t(tex.height),1};
    vkCmdCopyBufferToImage(cmd,staging,tex.image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&copy);
    finishTextureUpload(cmd,tex);
}

// Kare içindeyse kopya karenin komut buffer'ına eklenir (açık rendering
// kapsamı kapatılır; sonraki çizim LOAD ile yeniden açar) — GPU sırası korunur.
// Kare dışındaysa tek seferlik bir komut buffer'ı ile yüklenir.
void VulkanDevice::updateTexture(TextureHandle texture, const void* rgbaPixels) {
    Texture* tex = lookupTexture(texture);
    if (!tex || !rgbaPixels || tex->isRenderTarget) return;
    const auto* rgba=static_cast<const std::uint8_t*>(rgbaPixels);
    const bool solidWhite=tex->width==1 && tex->height==1 &&
        rgba[0]==255 && rgba[1]==255 && rgba[2]==255 && rgba[3]==255;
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
        ScopeExit stagingRollback([&]{destroyBuffer(staging);});
        VkCommandBuffer cmd=beginOneShot();if(!cmd) return;
        Texture updated=*tex;recordTextureUpload(cmd,updated,staging.buffer,0);
        if(!endOneShot(cmd,&staging)) return;
        updated.solidWhite=solidWhite;*tex=updated;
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
    tex->solidWhite=solidWhite;
    frame.stagingOffset += (bytes + 15) & ~VkDeviceSize(15);
}

// ═══════════════════════════════════════════════════════════════════════════
//  Kalıcı instance tamponları
// ═══════════════════════════════════════════════════════════════════════════
// Silme ve güncelleme ertelenir: tamponu okuyan kareler henüz bitmemiş
// olabilir. Bu kare yuvası bir sonraki sefer başladığında (fence beklendikten
// sonra) daha önce gönderilen BÜTÜN kareler bitmiştir → güvenle silinir.
void VulkanDevice::collectRetiredBuffers(bool all) {
    auto ready = [&](const RetainedVersion& v) { return all || (!hasDeviceError() && m_queueTimeline.ready(v.completion,v.lastUse,m_completedSerial)); };
    for (auto& v : m_retiredBuffers) if (ready(v)) destroyBuffer(v.buffer);
    m_retiredBuffers.erase(std::remove_if(m_retiredBuffers.begin(), m_retiredBuffers.end(), ready), m_retiredBuffers.end());
    auto pipelineReady=[&](const RetiredPipeline& p){return all || (!hasDeviceError() && m_queueTimeline.ready(p.completion,p.frame,m_completedSerial));};
    for(auto& pipeline:m_retiredPipelines) if(pipelineReady(pipeline)) vkDestroyPipeline(m_device,pipeline.pipeline,nullptr);
    m_retiredPipelines.erase(std::remove_if(m_retiredPipelines.begin(),m_retiredPipelines.end(),pipelineReady),m_retiredPipelines.end());
}

void VulkanDevice::deferDestroy(Buffer& buffer) {
    if (!buffer.buffer) return;
    if (m_frames.empty()) { destroyBuffer(buffer); return; }
    m_retiredBuffers.push_back({buffer,m_frameSerial,m_queueTimeline.latest()});
    buffer = Buffer{};
}

std::uint8_t VulkanDevice::specializedVariant(const LightingUniforms* lighting,std::uint16_t mask,
                                               const TextureHandle* textures,size_t count) const {
    const auto variant=RHI::batchVariant(lighting,mask);
    if(!m_solidTextures || !variant || !mask || (mask&(mask-1)) || !textures) return variant;
    unsigned slot=0;while((mask>>slot)!=1) ++slot;
    const auto* texture=slot<count?lookupTexture(textures[slot]):nullptr;
    return texture && texture->solidWhite ? 18 : variant;
}

VkPipeline VulkanDevice::spritePipelineFor(VkFormat format,BlendMode blend,std::uint8_t variant) {
    for(const auto& entry:m_spritePipelines)
        if(entry.format==format && entry.blend==blend && entry.variant==variant) return entry.pipeline;
    const auto fragment=variant==19?m_solidSpriteFrag:m_spriteColorMode?m_spriteColorFrag:(variant && m_halfFragModule?m_halfFragModule:m_fragModule);
    m_spritePipelines.reserve(m_spritePipelines.size()+1);
    auto pipeline=createBatchPipeline(format,blend,false,fragment,VK_NULL_HANDLE,variant,true);
    if(pipeline) m_spritePipelines.push_back({format,blend,variant,pipeline});
    return pipeline;
}
InstanceBufferHandle VulkanDevice::createSpriteBuffer(const SpriteStreamUpdate& update) {
    if(hasDeviceError() || !SpriteStreamHistory::validUpdate(update) || !RHI::bufferRangeFits(std::max<size_t>(update.count,1),32,maxBufferBytes())) return 0;
    try {
        size_t slot=0;while(slot<m_sprites.size() && m_sprites[slot].alive) ++slot;
        if(slot==m_sprites.size()) m_sprites.emplace_back();
        const auto handle=m_spriteSlots.create(slot);if(!handle) return 0;
        m_sprites[slot].alive=true;
        try {updateSpriteBuffer(handle,update);} catch(const std::bad_alloc&) {deviceError();}
        if(hasDeviceError()) {
            // A device-local upload may already have been submitted. Keep its
            // buffers owned until shutdown; a failed device cannot reuse slots.
            m_spriteSlots.erase(handle);return 0;
        }
        return handle;
    } catch(const std::bad_alloc&) {return 0;}
}
std::uint64_t VulkanDevice::uploadSpriteRanges(Buffer& destination,const void* source,const std::vector<InstanceRange>& ranges) {
    VkDeviceSize bytes=0;for(const auto& range:ranges) bytes+=range.count*32;
    if(!bytes) return 0;
    Buffer temporary;ScopeExit cleanup([&]{destroyBuffer(temporary);});
    Buffer* staging=&temporary;VkDeviceSize offset=0;
    if(m_frameActive) {
        auto& frame=m_frames[m_frame];
        if(frame.stagingOffset+bytes>frame.staging.size) {
            deferDestroy(frame.staging);
            if(!createBuffer(std::max<VkDeviceSize>(bytes*2,256*1024),VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,frame.staging)) {deviceError();return 0;}
            frame.stagingOffset=0;
        }
        staging=&frame.staging;offset=frame.stagingOffset;
        frame.stagingOffset+=(bytes+15)&~VkDeviceSize(15);
        endRendering();
    } else if(!createBuffer(bytes,VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,temporary)) {deviceError();return 0;}
    std::vector<VkBufferCopy> copies;copies.reserve(ranges.size());
    for(const auto& range:ranges) if(range.count) {
        const VkDeviceSize size=range.count*32;
        std::memcpy(static_cast<unsigned char*>(staging->mapped)+offset,
            static_cast<const unsigned char*>(source)+range.first*32,static_cast<size_t>(size));
        copies.push_back({offset,range.first*32,size});offset+=size;
    }
    VkCommandBuffer cmd=m_frameActive?m_cmd:beginOneShot();
    if(!cmd) {destroyBuffer(temporary);deviceError();return 0;}
    vkCmdCopyBuffer(cmd,staging->buffer,destination.buffer,static_cast<uint32_t>(copies.size()),copies.data());
    VkBufferMemoryBarrier barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
    barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask=VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT|VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    barrier.buffer=destination.buffer;barrier.offset=0;barrier.size=VK_WHOLE_SIZE;
    vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_VERTEX_INPUT_BIT|VK_PIPELINE_STAGE_VERTEX_SHADER_BIT|VK_PIPELINE_STAGE_TRANSFER_BIT,0,
        0,nullptr,1,&barrier,0,nullptr);
    if(!m_frameActive && !endOneShot(cmd,&temporary)) {destroyBuffer(temporary);deviceError();return 0;}
    return bytes;
}

void VulkanDevice::updateSpriteBuffer(InstanceBufferHandle handle,const SpriteStreamUpdate& update) {
    if(!handle || m_spriteSlots.index(handle)>=m_sprites.size()) return;
    if(!RHI::bufferRangeFits(std::max<size_t>(update.count,1),32,maxBufferBytes())) {deviceError();return;}
    auto& sprite=m_sprites[m_spriteSlots.index(handle)];
    const bool resized=sprite.history.count()!=update.count;
    const bool initial=sprite.history.revision()==0;
    if(!sprite.alive || !sprite.history.record(update)) { deviceError(); return; }
    if(m_solidSprites && (initial || resized || update.appearanceRangeCount)) {
        // A positive SDF result may conservatively stick until a full update.
        // A negative result must include every newly changed appearance. Never
        // cast a non-finite/out-of-domain texCode to int on the CPU.
        const bool full=initial || resized || (update.appearanceRangeCount==1 &&
            update.appearanceRanges[0].first==0 && update.appearanceRanges[0].count==update.count);
        if(full) sprite.mayHaveSdf=false;
        const auto inspect=[&](size_t first,size_t count) {
            for(size_t i=first;!sprite.mayHaveSdf && i<first+count;++i) {
                const float code=update.appearances[i].texIndex;
                sprite.mayHaveSdf=!std::isfinite(code) || code<0 || code>2047 ||
                    (static_cast<unsigned>(code+.5f)&1024u)!=0;
            }
        };
        if(full) inspect(0,update.count);
        else for(size_t i=0;i<update.appearanceRangeCount && !sprite.mayHaveSdf;++i)
            inspect(update.appearanceRanges[i].first,update.appearanceRanges[i].count);
    }
    const auto completed=m_completedSerial;
    auto upload=[&](SpriteVersions& stream,const void* source,bool appearance,bool dirty) {
        if(!dirty && !resized && !stream.versions.empty()) {
            stream.versions[stream.current].revision=sprite.history.revision(); return;
        }
        size_t index=stream.current;
        if(stream.versions.empty() || stream.versions[index].lastUse>completed || stream.versions[index].capacity<update.count) {
            index=0;
            while(index<stream.versions.size() && (stream.versions[index].lastUse>completed || stream.versions[index].capacity<update.count)) ++index;
            if(index==stream.versions.size()) {
                stream.versions.reserve(stream.versions.size()+1);
                SpriteVersion version; version.capacity=RHI::grownBufferCapacity(update.count,256,maxBufferBytes()/32);
                const auto usage=VK_BUFFER_USAGE_VERTEX_BUFFER_BIT|VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|
                    (m_deviceLocalStreams?VK_BUFFER_USAGE_TRANSFER_DST_BIT:0);
                const auto memory=m_deviceLocalStreams?VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT:
                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
                if(!createBuffer(version.capacity*32,usage,memory,version.buffer)) { deviceError(); return; }
                stream.versions.push_back(version);
            }
        }
        stream.current=index; auto& version=stream.versions[index];
        auto ranges=sprite.history.since(version.revision);
        const auto& changed=appearance?ranges.appearances:ranges.transforms;
        const auto bytes=version.buffer.mapped?SpriteStreamHistory::copy(version.buffer.mapped,source,32,changed):
            uploadSpriteRanges(version.buffer,source,changed);
        m_frameCounters.uploadBytes+=bytes;
        (appearance?m_frameCounters.appearanceBytes:m_frameCounters.transformBytes)+=bytes;
        version.revision=sprite.history.revision(); version.lastUse=0;
    };
    upload(sprite.transforms,update.transforms,false,update.transformRangeCount!=0);
    upload(sprite.appearances,update.appearances,true,update.appearanceRangeCount!=0);
}
void VulkanDevice::destroySpriteBuffer(InstanceBufferHandle handle) {
    if(!handle || m_spriteSlots.index(handle)>=m_sprites.size()) return;
    auto& sprite=m_sprites[m_spriteSlots.index(handle)];
    for(auto* stream:{&sprite.transforms,&sprite.appearances}) for(auto& version:stream->versions) deferDestroy(version.buffer);
    sprite=SpriteBuffer{};
    m_spriteSlots.erase(handle);
}
bool VulkanDevice::createOrderedResources() {
    if(m_pullLayout && m_pullVertModule && (!m_spriteColorMode || m_spriteColorPull)) return true;
    ScopeExit rollback([&]{
        if(m_spriteColorPull) vkDestroyShaderModule(m_device,m_spriteColorPull,nullptr);
        if(m_pullVertModule) vkDestroyShaderModule(m_device,m_pullVertModule,nullptr);
        if(m_pullLayout) vkDestroyPipelineLayout(m_device,m_pullLayout,nullptr);
        if(m_pullSetLayout) vkDestroyDescriptorSetLayout(m_device,m_pullSetLayout,nullptr);
        m_spriteColorPull=m_pullVertModule=VK_NULL_HANDLE;m_pullLayout=VK_NULL_HANDLE;m_pullSetLayout=VK_NULL_HANDLE;
    });
    VkDescriptorSetLayoutBinding bindings[3]{};
    for(uint32_t i=0;i<3;++i) bindings[i]={i,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_VERTEX_BIT,nullptr};
    VkDescriptorSetLayoutCreateInfo setInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    setInfo.bindingCount=3;setInfo.pBindings=bindings;
    if(!vkOk(vkCreateDescriptorSetLayout(m_device,&setInfo,nullptr,&m_pullSetLayout),"sprite order layout")) return false;
    const VkDescriptorSetLayout sets[]={m_setLayout,m_lightingSetLayout,m_pullSetLayout};
    VkPushConstantRange push{VK_SHADER_STAGE_VERTEX_BIT,0,sizeof(PushConstants)};
    VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layout.setLayoutCount=3;layout.pSetLayouts=sets;layout.pushConstantRangeCount=1;layout.pPushConstantRanges=&push;
    if(!vkOk(vkCreatePipelineLayout(m_device,&layout,nullptr,&m_pullLayout),"sprite order pipeline layout")) return false;
    VkShaderModuleCreateInfo module{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    module.pCode=m_halfIO?kSpritePullIoVertSPIRV:kSpritePullVertSPIRV;
    module.codeSize=m_halfIO?sizeof(kSpritePullIoVertSPIRV):sizeof(kSpritePullVertSPIRV);
    if(!vkOk(vkCreateShaderModule(m_device,&module,nullptr,&m_pullVertModule),"sprite order vertex shader")) return false;
    if(m_spriteColorMode) {
        const bool packed=m_spriteColorMode==2;
        module.pCode=packed?kSpritePullPackedVertSPIRV:kSpritePullFlatVertSPIRV;
        module.codeSize=packed?sizeof(kSpritePullPackedVertSPIRV):sizeof(kSpritePullFlatVertSPIRV);
        if(!vkOk(vkCreateShaderModule(m_device,&module,nullptr,&m_spriteColorPull),"sprite color order shader")) return false;
    }
    rollback.release();return true;
}
size_t VulkanDevice::maxSpriteOrderingRecords() const {
    return m_orderedSupported ? RHI::spriteOrderingLimit(m_maxStorageBufferRange) : 0;
}
void VulkanDevice::submitOrderedSprites(const RetainedDrawDesc& desc,InstanceBufferHandle order) {
    if(!m_frameActive || !desc.count || !desc.buffer || m_spriteSlots.index(desc.buffer)>=m_sprites.size() || !order || m_retainedSlots.index(order)>=m_retained.size()) return;
    auto& sprite=m_sprites[m_spriteSlots.index(desc.buffer)];auto& sequence=m_retained[m_retainedSlots.index(order)];
    if(!sprite.alive || sprite.transforms.versions.empty() || sprite.appearances.versions.empty() ||
       !sequence.buffer.buffer || desc.first != 0 || RHI::packedOrderBlocks(desc.count)>sequence.count ||
       sprite.history.count()>maxSpriteOrderingRecords() ||
       !RHI::bufferRangeFits(desc.count,8,m_maxStorageBufferRange) || !createOrderedResources()) {deviceError();return;}
    auto& transform=sprite.transforms.versions[sprite.transforms.current];
    auto& appearance=sprite.appearances.versions[sprite.appearances.current];
    transform.lastUse=appearance.lastUse=sequence.lastUse=m_frameSerial;
    if(!prepareTextureReads(desc.textures,desc.textureCount,desc.shader==kDefaultShader?
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT:VK_PIPELINE_STAGE_VERTEX_SHADER_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT)) return;
    ensureRendering();if(!m_renderingActive) return;
    const uint8_t variant=RHI::batchVariant(desc.lighting,desc.textureMask)|128u;
    const auto format=targetFormat(m_currentTarget);VkPipeline pipeline=VK_NULL_HANDLE;
    for(const auto& entry:m_spritePipelines) if(entry.format==format && entry.blend==desc.blend && entry.variant==variant) {pipeline=entry.pipeline;break;}
    if(!pipeline) {
        m_spritePipelines.reserve(m_spritePipelines.size()+1);
        pipeline=createBatchPipeline(format,desc.blend,false,m_spriteColorMode?m_spriteColorFrag:((variant&127u) && m_halfFragModule?m_halfFragModule:m_fragModule),
            VK_NULL_HANDLE,variant,true,m_pullLayout);
        if(pipeline) m_spritePipelines.push_back({format,desc.blend,variant,pipeline});
    }
    auto& frame=m_frames[m_frame];
    if(!pipeline) {deviceError();return;}
    const OrderSetKey key{{transform.buffer.buffer,appearance.buffer.buffer,sequence.buffer.buffer},
        {transform.buffer.bindingRevision,appearance.buffer.bindingRevision,sequence.buffer.bindingRevision},
        {sprite.history.count()*32,sprite.history.count()*32,desc.count*8}};
    auto cached=frame.orderSetCache.find(key);
    VkDescriptorSet set=VK_NULL_HANDLE;
    if(cached!=frame.orderSetCache.end()) {
        set=cached->second;++m_frameCounters.descriptorHits;
    } else {
        set=allocatePersistentSet(frame,m_pullSetLayout);
        if(!set) {deviceError();return;}
    const VkDescriptorBufferInfo buffers[]={{transform.buffer.buffer,0,sprite.history.count()*32},
        {appearance.buffer.buffer,0,sprite.history.count()*32},{sequence.buffer.buffer,0,desc.count*8}};
    VkWriteDescriptorSet writes[3]{};
    for(uint32_t i=0;i<3;++i) {
        writes[i].sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;writes[i].dstSet=set;writes[i].dstBinding=i;
        writes[i].descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;writes[i].descriptorCount=1;writes[i].pBufferInfo=&buffers[i];
    }
        vkUpdateDescriptorSets(m_device,3,writes,0,nullptr);m_frameCounters.descriptorWrites+=3;
        frame.orderSetCache.emplace(key,set);
    }
    if(!bindDrawState(pipeline,transform.buffer.buffer,0,desc.textures,desc.textureCount,desc.samplers,
        desc.viewProjection,desc.lighting,desc.lightingRevision)) {deviceError();return;}
    vkCmdBindDescriptorSets(m_cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,m_pullLayout,2,1,&set,0,nullptr);
    if(!m_indexBufferBound) {vkCmdBindIndexBuffer(m_cmd,m_indexBuffer.buffer,0,VK_INDEX_TYPE_UINT32);m_indexBufferBound=true;}
    vkCmdDrawIndexed(m_cmd,6,static_cast<uint32_t>(desc.count),0,0,0);
    ++m_frameCounters.retainedDraws;++m_frameCounters.gpuOrderDraws;
}

void VulkanDevice::submitSpriteBuffer(const RetainedDrawDesc& desc) {
    if(!m_frameActive || !desc.buffer || m_spriteSlots.index(desc.buffer)>=m_sprites.size() || !desc.count) return;
    auto& sprite=m_sprites[m_spriteSlots.index(desc.buffer)];
    if(!sprite.alive || sprite.transforms.versions.empty() || sprite.appearances.versions.empty() || desc.first>=sprite.history.count()) return;
    auto& appearance=sprite.appearances.versions[sprite.appearances.current];
    auto& version=sprite.transforms.versions[sprite.transforms.current]; appearance.lastUse=version.lastUse=m_frameSerial;
    if(!prepareTextureReads(desc.textures,desc.textureCount,desc.shader==kDefaultShader?
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT:VK_PIPELINE_STAGE_VERTEX_SHADER_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT)) return;
    ensureRendering(); if(!m_renderingActive) return;
    auto variant=specializedVariant(desc.lighting,desc.textureMask,desc.textures,desc.textureCount);
    if(m_solidSprites && variant==18 && !sprite.mayHaveSdf && desc.shader==kDefaultShader) variant=19;
    auto pipeline=spritePipelineFor(targetFormat(m_currentTarget),desc.blend,variant);
    if(!pipeline || !bindDrawState(pipeline,version.buffer.buffer,desc.first*32,desc.textures,desc.textureCount,
        desc.samplers,desc.viewProjection,desc.lighting,desc.lightingRevision)) { deviceError(); return; }
    VkDeviceSize appearanceOffset=desc.first*32;
    vkCmdBindVertexBuffers(m_cmd,1,1,&appearance.buffer.buffer,&appearanceOffset);
    if(!m_indexBufferBound) { vkCmdBindIndexBuffer(m_cmd,m_indexBuffer.buffer,0,VK_INDEX_TYPE_UINT32); m_indexBufferBound=true; }
    vkCmdDrawIndexed(m_cmd,6,static_cast<uint32_t>(std::min(desc.count,sprite.history.count()-desc.first)),0,0,0);
    ++m_frameCounters.retainedDraws;
}

void VulkanDevice::submitIndexedSprites(const RetainedDrawDesc& desc) {
    if(!m_frameActive || !m_indexedSupported || !desc.buffer || m_spriteSlots.index(desc.buffer)>=m_sprites.size() ||
       !desc.count || !desc.textures || desc.textureCount!=IndexedTextures::Count || desc.shader!=kDefaultShader) return;
    auto& sprite=m_sprites[m_spriteSlots.index(desc.buffer)];
    if(!sprite.alive || sprite.transforms.versions.empty() || sprite.appearances.versions.empty() || desc.first>=sprite.history.count()) return;
    const Texture* fallback=lookupTexture(desc.textures[0]); if(!fallback) return;
    IndexedTextures::Key key; key.revision=m_textureBindingRevision;
    for(size_t i=0;i<IndexedTextures::Count;++i) {
        const bool valid=lookupTexture(desc.textures[i])!=nullptr;
        key.textures[i]=valid?desc.textures[i]:desc.textures[0];
        key.samplers[i]=valid && desc.samplers?desc.samplers[i]:0;
    }
    auto& frame=m_frames[m_frame];
    VkDescriptorSet set=VK_NULL_HANDLE;
    const auto cached=frame.indexedCache.find(key);
    if(cached!=frame.indexedCache.end()) {set=cached->second; ++m_frameCounters.descriptorHits;}
    else {
        constexpr uint32_t setsPerPool=64;
        if(frame.indexedSets==setsPerPool) {++frame.indexedPool;frame.indexedSets=0;}
        if(frame.indexedPool==frame.indexedPools.size()) {
            VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,setsPerPool*IndexedTextures::Count};
            VkDescriptorPoolCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
            info.flags=m_indexedUpdateAfterBind?VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT:0;info.maxSets=setsPerPool;
            info.poolSizeCount=1;info.pPoolSizes=&size;
            frame.indexedPools.reserve(frame.indexedPools.size()+1);
            VkDescriptorPool pool=VK_NULL_HANDLE;
            if(!vkOk(vkCreateDescriptorPool(m_device,&info,nullptr,&pool),"indexed descriptor pool")) {deviceError();return;}
            frame.indexedPools.push_back(pool);
        }
        VkDescriptorSetAllocateInfo allocation{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        allocation.descriptorPool=frame.indexedPools[frame.indexedPool];allocation.descriptorSetCount=1;
        allocation.pSetLayouts=&m_indexedSetLayout;
        if(!vkOk(vkAllocateDescriptorSets(m_device,&allocation,&set),"indexed descriptor set")) {deviceError();return;}
        ++frame.indexedSets;
        std::array<VkDescriptorImageInfo,IndexedTextures::Count> images{};
        for(size_t i=0;i<images.size();++i) {
            const Texture* texture=lookupTexture(static_cast<TextureHandle>(key.textures[i]));
            images[i]={key.samplers[i]?samplerFor(*texture,key.samplers[i]):texture->sampler,
                       texture->view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            if(!images[i].sampler) {deviceError();return;}
        }
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet=set;write.dstBinding=0;write.descriptorCount=IndexedTextures::Count;
        write.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;write.pImageInfo=images.data();
        vkUpdateDescriptorSets(m_device,1,&write,0,nullptr);++m_frameCounters.descriptorWrites;
        frame.indexedCache.emplace(key,set);
    }
    const auto format=targetFormat(m_currentTarget);
    const uint8_t variant=RHI::batchVariant(desc.lighting,0)?1:0;
    VkPipeline pipeline=VK_NULL_HANDLE;
    for(const auto& entry:m_indexedPipelines) if(entry.format==format && entry.blend==desc.blend && entry.variant==variant) {pipeline=entry.pipeline;break;}
    if(!pipeline) {
        m_indexedPipelines.reserve(m_indexedPipelines.size()+1);
        pipeline=createBatchPipeline(format,desc.blend,false,variant && m_indexedHalfFrag?m_indexedHalfFrag:m_indexedFrag,
                                     VK_NULL_HANDLE,variant,true,m_indexedLayout);
        if(pipeline) m_indexedPipelines.push_back({format,desc.blend,variant,pipeline});
    }
    VkDescriptorSet lightingSet;uint32_t lightingOffset=0;
    if(!pipeline || !lightingBlock(desc.lighting,desc.lightingRevision,lightingSet,lightingOffset)) {deviceError();return;}
    if(!prepareTextureReads(desc.textures,desc.textureCount,desc.shader==kDefaultShader?
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT:VK_PIPELINE_STAGE_VERTEX_SHADER_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT)) return;
    ensureRendering();if(!m_renderingActive) return;
    auto& transform=sprite.transforms.versions[sprite.transforms.current];
    auto& appearance=sprite.appearances.versions[sprite.appearances.current];
    transform.lastUse=appearance.lastUse=m_frameSerial;
    vkCmdBindPipeline(m_cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline);
    const VkDescriptorSet sets[]={set,lightingSet};
    vkCmdBindDescriptorSets(m_cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,m_indexedLayout,0,2,sets,1,&lightingOffset);
    const VkBuffer buffers[]={transform.buffer.buffer,appearance.buffer.buffer};
    const VkDeviceSize offsets[]={desc.first*32,desc.first*32};
    vkCmdBindVertexBuffers(m_cmd,0,2,buffers,offsets);
    const PushConstants pc{desc.viewProjection,m_currentTarget==kDefaultRenderTarget?-1.f:1.f};
    vkCmdPushConstants(m_cmd,m_indexedLayout,VK_SHADER_STAGE_VERTEX_BIT,0,sizeof(pc),&pc);
    vkCmdBindIndexBuffer(m_cmd,m_indexBuffer.buffer,0,VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexed(m_cmd,6,static_cast<uint32_t>(std::min(desc.count,sprite.history.count()-desc.first)),0,0,0);
    ++m_frameCounters.retainedDraws;
    // Set 0 uses a different layout. Legacy cached bindings are no longer compatible.
    resetBindingState();
}

InstanceBufferHandle VulkanDevice::createInstanceBuffer(const QuadInstance* data,size_t count) {
    if(!m_device || hasDeviceError() || !RHI::bufferRangeFits(std::max<size_t>(count,1),sizeof(QuadInstance),maxBufferBytes())) return kInvalidInstanceBuffer;
    try {
        RetainedBuffer rb;ScopeExit rollback([&]{destroyBuffer(rb.buffer);});
        const auto bytes=VkDeviceSize(std::max<size_t>(count,1))*sizeof(QuadInstance);
        if(!createBuffer(bytes,VK_BUFFER_USAGE_VERTEX_BUFFER_BIT|VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,rb.buffer)) return kInvalidInstanceBuffer;
        if(data) std::memcpy(rb.buffer.mapped,data,count*sizeof(QuadInstance));
        rb.count=data?count:0;
        size_t index=0;while(index<m_retained.size() && m_retained[index].buffer.buffer) ++index;
        if(index==m_retained.size()) m_retained.emplace_back();
        metadataAttempt("instance.metadata");const auto handle=m_retainedSlots.create(index);if(!handle) return kInvalidInstanceBuffer;
        m_retained[index]=std::move(rb);rollback.release();
        m_frameCounters.uploadBytes+=data?count*sizeof(QuadInstance):0;return handle;
    } catch(const std::bad_alloc&) {return kInvalidInstanceBuffer;}
}

void VulkanDevice::updateInstanceBuffer(InstanceBufferHandle buffer, const QuadInstance* data,
                                        size_t count) {
    if(!RHI::bufferRangeFits(std::max<size_t>(count,1),sizeof(QuadInstance),maxBufferBytes())) {deviceError();return;}
    m_frameCounters.uploadBytes += data ? count * sizeof(QuadInstance) : 0;
    if (buffer == kInvalidInstanceBuffer || m_retainedSlots.index(buffer) >= m_retained.size()) return;
    RetainedBuffer& rb = m_retained[m_retainedSlots.index(buffer)];
    if (!rb.buffer.buffer) return;
    const VkDeviceSize bytes = std::max<size_t>(count, 1) * sizeof(QuadInstance);
    if (rb.lastUse > m_completedSerial || rb.buffer.size < bytes) {
        rb.previous.push_back({rb.buffer, rb.lastUse});
        rb.buffer = {};
        for (size_t i = 0; i < rb.previous.size(); ++i) {
            if (rb.previous[i].lastUse <= m_completedSerial && rb.previous[i].buffer.size >= bytes) {
                rb.buffer = rb.previous[i].buffer;
                rb.previous[i] = rb.previous.back(); rb.previous.pop_back();
                break;
            }
        }
        if (!rb.buffer.buffer) {
            const VkDeviceSize capacity=RHI::grownBufferCapacity(bytes,4096,maxBufferBytes());
            if (!createBuffer(capacity, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, rb.buffer)) {
                destroyBuffer(rb.buffer); deviceError(); rb.count = 0; return;
            }
        }
        auto tooSmall = [&](const RetainedVersion& v) { return v.lastUse <= m_completedSerial && v.buffer.size < bytes; };
        for (auto& v : rb.previous) if (tooSmall(v)) destroyBuffer(v.buffer);
        rb.previous.erase(std::remove_if(rb.previous.begin(), rb.previous.end(), tooSmall), rb.previous.end());
    }
    if (data) std::memcpy(rb.buffer.mapped, data, count * sizeof(QuadInstance));
    rb.count = data ? count : 0;
    rb.lastUse = 0;

}

void VulkanDevice::destroyInstanceBuffer(InstanceBufferHandle buffer) {
    if (buffer == kInvalidInstanceBuffer || m_retainedSlots.index(buffer) >= m_retained.size()) return;
    RetainedBuffer& rb = m_retained[m_retainedSlots.index(buffer)];
    deferDestroy(rb.buffer);
    for (auto& v : rb.previous) deferDestroy(v.buffer);
    rb = RetainedBuffer{};
    m_retainedSlots.erase(buffer);
}

bool VulkanDevice::createCullingResources() {
    VkDescriptorSetLayoutBinding bindings[4]{};
    for (uint32_t i = 0; i < 4; ++i) {
        bindings[i].binding = i; bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        bindings[i].descriptorCount = 1; bindings[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    }
    VkDescriptorSetLayoutCreateInfo setInfo{};
    setInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    setInfo.bindingCount = 4; setInfo.pBindings = bindings;
    if (!vkOk(vkCreateDescriptorSetLayout(m_device, &setInfo, nullptr, &m_cullSetLayout), "cull set layout")) return false;
    VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(GpuCullParams)};
    VkPipelineLayoutCreateInfo layout{};
    layout.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layout.setLayoutCount = 1; layout.pSetLayouts = &m_cullSetLayout;
    layout.pushConstantRangeCount = 1; layout.pPushConstantRanges = &range;
    if (!vkOk(vkCreatePipelineLayout(m_device, &layout, nullptr, &m_cullLayout), "cull pipeline layout")) return false;
    VkShaderModuleCreateInfo sm{};
    sm.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    sm.codeSize = sizeof(kCullCompSPIRV); sm.pCode = kCullCompSPIRV;
    VkShaderModule module = VK_NULL_HANDLE;
    if (!vkOk(vkCreateShaderModule(m_device, &sm, nullptr, &module), "cull shader")) return false;
    VkComputePipelineCreateInfo pipeline{};
    pipeline.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    pipeline.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    pipeline.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; pipeline.stage.module = module; pipeline.stage.pName = "main";
    pipeline.layout = m_cullLayout;
    const VkResult result = vkCreateComputePipelines(m_device, m_pipelineCache, 1, &pipeline, nullptr, &m_cullPipeline);
    vkDestroyShaderModule(m_device, module, nullptr);
    return vkOk(result, "cull pipeline");
}

void VulkanDevice::submitCulled(const RetainedDrawDesc& desc, const glm::vec4& bounds) {
    if (!m_frameActive || !desc.buffer || m_retainedSlots.index(desc.buffer) >= m_retained.size() || !desc.count) return;
    auto& rb = m_retained[m_retainedSlots.index(desc.buffer)];
    if (!rb.buffer.buffer || desc.first >= rb.count) return;
    if (!m_cullPipeline || desc.shader != kDefaultShader) { submitRetained(desc); return; }
    const size_t count = std::min(desc.count, rb.count - desc.first), groups = (count + 255) / 256;
    const auto source=RHI::storageWindow(desc.first,count,sizeof(QuadInstance),
        m_storageBufferAlignment,m_maxStorageBufferRange,rb.buffer.size);
    if(!source || groups>m_maxCullGroups || count>UINT32_MAX || source.first>UINT32_MAX ||
       !RHI::bufferRangeFits(count,sizeof(QuadInstance),m_maxStorageBufferRange) ||
       !RHI::bufferRangeFits(count+groups,sizeof(uint32_t),m_maxStorageBufferRange)) {
        submitRetained(desc);return;
    }
    auto& frame = m_frames[m_frame];
    if (frame.cullIndex == frame.cullBuffers.size()) frame.cullBuffers.emplace_back();
    auto& buffers = frame.cullBuffers[frame.cullIndex++];
    auto ensure = [&](Buffer& buffer, VkDeviceSize bytes, VkBufferUsageFlags usage) {
        if (buffer.size >= bytes) return true;
        // This entry is used once per frame; its previous frame's fence has completed.
        destroyBuffer(buffer);
        buffers.source = VK_NULL_HANDLE;
        return createBuffer(bytes, usage | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, buffer);
    };
    if (!ensure(buffers.output, count * sizeof(QuadInstance), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT) ||
        !ensure(buffers.scratch, (count + groups) * sizeof(uint32_t), 0) ||
        !ensure(buffers.args, 5 * sizeof(uint32_t), VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT)) { deviceError(); return; }
    bool writeSet = buffers.source != rb.buffer.buffer || buffers.sourceRevision!=rb.buffer.bindingRevision ||
        buffers.sourceOffset!=source.offset || buffers.sourceRange!=source.range;
    if (!buffers.set) {
        buffers.set = allocatePersistentSet(frame, m_cullSetLayout);
        writeSet = true;
    }
    if (!buffers.set) { deviceError(); return; }
    if (writeSet) {
        VkDescriptorBufferInfo infos[4]{{rb.buffer.buffer, source.offset, source.range},
            {buffers.output.buffer, 0, buffers.output.size}, {buffers.scratch.buffer, 0, buffers.scratch.size}, {buffers.args.buffer, 0, buffers.args.size}};
        VkWriteDescriptorSet writes[4]{};
        for (uint32_t i = 0; i < 4; ++i) {
            writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; writes[i].dstSet = buffers.set; writes[i].dstBinding = i;
            writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; writes[i].descriptorCount = 1; writes[i].pBufferInfo = &infos[i];
        }
        vkUpdateDescriptorSets(m_device, 4, writes, 0, nullptr);
        m_frameCounters.descriptorWrites += 4;
        buffers.source = rb.buffer.buffer;
        buffers.sourceRevision=rb.buffer.bindingRevision;
        buffers.sourceOffset=source.offset;buffers.sourceRange=source.range;
    } else ++m_frameCounters.descriptorHits;
    VkDescriptorSet set = buffers.set;
    rb.lastUse = m_frameSerial;
    endRendering();
    vkCmdBindPipeline(m_cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_cullPipeline);
    vkCmdBindDescriptorSets(m_cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_cullLayout, 0, 1, &set, 0, nullptr);
    GpuCullParams params{bounds, static_cast<uint32_t>(count), static_cast<uint32_t>(source.first), 0, 0};
    for (uint32_t phase = 0; phase < 3; ++phase) {
        params.phase = phase;
        vkCmdPushConstants(m_cmd, m_cullLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(params), &params);
        vkCmdDispatch(m_cmd, phase == 1 ? 1 : static_cast<uint32_t>(groups), 1, 1);
        VkMemoryBarrier barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        barrier.dstAccessMask = phase < 2 ? VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT :
                                VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
        vkCmdPipelineBarrier(m_cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            phase < 2 ? VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT : VK_PIPELINE_STAGE_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT,
            0, 1, &barrier, 0, nullptr, 0, nullptr);
    }
    resetBindingState();
    rb.lastUse = m_frameSerial;
    if(!prepareTextureReads(desc.textures,desc.textureCount,desc.shader==kDefaultShader?
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT:VK_PIPELINE_STAGE_VERTEX_SHADER_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT)) return;
    ensureRendering();
    if (!m_renderingActive) return;
    const auto pipeline = pipelineFor(targetFormat(m_currentTarget), desc.blend, desc.shader, specializedVariant(desc.lighting,desc.textureMask,desc.textures,desc.textureCount));
    if (!pipeline || !bindDrawState(pipeline, buffers.output.buffer, 0, desc.textures, desc.textureCount,
                                    desc.samplers, desc.viewProjection, desc.lighting, desc.lightingRevision)) { deviceError(); return; }
    if (!m_indexBufferBound) { vkCmdBindIndexBuffer(m_cmd, m_indexBuffer.buffer, 0, VK_INDEX_TYPE_UINT32); m_indexBufferBound = true; }
    vkCmdDrawIndexedIndirect(m_cmd, buffers.args.buffer, 0, 1, sizeof(VkDrawIndexedIndirectCommand));
    ++m_frameCounters.gpuCullDraws;
    m_frameCounters.gpuCullCandidates += count;
}

void VulkanDevice::submitRetained(const RetainedDrawDesc& desc) {
    ++m_frameCounters.retainedDraws;
    if (!m_frameActive || desc.buffer == kInvalidInstanceBuffer ||
        m_retainedSlots.index(desc.buffer) >= m_retained.size())
        return;
    RetainedBuffer& rb = m_retained[m_retainedSlots.index(desc.buffer)];
    if (!rb.buffer.buffer || desc.count == 0 || desc.first >= rb.count) return;
    rb.lastUse = m_frameSerial;
    if(!prepareTextureReads(desc.textures,desc.textureCount,desc.shader==kDefaultShader?
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT:VK_PIPELINE_STAGE_VERTEX_SHADER_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT)) return;
    ensureRendering();
    if (!m_renderingActive) return;
    const size_t count = std::min(desc.count, rb.count - desc.first);
    drawInstances(rb.buffer.buffer,
                  static_cast<VkDeviceSize>(desc.first * sizeof(QuadInstance)), count,
                  desc.textures, desc.textureCount, desc.samplers, desc.blend,
                  desc.viewProjection, desc.lighting, desc.lightingRevision, desc.shader, desc.textureMask);
}

// ═══════════════════════════════════════════════════════════════════════════
//  Geri okuma
// ═══════════════════════════════════════════════════════════════════════════
bool VulkanDevice::readRenderTarget(RenderTargetHandle target,std::vector<unsigned char>& outRGBA,int& outWidth,int& outHeight) {
    if(!m_device || m_frameActive || hasDeviceError()) return false;
    // Presented images belong to WSI. Only the explicit pre-present capture is
    // readable; never copy an unacquired, previously presented swapchain image.
    if(target==kDefaultRenderTarget) return fetchCapture(outRGBA,outWidth,outHeight);
    Texture* source=lookupTexture(renderTargetTexture(target));
    if(!source || source->format!=VK_FORMAT_R8G8B8A8_UNORM || source->layout==VK_IMAGE_LAYOUT_UNDEFINED) return false;
    Buffer staging{};ScopeExit cleanup([&]{destroyBuffer(staging);});
    if(!createBuffer(VkDeviceSize(source->width)*source->height*4,VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,staging)) return false;
    VkCommandBuffer cmd=beginOneShot();if(!cmd) return false;
    Texture state=*source;
    const auto previous=state.states[0];
    useTexture(cmd,state,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_TRANSFER_READ_BIT);
    VkBufferImageCopy copy{};copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
    copy.imageExtent={std::uint32_t(source->width),std::uint32_t(source->height),1};
    vkCmdCopyImageToBuffer(cmd,source->image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,staging.buffer,1,&copy);
    hostReadBarrier(cmd,staging);
    // Restore layout and establish the next access dependency. The read also
    // participates in the execution chain of any subsequent overwrite.
    const auto stages=previous.readerStages?previous.readerStages:previous.writerStage;
    const auto access=previous.readerStages?VK_ACCESS_SHADER_READ_BIT:previous.writerAccess;
    useTexture(cmd,state,previous.layout,stages,access);
    if(!endOneShot(cmd,&staging,true)) return false;
    *source=state;
    std::vector<unsigned char> result;
    convertReadback(static_cast<const uint8_t*>(staging.mapped),source->width,source->height,source->format,false,result);
    outRGBA=std::move(result);outWidth=source->width;outHeight=source->height;return true;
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
RHI::ReadbackCapabilities VulkanDevice::asyncReadbackCapabilities() const {
    return {bool(m_device) && !hasDeviceError() && m_readbacks.enabled(),false,false,false,m_readbacks.limits()};
}
void VulkanDevice::releaseReadback(AsyncReadback& job) {
    if(job.command) vkFreeCommandBuffers(m_device,m_readbackPool,1,&job.command);
    if(job.fence) vkDestroyFence(m_device,job.fence,nullptr);
    destroyBuffer(job.staging);job={};
}
RHI::ReadbackState VulkanDevice::readbackState(const AsyncReadback& job) {
    if(!job.fence) return RHI::ReadbackState::Failed;
    const auto result=vkAttempt("readback.status",[&]{return vkGetFenceStatus(m_device,job.fence);});
    if(result==VK_SUCCESS) {m_queueTimeline.complete(job.completion);return RHI::ReadbackState::Ready;}
    if(result==VK_NOT_READY) return RHI::ReadbackState::Pending;
    deviceError();return RHI::ReadbackState::Failed;
}
RHI::ReadbackRequestResult VulkanDevice::enqueueReadback(RenderTargetHandle target,std::uint64_t maxBytes) try {
    using Error=RHI::ReadbackError;
    if(!m_device || hasDeviceError()) return {0,Error::DeviceLost};
    if(m_frameActive) return {0,Error::InvalidState};
    auto* source=lookupTexture(renderTargetTexture(target));
    if(!target || !source || !source->image) return {0,Error::InvalidTarget};
    if(source->format!=VK_FORMAT_R8G8B8A8_UNORM) return {0,Error::Unsupported};
    if(source->layout==VK_IMAGE_LAYOUT_UNDEFINED) return {0,Error::InvalidState};
    const auto layout=RHI::readbackLayout(source->width,source->height,1,maxBufferBytes());
    collectReadbacks();if(hasDeviceError()) return {0,Error::DeviceLost};
    const auto reserved=m_readbacks.reserve(layout,maxBytes);if(!reserved) return reserved;
    RHI::ReadbackReservation rollback(m_readbacks,reserved.handle,[&](auto& value){releaseReadback(value);});
    metadataAttempt("readback.metadata");
    auto* entry=m_readbacks.get(reserved.handle);auto& job=entry->native;
    const auto abort=[&](Error error) {
        m_readbacks.fail(reserved.handle,error);
        m_readbacks.erase(reserved.handle,[&](auto& value){releaseReadback(value);});return RHI::ReadbackRequestResult{0,error};
    };
    if(!m_readbackPool) {
        VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pool.flags=VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;pool.queueFamilyIndex=m_queueFamily;
        if(!vkOk(vkAttempt("readback.pool",[&]{return vkCreateCommandPool(m_device,&pool,nullptr,&m_readbackPool);}),"async readback command pool")) return abort(Error::BackendFailure);
    }
    if(!createBuffer(layout.storageBytes,VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,job.staging,false)) return abort(Error::BackendFailure);
    VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    allocate.commandPool=m_readbackPool;allocate.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;allocate.commandBufferCount=1;
    if(!vkOk(vkAttempt("readback.allocate",[&]{return vkAllocateCommandBuffers(m_device,&allocate,&job.command);}),"async readback command")) return abort(Error::BackendFailure);
    VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    if(!vkOk(vkAttempt("readback.fence",[&]{return vkCreateFence(m_device,&fence,nullptr,&job.fence);}),"async readback fence")) return abort(Error::BackendFailure);
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if(!vkOk(vkAttempt("readback.begin",[&]{return vkBeginCommandBuffer(job.command,&begin);}),"async readback begin")) return abort(Error::BackendFailure);
    // Submission order alone is not a memory dependency. Make prior graphics/
    // compute writes visible to this copy, then restore the tracked image layout.
    VkImageMemoryBarrier image{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    image.srcAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;image.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
    image.oldLayout=source->layout;image.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    image.srcQueueFamilyIndex=image.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;image.image=source->image;
    image.subresourceRange.aspectMask=VK_IMAGE_ASPECT_COLOR_BIT;image.subresourceRange.levelCount=1;image.subresourceRange.layerCount=1;
    vkCmdPipelineBarrier(job.command,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&image);
    VkBufferImageCopy copy{};copy.imageSubresource.aspectMask=VK_IMAGE_ASPECT_COLOR_BIT;copy.imageSubresource.layerCount=1;
    copy.imageExtent={std::uint32_t(layout.width),std::uint32_t(layout.height),1};
    vkCmdCopyImageToBuffer(job.command,source->image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,job.staging.buffer,1,&copy);
    // A fence observation is an execution dependency, not host visibility by
    // itself. The explicit transfer-write -> host-read barrier is required even
    // though this staging allocation is HOST_COHERENT.
    VkBufferMemoryBarrier host{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
    host.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;host.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
    host.srcQueueFamilyIndex=host.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    host.buffer=job.staging.buffer;host.offset=0;host.size=layout.storageBytes;
    vkCmdPipelineBarrier(job.command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,nullptr,1,&host,0,nullptr);
    image.srcAccessMask=VK_ACCESS_TRANSFER_READ_BIT;image.dstAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
    image.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;image.newLayout=source->layout;
    vkCmdPipelineBarrier(job.command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,0,nullptr,0,nullptr,1,&image);
    if(!vkOk(vkAttempt("readback.end",[&]{return vkEndCommandBuffer(job.command);}),"async readback end")) return abort(Error::BackendFailure);
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&job.command;
    m_readbacks.submitted(reserved.handle);
    if(!vkOk(vkAttempt("readback.submit",[&]{return vkQueueSubmit(m_queue,1,&submit,job.fence);}),"async readback submit")) {
        // A failing submission/device has uncertain execution. Keep its native
        // storage until shutdown drains or destroys the device; never recycle it
        // merely because submission returned an error.
        entry->poisoned=true;m_readbacks.fail(reserved.handle,Error::DeviceLost);m_readbacks.abandon(reserved.handle,false);
        deviceError();return {0,Error::DeviceLost};
    }
    job.completion=m_queueTimeline.submitted();++m_frameCounters.queueSubmits;
    return reserved;
} catch(const std::bad_alloc&) {
    return {0,RHI::ReadbackError::BackendFailure};
}
RHI::ReadbackPollResult VulkanDevice::pollReadback(RHI::ReadbackHandle handle,RHI::ReadbackData& output) {
    using State=RHI::ReadbackState;using Error=RHI::ReadbackError;
    auto* entry=m_readbacks.get(handle);if(!entry || entry->abandoned) return {};
    if(!m_device || hasDeviceError()) return {State::Failed,Error::DeviceLost};
    const auto status=readbackState(entry->native);
    if(status==State::Pending) return {State::Pending,Error::None};
    if(status!=State::Ready) {
        entry->poisoned=true;m_readbacks.fail(handle,Error::DeviceLost);m_readbacks.abandon(handle,false);return {State::Failed,Error::DeviceLost};
    }
    if(!entry->native.staging.mapped) {
        m_readbacks.fail(handle,Error::BackendFailure);m_readbacks.erase(handle,[&](auto& job){releaseReadback(job);});return {State::Failed,Error::BackendFailure};
    }
    RHI::ReadbackData result;
    convertReadback(static_cast<const std::uint8_t*>(entry->native.staging.mapped),entry->layout.width,entry->layout.height,
                    VK_FORMAT_R8G8B8A8_UNORM,false,result.rgba);
    result.width=entry->layout.width;result.height=entry->layout.height;result.rowStride=std::size_t(entry->layout.rowStride);
    m_readbacks.erase(handle,[&](auto& job){releaseReadback(job);},true);output=std::move(result);return {State::Ready,Error::None};
}
bool VulkanDevice::cancelReadback(RHI::ReadbackHandle handle) {
    if(!m_readbacks.abandon(handle)) return false;collectReadbacks();return true;
}
void VulkanDevice::collectReadbacks() {
    if(!m_device || hasDeviceError() || !m_readbacks.hasAbandoned()) return;
    auto& entries=m_readbacks.entries();
    for(auto it=entries.begin();it!=entries.end();) {
        const auto handle=it->first;auto& entry=(it++)->second;
        if(!entry.abandoned || entry.poisoned) continue;
        const auto state=readbackState(entry.native);
        if(state==RHI::ReadbackState::Ready) m_readbacks.erase(handle,[&](auto& job){releaseReadback(job);});
        else if(state==RHI::ReadbackState::Failed) {entry.poisoned=true;m_readbacks.fail(handle,RHI::ReadbackError::DeviceLost);break;}
    }
}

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
    if(!m_frameActive || !prepareTextureReads(nullptr,m_textures.size()+m_retiredTextures.size(),
        VK_PIPELINE_STAGE_VERTEX_SHADER_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,true)) return false;
    ensureRendering();if(!m_renderingActive) return false;
    out={};out.commandBuffer=m_cmd;return true;
}

VulkanDevice::Texture* VulkanDevice::lookupNativeRead(const NativeTextureRead& read) {
    auto* texture=lookupTexture(read.texture);
    if(texture && (!read.nativeHandle || read.nativeHandle==reinterpret_cast<std::uint64_t>(texture->view))) return texture;
    if(read.nativeHandle) for(auto& retired:m_retiredTextures) {
        if(retired.handle==read.texture && read.nativeHandle==reinterpret_cast<std::uint64_t>(retired.texture.view)) {
            retired.lastFrame=std::max(retired.lastFrame,m_frameSerial);return &retired.texture;
        }
    }
    return nullptr;
}

bool VulkanDevice::beginNativePass(NativePass& out,const NativeTextureRead* reads,std::size_t count) {
    if(!m_frameActive || (count && !reads)) return false;
    const auto* attachment=lookupTexture(renderTargetTexture(m_currentTarget));
    for(size_t i=0;i<count;++i) {
        const auto stage=static_cast<unsigned>(reads[i].stages);auto* texture=lookupNativeRead(reads[i]);
        if(!texture || stage<1 || stage>3 || (attachment && texture->image==attachment->image)) return false;
    }
    for(size_t i=0;i<count;++i) {
        const auto stage=static_cast<unsigned>(reads[i].stages);
        VkPipelineStageFlags stages=(stage&1?VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT:0)|(stage&2?VK_PIPELINE_STAGE_VERTEX_SHADER_BIT:0);
        auto* texture=lookupNativeRead(reads[i]);bool needed=false;
        for(std::uint32_t mip=0;mip<texture->mipLevels;++mip) {
            const auto& state=texture->states[mip];
            needed|=state.layout!=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL || (state.writerAccess && (stages&~state.visibleStages));
        }
        if(needed) endRendering();
        useTexture(m_cmd,*texture,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,stages,VK_ACCESS_SHADER_READ_BIT);
    }
    ensureRendering();if(!m_renderingActive) return false;
    out={};out.commandBuffer=m_cmd;return true;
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
    tex->recordedFrame=std::max(tex->recordedFrame,recordingFrame());
    out = NativeTexture{};
    out.handle = reinterpret_cast<std::uint64_t>(tex->view);
    out.sampler = tex->sampler;
    out.layout = static_cast<std::uint32_t>(VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    return true;
}
