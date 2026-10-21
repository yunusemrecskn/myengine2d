#include "Systems/GPUParticles.h"
#include "Scene/Components/Components.h"
#include "Scene/Scene.h"
#include "Scene/Hierarchy.h"
#include "Assets/AssetManager.h"
#include "Renderer/Renderer2D.h"
#include "Renderer/ShaderLibrary.h"
#include "RHI/GraphicsDevice.h"
#include <algorithm>
#include <cmath>
#include <vector>

// Tampon ve materyal: bileşen kopyalanınca paylaşılır, son kopya gidince bırakılır.
struct GPUParticlesRuntime {
    InstanceBufferHandle    buffer = kInvalidInstanceBuffer;
    int                     amount = 0;
    bool                    unshaded = true;
    ShaderMaterialComponent material;

    ~GPUParticlesRuntime() {
        if (buffer != kInvalidInstanceBuffer)
            if (GraphicsDevice* dev = RHI::device()) dev->destroyInstanceBuffer(buffer);
    }
};

namespace GPUParticles {
namespace {

constexpr const char* kShaderPath = "builtin:gpu_particles.shader";
constexpr int kMaxAmount = 200000;

// Parçacığın sırası örneğin köşe renklerinde (RGB, 24 bit) taşınır; köşe
// aşaması onu okur, rengin kendisini zamandan hesaplar.
const char* const kSource = R"(shader_type canvas_item;

uniform vec4 p_time;    // saat, durdurulma anı (-1 = yayıyor), yaşam süresi, adet
uniform vec4 p_emit;    // şekil (0 nokta, 1 daire, 2 kutu), boyut x, boyut y, patlama
uniform vec4 p_dir;     // yön (rad), yayılım (rad), en az hız, en çok hız
uniform vec4 p_force;   // yerçekimi x, y, sönüm, tek tur
uniform vec4 p_size;    // başlangıç boyutu, bitiş boyutu, rastgele pay, tohum
uniform vec4 p_spin;    // en az dönüş, en çok dönüş (rad/sn), hıza hizala, en-boy
uniform vec4 p_color0;  // doğum rengi
uniform vec4 p_color1;  // ölüm rengi

uint pHash(uint x) {
    x ^= x >> 16u;
    x *= 0x7feb352du;
    x ^= x >> 15u;
    x *= 0x846ca68bu;
    x ^= x >> 16u;
    return x;
}

float pRand(uint seed, uint k) {
    return float(pHash(seed + k * 0x9e3779b9u) & 0x00ffffffu) / 16777216.0;
}

void vertex() {
    float fi = floor(COLOR.r * 255.0 + 0.5) + floor(COLOR.g * 255.0 + 0.5) * 256.0 +
               floor(COLOR.b * 255.0 + 0.5) * 65536.0;
    float life = max(p_time.z, 0.001);
    float amount = max(p_time.w, 1.0);
    // Doğuşlar yaşam süresine yayılır (patlama 1 ise hepsi aynı anda).
    float offset = fi / amount * life * (1.0 - p_emit.w);
    float local = p_time.x - offset;
    float cycle = floor(local / life);
    float age = local - cycle * life;
    float spawn = p_time.x - age;
    bool alive = local >= 0.0 && (p_force.w < 0.5 || cycle < 0.5) &&
                 (p_time.y < 0.0 || spawn <= p_time.y);

    uint seed = pHash(uint(fi) * 747796405u + uint(max(cycle, 0.0)) * 2891336453u +
                      uint(p_size.w) * 1664525u);
    float t = age / life;

    vec2 origin = vec2(0.0);
    if (p_emit.x > 1.5) {
        origin = (vec2(pRand(seed, 2u), pRand(seed, 3u)) * 2.0 - 1.0) * p_emit.yz;
    } else if (p_emit.x > 0.5) {
        float a = pRand(seed, 2u) * TAU;
        origin = vec2(cos(a), sin(a)) * sqrt(pRand(seed, 3u)) * p_emit.y;
    }
    float angle = p_dir.x + (pRand(seed, 0u) * 2.0 - 1.0) * p_dir.y;
    vec2 v0 = vec2(cos(angle), sin(angle)) * mix(p_dir.z, p_dir.w, pRand(seed, 1u));
    vec2 g = p_force.xy;
    float k = p_force.z;
    vec2 pos;
    vec2 vel;
    if (k > 0.0001) {
        // Doğrusal sürtünme: dv/dt = g - k v
        float e = exp(-k * age);
        vec2 drift = g / k;
        pos = drift * age + (v0 - drift) * (1.0 - e) / k;
        vel = drift + (v0 - drift) * e;
    } else {
        pos = v0 * age + 0.5 * g * age * age;
        vel = v0 + g * age;
    }

    float size = mix(p_size.x, p_size.y, t) * (1.0 - p_size.z * pRand(seed, 4u));
    float rot = 0.0;
    if (p_spin.z > 0.5) {
        rot = atan(vel.y, vel.x);
    } else if (abs(p_spin.x) + abs(p_spin.y) > 0.0) {
        rot = pRand(seed, 5u) * TAU + mix(p_spin.x, p_spin.y, pRand(seed, 6u)) * age;
    }
    vec2 cs = vec2(cos(rot), sin(rot));
    vec2 q = VERTEX * size * vec2(max(p_spin.w, 0.01), 1.0);
    VERTEX = origin + pos + vec2(q.x * cs.x - q.y * cs.y, q.x * cs.y + q.y * cs.x);
    COLOR = mix(p_color0, p_color1, t);
    if (!alive) {
        VERTEX = vec2(0.0);
        COLOR = vec4(0.0);
    }
}
)";

void ensureShader() {
    static bool registered = false;
    if (!registered) {
        ShaderLibrary::registerSource(kShaderPath, kSource);
        registered = true;
    }
}

// Varsayılan doku: kenara doğru yumuşayan daire.
unsigned int softCircle() {
    static unsigned int texture = 0;
    if (texture) return texture;
    constexpr int kSize = 64;
    std::vector<unsigned char> px(kSize * kSize * 4);
    for (int y = 0; y < kSize; ++y)
        for (int x = 0; x < kSize; ++x) {
            const float dx = (x + 0.5f) / kSize * 2.f - 1.f, dy = (y + 0.5f) / kSize * 2.f - 1.f;
            const float d = std::sqrt(dx * dx + dy * dy);
            const float a = std::clamp(1.f - d, 0.f, 1.f);
            unsigned char* p = &px[(y * kSize + x) * 4];
            p[0] = p[1] = p[2] = 255;
            p[3] = static_cast<unsigned char>(std::round(std::pow(a, 1.6f) * 255.f));
        }
    texture = Renderer2D::createTexture(px.data(), kSize, kSize, 4, TextureFilter::Linear);
    return texture;
}

GPUParticlesRuntime& runtimeOf(GPUParticlesComponent& p) {
    if (!p.runtime) {
        p.runtime = std::make_shared<GPUParticlesRuntime>();
        p.runtime->material.setShader(kShaderPath);
    }
    return *p.runtime;
}

// Tampon: parçacık başına bir birim quad; sıra renklerde.
bool ensureBuffer(GPUParticlesRuntime& rt, int amount, bool unshaded) {
    GraphicsDevice* dev = RHI::device();
    if (!dev) return false;
    if (rt.buffer != kInvalidInstanceBuffer && rt.amount == amount && rt.unshaded == unshaded) return true;
    std::vector<QuadInstance> quads(static_cast<size_t>(amount));
    const float code = packTexCode(0, -1, unshaded);
    for (int i = 0; i < amount; ++i) {
        QuadInstance& q = quads[static_cast<size_t>(i)];
        q.center = { 0.f, 0.f, 0.f };
        q.texIndex = code;
        q.axes = { 1.f, 0.f, 0.f, 1.f };
        q.uvRect = { 0.f, 0.f, 1.f, 1.f };
        const std::uint32_t index = static_cast<std::uint32_t>(i) & 0xFFFFFFu;
        const std::uint32_t rgba = index | 0xFF000000u;   // R = düşük bayt, B = yüksek
        q.colors[0] = q.colors[1] = q.colors[2] = q.colors[3] = rgba;
    }
    if (rt.buffer != kInvalidInstanceBuffer) dev->destroyInstanceBuffer(rt.buffer);
    rt.buffer = dev->createInstanceBuffer(quads.data(), quads.size());
    rt.amount = rt.buffer != kInvalidInstanceBuffer ? amount : 0;
    rt.unshaded = unshaded;
    return rt.buffer != kInvalidInstanceBuffer;
}

}  // namespace

const char* shaderSource() { return kSource; }

float reach(const GPUParticlesComponent& p) {
    const float life = std::max(p.lifetime, 0.f);
    const float speed = std::max(std::abs(p.speedMin), std::abs(p.speedMax));
    const float g = glm::length(p.gravity);
    const float travel = p.damping > 0.0001f ? speed / p.damping + g / p.damping * life
                                             : speed * life + 0.5f * g * life * life;
    const float shape = p.shape == GPUParticlesComponent::Shape::Point ? 0.f
                      : (p.shape == GPUParticlesComponent::Shape::Circle ? p.extents.x
                                                                         : glm::length(p.extents));
    return travel + shape + std::max(p.sizeStart, p.sizeEnd) * std::max(1.f, p.aspect);
}

void update(Scene& scene, float dt, bool onlyPreview) {
    auto& reg = scene.getRegistry();
    reg.view<GPUParticlesComponent>().each([&](entt::entity e, GPUParticlesComponent& p) {
        if (onlyPreview && !p.preview) return;
        if (!onlyPreview && reg.any_of<DisabledTag, FrozenTag>(e)) return;   // kapalı/donuk: saat durur
        if (!p.started) {
            p.started = true;
            p.time = std::max(0.f, p.preprocess);
        }
        // Kapanınca yeni doğuş olmaz, yaşayanlar ömrünü tamamlar; yeniden
        // açılınca akış baştan başlar.
        if (!p.emitting && p.stopTime < 0.f) p.stopTime = p.time;
        if (p.emitting && p.stopTime >= 0.f) { p.time = 0.f; p.stopTime = -1.f; }
        p.time += dt * p.speedScale;
        // Sürekli akışta saat ömrün katlarında sarılır (float hassasiyeti).
        const float period = std::max(p.lifetime, 0.001f) * 4096.f;
        if (!p.oneShot && p.stopTime < 0.f && p.time > period) p.time = std::fmod(p.time, period);
    });
}

void renderLayer(entt::registry& reg, int layer) {
    auto view = reg.view<TransformComponent, GPUParticlesComponent>();
    if (view.begin() == view.end()) return;
    ensureShader();
    for (entt::entity e : view) {
        auto& p = view.get<GPUParticlesComponent>(e);
        if (p.layer != layer || p.amount <= 0 || p.lifetime <= 0.f || reg.all_of<HiddenTag>(e)) continue;
        // Durdurulmuş ve bütün parçacıkları ölmüş yayıcı çizilmez.
        if (p.stopTime >= 0.f && p.time - p.stopTime > p.lifetime) continue;

        const Hierarchy::World w = Hierarchy::world(reg, e);
        const float scale = std::max(glm::length(w.axisX), glm::length(w.axisY));
        const float r = reach(p) * scale;
        if (!Renderer2D::isQuadVisible(w.position, { r * 2.f, r * 2.f })) continue;

        GPUParticlesRuntime& rt = runtimeOf(p);
        const int amount = std::clamp(p.amount, 1, kMaxAmount);
        if (!ensureBuffer(rt, amount, p.unshaded)) continue;

        ShaderMaterialComponent& m = rt.material;
        constexpr float kDeg = 0.01745329252f;
        m.params["p_time"]   = { p.time, p.stopTime, p.lifetime, static_cast<float>(amount) };
        m.params["p_emit"]   = { static_cast<float>(p.shape), p.extents.x, p.extents.y,
                                 std::clamp(p.explosiveness, 0.f, 1.f) };
        m.params["p_dir"]    = { p.direction * kDeg, p.spread * kDeg, p.speedMin, p.speedMax };
        m.params["p_force"]  = { p.gravity.x, p.gravity.y, std::max(0.f, p.damping), p.oneShot ? 1.f : 0.f };
        m.params["p_size"]   = { p.sizeStart, p.sizeEnd, std::clamp(p.sizeRandom, 0.f, 1.f),
                                 static_cast<float>(p.seed & 0xFFFFFF) };
        m.params["p_spin"]   = { p.spinMin * kDeg, p.spinMax * kDeg, p.alignToVelocity ? 1.f : 0.f,
                                 std::max(0.01f, p.aspect) };
        m.params["p_color0"] = p.colorStart;
        m.params["p_color1"] = p.colorEnd;
        ++m.revision;
        const ShaderLibrary::Resolved* resolved = ShaderLibrary::resolve(m);
        if (!resolved) continue;   // derleyici yoksa (ya da cihaz yoksa) çizilmez

        unsigned int texture = p.textureID;
        // Koddan eklenen yayıcının dokusu: varlık önbelleğinden (paylaşılır, sahne
        // değişince bırakılır; açılamayan dosya her karede yeniden okunmaz).
        if (texture == 0 && !p.texturePath.empty()) texture = p.textureID = AssetManager::loadTexture(p.texturePath);
        if (texture == 0) texture = softCircle();

        glm::mat4 model(1.f);
        model[0] = glm::vec4(w.axisX, 0.f, 0.f);
        model[1] = glm::vec4(w.axisY, 0.f, 0.f);
        model[3] = glm::vec4(w.position, w.z, 1.f);
        Renderer2D::setShader(&resolved->state);
        Renderer2D::setBlendMode(p.blend);
        Renderer2D::drawRetained(rt.buffer, 0, static_cast<size_t>(amount), texture, 0, model);
        Renderer2D::setShader(nullptr);
        Renderer2D::setBlendMode(BlendMode::Mix);
    }
}

}  // namespace GPUParticles
