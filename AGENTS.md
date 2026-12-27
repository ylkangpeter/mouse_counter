# AGENTS.md — Repository Guide

This document defines the architecture, invariants, and workflow for contributors and AI coding agents working in `mouse_counter` (`MouseClickRecorder` native C++20 rewrite).

## Overview

- **Stack**: **C++20 / Win32 x64**, **Direct2D / DirectWrite / WIC**, **CMake**, **static SQLite 3.49.1 amalgamation** (WAL mode).
- **Toolchains**: MSVC (`/MT` static CRT) and WSL/Linux MinGW-w64 (`-static -static-libgcc -static-libstdc++`).
- **Output**: Single portable `MouseClickRecorder.exe` importing only standard Windows inbox DLLs. No .NET, CLR, WinForms, VC++ redistributable, or sidecar DLLs.
- **Purpose**: Lightweight Windows desktop keyboard & mouse click counter with tray lifecycle, historical trends, and key distribution analytics.

## Repository Layout

- `CMakeLists.txt` — Builds `sqlite3_static`, `mcr_core`, `mcr_infra`, `mcr_ui`, `MouseClickRecorder`, and `MouseClickRecorderTests`.
- `cmake/toolchains/mingw-w64-x86_64.cmake` — WSL MinGW-w64 x64 cross-compile toolchain file.
- `src/core/` — Pure C++20 domain logic with zero Win32 UI or SQLite dependencies:
  - `models.h`, `utf8.h`, `key_name_resolver.{h,cpp}`, `counter_engine.{h,cpp}`, `chart_aggregator.{h,cpp}`, `csv_history_service.{h,cpp}`, `json_settings.{h,cpp}`
- `src/infra/` — OS & I/O adapters:
  - `app_logger.{h,cpp}`, `settings_store.{h,cpp}`, `sqlite_stats_repository.{h,cpp}`, `persistence_worker.{h,cpp}`, `global_input_hook_service.{h,cpp}`, `startup_manager.{h,cpp}`, `single_instance_guard.{h,cpp}`
- `src/ui/` — Custom-drawn Per-Monitor V2 High-DPI Direct2D/DirectWrite UI:
  - `localization.{h,cpp}` (EN / 简体中文), `theme.{h,cpp}` (Dark / Light / System + DWM chrome), `renderer.{h,cpp}`, `main_window.{h,cpp}`, `tray_controller.{h,cpp}`
- `src/resources/` — `resource.h`, `app.rc.in`, `app.manifest` (PerMonitorV2, Common Controls v6, UTF-8).
- `tests/` — Self-contained native unit, SQLite integration, CSV/DB import, and isolated Direct2D UI smoke/capture tests (`test_harness.h`, `test_main.cpp`, `test_core.cpp`, `test_sqlite_infra.cpp`, `test_ui_smoke.cpp`).
- `scripts/build-mingw.sh`, `build.ps1`, `publish.ps1` — Build, test, and safe-staging scripts targeting `publish-native/` (never deleting the output folder or overwriting user DB/config).
- `docs/screenshots/` — Current rendered UI screenshots used in `README.md`.
- `ico/mouse.ico` — Embedded application icon resource (`IDI_APP_ICON`).

## Non-Negotiable Engineering Invariants

1. **Hook hot path**: `GlobalInputHookService` runs `WH_MOUSE_LL` and `WH_KEYBOARD_LL` on a dedicated `THREAD_PRIORITY_ABOVE_NORMAL` thread. Callbacks must perform **zero I/O, zero heap allocations, zero UI calls, and zero `WM_MOUSEMOVE` processing**. `CounterEngine` uses fixed `std::array<..., 256>` storage for pressed state and dirty key deltas, and `PersistenceWorker::SignalFlush()` uses a lock-free `SetEvent()`.
2. **Exact 64-bit counter accounting**: `CounterEngine` computes `Total* = Historical* + Today*` using `int64_t`. Always capture previous-day snapshots on midnight rollover and restore failed batches via `RestoreFailedBatch` so counts never drift or disappear.
3. **Database compatibility**: Keep exact SQLite table/column names and filenames:
   - `mouse_clicker.db`
   - `click_data (date, keyboard_press, mouse_left_click, mouse_right_click)`
   - `key_distribution (key_code, key_name, press_count)`
   Keep WAL mode (`PRAGMA journal_mode = WAL;`), `synchronous = NORMAL`, `busy_timeout = 5000`, `BEGIN IMMEDIATE` transaction retry on busy/locked errors, and `wal_checkpoint(TRUNCATE)` on close. Never commit or delete user `*.db` files (they are gitignored).
4. **Canonical key names**: Resolve display names via `KeyNameResolver::GetKeyName(vkCode)` so legacy locale-specific `key_name` strings in SQLite do not leak mixed languages into the UI.
5. **Single-instance coexistence**: Preserve exact v2 kernel object names:
   - Mutex: `Local\MouseClickRecorder_SingleInstance_v2`
   - Activate event: `Local\MouseClickRecorder_Activate_v2`
6. **No blocking popups in background/logging code**: `AppLogger` and hook/persistence services must never call `MessageBoxW`.
7. **Isolated tests**: Tests must never install global input hooks, acquire the real v2 single-instance mutex, create tray icons, modify the HKCU Run registry key, or touch real user DB/config files.
8. **UI quality & COM hygiene**:
   - Manage Direct2D/DirectWrite/WIC interfaces via `ComPtr<T>`.
   - Render in DIPs scaled by `GetDpiForWindow(hwnd) / 96.0f`.
   - Every user-visible string belongs in `ui/localization.cpp` (both English and 简体中文).
   - Every control and custom scrollbar must support both `ThemeManager::Dark()` and `ThemeManager::Light()` cleanly.
9. **Safe staging**: Build/publish scripts must stage into `publish-native/` (or a user-specified directory) **without** deleting the directory or overwriting existing `mouse_clicker.db` or `config.json`.

## Build, Test & Publish

From PowerShell on Windows (MSVC `/MT`, x64):

```powershell
.\build.ps1
.\publish.ps1
```

From WSL (MinGW-w64 static cross-compile):

```bash
# Ensure cmake, ninja, and x86_64-w64-mingw32-* tools are on PATH
./scripts/build-mingw.sh Release publish-native
```

Run tests on Windows from WSL (always redirect stdin `</dev/null`):

```bash
/mnt/c/Windows/System32/WindowsPowerShell/v1.0/powershell.exe -NoProfile -Command 'Set-Location "D:\github\mouse_counter_native_work"; .\build\mingw-release\MouseClickRecorderTests.exe --capture-dir ".\build\screenshots-native"; exit $LASTEXITCODE' </dev/null
```

## Release Discipline

- Keep Release build at **0 warnings, 0 errors**.
- Keep `MouseClickRecorderTests.exe` at **100% passing**.
- Verify `x86_64-w64-mingw32-objdump -p MouseClickRecorder.exe | grep "DLL Name:"` shows only standard Windows inbox DLLs.
- Inspect every updated screenshot before finalizing UI changes.
- Do not commit binaries, zips, logs, `config.json`, `build/`, `publish-native/`, or `*.db` files.
