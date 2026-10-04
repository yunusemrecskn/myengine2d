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
//  "light" modunda karanlık ortam ışığı, biri gölgeli iki 2D ışık, bir
//  engelleyici, normal map'li ve ışıktan etkilenmeyen sprite'lar eklenir.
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
#include "Renderer/Lighting2D.h"
#include "Renderer/Geometry2D.h"
#include "Renderer/SceneRenderer.h"
#include <cmath>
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

// Kubbe biçimli normal map (merkez düz, kenarlar dışa eğik) — dosyasız.
unsigned int makeDomeNormalMap() {
    constexpr int kTex = 32;
    std::vector<unsigned char> px(kTex * kTex * 4);
    for (int y = 0; y < kTex; ++y) {
        for (int x = 0; x < kTex; ++x) {
            const float nx = (x + 0.5f) / kTex * 2.f - 1.f;
            const float ny = (y + 0.5f) / kTex * 2.f - 1.f;
            const float r2 = std::min(nx * nx + ny * ny, 0.95f);
            const float nz = std::sqrt(1.f - r2);
            unsigned char* p = &px[(y * kTex + x) * 4];
            p[0] = static_cast<unsigned char>((nx * 0.5f + 0.5f) * 255.f + 0.5f);
            p[1] = static_cast<unsigned char>((ny * 0.5f + 0.5f) * 255.f + 0.5f);
            p[2] = static_cast<unsigned char>((nz * 0.5f + 0.5f) * 255.f + 0.5f);
            p[3] = 255;
        }
    }
    return Renderer2D::createTexture(px.data(), kTex, kTex, 4, TextureFilter::Nearest);
}

// Mesh yolu: içbükey dokulu çokgen, renk geçişli yuvarlak çizgi, kapalı kare
// çizgi ve aralarına giren quad'lar (quad ↔ mesh geçişinde çizim sırası).
void drawShapes() {
    const glm::mat4 vp = glm::ortho(0.f, static_cast<float>(kSize),
                                    0.f, static_cast<float>(kHeight), -1.f, 1.f);
    const unsigned int texA = makeCheckerTexture(4, 230, 60, 60);
    std::vector<MeshVertex> v;
    std::vector<std::uint32_t> idx;
    auto place = [&v](glm::vec2 offset) {
        for (MeshVertex& m : v) { m.position.x += offset.x; m.position.y += offset.y; }
    };

    Renderer2D::beginScene(vp);
    Renderer2D::drawQuad({ 128.f, 168.f, 0.f }, { 240.f, 300.f }, { 0.18f, 0.2f, 0.28f, 1.f });

    Polygon2DComponent poly;
    poly.points = { { 0, 0 }, { 90, 0 }, { 90, 30 }, { 40, 30 }, { 40, 90 }, { 0, 90 } };
    poly.color = { 1.f, 0.9f, 0.8f, 1.f };
    poly.textureScale = { 0.5f, 0.5f };
    Geometry2D::buildPolygon(poly, { 32.f, 32.f }, v, idx);
    place({ 20.f, 220.f });
    Renderer2D::setSampler(makeSamplerCode(SamplerFilter::Default, TextureWrap::Repeat));
    Renderer2D::drawMesh(v.data(), v.size(), idx.data(), idx.size(), texA);
    Renderer2D::setSampler(0);

    Renderer2D::drawQuad({ 60.f, 250.f, 0.f }, { 30.f, 30.f }, { 0.2f, 0.6f, 1.f, 0.7f });

    Line2DComponent line;
    line.points = { { 0, 0 }, { 60, 50 }, { 110, 10 }, { 150, 70 } };
    line.width = 14.f;
    line.joint = Line2DComponent::Joint::Round;
    line.beginCap = Line2DComponent::Cap::Round;
    line.endCap = Line2DComponent::Cap::Box;
    line.gradient = true;
    line.color = { 1.f, 0.85f, 0.2f, 1.f };
    line.endColor = { 0.2f, 0.9f, 0.5f, 0.6f };
    Geometry2D::buildLine(line, { 1.f, 1.f }, v, idx);
    place({ 70.f, 110.f });
    Renderer2D::drawMesh(v.data(), v.size(), idx.data(), idx.size(), 0);

    Line2DComponent box;
    box.points = { { 0, 0 }, { 70, 0 }, { 70, 50 }, { 0, 50 } };
    box.closed = true;
    box.width = 6.f;
    box.color = { 0.9f, 0.3f, 0.8f, 1.f };
    Geometry2D::buildLine(box, { 1.f, 1.f }, v, idx);
    place({ 30.f, 30.f });
    Renderer2D::drawMesh(v.data(), v.size(), idx.data(), idx.size(), 0);
    Renderer2D::drawSpriteRotated({ 65.f, 55.f, 0.f }, { 30.f, 30.f }, 0.4f, texA);
    Renderer2D::endScene();

    // SceneRenderer yolu: 9 dilimli panel ve tekrar eden parallax şeridi.
    Scene scene("Dilim");
    const unsigned int texB = makeCheckerTexture(8, 60, 200, 90);
    Entity panel = scene.createEntity("Panel");
    panel.getComponent<TransformComponent>().position = { 190.f, 285.f, 0.f };
    panel.getComponent<TransformComponent>().rotation.z = 8.f;
    auto& ps = panel.addComponent<SpriteComponent>();
    ps.textureID = texB;
    ps.size = { 100.f, 56.f };
    ps.nineSlice = true;
    ps.sliceMargins = { 8.f, 8.f, 8.f, 8.f };
    Entity strip = scene.createEntity("Serit");
    strip.getComponent<TransformComponent>().position = { 0.f, 12.f, 0.f };
    auto& ss = strip.addComponent<SpriteComponent>();
    ss.textureID = texA;
    ss.size = { 24.f, 12.f };
    auto& px = strip.addComponent<ParallaxComponent>();
    px.scrollScale = { 0.5f, 1.f };
    px.repeatSize = { 40.f, 0.f };
    SceneRenderer::Options options;
    options.overrideViewProj = &vp;
    options.applyParallax = true;
    SceneRenderer::render(scene, kSize, kHeight, options);
}

// Aydınlatma: gerçek Lighting2D yolu (ışık ve engelleyici bileşenleriyle).
void setupLighting(Scene& scene, Lighting2D::Frame& frame) {
    Entity warm = scene.createEntity("Sicak");
    warm.getComponent<TransformComponent>().position = { 70.f, 250.f, 0.f };
    auto& l1 = warm.addComponent<Light2DComponent>();
    l1.color = { 1.f, 0.8f, 0.5f };
    l1.energy = 1.6f;
    l1.radius = 220.f;
    l1.falloff = 1.3f;
    l1.shadows = true;
    l1.shadowSoftness = 2.f;
    Entity cold = scene.createEntity("Soguk");
    cold.getComponent<TransformComponent>().position = { 210.f, 70.f, 0.f };
    auto& l2 = cold.addComponent<Light2DComponent>();
    l2.color = { 0.4f, 0.6f, 1.f };
    l2.radius = 170.f;
    l2.falloff = 2.f;
    Entity wall = scene.createEntity("Duvar");
    wall.getComponent<TransformComponent>().position = { 120.f, 215.f, 0.f };
    wall.addComponent<LightOccluder2DComponent>();   // 32×32 kare
    const glm::vec4 view{ 0.f, 0.f, static_cast<float>(kSize), static_cast<float>(kHeight) };
    Lighting2D::build(scene.getRegistry(), view, { 0.15f, 0.15f, 0.25f }, frame);
}

void drawScene(const Lighting2D::Frame* lighting = nullptr,
               unsigned int normalMap = 0) {
    const glm::mat4 vp = glm::ortho(0.f, static_cast<float>(kSize),
                                    0.f, static_cast<float>(kHeight), -1.f, 1.f);

    const unsigned int texA = makeCheckerTexture(4, 230, 60, 60);
    const unsigned int texB = makeCheckerTexture(8, 60, 200, 90);

    Renderer2D::beginScene(vp);
    if (lighting)
        Renderer2D::setLighting(&lighting->uniforms, Lighting2D::uploadShadows(*lighting));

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

    // 11) Aydınlatma: normal map'li iki sprite ve ışıktan etkilenmeyen bir quad
    if (lighting) {
        Renderer2D::setNormalMap(normalMap);
        Renderer2D::drawSpriteFast({ 40.f, 200.f, 0.f }, { 40.f, 40.f }, 0, { 0.9f, 0.9f, 0.9f, 1.f });
        Renderer2D::drawSpriteRotated({ 180.f, 160.f, 0.f }, { 36.f, -36.f }, 0.7f, 0,
                                      { 0.8f, 0.9f, 1.f, 1.f });
        Renderer2D::setNormalMap(0);
        Renderer2D::setUnshaded(true);
        Renderer2D::drawQuad({ 240.f, 20.f, 0.f }, { 24.f, 24.f }, { 1.f, 0.9f, 0.2f, 1.f });
        Renderer2D::setUnshaded(false);
    }

    Renderer2D::endScene();
    dev->destroyInstanceBuffer(retained);
}

}  // namespace

int main(int argc, char** argv) {
    const std::string backendName = argc > 1 ? argv[1] : "opengl";
    const std::string outPath     = argc > 2 ? argv[2] : "rhi_parity.png";
    const bool postMode  = argc > 3 && std::string(argv[3]) == "post";
    const bool lightMode = argc > 3 && std::string(argv[3]) == "light";
    const bool shapeMode = argc > 3 && std::string(argv[3]) == "shapes";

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
        } else if (shapeMode) {
            drawShapes();
        } else if (lightMode) {
            Scene scene("Isik");
            Lighting2D::Frame frame;
            setupLighting(scene, frame);
            static const unsigned int normalMap = makeDomeNormalMap();
            drawScene(&frame, normalMap);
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
