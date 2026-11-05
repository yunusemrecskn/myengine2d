#include "SceneRender/YSort.h"
#include <chrono>
#include <cstdio>
#include <numeric>
#include <random>
#include <stdexcept>
#include <string>

using Entries=std::vector<YSort::Entry>;
// Deliberately independent of the radix bit mapping.
bool referenceOrder(const YSort::Entry& a,const YSort::Entry& b) {
    if(a.y!=a.y) return false;
    return b.y!=b.y || a.y>b.y;
}
void verify(const Entries& input) {
    auto expected=input;std::stable_sort(expected.begin(),expected.end(),referenceOrder);
    for(auto mode:{YSort::Mode::Auto,YSort::Mode::Radix,YSort::Mode::Comparison}) {
        auto actual=input;Entries scratch;
        for(int repeat=0;repeat<2;++repeat) {
            YSort::sort(actual,scratch,mode);
            if(actual.size()!=expected.size()) throw std::runtime_error("size changed");
            for(std::size_t i=0;i<actual.size();++i)
                if(actual[i].index!=expected[i].index || std::memcmp(&actual[i].y,&expected[i].y,4))
                    throw std::runtime_error("order/stability/value changed");
        }
    }
}
Entries makeInput(std::size_t count,int pattern) {
    Entries result(count);std::mt19937 random(0x35eed);
    const auto side=static_cast<unsigned>(std::ceil(std::sqrt(double(count))));
    for(std::size_t i=0;i<count;++i) {
        float value=0;
        if(pattern==0) value=float(int(random()%200001)-100000)*.03125f;
        if(pattern==1) value=float(i/side)*56.f+float(int((17+i%31)%120)-60)*.5f;
        if(pattern==2) value=-float(i/3);
        if(pattern==3) value=float(i/3);
        result[i]={value,static_cast<std::uint32_t>(i)};
    }
    return result;
}
int main(int argc,char** argv) {
    try {
        for(auto n:{0u,1u,2u,255u,4095u,4096u,4097u,10000u,50000u,100000u})
            for(int pattern=0;pattern<5;++pattern) verify(makeInput(n,pattern));
        Entries edge;const std::uint32_t bits[]={0u,0x80000000u,0x7f800000u,0xff800000u,0x7fc00001u,0xffc00002u,1u,0x80000001u,0x3f800000u,0xbf800000u};
        for(unsigned i=0;i<50000;++i) {float y;auto b=bits[i%10];std::memcpy(&y,&b,4);edge.push_back({y,i});}
        verify(edge);
        // Arbitrary IEEE patterns, including exceptional values and duplicate keys.
        edge.clear();std::mt19937 random(9817);
        for(unsigned i=0;i<50000;++i) {std::uint32_t b=random();float y;std::memcpy(&y,&b,4);edge.push_back({y,i});}
        verify(edge);
        std::puts("PASS Y sort: reference parity, stable ties, signed zeros, infinities, NaNs, random bits, boundary sizes");
        if(argc>1 && std::string(argv[1])=="--bench") {
            volatile std::uint64_t checksum=0;
            for(auto n:{10000u,50000u,100000u}) for(int pattern=0;pattern<2;++pattern) {
                const auto input=makeInput(n,pattern);Entries scratch;scratch.reserve(n);
                std::vector<double> times[2];
                for(int rep=0;rep<9;++rep) for(int position=0;position<2;++position) {
                    const int mode=(rep+position)%2;auto actual=input;
                    const auto start=std::chrono::steady_clock::now();
                    if(mode) YSort::sort(actual,scratch,YSort::Mode::Radix);
                    else std::stable_sort(actual.begin(),actual.end(),[](const auto& a,const auto& b){return a.y>b.y;});
                    const auto elapsed=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
                    times[mode].push_back(elapsed);checksum+=actual[n/2].index;
                }
                for(auto& t:times) std::sort(t.begin(),t.end());
                std::printf("SORT count=%u pattern=%s comparison_ms=%.6f radix_ms=%.6f speedup=%.3f\n",n,pattern?"moving_grid":"random",times[0][4],times[1][4],times[0][4]/times[1][4]);
            }
            std::printf("checksum=%llu\n",static_cast<unsigned long long>(checksum));
        }
        return 0;
    } catch(const std::exception& error) {std::fprintf(stderr,"FAIL Y sort: %s\n",error.what());return 1;}
}
