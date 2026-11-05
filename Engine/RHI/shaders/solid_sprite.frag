#version 450
layout(location = 0) flat in uint vPackedColor;
layout(location = 0) out vec4 FragColor;
void main() {
    const vec4 c = unpackUnorm4x8(vPackedColor);
    // Same FP32 premultiplication as batch.frag; no FP16 approximation.
    FragColor = vec4(c.rgb * c.a, c.a);
}
