#pragma once
#include <cstdint>
#include <vector>

#if defined(__APPLE__)
int benchmarkThermalState() noexcept;
#else
inline int benchmarkThermalState() noexcept {return -1;}
#endif

struct BenchThermalPoint {
    double elapsedMs=0;
    std::uint64_t frame=0;
    int state=-1,phase=0; // phase0 warmup, phase1 measurement
};
struct BenchThermalTrace {
    using Probe=int(*)() noexcept;
    bool enabled=false;
    double deadlineMs=0;
    std::vector<BenchThermalPoint> points;
    bool sample(double elapsed,std::uint64_t frame,int phase,bool force=false,Probe probe=benchmarkThermalState) {
        if(!enabled || (!force && elapsed<deadlineMs)) return false;
        const int state=probe();
        points.push_back({elapsed,frame,state,phase});deadlineMs=elapsed+1000;
        return state==3;
    }
};
