#pragma once

#include <chrono>
#include <optional>
#include <vector>

struct DriveTemperature {
    unsigned int physicalDriveIndex = 0;
    float temperatureCelsius = 0.0f;
};

class StorageTemperatureReader {
public:
    std::vector<DriveTemperature> QueryNvmeTemperatures();
    std::optional<float> QueryHighestNvmeTemperatureCelsius();

private:
    void RefreshNvmeDriveCache(bool force);
    bool IsNvmeDrive(unsigned int physicalDriveIndex) const;
    std::optional<float> QueryNvmeTemperatureForDrive(unsigned int physicalDriveIndex) const;

    std::vector<unsigned int> nvmeDriveIndices_;
    std::chrono::steady_clock::time_point lastDriveScan_{};
};
