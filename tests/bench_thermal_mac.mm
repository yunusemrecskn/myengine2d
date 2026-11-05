#include "bench_thermal.h"
#import <Foundation/Foundation.h>

int benchmarkThermalState() noexcept {
    @autoreleasepool {return static_cast<int>([NSProcessInfo processInfo].thermalState);}
}
