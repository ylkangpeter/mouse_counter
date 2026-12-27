#include "infra/sqlite_stats_repository.h"

#include "core/csv_history_service.h"
#include "core/key_name_resolver.h"
#include "core/utf8.h"

#include <sqlite3.h>
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <stdexcept>
#include <thread>
#include <unordered_set>

namespace mcr::infra {

namespace {

constexpr int kHomeVirtualKey = 0x24;
constexpr int kMaxTxRetries = 5;

struct StmtGuard {
    sqlite3_stmt* stmt = nullptr;
    ~StmtGuard() {
        if (stmt) sqlite3_finalize(stmt);
    }
    sqlite3_stmt** operator&() noexcept { return &stmt; }
    operator sqlite3_stmt*() const noexcept { return stmt; }
};

struct ConnGuard {
    sqlite3* conn = nullptr;
    ~ConnGuard() {
        if (conn) sqlite3_close_v2(conn);
    }
};

std::string SafeColumnText(sqlite3_stmt* stmt, int col) {
    const unsigned char* txt = sqlite3_column_text(stmt, col);
    const int bytes = sqlite3_column_bytes(stmt, col);
    if (!txt || bytes <= 0) return {};
    return std::string(reinterpret_cast<const char*>(txt), static_cast<size_t>(bytes));
}

int64_t SafeColumnInt64(sqlite3_stmt* stmt, int col) {
    if (sqlite3_column_type(stmt, col) == SQLITE_NULL) return 0;
    return sqlite3_column_int64(stmt, col);
}

bool ReadWholeFileUtf8(const std::wstring& path, std::string& out, std::string& errorOut) {
    HANDLE h = CreateFileW(
        path.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        errorOut = "Historical data file not found or cannot be opened.";
        return false;
    }

    LARGE_INTEGER size{};
    if (!GetFileSizeEx(h, &size) || size.QuadPart < 0 || size.QuadPart > 128LL * 1024LL * 1024LL) {
        CloseHandle(h);
        errorOut = "Historical data file size is invalid.";
        return false;
    }

    out.resize(static_cast<size_t>(size.QuadPart));
    size_t offset = 0;
    while (offset < out.size()) {
        const DWORD chunk = static_cast<DWORD>(std::min<size_t>(out.size() - offset, 16u * 1024u * 1024u));
        DWORD readBytes = 0;
        if (!ReadFile(h, out.data() + offset, chunk, &readBytes, nullptr)) {
            CloseHandle(h);
            errorOut = "Failed reading historical data file.";
            return false;
        }
        if (readBytes == 0) break;
        offset += readBytes;
    }
    out.resize(offset);
    CloseHandle(h);
    return true;
}

bool PathsEqualCaseInsensitive(const std::wstring& a, const std::wstring& b) {
    try {
        std::error_code ec1, ec2;
        const auto pa = std::filesystem::weakly_canonical(a, ec1);
        const auto pb = std::filesystem::weakly_canonical(b, ec2);
        const std::wstring sa = ec1 ? a : pa.wstring();
        const std::wstring sb = ec2 ? b : pb.wstring();
        return CompareStringOrdinal(sa.c_str(), -1, sb.c_str(), -1, TRUE) == CSTR_EQUAL;
    } catch (...) {
        return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
    }
}

} // namespace

bool SqliteStatsRepository::IsBusyRc(int rc) noexcept {
    const int primary = rc & 0xFF;
    return primary == SQLITE_BUSY || primary == SQLITE_LOCKED;
}

SqliteStatsRepository::SqliteStatsRepository(std::wstring dbPath, AppLogger* logger, int busyTimeoutMs)
    : dbPath_(std::move(dbPath)), logger_(logger), busyTimeoutMs_(std::max(0, busyTimeoutMs)) {
    if (dbPath_.empty()) {
        throw std::invalid_argument("Database path cannot be empty.");
    }

    std::filesystem::path p(dbPath_);
    if (p.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(p.parent_path(), ec);
    }

    const std::string utf8Path = core::WideToUtf8(dbPath_);
    const int rc = sqlite3_open_v2(
        utf8Path.c_str(),
        &db_,
        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE,
        nullptr);
    if (rc != SQLITE_OK) {
        std::string err = db_ ? sqlite3_errmsg(db_) : "Failed to open SQLite database.";
        if (db_) {
            sqlite3_close_v2(db_);
            db_ = nullptr;
        }
        throw std::runtime_error(err);
    }

    sqlite3_extended_result_codes(db_, 1);
    sqlite3_busy_timeout(db_, busyTimeoutMs_);
    InitializeSchema();
}

SqliteStatsRepository::~SqliteStatsRepository() {
    Close();
}

void SqliteStatsRepository::Close() {
    std::lock_guard<std::mutex> lock(dbMutex_);
    if (closed_) return;
    closed_ = true;

    if (!db_) return;

    char* errMsg = nullptr;
    const int cpRc = sqlite3_exec(db_, "PRAGMA wal_checkpoint(TRUNCATE);", nullptr, nullptr, &errMsg);
    if (cpRc != SQLITE_OK && logger_) {
        logger_->Warn(std::string("WAL checkpoint skipped on close: ") + (errMsg ? errMsg : sqlite3_errmsg(db_)));
    }
    if (errMsg) sqlite3_free(errMsg);

    sqlite3_close_v2(db_);
    db_ = nullptr;
}

int SqliteStatsRepository::ExecuteWithRetry(const char* sql, std::string* errorOut) {
    int rc = SQLITE_OK;
    for (int attempt = 0; attempt < kMaxTxRetries; ++attempt) {
        char* errMsg = nullptr;
        rc = sqlite3_exec(db_, sql, nullptr, nullptr, &errMsg);
        if (errMsg) {
            if (errorOut && rc != SQLITE_OK) *errorOut = errMsg;
            sqlite3_free(errMsg);
        } else if (errorOut && rc != SQLITE_OK) {
            *errorOut = sqlite3_errmsg(db_);
        }

        if (!IsBusyRc(rc)) return rc;
        std::this_thread::sleep_for(std::chrono::milliseconds(15 * (attempt + 1)));
    }
    return rc;
}

int SqliteStatsRepository::BeginImmediateWithRetry(std::string* errorOut) {
    return ExecuteWithRetry("BEGIN IMMEDIATE;", errorOut);
}

void SqliteStatsRepository::RollbackQuietly() {
    if (!db_) return;
    if (sqlite3_get_autocommit(db_) == 0) {
        sqlite3_exec(db_, "ROLLBACK;", nullptr, nullptr, nullptr);
    }
}

void SqliteStatsRepository::InitializeSchema() {
    std::lock_guard<std::mutex> lock(dbMutex_);
    const char* sql =
        "PRAGMA journal_mode = WAL;"
        "PRAGMA synchronous = NORMAL;"
        "CREATE TABLE IF NOT EXISTS click_data ("
        "    date TEXT PRIMARY KEY,"
        "    keyboard_press INTEGER,"
        "    mouse_left_click INTEGER,"
        "    mouse_right_click INTEGER"
        ");"
        "CREATE TABLE IF NOT EXISTS key_distribution ("
        "    key_code INTEGER,"
        "    key_name TEXT,"
        "    press_count INTEGER DEFAULT 0,"
        "    PRIMARY KEY (key_code)"
        ");";

    std::string err;
    const int rc = ExecuteWithRetry(sql, &err);
    if (rc != SQLITE_OK) {
        throw std::runtime_error("Failed to initialize SQLite schema: " + err);
    }
}

std::string SqliteStatsRepository::GetJournalMode() {
    std::lock_guard<std::mutex> lock(dbMutex_);
    if (!db_) return {};
    StmtGuard stmt;
    if (sqlite3_prepare_v2(db_, "PRAGMA journal_mode;", -1, &stmt, nullptr) != SQLITE_OK) {
        return {};
    }
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        return SafeColumnText(stmt, 0);
    }
    return {};
}

bool SqliteStatsRepository::TryGetDailyStats(
    core::Date date,
    std::optional<core::DailyStats>& out,
    std::string* errorOut) {
    out.reset();
    std::lock_guard<std::mutex> lock(dbMutex_);
    if (!db_) {
        const std::string err = "Database is closed.";
        if (errorOut) *errorOut = err;
        if (logger_) logger_->Error("Failed to read daily stats", err);
        return false;
    }

    StmtGuard stmt;
    const char* sql =
        "SELECT keyboard_press, mouse_left_click, mouse_right_click "
        "FROM click_data WHERE date = ?1;";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        const std::string err = sqlite3_errmsg(db_);
        if (errorOut) *errorOut = err;
        if (logger_) logger_->Error("Failed to prepare daily stats query", err);
        return false;
    }

    const std::string dateStr = date.ToIsoString();
    sqlite3_bind_text(stmt, 1, dateStr.c_str(), static_cast<int>(dateStr.size()), SQLITE_TRANSIENT);
    const int rc = sqlite3_step(stmt);
    if (rc == SQLITE_DONE) {
        return true;
    }
    if (rc != SQLITE_ROW) {
        const std::string err = sqlite3_errmsg(db_);
        if (errorOut) *errorOut = err;
        if (logger_) logger_->Error("Failed to step daily stats query", err);
        return false;
    }

    out = core::DailyStats{
        date,
        SafeColumnInt64(stmt, 0),
        SafeColumnInt64(stmt, 1),
        SafeColumnInt64(stmt, 2)
    };
    return true;
}

std::optional<core::DailyStats> SqliteStatsRepository::GetDailyStats(core::Date date) {
    std::optional<core::DailyStats> out;
    std::string err;
    if (!TryGetDailyStats(date, out, &err)) {
        throw std::runtime_error("Failed to read daily stats: " + err);
    }
    return out;
}

bool SqliteStatsRepository::TryGetAllDailyStats(std::vector<core::DailyStats>& out, std::string* errorOut) {
    out.clear();
    std::lock_guard<std::mutex> lock(dbMutex_);
    if (!db_) {
        const std::string err = "Database is closed.";
        if (errorOut) *errorOut = err;
        if (logger_) logger_->Error("Failed to read all daily stats", err);
        return false;
    }

    StmtGuard stmt;
    const char* sql =
        "SELECT date, keyboard_press, mouse_left_click, mouse_right_click "
        "FROM click_data ORDER BY date DESC;";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        const std::string err = sqlite3_errmsg(db_);
        if (errorOut) *errorOut = err;
        if (logger_) logger_->Error("Failed to prepare all daily stats query", err);
        return false;
    }

    std::vector<core::DailyStats> rows;
    int rc = SQLITE_OK;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        if (sqlite3_column_type(stmt, 0) == SQLITE_NULL) continue;
        core::Date date{};
        if (!core::Date::TryParse(SafeColumnText(stmt, 0), date)) continue;
        rows.push_back(core::DailyStats{
            date,
            SafeColumnInt64(stmt, 1),
            SafeColumnInt64(stmt, 2),
            SafeColumnInt64(stmt, 3)
        });
    }
    if (rc != SQLITE_DONE) {
        const std::string err = sqlite3_errmsg(db_);
        if (errorOut) *errorOut = err;
        if (logger_) logger_->Error("Failed to step all daily stats query", err);
        return false;
    }

    out = std::move(rows);
    return true;
}

std::vector<core::DailyStats> SqliteStatsRepository::GetAllDailyStats() {
    std::vector<core::DailyStats> rows;
    std::string err;
    if (!TryGetAllDailyStats(rows, &err)) {
        throw std::runtime_error("Failed to read all daily stats: " + err);
    }
    return rows;
}

bool SqliteStatsRepository::TryGetHistoricalTotalsExcluding(
    core::Date excludeDate,
    HistoricalTotals& out,
    std::string* errorOut) {
    out = HistoricalTotals{};
    std::lock_guard<std::mutex> lock(dbMutex_);
    if (!db_) {
        const std::string err = "Database is closed.";
        if (errorOut) *errorOut = err;
        if (logger_) logger_->Error("Failed to read historical totals", err);
        return false;
    }

    StmtGuard stmt;
    const char* sql =
        "SELECT "
        "  COALESCE(SUM(COALESCE(keyboard_press, 0)), 0),"
        "  COALESCE(SUM(COALESCE(mouse_left_click, 0)), 0),"
        "  COALESCE(SUM(COALESCE(mouse_right_click, 0)), 0),"
        "  COALESCE(SUM(CASE WHEN (COALESCE(keyboard_press, 0) + COALESCE(mouse_left_click, 0) + COALESCE(mouse_right_click, 0)) > 0 THEN 1 ELSE 0 END), 0) "
        "FROM click_data WHERE date <> ?1;";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        const std::string err = sqlite3_errmsg(db_);
        if (errorOut) *errorOut = err;
        if (logger_) logger_->Error("Failed to prepare historical totals query", err);
        return false;
    }

    const std::string dateStr = excludeDate.ToIsoString();
    sqlite3_bind_text(stmt, 1, dateStr.c_str(), static_cast<int>(dateStr.size()), SQLITE_TRANSIENT);
    const int rc = sqlite3_step(stmt);
    if (rc != SQLITE_ROW) {
        const std::string err = (rc == SQLITE_DONE)
            ? std::string("Historical totals query returned no rows.")
            : std::string(sqlite3_errmsg(db_));
        if (errorOut) *errorOut = err;
        if (logger_) logger_->Error("Failed to step historical totals query", err);
        return false;
    }

    out.keyboard = SafeColumnInt64(stmt, 0);
    out.left = SafeColumnInt64(stmt, 1);
    out.right = SafeColumnInt64(stmt, 2);
    out.activeDays = static_cast<int>(SafeColumnInt64(stmt, 3));
    return true;
}

HistoricalTotals SqliteStatsRepository::GetHistoricalTotalsExcluding(core::Date excludeDate) {
    HistoricalTotals totals{};
    std::string err;
    if (!TryGetHistoricalTotalsExcluding(excludeDate, totals, &err)) {
        throw std::runtime_error("Failed to read historical totals: " + err);
    }
    return totals;
}

bool SqliteStatsRepository::FlushBatch(const core::FlushBatch& batch, std::string* errorOut) {
    if (batch.dailySnapshots.empty() && batch.keyDeltas.empty()) {
        return true;
    }

    std::lock_guard<std::mutex> lock(dbMutex_);
    if (!db_) {
        if (errorOut) *errorOut = "Database is closed.";
        return false;
    }

    for (int attempt = 0; attempt < kMaxTxRetries; ++attempt) {
        std::string txErr;
        int rc = BeginImmediateWithRetry(&txErr);
        if (rc != SQLITE_OK) {
            if (errorOut) *errorOut = txErr;
            return false;
        }

        bool ok = true;
        bool busy = false;

        if (!batch.dailySnapshots.empty()) {
            StmtGuard dailyStmt;
            const char* dailySql =
                "INSERT INTO click_data (date, keyboard_press, mouse_left_click, mouse_right_click) "
                "VALUES (?1, ?2, ?3, ?4) "
                "ON CONFLICT(date) DO UPDATE SET "
                "  keyboard_press = excluded.keyboard_press, "
                "  mouse_left_click = excluded.mouse_left_click, "
                "  mouse_right_click = excluded.mouse_right_click;";
            rc = sqlite3_prepare_v2(db_, dailySql, -1, &dailyStmt, nullptr);
            if (rc != SQLITE_OK) {
                ok = false;
                busy = IsBusyRc(rc);
                if (errorOut) *errorOut = sqlite3_errmsg(db_);
            } else {
                for (const core::DailyStats& stats : batch.dailySnapshots) {
                    sqlite3_reset(dailyStmt);
                    sqlite3_clear_bindings(dailyStmt);
                    const std::string dateStr = stats.date.ToIsoString();
                    sqlite3_bind_text(dailyStmt, 1, dateStr.c_str(), static_cast<int>(dateStr.size()), SQLITE_TRANSIENT);
                    sqlite3_bind_int64(dailyStmt, 2, stats.keyboardPress);
                    sqlite3_bind_int64(dailyStmt, 3, stats.mouseLeftClick);
                    sqlite3_bind_int64(dailyStmt, 4, stats.mouseRightClick);
                    rc = sqlite3_step(dailyStmt);
                    if (rc != SQLITE_DONE) {
                        ok = false;
                        busy = IsBusyRc(rc);
                        if (errorOut) *errorOut = sqlite3_errmsg(db_);
                        break;
                    }
                }
            }
        }

        if (ok && !batch.keyDeltas.empty()) {
            StmtGuard keyStmt;
            const char* keySql =
                "INSERT INTO key_distribution (key_code, key_name, press_count) "
                "VALUES (?1, ?2, ?3) "
                "ON CONFLICT(key_code) DO UPDATE SET "
                "  key_name = excluded.key_name, "
                "  press_count = COALESCE(key_distribution.press_count, 0) + excluded.press_count;";
            rc = sqlite3_prepare_v2(db_, keySql, -1, &keyStmt, nullptr);
            if (rc != SQLITE_OK) {
                ok = false;
                busy = IsBusyRc(rc);
                if (errorOut) *errorOut = sqlite3_errmsg(db_);
            } else {
                for (const core::KeyDelta& kd : batch.keyDeltas) {
                    if (kd.delta <= 0) continue;
                    sqlite3_reset(keyStmt);
                    sqlite3_clear_bindings(keyStmt);
                    const std::string keyName = core::KeyNameResolver::GetKeyName(kd.keyCode);
                    sqlite3_bind_int64(keyStmt, 1, kd.keyCode);
                    sqlite3_bind_text(keyStmt, 2, keyName.c_str(), static_cast<int>(keyName.size()), SQLITE_TRANSIENT);
                    sqlite3_bind_int64(keyStmt, 3, kd.delta);
                    rc = sqlite3_step(keyStmt);
                    if (rc != SQLITE_DONE) {
                        ok = false;
                        busy = IsBusyRc(rc);
                        if (errorOut) *errorOut = sqlite3_errmsg(db_);
                        break;
                    }
                }
            }
        }

        if (ok) {
            rc = sqlite3_exec(db_, "COMMIT;", nullptr, nullptr, nullptr);
            if (rc == SQLITE_OK) {
                return true;
            }
            busy = IsBusyRc(rc);
            if (errorOut) *errorOut = sqlite3_errmsg(db_);
        }

        RollbackQuietly();
        if (!busy) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(15 * (attempt + 1)));
    }

    return false;
}

std::vector<core::KeyStat> SqliteStatsRepository::GetKeyDistribution() {
    std::lock_guard<std::mutex> lock(dbMutex_);
    std::vector<core::KeyStat> raw;
    if (!db_) return raw;

    StmtGuard stmt;
    const char* sql =
        "SELECT key_code, key_name, COALESCE(press_count, 0) "
        "FROM key_distribution "
        "ORDER BY COALESCE(press_count, 0) DESC, key_name ASC;";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        if (logger_) logger_->Error("Failed to prepare key distribution query", sqlite3_errmsg(db_));
        return raw;
    }

    int64_t totalPresses = 0;
    int rc = SQLITE_OK;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        const int keyCode = static_cast<int>(SafeColumnInt64(stmt, 0));
        std::string keyName;
        if (keyCode >= 1 && keyCode <= 254) {
            keyName = core::KeyNameResolver::GetKeyName(keyCode);
        } else {
            keyName = SafeColumnText(stmt, 1);
            if (keyName.empty()) {
                keyName = core::KeyNameResolver::GetKeyName(keyCode);
            }
        }
        const int64_t count = std::max<int64_t>(0, SafeColumnInt64(stmt, 2));
        totalPresses += count;
        raw.push_back(core::KeyStat{keyCode, std::move(keyName), count, 0.0});
    }
    if (rc != SQLITE_DONE) {
        if (logger_) logger_->Error("Failed to step key distribution query", sqlite3_errmsg(db_));
        return {};
    }

    if (totalPresses > 0) {
        for (core::KeyStat& item : raw) {
            item.sharePercent = static_cast<double>(item.pressCount) * 100.0 / static_cast<double>(totalPresses);
        }
    }
    return raw;
}

bool SqliteStatsRepository::CheckTableExists(sqlite3* conn, const char* tableName) {
    StmtGuard stmt;
    const char* sql = "SELECT 1 FROM sqlite_master WHERE type='table' AND name=?1 LIMIT 1;";
    if (sqlite3_prepare_v2(conn, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        throw std::runtime_error(std::string("Failed checking table '") + tableName + "': " + sqlite3_errmsg(conn));
    }
    sqlite3_bind_text(stmt, 1, tableName, -1, SQLITE_STATIC);
    const int rc = sqlite3_step(stmt);
    if (rc == SQLITE_ROW) return true;
    if (rc == SQLITE_DONE) return false;
    throw std::runtime_error(std::string("Failed checking table '") + tableName + "': " + sqlite3_errmsg(conn));
}

core::ImportResult SqliteStatsRepository::ImportLegacyCsv(
    const std::wstring& filePath,
    std::optional<core::Date> excludeActiveDate) {
    if (filePath.empty()) {
        return core::ImportResult{false, 0, 0, 0, 0, 0, 0, 0, "Historical data file not found."};
    }

    std::string content;
    std::string readErr;
    if (!ReadWholeFileUtf8(filePath, content, readErr)) {
        return core::ImportResult{false, 0, 0, 0, 0, 0, 0, 0, readErr};
    }

    const core::CsvParseResult parsed = core::CsvHistoryService::ParseLegacyCsv(content);
    int imported = 0;
    int skipped = 0;
    int64_t homeKeyPresses = 0;
    int64_t importedKeyboard = 0;
    int64_t importedLeft = 0;
    int64_t importedRight = 0;
    int importedActiveDays = 0;

    std::lock_guard<std::mutex> lock(dbMutex_);
    if (!db_) {
        return core::ImportResult{false, 0, 0, 0, 0, 0, 0, 0, "Database is closed."};
    }

    std::string txErr;
    if (BeginImmediateWithRetry(&txErr) != SQLITE_OK) {
        return core::ImportResult{false, 0, 0, 0, 0, 0, 0, 0, txErr};
    }

    try {
        std::unordered_set<std::string> existingDates;
        {
            StmtGuard existingStmt;
            if (sqlite3_prepare_v2(db_, "SELECT date FROM click_data;", -1, &existingStmt, nullptr) != SQLITE_OK) {
                throw std::runtime_error(sqlite3_errmsg(db_));
            }
            int stepRc = SQLITE_OK;
            while ((stepRc = sqlite3_step(existingStmt)) == SQLITE_ROW) {
                if (sqlite3_column_type(existingStmt, 0) != SQLITE_NULL) {
                    existingDates.insert(SafeColumnText(existingStmt, 0));
                }
            }
            if (stepRc != SQLITE_DONE) {
                throw std::runtime_error(sqlite3_errmsg(db_));
            }
        }

        {
            StmtGuard insertStmt;
            const char* insertSql =
                "INSERT INTO click_data (date, keyboard_press, mouse_left_click, mouse_right_click) "
                "VALUES (?1, ?2, ?3, ?4);";
            if (sqlite3_prepare_v2(db_, insertSql, -1, &insertStmt, nullptr) != SQLITE_OK) {
                throw std::runtime_error(sqlite3_errmsg(db_));
            }

            for (const core::DailyStats& row : parsed.rows) {
                if (excludeActiveDate.has_value() && row.date >= *excludeActiveDate) {
                    skipped++;
                    continue;
                }
                const std::string dateKey = row.date.ToIsoString();
                if (existingDates.count(dateKey) > 0) {
                    skipped++;
                    continue;
                }
                sqlite3_reset(insertStmt);
                sqlite3_clear_bindings(insertStmt);
                sqlite3_bind_text(insertStmt, 1, dateKey.c_str(), static_cast<int>(dateKey.size()), SQLITE_TRANSIENT);
                sqlite3_bind_int64(insertStmt, 2, row.keyboardPress);
                sqlite3_bind_int64(insertStmt, 3, row.mouseLeftClick);
                sqlite3_bind_int64(insertStmt, 4, row.mouseRightClick);
                if (sqlite3_step(insertStmt) != SQLITE_DONE) {
                    throw std::runtime_error(sqlite3_errmsg(db_));
                }
                existingDates.insert(dateKey);
                imported++;
                homeKeyPresses += row.keyboardPress;
                importedKeyboard += row.keyboardPress;
                importedLeft += row.mouseLeftClick;
                importedRight += row.mouseRightClick;
                if (row.Total() > 0) {
                    importedActiveDays++;
                }
            }
        }

        if (homeKeyPresses > 0) {
            StmtGuard homeStmt;
            const char* homeSql =
                "INSERT INTO key_distribution (key_code, key_name, press_count) "
                "VALUES (?1, ?2, ?3) "
                "ON CONFLICT(key_code) DO UPDATE SET "
                "  key_name = excluded.key_name, "
                "  press_count = COALESCE(key_distribution.press_count, 0) + excluded.press_count;";
            if (sqlite3_prepare_v2(db_, homeSql, -1, &homeStmt, nullptr) != SQLITE_OK) {
                throw std::runtime_error(sqlite3_errmsg(db_));
            }
            const std::string homeName = core::KeyNameResolver::GetKeyName(kHomeVirtualKey);
            sqlite3_bind_int64(homeStmt, 1, kHomeVirtualKey);
            sqlite3_bind_text(homeStmt, 2, homeName.c_str(), static_cast<int>(homeName.size()), SQLITE_TRANSIENT);
            sqlite3_bind_int64(homeStmt, 3, homeKeyPresses);
            if (sqlite3_step(homeStmt) != SQLITE_DONE) {
                throw std::runtime_error(sqlite3_errmsg(db_));
            }
        }

        if (sqlite3_exec(db_, "COMMIT;", nullptr, nullptr, nullptr) != SQLITE_OK) {
            throw std::runtime_error(sqlite3_errmsg(db_));
        }

        if (logger_) {
            logger_->Info(
                "Imported CSV: " + std::to_string(imported) + " added, " +
                std::to_string(skipped) + " skipped, " +
                std::to_string(homeKeyPresses) + " mapped to Home.");
        }
        return core::ImportResult{
            true,
            imported,
            skipped,
            homeKeyPresses,
            importedKeyboard,
            importedLeft,
            importedRight,
            importedActiveDays,
            {}
        };
    } catch (const std::exception& ex) {
        RollbackQuietly();
        if (logger_) logger_->Error("Failed to import historical CSV", ex.what());
        return core::ImportResult{false, 0, 0, 0, 0, 0, 0, 0, ex.what()};
    }
}

core::ImportResult SqliteStatsRepository::ImportFromSqliteDatabase(
    const std::wstring& sourceDbPath,
    std::optional<core::Date> excludeActiveDate) {
    std::error_code ec;
    if (sourceDbPath.empty() || !std::filesystem::exists(sourceDbPath, ec)) {
        return core::ImportResult{false, 0, 0, 0, 0, 0, 0, 0, "Database file not found."};
    }

    if (PathsEqualCaseInsensitive(sourceDbPath, dbPath_)) {
        return core::ImportResult{false, 0, 0, 0, 0, 0, 0, 0, "Cannot import the currently active database into itself."};
    }

    struct SrcKey {
        int keyCode = 0;
        std::string keyName;
        int64_t count = 0;
    };

    std::vector<core::DailyStats> srcDaily;
    std::vector<SrcKey> srcKeys;

    try {
        ConnGuard srcGuard;
        const std::string srcUtf8 = core::WideToUtf8(sourceDbPath);
        if (sqlite3_open_v2(srcUtf8.c_str(), &srcGuard.conn, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK) {
            const std::string err = srcGuard.conn ? sqlite3_errmsg(srcGuard.conn) : "Failed to open source database.";
            return core::ImportResult{false, 0, 0, 0, 0, 0, 0, 0, err};
        }
        sqlite3_extended_result_codes(srcGuard.conn, 1);
        sqlite3_busy_timeout(srcGuard.conn, busyTimeoutMs_);

        {
            StmtGuard cmd;
            const char* sql =
                "SELECT date, keyboard_press, mouse_left_click, mouse_right_click "
                "FROM click_data ORDER BY date ASC;";
            if (sqlite3_prepare_v2(srcGuard.conn, sql, -1, &cmd, nullptr) != SQLITE_OK) {
                throw std::runtime_error(sqlite3_errmsg(srcGuard.conn));
            }
            int stepRc = SQLITE_OK;
            while ((stepRc = sqlite3_step(cmd)) == SQLITE_ROW) {
                if (sqlite3_column_type(cmd, 0) == SQLITE_NULL) continue;
                core::Date date{};
                if (!core::Date::TryParse(SafeColumnText(cmd, 0), date)) continue;
                srcDaily.push_back(core::DailyStats{
                    date,
                    SafeColumnInt64(cmd, 1),
                    SafeColumnInt64(cmd, 2),
                    SafeColumnInt64(cmd, 3)
                });
            }
            if (stepRc != SQLITE_DONE) {
                throw std::runtime_error(std::string("Failed reading source click_data: ") + sqlite3_errmsg(srcGuard.conn));
            }
        }

        if (CheckTableExists(srcGuard.conn, "key_distribution")) {
            StmtGuard keyCmd;
            const char* sql = "SELECT key_code, key_name, COALESCE(press_count, 0) FROM key_distribution;";
            if (sqlite3_prepare_v2(srcGuard.conn, sql, -1, &keyCmd, nullptr) != SQLITE_OK) {
                throw std::runtime_error(std::string("Failed preparing source key_distribution: ") + sqlite3_errmsg(srcGuard.conn));
            }
            int stepRc = SQLITE_OK;
            while ((stepRc = sqlite3_step(keyCmd)) == SQLITE_ROW) {
                const int keyCode = static_cast<int>(SafeColumnInt64(keyCmd, 0));
                std::string keyName = SafeColumnText(keyCmd, 1);
                if (keyName.empty()) {
                    keyName = core::KeyNameResolver::GetKeyName(keyCode);
                }
                const int64_t count = std::max<int64_t>(0, SafeColumnInt64(keyCmd, 2));
                if (count > 0) {
                    srcKeys.push_back(SrcKey{keyCode, std::move(keyName), count});
                }
            }
            if (stepRc != SQLITE_DONE) {
                throw std::runtime_error(std::string("Failed reading source key_distribution: ") + sqlite3_errmsg(srcGuard.conn));
            }
        }
    } catch (const std::exception& ex) {
        if (logger_) logger_->Error("Failed reading source SQLite database", ex.what());
        return core::ImportResult{false, 0, 0, 0, 0, 0, 0, 0, ex.what()};
    }

    int imported = 0;
    int skipped = 0;
    int64_t importedKeyboard = 0;
    int64_t importedLeft = 0;
    int64_t importedRight = 0;
    int importedActiveDays = 0;

    std::lock_guard<std::mutex> lock(dbMutex_);
    if (!db_) {
        return core::ImportResult{false, 0, 0, 0, 0, 0, 0, 0, "Database is closed."};
    }

    std::string txErr;
    if (BeginImmediateWithRetry(&txErr) != SQLITE_OK) {
        return core::ImportResult{false, 0, 0, 0, 0, 0, 0, 0, txErr};
    }

    try {
        std::unordered_set<std::string> existingDates;
        {
            StmtGuard existingStmt;
            if (sqlite3_prepare_v2(db_, "SELECT date FROM click_data;", -1, &existingStmt, nullptr) != SQLITE_OK) {
                throw std::runtime_error(sqlite3_errmsg(db_));
            }
            int stepRc = SQLITE_OK;
            while ((stepRc = sqlite3_step(existingStmt)) == SQLITE_ROW) {
                if (sqlite3_column_type(existingStmt, 0) != SQLITE_NULL) {
                    existingDates.insert(SafeColumnText(existingStmt, 0));
                }
            }
            if (stepRc != SQLITE_DONE) {
                throw std::runtime_error(sqlite3_errmsg(db_));
            }
        }

        {
            StmtGuard insertStmt;
            const char* insertSql =
                "INSERT INTO click_data (date, keyboard_press, mouse_left_click, mouse_right_click) "
                "VALUES (?1, ?2, ?3, ?4);";
            if (sqlite3_prepare_v2(db_, insertSql, -1, &insertStmt, nullptr) != SQLITE_OK) {
                throw std::runtime_error(sqlite3_errmsg(db_));
            }

            for (const core::DailyStats& row : srcDaily) {
                if (excludeActiveDate.has_value() && row.date >= *excludeActiveDate) {
                    skipped++;
                    continue;
                }
                const std::string dateKey = row.date.ToIsoString();
                if (existingDates.count(dateKey) > 0) {
                    skipped++;
                    continue;
                }
                sqlite3_reset(insertStmt);
                sqlite3_clear_bindings(insertStmt);
                sqlite3_bind_text(insertStmt, 1, dateKey.c_str(), static_cast<int>(dateKey.size()), SQLITE_TRANSIENT);
                sqlite3_bind_int64(insertStmt, 2, row.keyboardPress);
                sqlite3_bind_int64(insertStmt, 3, row.mouseLeftClick);
                sqlite3_bind_int64(insertStmt, 4, row.mouseRightClick);
                if (sqlite3_step(insertStmt) != SQLITE_DONE) {
                    throw std::runtime_error(sqlite3_errmsg(db_));
                }
                existingDates.insert(dateKey);
                imported++;
                importedKeyboard += row.keyboardPress;
                importedLeft += row.mouseLeftClick;
                importedRight += row.mouseRightClick;
                if (row.Total() > 0) {
                    importedActiveDays++;
                }
            }
        }

        int64_t existingKeyRows = 0;
        {
            StmtGuard countStmt;
            if (sqlite3_prepare_v2(db_, "SELECT COUNT(*) FROM key_distribution;", -1, &countStmt, nullptr) != SQLITE_OK) {
                throw std::runtime_error(sqlite3_errmsg(db_));
            }
            if (sqlite3_step(countStmt) != SQLITE_ROW) {
                throw std::runtime_error(sqlite3_errmsg(db_));
            }
            existingKeyRows = SafeColumnInt64(countStmt, 0);
        }

        if ((imported > 0 || existingKeyRows == 0) && !srcKeys.empty()) {
            StmtGuard keyStmt;
            const char* keySql =
                "INSERT INTO key_distribution (key_code, key_name, press_count) "
                "VALUES (?1, ?2, ?3) "
                "ON CONFLICT(key_code) DO UPDATE SET "
                "  key_name = excluded.key_name, "
                "  press_count = COALESCE(key_distribution.press_count, 0) + excluded.press_count;";
            if (sqlite3_prepare_v2(db_, keySql, -1, &keyStmt, nullptr) != SQLITE_OK) {
                throw std::runtime_error(sqlite3_errmsg(db_));
            }
            for (const SrcKey& sk : srcKeys) {
                sqlite3_reset(keyStmt);
                sqlite3_clear_bindings(keyStmt);
                sqlite3_bind_int64(keyStmt, 1, sk.keyCode);
                sqlite3_bind_text(keyStmt, 2, sk.keyName.c_str(), static_cast<int>(sk.keyName.size()), SQLITE_TRANSIENT);
                sqlite3_bind_int64(keyStmt, 3, sk.count);
                if (sqlite3_step(keyStmt) != SQLITE_DONE) {
                    throw std::runtime_error(sqlite3_errmsg(db_));
                }
            }
        }

        if (sqlite3_exec(db_, "COMMIT;", nullptr, nullptr, nullptr) != SQLITE_OK) {
            throw std::runtime_error(sqlite3_errmsg(db_));
        }

        if (logger_) {
            logger_->Info(
                "Imported SQLite DB: " + std::to_string(imported) + " added, " +
                std::to_string(skipped) + " skipped.");
        }
        return core::ImportResult{
            true,
            imported,
            skipped,
            0,
            importedKeyboard,
            importedLeft,
            importedRight,
            importedActiveDays,
            {}
        };
    } catch (const std::exception& ex) {
        RollbackQuietly();
        if (logger_) logger_->Error("Failed to import SQLite database", ex.what());
        return core::ImportResult{false, 0, 0, 0, 0, 0, 0, 0, ex.what()};
    }
}

bool SqliteStatsRepository::ExportDailyCsv(const std::wstring& filePath, std::string* errorOut) {
    if (filePath.empty()) {
        if (errorOut) *errorOut = "Export path cannot be empty.";
        return false;
    }

    std::vector<core::DailyStats> rows;
    if (!TryGetAllDailyStats(rows, errorOut)) {
        return false;
    }
    std::sort(rows.begin(), rows.end(), [](const core::DailyStats& a, const core::DailyStats& b) {
        return a.date < b.date;
    });

    const std::string csv = core::CsvHistoryService::FormatDailyCsv(rows);

    try {
        std::filesystem::path p(filePath);
        if (p.has_parent_path()) {
            std::error_code ec;
            std::filesystem::create_directories(p.parent_path(), ec);
        }

        HANDLE h = CreateFileW(
            filePath.c_str(),
            GENERIC_WRITE,
            0,
            nullptr,
            CREATE_ALWAYS,
            FILE_ATTRIBUTE_NORMAL,
            nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            if (errorOut) *errorOut = "Unable to create export file.";
            return false;
        }

        // Write UTF-8 BOM for clean Excel compatibility.
        static constexpr unsigned char kBom[3] = {0xEF, 0xBB, 0xBF};
        DWORD written = 0;
        BOOL ok = WriteFile(h, kBom, 3, &written, nullptr);
        if (ok && !csv.empty()) {
            ok = WriteFile(h, csv.data(), static_cast<DWORD>(csv.size()), &written, nullptr) &&
                 written == static_cast<DWORD>(csv.size());
        }
        CloseHandle(h);
        if (!ok && errorOut) *errorOut = "Failed writing export CSV data.";
        return ok != FALSE;
    } catch (const std::exception& ex) {
        if (errorOut) *errorOut = ex.what();
        return false;
    }
}

} // namespace mcr::infra
