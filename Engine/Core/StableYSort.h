#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <vector>

namespace YSort {
struct Entry { float y; std::uint32_t index; };
static_assert(sizeof(Entry)==8 && sizeof(float)==4 && std::numeric_limits<float>::is_iec559);
enum class Mode { Auto, Comparison, Radix };
inline Mode configuredMode() {
    const char* value=std::getenv("MYENGINE_Y_SORT");
    if(value && std::strcmp(value,"compare")==0) return Mode::Comparison;
    if(value && std::strcmp(value,"radix")==0) return Mode::Radix;
    return Mode::Auto;
}
// Descending finite/infinite Y. Canonical zeros preserve the old equality
// contract; invalid NaNs go last, in their original relative order.
inline std::uint32_t key(float value) {
    std::uint32_t bits;std::memcpy(&bits,&value,sizeof(bits));
    const auto magnitude=bits&0x7fffffffu;
    if(magnitude>0x7f800000u) return 0xffffffffu;
    if(!magnitude) bits=0;
    return (bits&0x80000000u)?bits:~(bits^0x80000000u);
}
inline bool before(const Entry& a,const Entry& b) {
    if(std::isnan(a.y)) return false;
    if(std::isnan(b.y)) return true;
    return a.y>b.y;
}
inline void sort(std::vector<Entry>& entries,std::vector<Entry>& scratch,Mode mode=Mode::Auto) {
    if(entries.size()<2) return;
    if(mode==Mode::Comparison || (mode==Mode::Auto && entries.size()<4096)) {
        std::stable_sort(entries.begin(),entries.end(),before);return;
    }
    std::array<std::array<std::size_t,256>,4> counts{};
    auto previous=key(entries.front().y);bool ordered=true;
    for(const auto& entry:entries) {
        const auto k=key(entry.y);ordered&=previous<=k;previous=k;
        for(unsigned byte=0;byte<4;++byte) ++counts[byte][(k>>(byte*8))&255u];
    }
    if(ordered) return;
    scratch.resize(entries.size());
    Entry* source=entries.data();Entry* destination=scratch.data();
    for(unsigned byte=0;byte<4;++byte) {
        auto& offsets=counts[byte];
        const auto first=(key(source[0].y)>>(byte*8))&255u;
        if(offsets[first]==entries.size()) continue; // all keys share this byte
        std::size_t sum=0;
        for(auto& count:offsets) {const auto n=count;count=sum;sum+=n;}
        for(std::size_t i=0;i<entries.size();++i) {
            const auto bucket=(key(source[i].y)>>(byte*8))&255u;
            destination[offsets[bucket]++]=source[i];
        }
        std::swap(source,destination);
    }
    if(source!=entries.data()) entries.swap(scratch);
}
}
