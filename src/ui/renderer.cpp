#include "ui/renderer.h"

#include <algorithm>
#include <cmath>

namespace mcr::ui {

namespace {

constexpr float kPi = 3.14159265358979323846f;

} // namespace

D2DRenderer::D2DRenderer() = default;
D2DRenderer::~D2DRenderer() {
    DiscardTarget();
    formatCache_.clear();
}

bool D2DRenderer::InitializeFactories() {
    if (!d2dFactory_) {
        if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2dFactory_.Put()))) {
            return false;
        }
    }
    if (!dwriteFactory_) {
        if (FAILED(DWriteCreateFactory(
                DWRITE_FACTORY_TYPE_SHARED,
                __uuidof(IDWriteFactory),
                reinterpret_cast<IUnknown**>(dwriteFactory_.Put())))) {
            return false;
        }
        ResolveUiFontFamily();
    }
    if (!wicFactory_) {
        CoCreateInstance(
            CLSID_WICImagingFactory,
            nullptr,
            CLSCTX_INPROC_SERVER,
            __uuidof(IWICImagingFactory),
            reinterpret_cast<void**>(wicFactory_.Put()));
    }
    return true;
}

void D2DRenderer::ResolveUiFontFamily() {
    if (!dwriteFactory_) return;
    ComPtr<IDWriteFontCollection> collection;
    if (FAILED(dwriteFactory_->GetSystemFontCollection(collection.Put(), FALSE)) || !collection) {
        uiFontFamily_ = L"Segoe UI";
        return;
    }
    UINT32 index = 0;
    BOOL exists = FALSE;
    if (SUCCEEDED(collection->FindFamilyName(L"Segoe UI Variable Text", &index, &exists)) && exists) {
        uiFontFamily_ = L"Segoe UI Variable Text";
    } else {
        uiFontFamily_ = L"Segoe UI";
    }
}

bool D2DRenderer::EnsureHwndTarget(HWND hwnd, UINT pixelWidth, UINT pixelHeight, float dpi) {
    if (!InitializeFactories() || !hwnd) return false;
    pixelWidth = std::max<UINT>(1, pixelWidth);
    pixelHeight = std::max<UINT>(1, pixelHeight);
    if (dpi < 24.0f) dpi = 96.0f;

    if (hwndTarget_) {
        return true;
    }

    D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        dpi,
        dpi);
    D2D1_HWND_RENDER_TARGET_PROPERTIES hwndProps = D2D1::HwndRenderTargetProperties(
        hwnd,
        D2D1::SizeU(pixelWidth, pixelHeight),
        D2D1_PRESENT_OPTIONS_NONE);

    HRESULT hr = d2dFactory_->CreateHwndRenderTarget(rtProps, hwndProps, hwndTarget_.Put());
    if (FAILED(hr)) {
        rtProps.type = D2D1_RENDER_TARGET_TYPE_SOFTWARE;
        hr = d2dFactory_->CreateHwndRenderTarget(rtProps, hwndProps, hwndTarget_.Put());
    }
    if (FAILED(hr) || !hwndTarget_) {
        return false;
    }

    hwndTarget_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    hwndTarget_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
    hwndTarget_->SetDpi(dpi, dpi);
    sharedBrush_.Reset();
    return true;
}

void D2DRenderer::ResizeHwndTarget(UINT pixelWidth, UINT pixelHeight, float dpi) {
    if (!hwndTarget_) return;
    pixelWidth = std::max<UINT>(1, pixelWidth);
    pixelHeight = std::max<UINT>(1, pixelHeight);
    if (dpi >= 24.0f) {
        hwndTarget_->SetDpi(dpi, dpi);
    }
    hwndTarget_->Resize(D2D1::SizeU(pixelWidth, pixelHeight));
}

void D2DRenderer::DiscardTarget() {
    activeTarget_ = nullptr;
    sharedBrush_.Reset();
    hwndTarget_.Reset();
    wicTarget_.Reset();
    wicBitmap_.Reset();
}

bool D2DRenderer::BeginDrawHwnd(HWND hwnd, UINT pixelWidth, UINT pixelHeight, float dpi) {
    if (!EnsureHwndTarget(hwnd, pixelWidth, pixelHeight, dpi)) {
        return false;
    }
    hwndTarget_->SetDpi(dpi, dpi);
    activeTarget_ = hwndTarget_.Get();
    activeTarget_->BeginDraw();
    return true;
}

bool D2DRenderer::EndDraw() {
    if (!activeTarget_) return false;
    const HRESULT hr = activeTarget_->EndDraw();
    const bool wasHwnd = (activeTarget_ == hwndTarget_.Get());
    activeTarget_ = nullptr;
    if (hr == static_cast<HRESULT>(D2DERR_RECREATE_TARGET) && wasHwnd) {
        DiscardTarget();
        return false;
    }
    return SUCCEEDED(hr);
}

bool D2DRenderer::BeginDrawOffscreen(UINT pixelWidth, UINT pixelHeight, float dpi) {
    if (!InitializeFactories() || !wicFactory_) return false;
    pixelWidth = std::max<UINT>(1, pixelWidth);
    pixelHeight = std::max<UINT>(1, pixelHeight);
    if (dpi < 24.0f) dpi = 96.0f;

    wicTarget_.Reset();
    wicBitmap_.Reset();
    sharedBrush_.Reset();

    HRESULT hr = wicFactory_->CreateBitmap(
        pixelWidth,
        pixelHeight,
        GUID_WICPixelFormat32bppPBGRA,
        WICBitmapCacheOnLoad,
        wicBitmap_.Put());
    if (FAILED(hr) || !wicBitmap_) return false;

    D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        dpi,
        dpi);

    hr = d2dFactory_->CreateWicBitmapRenderTarget(wicBitmap_.Get(), props, wicTarget_.Put());
    if (FAILED(hr) || !wicTarget_) {
        wicBitmap_.Reset();
        return false;
    }

    wicTarget_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    wicTarget_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    activeTarget_ = wicTarget_.Get();
    activeTarget_->BeginDraw();
    return true;
}

bool D2DRenderer::EndDrawAndSavePng(const std::wstring& filePath) {
    if (!activeTarget_ || !wicBitmap_ || !wicFactory_) return false;
    const HRESULT endHr = activeTarget_->EndDraw();
    activeTarget_ = nullptr;
    sharedBrush_.Reset();
    if (FAILED(endHr)) {
        wicTarget_.Reset();
        wicBitmap_.Reset();
        return false;
    }

    ComPtr<IWICStream> stream;
    HRESULT hr = wicFactory_->CreateStream(stream.Put());
    if (SUCCEEDED(hr)) {
        hr = stream->InitializeFromFilename(filePath.c_str(), GENERIC_WRITE);
    }

    ComPtr<IWICBitmapEncoder> encoder;
    if (SUCCEEDED(hr)) {
        hr = wicFactory_->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.Put());
    }
    if (SUCCEEDED(hr)) {
        hr = encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache);
    }

    ComPtr<IWICBitmapFrameEncode> frame;
    if (SUCCEEDED(hr)) {
        hr = encoder->CreateNewFrame(frame.Put(), nullptr);
    }
    if (SUCCEEDED(hr)) {
        hr = frame->Initialize(nullptr);
    }
    UINT w = 0, h = 0;
    if (SUCCEEDED(hr)) {
        wicBitmap_->GetSize(&w, &h);
        hr = frame->SetSize(w, h);
    }
    WICPixelFormatGUID pf = GUID_WICPixelFormat32bppBGRA;
    if (SUCCEEDED(hr)) {
        hr = frame->SetPixelFormat(&pf);
    }
    if (SUCCEEDED(hr)) {
        hr = frame->WriteSource(wicBitmap_.Get(), nullptr);
    }
    if (SUCCEEDED(hr)) {
        hr = frame->Commit();
    }
    if (SUCCEEDED(hr)) {
        hr = encoder->Commit();
    }

    wicTarget_.Reset();
    wicBitmap_.Reset();
    return SUCCEEDED(hr);
}

IDWriteTextFormat* D2DRenderer::GetTextFormat(
    float dipSize,
    DWRITE_FONT_WEIGHT weight,
    DWRITE_TEXT_ALIGNMENT hAlign,
    DWRITE_PARAGRAPH_ALIGNMENT vAlign,
    bool wrap) {
    if (!dwriteFactory_) return nullptr;

    FormatKey key{
        static_cast<int>(std::lround(dipSize * 10.0f)),
        static_cast<int>(weight),
        static_cast<int>(hAlign),
        static_cast<int>(vAlign),
        wrap
    };
    for (const auto& entry : formatCache_) {
        if (entry.key == key) {
            return entry.format.Get();
        }
    }

    ComPtr<IDWriteTextFormat> fmt;
    const HRESULT hr = dwriteFactory_->CreateTextFormat(
        uiFontFamily_.c_str(),
        nullptr,
        weight,
        DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL,
        dipSize,
        L"",
        fmt.Put());
    if (FAILED(hr) || !fmt) return nullptr;

    fmt->SetTextAlignment(hAlign);
    fmt->SetParagraphAlignment(vAlign);
    fmt->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);

    IDWriteTextFormat* raw = fmt.Get();
    formatCache_.push_back(CachedFormat{key, std::move(fmt)});
    return raw;
}

TextMetrics D2DRenderer::MeasureText(std::wstring_view text, IDWriteTextFormat* format, float maxWidth) {
    if (!dwriteFactory_ || !format || text.empty()) return {};
    ComPtr<IDWriteTextLayout> layout;
    if (FAILED(dwriteFactory_->CreateTextLayout(
            text.data(),
            static_cast<UINT32>(text.size()),
            format,
            maxWidth,
            1024.0f,
            layout.Put())) || !layout) {
        return {};
    }
    DWRITE_TEXT_METRICS m{};
    if (FAILED(layout->GetMetrics(&m))) return {};
    return TextMetrics{m.widthIncludingTrailingWhitespace, m.height};
}

ComPtr<ID2D1SolidColorBrush> D2DRenderer::MakeBrush(ColorRgba color) {
    if (!activeTarget_) return {};
    if (!sharedBrush_) {
        activeTarget_->CreateSolidColorBrush(color.ToD2D(), sharedBrush_.Put());
    } else {
        sharedBrush_->SetColor(color.ToD2D());
    }
    return sharedBrush_;
}

ComPtr<ID2D1StrokeStyle> D2DRenderer::GetDashedStrokeStyle() {
    if (!dashedStyle_ && d2dFactory_) {
        float dashes[] = {4.0f, 4.0f};
        d2dFactory_->CreateStrokeStyle(
            D2D1::StrokeStyleProperties(
                D2D1_CAP_STYLE_FLAT,
                D2D1_CAP_STYLE_FLAT,
                D2D1_CAP_STYLE_FLAT,
                D2D1_LINE_JOIN_ROUND,
                10.0f,
                D2D1_DASH_STYLE_CUSTOM),
            dashes,
            2,
            dashedStyle_.Put());
    }
    return dashedStyle_;
}

ComPtr<ID2D1StrokeStyle> D2DRenderer::GetRoundStrokeStyle() {
    if (!roundStyle_ && d2dFactory_) {
        d2dFactory_->CreateStrokeStyle(
            D2D1::StrokeStyleProperties(
                D2D1_CAP_STYLE_ROUND,
                D2D1_CAP_STYLE_ROUND,
                D2D1_CAP_STYLE_ROUND,
                D2D1_LINE_JOIN_ROUND),
            nullptr,
            0,
            roundStyle_.Put());
    }
    return roundStyle_;
}

void D2DRenderer::FillRect(D2D1_RECT_F rect, ColorRgba color) {
    if (!activeTarget_) return;
    auto brush = MakeBrush(color);
    if (brush) activeTarget_->FillRectangle(rect, brush.Get());
}

void D2DRenderer::DrawLine(D2D1_POINT_2F a, D2D1_POINT_2F b, ColorRgba color, float strokeWidth, bool dashed) {
    if (!activeTarget_) return;
    auto brush = MakeBrush(color);
    if (!brush) return;
    ID2D1StrokeStyle* style = dashed ? GetDashedStrokeStyle().Get() : nullptr;
    activeTarget_->DrawLine(a, b, brush.Get(), strokeWidth, style);
}

void D2DRenderer::FillRoundedRect(D2D1_RECT_F rect, float radius, ColorRgba color) {
    if (!activeTarget_) return;
    auto brush = MakeBrush(color);
    if (!brush) return;
    const float maxR = std::min(rect.right - rect.left, rect.bottom - rect.top) * 0.5f;
    const float r = std::clamp(radius, 0.0f, std::max(0.0f, maxR));
    activeTarget_->FillRoundedRectangle(D2D1::RoundedRect(rect, r, r), brush.Get());
}

void D2DRenderer::DrawRoundedRect(D2D1_RECT_F rect, float radius, ColorRgba color, float strokeWidth) {
    if (!activeTarget_) return;
    auto brush = MakeBrush(color);
    if (!brush) return;
    const float maxR = std::min(rect.right - rect.left, rect.bottom - rect.top) * 0.5f;
    const float r = std::clamp(radius, 0.0f, std::max(0.0f, maxR));
    activeTarget_->DrawRoundedRectangle(D2D1::RoundedRect(rect, r, r), brush.Get(), strokeWidth);
}

void D2DRenderer::FillEllipse(float cx, float cy, float rx, float ry, ColorRgba color) {
    if (!activeTarget_) return;
    auto brush = MakeBrush(color);
    if (brush) activeTarget_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rx, ry), brush.Get());
}

void D2DRenderer::DrawEllipse(float cx, float cy, float rx, float ry, ColorRgba color, float strokeWidth) {
    if (!activeTarget_) return;
    auto brush = MakeBrush(color);
    if (brush) activeTarget_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rx, ry), brush.Get(), strokeWidth);
}

void D2DRenderer::DrawText(std::wstring_view text, IDWriteTextFormat* format, D2D1_RECT_F rect, ColorRgba color, bool ellipsis) {
    if (!activeTarget_ || !dwriteFactory_ || !format || text.empty()) return;
    auto brush = MakeBrush(color);
    if (!brush) return;

    if (!ellipsis) {
        activeTarget_->DrawText(
            text.data(),
            static_cast<UINT32>(text.size()),
            format,
            rect,
            brush.Get(),
            static_cast<D2D1_DRAW_TEXT_OPTIONS>(D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT | D2D1_DRAW_TEXT_OPTIONS_CLIP));
        return;
    }

    const float w = std::max(1.0f, rect.right - rect.left);
    const float h = std::max(1.0f, rect.bottom - rect.top);
    ComPtr<IDWriteTextLayout> layout;
    if (FAILED(dwriteFactory_->CreateTextLayout(
            text.data(),
            static_cast<UINT32>(text.size()),
            format,
            w,
            h,
            layout.Put())) || !layout) {
        return;
    }

    ComPtr<IDWriteInlineObject> trimmingSign;
    dwriteFactory_->CreateEllipsisTrimmingSign(format, trimmingSign.Put());
    DWRITE_TRIMMING trimming{};
    trimming.granularity = DWRITE_TRIMMING_GRANULARITY_CHARACTER;
    layout->SetTrimming(&trimming, trimmingSign.Get());

    activeTarget_->DrawTextLayout(
        D2D1::Point2F(rect.left, rect.top),
        layout.Get(),
        brush.Get(),
        static_cast<D2D1_DRAW_TEXT_OPTIONS>(D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT | D2D1_DRAW_TEXT_OPTIONS_CLIP));
}

void D2DRenderer::FillLinearGradientRoundedRect(
    D2D1_RECT_F rect,
    float radius,
    ColorRgba startColor,
    ColorRgba endColor,
    D2D1_POINT_2F startPt,
    D2D1_POINT_2F endPt) {
    if (!activeTarget_) return;
    D2D1_GRADIENT_STOP stops[2] = {
        {0.0f, startColor.ToD2D()},
        {1.0f, endColor.ToD2D()}
    };
    ComPtr<ID2D1GradientStopCollection> stopCol;
    if (FAILED(activeTarget_->CreateGradientStopCollection(stops, 2, stopCol.Put())) || !stopCol) return;

    ComPtr<ID2D1LinearGradientBrush> grad;
    if (FAILED(activeTarget_->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties(startPt, endPt),
            stopCol.Get(),
            grad.Put())) || !grad) {
        return;
    }

    const float maxR = std::min(rect.right - rect.left, rect.bottom - rect.top) * 0.5f;
    const float r = std::clamp(radius, 0.0f, std::max(0.0f, maxR));
    activeTarget_->FillRoundedRectangle(D2D1::RoundedRect(rect, r, r), grad.Get());
}

void D2DRenderer::FillVerticalGlowInRoundedRect(
    D2D1_RECT_F rect,
    float radius,
    float glowHeight,
    ColorRgba topColor) {
    if (!activeTarget_ || !d2dFactory_) return;
    const float maxR = std::min(rect.right - rect.left, rect.bottom - rect.top) * 0.5f;
    const float r = std::clamp(radius, 0.0f, std::max(0.0f, maxR));

    ComPtr<ID2D1RoundedRectangleGeometry> clipGeom;
    if (FAILED(d2dFactory_->CreateRoundedRectangleGeometry(D2D1::RoundedRect(rect, r, r), clipGeom.Put())) || !clipGeom) {
        return;
    }

    ComPtr<ID2D1Layer> layer;
    if (FAILED(activeTarget_->CreateLayer(layer.Put())) || !layer) return;

    activeTarget_->PushLayer(
        D2D1::LayerParameters(rect, clipGeom.Get()),
        layer.Get());

    D2D1_GRADIENT_STOP stops[2] = {
        {0.0f, topColor.ToD2D()},
        {1.0f, topColor.WithAlpha(0).ToD2D()}
    };
    ComPtr<ID2D1GradientStopCollection> stopCol;
    if (SUCCEEDED(activeTarget_->CreateGradientStopCollection(stops, 2, stopCol.Put())) && stopCol) {
        ComPtr<ID2D1LinearGradientBrush> grad;
        if (SUCCEEDED(activeTarget_->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(
                    D2D1::Point2F(rect.left, rect.top),
                    D2D1::Point2F(rect.left, rect.top + glowHeight)),
                stopCol.Get(),
                grad.Put())) && grad) {
            activeTarget_->FillRectangle(
                D2D1::RectF(rect.left, rect.top, rect.right, rect.top + glowHeight),
                grad.Get());
        }
    }

    activeTarget_->PopLayer();
}

void D2DRenderer::DrawKeyboardIcon(D2D1_RECT_F bounds, ColorRgba color) {
    if (!activeTarget_) return;
    const float w = bounds.right - bounds.left;
    const float fullH = bounds.bottom - bounds.top;
    const float h = fullH * 0.68f;
    const float y = bounds.top + (fullH - h) * 0.5f;
    const D2D1_RECT_F body = D2D1::RectF(bounds.left, y, bounds.right, y + h);

    DrawRoundedRect(body, w * 0.16f, color, std::max(1.4f, w * 0.08f));

    const float keyW = w * 0.13f;
    const float keyH = h * 0.17f;
    const float startX = body.left + w * 0.16f;
    const float row1Y = body.top + h * 0.25f;
    const float gap = w * 0.06f;

    for (int i = 0; i < 4; ++i) {
        const float kx = startX + static_cast<float>(i) * (keyW + gap);
        FillRoundedRect(D2D1::RectF(kx, row1Y, kx + keyW, row1Y + keyH), 0.8f, color);
    }
    const float row2Y = body.top + h * 0.59f;
    FillRoundedRect(D2D1::RectF(startX + keyW * 0.6f, row2Y, startX + keyW * 0.6f + w * 0.52f, row2Y + keyH), 0.8f, color);
}

void D2DRenderer::DrawMouseButtonIcon(D2D1_RECT_F bounds, ColorRgba color, bool isLeft) {
    if (!activeTarget_ || !d2dFactory_) return;
    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float w = bw * 0.68f;
    const float h = bh * 0.94f;
    const float x = bounds.left + (bw - w) * 0.5f;
    const float y = bounds.top + (bh - h) * 0.5f;
    const D2D1_RECT_F body = D2D1::RectF(x, y, x + w, y + h);
    const float r = w * 0.45f;
    const float midX = body.left + w * 0.5f;
    const float splitY = body.top + h * 0.44f;

    ComPtr<ID2D1RoundedRectangleGeometry> clipGeom;
    if (SUCCEEDED(d2dFactory_->CreateRoundedRectangleGeometry(D2D1::RoundedRect(body, r, r), clipGeom.Put())) && clipGeom) {
        ComPtr<ID2D1Layer> layer;
        if (SUCCEEDED(activeTarget_->CreateLayer(layer.Put())) && layer) {
            activeTarget_->PushLayer(D2D1::LayerParameters(body, clipGeom.Get()), layer.Get());
            const D2D1_RECT_F hi = isLeft
                ? D2D1::RectF(body.left, body.top, midX, splitY)
                : D2D1::RectF(midX, body.top, body.right, splitY);
            FillRect(hi, color.WithAlpha(145));
            activeTarget_->PopLayer();
        }
    }

    const float stroke = std::max(1.4f, bw * 0.08f);
    DrawRoundedRect(body, r, color, stroke);
    DrawLine(D2D1::Point2F(body.left, splitY), D2D1::Point2F(body.right, splitY), color, stroke);
    DrawLine(D2D1::Point2F(midX, body.top), D2D1::Point2F(midX, splitY), color, stroke);
}

void D2DRenderer::DrawSearchIcon(D2D1_RECT_F bounds, ColorRgba color) {
    if (!activeTarget_) return;
    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float d = std::min(bw, bh) * 0.72f;
    const float r = d * 0.5f;
    const float cx = bounds.left + r;
    const float cy = bounds.top + r;
    DrawEllipse(cx, cy, r, r, color, 1.5f);
    auto brush = MakeBrush(color);
    if (brush) {
        activeTarget_->DrawLine(
            D2D1::Point2F(bounds.left + d * 0.85f, bounds.top + d * 0.85f),
            D2D1::Point2F(bounds.right, bounds.bottom),
            brush.Get(),
            1.5f,
            GetRoundStrokeStyle().Get());
    }
}

void D2DRenderer::DrawExportIcon(D2D1_RECT_F bounds, ColorRgba color) {
    if (!activeTarget_) return;
    auto brush = MakeBrush(color);
    if (!brush) return;
    auto style = GetRoundStrokeStyle();

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float midX = bounds.left + bw * 0.5f;
    const float trayTop = bounds.top + bh * 0.58f;

    activeTarget_->DrawLine(D2D1::Point2F(bounds.left, trayTop), D2D1::Point2F(bounds.left, bounds.bottom), brush.Get(), 1.5f, style.Get());
    activeTarget_->DrawLine(D2D1::Point2F(bounds.left, bounds.bottom), D2D1::Point2F(bounds.right, bounds.bottom), brush.Get(), 1.5f, style.Get());
    activeTarget_->DrawLine(D2D1::Point2F(bounds.right, bounds.bottom), D2D1::Point2F(bounds.right, trayTop), brush.Get(), 1.5f, style.Get());

    const float arrowTipY = bounds.top + bh * 0.68f;
    const float arrowWingY = bounds.top + bh * 0.44f;
    activeTarget_->DrawLine(D2D1::Point2F(midX, bounds.top), D2D1::Point2F(midX, arrowTipY), brush.Get(), 1.5f, style.Get());
    activeTarget_->DrawLine(D2D1::Point2F(midX - bw * 0.24f, arrowWingY), D2D1::Point2F(midX, arrowTipY), brush.Get(), 1.5f, style.Get());
    activeTarget_->DrawLine(D2D1::Point2F(midX + bw * 0.24f, arrowWingY), D2D1::Point2F(midX, arrowTipY), brush.Get(), 1.5f, style.Get());
}

void D2DRenderer::DrawSunIcon(D2D1_RECT_F bounds, ColorRgba color) {
    if (!activeTarget_) return;
    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float cx = bounds.left + bw * 0.5f;
    const float cy = bounds.top + bh * 0.5f;
    const float r = std::min(bw, bh) * 0.22f;

    DrawEllipse(cx, cy, r, r, color, 1.5f);
    auto brush = MakeBrush(color);
    if (!brush) return;
    auto style = GetRoundStrokeStyle();

    const float r1 = r * 1.48f;
    const float r2 = r * 2.02f;
    for (int i = 0; i < 8; ++i) {
        const float angle = static_cast<float>(i) * (kPi / 4.0f);
        const float c = std::cos(angle);
        const float s = std::sin(angle);
        activeTarget_->DrawLine(
            D2D1::Point2F(cx + c * r1, cy + s * r1),
            D2D1::Point2F(cx + c * r2, cy + s * r2),
            brush.Get(),
            1.5f,
            style.Get());
    }
}

void D2DRenderer::DrawMoonIcon(D2D1_RECT_F bounds, ColorRgba color) {
    if (!activeTarget_ || !d2dFactory_) return;
    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float size = std::min(bw, bh) * 0.72f;
    const float r = size * 0.5f;
    const float cx = bounds.left + bw * 0.5f;
    const float cy = bounds.top + bh * 0.5f;

    ComPtr<ID2D1EllipseGeometry> outer;
    ComPtr<ID2D1EllipseGeometry> cut;
    ComPtr<ID2D1PathGeometry> combined;
    if (FAILED(d2dFactory_->CreateEllipseGeometry(D2D1::Ellipse(D2D1::Point2F(cx, cy), r, r), outer.Put())) ||
        FAILED(d2dFactory_->CreateEllipseGeometry(D2D1::Ellipse(D2D1::Point2F(cx + size * 0.28f, cy - size * 0.14f), r * 0.96f, r * 0.96f), cut.Put())) ||
        FAILED(d2dFactory_->CreatePathGeometry(combined.Put()))) {
        return;
    }

    ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(combined->Open(sink.Put()))) return;
    outer->CombineWithGeometry(cut.Get(), D2D1_COMBINE_MODE_EXCLUDE, nullptr, sink.Get());
    sink->Close();

    auto brush = MakeBrush(color);
    if (brush) activeTarget_->FillGeometry(combined.Get(), brush.Get());
}

void D2DRenderer::DrawSortChevron(float cx, float cy, float size, bool ascending, ColorRgba color) {
    if (!activeTarget_) return;
    auto brush = MakeBrush(color);
    if (!brush) return;
    auto style = GetRoundStrokeStyle();
    const float hw = size * 0.5f;
    const float hh = size * 0.3f;
    if (ascending) {
        activeTarget_->DrawLine(D2D1::Point2F(cx - hw, cy + hh), D2D1::Point2F(cx, cy - hh), brush.Get(), 1.5f, style.Get());
        activeTarget_->DrawLine(D2D1::Point2F(cx, cy - hh), D2D1::Point2F(cx + hw, cy + hh), brush.Get(), 1.5f, style.Get());
    } else {
        activeTarget_->DrawLine(D2D1::Point2F(cx - hw, cy - hh), D2D1::Point2F(cx, cy + hh), brush.Get(), 1.5f, style.Get());
        activeTarget_->DrawLine(D2D1::Point2F(cx, cy + hh), D2D1::Point2F(cx + hw, cy - hh), brush.Get(), 1.5f, style.Get());
    }
}

void D2DRenderer::DrawSmoothSeries(
    const std::vector<D2D1_POINT_2F>& pts,
    float baselineY,
    ColorRgba color,
    float strokeWidth,
    float fillTopAlpha,
    bool smoothSpline) {
    if (!activeTarget_ || !d2dFactory_ || pts.empty()) return;

    if (pts.size() == 1) {
        FillEllipse(pts[0].x, pts[0].y, 4.0f, 4.0f, color);
        return;
    }

    const size_t n = pts.size();
    std::vector<D2D1_BEZIER_SEGMENT> segments;

    if (smoothSpline && n >= 3) {
        std::vector<float> dx(n - 1), dy(n - 1), slopes(n - 1);
        for (size_t i = 0; i < n - 1; ++i) {
            dx[i] = pts[i + 1].x - pts[i].x;
            dy[i] = pts[i + 1].y - pts[i].y;
            slopes[i] = std::abs(dx[i]) > 1e-5f ? (dy[i] / dx[i]) : 0.0f;
        }
        std::vector<float> tangents(n);
        tangents[0] = slopes[0];
        tangents[n - 1] = slopes[n - 2];
        for (size_t i = 1; i < n - 1; ++i) {
            tangents[i] = (slopes[i - 1] * slopes[i] <= 0.0f) ? 0.0f : (slopes[i - 1] + slopes[i]) * 0.5f;
        }
        for (size_t i = 0; i < n - 1; ++i) {
            if (std::abs(slopes[i]) < 1e-5f) {
                tangents[i] = 0.0f;
                tangents[i + 1] = 0.0f;
                continue;
            }
            const float a = tangents[i] / slopes[i];
            const float b = tangents[i + 1] / slopes[i];
            const float sumSq = a * a + b * b;
            if (sumSq > 9.0f) {
                const float tau = 3.0f / std::sqrt(sumSq);
                tangents[i] = tau * a * slopes[i];
                tangents[i + 1] = tau * b * slopes[i];
            }
        }
        segments.reserve(n - 1);
        for (size_t i = 0; i < n - 1; ++i) {
            const float h = dx[i];
            segments.push_back(D2D1::BezierSegment(
                D2D1::Point2F(pts[i].x + h / 3.0f, pts[i].y + tangents[i] * h / 3.0f),
                D2D1::Point2F(pts[i + 1].x - h / 3.0f, pts[i + 1].y - tangents[i + 1] * h / 3.0f),
                pts[i + 1]));
        }
    }

    // Build line geometry
    ComPtr<ID2D1PathGeometry> lineGeom;
    if (SUCCEEDED(d2dFactory_->CreatePathGeometry(lineGeom.Put())) && lineGeom) {
        ComPtr<ID2D1GeometrySink> sink;
        if (SUCCEEDED(lineGeom->Open(sink.Put()))) {
            sink->BeginFigure(pts[0], D2D1_FIGURE_BEGIN_HOLLOW);
            if (!segments.empty()) {
                for (const auto& seg : segments) sink->AddBezier(seg);
            } else {
                sink->AddLines(&pts[1], static_cast<UINT32>(n - 1));
            }
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            sink->Close();
        }
    }

    // Build closed fill geometry
    float minY = baselineY;
    for (const auto& pt : pts) minY = std::min(minY, pt.y);

    ComPtr<ID2D1PathGeometry> fillGeom;
    if (fillTopAlpha > 0.0f && SUCCEEDED(d2dFactory_->CreatePathGeometry(fillGeom.Put())) && fillGeom) {
        ComPtr<ID2D1GeometrySink> sink;
        if (SUCCEEDED(fillGeom->Open(sink.Put()))) {
            sink->BeginFigure(pts[0], D2D1_FIGURE_BEGIN_FILLED);
            if (!segments.empty()) {
                for (const auto& seg : segments) sink->AddBezier(seg);
            } else {
                sink->AddLines(&pts[1], static_cast<UINT32>(n - 1));
            }
            sink->AddLine(D2D1::Point2F(pts.back().x, baselineY));
            sink->AddLine(D2D1::Point2F(pts.front().x, baselineY));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            sink->Close();
        }

        D2D1_GRADIENT_STOP stops[2] = {
            {0.0f, color.ToD2D(fillTopAlpha)},
            {1.0f, color.ToD2D(0.0f)}
        };
        ComPtr<ID2D1GradientStopCollection> stopCol;
        if (SUCCEEDED(activeTarget_->CreateGradientStopCollection(stops, 2, stopCol.Put())) && stopCol) {
            ComPtr<ID2D1LinearGradientBrush> areaBrush;
            if (SUCCEEDED(activeTarget_->CreateLinearGradientBrush(
                    D2D1::LinearGradientBrushProperties(
                        D2D1::Point2F(pts.front().x, minY),
                        D2D1::Point2F(pts.front().x, baselineY)),
                    stopCol.Get(),
                    areaBrush.Put())) && areaBrush) {
                activeTarget_->FillGeometry(fillGeom.Get(), areaBrush.Get());
            }
        }
    }

    if (lineGeom) {
        auto brush = MakeBrush(color);
        if (brush) {
            activeTarget_->DrawGeometry(lineGeom.Get(), brush.Get(), strokeWidth, GetRoundStrokeStyle().Get());
        }
    }
}

} // namespace mcr::ui
