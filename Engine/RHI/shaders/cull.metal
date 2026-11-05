#include <metal_stdlib>
using namespace metal;
struct CullSprite { float4 centerTex; float4 axes; float4 uv; uint4 colors; };
struct CullParams { float4 bounds; uint count; uint first; uint phase; uint pad; };
kernel void compactSprites(device const CullSprite* src [[buffer(0)]],
                           device CullSprite* dst [[buffer(1)]],
                           device uint* scratch [[buffer(2)]],
                           device uint* args [[buffer(3)]],
                           constant CullParams& p [[buffer(4)]],
                           uint i [[thread_position_in_grid]],
                           uint lane [[thread_index_in_threadgroup]],
                           uint group [[threadgroup_position_in_grid]]) {
    uint groups=(p.count+255)/256;
    if (p.phase==1) {
        if (i==0) {
            uint total=0;
            for(uint g=0;g<groups;++g) { uint n=scratch[p.count+g]; scratch[p.count+g]=total; total+=n; }
            args[0]=6; args[1]=total; args[2]=0; args[3]=0; args[4]=0;
        }
        return;
    }
    if (p.phase==2) {
        if (i<p.count) {
            uint local=scratch[i];
            if ((local&0x80000000u)!=0) dst[scratch[p.count+group]+(local&0x7fffffffu)-1]=src[p.first+i];
        }
        return;
    }
    threadgroup uint prefix[256];
    bool visible=false;
    if (i<p.count) {
        CullSprite q=src[p.first+i];
        float2 ext=(abs(q.axes.xy)+abs(q.axes.zw))*.5f;
        visible=!(q.centerTex.x+ext.x<p.bounds.x || q.centerTex.y+ext.y<p.bounds.y ||
                  q.centerTex.x-ext.x>p.bounds.z || q.centerTex.y-ext.y>p.bounds.w);
    }
    prefix[lane]=visible?1:0;
    threadgroup_barrier(mem_flags::mem_threadgroup);
    for(uint step=1;step<256;step<<=1) {
        uint add=lane>=step?prefix[lane-step]:0;
        threadgroup_barrier(mem_flags::mem_threadgroup);
        prefix[lane]+=add;
        threadgroup_barrier(mem_flags::mem_threadgroup);
    }
    if (i<p.count) scratch[i]=prefix[lane] | (visible?0x80000000u:0u);
    if (lane==255) scratch[p.count+group]=prefix[255];
}
