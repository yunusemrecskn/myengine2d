#include "RHI/MetalDevice.h"
#include "Core/Log.h"

#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

#include <SDL2/SDL.h>
#include <SDL2/SDL_metal.h>

#include <glm/glm.hpp>
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstring>
#include <string>
#include <vector>

// ══════════════════════════════════════════════════════════════════════════════
//  Metal batch shader'ı (runtime derlenir — çevrimdışı metal derleyicisi gerekmez)
//
//  Quad başına TEK instance (QuadInstance, 64 bayt) okunur; dört köşeyi vertex
//  shader üretir. Instance düzeni pipeline'daki MTLVertexDescriptor ile
//  tanımlanır (bkz. pipelineFor) ve RHITypes.h'deki static_assert'lerle
//  kilitlidir. Renkler UChar4Normalized ile DONANIMDA normalize edilir;
//  GL (GL_UNSIGNED_BYTE normalized) ve Vulkan (R8G8B8A8_UNORM) ile aynı sonuç.
//
//  Fragment aşaması yarım hassasiyetle (half) çalışır: Apple GPU'ları half
//  işlemleri iki kat hızlı yürütür ve daha az yazmaç kullanır; dolgu ağırlıklı
//  (overdraw) sahnelerde kare süresi ~%10 kısalır. 8 bitlik hedefte sonuç
//  GL/Vulkan'dan en fazla 1/255 ayrılabilir (tools/rhi_parity.sh toleransı).
//  UV'ler tam hassasiyette kalır (büyük atlaslarda örnekleme kaymasın).
//
//  İki backend farkı burada kapatılır:
//   • Derinlik: GL clip-space z ∈ [-w, w], Metal'de [0, w] → z = (z + w) * 0.5
//   • Y ekseni: Metal doku satır 0'ı NDC y=+1'e yazar, GL ise y=-1'e. Offscreen
//     hedeflerde u_FlipY = -1 ile GL'in satır düzeni birebir taklit edilir;
//     böylece editör viewport'u her backend'de aynı UV'lerle gösterilir.
// ══════════════════════════════════════════════════════════════════════════════
static NSString* const kMetalShaderSource = @R"MSL(
#include <metal_stdlib>
using namespace metal;

struct InstanceIn {
    float3 center   [[attribute(0)]];
    float  texIndex [[attribute(1)]];
    float4 axes     [[attribute(2)]];   // xy = X ekseni·genişlik, zw = Y ekseni·yükseklik
    float4 uvRect   [[attribute(3)]];   // xy = uvOffset, zw = uvSize
    float4 color0   [[attribute(4)]];   // BL
    float4 color1   [[attribute(5)]];   // BR
    float4 color2   [[attribute(6)]];   // TR
    float4 color3   [[attribute(7)]];   // TL
};

// Köşe yerel konumu — index buffer 0,1,2, 2,3,0 → vid = BL, BR, TR, TL
constant float2 kLocal[4] = {
    float2(-0.5, -0.5), float2(0.5, -0.5), float2(0.5, 0.5), float2(-0.5, 0.5)
};

struct Uniforms {
    float4x4 viewProjection;
    float    flipY;
};

struct VSOut {
    float4 position [[position]];
    half4  color;
    float2 uv;
    float2 worldPos;                 // aydınlatma: piksel dünya konumu
    float4 axes     [[flat]];        // normal map: yerel X/Y'nin dünya yönleri
    uint   texCode  [[flat]];        // RHITypes.h, packTexCode
};

// Aydınlatma bloğu — RHITypes.h'deki LightingUniforms ile birebir.
struct Lighting {
    float4 ambient;      // rgb = ortam ışığı, a = 1 → aydınlatma açık
    float4 info;         // x = ışık sayısı, y = gölge açı kutusu, z = gölge satırı
    float4 lights[96];   // ışık başına 3 (en çok 32 ışık): konum/yarıçap/yükseklik, renk/zayıflama, gölge
};

vertex VSOut vs_batch(InstanceIn         in  [[stage_in]],
                      uint               vid [[vertex_id]],
                      constant Uniforms& u   [[buffer(1)]]) {
    const float2 local = kLocal[vid & 3u];
    const float2 xy = in.center.xy + in.axes.xy * local.x + in.axes.zw * local.y;
    float4 clip = u.viewProjection * float4(xy, in.center.z, 1.0);
    clip.y *= u.flipY;
    clip.z  = (clip.z + clip.w) * 0.5;   // GL [-w,w] → Metal [0,w]

    const float4 colors[4] = { in.color0, in.color1, in.color2, in.color3 };
    VSOut out;
    out.position = clip;
    out.color    = half4(colors[vid & 3u]);
    out.uv       = in.uvRect.xy + in.uvRect.zw * (local + 0.5);
    out.worldPos = xy;
    out.axes     = float4(in.axes.xy / max(length(in.axes.xy), 1e-6) * (in.uvRect.z < 0.0 ? -1.0 : 1.0),
                          in.axes.zw / max(length(in.axes.zw), 1e-6) * (in.uvRect.w < 0.0 ? -1.0 : 1.0));
    out.texCode  = uint(in.texIndex + 0.5);
    return out;
}

// Mesh (üçgen listesi): köşeler hazır; çıkışlar vs_batch ile aynı (fs_batch ortak).
struct MeshIn {
    float3 position [[attribute(0)]];
    float  texCode  [[attribute(1)]];
    float2 uv       [[attribute(2)]];
    float4 color    [[attribute(3)]];
};

vertex VSOut vs_mesh(MeshIn in [[stage_in]], constant Uniforms& u [[buffer(1)]]) {
    float4 clip = u.viewProjection * float4(in.position, 1.0);
    clip.y *= u.flipY;
    clip.z  = (clip.z + clip.w) * 0.5;
    VSOut out;
    out.position = clip;
    out.color    = half4(in.color);
    out.uv       = in.uv;
    out.worldPos = in.position.xy;
    out.axes     = float4(1.0, 0.0, 0.0, 1.0);
    out.texCode  = uint(in.texCode + 0.5);
    return out;
}

// ── Kullanıcı shader'ları (ShaderCompiler → SPIRV-Cross MSL) ─────────────────
// Fragment girişleri SPIRV-Cross'un adlandırmasıyla eşleşmelidir: konum N →
// [[user(locnN)]], tipler GLSL'deki gibi tam hassasiyet (Renderer/ShaderCompiler.cpp,
// kPrelude). Hesap vs_batch / vs_mesh ile aynıdır.
struct VSOutCustom {
    float4 position  [[position]];
    float4 vColor    [[user(locn0)]];
    float2 vUV       [[user(locn1)]];
    int    vTexCode  [[user(locn2)]];
    float2 vWorldPos [[user(locn3)]];
    float4 vAxes     [[user(locn4), flat]];
    float2 vScreenUV [[user(locn5)]];   // SCREEN_UV (GL kuralı, çevirmeden önce)
};

vertex VSOutCustom vs_batch_custom(InstanceIn         in  [[stage_in]],
                                   uint               vid [[vertex_id]],
                                   constant Uniforms& u   [[buffer(1)]]) {
    const float2 local = kLocal[vid & 3u];
    const float2 xy = in.center.xy + in.axes.xy * local.x + in.axes.zw * local.y;
    float4 clip = u.viewProjection * float4(xy, in.center.z, 1.0);
    VSOutCustom out;
    out.vScreenUV = clip.xy / clip.w * 0.5 + 0.5;
    clip.y *= u.flipY;
    clip.z  = (clip.z + clip.w) * 0.5;
    const float4 colors[4] = { in.color0, in.color1, in.color2, in.color3 };
    out.position  = clip;
    out.vColor    = colors[vid & 3u];
    out.vUV       = in.uvRect.xy + in.uvRect.zw * (local + 0.5);
    out.vWorldPos = xy;
    out.vAxes     = float4(in.axes.xy / max(length(in.axes.xy), 1e-6) * (in.uvRect.z < 0.0 ? -1.0 : 1.0),
                           in.axes.zw / max(length(in.axes.zw), 1e-6) * (in.uvRect.w < 0.0 ? -1.0 : 1.0));
    out.vTexCode  = int(in.texIndex + 0.5);
    return out;
}

vertex VSOutCustom vs_mesh_custom(MeshIn in [[stage_in]], constant Uniforms& u [[buffer(1)]]) {
    float4 clip = u.viewProjection * float4(in.position, 1.0);
    VSOutCustom out;
    out.vScreenUV = clip.xy / clip.w * 0.5 + 0.5;
    clip.y *= u.flipY;
    clip.z  = (clip.z + clip.w) * 0.5;
    out.position  = clip;
    out.vColor    = in.color;
    out.vUV       = in.uv;
    out.vWorldPos = in.position.xy;
    out.vAxes     = float4(1.0, 0.0, 0.0, 1.0);
    out.vTexCode  = int(in.texCode + 0.5);
    return out;
}

// Kutupsal gölge haritası (yuva 15): 5 örnekli yumuşatma (PCF).
static float shadowFactor(texture2d<half> shadowMap, sampler smp, constant Lighting& L,
                          float row, float2 d, float dist, float soft) {
    const float u = atan2(d.y, d.x) * 0.15915494 + 0.5;
    const float v = (row + 0.5) / max(L.info.z, 1.0);
    float lit = 0.0;
    for (int k = -2; k <= 2; ++k) {
        const float uu = fract(u + float(k) * soft / L.info.y);
        const float2 enc = float2(shadowMap.sample(smp, float2(uu, v)).rg);
        const float occ = (round(enc.r * 255.0) * 256.0 + round(enc.g * 255.0)) / 65535.0;
        lit += dist <= occ + 0.004 ? 1.0 : 0.0;
    }
    return lit * 0.2;
}

fragment half4 fs_batch(VSOut in [[stage_in]],
                        array<texture2d<half>, 16> textures [[texture(0)]],
                        array<sampler, 16>         samplers [[sampler(0)]],
                        constant Lighting&         L        [[buffer(0)]]) {
    const uint slot     = in.texCode & 15u;
    const int  nslot    = int((in.texCode >> 4) & 31u) - 1;
    const bool unshaded = (in.texCode & 512u) != 0u;
    half4 texColor = textures[slot].sample(samplers[slot], in.uv);
    // Mesafe alanlı yazı (SDF, bit 1024): kenar bir piksel genişliğinde yumuşar;
    // genişlik tam hassasiyetli UV türevinden (GL/Vulkan ile aynı formül).
    const float2 uvStep = fwidth(in.uv);
    if ((in.texCode & 1024u) != 0u) {
        const float2 size = float2(textures[slot].get_width(), textures[slot].get_height());
        const float w = max(length(uvStep * size) * 0.0697, 1e-4);
        texColor = half4(1.0h, 1.0h, 1.0h, half(smoothstep(0.5 - w, 0.5 + w, float(texColor.a))));
    }
    half4 c = texColor * in.color;

    if (L.ambient.a > 0.5 && !unshaded) {
        float3 n = float3(0.0, 0.0, 1.0);
        const bool normalMapped = nslot >= 0;
        if (normalMapped) {
            const float3 t = float3(textures[nslot].sample(samplers[nslot], in.uv).rgb) * 2.0 - 1.0;
            n = normalize(float3(in.axes.xy * t.x + in.axes.zw * t.y, t.z));
        }
        float3 light = L.ambient.rgb;
        const int count = int(L.info.x);
        for (int i = 0; i < count; ++i) {
            const float4 pr = L.lights[i * 3];
            const float4 cf = L.lights[i * 3 + 1];
            const float4 sh = L.lights[i * 3 + 2];
            const float2 d = in.worldPos - pr.xy;
            const float dist = length(d) / pr.z;
            if (dist >= 1.0) continue;
            float att = pow(1.0 - dist, cf.w);
            if (normalMapped) att *= max(dot(n, normalize(float3(-d, pr.w))), 0.0);
            if (sh.x >= 0.0) att *= shadowFactor(textures[15], samplers[15], L, sh.x, d, dist, sh.y);
            light += cf.rgb * att;
        }
        // Işık 1'i aşabilir: çarpım tam hassasiyette (yarım hassasiyette hata
        // büyür, GL/Vulkan'dan 1/255'ten fazla ayrılırdı).
        const float4 lit = float4(texColor) * float4(in.color);
        c = half4(float4(lit.rgb * light, lit.a));
    }
    // Ön-çarpılmış çıktı: karışım modları (RHITypes.h, BlendMode) buna göre.
    return half4(c.rgb * c.a, c.a);
}

// ── Tam ekran (post-processing) geçişi — shaders/post.* ile birebir aynı ─────
struct PostUniforms {
    float4 params[4];
    float  pass;
    float  flipY;
    float2 _pad;
};

struct PostOut {
    float4 position [[position]];
    float2 uv;
};

vertex PostOut vs_post(uint vid [[vertex_id]], constant PostUniforms& u [[buffer(0)]]) {
    const float2 pos = float2(float((vid << 1) & 2u), float(vid & 2u)) * 2.0 - 1.0;
    PostOut o;
    o.uv = pos * 0.5 + 0.5;
    o.position = float4(pos.x, pos.y * u.flipY, 0.0, 1.0);
    return o;
}

fragment float4 fs_post(PostOut in [[stage_in]],
                        constant PostUniforms& u [[buffer(0)]],
                        texture2d<float> tex0 [[texture(0)]],
                        texture2d<float> tex1 [[texture(1)]],
                        sampler s0 [[sampler(0)]],
                        sampler s1 [[sampler(1)]]) {
    const int pass = int(u.pass + 0.5);
    const float2 uv = in.uv;
    const float4 p0 = u.params[0];

    if (pass == 1) {
        const float2 t = p0.xy * 0.5;
        float3 c = tex0.sample(s0, uv + float2(-t.x, -t.y)).rgb + tex0.sample(s0, uv + float2(t.x, -t.y)).rgb +
                   tex0.sample(s0, uv + float2(-t.x,  t.y)).rgb + tex0.sample(s0, uv + float2(t.x,  t.y)).rgb;
        c *= 0.25;
        const float br = max(c.r, max(c.g, c.b));
        const float knee = max(p0.w, 1e-4);
        float soft = clamp(br - p0.z + knee, 0.0, 2.0 * knee);
        soft = soft * soft / (4.0 * knee + 1e-5);
        const float contrib = max(soft, br - p0.z) / max(br, 1e-5);
        return float4(c * contrib, 1.0);
    }
    if (pass == 2) {
        const float2 h = p0.xy * 0.5;
        float3 s = tex0.sample(s0, uv).rgb * 4.0;
        s += tex0.sample(s0, uv - h).rgb;
        s += tex0.sample(s0, uv + h).rgb;
        s += tex0.sample(s0, uv + float2(h.x, -h.y)).rgb;
        s += tex0.sample(s0, uv - float2(h.x, -h.y)).rgb;
        return float4(s * 0.125, 1.0);
    }
    if (pass == 3) {
        const float2 h = p0.xy * 0.5 * p0.z;
        float3 s = tex0.sample(s0, uv + float2(-2.0 * h.x, 0.0)).rgb;
        s += tex0.sample(s0, uv + float2(-h.x,  h.y)).rgb * 2.0;
        s += tex0.sample(s0, uv + float2(0.0,  2.0 * h.y)).rgb;
        s += tex0.sample(s0, uv + float2( h.x,  h.y)).rgb * 2.0;
        s += tex0.sample(s0, uv + float2( 2.0 * h.x, 0.0)).rgb;
        s += tex0.sample(s0, uv + float2( h.x, -h.y)).rgb * 2.0;
        s += tex0.sample(s0, uv + float2(0.0, -2.0 * h.y)).rgb;
        s += tex0.sample(s0, uv + float2(-h.x, -h.y)).rgb * 2.0;
        return float4(s / 12.0, 1.0);
    }
    if (pass == 4) {
        float3 c = tex0.sample(s0, uv).rgb;
        if (p0.y > 0.5) c += tex1.sample(s1, uv).rgb * p0.x;
        const float4 p1 = u.params[1];
        const float4 p2 = u.params[2];
        const float4 p3 = u.params[3];
        if (p1.w > 0.5) {
            c *= p1.x;
            c = (c - 0.5) * p1.y + 0.5;
            const float l = dot(c, float3(0.2126, 0.7152, 0.0722));
            c = mix(float3(l), c, p1.z);
            c *= p2.rgb;
        }
        if (p3.w > 0.5) {
            const float2 aspect = float2(p2.w, 1.0);
            const float d = length((uv - 0.5) * 2.0 * aspect) / length(aspect);
            const float v = smoothstep(clamp(1.0 - p0.w, 0.0, 0.99), 1.0, d);
            c = mix(c, p3.rgb, v * p0.z);
        }
        return float4(max(c, float3(0.0)), 1.0);
    }
    return tex0.sample(s0, uv);
}
)MSL";

namespace {

constexpr NSUInteger kMaxFramesInFlight = 3;

// Instance arenasının parça boyutu: dört dolu batch sığar. Bir kare daha
// fazlasına ihtiyaç duyarsa arena yeni parça ekleyerek büyür (küçülmez).
constexpr NSUInteger kArenaChunkBytes =
    static_cast<NSUInteger>(4 * RHI::kMaxInstanceBytesPerBatch);
// Batch'lerin arena içindeki başlangıç hizası (setVertexBuffer ofseti).
constexpr NSUInteger kArenaAlignment = 256;

struct MetalUniforms {
    glm::mat4 viewProjection;
    float     flipY;
    float     _pad[3];
};
using PostUniforms = ::PostUniforms;   // RHITypes.h (shader'larla aynı düzen)

// BlendMode → Metal karışım durumu (kaynak ön-çarpılmış). GL ve Vulkan
// backend'lerindeki tablolarla birebir aynıdır.
void applyBlend(MTLRenderPipelineColorAttachmentDescriptor* att, BlendMode mode) {
    att.blendingEnabled     = YES;
    att.rgbBlendOperation   = MTLBlendOperationAdd;
    att.alphaBlendOperation = MTLBlendOperationAdd;
    switch (mode) {
    case BlendMode::Add:
        att.sourceRGBBlendFactor        = MTLBlendFactorOne;
        att.destinationRGBBlendFactor   = MTLBlendFactorOne;
        att.sourceAlphaBlendFactor      = MTLBlendFactorOne;
        att.destinationAlphaBlendFactor = MTLBlendFactorOne;
        break;
    case BlendMode::Subtract:
        att.rgbBlendOperation           = MTLBlendOperationReverseSubtract;
        att.sourceRGBBlendFactor        = MTLBlendFactorOne;
        att.destinationRGBBlendFactor   = MTLBlendFactorOne;
        att.sourceAlphaBlendFactor      = MTLBlendFactorZero;
        att.destinationAlphaBlendFactor = MTLBlendFactorOne;
        break;
    case BlendMode::Multiply:
        att.sourceRGBBlendFactor        = MTLBlendFactorDestinationColor;
        att.destinationRGBBlendFactor   = MTLBlendFactorOneMinusSourceAlpha;
        att.sourceAlphaBlendFactor      = MTLBlendFactorZero;
        att.destinationAlphaBlendFactor = MTLBlendFactorOne;
        break;
    case BlendMode::Mix:
    default:
        att.sourceRGBBlendFactor        = MTLBlendFactorOne;
        att.destinationRGBBlendFactor   = MTLBlendFactorOneMinusSourceAlpha;
        att.sourceAlphaBlendFactor      = MTLBlendFactorOne;
        att.destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
        break;
    }
}

MTLSamplerAddressMode addressFor(TextureWrap wrap) {
    switch (wrap) {
    case TextureWrap::Repeat: return MTLSamplerAddressModeRepeat;
    case TextureWrap::Mirror: return MTLSamplerAddressModeMirrorRepeat;
    default:                  return MTLSamplerAddressModeClampToEdge;
    }
}

}  // namespace

// ══════════════════════════════════════════════════════════════════════════════
class MetalDevice final : public GraphicsDevice {
public:
    ~MetalDevice() override { shutdown(); }

    RenderBackend backend() const override { return RenderBackend::Metal; }
    const char*   deviceName() const override { return m_deviceName.c_str(); }

    bool init(SDL_Window* window, bool vsync) override;
    void shutdown() override;
    void onResize(int drawableWidth, int drawableHeight) override;

    bool beginFrame() override;
    void endFrame() override;

    void bindRenderTarget(RenderTargetHandle target) override;
    void clear(float r, float g, float b, float a) override;
    void cancelPendingClear() override { if (!m_encoder) m_pendingClear = false; }
    void setViewport(int x, int y, int width, int height) override;
    void setScissor(int x, int y, int width, int height) override;
    void clearScissor() override;

    TextureHandle createTexture(const TextureDesc& desc) override;
    bool          replaceTexture(TextureHandle texture, const TextureDesc& desc) override;
    void          destroyTexture(TextureHandle texture) override;
    void          updateTexture(TextureHandle texture, const void* rgbaPixels) override;
    bool          getTextureSize(TextureHandle texture, int& w, int& h) const override;

    RenderTargetHandle createRenderTarget(int width, int height,
                                          RenderTargetFormat format) override;
    RenderTargetHandle currentRenderTarget() const override { return m_currentTarget; }
    bool targetSize(RenderTargetHandle target, int& width, int& height) const override {
        if (target == kDefaultRenderTarget) {
            width = m_drawableWidth;
            height = m_drawableHeight;
            return width > 0 && height > 0;
        }
        const size_t index = target - 1;
        if (index >= m_targets.size() || !m_targets[index].inUse) return false;
        width = m_targets[index].width;
        height = m_targets[index].height;
        return true;
    }
    void               destroyRenderTarget(RenderTargetHandle target) override;
    TextureHandle      renderTargetTexture(RenderTargetHandle target) const override;
    bool               readRenderTarget(RenderTargetHandle target,
                                        std::vector<unsigned char>& outRGBA,
                                        int& outWidth, int& outHeight) override;
    // Yakalama için sonraki yüzeyler okunabilir (framebufferOnly = NO) istenir;
    // yakalama bitince katman yeniden yalnız-çizim moduna döner.
    void               requestBackbufferCapture() override {
        m_captureRequested = true;
        if (m_layer) m_layer.framebufferOnly = NO;
    }
    bool               fetchCapture(std::vector<unsigned char>& outRGBA,
                                    int& outWidth, int& outHeight) override;

    void submitBatch(const BatchDrawDesc& desc) override;
    void submitMesh(const MeshDrawDesc& desc) override;

    InstanceBufferHandle createInstanceBuffer(const QuadInstance* data, size_t count) override;
    void updateInstanceBuffer(InstanceBufferHandle buffer, const QuadInstance* data,
                              size_t count) override;
    void destroyInstanceBuffer(InstanceBufferHandle buffer) override;
    void submitRetained(const RetainedDrawDesc& desc) override;
    ShaderHandle createShader(const ShaderDesc& desc, std::string& error) override;
    void         destroyShader(ShaderHandle shader) override;
    void drawFullscreen(const FullscreenDesc& desc) override;
    double drawableWaitMs() const override { return m_drawableWaitMs; }
    float lastGpuFrameMs() const override { return m_gpuFrameMs.load(std::memory_order_relaxed); }

    NativeDeviceInfo nativeInfo() const override;
    bool           beginNativePass(NativePass& out) override;
    void           nativeStateChanged() override { resetBindingCache(); }
    bool           nativeTexture(TextureHandle texture, NativeTexture& out) const override;

private:
    struct TextureEntry {
        id<MTLTexture>      texture = nil;
        id<MTLSamplerState> sampler = nil;
        TextureFilter       filter  = TextureFilter::LinearMipmap;   // oluşturulurkenki
        bool                mips    = false;
        bool                inUse   = false;
    };
    struct TargetEntry {
        TextureHandle  color  = kInvalidTexture;
        MTLPixelFormat format = MTLPixelFormatRGBA8Unorm;
        int  width  = 0;
        int  height = 0;
        bool inUse  = false;
    };

    // Pencerenin çizim yüzeyini (drawable) ilk gerçekten gerektiği anda alır.
    // nextDrawable, pencere sunucusu bir yüzey bırakana kadar CPU'yu bekletir;
    // karenin başında değil de ilk ekran çiziminde almak, o ana kadarki CPU
    // işinin (sahne hazırlığı, offscreen hedefler) bu bekleyişle örtüşmesini
    // sağlar (Apple: "acquire the drawable as late as possible").
    bool acquireDrawable();
    // Tembel render pass: gerçek encoder ilk clear/draw çağrısında açılır.
    void ensureEncoder();
    void endEncoder();
    void flushPendingClear();
    // Encoder'a en son bağlanan durumu unutur (yeni encoder, ImGui çizimi).
    void resetBindingCache();

    id<MTLTexture>            targetTexture(RenderTargetHandle target) const;
    MTLPixelFormat            targetPixelFormat(RenderTargetHandle target) const;
    // Batch pipeline'ı; shader ≠ 0 → kullanıcı shader'ının fragment'ı.
    id<MTLRenderPipelineState> pipelineFor(MTLPixelFormat format, BlendMode blend,
                                           ShaderHandle shader = kDefaultShader);
    // Pipeline oluşturur (mesh: MeshVertex köşeleri, değilse QuadInstance).
    // vertex ≠ nil: kullanıcı shader'ının köşe aşaması (vertex()).
    id<MTLRenderPipelineState> buildPipeline(MTLPixelFormat format, BlendMode blend, bool mesh,
                                             id<MTLFunction> fragment, std::string* error,
                                             id<MTLFunction> vertex = nil);
    id<MTLRenderPipelineState> postPipelineFor(MTLPixelFormat format, bool additive);
    // Örnekleme kodu (≠ 0) için sampler durumu (önbellekli).
    id<MTLSamplerState>        samplerFor(const TextureEntry& entry, SamplerCode code);
    // Encoder'a pipeline, instance tamponu, uniform ve doku/sampler kümesini
    // bağlayıp quadCount instance çizer (batch ve kalıcı çizim ortak yolu).
    void drawInstances(id<MTLBuffer> buffer, NSUInteger offset, size_t quadCount,
                       const TextureHandle* textures, size_t textureCount,
                       const SamplerCode* samplers, BlendMode blend,
                       const glm::mat4& viewProjection,
                       const LightingUniforms* lighting, std::uint64_t lightingRevision,
                       ShaderHandle shader);
    // Pipeline, köşe tamponu (0), VP (1), aydınlatma ve doku/sampler kümesini
    // bağlar — çizim çağrısı çağıranındır (quad: instanced, mesh: indeksli).
    void bindDrawState(id<MTLRenderPipelineState> pso, id<MTLBuffer> vertexBuffer,
                       NSUInteger vertexOffset, const TextureHandle* textures,
                       size_t textureCount, const SamplerCode* samplers,
                       const glm::mat4& viewProjection,
                       const LightingUniforms* lighting, std::uint64_t lightingRevision,
                       bool customVertexStage = false);
    id<MTLRenderPipelineState> meshPipelineFor(MTLPixelFormat format, BlendMode blend,
                                               ShaderHandle shader = kDefaultShader);
    MTLRenderPassDescriptor*  passDescriptorFor(RenderTargetHandle target,
                                                bool useClear) const;
    // Bu karenin arenasından `bytes` kadar yer ayırır; buffer ve ofseti döner.
    void*                     allocInstances(size_t bytes, __strong id<MTLBuffer>& outBuffer,
                                             NSUInteger& outOffset);
    TextureHandle             storeTexture(id<MTLTexture> tex, id<MTLSamplerState> smp,
                                           TextureFilter filter, bool mips);
    // Geçerli tanıtıcının kaydı; yok ya da bayatsa (yuvası başka dokuya
    // verilmiş) nullptr.
    TextureEntry*             findTexture(TextureHandle handle);
    const TextureEntry*       findTexture(TextureHandle handle) const;

    SDL_Window*            m_window     = nullptr;
    SDL_MetalView          m_view       = nullptr;
    CAMetalLayer*          m_layer      = nil;
    id<MTLDevice>          m_device     = nil;
    id<MTLCommandQueue>    m_queue      = nil;
    id<MTLLibrary>         m_library    = nil;
    id<MTLBuffer>          m_indexBuffer = nil;
    dispatch_semaphore_t   m_frameSemaphore = nullptr;
    std::string            m_deviceName = "Metal";

    // Kare durumu
    id<MTLCommandBuffer>        m_commandBuffer = nil;
    id<CAMetalDrawable>         m_drawable      = nil;
    id<MTLRenderCommandEncoder> m_encoder       = nil;
    bool  m_frameActive     = false;
    bool  m_drawableTouched = false;   // bu kare backbuffer'a hiç yazıldı mı?
    bool  m_drawableFailed  = false;   // bu karede yüzey alınamadı (pencere gizli)
    bool  m_lastFrameNoDrawable = false;
    bool  m_pendingClear    = false;
    MTLClearColor m_clearColor = MTLClearColorMake(0, 0, 0, 1);

    RenderTargetHandle m_currentTarget = kDefaultRenderTarget;
    MTLViewport        m_viewport{};
    bool               m_viewportSet = false;
    MTLScissorRect     m_scissor{};
    bool               m_scissorSet = false;   // makas açık (setScissor)

    // Instance arenası — uçuştaki her kare yuvası için ayrı. Batch'ler büyük
    // paylaşımlı buffer parçalarından ofsetle alt tahsis edilir; yuva
    // beginFrame'de sıfırlanır. Semaphore, yuvanın önceki kullanıcısı olan
    // karenin GPU'da bittiğini garanti eder → okunan veri üzerine yazılmaz.
    struct FrameArena {
        std::vector<id<MTLBuffer>> chunks;
        size_t chunk  = 0;   // yazılan parça
        size_t offset = 0;   // o parçadaki yazma konumu
    };
    FrameArena m_arenas[kMaxFramesInFlight];
    NSUInteger m_frameIndex = 0;

    // Encoder bağlama önbelleği: aynı PSO/buffer/doku kümesi tekrar kurulmaz.
    // Encoder yenilenince ve ImGui aynı encoder'a çizdikten sonra sıfırlanır.
    // Dokular zayıf tutulur: encoder'a bağlanan kaynağı komut buffer'ı zaten
    // tutar, yani kare içinde adres yeniden kullanılamaz.
    id<MTLRenderPipelineState> m_boundPipeline = nil;
    id<MTLBuffer>              m_boundInstanceBuffer = nil;
    bool                       m_texturesBound = false;
    bool                       m_lightingBound = false;
    std::uint64_t              m_boundLightingKey = 0;
    __unsafe_unretained id<MTLTexture>      m_boundTextures[RHI::kMaxBatchTextures] = {};
    __unsafe_unretained id<MTLSamplerState> m_boundSamplers[RHI::kMaxBatchTextures] = {};

    std::vector<TextureEntry> m_textures;
    std::vector<std::uint16_t> m_textureGen;   // yuva nesli (RHI::packHandle)
    std::vector<TargetEntry>  m_targets;
    // Kalıcı instance tamponları: handle = index + 1; nil = boş yuva. Güncelleme
    // yeni MTLBuffer ayırır — eskisini uçuştaki komut buffer'ları tutar (ARC).
    struct RetainedBuffer {
        id<MTLBuffer> buffer = nil;
        size_t        count  = 0;
    };
    std::vector<RetainedBuffer> m_retained;
    struct PipelineEntry {
        MTLPixelFormat             format;
        BlendMode                  blend;
        ShaderHandle               shader;
        id<MTLRenderPipelineState> pso;
    };
    // Kullanıcı shader'ları: handle = index + 1; nil fragment = boş yuva.
    struct CustomShader {
        id<MTLLibrary>  library  = nil;
        id<MTLFunction> fragment = nil;
        // vertex() varsa: [0] quad, [1] mesh (SPIRV-Cross ayrı kaynak üretir).
        id<MTLLibrary>  vertexLibrary[2] = { nil, nil };
        id<MTLFunction> vertex[2]        = { nil, nil };
    };
    std::vector<CustomShader> m_shaders;
    id<MTLFunction> customFragment(ShaderHandle shader) const;
    id<MTLFunction> customVertex(ShaderHandle shader, bool mesh) const;
    std::vector<PipelineEntry> m_pipelines;
    struct PostPipelineEntry {
        MTLPixelFormat             format;
        bool                       additive;
        id<MTLRenderPipelineState> pso;
    };
    std::vector<PostPipelineEntry> m_postPipelines;
    std::vector<PipelineEntry>     m_meshPipelines;
    double m_drawableWaitMs = 0.0;   // nextDrawable beklemesi (artan sayaç)
    // Sampler durumları: (filtre 3 × kenar 3 × mipmap 2); nil = henüz yok.
    static constexpr size_t kSamplerSlots = 18;
    id<MTLSamplerState> m_samplers[kSamplerSlots] = {};

    int  m_drawableWidth  = 0;
    int  m_drawableHeight = 0;

    // Ekran görüntüsü. Sunulan drawable'ın dokusuna güçlü referans tutuyoruz:
    // endFrame'den sonra m_drawable bırakılır ama doku okunabilir kalmalıdır.
    std::atomic<float> m_gpuFrameMs{ -1.f };   // tamamlanma işleyicisi yazar

    bool m_captureRequested = false;
    id<MTLTexture> m_lastPresented = nil;
    std::vector<unsigned char> m_captureData;
    int  m_captureWidth = 0, m_captureHeight = 0;
};

// ══════════════════════════════════════════════════════════════════════════════
//  Yaşam döngüsü
// ══════════════════════════════════════════════════════════════════════════════
bool MetalDevice::init(SDL_Window* window, bool vsync) {
    @autoreleasepool {
        m_window = window;

        m_view = SDL_Metal_CreateView(window);
        if (!m_view) {
            LOG_ERROR("SDL_Metal_CreateView başarısız: " << SDL_GetError());
            return false;
        }
        m_layer = (__bridge CAMetalLayer*)SDL_Metal_GetLayer(m_view);
        if (!m_layer) {
            LOG_ERROR("CAMetalLayer alınamadı.");
            return false;
        }

        m_device = MTLCreateSystemDefaultDevice();
        if (!m_device) {
            LOG_ERROR("Metal cihazı bulunamadı.");
            return false;
        }

        m_layer.device = m_device;
        m_layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
        // Yalnız-çizim yüzeyi: Apple GPU'ları onu kayıpsız sıkıştırır; harmanlama
        // ağırlıklı (overdraw) sahnelerde bant genişliğini belirgin düşürür.
        // Ekran görüntüsü istenince geçici olarak kapatılır (bkz.
        // requestBackbufferCapture).
        m_layer.framebufferOnly = YES;
        // displaySyncEnabled = NO → vsync kapalı (present hemen döner).
        m_layer.displaySyncEnabled = vsync ? YES : NO;

        m_queue = [m_device newCommandQueue];
        if (!m_queue) {
            LOG_ERROR("Metal command queue oluşturulamadı.");
            return false;
        }

        NSError* error = nil;
        MTLCompileOptions* options = [MTLCompileOptions new];
        m_library = [m_device newLibraryWithSource:kMetalShaderSource
                                           options:options
                                             error:&error];
        if (!m_library) {
            LOG_ERROR("Metal shader derlenemedi: "
                      << (error ? error.localizedDescription.UTF8String : "?"));
            return false;
        }

        // Tek quad'ın index deseni (0,1,2, 2,3,0) — bütün instance'lar paylaşır.
        m_indexBuffer = [m_device newBufferWithBytes:RHI::kQuadIndices
                                              length:sizeof(RHI::kQuadIndices)
                                             options:MTLResourceStorageModeShared];

        m_frameSemaphore = dispatch_semaphore_create(kMaxFramesInFlight);

        SDL_Metal_GetDrawableSize(window, &m_drawableWidth, &m_drawableHeight);
        m_layer.drawableSize = CGSizeMake(m_drawableWidth, m_drawableHeight);

        m_deviceName = m_device.name.UTF8String;
        LOG_INFO("RHI: Metal — " << m_deviceName);
        return true;
    }
}

void MetalDevice::shutdown() {
    @autoreleasepool {
        endEncoder();
        // Kare ortasında kapanış: beginFrame'in aldığı yuva hiç gönderilmeyen
        // komut tamponu yüzünden geri verilmezdi ve aşağıdaki bekleme kilitlenirdi.
        if (m_frameActive) {
            m_commandBuffer = nil;
            m_drawable = nil;
            m_frameActive = false;
            if (m_frameSemaphore) dispatch_semaphore_signal(m_frameSemaphore);
        }

        // Uçuştaki kareler bitmeden kaynakları bırakma.
        if (m_frameSemaphore) {
            for (NSUInteger i = 0; i < kMaxFramesInFlight; ++i)
                dispatch_semaphore_wait(m_frameSemaphore, DISPATCH_TIME_FOREVER);
            for (NSUInteger i = 0; i < kMaxFramesInFlight; ++i)
                dispatch_semaphore_signal(m_frameSemaphore);
            m_frameSemaphore = nullptr;
        }

        m_textures.clear();
        m_textureGen.clear();
        m_targets.clear();
        m_retained.clear();
        m_pipelines.clear();
        m_postPipelines.clear();
        m_meshPipelines.clear();
        m_shaders.clear();
        for (NSUInteger i = 0; i < kSamplerSlots; ++i) m_samplers[i] = nil;
        for (FrameArena& arena : m_arenas) arena = FrameArena{};
        resetBindingCache();

        m_commandBuffer = nil;
        m_drawable      = nil;
        m_lastPresented = nil;
        m_indexBuffer   = nil;
        m_library       = nil;
        m_queue         = nil;
        m_device        = nil;
        m_layer         = nil;

        if (m_view) { SDL_Metal_DestroyView(m_view); m_view = nullptr; }
        m_window = nullptr;
    }
}

void MetalDevice::onResize(int drawableWidth, int drawableHeight) {
    m_drawableWidth  = drawableWidth;
    m_drawableHeight = drawableHeight;
    if (m_layer && drawableWidth > 0 && drawableHeight > 0)
        m_layer.drawableSize = CGSizeMake(drawableWidth, drawableHeight);
}

// ══════════════════════════════════════════════════════════════════════════════
//  Kare
// ══════════════════════════════════════════════════════════════════════════════
bool MetalDevice::beginFrame() {
    if (m_frameActive) return true;

    dispatch_semaphore_wait(m_frameSemaphore, DISPATCH_TIME_FOREVER);

    // Yüzey normalde ilk ekran çiziminde alınır (acquireDrawable). Önceki
    // karede alınamadıysa (pencere gizli/simge) burada denenir; yine yoksa
    // kare atlanır ve çağıran kısa bir süre bekler — boşa dönen döngü olmaz.
    m_drawable = nil;
    if (m_lastFrameNoDrawable) {
        m_drawable = [m_layer nextDrawable];
        if (!m_drawable) {
            dispatch_semaphore_signal(m_frameSemaphore);
            return false;
        }
    }

    m_commandBuffer   = [m_queue commandBuffer];
    m_frameActive     = true;
    m_drawableTouched = false;
    m_drawableFailed  = false;
    m_pendingClear    = false;
    m_currentTarget   = kDefaultRenderTarget;
    m_encoder         = nil;
    m_frameIndex      = (m_frameIndex + 1) % kMaxFramesInFlight;
    m_arenas[m_frameIndex].chunk  = 0;
    m_arenas[m_frameIndex].offset = 0;
    resetBindingCache();
    setViewport(0, 0, m_drawableWidth, m_drawableHeight);
    return true;
}

void MetalDevice::endFrame() {
    if (!m_frameActive) return;
    @autoreleasepool {
        // Bekleyen clear varsa uygula (hiç çizim yapılmamış olabilir).
        flushPendingClear();
        endEncoder();

        // Kare boyunca backbuffer'a hiç dokunulmadıysa drawable'ın içeriği
        // tanımsızdır; boş bir pass ile temizleyip öyle sunuyoruz.
        if (!m_drawableTouched && acquireDrawable()) {
            MTLRenderPassDescriptor* desc =
                passDescriptorFor(kDefaultRenderTarget, true);
            id<MTLRenderCommandEncoder> enc =
                [m_commandBuffer renderCommandEncoderWithDescriptor:desc];
            [enc endEncoding];
        }

        __block dispatch_semaphore_t sem = m_frameSemaphore;
        std::atomic<float>* gpuMs = &m_gpuFrameMs;
        [m_commandBuffer addCompletedHandler:^(id<MTLCommandBuffer> cb) {
            const CFTimeInterval start = cb.GPUStartTime, end = cb.GPUEndTime;
            if (end > start && start > 0.0)
                gpuMs->store(static_cast<float>((end - start) * 1000.0),
                             std::memory_order_relaxed);
            dispatch_semaphore_signal(sem);
        }];
        if (m_drawable) [m_commandBuffer presentDrawable:m_drawable];
        [m_commandBuffer commit];
        m_lastFrameNoDrawable = (m_drawable == nil);

        if (m_drawable) m_lastPresented = m_drawable.texture;

        // Yüzey istekten önce (yalnız-çizim modunda) alındıysa okunamaz:
        // istek sonraki kareye kalır.
        if (m_captureRequested && m_drawable && !m_drawable.texture.framebufferOnly) {
            m_captureRequested = false;
            // Yakalama için karenin GPU'da bitmesi gerekir.
            [m_commandBuffer waitUntilCompleted];
            if (!readRenderTarget(kDefaultRenderTarget, m_captureData,
                                  m_captureWidth, m_captureHeight))
                m_captureData.clear();
            m_layer.framebufferOnly = YES;
        }

        m_commandBuffer = nil;
        m_drawable      = nil;
        m_frameActive   = false;
    }
}

// ══════════════════════════════════════════════════════════════════════════════
//  Render pass yönetimi (tembel)
// ══════════════════════════════════════════════════════════════════════════════
MTLRenderPassDescriptor* MetalDevice::passDescriptorFor(RenderTargetHandle target,
                                                        bool useClear) const {
    MTLRenderPassDescriptor* desc = [MTLRenderPassDescriptor renderPassDescriptor];
    desc.colorAttachments[0].texture = targetTexture(target);
    desc.colorAttachments[0].loadAction =
        useClear ? MTLLoadActionClear : MTLLoadActionLoad;
    desc.colorAttachments[0].storeAction = MTLStoreActionStore;
    desc.colorAttachments[0].clearColor  = m_clearColor;
    return desc;
}

bool MetalDevice::acquireDrawable() {
    if (m_drawable) return true;
    if (!m_frameActive || m_drawableFailed) return false;
    const CFTimeInterval waitStart = CACurrentMediaTime();
    m_drawable = [m_layer nextDrawable];
    m_drawableWaitMs += (CACurrentMediaTime() - waitStart) * 1000.0;
    if (!m_drawable) m_drawableFailed = true;   // bu kare ekrana çizim atlanır
    return m_drawable != nil;
}

void MetalDevice::ensureEncoder() {
    if (m_encoder || !m_frameActive) return;
    if (m_currentTarget == kDefaultRenderTarget && !acquireDrawable()) return;
    id<MTLTexture> tex = targetTexture(m_currentTarget);
    if (!tex) return;

    MTLRenderPassDescriptor* desc = passDescriptorFor(m_currentTarget, m_pendingClear);
    m_encoder = [m_commandBuffer renderCommandEncoderWithDescriptor:desc];
    resetBindingCache();
    m_pendingClear = false;
    if (m_currentTarget == kDefaultRenderTarget) m_drawableTouched = true;
    if (m_viewportSet) [m_encoder setViewport:m_viewport];
    if (m_scissorSet) [m_encoder setScissorRect:m_scissor];
}

void MetalDevice::endEncoder() {
    if (!m_encoder) return;
    [m_encoder endEncoding];
    m_encoder = nil;
    resetBindingCache();
}

void MetalDevice::resetBindingCache() {
    m_boundPipeline       = nil;
    m_boundInstanceBuffer = nil;
    m_texturesBound       = false;
    m_lightingBound       = false;
}

// Hedef değişmeden/kare bitmeden önce bekleyen clear'ı boş bir pass ile uygular.
void MetalDevice::flushPendingClear() {
    if (!m_pendingClear || m_encoder || !m_frameActive) return;
    ensureEncoder();
    endEncoder();
}

void MetalDevice::bindRenderTarget(RenderTargetHandle target) {
    if (m_frameActive) flushPendingClear();
    endEncoder();
    m_currentTarget = target;
    m_scissorSet = false;   // makas hedefe özgüdür

    if (target == kDefaultRenderTarget) {
        setViewport(0, 0, m_drawableWidth, m_drawableHeight);
    } else {
        const size_t index = target - 1;
        if (index < m_targets.size() && m_targets[index].inUse)
            setViewport(0, 0, m_targets[index].width, m_targets[index].height);
    }
}

void MetalDevice::clear(float r, float g, float b, float a) {
    // Zaten açık bir pass varsa kapat: yeni pass Clear yükleme eylemiyle açılır.
    endEncoder();
    m_clearColor   = MTLClearColorMake(r, g, b, a);
    m_pendingClear = true;
}

void MetalDevice::setViewport(int x, int y, int width, int height) {
    m_viewport.originX = x;
    m_viewport.originY = y;
    m_viewport.width   = width;
    m_viewport.height  = height;
    m_viewport.znear   = 0.0;
    m_viewport.zfar    = 1.0;
    m_viewportSet      = true;
    if (m_encoder) [m_encoder setViewport:m_viewport];
}

// Pencere hedefi y'si aşağı; ekran dışı hedefler GL düzeninde (flipY = -1):
// orada sol alt köken doğrudan kullanılır. Metal dikdörtgenin hedef içinde
// kalmasını ister.
void MetalDevice::setScissor(int x, int y, int width, int height) {
    int tw = m_drawableWidth, th = m_drawableHeight;
    if (m_currentTarget != kDefaultRenderTarget) {
        const size_t index = m_currentTarget - 1;
        if (index >= m_targets.size() || !m_targets[index].inUse) return;
        tw = m_targets[index].width;
        th = m_targets[index].height;
    } else {
        y = th - (y + height);
    }
    const int x0 = std::clamp(x, 0, tw), y0 = std::clamp(y, 0, th);
    const int x1 = std::clamp(x + std::max(width, 0), 0, tw), y1 = std::clamp(y + std::max(height, 0), 0, th);
    m_scissor = { static_cast<NSUInteger>(x0), static_cast<NSUInteger>(y0),
                  static_cast<NSUInteger>(x1 - x0), static_cast<NSUInteger>(y1 - y0) };
    m_scissorSet = true;
    if (m_encoder) [m_encoder setScissorRect:m_scissor];
}

void MetalDevice::clearScissor() {
    if (!m_scissorSet) return;
    m_scissorSet = false;
    if (!m_encoder) return;
    int tw = m_drawableWidth, th = m_drawableHeight;
    if (m_currentTarget != kDefaultRenderTarget) {
        const size_t index = m_currentTarget - 1;
        if (index < m_targets.size() && m_targets[index].inUse) {
            tw = m_targets[index].width;
            th = m_targets[index].height;
        }
    }
    [m_encoder setScissorRect:MTLScissorRect{ 0, 0, static_cast<NSUInteger>(tw), static_cast<NSUInteger>(th) }];
}

// ══════════════════════════════════════════════════════════════════════════════
//  Doku
// ══════════════════════════════════════════════════════════════════════════════
TextureHandle MetalDevice::storeTexture(id<MTLTexture> tex, id<MTLSamplerState> smp,
                                        TextureFilter filter, bool mips) {
    TextureEntry entry;
    entry.texture = tex;
    entry.sampler = smp;
    entry.filter  = filter;
    entry.mips    = mips;
    entry.inUse   = true;
    for (size_t i = 0; i < m_textures.size(); ++i) {
        if (!m_textures[i].inUse) {
            m_textures[i] = entry;
            m_textureGen[i] = (m_textureGen[i] + 1) & RHI::kHandleGenerationMask;
            return RHI::packHandle(i, m_textureGen[i]);
        }
    }
    if (m_textures.size() >= RHI::kHandleIndexMask) return kInvalidTexture;
    m_textures.push_back(entry);
    m_textureGen.push_back(0);
    return RHI::packHandle(m_textures.size() - 1, 0);
}

MetalDevice::TextureEntry* MetalDevice::findTexture(TextureHandle handle) {
    const size_t index = RHI::handleIndex(handle);
    if (index >= m_textures.size() || !m_textures[index].inUse ||
        m_textureGen[index] != RHI::handleGeneration(handle))
        return nullptr;
    return &m_textures[index];
}

const MetalDevice::TextureEntry* MetalDevice::findTexture(TextureHandle handle) const {
    return const_cast<MetalDevice*>(this)->findTexture(handle);
}

TextureHandle MetalDevice::createTexture(const TextureDesc& desc) {
    if (desc.width <= 0 || desc.height <= 0 || !m_device) return kInvalidTexture;

    @autoreleasepool {
        // Metal 1/2/3 kanallı yüklemeyi GL gibi genişletmez; CPU'da RGBA8'e çevir.
        const int w = desc.width, h = desc.height;
        std::vector<uint8_t> rgba;
        const uint8_t* src = static_cast<const uint8_t*>(desc.pixels);
        const uint8_t* pixels = src;
        if (desc.channels != 4) {
            rgba.resize(static_cast<size_t>(w) * h * 4);
            for (size_t i = 0, n = static_cast<size_t>(w) * h; i < n; ++i) {
                uint8_t r = 255, g = 255, b = 255, a = 255;
                if (src) {
                    switch (desc.channels) {
                    case 1: r = g = b = src[i]; a = 255; break;
                    case 2: r = g = b = src[i * 2]; a = src[i * 2 + 1]; break;
                    case 3: r = src[i * 3]; g = src[i * 3 + 1]; b = src[i * 3 + 2]; break;
                    default: break;
                    }
                }
                rgba[i * 4 + 0] = r; rgba[i * 4 + 1] = g;
                rgba[i * 4 + 2] = b; rgba[i * 4 + 3] = a;
            }
            pixels = rgba.data();
        }

        const bool wantMips = desc.generateMipmaps &&
                              desc.filter == TextureFilter::LinearMipmap &&
                              w > 1 && h > 1;

        MTLTextureDescriptor* td = [MTLTextureDescriptor
            texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                         width:w
                                        height:h
                                     mipmapped:(wantMips ? YES : NO)];
        td.usage = MTLTextureUsageShaderRead;
        td.storageMode = MTLStorageModePrivate;

        // Private storage doğrudan yazılamaz; staging buffer + blit kullan.
        id<MTLTexture> tex = [m_device newTextureWithDescriptor:td];
        if (!tex) return kInvalidTexture;

        if (pixels) {
            const NSUInteger bytesPerRow = static_cast<NSUInteger>(w) * 4;
            id<MTLBuffer> staging =
                [m_device newBufferWithBytes:pixels
                                      length:bytesPerRow * static_cast<NSUInteger>(h)
                                     options:MTLResourceStorageModeShared];
            id<MTLCommandBuffer> cb = [m_queue commandBuffer];
            id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
            [blit copyFromBuffer:staging
                    sourceOffset:0
               sourceBytesPerRow:bytesPerRow
             sourceBytesPerImage:bytesPerRow * static_cast<NSUInteger>(h)
                      sourceSize:MTLSizeMake(w, h, 1)
                       toTexture:tex
                destinationSlice:0
                destinationLevel:0
               destinationOrigin:MTLOriginMake(0, 0, 0)];
            if (wantMips) [blit generateMipmapsForTexture:tex];
            [blit endEncoding];
            [cb commit];
            // Doku ilk çizimde hazır olmalı; yükleme tek seferliktir.
            [cb waitUntilCompleted];
        }

        MTLSamplerDescriptor* sd = [MTLSamplerDescriptor new];
        sd.sAddressMode = MTLSamplerAddressModeClampToEdge;
        sd.tAddressMode = MTLSamplerAddressModeClampToEdge;
        switch (desc.filter) {
        case TextureFilter::Nearest:
            sd.minFilter = MTLSamplerMinMagFilterNearest;
            sd.magFilter = MTLSamplerMinMagFilterNearest;
            sd.mipFilter = MTLSamplerMipFilterNotMipmapped;
            break;
        case TextureFilter::Linear:
            sd.minFilter = MTLSamplerMinMagFilterLinear;
            sd.magFilter = MTLSamplerMinMagFilterLinear;
            sd.mipFilter = MTLSamplerMipFilterNotMipmapped;
            break;
        case TextureFilter::LinearMipmap:
            // GL yolu ile aynı: küçültmede trilinear, büyütmede nearest
            // (pixel-art sprite'lar keskin kalsın).
            sd.minFilter = MTLSamplerMinMagFilterLinear;
            sd.magFilter = MTLSamplerMinMagFilterNearest;
            sd.mipFilter = wantMips ? MTLSamplerMipFilterLinear
                                    : MTLSamplerMipFilterNotMipmapped;
            break;
        }
        id<MTLSamplerState> smp = [m_device newSamplerStateWithDescriptor:sd];

        const TextureHandle handle = storeTexture(tex, smp, desc.filter, wantMips);
        trackTexture(handle, desc.width, desc.height, wantMips);
        return handle;
    }
}

// Kare içindeyken yükleme karenin komut buffer'ına blit olarak eklenir: GPU'da
// önceki çizimlerden sonra, sonrakilerden önce uygulanır. Açık render pass
// kapatılır; sonraki çizim pass'i tembelce LOAD ile yeniden açar.
void MetalDevice::updateTexture(TextureHandle texture, const void* rgbaPixels) {
    const TextureEntry* entry = findTexture(texture);
    if (!entry || !rgbaPixels) return;
    @autoreleasepool {
        id<MTLTexture> tex = entry->texture;
        const NSUInteger w = tex.width, h = tex.height;
        const NSUInteger bytesPerRow = w * 4;
        const size_t bytes = static_cast<size_t>(bytesPerRow * h);
        id<MTLBuffer> staging = nil;
        NSUInteger    offset = 0;
        id<MTLCommandBuffer> cb = nil;
        if (m_frameActive) {
            void* dst = allocInstances(bytes, staging, offset);
            if (!dst) return;
            std::memcpy(dst, rgbaPixels, bytes);
            endEncoder();
            cb = m_commandBuffer;
        } else {
            staging = [m_device newBufferWithBytes:rgbaPixels length:bytes
                                           options:MTLResourceStorageModeShared];
            cb = [m_queue commandBuffer];
        }
        id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
        [blit copyFromBuffer:staging
                sourceOffset:offset
           sourceBytesPerRow:bytesPerRow
         sourceBytesPerImage:bytes
                  sourceSize:MTLSizeMake(w, h, 1)
                   toTexture:tex
            destinationSlice:0
            destinationLevel:0
           destinationOrigin:MTLOriginMake(0, 0, 0)];
        [blit endEncoding];
        if (!m_frameActive) {
            [cb commit];
            [cb waitUntilCompleted];
        }
    }
}

bool MetalDevice::replaceTexture(TextureHandle texture, const TextureDesc& desc) {
    if (!findTexture(texture)) return false;
    // Geçici yuvada kurulur, eski yuvaya taşınır: tanıtıcı aynı kalır. Eski
    // MTLTexture'ı uçuştaki komut tamponları kendileri tutar.
    const TextureHandle temp = createTexture(desc);
    TextureEntry* fresh = findTexture(temp);
    if (!fresh) return false;
    TextureEntry moved = *fresh;
    *fresh = TextureEntry{};
    TextureEntry* slot = findTexture(texture);
    if (!slot) return false;
    notifyTextureReleased(texture);   // yerel nesne değişti (MTLTexture)
    *slot = moved;
    moveTextureTracking(temp, texture);
    m_texturesBound = false;   // bağlı doku kümesi önbelleği eski nesneye bakıyor
    return true;
}

void MetalDevice::destroyTexture(TextureHandle texture) {
    // Komut tamponları kullandıkları dokuları tutar (retained references):
    // kaydı bırakmak GPU işini bozmaz.
    if (TextureEntry* entry = findTexture(texture)) {
        notifyTextureReleased(texture);
        *entry = TextureEntry{};
        untrackTexture(texture);
        // Bağlı küme önbelleği nesne adresini karşılaştırır; aynı adreste
        // yeni bir doku açılırsa bağlama atlanmasın.
        m_texturesBound = false;
    }
}

bool MetalDevice::getTextureSize(TextureHandle texture, int& w, int& h) const {
    const TextureEntry* entry = findTexture(texture);
    if (!entry) return false;
    id<MTLTexture> tex = entry->texture;
    if (!tex) return false;
    w = static_cast<int>(tex.width);
    h = static_cast<int>(tex.height);
    return w > 0 && h > 0;
}

id<MTLTexture> MetalDevice::targetTexture(RenderTargetHandle target) const {
    if (target == kDefaultRenderTarget)
        return m_drawable ? m_drawable.texture : m_lastPresented;
    const size_t index = target - 1;
    if (index >= m_targets.size() || !m_targets[index].inUse) return nil;
    const TextureEntry* entry = findTexture(m_targets[index].color);
    return entry ? entry->texture : nil;
}

MTLPixelFormat MetalDevice::targetPixelFormat(RenderTargetHandle target) const {
    if (target == kDefaultRenderTarget) return MTLPixelFormatBGRA8Unorm;
    const size_t index = target - 1;
    if (index < m_targets.size() && m_targets[index].inUse) return m_targets[index].format;
    return MTLPixelFormatRGBA8Unorm;
}

// ══════════════════════════════════════════════════════════════════════════════
//  Offscreen render hedefi
// ══════════════════════════════════════════════════════════════════════════════
RenderTargetHandle MetalDevice::createRenderTarget(int width, int height,
                                                   RenderTargetFormat format) {
    if (width <= 0 || height <= 0 || !m_device) return kDefaultRenderTarget;
    const MTLPixelFormat pixelFormat = format == RenderTargetFormat::RGBA16F
                                           ? MTLPixelFormatRGBA16Float
                                           : MTLPixelFormatRGBA8Unorm;

    @autoreleasepool {
        MTLTextureDescriptor* td = [MTLTextureDescriptor
            texture2DDescriptorWithPixelFormat:pixelFormat
                                         width:width
                                        height:height
                                     mipmapped:NO];
        td.usage = MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
        td.storageMode = MTLStorageModePrivate;
        id<MTLTexture> tex = [m_device newTextureWithDescriptor:td];
        if (!tex) return kDefaultRenderTarget;

        MTLSamplerDescriptor* sd = [MTLSamplerDescriptor new];
        sd.minFilter = MTLSamplerMinMagFilterLinear;
        sd.magFilter = MTLSamplerMinMagFilterLinear;
        sd.sAddressMode = MTLSamplerAddressModeClampToEdge;
        sd.tAddressMode = MTLSamplerAddressModeClampToEdge;
        id<MTLSamplerState> smp = [m_device newSamplerStateWithDescriptor:sd];

        TargetEntry entry;
        entry.color  = storeTexture(tex, smp, TextureFilter::Linear, false);
        entry.format = pixelFormat;
        entry.width  = width;
        entry.height = height;
        entry.inUse  = true;

        for (size_t i = 0; i < m_targets.size(); ++i) {
            if (!m_targets[i].inUse) {
                m_targets[i] = entry;
                trackTarget(static_cast<RenderTargetHandle>(i + 1), width, height, format);
                return static_cast<RenderTargetHandle>(i + 1);
            }
        }
        m_targets.push_back(entry);
        trackTarget(static_cast<RenderTargetHandle>(m_targets.size()), width, height, format);
        return static_cast<RenderTargetHandle>(m_targets.size());
    }
}

void MetalDevice::destroyRenderTarget(RenderTargetHandle target) {
    if (target == kDefaultRenderTarget) return;
    const size_t index = target - 1;
    if (index >= m_targets.size()) return;
    destroyTexture(m_targets[index].color);
    m_targets[index] = TargetEntry{};
    untrackTarget(target);
    if (m_currentTarget == target) bindRenderTarget(kDefaultRenderTarget);
}

TextureHandle MetalDevice::renderTargetTexture(RenderTargetHandle target) const {
    if (target == kDefaultRenderTarget) return kInvalidTexture;
    const size_t index = target - 1;
    if (index >= m_targets.size() || !m_targets[index].inUse) return kInvalidTexture;
    return m_targets[index].color;
}

// Hedefin içeriğini CPU'ya okur. Kendi command buffer'ını açıp beklediği için
// KARE BİTTİKTEN sonra (endFrame ardından) çağrılmalıdır; aynı kuyruktaki daha
// önce gönderilmiş işler tamamlanmış olur.
bool MetalDevice::readRenderTarget(RenderTargetHandle target,
                                   std::vector<unsigned char>& outRGBA,
                                   int& outWidth, int& outHeight) {
    @autoreleasepool {
        id<MTLTexture> tex = targetTexture(target);
        if (!tex || tex.framebufferOnly) return false;   // yalnız-çizim yüzeyi okunamaz
        // Geri okuma 8 bitlik hedefler içindir (HDR ara hedefler okunmaz).
        if (tex.pixelFormat != MTLPixelFormatRGBA8Unorm &&
            tex.pixelFormat != MTLPixelFormatBGRA8Unorm)
            return false;

        const NSUInteger w = tex.width, h = tex.height;
        if (w == 0 || h == 0) return false;

        const NSUInteger bytesPerRow = w * 4;
        id<MTLBuffer> staging = [m_device newBufferWithLength:bytesPerRow * h
                                                      options:MTLResourceStorageModeShared];
        if (!staging) return false;

        id<MTLCommandBuffer> cb = [m_queue commandBuffer];
        id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
        [blit copyFromTexture:tex
                  sourceSlice:0
                  sourceLevel:0
                 sourceOrigin:MTLOriginMake(0, 0, 0)
                   sourceSize:MTLSizeMake(w, h, 1)
                     toBuffer:staging
            destinationOffset:0
       destinationBytesPerRow:bytesPerRow
     destinationBytesPerImage:bytesPerRow * h];
        [blit endEncoding];
        [cb commit];
        [cb waitUntilCompleted];

        outRGBA.resize(static_cast<size_t>(w) * h * 4);
        const uint8_t* src = static_cast<const uint8_t*>(staging.contents);

        // RHI sözleşmesi: satır 0 = ALT satır (GL düzeni).
        //  • Offscreen hedefte shader zaten Y'yi çevirdiği için satır düzeni
        //    GL ile aynıdır → düz kopya.
        //  • Backbuffer'da çevirme yok; satır 0 üsttür → ters kopyala.
        const bool needsRowFlip = (target == kDefaultRenderTarget);
        // Drawable BGRA8, offscreen hedefler RGBA8 formatındadır.
        const bool swapRB = (tex.pixelFormat == MTLPixelFormatBGRA8Unorm);

        for (NSUInteger y = 0; y < h; ++y) {
            const NSUInteger srcRow = needsRowFlip ? (h - 1 - y) : y;
            const uint8_t* srcPtr = src + srcRow * bytesPerRow;
            uint8_t* dstPtr = outRGBA.data() + static_cast<size_t>(y) * bytesPerRow;
            if (!swapRB) {
                std::memcpy(dstPtr, srcPtr, bytesPerRow);
            } else {
                for (NSUInteger x = 0; x < w; ++x) {
                    dstPtr[x * 4 + 0] = srcPtr[x * 4 + 2];
                    dstPtr[x * 4 + 1] = srcPtr[x * 4 + 1];
                    dstPtr[x * 4 + 2] = srcPtr[x * 4 + 0];
                    dstPtr[x * 4 + 3] = srcPtr[x * 4 + 3];
                }
            }
        }
        outWidth  = static_cast<int>(w);
        outHeight = static_cast<int>(h);
        return true;
    }
}

bool MetalDevice::fetchCapture(std::vector<unsigned char>& outRGBA,
                               int& outWidth, int& outHeight) {
    if (m_captureData.empty()) return false;
    outRGBA.swap(m_captureData);
    m_captureData.clear();
    outWidth = m_captureWidth;
    outHeight = m_captureHeight;
    return true;
}

// ══════════════════════════════════════════════════════════════════════════════
//  Çizim
// ══════════════════════════════════════════════════════════════════════════════
id<MTLFunction> MetalDevice::customFragment(ShaderHandle shader) const {
    if (shader == kDefaultShader || shader > m_shaders.size()) return nil;
    return m_shaders[shader - 1].fragment;
}

id<MTLFunction> MetalDevice::customVertex(ShaderHandle shader, bool mesh) const {
    if (shader == kDefaultShader || shader > m_shaders.size()) return nil;
    return m_shaders[shader - 1].vertex[mesh ? 1 : 0];
}

id<MTLRenderPipelineState> MetalDevice::buildPipeline(MTLPixelFormat format, BlendMode blend,
                                                      bool mesh, id<MTLFunction> fragment,
                                                      std::string* error, id<MTLFunction> vertex) {
    @autoreleasepool {
        MTLRenderPipelineDescriptor* pd = [MTLRenderPipelineDescriptor new];
        if (fragment) {
            pd.vertexFunction = vertex ? vertex
                                       : [m_library newFunctionWithName:mesh ? @"vs_mesh_custom"
                                                                              : @"vs_batch_custom"];
            pd.fragmentFunction = fragment;
        } else {
            pd.vertexFunction   = [m_library newFunctionWithName:mesh ? @"vs_mesh" : @"vs_batch"];
            pd.fragmentFunction = [m_library newFunctionWithName:@"fs_batch"];
        }

        MTLVertexDescriptor* vd = [MTLVertexDescriptor vertexDescriptor];
        if (mesh) {
            // MeshVertex düzeni (RHITypes.h) — köşe başına bir adım.
            const struct { MTLVertexFormat format; NSUInteger offset; } attrs[4] = {
                { MTLVertexFormatFloat3,           offsetof(MeshVertex, position) },
                { MTLVertexFormatFloat,            offsetof(MeshVertex, texCode)  },
                { MTLVertexFormatFloat2,           offsetof(MeshVertex, uv)       },
                { MTLVertexFormatUChar4Normalized, offsetof(MeshVertex, color)    },
            };
            for (NSUInteger i = 0; i < 4; ++i) {
                vd.attributes[i].format      = attrs[i].format;
                vd.attributes[i].offset      = attrs[i].offset;
                vd.attributes[i].bufferIndex = 0;
            }
            vd.layouts[0].stride       = sizeof(MeshVertex);
            vd.layouts[0].stepFunction = MTLVertexStepFunctionPerVertex;
        } else {
            // QuadInstance düzeni (RHITypes.h) — buffer(0), instance başına bir adım.
            const struct { MTLVertexFormat format; NSUInteger offset; } attrs[8] = {
                { MTLVertexFormatFloat3,           offsetof(QuadInstance, center)   },
                { MTLVertexFormatFloat,            offsetof(QuadInstance, texIndex) },
                { MTLVertexFormatFloat4,           offsetof(QuadInstance, axes)     },
                { MTLVertexFormatFloat4,           offsetof(QuadInstance, uvRect)   },
                { MTLVertexFormatUChar4Normalized, offsetof(QuadInstance, colors) + 0  },
                { MTLVertexFormatUChar4Normalized, offsetof(QuadInstance, colors) + 4  },
                { MTLVertexFormatUChar4Normalized, offsetof(QuadInstance, colors) + 8  },
                { MTLVertexFormatUChar4Normalized, offsetof(QuadInstance, colors) + 12 },
            };
            for (NSUInteger i = 0; i < 8; ++i) {
                vd.attributes[i].format      = attrs[i].format;
                vd.attributes[i].offset      = attrs[i].offset;
                vd.attributes[i].bufferIndex = 0;
            }
            vd.layouts[0].stride       = sizeof(QuadInstance);
            vd.layouts[0].stepFunction = MTLVertexStepFunctionPerInstance;
            vd.layouts[0].stepRate     = 1;
        }
        pd.vertexDescriptor = vd;
        pd.colorAttachments[0].pixelFormat = format;
        applyBlend(pd.colorAttachments[0], blend);

        NSError* nsError = nil;
        id<MTLRenderPipelineState> pso =
            [m_device newRenderPipelineStateWithDescriptor:pd error:&nsError];
        if (!pso) {
            const char* message = nsError ? nsError.localizedDescription.UTF8String : "?";
            if (error) *error = std::string("Metal pipeline oluşturulamadı: ") + message;
            else LOG_ERROR("Metal " << (mesh ? "mesh " : "") << "pipeline oluşturulamadı: "
                                    << message);
        }
        return pso;
    }
}

id<MTLRenderPipelineState> MetalDevice::pipelineFor(MTLPixelFormat format, BlendMode blend,
                                                    ShaderHandle shader) {
    for (const PipelineEntry& entry : m_pipelines)
        if (entry.format == format && entry.blend == blend && entry.shader == shader)
            return entry.pso;
    id<MTLFunction> fragment = customFragment(shader);
    if (shader != kDefaultShader && !fragment) return pipelineFor(format, blend);
    id<MTLRenderPipelineState> pso =
        buildPipeline(format, blend, false, fragment, nullptr, customVertex(shader, false));
    if (pso) m_pipelines.push_back({ format, blend, shader, pso });
    return pso;
}

id<MTLSamplerState> MetalDevice::samplerFor(const TextureEntry& entry, SamplerCode code) {
    const TextureFilter filter = resolveSamplerFilter(code, entry.filter);
    const TextureWrap   wrap   = samplerWrapOf(code);
    const size_t index = (static_cast<size_t>(filter) * 3 + static_cast<size_t>(wrap)) * 2 +
                         (entry.mips ? 1 : 0);
    if (index >= kSamplerSlots) return entry.sampler;
    if (m_samplers[index]) return m_samplers[index];

    @autoreleasepool {
        MTLSamplerDescriptor* sd = [MTLSamplerDescriptor new];
        sd.sAddressMode = addressFor(wrap);
        sd.tAddressMode = addressFor(wrap);
        sd.mipFilter = entry.mips ? MTLSamplerMipFilterLinear : MTLSamplerMipFilterNotMipmapped;
        switch (filter) {
        case TextureFilter::Nearest:
            sd.minFilter = MTLSamplerMinMagFilterNearest;
            sd.magFilter = MTLSamplerMinMagFilterNearest;
            sd.mipFilter = MTLSamplerMipFilterNotMipmapped;
            break;
        case TextureFilter::Linear:
            sd.minFilter = MTLSamplerMinMagFilterLinear;
            sd.magFilter = MTLSamplerMinMagFilterLinear;
            break;
        case TextureFilter::LinearMipmap:
            sd.minFilter = MTLSamplerMinMagFilterLinear;
            sd.magFilter = MTLSamplerMinMagFilterNearest;
            break;
        }
        m_samplers[index] = [m_device newSamplerStateWithDescriptor:sd];
        return m_samplers[index];
    }
}

void* MetalDevice::allocInstances(size_t bytes, __strong id<MTLBuffer>& outBuffer,
                                  NSUInteger& outOffset) {
    FrameArena& arena = m_arenas[m_frameIndex];
    size_t offset = (arena.offset + kArenaAlignment - 1) & ~(kArenaAlignment - 1);
    // Sıradaki parçaya sığmıyorsa bir sonrakine geç; parça kalmadıysa ekle.
    while (arena.chunk < arena.chunks.size() &&
           offset + bytes > arena.chunks[arena.chunk].length) {
        ++arena.chunk;
        offset = 0;
    }
    if (arena.chunk == arena.chunks.size()) {
        const NSUInteger length = std::max<NSUInteger>(kArenaChunkBytes, bytes);
        id<MTLBuffer> buf = [m_device newBufferWithLength:length
                                                  options:MTLResourceStorageModeShared];
        if (!buf) return nullptr;
        arena.chunks.push_back(buf);
        offset = 0;
    }
    outBuffer = arena.chunks[arena.chunk];
    outOffset = offset;
    arena.offset = offset + bytes;
    return static_cast<char*>(outBuffer.contents) + offset;
}

void MetalDevice::submitBatch(const BatchDrawDesc& desc) {
    if (!m_frameActive || desc.quadCount == 0 || !desc.instances) return;

    ensureEncoder();
    if (!m_encoder) return;

    const size_t quadCount = desc.quadCount < RHI::kMaxQuadsPerBatch
                                 ? desc.quadCount : RHI::kMaxQuadsPerBatch;

    const size_t bytes = quadCount * sizeof(QuadInstance);
    id<MTLBuffer> ibuf = nil;
    NSUInteger    ioffset = 0;
    void* dst = allocInstances(bytes, ibuf, ioffset);
    if (!dst) return;
    std::memcpy(dst, desc.instances, bytes);
    drawInstances(ibuf, ioffset, quadCount, desc.textures, desc.textureCount, desc.samplers,
                  desc.blend, desc.viewProjection, desc.lighting, desc.lightingRevision,
                  desc.shader);
}

void MetalDevice::drawInstances(id<MTLBuffer> ibuf, NSUInteger ioffset, size_t quadCount,
                                const TextureHandle* textureHandles, size_t textureCount,
                                const SamplerCode* samplerCodes, BlendMode blend,
                                const glm::mat4& viewProjection,
                                const LightingUniforms* lighting, std::uint64_t lightingRevision,
                                ShaderHandle shader) {
    id<MTLRenderPipelineState> pso = pipelineFor(targetPixelFormat(m_currentTarget), blend, shader);
    if (!pso) return;
    bindDrawState(pso, ibuf, ioffset, textureHandles, textureCount, samplerCodes,
                  viewProjection, lighting, lightingRevision, customVertex(shader, false) != nil);
    [m_encoder drawIndexedPrimitives:MTLPrimitiveTypeTriangle
                          indexCount:6
                           indexType:MTLIndexTypeUInt32
                         indexBuffer:m_indexBuffer
                   indexBufferOffset:0
                       instanceCount:quadCount];
}

void MetalDevice::bindDrawState(id<MTLRenderPipelineState> pso, id<MTLBuffer> vertexBuffer,
                                NSUInteger vertexOffset, const TextureHandle* textureHandles,
                                size_t textureCount, const SamplerCode* samplerCodes,
                                const glm::mat4& viewProjection,
                                const LightingUniforms* lighting, std::uint64_t lightingRevision,
                                bool customVertexStage) {
    MetalUniforms uniforms{};
    uniforms.viewProjection = viewProjection;
    // Offscreen hedefte GL'in satır düzenini taklit et (bkz. shader yorumu).
    uniforms.flipY = (m_currentTarget == kDefaultRenderTarget) ? 1.f : -1.f;

    if (pso != m_boundPipeline) {
        [m_encoder setRenderPipelineState:pso];
        m_boundPipeline = pso;
    }
    // Aynı arena parçası → yalnız ofseti güncelle (buffer yeniden bağlanmaz).
    if (vertexBuffer == m_boundInstanceBuffer) {
        [m_encoder setVertexBufferOffset:vertexOffset atIndex:0];
    } else {
        [m_encoder setVertexBuffer:vertexBuffer offset:vertexOffset atIndex:0];
        m_boundInstanceBuffer = vertexBuffer;
    }
    [m_encoder setVertexBytes:&uniforms length:sizeof(uniforms) atIndex:1];
    // Aydınlatma bloğu: içerik (revizyon) değişince bağlanır. Kapalıyken
    // yalnız "kapalı" bayraklı başlık yeterlidir (ışık dizisi okunmaz) — ama
    // shader tam bloğu bildirdiği için boyut yine tam verilir.
    static const LightingUniforms kUnlit{ { 1.f, 1.f, 1.f, 0.f }, { 0.f, 0.f, 0.f, 0.f }, {} };
    const std::uint64_t lightingKey = lighting ? lightingRevision : 0;
    // Kullanıcının köşe aşaması (vertex()) TIME ve parametreleri aynı bloktan
    // okur: buffer(2). Yalnız bu shader'larda bağlanır (önbelleksiz).
    if (customVertexStage)
        [m_encoder setVertexBytes:(lighting ? lighting : &kUnlit)
                           length:sizeof(LightingUniforms)
                          atIndex:2];
    if (!m_lightingBound || m_boundLightingKey != lightingKey) {
        [m_encoder setFragmentBytes:(lighting ? lighting : &kUnlit)
                             length:sizeof(LightingUniforms)
                            atIndex:0];
        m_boundLightingKey = lightingKey;
        m_lightingBound = true;
    }

    // Kullanılmayan slot'lar da geçerli bir dokuya bakmalı — slot 0 (beyaz)
    // ile doldurulur; shader statik olarak 16 slot'un tamamını görebilir.
    __unsafe_unretained id<MTLTexture>      fallbackTex = nil;
    __unsafe_unretained id<MTLSamplerState> fallbackSmp = nil;
    if (textureCount > 0) {
        if (const TextureEntry* first = findTexture(textureHandles[0])) {
            fallbackTex = first->texture;
            fallbackSmp = first->sampler;
        }
    }

    __unsafe_unretained id<MTLTexture>      textures[RHI::kMaxBatchTextures];
    __unsafe_unretained id<MTLSamplerState> samplers[RHI::kMaxBatchTextures];
    for (size_t i = 0; i < RHI::kMaxBatchTextures; ++i) {
        textures[i] = fallbackTex;
        samplers[i] = fallbackSmp;
        if (i < textureCount) {
            if (const TextureEntry* entry = findTexture(textureHandles[i])) {
                const SamplerCode code = samplerCodes ? samplerCodes[i] : 0;
                textures[i] = entry->texture;
                samplers[i] = code ? samplerFor(*entry, code) : entry->sampler;
            }
        }
    }
    // 32 ayrı çağrı yerine iki toplu çağrı; küme değişmediyse hiç çağrı yok.
    const NSRange all = NSMakeRange(0, RHI::kMaxBatchTextures);
    bool texturesChanged = !m_texturesBound;
    bool samplersChanged = !m_texturesBound;
    for (size_t i = 0; i < RHI::kMaxBatchTextures; ++i) {
        texturesChanged |= (textures[i] != m_boundTextures[i]);
        samplersChanged |= (samplers[i] != m_boundSamplers[i]);
    }
    if (texturesChanged) {
        [m_encoder setFragmentTextures:textures withRange:all];
        for (size_t i = 0; i < RHI::kMaxBatchTextures; ++i) m_boundTextures[i] = textures[i];
    }
    if (samplersChanged) {
        [m_encoder setFragmentSamplerStates:samplers withRange:all];
        for (size_t i = 0; i < RHI::kMaxBatchTextures; ++i) m_boundSamplers[i] = samplers[i];
    }
    m_texturesBound = true;
    if (customVertexStage) {
        [m_encoder setVertexTextures:textures withRange:all];
        [m_encoder setVertexSamplerStates:samplers withRange:all];
    }
}

// ══════════════════════════════════════════════════════════════════════════════
//  Mesh (üçgen listesi)
// ══════════════════════════════════════════════════════════════════════════════
id<MTLRenderPipelineState> MetalDevice::meshPipelineFor(MTLPixelFormat format, BlendMode blend,
                                                        ShaderHandle shader) {
    for (const PipelineEntry& entry : m_meshPipelines)
        if (entry.format == format && entry.blend == blend && entry.shader == shader)
            return entry.pso;
    id<MTLFunction> fragment = customFragment(shader);
    if (shader != kDefaultShader && !fragment) return meshPipelineFor(format, blend);
    id<MTLRenderPipelineState> pso =
        buildPipeline(format, blend, true, fragment, nullptr, customVertex(shader, true));
    if (pso) m_meshPipelines.push_back({ format, blend, shader, pso });
    return pso;
}

// ══════════════════════════════════════════════════════════════════════════════
//  Kullanıcı shader'ları
// ══════════════════════════════════════════════════════════════════════════════
ShaderHandle MetalDevice::createShader(const ShaderDesc& desc, std::string& error) {
    if (!desc.msl || !*desc.msl) {
        error = "Metal için MSL kaynağı yok";
        return kDefaultShader;
    }
    @autoreleasepool {
        NSError* nsError = nil;
        MTLCompileOptions* options = [MTLCompileOptions new];
        CustomShader shader;
        shader.library = [m_device newLibraryWithSource:[NSString stringWithUTF8String:desc.msl]
                                                options:options
                                                  error:&nsError];
        if (!shader.library) {
            error = std::string("MSL derlenemedi: ") +
                    (nsError ? nsError.localizedDescription.UTF8String : "?");
            return kDefaultShader;
        }
        shader.fragment = [shader.library
            newFunctionWithName:[NSString stringWithUTF8String:desc.mslEntry ? desc.mslEntry
                                                                            : "fs_custom"]];
        if (!shader.fragment) {
            error = "MSL giriş noktası bulunamadı";
            return kDefaultShader;
        }
        if (desc.hasVertex()) {
            for (int mesh = 0; mesh < 2; ++mesh) {
                if (!desc.mslVertex[mesh] || !*desc.mslVertex[mesh]) {
                    error = "Metal için köşe aşaması (MSL) yok";
                    return kDefaultShader;
                }
                shader.vertexLibrary[mesh] =
                    [m_device newLibraryWithSource:[NSString stringWithUTF8String:desc.mslVertex[mesh]]
                                           options:options
                                             error:&nsError];
                if (!shader.vertexLibrary[mesh]) {
                    error = std::string("MSL köşe aşaması derlenemedi: ") +
                            (nsError ? nsError.localizedDescription.UTF8String : "?");
                    return kDefaultShader;
                }
                shader.vertex[mesh] = [shader.vertexLibrary[mesh]
                    newFunctionWithName:[NSString stringWithUTF8String:desc.mslVertexEntry
                                                                        ? desc.mslVertexEntry
                                                                        : "vs_custom"]];
                if (!shader.vertex[mesh]) {
                    error = "MSL köşe giriş noktası bulunamadı";
                    return kDefaultShader;
                }
            }
        }
        // Köşe/fragment arayüz uyumu pipeline kurulurken denetlenir: hatayı
        // çizim anında değil şimdi raporla (pencere biçimi, varsayılan karışım).
        const MTLPixelFormat probeFormat = m_layer ? m_layer.pixelFormat : MTLPixelFormatBGRA8Unorm;
        for (const bool mesh : { false, true }) {
            if (!buildPipeline(probeFormat, BlendMode::Mix, mesh, shader.fragment, &error,
                               shader.vertex[mesh ? 1 : 0]))
                return kDefaultShader;
        }
        for (size_t i = 0; i < m_shaders.size(); ++i) {
            if (!m_shaders[i].fragment) {
                m_shaders[i] = shader;
                return static_cast<ShaderHandle>(i + 1);
            }
        }
        m_shaders.push_back(shader);
        return static_cast<ShaderHandle>(m_shaders.size());
    }
}

void MetalDevice::destroyShader(ShaderHandle shader) {
    if (shader == kDefaultShader || shader > m_shaders.size()) return;
    // Uçuştaki komut buffer'ları pipeline'larını kendileri tutar (ARC).
    auto drop = [&](std::vector<PipelineEntry>& list) {
        for (const PipelineEntry& e : list)
            if (e.shader == shader && e.pso == m_boundPipeline) m_boundPipeline = nil;
        list.erase(std::remove_if(list.begin(), list.end(),
                                  [&](const PipelineEntry& e) { return e.shader == shader; }),
                   list.end());
    };
    drop(m_pipelines);
    drop(m_meshPipelines);
    m_shaders[shader - 1] = CustomShader{};
}

void MetalDevice::submitMesh(const MeshDrawDesc& desc) {
    if (!m_frameActive || !desc.vertices || !desc.indices || desc.vertexCount == 0 ||
        desc.indexCount < 3)
        return;
    ensureEncoder();
    if (!m_encoder) return;
    id<MTLRenderPipelineState> pso =
        meshPipelineFor(targetPixelFormat(m_currentTarget), desc.blend, desc.shader);
    if (!pso) return;
    const size_t vbytes = desc.vertexCount * sizeof(MeshVertex);
    const size_t ibytes = desc.indexCount * sizeof(std::uint32_t);
    id<MTLBuffer> vbuf = nil, ibuf = nil;
    NSUInteger voff = 0, ioff = 0;
    void* vdst = allocInstances(vbytes, vbuf, voff);
    if (!vdst) return;
    std::memcpy(vdst, desc.vertices, vbytes);
    void* idst = allocInstances(ibytes, ibuf, ioff);
    if (!idst) return;
    std::memcpy(idst, desc.indices, ibytes);
    bindDrawState(pso, vbuf, voff, desc.textures, desc.textureCount, desc.samplers,
                  desc.viewProjection, desc.lighting, desc.lightingRevision,
                  customVertex(desc.shader, true) != nil);
    [m_encoder drawIndexedPrimitives:MTLPrimitiveTypeTriangle
                          indexCount:desc.indexCount
                           indexType:MTLIndexTypeUInt32
                         indexBuffer:ibuf
                   indexBufferOffset:ioff];
}

// ══════════════════════════════════════════════════════════════════════════════
//  Tam ekran geçiş (post-processing)
// ══════════════════════════════════════════════════════════════════════════════
id<MTLRenderPipelineState> MetalDevice::postPipelineFor(MTLPixelFormat format, bool additive) {
    for (const PostPipelineEntry& entry : m_postPipelines)
        if (entry.format == format && entry.additive == additive) return entry.pso;
    @autoreleasepool {
        MTLRenderPipelineDescriptor* pd = [MTLRenderPipelineDescriptor new];
        pd.vertexFunction   = [m_library newFunctionWithName:@"vs_post"];
        pd.fragmentFunction = [m_library newFunctionWithName:@"fs_post"];
        pd.colorAttachments[0].pixelFormat = format;
        if (additive) {
            MTLRenderPipelineColorAttachmentDescriptor* att = pd.colorAttachments[0];
            att.blendingEnabled             = YES;
            att.rgbBlendOperation           = MTLBlendOperationAdd;
            att.alphaBlendOperation         = MTLBlendOperationAdd;
            att.sourceRGBBlendFactor        = MTLBlendFactorOne;
            att.destinationRGBBlendFactor   = MTLBlendFactorOne;
            att.sourceAlphaBlendFactor      = MTLBlendFactorOne;
            att.destinationAlphaBlendFactor = MTLBlendFactorOne;
        }
        NSError* error = nil;
        id<MTLRenderPipelineState> pso =
            [m_device newRenderPipelineStateWithDescriptor:pd error:&error];
        if (!pso) {
            LOG_ERROR("Metal post pipeline oluşturulamadı: "
                      << (error ? error.localizedDescription.UTF8String : "?"));
            return nil;
        }
        m_postPipelines.push_back({ format, additive, pso });
        return pso;
    }
}

void MetalDevice::drawFullscreen(const FullscreenDesc& desc) {
    if (!m_frameActive) return;
    ensureEncoder();
    if (!m_encoder) return;
    id<MTLRenderPipelineState> pso =
        postPipelineFor(targetPixelFormat(m_currentTarget), desc.additive);
    if (!pso) return;

    PostUniforms uniforms{};
    for (int i = 0; i < 4; ++i) uniforms.params[i] = desc.params[i];
    uniforms.pass  = static_cast<float>(desc.pass);
    // Batch ile aynı: offscreen hedefte GL satır düzeni taklit edilir.
    uniforms.flipY = (m_currentTarget == kDefaultRenderTarget) ? 1.f : -1.f;

    [m_encoder setRenderPipelineState:pso];
    [m_encoder setVertexBytes:&uniforms length:sizeof(uniforms) atIndex:0];
    [m_encoder setFragmentBytes:&uniforms length:sizeof(uniforms) atIndex:0];
    for (NSUInteger i = 0; i < 2; ++i) {
        TextureHandle handle = desc.textures[i] ? desc.textures[i] : desc.textures[0];
        if (const TextureEntry* entry = findTexture(handle)) {
            [m_encoder setFragmentTexture:entry->texture atIndex:i];
            [m_encoder setFragmentSamplerState:entry->sampler atIndex:i];
        }
    }
    [m_encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    // Pipeline, vertex tamponu 0 ve doku yuvaları 0-1 değişti.
    resetBindingCache();
}

// ══════════════════════════════════════════════════════════════════════════════
//  Kalıcı instance tamponları
// ══════════════════════════════════════════════════════════════════════════════
InstanceBufferHandle MetalDevice::createInstanceBuffer(const QuadInstance* data, size_t count) {
    if (!m_device) return kInvalidInstanceBuffer;
    if (count == 0) data = nullptr;   // boş tampon: kopyalanacak öğe yok (tek öğelik yer ayrılır)
    RetainedBuffer rb;
    const NSUInteger bytes = static_cast<NSUInteger>(std::max<size_t>(count, 1) * sizeof(QuadInstance));
    rb.buffer = data ? [m_device newBufferWithBytes:data length:bytes
                                            options:MTLResourceStorageModeShared]
                     : [m_device newBufferWithLength:bytes options:MTLResourceStorageModeShared];
    if (!rb.buffer) return kInvalidInstanceBuffer;
    rb.count = data ? count : 0;
    for (size_t i = 0; i < m_retained.size(); ++i) {
        if (!m_retained[i].buffer) {
            m_retained[i] = rb;
            return static_cast<InstanceBufferHandle>(i + 1);
        }
    }
    m_retained.push_back(rb);
    return static_cast<InstanceBufferHandle>(m_retained.size());
}

void MetalDevice::updateInstanceBuffer(InstanceBufferHandle buffer, const QuadInstance* data,
                                       size_t count) {
    if (buffer == kInvalidInstanceBuffer || buffer > m_retained.size()) return;
    RetainedBuffer& rb = m_retained[buffer - 1];
    if (!rb.buffer) return;
    if (count == 0) data = nullptr;   // boş tampon: kopyalanacak öğe yok
    const NSUInteger bytes = static_cast<NSUInteger>(std::max<size_t>(count, 1) * sizeof(QuadInstance));
    rb.buffer = data ? [m_device newBufferWithBytes:data length:bytes
                                            options:MTLResourceStorageModeShared]
                     : [m_device newBufferWithLength:bytes options:MTLResourceStorageModeShared];
    rb.count = (data && rb.buffer) ? count : 0;
    m_boundInstanceBuffer = nil;
}

void MetalDevice::destroyInstanceBuffer(InstanceBufferHandle buffer) {
    if (buffer == kInvalidInstanceBuffer || buffer > m_retained.size()) return;
    m_retained[buffer - 1] = RetainedBuffer{};
    m_boundInstanceBuffer = nil;
}

void MetalDevice::submitRetained(const RetainedDrawDesc& desc) {
    if (!m_frameActive || desc.buffer == kInvalidInstanceBuffer ||
        desc.buffer > m_retained.size())
        return;
    const RetainedBuffer& rb = m_retained[desc.buffer - 1];
    if (!rb.buffer || desc.count == 0 || desc.first >= rb.count) return;
    ensureEncoder();
    if (!m_encoder) return;
    const size_t count = std::min(desc.count, rb.count - desc.first);
    drawInstances(rb.buffer, static_cast<NSUInteger>(desc.first * sizeof(QuadInstance)), count,
                  desc.textures, desc.textureCount, desc.samplers, desc.blend,
                  desc.viewProjection, desc.lighting, desc.lightingRevision, desc.shader);
}

// ══════════════════════════════════════════════════════════════════════════════
//  Yerel erişim (editörün arayüz arka ucu)
// ══════════════════════════════════════════════════════════════════════════════
NativeDeviceInfo MetalDevice::nativeInfo() const {
    NativeDeviceInfo info;
    info.backend = RenderBackend::Metal;
    info.window = m_window;
    info.device = (__bridge void*)m_device;
    info.queue = (__bridge void*)m_queue;
    info.backbufferFormat = static_cast<std::uint32_t>(m_layer ? m_layer.pixelFormat
                                                               : MTLPixelFormatBGRA8Unorm);
    return info;
}

bool MetalDevice::beginNativePass(NativePass& out) {
    if (!m_frameActive) return false;
    ensureEncoder();
    if (!m_encoder) return false;
    out.commandBuffer = (__bridge void*)m_commandBuffer;
    out.encoder = (__bridge void*)m_encoder;
    return true;
}

bool MetalDevice::nativeTexture(TextureHandle texture, NativeTexture& out) const {
    const TextureEntry* entry = findTexture(texture);
    if (!entry || !entry->texture) return false;
    out = NativeTexture{};
    out.handle = reinterpret_cast<std::uint64_t>((__bridge void*)entry->texture);
    return true;
}

std::unique_ptr<GraphicsDevice> createMetalDevice() {
    return std::make_unique<MetalDevice>();
}
