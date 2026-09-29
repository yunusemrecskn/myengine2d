#version 450
// Batch renderer — fragment shader (Vulkan / SPIR-V)

layout(location = 0) in vec4 vColor;
layout(location = 1) in vec2 vUV;
layout(location = 2) flat in int vTexIndex;

layout(location = 0) out vec4 FragColor;

layout(set = 0, binding = 0) uniform sampler2D u_Textures[16];

void main() {
    // Sampler dizisini DEĞİŞKEN indeksle örneklemek, "nonuniform indexing"
    // özelliği olmadan taşınabilir değildir. GL yolundaki gibi sabit indeksli
    // if-else zinciri her sürücüde tanımlı davranış verir.
    vec4 texColor = vec4(1.0);
    if      (vTexIndex ==  0) texColor = texture(u_Textures[0],  vUV);
    else if (vTexIndex ==  1) texColor = texture(u_Textures[1],  vUV);
    else if (vTexIndex ==  2) texColor = texture(u_Textures[2],  vUV);
    else if (vTexIndex ==  3) texColor = texture(u_Textures[3],  vUV);
    else if (vTexIndex ==  4) texColor = texture(u_Textures[4],  vUV);
    else if (vTexIndex ==  5) texColor = texture(u_Textures[5],  vUV);
    else if (vTexIndex ==  6) texColor = texture(u_Textures[6],  vUV);
    else if (vTexIndex ==  7) texColor = texture(u_Textures[7],  vUV);
    else if (vTexIndex ==  8) texColor = texture(u_Textures[8],  vUV);
    else if (vTexIndex ==  9) texColor = texture(u_Textures[9],  vUV);
    else if (vTexIndex == 10) texColor = texture(u_Textures[10], vUV);
    else if (vTexIndex == 11) texColor = texture(u_Textures[11], vUV);
    else if (vTexIndex == 12) texColor = texture(u_Textures[12], vUV);
    else if (vTexIndex == 13) texColor = texture(u_Textures[13], vUV);
    else if (vTexIndex == 14) texColor = texture(u_Textures[14], vUV);
    else if (vTexIndex == 15) texColor = texture(u_Textures[15], vUV);

    // Ön-çarpılmış çıktı: karışım modları (RHITypes.h, BlendMode) buna göre.
    vec4 c = texColor * vColor;
    FragColor = vec4(c.rgb * c.a, c.a);
}
