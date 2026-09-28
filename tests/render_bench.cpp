// ══════════════════════════════════════════════════════════════════════════════
//  render_bench — Render yolunun ÖLÇÜM aracı (geçti/kaldı testi değildir)
//
//  Deterministik sahneleri SceneRenderer (oyunun ve editörün kullandığı yol)
//  ile offscreen bir hedefe çizer ve senaryo başına şunları raporlar:
//    • CPU p50/min — SceneRenderer içinde geçen süre (culling + vertex üretimi
//                    + GPU'ya gönderim), kare başına medyan ve en iyi değer
//    • begin/end   — beginFrame (drawable/fence bekleme) ve endFrame (sunum)
//    • kare p50    — tek karenin medyan duvar saati süresi
//    • kare ort    — N karenin toplam süresi / N; ölçüm bir GPU geri okumasıyla
//                    biter, yani GPU işi de dahildir (FPS buradan)
//    • draw call, quad ve batch bölünme sayıları
//
//      ./MyEngineRenderBench metal
//      ./MyEngineRenderBench opengl --frames 1200 --only rotated
//      ./MyEngineRenderBench vulkan --shots out/vk      (son kareleri PNG yazar)
//      ./MyEngineRenderBench compare once.png sonra.png [tolerans=0]
//
//  Ölçümü Release derlemesinde alın; Debug sayıları anlamsızdır. Aynı makinede,
//  aynı pencere boyutunda ve pil/şarj durumunda karşılaştırın.
// ══════════════════════════════════════════════════════════════════════════════
#include "Core/Window.h"
#include "ECS/Components.h"
#include "Renderer/Font.h"
#include "Renderer/Framebuffer.h"
#include "Renderer/Renderer2D.h"
#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/SceneRenderer.h"
#include "Renderer/ScreenCapture.h"
#include "Scene/Scene.h"
#include "stb_image.h"
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <limits>
#include <string>
#include <vector>

namespace {

constexpr int kTargetW = 1280;
constexpr int kTargetH = 720;
constexpr int kWarmupFrames = 30;
constexpr int kSpriteCount = 10000;

using Clock = std::chrono::steady_clock;

// ── Deterministik dokular ───────────────────────────────────────────────────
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
    return Renderer2D::createTexture(px.data(), kTex, kTex, 4, TextureFilter::Nearest);
}

// 4×4 hücreli tileset: her hücre farklı renk, kenarı koyu çerçeveli.
unsigned int makeTilesetTexture() {
    constexpr int kCell = 16, kCols = 4, kTex = kCell * kCols;
    std::vector<unsigned char> px(kTex * kTex * 4);
    for (int y = 0; y < kTex; ++y) {
        for (int x = 0; x < kTex; ++x) {
            const int idx = (y / kCell) * kCols + (x / kCell);
            const bool edge = (x % kCell) == 0 || (y % kCell) == 0;
            unsigned char* p = &px[(y * kTex + x) * 4];
            p[0] = edge ? 20 : static_cast<unsigned char>(60 + idx * 12);
            p[1] = edge ? 20 : static_cast<unsigned char>(200 - idx * 9);
            p[2] = edge ? 20 : static_cast<unsigned char>(90 + (idx * 37) % 150);
            p[3] = 255;
        }
    }
    return Renderer2D::createTexture(px.data(), kTex, kTex, 4, TextureFilter::Nearest);
}

struct Textures {
    std::vector<unsigned int> checkers;   // 24 farklı dama tahtası
    unsigned int tileset = 0;
    Font* font = nullptr;                 // arial.ttf yüklenemezse nullptr
};

const glm::vec4 kPalette[6] = {
    { 0.95f, 0.45f, 0.40f, 1.f }, { 0.98f, 0.75f, 0.30f, 1.f },
    { 0.45f, 0.85f, 0.50f, 1.f }, { 0.35f, 0.70f, 0.95f, 1.f },
    { 0.70f, 0.55f, 0.95f, 1.f }, { 0.95f, 0.55f, 0.80f, 1.f },
};

// Editör stres testiyle aynı ızgara: kenar = ceil(sqrt(n)), aralık 56.
constexpr float kSpacing = 56.f;
int gridSide(int count) { return static_cast<int>(std::ceil(std::sqrt((double)count))); }
glm::vec3 gridPos(int i, int side) {
    const float off = side * kSpacing * 0.5f;
    return { (i % side) * kSpacing - off, (i / side) * kSpacing - off, 0.f };
}
glm::vec4 gridBounds(int count) {
    const float half = gridSide(count) * kSpacing * 0.5f + kSpacing;
    return { -half, -half, half, half };
}

SpriteComponent& addSprite(Scene& scene, int i, int side) {
    Entity e = scene.createEntity("bench");
    e.getComponent<TransformComponent>().position = gridPos(i, side);
    auto& sp = e.addComponent<SpriteComponent>();
    sp.size  = { 40.f, 40.f };
    sp.color = kPalette[i % 6];
    sp.layer = 1;
    return sp;
}

struct Scenario {
    const char* name;
    const char* about;
    // Sahneyi kurar, kameranın göreceği dünya dikdörtgenini döndürür.
    std::function<glm::vec4(Scene&, const Textures&)> build;
    bool drawColliders = false;   // F1 debug pass'i (DebugDraw çizgileri)
    bool needsFont = false;
};

std::vector<Scenario> makeScenarios() {
    std::vector<Scenario> list;

    list.push_back({ "static", "10k dönüşsüz renkli sprite (editör stres testi)",
        [](Scene& scene, const Textures&) {
            const int side = gridSide(kSpriteCount);
            for (int i = 0; i < kSpriteCount; ++i)
                addSprite(scene, i, side).textureID = Renderer2D::getWhiteTextureID();
            return gridBounds(kSpriteCount);
        } });

    list.push_back({ "scaled", "10k dönüşsüz, ölçekli, dokulu sprite",
        [](Scene& scene, const Textures& tex) {
            const int side = gridSide(kSpriteCount);
            auto view = scene.getRegistry().view<TransformComponent>();
            for (int i = 0; i < kSpriteCount; ++i)
                addSprite(scene, i, side).textureID = tex.checkers[0];
            for (auto e : view)
                view.get<TransformComponent>(e).scale = { 1.25f, 0.75f, 1.f };
            return gridBounds(kSpriteCount);
        } });

    list.push_back({ "rotated", "10k dönen + ölçekli (+ yarısı aynalı) sprite",
        [](Scene& scene, const Textures& tex) {
            const int side = gridSide(kSpriteCount);
            for (int i = 0; i < kSpriteCount; ++i) {
                auto& sp = addSprite(scene, i, side);
                sp.textureID = tex.checkers[1];
                sp.flipX = (i % 2) == 0;
            }
            int i = 0;
            auto view = scene.getRegistry().view<TransformComponent>();
            for (auto e : view) {
                auto& t = view.get<TransformComponent>(e);
                t.rotation.z = static_cast<float>((i * 37) % 350 + 5);   // hiç 0 değil
                t.scale = { 1.1f, 0.9f, 1.f };
                ++i;
            }
            return gridBounds(kSpriteCount);
        } });

    list.push_back({ "multitex", "10k sprite, 24 doku iç içe (16 yuva sınırını aşar)",
        [](Scene& scene, const Textures& tex) {
            const int side = gridSide(kSpriteCount);
            for (int i = 0; i < kSpriteCount; ++i)
                addSprite(scene, i, side).textureID =
                    tex.checkers[static_cast<size_t>(i) % tex.checkers.size()];
            return gridBounds(kSpriteCount);
        } });

    list.push_back({ "tilemap", "200x200 tilemap, tamamı görünür (~36k dolu hücre)",
        [](Scene& scene, const Textures& tex) {
            constexpr int kSize = 200;
            constexpr float kCell = 32.f;
            const float half = kSize * kCell * 0.5f;
            Entity e = scene.createEntity("bench_map");
            e.getComponent<TransformComponent>().position = { -half, half, 0.f };
            auto& tm = e.addComponent<TilemapComponent>();
            tm.tilesetTexture = tex.tileset;
            tm.tilesetColumns = 4;
            tm.tilesetRows    = 4;
            tm.width = tm.height = kSize;
            tm.cellSize = kCell;
            tm.generateColliders = false;
            tm.ensureSize();
            for (int r = 0; r < kSize; ++r)
                for (int c = 0; c < kSize; ++c)
                    tm.set(c, r, ((c * 7 + r * 11) % 11 == 0) ? 0 : (c * 7 + r * 3) % 16 + 1);
            return glm::vec4{ -half, -half, half, half };
        } });

    list.push_back({ "particles", "10k parçacık (tek emitter, rastgelelik yok)",
        [](Scene& scene, const Textures&) {
            Entity e = scene.createEntity("bench_fx");
            auto& em = e.addComponent<ParticleEmitterComponent>();
            em.emitting = false;
            em.preview = false;
            em.maxParticles = kSpriteCount;
            em.sizeStart = 34.f;
            em.sizeEnd = 6.f;
            em.colorStart = { 1.f, 0.85f, 0.2f, 1.f };
            em.colorEnd   = { 0.9f, 0.1f, 0.05f, 0.25f };
            em.layer = 8;
            const int side = gridSide(kSpriteCount);
            em.pool.reserve(kSpriteCount);
            for (int i = 0; i < kSpriteCount; ++i) {
                ParticleEmitterComponent::Particle p;
                const glm::vec3 g = gridPos(i, side);
                p.pos = { g.x + (i % 5) * 3.f, g.y - (i % 7) * 2.f };
                p.maxLife = 1.f;
                p.life = 0.15f + 0.8f * static_cast<float>((i * 29) % 100) / 100.f;
                em.pool.push_back(p);
            }
            return gridBounds(kSpriteCount);
        } });

    list.push_back({ "text", "400 dünya içi metin (~9k glif, yarısı ortalı)",
        [](Scene& scene, const Textures& tex) {
            constexpr int kCount = 400;
            const int side = gridSide(kCount);
            const float spacing = 260.f;
            const float off = side * spacing * 0.5f;
            for (int i = 0; i < kCount; ++i) {
                Entity e = scene.createEntity("bench_text");
                e.getComponent<TransformComponent>().position = {
                    (i % side) * spacing - off, (i / side) * 70.f - side * 35.f, 0.f };
                auto& txt = e.addComponent<TextComponent>();
                txt.font = tex.font;
                txt.text = "Skor " + std::to_string(10000 + i * 37) + " MyEngine";
                txt.color = kPalette[i % 6];
                txt.scale = 0.8f + 0.1f * static_cast<float>(i % 4);
                txt.centered = (i % 2) == 0;
            }
            return glm::vec4{ -off - 200.f, -side * 35.f - 100.f,
                              off + 200.f,  side * 35.f + 100.f };
        }, false, true });

    list.push_back({ "debug", "F1 collider görünümü: 2000 kutu + 400 daire çizgisi",
        [](Scene& scene, const Textures&) {
            constexpr int kCount = 2400;
            const int side = gridSide(kCount);
            for (int i = 0; i < kCount; ++i) {
                Entity e = scene.createEntity("bench_col");
                auto& t = e.getComponent<TransformComponent>();
                t.position = gridPos(i, side);
                t.rotation.z = static_cast<float>((i * 23) % 90);
                if (i % 6 == 5) {
                    e.addComponent<CircleColliderComponent>().radius = 18.f;
                } else {
                    auto& bc = e.addComponent<BoxColliderComponent>();
                    bc.size = { 40.f, 28.f };
                }
            }
            return gridBounds(kCount);
        }, true });

    return list;
}

// ── Ölçüm ───────────────────────────────────────────────────────────────────
struct Result {
    std::string name;
    unsigned quads = 0, drawCalls = 0, flushQuad = 0, flushTex = 0;
    // p50 = medyan. Metal/Vulkan'da sunum beklemesi ve CPU frekans değişimi
    // ortalamayı oynatır; medyan ve min karşılaştırma için daha kararlıdır.
    double cpuP50Ms = 0.0, cpuMinMs = 0.0;
    double beginP50Ms = 0.0, endP50Ms = 0.0;
    double frameP50Ms = 0.0, frameAvgMs = 0.0;
    int frames = 0;
};

double median(std::vector<double> v) {
    if (v.empty()) return 0.0;
    const size_t mid = v.size() / 2;
    std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(mid), v.end());
    return v[mid];
}

double msSince(Clock::time_point t) {
    return std::chrono::duration<double, std::milli>(Clock::now() - t).count();
}

// beginMs: beginFrame (drawable edinme / uçuştaki kare fence'i bekleme)
// endMs:   endFrame   (komut gönderimi + sunum)
bool renderFrame(Window& window, Framebuffer& fbo, Scene& scene,
                 const SceneRenderer::Options& options,
                 double* beginMs = nullptr, double* endMs = nullptr) {
    SDL_PumpEvents();   // macOS pencere sunucusu yanıt bekler
    Renderer2D::resetStats();
    auto t = Clock::now();
    if (!window.beginFrame()) return false;
    if (beginMs) *beginMs += msSince(t);
    fbo.bind();
    Renderer2D::clear(0.10f, 0.11f, 0.14f, 1.f);
    SceneRenderer::render(scene, kTargetW, kTargetH, options);
    fbo.unbind();
    t = Clock::now();
    window.endFrame();
    if (endMs) *endMs += msSince(t);
    return true;
}

Result runScenario(Window& window, Framebuffer& fbo, const Scenario& sc,
                   const Textures& tex, int frames, const std::string& shotsDir) {
    Scene scene(sc.name);
    const glm::vec4 b = sc.build(scene, tex);
    const glm::mat4 vp = glm::ortho(b.x, b.z, b.y, b.w, -1.f, 1.f);
    SceneRenderer::Options options;
    options.overrideViewProj = &vp;
    options.drawColliders = sc.drawColliders;

    for (int i = 0; i < kWarmupFrames; ++i) renderFrame(window, fbo, scene, options);

    Result r;
    r.name = sc.name;
    r.cpuMinMs = std::numeric_limits<double>::max();
    std::vector<double> cpu, begin, end, frame;
    cpu.reserve(static_cast<size_t>(frames));
    begin.reserve(static_cast<size_t>(frames));
    end.reserve(static_cast<size_t>(frames));
    frame.reserve(static_cast<size_t>(frames));

    std::vector<unsigned char> pixels;
    int w = 0, h = 0;
    const auto t0 = Clock::now();
    for (int i = 0; i < frames; ++i) {
        double beginMs = 0.0, endMs = 0.0;
        const auto frameStart = Clock::now();
        if (!renderFrame(window, fbo, scene, options, &beginMs, &endMs)) continue;
        frame.push_back(msSince(frameStart));
        begin.push_back(beginMs);
        end.push_back(endMs);
        const Renderer2D::Stats st = Renderer2D::getStats();
        cpu.push_back(st.sceneCpuMs);
        r.cpuMinMs = std::min(r.cpuMinMs, static_cast<double>(st.sceneCpuMs));
        r.quads = st.quadCount;
        r.drawCalls = st.drawCalls;
        r.flushQuad = st.flushQuadFull;
        r.flushTex = st.flushTextureFull;
        ++r.frames;
    }
    // Geri okuma GPU'nun bütün kareleri bitirmesini bekler → kare süresine
    // GPU işi de girer.
    window.getDevice()->readRenderTarget(fbo.getHandle(), pixels, w, h);
    const auto t1 = Clock::now();

    if (r.frames > 0) {
        r.cpuP50Ms = median(cpu);
        r.beginP50Ms = median(begin);
        r.endP50Ms = median(end);
        r.frameP50Ms = median(frame);
        r.frameAvgMs =
            std::chrono::duration<double, std::milli>(t1 - t0).count() / r.frames;
    } else {
        r.cpuMinMs = 0.0;
    }

    if (!shotsDir.empty() && !pixels.empty()) {
        const std::string path = shotsDir + "/" + sc.name + ".png";
        if (!ScreenCapture::writePNG(path, pixels, w, h))
            std::fprintf(stderr, "PNG yazilamadi: %s\n", path.c_str());
    }
    return r;
}

// ── PNG karşılaştırma ───────────────────────────────────────────────────────
int comparePngs(const char* pathA, const char* pathB, int tolerance) {
    int wa = 0, ha = 0, ca = 0, wb = 0, hb = 0, cb = 0;
    unsigned char* a = stbi_load(pathA, &wa, &ha, &ca, 4);
    unsigned char* b = stbi_load(pathB, &wb, &hb, &cb, 4);
    if (!a || !b) {
        std::fprintf(stderr, "Okunamadi: %s\n", !a ? pathA : pathB);
        if (a) stbi_image_free(a);
        if (b) stbi_image_free(b);
        return 2;
    }
    if (wa != wb || ha != hb) {
        std::printf("BOYUT FARKLI: %dx%d vs %dx%d\n", wa, ha, wb, hb);
        stbi_image_free(a);
        stbi_image_free(b);
        return 1;
    }
    const size_t pixelCount = static_cast<size_t>(wa) * static_cast<size_t>(ha);
    size_t differing = 0;
    int maxDiff = 0;
    for (size_t i = 0; i < pixelCount; ++i) {
        int d = 0;
        for (int ch = 0; ch < 4; ++ch)
            d = std::max(d, std::abs(int(a[i * 4 + ch]) - int(b[i * 4 + ch])));
        if (d > 0) ++differing;
        maxDiff = std::max(maxDiff, d);
    }
    stbi_image_free(a);
    stbi_image_free(b);

    const bool ok = maxDiff <= tolerance;
    std::printf("%s %s | %zu / %zu piksel farkli (%.4f%%), en buyuk kanal farki %d "
                "(tolerans %d)\n",
                ok ? "AYNI " : "FARKLI", pathB, differing, pixelCount,
                pixelCount ? 100.0 * differing / pixelCount : 0.0, maxDiff, tolerance);
    return ok ? 0 : 1;
}

void usage() {
    std::fprintf(stderr,
        "Kullanim:\n"
        "  MyEngineRenderBench <opengl|metal|vulkan> [--frames N] [--only ad]"
        " [--shots dizin]\n"
        "  MyEngineRenderBench compare a.png b.png [tolerans=0]\n");
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) { usage(); return 2; }

    if (std::strcmp(argv[1], "compare") == 0) {
        if (argc < 4) { usage(); return 2; }
        const int tolerance = argc > 4 ? std::atoi(argv[4]) : 0;
        return comparePngs(argv[2], argv[3], tolerance);
    }

    RenderBackend backend{};
    if (!RHI::parseBackend(argv[1], backend)) {
        std::fprintf(stderr, "Bilinmeyen backend: %s\n", argv[1]);
        return 2;
    }
    if (!RHI::isBackendAvailable(backend)) {
        std::fprintf(stderr, "Backend bu derlemede yok: %s\n", argv[1]);
        return 3;
    }

    int frames = 600;
    std::string only, shotsDir;
    for (int i = 2; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--frames" && i + 1 < argc)      frames = std::max(1, std::atoi(argv[++i]));
        else if (arg == "--only" && i + 1 < argc)   only = argv[++i];
        else if (arg == "--shots" && i + 1 < argc)  shotsDir = argv[++i];
        else { usage(); return 2; }
    }
    if (!shotsDir.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(shotsDir, ec);
    }

    Window window;
    if (!window.init("Render bench", 640, 360, /*vsync*/ false, /*fullscreen*/ false,
                     backend, /*allowFallback*/ false) ||
        window.getBackend() != backend) {
        std::fprintf(stderr, "%s baslatilamadi\n", argv[1]);
        return 4;
    }
    Renderer2D::init();

    Framebuffer fbo;
    if (!fbo.create(kTargetW, kTargetH)) {
        std::fprintf(stderr, "Render hedefi olusturulamadi\n");
        return 6;
    }

    Textures tex;
    for (int i = 0; i < 24; ++i)
        tex.checkers.push_back(makeCheckerTexture(
            2 + i % 6, static_cast<unsigned char>(80 + i * 7),
            static_cast<unsigned char>(220 - i * 5), static_cast<unsigned char>(40 + i * 8)));
    tex.tileset = makeTilesetTexture();
    Font font;
    if (font.loadFromFile("arial.ttf", 32.f)) tex.font = &font;
    else std::fprintf(stderr, "arial.ttf yuklenemedi (proje kokunden calistirin); "
                              "'text' senaryosu atlanacak\n");

#ifdef NDEBUG
    const char* buildType = "Release";
#else
    const char* buildType = "Debug (olcum anlamsiz!)";
#endif
    std::printf("backend: %s | cihaz: %s | hedef %dx%d | %d kare (+%d isinma) | %s\n\n",
                RHI::backendName(backend), window.getDevice()->deviceName(),
                kTargetW, kTargetH, frames, kWarmupFrames, buildType);
    std::printf("%-10s %6s %5s %11s %8s %8s %9s %8s %9s %8s %6s\n", "senaryo", "quad",
                "draw", "bolunme q/t", "CPU p50", "CPU min", "begin p50", "end p50",
                "kare p50", "kare ort", "FPS");

    bool any = false;
    for (const Scenario& sc : makeScenarios()) {
        if (!only.empty() && only != sc.name) continue;
        if (sc.needsFont && !tex.font) continue;
        any = true;
        const Result r = runScenario(window, fbo, sc, tex, frames, shotsDir);
        std::printf("%-10s %6u %5u %6u/%-4u %8.3f %8.3f %9.3f %8.3f %9.3f %8.3f %6.0f\n",
                    r.name.c_str(), r.quads, r.drawCalls, r.flushQuad, r.flushTex,
                    r.cpuP50Ms, r.cpuMinMs, r.beginP50Ms, r.endP50Ms, r.frameP50Ms,
                    r.frameAvgMs, r.frameAvgMs > 0.0 ? 1000.0 / r.frameAvgMs : 0.0);
        std::fflush(stdout);
    }
    if (!any) std::fprintf(stderr, "Senaryo bulunamadi: %s\n", only.c_str());

    for (unsigned int t : tex.checkers) Renderer2D::destroyTexture(t);
    Renderer2D::destroyTexture(tex.tileset);
    fbo.destroy();
    Renderer2D::shutdown();
    window.shutdown();
    return any ? 0 : 2;
}
