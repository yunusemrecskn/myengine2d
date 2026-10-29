#include "SceneRender/SceneRenderer.h"
#include "SceneRender/YSort.h"
#include "SceneRender/SpritePackets.h"
#include "Physics/PhysicsWorld.h"
#include "Assets/AssetManager.h"
#include "Systems/Navigation.h"
#include "Core/Localization.h"
#include "Core/Log.h"
#include "SceneRender/UIRenderer.h"
#include "Systems/GPUParticles.h"
#include "Renderer/Renderer2D.h"
#include "Renderer/RichText.h"
#include "Systems/UISystem.h"
#include "SceneRender/DebugDraw.h"
#include "Renderer/Font.h"
#include "Renderer/PostProcess.h"
#include "Renderer/Lighting2D.h"
#include "SceneRender/LightGather.h"
#include "Renderer/Geometry2D.h"
#include "SceneRender/Parallax.h"
#include "Renderer/QuadMath.h"
#include "Renderer/ShaderLibrary.h"
#include "RHI/GraphicsDevice.h"
#include "SceneRender/TilemapRenderer.h"
#include "SceneRender/SubViewports.h"
#include "Scene/Scene.h"
#include "Scene/Hierarchy.h"
#include "Systems/ParticleSystem.h"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <unordered_set>
#include <vector>

namespace {

// Çizim katmanı 0–15 (sprite, çokgen, çizgi, tilemap, yazı). Aralık dışı değer
// (koddan `layer = -1` gibi) sıkıştırılır ama sessizce değil: değer başına bir
// kez uyarı; yoksa arka plan öndekilerle karışır ve nedeni görünmez.
inline int drawLayer(int layer) {
    if (static_cast<unsigned>(layer) < 16u) return layer;
    constexpr int kLayers = 16;
    static std::unordered_set<int> warned;
    const int clamped = std::clamp(layer, 0, kLayers - 1);
    if (warned.insert(layer).second)
        LOG_WARN("Katman " << layer << " çizim aralığının (0-15) dışında; " << clamped
                 << " olarak çiziliyor");
    return clamped;
}

// FNV-1a: çokgen/çizgi önbelleğinin içerik anahtarı.
struct Hasher {
    std::uint64_t h = 1469598103934665603ull;
    void bytes(const void* data, size_t size) {
        const auto* p = static_cast<const unsigned char*>(data);
        for (size_t i = 0; i < size; ++i) { h ^= p[i]; h *= 1099511628211ull; }
    }
    template <typename T> void value(const T& v) { bytes(&v, sizeof(T)); }
};

glm::vec2 textureSizeOf(unsigned int texture) {
    int w = 1, h = 1;
    if (texture != 0) AssetManager::getTextureSize(texture, w, h);   // atlas görünümünde bölgenin boyu
    return { static_cast<float>(std::max(w, 1)), static_cast<float>(std::max(h, 1)) };
}

const ShapeMeshCache& polygonMesh(const Polygon2DComponent& p) {
    Hasher k;
    k.bytes(p.points.data(), p.points.size() * sizeof(glm::vec2));
    k.value(p.color); k.value(p.textureOffset); k.value(p.textureScale);
    k.value(p.textureRotation); k.value(p.textureID);
    if (k.h != p.meshCache.key) {
        Geometry2D::buildPolygon(p.points, p.style(), textureSizeOf(p.textureID), p.meshCache.vertices,
                                 p.meshCache.indices);
        p.meshCache.key = k.h;
    }
    return p.meshCache;
}

const ShapeMeshCache& lineMesh(const Line2DComponent& l) {
    Hasher k;
    k.bytes(l.points.data(), l.points.size() * sizeof(glm::vec2));
    k.value(l.width); k.value(l.color); k.value(l.gradient); k.value(l.endColor);
    k.value(l.joint); k.value(l.beginCap); k.value(l.endCap); k.value(l.closed);
    k.value(l.sharpLimit); k.value(l.textureMode); k.value(l.textureID);
    if (k.h != l.meshCache.key) {
        Geometry2D::buildLine(l.points, l.style(), textureSizeOf(l.textureID), l.meshCache.vertices,
                              l.meshCache.indices);
        l.meshCache.key = k.h;
    }
    return l.meshCache;
}

// 9 dilim: köşeler boyutunu korur, kenarlar tek yönde, orta iki yönde uzar.
// axisX/axisY sprite'ın tam genişlik/yükseklik eksenleri (dönüş ve ölçek dahil);
// kenar payları doku pikseli, sprite'ın ölçeğiyle büyür. Sığmazsa küçültülür.
void drawNineSlice(const glm::vec3& center, const glm::vec2& axisX, const glm::vec2& axisY,
                   const SpriteComponent& s, const glm::vec2& uvOff, const glm::vec2& uvSz) {
    const float W = glm::length(axisX), H = glm::length(axisY);
    if (W <= 0.f || H <= 0.f) return;
    const glm::vec2 ux = axisX / W, uy = axisY / H;
    const glm::vec2 tex = textureSizeOf(s.textureID);
    const float regionW = std::max(tex.x * std::abs(s.uvSize.x), 1.f);
    const float regionH = std::max(tex.y * std::abs(s.uvSize.y), 1.f);
    const float sx = std::abs(s.size.x) > 0.f ? W / std::abs(s.size.x) : 1.f;
    const float sy = std::abs(s.size.y) > 0.f ? H / std::abs(s.size.y) : 1.f;
    const glm::vec4 m = glm::max(s.sliceMargins, glm::vec4(0.f));
    float L = m.x * sx, R = m.y * sx, B = m.z * sy, T = m.w * sy;
    if (L + R > W) { const float k = W / (L + R); L *= k; R *= k; }
    if (B + T > H) { const float k = H / (B + T); B *= k; T *= k; }
    const float xs[4] = { -W * 0.5f, -W * 0.5f + L, W * 0.5f - R, W * 0.5f };
    const float ys[4] = { -H * 0.5f, -H * 0.5f + B, H * 0.5f - T, H * 0.5f };
    auto frac = [](float a, float b, float region) {
        const float lo = std::clamp(a / region, 0.f, 1.f);
        const float hi = std::clamp(1.f - b / region, lo, 1.f);
        return std::pair<float, float>(lo, hi);
    };
    const auto [u1, u2] = frac(m.x, m.y, regionW);
    const auto [v1, v2] = frac(m.z, m.w, regionH);
    const float fu[4] = { 0.f, u1, u2, 1.f };
    const float fv[4] = { 0.f, v1, v2, 1.f };
    for (int j = 0; j < 3; ++j) {
        for (int i = 0; i < 3; ++i) {
            const float cw = xs[i + 1] - xs[i], ch = ys[j + 1] - ys[j];
            if (cw <= 1e-4f || ch <= 1e-4f) continue;
            const glm::vec2 c = glm::vec2(center) + ux * ((xs[i] + xs[i + 1]) * 0.5f) +
                                uy * ((ys[j] + ys[j + 1]) * 0.5f);
            const glm::vec2 o{ uvOff.x + uvSz.x * fu[i], uvOff.y + uvSz.y * fv[j] };
            const glm::vec2 z{ uvSz.x * (fu[i + 1] - fu[i]), uvSz.y * (fv[j + 1] - fv[j]) };
            Renderer2D::drawSpriteAxes({ c.x, c.y, center.z }, ux * cw, uy * ch, s.textureID,
                                       s.color, o, z);
        }
    }
}

// Şeklin yerel noktalarından kaba bir çevreleyen yarıçap (culling).
float shapeRadius(const std::vector<glm::vec2>& points, float pad) {
    float r2 = 0.f;
    for (const glm::vec2& p : points) r2 = std::max(r2, glm::dot(p, p));
    return std::sqrt(r2) + pad;
}

}  // namespace

bool SceneRenderer::cameraViewProjection(Scene& scene, float width, float height, glm::mat4& out,
                                         float pixelSnap) {
    auto& reg = scene.getRegistry();
    const entt::entity camEnt = scene.getPrimaryCamera();
    if (camEnt == entt::null) return false;
    const auto& cam = reg.get<CameraComponent>(camEnt);
    // Ağaçtaki kamera (ör. oyuncunun çocuğu) dünya konumundan bakar; kendi
    // açısı ve ölçeği yereldir (Godot Camera2D gibi ebeveynin dönüşünü almaz).
    TransformComponent camTrans = reg.get<TransformComponent>(camEnt);
    if (Hierarchy::hasParent(reg, camEnt)) {
        const Hierarchy::World w = Hierarchy::world(reg, camEnt);
        camTrans.position = { w.position.x, w.position.y, w.z };
    }
    // Sarsıntı yalnız görüntüye eklenir; kameranın konumu değişmez. Sınırlar
    // en son: sarsıntı da seviyenin dışını göstermez.
    const glm::vec2 center = cam.clampToLimits(
        glm::vec2(camTrans.position.x, camTrans.position.y) + cam.shakeOffset, width, height);
    camTrans.position.x = center.x;
    camTrans.position.y = center.y;
    if (pixelSnap > 0.f) {
        const float unit = pixelSnap / (cam.zoom > 0.f ? cam.zoom : 1.f);
        camTrans.position.x = std::round(camTrans.position.x / unit) * unit;
        camTrans.position.y = std::round(camTrans.position.y / unit) * unit;
    }
    out = cam.getProjection(width, height) * glm::inverse(camTrans.getMatrix());
    return true;
}

bool SceneRenderer::render(Scene& scene, int width, int height, const Options& options) {
    const auto cpuStart = std::chrono::steady_clock::now();
    auto& reg = scene.getRegistry();
    // Görünürlük etiketleri bu karenin durumuyla (script'ler kare içinde değiştirmiş
    // olabilir; editörde sahne güncellenmez). Durum yoksa hemen döner.
    scene.refreshEntityStates();
    // Fizik interpolasyonu (C1.2): dinamik gövdeler son iki fizik pozu arasında
    // çizilir; çizim bitince dönüşümler gerçek pozlarına döner.
    struct InterpolationScope {
        PhysicsWorld* world;
        ~InterpolationScope() { if (world) world->endRenderInterpolation(); }
    } interpolation{ options.overrideViewProj ? nullptr : scene.getPhysicsWorld() };
    if (interpolation.world) interpolation.world->beginRenderInterpolation();
    // Alt görüntüler (C1.10d) kendi hedeflerine, sonra bunları gösteren
    // sprite/çokgen/arayüz resimlerine doku yazılır. Çağıranın hedefi geri bağlanır.
    if (options.subViewports) SubViewports::renderAll(scene, options);
    SubViewports::bindDisplays(reg);

    glm::mat4 viewProj;
    if (options.overrideViewProj) {
        viewProj = *options.overrideViewProj;
    } else if (!cameraViewProjection(scene, static_cast<float>(width), static_cast<float>(height),
                                     viewProj, options.pixelSnap)) {
        return false;
    }

    // Ortam efektleri: dünya HDR ara hedefe çizilir, sonra birleştirilir.
    // Pencere yüzeyi beklemesi CPU süresinden düşülür (geç alma: bekleme
    // ilk ekran çiziminin içinde olur, sahne işi değildir).
    const EnvironmentSettings& env = scene.settings().environment;
    // Ekranı okuyan materyal (hint_screen_texture) varsa sahne efekt olmasa da
    // ara hedefe çizilir: kopya yalnız okunabilir bir hedeften alınabilir.
    bool readsScreen = false;
    reg.view<ShaderMaterialComponent>().each([&](const ShaderMaterialComponent& m) {
        if (readsScreen) return;
        const ShaderLibrary::Resolved* r = ShaderLibrary::resolve(m);
        readsScreen = r && r->screenTexture >= 0;
    });
    const bool effects = options.postProcess && env.postEnabled();
    const bool post = !options.overlay && (effects || readsScreen) && PostProcess::begin(env.background);
    GraphicsDevice* dev = RHI::device();
    const double waitBefore = dev ? dev->drawableWaitMs() : 0.0;

    Renderer2D::beginScene(viewProj);
    Renderer2D::setShaderTime(options.shaderTime >= 0.f ? options.shaderTime
                                                        : ShaderLibrary::clockSeconds());

    // ── Kameranın gördüğü dünya dikdörtgeni (frustum culling için) ──────
    // beginScene ters VP'den zaten hesaplar. VP dejenereyse (ör. zoom = 0)
    // culling kapatılır: hiçbir şey yanlışlıkla elenmez.
    glm::vec4 camAABB;
    if (!Renderer2D::getViewBounds(camAABB))
        camAABB = { -FLT_MAX, -FLT_MAX, FLT_MAX, FLT_MAX };

    // ── 2D aydınlatma: görünür ışıklar + gölge haritası (yoksa kapalı) ──
    static Lighting2D::Frame s_lighting;
    unsigned int shadowTexture = 0;
    const bool lit = LightGather::build(reg, camAABB, env.ambientLight, s_lighting);
    if (lit) {
        shadowTexture = Lighting2D::uploadShadows(s_lighting);
        Renderer2D::setLighting(&s_lighting.uniforms, shadowTexture);
    }

    // Kovalar bileşen İŞARETÇİSİ tutar: çizim döngüsü her sprite için iki
    // bileşeni sparse-set'ten yeniden aramaz. Çizim sırasında hiçbir storage
    // yapısal olarak değişmediği için (tilemap, parçacık ve DebugDraw yalnız
    // okur) işaretçiler kare boyunca geçerlidir.
    //
    // ── Çizim sırası (Godot ile aynı kural) ──────────────────────────────
    // Aynı katmanda kökler hiyerarşi sırasıyla (Hierarchy::roots: entity
    // numarası artan = oluşturulma sırası) çizilir: SONRA gelen ÜSTTE kalır.
    // Her kökün hemen ardından alt ağacı gelir (önce ebeveyn, sonra çocuklar,
    // çocuk sırasıyla). Sıra anahtarı = kök numarası << 32 | ağaç içi sıra.
    // Katmanda çizilecek öğe: sprite, çokgen ya da çizgi (aynı çizim sırasında).
    enum class ItemKind : std::uint8_t { Sprite, Polygon, Line };
    struct SpriteRef {
        const TransformComponent* t;
        const SpriteComponent*    s;
        int                       world = -1;   // ağaçtaki çocuk: s_worlds indeksi
        std::uint64_t             order = 0;
        ItemKind                  kind = ItemKind::Sprite;
        const void*               shape = nullptr;   // Polygon2D / Line2D
        const ShaderMaterialComponent* material = nullptr;
    };
    struct TilemapRef {
        const TransformComponent* t;
        const TilemapComponent*   tm;
        const ShaderMaterialComponent* material;
    };
    struct TreeItem {
        entt::entity     e;
        Hierarchy::World parentWorld;
        int              depth;
    };
    static constexpr int MAX_LAYERS = 16;
    static constexpr int MAX_TREE_DEPTH = 256;
    static std::vector<SpriteRef>  layerBuckets[MAX_LAYERS];
    static std::size_t             rootCounts[MAX_LAYERS];
    static std::vector<TilemapRef> tilemapBuckets[MAX_LAYERS];
    // Ebeveyni olan nesnelerin dünya dönüşümleri (kare boyunca). Kök
    // nesneler buraya hiç girmez; yolları ağaçtan önceki haliyle aynıdır.
    static std::vector<Hierarchy::World> s_worlds;
    static std::vector<TransformComponent> s_worldTilemaps;
    static std::vector<entt::entity> s_treeRoots;
    static std::vector<TreeItem>     s_stack;
    for (auto& b : layerBuckets) b.clear();
    for (auto& b : tilemapBuckets) b.clear();
    s_worlds.clear();
    s_worldTilemaps.clear();
    const auto& relations = reg.storage<RelationshipComponent>();
    auto isChild = [&](entt::entity e) {
        return relations.contains(e) && Hierarchy::hasParent(reg, e);
    };
    // Gizli (ya da kapalı) nesne ve alt ağacı çizilmez (C1.1).
    const auto& hiddenPool = reg.storage<HiddenTag>();
    const bool anyHidden = !hiddenPool.empty();
    auto hidden = [&](entt::entity e) { return anyHidden && hiddenPool.contains(e); };
    // Tuval katmanları (C1.10b) ve altındakiler dünya geçişine girmez; sonra kendi geçişlerinde.
    const auto& canvasPool = reg.storage<CanvasLayerComponent>();
    const bool anyCanvas = !canvasPool.empty();
    auto isCanvas = [&](entt::entity e) { return anyCanvas && canvasPool.contains(e); };
    auto underCanvas = [&](entt::entity e) {
        if (!anyCanvas) return false;
        for (entt::entity a = e; a != entt::null; a = Hierarchy::parent(reg, a))
            if (canvasPool.contains(a)) return true;
        return false;
    };
    auto rootKey = [](entt::entity e) {
        return static_cast<std::uint64_t>(static_cast<std::uint32_t>(e)) << 32;
    };
    auto culled = [&](const glm::vec2& center, float rad) {
        if (center.x + rad < camAABB.x || center.x - rad > camAABB.z ||
            center.y + rad < camAABB.y || center.y - rad > camAABB.w) {
            if (options.culledOut) (*options.culledOut)++;
            return true;
        }
        return false;
    };

    // ── Parallax: kökler (ve alt ağaçları) kameraya göre kaydırılır, tekrar
    //    aralığı varsa görüşü kaplayacak kadar kopyalanır. Parallax'lı kök
    //    öğeler dünya-dönüşümü yolundan çizilir (kopya başına bir dünya).
    const auto& parallaxPool = reg.storage<ParallaxComponent>();
    const bool parallaxOn = options.applyParallax && !parallaxPool.empty();
    const bool viewFinite = std::isfinite(camAABB.x) && std::abs(camAABB.x) < 1e30f &&
                            std::abs(camAABB.z) < 1e30f;
    const glm::vec2 camCenter = viewFinite ? glm::vec2((camAABB.x + camAABB.z) * 0.5f,
                                                       (camAABB.y + camAABB.w) * 0.5f)
                                           : glm::vec2(0.f);
    static std::vector<glm::vec2> s_offsets;
    auto parallaxOf = [&](entt::entity e) -> const ParallaxComponent* {
        return parallaxOn && parallaxPool.contains(e) ? &parallaxPool.get(e) : nullptr;
    };
    // Materyal (kullanıcı shader'ı): sahnede hiç yoksa arama yapılmaz.
    const auto& materialPool = reg.storage<ShaderMaterialComponent>();
    const bool anyMaterial = !materialPool.empty();
    const auto& spritePool = reg.storage<SpriteComponent>();
    const char* cullingMode = std::getenv("MYENGINE_GPU_CULLING");
    const bool forceCompute = cullingMode && cullingMode[0] == '1';
    const bool forceCoarse = cullingMode && cullingMode[0] == '2';
    bool deferredVisibility = dev && !anyMaterial && spritePool.size() >= 4096;
    if ((cullingMode && cullingMode[0] == '0') || (forceCompute && (!dev || !dev->supportsGpuCulling())))
        deferredVisibility = false;
    // Retain dense root packets and let raster clipping handle their cheap
    // quads. Controlled measurements favour this over three compute passes on
    // Apple GPUs. Sparse views keep CPU culling; compute remains forceable for
    // validation and workloads where compaction is worth its dispatch cost.
    if (deferredVisibility && !forceCompute && !forceCoarse) {
        size_t visible = 0, tested = 0;
        const size_t stride = std::max<size_t>(1, spritePool.size() / 64);
        for (size_t i = 0; i < spritePool.size(); i += stride) {
            const auto entity = spritePool.data()[i];
            const auto* t = reg.try_get<TransformComponent>(entity);
            if (!t || Hierarchy::hasParent(reg, entity)) continue;
            const auto& sp = spritePool.get(entity);
            const float radius = std::max(std::abs(sp.size.x*t->scale.x), std::abs(sp.size.y*t->scale.y)) * .70715f;
            ++tested;
            visible += !(t->position.x + radius < camAABB.x || t->position.y + radius < camAABB.y ||
                         t->position.x - radius > camAABB.z || t->position.y - radius > camAABB.w);
        }
        deferredVisibility = tested > 0 && visible * 4 >= tested * 3;
    }
    const char* referencePath = std::getenv("MYENGINE_RENDER_REFERENCE");
    const bool retainPackets = !referencePath || referencePath[0] != '1';
    SpritePackets* spritePackets = nullptr;
    if (retainPackets) {
        spritePackets = scene.findService<SpritePackets>();
        if (!spritePackets) spritePackets = &scene.setService(std::make_unique<SpritePackets>());
    }
    const bool cachedRoots=spritePackets && !forceCompute &&
        spritePackets->prepareRoots(scene,camAABB,deferredVisibility,options.metrics,options.culledOut);
    auto materialOf = [&](entt::entity e) -> const ShaderMaterialComponent* {
        return anyMaterial && materialPool.contains(e) ? &materialPool.get(e) : nullptr;
    };
    auto pushWorld = [&](const Hierarchy::World& w) {
        s_worlds.push_back(w);
        return static_cast<int>(s_worlds.size()) - 1;
    };

    // 1) Ebeveyni olmayan sprite'lar — en yaygın durum, ağaç maliyeti yok.
    if(!cachedRoots) reg.view<TransformComponent, SpriteComponent>().each(
        [&](entt::entity e, const TransformComponent& t, const SpriteComponent& s) {
            if (isChild(e) || hidden(e) || isCanvas(e)) return;   // çocuklar 2. adımda, ağaç sırasıyla
            if (const ParallaxComponent* px = parallaxOf(e)) {
                const glm::vec2 ext{ std::abs(s.size.x * t.scale.x) * 0.5f,
                                     std::abs(s.size.y * t.scale.y) * 0.5f };
                Parallax::offsets(*px, { t.position.x, t.position.y }, camCenter, camAABB, ext,
                                  s_offsets);
                const int layer = drawLayer(s.layer);
                for (const glm::vec2& off : s_offsets) {
                    Hierarchy::World w = Hierarchy::local(t);
                    w.position += off;
                    if (culled(w.position, std::max(ext.x, ext.y) * 1.4143f)) continue;
                    layerBuckets[layer].push_back({ &t, &s, pushWorld(w), rootKey(e),
                                                    ItemKind::Sprite, nullptr, materialOf(e) });
                }
                return;
            }
            // ── Frustum culling: kamera dışındaki sprite batch'e hiç girmez ──
            // Konservatif yarıçap: en büyük yarı-kenar × √2 (her rotasyonu kapsar).
            if (!deferredVisibility || !retainPackets || s.nineSlice || s.normalMapID ||
                t.rotation.x != 0 || t.rotation.y != 0) {
                const float hx = std::abs(s.size.x * t.scale.x) * 0.5f;
                const float hy = std::abs(s.size.y * t.scale.y) * 0.5f;
                if (culled({t.position.x,t.position.y}, std::max(hx,hy)*1.4143f)) return;
            }
            const int layer = drawLayer(s.layer);
            layerBuckets[layer].push_back({ &t, &s, -1, rootKey(e), ItemKind::Sprite, nullptr,
                                            materialOf(e) });
        });
    // Çokgen ve çizgiler (kök): sprite'larla aynı kovalara, aynı sıra anahtarıyla.
    auto pushShape = [&](entt::entity e, const TransformComponent& t, ItemKind kind,
                         const void* shape, const std::vector<glm::vec2>& points, float pad,
                         int layerValue) {
        const float scale = std::max(std::abs(t.scale.x), std::abs(t.scale.y));
        const float radius = shapeRadius(points, pad) * scale;
        const int layer = drawLayer(layerValue);
        if (const ParallaxComponent* px = parallaxOf(e)) {
            Parallax::offsets(*px, { t.position.x, t.position.y }, camCenter, camAABB,
                              glm::vec2(radius), s_offsets);
            for (const glm::vec2& off : s_offsets) {
                Hierarchy::World w = Hierarchy::local(t);
                w.position += off;
                if (culled(w.position, radius)) continue;
                layerBuckets[layer].push_back({ &t, nullptr, pushWorld(w), rootKey(e), kind, shape,
                                                materialOf(e) });
            }
            return;
        }
        if (culled({ t.position.x, t.position.y }, radius)) return;
        layerBuckets[layer].push_back({ &t, nullptr, -1, rootKey(e), kind, shape,
                                        materialOf(e) });
    };
    reg.view<TransformComponent, Polygon2DComponent>().each(
        [&](entt::entity e, const TransformComponent& t, const Polygon2DComponent& p) {
            if (isChild(e) || hidden(e) || isCanvas(e)) return;
            pushShape(e, t, ItemKind::Polygon, &p, p.points, 0.f, p.layer);
        });
    reg.view<TransformComponent, Line2DComponent>().each(
        [&](entt::entity e, const TransformComponent& t, const Line2DComponent& l) {
            if (isChild(e) || hidden(e) || isCanvas(e)) return;
            pushShape(e, t, ItemKind::Line, &l, l.points, l.width, l.layer);
        });

    // EnTT havuzları sondan başa dolaşır: kovalar çoğunlukla azalan sıradadır.
    // Ters çevirmek O(n); silinen/yeniden kullanılan numaralar sırayı
    // bozduysa (nadir) sıralanır.
    for (int L = 0; L < MAX_LAYERS; ++L) {
        auto& b = layerBuckets[L];
        std::reverse(b.begin(), b.end());
        auto byOrder = [](const SpriteRef& a, const SpriteRef& c) { return a.order < c.order; };
        if (!std::is_sorted(b.begin(), b.end(), byOrder))
            std::stable_sort(b.begin(), b.end(), byOrder);
        rootCounts[L] = b.size();
    }

    // 2) Ağaçlar: çocuğu olan kökler sıralı gezilir; alt ağaç yukarıdan aşağı
    //    tek geçişte işlenir — her düğümün dünya dönüşümü ebeveyninkinden bir
    //    kez türetilir (ebeveyn zinciri her çocuk için yeniden yürünmez).
    s_treeRoots.clear();
    reg.view<RelationshipComponent>().each([&](entt::entity e, const RelationshipComponent& rel) {
        if (!rel.children.empty() && !Hierarchy::hasParent(reg, e) && !hidden(e) && !isCanvas(e))
            s_treeRoots.push_back(e);
    });
    std::sort(s_treeRoots.begin(), s_treeRoots.end(), [](entt::entity a, entt::entity b) {
        return static_cast<std::uint32_t>(a) < static_cast<std::uint32_t>(b);
    });
    static std::vector<glm::vec2> s_rootOffsets;
    for (const entt::entity root : s_treeRoots) {
        const auto* rt = reg.try_get<TransformComponent>(root);
        const Hierarchy::World baseWorld = rt ? Hierarchy::local(*rt) : Hierarchy::World{};
        const std::uint64_t key = rootKey(root);
        // Parallax'lı ağaç: alt ağaç her kopya için kaydırılmış kökten gezilir.
        s_rootOffsets.assign(1, glm::vec2(0.f));
        if (const ParallaxComponent* px = parallaxOf(root)) {
            const glm::vec2 ext = px->repeatSize * 0.5f;
            Parallax::offsets(*px, baseWorld.position, camCenter, camAABB, ext, s_rootOffsets);
        }
        for (const glm::vec2& rootOffset : s_rootOffsets) {
        Hierarchy::World rootWorld = baseWorld;
        rootWorld.position += rootOffset;
        std::uint32_t preorder = 0;
        s_stack.clear();
        const auto& kids = Hierarchy::children(reg, root);
        for (auto it = kids.rbegin(); it != kids.rend(); ++it)
            if (reg.valid(*it)) s_stack.push_back({ *it, rootWorld, 1 });
        while (!s_stack.empty()) {
            const TreeItem item = s_stack.back();
            s_stack.pop_back();
            if (hidden(item.e) || isCanvas(item.e)) continue;   // gizlilik miras; iç içe tuval kendi geçişinde
            const auto* nt = reg.try_get<TransformComponent>(item.e);
            const Hierarchy::World w = nt ? item.parentWorld * Hierarchy::local(*nt)
                                          : item.parentWorld;
            ++preorder;
            if (nt) {
                int worldIndex = -1;
                auto worldSlot = [&]() {
                    if (worldIndex < 0) {
                        s_worlds.push_back(w);
                        worldIndex = static_cast<int>(s_worlds.size()) - 1;
                    }
                    return worldIndex;
                };
                const float axisScale = std::max(glm::length(w.axisX), glm::length(w.axisY));
                if (const auto* sp = reg.try_get<SpriteComponent>(item.e)) {
                    const float rad = 0.5f * (glm::length(w.axisX) * std::abs(sp->size.x) +
                                              glm::length(w.axisY) * std::abs(sp->size.y));
                    if (!culled(w.position, rad)) {
                        const int layer = drawLayer(sp->layer);
                        layerBuckets[layer].push_back({ nt, sp, worldSlot(), key | preorder,
                                                        ItemKind::Sprite, nullptr,
                                                        materialOf(item.e) });
                    }
                }
                if (const auto* pg = reg.try_get<Polygon2DComponent>(item.e)) {
                    if (!culled(w.position, shapeRadius(pg->points, 0.f) * axisScale)) {
                        const int layer = drawLayer(pg->layer);
                        layerBuckets[layer].push_back({ nt, nullptr, worldSlot(), key | preorder,
                                                        ItemKind::Polygon, pg,
                                                        materialOf(item.e) });
                    }
                }
                if (const auto* ln = reg.try_get<Line2DComponent>(item.e)) {
                    if (!culled(w.position, shapeRadius(ln->points, ln->width) * axisScale)) {
                        const int layer = drawLayer(ln->layer);
                        layerBuckets[layer].push_back({ nt, nullptr, worldSlot(), key | preorder,
                                                        ItemKind::Line, ln,
                                                        materialOf(item.e) });
                    }
                }
            }
            if (item.depth >= MAX_TREE_DEPTH) continue;   // bozuk veride döngüye karşı
            const auto& sub = Hierarchy::children(reg, item.e);
            for (auto it = sub.rbegin(); it != sub.rend(); ++it)
                if (reg.valid(*it)) s_stack.push_back({ *it, w, item.depth + 1 });
        }
        }   // parallax kopyaları
    }
    // Kök sprite'lar ve ağaç sprite'ları ayrı ayrı sıralı: birleştir (O(n)).
    for (int L = 0; L < MAX_LAYERS; ++L) {
        auto& b = layerBuckets[L];
        if (rootCounts[L] == 0 || rootCounts[L] == b.size()) continue;
        std::inplace_merge(b.begin(), b.begin() + static_cast<std::ptrdiff_t>(rootCounts[L]),
                           b.end(), [](const SpriteRef& a, const SpriteRef& c) {
                               return a.order < c.order;
                           });
    }

    // Tilemap'ler sprite'lardan farklı olarak kırpılmaz: 0..15 dışındaki
    // katmanlar çizilmez (eski davranış).
    // Çocuk tilemap'lerin dünya konumu ayrı tutulur (dönüşü yok sayılır).
    // Vektör önce doldurulur, sonra işaretçiler alınır: büyürken yer değiştirmesin.
    // Parallax'lı kök tilemap'ler kaydırılmış kopyalar olarak yerleşir.
    struct PlacedMap {
        int world;
        const TransformComponent* t;
        const TilemapComponent* tm;
        const ShaderMaterialComponent* material;
    };
    static std::vector<PlacedMap> s_placedMaps;
    s_placedMaps.clear();
    reg.view<TransformComponent, TilemapComponent>().each(
        [&](entt::entity e, const TransformComponent& t, const TilemapComponent& tm) {
            if (hidden(e)) return;
            if (isChild(e)) {
                const Hierarchy::World w = Hierarchy::world(reg, e);
                TransformComponent wt = t;
                wt.position = { w.position.x, w.position.y, w.z };
                s_worldTilemaps.push_back(wt);
                s_placedMaps.push_back({ static_cast<int>(s_worldTilemaps.size()) - 1, nullptr, &tm,
                                         materialOf(e) });
                return;
            }
            if (const ParallaxComponent* px = parallaxOf(e)) {
                const glm::vec2 size{ tm.width * tm.cellSize, tm.height * tm.cellSize };
                // Konum sol üst köşe; kopya hesabı merkeze göre yapılır.
                const glm::vec2 centerPos{ t.position.x + size.x * 0.5f, t.position.y - size.y * 0.5f };
                Parallax::offsets(*px, centerPos, camCenter, camAABB, size * 0.5f, s_offsets);
                for (const glm::vec2& off : s_offsets) {
                    TransformComponent wt = t;
                    wt.position.x += off.x;
                    wt.position.y += off.y;
                    s_worldTilemaps.push_back(wt);
                    s_placedMaps.push_back({ static_cast<int>(s_worldTilemaps.size()) - 1, nullptr,
                                             &tm, materialOf(e) });
                }
                return;
            }
            s_placedMaps.push_back({ -1, &t, &tm, materialOf(e) });
        });
    for (const PlacedMap& pm : s_placedMaps) {
        const TransformComponent* placed =
            pm.world >= 0 ? &s_worldTilemaps[static_cast<std::size_t>(pm.world)] : pm.t;
        // Aralık dışı katman sprite'lardaki gibi sıkıştırılır (eskiden hiç çizilmezdi).
        const int layer = drawLayer(pm.tm->layer);
        tilemapBuckets[layer].push_back({ placed, pm.tm, pm.material });
    }

    // Materyal: kullanıcı shader'ı ve (render_mode verdiyse) karışım modu.
    // Shader ya da parametreler değişince Renderer2D batch'i böler; aynı
    // materyalli ardışık çizimler birleşir.
    // Ekranı okuyan materyal: ilk kullanımda o ana kadar çizilenin kopyası
    // alınır (PostProcess::captureScreen), shader o dokuyu okur.
    auto applyMaterial = [](const ShaderMaterialComponent* m, BlendMode blend) {
        const ShaderLibrary::Resolved* r = m ? ShaderLibrary::resolve(*m) : nullptr;
        if (r && r->screenTexture >= 0) {
            Renderer2D::ShaderState state = r->state;
            if (const unsigned int screen = PostProcess::captureScreen())
                state.textures[r->screenTexture] = screen;
            Renderer2D::setShader(&state);
        } else {
            Renderer2D::setShader(r ? &r->state : nullptr);
        }
        Renderer2D::setBlendMode(r && r->hasBlend ? r->blend : blend);
    };

    // Metin: "position" ortalanmışsa metnin merkezi, değilse sol üst köşesi.
    // Yazı bir çeviri anahtarıysa etkin dildeki karşılığı (Core/Localization).
    auto drawTextAt = [](const TextComponent& txt, glm::vec2 pos, float scaleMul = 1.f) {
        const float scale = txt.scale * scaleMul;
        const std::string& shown = Localization::translate(txt.text);
        Renderer2D::setUnshaded(txt.unshaded);
        if (txt.rich || txt.wrapWidth > 0.f) {
            // Zengin metin ve satır kaydırma (C1.7): ortalanmışsa bloğun merkezi.
            const RichText::Block block = RichText::layout(*txt.font, RichText::parse(shown, txt.color, txt.rich),
                                                           scale, txt.wrapWidth * scaleMul, &UI::richImageAspect);
            if (txt.centered) {
                pos.x -= block.width * 0.5f;
                pos.y += block.height * 0.5f;
            }
            RichText::draw(*txt.font, block, pos, scale, txt.centered ? 0.5f : 0.f, &UI::richImageTexture);
        } else {
            if (txt.centered) {
                pos.x -= txt.font->measureWidth(shown) * scale * 0.5f;
                pos.y += txt.font->getAscent() * scale * 0.5f;
            }
            Renderer2D::drawText(*txt.font, shown, pos, txt.color, scale);
        }
        Renderer2D::setUnshaded(false);
    };

    // Dünya metinleri katmanlarına göre: kendi katmanındaki sprite ve
    // parçacıkların üstünde, üst katmanların altında çizilir.
    struct TextRef { const TextComponent* txt; glm::vec2 pos; float scaleMul; };
    static std::vector<TextRef> textBuckets[MAX_LAYERS];
    for (auto& b : textBuckets) b.clear();
    // Ekrana sabit yazılar (HUD) burada süzülür: gizli ya da tuvaldeki yazı
    // HUD geçişinde yeniden taranıp çizilmesin.
    struct ScreenTextRef { const TextComponent* txt; const TransformComponent* t; };
    static std::vector<ScreenTextRef> screenTexts;
    screenTexts.clear();
    auto textView = reg.view<TransformComponent, TextComponent>();
    textView.each([&](entt::entity e, const TransformComponent& t, TextComponent& txt) {
        if (txt.text.empty() || hidden(e)) return;
        const bool inCanvas = underCanvas(e);
        // Font koddan eklenmiş ya da yolu/puntosu değişmişse burada yüklenir.
        if (!txt.fontPath.empty() &&
            (!txt.font || txt.fontPath != txt.loadedFontPath || txt.fontSize != txt.loadedFontSize)) {
            txt.font = AssetManager::loadFont(txt.fontPath, std::max(1.f, txt.fontSize));
            txt.loadedFontPath = txt.fontPath;
            txt.loadedFontSize = txt.fontSize;
        }
        if (!txt.font) return;
        if (inCanvas) return;   // tuval katmanının geçişinde
        if (txt.screenSpace) { screenTexts.push_back({ &txt, &t }); return; }
        const int layer = drawLayer(txt.layer);
        if (isChild(e)) {   // ebeveynin konumu ve ölçeği uygulanır (dönüş değil)
            const Hierarchy::World w = Hierarchy::world(reg, e);
            textBuckets[layer].push_back({ &txt, w.position, std::abs(w.scale().x) });
            return;
        }
        textBuckets[layer].push_back({ &txt, { t.position.x, t.position.y }, 1.f });
    });

    // Y sıralı katmanlar (C1.10): sıra dünya y'sine göre, yukarıdaki (y'si büyük)
    // önce çizilir; eşitlikte ağaç sırası korunur.
    if (const std::uint16_t ySort = scene.settings().ySortLayers) {
        auto sortY = [&](const SpriteRef& r) -> float {
            const float y = r.world >= 0 ? s_worlds[static_cast<std::size_t>(r.world)].position.y : r.t->position.y;
            return y + (r.kind == ItemKind::Sprite && r.s ? r.s->sortOffset : 0.f);
        };
        static std::vector<YSort::Entry> s_ySortEntries,s_yRadixScratch;
        static std::vector<SpriteRef> s_ySortScratch;
        for (int L = 0; L < MAX_LAYERS; ++L) {
            if (!((ySort >> L) & 1u)) continue;
            auto& b = layerBuckets[L];
            if (b.size() <= 1) continue;
            s_ySortEntries.resize(b.size());
            for (size_t i = 0; i < b.size(); ++i) {
                s_ySortEntries[i] = { sortY(b[i]), static_cast<uint32_t>(i) };
            }
            YSort::sort(s_ySortEntries,s_yRadixScratch,YSort::configuredMode());
            s_ySortScratch.resize(b.size());
            for (size_t i = 0; i < b.size(); ++i) {
                s_ySortScratch[i] = b[s_ySortEntries[i].index];
            }
            b.swap(s_ySortScratch);
        }
    }

    for (int L = 0; L < MAX_LAYERS; L++) {
        // Katmanın ışıkları (ışığın katman maskesi; hepsi uyuyorsa değişmez).
        if (lit) Renderer2D::setLighting(&Lighting2D::uniformsForLayer(s_lighting, L), shadowTexture);
        // Katman içi sıra: tilemap (zemin) → sprite'lar → parçacıklar (üstte)
        for (const TilemapRef& ref : tilemapBuckets[L]) {
            applyMaterial(ref.material, BlendMode::Mix);
            TilemapRenderer::renderMap(*ref.t, *ref.tm, camAABB, options.culledOut);
        }

        static std::vector<SpritePackets::Item> packetItems;
        packetItems.clear();
        const auto packetEligible=[](const SpriteRef& ref) {
            return ref.kind==ItemKind::Sprite && !ref.material && !ref.s->nineSlice && !ref.s->normalMapID &&
                (ref.world>=0 || (ref.t->rotation.x==0 && ref.t->rotation.y==0));
        };
        std::size_t span=0;
        if(cachedRoots) spritePackets->renderRoots(L);
        const auto& bucket=layerBuckets[L];
        if (!cachedRoots) for (std::size_t index=0;index<bucket.size();++index) {
            const auto& ref=bucket[index];
            // Partition only neighboring compatible runs. One mesh, material,
            // normal-mapped or nine-slice item no longer disables every other
            // retained sprite in this layer. Alpha order is never changed.
            if(spritePackets && packetEligible(ref) && (index==0 || !packetEligible(bucket[index-1]))) {
                auto end=index+1;while(end<bucket.size() && packetEligible(bucket[end])) ++end;
                if(end-index>=256) {
                    packetItems.clear();bool packetGpuVisibility=deferredVisibility && forceCompute;
                    for(auto j=index;j<end;++j) {
                        const auto& item=bucket[j];if(item.world>=0) packetGpuVisibility=false;
                        packetItems.push_back({item.t,item.s,item.world>=0?&s_worlds[std::size_t(item.world)]:nullptr});
                    }
                    spritePackets->render(L,packetItems,camAABB,packetGpuVisibility,span++);
                    index=end-1;continue;
                }
            }
            if (ref.kind != ItemKind::Sprite) {   // çokgen / çizgi: üçgen listesi
                const Hierarchy::World w = ref.world >= 0
                    ? s_worlds[static_cast<std::size_t>(ref.world)] : Hierarchy::local(*ref.t);
                const ShapeMeshCache* mesh = nullptr;
                unsigned int texture = 0;
                if (ref.kind == ItemKind::Polygon) {
                    const auto& pg = *static_cast<const Polygon2DComponent*>(ref.shape);
                    mesh = &polygonMesh(pg);
                    texture = pg.textureID;
                    applyMaterial(ref.material, pg.blend);
                    Renderer2D::setSampler(makeSamplerCode(pg.filter, pg.wrap));
                    Renderer2D::setUnshaded(pg.unshaded);
                } else {
                    const auto& ln = *static_cast<const Line2DComponent*>(ref.shape);
                    mesh = &lineMesh(ln);
                    texture = ln.textureID;
                    applyMaterial(ref.material, ln.blend);
                    Renderer2D::setSampler(makeSamplerCode(
                        SamplerFilter::Default,
                        ln.textureMode == Line2DComponent::TextureMode::Tile ? TextureWrap::Repeat
                                                                              : TextureWrap::Clamp));
                    Renderer2D::setUnshaded(ln.unshaded);
                }
                Renderer2D::setNormalMap(0);
                if (!mesh->indices.empty()) {
                    static std::vector<MeshVertex> s_meshScratch;
                    s_meshScratch.assign(mesh->vertices.begin(), mesh->vertices.end());
                    for (MeshVertex& v : s_meshScratch) {
                        const glm::vec2 p = w.apply({ v.position.x, v.position.y });
                        v.position = { p.x, p.y, w.z };
                    }
                    Renderer2D::drawMesh(s_meshScratch.data(), s_meshScratch.size(),
                                         mesh->indices.data(), mesh->indices.size(), texture);
                }
                continue;
            }
            const TransformComponent& t = *ref.t;
            const SpriteComponent&    s = *ref.s;

            // Malzeme: karışım modu değişirse batch bölünür; örnekleme kodu,
            // normal map ve ışıktan etkilenmeme instance'a gider (bölmez).
            applyMaterial(ref.material, s.blend);
            Renderer2D::setSampler(s.samplerCode());
            Renderer2D::setNormalMap(s.normalMapID);
            Renderer2D::setUnshaded(s.unshaded);

            glm::vec2 uvOff = s.uvOffset;
            // Döşeme yalnız tekrar açıkken uygulanır (kenara sabitlemede
            // kenar pikselleri uzardı).
            glm::vec2 uvSz = s.wrap != TextureWrap::Clamp ? s.uvSize * s.tiling : s.uvSize;
            if (s.flipX) { uvOff.x += uvSz.x; uvSz.x = -uvSz.x; }
            if (s.flipY) { uvOff.y += uvSz.y; uvSz.y = -uvSz.y; }

            // 9 dilim: köşeler sabit, kenarlar/orta uzar (X/Y eğiminde normal çizilir).
            if (s.nineSlice && s.textureID != 0) {
                if (ref.world >= 0) {
                    const Hierarchy::World& w = s_worlds[static_cast<std::size_t>(ref.world)];
                    drawNineSlice({ w.position.x, w.position.y, w.z }, w.axisX * s.size.x,
                                  w.axisY * s.size.y, s, uvOff, uvSz);
                    continue;
                }
                if (t.rotation.x == 0.f && t.rotation.y == 0.f) {
                    const QuadAxes a = quadAxes({ s.size.x * t.scale.x, s.size.y * t.scale.y },
                                                glm::radians(t.rotation.z));
                    drawNineSlice(t.position, a.x, a.y, s, uvOff, uvSz);
                    continue;
                }
            }
            if (ref.world >= 0) {   // ağaçtaki çocuk: eksenler dünya dönüşümünden
                const Hierarchy::World& w = s_worlds[static_cast<std::size_t>(ref.world)];
                Renderer2D::drawSpriteAxes({ w.position.x, w.position.y, w.z },
                                           w.axisX * s.size.x, w.axisY * s.size.y,
                                           s.textureID, s.color, uvOff, uvSz);
                continue;
            }

            // Ölçek boyuta katılır; negatif ölçek işaretli boyutla aynalar.
            const glm::vec2 signedSize{ s.size.x * t.scale.x, s.size.y * t.scale.y };
            const bool tiltZero = (t.rotation.x == 0.f && t.rotation.y == 0.f);

            if (tiltZero && t.rotation.z == 0.f) {
                Renderer2D::drawSpriteFast(t.position, signedSize, s.textureID,
                                           s.color, uvOff, uvSz);
            }
            else if (tiltZero) {
                Renderer2D::drawSpriteRotated(t.position, signedSize,
                                              glm::radians(t.rotation.z),
                                              s.textureID, s.color, uvOff, uvSz);
            }
            else {
                // X/Y eğimi (gerçek 3B dönüş) — genel matris yolu.
                glm::mat4 transform = t.getMatrix();
                transform = glm::scale(transform, { s.size.x, s.size.y, 1.f });
                transform = glm::translate(transform, { -0.5f, -0.5f, 0.f });
                Renderer2D::drawSprite(transform, s.textureID, s.color, uvOff, uvSz);
            }
        }

        if(spritePackets) spritePackets->finishLayer(L,span);
        Renderer2D::setShader(nullptr);
        ParticleSystem::renderLayer(reg, L);
        GPUParticles::renderLayer(reg, L);

        if (!textBuckets[L].empty()) {
            Renderer2D::setShader(nullptr);
            Renderer2D::setBlendMode(BlendMode::Mix);
            Renderer2D::setSampler(0);
            Renderer2D::setNormalMap(0);
            Renderer2D::setUnshaded(false);
            for (const TextRef& ref : textBuckets[L]) drawTextAt(*ref.txt, ref.pos, ref.scaleMul);
        }
    }
    Renderer2D::setShader(nullptr);
    Renderer2D::setBlendMode(BlendMode::Mix);
    Renderer2D::setSampler(0);
    Renderer2D::setNormalMap(0);
    Renderer2D::setUnshaded(false);

    // ── Debug pass (F1) — ışıktan etkilenmez ─────────────────────────────
    if (options.drawColliders) {
        Renderer2D::setUnshaded(true);
        // Yol bulma ızgarasının kapalı hücreleri (kurulmuşsa): soluk kırmızı.
        if (const Navigation::Grid* nav = scene.builtNavigation(); nav && !nav->empty()) {
            const glm::vec4 kBlocked{ 1.f, 0.25f, 0.2f, 0.16f };
            const float cell = nav->cellSize();
            int drawn = 0;
            for (int y = 0; y < nav->height() && drawn < 20000; ++y)
                for (int x = 0; x < nav->width() && drawn < 20000; ++x)
                    if (!nav->walkable({ x, y })) {
                        const glm::vec2 c = nav->cellCenter({ x, y });
                        Renderer2D::drawQuad({ c.x, c.y, 0.f }, { cell, cell }, kBlocked);
                        ++drawn;
                    }
        }
        DebugDraw::drawPhysics(reg, /*drawVelocities=*/true);
        Renderer2D::setUnshaded(false);
    }

    Renderer2D::endScene();
    // Efekt yoksa (yalnız ekran okuma için ara hedef) düz kopya.
    if (post) PostProcess::end(effects ? env : EnvironmentSettings{});   // çıkış hedefi yeniden bağlı

    // ── Tuval katmanları (C1.10b): ekranın piksel uzayında, kendi dönüşümüyle ──
    if (anyCanvas) {
        struct CanvasItem { int layer; std::uint32_t order; entt::entity e; Hierarchy::World w; };
        static std::vector<std::pair<int, entt::entity>> s_canvases;
        static std::vector<CanvasItem> s_items;
        static std::vector<std::pair<entt::entity, Hierarchy::World>> s_dfs;
        s_canvases.clear();
        reg.view<CanvasLayerComponent>().each([&](entt::entity e, const CanvasLayerComponent& c) {
            if (!hidden(e)) s_canvases.push_back({ c.layer, e });
        });
        std::stable_sort(s_canvases.begin(), s_canvases.end(),
                         [](const auto& a, const auto& b) { return a.first < b.first; });
        const float w = static_cast<float>(width), h = static_cast<float>(height);
        const glm::mat4 screen = glm::ortho(0.f, w, 0.f, h, -1.f, 1.f);
        for (const auto& [canvasOrder, root] : s_canvases) {
            (void)canvasOrder;
            const CanvasLayerComponent& canvas = reg.get<CanvasLayerComponent>(root);
            // Editörün görünümünde (harici VP) içerik dünya kökenine yerleşir.
            Renderer2D::beginScene(options.overrideViewProj || canvas.followCamera ? viewProj : screen);
            s_items.clear();
            s_dfs.clear();
            const auto* rt = reg.try_get<TransformComponent>(root);
            s_dfs.push_back({ root, rt ? Hierarchy::local(*rt) : Hierarchy::World{} });
            std::uint32_t order = 0;
            while (!s_dfs.empty() && s_dfs.size() < 100000) {
                const auto [node, nodeWorld] = s_dfs.back();
                s_dfs.pop_back();
                if (hidden(node) || (node != root && isCanvas(node))) continue;   // iç içe tuval kendi sırasında
                ++order;
                if (const auto* sp = reg.try_get<SpriteComponent>(node)) s_items.push_back({ sp->layer, order, node, nodeWorld });
                else if (const auto* pg = reg.try_get<Polygon2DComponent>(node)) s_items.push_back({ pg->layer, order, node, nodeWorld });
                else if (const auto* ln = reg.try_get<Line2DComponent>(node)) s_items.push_back({ ln->layer, order, node, nodeWorld });
                else if (const auto* tx = reg.try_get<TextComponent>(node)) s_items.push_back({ tx->layer, order, node, nodeWorld });
                const auto& kids = Hierarchy::children(reg, node);
                for (auto it = kids.rbegin(); it != kids.rend(); ++it) {
                    if (!reg.valid(*it)) continue;
                    const auto* kt = reg.try_get<TransformComponent>(*it);
                    s_dfs.push_back({ *it, kt ? nodeWorld * Hierarchy::local(*kt) : nodeWorld });
                }
            }
            std::stable_sort(s_items.begin(), s_items.end(), [](const CanvasItem& a, const CanvasItem& b) {
                return a.layer != b.layer ? a.layer < b.layer : a.order < b.order;
            });
            for (const CanvasItem& item : s_items) {
                const Hierarchy::World& iw = item.w;
                Renderer2D::setNormalMap(0);
                Renderer2D::setUnshaded(true);
                if (const auto* sp = reg.try_get<SpriteComponent>(item.e)) {
                    applyMaterial(materialOf(item.e), sp->blend);
                    Renderer2D::setSampler(sp->samplerCode());
                    glm::vec2 uvOff = sp->uvOffset;
                    glm::vec2 uvSz = sp->wrap != TextureWrap::Clamp ? sp->uvSize * sp->tiling : sp->uvSize;
                    if (sp->flipX) { uvOff.x += uvSz.x; uvSz.x = -uvSz.x; }
                    if (sp->flipY) { uvOff.y += uvSz.y; uvSz.y = -uvSz.y; }
                    Renderer2D::drawSpriteAxes({ iw.position.x, iw.position.y, iw.z }, iw.axisX * sp->size.x,
                                               iw.axisY * sp->size.y, sp->textureID, sp->color, uvOff, uvSz);
                    continue;
                }
                const ShapeMeshCache* mesh = nullptr;
                unsigned int texture = 0;
                if (const auto* pg = reg.try_get<Polygon2DComponent>(item.e)) {
                    mesh = &polygonMesh(*pg);
                    texture = pg->textureID;
                    applyMaterial(materialOf(item.e), pg->blend);
                    Renderer2D::setSampler(makeSamplerCode(pg->filter, pg->wrap));
                } else if (const auto* ln = reg.try_get<Line2DComponent>(item.e)) {
                    mesh = &lineMesh(*ln);
                    texture = ln->textureID;
                    applyMaterial(materialOf(item.e), ln->blend);
                    Renderer2D::setSampler(0);
                }
                if (mesh) {
                    if (!mesh->indices.empty()) {
                        static std::vector<MeshVertex> s_canvasMesh;
                        s_canvasMesh.assign(mesh->vertices.begin(), mesh->vertices.end());
                        for (MeshVertex& v : s_canvasMesh) {
                            const glm::vec2 p = iw.apply({ v.position.x, v.position.y });
                            v.position = { p.x, p.y, iw.z };
                        }
                        Renderer2D::drawMesh(s_canvasMesh.data(), s_canvasMesh.size(), mesh->indices.data(),
                                             mesh->indices.size(), texture);
                    }
                    continue;
                }
                if (auto* tx = reg.try_get<TextComponent>(item.e); tx && tx->font && !tx->text.empty()) {
                    Renderer2D::setShader(nullptr);
                    Renderer2D::setBlendMode(BlendMode::Mix);
                    Renderer2D::setSampler(0);
                    drawTextAt(*tx, iw.position, glm::length(iw.axisX));
                }
            }
            Renderer2D::setShader(nullptr);
            Renderer2D::endScene();
        }
    }

    // ── Ekrana sabit metinler (HUD) — piksel uzayında, sahnenin üstünde ──
    if (!screenTexts.empty()) {
        const float w = static_cast<float>(width), h = static_cast<float>(height);
        Renderer2D::beginScene(glm::ortho(0.f, w, 0.f, h, -1.f, 1.f));
        for (const ScreenTextRef& ref : screenTexts)
            drawTextAt(*ref.txt, { ref.txt->anchor.x * w + ref.t->position.x,
                                   ref.txt->anchor.y * h + ref.t->position.y });
        Renderer2D::endScene();
    }

    // ── Arayüz (UI) — en üstte, ışıksız, hedefin piksel uzayında ─────────
    if (options.drawUI) UIRenderer::render(reg, width, height);

    const auto cpuEnd = std::chrono::steady_clock::now();
    const double waited = dev ? dev->drawableWaitMs() - waitBefore : 0.0;
    Renderer2D::addSceneCpuTime(std::max(0.f,
        std::chrono::duration<float, std::milli>(cpuEnd - cpuStart).count() -
        static_cast<float>(waited)));
    return true;
}

void SceneRenderer::drawFadeOverlay(float alpha) {
    if (alpha <= 0.f) return;
    Renderer2D::beginScene(glm::ortho(0.f, 1.f, 0.f, 1.f, -1.f, 1.f));
    Renderer2D::drawQuad({ 0.5f, 0.5f, 0.f }, { 1.f, 1.f },
                         { 0.f, 0.f, 0.f, std::min(alpha, 1.f) });
    Renderer2D::endScene();
}
