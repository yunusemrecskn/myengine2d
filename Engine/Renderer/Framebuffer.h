#pragma once
#include "RHI/RHITypes.h"

class GraphicsDevice;

// ══════════════════════════════════════════════════════════════════════════════
//  Framebuffer — Sahneyi ekrana değil bir DOKUYA çizmek için (render-to-texture)
//
//  Editör viewport'unun temelidir: sahne bu hedefe çizilir, sonra renk eki
//  editörün arayüzünde gösterilir (getColorTexture).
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
//      editör: ImGui::Image(ImGuiBackend::textureId(fbo.getColorTexture()), ...);
// ══════════════════════════════════════════════════════════════════════════════
class Framebuffer {
public:
    Framebuffer() = default;
    ~Framebuffer() { destroy(); }

    Framebuffer(const Framebuffer&) = delete;
    Framebuffer& operator=(const Framebuffer&) = delete;

    // RGBA16F (HDR) post-processing ara hedefleri içindir; geri okunamaz.
    bool create(int width, int height, RenderTargetFormat format = RenderTargetFormat::RGBA8, bool storage = false);
    void destroy();

    // Boyut değiştiyse hedefi yeniden oluşturur (viewport paneli yeniden boyutlanınca)
    // Failure preserves the previous target, dimensions and contents.
    bool resize(int width, int height);

    void bind() const;     // çizim hedefi = bu framebuffer (viewport dahil)
    void unbind() const;   // çizim hedefi = pencere

    // Renk ekinin doku tanıtıcısı.
    TextureHandle getColorTexture() const;

    RenderTargetHandle getHandle() const;
    int getWidth()  const { return m_width; }
    int getHeight() const { return m_height; }
    bool isValid() const;

private:
    bool ownsCurrentDevice() const;
    GraphicsDevice* m_owner = nullptr;
    std::uint64_t m_ownerEpoch = 0;
    RenderTargetHandle m_target = kDefaultRenderTarget;
    RenderTargetFormat m_format = RenderTargetFormat::RGBA8;
    bool m_storage = false;
    int m_width = 0, m_height = 0;
};
