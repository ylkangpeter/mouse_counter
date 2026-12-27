#include "infra/persistence_worker.h"

#include <windows.h>

#include <algorithm>
#include <chrono>

namespace mcr::infra {

namespace {

int64_t CurrentUnixSecondsUtc() noexcept {
    auto now = std::chrono::system_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::seconds>(now).count();
}

} // namespace

PersistenceWorker::PersistenceWorker(
    core::CounterEngine& engine,
    SqliteStatsRepository& repository,
    int syncIntervalMs,
    AppLogger* logger)
    : engine_(engine),
      repository_(repository),
      logger_(logger),
      syncIntervalMs_(std::clamp(syncIntervalMs, 1000, 300000)) {
    flushEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    stopEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
}

PersistenceWorker::~PersistenceWorker() {
    Stop();
    if (flushEvent_) {
        CloseHandle(static_cast<HANDLE>(flushEvent_));
        flushEvent_ = nullptr;
    }
    if (stopEvent_) {
        CloseHandle(static_cast<HANDLE>(stopEvent_));
        stopEvent_ = nullptr;
    }
}

void PersistenceWorker::Start() {
    bool expected = false;
    if (!started_.compare_exchange_strong(expected, true)) {
        return;
    }
    stopping_.store(false);
    if (stopEvent_) ResetEvent(static_cast<HANDLE>(stopEvent_));
    workerThread_ = std::thread(&PersistenceWorker::RunLoop, this);
}

void PersistenceWorker::Stop() {
    if (!started_.load()) {
        return;
    }
    bool expected = false;
    if (stopping_.compare_exchange_strong(expected, true)) {
        if (stopEvent_) SetEvent(static_cast<HANDLE>(stopEvent_));
        if (workerThread_.joinable()) {
            workerThread_.join();
        }
        FlushOnce(true);
        started_.store(false);
    }
}

void PersistenceWorker::SignalFlush() noexcept {
    if (stopping_.load(std::memory_order_relaxed)) return;
    if (flushEvent_) {
        SetEvent(static_cast<HANDLE>(flushEvent_));
    }
}

bool PersistenceWorker::FlushNow(bool forceTodaySnapshot) {
    return FlushOnce(forceTodaySnapshot);
}

void PersistenceWorker::RunLoop() {
    HANDLE handles[2] = {
        static_cast<HANDLE>(stopEvent_),
        static_cast<HANDLE>(flushEvent_)
    };

    while (!stopping_.load(std::memory_order_relaxed)) {
        const DWORD waitResult = WaitForMultipleObjects(
            2,
            handles,
            FALSE,
            static_cast<DWORD>(syncIntervalMs_));
        if (waitResult == WAIT_OBJECT_0 || stopping_.load(std::memory_order_relaxed)) {
            break;
        }
        if (waitResult == WAIT_OBJECT_0 + 1 || waitResult == WAIT_TIMEOUT) {
            FlushOnce(false);
        } else {
            if (logger_) logger_->Warn("PersistenceWorker wait returned unexpected result.");
            break;
        }
    }
}

bool PersistenceWorker::FlushOnce(bool forceTodaySnapshot) {
    std::lock_guard<std::mutex> lock(flushMutex_);
    auto batchOpt = engine_.TakeFlushBatch(forceTodaySnapshot);
    if (!batchOpt.has_value()) {
        return true;
    }

    std::string err;
    if (repository_.FlushBatch(*batchOpt, &err)) {
        engine_.MarkSaved(CurrentUnixSecondsUtc());
        return true;
    }
    if (logger_) {
        logger_->Error("Failed to flush counters batch; restoring in memory", err);
    }
    engine_.RestoreFailedBatch(*batchOpt);
    return false;
}

} // namespace mcr::infra
