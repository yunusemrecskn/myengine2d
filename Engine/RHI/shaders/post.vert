#version 450
// Tam ekran (post-processing) geçişi — vertex shader (Vulkan / SPIR-V)
// Köşe tamponu yok: üç köşe gl_VertexIndex'ten üretilir ve ekranı örten tek
// bir üçgen çizilir: (-1,-1), (3,-1), (-1,3).

layout(push_constant) uniform Post {
    vec4  params[4];
    float pass;
    float flipY;
} pc;

layout(location = 0) out vec2 vUV;

void main() {
    vec2 pos = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2)) * 2.0 - 1.0;
    vUV = pos * 0.5 + 0.5;
    gl_Position = vec4(pos.x, pos.y * pc.flipY, 0.0, 1.0);
}
