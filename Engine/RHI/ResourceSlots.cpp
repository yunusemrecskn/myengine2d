#include "RHI/ResourceSlots.h"

namespace {
RHI::LegacyHandleSequence g_legacyResourceHandles;
}

std::uint32_t RHI::nextLegacyResourceHandle() {
    return g_legacyResourceHandles.next();
}
