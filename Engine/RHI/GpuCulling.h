#pragma once
#include <glm/glm.hpp>
#include <cstdint>
struct GpuCullParams {
    glm::vec4 bounds;
    std::uint32_t count, first, phase, pad = 0;
};
static_assert(sizeof(GpuCullParams) == 32, "compute push constant layout");
