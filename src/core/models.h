#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <compare>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mcr::core {

struct IsoWeek {
    int year = 1970;
    int week = 1;

    auto operator<=>(const IsoWeek&) const = default;
};

struct Date {
    int year = 1970;
    int month = 1; // 1..12
    int day = 1;   // 1..31

    auto operator<=>(const Date&) const = default;

    static constexpr bool IsLeapYear(int y) noexcept {
        return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
    }

    static constexpr int DaysInMonth(int y, int m) noexcept {
        constexpr int kDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
        if (m < 1 || m > 12) return 0;
        if (m == 2 && IsLeapYear(y)) return 29;
        return kDays[m - 1];
    }

    constexpr bool IsValid() const noexcept {
        return year >= 1 && year <= 9999 &&
               month >= 1 && month <= 12 &&
               day >= 1 && day <= DaysInMonth(year, month);
    }

    // Howard Hinnant's days_from_civil (days since 1970-01-01).
    constexpr int64_t DayNumber() const noexcept {
        int y = year - (month <= 2 ? 1 : 0);
        const int era = (y >= 0 ? y : y - 399) / 400;
        const unsigned yoe = static_cast<unsigned>(y - era * 400);
        const unsigned m = static_cast<unsigned>(month);
        const unsigned d = static_cast<unsigned>(day);
        const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
        const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
        return static_cast<int64_t>(era) * 146097 + static_cast<int64_t>(doe) - 719468;
    }

    // Howard Hinnant's civil_from_days.
    static constexpr Date FromDayNumber(int64_t z) noexcept {
        z += 719468;
        const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
        const unsigned doe = static_cast<unsigned>(z - era * 146097);
        const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
        int y = static_cast<int>(yoe) + static_cast<int>(era) * 400;
        const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
        const unsigned mp = (5 * doy + 2) / 153;
        const unsigned d = doy - (153 * mp + 2) / 5 + 1;
        const unsigned m = mp + (mp < 10 ? 3 : -9);
        y += (m <= 2 ? 1 : 0);
        return Date{y, static_cast<int>(m), static_cast<int>(d)};
    }

    constexpr Date AddDays(int64_t delta) const noexcept {
        return FromDayNumber(DayNumber() + delta);
    }

    // 0 = Sunday, 1 = Monday, ..., 6 = Saturday
    constexpr int DayOfWeekSun0() const noexcept {
        const int64_t z = DayNumber();
        const int64_t r = (z >= -4) ? ((z + 4) % 7) : ((z + 5) % 7 + 6);
        return static_cast<int>(r);
    }

    // 1 = Monday, ..., 7 = Sunday
    constexpr int DayOfWeekIso() const noexcept {
        const int w = DayOfWeekSun0();
        return w == 0 ? 7 : w;
    }

    constexpr int DayOfYear() const noexcept {
        return static_cast<int>(DayNumber() - Date{year, 1, 1}.DayNumber()) + 1;
    }

    constexpr IsoWeek GetIsoWeek() const noexcept {
        const int dow = DayOfWeekIso();
        // Shift to Thursday of the same ISO week to determine the ISO week-year.
        const Date thursday = AddDays(4 - dow);
        const int isoYear = thursday.year;
        const int isoWeek = (thursday.DayOfYear() - 1) / 7 + 1;
        return IsoWeek{isoYear, isoWeek};
    }

    std::string ToIsoString() const {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d", year, month, day);
        return std::string(buf);
    }

    std::string ToMonthDayString() const {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "%02d-%02d", month, day);
        return std::string(buf);
    }

    std::string ToYearMonthString() const {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "%04d-%02d", year, month);
        return std::string(buf);
    }

    std::string_view ShortWeekdayEn() const noexcept {
        static constexpr std::string_view kNames[7] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
        return kNames[DayOfWeekSun0()];
    }

    static bool TryParse(std::string_view text, Date& out) noexcept {
        // Trim ASCII whitespace.
        while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) text.remove_prefix(1);
        while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.remove_suffix(1);
        if (text.empty()) return false;

        // Allow optional trailing time part separated by ' ' or 'T'.
        const size_t sepPos = text.find_first_of(" T");
        if (sepPos != std::string_view::npos) {
            text = text.substr(0, sepPos);
        }

        // Parse YYYY-M-D or YYYY/M/D.
        auto parsePart = [&](std::string_view& sv, int& val) -> bool {
            if (sv.empty() || !std::isdigit(static_cast<unsigned char>(sv.front()))) return false;
            int acc = 0;
            int digits = 0;
            while (!sv.empty() && std::isdigit(static_cast<unsigned char>(sv.front()))) {
                acc = acc * 10 + (sv.front() - '0');
                sv.remove_prefix(1);
                if (++digits > 4) return false;
            }
            val = acc;
            return digits > 0;
        };

        int y = 0, m = 0, d = 0;
        if (!parsePart(text, y)) return false;
        if (text.empty() || (text.front() != '-' && text.front() != '/')) return false;
        const char delim = text.front();
        text.remove_prefix(1);
        if (!parsePart(text, m)) return false;
        if (text.empty() || text.front() != delim) return false;
        text.remove_prefix(1);
        if (!parsePart(text, d)) return false;
        if (!text.empty()) return false;

        Date candidate{y, m, d};
        if (!candidate.IsValid()) return false;
        out = candidate;
        return true;
    }
};

struct DailyStats {
    Date date{};
    int64_t keyboardPress = 0;
    int64_t mouseLeftClick = 0;
    int64_t mouseRightClick = 0;

    int64_t Total() const noexcept {
        return keyboardPress + mouseLeftClick + mouseRightClick;
    }

    bool operator==(const DailyStats&) const = default;
};

struct TotalsSnapshot {
    Date currentDate{};
    int64_t todayKeyboard = 0;
    int64_t todayLeft = 0;
    int64_t todayRight = 0;
    int64_t totalKeyboard = 0;
    int64_t totalLeft = 0;
    int64_t totalRight = 0;
    int activeDays = 0;
    bool hasLastSaved = false;
    int64_t lastSavedUnixSeconds = 0;

    int64_t TodayTotal() const noexcept {
        return todayKeyboard + todayLeft + todayRight;
    }

    int64_t AllTimeTotal() const noexcept {
        return totalKeyboard + totalLeft + totalRight;
    }

    bool operator==(const TotalsSnapshot&) const = default;
};

struct KeyStat {
    int keyCode = 0;
    std::string keyName;
    int64_t pressCount = 0;
    double sharePercent = 0.0;
};

struct ChartPoint {
    std::string label;
    std::string tooltipTitle;
    int64_t keyboard = 0;
    int64_t leftClick = 0;
    int64_t rightClick = 0;
};

enum class ChartRange {
    Days7 = 0,
    Days30 = 1,
    Year1 = 2,
    AllTime = 3
};

enum class ChartGranularity {
    Daily = 0,
    Weekly = 1
};

struct KeyDelta {
    int keyCode = 0;
    int64_t delta = 0;
};

struct FlushBatch {
    std::vector<DailyStats> dailySnapshots;
    std::vector<KeyDelta> keyDeltas;
};

struct ImportResult {
    bool success = false;
    int importedCount = 0;
    int skippedCount = 0;
    int64_t homeKeyPresses = 0;
    int64_t importedKeyboard = 0;
    int64_t importedLeft = 0;
    int64_t importedRight = 0;
    int importedActiveDays = 0;
    std::string errorMessage;
};

inline bool EqualsIgnoreCaseAscii(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

inline std::string ChartRangeToString(ChartRange range) {
    switch (range) {
        case ChartRange::Days7: return "Days7";
        case ChartRange::Days30: return "Days30";
        case ChartRange::Year1: return "Year1";
        case ChartRange::AllTime: return "AllTime";
    }
    return "Days30";
}

inline bool TryParseChartRange(std::string_view sv, ChartRange& out) noexcept {
    if (EqualsIgnoreCaseAscii(sv, "Days7")) { out = ChartRange::Days7; return true; }
    if (EqualsIgnoreCaseAscii(sv, "Days30")) { out = ChartRange::Days30; return true; }
    if (EqualsIgnoreCaseAscii(sv, "Year1")) { out = ChartRange::Year1; return true; }
    if (EqualsIgnoreCaseAscii(sv, "AllTime")) { out = ChartRange::AllTime; return true; }
    return false;
}

inline std::string ChartGranularityToString(ChartGranularity g) {
    return g == ChartGranularity::Weekly ? "Weekly" : "Daily";
}

inline bool TryParseChartGranularity(std::string_view sv, ChartGranularity& out) noexcept {
    if (EqualsIgnoreCaseAscii(sv, "Daily")) { out = ChartGranularity::Daily; return true; }
    if (EqualsIgnoreCaseAscii(sv, "Weekly")) { out = ChartGranularity::Weekly; return true; }
    return false;
}

struct AppSettings {
    int syncInterval = 10000;
    int syncEventThreshold = 50;
    int maxDaysToShow = 365;
    std::string theme = "System";
    std::string language = "en";
    bool startMinimized = true;
    std::string chartRange = "Days30";
    std::string chartGranularity = "Daily";
    int windowWidth = 980;
    int windowHeight = 700;

    void Normalize() {
        syncInterval = std::clamp(syncInterval, 1000, 300000);
        syncEventThreshold = std::clamp(syncEventThreshold, 1, 10000);
        maxDaysToShow = std::clamp(maxDaysToShow, 7, 3650);
        windowWidth = std::clamp(windowWidth, 720, 4096);
        windowHeight = std::clamp(windowHeight, 520, 2160);

        if (EqualsIgnoreCaseAscii(theme, "Dark")) theme = "Dark";
        else if (EqualsIgnoreCaseAscii(theme, "Light")) theme = "Light";
        else theme = "System";

        if (EqualsIgnoreCaseAscii(language, "zh")) language = "zh";
        else language = "en";

        ChartRange r = ChartRange::Days30;
        if (TryParseChartRange(chartRange, r)) chartRange = ChartRangeToString(r);
        else chartRange = "Days30";

        ChartGranularity g = ChartGranularity::Daily;
        if (TryParseChartGranularity(chartGranularity, g)) chartGranularity = ChartGranularityToString(g);
        else chartGranularity = "Daily";
    }
};

} // namespace mcr::core
