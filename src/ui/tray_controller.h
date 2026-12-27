#pragma once

#include "core/counter_engine.h"
#include "infra/app_logger.h"
#include "infra/global_input_hook_service.h"
#include "infra/persistence_worker.h"
#include "infra/settings_store.h"
#include "infra/single_instance_guard.h"
#include "infra/sqlite_stats_repository.h"
#include "infra/startup_manager.h"
#include "ui/main_window.h"

#include <windows.h>

#include <memory>

namespace mcr::ui {

class TrayController {
public:
    explicit TrayController(infra::SingleInstanceGuard& singleInstance);
    ~TrayController();

    TrayController(const TrayController&) = delete;
    TrayController& operator=(const TrayController&) = delete;

    bool Initialize();
    int RunMessageLoop();

private:
    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    void AddTrayIcon();
    void RemoveTrayIcon();
    void ShowTrayMenu();
    void ShowMainWindow(int tabIndex);
    void ToggleStartup();
    void ExitApplication();

    static void FlushSignalCallback(void* context) noexcept;

    infra::SingleInstanceGuard& singleInstance_;
    infra::AppLogger logger_;
    infra::SettingsStore settings_;
    infra::StartupManager startupManager_;
    std::unique_ptr<infra::SqliteStatsRepository> repository_;
    core::CounterEngine engine_;
    std::unique_ptr<infra::PersistenceWorker> persistence_;
    std::unique_ptr<infra::GlobalInputHookService> hookService_;
    std::unique_ptr<MainWindow> mainWindow_;

    HICON appIcon_ = nullptr;
    HWND trayHwnd_ = nullptr;
    UINT taskbarCreatedMsg_ = 0;
    bool trayAdded_ = false;
    bool exiting_ = false;
};

} // namespace mcr::ui
