#include "infra/single_instance_guard.h"

#include <windows.h>

namespace mcr::infra {

SingleInstanceGuard::SingleInstanceGuard(std::wstring mutexName, std::wstring activateEventName)
    : mutexName_(std::move(mutexName)), activateEventName_(std::move(activateEventName)) {
    HANDLE hMutex = CreateMutexW(nullptr, TRUE, mutexName_.c_str());
    const DWORD mutexErr = GetLastError();
    mutexHandle_ = hMutex;
    isPrimary_ = (hMutex != nullptr && mutexErr != ERROR_ALREADY_EXISTS);

    HANDLE hActivate = CreateEventW(nullptr, FALSE, FALSE, activateEventName_.c_str());
    activateEvent_ = hActivate;
    stopEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);

    if (!isPrimary_ && hActivate != nullptr) {
        SetEvent(hActivate);
    }
}

SingleInstanceGuard::~SingleInstanceGuard() {
    StopListener();

    if (isPrimary_ && mutexHandle_) {
        ReleaseMutex(static_cast<HANDLE>(mutexHandle_));
    }
    if (stopEvent_) {
        CloseHandle(static_cast<HANDLE>(stopEvent_));
        stopEvent_ = nullptr;
    }
    if (activateEvent_) {
        CloseHandle(static_cast<HANDLE>(activateEvent_));
        activateEvent_ = nullptr;
    }
    if (mutexHandle_) {
        CloseHandle(static_cast<HANDLE>(mutexHandle_));
        mutexHandle_ = nullptr;
    }
}

void SingleInstanceGuard::SetActivateCallback(std::function<void()> callback) {
    onActivate_ = std::move(callback);
    if (!isPrimary_ || !activateEvent_ || !stopEvent_) {
        return;
    }

    bool expected = false;
    if (listenerStarted_.compare_exchange_strong(expected, true)) {
        listenerThread_ = std::thread(&SingleInstanceGuard::ListenLoop, this);
    }
}

void SingleInstanceGuard::StopListener() {
    if (!listenerStarted_.load()) {
        return;
    }
    if (stopEvent_) {
        SetEvent(static_cast<HANDLE>(stopEvent_));
    }
    if (listenerThread_.joinable()) {
        listenerThread_.join();
    }
    listenerStarted_.store(false);
}

void SingleInstanceGuard::ListenLoop() {
    HANDLE handles[2] = {
        static_cast<HANDLE>(stopEvent_),
        static_cast<HANDLE>(activateEvent_)
    };

    for (;;) {
        const DWORD rc = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
        if (rc == WAIT_OBJECT_0 + 1) {
            if (onActivate_) {
                onActivate_();
            }
        } else {
            break;
        }
    }
}

} // namespace mcr::infra
