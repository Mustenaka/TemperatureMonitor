#pragma once

#include <optional>

struct IWbemLocator;
struct IWbemServices;

class WmiTemperatureReader {
public:
    WmiTemperatureReader() = default;
    ~WmiTemperatureReader();

    WmiTemperatureReader(const WmiTemperatureReader&) = delete;
    WmiTemperatureReader& operator=(const WmiTemperatureReader&) = delete;

    std::optional<float> QueryAcpiThermalZoneCelsius();

private:
    bool EnsureConnected();
    void Cleanup();

    IWbemLocator* locator_ = nullptr;
    IWbemServices* services_ = nullptr;
    bool comInitialized_ = false;
};
