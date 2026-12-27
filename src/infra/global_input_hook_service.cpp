#include "infra/global_input_hook_service.h"

#include <windows.h>
#include <wtsapi32.h>

#include <atomic>
#include <cstdio>

namespace mcr::infra {

namespace {

std::atomic<GlobalInputHookService*> g_activeHookService{nullptr};
constexpr wchar_t kSessionClassName[] = L"MouseClickRecorder_HookSessionWindow";

std::string FormatWin32Error(DWORD err) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "Win32 error %lu", static_cast<unsigned long>(err));
    return std::string(buf);
}

} // namespace

GlobalInputHookService::GlobalInputHookService(
    core::CounterEngine& engine,
    FlushSignalFn onFlushThreshold,
    void* callbackContext,
    AppLogger* logger)
    : engine_(engine),
      onFlushThreshold_(onFlushThreshold),
      callbackContext_(callbackContext),
      logger_(logger) {
    startedEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
}

GlobalInputHookService::~GlobalInputHookService() {
    Stop();
    if (startedEvent_) {
        CloseHandle(static_cast<HANDLE>(startedEvent_));
        startedEvent_ = nullptr;
    }
}

void GlobalInputHookService::Start() {
    bool expected = false;
    if (!running_.compare_exchange_strong(expected, true)) {
        return;
    }

    if (startedEvent_) ResetEvent(static_cast<HANDLE>(startedEvent_));
    g_activeHookService.store(this, std::memory_order_release);
    hookThread_ = std::thread(&GlobalInputHookService::HookThreadMain, this);

    if (startedEvent_) {
        WaitForSingleObject(static_cast<HANDLE>(startedEvent_), 5000);
    }
}

void GlobalInputHookService::Stop() {
    if (!running_.load()) {
        return;
    }

    const unsigned long tid = nativeThreadId_.load(std::memory_order_acquire);
    if (tid != 0) {
        PostThreadMessageW(static_cast<DWORD>(tid), WM_QUIT, 0, 0);
    }
    if (hookThread_.joinable()) {
        hookThread_.join();
    }

    GlobalInputHookService* self = this;
    g_activeHookService.compare_exchange_strong(self, nullptr, std::memory_order_release);
    nativeThreadId_.store(0, std::memory_order_release);
    running_.store(false);
}

void GlobalInputHookService::HandleMouseEvent(uintptr_t wParam) noexcept {
    // Hot path: zero I/O, zero allocations, zero UI calls, ignore WM_MOUSEMOVE completely.
    if (wParam == WM_LBUTTONDOWN) {
        if (engine_.RecordMouseLeftClick() && onFlushThreshold_) {
            onFlushThreshold_(callbackContext_);
        }
    } else if (wParam == WM_RBUTTONDOWN) {
        if (engine_.RecordMouseRightClick() && onFlushThreshold_) {
            onFlushThreshold_(callbackContext_);
        }
    }
}

void GlobalInputHookService::HandleKeyboardEvent(uintptr_t wParam, int vkCode) noexcept {
    // Hot path: zero I/O, zero allocations, zero UI calls.
    if (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN) {
        if (engine_.RecordKeyDown(vkCode) && onFlushThreshold_) {
            onFlushThreshold_(callbackContext_);
        }
    } else if (wParam == WM_KEYUP || wParam == WM_SYSKEYUP) {
        engine_.RecordKeyUp(vkCode);
    }
}

long long __stdcall GlobalInputHookService::MouseHookProc(int nCode, uintptr_t wParam, long long lParam) {
    GlobalInputHookService* self = g_activeHookService.load(std::memory_order_acquire);
    if (nCode >= 0 && self != nullptr) {
        if (wParam == WM_LBUTTONDOWN || wParam == WM_RBUTTONDOWN) {
            self->HandleMouseEvent(wParam);
        }
    }
    return CallNextHookEx(
        self ? static_cast<HHOOK>(self->mouseHook_) : nullptr,
        nCode,
        static_cast<WPARAM>(wParam),
        static_cast<LPARAM>(lParam));
}

long long __stdcall GlobalInputHookService::KeyboardHookProc(int nCode, uintptr_t wParam, long long lParam) {
    GlobalInputHookService* self = g_activeHookService.load(std::memory_order_acquire);
    if (nCode >= 0 && self != nullptr && lParam != 0) {
        if (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN || wParam == WM_KEYUP || wParam == WM_SYSKEYUP) {
            const auto* kbd = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lParam);
            self->HandleKeyboardEvent(wParam, static_cast<int>(kbd->vkCode));
        }
    }
    return CallNextHookEx(
        self ? static_cast<HHOOK>(self->keyboardHook_) : nullptr,
        nCode,
        static_cast<WPARAM>(wParam),
        static_cast<LPARAM>(lParam));
}

long long __stdcall GlobalInputHookService::SessionWndProc(void* hwnd, unsigned msg, uintptr_t wParam, long long lParam) {
    if (msg == WM_WTSSESSION_CHANGE) {
        GlobalInputHookService* self = g_activeHookService.load(std::memory_order_acquire);
        if (self != nullptr) {
            if (wParam == WTS_SESSION_LOCK ||
                wParam == WTS_SESSION_UNLOCK ||
                wParam == WTS_CONSOLE_DISCONNECT ||
                wParam == WTS_REMOTE_DISCONNECT) {
                self->engine_.ResetPressedKeys();
            }
        }
        return 0;
    }
    return DefWindowProcW(
        static_cast<HWND>(hwnd),
        static_cast<UINT>(msg),
        static_cast<WPARAM>(wParam),
        static_cast<LPARAM>(lParam));
}

void GlobalInputHookService::HookThreadMain() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    nativeThreadId_.store(GetCurrentThreadId(), std::memory_order_release);

    HINSTANCE hInst = GetModuleHandleW(nullptr);

    // Force message queue creation before installing hooks / signaling startup.
    MSG msg{};
    PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE);

    // Hidden top-level window receives WM_WTSSESSION_CHANGE for lock/unlock key reset.
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = reinterpret_cast<WNDPROC>(&GlobalInputHookService::SessionWndProc);
    wc.hInstance = hInst;
    wc.lpszClassName = kSessionClassName;
    RegisterClassExW(&wc);

    HWND hwnd = CreateWindowExW(
        0,
        kSessionClassName,
        L"",
        WS_POPUP,
        0, 0, 0, 0,
        nullptr,
        nullptr,
        hInst,
        nullptr);
    sessionHwnd_ = hwnd;
    if (hwnd) {
        WTSRegisterSessionNotification(hwnd, NOTIFY_FOR_THIS_SESSION);
    }

    HHOOK mouseHook = SetWindowsHookExW(
        WH_MOUSE_LL,
        reinterpret_cast<HOOKPROC>(&GlobalInputHookService::MouseHookProc),
        hInst,
        0);
    mouseHook_ = mouseHook;
    if (!mouseHook && logger_) {
        logger_->Error("Failed to install WH_MOUSE_LL hook", FormatWin32Error(GetLastError()));
    }

    HHOOK keyboardHook = SetWindowsHookExW(
        WH_KEYBOARD_LL,
        reinterpret_cast<HOOKPROC>(&GlobalInputHookService::KeyboardHookProc),
        hInst,
        0);
    keyboardHook_ = keyboardHook;
    if (!keyboardHook && logger_) {
        logger_->Error("Failed to install WH_KEYBOARD_LL hook", FormatWin32Error(GetLastError()));
    }

    if (startedEvent_) SetEvent(static_cast<HANDLE>(startedEvent_));

    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (mouseHook_) {
        UnhookWindowsHookEx(static_cast<HHOOK>(mouseHook_));
        mouseHook_ = nullptr;
    }
    if (keyboardHook_) {
        UnhookWindowsHookEx(static_cast<HHOOK>(keyboardHook_));
        keyboardHook_ = nullptr;
    }
    if (sessionHwnd_) {
        WTSUnRegisterSessionNotification(static_cast<HWND>(sessionHwnd_));
        DestroyWindow(static_cast<HWND>(sessionHwnd_));
        sessionHwnd_ = nullptr;
    }
}

} // namespace mcr::infra
