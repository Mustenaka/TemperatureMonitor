#include "SystemMonitor.h"

#include <comdef.h>

SystemMetrics SystemMonitor::Sample() {
    SystemMetrics metrics{};
    const auto now = std::chrono::steady_clock::now();

    metrics.hasSample = true;
    metrics.cpuUsagePercent = cpuSampler_.Sample();

    if (now >= nextCpuTemperatureQuery_) {
        try {
            cachedCpuTemperatureCelsius_ = wmiReader_.QueryAcpiThermalZoneCelsius();
            nextCpuTemperatureQuery_ = now + std::chrono::seconds(15);
        } catch (const _com_error&) {
            cachedCpuTemperatureCelsius_.reset();
            nextCpuTemperatureQuery_ = now + std::chrono::seconds(30);
        } catch (...) {
            cachedCpuTemperatureCelsius_.reset();
            nextCpuTemperatureQuery_ = now + std::chrono::seconds(30);
        }
    }

    if (now >= nextNvmeTemperatureQuery_) {
        cachedNvmeTemperatureCelsius_ = storageReader_.QueryHighestNvmeTemperatureCelsius();
        nextNvmeTemperatureQuery_ = now + std::chrono::seconds(5);
    }

    metrics.cpuTemperatureCelsius = cachedCpuTemperatureCelsius_;
    metrics.nvmeTemperatureCelsius = cachedNvmeTemperatureCelsius_;

    const GpuMetrics gpuMetrics = nvml_.Query();
    metrics.gpuTemperatureCelsius = gpuMetrics.temperatureCelsius;
    metrics.gpuUsagePercent = gpuMetrics.utilizationPercent;

    GetLocalTime(&metrics.timestamp);
    return metrics;
}
