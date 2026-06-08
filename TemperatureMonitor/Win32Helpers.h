#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <string>
#include <vector>

struct MonitorInfo {
    HMONITOR handle = nullptr;
    RECT monitorRect{};
    RECT workRect{};
    std::wstring deviceName;
    bool primary = false;
};

void EnablePerMonitorDpiAwareness();
std::vector<MonitorInfo> EnumerateMonitors();
MonitorInfo GetMonitorInfoByIndex(int monitorIndex);
unsigned int GetDpiForMonitorIndex(int monitorIndex);
float GetDpiScaleForMonitorIndex(int monitorIndex);
HWND CreateOverlayWindow(
    HINSTANCE instance,
    const wchar_t* className,
    const wchar_t* title,
    WNDPROC windowProc,
    void* createParam,
    bool clickThrough,
    int width,
    int height);
void ApplyOverlayWindowStyles(HWND hwnd, bool clickThrough);
bool PositionWindowTopRight(HWND hwnd, int monitorIndex, int width, int height, int margin);
