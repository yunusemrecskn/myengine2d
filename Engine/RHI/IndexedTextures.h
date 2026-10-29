#pragma once
#include "RHI/RHITypes.h"
#include <array>
#include <cstdint>
#include <cstdlib>
namespace IndexedTextures {
constexpr std::size_t Count=256, Shadow=Count-1;
inline bool enabled() {const char* value=std::getenv("MYENGINE_BINDLESS");return !value || value[0]!='0';}
// Vulkan keys use logical handles + physical-binding revision. Metal keys
// use retained physical texture identities; a replaced/stale handle never
// aliases a still-live cached table. Sampler selection is part of the key.
struct Key {
    std::array<std::uint64_t,Count> textures{};
    std::array<SamplerCode,Count> samplers{};
    std::uint64_t revision=0;
    bool operator==(const Key& o) const {return revision==o.revision && textures==o.textures && samplers==o.samplers;}
};
struct Hash {
    size_t operator()(const Key& key) const {
        std::uint64_t h=1469598103934665603ull;
        for(size_t i=0;i<Count;++i) {h=(h^key.textures[i])*1099511628211ull;h=(h^key.samplers[i])*1099511628211ull;}
        return static_cast<size_t>((h^key.revision)*1099511628211ull);
    }
};
}
