#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "SystemMonitor.h"

struct ID2D1Factory;
struct ID2D1DCRenderTarget;
struct IDWriteFactory;
struct IDWriteTextFormat;

class OverlayRenderer {
public:
    OverlayRenderer() = default;
    ~OverlayRenderer();

    OverlayRenderer(const OverlayRenderer&) = delete;
    OverlayRenderer& operator=(const OverlayRenderer&) = delete;

    bool Initialize();
    bool Render(HWND hwnd, const SystemMetrics& metrics, int width, int height, float dpiScale);

private:
    bool EnsureRenderTarget();
    bool EnsureTextFormats(float dpiScale);
    void ReleaseTextFormats();
    void ReleaseRenderTarget();

    ID2D1Factory* d2dFactory_ = nullptr;
    IDWriteFactory* dwriteFactory_ = nullptr;
    ID2D1DCRenderTarget* renderTarget_ = nullptr;
    IDWriteTextFormat* titleFormat_ = nullptr;
    IDWriteTextFormat* labelFormat_ = nullptr;
    IDWriteTextFormat* valueFormat_ = nullptr;
    float textFormatScale_ = 0.0f;
};
