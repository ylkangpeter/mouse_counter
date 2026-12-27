#include "ui/tray_controller.h"

#include "core/utf8.h"
#include "resources/resource.h"
#include "ui/localization.h"
#include "ui/theme.h"

#include <shellapi.h>

namespace mcr::ui {

namespace {

constexpr wchar_t kTrayWindowClass[] = L"MouseClickRecorder_TrayWindow_v3";
constexpr UINT kWmTrayIcon = WM_APP + 101;
constexpr UINT kWmActivateMain = WM_APP + 102;
constexpr UINT kTrayIconId = 1;

core::Date GetLocalToday() noexcept {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    return core::Date{st.wYear, st.wMonth, st.wDay};
}

} // namespace

TrayController::TrayController(infra::SingleInstanceGuard& singleInstance)
    : singleInstance_(singleInstance),
      settings_(std::wstring{}, &logger_),
      engine_(nullptr, nullptr, 0, 1.5, settings_.Current().syncEventThreshold) {}

TrayController::~TrayController() {
    ExitApplication();
    if (appIcon_) {
        DestroyIcon(appIcon_);
        appIcon_ = nullptr;
    }
}

void TrayController::FlushSignalCallback(void* context) noexcept {
    auto* self = static_cast<TrayController*>(context);
    if (self && self->persistence_) {
        self->persistence_->SignalFlush();
    }
}

bool TrayController::Initialize() {
    Localization::SetLanguage(Localization::Parse(settings_.Current().language));
    ThemeManager::SetMode(ThemeManager::Parse(settings_.Current().theme));

    const std::wstring dbPath = core::GetExecutableDirectory() + L"\\mouse_clicker.db";
    try {
        repository_ = std::make_unique<infra::SqliteStatsRepository>(dbPath, &logger_);
    } catch (const std::exception& ex) {
        logger_.Error("Failed to open SQLite database", ex.what());
        MessageBoxW(nullptr, core::Utf8ToWide(ex.what()).c_str(), Localization::T("AppTitle").c_str(), MB_OK | MB_ICONERROR);
        return false;
    }

    const core::Date today = GetLocalToday();
    std::optional<core::DailyStats> todayStats;
    infra::HistoricalTotals hist{};
    std::string loadErr;
    if (!repository_->TryGetDailyStats(today, todayStats, &loadErr)) {
        logger_.Error("Failed to load today's statistics from SQLite database", loadErr);
        const std::wstring msg = Localization::T("DbLoadError") + L"\n\n" + core::Utf8ToWide(loadErr);
        MessageBoxW(nullptr, msg.c_str(), Localization::T("AppTitle").c_str(), MB_OK | MB_ICONERROR);
        return false;
    }
    if (!repository_->TryGetHistoricalTotalsExcluding(today, hist, &loadErr)) {
        logger_.Error("Failed to load historical statistics from SQLite database", loadErr);
        const std::wstring msg = Localization::T("DbLoadError") + L"\n\n" + core::Utf8ToWide(loadErr);
        MessageBoxW(nullptr, msg.c_str(), Localization::T("AppTitle").c_str(), MB_OK | MB_ICONERROR);
        return false;
    }
    engine_.Initialize(today, todayStats, hist.keyboard, hist.left, hist.right, hist.activeDays);

    persistence_ = std::make_unique<infra::PersistenceWorker>(
        engine_,
        *repository_,
        settings_.Current().syncInterval,
        &logger_);
    persistence_->Start();

    hookService_ = std::make_unique<infra::GlobalInputHookService>(
        engine_,
        &TrayController::FlushSignalCallback,
        this,
        &logger_);
    hookService_->Start();

    HINSTANCE hInst = GetModuleHandleW(nullptr);
    appIcon_ = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE | LR_SHARED));
    if (!appIcon_) {
        appIcon_ = LoadIconW(nullptr, IDI_APPLICATION);
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &TrayController::StaticWndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = kTrayWindowClass;
    RegisterClassExW(&wc);

    // Top-level hidden window receives WM_QUERYENDSESSION, WM_ENDSESSION, WM_SETTINGCHANGE, TaskbarCreated.
    trayHwnd_ = CreateWindowExW(
        0,
        kTrayWindowClass,
        L"MouseClickRecorderTrayHost",
        WS_OVERLAPPED,
        0, 0, 0, 0,
        nullptr,
        nullptr,
        hInst,
        this);
    if (!trayHwnd_) {
        logger_.Error("Failed to create tray host window");
        return false;
    }

    taskbarCreatedMsg_ = RegisterWindowMessageW(L"TaskbarCreated");
    AddTrayIcon();

    singleInstance_.SetActivateCallback([this]() {
        if (trayHwnd_) {
            PostMessageW(trayHwnd_, kWmActivateMain, 0, 0);
        }
    });

    logger_.Info("MouseClickRecorder native started.");

    if (!settings_.Current().startMinimized) {
        ShowMainWindow(0);
    }
    return true;
}

int TrayController::RunMessageLoop() {
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}

void TrayController::AddTrayIcon() {
    if (!trayHwnd_) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = trayHwnd_;
    nid.uID = kTrayIconId;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = kWmTrayIcon;
    nid.hIcon = appIcon_;
    wcscpy_s(nid.szTip, Localization::T("AppTitle").c_str());
    trayAdded_ = Shell_NotifyIconW(NIM_ADD, &nid) != FALSE;
}

void TrayController::RemoveTrayIcon() {
    if (!trayAdded_ || !trayHwnd_) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = trayHwnd_;
    nid.uID = kTrayIconId;
    Shell_NotifyIconW(NIM_DELETE, &nid);
    trayAdded_ = false;
}

void TrayController::ShowTrayMenu() {
    if (!trayHwnd_) return;
    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    const core::TotalsSnapshot snap = engine_.GetSnapshot();
    const std::wstring todayText = Localization::TrayToday(snap.todayKeyboard, snap.todayLeft, snap.todayRight);

    AppendMenuW(menu, MF_STRING, IDM_OPEN_DASHBOARD, Localization::T("TrayOpen").c_str());
    SetMenuDefaultItem(menu, IDM_OPEN_DASHBOARD, FALSE);
    AppendMenuW(menu, MF_STRING | MF_GRAYED | MF_DISABLED, 0, todayText.c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_SHOW_KEYS, Localization::T("TrayKeys").c_str());
    AppendMenuW(menu, MF_STRING, IDM_IMPORT_DATA, Localization::T("TrayImport").c_str());
    AppendMenuW(menu, MF_STRING | (startupManager_.IsEnabled() ? MF_CHECKED : 0), IDM_TOGGLE_STARTUP, Localization::T("MenuStartup").c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_EXIT_APP, Localization::T("TrayExit").c_str());

    ThemeManager::ApplyNativeMenuTheme(ThemeManager::Current().isDark);

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(trayHwnd_);
    const UINT cmd = TrackPopupMenuEx(
        menu,
        TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_BOTTOMALIGN,
        pt.x, pt.y, trayHwnd_, nullptr);
    PostMessageW(trayHwnd_, WM_NULL, 0, 0);
    DestroyMenu(menu);

    switch (cmd) {
        case IDM_OPEN_DASHBOARD: ShowMainWindow(0); break;
        case IDM_SHOW_KEYS: ShowMainWindow(2); break;
        case IDM_IMPORT_DATA:
            ShowMainWindow(0);
            if (mainWindow_) mainWindow_->TriggerImportDialog();
            break;
        case IDM_TOGGLE_STARTUP: ToggleStartup(); break;
        case IDM_EXIT_APP: ExitApplication(); break;
        default: break;
    }
}

void TrayController::ShowMainWindow(int tabIndex) {
    if (exiting_) return;
    if (!mainWindow_) {
        mainWindow_ = std::make_unique<MainWindow>(
            engine_,
            *repository_,
            *persistence_,
            settings_,
            startupManager_,
            appIcon_);
        mainWindow_->Create(false, false);
    }
    mainWindow_->Show(tabIndex);
}

void TrayController::ToggleStartup() {
    std::string err;
    if (!startupManager_.SetEnabled(!startupManager_.IsEnabled(), &err)) {
        logger_.Error("Failed toggling startup setting from tray", err);
        MessageBoxW(nullptr, core::Utf8ToWide(err).c_str(), Localization::T("StartupErrorTitle").c_str(), MB_OK | MB_ICONERROR);
    }
}

void TrayController::ExitApplication() {
    if (exiting_) return;
    exiting_ = true;

    logger_.Info("Shutting down MouseClickRecorder native.");
    singleInstance_.StopListener();

    if (mainWindow_) {
        mainWindow_->AllowExit();
        mainWindow_->Close();
        mainWindow_.reset();
    }

    // Strict shutdown order: stop hooks -> flush final batch -> checkpoint & close DB.
    if (hookService_) {
        hookService_->Stop();
        hookService_.reset();
    }
    if (persistence_) {
        persistence_->Stop();
        persistence_.reset();
    }
    if (repository_) {
        repository_->Close();
        repository_.reset();
    }

    RemoveTrayIcon();
    if (trayHwnd_) {
        DestroyWindow(trayHwnd_);
        trayHwnd_ = nullptr;
    }

    logger_.Close();
    PostQuitMessage(0);
}

LRESULT CALLBACK TrayController::StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    TrayController* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<TrayController*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        if (self) self->trayHwnd_ = hwnd;
    } else {
        self = reinterpret_cast<TrayController*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (self) {
        return self->WndProc(msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT TrayController::WndProc(UINT msg, WPARAM wParam, LPARAM lParam) {
    if (taskbarCreatedMsg_ != 0 && msg == taskbarCreatedMsg_) {
        AddTrayIcon();
        return 0;
    }

    switch (msg) {
        case kWmTrayIcon:
            if (lParam == WM_LBUTTONDBLCLK) {
                ShowMainWindow(0);
            } else if (lParam == WM_RBUTTONUP || lParam == WM_CONTEXTMENU) {
                ShowTrayMenu();
            }
            return 0;

        case kWmActivateMain:
            ShowMainWindow(0);
            return 0;

        case WM_SETTINGCHANGE:
            if (lParam) {
                const wchar_t* setting = reinterpret_cast<const wchar_t*>(lParam);
                if (CompareStringOrdinal(setting, -1, L"ImmersiveColorSet", -1, TRUE) == CSTR_EQUAL && mainWindow_) {
                    mainWindow_->NotifySystemThemeChanged();
                }
            }
            return 0;

        case WM_QUERYENDSESSION:
            return TRUE;

        case WM_ENDSESSION:
            if (wParam && persistence_) {
                logger_.Info("Windows session ending; flushing counters.");
                persistence_->FlushNow(true);
            }
            return 0;

        default:
            break;
    }
    return DefWindowProcW(trayHwnd_, msg, wParam, lParam);
}

} // namespace mcr::ui
