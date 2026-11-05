#version 450
#ifdef MYENGINE_HALF_IO
#extension GL_EXT_shader_16bit_storage : require
#extension GL_EXT_shader_explicit_arithmetic_types_float16 : require
#define ColorIO f16vec4
#else
#define ColorIO vec4
#endif
// Batch renderer — vertex shader (Vulkan / SPIR-V)
// Quad başına TEK instance gelir; yerleşim C++ tarafındaki QuadInstance ile
// birebir aynıdır (RHITypes.h). Köşeyi index değeri seçer: index buffer
// 0,1,2, 2,3,0 → gl_VertexIndex ∈ {0,1,2,3} = BL, BR, TR, TL.

#ifdef MYENGINE_PULL_SPRITES
struct SpriteTransform {vec4 center;vec4 axes;};
struct SpriteAppearance {vec4 uvRect;uint color;float texIndex;uvec2 reserved;};
layout(std430,set=2,binding=0) readonly buffer Transforms {SpriteTransform transforms[];};
layout(std430,set=2,binding=1) readonly buffer Appearances {SpriteAppearance appearances[];};
layout(std430,set=2,binding=2) readonly buffer DrawOrder {uvec2 drawOrder[];};
#else
layout(location = 0) in vec3  iCenter;     // dünya merkezi (z = çizim z'si)
layout(location = 1) in float iTexIndex;   // doku kodu (RHITypes.h, packTexCode)
layout(location = 2) in vec4  iAxes;       // xy = X ekseni·genişlik, zw = Y ekseni·yükseklik
layout(location = 3) in vec4  iUVRect;     // xy = uvOffset, zw = uvSize
#ifdef MYENGINE_PACKED_SPRITE_COLOR
layout(location = 4) in uint iColor0;
#else
layout(location = 4) in vec4  iColor0;     // köşe renkleri (R8G8B8A8_UNORM): BL
#endif

#ifndef MYENGINE_SPRITE_STREAMS
layout(location = 5) in vec4  iColor1;     // BR
layout(location = 6) in vec4  iColor2;     // TR
layout(location = 7) in vec4  iColor3;     // TL
#endif
#endif
// Match the built-in fragment specialization. Custom shaders use the full
// vertex path; unlit batches skip normal-frame and screen-space work.
layout(constant_id = 0) const uint kUnlit = 0u;

layout(push_constant) uniform PushConstants {
    mat4  viewProjection;
    float flipY;
} pc;

#ifdef MYENGINE_PACKED_SPRITE_COLOR
layout(location = 0) flat out uint vPackedColor;
#else
#ifdef MYENGINE_FLAT_SPRITE_COLOR
layout(location = 0) flat out ColorIO vColor;
#else
layout(location = 0) out ColorIO vColor;
#endif
#endif
layout(location = 1) out vec2 vUV;
layout(location = 2) flat out int vTexCode;
layout(location = 3) out vec2 vWorldPos;        // aydınlatma: piksel dünya konumu
layout(location = 4) flat out vec4 vAxes;       // normal map: yerel X/Y'nin dünya yönleri
layout(location = 5) out vec2 vScreenUV;       // kullanıcı shader\'ları: SCREEN_UV (0,0 = sol alt)

const vec2 kLocal[4] = vec2[4](vec2(-0.5, -0.5), vec2( 0.5, -0.5),
                               vec2( 0.5,  0.5), vec2(-0.5,  0.5));

void main() {
#ifdef MYENGINE_PULL_SPRITES
    const uvec2 entry=drawOrder[gl_InstanceIndex];
    const vec3 iCenter=transforms[entry.x].center.xyz;
    const vec4 iAxes=transforms[entry.x].axes;
    const vec4 iUVRect=appearances[entry.x].uvRect;
#ifdef MYENGINE_PACKED_SPRITE_COLOR
    const uint iColor0=appearances[entry.x].color;
#else
    const vec4 iColor0=unpackUnorm4x8(appearances[entry.x].color);
#endif
    const float iTexIndex=float(entry.y);
#endif
    const int  vid   = gl_VertexIndex & 3;
    const vec2 local = kLocal[vid];

#ifdef MYENGINE_PACKED_SPRITE_COLOR
    vPackedColor=iColor0;
#elif defined(MYENGINE_SPRITE_STREAMS)
    vColor = ColorIO(iColor0);
#else
    const vec4 colors[4] = vec4[4](iColor0, iColor1, iColor2, iColor3);
    vColor = ColorIO(colors[vid]);
#endif
    vUV       = iUVRect.xy + iUVRect.zw * (local + 0.5);
    vTexCode  = int(iTexIndex + 0.5);

    const vec2 pos = iCenter.xy + iAxes.xy * local.x + iAxes.zw * local.y;
    vWorldPos = kUnlit != 0u ? vec2(0.0) : pos;
    // UV ile çevrilmiş (aynalı) sprite'ta normal'in o ekseni de ters döner.
    vAxes = vec4(1.0, 0.0, 0.0, 1.0);
    if (kUnlit == 0u)
        vAxes = vec4(iAxes.xy / max(length(iAxes.xy), 1e-6) * (iUVRect.z < 0.0 ? -1.0 : 1.0),
                     iAxes.zw / max(length(iAxes.zw), 1e-6) * (iUVRect.w < 0.0 ? -1.0 : 1.0));
    vec4 clip = pc.viewProjection * vec4(pos, iCenter.z, 1.0);
    // Vulkan NDC'sinde +Y aşağıdır ve z ∈ [0, w]'dir; motor GL kuralına göre
    // matris ürettiği için dönüşümü burada kapatıyoruz. flipY, swapchain'de
    // -1, offscreen hedeflerde +1 olur (bkz. VulkanDevice::submitBatch).
    // Ekran koordinatı GL kuralıyla (çevirmeden önce): her backend'de aynı.
    vScreenUV = kUnlit != 0u ? vec2(0.0) : clip.xy / clip.w * 0.5 + 0.5;
    clip.y *= pc.flipY;
    clip.z  = (clip.z + clip.w) * 0.5;
    gl_Position = clip;
}
