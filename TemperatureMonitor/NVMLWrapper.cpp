#include "NVMLWrapper.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace {

constexpr int kNvmlSuccess = 0;
constexpr unsigned int kNvmlTemperatureGpu = 0;

template <typename T>
T LoadFunction(HMODULE module, const char* name) {
    return reinterpret_cast<T>(GetProcAddress(module, name));
}

HMODULE TryLoadNvmlModule() {
    const wchar_t* candidates[] = {
        L"nvml.dll",
        L"C:\\Windows\\System32\\nvml.dll",
        L"C:\\Program Files\\NVIDIA Corporation\\NVSMI\\nvml.dll"
    };

    for (const wchar_t* candidate : candidates) {
        HMODULE module = LoadLibraryW(candidate);
        if (module) {
            return module;
        }
    }

    return nullptr;
}

} // namespace

NVMLWrapper::~NVMLWrapper() {
    Unload();
}

void NVMLWrapper::Unload() {
    if (initialized_ && shutdown_) {
        shutdown_();
    }

    if (module_) {
        FreeLibrary(static_cast<HMODULE>(module_));
    }

    module_ = nullptr;
    init_ = nullptr;
    shutdown_ = nullptr;
    getHandleByIndex_ = nullptr;
    getTemperature_ = nullptr;
    getUtilizationRates_ = nullptr;
    device_ = nullptr;
    initialized_ = false;
    hasDevice_ = false;
}

bool NVMLWrapper::EnsureLoaded() {
    if (loadAttempted_) {
        return initialized_ && hasDevice_;
    }

    loadAttempted_ = true;

    HMODULE module = TryLoadNvmlModule();
    if (!module) {
        return false;
    }

    init_ = LoadFunction<NvmlInitV2>(module, "nvmlInit_v2");
    shutdown_ = LoadFunction<NvmlShutdown>(module, "nvmlShutdown");
    getHandleByIndex_ = LoadFunction<NvmlDeviceGetHandleByIndexV2>(module, "nvmlDeviceGetHandleByIndex_v2");
    getTemperature_ = LoadFunction<NvmlDeviceGetTemperature>(module, "nvmlDeviceGetTemperature");
    getUtilizationRates_ = LoadFunction<NvmlDeviceGetUtilizationRates>(module, "nvmlDeviceGetUtilizationRates");

    if (!init_ || !shutdown_ || !getHandleByIndex_ || !getTemperature_ || !getUtilizationRates_) {
        FreeLibrary(module);
        return false;
    }

    module_ = module;

    if (init_() != kNvmlSuccess) {
        Unload();
        return false;
    }

    initialized_ = true;

    if (getHandleByIndex_(0, &device_) != kNvmlSuccess || !device_) {
        Unload();
        return false;
    }

    hasDevice_ = true;
    return true;
}

bool NVMLWrapper::IsAvailable() {
    return EnsureLoaded();
}

GpuMetrics NVMLWrapper::Query() {
    GpuMetrics metrics{};

    if (!EnsureLoaded()) {
        return metrics;
    }

    metrics.nvmlAvailable = true;

    unsigned int temperature = 0;
    if (getTemperature_(device_, kNvmlTemperatureGpu, &temperature) == kNvmlSuccess) {
        metrics.temperatureCelsius = static_cast<float>(temperature);
    }

    NvmlUtilization utilization{};
    if (getUtilizationRates_(device_, &utilization) == kNvmlSuccess) {
        metrics.utilizationPercent = static_cast<float>(utilization.gpu);
    }

    return metrics;
}
