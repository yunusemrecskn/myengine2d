#pragma once
#include <cstddef>
#include <cstdint>
#include <limits>

namespace RHI {
constexpr std::uint64_t grownBufferCapacity(std::uint64_t requested,std::uint64_t minimum,std::uint64_t maximum) {
    if(!maximum || requested>maximum) return 0;
    auto capacity=minimum<maximum?minimum:maximum;
    if(!capacity) capacity=1;
    while(capacity<requested) {
        if(capacity>maximum/2) return requested;
        capacity*=2;
    }
    return capacity;
}
// Division before multiplication also covers rounded allocation capacities.
constexpr bool bufferRangeFits(std::uint64_t count, std::uint64_t stride,
                               std::uint64_t limit, std::uint64_t offset = 0) {
    return stride != 0 && offset <= limit && count <= (limit - offset) / stride;
}

struct StorageWindow {
    std::uint64_t offset=0,range=0,first=0;
    explicit operator bool() const { return range!=0; }
};
// Power-of-two element/alignment contract used by the 64-byte culling stream.
constexpr StorageWindow storageWindow(std::uint64_t first,std::uint64_t count,std::uint64_t stride,
                                     std::uint64_t alignment,std::uint64_t limit,std::uint64_t bufferBytes) {
    if(!count || !stride || !alignment || (stride&(stride-1)) || (alignment&(alignment-1)) ||
       !bufferRangeFits(first,stride,bufferBytes)) return {};
    const auto byte=first*stride;
    if(!bufferRangeFits(count,stride,bufferBytes-byte)) return {};
    const auto unit=alignment>stride?alignment:stride;
    const auto offset=byte&~(unit-1);
    const auto prefix=byte-offset;
    if(!bufferRangeFits(count,stride,limit,prefix)) return {};
    return {offset,prefix+count*stride,prefix/stride};
}

constexpr std::size_t packedOrderBlocks(std::size_t count) {
    return count / 8 + (count % 8 != 0);
}

constexpr std::size_t spriteOrderingLimit(std::uint64_t maxRange) {
    return static_cast<std::size_t>(
        maxRange / 32 < std::numeric_limits<std::uint32_t>::max()
            ? maxRange / 32 : std::numeric_limits<std::uint32_t>::max());
}
} // namespace RHI
