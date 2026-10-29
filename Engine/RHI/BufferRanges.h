#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

// GPU memory suballocations. Buffer handles keep ownership until their actual
// completion serial retires; this class only manages the resulting safe ranges.
class BufferRanges {
public:
    using Size = std::uint64_t;
    static constexpr Size invalid = std::numeric_limits<Size>::max();
    explicit BufferRanges(Size capacity = 0) : m_capacity(capacity) {
        if(capacity) m_free.push_back({0,capacity});
    }
    Size allocate(Size size, Size alignment) {
        if(!size || !alignment || (alignment&(alignment-1))) return invalid;
        for(size_t i=0;i<m_free.size();++i) {
            const auto range=m_free[i];
            if(range.first>invalid-(alignment-1)) continue;
            const auto first=(range.first+alignment-1)&~(alignment-1);
            const auto prefix=first-range.first;
            if(prefix>range.size || size>range.size-prefix) continue;
            const auto tail=range.size-prefix-size;
            // Reserve before changing any range. Keep enough spare entries for
            // every live allocation to be returned in any order: GPU retirement
            // must not allocate (or throw) while releasing native memory.
            const auto required=m_free.size()+m_live+2;
            if(m_free.capacity()<required) m_free.reserve(std::max(required,m_free.capacity()*2));
            if(prefix) {
                m_free[i].size=prefix;
                if(tail) m_free.insert(m_free.begin()+static_cast<std::ptrdiff_t>(i+1),{first+size,tail});
            } else if(tail) m_free[i]={first+size,tail};
            else m_free.erase(m_free.begin()+static_cast<std::ptrdiff_t>(i));
            ++m_live;
            return first;
        }
        return invalid;
    }
    bool release(Size first,Size size) noexcept {
        if(!m_live || !size || first>m_capacity || size>m_capacity-first) return false;
        auto next=std::lower_bound(m_free.begin(),m_free.end(),first,
            [](const Range& range,Size offset){return range.first<offset;});
        if(next!=m_free.end() && first+size>next->first) return false;
        if(next!=m_free.begin()) {
            auto previous=next-1;
            if(previous->first+previous->size>first) return false;
            if(previous->first+previous->size==first) {
                --m_live;
                previous->size+=size;
                if(next!=m_free.end() && previous->first+previous->size==next->first) {
                    previous->size+=next->size;m_free.erase(next);
                }
                return true;
            }
        }
        // Only allocations made by this allocator may be released. The spare
        // capacity invariant above guarantees insert cannot allocate here.
        if(m_free.size()==m_free.capacity()) return false;
        --m_live;
        if(next!=m_free.end() && first+size==next->first) {next->first=first;next->size+=size;}
        else m_free.insert(next,{first,size});
        return true;
    }
private:
    struct Range {Size first,size;};
    Size m_capacity=0;
    std::size_t m_live=0;
    std::vector<Range> m_free;
};
