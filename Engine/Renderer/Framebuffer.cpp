#include "Renderer/Framebuffer.h"
#include "RHI/GraphicsDevice.h"
#include "Core/Log.h"

bool Framebuffer::create(int width, int height, RenderTargetFormat format, bool storage) {
    if (width <= 0 || height <= 0) return false;

    GraphicsDevice* dev = RHI::device();
    if (!dev) {
        LOG_ERROR("Framebuffer::create — aktif GraphicsDevice yok.");
        return false;
    }

    const auto target = storage ? dev->createStorageRenderTarget(width, height, format)
                               : dev->createRenderTarget(width, height, format);
    if (target == kDefaultRenderTarget) return false;
    const bool wasBound = ownsCurrentDevice() && dev->currentRenderTarget() == m_target;
    destroy();
    m_owner = dev;
    m_ownerEpoch = dev->resourceEpoch();
    m_target = target;
    m_format = format;
    m_storage = storage;

    m_width  = width;
    m_height = height;
    if (wasBound) dev->bindRenderTarget(m_target);
    return true;
}

void Framebuffer::destroy() {
    if (m_target != kDefaultRenderTarget) {
        if (ownsCurrentDevice()) m_owner->destroyRenderTarget(m_target);
        m_target = kDefaultRenderTarget;
    }
    m_width = m_height = 0;
    m_owner = nullptr;
    m_ownerEpoch = 0;
}

bool Framebuffer::resize(int width, int height) {
    if (width <= 0 || height <= 0) return false;
    if (width == m_width && height == m_height && isValid()) return true;
    return create(width, height, m_format, m_storage);
}

void Framebuffer::bind() const {
    if (isValid()) m_owner->bindRenderTarget(m_target);
}

void Framebuffer::unbind() const {
    if (ownsCurrentDevice()) m_owner->bindRenderTarget(kDefaultRenderTarget);
}

TextureHandle Framebuffer::getColorTexture() const {
    return isValid() ? m_owner->renderTargetTexture(m_target) : kInvalidTexture;
}

bool Framebuffer::ownsCurrentDevice() const {
    return m_owner && m_owner == RHI::device() && m_ownerEpoch == m_owner->resourceEpoch();
}

bool Framebuffer::isValid() const {
    return m_target != kDefaultRenderTarget && ownsCurrentDevice();
}

RenderTargetHandle Framebuffer::getHandle() const {
    return isValid() ? m_target : kDefaultRenderTarget;
}
