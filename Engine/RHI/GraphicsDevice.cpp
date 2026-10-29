#include "RHI/GraphicsDevice.h"
#include "Core/Log.h"
#include <SDL2/SDL.h>
#include <SDL2/SDL_vulkan.h>
#include <filesystem>
#include <cstdlib>
#include <algorithm>
#include <cctype>
#include <limits>
#include <stdexcept>

#if MYENGINE_HAS_OPENGL
#include "RHI/GLDevice.h"
#endif
#if MYENGINE_HAS_METAL
#include "RHI/MetalDevice.h"
#endif
#if MYENGINE_HAS_VULKAN
#include "RHI/VulkanDevice.h"
#endif

namespace {
GraphicsDevice* g_device = nullptr;
std::atomic<std::uint64_t> g_resourceEpoch{1};
#if MYENGINE_HAS_VULKAN && defined(__APPLE__)
bool g_ownsVulkanLoader = false;
#endif

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}
}  // namespace

GraphicsDevice::GraphicsDevice() { invalidateResourceOwners(); }
GraphicsDevice::~GraphicsDevice() { if(m_resourceOwner) m_resourceOwner->device=nullptr; }

std::uint64_t RHI::nextResourceOwnerEpoch() {
    auto value=g_resourceEpoch.load(std::memory_order_relaxed);
    while(value && value<std::numeric_limits<std::uint64_t>::max()) {
        if(g_resourceEpoch.compare_exchange_weak(value,value+1,std::memory_order_relaxed)) return value;
    }
    throw std::overflow_error("renderer owner identity exhausted");
}

void GraphicsDevice::invalidateResourceOwners() {
    if(m_resourceOwner) m_resourceOwner->device=nullptr;
    m_resourceEpoch = RHI::nextResourceOwnerEpoch();
    m_resourceOwner=std::make_shared<ResourceOwner>(ResourceOwner{this,m_resourceEpoch,std::this_thread::get_id()});
}

std::uint64_t GraphicsDevice::maxBufferBytes() const {
    return static_cast<std::uint64_t>(std::numeric_limits<std::ptrdiff_t>::max());
}

bool GraphicsDevice::configure(const RenderDeviceOptions& options) {
    if (m_optionsLocked || static_cast<unsigned>(options.frameDepth) > 3 || options.readback.requests>4096 ||
        options.readback.stagingBytes>std::uint64_t(std::numeric_limits<std::ptrdiff_t>::max())) return false;
    m_options = options;
    return true;
}

unsigned GraphicsDevice::resolveFrameDepth(unsigned defaultDepth) {
    if (m_optionsLocked) return m_effectiveFrameDepth;
    auto requested = static_cast<unsigned>(m_options.frameDepth);
    auto overrideDepth = [&](const char* name) {
        if (const char* value = std::getenv(name)) {
            if (value[0] >= '0' && value[0] <= '3' && value[1] == '\0')
                requested = static_cast<unsigned>(value[0] - '0');
            else LOG_WARN("Ignoring invalid " << name << ": expected 0, 1, 2 or 3");
        }
    };
    if (backend() == RenderBackend::Vulkan) overrideDepth("MYENGINE_VK_FRAMES_IN_FLIGHT");
    overrideDepth("MYENGINE_FRAMES_IN_FLIGHT");
    if (const char* value = std::getenv("MYENGINE_GPU_TIMESTAMPS")) {
        if ((value[0] == '0' || value[0] == '1') && value[1] == '\0')
            m_options.gpuTimestamps = value[0] == '1';
    }
    m_effectiveFrameDepth = defaultDepth ? (requested ? requested : defaultDepth) : 0;
    m_optionsLocked = true;
    return m_effectiveFrameDepth;
}

void GraphicsDevice::trackTexture(TextureHandle texture, int width, int height, bool mipmaps) {
    std::uint64_t bytes = static_cast<std::uint64_t>(std::max(width, 0)) * static_cast<std::uint64_t>(std::max(height, 0)) * 4u;
    if (mipmaps) bytes = bytes * 4u / 3u;
    const auto result=m_textureBytes.try_emplace(texture,bytes);
    if(!result.second) {m_stats.textureBytes-=result.first->second;result.first->second=bytes;}
    m_stats.textures = static_cast<int>(m_textureBytes.size());
    m_stats.textureBytes += bytes;
}

void GraphicsDevice::untrackTexture(TextureHandle texture) {
    const auto it = m_textureBytes.find(texture);
    if (it == m_textureBytes.end()) return;
    m_stats.textureBytes -= it->second;
    m_textureBytes.erase(it);
    m_stats.textures = static_cast<int>(m_textureBytes.size());
}

void GraphicsDevice::moveTextureTracking(TextureHandle from, TextureHandle to) {
    const auto it = m_textureBytes.find(from);
    if (it == m_textureBytes.end()) return;
    if(from==to) return;
    auto node=m_textureBytes.extract(it);
    untrackTexture(to);
    node.key()=to;
    m_textureBytes.insert(std::move(node)); // replacing a node cannot grow the table
    m_stats.textures = static_cast<int>(m_textureBytes.size());
}

void GraphicsDevice::trackTarget(RenderTargetHandle target, int width, int height, RenderTargetFormat format) {
    const std::uint64_t bytes = static_cast<std::uint64_t>(std::max(width, 0)) *
                                static_cast<std::uint64_t>(std::max(height, 0)) *
                                (format == RenderTargetFormat::RGBA16F ? 8u : 4u);
    const auto result=m_targetBytes.try_emplace(target,bytes);
    if(!result.second) {m_stats.targetBytes-=result.first->second;result.first->second=bytes;}
    m_stats.targets = static_cast<int>(m_targetBytes.size());
    m_stats.targetBytes += bytes;
}

void GraphicsDevice::untrackTarget(RenderTargetHandle target) {
    const auto it = m_targetBytes.find(target);
    if (it == m_targetBytes.end()) return;
    m_stats.targetBytes -= it->second;
    m_targetBytes.erase(it);
    m_stats.targets = static_cast<int>(m_targetBytes.size());
}

bool GraphicsDevice::pollGpuSample(GpuSample& sample) {
    std::lock_guard<std::mutex> lock(m_sampleMutex);
    if (m_gpuSamples.empty()) return false;
    sample = m_gpuSamples.front();
    m_gpuSamples.pop_front();
    return true;
}

void GraphicsDevice::completeMeasuredFrame(std::uint64_t frame, double ms) {
    if (!m_measurements.load()) return;
    std::lock_guard<std::mutex> lock(m_sampleMutex);
    // Tüketmeyen bir araç sınırsız bellek büyütemez; kayıp ölçüm hatadır.
    if (m_gpuSamples.size() >= 65536) { deviceError(); return; }
    m_gpuSamples.push_back({frame, ms});
}

namespace RHI {

std::uint8_t batchVariant(const LightingUniforms* lighting, std::uint16_t mask) {
    if (lighting && lighting->ambient.a > .5f) return 0;
    return mask == 1 ? 2 : mask == 2 ? 3 : 1;
}

BackendSelection selectBackend(const std::string& preference, const std::string& environment,
                               const std::string& commandLine) {
    BackendSelection result{defaultBackend(), "platform", {}};
    const std::string value = !commandLine.empty() ? commandLine :
                              !environment.empty() ? environment : preference;
    if (!commandLine.empty()) result.source = "--rhi";
    else if (!environment.empty()) result.source = "MYENGINE_RHI";
    else if (!preference.empty()) result.source = "kayıtlı tercih";
    if (!value.empty() && toLower(value) != "auto" && !parseBackend(value, result.backend))
        result.error = "Bilinmeyen render backend: " + value + " (auto | opengl | metal | vulkan)";
    return result;
}

bool prepareVulkanLoader() {
#if MYENGINE_HAS_VULKAN && defined(__APPLE__)
    if (g_ownsVulkanLoader) return true;
    // SDL macOS'ta varsayılan olarak başka bir MoltenVK kopyasını açabilir.
    // Loader ve ICD, SDL Vulkan penceresi yaratılmadan önce seçilmelidir.
    if (!std::getenv("VK_ICD_FILENAMES") && !std::getenv("VK_DRIVER_FILES")) {
        for (const char* path : {"/opt/homebrew/etc/vulkan/icd.d/MoltenVK_icd.json",
                                 "/usr/local/etc/vulkan/icd.d/MoltenVK_icd.json"}) {
            if (std::filesystem::is_regular_file(path)) {
                SDL_setenv("VK_DRIVER_FILES", path, 0);
                LOG_INFO("Vulkan ICD: " << path);
                break;
            }
        }
    }
    if (const char* library = std::getenv("SDL_VULKAN_LIBRARY"); library && *library) {
        g_ownsVulkanLoader = SDL_Vulkan_LoadLibrary(library) == 0;
        return g_ownsVulkanLoader;
    }
    for (const char* path : {"/opt/homebrew/lib/libvulkan.dylib", "/usr/local/lib/libvulkan.dylib"}) {
        if (std::filesystem::is_regular_file(path)) {
            LOG_INFO("Vulkan loader: " << path);
            g_ownsVulkanLoader = SDL_Vulkan_LoadLibrary(path) == 0;
            return g_ownsVulkanLoader;
        }
    }
    g_ownsVulkanLoader = SDL_Vulkan_LoadLibrary(nullptr) == 0;
    return g_ownsVulkanLoader;
#else
    return true;
#endif
}

void releaseVulkanLoader() {
#if MYENGINE_HAS_VULKAN && defined(__APPLE__)
    if (g_ownsVulkanLoader) SDL_Vulkan_UnloadLibrary();
    g_ownsVulkanLoader = false;
#endif
}

const char* backendName(RenderBackend backend) {
    switch (backend) {
    case RenderBackend::OpenGL: return "OpenGL";
    case RenderBackend::Metal:  return "Metal";
    case RenderBackend::Vulkan: return "Vulkan";
    }
    return "Unknown";
}

bool parseBackend(const std::string& text, RenderBackend& out) {
    const std::string v = toLower(text);
    if (v == "opengl" || v == "gl" || v == "ogl") { out = RenderBackend::OpenGL; return true; }
    if (v == "metal" || v == "mtl")               { out = RenderBackend::Metal;  return true; }
    if (v == "vulkan" || v == "vk")               { out = RenderBackend::Vulkan; return true; }
    return false;
}

bool isBackendAvailable(RenderBackend backend) {
    switch (backend) {
    case RenderBackend::OpenGL: return MYENGINE_HAS_OPENGL != 0;
    case RenderBackend::Metal:  return MYENGINE_HAS_METAL  != 0;
    case RenderBackend::Vulkan: return MYENGINE_HAS_VULKAN != 0;
    }
    return false;
}

RenderBackend defaultBackend() {
    // macOS'ta OpenGL kullanımdan kaldırılmış (deprecated) ve 4.1'de donmuştur;
    // yerel Metal hem daha hızlı hem de geleceğe dönük tek yoldur.
#if MYENGINE_HAS_METAL
    return RenderBackend::Metal;
#elif MYENGINE_HAS_OPENGL
    return RenderBackend::OpenGL;
#else
    return RenderBackend::Vulkan;
#endif
}

std::vector<RenderBackend> availableBackends() {
    std::vector<RenderBackend> out{ defaultBackend() };
    for (RenderBackend b : { RenderBackend::Metal, RenderBackend::OpenGL, RenderBackend::Vulkan })
        if (isBackendAvailable(b) && b != out.front()) out.push_back(b);
    return out;
}

const char* backendKey(RenderBackend backend) {
    switch (backend) {
    case RenderBackend::OpenGL: return "opengl";
    case RenderBackend::Metal:  return "metal";
    case RenderBackend::Vulkan: return "vulkan";
    }
    return "auto";
}

const char* backendDescription(RenderBackend backend) {
    switch (backend) {
    case RenderBackend::Metal:
        return "Apple'ın yerel grafik arayüzü. macOS için varsayılan seçenek.";
    case RenderBackend::OpenGL:
        return "En geniş uyumluluk: eski ekran kartlarında ve sanal makinelerde de çalışır.";
    case RenderBackend::Vulkan:
        return "Modern, düşük işlemci yükü. Güncel ekran kartı sürücüsü gerekir.";
    }
    return "";
}

std::uint32_t windowFlagsFor(RenderBackend backend) {
    switch (backend) {
    case RenderBackend::OpenGL: return SDL_WINDOW_OPENGL;
    case RenderBackend::Metal:  return SDL_WINDOW_METAL;
    case RenderBackend::Vulkan: return SDL_WINDOW_VULKAN;
    }
    return 0;
}

std::unique_ptr<GraphicsDevice> createDevice(RenderBackend backend) {
    switch (backend) {
    case RenderBackend::OpenGL:
#if MYENGINE_HAS_OPENGL
        return std::make_unique<GLDevice>();
#else
        break;
#endif
    case RenderBackend::Metal:
#if MYENGINE_HAS_METAL
        return createMetalDevice();
#else
        break;
#endif
    case RenderBackend::Vulkan:
#if MYENGINE_HAS_VULKAN
        return std::make_unique<VulkanDevice>();
#else
        break;
#endif
    }
    LOG_WARN("Render backend not available in this build: " << backendName(backend));
    return nullptr;
}

GraphicsDevice* device() { return g_device; }
void setDevice(GraphicsDevice* dev) { g_device = dev; }

}  // namespace RHI
