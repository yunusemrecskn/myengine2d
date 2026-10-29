#version 450
#ifdef MYENGINE_HALF_IO
#extension GL_EXT_shader_16bit_storage : require
#extension GL_EXT_shader_explicit_arithmetic_types_float16 : require
#define ColorIO f16vec4
#else
#define ColorIO vec4
#endif
#ifdef MYENGINE_INDEXED_TEXTURES
#extension GL_EXT_nonuniform_qualifier : require
#endif
#ifdef MYENGINE_HALF_UNLIT
#extension GL_EXT_shader_explicit_arithmetic_types_float16 : require
#endif
// Batch renderer — fragment shader (Vulkan / SPIR-V)
// Doku kodu, aydınlatma bloğu ve gölge haritası düzeni: RHI/RHITypes.h.
// GL (GLDevice.cpp) ve Metal (MetalDevice.mm) sürümleri bununla birebir aynıdır.

#ifdef MYENGINE_PACKED_SPRITE_COLOR
layout(location = 0) flat in uint vPackedColor;
#define vColor unpackUnorm4x8(vPackedColor)
#else
#ifdef MYENGINE_FLAT_SPRITE_COLOR
layout(location = 0) flat in ColorIO vColorIO;
#else
layout(location = 0) in ColorIO vColorIO;
#endif
#define vColor vec4(vColorIO)
#endif
layout(location = 1) in vec2 vUV;
layout(location = 2) flat in int vTexCode;
layout(location = 3) in vec2 vWorldPos;
layout(location = 4) flat in vec4 vAxes;

layout(location = 0) out vec4 FragColor;
layout(constant_id = 0) const bool kUnlit = false;
layout(constant_id = 1) const uint kSingleSlot = 16;
layout(constant_id = 2) const bool kSolidWhite = false;

#ifdef MYENGINE_INDEXED_TEXTURES
layout(set = 0, binding = 0) uniform sampler2D u_Textures[256];
const int kShadowSlot=255;
#else
layout(set = 0, binding = 0) uniform sampler2D u_Textures[16];
const int kShadowSlot=15;
#endif

layout(set = 1, binding = 0) uniform Lighting {
    vec4 ambient;      // rgb = ortam ışığı, a = 1 → aydınlatma açık
    vec4 info;         // x = ışık sayısı, y = gölge açı kutusu, z = gölge satırı
    vec4 lights[96];   // ışık başına 3 (en çok 32 ışık): konum/yarıçap/yükseklik, renk/zayıflama, gölge
    vec4 user[16];
    vec4 screen;
    vec4 grid;
    uvec4 masks[64];
} L;

// Sampler dizisini DEĞİŞKEN indeksle örneklemek, "nonuniform indexing"
// özelliği olmadan taşınabilir değildir. GL yolundaki gibi sabit indeksli
// if-else zinciri her sürücüde tanımlı davranış verir.
vec4 sampleSlot(int s, vec2 uv) {
    if(kSolidWhite) return vec4(1.0);
#ifdef MYENGINE_INDEXED_TEXTURES
    return texture(u_Textures[nonuniformEXT(s)],uv);
#else
    if (kSingleSlot < 16) return texture(u_Textures[kSingleSlot], uv);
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
#endif
}

vec2 slotSize(int s) {
    if(kSolidWhite) return vec2(1.0);
#ifdef MYENGINE_INDEXED_TEXTURES
    return vec2(textureSize(u_Textures[nonuniformEXT(s)],0));
#else
    if (kSingleSlot < 16) return vec2(textureSize(u_Textures[kSingleSlot], 0));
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
#endif
}

// Kutupsal gölge haritası (yuva 15): 5 örnekli yumuşatma (PCF).
float shadowFactor(float row, vec2 d, float dist, float soft) {
    const float u = atan(d.y, d.x) * 0.15915494 + 0.5;
    const float v = (row + 0.5) / max(L.info.z, 1.0);
    float lit = 0.0;
    for (int k = -2; k <= 2; ++k) {
        const float uu = fract(u + float(k) * soft / L.info.y);
        const vec2 enc = texture(u_Textures[kShadowSlot], vec2(uu, v)).rg;
        const float occ = (round(enc.r * 255.0) * 256.0 + round(enc.g * 255.0)) / 65535.0;
        lit += dist <= occ + 0.004 ? 1.0 : 0.0;
    }
    return lit * 0.2;
}

vec3 lightContribution(int i,vec2 worldPos,vec3 n,bool normalMapped) {
    const vec4 pr=L.lights[i*3],cf=L.lights[i*3+1],sh=L.lights[i*3+2];
    const vec2 d=worldPos-pr.xy;
    const float dist=length(d)/pr.z;
    if(dist>=1.0) return vec3(0.0);
    float att=pow(1.0-dist,cf.w);
    if(normalMapped) att*=max(dot(n,normalize(vec3(-d,pr.w))),0.0);
    if(sh.x>=0.0) att*=shadowFactor(sh.x,d,dist,sh.y);
    return cf.rgb*att;
}

void main() {
#ifdef MYENGINE_INDEXED_TEXTURES
    const int slot=vTexCode&255;
    const int nslot=-1;
#else
    const int  slot     = vTexCode & 15;
    const int  nslot    = ((vTexCode >> 4) & 31) - 1;
#endif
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

    if (!kUnlit && L.ambient.a > 0.5 && !unshaded) {
        vec3 n = vec3(0.0, 0.0, 1.0);
        const bool normalMapped = nslot >= 0;
        if (normalMapped) {
            const vec3 t = sampleSlot(nslot, vUV).rgb * 2.0 - 1.0;
            n = normalize(vec3(vAxes.xy * t.x + vAxes.zw * t.y, t.z));
        }
        vec3 light = L.ambient.rgb;
        const int count = int(L.info.x);
        if(L.grid.z>0.0) {
            const uvec2 cell=uvec2(clamp((vWorldPos-L.grid.xy)*L.grid.zw,vec2(0.0),vec2(15.0)));
            const uint tile=cell.y*16u+cell.x;
            uint mask=L.masks[tile/4u][tile%4u];
            while(mask!=0u) {
                const int i=findLSB(mask);mask&=mask-1u;
                light+=lightContribution(i,vWorldPos,n,normalMapped);
            }
        } else {
            for(int i=0;i<count;++i) light+=lightContribution(i,vWorldPos,n,normalMapped);
        }
        c.rgb *= light;
    }
    // Ön-çarpılmış çıktı: karışım modları (RHITypes.h, BlendMode) buna göre.
#ifdef MYENGINE_HALF_UNLIT
    if (kUnlit) {
        f16vec4 color = f16vec4(tex) * f16vec4(vColor);
        FragColor = vec4(f16vec4(color.rgb * color.a, color.a));
    } else
#endif
    FragColor = vec4(c.rgb * c.a, c.a);
}
