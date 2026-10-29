#pragma once
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <utility>
#include <type_traits>
#include <vector>

namespace RenderV2 {
template<class Tag> struct ResourceId {
    static constexpr auto invalidSlot=std::numeric_limits<std::uint32_t>::max();
    std::uint64_t owner=0;
    std::uint32_t slot=invalidSlot,generation=0;
    explicit operator bool() const { return owner && slot!=invalidSlot && generation; }
    friend bool operator==(ResourceId a,ResourceId b) {
        return a.owner==b.owner && a.slot==b.slot && a.generation==b.generation;
    }
    friend bool operator!=(ResourceId a,ResourceId b) { return !(a==b); }
};

// Stable public IDs; addresses of stored records do not survive insert().
// GenerationLimit permits exhaustive wrap tests with the production algorithm.
template<class T,class Tag,std::uint32_t GenerationLimit=std::numeric_limits<std::uint32_t>::max()>
class ResourcePool {
public:
    using Id=ResourceId<Tag>;
    explicit ResourcePool(std::uint64_t owner):m_owner(owner) {
        static_assert(GenerationLimit>0,"zero generations cannot identify resources");
        static_assert(std::is_nothrow_move_constructible<T>::value,"resource records must move without throwing");
        if(!owner) throw std::invalid_argument("resource pool needs an owner epoch");
    }
    ResourcePool(const ResourcePool&)=delete;
    ResourcePool& operator=(const ResourcePool&)=delete;
    Id insert(T value) {
        std::uint32_t index=m_free;
        if(index==Id::invalidSlot) {
            if(m_slots.size()>=Id::invalidSlot) return {};
            index=static_cast<std::uint32_t>(m_slots.size());
            m_slots.emplace_back();
        }
        auto& slot=m_slots[index];
        slot.value.emplace(std::move(value));
        if(m_free==index) m_free=slot.next;
        slot.next=Id::invalidSlot;++m_size;
        return {m_owner,index,slot.generation};
    }
    T* get(Id id) {
        if(id.owner!=m_owner || id.slot>=m_slots.size()) return nullptr;
        auto& slot=m_slots[id.slot];
        return slot.generation==id.generation && slot.value ? &*slot.value : nullptr;
    }
    const T* get(Id id) const { return const_cast<ResourcePool*>(this)->get(id); }
    std::optional<T> erase(Id id) {
        auto* value=get(id);if(!value) return std::nullopt;
        std::optional<T> result(std::move(*value));
        release(id.slot);return result;
    }
    template<class Release> void drain(Release releaseValue) {
        for(std::size_t i=0;i<m_slots.size();++i) if(m_slots[i].value) {
            releaseValue(*m_slots[i].value);
            release(static_cast<std::uint32_t>(i));
        }
    }
    std::size_t size() const { return m_size; }
    std::uint64_t owner() const { return m_owner; }
private:
    struct Slot {
        std::optional<T> value;
        std::uint32_t generation=1,next=Id::invalidSlot;
    };
    void release(std::uint32_t index) {
        auto& slot=m_slots[index];slot.value.reset();--m_size;
        if(slot.generation<GenerationLimit) {
            ++slot.generation;slot.next=m_free;m_free=index;
        } // Permanently retired on generation exhaustion.
    }
    const std::uint64_t m_owner;
    std::uint32_t m_free=Id::invalidSlot;
    std::size_t m_size=0;
    std::vector<Slot> m_slots;
};
} // namespace RenderV2
