# AGENTS.md — Repository Guide

This document defines the architecture, invariants, and workflow for contributors and AI coding agents working in `mouse_counter` (`MouseClickRecorder` v2).

## Overview

- **Stack**: C# / **.NET 8 WinForms** (`net8.0-windows`), `Microsoft.Data.Sqlite` (WAL mode), `xUnit`.
- **Purpose**: Lightweight Windows desktop keyboard & mouse click counter with tray lifecycle, historical trends, and key distribution analytics.
- **No legacy code**: v1 root `.cs` files, `ScottPlot.WinForms`, `System.Data.SQLite`, and loose PNG/ZIP artifacts are permanently removed. Never reintroduce them.

## Solution Layout

- `src/MouseClickRecorder/Core/` — Pure domain logic with zero WinForms/SQLite dependencies:
  - `Models.cs`, `KeyNameResolver.cs`, `CounterEngine.cs`, `ChartAggregator.cs`, `CsvHistoryService.cs`
- `src/MouseClickRecorder/Infrastructure/` — OS & I/O adapters:
  - `GlobalInputHookService.cs`, `SqliteStatsRepository.cs`, `PersistenceWorker.cs`, `SettingsStore.cs`, `AppLogger.cs`, `StartupManager.cs`, `SingleInstanceGuard.cs`
- `src/MouseClickRecorder/UI/` — Custom-drawn Per-Monitor V2 High-DPI WinForms UI:
  - `Localization.cs` (EN / 简体中文), `Theme.cs` (Dark / Light / System + DWM chrome + vector draw helpers), `TrayAppContext.cs`, `MainForm.cs`, and `UI/Controls/*`
- `tests/MouseClickRecorder.Tests/` — Unit, SQLite integration, CSV/DB import, and STA WinForms smoke/render tests.
- `docs/screenshots/` — Current rendered UI screenshots used in `README.md`.
- `ico/mouse.ico` — Embedded app icon resource (`MouseClickRecorder.Resources.mouse.ico`).

## Non-Negotiable Engineering Invariants

1. **Hook hot path**: `GlobalInputHookService` runs `WH_MOUSE_LL` and `WH_KEYBOARD_LL` on a dedicated thread. Callbacks must perform **zero I/O, zero heap allocations, zero UI calls, and zero `WM_MOUSEMOVE` processing**.
2. **Exact counter accounting**: `CounterEngine` computes `Total* = Historical* + Today*`. Always capture previous-day snapshots on rollover and restore failed batches via `RestoreFailedBatch` so counts never drift or disappear.
3. **Database compatibility**: Keep exact SQLite table/column names:
   - `click_data (date, keyboard_press, mouse_left_click, mouse_right_click)`
   - `key_distribution (key_code, key_name, press_count)`
   Keep WAL mode (`PRAGMA journal_mode = WAL;`), `synchronous = NORMAL`, and `wal_checkpoint(TRUNCATE)` on dispose. Never commit or delete user `*.db` files (they are gitignored).
4. **Canonical key names**: Resolve display names via `KeyNameResolver.GetKeyName(vkCode)` so legacy locale-specific `key_name` strings in SQLite do not leak mixed languages into the UI.
5. **No blocking popups in background/logging code**: `AppLogger` and hook/persistence services must never call `MessageBox.Show`.
6. **UI quality & GDI+ hygiene**:
   - Scale layout metrics by `DeviceDpi / 96f`.
   - Dispose all `Pen`, `Brush`, `GraphicsPath`, `Font`, and `Bitmap` instances created per paint (or cache reusable fonts like `_todayBoldFont`).
   - Every user-visible string belongs in `UI/Localization.cs` (both English and 简体中文).
   - Every control must support both `ThemeManager.Dark` and `ThemeManager.Light` cleanly.

## Build, Test & Publish

From PowerShell on Windows:

```powershell
dotnet build .\MouseClickRecorder.sln -c Release
dotnet test .\MouseClickRecorder.sln -c Release
.\publish.ps1
```

From WSL (always redirect stdin with `</dev/null` to avoid interop hangs):

```bash
cd /mnt/d/github/mouse_counter
"/mnt/c/Program Files/dotnet/dotnet.exe" build MouseClickRecorder.sln -c Release </dev/null
"/mnt/c/Program Files/dotnet/dotnet.exe" test MouseClickRecorder.sln -c Release --no-build --verbosity normal </dev/null
```

### Regenerating UI Screenshots

`UiSmokeAndRenderTests` renders all primary views offscreen via `DrawToBitmap` when `MOUSE_COUNTER_CAPTURE_DIR` is set (optionally pointing `MOUSE_COUNTER_CAPTURE_DB` at a **copy** of a database, never a live DB):

```powershell
$env:MOUSE_COUNTER_CAPTURE_DIR = "D:\github\mouse_counter\docs\screenshots"
dotnet test .\MouseClickRecorder.sln -c Release --no-build --filter UiSmokeAndRenderTests
Remove-Item Env:MOUSE_COUNTER_CAPTURE_DIR
```

Inspect every updated PNG before finalizing UI changes.

## Release Discipline

- Keep `dotnet build -c Release` at **0 warnings, 0 errors**.
- Keep `dotnet test -c Release` at **100% passing**.
- `publish/` and `release/MouseClickRecorder/` are gitignored runtime folders. Do not commit binaries, zips, logs, `config.json`, or `*.db` files.
