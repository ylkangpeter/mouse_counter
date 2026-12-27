#include "ui/theme.h"

#include "core/models.h"

#include <dwmapi.h>
#include <uxtheme.h>

#include <atomic>

namespace mcr::ui {

namespace {

std::atomic<int> g_themeMode{static_cast<int>(ThemeMode::System)};

const ThemePalette kDarkPalette{
    true,
    ColorRgba{13, 17, 23},
    ColorRgba{22, 27, 36},
    ColorRgba{30, 36, 48},
    ColorRgba{38, 46, 61},
    ColorRgba{44, 53, 69},
    ColorRgba{238, 242, 249},
    ColorRgba{160, 174, 194},
    ColorRgba{110, 124, 145},
    ColorRgba{88, 166, 255},
    ColorRgba{52, 211, 153},
    ColorRgba{251, 113, 133},
    ColorRgba{88, 166, 255},
    ColorRgba{35, 43, 56},
    ColorRgba{19, 24, 33, 245},
    ColorRgba{63, 77, 99},
    ColorRgba{36, 44, 58},
    ColorRgba{62, 75, 97},
    ColorRgba{38, 63, 99},
    ColorRgba{18, 22, 30},
    ColorRgba{17, 21, 28},
    ColorRgba{52, 211, 153},
    ColorRgba{26, 32, 42}
};

const ThemePalette kLightPalette{
    false,
    ColorRgba{242, 245, 250},
    ColorRgba{255, 255, 255},
    ColorRgba{236, 241, 248},
    ColorRgba{227, 234, 244},
    ColorRgba{216, 223, 234},
    ColorRgba{21, 28, 39},
    ColorRgba{85, 98, 117},
    ColorRgba{132, 145, 164},
    ColorRgba{37, 99, 235},
    ColorRgba{13, 148, 108},
    ColorRgba{225, 29, 72},
    ColorRgba{37, 99, 235},
    ColorRgba{228, 233, 242},
    ColorRgba{255, 255, 255, 250},
    ColorRgba{199, 209, 224},
    ColorRgba{241, 245, 250},
    ColorRgba{201, 211, 226},
    ColorRgba{219, 234, 254},
    ColorRgba{255, 255, 255},
    ColorRgba{248, 250, 252},
    ColorRgba{16, 163, 117},
    ColorRgba{248, 250, 253}
};

} // namespace

const ThemePalette& ThemeManager::Dark() noexcept {
    return kDarkPalette;
}

const ThemePalette& ThemeManager::Light() noexcept {
    return kLightPalette;
}

ThemeMode ThemeManager::CurrentMode() noexcept {
    return static_cast<ThemeMode>(g_themeMode.load(std::memory_order_relaxed));
}

void ThemeManager::SetMode(ThemeMode mode) noexcept {
    g_themeMode.store(static_cast<int>(mode), std::memory_order_relaxed);
}

const ThemePalette& ThemeManager::Current() noexcept {
    return Resolve(CurrentMode());
}

const ThemePalette& ThemeManager::Resolve(ThemeMode mode) noexcept {
    switch (mode) {
        case ThemeMode::Dark: return kDarkPalette;
        case ThemeMode::Light: return kLightPalette;
        case ThemeMode::System: return ResolveSystemIsDark() ? kDarkPalette : kLightPalette;
    }
    return kDarkPalette;
}

ThemeMode ThemeManager::Parse(std::string_view value) noexcept {
    if (core::EqualsIgnoreCaseAscii(value, "dark")) return ThemeMode::Dark;
    if (core::EqualsIgnoreCaseAscii(value, "light")) return ThemeMode::Light;
    return ThemeMode::System;
}

const char* ThemeManager::ToConfigValue(ThemeMode mode) noexcept {
    switch (mode) {
        case ThemeMode::Dark: return "Dark";
        case ThemeMode::Light: return "Light";
        case ThemeMode::System: return "System";
    }
    return "System";
}

bool ThemeManager::ResolveSystemIsDark() noexcept {
    HKEY key = nullptr;
    if (RegOpenKeyExW(
            HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            0,
            KEY_READ,
            &key) != ERROR_SUCCESS) {
        return false;
    }

    DWORD value = 1;
    DWORD size = sizeof(value);
    DWORD type = 0;
    const LONG rc = RegQueryValueExW(key, L"AppsUseLightTheme", nullptr, &type, reinterpret_cast<BYTE*>(&value), &size);
    RegCloseKey(key);
    if (rc == ERROR_SUCCESS && type == REG_DWORD) {
        return value == 0;
    }
    return false;
}

void ThemeManager::ApplyNativeWindowChrome(HWND hwnd, const ThemePalette& palette) noexcept {
    if (!hwnd) return;
    BOOL useDark = palette.isDark ? TRUE : FALSE;
    constexpr DWORD kDwmwaUseImmersiveDarkMode = 20;
    constexpr DWORD kDwmwaUseImmersiveDarkModeOld = 19;
    if (FAILED(DwmSetWindowAttribute(hwnd, kDwmwaUseImmersiveDarkMode, &useDark, sizeof(useDark)))) {
        DwmSetWindowAttribute(hwnd, kDwmwaUseImmersiveDarkModeOld, &useDark, sizeof(useDark));
    }
    // Optional caption color for Windows 11 22H2+ (ignored gracefully on older builds).
    constexpr DWORD kDwmwaCaptionColor = 35;
    COLORREF caption = palette.headerBackground.ToColorRef();
    DwmSetWindowAttribute(hwnd, kDwmwaCaptionColor, &caption, sizeof(caption));
    ApplyNativeMenuTheme(palette.isDark);
}

void ThemeManager::ApplyNativeMenuTheme(bool isDark) noexcept {
    // Undocumented uxtheme ordinals (135 = SetPreferredAppMode, 136 = FlushMenuThemes)
    // are intentionally optional; load dynamically and ignore if unavailable.
    using SetPreferredAppModeFn = int(WINAPI*)(int);
    using FlushMenuThemesFn = void(WINAPI*)();
    static HMODULE uxtheme = GetModuleHandleW(L"uxtheme.dll");
    if (!uxtheme) {
        uxtheme = LoadLibraryW(L"uxtheme.dll");
    }
    if (!uxtheme) return;
    const auto rawSetMode = reinterpret_cast<void*>(GetProcAddress(uxtheme, MAKEINTRESOURCEA(135)));
    const auto rawFlushMenus = reinterpret_cast<void*>(GetProcAddress(uxtheme, MAKEINTRESOURCEA(136)));
    auto setMode = reinterpret_cast<SetPreferredAppModeFn>(rawSetMode);
    auto flushMenus = reinterpret_cast<FlushMenuThemesFn>(rawFlushMenus);
    if (setMode) {
        // 2 = ForceDark, 3 = ForceLight
        setMode(isDark ? 2 : 3);
    }
    if (flushMenus) {
        flushMenus();
    }
}

} // namespace mcr::ui
