#version 450
#ifdef MYENGINE_HALF_IO
#extension GL_EXT_shader_16bit_storage : require
#extension GL_EXT_shader_explicit_arithmetic_types_float16 : require
#define ColorIO f16vec4
#else
#define ColorIO vec4
#endif
// Mesh (üçgen listesi) — vertex shader (Vulkan / SPIR-V)
// Köşe düzeni C++ tarafındaki MeshVertex ile birebir (RHITypes.h). Fragment
// aşaması batch.frag'dir: çıkışlar onunla aynı konum ve türdedir.

layout(location = 0) in vec3  aPosition;   // dünya konumu (z = çizim z'si)
layout(location = 1) in float aTexCode;    // doku kodu (packTexCode)
layout(location = 2) in vec2  aUV;
layout(location = 3) in vec4  aColor;      // R8G8B8A8_UNORM

layout(push_constant) uniform PushConstants {
    mat4  viewProjection;
    float flipY;
} pc;

layout(location = 0) out ColorIO vColor;
layout(location = 1) out vec2 vUV;
layout(location = 2) flat out int vTexCode;
layout(location = 3) out vec2 vWorldPos;
layout(location = 4) flat out vec4 vAxes;   // mesh'te normal map dünya eksenlerinde
layout(location = 5) out vec2 vScreenUV;       // kullanıcı shader\'ları: SCREEN_UV (0,0 = sol alt)

void main() {
    vColor    = ColorIO(aColor);
    vUV       = aUV;
    vTexCode  = int(aTexCode + 0.5);
    vWorldPos = aPosition.xy;
    vAxes     = vec4(1.0, 0.0, 0.0, 1.0);
    vec4 clip = pc.viewProjection * vec4(aPosition, 1.0);
    // Ekran koordinatı GL kuralıyla (çevirmeden önce): her backend'de aynı.
    vScreenUV = clip.xy / clip.w * 0.5 + 0.5;
    clip.y *= pc.flipY;
    clip.z  = (clip.z + clip.w) * 0.5;
    gl_Position = clip;
}
