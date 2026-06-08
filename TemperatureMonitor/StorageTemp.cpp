#include "StorageTemp.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winioctl.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <string>
#include <vector>

namespace {

constexpr unsigned int kMaxPhysicalDrivesToScan = 32;
constexpr unsigned int kNvmeSmartHealthLogPage = 0x02;
constexpr unsigned int kNvmeSmartHealthLogSize = 512;

std::wstring MakePhysicalDrivePath(unsigned int physicalDriveIndex) {
    return L"\\\\.\\PhysicalDrive" + std::to_wstring(physicalDriveIndex);
}

HANDLE OpenPhysicalDrive(unsigned int physicalDriveIndex) {
    const std::wstring path = MakePhysicalDrivePath(physicalDriveIndex);
    return CreateFileW(
        path.c_str(),
        0,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
}

std::optional<float> QueryNvmeTemperatureWithProperty(HANDLE drive, STORAGE_PROPERTY_ID propertyId) {
    const DWORD inputHeaderSize = FIELD_OFFSET(STORAGE_PROPERTY_QUERY, AdditionalParameters);
    const DWORD inputSize = inputHeaderSize + sizeof(STORAGE_PROTOCOL_SPECIFIC_DATA);
    const DWORD outputSize = sizeof(STORAGE_PROTOCOL_DATA_DESCRIPTOR) + kNvmeSmartHealthLogSize;
    const DWORD bufferSize = std::max(inputSize + kNvmeSmartHealthLogSize, outputSize);

    std::vector<unsigned char> buffer(bufferSize, 0);
    auto* query = reinterpret_cast<STORAGE_PROPERTY_QUERY*>(buffer.data());
    query->PropertyId = propertyId;
    query->QueryType = PropertyStandardQuery;

    auto* protocolData = reinterpret_cast<STORAGE_PROTOCOL_SPECIFIC_DATA*>(query->AdditionalParameters);
    protocolData->ProtocolType = ProtocolTypeNvme;
    protocolData->DataType = NVMeDataTypeLogPage;
    protocolData->ProtocolDataRequestValue = kNvmeSmartHealthLogPage;
    protocolData->ProtocolDataRequestSubValue = 0;
    protocolData->ProtocolDataOffset = sizeof(STORAGE_PROTOCOL_SPECIFIC_DATA);
    protocolData->ProtocolDataLength = kNvmeSmartHealthLogSize;

    DWORD bytesReturned = 0;
    const BOOL ok = DeviceIoControl(
        drive,
        IOCTL_STORAGE_QUERY_PROPERTY,
        buffer.data(),
        bufferSize,
        buffer.data(),
        bufferSize,
        &bytesReturned,
        nullptr);

    if (!ok || bytesReturned < sizeof(STORAGE_PROTOCOL_DATA_DESCRIPTOR)) {
        return std::nullopt;
    }

    auto* descriptor = reinterpret_cast<STORAGE_PROTOCOL_DATA_DESCRIPTOR*>(buffer.data());
    const STORAGE_PROTOCOL_SPECIFIC_DATA& outputProtocol = descriptor->ProtocolSpecificData;

    if (outputProtocol.ProtocolDataLength < 3) {
        return std::nullopt;
    }

    const auto* protocolBase = reinterpret_cast<const unsigned char*>(&descriptor->ProtocolSpecificData);
    const auto* bufferBegin = buffer.data();
    const auto* bufferEnd = buffer.data() + buffer.size();
    const auto* logData = protocolBase + outputProtocol.ProtocolDataOffset;

    if (logData < bufferBegin || logData + 3 > bufferEnd) {
        return std::nullopt;
    }

    const unsigned int kelvin = static_cast<unsigned int>(logData[1]) |
        (static_cast<unsigned int>(logData[2]) << 8);

    if (kelvin < 200 || kelvin > 500) {
        return std::nullopt;
    }

    return static_cast<float>(kelvin) - 273.15f;
}

} // namespace

void StorageTemperatureReader::RefreshNvmeDriveCache(bool force) {
    const auto now = std::chrono::steady_clock::now();
    if (!force && !nvmeDriveIndices_.empty() &&
        now - lastDriveScan_ < std::chrono::seconds(60)) {
        return;
    }

    nvmeDriveIndices_.clear();
    lastDriveScan_ = now;

    for (unsigned int index = 0; index < kMaxPhysicalDrivesToScan; ++index) {
        if (IsNvmeDrive(index)) {
            nvmeDriveIndices_.push_back(index);
        }
    }
}

bool StorageTemperatureReader::IsNvmeDrive(unsigned int physicalDriveIndex) const {
    HANDLE drive = OpenPhysicalDrive(physicalDriveIndex);
    if (drive == INVALID_HANDLE_VALUE) {
        return false;
    }

    STORAGE_PROPERTY_QUERY query{};
    query.PropertyId = StorageDeviceProperty;
    query.QueryType = PropertyStandardQuery;

    std::array<unsigned char, 1024> buffer{};
    DWORD bytesReturned = 0;
    const BOOL ok = DeviceIoControl(
        drive,
        IOCTL_STORAGE_QUERY_PROPERTY,
        &query,
        sizeof(query),
        buffer.data(),
        static_cast<DWORD>(buffer.size()),
        &bytesReturned,
        nullptr);

    CloseHandle(drive);

    if (!ok || bytesReturned < sizeof(STORAGE_DEVICE_DESCRIPTOR)) {
        return false;
    }

    const auto* descriptor = reinterpret_cast<const STORAGE_DEVICE_DESCRIPTOR*>(buffer.data());
    return descriptor->BusType == BusTypeNvme;
}

std::optional<float> StorageTemperatureReader::QueryNvmeTemperatureForDrive(unsigned int physicalDriveIndex) const {
    HANDLE drive = OpenPhysicalDrive(physicalDriveIndex);
    if (drive == INVALID_HANDLE_VALUE) {
        return std::nullopt;
    }

    std::optional<float> temperature =
        QueryNvmeTemperatureWithProperty(drive, StorageDeviceProtocolSpecificProperty);
    if (!temperature) {
        temperature = QueryNvmeTemperatureWithProperty(drive, StorageAdapterProtocolSpecificProperty);
    }

    CloseHandle(drive);
    return temperature;
}

std::vector<DriveTemperature> StorageTemperatureReader::QueryNvmeTemperatures() {
    RefreshNvmeDriveCache(false);

    std::vector<DriveTemperature> temperatures;
    for (unsigned int index : nvmeDriveIndices_) {
        std::optional<float> temperature = QueryNvmeTemperatureForDrive(index);
        if (temperature) {
            temperatures.push_back(DriveTemperature{ index, *temperature });
        }
    }

    if (temperatures.empty()) {
        RefreshNvmeDriveCache(true);
        for (unsigned int index : nvmeDriveIndices_) {
            std::optional<float> temperature = QueryNvmeTemperatureForDrive(index);
            if (temperature) {
                temperatures.push_back(DriveTemperature{ index, *temperature });
            }
        }
    }

    return temperatures;
}

std::optional<float> StorageTemperatureReader::QueryHighestNvmeTemperatureCelsius() {
    const std::vector<DriveTemperature> temperatures = QueryNvmeTemperatures();
    if (temperatures.empty()) {
        return std::nullopt;
    }

    float highest = temperatures.front().temperatureCelsius;
    for (const DriveTemperature& temperature : temperatures) {
        highest = std::max(highest, temperature.temperatureCelsius);
    }

    return highest;
}
