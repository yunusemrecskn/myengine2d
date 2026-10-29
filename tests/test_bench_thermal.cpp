#include "bench_thermal.h"
#include <cstdio>
#include <stdexcept>

namespace {
int state=0,calls=0;
int probe() noexcept {++calls;return state;}
void require(bool value,const char* label) {if(!value) throw std::runtime_error(label);}
}
int main() {
    try {
        BenchThermalTrace trace;
        require(!trace.sample(0,100,0,true,probe) && calls==0 && trace.points.empty(),"disabled trace must not probe");
        trace.enabled=true;
        require(!trace.sample(0,100,0,false,probe) && calls==1,"first probe");
        state=1;
        require(!trace.sample(999,101,0,false,probe) && calls==1,"no extra probe inside one-second interval");
        require(!trace.sample(1000,102,0,false,probe) && trace.points.back().state==1,"fair pressure is recorded");
        state=2;
        require(!trace.sample(1001,102,1,true,probe) && trace.points.back().state==2 && trace.points.back().phase==1,"phase boundary samples immediately and retains serious pressure");
        state=3;
        require(trace.sample(2001,103,1,false,probe) && trace.points.back().state==3,"critical pressure stops load and remains in history");
        require(trace.points.size()==4 && trace.points.front().frame==100 && trace.points.back().frame==103,"warmup and measured frame history retained");
        std::puts("PASS thermal trace: rate limit / forced boundary / retained states / critical stop");return 0;
    } catch(const std::exception& error) {std::fprintf(stderr,"FAIL: %s\n",error.what());return 1;}
}
