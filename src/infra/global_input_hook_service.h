#pragma once

#include "core/counter_engine.h"
#include "infra/app_logger.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <thread>

namespace mcr::infra {

class GlobalInputHookService {
public:
    using FlushSignalFn = void (*)(void*) noexcept;

    GlobalInputHookService(
        core::CounterEngine& engine,
        FlushSignalFn onFlushThreshold,
        void* callbackContext,
        AppLogger* logger = nullptr);
    ~GlobalInputHookService();

    GlobalInputHookService(const GlobalInputHookService&) = delete;
    GlobalInputHookService& operator=(const GlobalInputHookService&) = delete;

    void Start();
    void Stop();
    bool IsRunning() const noexcept { return running_.load(); }

private:
    void HookThreadMain();
    void HandleMouseEvent(uintptr_t wParam) noexcept;
    void HandleKeyboardEvent(uintptr_t wParam, int vkCode) noexcept;

    static long long __stdcall MouseHookProc(int nCode, uintptr_t wParam, long long lParam);
    static long long __stdcall KeyboardHookProc(int nCode, uintptr_t wParam, long long lParam);
    static long long __stdcall SessionWndProc(void* hwnd, unsigned msg, uintptr_t wParam, long long lParam);

    core::CounterEngine& engine_;
    FlushSignalFn onFlushThreshold_ = nullptr;
    void* callbackContext_ = nullptr;
    AppLogger* logger_ = nullptr;

    std::atomic<bool> running_{false};
    std::atomic<unsigned long> nativeThreadId_{0};
    void* startedEvent_ = nullptr;
    void* mouseHook_ = nullptr;
    void* keyboardHook_ = nullptr;
    void* sessionHwnd_ = nullptr;
    std::thread hookThread_;
};

} // namespace mcr::infra
