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
//      ./MyEngineRenderBench metal --window             (doğrudan pencereye)
//      ./MyEngineRenderBench compare once.png sonra.png [tolerans=0]
//
//  --window: sahne offscreen hedef yerine 1280×720 PİKSELLİK pencerenin kendisine
//  çizilir ve her kare sunulur — gerçek oyun döngüsü. Diğer motorlarla kıyas
//  (bench/godot, tools/compare_godot.sh) bu modda yapılır; her senaryo için
//  makinece okunur bir satır da basılır:
//      RESULT <senaryo> <kare_ort_ms> <kare_p50_ms> <fps> <cpu_p50_ms> <guncelleme_p50_ms>
//
//  physics_boxes / physics_circles: --count kadar dinamik gövde bir kaba
//  dökülür; her kare TAM BİR 1/60 sn fizik adımı atılır (Godot: --fixed-fps 60).
//  "güncelleme" sütunu Scene::onUpdate süresidir (fizik adımı + ECS eşitleme).
//
//  Ölçümü Release derlemesinde alın; Debug sayıları anlamsızdır. Aynı makinede,
//  aynı pencere boyutunda ve pil/şarj durumunda karşılaştırın.
// ══════════════════════════════════════════════════════════════════════════════
#include "Platform/Window.h"
#include "Runtime/DefaultSystems.h"
#include "Assets/AssetManager.h"
#include "Scene/Components/Components.h"
#include "Renderer/Font.h"
#include "Renderer/Framebuffer.h"
#include "Renderer/Renderer2D.h"
#include "Renderer/Lighting2D.h"
#include "RHI/GraphicsDevice.h"
#if MYENGINE_HAS_METAL
#include "RHI/MetalDevice.h"
#endif
#include "SceneRender/SceneRenderer.h"
#include "Renderer/ScreenCapture.h"
#include "Scene/Scene.h"
#include "Scene/Hierarchy.h"
#include "Scene/SceneSerializer.h"
#include "Core/Random.h"
#include "Core/Log.h"
#include "nlohmann/json.hpp"
#include "bench_thermal.h"
#include <fstream>
#include <iomanip>
#include <stdexcept>
#include <atomic>
#include <unordered_map>
#include "Physics/PhysicsWorld.h"
#include "stb/stb_image.h"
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

#if MYENGINE_BENCH_FRONT
void benchBringWindowToFront(SDL_Window* window);   // tests/bench_front_mac.mm
#endif

namespace {

int kTargetW = 1280;
int kTargetH = 720;
int kWarmupFrames = 30;
double g_warmupSeconds = 0, g_minSeconds = 0;
std::string g_rawPath, g_scenePath, g_thermalPath;
bool g_trackedUpdates=false;
bool g_detailedMeasurements=true;
RenderDeviceOptions g_renderOptions;
std::atomic<bool> g_loggedError{false};
// Sprite senaryolarının nesne sayısı (--count ile değişir; varsayılan 10k).
int kSpriteCount = 10000;

using Clock = std::chrono::steady_clock;

// ── Deterministik dokular ───────────────────────────────────────────────────
// Satır y, belleğe (kTex-1-y)'ye yazılır: motor dokunun ilk satırını ALTTA
// gösterir (GL düzeni), Godot ise üstte. Böylece iki motor aynı görüntüyü verir.
unsigned int makeCheckerTexture(int cells, unsigned char r, unsigned char g,
                                unsigned char b) {
    constexpr int kTex = 32;
    std::vector<unsigned char> px(kTex * kTex * 4);
    for (int y = 0; y < kTex; ++y) {
        for (int x = 0; x < kTex; ++x) {
            const bool on = ((x / cells) + (y / cells)) % 2 == 0;
            unsigned char* p = &px[((kTex - 1 - y) * kTex + x) * 4];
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
            unsigned char* p = &px[((kTex - 1 - y) * kTex + x) * 4];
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
    Font* font = nullptr;                 // font yüklenemezse nullptr
    std::string fontPath;                 // yüklenen fontun yolu (arayüz bileşenleri yoldan yükler)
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

SpriteComponent& addSprite(Scene& scene, int i, int side,
                           TransformComponent** transformOut = nullptr) {
    Entity e = scene.createEntity("bench");
    e.getComponent<TransformComponent>().position = gridPos(i, side);
    if (transformOut) *transformOut = &e.getComponent<TransformComponent>();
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
    // Her karede çizimden önce çağrılır (hareketli senaryolar).
    std::function<void(Scene&)> update;
};

// hierarchy senaryosunun dönen ebeveynleri (bench tek iş parçacıklıdır).
std::vector<entt::entity> g_parents;
std::vector<Entity> g_dynamicSprites;
std::vector<Entity> g_dynamicLights;
TextureHandle g_dynamicTexture=0;
int g_dynamicFrame=0;

std::vector<Scenario> makeScenarios() {
    std::vector<Scenario> list;

    auto dynamicBuild=[](Scene& scene,const Textures& tex) {
        g_dynamicSprites.clear();g_dynamicFrame=0;g_dynamicTexture=tex.checkers[0];
        const int side=gridSide(kSpriteCount);
        for(int i=0;i<kSpriteCount;++i) {
            auto e=scene.createEntity("bench_dynamic");e.getComponent<TransformComponent>().position=gridPos(i,side);
            auto& sp=e.addComponent<SpriteComponent>();sp.size={40,40};sp.layer=1;
            sp.textureID=g_dynamicTexture;sp.color=kPalette[i%6];sp.color.a=.65f;
            g_dynamicSprites.push_back(e);
        }
        return gridBounds(kSpriteCount);
    };
    list.push_back({"ysort","moving transparent sprites crossing stable Y-sort order",
        [dynamicBuild](Scene& scene,const Textures& tex) {
            scene.settings().ySortLayers=1u<<1;return dynamicBuild(scene,tex);
        },false,false,[](Scene& scene) {
            ++g_dynamicFrame;const int side=gridSide(kSpriteCount);
            for(int i=0;i<kSpriteCount;++i) {
                auto& t=g_dynamicSprites[i].getComponent<TransformComponent>();
                t.position.y=gridPos(i,side).y+float((g_dynamicFrame+i%31)%120-60)*.5f;
            }
            if(g_trackedUpdates) RenderChanges::markMatching<SpriteComponent>(scene.getRegistry(),RenderDirty::Transform);
        }});
    list.push_back({"churn","replace 1% of sprite entities each frame; generation and topology changes",
        dynamicBuild,false,false,[](Scene& scene) {
            const int changed=std::max(1,kSpriteCount/100),side=gridSide(kSpriteCount);
            for(int j=0;j<changed;++j) {
                const int i=(g_dynamicFrame*changed+j)%kSpriteCount;
                scene.destroyEntity(g_dynamicSprites[i]);
                auto e=scene.createEntity("bench_dynamic");e.getComponent<TransformComponent>().position=gridPos(i,side);
                auto& sp=e.addComponent<SpriteComponent>();sp.size={40,40};sp.layer=1;
                sp.textureID=g_dynamicTexture;sp.color=kPalette[i%6];sp.color.a=.65f;
                g_dynamicSprites[i]=e;
            }
            ++g_dynamicFrame;
        }});

    list.push_back({ "pan", "kamera hareketi; kalıcı GPU verisi ve stable GPU culling",
        [](Scene& scene, const Textures& tex) {
            const int side = gridSide(kSpriteCount);
            for (int i = 0; i < kSpriteCount; ++i) addSprite(scene, i, side).textureID = tex.checkers[0];
            return gridBounds(kSpriteCount) * .85f;
        } });
    list.push_back({ "moving", "hareketli sprite'lar",
        [](Scene& scene, const Textures& tex) {
            const int side = gridSide(kSpriteCount);
            for (int i = 0; i < kSpriteCount; ++i) addSprite(scene, i, side).textureID = tex.checkers[0];
            return gridBounds(kSpriteCount);
        }, false, false, [](Scene& scene) {
            scene.getRegistry().view<TransformComponent, SpriteComponent>().each(
                [&](entt::entity entity,TransformComponent& t, const SpriteComponent&) {
                    t.rotation.z += 0.25f;
                });
            if(g_trackedUpdates) RenderChanges::markMatching<SpriteComponent>(scene.getRegistry(),RenderDirty::Transform);
        } });
    list.push_back({ "moving_multitex", "moving transparent sprites with 24 textures",
        [](Scene& scene, const Textures& tex) {
            const int side=gridSide(kSpriteCount);
            for(int i=0;i<kSpriteCount;++i) {
                auto& sprite=addSprite(scene,i,side);
                sprite.textureID=tex.checkers[i%24];sprite.color.a=.65f;
            }
            return gridBounds(kSpriteCount);
        },false,false,[](Scene& scene) {
            scene.getRegistry().view<TransformComponent,SpriteComponent>().each(
                [&](entt::entity entity,TransformComponent& transform,const SpriteComponent&) {
                    transform.rotation.z+=.25f;
                });
            if(g_trackedUpdates) RenderChanges::markMatching<SpriteComponent>(scene.getRegistry(),RenderDirty::Transform);
        } });
    list.push_back({ "sparse", "100k adayın çoğu kamera dışında",
        [](Scene& scene, const Textures& tex) {
            const int side = gridSide(kSpriteCount);
            for (int i = 0; i < kSpriteCount; ++i) addSprite(scene, i, side).textureID = tex.checkers[0];
            return glm::vec4{-640.f, -360.f, 640.f, 360.f};
        } });
    list.push_back({ "tileedit", "her kare değişen tilemap parçaları",
        [](Scene& scene, const Textures& tex) {
            auto e = scene.createEntity("map");
            auto& tm = e.addComponent<TilemapComponent>();
            tm.width = tm.height = 128; tm.cellSize = 16;
            tm.tilesetColumns = tm.tilesetRows = 4; tm.tilesetTexture = tex.tileset;
            tm.tiles.assign(128 * 128, 1);
            return glm::vec4{0, -2048, 2048, 0};
        }, false, false, [](Scene& scene) {
            scene.getRegistry().view<TilemapComponent>().each([](TilemapComponent& tm) {
                for (int i = 0; i < 128; ++i) tm.tiles[i * 128 + i] = tm.tiles[i * 128 + i] % 16 + 1;
            });
        } });
    if (!g_scenePath.empty()) {
        list.clear();
        list.push_back({ "scene", "gerçek proje sahnesi", [](Scene& scene, const Textures&) {
            if (!SceneSerializer::deserialize(scene, g_scenePath))
                throw std::runtime_error(SceneSerializer::lastError());
            return glm::vec4{-640, -360, 640, 360};
        } });
        return list;
    }

    list.push_back({ "empty", "boş sahne (motorun kare başına sabit maliyeti)",
        [](Scene&, const Textures&) { return glm::vec4{ -640.f, -360.f, 640.f, 360.f }; } });

    list.push_back({ "static", "10k dönüşsüz renkli sprite (editör stres testi)",
        [](Scene& scene, const Textures&) {
            const int side = gridSide(kSpriteCount);
            for (int i = 0; i < kSpriteCount; ++i)
                addSprite(scene, i, side).textureID = Renderer2D::getWhiteTextureID();
            return gridBounds(kSpriteCount);
        } });

    list.push_back({ "glow", "static + ekran efektleri (HDR, parlama, renk ayarı)",
        [](Scene& scene, const Textures&) {
            const int side = gridSide(kSpriteCount);
            for (int i = 0; i < kSpriteCount; ++i)
                addSprite(scene, i, side).textureID = Renderer2D::getWhiteTextureID();
            EnvironmentSettings& env = scene.settings().environment;
            env.background = { 0.10f, 0.11f, 0.14f, 1.f };
            env.glow = true;
            env.glowIntensity = 1.f;
            env.glowThreshold = 0.8f;
            env.adjust = true;
            env.contrast = 1.1f;
            env.saturation = 1.2f;
            return gridBounds(kSpriteCount);
        } });

    list.push_back({ "lights", "static + karanlık ortam, 8 gölgeli ışık, 40 engelleyici",
        [](Scene& scene, const Textures&) {
            const int side = gridSide(kSpriteCount);
            for (int i = 0; i < kSpriteCount; ++i)
                addSprite(scene, i, side).textureID = Renderer2D::getWhiteTextureID();
            const glm::vec4 b = gridBounds(kSpriteCount);
            const float half = b.z;
            for (int i = 0; i < 8; ++i) {   // halka üzerinde 8 ışık
                const float a = static_cast<float>(i) / 8.f * 6.2831853f;
                Entity l = scene.createEntity("bench_light");
                l.getComponent<TransformComponent>().position = {
                    std::cos(a) * half * 0.5f, std::sin(a) * half * 0.5f, 0.f };
                auto& lc = l.addComponent<Light2DComponent>();
                lc.color = { 0.6f + 0.05f * i, 0.8f, 1.f - 0.05f * i };
                lc.energy = 1.2f;
                lc.radius = half * 0.6f;
                lc.shadows = true;
            }
            for (int i = 0; i < 40; ++i) {   // ızgaraya serpilmiş engelleyici kutular
                Entity o = scene.createEntity("bench_occluder");
                o.getComponent<TransformComponent>().position = {
                    static_cast<float>((i * 389) % 4000 - 2000),
                    static_cast<float>((i * 613) % 4000 - 2000), 0.f };
                o.addComponent<LightOccluder2DComponent>().points =
                    { { -60.f, -60.f }, { 60.f, -60.f }, { 60.f, 60.f }, { -60.f, 60.f } };
            }
            scene.settings().environment.ambientLight = { 0.2f, 0.2f, 0.3f };
            return b;
        } });

    // Fixed 32-light heavy cases expose both the favorable sparse grid and
    // its all-overlapping worst case. Neither replaces the six-case main gate.
    for(bool overlap:{false,true}) list.push_back({overlap?"lightoverlap":"lightgrid",
        overlap?"32 overlapping lights, grid fallback, transparent overdraw":"32 moving local lights, tiled forward, transparent overdraw",
        [overlap](Scene& scene,const Textures&) {
            const int side=gridSide(kSpriteCount);const auto b=gridBounds(kSpriteCount);
            g_dynamicLights.clear();g_dynamicFrame=0;
            for(int i=0;i<4;++i) {
                auto e=scene.createEntity("lit_background");auto& sp=e.addComponent<SpriteComponent>();
                sp.size={b.z-b.x,b.w-b.y};sp.color={.45f,.5f,.6f,.35f};sp.layer=0;
            }
            for(int i=0;i<kSpriteCount;++i) addSprite(scene,i,side).textureID=Renderer2D::getWhiteTextureID();
            for(int i=0;i<32;++i) {
                auto e=scene.createEntity("local_light");
                e.getComponent<TransformComponent>().position={b.x+(i%8+.5f)*(b.z-b.x)/8.f,b.y+(i/8+.5f)*(b.w-b.y)/4.f,0};
                auto& l=e.addComponent<Light2DComponent>();l.radius=(b.z-b.x)*(overlap?2.f:.13f);
                l.energy=overlap?.025f:.8f;l.color={.6f+.01f*i,.7f,1.f-.015f*i};l.shadows=false;
                g_dynamicLights.push_back(e);
            }
            scene.settings().environment.ambientLight={.1f,.12f,.15f};return b;
        },false,false,[](Scene&) {
            ++g_dynamicFrame;
            const auto b=gridBounds(kSpriteCount);
            for(int i=0;i<32;++i) g_dynamicLights[i].getComponent<TransformComponent>().position.x=
                b.x+(i%8+.5f)*(b.z-b.x)/8.f+float((g_dynamicFrame+i*3)%120-60)*(b.z-b.x)/2400.f;
        }});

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
                TransformComponent* t = nullptr;
                auto& sp = addSprite(scene, i, side, &t);
                sp.textureID = tex.checkers[1];
                sp.flipX = (i % 2) == 0;
                t->rotation.z = static_cast<float>((i * 37) % 350 + 5);   // hiç 0 değil
                t->scale = { 1.1f, 0.9f, 1.f };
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

    list.push_back({ "hierarchy",
        "100 dönen ebeveyn × 100 çocuk sprite (her kare 10k dünya dönüşümü)",
        [](Scene& scene, const Textures& tex) {
            // Ebeveyn başına 100 çocuk; ebeveynler kare bir ızgarada (aralık 560).
            g_parents.clear();
            const int parentCount = std::max(1, kSpriteCount / 100);
            const int pside = gridSide(parentCount);
            for (int p = 0; p < parentCount; ++p) {
                Entity parent = scene.createEntity("bench_parent");
                parent.getComponent<TransformComponent>().position = {
                    ((p % pside) - (pside - 1) * 0.5f) * 560.f,
                    ((p / pside) - (pside - 1) * 0.5f) * 560.f, 0.f };
                g_parents.push_back(parent.getHandle());
                for (int c = 0; c < 100; ++c) {
                    Entity child = scene.createChild(parent.getHandle(), "bench_child");
                    child.getComponent<TransformComponent>().position = {
                        ((c % 10) - 4.5f) * kSpacing, ((c / 10) - 4.5f) * kSpacing, 0.f };
                    auto& sp = child.addComponent<SpriteComponent>();
                    sp.size = { 40.f, 40.f };
                    sp.color = kPalette[(p * 100 + c) % 6];
                    sp.layer = 1;
                    sp.textureID = tex.checkers[2];
                }
            }
            return gridBounds(parentCount * 100);
        }, false, false,
        [](Scene& scene) {
            auto& reg = scene.getRegistry();
            for (entt::entity p : g_parents)
                reg.get<TransformComponent>(p).rotation.z += glm::degrees(0.01f);
        } });

    // ── Fizik: kutu/daire yığını ────────────────────────────────────────
    // 100 sütun, 24 px aralık, tek sıralar 6 px kaydırılmış; zemin + iki duvar.
    auto buildPhysics = [](Scene& scene, bool circles) {
        const int n = kSpriteCount;
        const int cols = std::min(n, 100);
        const int rows = (n + cols - 1) / cols;
        const float groundY = -400.f;
        const float width = cols * 24.f;
        auto addStatic = [&](glm::vec2 center, glm::vec2 size) {
            Entity e = scene.createEntity("bench_static");
            e.getComponent<TransformComponent>().position = { center.x, center.y, 0.f };
            e.addComponent<RigidBodyComponent>().type = RigidBodyComponent::BodyType::Static;
            auto& bc = e.addComponent<BoxColliderComponent>();
            bc.size = size;
            bc.friction = 0.6f;
            auto& sp = e.addComponent<SpriteComponent>();
            sp.size = size;
            sp.color = { 0.35f, 0.37f, 0.42f, 1.f };
        };
        addStatic({ 0.f, groundY - 20.f }, { width + 200.f, 40.f });
        addStatic({ -(width * 0.5f + 60.f), groundY + 1000.f }, { 40.f, 2000.f });
        addStatic({ width * 0.5f + 60.f, groundY + 1000.f }, { 40.f, 2000.f });
        for (int i = 0; i < n; ++i) {
            const int col = i % cols, row = i / cols;
            Entity e = scene.createEntity("bench_body");
            e.getComponent<TransformComponent>().position = {
                (col - (cols - 1) * 0.5f) * 24.f + ((row % 2) ? 6.f : 0.f),
                groundY + 12.f + row * 24.f + 4.f, 0.f };
            // Uyku kapalı: gövdeler yerleşince uyuyup ölçümden düşmesin (Godot
            // tarafında can_sleep = false) — ham çözücü hızı karşılaştırılır.
            e.addComponent<RigidBodyComponent>().canSleep = false;
            if (circles) {
                auto& cc = e.addComponent<CircleColliderComponent>();
                cc.radius = 10.f;
                cc.friction = 0.6f;
            } else {
                auto& bc = e.addComponent<BoxColliderComponent>();
                bc.size = { 20.f, 20.f };
                bc.friction = 0.6f;
            }
            auto& sp = e.addComponent<SpriteComponent>();
            sp.size = { 20.f, 20.f };
            sp.color = kPalette[i % 6];
        }
        scene.enablePhysics({ 0.f, -980.f });
        return glm::vec4{ -(width * 0.5f + 100.f), groundY - 60.f,
                          width * 0.5f + 100.f, groundY + rows * 24.f + 100.f };
    };
    auto stepPhysics = [](Scene& scene) { scene.onUpdate(1.f / 60.f); };
    list.push_back({ "physics_boxes", "dinamik kutu yığını (kare başına bir 1/60 sn adım)",
        [buildPhysics](Scene& scene, const Textures&) { return buildPhysics(scene, false); },
        false, false, stepPhysics });
    list.push_back({ "physics_circles", "dinamik daire yığını (kare başına bir 1/60 sn adım)",
        [buildPhysics](Scene& scene, const Textures&) { return buildPhysics(scene, true); },
        false, false, stepPhysics });

    list.push_back({ "overdraw", "1:1 ölçekte 300 adet 512×512 yarı saydam sprite (dolgu sınırlı)",
        [](Scene& scene, const Textures& tex) {
            for (int i = 0; i < 300; ++i) {
                Entity e = scene.createEntity("bench_fill");
                e.getComponent<TransformComponent>().position = {
                    static_cast<float>((i * 97) % 1280 - 640),
                    static_cast<float>((i * 53) % 720 - 360), 0.f };
                auto& sp = e.addComponent<SpriteComponent>();
                sp.size = { 512.f, 512.f };
                sp.color = kPalette[i % 6];
                sp.color.a = 0.35f;
                sp.layer = 1;
                sp.textureID = tex.checkers[static_cast<size_t>(i) % tex.checkers.size()];
            }
            return glm::vec4{ -640.f, -360.f, 640.f, 360.f };
        } });

    list.push_back({ "litlayers", "10k sprite 4 katmanda + 8 gölgesiz ışık (katman geçişi batch'i bölmemeli)",
        [](Scene& scene, const Textures&) {
            const int side = gridSide(kSpriteCount);
            for (int i = 0; i < kSpriteCount; ++i) {
                auto& sp = addSprite(scene, i, side);
                sp.textureID = Renderer2D::getWhiteTextureID();
                sp.layer = i % 4;
            }
            const glm::vec4 b = gridBounds(kSpriteCount);
            for (int i = 0; i < 8; ++i) {
                const float a = static_cast<float>(i) / 8.f * 6.2831853f;
                Entity l = scene.createEntity("bench_light");
                l.getComponent<TransformComponent>().position = {
                    std::cos(a) * b.z * 0.5f, std::sin(a) * b.z * 0.5f, 0.f };
                auto& lc = l.addComponent<Light2DComponent>();
                lc.color = { 0.6f + 0.05f * i, 0.8f, 1.f - 0.05f * i };
                lc.radius = b.z * 0.6f;
            }
            scene.settings().environment.ambientLight = { 0.25f, 0.25f, 0.3f };
            return b;
        } });

    list.push_back({ "shapes", "1000 çokgen (altıgen) + 1000 kalın çizgi (mesh yolu)",
        [](Scene& scene, const Textures&) {
            constexpr int kCount = 2000;
            const int side = gridSide(kCount);
            for (int i = 0; i < kCount; ++i) {
                Entity e = scene.createEntity("bench_shape");
                e.getComponent<TransformComponent>().position = gridPos(i, side);
                if (i % 2 == 0) {
                    auto& p = e.addComponent<Polygon2DComponent>();
                    for (int k = 0; k < 6; ++k) {
                        const float a = static_cast<float>(k) / 6.f * 6.2831853f;
                        p.points.push_back({ std::cos(a) * 18.f, std::sin(a) * 18.f });
                    }
                    p.color = kPalette[i % 6];
                } else {
                    auto& l = e.addComponent<Line2DComponent>();
                    l.points = { { -16.f, -10.f }, { -5.f, 10.f }, { 5.f, -10.f }, { 16.f, 10.f } };
                    l.width = 5.f;
                    l.color = kPalette[i % 6];
                }
            }
            return gridBounds(kCount);
        } });

    list.push_back({ "ui", "arayüz: 24 panel × (başlık + 4 düğme + kaydırıcı + onay kutusu), her kare yerleşim",
        [](Scene& scene, const Textures& tex) {
            auto& reg = scene.getRegistry();
            for (int p = 0; p < 24; ++p) {
                Entity panel = scene.createEntity("bench_panel");
                auto& r = panel.addComponent<UIRectComponent>();
                r.setAnchored({ (static_cast<float>(p % 6) + 0.5f) / 6.f, (static_cast<float>(p / 6) + 0.5f) / 4.f },
                              { 200.f, 170.f });
                panel.addComponent<UIPanelComponent>();
                auto& box = panel.addComponent<UIContainerComponent>();
                box.type = UIContainerComponent::Type::VBox;
                box.spacing = 2.f;
                auto child = [&](const char* name) {
                    Entity c = scene.createEntity(name);
                    c.addComponent<UIRectComponent>();
                    Hierarchy::setParent(reg, c.getHandle(), panel.getHandle());
                    return c;
                };
                auto& title = child("bench_title").addComponent<UILabelComponent>();
                title.text = "Panel " + std::to_string(p);
                title.fontPath = tex.fontPath;
                title.fontSize = 14.f;
                for (int b = 0; b < 4; ++b) {
                    auto& btn = child("bench_button").addComponent<UIButtonComponent>();
                    btn.text = "Düğme " + std::to_string(b);
                    btn.fontPath = tex.fontPath;
                    btn.fontSize = 12.f;
                }
                auto& slider = child("bench_slider").addComponent<UISliderComponent>();
                slider.value = slider.minValue + (slider.maxValue - slider.minValue) * 0.3f;
                auto& cb = child("bench_check").addComponent<UICheckBoxComponent>();
                cb.text = "Seçenek";
                cb.fontPath = tex.fontPath;
                cb.fontSize = 12.f;
            }
            return glm::vec4{ -640.f, -360.f, 640.f, 360.f };
        }, false, true });

    list.push_back({ "overdraw1", "overdraw, tek doku (doku seçiminin GPU maliyetini ayırır)",
        [](Scene& scene, const Textures& tex) {
            for (int i = 0; i < 300; ++i) {
                Entity e = scene.createEntity("bench_fill");
                e.getComponent<TransformComponent>().position = {
                    static_cast<float>((i * 97) % 1280 - 640),
                    static_cast<float>((i * 53) % 720 - 360), 0.f };
                auto& sp = e.addComponent<SpriteComponent>();
                sp.size = { 512.f, 512.f };
                sp.color = kPalette[i % 6];
                sp.color.a = 0.35f;
                sp.layer = 1;
                sp.textureID = tex.checkers[0];
            }
            return glm::vec4{ -640.f, -360.f, 640.f, 360.f };
        } });

    return list;
}

// Dünya dikdörtgenini hedefe EN-BOY ORANINI KORUYARAK sığdırır (Godot'taki
// Camera2D zoom'u ile aynı): dar eksen tam sığar, diğeri ortalanıp genişler.
glm::mat4 fitContain(const glm::vec4& b, float targetW, float targetH) {
    const float bw = b.z - b.x, bh = b.w - b.y;
    const float scale = std::min(targetW / bw, targetH / bh);
    const float hw = targetW / scale * 0.5f, hh = targetH / scale * 0.5f;
    const float cx = (b.x + b.z) * 0.5f, cy = (b.y + b.w) * 0.5f;
    return glm::ortho(cx - hw, cx + hw, cy - hh, cy + hh, -1.f, 1.f);
}

// ── Ölçüm ───────────────────────────────────────────────────────────────────
struct Result {
    std::string name;
    unsigned quads = 0, drawCalls = 0, flushQuad = 0, flushTex = 0;
    double cpuP50Ms = 0, cpuMinMs = 0, beginP50Ms = 0, endP50Ms = 0;
    double frameP50Ms = 0, frameAvgMs = 0, updateP50Ms = 0, gpuP50Ms = -1;
    double p95 = 0, p99 = 0;
    int frames = 0;
    nlohmann::json json;
};

double percentile(std::vector<double> v, double p) {
    if (v.empty()) return -1;
    std::sort(v.begin(), v.end());
    const double at = p * (v.size() - 1);
    const size_t lo = static_cast<size_t>(at), hi = std::min(lo + 1, v.size() - 1);
    return v[lo] + (v[hi] - v[lo]) * (at - lo);
}
double median(std::vector<double> v) { return percentile(std::move(v), 0.5); }
double msSince(Clock::time_point t) {
    return std::chrono::duration<double, std::milli>(Clock::now() - t).count();
}
bool g_windowMode = false;
struct FrameRow {
    std::uint64_t id = 0;
    double frame = 0, cpu = 0, begin = 0, end = 0, update = 0, drawable = 0, gpu = -1, wallEnd = 0;
    GraphicsDevice::FrameCounters counters;
    std::uint64_t metalCompute=0,metalTransfers=0,textureUpload=0;
    RenderMetrics metrics;
};

FrameRow renderFrame(Window& window, Framebuffer& fbo, Scene& scene,
                     SceneRenderer::Options options, const Scenario& sc,
                     int simulationFrame, bool advance = true) {
    FrameRow row;
    auto* dev = window.getDevice();
    const auto frameStart = Clock::now();
    SDL_PumpEvents();
    Renderer2D::resetStats();
    auto t = Clock::now();
    if (advance && sc.update) sc.update(scene);
    row.update = msSince(t);
    options.shaderTime = static_cast<float>(simulationFrame) / 60.f;
    glm::mat4 movingView;
    if (std::string(sc.name) == "pan" && options.overrideViewProj) {
        const float radius = gridSide(kSpriteCount) * kSpacing * .08f;
        const float time = static_cast<float>(simulationFrame) / 60.f;
        movingView = *options.overrideViewProj * glm::translate(glm::mat4(1), glm::vec3(std::sin(time)*radius, std::cos(time)*radius, 0));
        options.overrideViewProj = &movingView;
    }
    const double waitBefore = dev->drawableWaitMs();
    t = Clock::now();
    if (!window.beginFrame(g_windowMode)) throw std::runtime_error("beginFrame failed; run invalid");
    row.begin = msSince(t);
    row.id = dev->frameNumber();
    if (!g_windowMode) fbo.bind();
    Renderer2D::clear(0.10f, 0.11f, 0.14f, 1.f);
    options.metrics=g_detailedMeasurements?&row.metrics:nullptr;
    if (!SceneRenderer::render(scene, kTargetW, kTargetH, options))
        throw std::runtime_error("SceneRenderer did not render");
    if (!g_windowMode) fbo.unbind();
    t = Clock::now();
    window.endFrame();
    row.end = msSince(t);
    row.cpu = Renderer2D::getStats().sceneCpuMs;
    row.drawable = dev->drawableWaitMs() - waitBefore;
    row.counters = dev->frameCounters();
#if MYENGINE_HAS_METAL
    const auto native=metalFrameDiagnostics(*dev);
    row.metalCompute=native.computeEncoders;row.metalTransfers=native.transferEncoders;row.textureUpload=native.textureUploadBytes;
#endif
    row.frame = msSince(frameStart);
    if (dev->hasDeviceError() || g_loggedError.load()) throw std::runtime_error("render error; run invalid");
    return row;
}

Result runScenario(Window& window, Framebuffer& fbo, const Scenario& sc,
                   const Textures& tex, int frames, const std::string& shotsDir) {
    Random::seed(0x5EED);
    Scene scene(sc.name);
    const glm::vec4 b = sc.build(scene, tex);
    if(g_trackedUpdates) for(auto entity:scene.getRegistry().view<TransformComponent,SpriteComponent>())
        scene.setRenderUpdateMode(entity,RenderUpdateMode::Tracked);
    const glm::mat4 vp = fitContain(b, static_cast<float>(kTargetW), static_cast<float>(kTargetH));
    SceneRenderer::Options options;
    options.overrideViewProj = g_scenePath.empty() ? &vp : nullptr;
    options.drawColliders = sc.drawColliders;
    auto* dev = window.getDevice();
    dev->enableFrameMeasurements(g_detailedMeasurements);
    BenchThermalTrace thermal;thermal.enabled=!g_thermalPath.empty();
    if(thermal.enabled) thermal.points.reserve(4096);
    const auto thermalOrigin=Clock::now();
    const auto writeThermal=[&](bool completed) {
        if(!thermal.enabled) return;
        nlohmann::json points=nlohmann::json::array();
        for(const auto& point:thermal.points) points.push_back({{"elapsed_ms",point.elapsedMs},{"submitted_frame",point.frame},
            {"state",point.state},{"phase",point.phase==0?"warmup":"measurement"}});
        std::ofstream file(g_thermalPath);if(!file) throw std::runtime_error("cannot open thermal history");
        file<<nlohmann::json{{"schema",1},{"source",
#if defined(__APPLE__)
            "NSProcessInfo.thermalState"
#else
            "unavailable"
#endif
            },{"scenario",sc.name},{"interval_target_ms",1000},{"completed",completed},{"samples",std::move(points)}}.dump(2)<<'\n';
        if(!file) throw std::runtime_error("cannot write thermal history");
    };
    bool critical=thermal.sample(0,dev->frameNumber(),0,true);
    int warmup = 0;
    const auto warmStart = Clock::now();
    while (!critical && (warmup < kWarmupFrames || msSince(warmStart) < g_warmupSeconds * 1000)) {
        // Warmup does not advance simulation: timed trajectories always start identically.
        renderFrame(window, fbo, scene, options, sc, 0, false);
        ++warmup;
        GraphicsDevice::GpuSample sample;
        while (dev->pollGpuSample(sample)) {}
        if(thermal.enabled) critical=thermal.sample(msSince(thermalOrigin),dev->frameNumber(),0);
    }
    if (!dev->waitIdle()) throw std::runtime_error("warmup drain failed");
    if(critical) {writeThermal(false);throw std::runtime_error("critical thermal state during warmup; history preserved");}
    GraphicsDevice::GpuSample sample;
    while (dev->pollGpuSample(sample)) {}

    std::vector<FrameRow> rows;
    rows.reserve(std::max(frames, 4096));
    std::unordered_map<std::uint64_t, double> gpuSamples;
    auto collect = [&] {
        while (dev->pollGpuSample(sample)) {
            if (!gpuSamples.emplace(sample.frame, sample.milliseconds).second)
                throw std::runtime_error("duplicate GPU sample");
        }
    };
    const auto thermalMeasurementStart=thermal.enabled?msSince(thermalOrigin):0;
    critical=thermal.sample(thermalMeasurementStart,dev->frameNumber(),1,true);
    if(critical) {writeThermal(false);throw std::runtime_error("critical thermal state before measurement; history preserved");}
    const auto firstMeasuredFrame=dev->frameNumber();
    const auto t0 = Clock::now();
    const auto shadowStart=Lighting2D::shadowStats();
    while (!critical && (static_cast<int>(rows.size()) < frames || msSince(t0) < g_minSeconds * 1000)) {
        rows.push_back(renderFrame(window, fbo, scene, options, sc, static_cast<int>(rows.size())));
        collect();
        if(thermal.enabled) critical=thermal.sample(msSince(thermalOrigin),dev->frameNumber(),1);
        if(!g_rawPath.empty()) rows.back().wallEnd=msSince(t0);
    }
    const auto loopElapsed=msSince(t0);
    const auto stats = Renderer2D::getStats();
    if (!dev->waitIdle()) throw std::runtime_error("measurement drain failed");
    const double elapsed = msSince(t0);  // includes completion, excludes screenshots and serialization
    collect();
    if(thermal.enabled) critical=thermal.sample(msSince(thermalOrigin),dev->frameNumber(),1,true)||critical;
    writeThermal(!critical);
    if(rows.empty()) throw std::runtime_error("no measured frames");
    dev->enableFrameMeasurements(false);
    std::vector<double> cpu, begin, end, frame, update, gpu, drawable;
    std::uint64_t bytes = 0, allocations = 0, writes = 0, hits = 0, culledDraws = 0, cullCandidates = 0;
    for (auto& row : rows) {
        const auto it = gpuSamples.find(row.id);
        if (it != gpuSamples.end()) row.gpu = it->second;
        if (row.gpu >= 0) gpu.push_back(row.gpu);
        cpu.push_back(row.cpu); begin.push_back(row.begin); end.push_back(row.end);
        frame.push_back(row.frame); update.push_back(row.update); drawable.push_back(row.drawable);
        bytes += row.counters.uploadBytes; allocations += row.counters.bufferAllocations;
        writes += row.counters.descriptorWrites; hits += row.counters.descriptorHits;
        culledDraws += row.counters.gpuCullDraws; cullCandidates += row.counters.gpuCullCandidates;
    }
    Result r;
    r.name = sc.name; r.frames = static_cast<int>(rows.size());
    r.quads = stats.quadCount; r.drawCalls = stats.drawCalls;
    r.flushQuad = stats.flushQuadFull; r.flushTex = stats.flushTextureFull;
    r.cpuP50Ms = median(cpu); r.cpuMinMs = *std::min_element(cpu.begin(), cpu.end());
    r.beginP50Ms = median(begin); r.endP50Ms = median(end);
    r.frameP50Ms = median(frame); r.frameAvgMs = elapsed / r.frames;
    r.updateP50Ms = median(update); r.gpuP50Ms = median(gpu);
    r.p95 = percentile(frame, 0.95); r.p99 = percentile(frame, 0.99);
    r.json = {{"schema", 2}, {"counter_scope", "geometry uploads; explicit buffer storage; Vulkan descriptor write operations"},
              {"scenario", r.name}, {"backend", RHI::backendKey(dev->backend())},
              {"device", dev->deviceName()}, {"presentation_mode", dev->presentationMode()}, {"present", g_windowMode}, {"width", kTargetW}, {"height", kTargetH},
              {"count", kSpriteCount}, {"scene", g_scenePath}, {"frames", r.frames}, {"warmup_frames", warmup},
              {"frame_avg_ms", r.frameAvgMs}, {"frame_p50_ms", r.frameP50Ms},
              {"frame_p95_ms", r.p95}, {"frame_p99_ms", r.p99}, {"cpu_p50_ms", r.cpuP50Ms},
              {"begin_p50_ms", r.beginP50Ms}, {"end_p50_ms", r.endP50Ms},
              {"drawable_p50_ms", median(drawable)}, {"update_p50_ms", r.updateP50Ms},
              {"gpu_p50_ms", r.gpuP50Ms >= 0 ? nlohmann::json(r.gpuP50Ms) : nlohmann::json(nullptr)},
              {"gpu_samples", gpu.size()}, {"quads", r.quads}, {"draws", r.drawCalls},
              {"upload_bytes", bytes}, {"buffer_allocations", allocations},
              {"descriptor_writes", writes}, {"descriptor_hits", hits},
              {"gpu_cull_draws", culledDraws}, {"gpu_cull_candidates", cullCandidates}};
    r.json["frames_in_flight"]=dev->framesInFlight();
    const auto shadowEnd=Lighting2D::shadowStats();
    r.json["shadow_cache"]=Lighting2D::shadowCacheEnabled();
    r.json["shadow_rows_built"]=shadowEnd.rowsBuilt-shadowStart.rowsBuilt;
    r.json["shadow_rows_reused"]=shadowEnd.rowsReused-shadowStart.rowsReused;
    r.json["shadow_uploads"]=shadowEnd.uploads-shadowStart.uploads;
    r.json["shadow_upload_skips"]=shadowEnd.uploadSkips-shadowStart.uploadSkips;
    r.json["gpu_timestamps"]=dev->gpuTimestampsEnabled();
    r.json["instrumentation"]=g_detailedMeasurements?"full":"throughput";
    r.json["completed"]=!critical;r.json["stop_reason"]=critical?"critical_thermal":"completed";
    r.json["thermal_logging"]=thermal.enabled;r.json["thermal_sample_count"]=thermal.points.size();
    r.json["thermal_measurement_start_ms"]=thermalMeasurementStart;
    r.json["timed_start_frame"]=firstMeasuredFrame;r.json["elapsed_ms"]=elapsed;
    r.json["frame_loop_ms"]=loopElapsed;r.json["drain_ms"]=elapsed-loopElapsed;
    const auto resources=dev->resourceStats();
    r.json["texture_bytes"]=resources.textureBytes;r.json["target_bytes"]=resources.targetBytes;
    r.json["buffer_reserved_bytes"]=dev->bufferStorageBytes()?nlohmann::json(dev->bufferStorageBytes()):nlohmann::json(nullptr);
    std::uint64_t deviceAllocations=0,poolHits=0;
    for(const auto& row:rows) {deviceAllocations+=row.counters.deviceMemoryAllocations;poolHits+=row.counters.bufferPoolHits;}
    r.json["device_memory_allocations"]=deviceAllocations;r.json["buffer_pool_hits"]=poolHits;
    std::uint64_t passes=0,submits=0,pipelines=0,staging=0,metalCompute=0,metalTransfers=0,textureUploads=0;
    for(const auto& row:rows) {
        passes+=row.counters.renderPasses;submits+=row.counters.queueSubmits;pipelines+=row.counters.pipelineCreations;
        staging=std::max(staging,row.counters.stagingBytes);
        metalCompute+=row.metalCompute;metalTransfers+=row.metalTransfers;textureUploads+=row.textureUpload;
    }
    r.json["render_passes_per_frame"]=double(passes)/r.frames;r.json["queue_submits_per_frame"]=double(submits)/r.frames;
    r.json["pipeline_creations"]=pipelines;r.json["max_staging_bytes"]=staging;
    if(dev->backend()==RenderBackend::Metal) {
        r.json["metal_compute_encoders_per_frame"]=double(metalCompute)/r.frames;
        r.json["metal_transfer_encoders_per_frame"]=double(metalTransfers)/r.frames;
        r.json["texture_upload_bytes"]=textureUploads;
    }
    std::uint64_t orderDraws=0;for(const auto& row:rows) orderDraws+=row.counters.gpuOrderDraws;
    r.json["gpu_order_draws"]=orderDraws;
    std::vector<double> slotTimes,submitTimes,presentTimes;
    for(const auto& row:rows) {
        slotTimes.push_back(row.counters.slotWaitMs);
        submitTimes.push_back(row.counters.submitMs);
        presentTimes.push_back(row.counters.presentMs);
    }
    r.json["slot_wait_p50_ms"]=median(slotTimes);r.json["slot_wait_p99_ms"]=percentile(slotTimes,.99);
    r.json["submit_p50_ms"]=median(submitTimes);r.json["submit_p99_ms"]=percentile(submitTimes,.99);
    r.json["present_p50_ms"]=median(presentTimes);
    r.json["indexed_sprites_supported"]=dev->supportsIndexedSprites();
    r.json["render_updates"]=g_trackedUpdates?"tracked":"compatibility";
    r.json["workload_static"]=!sc.update && std::string(sc.name)!="pan" && g_scenePath.empty();
    std::uint64_t transformBytes=0,appearanceBytes=0,scanned=0,changed=0,orders=0;
    std::vector<double> gatherStage,cacheStage,orderStage,cullStage,packStage,uploadStage,encodeStage;
    for(const auto& row:rows) {
        transformBytes+=row.counters.transformBytes;appearanceBytes+=row.counters.appearanceBytes;
        scanned+=row.metrics.scannedRecords;changed+=row.metrics.changedRecords;orders+=row.metrics.rebuiltOrders;
        gatherStage.push_back(row.metrics.gatherMs);cacheStage.push_back(row.metrics.cacheMs);orderStage.push_back(row.metrics.orderMs);
        cullStage.push_back(row.metrics.cullMs);packStage.push_back(row.metrics.packMs);uploadStage.push_back(row.metrics.uploadMs);encodeStage.push_back(row.metrics.encodeMs);
    }
    r.json["transform_bytes"]=transformBytes;r.json["appearance_bytes"]=appearanceBytes;
    r.json["scanned_records"]=scanned;r.json["changed_records"]=changed;r.json["rebuilt_orders"]=orders;
    r.json["gather_p50_ms"]=median(gatherStage);r.json["cache_p50_ms"]=median(cacheStage);r.json["order_p50_ms"]=median(orderStage);
    r.json["cull_p50_ms"]=median(cullStage);r.json["pack_p50_ms"]=median(packStage);r.json["upload_p50_ms"]=median(uploadStage);r.json["encode_p50_ms"]=median(encodeStage);
    r.json["phase_scope"]="cached ordinary root sprites; unsupported render paths are included in total CPU/GPU time";
    if (!g_rawPath.empty()) {
        std::ofstream out(g_rawPath, std::ios::app);
        if (!out) throw std::runtime_error("cannot write raw frames");
        out<<std::setprecision(17);
        for (const auto& row : rows)
            out << r.name << ',' << row.id << ',' << row.frame << ',' << row.cpu << ',' << row.begin << ','
                << row.end << ',' << row.update << ',' << row.drawable << ',' << row.gpu << ','
                << row.counters.uploadBytes << ',' << row.counters.bufferAllocations << ','
                << row.counters.transformBytes << ',' << row.counters.appearanceBytes << ',' << row.metrics.scannedRecords << ','
                << row.metrics.changedRecords << ',' << row.metrics.rebuiltOrders << ',' << row.metrics.gatherMs << ',' << row.metrics.cacheMs << ','
                << row.metrics.orderMs << ',' << row.metrics.cullMs << ',' << row.metrics.packMs << ',' << row.metrics.uploadMs << ',' << row.metrics.encodeMs << ',' << row.counters.slotWaitMs << ',' << row.counters.submitMs << ',' << row.counters.presentMs << ',' << row.wallEnd << ','
                << row.counters.renderPasses << ',' << row.counters.queueSubmits << ',' << row.counters.pipelineCreations << ','
                << row.metalCompute << ',' << row.metalTransfers << ',' << row.textureUpload << '\n';
        if (!out) throw std::runtime_error("raw frame write failed");
    }
    if (!critical && !shotsDir.empty()) {
        std::vector<unsigned char> pixels;
        int w = 0, h = 0;
        bool captured;
        if (g_windowMode) {
            dev->requestBackbufferCapture();
            renderFrame(window, fbo, scene, options, sc, r.frames - 1, false);
            captured = dev->fetchCapture(pixels, w, h);
        } else captured = dev->readRenderTarget(fbo.getHandle(), pixels, w, h);
        if (!captured || w != kTargetW || h != kTargetH ||
            !ScreenCapture::writePNG(shotsDir + "/" + sc.name + ".png", pixels, w, h))
            throw std::runtime_error("capture failed or wrong dimensions");
    }
    return r;
}

// ── PNG karşılaştırma ───────────────────────────────────────────────────────
int comparePngs(const char* pathA, const char* pathB, int tolerance,
                const char* diffPath = nullptr) {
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
    // Fark görüntüsü: aynı pikseller sönük gri, farklılar farkla orantılı kırmızı.
    std::vector<unsigned char> diff(diffPath ? pixelCount * 4 : 0);
    for (size_t i = 0; i < pixelCount; ++i) {
        int d = 0;
        for (int ch = 0; ch < 4; ++ch)
            d = std::max(d, std::abs(int(a[i * 4 + ch]) - int(b[i * 4 + ch])));
        if (d > 0) ++differing;
        maxDiff = std::max(maxDiff, d);
        if (diffPath) {
            const unsigned char gray = static_cast<unsigned char>(
                (a[i * 4] + a[i * 4 + 1] + a[i * 4 + 2]) / 12);
            diff[i * 4 + 0] = d ? static_cast<unsigned char>(std::min(255, 120 + d * 60)) : gray;
            diff[i * 4 + 1] = d ? 0 : gray;
            diff[i * 4 + 2] = d ? 0 : gray;
            diff[i * 4 + 3] = 255;
        }
    }
    if (diffPath) {
        // PNG satır 0 = üst; stb ile okunan veri zaten üstten başlar → ters çevir
        // ki ScreenCapture'ın (satır 0 = alt) düzenine uysun.
        std::vector<unsigned char> flipped(diff.size());
        const size_t row = static_cast<size_t>(wa) * 4;
        for (int y = 0; y < ha; ++y)
            std::memcpy(&flipped[static_cast<size_t>(ha - 1 - y) * row],
                        &diff[static_cast<size_t>(y) * row], row);
        ScreenCapture::writePNG(diffPath, flipped, wa, ha);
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

int integerArg(const char* raw, int minimum = 1) {
    size_t consumed = 0;
    const std::string value(raw);
    const int result = std::stoi(value, &consumed);
    if (consumed != value.size() || result < minimum) throw std::runtime_error("invalid integer argument: " + value);
    return result;
}
double secondsArg(const char* raw) {
    size_t consumed = 0;
    const std::string value(raw);
    const double result = std::stod(value, &consumed);
    if (consumed != value.size() || !std::isfinite(result) || result < 0) throw std::runtime_error("invalid duration: " + value);
    return result;
}

void usage() {
    std::fprintf(stderr,
        "Kullanim:\n"
        "  MyEngineRenderBench <opengl|metal|vulkan> [--frames N] [--only ad]"
        " [--shots dizin] [--window] [--count N]\n"
        "    [--warmup N] [--warmup-seconds S] [--seconds S] [--width W] [--height H]\n"
        "    [--raw kareler.csv] [--thermal-log thermal.json --only scenario] [--scene sahne.json] [--frame-depth 0..3]\n"
        "    [--instrumentation full|throughput] [--render-updates compatibility|tracked]\n"
        "  MyEngineRenderBench --list-backends\n"
        "  MyEngineRenderBench compare a.png b.png [tolerans=0] [fark.png]\n");
}

}  // namespace

int runBench(int argc, char** argv) {
    if (argc == 2 && std::strcmp(argv[1], "--list-backends") == 0) {
        for (auto backend : RHI::availableBackends()) std::puts(RHI::backendKey(backend));
        return 0;
    }

    Log::setSink([](Log::Level level, const std::string&) {
        if (level == Log::Level::Error) g_loggedError.store(true);
    });
    Runtime::useDefaultSystems();   // sahneler uygulamadaki sistem sırasıyla çalışır
    AssetManager::init();           // shader materyallerinin dokuları (uygulamadaki gibi)
    if (argc < 2) { usage(); return 2; }

    if (std::strcmp(argv[1], "compare") == 0) {
        if (argc < 4) { usage(); return 2; }
        const int tolerance = argc > 4 ? integerArg(argv[4], 0) : 0;
        if (tolerance > 255) throw std::runtime_error("PNG tolerance must be 0..255");
        return comparePngs(argv[2], argv[3], tolerance, argc > 5 ? argv[5] : nullptr);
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
        if (arg == "--frames" && i + 1 < argc)      frames = integerArg(argv[++i]);
        else if (arg == "--only" && i + 1 < argc)   only = argv[++i];
        else if (arg == "--shots" && i + 1 < argc)  shotsDir = argv[++i];
        else if (arg == "--warmup" && i + 1 < argc) kWarmupFrames = integerArg(argv[++i], 0);
        else if (arg == "--warmup-seconds" && i + 1 < argc) g_warmupSeconds = secondsArg(argv[++i]);
        else if (arg == "--seconds" && i + 1 < argc) g_minSeconds = secondsArg(argv[++i]);
        else if (arg == "--width" && i + 1 < argc) kTargetW = integerArg(argv[++i]);
        else if (arg == "--height" && i + 1 < argc) kTargetH = integerArg(argv[++i]);
        else if (arg == "--raw" && i + 1 < argc) g_rawPath = argv[++i];
        else if (arg == "--thermal-log" && i + 1 < argc) g_thermalPath = argv[++i];
        else if (arg == "--scene" && i + 1 < argc) g_scenePath = argv[++i];
        else if(arg=="--render-updates" && i+1<argc) {
            const std::string mode=argv[++i];
            if(mode!="compatibility" && mode!="tracked") throw std::runtime_error("invalid render update mode");
            g_trackedUpdates=mode=="tracked";
        }
        else if (arg == "--frame-depth" && i + 1 < argc) {
            const int depth=integerArg(argv[++i],0);
            if(depth>3) throw std::runtime_error("frame depth must be 0..3");
            g_renderOptions.frameDepth=static_cast<FrameDepth>(depth);
        }
        else if(arg=="--instrumentation" && i+1<argc) {
            const std::string mode=argv[++i];
            if(mode!="full" && mode!="throughput") throw std::runtime_error("invalid instrumentation mode");
            g_detailedMeasurements=mode=="full";
            g_renderOptions.gpuTimestamps=g_detailedMeasurements;
        }
        else if (arg == "--window")                 g_windowMode = true;
        else if (arg == "--count" && i + 1 < argc)  kSpriteCount = integerArg(argv[++i]);
        else { usage(); return 2; }
    }
    if(!g_thermalPath.empty() && only.empty()) throw std::runtime_error("--thermal-log requires a single --only scenario");
    if(!g_thermalPath.empty() && !g_rawPath.empty() &&
       std::filesystem::absolute(g_thermalPath).lexically_normal()==std::filesystem::absolute(g_rawPath).lexically_normal())
        throw std::runtime_error("raw frames and thermal history require different output files");
    if (!g_rawPath.empty()) {
        std::ofstream out(g_rawPath);
        if (!out) throw std::runtime_error("cannot create raw frame file");
        out << "scenario,frame_id,frame_ms,cpu_ms,begin_ms,end_ms,update_ms,drawable_ms,gpu_ms,upload_bytes,allocations,transform_bytes,appearance_bytes,scanned_records,changed_records,rebuilt_orders,gather_ms,cache_ms,order_ms,cull_ms,pack_ms,upload_ms,encode_ms,slot_wait_ms,submit_ms,present_ms,wall_end_ms,render_passes,queue_submits,pipeline_creations,metal_compute_encoders,metal_transfer_encoders,texture_upload_bytes\n";
    }
    if (!shotsDir.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(shotsDir, ec);
    }

    Window window;
    if (!window.init("Render bench", g_windowMode ? kTargetW : 640,
                     g_windowMode ? kTargetH : 360, /*vsync*/ false, /*fullscreen*/ false,
                     backend, /*allowFallback*/ false, g_renderOptions) ||
        window.getBackend() != backend) {
        std::fprintf(stderr, "%s baslatilamadi\n", argv[1]);
        return 4;
    }
    if (g_windowMode) {
        // Retina'da pencere noktası ≠ piksel: çizim yüzeyi tam 1280×720 piksel olsun.
        const float ratio = window.getPixelRatio();
        if (ratio > 1.01f) {
            SDL_SetWindowSize(window.getSDLWindow(),
                              static_cast<int>(kTargetW / ratio + 0.5f),
                              static_cast<int>(kTargetH / ratio + 0.5f));
            window.refreshSize();
        }
        SDL_RaiseWindow(window.getSDLWindow());
#if MYENGINE_BENCH_FRONT
        benchBringWindowToFront(window.getSDLWindow());
#endif
        if (window.getDrawableWidth() != kTargetW || window.getDrawableHeight() != kTargetH)
            throw std::runtime_error("drawable size mismatch");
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
    for (const char* path : { "Assets/fonts/Inter.ttf", "fonts/Inter.ttf" })
        if (g_scenePath.empty() && !tex.font && std::filesystem::is_regular_file(path) && font.loadFromFile(path, 32.f)) {
            tex.font = &font;
            tex.fontPath = path;
        }
    if (g_scenePath.empty() && !tex.font)
        std::fprintf(stderr, "font (fonts/Inter.ttf) yuklenemedi (proje kokunden calistirin); "
                             "'text' ve 'ui' senaryolari atlanacak\n");

#ifdef NDEBUG
    const char* buildType = "Release";
#else
    const char* buildType = "Debug (olcum anlamsiz!)";
#endif
    std::printf("backend: %s | cihaz: %s | hedef %dx%d %s | %d kare (+%d isinma) | "
                "sprite %d | %s\n\n",
                RHI::backendName(backend), window.getDevice()->deviceName(),
                kTargetW, kTargetH, g_windowMode ? "pencere" : "offscreen",
                frames, kWarmupFrames, kSpriteCount, buildType);
    std::printf("%-10s %6s %5s %11s %8s %8s %9s %8s %9s %8s %6s\n", "senaryo", "quad",
                "draw", "bolunme q/t", "CPU p50", "CPU min", "begin p50", "end p50",
                "kare p50", "kare ort", "FPS");

    bool any = false,criticalThermal=false;
    for (const Scenario& sc : makeScenarios()) {
        if (!only.empty() && only != sc.name) continue;
        if (sc.needsFont && !tex.font) throw std::runtime_error("required font missing");
        any = true;
        const Result r = runScenario(window, fbo, sc, tex, frames, shotsDir);
        std::printf("%-10s %6u %5u %6u/%-4u %8.3f %8.3f %9.3f %8.3f %9.3f %8.3f %6.0f\n",
                    r.name.c_str(), r.quads, r.drawCalls, r.flushQuad, r.flushTex,
                    r.cpuP50Ms, r.cpuMinMs, r.beginP50Ms, r.endP50Ms, r.frameP50Ms,
                    r.frameAvgMs, r.frameAvgMs > 0.0 ? 1000.0 / r.frameAvgMs : 0.0);
        std::printf("RESULT %s %.4f %.4f %.1f %.4f %.4f %.4f\n", r.name.c_str(),
                        r.frameAvgMs, r.frameP50Ms,
                        r.frameAvgMs > 0.0 ? 1000.0 / r.frameAvgMs : 0.0,
                        r.cpuP50Ms, r.updateP50Ms, r.gpuP50Ms);
        std::printf("JSON %s\n", r.json.dump().c_str());
        std::fflush(stdout);
        if(!r.json.value("completed",true)) {criticalThermal=true;break;}
    }
    if (!any) std::fprintf(stderr, "Senaryo bulunamadi: %s\n", only.c_str());

    for (unsigned int t : tex.checkers) Renderer2D::destroyTexture(t);
    Renderer2D::destroyTexture(tex.tileset);
    fbo.destroy();
    Renderer2D::shutdown();
    window.shutdown();
    return criticalThermal?3:any && !g_loggedError.load()?0:2;
}

int main(int argc, char** argv) {
    try { return runBench(argc, argv); }
    catch (const std::exception& e) { std::fprintf(stderr, "BENCH FAILED: %s\n", e.what()); return 10; }
}
