#pragma once

#include <optional>

struct GpuMetrics {
    bool nvmlAvailable = false;
    std::optional<float> temperatureCelsius;
    std::optional<float> utilizationPercent;
};

class NVMLWrapper {
public:
    NVMLWrapper() = default;
    ~NVMLWrapper();

    NVMLWrapper(const NVMLWrapper&) = delete;
    NVMLWrapper& operator=(const NVMLWrapper&) = delete;

    GpuMetrics Query();
    bool IsAvailable();

private:
    bool EnsureLoaded();
    void Unload();

    using NvmlReturn = int;
    using NvmlDevice = void*;

    struct NvmlUtilization {
        unsigned int gpu;
        unsigned int memory;
    };

    using NvmlInitV2 = NvmlReturn(*)();
    using NvmlShutdown = NvmlReturn(*)();
    using NvmlDeviceGetHandleByIndexV2 = NvmlReturn(*)(unsigned int, NvmlDevice*);
    using NvmlDeviceGetTemperature = NvmlReturn(*)(NvmlDevice, unsigned int, unsigned int*);
    using NvmlDeviceGetUtilizationRates = NvmlReturn(*)(NvmlDevice, NvmlUtilization*);

    void* module_ = nullptr;
    NvmlInitV2 init_ = nullptr;
    NvmlShutdown shutdown_ = nullptr;
    NvmlDeviceGetHandleByIndexV2 getHandleByIndex_ = nullptr;
    NvmlDeviceGetTemperature getTemperature_ = nullptr;
    NvmlDeviceGetUtilizationRates getUtilizationRates_ = nullptr;
    NvmlDevice device_ = nullptr;
    bool loadAttempted_ = false;
    bool initialized_ = false;
    bool hasDevice_ = false;
};
