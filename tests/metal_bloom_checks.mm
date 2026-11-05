// Native half-bit readback for bloom equivalence; never used in production.
#include "RHI/GraphicsDevice.h"
#import <Metal/Metal.h>
#include <cstring>
#include <stdexcept>
#include <vector>
std::vector<std::uint16_t> metalReadHalfTexture(GraphicsDevice& device,TextureHandle handle) {
    if(!device.waitIdle()) throw std::runtime_error("Metal half readback drain failed");
    NativeTexture native;if(!device.nativeTexture(handle,native)) throw std::runtime_error("Metal half readback handle failed");
    auto info=device.nativeInfo();id<MTLDevice> gpu=(__bridge id<MTLDevice>)info.device;
    id<MTLCommandQueue> queue=(__bridge id<MTLCommandQueue>)info.queue;
    id<MTLTexture> texture=(__bridge id<MTLTexture>)(void*)(std::uintptr_t)native.handle;
    if(texture.pixelFormat!=MTLPixelFormatRGBA16Float) throw std::runtime_error("Metal half readback format failed");
    const auto row=texture.width*8,stride=(row+255)&~NSUInteger(255);
    auto buffer=[gpu newBufferWithLength:stride*texture.height options:MTLResourceStorageModeShared];
    auto command=[queue commandBuffer];auto blit=[command blitCommandEncoder];
    if(!buffer || !blit) throw std::runtime_error("Metal half readback allocation failed");
    [blit copyFromTexture:texture sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0)
        sourceSize:MTLSizeMake(texture.width,texture.height,1) toBuffer:buffer destinationOffset:0
        destinationBytesPerRow:stride destinationBytesPerImage:0];
    [blit endEncoding];[command commit];[command waitUntilCompleted];
    if(command.status==MTLCommandBufferStatusError) throw std::runtime_error("Metal half readback submission failed");
    std::vector<std::uint16_t> result(texture.width*texture.height*4);
    for(NSUInteger y=0;y<texture.height;++y) std::memcpy(result.data()+y*texture.width*4,static_cast<unsigned char*>(buffer.contents)+y*stride,row);
    return result;
}
