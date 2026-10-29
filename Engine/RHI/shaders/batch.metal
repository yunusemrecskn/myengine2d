#include <metal_stdlib>
using namespace metal;

struct InstanceIn {
    float3 center   [[attribute(0)]];
    float  texIndex [[attribute(1)]];
    float4 axes     [[attribute(2)]];   // xy = X ekseni·genişlik, zw = Y ekseni·yükseklik
    float4 uvRect   [[attribute(3)]];   // xy = uvOffset, zw = uvSize
    float4 color0   [[attribute(4)]];   // BL
    float4 color1   [[attribute(5)]];   // BR
    float4 color2   [[attribute(6)]];   // TR
    float4 color3   [[attribute(7)]];   // TL
};

// Köşe yerel konumu — index buffer 0,1,2, 2,3,0 → vid = BL, BR, TR, TL
constant float2 kLocal[4] = {
    float2(-0.5, -0.5), float2(0.5, -0.5), float2(0.5, 0.5), float2(-0.5, 0.5)
};

struct Uniforms {
    float4x4 viewProjection;
    float    flipY;
};

struct VSOut {
    float4 position [[position]];
    half4  color;
    float2 uv;
    float2 worldPos;                 // aydınlatma: piksel dünya konumu
    float4 axes     [[flat]];        // normal map: yerel X/Y'nin dünya yönleri
    uint   texCode  [[flat]];        // RHITypes.h, packTexCode
};

// Aydınlatma bloğu — RHITypes.h'deki LightingUniforms ile birebir.
struct Lighting {
    float4 ambient;      // rgb = ortam ışığı, a = 1 → aydınlatma açık
    float4 info;         // x = ışık sayısı, y = gölge açı kutusu, z = gölge satırı
    float4 lights[96];   // unchanged LightingUniforms prefix
    float4 user[16];
    float4 screen;
    float4 grid;
    uint4 masks[64];
};

vertex VSOut vs_batch(InstanceIn         in  [[stage_in]],
                      uint               vid [[vertex_id]],
                      constant Uniforms& u   [[buffer(1)]]) {
    const float2 local = kLocal[vid & 3u];
    const float2 xy = in.center.xy + in.axes.xy * local.x + in.axes.zw * local.y;
    float4 clip = u.viewProjection * float4(xy, in.center.z, 1.0);
    clip.y *= u.flipY;
    clip.z  = (clip.z + clip.w) * 0.5;   // GL [-w,w] → Metal [0,w]

    const float4 colors[4] = { in.color0, in.color1, in.color2, in.color3 };
    VSOut out;
    out.position = clip;
    out.color    = half4(colors[vid & 3u]);
    out.uv       = in.uvRect.xy + in.uvRect.zw * (local + 0.5);
    out.worldPos = xy;
    out.axes     = float4(in.axes.xy / max(length(in.axes.xy), 1e-6) * (in.uvRect.z < 0.0 ? -1.0 : 1.0),
                          in.axes.zw / max(length(in.axes.zw), 1e-6) * (in.uvRect.w < 0.0 ? -1.0 : 1.0));
    out.texCode  = uint(in.texIndex + 0.5);
    return out;
}

vertex VSOut vs_batch_unlit(InstanceIn in [[stage_in]], uint vid [[vertex_id]],
                            constant Uniforms& u [[buffer(1)]]) {
    const float2 local = kLocal[vid & 3u];
    const float2 xy = in.center.xy + in.axes.xy * local.x + in.axes.zw * local.y;
    float4 clip = u.viewProjection * float4(xy, in.center.z, 1.0);
    clip.y *= u.flipY;
    clip.z = (clip.z + clip.w) * 0.5;
    const float4 colors[4] = {in.color0, in.color1, in.color2, in.color3};
    VSOut out;
    out.position = clip;
    out.color = half4(colors[vid & 3u]);
    out.uv = in.uvRect.xy + in.uvRect.zw * (local + 0.5);
    out.worldPos = float2(0.0);
    out.axes = float4(1.0, 0.0, 0.0, 1.0);
    out.texCode = uint(in.texIndex + 0.5);
    return out;
}

struct SpriteIn {
    float3 center [[attribute(0)]];
    float texIndex [[attribute(1)]];
    float4 axes [[attribute(2)]];
    float4 uvRect [[attribute(3)]];
    float4 color [[attribute(4)]];
};
vertex VSOut vs_sprite(SpriteIn         in  [[stage_in]],
                      uint               vid [[vertex_id]],
                      constant Uniforms& u   [[buffer(1)]]) {
    const float2 local = kLocal[vid & 3u];
    const float2 xy = in.center.xy + in.axes.xy * local.x + in.axes.zw * local.y;
    float4 clip = u.viewProjection * float4(xy, in.center.z, 1.0);
    clip.y *= u.flipY;
    clip.z  = (clip.z + clip.w) * 0.5;   // GL [-w,w] → Metal [0,w]

    VSOut out;
    out.position = clip;
    out.color    = half4(in.color);
    out.uv       = in.uvRect.xy + in.uvRect.zw * (local + 0.5);
    out.worldPos = xy;
    out.axes     = float4(in.axes.xy / max(length(in.axes.xy), 1e-6) * (in.uvRect.z < 0.0 ? -1.0 : 1.0),
                          in.axes.zw / max(length(in.axes.zw), 1e-6) * (in.uvRect.w < 0.0 ? -1.0 : 1.0));
    out.texCode  = uint(in.texIndex + 0.5);
    return out;
}

vertex VSOut vs_sprite_unlit(SpriteIn in [[stage_in]], uint vid [[vertex_id]],
                            constant Uniforms& u [[buffer(1)]]) {
    const float2 local = kLocal[vid & 3u];
    const float2 xy = in.center.xy + in.axes.xy * local.x + in.axes.zw * local.y;
    float4 clip = u.viewProjection * float4(xy, in.center.z, 1.0);
    clip.y *= u.flipY;
    clip.z = (clip.z + clip.w) * 0.5;
    VSOut out;
    out.position = clip;
    out.color = half4(in.color);
    out.uv = in.uvRect.xy + in.uvRect.zw * (local + 0.5);
    out.worldPos = float2(0.0);
    out.axes = float4(1.0, 0.0, 0.0, 1.0);
    out.texCode = uint(in.texIndex + 0.5);
    return out;
}

// Stable canonical sprite streams plus a compact CPU-sorted draw index list.
struct SpriteTransformData {float4 center;float4 axes;};
struct SpriteAppearanceData {float4 uvRect;uint color;float texIndex;uint2 reserved;};
inline VSOut pullSprite(uint vid,uint iid,constant Uniforms& u,
    const device SpriteTransformData* transforms,const device SpriteAppearanceData* appearances,
    const device uint2* order,bool unlit) {
    const uint2 entry=order[iid];const auto transform=transforms[entry.x];const auto appearance=appearances[entry.x];
    const float2 local=kLocal[vid&3u];
    const float2 xy=transform.center.xy+transform.axes.xy*local.x+transform.axes.zw*local.y;
    float4 clip=u.viewProjection*float4(xy,transform.center.z,1.0);
    clip.y*=u.flipY;clip.z=(clip.z+clip.w)*.5;
    const uint packed=appearance.color;
    const float4 color=float4(packed&255u,(packed>>8u)&255u,(packed>>16u)&255u,packed>>24u)/255.0;
    VSOut out;out.position=clip;out.color=half4(color);
    out.uv=appearance.uvRect.xy+appearance.uvRect.zw*(local+.5);
    out.worldPos=unlit?float2(0):xy;out.axes=float4(1,0,0,1);out.texCode=entry.y;
    if(!unlit) out.axes=float4(transform.axes.xy/max(length(transform.axes.xy),1e-6)*(appearance.uvRect.z<0?-1.0:1.0),
        transform.axes.zw/max(length(transform.axes.zw),1e-6)*(appearance.uvRect.w<0?-1.0:1.0));
    return out;
}
vertex VSOut vs_sprite_pull(uint vid [[vertex_id]],uint iid [[instance_id]],constant Uniforms& u [[buffer(1)]],
    const device SpriteTransformData* transforms [[buffer(0)]],const device SpriteAppearanceData* appearances [[buffer(2)]],
    const device uint2* order [[buffer(3)]]) {return pullSprite(vid,iid,u,transforms,appearances,order,false);}
vertex VSOut vs_sprite_pull_unlit(uint vid [[vertex_id]],uint iid [[instance_id]],constant Uniforms& u [[buffer(1)]],
    const device SpriteTransformData* transforms [[buffer(0)]],const device SpriteAppearanceData* appearances [[buffer(2)]],
    const device uint2* order [[buffer(3)]]) {return pullSprite(vid,iid,u,transforms,appearances,order,true);}

// Mesh (üçgen listesi): köşeler hazır; çıkışlar vs_batch ile aynı (fs_batch ortak).
struct MeshIn {
    float3 position [[attribute(0)]];
    float  texCode  [[attribute(1)]];
    float2 uv       [[attribute(2)]];
    float4 color    [[attribute(3)]];
};

vertex VSOut vs_mesh(MeshIn in [[stage_in]], constant Uniforms& u [[buffer(1)]]) {
    float4 clip = u.viewProjection * float4(in.position, 1.0);
    clip.y *= u.flipY;
    clip.z  = (clip.z + clip.w) * 0.5;
    VSOut out;
    out.position = clip;
    out.color    = half4(in.color);
    out.uv       = in.uv;
    out.worldPos = in.position.xy;
    out.axes     = float4(1.0, 0.0, 0.0, 1.0);
    out.texCode  = uint(in.texCode + 0.5);
    return out;
}

// ── Kullanıcı shader'ları (ShaderCompiler → SPIRV-Cross MSL) ─────────────────
// Fragment girişleri SPIRV-Cross'un adlandırmasıyla eşleşmelidir: konum N →
// [[user(locnN)]], tipler GLSL'deki gibi tam hassasiyet (Renderer/ShaderCompiler.cpp,
// kPrelude). Hesap vs_batch / vs_mesh ile aynıdır.
struct VSOutCustom {
    float4 position  [[position]];
    float4 vColor    [[user(locn0)]];
    float2 vUV       [[user(locn1)]];
    int    vTexCode  [[user(locn2)]];
    float2 vWorldPos [[user(locn3)]];
    float4 vAxes     [[user(locn4), flat]];
    float2 vScreenUV [[user(locn5)]];   // SCREEN_UV (GL kuralı, çevirmeden önce)
};

vertex VSOutCustom vs_batch_custom(InstanceIn         in  [[stage_in]],
                                   uint               vid [[vertex_id]],
                                   constant Uniforms& u   [[buffer(1)]]) {
    const float2 local = kLocal[vid & 3u];
    const float2 xy = in.center.xy + in.axes.xy * local.x + in.axes.zw * local.y;
    float4 clip = u.viewProjection * float4(xy, in.center.z, 1.0);
    VSOutCustom out;
    out.vScreenUV = clip.xy / clip.w * 0.5 + 0.5;
    clip.y *= u.flipY;
    clip.z  = (clip.z + clip.w) * 0.5;
    const float4 colors[4] = { in.color0, in.color1, in.color2, in.color3 };
    out.position  = clip;
    out.vColor    = colors[vid & 3u];
    out.vUV       = in.uvRect.xy + in.uvRect.zw * (local + 0.5);
    out.vWorldPos = xy;
    out.vAxes     = float4(in.axes.xy / max(length(in.axes.xy), 1e-6) * (in.uvRect.z < 0.0 ? -1.0 : 1.0),
                           in.axes.zw / max(length(in.axes.zw), 1e-6) * (in.uvRect.w < 0.0 ? -1.0 : 1.0));
    out.vTexCode  = int(in.texIndex + 0.5);
    return out;
}

vertex VSOutCustom vs_mesh_custom(MeshIn in [[stage_in]], constant Uniforms& u [[buffer(1)]]) {
    float4 clip = u.viewProjection * float4(in.position, 1.0);
    VSOutCustom out;
    out.vScreenUV = clip.xy / clip.w * 0.5 + 0.5;
    clip.y *= u.flipY;
    clip.z  = (clip.z + clip.w) * 0.5;
    out.position  = clip;
    out.vColor    = in.color;
    out.vUV       = in.uv;
    out.vWorldPos = in.position.xy;
    out.vAxes     = float4(1.0, 0.0, 0.0, 1.0);
    out.vTexCode  = int(in.texCode + 0.5);
    return out;
}

// Kutupsal gölge haritası (yuva 15): 5 örnekli yumuşatma (PCF).
static float shadowFactor(texture2d<half> shadowMap, sampler smp, constant Lighting& L,
                          float row, float2 d, float dist, float soft) {
    // SPIR-V Atan2 lowers to precise::atan2 on MoltenVK. Fast atan2 can
    // select the adjacent shadow bin at high resolutions (a full shadow step).
    const float u = precise::atan2(d.y, d.x) * 0.15915494 + 0.5;
    const float v = (row + 0.5) / max(L.info.z, 1.0);
    float lit = 0.0;
    for (int k = -2; k <= 2; ++k) {
        const float uu = fract(u + float(k) * soft / L.info.y);
        const float2 enc = float2(shadowMap.sample(smp, float2(uu, v)).rg);
        const float occ = (round(enc.r * 255.0) * 256.0 + round(enc.g * 255.0)) / 65535.0;
        lit += dist <= occ + 0.004 ? 1.0 : 0.0;
    }
    return lit * 0.2;
}

static float3 lightContribution(constant Lighting& L, int i, float2 worldPos,
                                 float3 n, bool normalMapped,
                                 texture2d<half> shadowMap, sampler shadowSampler) {
    const float4 pr=L.lights[i*3],cf=L.lights[i*3+1],sh=L.lights[i*3+2];
    const float2 d=worldPos-pr.xy;
    const float dist=length(d)/pr.z;
    if(dist>=1.0) return float3(0.0);
    float att=pow(1.0-dist,cf.w);
    if(normalMapped) att*=max(dot(n,normalize(float3(-d,pr.w))),0.0);
    if(sh.x>=0.0) att*=shadowFactor(shadowMap,shadowSampler,L,sh.x,d,dist,sh.y);
    return cf.rgb*att;
}

#ifdef MYENGINE_INDEXED_TEXTURES
struct IndexedResources {
    array<texture2d<half>,256> textures [[id(0)]];
    array<sampler,256> samplers [[id(256)]];
};
constant bool kIndexedUnlit [[function_constant(0)]];
fragment half4 fs_indexed(VSOut in [[stage_in]], constant IndexedResources& resources [[buffer(1)]],
                         constant Lighting& L [[buffer(0)]]) {
    constant auto& textures=resources.textures;
    constant auto& samplers=resources.samplers;
    const uint slot=in.texCode&255u;
    const int nslot=-1;
    const uint shadowSlot=255u;
#else
fragment half4 fs_batch(VSOut in [[stage_in]],
                        array<texture2d<half>, 16> textures [[texture(0)]],
                        array<sampler, 16>         samplers [[sampler(0)]],
                        constant Lighting&         L        [[buffer(0)]]) {
    const uint slot     = in.texCode & 15u;
    #ifdef MYENGINE_ORDINARY_SPRITES
    const int nslot=-1;
    #else
    const int nslot=int((in.texCode >> 4) & 31u)-1;
    #endif
    const uint shadowSlot=15u;
#endif
    const bool unshaded = (in.texCode & 512u) != 0u;
    half4 texColor = textures[slot].sample(samplers[slot], in.uv);
    // Mesafe alanlı yazı (SDF, bit 1024): kenar bir piksel genişliğinde yumuşar;
    // genişlik tam hassasiyetli UV türevinden (GL/Vulkan ile aynı formül).
    #ifndef MYENGINE_ORDINARY_SPRITES
    const float2 uvStep = fwidth(in.uv);
    if ((in.texCode & 1024u) != 0u) {
        const float2 size = float2(textures[slot].get_width(), textures[slot].get_height());
        const float w = max(length(uvStep * size) * 0.0697, 1e-4);
        texColor = half4(1.0h, 1.0h, 1.0h, half(smoothstep(0.5 - w, 0.5 + w, float(texColor.a))));
    }
    #endif
    half4 c = texColor * in.color;

#ifdef MYENGINE_INDEXED_TEXTURES
    if (!kIndexedUnlit && L.ambient.a > 0.5 && !unshaded) {
#else
    if (L.ambient.a > 0.5 && !unshaded) {
#endif
        float3 n = float3(0.0, 0.0, 1.0);
        const bool normalMapped = nslot >= 0;
        if (normalMapped) {
            const float3 t = float3(textures[nslot].sample(samplers[nslot], in.uv).rgb) * 2.0 - 1.0;
            n = normalize(float3(in.axes.xy * t.x + in.axes.zw * t.y, t.z));
        }
        float3 light = L.ambient.rgb;
        const int count = int(L.info.x);
        if(L.grid.z>0.0) {
            const uint2 cell=uint2(clamp((in.worldPos-L.grid.xy)*L.grid.zw,float2(0.0),float2(15.0)));
            const uint tile=cell.y*16u+cell.x;
            uint mask=L.masks[tile/4u][tile%4u];
            while(mask) {
                const int i=int(ctz(mask));mask&=mask-1u;
                light+=lightContribution(L,i,in.worldPos,n,normalMapped,textures[shadowSlot],samplers[shadowSlot]);
            }
        } else {
            for(int i=0;i<count;++i)
                light+=lightContribution(L,i,in.worldPos,n,normalMapped,textures[shadowSlot],samplers[shadowSlot]);
        }
        // Işık 1'i aşabilir: çarpım tam hassasiyette (yarım hassasiyette hata
        // büyür, GL/Vulkan'dan 1/255'ten fazla ayrılırdı).
        const float4 lit = float4(texColor) * float4(in.color);
        c = half4(float4(lit.rgb * light, lit.a));
    }
    // Ön-çarpılmış çıktı: karışım modları (RHITypes.h, BlendMode) buna göre.
    return half4(c.rgb * c.a, c.a);
}


// Built-in PSO variants keep the same color/SDF math; they remove lighting
// resources and dynamic texture selection from common unlit draws.
inline half4 unlitColor(VSOut in, half4 texColor, float2 textureSize) {
    #ifndef MYENGINE_ORDINARY_SPRITES
    const float2 uvStep = fwidth(in.uv);
    if ((in.texCode & 1024u) != 0u) {
        const float w = max(length(uvStep * textureSize) * 0.0697, 1e-4);
        texColor = half4(1.0h, 1.0h, 1.0h, half(smoothstep(0.5 - w, 0.5 + w, float(texColor.a))));
    }
    #endif
    const half4 c = texColor * in.color;
    return half4(c.rgb * c.a, c.a);
}
fragment half4 fs_unlit(VSOut in [[stage_in]], array<texture2d<half>,16> textures [[texture(0)]],
                         array<sampler,16> samplers [[sampler(0)]]) {
    uint slot = in.texCode & 15u;
    return unlitColor(in, textures[slot].sample(samplers[slot], in.uv),
                      float2(textures[slot].get_width(), textures[slot].get_height()));
}
fragment half4 fs_single0(VSOut in [[stage_in]], texture2d<half> tex [[texture(0)]], sampler smp [[sampler(0)]]) {
    return unlitColor(in, tex.sample(smp,in.uv), float2(tex.get_width(),tex.get_height()));
}
fragment half4 fs_single1(VSOut in [[stage_in]], texture2d<half> tex [[texture(1)]], sampler smp [[sampler(1)]]) {
    return unlitColor(in, tex.sample(smp,in.uv), float2(tex.get_width(),tex.get_height()));
}

// Native one-color sprite streams: preserve the existing half color math,
// but carry the canonical RGBA8 word instead of an interpolated half4.
struct PackedSpriteIn {
    float3 center [[attribute(0)]];
    float texIndex [[attribute(1)]];
    float4 axes [[attribute(2)]];
    float4 uvRect [[attribute(3)]];
    uint color [[attribute(4)]];
};
struct PackedSpriteOut {
    float4 position [[position]];
    float2 uv;
    uint color [[flat]];
    uint texCode [[flat]];
};
inline float4 spriteClip(float3 center,float4 axes,float2 local,constant Uniforms& u) {
    const float2 xy=center.xy+axes.xy*local.x+axes.zw*local.y;
    float4 clip=u.viewProjection*float4(xy,center.z,1.0);
    clip.y*=u.flipY;clip.z=(clip.z+clip.w)*0.5;return clip;
}
inline half4 spriteColor(uint value) {
    return half4(float4(value&255u,(value>>8u)&255u,(value>>16u)&255u,value>>24u)/255.0);
}
vertex PackedSpriteOut vs_sprite_packed(PackedSpriteIn in [[stage_in]],uint vid [[vertex_id]],constant Uniforms& u [[buffer(1)]]) {
    const float2 local=kLocal[vid&3u];
    return {spriteClip(in.center,in.axes,local,u),in.uvRect.xy+in.uvRect.zw*(local+0.5),in.color,uint(in.texIndex+0.5)};
}
vertex PackedSpriteOut vs_sprite_pull_packed(uint vid [[vertex_id]],uint iid [[instance_id]],constant Uniforms& u [[buffer(1)]],
    const device SpriteTransformData* transforms [[buffer(0)]],const device SpriteAppearanceData* appearances [[buffer(2)]],
    const device uint2* order [[buffer(3)]]) {
    const uint2 entry=order[iid];const auto t=transforms[entry.x];const auto a=appearances[entry.x];
    const float2 local=kLocal[vid&3u];
    return {spriteClip(t.center.xyz,t.axes,local,u),a.uvRect.xy+a.uvRect.zw*(local+0.5),a.color,entry.y};
}
inline half4 packedUnlitColor(PackedSpriteOut in,half4 tex,float2 size) {
    VSOut reference{};reference.color=spriteColor(in.color);reference.uv=in.uv;reference.texCode=in.texCode;
    return unlitColor(reference,tex,size);
}
fragment half4 fs_sprite_packed(PackedSpriteOut in [[stage_in]],array<texture2d<half>,16> textures [[texture(0)]],array<sampler,16> samplers [[sampler(0)]]) {
    const uint slot=in.texCode&15u;
    return packedUnlitColor(in,textures[slot].sample(samplers[slot],in.uv),float2(textures[slot].get_width(),textures[slot].get_height()));
}
fragment half4 fs_sprite_packed_single0(PackedSpriteOut in [[stage_in]],texture2d<half> tex [[texture(0)]],sampler smp [[sampler(0)]]) {
    return packedUnlitColor(in,tex.sample(smp,in.uv),float2(tex.get_width(),tex.get_height()));
}
fragment half4 fs_sprite_packed_single1(PackedSpriteOut in [[stage_in]],texture2d<half> tex [[texture(1)]],sampler smp [[sampler(1)]]) {
    return packedUnlitColor(in,tex.sample(smp,in.uv),float2(tex.get_width(),tex.get_height()));
}
struct SolidSpriteIn {float3 center [[attribute(0)]];float4 axes [[attribute(2)]];uint color [[attribute(4)]];};
struct SolidSpriteOut {float4 position [[position]];uint color [[flat]];};
vertex SolidSpriteOut vs_sprite_solid(SolidSpriteIn in [[stage_in]],uint vid [[vertex_id]],constant Uniforms& u [[buffer(1)]]) {
    return {spriteClip(in.center,in.axes,kLocal[vid&3u],u),in.color};
}
vertex SolidSpriteOut vs_sprite_pull_solid(uint vid [[vertex_id]],uint iid [[instance_id]],constant Uniforms& u [[buffer(1)]],
    const device SpriteTransformData* transforms [[buffer(0)]],const device SpriteAppearanceData* appearances [[buffer(2)]],
    const device uint2* order [[buffer(3)]]) {
    const uint index=order[iid].x;const auto t=transforms[index];
    return {spriteClip(t.center.xyz,t.axes,kLocal[vid&3u],u),appearances[index].color};
}
fragment half4 fs_sprite_solid(SolidSpriteOut in [[stage_in]]) {
    const half4 c=spriteColor(in.color);return half4(c.rgb*c.a,c.a);
}

#ifdef MYENGINE_INDEXED_TEXTURES
// Ordinary indexed sprites do not carry SDF or normal-map data. Keep the
// large resource table while removing unused vertex outputs and lighting.
fragment half4 fs_indexed_packed(PackedSpriteOut in [[stage_in]],
                                constant IndexedResources& resources [[buffer(1)]]) {
    const uint slot=in.texCode&255u;
    const half4 color=resources.textures[slot].sample(resources.samplers[slot],in.uv)*spriteColor(in.color);
    return half4(color.rgb*color.a,color.a);
}
#endif

// Non-instanced indexed geometry keeps the same canonical 32+32 byte streams.
// A persistent 0,1,2,2,3,0 index pattern exposes adjacent sprites to a single
// vertex work stream, without CPU vertex expansion or coordinate compression.
inline VSOut linearSprite(uint vid,constant Uniforms& u,
    const device SpriteTransformData* transforms,const device SpriteAppearanceData* appearances,bool unlit) {
    const uint index=vid>>2u;const auto t=transforms[index];const auto a=appearances[index];
    const float2 local=kLocal[vid&3u];const float2 xy=t.center.xy+t.axes.xy*local.x+t.axes.zw*local.y;
    VSOut out;out.position=spriteClip(t.center.xyz,t.axes,local,u);out.color=spriteColor(a.color);
    out.uv=a.uvRect.xy+a.uvRect.zw*(local+0.5);out.worldPos=unlit?float2(0):xy;
    out.axes=unlit?float4(1,0,0,1):float4(t.axes.xy/max(length(t.axes.xy),1e-6)*(a.uvRect.z<0?-1.0:1.0),
        t.axes.zw/max(length(t.axes.zw),1e-6)*(a.uvRect.w<0?-1.0:1.0));
    out.texCode=uint(a.texIndex+0.5);return out;
}
vertex VSOut vs_sprite_linear(uint vid [[vertex_id]],constant Uniforms& u [[buffer(1)]],
    const device SpriteTransformData* t [[buffer(0)]],const device SpriteAppearanceData* a [[buffer(2)]]) {return linearSprite(vid,u,t,a,false);}
vertex VSOut vs_sprite_linear_unlit(uint vid [[vertex_id]],constant Uniforms& u [[buffer(1)]],
    const device SpriteTransformData* t [[buffer(0)]],const device SpriteAppearanceData* a [[buffer(2)]]) {return linearSprite(vid,u,t,a,true);}
vertex PackedSpriteOut vs_sprite_linear_packed(uint vid [[vertex_id]],constant Uniforms& u [[buffer(1)]],
    const device SpriteTransformData* transforms [[buffer(0)]],const device SpriteAppearanceData* appearances [[buffer(2)]]) {
    const uint index=vid>>2u;const auto t=transforms[index];const auto a=appearances[index];const float2 local=kLocal[vid&3u];
    return {spriteClip(t.center.xyz,t.axes,local,u),a.uvRect.xy+a.uvRect.zw*(local+0.5),a.color,uint(a.texIndex+0.5)};
}
vertex SolidSpriteOut vs_sprite_linear_solid(uint vid [[vertex_id]],constant Uniforms& u [[buffer(1)]],
    const device SpriteTransformData* t [[buffer(0)]],const device SpriteAppearanceData* a [[buffer(2)]]) {
    const uint index=vid>>2u;return {spriteClip(t[index].center.xyz,t[index].axes,kLocal[vid&3u],u),a[index].color};
}

vertex VSOut vs_sprite_linear_pull(uint vid [[vertex_id]],constant Uniforms& u [[buffer(1)]],
    const device SpriteTransformData* t [[buffer(0)]],const device SpriteAppearanceData* a [[buffer(2)]],
    const device uint2* order [[buffer(3)]]) {return pullSprite(vid,vid>>2u,u,t,a,order,false);}
vertex VSOut vs_sprite_linear_pull_unlit(uint vid [[vertex_id]],constant Uniforms& u [[buffer(1)]],
    const device SpriteTransformData* t [[buffer(0)]],const device SpriteAppearanceData* a [[buffer(2)]],
    const device uint2* order [[buffer(3)]]) {return pullSprite(vid,vid>>2u,u,t,a,order,true);}
vertex PackedSpriteOut vs_sprite_linear_pull_packed(uint vid [[vertex_id]],constant Uniforms& u [[buffer(1)]],
    const device SpriteTransformData* transforms [[buffer(0)]],const device SpriteAppearanceData* appearances [[buffer(2)]],
    const device uint2* order [[buffer(3)]]) {
    const auto entry=order[vid>>2u];const auto t=transforms[entry.x];const auto a=appearances[entry.x];const float2 local=kLocal[vid&3u];
    return {spriteClip(t.center.xyz,t.axes,local,u),a.uvRect.xy+a.uvRect.zw*(local+0.5),a.color,entry.y};
}
vertex SolidSpriteOut vs_sprite_linear_pull_solid(uint vid [[vertex_id]],constant Uniforms& u [[buffer(1)]],
    const device SpriteTransformData* t [[buffer(0)]],const device SpriteAppearanceData* a [[buffer(2)]],
    const device uint2* order [[buffer(3)]]) {
    const uint index=order[vid>>2u].x;return {spriteClip(t[index].center.xyz,t[index].axes,kLocal[vid&3u],u),a[index].color};
}

// ── Tam ekran (post-processing) geçişi — shaders/post.* ile birebir aynı ─────
struct PostUniforms {
    float4 params[4];
    float  pass;
    float  flipY;
    float2 _pad;
};

struct PostOut {
    float4 position [[position]];
    float2 uv;
};

vertex PostOut vs_post(uint vid [[vertex_id]], constant PostUniforms& u [[buffer(0)]]) {
    const float2 pos = float2(float((vid << 1) & 2u), float(vid & 2u)) * 2.0 - 1.0;
    PostOut o;
    o.uv = pos * 0.5 + 0.5;
    o.position = float4(pos.x, pos.y * u.flipY, 0.0, 1.0);
    return o;
}

// Exact intermediate half quantization and pixel-center coordinates match
// downsampleBloom. Raster targets remain compressible on pre-M5 Apple GPUs.
constant bool kBloomExtract [[function_constant(9)]];
fragment float4 fs_bloom_raster(PostOut in [[stage_in]],constant PostUniforms& u [[buffer(0)]],
    texture2d<float> source [[texture(0)]]) {
    constexpr sampler linearSampler(coord::normalized,address::clamp_to_edge,filter::linear);
    const float2 uv=in.position.xy/u.params[0].xy;
    const uint2 pixel=uint2(in.position.xy)*2u;
    const float3 c=kBloomExtract?source.sample(linearSampler,uv,level(0)).rgb:
        (source.read(pixel).rgb+source.read(pixel+uint2(1,0)).rgb+source.read(pixel+uint2(0,1)).rgb+source.read(pixel+uint2(1,1)).rgb)*.25;
    if(kBloomExtract) {
        const float br=max(c.r,max(c.g,c.b)),knee=max(u.params[0].w,1e-4);
        float soft=clamp(br-u.params[0].z+knee,0.0,2*knee);
        soft=soft*soft/(4*knee+1e-5);
        return float4(half4(float4(c*(max(soft,br-u.params[0].z)/max(br,1e-5)),1)));
    }
    return float4(half4(float4(c,1)));
}

constant int kPostPass [[function_constant(7)]];
constant uint kPostFeatures [[function_constant(8)]];

fragment float4 fs_post(PostOut in [[stage_in]],
                        constant PostUniforms& u [[buffer(0)]],
                        texture2d<float> tex0 [[texture(0)]],
                        texture2d<float> tex1 [[texture(1)]],
                        sampler s0 [[sampler(0)]],
                        sampler s1 [[sampler(1)]]) {
    const int pass = kPostPass;
    const float2 uv = in.uv;
    const float4 p0 = u.params[0];

    if (pass == 1 || pass == 5) {
        const float2 t = p0.xy * 0.5;
        float3 c;
        if (pass == 5) c = tex0.sample(s0, uv).rgb;
        else {
        c = tex0.sample(s0, uv + float2(-t.x, -t.y)).rgb + tex0.sample(s0, uv + float2(t.x, -t.y)).rgb +
                   tex0.sample(s0, uv + float2(-t.x,  t.y)).rgb + tex0.sample(s0, uv + float2(t.x,  t.y)).rgb;
        c *= 0.25;
        }
        const float br = max(c.r, max(c.g, c.b));
        const float knee = max(p0.w, 1e-4);
        float soft = clamp(br - p0.z + knee, 0.0, 2.0 * knee);
        soft = soft * soft / (4.0 * knee + 1e-5);
        const float contrib = max(soft, br - p0.z) / max(br, 1e-5);
        return float4(c * contrib, 1.0);
    }
    if (pass == 6) return float4(tex0.sample(s0, uv).rgb, 1.0);
    if (pass == 2) {
        const float2 h = p0.xy * 0.5;
        float3 s = tex0.sample(s0, uv).rgb * 4.0;
        s += tex0.sample(s0, uv - h).rgb;
        s += tex0.sample(s0, uv + h).rgb;
        s += tex0.sample(s0, uv + float2(h.x, -h.y)).rgb;
        s += tex0.sample(s0, uv - float2(h.x, -h.y)).rgb;
        return float4(s * 0.125, 1.0);
    }
    if (pass == 3) {
        const float2 h = p0.xy * 0.5 * p0.z;
        float3 s = tex0.sample(s0, uv + float2(-2.0 * h.x, 0.0)).rgb;
        s += tex0.sample(s0, uv + float2(-h.x,  h.y)).rgb * 2.0;
        s += tex0.sample(s0, uv + float2(0.0,  2.0 * h.y)).rgb;
        s += tex0.sample(s0, uv + float2( h.x,  h.y)).rgb * 2.0;
        s += tex0.sample(s0, uv + float2( 2.0 * h.x, 0.0)).rgb;
        s += tex0.sample(s0, uv + float2( h.x, -h.y)).rgb * 2.0;
        s += tex0.sample(s0, uv + float2(0.0, -2.0 * h.y)).rgb;
        s += tex0.sample(s0, uv + float2(-h.x, -h.y)).rgb * 2.0;
        return float4(s / 12.0, 1.0);
    }
    if (pass == 4) {
        float3 c = tex0.sample(s0, uv).rgb;
        if ((kPostFeatures & 1u) != 0u) c += tex1.sample(s1, uv).rgb * p0.x;
        const float4 p1 = u.params[1];
        const float4 p2 = u.params[2];
        const float4 p3 = u.params[3];
        if ((kPostFeatures & 2u) != 0u) {
            c *= p1.x;
            c = (c - 0.5) * p1.y + 0.5;
            const float l = dot(c, float3(0.2126, 0.7152, 0.0722));
            c = mix(float3(l), c, p1.z);
            c *= p2.rgb;
        }
        if ((kPostFeatures & 4u) != 0u) {
            const float2 aspect = float2(p2.w, 1.0);
            const float d = length((uv - 0.5) * 2.0 * aspect) / length(aspect);
            const float v = smoothstep(clamp(1.0 - p0.w, 0.0, 0.99), 1.0, d);
            c = mix(c, p3.rgb, v * p0.z);
        }
        return float4(max(c, float3(0.0)), 1.0);
    }
    return tex0.sample(s0, uv);
}
