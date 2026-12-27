#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <thread>

namespace mcr::infra {

class SingleInstanceGuard {
public:
    static constexpr wchar_t kDefaultMutexName[] = L"Local\\MouseClickRecorder_SingleInstance_v2";
    static constexpr wchar_t kDefaultActivateEventName[] = L"Local\\MouseClickRecorder_Activate_v2";

    SingleInstanceGuard(
        std::wstring mutexName = kDefaultMutexName,
        std::wstring activateEventName = kDefaultActivateEventName);
    ~SingleInstanceGuard();

    SingleInstanceGuard(const SingleInstanceGuard&) = delete;
    SingleInstanceGuard& operator=(const SingleInstanceGuard&) = delete;

    bool IsPrimaryInstance() const noexcept { return isPrimary_; }
    void SetActivateCallback(std::function<void()> callback);
    void StopListener();

private:
    void ListenLoop();

    std::wstring mutexName_;
    std::wstring activateEventName_;
    void* mutexHandle_ = nullptr;
    void* activateEvent_ = nullptr;
    void* stopEvent_ = nullptr;
    bool isPrimary_ = false;

    std::atomic<bool> listenerStarted_{false};
    std::function<void()> onActivate_;
    std::thread listenerThread_;
};

} // namespace mcr::infra
