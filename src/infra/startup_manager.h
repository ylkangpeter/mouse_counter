#pragma once

#include <string>

namespace mcr::infra {

class StartupManager {
public:
    StartupManager() = default;
    explicit StartupManager(std::wstring runKeySubPath, std::wstring valueName);

    virtual ~StartupManager() = default;

    virtual bool IsEnabled() const;
    virtual bool SetEnabled(bool enabled, std::string* errorOut = nullptr);

private:
    std::wstring runKeySubPath_ = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    std::wstring valueName_ = L"MouseClickRecorder";
};

} // namespace mcr::infra
