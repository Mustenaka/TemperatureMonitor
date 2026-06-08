#include "PerformanceUtils.h"

#include <mutex>

namespace {

float ClampPercent(double value) {
    if (value < 0.0) {
        return 0.0f;
    }
    if (value > 100.0) {
        return 100.0f;
    }
    return static_cast<float>(value);
}

} // namespace

unsigned long long CpuUsageSampler::ToUInt64(const FILETIME& value) {
    ULARGE_INTEGER converted{};
    converted.LowPart = value.dwLowDateTime;
    converted.HighPart = value.dwHighDateTime;
    return converted.QuadPart;
}

float CpuUsageSampler::Sample() {
    FILETIME idleTime{};
    FILETIME kernelTime{};
    FILETIME userTime{};

    if (!GetSystemTimes(&idleTime, &kernelTime, &userTime)) {
        return 0.0f;
    }

    if (!hasPreviousSample_) {
        lastIdleTime_ = idleTime;
        lastKernelTime_ = kernelTime;
        lastUserTime_ = userTime;
        hasPreviousSample_ = true;
        return 0.0f;
    }

    const unsigned long long idle = ToUInt64(idleTime);
    const unsigned long long kernel = ToUInt64(kernelTime);
    const unsigned long long user = ToUInt64(userTime);
    const unsigned long long lastIdle = ToUInt64(lastIdleTime_);
    const unsigned long long lastKernel = ToUInt64(lastKernelTime_);
    const unsigned long long lastUser = ToUInt64(lastUserTime_);

    lastIdleTime_ = idleTime;
    lastKernelTime_ = kernelTime;
    lastUserTime_ = userTime;

    const unsigned long long idleDelta = idle - lastIdle;
    const unsigned long long kernelDelta = kernel - lastKernel;
    const unsigned long long userDelta = user - lastUser;
    const unsigned long long totalDelta = kernelDelta + userDelta;

    if (totalDelta == 0 || totalDelta < idleDelta) {
        return 0.0f;
    }

    const double busyDelta = static_cast<double>(totalDelta - idleDelta);
    return ClampPercent((busyDelta * 100.0) / static_cast<double>(totalDelta));
}

float GetCPUUsage() {
    static CpuUsageSampler sampler;
    static std::mutex samplerMutex;

    std::lock_guard<std::mutex> lock(samplerMutex);
    return sampler.Sample();
}
