#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <unordered_map>
#include <vector>

namespace RHI {
// Legacy APIs expose 32-bit numbers. Never reissue one, even across resource
// kinds/devices. New typed V2 handles can use direct generational slot lookup.
class LegacyHandleSequence {
public:
    explicit LegacyHandleSequence(std::uint64_t first=1) : m_next(first) {}
    std::uint32_t next() {
        auto value=m_next.load(std::memory_order_relaxed);
        // Zero is invalid; UINT32_MAX is reserved by legacy state caches.
        while(value && value<std::numeric_limits<std::uint32_t>::max()) {
            if(m_next.compare_exchange_weak(value,value+1,std::memory_order_relaxed))
                return static_cast<std::uint32_t>(value);
        }
        return 0; // Exhaustion is permanent, not a generation wrap.
    }
private:
    std::atomic<std::uint64_t> m_next;
};

// Defined in the runtime, never as mutable header state in a native module.
std::uint32_t nextLegacyResourceHandle();

class ResourceSlots {
public:
    static constexpr std::size_t invalid=std::numeric_limits<std::size_t>::max();
    std::uint32_t create(std::size_t slot) {
        if(slot==invalid) return 0;
        if(slot<m_handles.size() && m_handles[slot]) return 0;
        const auto id=nextLegacyResourceHandle();
        if(!id) return 0;
        if(slot>=m_handles.size()) m_handles.resize(slot+1,0);
        m_slots.emplace(id,slot);m_handles[slot]=id;
        return id;
    }
    std::size_t index(std::uint32_t handle) const {
        const auto found=m_slots.find(handle);
        return found==m_slots.end()?invalid:found->second;
    }
    std::uint32_t handle(std::size_t slot) const {
        return slot<m_handles.size()?m_handles[slot]:0;
    }
    bool erase(std::uint32_t handle) {
        const auto found=m_slots.find(handle);
        if(found==m_slots.end()) return false;
        m_handles[found->second]=0;m_slots.erase(found);return true;
    }
    bool remap(std::uint32_t handle,std::size_t slot) {
        const auto found=m_slots.find(handle);
        if(found==m_slots.end() || slot==invalid || (slot<m_handles.size() && m_handles[slot])) return false;
        if(slot>=m_handles.size()) m_handles.resize(slot+1,0);
        m_handles[found->second]=0;found->second=slot;m_handles[slot]=handle;return true;
    }
    void clear() { m_slots.clear();m_handles.clear(); }
private:
    std::unordered_map<std::uint32_t,std::size_t> m_slots;
    std::vector<std::uint32_t> m_handles;
};
} // namespace RHI
