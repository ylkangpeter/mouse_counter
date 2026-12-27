#include "test_harness.h"

#include "core/counter_engine.h"
#include "core/utf8.h"
#include "infra/persistence_worker.h"
#include "infra/settings_store.h"
#include "infra/sqlite_stats_repository.h"
#include "infra/startup_manager.h"
#include "ui/localization.h"
#include "ui/main_window.h"
#include "ui/theme.h"

#include <objbase.h>
#include <sqlite3.h>
#include <windows.h>

#include <atomic>
#include <cmath>
#include <filesystem>
#include <random>
#include <thread>

using namespace mcr::core;
using namespace mcr::infra;
using namespace mcr::ui;

namespace {

// Isolated startup stub: guarantees tests NEVER read or modify Windows HKCU Run registry.
class NoopStartupManager final : public StartupManager {
public:
    bool IsEnabled() const override { return enabled_; }
    bool SetEnabled(bool enabled, std::string*) override {
        enabled_ = enabled;
        return true;
    }
private:
    bool enabled_ = false;
};

struct TempUiDir {
    std::filesystem::path dir;
    TempUiDir() {
        wchar_t tempBuf[MAX_PATH];
        GetTempPathW(MAX_PATH, tempBuf);
        static std::atomic<uint64_t> seq{0};
        dir = std::filesystem::path(tempBuf) /
              (L"MouseCounterUiSmoke_" + std::to_wstring(GetCurrentProcessId()) + L"_" +
               std::to_wstring(GetTickCount64()) + L"_" + std::to_wstring(seq.fetch_add(1)));
        std::filesystem::create_directories(dir);
    }
    ~TempUiDir() {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
};

Date GetToday() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    return Date{st.wYear, st.wMonth, st.wDay};
}

void SeedSyntheticData(SqliteStatsRepository& repo) {
    const Date today = GetToday();
    std::mt19937 rng(42);
    std::uniform_int_distribution<int64_t> kbDist(8000, 34000);
    std::uniform_int_distribution<int64_t> leftDist(2000, 9200);
    std::uniform_int_distribution<int64_t> rightDist(350, 2100);

    FlushBatch batch;
    for (int i = 119; i >= 0; --i) {
        // Leave a couple of zero-activity gaps so chart spline & gap filling show realistically.
        if (i == 22 || i == 23 || i == 55) continue;
        Date d = today.AddDays(-i);
        double wave = 0.72 + 0.35 * std::sin(static_cast<double>(i) * 0.28);
        int64_t kb = static_cast<int64_t>(static_cast<double>(kbDist(rng)) * wave);
        int64_t left = static_cast<int64_t>(static_cast<double>(leftDist(rng)) * wave);
        int64_t right = static_cast<int64_t>(static_cast<double>(rightDist(rng)) * wave);
        batch.dailySnapshots.push_back(DailyStats{d, kb, left, right});
    }

    const KeyDelta keys[] = {
        {0x41, 37384}, // A
        {0x20, 24236}, // Space
        {0x45, 19812}, // E
        {0x08, 15640}, // Backspace
        {0x0D, 12820}, // Enter
        {0x54, 11410}, // T
        {0x53, 9880},  // S
        {0xA0, 8420},  // Left Shift
        {0xA2, 6760},  // Left Ctrl
        {0x09, 5290},  // Tab
        {0x49, 4880},  // I
        {0x4F, 4520},  // O
        {0x4E, 4190},  // N
        {0x52, 3910},  // R
        {0x43, 3680},  // C
        {0x4C, 3120},  // L
        {0x1B, 2890},  // Esc
        {0x25, 2410},  // Left
        {0x27, 2340},  // Right
        {0x24, 1980}   // Home
    };
    for (const auto& k : keys) batch.keyDeltas.push_back(k);

    CHECK(repo.FlushBatch(batch));
}

} // namespace

TEST_CASE("UiSmoke_Direct2D_AllTabs_Themes_Languages_And_Screenshots") {
    const HRESULT comHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    CHECK(SUCCEEDED(comHr));

    TempUiDir tmp;
    const auto dbPath = tmp.dir / L"mouse_clicker.db";
    const auto cfgPath = tmp.dir / L"config.json";

    const auto& opts = mcr::test::Options();
    if (!opts.captureDb.empty() && std::filesystem::exists(opts.captureDb)) {
        std::filesystem::copy_file(opts.captureDb, dbPath, std::filesystem::copy_options::overwrite_existing);
    }

    {
        SqliteStatsRepository repo(dbPath.wstring());
        if (repo.GetAllDailyStats().empty()) {
            SeedSyntheticData(repo);
        }

        const Date today = GetToday();
        auto todayStats = repo.GetDailyStats(today);
        auto hist = repo.GetHistoricalTotalsExcluding(today);

        CounterEngine engine;
        engine.Initialize(today, todayStats, hist.keyboard, hist.left, hist.right, hist.activeDays);

        SettingsStore settings(cfgPath.wstring());
        settings.Current().windowWidth = 1040;
        settings.Current().windowHeight = 700;
        settings.Current().chartRange = "Days30";
        settings.Current().chartGranularity = "Daily";
        settings.Current().startMinimized = false;

        PersistenceWorker persistence(engine, repo, 60000);
        NoopStartupManager startup;

        ThemeManager::SetMode(ThemeMode::Dark);
        Localization::SetLanguage(AppLanguage::En);

        MainWindow win(engine, repo, persistence, settings, startup, nullptr, false, false);
        CHECK(win.Create(false, true));

        const bool capture = !opts.captureDir.empty();
        if (capture) {
            std::filesystem::create_directories(opts.captureDir);
        }
        auto shotPath = [&](const wchar_t* name) {
            return (std::filesystem::path(opts.captureDir) / name).wstring();
        };

        // Verify chart, history, and keys populated.
        CHECK(win.ChartPointCount() == 30);
        win.ShowTab(1);
        CHECK(win.FilteredHistoryCount() >= 100);
        win.SetSearchText(L"2026-");
        CHECK(win.FilteredHistoryCount() > 0);
        win.SetSearchText(L"");
        win.SortHistoryBy(HistorySortColumn::Total, false);
        CHECK(win.FilteredHistoryCount() >= 100);
        win.SortHistoryBy(HistorySortColumn::Date, false);

        win.ShowTab(2);
        CHECK(win.FilteredKeysCount() >= 15);
        win.SetSearchText(L"Space");
        CHECK_EQ(win.FilteredKeysCount(), size_t{2}); // Space + Backspace
        win.SetSearchText(L"Tab");
        CHECK_EQ(win.FilteredKeysCount(), size_t{1});
        win.SetSearchText(L"");

        // 1. Overview - Dark - EN (30D Daily)
        win.ShowTab(0);
        win.SetChartView(ChartRange::Days30, ChartGranularity::Daily);
        win.SetThemeMode(ThemeMode::Dark, false);
        win.SetLanguage(AppLanguage::En, false);
        if (capture) CHECK(win.RenderToPng(shotPath(L"overview-dark.png"), 1040, 700, 96.0f));

        // 2. Overview - Light - EN (All Weekly)
        win.SetChartView(ChartRange::AllTime, ChartGranularity::Weekly);
        win.SetThemeMode(ThemeMode::Light, false);
        if (capture) CHECK(win.RenderToPng(shotPath(L"overview-light.png"), 1040, 700, 96.0f));

        // 3. Overview - Tooltip Hover - Dark - EN
        win.SetThemeMode(ThemeMode::Dark, false);
        win.SetChartView(ChartRange::Days30, ChartGranularity::Daily);
        win.SimulateChartHover(18);
        if (capture) CHECK(win.RenderToPng(shotPath(L"overview-tooltip-dark.png"), 1040, 700, 96.0f));
        win.SimulateChartHover(-1);

        // 4. Overview - Dark - ZH (30D Daily)
        win.SetLanguage(AppLanguage::Zh, false);
        if (capture) CHECK(win.RenderToPng(shotPath(L"overview-zh-dark.png"), 1040, 700, 96.0f));

        // 5. History - Dark - EN
        win.SetLanguage(AppLanguage::En, false);
        win.ShowTab(1);
        if (capture) CHECK(win.RenderToPng(shotPath(L"history-dark.png"), 1040, 700, 96.0f));

        // 6. History - Light - EN
        win.SetThemeMode(ThemeMode::Light, false);
        if (capture) CHECK(win.RenderToPng(shotPath(L"history-light.png"), 1040, 700, 96.0f));

        // 7. Keys - Dark - EN
        win.SetThemeMode(ThemeMode::Dark, false);
        win.ShowTab(2);
        if (capture) CHECK(win.RenderToPng(shotPath(L"keys-dark.png"), 1040, 700, 96.0f));

        // 8. Keys - Dark - ZH (scrolled down slightly to verify custom scrollbar)
        win.SetLanguage(AppLanguage::Zh, false);
        win.SetKeysScroll(120.0f);
        if (capture) CHECK(win.RenderToPng(shotPath(L"keys-zh-dark.png"), 1040, 700, 96.0f));

        // Verify series toggles & 7D/1Y ranges render cleanly.
        win.ShowTab(0);
        win.SetChartView(ChartRange::Days7, ChartGranularity::Daily);
        CHECK_EQ(win.ChartPointCount(), size_t{7});
        win.SetSeriesVisibility(true, false, false);
        win.SetSeriesVisibility(true, true, true);

        // Verify no registry mutations happened.
        CHECK(!startup.IsEnabled());

        win.Close();
    }

    CoUninitialize();
}

TEST_CASE("ImportFile_PreservesConcurrentClicks_ExcludesActiveDay_And_AppliesOnlyCommittedDeltas") {
    TempUiDir tmp;
    const auto dbPath = tmp.dir / L"mouse_clicker.db";
    const auto cfgPath = tmp.dir / L"config.json";
    const auto csvPath = tmp.dir / L"history.csv";
    const auto srcDbPath = tmp.dir / L"source.db";

    const Date activeDate{2026, 4, 15};

    // Build a large CSV including active day, a future date, and an existing historical day.
    {
        std::string csv = "date,keyboard_press,mouse_left_click,mouse_right_click\n";
        int64_t expectedCsvKb = 0;
        int64_t expectedCsvLeft = 0;
        int64_t expectedCsvRight = 0;
        for (int i = 1; i <= 600; ++i) {
            const Date d = activeDate.AddDays(-i);
            if (d == (Date{2026, 4, 14})) continue; // seeded below as existing day
            const int64_t kb = 100 + i;
            const int64_t left = 20 + (i % 10);
            const int64_t right = 5 + (i % 4);
            csv += d.ToIsoString() + "," + std::to_string(kb) + "," +
                   std::to_string(left) + "," + std::to_string(right) + "\n";
            expectedCsvKb += kb;
            expectedCsvLeft += left;
            expectedCsvRight += right;
        }
        // Existing historical day (should be skipped)
        csv += "2026-04-14,99999,99999,99999\n";
        // Active day and future day (MUST be skipped, never overwrite live data)
        csv += "2026-04-15,99999,99999,99999\n";
        csv += "2026-04-16,77777,77777,77777\n";
        // Zero-activity historical day (imported, should NOT increment activeDays)
        csv += "2020-01-01,0,0,0\n";

        (void)expectedCsvKb;
        (void)expectedCsvLeft;
        (void)expectedCsvRight;

        HANDLE h = CreateFileW(csvPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        CHECK(h != INVALID_HANDLE_VALUE);
        DWORD written = 0;
        CHECK(WriteFile(h, csv.data(), static_cast<DWORD>(csv.size()), &written, nullptr));
        CloseHandle(h);
    }

    // Build a SQLite source DB with older dates + active day row + key distribution.
    {
        sqlite3* conn = nullptr;
        CHECK_EQ(sqlite3_open(WideToUtf8(srcDbPath.wstring()).c_str(), &conn), SQLITE_OK);
        CHECK_EQ(sqlite3_exec(conn,
            "CREATE TABLE click_data (date TEXT PRIMARY KEY, keyboard_press INTEGER, mouse_left_click INTEGER, mouse_right_click INTEGER);"
            "CREATE TABLE key_distribution (key_code INTEGER, key_name TEXT, press_count INTEGER DEFAULT 0, PRIMARY KEY (key_code));"
            "INSERT INTO click_data VALUES ('2019-06-01', 1500, 300, 50);"
            "INSERT INTO click_data VALUES ('2019-06-02', 2500, 500, 80);"
            "INSERT INTO click_data VALUES ('2026-04-15', 88888, 88888, 88888);"
            "INSERT INTO key_distribution VALUES (0x20, 'Space', 400);",
            nullptr, nullptr, nullptr), SQLITE_OK);
        sqlite3_close(conn);
    }

    SqliteStatsRepository repo(dbPath.wstring());
    FlushBatch seed;
    seed.dailySnapshots.push_back(DailyStats{Date{2026, 4, 14}, 100, 40, 10});
    seed.dailySnapshots.push_back(DailyStats{activeDate, 10, 5, 2});
    CHECK(repo.FlushBatch(seed));

    CounterEngine engine([&] { return activeDate; });
    engine.Initialize(activeDate, DailyStats{activeDate, 10, 5, 2}, 100, 40, 10, 1);

    // Add unsaved pre-import clicks that must be preserved & flushed before import.
    engine.RecordKeyDown(0x41);
    engine.RecordKeyUp(0x41);
    engine.RecordMouseLeftClick();

    SettingsStore settings(cfgPath.wstring());
    PersistenceWorker persistence(engine, repo, 60000);
    NoopStartupManager startup;
    MainWindow win(engine, repo, persistence, settings, startup, nullptr, false, false);

    // Hammer the engine from a background thread during CSV and SQLite imports.
    std::atomic<bool> stopClicking{false};
    std::atomic<int64_t> concurrentKb{0};
    std::atomic<int64_t> concurrentLeft{0};
    std::atomic<int64_t> concurrentRight{0};
    std::thread clicker([&] {
        while (!stopClicking.load(std::memory_order_relaxed)) {
            engine.RecordKeyDown(0x41);
            engine.RecordKeyUp(0x41);
            concurrentKb.fetch_add(1, std::memory_order_relaxed);
            engine.RecordMouseLeftClick();
            concurrentLeft.fetch_add(1, std::memory_order_relaxed);
            engine.RecordMouseRightClick();
            concurrentRight.fetch_add(1, std::memory_order_relaxed);
        }
    });

    // Ensure clicker is actively running before import starts.
    while (concurrentKb.load(std::memory_order_relaxed) < 10) {
        std::this_thread::yield();
    }

    bool isSqlite = true;
    ImportResult csvRes = win.ImportFile(csvPath.wstring(), &isSqlite);
    CHECK(csvRes.success);
    CHECK(!isSqlite);
    CHECK_EQ(csvRes.importedCount, 600); // 599 past days + 2020-01-01 zero day
    CHECK_EQ(csvRes.skippedCount, 3);    // 2026-04-14 + 2026-04-15 + 2026-04-16
    CHECK_EQ(csvRes.importedActiveDays, 599);

    ImportResult dbRes = win.ImportFile(srcDbPath.wstring(), &isSqlite);
    CHECK(dbRes.success);
    CHECK(isSqlite);
    CHECK_EQ(dbRes.importedCount, 2);    // 2019-06-01, 2019-06-02
    CHECK_EQ(dbRes.skippedCount, 1);     // 2026-04-15 excluded
    CHECK_EQ(dbRes.importedKeyboard, 4000LL);
    CHECK_EQ(dbRes.importedLeft, 800LL);
    CHECK_EQ(dbRes.importedRight, 130LL);
    CHECK_EQ(dbRes.importedActiveDays, 2);

    stopClicking.store(true, std::memory_order_relaxed);
    clicker.join();

    const int64_t expectedTodayKb = 10 + 1 + concurrentKb.load();
    const int64_t expectedTodayLeft = 5 + 1 + concurrentLeft.load();
    const int64_t expectedTodayRight = 2 + concurrentRight.load();

    const TotalsSnapshot snap = engine.GetSnapshot();
    CHECK_EQ(snap.todayKeyboard, expectedTodayKb);
    CHECK_EQ(snap.todayLeft, expectedTodayLeft);
    CHECK_EQ(snap.todayRight, expectedTodayRight);
    CHECK_EQ(snap.totalKeyboard, 100 + csvRes.importedKeyboard + dbRes.importedKeyboard + expectedTodayKb);
    CHECK_EQ(snap.totalLeft, 40 + csvRes.importedLeft + dbRes.importedLeft + expectedTodayLeft);
    CHECK_EQ(snap.totalRight, 10 + csvRes.importedRight + dbRes.importedRight + expectedTodayRight);
    CHECK_EQ(snap.activeDays, 1 + csvRes.importedActiveDays + dbRes.importedActiveDays + 1);

    CHECK(persistence.FlushNow(true));
    const auto savedToday = repo.GetDailyStats(activeDate);
    CHECK(savedToday.has_value());
    CHECK_EQ(savedToday->keyboardPress, expectedTodayKb);
    CHECK_EQ(savedToday->mouseLeftClick, expectedTodayLeft);
    CHECK_EQ(savedToday->mouseRightClick, expectedTodayRight);

    int64_t keyACount = 0;
    for (const auto& k : repo.GetKeyDistribution()) {
        if (k.keyCode == 0x41) keyACount = k.pressCount;
    }
    CHECK_EQ(keyACount, 1 + concurrentKb.load());
}

TEST_CASE("ImportFile_AbortsOnFailedPreFlush_LeavesDbAndEngineIntact") {
    TempUiDir tmp;
    const auto dbPath = tmp.dir / L"locked_import.db";
    const auto cfgPath = tmp.dir / L"config.json";
    const auto csvPath = tmp.dir / L"history.csv";

    {
        const std::string csv =
            "date,keyboard_press,mouse_left_click,mouse_right_click\n"
            "2025-01-01,500,100,20\n";
        HANDLE h = CreateFileW(csvPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        CHECK(h != INVALID_HANDLE_VALUE);
        DWORD written = 0;
        CHECK(WriteFile(h, csv.data(), static_cast<DWORD>(csv.size()), &written, nullptr));
        CloseHandle(h);
    }

    const Date activeDate{2026, 4, 15};
    SqliteStatsRepository repo(dbPath.wstring(), nullptr, 50);
    FlushBatch seed;
    seed.dailySnapshots.push_back(DailyStats{activeDate, 10, 5, 2});
    CHECK(repo.FlushBatch(seed));

    CounterEngine engine([&] { return activeDate; });
    engine.Initialize(activeDate, DailyStats{activeDate, 10, 5, 2}, 0, 0, 0, 0);
    engine.RecordKeyDown(0x42);
    engine.RecordMouseLeftClick();
    engine.RecordMouseRightClick();

    SettingsStore settings(cfgPath.wstring());
    PersistenceWorker persistence(engine, repo, 60000);
    NoopStartupManager startup;
    MainWindow win(engine, repo, persistence, settings, startup, nullptr, false, false);

    // Hold exclusive write lock so pre-flush fails.
    sqlite3* locker = nullptr;
    CHECK_EQ(sqlite3_open(WideToUtf8(dbPath.wstring()).c_str(), &locker), SQLITE_OK);
    CHECK_EQ(sqlite3_exec(locker, "BEGIN EXCLUSIVE;", nullptr, nullptr, nullptr), SQLITE_OK);

    ImportResult res = win.ImportFile(csvPath.wstring());
    CHECK(!res.success);
    CHECK(!res.errorMessage.empty());

    CHECK_EQ(sqlite3_exec(locker, "ROLLBACK;", nullptr, nullptr, nullptr), SQLITE_OK);
    sqlite3_close(locker);

    // Import must have aborted before touching DB or engine historical totals.
    CHECK(!repo.GetDailyStats(Date{2025, 1, 1}).has_value());
    const TotalsSnapshot snap = engine.GetSnapshot();
    CHECK_EQ(snap.todayKeyboard, 11LL);
    CHECK_EQ(snap.todayLeft, 6LL);
    CHECK_EQ(snap.todayRight, 3LL);
    CHECK_EQ(snap.totalKeyboard, 11LL);

    // Failed pre-flush batch was restored, so next flush persists all live counts.
    CHECK(persistence.FlushNow(true));
    const auto savedToday = repo.GetDailyStats(activeDate);
    CHECK(savedToday.has_value());
    CHECK_EQ(savedToday->keyboardPress, 11LL);
    CHECK_EQ(savedToday->mouseLeftClick, 6LL);
    CHECK_EQ(savedToday->mouseRightClick, 3LL);

    int64_t keyBCount = 0;
    for (const auto& k : repo.GetKeyDistribution()) {
        if (k.keyCode == 0x42) keyBCount = k.pressCount;
    }
    CHECK_EQ(keyBCount, 1LL);
}
