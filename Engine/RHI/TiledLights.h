#pragma once
#include "RHI/RHITypes.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <limits>

// Bounded 2D Forward+ light grid. World-space cells avoid camera/viewport
// invalidation and work with rotated views and transparent geometry. A CPU
// light-centric binning pass is cheap for the existing 32-light contract;
// native fragment shaders iterate set bits in the original light order.
namespace TiledLights {
constexpr int Side=16;
struct Block {
    LightingUniforms base; // unchanged public/custom-shader prefix and ABI
    glm::vec4 grid{0.f};   // origin.xy, cells per world unit.zw; z=0 => full list
    std::array<glm::uvec4,Side*Side/4> masks{};
};
static_assert(offsetof(Block,grid)==sizeof(LightingUniforms));
static_assert(offsetof(Block,masks)==sizeof(LightingUniforms)+16);
static_assert(sizeof(Block)==sizeof(LightingUniforms)+16+Side*Side*4);
static_assert(sizeof(Block)<=4096,"Metal setBytes inline buffer limit");

inline bool enabled() {
    const char* value=std::getenv("MYENGINE_TILED_LIGHTS");
    return !value || value[0]!='0';
}
inline Block build(const LightingUniforms& lights,bool useGrid=enabled()) {
    Block result{};result.base=lights;
    if(!useGrid || lights.ambient.a<=.5f || !std::isfinite(lights.info.x) ||
       lights.info.x<8.f || lights.info.x>float(RHI::kMaxLights)) return result;
    const int count=static_cast<int>(lights.info.x);
    double minX=std::numeric_limits<double>::max(),minY=minX,maxX=-minX,maxY=-minX;
    for(int i=0;i<count;++i) {
        const auto p=lights.lights[i].posRadius;
        if(!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z) || p.z<=0) return result;
        minX=std::min(minX,double(p.x)-p.z);minY=std::min(minY,double(p.y)-p.z);
        maxX=std::max(maxX,double(p.x)+p.z);maxY=std::max(maxY,double(p.y)+p.z);
    }
    const glm::vec4 grid{float(minX),float(minY),float(Side/(maxX-minX)),float(Side/(maxY-minY))};
    for(int i=0;i<4;++i) if(!std::isfinite(grid[i])) return result;
    if(grid.z<=0 || grid.w<=0) return result;
    // Inflate by one cell to cover float endpoint/interpolation roundoff.
    // Clamp edge lookups instead of discarding outside-grid fragments: their
    // exact radius test remains authoritative, including upper boundaries.
    auto cell=[](double value,int pad) {return int(std::clamp(std::floor(value)+pad,0.0,double(Side-1)));};
    unsigned assignments=0;
    for(int i=0;i<count;++i) {
        const auto p=lights.lights[i].posRadius;
        const int x0=cell((double(p.x)-p.z-grid.x)*grid.z,-1),x1=cell((double(p.x)+p.z-grid.x)*grid.z,1);
        const int y0=cell((double(p.y)-p.z-grid.y)*grid.w,-1),y1=cell((double(p.y)+p.z-grid.y)*grid.w,1);
        for(int y=y0;y<=y1;++y) for(int x=x0;x<=x1;++x) {
            const int tile=y*Side+x;result.masks[tile/4][tile%4]|=std::uint32_t(1)<<i;++assignments;
        }
    }
    // Fully overlapping lights cannot benefit from a grid. Keep the original
    // loop rather than paying bit traversal costs with an almost-full mask.
    if(assignments<unsigned(count*Side*Side*3/4)) result.grid=grid;
    return result;
}
} // namespace TiledLights
