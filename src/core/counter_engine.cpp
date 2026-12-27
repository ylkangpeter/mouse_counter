#include "core/counter_engine.h"

#include <algorithm>
#include <chrono>

#ifdef _WIN32
#include <windows.h>
#endif

namespace mcr::core {

Date CounterEngine::DefaultLocalDate() noexcept {
#ifdef _WIN32
    SYSTEMTIME st{};
    GetLocalTime(&st);
    return Date{static_cast<int>(st.wYear), static_cast<int>(st.wMonth), static_cast<int>(st.wDay)};
#else
    std::time_t now = std::time(nullptr);
    std::tm tmLocal{};
    localtime_r(&now, &tmLocal);
    return Date{tmLocal.tm_year + 1900, tmLocal.tm_mon + 1, tmLocal.tm_mday};
#endif
}

int64_t CounterEngine::DefaultTicks() noexcept {
#ifdef _WIN32
    LARGE_INTEGER li{};
    QueryPerformanceCounter(&li);
    return static_cast<int64_t>(li.QuadPart);
#else
    auto now = std::chrono::steady_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::nanoseconds>(now).count();
#endif
}

int64_t CounterEngine::DefaultTickFrequency() noexcept {
#ifdef _WIN32
    LARGE_INTEGER li{};
    QueryPerformanceFrequency(&li);
    return li.QuadPart > 0 ? static_cast<int64_t>(li.QuadPart) : 10000000LL;
#else
    return 1000000000LL;
#endif
}

CounterEngine::CounterEngine(
    DateClock dateClock,
    TickProvider tickProvider,
    int64_t tickFrequency,
    double stuckKeyTimeoutSeconds,
    int syncEventThreshold)
    : dateClock_(std::move(dateClock)),
      tickProvider_(std::move(tickProvider)),
      syncEventThreshold_(std::max(1, syncEventThreshold)) {
    const int64_t freq = tickFrequency > 0 ? tickFrequency : DefaultTickFrequency();
    const double clampedTimeout = std::max(0.1, stuckKeyTimeoutSeconds);
    stuckKeyThresholdTicks_ = std::max<int64_t>(1, static_cast<int64_t>(static_cast<double>(freq) * clampedTimeout));
    currentDate_ = dateClock_ ? dateClock_() : DefaultLocalDate();
    pendingRolloverDays_.reserve(8);
}

int CounterEngine::GetSyncEventThreshold() const {
    std::lock_guard<std::mutex> lock(gate_);
    return syncEventThreshold_;
}

void CounterEngine::SetSyncEventThreshold(int threshold) {
    std::lock_guard<std::mutex> lock(gate_);
    syncEventThreshold_ = std::max(1, threshold);
}

void CounterEngine::Initialize(
    Date currentDate,
    const std::optional<DailyStats>& todayStats,
    int64_t historicalKeyboard,
    int64_t historicalLeft,
    int64_t historicalRight,
    int historicalActiveDays) {
    std::lock_guard<std::mutex> lock(gate_);
    currentDate_ = currentDate;
    todayKeyboard_ = todayStats ? todayStats->keyboardPress : 0;
    todayLeft_ = todayStats ? todayStats->mouseLeftClick : 0;
    todayRight_ = todayStats ? todayStats->mouseRightClick : 0;
    historicalKeyboard_ = historicalKeyboard;
    historicalLeft_ = historicalLeft;
    historicalRight_ = historicalRight;
    historicalActiveDays_ = historicalActiveDays;
    todayDirty_ = false;
    pendingEvents_ = 0;
    keyPressed_.fill(false);
    lastKeyDownTicks_.fill(0);
    dirtyKeyDeltas_.fill(0);
    hasDirtyKeyDeltas_ = false;
    pendingRolloverDays_.clear();
}

void CounterEngine::ApplyHistoricalDeltas(
    int64_t keyboardDelta,
    int64_t leftDelta,
    int64_t rightDelta,
    int activeDaysDelta) {
    if (keyboardDelta == 0 && leftDelta == 0 && rightDelta == 0 && activeDaysDelta == 0) {
        return;
    }
    std::lock_guard<std::mutex> lock(gate_);
    historicalKeyboard_ += keyboardDelta;
    historicalLeft_ += leftDelta;
    historicalRight_ += rightDelta;
    historicalActiveDays_ += activeDaysDelta;
}

bool CounterEngine::RecordKeyDown(int vkCode) {
    if (static_cast<unsigned>(vkCode) >= 256u) {
        return false;
    }

    const int64_t nowTicks = tickProvider_ ? tickProvider_() : DefaultTicks();
    const size_t idx = static_cast<size_t>(vkCode);

    std::lock_guard<std::mutex> lock(gate_);
    CheckDateRolloverUnlocked();

    const uint64_t elapsed = static_cast<uint64_t>(nowTicks) - static_cast<uint64_t>(lastKeyDownTicks_[idx]);
    if (keyPressed_[idx] && elapsed < static_cast<uint64_t>(stuckKeyThresholdTicks_)) {
        // Auto-repeat while physically held down; refresh timestamp to keep suppression active.
        lastKeyDownTicks_[idx] = nowTicks;
        return false;
    }

    keyPressed_[idx] = true;
    lastKeyDownTicks_[idx] = nowTicks;
    todayKeyboard_++;
    dirtyKeyDeltas_[idx]++;
    hasDirtyKeyDeltas_ = true;
    todayDirty_ = true;
    pendingEvents_++;
    return pendingEvents_ >= syncEventThreshold_;
}

void CounterEngine::RecordKeyUp(int vkCode) {
    if (static_cast<unsigned>(vkCode) >= 256u) {
        return;
    }
    std::lock_guard<std::mutex> lock(gate_);
    keyPressed_[static_cast<size_t>(vkCode)] = false;
}

void CounterEngine::ResetPressedKeys() {
    std::lock_guard<std::mutex> lock(gate_);
    keyPressed_.fill(false);
}

bool CounterEngine::RecordMouseLeftClick() {
    std::lock_guard<std::mutex> lock(gate_);
    CheckDateRolloverUnlocked();
    todayLeft_++;
    todayDirty_ = true;
    pendingEvents_++;
    return pendingEvents_ >= syncEventThreshold_;
}

bool CounterEngine::RecordMouseRightClick() {
    std::lock_guard<std::mutex> lock(gate_);
    CheckDateRolloverUnlocked();
    todayRight_++;
    todayDirty_ = true;
    pendingEvents_++;
    return pendingEvents_ >= syncEventThreshold_;
}

bool CounterEngine::CheckDateRollover() {
    std::lock_guard<std::mutex> lock(gate_);
    return CheckDateRolloverUnlocked();
}

std::optional<FlushBatch> CounterEngine::TakeFlushBatch(bool forceTodaySnapshot) {
    std::lock_guard<std::mutex> lock(gate_);
    CheckDateRolloverUnlocked();

    const bool hasRollovers = !pendingRolloverDays_.empty();
    const bool includeToday = todayDirty_ || forceTodaySnapshot;
    const bool hasKeyDeltas = hasDirtyKeyDeltas_;

    if (!hasRollovers && !includeToday && !hasKeyDeltas) {
        return std::nullopt;
    }

    FlushBatch batch;
    batch.dailySnapshots.reserve(pendingRolloverDays_.size() + (includeToday ? 1u : 0u));
    for (const DailyStats& stats : pendingRolloverDays_) {
        batch.dailySnapshots.push_back(stats);
    }
    if (includeToday) {
        batch.dailySnapshots.push_back(DailyStats{currentDate_, todayKeyboard_, todayLeft_, todayRight_});
    }

    if (hasKeyDeltas) {
        for (size_t i = 0; i < 256; ++i) {
            if (dirtyKeyDeltas_[i] > 0) {
                batch.keyDeltas.push_back(KeyDelta{static_cast<int>(i), dirtyKeyDeltas_[i]});
                dirtyKeyDeltas_[i] = 0;
            }
        }
        hasDirtyKeyDeltas_ = false;
    }

    pendingRolloverDays_.clear();
    todayDirty_ = false;
    pendingEvents_ = 0;
    return batch;
}

void CounterEngine::RestoreFailedBatch(const FlushBatch& batch) {
    std::lock_guard<std::mutex> lock(gate_);

    for (const KeyDelta& kd : batch.keyDeltas) {
        if (kd.delta <= 0 || static_cast<unsigned>(kd.keyCode) >= 256u) {
            continue;
        }
        dirtyKeyDeltas_[static_cast<size_t>(kd.keyCode)] += kd.delta;
        hasDirtyKeyDeltas_ = true;
    }

    for (const DailyStats& snapshot : batch.dailySnapshots) {
        if (snapshot.date == currentDate_) {
            todayDirty_ = true;
            continue;
        }

        auto it = std::find_if(
            pendingRolloverDays_.begin(),
            pendingRolloverDays_.end(),
            [&](const DailyStats& existing) { return existing.date == snapshot.date; });
        if (it != pendingRolloverDays_.end()) {
            it->keyboardPress = std::max(it->keyboardPress, snapshot.keyboardPress);
            it->mouseLeftClick = std::max(it->mouseLeftClick, snapshot.mouseLeftClick);
            it->mouseRightClick = std::max(it->mouseRightClick, snapshot.mouseRightClick);
        } else {
            pendingRolloverDays_.push_back(snapshot);
        }
    }
}

void CounterEngine::MarkSaved(int64_t unixSecondsUtc) {
    std::lock_guard<std::mutex> lock(gate_);
    hasLastSaved_ = true;
    lastSavedUnixSeconds_ = unixSecondsUtc;
}

TotalsSnapshot CounterEngine::GetSnapshot() {
    std::lock_guard<std::mutex> lock(gate_);
    CheckDateRolloverUnlocked();

    const int activeDays = historicalActiveDays_ + ((todayKeyboard_ + todayLeft_ + todayRight_) > 0 ? 1 : 0);
    return TotalsSnapshot{
        currentDate_,
        todayKeyboard_,
        todayLeft_,
        todayRight_,
        historicalKeyboard_ + todayKeyboard_,
        historicalLeft_ + todayLeft_,
        historicalRight_ + todayRight_,
        activeDays,
        hasLastSaved_,
        lastSavedUnixSeconds_
    };
}

bool CounterEngine::CheckDateRolloverUnlocked() {
    const Date today = dateClock_ ? dateClock_() : DefaultLocalDate();
    if (today == currentDate_) {
        return false;
    }

    const bool hasTodayActivity = (todayKeyboard_ + todayLeft_ + todayRight_) > 0;
    if (hasTodayActivity || todayDirty_) {
        auto it = std::find_if(
            pendingRolloverDays_.begin(),
            pendingRolloverDays_.end(),
            [&](const DailyStats& existing) { return existing.date == currentDate_; });
        DailyStats prev{currentDate_, todayKeyboard_, todayLeft_, todayRight_};
        if (it != pendingRolloverDays_.end()) {
            it->keyboardPress = std::max(it->keyboardPress, prev.keyboardPress);
            it->mouseLeftClick = std::max(it->mouseLeftClick, prev.mouseLeftClick);
            it->mouseRightClick = std::max(it->mouseRightClick, prev.mouseRightClick);
        } else {
            pendingRolloverDays_.push_back(prev);
        }

        historicalKeyboard_ += todayKeyboard_;
        historicalLeft_ += todayLeft_;
        historicalRight_ += todayRight_;
        if (hasTodayActivity) {
            historicalActiveDays_++;
        }
    }

    currentDate_ = today;
    todayKeyboard_ = 0;
    todayLeft_ = 0;
    todayRight_ = 0;
    todayDirty_ = false;
    return true;
}

} // namespace mcr::core
