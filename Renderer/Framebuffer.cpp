#include "Renderer/Framebuffer.h"
#include "Renderer/RHI/GraphicsDevice.h"
#include "Core/Log.h"

bool Framebuffer::create(int width, int height, RenderTargetFormat format) {
    destroy();
    if (width <= 0 || height <= 0) return false;

    GraphicsDevice* dev = RHI::device();
    if (!dev) {
        LOG_ERROR("Framebuffer::create — aktif GraphicsDevice yok.");
        return false;
    }

    m_target = dev->createRenderTarget(width, height, format);
    if (m_target == kDefaultRenderTarget) return false;
    m_format = format;

    m_width  = width;
    m_height = height;
    return true;
}

void Framebuffer::destroy() {
    if (m_target != kDefaultRenderTarget) {
        if (GraphicsDevice* dev = RHI::device()) dev->destroyRenderTarget(m_target);
        m_target = kDefaultRenderTarget;
    }
    m_width = m_height = 0;
}

void Framebuffer::resize(int width, int height) {
    if (width <= 0 || height <= 0) return;
    if (width == m_width && height == m_height) return;
    create(width, height, m_format);
}

void Framebuffer::bind() const {
    if (GraphicsDevice* dev = RHI::device()) dev->bindRenderTarget(m_target);
}

void Framebuffer::unbind() const {
    if (GraphicsDevice* dev = RHI::device()) dev->bindRenderTarget(kDefaultRenderTarget);
}

TextureHandle Framebuffer::getColorTexture() const {
    GraphicsDevice* dev = RHI::device();
    return dev ? dev->renderTargetTexture(m_target) : kInvalidTexture;
}

unsigned long long Framebuffer::getImGuiTextureID() const {
    GraphicsDevice* dev = RHI::device();
    if (!dev) return 0;
    return dev->imguiTextureID(dev->renderTargetTexture(m_target));
}
