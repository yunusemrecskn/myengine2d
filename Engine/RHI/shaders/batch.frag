#version 450
// Batch renderer — fragment shader (Vulkan / SPIR-V)
// Doku kodu, aydınlatma bloğu ve gölge haritası düzeni: RHI/RHITypes.h.
// GL (GLDevice.cpp) ve Metal (MetalDevice.mm) sürümleri bununla birebir aynıdır.

layout(location = 0) in vec4 vColor;
layout(location = 1) in vec2 vUV;
layout(location = 2) flat in int vTexCode;
layout(location = 3) in vec2 vWorldPos;
layout(location = 4) flat in vec4 vAxes;

layout(location = 0) out vec4 FragColor;

layout(set = 0, binding = 0) uniform sampler2D u_Textures[16];

layout(set = 1, binding = 0) uniform Lighting {
    vec4 ambient;      // rgb = ortam ışığı, a = 1 → aydınlatma açık
    vec4 info;         // x = ışık sayısı, y = gölge açı kutusu, z = gölge satırı
    vec4 lights[96];   // ışık başına 3 (en çok 32 ışık): konum/yarıçap/yükseklik, renk/zayıflama, gölge
} L;

// Sampler dizisini DEĞİŞKEN indeksle örneklemek, "nonuniform indexing"
// özelliği olmadan taşınabilir değildir. GL yolundaki gibi sabit indeksli
// if-else zinciri her sürücüde tanımlı davranış verir.
vec4 sampleSlot(int s, vec2 uv) {
    if      (s ==  0) return texture(u_Textures[0],  uv);
    else if (s ==  1) return texture(u_Textures[1],  uv);
    else if (s ==  2) return texture(u_Textures[2],  uv);
    else if (s ==  3) return texture(u_Textures[3],  uv);
    else if (s ==  4) return texture(u_Textures[4],  uv);
    else if (s ==  5) return texture(u_Textures[5],  uv);
    else if (s ==  6) return texture(u_Textures[6],  uv);
    else if (s ==  7) return texture(u_Textures[7],  uv);
    else if (s ==  8) return texture(u_Textures[8],  uv);
    else if (s ==  9) return texture(u_Textures[9],  uv);
    else if (s == 10) return texture(u_Textures[10], uv);
    else if (s == 11) return texture(u_Textures[11], uv);
    else if (s == 12) return texture(u_Textures[12], uv);
    else if (s == 13) return texture(u_Textures[13], uv);
    else if (s == 14) return texture(u_Textures[14], uv);
    return texture(u_Textures[15], uv);
}

vec2 slotSize(int s) {
    if (s ==  0) return vec2(textureSize(u_Textures[0], 0));
    else if (s ==  1) return vec2(textureSize(u_Textures[1], 0));
    else if (s ==  2) return vec2(textureSize(u_Textures[2], 0));
    else if (s ==  3) return vec2(textureSize(u_Textures[3], 0));
    else if (s ==  4) return vec2(textureSize(u_Textures[4], 0));
    else if (s ==  5) return vec2(textureSize(u_Textures[5], 0));
    else if (s ==  6) return vec2(textureSize(u_Textures[6], 0));
    else if (s ==  7) return vec2(textureSize(u_Textures[7], 0));
    else if (s ==  8) return vec2(textureSize(u_Textures[8], 0));
    else if (s ==  9) return vec2(textureSize(u_Textures[9], 0));
    else if (s == 10) return vec2(textureSize(u_Textures[10], 0));
    else if (s == 11) return vec2(textureSize(u_Textures[11], 0));
    else if (s == 12) return vec2(textureSize(u_Textures[12], 0));
    else if (s == 13) return vec2(textureSize(u_Textures[13], 0));
    else if (s == 14) return vec2(textureSize(u_Textures[14], 0));
    return vec2(textureSize(u_Textures[15], 0));
}

// Kutupsal gölge haritası (yuva 15): 5 örnekli yumuşatma (PCF).
float shadowFactor(float row, vec2 d, float dist, float soft) {
    const float u = atan(d.y, d.x) * 0.15915494 + 0.5;
    const float v = (row + 0.5) / max(L.info.z, 1.0);
    float lit = 0.0;
    for (int k = -2; k <= 2; ++k) {
        const float uu = fract(u + float(k) * soft / L.info.y);
        const vec2 enc = texture(u_Textures[15], vec2(uu, v)).rg;
        const float occ = (round(enc.r * 255.0) * 256.0 + round(enc.g * 255.0)) / 65535.0;
        lit += dist <= occ + 0.004 ? 1.0 : 0.0;
    }
    return lit * 0.2;
}

void main() {
    const int  slot     = vTexCode & 15;
    const int  nslot    = ((vTexCode >> 4) & 31) - 1;
    const bool unshaded = (vTexCode & 512) != 0;
    vec4 tex = sampleSlot(slot, vUV);
    // Mesafe alanlı yazı (SDF, bit 1024): alfa kenara uzaklıktır (atlas
    // pikseli başına 0.0996). Kenar ekrandaki bir piksel genişliğinde
    // yumuşatılır; genişlik UV türevinden (tekdüze akışta) hesaplanır.
    const vec2 uvStep = fwidth(vUV);
    if ((vTexCode & 1024) != 0) {
        const float w = max(length(uvStep * slotSize(slot)) * 0.0697, 1e-4);
        tex = vec4(1.0, 1.0, 1.0, smoothstep(0.5 - w, 0.5 + w, tex.a));
    }
    vec4 c = tex * vColor;

    if (L.ambient.a > 0.5 && !unshaded) {
        vec3 n = vec3(0.0, 0.0, 1.0);
        const bool normalMapped = nslot >= 0;
        if (normalMapped) {
            const vec3 t = sampleSlot(nslot, vUV).rgb * 2.0 - 1.0;
            n = normalize(vec3(vAxes.xy * t.x + vAxes.zw * t.y, t.z));
        }
        vec3 light = L.ambient.rgb;
        const int count = int(L.info.x);
        for (int i = 0; i < count; ++i) {
            const vec4 pr = L.lights[i * 3];
            const vec4 cf = L.lights[i * 3 + 1];
            const vec4 sh = L.lights[i * 3 + 2];
            const vec2 d = vWorldPos - pr.xy;
            const float dist = length(d) / pr.z;
            if (dist >= 1.0) continue;
            float att = pow(1.0 - dist, cf.w);
            if (normalMapped) att *= max(dot(n, normalize(vec3(-d, pr.w))), 0.0);
            if (sh.x >= 0.0) att *= shadowFactor(sh.x, d, dist, sh.y);
            light += cf.rgb * att;
        }
        c.rgb *= light;
    }
    // Ön-çarpılmış çıktı: karışım modları (RHITypes.h, BlendMode) buna göre.
    FragColor = vec4(c.rgb * c.a, c.a);
}
