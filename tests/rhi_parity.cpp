// ══════════════════════════════════════════════════════════════════════════════
//  rhi_parity — Backend'ler arası GÖRSEL EŞİTLİK aracı
//
//  Aynı deterministik sahneyi seçilen backend ile offscreen bir hedefe çizer,
//  sonucu PNG olarak yazar. Üç backend'in çıktısı piksel piksel aynı olmalıdır:
//
//      ./MyEngineRhiParity opengl out_gl.png
//      ./MyEngineRhiParity metal  out_mtl.png
//      ./MyEngineRhiParity vulkan out_vk.png
//      ./MyEngineRhiParity metal  out_mtl_post.png post   (ekran efektleriyle)
//
//  "post" modunda aynı sahne HDR ara hedefe çizilir ve parlama + renk ayarı +
//  vinyet zinciriyle (Renderer/PostProcess) çıkışa birleştirilir.
//
//  Sahne bilerek zor seçilmiştir: düz renk, gradient, çoklu doku slot'u, UV
//  alt-dikdörtgeni, alfa harmanlama ve döndürülmüş sprite bir arada; üst
//  sırada karışım modları (toplama/çıkarma/çarpma) ve çizim başına örnekleme
//  (tekrarla, aynala, doğrusal filtre).
// ══════════════════════════════════════════════════════════════════════════════
#include "Core/Window.h"
#include "Renderer/Renderer2D.h"
#include "Renderer/Framebuffer.h"
#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/ScreenCapture.h"
#include "Renderer/PostProcess.h"
#include "Scene/Scene.h"
#include <glm/gtc/matrix_transform.hpp>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

constexpr int kSize = 256;
constexpr int kHeight = 336;   // üstte karışım/örnekleme sırası için +80

// Deterministik dama tahtası — dosya bağımlılığı olmadan doku testi.
unsigned int makeCheckerTexture(int cells, unsigned char r, unsigned char g,
                                unsigned char b) {
    constexpr int kTex = 32;
    std::vector<unsigned char> px(kTex * kTex * 4);
    for (int y = 0; y < kTex; ++y) {
        for (int x = 0; x < kTex; ++x) {
            const bool on = ((x / cells) + (y / cells)) % 2 == 0;
            unsigned char* p = &px[(y * kTex + x) * 4];
            p[0] = on ? r : 24;
            p[1] = on ? g : 24;
            p[2] = on ? b : 24;
            p[3] = 255;
        }
    }
    // Mipmap üretimi backend'ler arasında yuvarlama farkı doğurabilir; eşitlik
    // ölçümünde tek seviye (Nearest) kullanıyoruz.
    return Renderer2D::createTexture(px.data(), kTex, kTex, 4, TextureFilter::Nearest);
}

void drawScene() {
    const glm::mat4 vp = glm::ortho(0.f, static_cast<float>(kSize),
                                    0.f, static_cast<float>(kHeight), -1.f, 1.f);

    const unsigned int texA = makeCheckerTexture(4, 230, 60, 60);
    const unsigned int texB = makeCheckerTexture(8, 60, 200, 90);

    Renderer2D::beginScene(vp);

    // 1) Dokusuz düz renk quad'lar
    Renderer2D::drawQuad({48.f, 200.f, 0.f}, {64.f, 40.f}, {0.2f, 0.5f, 1.0f, 1.f});
    Renderer2D::drawQuad({128.f, 200.f, 0.f}, {40.f, 40.f}, {1.0f, 0.8f, 0.1f, 1.f});

    // 2) Alfa harmanlama — üst üste yarı saydam quad'lar
    Renderer2D::drawQuad({200.f, 200.f, 0.f}, {56.f, 56.f}, {1.f, 1.f, 1.f, 0.5f});
    Renderer2D::drawQuad({214.f, 186.f, 0.f}, {56.f, 56.f}, {1.f, 0.f, 0.f, 0.5f});

    // 3) Köşe renkli gradient
    Renderer2D::drawQuadGradient({64.f, 128.f, 0.f}, {96.f, 56.f},
                                 {1.f, 0.f, 0.f, 1.f}, {0.f, 1.f, 0.f, 1.f},
                                 {0.f, 0.f, 1.f, 1.f}, {1.f, 1.f, 0.f, 1.f});

    // 4) İki farklı doku (batch'te iki slot) + renk tonlama
    Renderer2D::drawSpriteFast({170.f, 128.f, 0.f}, {56.f, 56.f}, texA);
    Renderer2D::drawSpriteFast({226.f, 128.f, 0.f}, {44.f, 44.f}, texB,
                               {0.6f, 0.9f, 1.f, 1.f});

    // 5) UV alt-dikdörtgeni (sprite atlası davranışı)
    Renderer2D::drawSpriteFast({48.f, 56.f, 0.f}, {56.f, 56.f}, texA,
                               {1.f, 1.f, 1.f, 1.f}, {0.f, 0.f}, {0.5f, 0.5f});

    // 6) Döndürülmüş sprite — tam transform matrisi yolu
    glm::mat4 xf(1.f);
    xf = glm::translate(xf, {120.f, 56.f, 0.f});
    xf = glm::rotate(xf, 0.6f, {0.f, 0.f, 1.f});
    xf = glm::scale(xf, {48.f, 48.f, 1.f});
    xf = glm::translate(xf, {-0.5f, -0.5f, 0.f});   // merkeze hizala
    Renderer2D::drawSprite(xf, texB);

    // 7) Negatif UV boyutu (metin çizicisinin dikey çevirme yolu)
    Renderer2D::drawSpriteFast({200.f, 56.f, 0.f}, {48.f, 48.f}, texA,
                               {1.f, 1.f, 1.f, 1.f}, {0.f, 1.f}, {1.f, -1.f});

    // 8) Karışım modları — her biri renkli bir zeminin üstünde
    const glm::vec4 base{0.30f, 0.45f, 0.70f, 1.f};
    Renderer2D::drawQuad({40.f, 296.f, 0.f}, {56.f, 56.f}, base);
    Renderer2D::drawQuad({104.f, 296.f, 0.f}, {56.f, 56.f}, base);
    Renderer2D::drawQuad({168.f, 296.f, 0.f}, {56.f, 56.f}, base);
    Renderer2D::setBlendMode(BlendMode::Add);
    Renderer2D::drawQuad({48.f, 288.f, 0.f}, {40.f, 40.f}, {0.6f, 0.3f, 0.1f, 0.8f});
    Renderer2D::setBlendMode(BlendMode::Subtract);
    Renderer2D::drawQuad({112.f, 288.f, 0.f}, {40.f, 40.f}, {0.2f, 0.3f, 0.5f, 0.7f});
    Renderer2D::setBlendMode(BlendMode::Multiply);
    Renderer2D::drawSpriteFast({176.f, 288.f, 0.f}, {40.f, 40.f}, texA, {1.f, 1.f, 1.f, 0.75f});
    Renderer2D::setBlendMode(BlendMode::Mix);

    // 9) Çizim başına örnekleme: tekrarla, aynala, doğrusal büyütme
    Renderer2D::setSampler(makeSamplerCode(SamplerFilter::Default, TextureWrap::Repeat));
    Renderer2D::drawSpriteFast({228.f, 304.f, 0.f}, {48.f, 32.f}, texB,
                               {1.f, 1.f, 1.f, 1.f}, {0.f, 0.f}, {3.f, 2.f});
    Renderer2D::setSampler(makeSamplerCode(SamplerFilter::Default, TextureWrap::Mirror));
    Renderer2D::drawSpriteFast({228.f, 264.f, 0.f}, {48.f, 32.f}, texA,
                               {1.f, 1.f, 1.f, 1.f}, {-1.f, 0.f}, {2.5f, 1.5f});
    Renderer2D::setSampler(makeSamplerCode(SamplerFilter::Linear, TextureWrap::Clamp));
    Renderer2D::drawSpriteFast({40.f, 248.f, 0.f}, {48.f, 24.f}, texB,
                               {1.f, 1.f, 1.f, 1.f}, {0.25f, 0.25f}, {0.25f, 0.125f});
    Renderer2D::setSampler(0);

    // 10) Kalıcı instance tamponu (tilemap parçalarının yolu): oluştur, içeriği
    //     güncelle (boyut değişir), model matrisiyle taşınmış olarak iki kez çiz.
    GraphicsDevice* dev = RHI::device();
    std::vector<QuadInstance> quads;
    for (int i = 0; i < 3; ++i) {
        QuadInstance q{};
        q.center = { 10.f + i * 14.f, 0.f, 0.f };
        q.axes = { 12.f, 0.f, 0.f, 12.f };
        q.uvRect = { 0.f, 0.f, 1.f, 1.f };
        q.colors[0] = q.colors[1] = q.colors[2] = q.colors[3] =
            packRGBA8({ 0.9f - i * 0.2f, 0.4f + i * 0.2f, 0.8f, 1.f });
        quads.push_back(q);
    }
    const InstanceBufferHandle retained = dev->createInstanceBuffer(quads.data(), 2);
    dev->updateInstanceBuffer(retained, quads.data(), quads.size());
    Renderer2D::drawRetained(retained, 0, quads.size(), texB, 0,
                             glm::translate(glm::mat4(1.f), { 8.f, 236.f, 0.f }));
    Renderer2D::drawRetained(retained, 1, 2, 0, 0,
                             glm::translate(glm::mat4(1.f), { 8.f, 220.f, 0.f }));

    Renderer2D::endScene();
    dev->destroyInstanceBuffer(retained);
}

}  // namespace

int main(int argc, char** argv) {
    const std::string backendName = argc > 1 ? argv[1] : "opengl";
    const std::string outPath     = argc > 2 ? argv[2] : "rhi_parity.png";
    const bool postMode = argc > 3 && std::string(argv[3]) == "post";

    RenderBackend backend{};
    if (!RHI::parseBackend(backendName, backend)) {
        std::fprintf(stderr, "Bilinmeyen backend: %s\n", backendName.c_str());
        return 2;
    }
    if (!RHI::isBackendAvailable(backend)) {
        std::fprintf(stderr, "Backend bu derlemede yok: %s\n", backendName.c_str());
        return 3;
    }

    Window window;
    // allowFallback = false: istenen backend kurulamazsa sessizce OpenGL'e
    // düşüp yanlış sonucu "eşit" göstermesin.
    if (!window.init("RHI parity", 320, 240, /*vsync*/ false, /*fullscreen*/ false,
                     backend, /*allowFallback*/ false)) {
        std::fprintf(stderr, "%s baslatilamadi\n", backendName.c_str());
        return 4;
    }
    if (window.getBackend() != backend) {
        std::fprintf(stderr, "Yanlis backend etkin oldu\n");
        return 5;
    }

    Renderer2D::init();

    Framebuffer fbo;
    if (!fbo.create(kSize, kHeight)) {
        std::fprintf(stderr, "Render hedefi olusturulamadi\n");
        return 6;
    }

    // İki kare çiz: ilk karede sürücü tarafı ısınır, ikincisi ölçülür.
    for (int frame = 0; frame < 2; ++frame) {
        if (!window.beginFrame()) continue;
        fbo.bind();
        Renderer2D::clear(0.12f, 0.13f, 0.18f, 1.f);
        if (postMode) {
            EnvironmentSettings env;
            env.background = { 0.05f, 0.06f, 0.10f, 1.f };
            env.glow = true;
            env.glowIntensity = 1.5f;
            env.glowThreshold = 0.6f;
            env.adjust = true;
            env.contrast = 1.1f;
            env.saturation = 1.2f;
            env.tint = { 1.f, 0.95f, 0.9f };
            env.vignette = true;
            env.vignetteIntensity = 0.6f;
            if (!PostProcess::begin(env.background)) {
                std::fprintf(stderr, "PostProcess baslatilamadi\n");
                return 9;
            }
            drawScene();
            PostProcess::end(env);
        } else {
            drawScene();
        }
        fbo.unbind();
        window.endFrame();
    }

    int w = 0, h = 0;
    {
        std::vector<unsigned char> pixels;
        if (!window.getDevice()->readRenderTarget(fbo.getHandle(), pixels, w, h)) {
            std::fprintf(stderr, "Geri okuma basarisiz\n");
            return 7;
        }
        if (!ScreenCapture::writePNG(outPath, pixels, w, h)) {
            std::fprintf(stderr, "PNG yazilamadi: %s\n", outPath.c_str());
            return 8;
        }
    }

    std::printf("%s -> %s (%dx%d)\n", RHI::backendName(backend), outPath.c_str(), w, h);

    fbo.destroy();
    Renderer2D::shutdown();
    window.shutdown();
    return 0;
}
