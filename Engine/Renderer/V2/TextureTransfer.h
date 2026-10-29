#pragma once
#include "RHI/RHITypes.h"
#include "Renderer/V2/ResourcePool.h"
#include <vector>

namespace RenderV2 {
struct ReadbackTag;
using ReadbackTicket=ResourceId<ReadbackTag>;

// The source is borrowed only for this call and copied/consumed before return.
// rowStride0 means tightly packed rows. The last row needs only its texel bytes,
// not trailing padding. A null pixel pointer is allocation-only and requires
// dataBytes=rowStride=0. V2 never accepts an unsized nonnull upload pointer.
struct TextureUpload {
    TextureDesc descriptor;
    std::size_t dataBytes=0,rowStride=0;
};

// Explicit synchronous capture result, RGBA8, row0 at the lower-left origin.
// Shared output of explicit synchronous capture and completed async tickets.
struct ReadbackImage {
    std::vector<unsigned char> rgba;
    int width=0,height=0;
    std::size_t rowStride=0;
    explicit operator bool() const {return width>0 && height>0 && !rgba.empty();}
};
} // namespace RenderV2
