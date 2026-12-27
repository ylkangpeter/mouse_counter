#include "test_harness.h"

#include "core/chart_aggregator.h"
#include "core/counter_engine.h"
#include "core/csv_history_service.h"
#include "core/json_settings.h"
#include "core/key_name_resolver.h"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

using namespace mcr::core;

TEST_CASE("KeyNameResolver_GetKeyName_And_KeycapLabel") {
    CHECK_EQ(KeyNameResolver::GetKeyName(0x41), std::string("A"));
    CHECK_EQ(KeyNameResolver::GetKeyName(0x5A), std::string("Z"));
    CHECK_EQ(KeyNameResolver::GetKeyName(0x30), std::string("0"));
    CHECK_EQ(KeyNameResolver::GetKeyName(0x39), std::string("9"));
    CHECK_EQ(KeyNameResolver::GetKeyName(0x70), std::string("F1"));
    CHECK_EQ(KeyNameResolver::GetKeyName(0x7B), std::string("F12"));
    CHECK_EQ(KeyNameResolver::GetKeyName(0x20), std::string("Space"));
    CHECK_EQ(KeyNameResolver::GetKeyName(0x0D), std::string("Enter"));
    CHECK_EQ(KeyNameResolver::GetKeyName(0x08), std::string("Backspace"));
    CHECK_EQ(KeyNameResolver::GetKeyName(0x24), std::string("Home"));
    CHECK_EQ(KeyNameResolver::GetKeyName(0xA0), std::string("Left Shift"));
    CHECK_EQ(KeyNameResolver::GetKeyName(0xA2), std::string("Left Ctrl"));
    CHECK_EQ(KeyNameResolver::GetKeyName(0xFE), std::string("Key 0xFE"));

    CHECK_EQ(KeyNameResolver::GetKeycapLabel("Backspace"), std::string("\xE2\x8C\xAB"));
    CHECK_EQ(KeyNameResolver::GetKeycapLabel("Enter"), std::string("\xE2\x86\xB5"));
    CHECK_EQ(KeyNameResolver::GetKeycapLabel("Space"), std::string("\xE2\x90\xA3"));
    CHECK_EQ(KeyNameResolver::GetKeycapLabel("Home"), std::string("HM"));
    CHECK_EQ(KeyNameResolver::GetKeycapLabel("A"), std::string("A"));
    CHECK_EQ(KeyNameResolver::GetKeycapLabel("Key 0xFE"), std::string("FE"));
}

TEST_CASE("CounterEngine_SuppressesAutoRepeatUntilKeyUp") {
    int64_t ticks = 0;
    CounterEngine engine(
        [] { return Date{2026, 4, 1}; },
        [&] { return ticks; },
        1000,
        1.5,
        50);

    for (int i = 0; i < 10; ++i) {
        ticks += 50;
        engine.RecordKeyDown(0x41);
    }
    CHECK_EQ(engine.GetSnapshot().todayKeyboard, 1LL);

    engine.RecordKeyUp(0x41);
    ticks += 50;
    engine.RecordKeyDown(0x41);
    CHECK_EQ(engine.GetSnapshot().todayKeyboard, 2LL);
}

TEST_CASE("CounterEngine_RecoversFromLostKeyUpAfterTimeout") {
    int64_t ticks = 0;
    CounterEngine engine(
        [] { return Date{2026, 4, 1}; },
        [&] { return ticks; },
        1000,
        1.5,
        50);

    engine.RecordKeyDown(0x42);
    ticks += 2000;
    engine.RecordKeyDown(0x42);
    CHECK_EQ(engine.GetSnapshot().todayKeyboard, 2LL);
}

TEST_CASE("CounterEngine_ResetPressedKeys_AllowsImmediateRecount") {
    int64_t ticks = 0;
    CounterEngine engine(
        [] { return Date{2026, 4, 1}; },
        [&] { return ticks; },
        1000,
        1.5,
        50);

    engine.RecordKeyDown(0x43);
    engine.ResetPressedKeys();
    ticks += 10;
    engine.RecordKeyDown(0x43);
    CHECK_EQ(engine.GetSnapshot().todayKeyboard, 2LL);
}

TEST_CASE("CounterEngine_MouseClicks_And_Threshold") {
    CounterEngine engine(
        [] { return Date{2026, 4, 1}; },
        nullptr,
        0,
        1.5,
        3);

    CHECK(!engine.RecordMouseLeftClick());
    CHECK(!engine.RecordMouseRightClick());
    CHECK(engine.RecordMouseLeftClick());

    TotalsSnapshot snap = engine.GetSnapshot();
    CHECK_EQ(snap.todayLeft, 2LL);
    CHECK_EQ(snap.todayRight, 1LL);
    CHECK_EQ(snap.TodayTotal(), 3LL);
}

TEST_CASE("CounterEngine_64Bit_Totals_And_MidnightRollover") {
    Date currentDate{2026, 4, 1};
    CounterEngine engine([&] { return currentDate; }, nullptr, 0, 1.5, 100);

    const int64_t bigHistKb = 5000000000LL;
    const int64_t bigHistLeft = 2500000000LL;
    engine.Initialize(
        Date{2026, 4, 1},
        DailyStats{Date{2026, 4, 1}, 10, 5, 2},
        bigHistKb,
        bigHistLeft,
        20,
        4);

    engine.RecordKeyDown(0x41);
    engine.RecordMouseLeftClick();

    // Cross midnight
    currentDate = Date{2026, 4, 2};
    engine.RecordMouseRightClick();

    TotalsSnapshot snap = engine.GetSnapshot();
    CHECK_EQ(snap.currentDate, (Date{2026, 4, 2}));
    CHECK_EQ(snap.todayKeyboard, 0LL);
    CHECK_EQ(snap.todayLeft, 0LL);
    CHECK_EQ(snap.todayRight, 1LL);
    CHECK_EQ(snap.totalKeyboard, bigHistKb + 11LL);
    CHECK_EQ(snap.totalLeft, bigHistLeft + 6LL);
    CHECK_EQ(snap.totalRight, 23LL);
    CHECK_EQ(snap.activeDays, 6);

    auto batch = engine.TakeFlushBatch();
    CHECK(batch.has_value());
    bool foundPrev = false;
    bool foundToday = false;
    for (const auto& d : batch->dailySnapshots) {
        if (d.date == (Date{2026, 4, 1})) {
            foundPrev = (d.keyboardPress == 11 && d.mouseLeftClick == 6 && d.mouseRightClick == 2);
        } else if (d.date == (Date{2026, 4, 2})) {
            foundToday = (d.mouseRightClick == 1);
        }
    }
    CHECK(foundPrev);
    CHECK(foundToday);
    CHECK_EQ(batch->keyDeltas.size(), size_t{1});
    CHECK_EQ(batch->keyDeltas[0].keyCode, 0x41);
    CHECK_EQ(batch->keyDeltas[0].delta, 1LL);
}

TEST_CASE("CounterEngine_RestoreFailedBatch_PreservesCountsAndRolloverMax") {
    Date currentDate{2026, 4, 1};
    CounterEngine engine([&] { return currentDate; });
    engine.RecordKeyDown(0x20);
    engine.RecordKeyUp(0x20);
    engine.RecordMouseLeftClick();

    auto batch = engine.TakeFlushBatch();
    CHECK(batch.has_value());
    CHECK(!engine.TakeFlushBatch().has_value());

    // Simulate midnight before failed batch is restored.
    currentDate = Date{2026, 4, 2};
    engine.RecordKeyDown(0x20);
    engine.RestoreFailedBatch(*batch);

    auto restored = engine.TakeFlushBatch();
    CHECK(restored.has_value());
    bool foundSpace2 = false;
    for (const auto& kd : restored->keyDeltas) {
        if (kd.keyCode == 0x20 && kd.delta == 2) foundSpace2 = true;
    }
    CHECK(foundSpace2);

    bool foundApr1 = false;
    for (const auto& d : restored->dailySnapshots) {
        if (d.date == (Date{2026, 4, 1}) && d.keyboardPress == 1 && d.mouseLeftClick == 1) {
            foundApr1 = true;
        }
    }
    CHECK(foundApr1);
}

TEST_CASE("CounterEngine_MultiThreadedStress_ConservesExactCounts") {
    CounterEngine engine([] { return Date{2026, 4, 1}; }, nullptr, 0, 1.5, 10);

    constexpr int kWorkers = 4;
    constexpr int kPerWorker = 500;
    std::mutex mergeMutex;
    std::unordered_map<int, int64_t> flushedKeys;

    auto merge = [&](const std::optional<FlushBatch>& b) {
        if (!b.has_value()) return;
        std::lock_guard<std::mutex> lock(mergeMutex);
        for (const auto& kd : b->keyDeltas) {
            flushedKeys[kd.keyCode] += kd.delta;
        }
    };

    std::vector<std::thread> threads;
    for (int w = 0; w < kWorkers; ++w) {
        threads.emplace_back([&, w] {
            const int vk = 0x41 + w;
            for (int i = 0; i < kPerWorker; ++i) {
                engine.RecordKeyDown(vk);
                engine.RecordKeyUp(vk);
                engine.RecordMouseLeftClick();
                engine.RecordMouseRightClick();
                if ((i % 50) == 0) merge(engine.TakeFlushBatch());
                if ((i % 25) == 0) (void)engine.GetSnapshot();
            }
        });
    }
    for (auto& t : threads) t.join();
    merge(engine.TakeFlushBatch(true));

    TotalsSnapshot snap = engine.GetSnapshot();
    CHECK_EQ(snap.todayKeyboard, static_cast<int64_t>(kWorkers * kPerWorker));
    CHECK_EQ(snap.todayLeft, static_cast<int64_t>(kWorkers * kPerWorker));
    CHECK_EQ(snap.todayRight, static_cast<int64_t>(kWorkers * kPerWorker));

    int64_t totalKeys = 0;
    for (const auto& kv : flushedKeys) totalKeys += kv.second;
    CHECK_EQ(totalKeys, static_cast<int64_t>(kWorkers * kPerWorker));
}

TEST_CASE("ChartAggregator_DailyGapFill_And_IsoWeekly") {
    const Date today{2026, 4, 7};
    const std::vector<DailyStats> rows = {
        {Date{2026, 4, 1}, 100, 20, 5},
        {Date{2026, 4, 7}, 200, 40, 10}
    };

    auto daily = ChartAggregator::BuildSeries(rows, today, ChartRange::Days7, ChartGranularity::Daily);
    CHECK_EQ(daily.size(), size_t{7});
    CHECK_EQ(daily[0].keyboard, 100LL);
    CHECK_EQ(daily[3].keyboard, 0LL);
    CHECK_EQ(daily[6].keyboard, 200LL);

    // ISO week boundary check: 2025-12-29 (Mon) is ISO week 2026-W01
    const std::vector<DailyStats> weekRows = {
        {Date{2025, 12, 29}, 50, 5, 1},
        {Date{2026, 1, 2}, 150, 15, 3},
        {Date{2026, 1, 5}, 300, 30, 6}
    };
    auto weekly = ChartAggregator::BuildSeries(weekRows, Date{2026, 1, 11}, ChartRange::AllTime, ChartGranularity::Weekly);
    CHECK_EQ(weekly.size(), size_t{2});
    CHECK_EQ(weekly[0].label, std::string("2026-W01"));
    CHECK_EQ(weekly[0].keyboard, 200LL);
    CHECK_EQ(weekly[0].leftClick, 20LL);
    CHECK_EQ(weekly[0].rightClick, 4LL);
    CHECK_EQ(weekly[1].label, std::string("2026-W02"));
    CHECK_EQ(weekly[1].keyboard, 300LL);

    auto empty = ChartAggregator::BuildSeries({}, today, ChartRange::Days30, ChartGranularity::Daily);
    CHECK(empty.empty());
}

TEST_CASE("CsvHistoryService_ParseAndRoundTrip") {
    const std::string sample =
        "\xEF\xBB\xBF"
        "date,keyboard_press,mouse_left_click,mouse_right_click\r\n"
        "2026-02-01,100,50,10\r\n"
        "2026-02-01,200,60,20\r\n"
        "2026/2/2,5000000000,70,15\r\n"
        "invalid,row,here\r\n"
        "2026-02-03,-5,10,1\r\n"
        "2026-02-04,99999999999999999999999,1,1\r\n";

    auto parsed = CsvHistoryService::ParseLegacyCsv(sample);
    CHECK_EQ(parsed.rows.size(), size_t{2});
    CHECK_EQ(parsed.skippedInvalidLines, 4);
    CHECK_EQ(parsed.rows[0].date, (Date{2026, 2, 1}));
    CHECK_EQ(parsed.rows[0].keyboardPress, 100LL);
    CHECK_EQ(parsed.rows[1].date, (Date{2026, 2, 2}));
    CHECK_EQ(parsed.rows[1].keyboardPress, 5000000000LL);

    const std::string exported = CsvHistoryService::FormatDailyCsv(parsed.rows);
    auto roundTrip = CsvHistoryService::ParseLegacyCsv(exported);
    CHECK_EQ(roundTrip.skippedInvalidLines, 1); // header
    CHECK_EQ(roundTrip.rows.size(), size_t{2});
    CHECK(roundTrip.rows[0] == parsed.rows[0]);
    CHECK(roundTrip.rows[1] == parsed.rows[1]);
}

TEST_CASE("JsonSettings_ParseNormalizeAndRoundTrip") {
    const std::string legacyJson = R"({
        "syncinterval": 500,
        "SyncEventThreshold": 25,
        "MaxDaysToShow": 99999,
        "Theme": "dark",
        "Language": "zh",
        "StartMinimized": false,
        "ChartRange": "Year1",
        "ChartGranularity": "Weekly",
        "WindowWidth": 1100,
        "WindowHeight": 760,
        "UnknownLegacyField": { "nested": [1, 2, true, null] }
    })";

    AppSettings s;
    std::string err;
    CHECK(JsonSettings::Parse(legacyJson, s, &err));
    CHECK_EQ(s.syncInterval, 1000);         // clamped min
    CHECK_EQ(s.syncEventThreshold, 25);
    CHECK_EQ(s.maxDaysToShow, 3650);        // clamped max
    CHECK_EQ(s.theme, std::string("Dark"));
    CHECK_EQ(s.language, std::string("zh"));
    CHECK(!s.startMinimized);
    CHECK_EQ(s.chartRange, std::string("Year1"));
    CHECK_EQ(s.chartGranularity, std::string("Weekly"));
    CHECK_EQ(s.windowWidth, 1100);
    CHECK_EQ(s.windowHeight, 760);

    const std::string serialized = JsonSettings::Serialize(s);
    AppSettings s2;
    CHECK(JsonSettings::Parse(serialized, s2, &err));
    CHECK_EQ(s2.theme, s.theme);
    CHECK_EQ(s2.language, s.language);
    CHECK_EQ(s2.startMinimized, s.startMinimized);
    CHECK_EQ(s2.chartRange, s.chartRange);
    CHECK_EQ(s2.chartGranularity, s.chartGranularity);

    AppSettings bad;
    CHECK(!JsonSettings::Parse("{ invalid json", bad, &err));
}
