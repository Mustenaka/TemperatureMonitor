#include "WMIHelpers.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <combaseapi.h>
#include <oleauto.h>
#include <wbemidl.h>

#include <cfloat>
#include <mutex>

namespace {

template <typename T>
void SafeRelease(T*& ptr) {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

bool InitializeComSecurityOnce() {
    static std::once_flag flag;
    static HRESULT result = E_FAIL;

    std::call_once(flag, [] {
        result = CoInitializeSecurity(
            nullptr,
            -1,
            nullptr,
            nullptr,
            RPC_C_AUTHN_LEVEL_DEFAULT,
            RPC_C_IMP_LEVEL_IMPERSONATE,
            nullptr,
            EOAC_NONE,
            nullptr);
    });

    return SUCCEEDED(result) || result == RPC_E_TOO_LATE;
}

bool ReadVariantAsDouble(const VARIANT& value, double& output) {
    switch (value.vt) {
    case VT_I1:
        output = value.cVal;
        return true;
    case VT_UI1:
        output = value.bVal;
        return true;
    case VT_I2:
        output = value.iVal;
        return true;
    case VT_UI2:
        output = value.uiVal;
        return true;
    case VT_I4:
    case VT_INT:
        output = value.lVal;
        return true;
    case VT_UI4:
    case VT_UINT:
        output = value.ulVal;
        return true;
    case VT_I8:
        output = static_cast<double>(value.llVal);
        return true;
    case VT_UI8:
        output = static_cast<double>(value.ullVal);
        return true;
    case VT_R4:
        output = value.fltVal;
        return true;
    case VT_R8:
        output = value.dblVal;
        return true;
    default:
        return false;
    }
}

} // namespace

WmiTemperatureReader::~WmiTemperatureReader() {
    Cleanup();
}

void WmiTemperatureReader::Cleanup() {
    SafeRelease(services_);
    SafeRelease(locator_);

    if (comInitialized_) {
        CoUninitialize();
        comInitialized_ = false;
    }
}

bool WmiTemperatureReader::EnsureConnected() {
    if (services_) {
        return true;
    }

    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (SUCCEEDED(hr)) {
        comInitialized_ = true;
    } else if (hr != RPC_E_CHANGED_MODE) {
        return false;
    }

    if (!InitializeComSecurityOnce()) {
        return false;
    }

    hr = CoCreateInstance(
        CLSID_WbemLocator,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_IWbemLocator,
        reinterpret_cast<void**>(&locator_));
    if (FAILED(hr)) {
        return false;
    }

    BSTR namespacePath = SysAllocString(L"ROOT\\WMI");
    if (!namespacePath) {
        return false;
    }

    hr = locator_->ConnectServer(
        namespacePath,
        nullptr,
        nullptr,
        nullptr,
        0,
        nullptr,
        nullptr,
        &services_);
    SysFreeString(namespacePath);

    if (FAILED(hr)) {
        SafeRelease(locator_);
        return false;
    }

    hr = CoSetProxyBlanket(
        services_,
        RPC_C_AUTHN_WINNT,
        RPC_C_AUTHZ_NONE,
        nullptr,
        RPC_C_AUTHN_LEVEL_CALL,
        RPC_C_IMP_LEVEL_IMPERSONATE,
        nullptr,
        EOAC_NONE);

    return SUCCEEDED(hr);
}

std::optional<float> WmiTemperatureReader::QueryAcpiThermalZoneCelsius() {
    if (!EnsureConnected()) {
        return std::nullopt;
    }

    BSTR language = SysAllocString(L"WQL");
    BSTR query = SysAllocString(L"SELECT CurrentTemperature FROM MSAcpi_ThermalZoneTemperature");
    if (!language || !query) {
        if (language) {
            SysFreeString(language);
        }
        if (query) {
            SysFreeString(query);
        }
        return std::nullopt;
    }

    IEnumWbemClassObject* enumerator = nullptr;
    HRESULT hr = services_->ExecQuery(
        language,
        query,
        WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY,
        nullptr,
        &enumerator);

    SysFreeString(language);
    SysFreeString(query);

    if (FAILED(hr) || !enumerator) {
        return std::nullopt;
    }

    bool found = false;
    float maxTemperature = -FLT_MAX;

    for (;;) {
        IWbemClassObject* object = nullptr;
        ULONG returned = 0;
        hr = enumerator->Next(500, 1, &object, &returned);

        if (hr == WBEM_S_FALSE || returned == 0) {
            break;
        }
        if (FAILED(hr)) {
            break;
        }

        VARIANT currentTemperature{};
        VariantInit(&currentTemperature);
        hr = object->Get(L"CurrentTemperature", 0, &currentTemperature, nullptr, nullptr);

        double tenthsKelvin = 0.0;
        if (SUCCEEDED(hr) && ReadVariantAsDouble(currentTemperature, tenthsKelvin)) {
            const float celsius = static_cast<float>((tenthsKelvin / 10.0) - 273.15);
            if (celsius > -50.0f && celsius < 150.0f) {
                if (!found || celsius > maxTemperature) {
                    maxTemperature = celsius;
                }
                found = true;
            }
        }

        VariantClear(&currentTemperature);
        object->Release();
    }

    enumerator->Release();

    if (!found) {
        return std::nullopt;
    }
    return maxTemperature;
}
