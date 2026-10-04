#include "Renderer/SceneRenderer.h"
#include "Renderer/Renderer2D.h"
#include "Renderer/DebugDraw.h"
#include "Renderer/Font.h"
#include "Renderer/PostProcess.h"
#include "Renderer/Lighting2D.h"
#include "Renderer/Geometry2D.h"
#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/TilemapRenderer.h"
#include "Scene/Scene.h"
#include "Scene/Hierarchy.h"
#include "Systems/ParticleSystem.h"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <vector>

namespace {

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
    if (texture != 0) {
        if (GraphicsDevice* dev = RHI::device()) dev->getTextureSize(texture, w, h);
    }
    return { static_cast<float>(std::max(w, 1)), static_cast<float>(std::max(h, 1)) };
}

const ShapeMeshCache& polygonMesh(const Polygon2DComponent& p) {
    Hasher k;
    k.bytes(p.points.data(), p.points.size() * sizeof(glm::vec2));
    k.value(p.color); k.value(p.textureOffset); k.value(p.textureScale);
    k.value(p.textureRotation); k.value(p.textureID);
    if (k.h != p.meshCache.key) {
        Geometry2D::buildPolygon(p, textureSizeOf(p.textureID), p.meshCache.vertices,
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
        Geometry2D::buildLine(l, textureSizeOf(l.textureID), l.meshCache.vertices,
                              l.meshCache.indices);
        l.meshCache.key = k.h;
    }
    return l.meshCache;
}

// Şeklin yerel noktalarından kaba bir çevreleyen yarıçap (culling).
float shapeRadius(const std::vector<glm::vec2>& points, float pad) {
    float r2 = 0.f;
    for (const glm::vec2& p : points) r2 = std::max(r2, glm::dot(p, p));
    return std::sqrt(r2) + pad;
}

}  // namespace

bool SceneRenderer::render(Scene& scene, int width, int height, const Options& options) {
    const auto cpuStart = std::chrono::steady_clock::now();
    auto& reg = scene.getRegistry();

    glm::mat4 viewProj;
    if (options.overrideViewProj) {
        viewProj = *options.overrideViewProj;
    } else {
        auto camEnt = scene.getPrimaryCamera();
        if (camEnt == entt::null) return false;
        auto& cam      = reg.get<CameraComponent>(camEnt);
        // Ağaçtaki kamera (ör. oyuncunun çocuğu) dünya konumundan bakar; kendi
        // açısı ve ölçeği yereldir (Godot Camera2D gibi ebeveynin dönüşünü almaz).
        TransformComponent camTrans = reg.get<TransformComponent>(camEnt);
        if (Hierarchy::hasParent(reg, camEnt)) {
            const Hierarchy::World w = Hierarchy::world(reg, camEnt);
            camTrans.position = { w.position.x, w.position.y, w.z };
        }
        glm::mat4 proj = cam.getProjection((float)width, (float)height);
        glm::mat4 view = glm::inverse(camTrans.getMatrix());
        viewProj = proj * view;
    }

    // Ortam efektleri: dünya HDR ara hedefe çizilir, sonra birleştirilir.
    // Pencere yüzeyi beklemesi CPU süresinden düşülür (geç alma: bekleme
    // ilk ekran çiziminin içinde olur, sahne işi değildir).
    const EnvironmentSettings& env = scene.settings().environment;
    const bool post = options.postProcess && env.postEnabled() &&
                      PostProcess::begin(env.background);
    GraphicsDevice* dev = RHI::device();
    const double waitBefore = dev ? dev->drawableWaitMs() : 0.0;

    Renderer2D::beginScene(viewProj);

    // ── Kameranın gördüğü dünya dikdörtgeni (frustum culling için) ──────
    // beginScene ters VP'den zaten hesaplar. VP dejenereyse (ör. zoom = 0)
    // culling kapatılır: hiçbir şey yanlışlıkla elenmez.
    glm::vec4 camAABB;
    if (!Renderer2D::getViewBounds(camAABB))
        camAABB = { -FLT_MAX, -FLT_MAX, FLT_MAX, FLT_MAX };

    // ── 2D aydınlatma: görünür ışıklar + gölge haritası (yoksa kapalı) ──
    static Lighting2D::Frame s_lighting;
    if (Lighting2D::build(reg, camAABB, env.ambientLight, s_lighting))
        Renderer2D::setLighting(&s_lighting.uniforms, Lighting2D::uploadShadows(s_lighting));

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
    };
    struct TilemapRef {
        const TransformComponent* t;
        const TilemapComponent*   tm;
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

    // 1) Ebeveyni olmayan sprite'lar — en yaygın durum, ağaç maliyeti yok.
    reg.view<TransformComponent, SpriteComponent>().each(
        [&](entt::entity e, const TransformComponent& t, const SpriteComponent& s) {
            if (isChild(e)) return;   // 2. adımda, ağaç sırasıyla eklenir
            // ── Frustum culling: kamera dışındaki sprite batch'e hiç girmez ──
            // Konservatif yarıçap: en büyük yarı-kenar × √2 (her rotasyonu kapsar).
            const float hx = std::abs(s.size.x * t.scale.x) * 0.5f;
            const float hy = std::abs(s.size.y * t.scale.y) * 0.5f;
            if (culled({ t.position.x, t.position.y }, std::max(hx, hy) * 1.4143f)) return;
            const int layer = std::clamp(s.layer, 0, MAX_LAYERS - 1);
            layerBuckets[layer].push_back({ &t, &s, -1, rootKey(e) });
        });
    // Çokgen ve çizgiler (kök): sprite'larla aynı kovalara, aynı sıra anahtarıyla.
    auto pushShape = [&](entt::entity e, const TransformComponent& t, ItemKind kind,
                         const void* shape, const std::vector<glm::vec2>& points, float pad,
                         int layerValue) {
        const float scale = std::max(std::abs(t.scale.x), std::abs(t.scale.y));
        if (culled({ t.position.x, t.position.y }, shapeRadius(points, pad) * scale)) return;
        const int layer = std::clamp(layerValue, 0, MAX_LAYERS - 1);
        layerBuckets[layer].push_back({ &t, nullptr, -1, rootKey(e), kind, shape });
    };
    reg.view<TransformComponent, Polygon2DComponent>().each(
        [&](entt::entity e, const TransformComponent& t, const Polygon2DComponent& p) {
            if (isChild(e)) return;
            pushShape(e, t, ItemKind::Polygon, &p, p.points, 0.f, p.layer);
        });
    reg.view<TransformComponent, Line2DComponent>().each(
        [&](entt::entity e, const TransformComponent& t, const Line2DComponent& l) {
            if (isChild(e)) return;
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
        if (!rel.children.empty() && !Hierarchy::hasParent(reg, e)) s_treeRoots.push_back(e);
    });
    std::sort(s_treeRoots.begin(), s_treeRoots.end(), [](entt::entity a, entt::entity b) {
        return static_cast<std::uint32_t>(a) < static_cast<std::uint32_t>(b);
    });
    for (const entt::entity root : s_treeRoots) {
        const auto* rt = reg.try_get<TransformComponent>(root);
        const Hierarchy::World rootWorld = rt ? Hierarchy::local(*rt) : Hierarchy::World{};
        const std::uint64_t key = rootKey(root);
        std::uint32_t preorder = 0;
        s_stack.clear();
        const auto& kids = Hierarchy::children(reg, root);
        for (auto it = kids.rbegin(); it != kids.rend(); ++it)
            if (reg.valid(*it)) s_stack.push_back({ *it, rootWorld, 1 });
        while (!s_stack.empty()) {
            const TreeItem item = s_stack.back();
            s_stack.pop_back();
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
                        const int layer = std::clamp(sp->layer, 0, MAX_LAYERS - 1);
                        layerBuckets[layer].push_back({ nt, sp, worldSlot(), key | preorder });
                    }
                }
                if (const auto* pg = reg.try_get<Polygon2DComponent>(item.e)) {
                    if (!culled(w.position, shapeRadius(pg->points, 0.f) * axisScale)) {
                        const int layer = std::clamp(pg->layer, 0, MAX_LAYERS - 1);
                        layerBuckets[layer].push_back({ nt, nullptr, worldSlot(), key | preorder,
                                                        ItemKind::Polygon, pg });
                    }
                }
                if (const auto* ln = reg.try_get<Line2DComponent>(item.e)) {
                    if (!culled(w.position, shapeRadius(ln->points, ln->width) * axisScale)) {
                        const int layer = std::clamp(ln->layer, 0, MAX_LAYERS - 1);
                        layerBuckets[layer].push_back({ nt, nullptr, worldSlot(), key | preorder,
                                                        ItemKind::Line, ln });
                    }
                }
            }
            if (item.depth >= MAX_TREE_DEPTH) continue;   // bozuk veride döngüye karşı
            const auto& sub = Hierarchy::children(reg, item.e);
            for (auto it = sub.rbegin(); it != sub.rend(); ++it)
                if (reg.valid(*it)) s_stack.push_back({ *it, w, item.depth + 1 });
        }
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
    reg.view<TransformComponent, TilemapComponent>().each(
        [&](entt::entity e, const TransformComponent& t, const TilemapComponent&) {
            if (!isChild(e)) return;
            const Hierarchy::World w = Hierarchy::world(reg, e);
            TransformComponent wt = t;
            wt.position = { w.position.x, w.position.y, w.z };
            s_worldTilemaps.push_back(wt);
        });
    std::size_t worldTilemap = 0;
    reg.view<TransformComponent, TilemapComponent>().each(
        [&](entt::entity e, const TransformComponent& t, const TilemapComponent& tm) {
            const TransformComponent* placed =
                isChild(e) ? &s_worldTilemaps[worldTilemap++] : &t;
            if (tm.layer >= 0 && tm.layer < MAX_LAYERS)
                tilemapBuckets[tm.layer].push_back({ placed, &tm });
        });

    for (int L = 0; L < MAX_LAYERS; L++) {
        // Katman içi sıra: tilemap (zemin) → sprite'lar → parçacıklar (üstte)
        for (const TilemapRef& ref : tilemapBuckets[L])
            TilemapRenderer::renderMap(*ref.t, *ref.tm, camAABB, options.culledOut);

        for (const SpriteRef& ref : layerBuckets[L]) {
            if (ref.kind != ItemKind::Sprite) {   // çokgen / çizgi: üçgen listesi
                const Hierarchy::World w = ref.world >= 0
                    ? s_worlds[static_cast<std::size_t>(ref.world)] : Hierarchy::local(*ref.t);
                const ShapeMeshCache* mesh = nullptr;
                unsigned int texture = 0;
                if (ref.kind == ItemKind::Polygon) {
                    const auto& pg = *static_cast<const Polygon2DComponent*>(ref.shape);
                    mesh = &polygonMesh(pg);
                    texture = pg.textureID;
                    Renderer2D::setBlendMode(pg.blend);
                    Renderer2D::setSampler(makeSamplerCode(pg.filter, pg.wrap));
                    Renderer2D::setUnshaded(pg.unshaded);
                } else {
                    const auto& ln = *static_cast<const Line2DComponent*>(ref.shape);
                    mesh = &lineMesh(ln);
                    texture = ln.textureID;
                    Renderer2D::setBlendMode(ln.blend);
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
            Renderer2D::setBlendMode(s.blend);
            Renderer2D::setSampler(s.samplerCode());
            Renderer2D::setNormalMap(s.normalMapID);
            Renderer2D::setUnshaded(s.unshaded);

            glm::vec2 uvOff = s.uvOffset;
            // Döşeme yalnız tekrar açıkken uygulanır (kenara sabitlemede
            // kenar pikselleri uzardı).
            glm::vec2 uvSz = s.wrap != TextureWrap::Clamp ? s.uvSize * s.tiling : s.uvSize;
            if (s.flipX) { uvOff.x += uvSz.x; uvSz.x = -uvSz.x; }
            if (s.flipY) { uvOff.y += uvSz.y; uvSz.y = -uvSz.y; }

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

        ParticleSystem::renderLayer(reg, L);
    }
    Renderer2D::setBlendMode(BlendMode::Mix);
    Renderer2D::setSampler(0);
    Renderer2D::setNormalMap(0);
    Renderer2D::setUnshaded(false);

    // Metin: "position" ortalanmışsa metnin merkezi, değilse sol üst köşesi.
    auto drawTextAt = [](const TextComponent& txt, glm::vec2 pos, float scaleMul = 1.f) {
        const float scale = txt.scale * scaleMul;
        if (txt.centered) {
            pos.x -= txt.font->measureWidth(txt.text) * scale * 0.5f;
            pos.y += txt.font->getAscent() * scale * 0.5f;
        }
        Renderer2D::drawText(*txt.font, txt.text, pos, txt.color, scale);
    };

    auto textView = reg.view<TransformComponent, TextComponent>();
    bool hasScreenText = false;
    textView.each([&](entt::entity e, const TransformComponent& t, const TextComponent& txt) {
        if (!txt.font || txt.text.empty()) return;
        if (txt.screenSpace) { hasScreenText = true; return; }
        if (isChild(e)) {   // ebeveynin konumu ve ölçeği uygulanır (dönüş değil)
            const Hierarchy::World w = Hierarchy::world(reg, e);
            drawTextAt(txt, w.position, std::abs(w.scale().x));
            return;
        }
        drawTextAt(txt, { t.position.x, t.position.y });
        });

    // ── Debug pass (F1) — ışıktan etkilenmez ─────────────────────────────
    if (options.drawColliders) {
        Renderer2D::setUnshaded(true);
        DebugDraw::drawPhysics(reg, /*drawVelocities=*/true);
        Renderer2D::setUnshaded(false);
    }

    Renderer2D::endScene();
    if (post) PostProcess::end(env);   // çıkış hedefi yeniden bağlı

    // ── Ekrana sabit metinler (HUD) — piksel uzayında, sahnenin üstünde ──
    if (hasScreenText) {
        const float w = static_cast<float>(width), h = static_cast<float>(height);
        Renderer2D::beginScene(glm::ortho(0.f, w, 0.f, h, -1.f, 1.f));
        textView.each([&](const TransformComponent& t, const TextComponent& txt) {
            if (!txt.font || txt.text.empty() || !txt.screenSpace) return;
            drawTextAt(txt, { txt.anchor.x * w + t.position.x,
                              txt.anchor.y * h + t.position.y });
            });
        Renderer2D::endScene();
    }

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
