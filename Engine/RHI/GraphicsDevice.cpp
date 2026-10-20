#include "RHI/GraphicsDevice.h"
#include "Core/Log.h"
#include <SDL2/SDL.h>
#include <algorithm>
#include <cctype>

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

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}
}  // namespace

void GraphicsDevice::trackTexture(TextureHandle texture, int width, int height, bool mipmaps) {
    untrackTexture(texture);   // yenileme: eski boyut düşülür
    std::uint64_t bytes = static_cast<std::uint64_t>(std::max(width, 0)) * static_cast<std::uint64_t>(std::max(height, 0)) * 4u;
    if (mipmaps) bytes = bytes * 4u / 3u;
    m_textureBytes[texture] = bytes;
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
    const std::uint64_t bytes = it->second;
    m_textureBytes.erase(it);
    m_stats.textureBytes -= bytes;
    untrackTexture(to);
    m_textureBytes[to] = bytes;
    m_stats.textureBytes += bytes;
    m_stats.textures = static_cast<int>(m_textureBytes.size());
}

void GraphicsDevice::trackTarget(RenderTargetHandle target, int width, int height, RenderTargetFormat format) {
    untrackTarget(target);
    const std::uint64_t bytes = static_cast<std::uint64_t>(std::max(width, 0)) *
                                static_cast<std::uint64_t>(std::max(height, 0)) *
                                (format == RenderTargetFormat::RGBA16F ? 8u : 4u);
    m_targetBytes[target] = bytes;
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

namespace RHI {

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
        return "Apple'ın yerel grafik arayüzü. macOS'ta en hızlı ve en kararlı seçenek.";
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
