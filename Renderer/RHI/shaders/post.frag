#version 450
// Tam ekran (post-processing) geçişi — fragment shader (Vulkan / SPIR-V)
// Geçiş türleri ve parametreler: Renderer/RHI/RHITypes.h (PostPass).
// GL (GLDevice.cpp) ve Metal (MetalDevice.mm) sürümleri bununla birebir aynıdır.

layout(push_constant) uniform Post {
    vec4  params[4];
    float pass;
    float flipY;
} pc;

layout(set = 0, binding = 0) uniform sampler2D uTex0;
layout(set = 0, binding = 1) uniform sampler2D uTex1;

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 FragColor;

void main() {
    const int pass = int(pc.pass + 0.5);
    const vec2 uv = vUV;
    const vec4 p0 = pc.params[0];

    if (pass == 1) {
        // Prefilter: 4 örnekli küçültme + yumuşak eşik (diz).
        const vec2 t = p0.xy * 0.5;
        vec3 c = texture(uTex0, uv + vec2(-t.x, -t.y)).rgb + texture(uTex0, uv + vec2(t.x, -t.y)).rgb +
                 texture(uTex0, uv + vec2(-t.x,  t.y)).rgb + texture(uTex0, uv + vec2(t.x,  t.y)).rgb;
        c *= 0.25;
        const float br = max(c.r, max(c.g, c.b));
        const float knee = max(p0.w, 1e-4);
        float soft = clamp(br - p0.z + knee, 0.0, 2.0 * knee);
        soft = soft * soft / (4.0 * knee + 1e-5);
        const float contrib = max(soft, br - p0.z) / max(br, 1e-5);
        FragColor = vec4(c * contrib, 1.0);
        return;
    }
    if (pass == 2) {
        // Dual-Kawase küçültme.
        const vec2 h = p0.xy * 0.5;
        vec3 s = texture(uTex0, uv).rgb * 4.0;
        s += texture(uTex0, uv - h).rgb;
        s += texture(uTex0, uv + h).rgb;
        s += texture(uTex0, uv + vec2(h.x, -h.y)).rgb;
        s += texture(uTex0, uv - vec2(h.x, -h.y)).rgb;
        FragColor = vec4(s * 0.125, 1.0);
        return;
    }
    if (pass == 3) {
        // Dual-Kawase büyütme; hedefe EKLENİR (seviyeler birikir).
        const vec2 h = p0.xy * 0.5 * p0.z;
        vec3 s = texture(uTex0, uv + vec2(-2.0 * h.x, 0.0)).rgb;
        s += texture(uTex0, uv + vec2(-h.x,  h.y)).rgb * 2.0;
        s += texture(uTex0, uv + vec2(0.0,  2.0 * h.y)).rgb;
        s += texture(uTex0, uv + vec2( h.x,  h.y)).rgb * 2.0;
        s += texture(uTex0, uv + vec2( 2.0 * h.x, 0.0)).rgb;
        s += texture(uTex0, uv + vec2( h.x, -h.y)).rgb * 2.0;
        s += texture(uTex0, uv + vec2(0.0, -2.0 * h.y)).rgb;
        s += texture(uTex0, uv + vec2(-h.x, -h.y)).rgb * 2.0;
        FragColor = vec4(s / 12.0, 1.0);
        return;
    }
    if (pass == 4) {
        // Birleştirme: sahne + parlama → renk ayarı → vinyet.
        vec3 c = texture(uTex0, uv).rgb;
        if (p0.y > 0.5) c += texture(uTex1, uv).rgb * p0.x;
        const vec4 p1 = pc.params[1];
        const vec4 p2 = pc.params[2];
        const vec4 p3 = pc.params[3];
        if (p1.w > 0.5) {
            c *= p1.x;
            c = (c - 0.5) * p1.y + 0.5;
            const float l = dot(c, vec3(0.2126, 0.7152, 0.0722));
            c = mix(vec3(l), c, p1.z);
            c *= p2.rgb;
        }
        if (p3.w > 0.5) {
            const vec2 aspect = vec2(p2.w, 1.0);
            const float d = length((uv - 0.5) * 2.0 * aspect) / length(aspect);   // köşe = 1
            const float v = smoothstep(clamp(1.0 - p0.w, 0.0, 0.99), 1.0, d);
            c = mix(c, p3.rgb, v * p0.z);
        }
        FragColor = vec4(max(c, vec3(0.0)), 1.0);
        return;
    }
    FragColor = texture(uTex0, uv);   // Copy
}
