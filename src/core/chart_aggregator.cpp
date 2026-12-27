#include "core/chart_aggregator.h"

#include <cstdio>
#include <unordered_map>

namespace mcr::core {

namespace {

std::vector<ChartPoint> BuildDailySeries(
    const std::unordered_map<int64_t, DailyStats>& lookup,
    Date startDate,
    Date endDate,
    ChartRange range) {
    const int64_t startNum = startDate.DayNumber();
    const int64_t endNum = endDate.DayNumber();
    if (endNum < startNum) {
        return {};
    }

    const bool useYearMonth = (range == ChartRange::Year1 || range == ChartRange::AllTime);
    std::vector<ChartPoint> points;
    points.reserve(static_cast<size_t>(endNum - startNum + 1));

    for (int64_t dn = startNum; dn <= endNum; ++dn) {
        const Date d = Date::FromDayNumber(dn);
        auto it = lookup.find(dn);
        const int64_t kb = it != lookup.end() ? it->second.keyboardPress : 0;
        const int64_t left = it != lookup.end() ? it->second.mouseLeftClick : 0;
        const int64_t right = it != lookup.end() ? it->second.mouseRightClick : 0;

        std::string label = useYearMonth ? d.ToYearMonthString() : d.ToMonthDayString();
        std::string tooltip = d.ToIsoString() + " (" + std::string(d.ShortWeekdayEn()) + ")";
        points.push_back(ChartPoint{std::move(label), std::move(tooltip), kb, left, right});
    }

    return points;
}

struct WeeklyBucket {
    IsoWeek key{};
    Date start{};
    Date end{};
    int64_t keyboard = 0;
    int64_t left = 0;
    int64_t right = 0;
};

std::vector<ChartPoint> BuildWeeklySeries(
    const std::unordered_map<int64_t, DailyStats>& lookup,
    Date startDate,
    Date endDate) {
    const int64_t startNum = startDate.DayNumber();
    const int64_t endNum = endDate.DayNumber();
    if (endNum < startNum) {
        return {};
    }

    std::vector<WeeklyBucket> buckets;
    for (int64_t dn = startNum; dn <= endNum; ++dn) {
        const Date d = Date::FromDayNumber(dn);
        const IsoWeek key = d.GetIsoWeek();
        if (buckets.empty() || buckets.back().key != key) {
            buckets.push_back(WeeklyBucket{key, d, d, 0, 0, 0});
        } else {
            buckets.back().end = d;
        }

        auto it = lookup.find(dn);
        if (it != lookup.end()) {
            buckets.back().keyboard += it->second.keyboardPress;
            buckets.back().left += it->second.mouseLeftClick;
            buckets.back().right += it->second.mouseRightClick;
        }
    }

    std::vector<ChartPoint> points;
    points.reserve(buckets.size());
    for (const WeeklyBucket& b : buckets) {
        char labelBuf[24];
        std::snprintf(labelBuf, sizeof(labelBuf), "%04d-W%02d", b.key.year, b.key.week);
        char tooltipBuf[64];
        std::snprintf(
            tooltipBuf,
            sizeof(tooltipBuf),
            "%s (%04d-%02d-%02d ~ %02d-%02d)",
            labelBuf,
            b.start.year,
            b.start.month,
            b.start.day,
            b.end.month,
            b.end.day);
        points.push_back(ChartPoint{labelBuf, tooltipBuf, b.keyboard, b.left, b.right});
    }

    return points;
}

} // namespace

std::vector<ChartPoint> ChartAggregator::BuildSeries(
    const std::vector<DailyStats>& rows,
    Date today,
    ChartRange range,
    ChartGranularity granularity) {
    if (rows.empty()) {
        return {};
    }

    std::unordered_map<int64_t, DailyStats> lookup;
    lookup.reserve(rows.size() * 2);
    Date earliest = rows.front().date;
    for (const DailyStats& row : rows) {
        lookup[row.date.DayNumber()] = row;
        if (row.date < earliest) {
            earliest = row.date;
        }
    }

    Date startDate = today.AddDays(-29);
    switch (range) {
        case ChartRange::Days7: startDate = today.AddDays(-6); break;
        case ChartRange::Days30: startDate = today.AddDays(-29); break;
        case ChartRange::Year1: startDate = today.AddDays(-364); break;
        case ChartRange::AllTime: startDate = earliest; break;
    }

    if (startDate > today) {
        startDate = today;
    }

    if (granularity == ChartGranularity::Weekly) {
        return BuildWeeklySeries(lookup, startDate, today);
    }
    return BuildDailySeries(lookup, startDate, today, range);
}

} // namespace mcr::core
