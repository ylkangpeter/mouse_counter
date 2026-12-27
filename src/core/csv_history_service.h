#pragma once

#include "core/models.h"

#include <string>
#include <string_view>
#include <vector>

namespace mcr::core {

struct CsvParseResult {
    std::vector<DailyStats> rows;
    int skippedInvalidLines = 0;
};

class CsvHistoryService {
public:
    static CsvParseResult ParseLegacyCsv(std::string_view content);
    static std::string FormatDailyCsv(const std::vector<DailyStats>& rows);
};

} // namespace mcr::core
