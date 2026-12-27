#pragma once

#include "ui/theme.h"

#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <windows.h>

#include <string>
#include <string_view>
#include <vector>

namespace mcr::ui {

template <typename T>
class ComPtr {
public:
    ComPtr() = default;
    ~ComPtr() { Reset(); }

    ComPtr(const ComPtr& other) : ptr_(other.ptr_) {
        if (ptr_) ptr_->AddRef();
    }
    ComPtr& operator=(const ComPtr& other) {
        if (this != &other) {
            Reset();
            ptr_ = other.ptr_;
            if (ptr_) ptr_->AddRef();
        }
        return *this;
    }
    ComPtr(ComPtr&& other) noexcept : ptr_(other.ptr_) {
        other.ptr_ = nullptr;
    }
    ComPtr& operator=(ComPtr&& other) noexcept {
        if (this != &other) {
            Reset();
            ptr_ = other.ptr_;
            other.ptr_ = nullptr;
        }
        return *this;
    }

    T* Get() const noexcept { return ptr_; }
    T* operator->() const noexcept { return ptr_; }
    explicit operator bool() const noexcept { return ptr_ != nullptr; }

    T** Put() noexcept {
        Reset();
        return &ptr_;
    }

    void Reset() noexcept {
        if (ptr_) {
            ptr_->Release();
            ptr_ = nullptr;
        }
    }

private:
    T* ptr_ = nullptr;
};

struct TextMetrics {
    float width = 0.0f;
    float height = 0.0f;
};

class D2DRenderer {
public:
    D2DRenderer();
    ~D2DRenderer();

    D2DRenderer(const D2DRenderer&) = delete;
    D2DRenderer& operator=(const D2DRenderer&) = delete;

    bool InitializeFactories();
    bool EnsureHwndTarget(HWND hwnd, UINT pixelWidth, UINT pixelHeight, float dpi);
    void ResizeHwndTarget(UINT pixelWidth, UINT pixelHeight, float dpi);
    void DiscardTarget();

    // Begins drawing to the HWND target. Returns false if target needs recreation.
    bool BeginDrawHwnd(HWND hwnd, UINT pixelWidth, UINT pixelHeight, float dpi);
    bool EndDraw();

    // Offscreen WIC render target for crisp screenshot capture.
    bool BeginDrawOffscreen(UINT pixelWidth, UINT pixelHeight, float dpi);
    bool EndDrawAndSavePng(const std::wstring& filePath);

    ID2D1RenderTarget* Target() const noexcept { return activeTarget_; }
    ID2D1Factory* D2DFactory() const noexcept { return d2dFactory_.Get(); }
    IDWriteFactory* DWriteFactory() const noexcept { return dwriteFactory_.Get(); }
    const std::wstring& FontFamily() const noexcept { return uiFontFamily_; }

    // Reusable text format factory (cached by size/weight/align).
    IDWriteTextFormat* GetTextFormat(
        float dipSize,
        DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_NORMAL,
        DWRITE_TEXT_ALIGNMENT hAlign = DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT vAlign = DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        bool wrap = false);

    TextMetrics MeasureText(std::wstring_view text, IDWriteTextFormat* format, float maxWidth = 4096.0f);

    // Drawing primitives
    void FillRect(D2D1_RECT_F rect, ColorRgba color);
    void DrawLine(D2D1_POINT_2F a, D2D1_POINT_2F b, ColorRgba color, float strokeWidth = 1.0f, bool dashed = false);
    void FillRoundedRect(D2D1_RECT_F rect, float radius, ColorRgba color);
    void DrawRoundedRect(D2D1_RECT_F rect, float radius, ColorRgba color, float strokeWidth = 1.0f);
    void FillEllipse(float cx, float cy, float rx, float ry, ColorRgba color);
    void DrawEllipse(float cx, float cy, float rx, float ry, ColorRgba color, float strokeWidth = 1.0f);
    void DrawText(std::wstring_view text, IDWriteTextFormat* format, D2D1_RECT_F rect, ColorRgba color, bool ellipsis = true);

    void FillLinearGradientRoundedRect(
        D2D1_RECT_F rect,
        float radius,
        ColorRgba startColor,
        ColorRgba endColor,
        D2D1_POINT_2F startPt,
        D2D1_POINT_2F endPt);

    void FillVerticalGlowInRoundedRect(
        D2D1_RECT_F rect,
        float radius,
        float glowHeight,
        ColorRgba topColor);

    // Vector icons (DIP coordinates)
    void DrawKeyboardIcon(D2D1_RECT_F bounds, ColorRgba color);
    void DrawMouseButtonIcon(D2D1_RECT_F bounds, ColorRgba color, bool isLeft);
    void DrawSearchIcon(D2D1_RECT_F bounds, ColorRgba color);
    void DrawExportIcon(D2D1_RECT_F bounds, ColorRgba color);
    void DrawSunIcon(D2D1_RECT_F bounds, ColorRgba color);
    void DrawMoonIcon(D2D1_RECT_F bounds, ColorRgba color);
    void DrawSortChevron(float cx, float cy, float size, bool ascending, ColorRgba color);

    // Monotone cubic Hermite spline (Fritsch-Carlson) + vertical gradient area fill
    void DrawSmoothSeries(
        const std::vector<D2D1_POINT_2F>& pts,
        float baselineY,
        ColorRgba color,
        float strokeWidth,
        float fillTopAlpha,
        bool smoothSpline);

private:
    struct FormatKey {
        int sizeTenths = 0;
        int weight = 0;
        int hAlign = 0;
        int vAlign = 0;
        bool wrap = false;
        bool operator==(const FormatKey&) const = default;
    };
    struct CachedFormat {
        FormatKey key;
        ComPtr<IDWriteTextFormat> format;
    };

    void ResolveUiFontFamily();
    ComPtr<ID2D1SolidColorBrush> MakeBrush(ColorRgba color);
    ComPtr<ID2D1StrokeStyle> GetDashedStrokeStyle();
    ComPtr<ID2D1StrokeStyle> GetRoundStrokeStyle();

    ComPtr<ID2D1Factory> d2dFactory_;
    ComPtr<IDWriteFactory> dwriteFactory_;
    ComPtr<IWICImagingFactory> wicFactory_;

    ComPtr<ID2D1HwndRenderTarget> hwndTarget_;
    ComPtr<IWICBitmap> wicBitmap_;
    ComPtr<ID2D1RenderTarget> wicTarget_;
    ID2D1RenderTarget* activeTarget_ = nullptr;

    ComPtr<ID2D1SolidColorBrush> sharedBrush_;
    ComPtr<ID2D1StrokeStyle> dashedStyle_;
    ComPtr<ID2D1StrokeStyle> roundStyle_;
    std::vector<CachedFormat> formatCache_;
    std::wstring uiFontFamily_ = L"Segoe UI";
};

} // namespace mcr::ui
