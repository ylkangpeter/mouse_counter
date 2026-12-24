# Mouse Counter (MouseClickRecorder v2)

A lightweight, high-performance Windows desktop keyboard and mouse click counter, completely rewritten from scratch on **.NET 8 WinForms** with a modern Fluent-inspired UI, zero-overhead input hooks, and WAL-mode SQLite persistence.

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

- **Ultra-low overhead input hooks**: Dedicated background thread (`WH_KEYBOARD_LL` / `WH_MOUSE_LL`) with zero I/O, zero allocations, and zero mouse-move processing on the hook path.
- **Accurate physical key counting**: Suppresses OS auto-repeat while a key is held down, recovers from lost `WM_KEYUP` events after timeout, and resets pressed-key states on Windows session lock/unlock.
- **Modern custom-drawn WinForms UI**:
  - Per-Monitor V2 High-DPI rendering with `Segoe UI Variable Text` / `Segoe UI` typography
  - **Dark / Light / Follow System** themes with native Windows 10/11 DWM title bar chrome
  - **Live bilingual switching**: English / 简体中文
  - **Overview tab**: Today & All-time KPI cards with subtle accent glow + smooth monotone cubic spline **Activity Trend** chart (`7D` / `30D` / `1Y` / `All`, `Daily` / `Weekly` sum aggregation, peak & average insights, series toggles, interactive crosshair & tooltip)
  - **History tab**: Rounded search bar, numeric column sorting, live today row highlight, and one-click CSV export
  - **Keys tab**: Virtualized custom-drawn key distribution list with canonical key names, keycap badges, Top 3 pill ranks, gradient bars, press counts, and share percentages
- **Safe, fast persistence**: `Microsoft.Data.Sqlite` in **WAL mode** with atomic batched transactions, exact `Historical + Today` midnight rollover, failed-batch recovery, and clean checkpoint on exit.
- **Historical data import**: Supports importing legacy **`mouse_clicker.txt` / `.csv`** files (mapping keyboard presses to `Home`) AND merging existing **`mouse_clicker.db`** SQLite databases (skipping duplicate dates cleanly).
- **System tray & single-instance**: Lazy dashboard creation when starting minimized, live today counts in the tray menu, single-instance activation guard, Windows startup toggle, and clean ordered shutdown flush.

## Architecture

```text
MouseClickRecorder.sln
├── src/MouseClickRecorder/
│   ├── Program.cs                        # Single-instance guard + High-DPI startup
│   ├── Core/                             # Pure domain logic (zero UI/DB coupling)
│   │   ├── Models.cs
│   │   ├── KeyNameResolver.cs
│   │   ├── CounterEngine.cs              # Thread-safe counters, rollover, flush batches
│   │   ├── ChartAggregator.cs            # Daily gap-fill & ISO-week SUM aggregation
│   │   └── CsvHistoryService.cs          # Legacy CSV parser & exporter
│   ├── Infrastructure/
│   │   ├── AppLogger.cs                  # Rotating thread-safe file logger
│   │   ├── SettingsStore.cs              # Atomic config.json persistence
│   │   ├── SqliteStatsRepository.cs      # WAL SQLite repo (legacy schema + .db/.csv import)
│   │   ├── GlobalInputHookService.cs     # Dedicated Win32 low-level hook thread
│   │   ├── PersistenceWorker.cs          # Periodic + threshold background writer
│   │   ├── StartupManager.cs             # HKCU Run key management
│   │   └── SingleInstanceGuard.cs        # Mutex + activation event
│   └── UI/
│       ├── Localization.cs               # EN / 简体中文 dictionary
│       ├── Theme.cs                      # Dark / Light palettes + DWM chrome + vector icons
│       ├── TrayAppContext.cs             # Tray icon, lazy MainForm, shutdown lifecycle
│       ├── MainForm.cs                   # Header, navigation, tabs, status bar, actions
│       └── Controls/
│           ├── SegmentedNavControl.cs
│           ├── RoundedSearchBox.cs
│           ├── RoundedButton.cs
│           ├── KpiCardControl.cs
│           ├── TrendChartControl.cs
│           ├── DailyHistoryView.cs
│           └── KeyDistributionView.cs
├── tests/MouseClickRecorder.Tests/       # xUnit unit, integration & UI render tests
├── docs/screenshots/                     # Verified v2 UI captures
├── ico/mouse.ico                         # Application icon (embedded in exe)
├── build.ps1                             # Test, publish, and zip archive script
└── publish.ps1                           # Clean Release win-x64 publish script
```

## Data Compatibility

Stored alongside the executable:

- **`mouse_clicker.db`** — Exact same schema as v1:
  - `click_data (date TEXT PRIMARY KEY, keyboard_press INTEGER, mouse_left_click INTEGER, mouse_right_click INTEGER)`
  - `key_distribution (key_code INTEGER PRIMARY KEY, key_name TEXT, press_count INTEGER DEFAULT 0)`
- **`config.json`** — Reads legacy settings (`SyncInterval`, `SyncEventThreshold`, `MaxDaysToShow`) and persists UI preferences (`Theme`, `Language`, `StartMinimized`, `ChartRange`, `ChartGranularity`, `WindowWidth`, `WindowHeight`).
- **`log.txt`** — Rotating runtime log (rotates to `log.1.txt` at 2 MB).

## Build, Test & Publish

Requirements: Windows 10/11 and .NET 8 SDK / Desktop Runtime.

```powershell
# Build solution
dotnet build .\MouseClickRecorder.sln -c Release

# Run full test suite (including UI smoke test)
dotnet test .\MouseClickRecorder.sln -c Release

# Publish clean win-x64 build to .\publish
.\publish.ps1

# Test, publish, and create release archive
.\build.ps1
```

## License

See [LICENSE](LICENSE).
