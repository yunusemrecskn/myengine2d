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
//  "shader" modunda kullanıcı shader'ları (.shader → SPIR-V → GLSL/MSL) quad,
//  mesh ve kalıcı tampon yollarında, doku parametresi ve ışıkla çizilir.
//
//  Sahne bilerek zor seçilmiştir: düz renk, gradient, çoklu doku slot'u, UV
//  alt-dikdörtgeni, alfa harmanlama ve döndürülmüş sprite bir arada; üst
//  sırada karışım modları (toplama/çıkarma/çarpma) ve çizim başına örnekleme
//  (tekrarla, aynala, doğrusal filtre).
// ══════════════════════════════════════════════════════════════════════════════
#include "Platform/Window.h"
#include "Runtime/DefaultSystems.h"
#include "Assets/AssetManager.h"
#include "Renderer/Renderer2D.h"
#include "Renderer/Font.h"
#include "Renderer/Framebuffer.h"
#include "RHI/GraphicsDevice.h"
#include "Renderer/ScreenCapture.h"
#include "Renderer/PostProcess.h"
#include "Renderer/Lighting2D.h"
#include "SceneRender/LightGather.h"
#include "Renderer/Geometry2D.h"
#include "SceneRender/SceneRenderer.h"
#include "Renderer/ShaderLibrary.h"
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include "Scene/Scene.h"
#include <glm/gtc/matrix_transform.hpp>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "Core/Log.h"
#include <atomic>

namespace {

// Direct invocations preserve the original boundary fixture. render_checks.py
// explicitly selects a stable phase for cross-API acceptance and zero for the
// boundary experiment. This never changes the production renderer.
float s_samplingPhase = 0.f;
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
    Geometry2D::buildPolygon(poly.points, poly.style(), { 32.f, 32.f }, v, idx);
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
    Geometry2D::buildLine(line.points, line.style(), { 1.f, 1.f }, v, idx);
    place({ 70.f, 110.f });
    Renderer2D::drawMesh(v.data(), v.size(), idx.data(), idx.size(), 0);

    Line2DComponent box;
    box.points = { { 0, 0 }, { 70, 0 }, { 70, 50 }, { 0, 50 } };
    box.closed = true;
    box.width = 6.f;
    box.color = { 0.9f, 0.3f, 0.8f, 1.f };
    Geometry2D::buildLine(box.points, box.style(), { 1.f, 1.f }, v, idx);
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
    ss.uvOffset = { s_samplingPhase, s_samplingPhase };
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
    LightGather::build(scene.getRegistry(), view, { 0.15f, 0.15f, 0.25f }, frame);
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

    // 12) Mesafe alanlı yazı (SDF): küçük, büyütülmüş ve renkli. Font araç
    //     kapanana kadar yaşar (doku uçuştaki karede kullanılıyor olabilir).
    {
        static Font* font = [] {
            auto* f = new Font();
            if (!f->loadFromFile("Assets/fonts/Inter.ttf", 13.f)) { delete f; return (Font*)nullptr; }
            return f;
        }();
        if (font) {
            Renderer2D::drawText(*font, "SDF: A\xC4\x9F\xC4\xB1\xC5\x9F 123", { 6.f, 333.f },
                                 { 1.f, 1.f, 1.f, 1.f }, 1.f);
            Renderer2D::drawText(*font, "Byk", { 150.f, 335.f }, { 1.f, 0.8f, 0.3f, 1.f }, 2.4f);
        }
    }

    // 11) Aydınlatma: normal map'li iki sprite ve ışıktan etkilenmeyen bir quad
    if (lighting) {
        Renderer2D::setNormalMap(normalMap);
        Renderer2D::drawSpriteFast({ 40.f, 200.f, 0.f }, { 40.f, 40.f }, 0, { 0.9f, 0.9f, 0.9f, 1.f }, { s_samplingPhase, s_samplingPhase });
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

// ── Kullanıcı shader'ları ────────────────────────────────────────────────────
// Çıktılar bilerek yumuşaktır (smoothstep, doğrusal renk işlemleri): GPU'ların
// sin/exp gibi fonksiyonlarındaki son-basamak farkları örnekleme sınırında
// büyük piksel farkına dönüşmesin.
const char* const kShaderTint = R"(
shader_type canvas_item;
uniform vec4 renk : source_color = vec4(1.0);
uniform float hiz = 2.0;
uniform int bant = 4;
uniform bool ters = false;
void fragment() {
    vec4 c = texture(TEXTURE, UV);
    float b = floor(UV.y * float(bant)) / float(bant);
    vec3 dalga = vec3(0.5 + 0.5 * sin(TIME * hiz + UV.x * 3.0), 0.8, 0.6 + 0.4 * b);
    if (ters) c.rgb = vec3(1.0) - c.rgb;
    COLOR = vec4(c.rgb * dalga, c.a) * COLOR * renk;
}
)";

const char* const kShaderDissolve = R"(
shader_type canvas_item;
uniform sampler2D gurultu : filter_nearest, repeat_enable;
uniform float miktar : hint_range(0.0, 1.0) = 0.45;
uniform vec4 kenar : source_color = vec4(1.0, 0.6, 0.1, 1.0);
void fragment() {
    float n = texture(gurultu, UV * 2.0).r;
    float a = smoothstep(miktar - 0.08, miktar + 0.08, n);
    vec4 c = COLOR;
    float k = smoothstep(0.0, 0.5, a) * (1.0 - smoothstep(0.5, 1.0, a));
    COLOR = vec4(mix(c.rgb, kenar.rgb, k * 2.0), c.a * a);
    float px = TEXTURE_PIXEL_SIZE.x;   // 1/32
    COLOR.g += px * 2.0;
}
)";

const char* const kShaderStripes = R"(
shader_type canvas_item;
render_mode blend_add;
uniform float aralik = 16.0;
void fragment() {
    float s = smoothstep(0.3, 0.7, abs(fract(WORLD_POSITION.x / aralik) - 0.5) * 2.0);
    COLOR = vec4(COLOR.rgb * s, COLOR.a * 0.8);
}
)";

// Ekran okuma: halka biçimli kırılma (şok dalgası) ve 9 örnekli bulanıklık.
const char* const kShaderShock = R"(
shader_type canvas_item;
render_mode unshaded;
uniform sampler2D ekran : hint_screen_texture, filter_linear;
uniform float guc = 0.04;
void fragment() {
    vec2 d = UV - 0.5;
    float r = length(d);
    float halka = smoothstep(0.2, 0.32, r) * (1.0 - smoothstep(0.32, 0.46, r));
    vec2 uv = SCREEN_UV - d / max(r, 1e-3) * halka * guc;
    vec3 c = texture(ekran, uv).rgb;
    COLOR = vec4(c * (1.0 + halka * 0.3), 1.0 - smoothstep(0.44, 0.5, r));
}
)";

const char* const kShaderBlur = R"(
shader_type canvas_item;
render_mode unshaded;
uniform sampler2D ekran : hint_screen_texture, filter_linear;
uniform float yaricap = 2.0;
void fragment() {
    vec2 px = SCREEN_PIXEL_SIZE * yaricap;
    vec3 c = vec3(0.0);
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x)
            c += texture(ekran, SCREEN_UV + vec2(float(x), float(y)) * px).rgb;
    COLOR = vec4(c / 9.0 * vec3(0.85, 0.95, 1.1), 1.0);
}
)";

// Köşe aşaması (vertex()): üst kenar kayar, TIME ile yükselir, renk ve UV
// köşede değişir. Doğrusal işlemler: backend'ler arası köşe konumu birebir.
const char* const kShaderSway = R"(
shader_type canvas_item;
uniform float egim = 14.0;
void vertex() {
    float ust = step(0.0, VERTEX.y);
    VERTEX.x += egim * ust;
    VERTEX.y += TIME * 4.0 * ust;
    COLOR.rgb *= mix(0.55, 1.0, ust);
    UV = UV * 2.0 - 0.5;
}
void fragment() {
    COLOR = texture(TEXTURE, UV) * VERTEX_COLOR;
}
)";

std::string writeTemp(const std::string& name, const std::string& text) {
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / "myengine_rhi_parity";
    std::filesystem::create_directories(dir);
    const std::filesystem::path path = dir / name;
    std::ofstream(path, std::ios::binary) << text;
    return path.string();
}

// Deterministik gürültü dokusu (PNG dosyası: materyal dokuları yoldan yüklenir).
std::string writeNoisePng() {
    constexpr int kTex = 32;
    std::vector<unsigned char> px(kTex * kTex * 4);
    std::uint32_t state = 1234567u;
    for (int i = 0; i < kTex * kTex; ++i) {
        state = state * 1664525u + 1013904223u;
        const unsigned char v = static_cast<unsigned char>(state >> 24);
        px[i * 4 + 0] = px[i * 4 + 1] = px[i * 4 + 2] = v;
        px[i * 4 + 3] = 255;
    }
    const std::string path =
        (std::filesystem::temp_directory_path() / "myengine_rhi_parity" / "gurultu.png").string();
    std::filesystem::create_directories(std::filesystem::path(path).parent_path());
    ScreenCapture::writePNG(path, px, kTex, kTex);
    return path;
}

void drawShaders() {
    const glm::mat4 vp = glm::ortho(0.f, static_cast<float>(kSize),
                                    0.f, static_cast<float>(kHeight), -1.f, 1.f);
    static const std::string tintPath = writeTemp("renk.shader", kShaderTint);
    static const std::string dissolvePath = writeTemp("cozulme.shader", kShaderDissolve);
    static const std::string stripesPath = writeTemp("serit.shader", kShaderStripes);
    static const std::string noisePath = writeNoisePng();
    static const std::string shockPath = writeTemp("sok.shader", kShaderShock);
    static const std::string blurPath = writeTemp("bulanik.shader", kShaderBlur);
    static const std::string swayPath = writeTemp("salinim.shader", kShaderSway);
    for (const std::string& path : { tintPath, dissolvePath, stripesPath, shockPath, blurPath, swayPath }) {
        const ShaderLibrary::Shader* sh = ShaderLibrary::load(path);
        if (!sh || sh->handle == kDefaultShader)
            std::fprintf(stderr, "shader yuklenemedi: %s\n%s\n", path.c_str(),
                         sh ? sh->error.c_str() : "?");
    }

    Scene scene("Shader");
    const unsigned int texA = makeCheckerTexture(4, 230, 60, 60);
    const unsigned int texB = makeCheckerTexture(8, 60, 200, 90);
    auto sprite = [&](const char* name, glm::vec3 pos, glm::vec2 size, unsigned int tex,
                      float rot = 0.f) {
        Entity e = scene.createEntity(name);
        auto& t = e.getComponent<TransformComponent>();
        t.position = pos;
        t.rotation.z = rot;
        auto& s = e.addComponent<SpriteComponent>();
        s.textureID = tex;
        s.size = size;
        return e;
    };
    Entity back = sprite("Zemin", { 128.f, 168.f, 0.f }, { 250.f, 330.f }, 0);
    back.getComponent<SpriteComponent>().color = { 0.16f, 0.18f, 0.26f, 1.f };

    // Renk shader'ı: iki sprite aynı materyal değerleriyle (tek batch), biri
    // farklı parametrelerle (batch bölünür), biri döndürülmüş.
    for (int i = 0; i < 3; ++i) {
        Entity e = sprite("Renk", { 40.f + i * 60.f, 290.f, 0.f }, { 52.f, 52.f },
                          i == 1 ? texB : texA, i == 2 ? 20.f : 0.f);
        e.getComponent<SpriteComponent>().uvOffset = { s_samplingPhase, s_samplingPhase };
        auto& m = e.addComponent<ShaderMaterialComponent>();
        m.setShader(tintPath);
        m.setParam("renk", glm::vec4(1.f, 0.9f, 0.8f, 1.f));
        if (i == 2) {
            m.setParam("bant", 3.f);
            m.setParam("ters", 1.f);
        }
    }
    // Çözülme: gürültü dokusu parametresi + kenar rengi.
    for (int i = 0; i < 2; ++i) {
        Entity e = sprite("Cozulme", { 50.f + i * 80.f, 210.f, 0.f }, { 64.f, 64.f }, texB);
        e.getComponent<SpriteComponent>().color = { 0.7f, 0.85f, 1.f, 1.f };
        auto& m = e.addComponent<ShaderMaterialComponent>();
        m.setShader(dissolvePath);
        m.setTexture("gurultu", noisePath);
        m.setParam("miktar", i == 0 ? 0.35f : 0.6f);
    }
    // Mesh yolu: toplamalı (render_mode blend_add) şeritli çokgen.
    Entity poly = scene.createEntity("Cokgen");
    poly.getComponent<TransformComponent>().position = { 150.f, 120.f, 0.f };
    auto& pg = poly.addComponent<Polygon2DComponent>();
    pg.points = { { -60, -40 }, { 60, -40 }, { 80, 20 }, { 0, 50 }, { -80, 20 } };
    pg.color = { 0.9f, 0.5f, 0.3f, 1.f };
    poly.addComponent<ShaderMaterialComponent>().setShader(stripesPath);
    // GPU parçacıkları: yerleşik shader'ın vertex()'i, sabit saatte (0.8 sn).
    Entity gpu = scene.createEntity("GPU");
    gpu.getComponent<TransformComponent>().position = { 214.f, 296.f, 0.f };
    auto& gp = gpu.addComponent<GPUParticlesComponent>();
    gp.amount = 400;
    gp.lifetime = 1.f;
    gp.shape = GPUParticlesComponent::Shape::Circle;
    gp.extents = { 6.f, 6.f };
    gp.spread = 180.f;
    gp.speedMin = 20.f; gp.speedMax = 45.f;
    gp.gravity = { 0.f, -30.f };
    gp.damping = 0.5f;
    gp.spinMin = 30.f; gp.spinMax = 90.f;
    gp.sizeStart = 7.f; gp.sizeEnd = 2.f;
    gp.colorStart = { 1.f, 0.8f, 0.3f, 1.f };
    gp.colorEnd = { 0.3f, 0.6f, 1.f, 0.2f };
    gp.started = true;
    gp.time = 0.8f;

    // Köşe aşaması: quad yolu (döndürülmüş) ve mesh yolu (çokgen; VERTEX dünya konumu).
    Entity sway = sprite("Salinim", { 214.f, 196.f, 0.f }, { 36.f, 48.f }, texA, 10.f);
    sway.addComponent<ShaderMaterialComponent>().setShader(swayPath);
    Entity swayPoly = scene.createEntity("SalinimCokgen");
    swayPoly.getComponent<TransformComponent>().position = { 26.f, 34.f, 0.f };
    auto& sp = swayPoly.addComponent<Polygon2DComponent>();
    sp.points = { { -18, -16 }, { 16, -18 }, { 12, 16 }, { -14, 12 } };
    sp.color = { 0.4f, 0.8f, 1.f, 1.f };
    auto& spm = swayPoly.addComponent<ShaderMaterialComponent>();
    spm.setShader(swayPath);
    spm.setParam("egim", 6.f);
    // Işıklı kullanıcı shader'ı: ışık bloğunun TIME/parametrelerle birlikte
    // okunduğu yol (gölgeli ışık + engelleyici).
    Entity lit = sprite("Isikli", { 200.f, 40.f, 0.f }, { 70.f, 50.f }, texA);
    lit.addComponent<ShaderMaterialComponent>().setShader(tintPath);
    Entity light = scene.createEntity("Isik");
    light.getComponent<TransformComponent>().position = { 160.f, 60.f, 0.f };
    auto& l = light.addComponent<Light2DComponent>();
    l.radius = 140.f;
    l.color = { 1.f, 0.85f, 0.6f };
    l.shadows = true;
    Entity wall = scene.createEntity("Duvar");
    wall.getComponent<TransformComponent>().position = { 175.f, 52.f, 0.f };
    wall.addComponent<LightOccluder2DComponent>().points = { { -4, -4 }, { 4, -4 }, { 4, 4 }, { -4, 4 } };
    scene.settings().environment.ambientLight = { 0.35f, 0.35f, 0.45f };
    // Ekran okuyanlar en üst katmanda: altlarındaki her şeyin kopyasını kırar
    // ve bulandırır (kopya ilk kullanımda bir kez alınır, ikisi aynı kopyayı okur).
    Entity shock = sprite("Sok", { 120.f, 250.f, 0.f }, { 110.f, 110.f }, 0);
    shock.getComponent<SpriteComponent>().layer = 9;
    shock.addComponent<ShaderMaterialComponent>().setShader(shockPath);
    Entity blur = sprite("Cam", { 90.f, 215.f, 0.f }, { 70.f, 60.f }, 0);
    blur.getComponent<SpriteComponent>().layer = 9;
    blur.addComponent<ShaderMaterialComponent>().setShader(blurPath);

    SceneRenderer::Options options;
    options.overrideViewProj = &vp;
    options.postProcess = false;
    options.shaderTime = 1.25f;
    SceneRenderer::render(scene, kSize, kHeight, options);

    // Kalıcı tampon yolu (tilemap parçaları): materyal Renderer2D'ye doğrudan.
    GraphicsDevice* dev = RHI::device();
    std::vector<QuadInstance> quads;
    for (int i = 0; i < 4; ++i) {
        QuadInstance q{};
        q.center = { 12.f + i * 18.f, 0.f, 0.f };
        q.axes = { 16.f, 0.f, 0.f, 16.f };
        q.uvRect = { 0.f, 0.f, 1.f, 1.f };
        q.colors[0] = q.colors[1] = q.colors[2] = q.colors[3] = packRGBA8({ 1.f, 1.f, 1.f, 1.f });
        quads.push_back(q);
    }
    const InstanceBufferHandle retained = dev->createInstanceBuffer(quads.data(), quads.size());
    ShaderMaterialComponent dissolve;
    dissolve.setShader(dissolvePath);
    dissolve.setTexture("gurultu", noisePath);
    Renderer2D::beginScene(vp);
    Renderer2D::setShaderTime(1.25f);
    if (const ShaderLibrary::Resolved* r = ShaderLibrary::resolve(dissolve))
        Renderer2D::setShader(&r->state);
    Renderer2D::drawRetained(retained, 0, quads.size(), texA, 0,
                             glm::translate(glm::mat4(1.f), { 6.f, 150.f, 0.f }));
    Renderer2D::setShader(nullptr);
    Renderer2D::endScene();
    dev->destroyInstanceBuffer(retained);
}

// Alt görüntü (C1.10d): "Goz" sahnenin sol üstünü kendi hedefine çizer
// (hedef değiştirip geri dönme). Sağdaki sprite ve alttaki çokgen o dokuyu
// gösterir; görüntünün kendi bölgesindeki küçük "Ayna" onu gösterdiği için
// kendi çiziminde saydamdır (geri besleme koruması), ana çizimde doludur.
void drawViewports() {
    const glm::mat4 vp = glm::ortho(0.f, static_cast<float>(kSize),
                                    0.f, static_cast<float>(kHeight), -1.f, 1.f);
    Scene scene("Alt goruntu");
    const unsigned int texA = makeCheckerTexture(4, 230, 60, 60);
    const unsigned int texB = makeCheckerTexture(8, 60, 200, 90);
    auto sprite = [&](const char* name, glm::vec2 pos, glm::vec2 size, unsigned int tex, int layer = 0) {
        Entity e = scene.createEntity(name);
        e.getComponent<TransformComponent>().position = { pos.x, pos.y, 0.f };
        auto& s = e.addComponent<SpriteComponent>();
        s.textureID = tex;
        s.size = size;
        s.layer = layer;
        return e;
    };
    sprite("Zemin", { 128.f, 168.f }, { 250.f, 330.f }, 0).getComponent<SpriteComponent>().color = { 0.16f, 0.18f, 0.26f, 1.f };
    sprite("A", { 50.f, 260.f }, { 40.f, 40.f }, texA, 1);
    sprite("B", { 96.f, 236.f }, { 32.f, 48.f }, texB, 1);
    sprite("C", { 40.f, 120.f }, { 48.f, 48.f }, texB, 1);

    Entity eye = scene.createEntity("Goz");
    eye.getComponent<TransformComponent>().position = { 70.f, 250.f, 0.f };
    auto& sv = eye.addComponent<SubViewportComponent>();
    sv.width = 96;
    sv.height = 64;
    sv.zoom = 1.f;
    sv.background = SubViewportComponent::Background::Color;
    sv.clearColor = { 0.35f, 0.1f, 0.45f, 1.f };

    Entity screen = sprite("Perde", { 184.f, 250.f }, { 96.f, 64.f }, 0, 2);
    screen.getComponent<SpriteComponent>().texturePath = "viewport:Goz";
    Entity mirror = sprite("Ayna", { 84.f, 262.f }, { 24.f, 16.f }, 0, 2);
    mirror.getComponent<SpriteComponent>().texturePath = "viewport:Goz";
    Entity board = scene.createEntity("Pano");
    board.getComponent<TransformComponent>().position = { 170.f, 120.f, 0.f };
    auto& poly = board.addComponent<Polygon2DComponent>();
    poly.points = { { -48.f, -32.f }, { 48.f, -32.f }, { 48.f, 32.f }, { -48.f, 32.f } };
    poly.texturePath = "viewport:Goz";

    SceneRenderer::Options options;
    options.overrideViewProj = &vp;
    options.postProcess = false;
    options.shaderTime = 0.f;
    SceneRenderer::render(scene, kSize, kHeight, options);
}

}  // namespace

// Doku yaşam döngüsü (ısınma karesinde, ölçülen görüntüyü etkilemez):
//  • aynı karede çizilip silinen doku ve render hedefi kaydedilen kareyi
//    bozmaz (Vulkan eskiden kaynakları kare kaydedilirken siliyordu);
//  • silinen dokunun yuvası yeni dokuya verilince eski tanıtıcı geçersizdir
//    (Metal/Vulkan; GL adları sürücünündür);
//  • replaceTexture tanıtıcıyı koruyup boyutu değiştirir.
bool lifetimeChecks(GraphicsDevice& dev, RenderBackend backend) {
    const glm::mat4 vp = glm::ortho(0.f, static_cast<float>(kSize),
                                    0.f, static_cast<float>(kHeight), -1.f, 1.f);
    const std::uint32_t red = 0xFF0000FFu;
    const TextureHandle a = Renderer2D::createTexture(reinterpret_cast<const unsigned char*>(&red),
                                                      1, 1, 4, TextureFilter::Nearest);
    RenderTargetHandle rt = dev.createRenderTarget(16, 16);
    Renderer2D::beginScene(vp);
    Renderer2D::drawSpriteFast({ 10.f, 10.f, 0.f }, { 8.f, 8.f }, a);
    Renderer2D::drawSpriteFast({ 20.f, 10.f, 0.f }, { 8.f, 8.f }, dev.renderTargetTexture(rt));
    Renderer2D::destroyTexture(a);     // bekleyen batch önce çizilir
    Renderer2D::endScene();
    dev.destroyRenderTarget(rt);
    const TextureHandle b = Renderer2D::createTexture(reinterpret_cast<const unsigned char*>(&red),
                                                      1, 1, 4, TextureFilter::Nearest);
    int w = 0, h = 0;
    bool ok = true;
    if (backend != RenderBackend::OpenGL && (b == a || dev.getTextureSize(a, w, h))) {
        std::fprintf(stderr, "Bayat doku tanitici gecerli kaldi (%u -> %u)\n", a, b);
        ok = false;
    }
    std::vector<std::uint32_t> big(4 * 3, 0xFF00FF00u);
    TextureDesc desc;
    desc.pixels = big.data();
    desc.width = 4;
    desc.height = 3;
    desc.channels = 4;
    desc.filter = TextureFilter::Nearest;
    if (!dev.replaceTexture(b, desc) || !dev.getTextureSize(b, w, h) || w != 4 || h != 3) {
        std::fprintf(stderr, "replaceTexture tanitici korumadi ya da boyut yanlis\n");
        ok = false;
    }
    Renderer2D::destroyTexture(b);
    return ok;
}

int main(int argc, char** argv) {
    if (const char* phase = std::getenv("MYENGINE_PARITY_UV_PHASE")) {
        char* end = nullptr;
        s_samplingPhase = std::strtof(phase, &end);
        if (end == phase || *end || !std::isfinite(s_samplingPhase) || std::abs(s_samplingPhase) > .01f) {
            std::fprintf(stderr, "Invalid diagnostic UV phase\n");
            return 2;
        }
        std::printf("RHI parity UV phase: %.9g\n", s_samplingPhase);
    }
    std::atomic<bool> loggedError{false};
    struct ResetSink { ~ResetSink() { Log::setSink(nullptr); } } resetSink;
    Log::setSink([&](Log::Level level, const std::string&) { if (level == Log::Level::Error) loggedError.store(true); });
    Runtime::useDefaultSystems();   // sahneler uygulamadaki sistem sırasıyla çalışır
    AssetManager::init();           // shader materyallerinin dokuları (uygulamadaki gibi)
    const std::string backendName = argc > 1 ? argv[1] : "opengl";
    const std::string outPath     = argc > 2 ? argv[2] : "rhi_parity.png";
    const bool postMode  = argc > 3 && std::string(argv[3]) == "post";
    const bool lightMode = argc > 3 && std::string(argv[3]) == "light";
    const bool shapeMode = argc > 3 && std::string(argv[3]) == "shapes";
    const bool shaderMode = argc > 3 && std::string(argv[3]) == "shader";
    const bool viewportMode = argc > 3 && std::string(argv[3]) == "viewport";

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
        if (!window.beginFrame()) return 11;
        fbo.bind();
        if (frame == 0 && !lifetimeChecks(*window.getDevice(), backend)) return 10;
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
        } else if (shaderMode) {
            drawShaders();
        } else if (viewportMode) {
            drawViewports();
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

    const bool failed = loggedError.load() || window.getDevice()->hasDeviceError() || !window.getDevice()->waitIdle();
    fbo.destroy();
    Renderer2D::shutdown();
    window.shutdown();
    Log::setSink(nullptr);
    return failed ? 12 : 0;
}
