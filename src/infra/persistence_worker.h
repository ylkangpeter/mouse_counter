#pragma once

#include "core/counter_engine.h"
#include "infra/app_logger.h"
#include "infra/sqlite_stats_repository.h"

#include <atomic>
#include <mutex>
#include <thread>

namespace mcr::infra {

class PersistenceWorker {
public:
    PersistenceWorker(
        core::CounterEngine& engine,
        SqliteStatsRepository& repository,
        int syncIntervalMs,
        AppLogger* logger = nullptr);
    ~PersistenceWorker();

    PersistenceWorker(const PersistenceWorker&) = delete;
    PersistenceWorker& operator=(const PersistenceWorker&) = delete;

    void Start();
    void Stop();

    // Lock-free and allocation-free: safe to invoke from the hook hot path.
    void SignalFlush() noexcept;
    bool FlushNow(bool forceTodaySnapshot = false);

private:
    void RunLoop();
    bool FlushOnce(bool forceTodaySnapshot);

    core::CounterEngine& engine_;
    SqliteStatsRepository& repository_;
    AppLogger* logger_ = nullptr;
    int syncIntervalMs_ = 10000;

    std::mutex flushMutex_;
    std::atomic<bool> started_{false};
    std::atomic<bool> stopping_{false};
    void* flushEvent_ = nullptr; // HANDLE auto-reset
    void* stopEvent_ = nullptr;  // HANDLE manual-reset
    std::thread workerThread_;
};

} // namespace mcr::infra
