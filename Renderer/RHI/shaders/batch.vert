#version 450
// Batch renderer — vertex shader (Vulkan / SPIR-V)
// Quad başına TEK instance gelir; yerleşim C++ tarafındaki QuadInstance ile
// birebir aynıdır (RHITypes.h). Köşeyi index değeri seçer: index buffer
// 0,1,2, 2,3,0 → gl_VertexIndex ∈ {0,1,2,3} = BL, BR, TR, TL.

layout(location = 0) in vec3  iCenter;     // dünya merkezi (z = çizim z'si)
layout(location = 1) in float iTexIndex;   // doku kodu (RHITypes.h, packTexCode)
layout(location = 2) in vec4  iAxes;       // xy = X ekseni·genişlik, zw = Y ekseni·yükseklik
layout(location = 3) in vec4  iUVRect;     // xy = uvOffset, zw = uvSize
layout(location = 4) in vec4  iColor0;     // köşe renkleri (R8G8B8A8_UNORM): BL
layout(location = 5) in vec4  iColor1;     // BR
layout(location = 6) in vec4  iColor2;     // TR
layout(location = 7) in vec4  iColor3;     // TL

layout(push_constant) uniform PushConstants {
    mat4  viewProjection;
    float flipY;
} pc;

layout(location = 0) out vec4 vColor;
layout(location = 1) out vec2 vUV;
layout(location = 2) flat out int vTexCode;
layout(location = 3) out vec2 vWorldPos;        // aydınlatma: piksel dünya konumu
layout(location = 4) flat out vec4 vAxes;       // normal map: yerel X/Y'nin dünya yönleri
layout(location = 5) out vec2 vScreenUV;       // kullanıcı shader\'ları: SCREEN_UV (0,0 = sol alt)

const vec2 kLocal[4] = vec2[4](vec2(-0.5, -0.5), vec2( 0.5, -0.5),
                               vec2( 0.5,  0.5), vec2(-0.5,  0.5));

void main() {
    const int  vid   = gl_VertexIndex & 3;
    const vec2 local = kLocal[vid];

    const vec4 colors[4] = vec4[4](iColor0, iColor1, iColor2, iColor3);
    vColor    = colors[vid];
    vUV       = iUVRect.xy + iUVRect.zw * (local + 0.5);
    vTexCode  = int(iTexIndex + 0.5);

    const vec2 pos = iCenter.xy + iAxes.xy * local.x + iAxes.zw * local.y;
    vWorldPos = pos;
    // UV ile çevrilmiş (aynalı) sprite'ta normal'in o ekseni de ters döner.
    vAxes = vec4(iAxes.xy / max(length(iAxes.xy), 1e-6) * (iUVRect.z < 0.0 ? -1.0 : 1.0),
                 iAxes.zw / max(length(iAxes.zw), 1e-6) * (iUVRect.w < 0.0 ? -1.0 : 1.0));
    vec4 clip = pc.viewProjection * vec4(pos, iCenter.z, 1.0);
    // Vulkan NDC'sinde +Y aşağıdır ve z ∈ [0, w]'dir; motor GL kuralına göre
    // matris ürettiği için dönüşümü burada kapatıyoruz. flipY, swapchain'de
    // -1, offscreen hedeflerde +1 olur (bkz. VulkanDevice::submitBatch).
    // Ekran koordinatı GL kuralıyla (çevirmeden önce): her backend'de aynı.
    vScreenUV = clip.xy / clip.w * 0.5 + 0.5;
    clip.y *= pc.flipY;
    clip.z  = (clip.z + clip.w) * 0.5;
    gl_Position = clip;
}
