#if MYENGINE_HAS_METAL
#include "RHI/MetalDevice.h"
#endif
#include "Renderer/PostProcess.h"
#include "Renderer/Framebuffer.h"
#include "Renderer/Renderer2D.h"
#include "RHI/GraphicsDevice.h"
#include "Renderer/RenderSettings.h"
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <vector>

namespace {

constexpr int kMaxLevels = 6;
// Bu kadar begin çağrısı boyunca kullanılmayan boyutun hedefleri bırakılır
// (pencere/panel yeniden boyutlandı).
constexpr std::uint64_t kEvictAfterUses = 240;
// Aynı anda tutulan zincir sınırı (her biri çıkış boyutunda HDR hedefler).
// Canlı boyutlandırmada her kare yeni boyut gelir: sınır aşılınca en uzun
// süredir kullanılmayan atılır, bellek birikmez. Editörde aynı karede birkaç
// görüntü alanı (sahne, oyun) kendi zincirini kullanır; hepsi sığar.
constexpr std::size_t kMaxChains = 12;
constexpr std::size_t kMaxVersions = 3;

struct Chain {
    int width = 0, height = 0;
    Framebuffer scene;                 // RGBA16F, çıkış boyutunda
    Framebuffer levels[kMaxLevels];    // RGBA16F; 1/2, 1/4, 1/8 ...
    int levelCount = 0;
    Framebuffer screenCopy;            // RGBA16F; ekran okuyan shader'lar için (ilk kullanımda)
    std::uint64_t lastUse = 0;
    std::uint64_t lastFrame = 0;
};

std::vector<std::unique_ptr<Chain>> g_chains;
Chain*             g_active = nullptr;
RenderTargetHandle g_output = kDefaultRenderTarget;
std::uint64_t      g_uses = 0;
TextureHandle      g_black = kInvalidTexture;   // parlama kapalıyken ikinci giriş
int                g_lastLevels = 0;
bool               g_screenCaptured = false;   // bu begin/end arasında kopya alındı mı

bool fusedBloomEnabled(const GraphicsDevice& dev) {
    if(const char* mode=std::getenv("MYENGINE_FUSED_BLOOM")) return mode[0]=='1';
    // MoltenVK gained throughput but regressed p95/p99 in paired testing.
    // Keep Vulkan opt-in until both throughput and tail gates pass.
    return dev.backend()==RenderBackend::Metal;
}

Chain* acquireChain(int width, int height) {
    ++g_uses;
    auto* dev=RHI::device();
    const auto serial=dev->recordingFrame(),completed=dev->completedFrame();
    const char* versionMode=std::getenv("MYENGINE_POST_VERSIONS");
    // Paired bloom tests favored one synchronized chain on both native APIs.
    // Keep extra HDR versions opt-in until their tail latency also improves.
    const bool versioned=versionMode && versionMode[0]=='1';
    Chain* busy=nullptr;std::size_t matching=0;
    for (auto& chain : g_chains) {
        if (chain->width == width && chain->height == height) {
            ++matching;
            if(!versioned || chain->lastFrame<=completed || chain->lastFrame==serial) {
                chain->lastUse=g_uses;chain->lastFrame=serial;return chain.get();
            }
            if(!busy || chain->lastUse<busy->lastUse) busy=chain.get();
        }
    }
    // Bound memory even if an external caller queues more work than usual.
    // Reuse remains correct through backend barriers; it just loses overlap.
    if(matching>=kMaxVersions) {busy->lastUse=g_uses;busy->lastFrame=serial;return busy;}
    g_chains.erase(std::remove_if(g_chains.begin(), g_chains.end(),
                                  [](const std::unique_ptr<Chain>& c) {
                                      return c->lastUse + kEvictAfterUses < g_uses &&
                                             c.get() != g_active;
                                  }),
                   g_chains.end());
    while (g_chains.size() >= kMaxChains) {
        auto oldest = g_chains.end();
        for (auto it = g_chains.begin(); it != g_chains.end(); ++it)
            if (it->get() != g_active && (oldest == g_chains.end() || (*it)->lastUse < (*oldest)->lastUse))
                oldest = it;
        if (oldest == g_chains.end()) break;
        g_chains.erase(oldest);
    }

    auto chain = std::make_unique<Chain>();
    chain->width = width;
    chain->height = height;
    chain->lastUse = g_uses;
    chain->lastFrame = serial;
    if (!chain->scene.create(width, height, RenderTargetFormat::RGBA16F)) return nullptr;
    int w = width, h = height;
    for (int i = 0; i < kMaxLevels; ++i) {
        w = std::max(1, w / 2);
        h = std::max(1, h / 2);
        if (i > 0 && std::min(w, h) < 4) break;
        bool storage=i<4 && fusedBloomEnabled(*dev);
#if MYENGINE_HAS_METAL
        if(dev->backend()==RenderBackend::Metal && metalRasterBloomEnabled(*dev)) storage=false;
#endif
        if (!chain->levels[i].create(w, h, RenderTargetFormat::RGBA16F, storage)) break;
        chain->levelCount++;
    }
    g_chains.push_back(std::move(chain));
    return g_chains.back().get();
}

TextureHandle blackTexture(GraphicsDevice& dev) {
    if (g_black == kInvalidTexture) {
        const std::uint32_t black = 0xFF000000u;
        TextureDesc desc;
        desc.pixels = &black;
        desc.width = desc.height = 1;
        desc.channels = 4;
        desc.filter = TextureFilter::Linear;
        desc.generateMipmaps = false;
        desc.debugName = "post_black";
        g_black = dev.createTexture(desc);
    }
    return g_black;
}

glm::vec4 texel(const Framebuffer& fb) {
    return { 1.f / static_cast<float>(fb.getWidth()), 1.f / static_cast<float>(fb.getHeight()),
             0.f, 0.f };
}

bool alignedHalf(const Framebuffer& source,const Framebuffer& destination) {
    return source.getWidth()==2*destination.getWidth() && source.getHeight()==2*destination.getHeight();
}

}  // namespace

bool PostProcess::begin(const glm::vec4& background) {
    GraphicsDevice* dev = RHI::device();
    if (!dev) return false;
    const RenderTargetHandle output = dev->currentRenderTarget();
    int width = 0, height = 0;
    if (!dev->targetSize(output, width, height)) return false;
    Chain* chain = acquireChain(width, height);
    if (!chain) return false;
    g_active = chain;
    g_output = output;
    g_screenCaptured = false;
    // Birleştirme çıkışın TAMAMINI yazar: çağıranın bekleyen temizliği gereksiz
    // ve pencere hedefinde yüzeyi karenin başında aldırırdı (geç alma bozulur).
    dev->cancelPendingClear();
    dev->bindRenderTarget(chain->scene.getHandle());
    dev->clear(background.r, background.g, background.b, background.a);
    return true;
}

void PostProcess::end(const EnvironmentSettings& env) {
    Chain* chain = g_active;
    g_active = nullptr;
    GraphicsDevice* dev = RHI::device();
    if (!chain || !dev) return;
    const TextureHandle sceneTex = chain->scene.getColorTexture();

    // ── Parlama zinciri ──────────────────────────────────────────────────
    int levels = 0;
    if (env.glow && chain->levelCount > 0) {
        levels = chain->levelCount;
        BloomDownsampleDesc fused;
        fused.source=sceneTex;
        fused.threshold=env.glowThreshold;
        fused.knee=std::max(env.glowThreshold*.5f,.05f);
        for(int i=0;i<std::min(levels,4);++i) {
            if(!alignedHalf(i?chain->levels[i-1]:chain->scene,chain->levels[i])) break;
            fused.targets[fused.levels++]=chain->levels[i].getHandle();
        }
        const int generated=fused.levels>=2 && fusedBloomEnabled(*dev) && dev->downsampleBloom(fused)
            ? static_cast<int>(fused.levels) : 0;
        if(!generated) {
        FullscreenDesc d;
        d.pass = alignedHalf(chain->scene,chain->levels[0])?PostPass::Prefilter2x:PostPass::Prefilter;
        d.overwritesTarget = true;
        d.textures[0] = sceneTex;
        d.params[0] = texel(chain->scene);
        d.params[0].z = env.glowThreshold;
        d.params[0].w = std::max(env.glowThreshold * 0.5f, 0.05f);   // yumuşak diz
        dev->bindRenderTarget(chain->levels[0].getHandle());
        dev->drawFullscreen(d);

        }

        for (int i = std::max(generated,1); i < levels; ++i) {
            FullscreenDesc down;
            down.pass = alignedHalf(chain->levels[i-1],chain->levels[i])?PostPass::Downsample2x:PostPass::Downsample;
            down.overwritesTarget = true;
            down.textures[0] = chain->levels[i - 1].getColorTexture();
            down.params[0] = texel(chain->levels[i - 1]);
            dev->bindRenderTarget(chain->levels[i].getHandle());
            dev->drawFullscreen(down);
        }
        // Büyütürken her kademe bir üstteki kademeye EKLENİR: seviye 0 bütün
        // yarıçapların toplamını taşır (geniş ve yumuşak bir hale).
        for (int i = levels - 2; i >= 0; --i) {
            FullscreenDesc up;
            up.pass = PostPass::Upsample;
            up.additive = true;
            up.textures[0] = chain->levels[i + 1].getColorTexture();
            up.params[0] = texel(chain->levels[i + 1]);
            up.params[0].z = env.glowSpread;
            dev->bindRenderTarget(chain->levels[i].getHandle());
            dev->drawFullscreen(up);
        }
    }

    // ── Birleştirme (çıkış hedefine) ─────────────────────────────────────
    FullscreenDesc c;
    c.pass = PostPass::Composite;
    c.overwritesTarget = true;
    c.textures[0] = sceneTex;
    c.textures[1] = levels > 0 ? chain->levels[0].getColorTexture() : blackTexture(*dev);
    // Seviye 0, kademe sayısı kadar bulanık kopyanın toplamıdır → ortalama.
    c.params[0] = { levels > 0 ? env.glowIntensity / static_cast<float>(levels) : 0.f,
                    levels > 0 ? 1.f : 0.f, env.vignetteIntensity, env.vignetteSmoothness };
    c.params[1] = { env.brightness, env.contrast, env.saturation, env.adjust ? 1.f : 0.f };
    c.params[2] = { env.tint.r, env.tint.g, env.tint.b,
                    static_cast<float>(chain->width) / static_cast<float>(chain->height) };
    c.params[3] = { env.vignetteColor.r, env.vignetteColor.g, env.vignetteColor.b,
                    env.vignette ? 1.f : 0.f };
    dev->bindRenderTarget(g_output);
    dev->drawFullscreen(c);
    g_lastLevels = levels;
}

unsigned int PostProcess::captureScreen() {
    Chain* chain = g_active;
    GraphicsDevice* dev = RHI::device();
    if (!chain || !dev) return kInvalidTexture;
    if (!g_screenCaptured) {
        if (chain->screenCopy.getHandle() == kDefaultRenderTarget &&
            !chain->screenCopy.create(chain->width, chain->height, RenderTargetFormat::RGBA16F))
            return kInvalidTexture;
        // Sıra: önce bu ana kadar biriken çizimler, sonra kopya, sonra sahneye dönüş
        // (hedef yeniden bağlanınca içerik korunur: yükleme eylemi "Load").
        Renderer2D::flush();
        FullscreenDesc copy;
        copy.pass = PostPass::Copy;
        copy.overwritesTarget = true;
        copy.textures[0] = chain->scene.getColorTexture();
        dev->bindRenderTarget(chain->screenCopy.getHandle());
        dev->drawFullscreen(copy);
        dev->bindRenderTarget(chain->scene.getHandle());
        g_screenCaptured = true;
    }
    return chain->screenCopy.getColorTexture();
}

void PostProcess::shutdown() {
    g_active = nullptr;
    g_chains.clear();
    if (g_black != kInvalidTexture) {
        if (GraphicsDevice* dev = RHI::device()) dev->destroyTexture(g_black);
        g_black = kInvalidTexture;
    }
}

int PostProcess::lastGlowLevels() { return g_lastLevels; }
