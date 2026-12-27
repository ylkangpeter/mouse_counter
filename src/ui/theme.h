#pragma once

#include <d2d1.h>
#include <windows.h>

#include <cstdint>
#include <string_view>

namespace mcr::ui {

enum class ThemeMode {
    System,
    Dark,
    Light
};

struct ColorRgba {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
    uint8_t a = 255;

    constexpr ColorRgba() = default;
    constexpr ColorRgba(uint8_t red, uint8_t green, uint8_t blue, uint8_t alpha = 255)
        : r(red), g(green), b(blue), a(alpha) {}

    constexpr ColorRgba WithAlpha(uint8_t alpha) const noexcept {
        return ColorRgba{r, g, b, alpha};
    }

    D2D1_COLOR_F ToD2D(float alphaScale = 1.0f) const noexcept {
        return D2D1_COLOR_F{
            static_cast<float>(r) / 255.0f,
            static_cast<float>(g) / 255.0f,
            static_cast<float>(b) / 255.0f,
            (static_cast<float>(a) / 255.0f) * alphaScale
        };
    }

    COLORREF ToColorRef() const noexcept {
        return RGB(r, g, b);
    }

    ColorRgba Adjust(float delta) const noexcept {
        auto clampByte = [](float v) -> uint8_t {
            if (v < 0.0f) return 0;
            if (v > 255.0f) return 255;
            return static_cast<uint8_t>(v);
        };
        if (delta >= 0.0f) {
            return ColorRgba{
                clampByte(r + (255.0f - r) * delta),
                clampByte(g + (255.0f - g) * delta),
                clampByte(b + (255.0f - b) * delta),
                a
            };
        }
        const float factor = 1.0f + delta;
        return ColorRgba{
            clampByte(r * factor),
            clampByte(g * factor),
            clampByte(b * factor),
            a
        };
    }
};

struct ThemePalette {
    bool isDark = true;
    ColorRgba background;
    ColorRgba surface;
    ColorRgba surfaceAlt;
    ColorRgba surfaceHover;
    ColorRgba border;
    ColorRgba textPrimary;
    ColorRgba textSecondary;
    ColorRgba textMuted;
    ColorRgba accentKeyboard;
    ColorRgba accentLeft;
    ColorRgba accentRight;
    ColorRgba accentPrimary;
    ColorRgba gridLine;
    ColorRgba tooltipBackground;
    ColorRgba tooltipBorder;
    ColorRgba keycapBackground;
    ColorRgba keycapBorder;
    ColorRgba selectionBackground;
    ColorRgba headerBackground;
    ColorRgba statusBackground;
    ColorRgba liveDot;
    ColorRgba altRow;
};

class ThemeManager {
public:
    static const ThemePalette& Dark() noexcept;
    static const ThemePalette& Light() noexcept;

    static ThemeMode CurrentMode() noexcept;
    static void SetMode(ThemeMode mode) noexcept;
    static const ThemePalette& Current() noexcept;
    static const ThemePalette& Resolve(ThemeMode mode) noexcept;

    static ThemeMode Parse(std::string_view value) noexcept;
    static const char* ToConfigValue(ThemeMode mode) noexcept;
    static bool ResolveSystemIsDark() noexcept;

    static void ApplyNativeWindowChrome(HWND hwnd, const ThemePalette& palette) noexcept;
    static void ApplyNativeMenuTheme(bool isDark) noexcept;
};

} // namespace mcr::ui
