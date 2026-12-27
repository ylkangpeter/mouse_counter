#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace mcr::ui {

enum class AppLanguage {
    En,
    Zh
};

class Localization {
public:
    static AppLanguage Current() noexcept;
    static void SetLanguage(AppLanguage lang) noexcept;
    static AppLanguage Parse(std::string_view code) noexcept;
    static const char* ToCode(AppLanguage lang) noexcept;

    // Returns wide string for DirectWrite / Win32 APIs.
    static std::wstring T(std::string_view key);

    // Formatting helpers.
    static std::wstring FormatInt(int64_t value);
    static std::wstring FormatCompact(int64_t value);
    static std::wstring FormatOneDecimal(double value);
    static std::wstring ReplaceToken(std::wstring templ, std::wstring_view token, std::wstring_view replacement);

    static std::wstring HistorySummary(size_t days, int64_t events);
    static std::wstring KeysSummary(size_t keys, int64_t presses);
    static std::wstring StatusToday(int64_t count);
    static std::wstring StatusActiveDays(int days);
    static std::wstring StatusSaved(std::wstring_view hhmmss);
    static std::wstring ChartInsight(bool weekly, int64_t peak, int64_t avg);
    static std::wstring TrayToday(int64_t kb, int64_t left, int64_t right);
    static std::wstring ImportCsvSuccess(int imported, int skipped, int64_t homeKeys);
    static std::wstring ImportDbSuccess(int imported, int skipped);
    static std::wstring ExportSuccess(std::wstring_view path);
};

} // namespace mcr::ui
