#pragma once
#include <cstdint>

// Optional per-render-call metrics. No per-entity clocks or atomics are used.
struct RenderMetrics {
    double gatherMs=0,cacheMs=0,orderMs=0,cullMs=0,packMs=0,uploadMs=0,encodeMs=0;
    std::uint64_t scannedRecords=0,changedRecords=0,rebuiltOrders=0;
};
