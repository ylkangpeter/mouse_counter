#pragma once

#include "core/models.h"
#include "infra/app_logger.h"

#include <mutex>
#include <string>

namespace mcr::infra {

class SettingsStore {
public:
    explicit SettingsStore(std::wstring filePath = {}, AppLogger* logger = nullptr);

    core::AppSettings& Current() noexcept { return current_; }
    const core::AppSettings& Current() const noexcept { return current_; }
    const std::wstring& FilePath() const noexcept { return filePath_; }

    bool Save();

private:
    core::AppSettings LoadInternal();

    std::mutex mutex_;
    std::wstring filePath_;
    AppLogger* logger_ = nullptr;
    core::AppSettings current_{};
};

} // namespace mcr::infra
