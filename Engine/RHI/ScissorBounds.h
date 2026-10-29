#pragma once
#include <algorithm>
#include <cstdint>

namespace RHI {
struct ScissorBounds {
    int x=0,y=0,width=0,height=0;
};

// Clip in wide arithmetic before converting to native unsigned extents.
// Rectangles use the RHI's bottom-left origin; backbuffers need a Y flip.
inline ScissorBounds clippedScissor(int x,int y,int width,int height,
                                    int targetWidth,int targetHeight,bool flipY=false) {
    using Wide=std::int64_t;
    const Wide tw=std::max(targetWidth,0),th=std::max(targetHeight,0);
    const Wide w=std::max(width,0),h=std::max(height,0);
    const Wide left=x,bottom=flipY?th-(Wide(y)+h):Wide(y);
    const auto x0=std::clamp(left,Wide(0),tw),x1=std::clamp(left+w,Wide(0),tw);
    const auto y0=std::clamp(bottom,Wide(0),th),y1=std::clamp(bottom+h,Wide(0),th);
    return {int(x0),int(y0),int(x1-x0),int(y1-y0)};
}
}
