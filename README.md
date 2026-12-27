# Mouse Counter (MouseClickRecorder Native)

A lightweight, portable, zero-runtime-dependency Windows desktop keyboard and mouse click counter written in **C++20 / Win32 x64** with a modern **Direct2D / DirectWrite** UI, dedicated low-level input hooks, and statically linked **SQLite 3** (WAL mode).

Produces a single standalone `MouseClickRecorder.exe` (~2.7 MB stripped MinGW Release) that imports only standard Windows inbox DLLs — no .NET, no CLR, no VC++ redistributable, and no sidecar DLLs.

Icon attribution: [freepik.com](https://www.freepik.com/)

## Preview

### Overview (Dark & Light)

![Overview Dark](docs/screenshots/overview-dark.png)

![Overview Light](docs/screenshots/overview-light.png)

### Bilingual Support (简体中文), History & Key Distribution

![Overview Chinese Dark](docs/screenshots/overview-zh-dark.png)

![History Dark](docs/screenshots/history-dark.png)

![Keys Dark](docs/screenshots/keys-dark.png)

## Features

- **Single portable executable**: Statically linked C++20 runtime, official SQLite 3.49.1 amalgamation, embedded `mouse.ico`, and Per-Monitor V2 DPI manifest.
- **Zero-overhead input hooks**: Dedicated `THREAD_PRIORITY_ABOVE_NORMAL` thread running `WH_KEYBOARD_LL` and `WH_MOUSE_LL`. Callbacks perform zero I/O, zero heap allocations, zero UI calls, and completely ignore `WM_MOUSEMOVE`.
- **Accurate physical key counting**: Suppresses OS auto-repeat while a key is held down, recovers from lost `WM_KEYUP` events after timeout, and resets pressed-key states on Windows session lock/unlock/disconnect (`WM_WTSSESSION_CHANGE`).
- **Modern custom-drawn Direct2D / DirectWrite UI**:
  - Per-Monitor V2 High-DPI rendering with `Segoe UI Variable Text` / `Segoe UI` typography (automatic CJK/symbol fallback)
  - **Dark / Light / Follow System** themes with native Windows 10/11 DWM title bar chrome
  - **Live bilingual switching**: English / 简体中文
  - **Overview tab**: Today & All-time KPI cards with subtle accent glow + smooth Fritsch-Carlson monotone cubic spline **Activity Trend** chart (`7D` / `30D` / `1Y` / `All`, `Daily` / `Weekly` ISO-week SUM aggregation with gap filling, peak & average insights, series toggle chips, interactive crosshair & tooltip)
  - **History tab**: Rounded search bar (native borderless `EDIT` with IME support), clickable numeric/date sorting with chevron, live today row highlight, custom slim rounded scrollbar, and one-click CSV export
  - **Keys tab**: Virtualized custom-drawn key distribution list with canonical key names, keycap badges, Top 3 pill ranks, horizontal gradient bars, press counts, share percentages, search filtering, and custom slim rounded scrollbar
- **Safe, fast persistence**: Statically linked SQLite in **WAL mode** (`synchronous = NORMAL`, `busy_timeout = 5000`), `BEGIN IMMEDIATE` transactions with busy/locked retry, 64-bit integer counts, exact `Historical + Today` midnight rollover, failed-batch recovery, and `wal_checkpoint(TRUNCATE)` on clean exit.
- **Historical data import**: Imports legacy **`mouse_clicker.txt` / `.csv`** files (mapping keyboard presses to `Home` VK `0x24`) and merges existing **`mouse_clicker.db`** SQLite databases (skipping duplicate dates cleanly and rejecting self-import).
- **System tray & single-instance**: Lazy dashboard creation when starting minimized, live today counts in the tray menu, `TaskbarCreated` tray recovery, v2-compatible single-instance mutex/event names (`Local\MouseClickRecorder_SingleInstance_v2`, `Local\MouseClickRecorder_Activate_v2`), Windows startup toggle, `WM_ENDSESSION` flush, and strict ordered shutdown.

## Architecture

```text
CMakeLists.txt
cmake/toolchains/mingw-w64-x86_64.cmake
src/
├── main.cpp                          # Single-instance guard, COM, Per-Monitor V2 DPI startup
├── resources/
│   ├── resource.h
│   ├── app.rc.in                     # Embedded icon, manifest, and VERSIONINFO
│   └── app.manifest                  # PerMonitorV2 DPI + Common Controls v6 + UTF-8
├── core/                             # Pure C++20 domain logic (zero UI/SQLite coupling)
│   ├── models.h                      # Date/ISO-week math, models, AppSettings
│   ├── utf8.h                        # Win32 UTF-8/UTF-16 & module path helpers
│   ├── key_name_resolver.{h,cpp}     # Canonical VK names & keycap badges
│   ├── counter_engine.{h,cpp}        # Lock-minimal, zero-alloc hot path counters & rollover
│   ├── chart_aggregator.{h,cpp}      # Daily gap-fill & ISO-week SUM aggregation
│   ├── csv_history_service.{h,cpp}   # Legacy CSV parser & exporter
│   └── json_settings.{h,cpp}         # Dependency-free RFC-8259 config.json parser/writer
├── infra/                            # OS & I/O adapters
│   ├── app_logger.{h,cpp}            # Rotating thread-safe file logger (2 MB)
│   ├── settings_store.{h,cpp}        # Atomic config.json persistence
│   ├── sqlite_stats_repository.{h,cpp} # Static SQLite3 WAL repo + retries + CSV/DB import
│   ├── persistence_worker.{h,cpp}    # Win32 event-driven background writer
│   ├── global_input_hook_service.{h,cpp} # Dedicated LL hook thread + WTS session reset
│   ├── startup_manager.{h,cpp}       # HKCU Run key management
│   └── single_instance_guard.{h,cpp} # v2-compatible mutex + activation event
└── ui/                               # Direct2D / DirectWrite / WIC UI
    ├── localization.{h,cpp}          # EN / 简体中文 dictionary & formatters
    ├── theme.{h,cpp}                 # Dark / Light / System palettes + DWM chrome
    ├── renderer.{h,cpp}              # Direct2D/DirectWrite/WIC renderer & vector icons
    ├── main_window.{h,cpp}           # Header, Overview/History/Keys views, custom scrollbars
    └── tray_controller.{h,cpp}       # Tray icon, context menu, lazy window, clean shutdown
tests/
├── test_harness.h                    # Lightweight zero-dependency test runner
├── test_main.cpp                     # CLI runner (--filter, --capture-dir, --capture-db)
├── test_core.cpp                     # Core domain, 64-bit, rollover, stress, chart, CSV, JSON
├── test_sqlite_infra.cpp             # WAL, retries, failed flush, CSV/DB import, single-instance
└── test_ui_smoke.cpp                 # Isolated Direct2D/DirectWrite smoke & PNG capture
ico/mouse.ico                         # Application icon (embedded in exe)
scripts/build-mingw.sh                # WSL MinGW-w64 cross-build & safe staging helper
build.ps1                             # Windows CMake/MSVC (/MT) build, test, stage & zip
publish.ps1                           # Windows CMake/MSVC (/MT) safe staging to .\publish-native
```

## Data Compatibility

Stored alongside the executable (never overwritten by build or staging scripts):

- **`mouse_clicker.db`** — Exact same schema as v1/v2:
  - `click_data (date TEXT PRIMARY KEY, keyboard_press INTEGER, mouse_left_click INTEGER, mouse_right_click INTEGER)`
  - `key_distribution (key_code INTEGER PRIMARY KEY, key_name TEXT, press_count INTEGER DEFAULT 0)`
- **`config.json`** — Reads v2 settings case-insensitively (`SyncInterval`, `SyncEventThreshold`, `MaxDaysToShow`, `Theme`, `Language`, `StartMinimized`, `ChartRange`, `ChartGranularity`, `WindowWidth`, `WindowHeight`).
- **`log.txt`** — Rotating runtime log (rotates to `log.1.txt` at 2 MB).

### Upgrading from v2

Exit v2 from the tray and wait for the process to finish so SQLite can checkpoint. Back up the application folder. Replace only `MouseClickRecorder.exe` in that folder with the file from `publish-native` to keep the data, preferences and startup path. The native app ignores the old managed DLLs. A separate empty folder starts a new database. Both versions share the same instance guard, so starting the native EXE while v2 runs activates v2.

## Build, Test & Publish

The SQLite 3.49.1 amalgamation is pinned by URL and SHA-256 hash (`6cebd1d8403fc58c30e93939b246f3e6e58d0765a5cd50546f16c00fd805d2c3`) in `CMakeLists.txt`. Pass `-DSQLITE_AMALGAMATION_DIR=<path>` to build offline from a pre-extracted copy or pass `-DSQLITE_AMALGAMATION_ZIP=<path>` to verify a local archive.

### Windows (CMake + MSVC `/MT`, x64)

```powershell
# Build, test, safely stage to .\publish-native, and zip to .\release-native
.\build.ps1

# Build and safely stage only (preserves existing DB/config)
.\publish.ps1

# Direct CMake commands
cmake -S . -B build\msvc -A x64
cmake --build build\msvc --config Release --parallel
ctest --test-dir build\msvc -C Release --output-on-failure
```

### WSL / Linux (MinGW-w64 x86_64 static cross-compile)

```bash
# Ensure cmake, ninja, and x86_64-w64-mingw32-* tools are on PATH
./scripts/build-mingw.sh Release publish-native

# Run native tests on Windows via PowerShell (always redirect stdin)
/mnt/c/Windows/System32/WindowsPowerShell/v1.0/powershell.exe -NoProfile -Command 'Set-Location "D:\path\to\repo"; .\build\mingw-release\MouseClickRecorderTests.exe --capture-dir ".\build\screenshots-native"; exit $LASTEXITCODE' </dev/null
```

## License

See [LICENSE](LICENSE).
