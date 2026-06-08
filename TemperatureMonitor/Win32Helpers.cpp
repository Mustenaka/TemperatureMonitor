#include "Win32Helpers.h"

#include <shellscalingapi.h>

#include <algorithm>

namespace {

BOOL CALLBACK EnumMonitorCallback(HMONITOR monitor, HDC, LPRECT, LPARAM userData) {
    auto* monitors = reinterpret_cast<std::vector<MonitorInfo>*>(userData);

    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(monitor, &info)) {
        return TRUE;
    }

    MonitorInfo monitorInfo{};
    monitorInfo.handle = monitor;
    monitorInfo.monitorRect = info.rcMonitor;
    monitorInfo.workRect = info.rcWork;
    monitorInfo.deviceName = info.szDevice;
    monitorInfo.primary = (info.dwFlags & MONITORINFOF_PRIMARY) != 0;
    monitors->push_back(monitorInfo);
    return TRUE;
}

MonitorInfo GetFallbackMonitor() {
    POINT point{ 0, 0 };
    HMONITOR monitor = MonitorFromPoint(point, MONITOR_DEFAULTTOPRIMARY);

    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    GetMonitorInfoW(monitor, &info);

    MonitorInfo monitorInfo{};
    monitorInfo.handle = monitor;
    monitorInfo.monitorRect = info.rcMonitor;
    monitorInfo.workRect = info.rcWork;
    monitorInfo.deviceName = info.szDevice;
    monitorInfo.primary = true;
    return monitorInfo;
}

} // namespace

void EnablePerMonitorDpiAwareness() {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32) {
        using SetProcessDpiAwarenessContextFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
        auto setDpiAwarenessContext =
            reinterpret_cast<SetProcessDpiAwarenessContextFn>(
                GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
        if (setDpiAwarenessContext &&
            setDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) {
            return;
        }
    }

    SetProcessDpiAwareness(PROCESS_PER_MONITOR_DPI_AWARE);
}

std::vector<MonitorInfo> EnumerateMonitors() {
    std::vector<MonitorInfo> monitors;
    EnumDisplayMonitors(nullptr, nullptr, EnumMonitorCallback, reinterpret_cast<LPARAM>(&monitors));

    if (monitors.empty()) {
        monitors.push_back(GetFallbackMonitor());
    }

    return monitors;
}

MonitorInfo GetMonitorInfoByIndex(int monitorIndex) {
    std::vector<MonitorInfo> monitors = EnumerateMonitors();

    if (monitorIndex >= 0 && monitorIndex < static_cast<int>(monitors.size())) {
        return monitors[monitorIndex];
    }

    const auto primary = std::find_if(monitors.begin(), monitors.end(), [](const MonitorInfo& monitor) {
        return monitor.primary;
    });

    if (primary != monitors.end()) {
        return *primary;
    }

    return monitors.front();
}

unsigned int GetDpiForMonitorIndex(int monitorIndex) {
    const MonitorInfo monitor = GetMonitorInfoByIndex(monitorIndex);

    UINT dpiX = 96;
    UINT dpiY = 96;
    if (monitor.handle && SUCCEEDED(GetDpiForMonitor(monitor.handle, MDT_EFFECTIVE_DPI, &dpiX, &dpiY))) {
        return dpiX;
    }

    HDC screen = GetDC(nullptr);
    if (!screen) {
        return 96;
    }

    const int dpi = GetDeviceCaps(screen, LOGPIXELSX);
    ReleaseDC(nullptr, screen);
    return dpi > 0 ? static_cast<unsigned int>(dpi) : 96;
}

float GetDpiScaleForMonitorIndex(int monitorIndex) {
    return static_cast<float>(GetDpiForMonitorIndex(monitorIndex)) / 96.0f;
}

void ApplyOverlayWindowStyles(HWND hwnd, bool clickThrough) {
    LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    exStyle |= WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;

    if (clickThrough) {
        exStyle |= WS_EX_TRANSPARENT;
    } else {
        exStyle &= ~WS_EX_TRANSPARENT;
    }

    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, exStyle);
    SetWindowPos(
        hwnd,
        HWND_TOPMOST,
        0,
        0,
        0,
        0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED | SWP_SHOWWINDOW);
}

HWND CreateOverlayWindow(
    HINSTANCE instance,
    const wchar_t* className,
    const wchar_t* title,
    WNDPROC windowProc,
    void* createParam,
    bool clickThrough,
    int width,
    int height) {
    DWORD exStyle = WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
    if (clickThrough) {
        exStyle |= WS_EX_TRANSPARENT;
    }

    HWND hwnd = CreateWindowExW(
        exStyle,
        className,
        title,
        WS_POPUP,
        0,
        0,
        width,
        height,
        nullptr,
        nullptr,
        instance,
        createParam);

    if (hwnd) {
        ApplyOverlayWindowStyles(hwnd, clickThrough);
    }

    return hwnd;
}

bool PositionWindowTopRight(HWND hwnd, int monitorIndex, int width, int height, int margin) {
    const MonitorInfo monitor = GetMonitorInfoByIndex(monitorIndex);
    const RECT& work = monitor.workRect;

    int x = work.right - width - margin;
    int y = work.top + margin;

    if (x < work.left) {
        x = work.left;
    }
    if (y + height > work.bottom) {
        y = std::max(work.top, work.bottom - height);
    }

    return SetWindowPos(
        hwnd,
        HWND_TOPMOST,
        x,
        y,
        width,
        height,
        SWP_NOACTIVATE | SWP_SHOWWINDOW) != FALSE;
}
