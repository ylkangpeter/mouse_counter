#include "core/csv_history_service.h"

#include <cctype>
#include <cerrno>
#include <climits>
#include <cstdio>
#include <limits>
#include <unordered_set>

namespace mcr::core {

namespace {

std::string_view TrimAscii(std::string_view sv) noexcept {
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front()))) sv.remove_prefix(1);
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back()))) sv.remove_suffix(1);
    return sv;
}

bool TryParseNonNegativeInt64(std::string_view sv, int64_t& out) noexcept {
    sv = TrimAscii(sv);
    if (sv.empty()) return false;
    if (sv.front() == '+') {
        sv.remove_prefix(1);
        if (sv.empty()) return false;
    }
    if (sv.front() == '-') return false;

    uint64_t acc = 0;
    constexpr uint64_t kMax = static_cast<uint64_t>(std::numeric_limits<int64_t>::max());
    for (char ch : sv) {
        if (!std::isdigit(static_cast<unsigned char>(ch))) return false;
        const uint64_t digit = static_cast<uint64_t>(ch - '0');
        if (acc > (kMax - digit) / 10u) return false;
        acc = acc * 10u + digit;
    }
    out = static_cast<int64_t>(acc);
    return true;
}

} // namespace

CsvParseResult CsvHistoryService::ParseLegacyCsv(std::string_view content) {
    // Strip UTF-8 BOM if present.
    if (content.size() >= 3 &&
        static_cast<unsigned char>(content[0]) == 0xEF &&
        static_cast<unsigned char>(content[1]) == 0xBB &&
        static_cast<unsigned char>(content[2]) == 0xBF) {
        content.remove_prefix(3);
    }

    CsvParseResult result;
    std::unordered_set<int64_t> seenDates;

    size_t pos = 0;
    while (pos <= content.size()) {
        const size_t nl = content.find('\n', pos);
        std::string_view line = (nl == std::string_view::npos)
            ? content.substr(pos)
            : content.substr(pos, nl - pos);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }

        if (!TrimAscii(line).empty()) {
            std::string_view parts[4];
            size_t partCount = 0;
            size_t fieldStart = 0;
            bool tooMany = false;

            while (true) {
                const size_t comma = line.find(',', fieldStart);
                if (partCount >= 4) {
                    tooMany = true;
                    break;
                }
                if (comma == std::string_view::npos) {
                    parts[partCount++] = line.substr(fieldStart);
                    break;
                }
                parts[partCount++] = line.substr(fieldStart, comma - fieldStart);
                fieldStart = comma + 1;
            }

            if (tooMany || partCount != 4) {
                result.skippedInvalidLines++;
            } else {
                Date date{};
                int64_t kb = 0;
                int64_t left = 0;
                int64_t right = 0;
                if (!Date::TryParse(parts[0], date) ||
                    !TryParseNonNegativeInt64(parts[1], kb) ||
                    !TryParseNonNegativeInt64(parts[2], left) ||
                    !TryParseNonNegativeInt64(parts[3], right)) {
                    result.skippedInvalidLines++;
                } else {
                    const int64_t dn = date.DayNumber();
                    if (seenDates.insert(dn).second) {
                        result.rows.push_back(DailyStats{date, kb, left, right});
                    }
                }
            }
        }

        if (nl == std::string_view::npos) {
            break;
        }
        pos = nl + 1;
    }

    return result;
}

std::string CsvHistoryService::FormatDailyCsv(const std::vector<DailyStats>& rows) {
    std::string out;
    out.reserve(64 + rows.size() * 48);
    out += "date,keyboard_press,mouse_left_click,mouse_right_click\r\n";

    char line[128];
    for (const DailyStats& row : rows) {
        const int n = std::snprintf(
            line,
            sizeof(line),
            "%04d-%02d-%02d,%lld,%lld,%lld\r\n",
            row.date.year,
            row.date.month,
            row.date.day,
            static_cast<long long>(row.keyboardPress),
            static_cast<long long>(row.mouseLeftClick),
            static_cast<long long>(row.mouseRightClick));
        if (n > 0) {
            out.append(line, static_cast<size_t>(n));
        }
    }
    return out;
}

} // namespace mcr::core
