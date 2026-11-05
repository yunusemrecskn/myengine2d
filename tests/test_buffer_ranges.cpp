#include "RHI/BufferRanges.h"
#include <cstdio>
#include <random>
#include <stdexcept>
#include <vector>
#include <cstdlib>
#include <new>

namespace {bool rejectAllocation=false;}
void* operator new(std::size_t size) {
    if(rejectAllocation) throw std::bad_alloc();
    if(auto* p=std::malloc(size?size:1)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept {std::free(p);}
void operator delete(void* p,std::size_t) noexcept {std::free(p);}

namespace {
void require(bool condition,const char* message) {if(!condition) throw std::runtime_error(message);}
struct Live {std::uint64_t offset,size;};
}
int main() {
    try {
        BufferRanges transactional(1024);
        require(transactional.allocate(100,1)==0,"initial transactional allocation");
        bool failed=false;rejectAllocation=true;
        try {transactional.allocate(100,256);} catch(const std::bad_alloc&) {failed=true;}
        // Release has to work while all allocations still fail.
        const bool returned=transactional.release(0,100);
        rejectAllocation=false;
        require(failed && returned,"failed split must roll back and release must not allocate");
        require(transactional.allocate(1024,1)==0,"metadata failure lost a prefix or tail");

        BufferRanges returns(4096);
        std::uint64_t offsets[32];
        for(auto& offset:offsets) offset=returns.allocate(32,64);
        rejectAllocation=true;
        bool released=true;
        for(unsigned parity=0;parity<2;++parity) for(unsigned i=parity;i<32;i+=2) released&=returns.release(offsets[i],32);
        rejectAllocation=false;
        require(released && returns.allocate(4096,1)==0,"fragmented retirement allocated or lost space");
        BufferRanges small(1024);
        require(small.allocate(100,64)==0,"first allocation");
        require(small.allocate(100,256)==256,"binding alignment");
        require(small.release(0,100),"release prefix");
        require(!small.release(0,100),"double free rejected");
        require(!small.release(1023,2),"out of range free rejected");
        require(small.release(256,100),"release aligned region");
        require(small.allocate(1024,1)==0,"alignment padding coalesced");
        require(small.allocate(1,1)==BufferRanges::invalid,"exhaustion");
        require(small.allocate(1,3)==BufferRanges::invalid,"invalid alignment");
        constexpr std::uint64_t capacity=65536;
        BufferRanges ranges(capacity);std::vector<Live> live;
        std::mt19937 random(20261026);
        for(int i=0;i<20000;++i) {
            if(!live.empty() && random()%3==0) {
                const auto index=random()%live.size();
                require(ranges.release(live[index].offset,live[index].size),"random free");
                live.erase(live.begin()+static_cast<std::ptrdiff_t>(index));
            } else {
                const std::uint64_t size=1+random()%2048,alignment=1u<<(random()%11);
                const auto offset=ranges.allocate(size,alignment);
                if(offset==BufferRanges::invalid) continue;
                require(offset%alignment==0,"random alignment");
                require(offset+size<=capacity,"random bounds");
                for(const auto& allocation:live)
                    require(offset+size<=allocation.offset || offset>=allocation.offset+allocation.size,"live allocations overlap");
                live.push_back({offset,size});
            }
        }
        for(const auto& allocation:live) require(ranges.release(allocation.offset,allocation.size),"final free");
        require(ranges.allocate(capacity,4096)==0,"all fragments recovered after churn");
        std::puts("PASS GPU buffer ranges: alignment / fragmentation / exhaustion / 20000 operations");
        return 0;
    } catch(const std::exception& error) {rejectAllocation=false;std::fprintf(stderr,"FAIL %s\n",error.what());return 1;}
}
