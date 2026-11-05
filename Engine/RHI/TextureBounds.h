#pragma once
#include "RHI/BufferBounds.h"
#include "RHI/RHITypes.h"
#include <limits>

namespace RHI {
inline bool textureExtentFits(int width,int height,std::uint32_t dimension,std::uint64_t bytesPerPixel,
                              std::uint64_t byteLimit=std::numeric_limits<std::ptrdiff_t>::max()) {
    return width>0 && height>0 && std::uint64_t(width)<=dimension && std::uint64_t(height)<=dimension &&
        bufferRangeFits(std::uint64_t(width)*std::uint64_t(height),bytesPerPixel,byteLimit);
}
inline bool validTextureDesc(const TextureDesc& desc,std::uint32_t dimension,std::uint64_t byteLimit) {
    return desc.channels>=1 && desc.channels<=4 &&
        (desc.filter==TextureFilter::Nearest || desc.filter==TextureFilter::Linear || desc.filter==TextureFilter::LinearMipmap) &&
        textureExtentFits(desc.width,desc.height,dimension,4,byteLimit);
}
inline bool validTargetDesc(int width,int height,RenderTargetFormat format,std::uint32_t dimension) {
    return (format==RenderTargetFormat::RGBA8 || format==RenderTargetFormat::RGBA16F) &&
        textureExtentFits(width,height,dimension,format==RenderTargetFormat::RGBA16F?8:4);
}
// RGBA8 upload/readback rows, including padded rows and a short final row.
// A nonzero transfer always requires an explicit byte span in the V2 API.
inline bool pixelRowsFit(std::uint64_t width,std::uint64_t height,std::uint64_t bytesPerPixel,
                         std::uint64_t rowStride,std::uint64_t dataBytes) {
    if(!width || !height || !bytesPerPixel) return false;
    if(!bufferRangeFits(width,bytesPerPixel,dataBytes)) return false;
    const auto rowBytes=width*bytesPerPixel;
    if(!rowStride) rowStride=rowBytes;
    return rowStride>=rowBytes && bufferRangeFits(height-1,rowStride,dataBytes-rowBytes);
}
inline const std::uint8_t* rgbaTexturePixels(const TextureDesc& desc,std::vector<std::uint8_t>& storage) {
    const auto* source=static_cast<const std::uint8_t*>(desc.pixels);
    if(desc.channels==4) return source;
    const auto count=std::size_t(desc.width)*std::size_t(desc.height);storage.assign(count*4,255);
    if(source) for(std::size_t i=0;i<count;++i) {
        auto* output=storage.data()+i*4;const auto* input=source+i*desc.channels;
        output[0]=input[0];output[1]=desc.channels<3?input[0]:input[1];output[2]=desc.channels<3?input[0]:input[2];
        if(desc.channels==2) output[3]=input[1];
    }
    return storage.data();
}
}
