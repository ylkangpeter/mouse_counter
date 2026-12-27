#pragma once

#include "core/models.h"
#include "infra/app_logger.h"

#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

struct sqlite3;

namespace mcr::infra {

struct HistoricalTotals {
    int64_t keyboard = 0;
    int64_t left = 0;
    int64_t right = 0;
    int activeDays = 0;
};

class SqliteStatsRepository {
public:
    explicit SqliteStatsRepository(std::wstring dbPath, AppLogger* logger = nullptr, int busyTimeoutMs = 5000);
    ~SqliteStatsRepository();

    SqliteStatsRepository(const SqliteStatsRepository&) = delete;
    SqliteStatsRepository& operator=(const SqliteStatsRepository&) = delete;

    const std::wstring& DatabasePath() const noexcept { return dbPath_; }
    bool IsOpen() const noexcept { return db_ != nullptr; }

    std::string GetJournalMode();
    bool TryGetDailyStats(core::Date date, std::optional<core::DailyStats>& out, std::string* errorOut = nullptr);
    bool TryGetAllDailyStats(std::vector<core::DailyStats>& out, std::string* errorOut = nullptr);
    bool TryGetHistoricalTotalsExcluding(core::Date excludeDate, HistoricalTotals& out, std::string* errorOut = nullptr);
    std::optional<core::DailyStats> GetDailyStats(core::Date date);
    std::vector<core::DailyStats> GetAllDailyStats();
    HistoricalTotals GetHistoricalTotalsExcluding(core::Date excludeDate);
    bool FlushBatch(const core::FlushBatch& batch, std::string* errorOut = nullptr);
    std::vector<core::KeyStat> GetKeyDistribution();

    core::ImportResult ImportLegacyCsv(
        const std::wstring& filePath,
        std::optional<core::Date> excludeActiveDate = std::nullopt);
    core::ImportResult ImportFromSqliteDatabase(
        const std::wstring& sourceDbPath,
        std::optional<core::Date> excludeActiveDate = std::nullopt);
    bool ExportDailyCsv(const std::wstring& filePath, std::string* errorOut = nullptr);

    void Close();

private:
    void InitializeSchema();
    int ExecuteWithRetry(const char* sql, std::string* errorOut = nullptr);
    int BeginImmediateWithRetry(std::string* errorOut = nullptr);
    void RollbackQuietly();
    bool CheckTableExists(sqlite3* conn, const char* tableName);
    static bool IsBusyRc(int rc) noexcept;

    std::mutex dbMutex_;
    std::wstring dbPath_;
    AppLogger* logger_ = nullptr;
    int busyTimeoutMs_ = 5000;
    sqlite3* db_ = nullptr;
    bool closed_ = false;
};

} // namespace mcr::infra
