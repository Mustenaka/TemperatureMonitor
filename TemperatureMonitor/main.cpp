#include "DrawUI.h"
#include "SystemMonitor.h"
#include "Win32Helpers.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cwchar>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr wchar_t kOverlayClassName[] = L"TemperatureMonitorOverlayWindow";
constexpr wchar_t kSettingsClassName[] = L"TemperatureMonitorSettingsWindow";
constexpr UINT kMetricsUpdatedMessage = WM_APP + 1;

constexpr int kControlMonitor = 1001;
constexpr int kControlClickThrough = 1002;
constexpr int kControlWidth = 1003;
constexpr int kControlHeight = 1004;
constexpr int kControlMargin = 1005;
constexpr int kControlApply = 1006;
constexpr int kControlStop = 1007;
constexpr int kControlExit = 1008;
constexpr int kControlStatus = 1009;

constexpr COLORREF kColorWindowBackground = RGB(8, 10, 12);
constexpr COLORREF kColorPanelBackground = RGB(12, 16, 20);
constexpr COLORREF kColorInputBackground = RGB(17, 23, 29);
constexpr COLORREF kColorButtonBackground = RGB(18, 29, 36);
constexpr COLORREF kColorButtonPressed = RGB(12, 22, 28);
constexpr COLORREF kColorAccent = RGB(79, 194, 232);
constexpr COLORREF kColorText = RGB(244, 248, 255);
constexpr COLORREF kColorMutedText = RGB(174, 187, 201);

struct AppConfig {
    int monitorIndex = 0;
    bool clickThrough = false;
    int logicalWidth = 340;
    int logicalHeight = 180;
    int logicalMargin = 16;
};

struct AppState {
    HINSTANCE instance = nullptr;
    HWND settingsHwnd = nullptr;
    std::atomic<HWND> overlayHwnd = nullptr;
    AppConfig config{};
    OverlayRenderer renderer;
    SystemMetrics latestMetrics{};
    std::mutex metricsMutex;
    std::mutex waitMutex;
    std::condition_variable waitCondition;
    std::thread worker;
    std::atomic_bool running = false;
    int widthPx = 340;
    int heightPx = 180;
    int marginPx = 16;
    float dpiScale = 1.0f;
    HBRUSH backgroundBrush = nullptr;
    HBRUSH panelBrush = nullptr;
    HBRUSH inputBrush = nullptr;
};

bool StartsWith(const std::wstring& value, const wchar_t* prefix) {
    const size_t prefixLength = wcslen(prefix);
    return value.size() >= prefixLength &&
        value.compare(0, prefixLength, prefix) == 0;
}

int ParseIntOrDefault(const std::wstring& value, int fallback) {
    wchar_t* end = nullptr;
    const long parsed = wcstol(value.c_str(), &end, 10);
    if (!end || *end != L'\0') {
        return fallback;
    }
    return static_cast<int>(parsed);
}

AppConfig ParseCommandLine() {
    AppConfig config{};

    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) {
        return config;
    }

    for (int i = 1; i < argc; ++i) {
        std::wstring arg = argv[i];

        if ((arg == L"--monitor" || arg == L"/monitor") && i + 1 < argc) {
            config.monitorIndex = ParseIntOrDefault(argv[++i], config.monitorIndex);
        } else if (StartsWith(arg, L"--monitor=")) {
            config.monitorIndex = ParseIntOrDefault(arg.substr(10), config.monitorIndex);
        } else if (StartsWith(arg, L"/monitor:")) {
            config.monitorIndex = ParseIntOrDefault(arg.substr(9), config.monitorIndex);
        } else if (arg == L"--click-through" || arg == L"/clickthrough") {
            config.clickThrough = true;
        } else if (arg == L"--no-click-through") {
            config.clickThrough = false;
        } else if (StartsWith(arg, L"--width=")) {
            config.logicalWidth = ParseIntOrDefault(arg.substr(8), config.logicalWidth);
        } else if (StartsWith(arg, L"--height=")) {
            config.logicalHeight = ParseIntOrDefault(arg.substr(9), config.logicalHeight);
        } else if (StartsWith(arg, L"--margin=")) {
            config.logicalMargin = ParseIntOrDefault(arg.substr(9), config.logicalMargin);
        }
    }

    LocalFree(argv);
    return config;
}

void NormalizeConfig(AppConfig& config) {
    if (config.logicalWidth < 260) {
        config.logicalWidth = 260;
    }
    if (config.logicalHeight < 150) {
        config.logicalHeight = 150;
    }
    if (config.logicalMargin < 0) {
        config.logicalMargin = 0;
    }

    const std::vector<MonitorInfo> monitors = EnumerateMonitors();
    if (config.monitorIndex < 0 || config.monitorIndex >= static_cast<int>(monitors.size())) {
        config.monitorIndex = 0;
    }
}

void UpdateScaledGeometry(AppState& state) {
    NormalizeConfig(state.config);
    state.dpiScale = GetDpiScaleForMonitorIndex(state.config.monitorIndex);
    const unsigned int dpi = static_cast<unsigned int>(state.dpiScale * 96.0f + 0.5f);
    state.widthPx = MulDiv(state.config.logicalWidth, dpi, 96);
    state.heightPx = MulDiv(state.config.logicalHeight, dpi, 96);
    state.marginPx = MulDiv(state.config.logicalMargin, dpi, 96);
}

SystemMetrics CopyLatestMetrics(AppState& state) {
    std::lock_guard<std::mutex> lock(state.metricsMutex);
    return state.latestMetrics;
}

void SetStatus(AppState& state, const wchar_t* text) {
    if (state.settingsHwnd && IsWindow(state.settingsHwnd)) {
        SetDlgItemTextW(state.settingsHwnd, kControlStatus, text);
    }
}

bool RenderOverlay(AppState& state) {
    HWND overlay = state.overlayHwnd.load();
    if (!overlay) {
        return false;
    }

    const SystemMetrics metrics = CopyLatestMetrics(state);
    return state.renderer.Render(overlay, metrics, state.widthPx, state.heightPx, state.dpiScale);
}

bool RepositionAndRender(AppState& state) {
    HWND overlay = state.overlayHwnd.load();
    if (!overlay) {
        return false;
    }

    UpdateScaledGeometry(state);
    PositionWindowTopRight(
        overlay,
        state.config.monitorIndex,
        state.widthPx,
        state.heightPx,
        state.marginPx);
    return RenderOverlay(state);
}

void StartWorker(AppState& state) {
    bool expected = false;
    if (!state.running.compare_exchange_strong(expected, true)) {
        return;
    }

    state.worker = std::thread([&state] {
        SystemMonitor monitor;

        while (state.running.load()) {
            try {
                SystemMetrics metrics = monitor.Sample();
                {
                    std::lock_guard<std::mutex> lock(state.metricsMutex);
                    state.latestMetrics = metrics;
                }
            } catch (...) {
                SystemMetrics metrics{};
                metrics.hasSample = true;
                GetLocalTime(&metrics.timestamp);
                {
                    std::lock_guard<std::mutex> lock(state.metricsMutex);
                    state.latestMetrics = metrics;
                }
            }

            HWND overlay = state.overlayHwnd.load();
            if (overlay) {
                PostMessageW(overlay, kMetricsUpdatedMessage, 0, 0);
            }

            std::unique_lock<std::mutex> lock(state.waitMutex);
            state.waitCondition.wait_for(lock, std::chrono::seconds(1), [&state] {
                return !state.running.load();
            });
        }
    });
}

void StopWorker(AppState& state) {
    const bool wasRunning = state.running.exchange(false);
    if (wasRunning) {
        state.waitCondition.notify_all();
    }

    if (state.worker.joinable()) {
        state.worker.join();
    }
}

int GetEditInt(HWND hwnd, int controlId, int fallback) {
    wchar_t buffer[32]{};
    GetDlgItemTextW(hwnd, controlId, buffer, static_cast<int>(std::size(buffer)));
    return ParseIntOrDefault(buffer, fallback);
}

void SetEditInt(HWND hwnd, int controlId, int value) {
    wchar_t buffer[32]{};
    swprintf_s(buffer, L"%d", value);
    SetDlgItemTextW(hwnd, controlId, buffer);
}

HFONT GetSettingsFont() {
    static HFONT font = CreateFontW(
        -16,
        0,
        0,
        0,
        FW_NORMAL,
        FALSE,
        FALSE,
        FALSE,
        DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE,
        L"Segoe UI");
    return font ? font : static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
}

void SetControlFont(HWND control) {
    SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(GetSettingsFont()), TRUE);
}

void EnsureThemeBrushes(AppState& state) {
    if (!state.backgroundBrush) {
        state.backgroundBrush = CreateSolidBrush(kColorWindowBackground);
    }
    if (!state.panelBrush) {
        state.panelBrush = CreateSolidBrush(kColorPanelBackground);
    }
    if (!state.inputBrush) {
        state.inputBrush = CreateSolidBrush(kColorInputBackground);
    }
}

void ReleaseThemeBrushes(AppState& state) {
    if (state.backgroundBrush) {
        DeleteObject(state.backgroundBrush);
        state.backgroundBrush = nullptr;
    }
    if (state.panelBrush) {
        DeleteObject(state.panelBrush);
        state.panelBrush = nullptr;
    }
    if (state.inputBrush) {
        DeleteObject(state.inputBrush);
        state.inputBrush = nullptr;
    }
}

void EnableDarkTitleBar(HWND hwnd) {
    HMODULE module = LoadLibraryW(L"dwmapi.dll");
    if (!module) {
        return;
    }

    using DwmSetWindowAttributeFn = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
    auto setWindowAttribute =
        reinterpret_cast<DwmSetWindowAttributeFn>(GetProcAddress(module, "DwmSetWindowAttribute"));

    if (setWindowAttribute) {
        const BOOL enabled = TRUE;
        if (FAILED(setWindowAttribute(hwnd, 20, &enabled, sizeof(enabled)))) {
            setWindowAttribute(hwnd, 19, &enabled, sizeof(enabled));
        }
    }

    FreeLibrary(module);
}

void DrawSettingsBackground(HWND hwnd, HDC dc) {
    RECT client{};
    GetClientRect(hwnd, &client);

    HBRUSH background = CreateSolidBrush(kColorWindowBackground);
    FillRect(dc, &client, background);
    DeleteObject(background);

    HBRUSH panel = CreateSolidBrush(kColorPanelBackground);
    HPEN border = CreatePen(PS_SOLID, 1, RGB(39, 55, 65));
    HGDIOBJ oldBrush = SelectObject(dc, panel);
    HGDIOBJ oldPen = SelectObject(dc, border);
    RoundRect(dc, 10, 10, client.right - 10, client.bottom - 48, 10, 10);

    HPEN accent = CreatePen(PS_SOLID, 1, kColorAccent);
    SelectObject(dc, accent);
    MoveToEx(dc, 18, 174, nullptr);
    LineTo(dc, client.right - 18, 174);

    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
    DeleteObject(accent);
    DeleteObject(border);
    DeleteObject(panel);
}

void DrawDarkButton(const DRAWITEMSTRUCT& item) {
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    const bool focused = (item.itemState & ODS_FOCUS) != 0;
    const bool disabled = (item.itemState & ODS_DISABLED) != 0;
    const bool isCheckBox = item.CtlID == kControlClickThrough;

    RECT rect = item.rcItem;
    HDC dc = item.hDC;
    HGDIOBJ oldFont = SelectObject(dc, GetSettingsFont());

    HBRUSH background = CreateSolidBrush(isCheckBox ? kColorPanelBackground :
        (pressed ? kColorButtonPressed : kColorButtonBackground));
    HPEN border = CreatePen(PS_SOLID, 1, focused ? kColorAccent : RGB(54, 78, 91));
    HGDIOBJ oldBrush = SelectObject(dc, background);
    HGDIOBJ oldPen = SelectObject(dc, border);

    if (isCheckBox) {
        FillRect(dc, &rect, background);

        RECT box{ rect.left + 1, rect.top + 3, rect.left + 17, rect.top + 19 };
        HBRUSH boxBrush = CreateSolidBrush(kColorInputBackground);
        SelectObject(dc, boxBrush);
        Rectangle(dc, box.left, box.top, box.right, box.bottom);
        DeleteObject(boxBrush);

        const bool checked = SendMessageW(item.hwndItem, BM_GETCHECK, 0, 0) == BST_CHECKED;
        if (checked) {
            HPEN checkPen = CreatePen(PS_SOLID, 2, kColorAccent);
            HGDIOBJ oldCheckPen = SelectObject(dc, checkPen);
            MoveToEx(dc, box.left + 3, box.top + 8, nullptr);
            LineTo(dc, box.left + 7, box.bottom - 4);
            LineTo(dc, box.right - 3, box.top + 4);
            SelectObject(dc, oldCheckPen);
            DeleteObject(checkPen);
        }

        rect.left += 26;
    } else {
        RoundRect(dc, rect.left, rect.top, rect.right, rect.bottom, 8, 8);
        InflateRect(&rect, -8, 0);
    }

    wchar_t text[128]{};
    GetWindowTextW(item.hwndItem, text, static_cast<int>(std::size(text)));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, disabled ? RGB(105, 120, 132) : kColorText);
    const UINT textFlags = DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS |
        (isCheckBox ? DT_LEFT : DT_CENTER);
    DrawTextW(dc, text, -1, &rect, textFlags);

    SelectObject(dc, oldFont);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
    DeleteObject(border);
    DeleteObject(background);
}

void DrawDarkComboItem(const DRAWITEMSTRUCT& item) {
    RECT rect = item.rcItem;
    HDC dc = item.hDC;
    const bool selected = (item.itemState & ODS_SELECTED) != 0;
    const bool focused = (item.itemState & ODS_FOCUS) != 0;
    HGDIOBJ oldFont = SelectObject(dc, GetSettingsFont());

    HBRUSH background = CreateSolidBrush(selected ? RGB(22, 53, 66) : kColorInputBackground);
    FillRect(dc, &rect, background);
    DeleteObject(background);

    if (focused) {
        HPEN border = CreatePen(PS_SOLID, 1, kColorAccent);
        HGDIOBJ oldPen = SelectObject(dc, border);
        HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
        Rectangle(dc, rect.left, rect.top, rect.right, rect.bottom);
        SelectObject(dc, oldBrush);
        SelectObject(dc, oldPen);
        DeleteObject(border);
    }

    if (item.itemID != static_cast<UINT>(-1)) {
        wchar_t text[256]{};
        SendMessageW(item.hwndItem, CB_GETLBTEXT, item.itemID, reinterpret_cast<LPARAM>(text));
        rect.left += 8;
        rect.right -= 6;
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, selected ? kColorText : kColorMutedText);
        DrawTextW(dc, text, -1, &rect, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    }

    SelectObject(dc, oldFont);
}

HWND CreateControl(
    HWND parent,
    const wchar_t* className,
    const wchar_t* text,
    DWORD style,
    int x,
    int y,
    int width,
    int height,
    int controlId) {
    HWND control = CreateWindowExW(
        0,
        className,
        text,
        WS_CHILD | WS_VISIBLE | style,
        x,
        y,
        width,
        height,
        parent,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(controlId)),
        GetModuleHandleW(nullptr),
        nullptr);

    if (control) {
        SetControlFont(control);
    }
    return control;
}

void FillMonitorCombo(HWND combo, int selectedMonitorIndex) {
    SendMessageW(combo, CB_RESETCONTENT, 0, 0);

    const std::vector<MonitorInfo> monitors = EnumerateMonitors();
    for (int i = 0; i < static_cast<int>(monitors.size()); ++i) {
        const MonitorInfo& monitor = monitors[i];
        const int width = monitor.monitorRect.right - monitor.monitorRect.left;
        const int height = monitor.monitorRect.bottom - monitor.monitorRect.top;

        wchar_t label[256]{};
        swprintf_s(
            label,
            L"Monitor %d%s  %s  %dx%d",
            i,
            monitor.primary ? L" (Primary)" : L"",
            monitor.deviceName.c_str(),
            width,
            height);

        const LRESULT item = SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
        if (item >= 0) {
            SendMessageW(combo, CB_SETITEMDATA, static_cast<WPARAM>(item), static_cast<LPARAM>(i));
        }
    }

    if (selectedMonitorIndex < 0 || selectedMonitorIndex >= static_cast<int>(monitors.size())) {
        selectedMonitorIndex = 0;
    }
    SendMessageW(combo, CB_SETCURSEL, static_cast<WPARAM>(selectedMonitorIndex), 0);
}

void ReadConfigFromControls(AppState& state) {
    HWND combo = GetDlgItem(state.settingsHwnd, kControlMonitor);
    const LRESULT selected = SendMessageW(combo, CB_GETCURSEL, 0, 0);
    if (selected >= 0) {
        const LRESULT itemData = SendMessageW(combo, CB_GETITEMDATA, static_cast<WPARAM>(selected), 0);
        if (itemData >= 0) {
            state.config.monitorIndex = static_cast<int>(itemData);
        }
    }

    state.config.clickThrough =
        IsDlgButtonChecked(state.settingsHwnd, kControlClickThrough) == BST_CHECKED;
    state.config.logicalWidth = GetEditInt(state.settingsHwnd, kControlWidth, state.config.logicalWidth);
    state.config.logicalHeight = GetEditInt(state.settingsHwnd, kControlHeight, state.config.logicalHeight);
    state.config.logicalMargin = GetEditInt(state.settingsHwnd, kControlMargin, state.config.logicalMargin);
    NormalizeConfig(state.config);
}

void WriteConfigToControls(AppState& state) {
    HWND combo = GetDlgItem(state.settingsHwnd, kControlMonitor);
    if (combo) {
        FillMonitorCombo(combo, state.config.monitorIndex);
    }

    CheckDlgButton(
        state.settingsHwnd,
        kControlClickThrough,
        state.config.clickThrough ? BST_CHECKED : BST_UNCHECKED);
    SetEditInt(state.settingsHwnd, kControlWidth, state.config.logicalWidth);
    SetEditInt(state.settingsHwnd, kControlHeight, state.config.logicalHeight);
    SetEditInt(state.settingsHwnd, kControlMargin, state.config.logicalMargin);
}

bool CreateOrUpdateOverlay(AppState& state) {
    ReadConfigFromControls(state);

    HWND overlay = state.overlayHwnd.load();
    if (!overlay) {
        if (!state.renderer.Initialize()) {
            SetStatus(state, L"Direct2D/DirectWrite initialization failed.");
            return false;
        }

        UpdateScaledGeometry(state);
        overlay = CreateOverlayWindow(
            state.instance,
            kOverlayClassName,
            L"Temperature Monitor Overlay",
            nullptr,
            &state,
            state.config.clickThrough,
            state.widthPx,
            state.heightPx);

        if (!overlay) {
            SetStatus(state, L"Failed to create overlay window.");
            return false;
        }
    }

    ApplyOverlayWindowStyles(overlay, state.config.clickThrough);
    const bool rendered = RepositionAndRender(state);
    ShowWindow(overlay, SW_SHOWNOACTIVATE);
    StartWorker(state);

    if (rendered) {
        SetStatus(state, L"Overlay running. Use Apply after changing settings.");
    } else {
        SetStatus(state, L"Overlay created, but rendering failed.");
    }
    return rendered;
}

void DestroyOverlay(AppState& state) {
    HWND overlay = state.overlayHwnd.load();
    if (overlay && IsWindow(overlay)) {
        DestroyWindow(overlay);
    } else {
        state.overlayHwnd.store(nullptr);
        StopWorker(state);
        SetStatus(state, L"Overlay stopped.");
    }
}

LRESULT CALLBACK OverlayWindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    AppState* state = reinterpret_cast<AppState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    if (message == WM_NCCREATE) {
        auto* createStruct = reinterpret_cast<CREATESTRUCTW*>(lParam);
        state = reinterpret_cast<AppState*>(createStruct->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
        state->overlayHwnd.store(hwnd);
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }

    if (!state) {
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }

    switch (message) {
    case kMetricsUpdatedMessage:
        RenderOverlay(*state);
        return 0;

    case WM_DISPLAYCHANGE:
    case WM_SETTINGCHANGE:
    case WM_DPICHANGED:
        RepositionAndRender(*state);
        return 0;

    case WM_RBUTTONUP:
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;

    case WM_NCHITTEST:
        if (state->config.clickThrough) {
            return HTTRANSPARENT;
        }
        break;

    case WM_DESTROY:
        if (state->overlayHwnd.load() == hwnd) {
            state->overlayHwnd.store(nullptr);
        }
        StopWorker(*state);
        SetStatus(*state, L"Overlay stopped.");
        return 0;

    default:
        break;
    }

    return DefWindowProcW(hwnd, message, wParam, lParam);
}

void CreateSettingsControls(AppState& state, HWND hwnd) {
    CreateControl(hwnd, L"STATIC", L"Monitor", 0, 24, 24, 90, 22, -1);
    HWND combo = CreateControl(
        hwnd,
        L"COMBOBOX",
        L"",
        CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_TABSTOP | WS_VSCROLL,
        120,
        22,
        340,
        180,
        kControlMonitor);
    FillMonitorCombo(combo, state.config.monitorIndex);

    CreateControl(hwnd, L"STATIC", L"Width", 0, 24, 66, 90, 22, -1);
    CreateControl(hwnd, L"EDIT", L"", WS_BORDER | ES_NUMBER | WS_TABSTOP, 120, 64, 88, 24, kControlWidth);

    CreateControl(hwnd, L"STATIC", L"Height", 0, 278, 66, 68, 22, -1);
    CreateControl(hwnd, L"EDIT", L"", WS_BORDER | ES_NUMBER | WS_TABSTOP, 352, 64, 88, 24, kControlHeight);

    CreateControl(hwnd, L"STATIC", L"Margin", 0, 24, 106, 90, 22, -1);
    CreateControl(hwnd, L"EDIT", L"", WS_BORDER | ES_NUMBER | WS_TABSTOP, 120, 104, 88, 24, kControlMargin);

    CreateControl(
        hwnd,
        L"BUTTON",
        L"Mouse click-through",
        BS_OWNERDRAW | WS_TABSTOP,
        24,
        144,
        230,
        24,
        kControlClickThrough);

    CreateControl(hwnd, L"BUTTON", L"Apply", BS_OWNERDRAW | WS_TABSTOP, 24, 194, 132, 32, kControlApply);
    CreateControl(hwnd, L"BUTTON", L"Stop", BS_OWNERDRAW | WS_TABSTOP, 174, 194, 132, 32, kControlStop);
    CreateControl(hwnd, L"BUTTON", L"Exit", BS_OWNERDRAW | WS_TABSTOP, 324, 194, 116, 32, kControlExit);

    CreateControl(hwnd, L"STATIC", L"Starting...", SS_LEFT, 24, 246, 430, 28, kControlStatus);
    WriteConfigToControls(state);
}

LRESULT CALLBACK SettingsWindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    AppState* state = reinterpret_cast<AppState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    if (message == WM_NCCREATE) {
        auto* createStruct = reinterpret_cast<CREATESTRUCTW*>(lParam);
        state = reinterpret_cast<AppState*>(createStruct->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
        state->settingsHwnd = hwnd;
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }

    if (!state) {
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }

    switch (message) {
    case WM_CREATE:
        EnsureThemeBrushes(*state);
        EnableDarkTitleBar(hwnd);
        CreateSettingsControls(*state, hwnd);
        return 0;

    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case kControlClickThrough: {
            const LRESULT checked = SendMessageW(
                reinterpret_cast<HWND>(lParam),
                BM_GETCHECK,
                0,
                0);
            SendMessageW(
                reinterpret_cast<HWND>(lParam),
                BM_SETCHECK,
                checked == BST_CHECKED ? BST_UNCHECKED : BST_CHECKED,
                0);
            InvalidateRect(reinterpret_cast<HWND>(lParam), nullptr, TRUE);
            return 0;
        }

        case kControlApply:
            CreateOrUpdateOverlay(*state);
            return 0;

        case kControlStop:
            DestroyOverlay(*state);
            return 0;

        case kControlExit:
            DestroyWindow(hwnd);
            return 0;

        default:
            break;
        }
        break;

    case WM_MEASUREITEM: {
        auto* measure = reinterpret_cast<MEASUREITEMSTRUCT*>(lParam);
        if (measure && measure->CtlID == kControlMonitor) {
            measure->itemHeight = 24;
            return TRUE;
        }
        break;
    }

    case WM_DRAWITEM: {
        auto* draw = reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
        if (!draw) {
            break;
        }

        if (draw->CtlID == kControlMonitor) {
            DrawDarkComboItem(*draw);
            return TRUE;
        }

        if (draw->CtlID == kControlClickThrough ||
            draw->CtlID == kControlApply ||
            draw->CtlID == kControlStop ||
            draw->CtlID == kControlExit) {
            DrawDarkButton(*draw);
            return TRUE;
        }
        break;
    }

    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
        EnsureThemeBrushes(*state);
        HDC dc = reinterpret_cast<HDC>(wParam);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, message == WM_CTLCOLORSTATIC ? kColorMutedText : kColorText);
        SetBkColor(dc, message == WM_CTLCOLORSTATIC ? kColorPanelBackground : kColorInputBackground);
        return reinterpret_cast<LRESULT>(
            message == WM_CTLCOLORSTATIC ? state->panelBrush : state->inputBrush);
    }

    case WM_ERASEBKGND:
        return TRUE;

    case WM_PAINT: {
        PAINTSTRUCT paint{};
        HDC dc = BeginPaint(hwnd, &paint);
        DrawSettingsBackground(hwnd, dc);
        EndPaint(hwnd, &paint);
        return 0;
    }

    case WM_DISPLAYCHANGE:
        WriteConfigToControls(*state);
        RepositionAndRender(*state);
        return 0;

    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        DestroyOverlay(*state);
        StopWorker(*state);
        ReleaseThemeBrushes(*state);
        PostQuitMessage(0);
        return 0;

    default:
        break;
    }

    return DefWindowProcW(hwnd, message, wParam, lParam);
}

bool RegisterWindowClasses(HINSTANCE instance) {
    WNDCLASSEXW overlayClass{};
    overlayClass.cbSize = sizeof(overlayClass);
    overlayClass.lpfnWndProc = OverlayWindowProc;
    overlayClass.hInstance = instance;
    overlayClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    overlayClass.lpszClassName = kOverlayClassName;

    if (!RegisterClassExW(&overlayClass)) {
        return false;
    }

    WNDCLASSEXW settingsClass{};
    settingsClass.cbSize = sizeof(settingsClass);
    settingsClass.lpfnWndProc = SettingsWindowProc;
    settingsClass.hInstance = instance;
    settingsClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    settingsClass.hbrBackground = nullptr;
    settingsClass.lpszClassName = kSettingsClassName;

    return RegisterClassExW(&settingsClass) != 0;
}

HWND CreateSettingsWindow(HINSTANCE instance, AppState& state) {
    return CreateWindowExW(
        0,
        kSettingsClassName,
        L"Temperature Monitor Settings",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        500,
        330,
        nullptr,
        nullptr,
        instance,
        &state);
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    EnablePerMonitorDpiAwareness();

    AppState state{};
    state.instance = instance;
    state.config = ParseCommandLine();
    NormalizeConfig(state.config);

    if (!RegisterWindowClasses(instance)) {
        MessageBoxW(nullptr, L"Failed to register window classes.", L"Temperature Monitor", MB_ICONERROR);
        return 1;
    }

    HWND settings = CreateSettingsWindow(instance, state);
    if (!settings) {
        MessageBoxW(nullptr, L"Failed to create settings window.", L"Temperature Monitor", MB_ICONERROR);
        return 2;
    }

    ShowWindow(settings, SW_SHOWNORMAL);
    UpdateWindow(settings);
    SetForegroundWindow(settings);
    CreateOrUpdateOverlay(state);

    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }

    StopWorker(state);
    return static_cast<int>(message.wParam);
}
