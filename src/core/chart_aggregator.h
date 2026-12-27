#pragma once

#include "core/models.h"

#include <vector>

namespace mcr::core {

class ChartAggregator {
public:
    static std::vector<ChartPoint> BuildSeries(
        const std::vector<DailyStats>& rows,
        Date today,
        ChartRange range,
        ChartGranularity granularity);
};

} // namespace mcr::core
