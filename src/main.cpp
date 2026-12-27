#include "infra/single_instance_guard.h"
#include "ui/tray_controller.h"

#include <windows.h>

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    mcr::infra::SingleInstanceGuard singleInstance;
    if (!singleInstance.IsPrimaryInstance()) {
        return 0;
    }

    const HRESULT comHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    int exitCode = 1;
    {
        mcr::ui::TrayController app(singleInstance);
        if (app.Initialize()) {
            exitCode = app.RunMessageLoop();
        }
    }

    if (SUCCEEDED(comHr)) {
        CoUninitialize();
    }
    return exitCode;
}
