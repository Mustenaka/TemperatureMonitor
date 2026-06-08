#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

class CpuUsageSampler {
public:
    CpuUsageSampler() = default;

    float Sample();

private:
    static unsigned long long ToUInt64(const FILETIME& value);

    FILETIME lastIdleTime_{};
    FILETIME lastKernelTime_{};
    FILETIME lastUserTime_{};
    bool hasPreviousSample_ = false;
};

float GetCPUUsage();
