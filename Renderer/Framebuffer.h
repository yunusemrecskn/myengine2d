#pragma once
#include "Renderer/RHI/RHITypes.h"

// ══════════════════════════════════════════════════════════════════════════════
//  Framebuffer — Sahneyi ekrana değil bir DOKUYA çizmek için (render-to-texture)
//
//  Editör viewport'unun temelidir: sahne bu hedefe çizilir, sonra ImGui
//  penceresinde ImGui::Image ile gösterilir.
//
//  v3.7: Artık doğrudan OpenGL FBO değil, aktif GraphicsDevice'ın render
//  hedefidir — OpenGL'de FBO, Metal'de offscreen MTLTexture, Vulkan'da
//  kendi render pass'i olan bir framebuffer olarak gerçeklenir.
//
//  Kullanım:
//      Framebuffer fbo; fbo.create(1280, 720);
//      fbo.bind();              // bundan sonra tüm çizimler buraya gider
//      Renderer2D::clear(...); ... sahne çizimi ...
//      fbo.unbind();            // çizim hedefi = pencere
//      ImGui::Image(fbo.getImGuiTextureID(), ...);
// ══════════════════════════════════════════════════════════════════════════════
class Framebuffer {
public:
    Framebuffer() = default;
    ~Framebuffer() { destroy(); }

    Framebuffer(const Framebuffer&) = delete;
    Framebuffer& operator=(const Framebuffer&) = delete;

    // RGBA16F (HDR) post-processing ara hedefleri içindir; geri okunamaz.
    bool create(int width, int height, RenderTargetFormat format = RenderTargetFormat::RGBA8);
    void destroy();

    // Boyut değiştiyse hedefi yeniden oluşturur (viewport paneli yeniden boyutlanınca)
    void resize(int width, int height);

    void bind() const;     // çizim hedefi = bu framebuffer (viewport dahil)
    void unbind() const;   // çizim hedefi = pencere

    // Renk ekinin doku tanıtıcısı (motor içi kullanım).
    TextureHandle getColorTexture() const;
    // ImGui::Image() için hazır kimlik — backend farkını gizler.
    unsigned long long getImGuiTextureID() const;

    RenderTargetHandle getHandle() const { return m_target; }
    int getWidth()  const { return m_width; }
    int getHeight() const { return m_height; }
    bool isValid()  const { return m_target != kDefaultRenderTarget; }

private:
    RenderTargetHandle m_target = kDefaultRenderTarget;
    RenderTargetFormat m_format = RenderTargetFormat::RGBA8;
    int m_width = 0, m_height = 0;
};
