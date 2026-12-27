#pragma once

#include "core/models.h"

#include <array>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <vector>

namespace mcr::core {

class CounterEngine {
public:
    using DateClock = std::function<Date()>;
    using TickProvider = std::function<int64_t()>;

    explicit CounterEngine(
        DateClock dateClock = nullptr,
        TickProvider tickProvider = nullptr,
        int64_t tickFrequency = 0,
        double stuckKeyTimeoutSeconds = 1.5,
        int syncEventThreshold = 50);

    int GetSyncEventThreshold() const;
    void SetSyncEventThreshold(int threshold);

    void Initialize(
        Date currentDate,
        const std::optional<DailyStats>& todayStats,
        int64_t historicalKeyboard,
        int64_t historicalLeft,
        int64_t historicalRight,
        int historicalActiveDays);

    void ApplyHistoricalDeltas(
        int64_t keyboardDelta,
        int64_t leftDelta,
        int64_t rightDelta,
        int activeDaysDelta);

    // Hot-path methods: zero heap allocation during normal recording.
    bool RecordKeyDown(int vkCode);
    void RecordKeyUp(int vkCode);
    void ResetPressedKeys();
    bool RecordMouseLeftClick();
    bool RecordMouseRightClick();

    bool CheckDateRollover();
    std::optional<FlushBatch> TakeFlushBatch(bool forceTodaySnapshot = false);
    void RestoreFailedBatch(const FlushBatch& batch);
    void MarkSaved(int64_t unixSecondsUtc);
    TotalsSnapshot GetSnapshot();

private:
    bool CheckDateRolloverUnlocked();
    static Date DefaultLocalDate() noexcept;
    static int64_t DefaultTicks() noexcept;
    static int64_t DefaultTickFrequency() noexcept;

    mutable std::mutex gate_;
    DateClock dateClock_;
    TickProvider tickProvider_;
    int64_t stuckKeyThresholdTicks_ = 1;
    int syncEventThreshold_ = 50;

    Date currentDate_{};
    int64_t todayKeyboard_ = 0;
    int64_t todayLeft_ = 0;
    int64_t todayRight_ = 0;

    int64_t historicalKeyboard_ = 0;
    int64_t historicalLeft_ = 0;
    int64_t historicalRight_ = 0;
    int historicalActiveDays_ = 0;

    std::array<bool, 256> keyPressed_{};
    std::array<int64_t, 256> lastKeyDownTicks_{};
    std::array<int64_t, 256> dirtyKeyDeltas_{};
    bool hasDirtyKeyDeltas_ = false;

    std::vector<DailyStats> pendingRolloverDays_;

    bool todayDirty_ = false;
    int pendingEvents_ = 0;
    bool hasLastSaved_ = false;
    int64_t lastSavedUnixSeconds_ = 0;
};

} // namespace mcr::core
