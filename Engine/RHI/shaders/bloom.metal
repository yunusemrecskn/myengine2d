#include <metal_stdlib>
using namespace metal;
struct BloomParams { uint levels; float threshold; float knee; uint pad; };
kernel void downsampleBloom(texture2d<float,access::sample> source [[texture(0)]],
    texture2d<float,access::write> level0 [[texture(1)]],
    texture2d<float,access::write> level1 [[texture(2)]],
    texture2d<float,access::write> level2 [[texture(3)]],
    texture2d<float,access::write> level3 [[texture(4)]],
    constant BloomParams& pc [[buffer(0)]], uint2 pixel [[thread_position_in_grid]],
    uint2 local [[thread_position_in_threadgroup]]) {
    constexpr sampler linearSampler(coord::normalized,address::clamp_to_edge,filter::linear);
    threadgroup float4 tile[64];
    uint index=local.y*8+local.x;
    uint2 size=uint2(level0.get_width(),level0.get_height());
    float3 c=source.sample(linearSampler,(float2(pixel)+.5)/float2(size),level(0)).rgb;
    float br=max(c.r,max(c.g,c.b)), knee=max(pc.knee,1e-4);
    float soft=clamp(br-pc.threshold+knee,0.0,2*knee);
    soft=soft*soft/(4*knee+1e-5);
    float4 value=float4(half4(float4(c*(max(soft,br-pc.threshold)/max(br,1e-5)),1)));
    tile[index]=value;
    if(all(pixel<size)) level0.write(value,pixel);
    for(uint mip=1;mip<pc.levels;++mip) {
        threadgroup_barrier(mem_flags::mem_threadgroup);
        uint stride=1u<<mip, halfStride=stride>>1;
        bool active=(local.x%stride==0 && local.y%stride==0);
        if(active) value=float4(half4((tile[index]+tile[index+halfStride]+tile[index+halfStride*8]+tile[index+halfStride*9])*.25));
        threadgroup_barrier(mem_flags::mem_threadgroup);
        if(active) {
            tile[index]=value;
            uint2 p=pixel/stride;
            if(mip==1 && all(p<uint2(level1.get_width(),level1.get_height()))) level1.write(value,p);
            if(mip==2 && all(p<uint2(level2.get_width(),level2.get_height()))) level2.write(value,p);
            if(mip==3 && all(p<uint2(level3.get_width(),level3.get_height()))) level3.write(value,p);
        }
    }
}
