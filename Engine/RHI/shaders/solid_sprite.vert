#version 450
// Ordinary sprites only: a proven unlit, non-SDF draw of a 1x1 white
// texture needs neither UV derivatives nor texture/lighting varyings.
layout(location = 0) in vec3 iCenter;
layout(location = 2) in vec4 iAxes;
layout(location = 4) in uint iColor;
layout(location = 0) flat out uint vPackedColor;
layout(push_constant) uniform PushConstants {
    mat4 viewProjection;
    float flipY;
} pc;
const vec2 kLocal[4] = vec2[4](vec2(-0.5, -0.5), vec2(0.5, -0.5),
                              vec2(0.5, 0.5), vec2(-0.5, 0.5));
void main() {
    const vec2 local = kLocal[gl_VertexIndex & 3];
    // Keep the general sprite's FP32 position and clip conversion exactly.
    const vec2 pos = iCenter.xy + iAxes.xy * local.x + iAxes.zw * local.y;
    vec4 clip = pc.viewProjection * vec4(pos, iCenter.z, 1.0);
    clip.y *= pc.flipY;
    clip.z = (clip.z + clip.w) * 0.5;
    gl_Position = clip;
    vPackedColor = iColor;
}
