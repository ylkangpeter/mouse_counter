#include "test_harness.h"

#include "core/counter_engine.h"
#include "core/csv_history_service.h"
#include "core/utf8.h"
#include "infra/app_logger.h"
#include "infra/persistence_worker.h"
#include "infra/settings_store.h"
#include "infra/single_instance_guard.h"
#include "infra/sqlite_stats_repository.h"

#include <sqlite3.h>
#include <windows.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

using namespace mcr::core;
using namespace mcr::infra;

namespace {

struct TempDirGuard {
    std::filesystem::path dir;
    TempDirGuard() {
        wchar_t tempBuf[MAX_PATH];
        GetTempPathW(MAX_PATH, tempBuf);
        static std::atomic<uint64_t> counter{0};
        const auto id = counter.fetch_add(1);
        const auto tick = GetTickCount64();
        dir = std::filesystem::path(tempBuf) /
              (L"MouseCounterNativeTest_" + std::to_wstring(GetCurrentProcessId()) + L"_" +
               std::to_wstring(tick) + L"_" + std::to_wstring(id));
        std::filesystem::create_directories(dir);
    }
    ~TempDirGuard() {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
};

void WriteUtf8File(const std::filesystem::path& path, const std::string& content) {
    std::ofstream ofs(path, std::ios::binary);
    ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
}

std::string ReadUtf8File(const std::filesystem::path& path) {
    std::ifstream ifs(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
}

} // namespace

TEST_CASE("SqliteRepo_LegacySchema_WalMode_64Bit_And_CanonicalKeyNames") {
    TempDirGuard tmp;
    const auto dbPath = tmp.dir / L"mouse_clicker.db";

    // Seed legacy database with mixed-locale key_name and 64-bit counts.
    {
        sqlite3* conn = nullptr;
        CHECK_EQ(sqlite3_open(WideToUtf8(dbPath.wstring()).c_str(), &conn), SQLITE_OK);
        const char* sql =
            "CREATE TABLE click_data ("
            "  date TEXT PRIMARY KEY,"
            "  keyboard_press INTEGER,"
            "  mouse_left_click INTEGER,"
            "  mouse_right_click INTEGER"
            ");"
            "CREATE TABLE key_distribution ("
            "  key_code INTEGER,"
            "  key_name TEXT,"
            "  press_count INTEGER DEFAULT 0,"
            "  PRIMARY KEY (key_code)"
            ");"
            "INSERT INTO click_data VALUES ('2026-03-30', 5000000000, 400, 50);"
            "INSERT INTO click_data VALUES ('2026-03-31', 2000, 800, 100);"
            "INSERT INTO key_distribution VALUES (65, 'A', 120);"
            "INSERT INTO key_distribution VALUES (32, '空格', 300);";
        CHECK_EQ(sqlite3_exec(conn, sql, nullptr, nullptr, nullptr), SQLITE_OK);
        sqlite3_close(conn);
    }

    {
        SqliteStatsRepository repo(dbPath.wstring());
        const std::string mode = repo.GetJournalMode();
        CHECK(EqualsIgnoreCaseAscii(mode, "wal"));

        auto all = repo.GetAllDailyStats();
        CHECK_EQ(all.size(), size_t{2});
        CHECK_EQ(all[0].date, (Date{2026, 3, 31}));
        CHECK_EQ(all[1].keyboardPress, 5000000000LL);

        auto hist = repo.GetHistoricalTotalsExcluding(Date{2026, 3, 31});
        CHECK_EQ(hist.keyboard, 5000000000LL);
        CHECK_EQ(hist.left, 400LL);
        CHECK_EQ(hist.right, 50LL);
        CHECK_EQ(hist.activeDays, 1);

        FlushBatch batch;
        batch.dailySnapshots.push_back(DailyStats{Date{2026, 3, 31}, 2050, 810, 105});
        batch.dailySnapshots.push_back(DailyStats{Date{2026, 4, 1}, 15, 7, 2});
        batch.keyDeltas.push_back(KeyDelta{65, 30});
        batch.keyDeltas.push_back(KeyDelta{13, 20});
        CHECK(repo.FlushBatch(batch));

        auto updated = repo.GetDailyStats(Date{2026, 3, 31});
        CHECK(updated.has_value());
        CHECK_EQ(updated->keyboardPress, 2050LL);
        CHECK_EQ(updated->mouseLeftClick, 810LL);
        CHECK_EQ(updated->mouseRightClick, 105LL);

        auto keys = repo.GetKeyDistribution();
        CHECK_EQ(keys.size(), size_t{3});
        CHECK_EQ(keys[0].keyName, std::string("Space")); // Canonical overrides legacy locale string
        CHECK_EQ(keys[0].pressCount, 300LL);
        CHECK_EQ(keys[1].keyName, std::string("A"));
        CHECK_EQ(keys[1].pressCount, 150LL);
        CHECK_EQ(keys[2].keyName, std::string("Enter"));
        CHECK_EQ(keys[2].pressCount, 20LL);

        double shareSum = 0.0;
        for (const auto& k : keys) shareSum += k.sharePercent;
        CHECK_NEAR(shareSum, 100.0, 0.1);
    }

    // After repository close, WAL checkpoint should have truncated/removed pending WAL content cleanly.
    const auto walPath = tmp.dir / L"mouse_clicker.db-wal";
    if (std::filesystem::exists(walPath)) {
        CHECK_EQ(std::filesystem::file_size(walPath), uintmax_t{0});
    }
}

TEST_CASE("SqliteRepo_FailedFlush_RestoresBatch_And_SucceedsAfterUnlock") {
    TempDirGuard tmp;
    const auto dbPath = tmp.dir / L"locked.db";

    SqliteStatsRepository repo(dbPath.wstring(), nullptr, 50);
    CounterEngine engine([] { return Date{2026, 4, 1}; });
    engine.Initialize(Date{2026, 4, 1}, std::nullopt, 0, 0, 0, 0);
    engine.RecordKeyDown(0x41);
    engine.RecordMouseLeftClick();

    // Hold an exclusive write lock on a separate connection.
    sqlite3* locker = nullptr;
    CHECK_EQ(sqlite3_open(WideToUtf8(dbPath.wstring()).c_str(), &locker), SQLITE_OK);
    CHECK_EQ(sqlite3_exec(locker, "BEGIN EXCLUSIVE;", nullptr, nullptr, nullptr), SQLITE_OK);

    {
        PersistenceWorker worker(engine, repo, 60000);
        worker.FlushNow(true);
    }

    // Batch should have failed to write and been restored into CounterEngine!
    CHECK(!repo.GetDailyStats(Date{2026, 4, 1}).has_value());
    CHECK(!engine.GetSnapshot().hasLastSaved);

    // Release lock and flush again: zero lost counts.
    CHECK_EQ(sqlite3_exec(locker, "ROLLBACK;", nullptr, nullptr, nullptr), SQLITE_OK);
    sqlite3_close(locker);

    {
        PersistenceWorker worker(engine, repo, 60000);
        worker.FlushNow(true);
    }

    auto saved = repo.GetDailyStats(Date{2026, 4, 1});
    CHECK(saved.has_value());
    CHECK_EQ(saved->keyboardPress, 1LL);
    CHECK_EQ(saved->mouseLeftClick, 1LL);
    auto keys = repo.GetKeyDistribution();
    CHECK_EQ(keys.size(), size_t{1});
    CHECK_EQ(keys[0].keyCode, 0x41);
    CHECK_EQ(keys[0].pressCount, 1LL);
    CHECK(engine.GetSnapshot().hasLastSaved);
}

TEST_CASE("SqliteRepo_ImportLegacyCsv_And_SqliteDedup_And_Export") {
    TempDirGuard tmp;
    const auto dbPath = tmp.dir / L"mouse_clicker.db";
    const auto csvPath = tmp.dir / L"mouse_clicker.txt";
    const auto srcDbPath = tmp.dir / L"legacy_source.db";
    const auto exportPath = tmp.dir / L"export.csv";

    // Create source legacy SQLite database
    {
        sqlite3* conn = nullptr;
        CHECK_EQ(sqlite3_open(WideToUtf8(srcDbPath.wstring()).c_str(), &conn), SQLITE_OK);
        const char* sql =
            "CREATE TABLE click_data (date TEXT PRIMARY KEY, keyboard_press INTEGER, mouse_left_click INTEGER, mouse_right_click INTEGER);"
            "CREATE TABLE key_distribution (key_code INTEGER, key_name TEXT, press_count INTEGER DEFAULT 0, PRIMARY KEY (key_code));"
            "INSERT INTO click_data VALUES ('2025-12-01', 1200, 300, 40);"
            "INSERT INTO click_data VALUES ('2026-01-02', 9999, 9999, 9999);"
            "INSERT INTO key_distribution VALUES (65, 'A', 500);";
        CHECK_EQ(sqlite3_exec(conn, sql, nullptr, nullptr, nullptr), SQLITE_OK);
        sqlite3_close(conn);
    }

    WriteUtf8File(csvPath,
        "date,keyboard_press,mouse_left_click,mouse_right_click\n"
        "2026-01-01,100,20,5\n"
        "2026-01-02,888,888,888\n"
        "2026-01-03,250,40,10\n"
        "bad-line-here\n");

    SqliteStatsRepository repo(dbPath.wstring());
    FlushBatch seed;
    seed.dailySnapshots.push_back(DailyStats{Date{2026, 1, 2}, 500, 100, 20});
    seed.keyDeltas.push_back(KeyDelta{0x24, 10});
    seed.keyDeltas.push_back(KeyDelta{65, 20});
    CHECK(repo.FlushBatch(seed));

    // Self-import must be rejected.
    auto selfRes = repo.ImportFromSqliteDatabase(dbPath.wstring());
    CHECK(!selfRes.success);

    // Import legacy CSV
    auto csvRes = repo.ImportLegacyCsv(csvPath.wstring());
    CHECK(csvRes.success);
    CHECK_EQ(csvRes.importedCount, 2);
    CHECK_EQ(csvRes.skippedCount, 1);
    CHECK_EQ(csvRes.homeKeyPresses, 350LL);
    CHECK_EQ(csvRes.importedKeyboard, 350LL);
    CHECK_EQ(csvRes.importedLeft, 60LL);
    CHECK_EQ(csvRes.importedRight, 15LL);
    CHECK_EQ(csvRes.importedActiveDays, 2);
    CHECK_EQ(repo.GetDailyStats(Date{2026, 1, 2})->keyboardPress, 500LL);

    // Import SQLite DB
    auto dbRes = repo.ImportFromSqliteDatabase(srcDbPath.wstring());
    CHECK(dbRes.success);
    CHECK_EQ(dbRes.importedCount, 1);
    CHECK_EQ(dbRes.skippedCount, 1);
    CHECK_EQ(dbRes.importedKeyboard, 1200LL);
    CHECK_EQ(dbRes.importedLeft, 300LL);
    CHECK_EQ(dbRes.importedRight, 40LL);
    CHECK_EQ(dbRes.importedActiveDays, 1);
    CHECK_EQ(repo.GetDailyStats(Date{2025, 12, 1})->keyboardPress, 1200LL);
    CHECK_EQ(repo.GetDailyStats(Date{2026, 1, 2})->keyboardPress, 500LL);

    auto keys = repo.GetKeyDistribution();
    int64_t homeCount = 0;
    int64_t aCount = 0;
    for (const auto& k : keys) {
        if (k.keyCode == 0x24) homeCount = k.pressCount;
        if (k.keyCode == 65) aCount = k.pressCount;
    }
    CHECK_EQ(homeCount, 360LL);
    CHECK_EQ(aCount, 520LL);

    // Export CSV and verify BOM + ascending order
    std::string exportErr;
    CHECK(repo.ExportDailyCsv(exportPath.wstring(), &exportErr));
    const std::string exported = ReadUtf8File(exportPath);
    CHECK(exported.size() >= 3);
    CHECK_EQ(static_cast<unsigned char>(exported[0]), static_cast<unsigned char>(0xEF));
    CHECK_EQ(static_cast<unsigned char>(exported[1]), static_cast<unsigned char>(0xBB));
    CHECK_EQ(static_cast<unsigned char>(exported[2]), static_cast<unsigned char>(0xBF));
    auto reparsed = CsvHistoryService::ParseLegacyCsv(exported);
    CHECK_EQ(reparsed.rows.size(), size_t{4});
    CHECK_EQ(reparsed.rows[0].date, (Date{2025, 12, 1}));
    CHECK_EQ(reparsed.rows[3].date, (Date{2026, 1, 3}));
}

TEST_CASE("SettingsStore_And_AppLogger_RoundTrip") {
    TempDirGuard tmp;
    const auto cfgPath = tmp.dir / L"config.json";
    const auto logPath = tmp.dir / L"log.txt";

    AppLogger logger(logPath.wstring());
    logger.Info("Test info message");
    logger.Warn("Test warn message");
    logger.Error("Test error", "detail");
    logger.Close();

    const std::string logContent = ReadUtf8File(logPath);
    CHECK(logContent.find("[INFO] Test info message") != std::string::npos);
    CHECK(logContent.find("[ERROR] Test error: detail") != std::string::npos);

    {
        SettingsStore store(cfgPath.wstring());
        store.Current().theme = "Light";
        store.Current().language = "zh";
        store.Current().startMinimized = false;
        store.Current().chartRange = "AllTime";
        store.Current().chartGranularity = "Weekly";
        store.Current().windowWidth = 1080;
        store.Current().windowHeight = 720;
        CHECK(store.Save());
    }
    {
        SettingsStore reloaded(cfgPath.wstring());
        CHECK_EQ(reloaded.Current().theme, std::string("Light"));
        CHECK_EQ(reloaded.Current().language, std::string("zh"));
        CHECK(!reloaded.Current().startMinimized);
        CHECK_EQ(reloaded.Current().chartRange, std::string("AllTime"));
        CHECK_EQ(reloaded.Current().chartGranularity, std::string("Weekly"));
        CHECK_EQ(reloaded.Current().windowWidth, 1080);
        CHECK_EQ(reloaded.Current().windowHeight, 720);
    }

    // Corrupt config falls back safely to defaults.
    WriteUtf8File(cfgPath, "{corrupt");
    SettingsStore fallback(cfgPath.wstring());
    CHECK_EQ(fallback.Current().theme, std::string("System"));
    CHECK_EQ(fallback.Current().language, std::string("en"));
}

TEST_CASE("SingleInstanceGuard_IsolatedNames_SignalsPrimary") {
    const std::wstring suffix = std::to_wstring(GetCurrentProcessId()) + L"_" + std::to_wstring(GetTickCount64());
    const std::wstring mutexName = L"Local\\McrNativeTest_Mutex_" + suffix;
    const std::wstring eventName = L"Local\\McrNativeTest_Event_" + suffix;

    std::atomic<bool> activated{false};
    SingleInstanceGuard primary(mutexName, eventName);
    CHECK(primary.IsPrimaryInstance());
    primary.SetActivateCallback([&] { activated.store(true); });

    SingleInstanceGuard secondary(mutexName, eventName);
    CHECK(!secondary.IsPrimaryInstance());

    for (int i = 0; i < 40 && !activated.load(); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }
    CHECK(activated.load());
}

TEST_CASE("SqliteRepo_ReadFailure_NotTreatedAsMissingDate_And_LogsError") {
    TempDirGuard tmp;
    const auto dbPath = tmp.dir / L"broken.db";
    const auto logPath = tmp.dir / L"broken.log";
    const auto exportPath = tmp.dir / L"export.csv";

    AppLogger logger(logPath.wstring());
    {
        SqliteStatsRepository repo(dbPath.wstring(), &logger);
        FlushBatch seed;
        seed.dailySnapshots.push_back(DailyStats{Date{2026, 3, 31}, 200, 50, 10});
        seed.dailySnapshots.push_back(DailyStats{Date{2026, 4, 1}, 500, 100, 25});
        CHECK(repo.FlushBatch(seed));

        // Genuine missing date succeeds with empty optional.
        std::optional<DailyStats> missing;
        std::string err;
        CHECK(repo.TryGetDailyStats(Date{2026, 4, 2}, missing, &err));
        CHECK(!missing.has_value());

        // Existing date succeeds with exact counts.
        std::optional<DailyStats> present;
        CHECK(repo.TryGetDailyStats(Date{2026, 4, 1}, present, &err));
        CHECK(present.has_value());
        CHECK_EQ(present->keyboardPress, 500LL);

        HistoricalTotals hist{};
        CHECK(repo.TryGetHistoricalTotalsExcluding(Date{2026, 4, 1}, hist, &err));
        CHECK_EQ(hist.keyboard, 200LL);
        CHECK_EQ(hist.activeDays, 1);

        // Drop click_data via separate connection to simulate SQLite read failure.
        sqlite3* breaker = nullptr;
        CHECK_EQ(sqlite3_open(WideToUtf8(dbPath.wstring()).c_str(), &breaker), SQLITE_OK);
        CHECK_EQ(sqlite3_exec(breaker, "DROP TABLE click_data;", nullptr, nullptr, nullptr), SQLITE_OK);
        sqlite3_close(breaker);

        std::optional<DailyStats> failedToday;
        std::string todayErr;
        CHECK(!repo.TryGetDailyStats(Date{2026, 4, 1}, failedToday, &todayErr));
        CHECK(!todayErr.empty());

        HistoricalTotals failedHist{};
        std::string histErr;
        CHECK(!repo.TryGetHistoricalTotalsExcluding(Date{2026, 4, 1}, failedHist, &histErr));
        CHECK(!histErr.empty());

        std::vector<DailyStats> failedAll;
        std::string allErr;
        CHECK(!repo.TryGetAllDailyStats(failedAll, &allErr));
        CHECK(!allErr.empty());

        bool threwDaily = false;
        try {
            (void)repo.GetDailyStats(Date{2026, 4, 1});
        } catch (const std::runtime_error&) {
            threwDaily = true;
        }
        CHECK(threwDaily);

        bool threwHist = false;
        try {
            (void)repo.GetHistoricalTotalsExcluding(Date{2026, 4, 1});
        } catch (const std::runtime_error&) {
            threwHist = true;
        }
        CHECK(threwHist);

        std::string exportErr;
        CHECK(!repo.ExportDailyCsv(exportPath.wstring(), &exportErr));
        CHECK(!std::filesystem::exists(exportPath));
    }

    logger.Close();
    const std::string logText = ReadUtf8File(logPath);
    CHECK(logText.find("[ERROR]") != std::string::npos);
}

TEST_CASE("SqliteRepo_ImportCorruptSourceDb_FailsWithoutPartialImport") {
    TempDirGuard tmp;
    const auto targetDbPath = tmp.dir / L"target.db";
    const auto corruptDbPath = tmp.dir / L"corrupt_midscan.db";
    const auto badKeysDbPath = tmp.dir / L"bad_keys.db";
    const auto logPath = tmp.dir / L"import_err.log";

    // Case A: Multi-page source DB whose last leaf page is corrupted so prepare succeeds
    // and sqlite3_step fails with SQLITE_CORRUPT mid-scan.
    {
        sqlite3* conn = nullptr;
        CHECK_EQ(sqlite3_open(WideToUtf8(corruptDbPath.wstring()).c_str(), &conn), SQLITE_OK);
        CHECK_EQ(sqlite3_exec(conn,
            "PRAGMA page_size = 512;"
            "PRAGMA auto_vacuum = NONE;"
            "PRAGMA journal_mode = DELETE;"
            "CREATE TABLE click_data (date TEXT PRIMARY KEY, keyboard_press INTEGER, mouse_left_click INTEGER, mouse_right_click INTEGER);"
            "BEGIN;",
            nullptr, nullptr, nullptr), SQLITE_OK);

        sqlite3_stmt* stmt = nullptr;
        CHECK_EQ(sqlite3_prepare_v2(conn, "INSERT INTO click_data VALUES (?1, ?2, ?3, ?4);", -1, &stmt, nullptr), SQLITE_OK);
        Date d{2024, 1, 1};
        for (int i = 0; i < 250; ++i) {
            const std::string ds = d.AddDays(i).ToIsoString();
            sqlite3_reset(stmt);
            sqlite3_bind_text(stmt, 1, ds.c_str(), static_cast<int>(ds.size()), SQLITE_TRANSIENT);
            sqlite3_bind_int64(stmt, 2, 1000 + i);
            sqlite3_bind_int64(stmt, 3, 100 + i);
            sqlite3_bind_int64(stmt, 4, 10 + i);
            CHECK_EQ(sqlite3_step(stmt), SQLITE_DONE);
        }
        sqlite3_finalize(stmt);
        CHECK_EQ(sqlite3_exec(conn, "COMMIT;", nullptr, nullptr, nullptr), SQLITE_OK);
        sqlite3_close(conn);

        std::string raw = ReadUtf8File(corruptDbPath);
        CHECK(raw.size() >= 4096);
        const size_t lastPageOffset = ((raw.size() / 512) - 1) * 512;
        for (size_t i = 0; i < 512; ++i) {
            raw[lastPageOffset + i] = static_cast<char>(0xFF);
        }
        WriteUtf8File(corruptDbPath, raw);
    }

    // Case B: Valid click_data but malformed key_distribution table.
    {
        sqlite3* conn = nullptr;
        CHECK_EQ(sqlite3_open(WideToUtf8(badKeysDbPath.wstring()).c_str(), &conn), SQLITE_OK);
        CHECK_EQ(sqlite3_exec(conn,
            "CREATE TABLE click_data (date TEXT PRIMARY KEY, keyboard_press INTEGER, mouse_left_click INTEGER, mouse_right_click INTEGER);"
            "CREATE TABLE key_distribution (wrong_col INTEGER);"
            "INSERT INTO click_data VALUES ('2025-05-01', 100, 20, 5);"
            "INSERT INTO click_data VALUES ('2025-05-02', 200, 40, 10);",
            nullptr, nullptr, nullptr), SQLITE_OK);
        sqlite3_close(conn);
    }

    AppLogger logger(logPath.wstring());
    SqliteStatsRepository target(targetDbPath.wstring(), &logger);

    auto corruptRes = target.ImportFromSqliteDatabase(corruptDbPath.wstring());
    CHECK(!corruptRes.success);
    CHECK_EQ(corruptRes.importedCount, 0);
    CHECK(target.GetAllDailyStats().empty());

    auto badKeysRes = target.ImportFromSqliteDatabase(badKeysDbPath.wstring());
    CHECK(!badKeysRes.success);
    CHECK_EQ(badKeysRes.importedCount, 0);
    CHECK(target.GetAllDailyStats().empty());

    logger.Close();
    const std::string logText = ReadUtf8File(logPath);
    CHECK(logText.find("[ERROR]") != std::string::npos);
}
