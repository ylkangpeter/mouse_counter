#pragma once

#include <mutex>
#include <string>
#include <string_view>

namespace mcr::infra {

class AppLogger {
public:
    explicit AppLogger(std::wstring logPath = {});
    ~AppLogger();

    AppLogger(const AppLogger&) = delete;
    AppLogger& operator=(const AppLogger&) = delete;

    void Info(std::string_view message);
    void Warn(std::string_view message);
    void Error(std::string_view message, std::string_view detail = {});
    void Close();

private:
    void Write(const char* level, std::string_view message);
    void RotateIfNeededUnlocked();
    void OpenUnlocked();
    void EnsureParentDir() const;

    static constexpr unsigned long long kMaxLogBytes = 2ULL * 1024ULL * 1024ULL;

    std::mutex mutex_;
    std::wstring logPath_;
    std::wstring backupPath_;
    void* fileHandle_ = nullptr; // HANDLE
    bool closed_ = false;
};

} // namespace mcr::infra
