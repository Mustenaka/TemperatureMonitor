#include "DrawUI.h"

#include <d2d1.h>
#include <dwrite.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

template <typename T>
void SafeRelease(T*& ptr) {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

std::wstring FormatPercent(float value) {
    wchar_t buffer[32]{};
    swprintf_s(buffer, L"%.0f%%", value);
    return buffer;
}

std::wstring FormatTemperature(const std::optional<float>& value) {
    if (!value) {
        return L"N/A";
    }

    wchar_t buffer[32]{};
    swprintf_s(buffer, L"%.0f C", *value);
    return buffer;
}

std::wstring FormatTime(const SYSTEMTIME& timestamp) {
    if (timestamp.wYear == 0) {
        return L"--:--:--";
    }

    wchar_t buffer[32]{};
    swprintf_s(buffer, L"%02u:%02u:%02u", timestamp.wHour, timestamp.wMinute, timestamp.wSecond);
    return buffer;
}

struct DisplayLine {
    const wchar_t* label;
    std::wstring value;
};

void RepairAlphaForLayeredWindow(void* bits, int width, int height) {
    auto* pixels = static_cast<unsigned char*>(bits);
    const size_t pixelCount = static_cast<size_t>(width) * static_cast<size_t>(height);

    for (size_t i = 0; i < pixelCount; ++i) {
        unsigned char* pixel = pixels + (i * 4);
        const bool hasColor = pixel[0] != 0 || pixel[1] != 0 || pixel[2] != 0;
        if (hasColor && pixel[3] == 0) {
            pixel[3] = 235;
        }
    }
}

void DrawText(
    ID2D1DCRenderTarget* target,
    const std::wstring& text,
    IDWriteTextFormat* format,
    ID2D1Brush* brush,
    const D2D1_RECT_F& rect) {
    target->DrawTextW(
        text.c_str(),
        static_cast<UINT32>(text.size()),
        format,
        rect,
        brush,
        D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

void DrawText(
    ID2D1DCRenderTarget* target,
    const wchar_t* text,
    IDWriteTextFormat* format,
    ID2D1Brush* brush,
    const D2D1_RECT_F& rect) {
    target->DrawTextW(
        text,
        static_cast<UINT32>(wcslen(text)),
        format,
        rect,
        brush,
        D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

} // namespace

OverlayRenderer::~OverlayRenderer() {
    ReleaseTextFormats();
    ReleaseRenderTarget();
    SafeRelease(dwriteFactory_);
    SafeRelease(d2dFactory_);
}

bool OverlayRenderer::Initialize() {
    if (d2dFactory_ && dwriteFactory_) {
        return true;
    }

    HRESULT hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2dFactory_);
    if (FAILED(hr)) {
        return false;
    }

    hr = DWriteCreateFactory(
        DWRITE_FACTORY_TYPE_SHARED,
        __uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown**>(&dwriteFactory_));
    return SUCCEEDED(hr);
}

void OverlayRenderer::ReleaseTextFormats() {
    SafeRelease(titleFormat_);
    SafeRelease(labelFormat_);
    SafeRelease(valueFormat_);
    textFormatScale_ = 0.0f;
}

void OverlayRenderer::ReleaseRenderTarget() {
    SafeRelease(renderTarget_);
}

bool OverlayRenderer::EnsureRenderTarget() {
    if (renderTarget_) {
        return true;
    }

    if (!Initialize()) {
        return false;
    }

    D2D1_RENDER_TARGET_PROPERTIES properties = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f,
        96.0f);

    HRESULT hr = d2dFactory_->CreateDCRenderTarget(&properties, &renderTarget_);
    return SUCCEEDED(hr);
}

bool OverlayRenderer::EnsureTextFormats(float dpiScale) {
    if (!Initialize()) {
        return false;
    }

    if (titleFormat_ && labelFormat_ && valueFormat_ &&
        std::fabs(textFormatScale_ - dpiScale) < 0.01f) {
        return true;
    }

    ReleaseTextFormats();

    HRESULT hr = dwriteFactory_->CreateTextFormat(
        L"Segoe UI",
        nullptr,
        DWRITE_FONT_WEIGHT_SEMI_BOLD,
        DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL,
        16.0f * dpiScale,
        L"en-us",
        &titleFormat_);
    if (FAILED(hr)) {
        return false;
    }

    hr = dwriteFactory_->CreateTextFormat(
        L"Segoe UI",
        nullptr,
        DWRITE_FONT_WEIGHT_NORMAL,
        DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL,
        13.0f * dpiScale,
        L"en-us",
        &labelFormat_);
    if (FAILED(hr)) {
        return false;
    }

    hr = dwriteFactory_->CreateTextFormat(
        L"Segoe UI",
        nullptr,
        DWRITE_FONT_WEIGHT_SEMI_BOLD,
        DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL,
        13.0f * dpiScale,
        L"en-us",
        &valueFormat_);
    if (FAILED(hr)) {
        return false;
    }

    titleFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    titleFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    labelFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    labelFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    valueFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
    valueFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    textFormatScale_ = dpiScale;
    return true;
}

bool OverlayRenderer::Render(HWND hwnd, const SystemMetrics& metrics, int width, int height, float dpiScale) {
    if (!hwnd || width <= 0 || height <= 0) {
        return false;
    }

    if (!EnsureRenderTarget() || !EnsureTextFormats(dpiScale)) {
        return false;
    }

    HDC screenDc = GetDC(nullptr);
    if (!screenDc) {
        return false;
    }

    HDC memoryDc = CreateCompatibleDC(screenDc);
    if (!memoryDc) {
        ReleaseDC(nullptr, screenDc);
        return false;
    }

    BITMAPINFO bitmapInfo{};
    bitmapInfo.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bitmapInfo.bmiHeader.biWidth = width;
    bitmapInfo.bmiHeader.biHeight = -height;
    bitmapInfo.bmiHeader.biPlanes = 1;
    bitmapInfo.bmiHeader.biBitCount = 32;
    bitmapInfo.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(screenDc, &bitmapInfo, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bitmap || !bits) {
        DeleteDC(memoryDc);
        ReleaseDC(nullptr, screenDc);
        return false;
    }

    HGDIOBJ oldBitmap = SelectObject(memoryDc, bitmap);
    std::memset(bits, 0, static_cast<size_t>(width) * static_cast<size_t>(height) * 4);

    RECT bindRect{ 0, 0, width, height };
    HRESULT hr = renderTarget_->BindDC(memoryDc, &bindRect);
    if (SUCCEEDED(hr)) {
        ID2D1SolidColorBrush* backgroundBrush = nullptr;
        ID2D1SolidColorBrush* borderBrush = nullptr;
        ID2D1SolidColorBrush* titleBrush = nullptr;
        ID2D1SolidColorBrush* labelBrush = nullptr;
        ID2D1SolidColorBrush* valueBrush = nullptr;

        renderTarget_->CreateSolidColorBrush(D2D1::ColorF(0.03f, 0.04f, 0.05f, 0.72f), &backgroundBrush);
        renderTarget_->CreateSolidColorBrush(D2D1::ColorF(0.31f, 0.76f, 0.91f, 0.82f), &borderBrush);
        renderTarget_->CreateSolidColorBrush(D2D1::ColorF(0.96f, 0.98f, 1.0f, 1.0f), &titleBrush);
        renderTarget_->CreateSolidColorBrush(D2D1::ColorF(0.70f, 0.76f, 0.82f, 0.95f), &labelBrush);
        renderTarget_->CreateSolidColorBrush(D2D1::ColorF(0.96f, 0.98f, 1.0f, 1.0f), &valueBrush);

        renderTarget_->BeginDraw();
        renderTarget_->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));

        const float pad = 14.0f * dpiScale;
        const float radius = 8.0f * dpiScale;
        const float lineHeight = 22.0f * dpiScale;
        const float headerHeight = 38.0f * dpiScale;

        const D2D1_ROUNDED_RECT background = D2D1::RoundedRect(
            D2D1::RectF(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height)),
            radius,
            radius);

        if (backgroundBrush) {
            renderTarget_->FillRoundedRectangle(background, backgroundBrush);
        }

        if (borderBrush) {
            renderTarget_->DrawRoundedRectangle(background, borderBrush, 1.0f * dpiScale);
            renderTarget_->DrawLine(
                D2D1::Point2F(pad, headerHeight),
                D2D1::Point2F(static_cast<float>(width) - pad, headerHeight),
                borderBrush,
                1.0f * dpiScale);
        }

        if (titleBrush) {
            DrawText(
                renderTarget_,
                L"Temperature Monitor",
                titleFormat_,
                titleBrush,
                D2D1::RectF(pad, 6.0f * dpiScale, static_cast<float>(width) - pad, headerHeight));
        }

        std::vector<DisplayLine> lines;
        if (!metrics.hasSample) {
            lines.push_back(DisplayLine{ L"Status", L"Collecting..." });
        } else {
            lines.push_back(DisplayLine{ L"CPU Load", FormatPercent(metrics.cpuUsagePercent) });
            lines.push_back(DisplayLine{ L"CPU Temp", FormatTemperature(metrics.cpuTemperatureCelsius) + L" (ACPI)" });
            lines.push_back(DisplayLine{ L"NVMe Temp", FormatTemperature(metrics.nvmeTemperatureCelsius) });
            lines.push_back(DisplayLine{ L"GPU Temp", FormatTemperature(metrics.gpuTemperatureCelsius) });
            lines.push_back(DisplayLine{ L"GPU Load", metrics.gpuUsagePercent ? FormatPercent(*metrics.gpuUsagePercent) : L"N/A" });
            lines.push_back(DisplayLine{ L"Updated", FormatTime(metrics.timestamp) });
        }

        float y = headerHeight + 9.0f * dpiScale;
        const float labelRight = static_cast<float>(width) * 0.46f;
        const float valueLeft = static_cast<float>(width) * 0.48f;

        for (const DisplayLine& line : lines) {
            if (labelBrush) {
                DrawText(
                    renderTarget_,
                    line.label,
                    labelFormat_,
                    labelBrush,
                    D2D1::RectF(pad, y, labelRight, y + lineHeight));
            }
            if (valueBrush) {
                DrawText(
                    renderTarget_,
                    line.value,
                    valueFormat_,
                    valueBrush,
                    D2D1::RectF(valueLeft, y, static_cast<float>(width) - pad, y + lineHeight));
            }
            y += lineHeight;
        }

        hr = renderTarget_->EndDraw();
        if (SUCCEEDED(hr)) {
            RepairAlphaForLayeredWindow(bits, width, height);
        }

        SafeRelease(valueBrush);
        SafeRelease(labelBrush);
        SafeRelease(titleBrush);
        SafeRelease(borderBrush);
        SafeRelease(backgroundBrush);
    }

    bool updated = false;
    if (SUCCEEDED(hr)) {
        RECT windowRect{};
        GetWindowRect(hwnd, &windowRect);

        POINT destination{ windowRect.left, windowRect.top };
        POINT source{ 0, 0 };
        SIZE size{ width, height };
        BLENDFUNCTION blend{};
        blend.BlendOp = AC_SRC_OVER;
        blend.SourceConstantAlpha = 255;
        blend.AlphaFormat = AC_SRC_ALPHA;

        updated = UpdateLayeredWindow(
            hwnd,
            screenDc,
            &destination,
            &size,
            memoryDc,
            &source,
            0,
            &blend,
            ULW_ALPHA) != FALSE;
    } else if (hr == D2DERR_RECREATE_TARGET) {
        ReleaseRenderTarget();
    }

    SelectObject(memoryDc, oldBitmap);
    DeleteObject(bitmap);
    DeleteDC(memoryDc);
    ReleaseDC(nullptr, screenDc);
    return updated;
}
