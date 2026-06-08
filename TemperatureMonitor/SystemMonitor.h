#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <chrono>
#include <optional>

#include "NVMLWrapper.h"
#include "PerformanceUtils.h"
#include "StorageTemp.h"
#include "WMIHelpers.h"

struct SystemMetrics {
    bool hasSample = false;
    float cpuUsagePercent = 0.0f;
    std::optional<float> cpuTemperatureCelsius;
    std::optional<float> nvmeTemperatureCelsius;
    std::optional<float> gpuTemperatureCelsius;
    std::optional<float> gpuUsagePercent;
    SYSTEMTIME timestamp{};
};

class SystemMonitor {
public:
    SystemMetrics Sample();

private:
    CpuUsageSampler cpuSampler_;
    WmiTemperatureReader wmiReader_;
    StorageTemperatureReader storageReader_;
    NVMLWrapper nvml_;
    std::optional<float> cachedCpuTemperatureCelsius_;
    std::optional<float> cachedNvmeTemperatureCelsius_;
    std::chrono::steady_clock::time_point nextCpuTemperatureQuery_{};
    std::chrono::steady_clock::time_point nextNvmeTemperatureQuery_{};
};
