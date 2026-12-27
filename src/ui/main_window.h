#pragma once

#include "core/counter_engine.h"
#include "core/models.h"
#include "infra/persistence_worker.h"
#include "infra/settings_store.h"
#include "infra/sqlite_stats_repository.h"
#include "infra/startup_manager.h"
#include "ui/localization.h"
#include "ui/renderer.h"
#include "ui/theme.h"

#include <windows.h>

#include <functional>
#include <string>
#include <vector>

namespace mcr::ui {

enum class HistorySortColumn {
    Date = 0,
    Keyboard = 1,
    Left = 2,
    Right = 3,
    Total = 4
};

class MainWindow {
public:
    MainWindow(
        core::CounterEngine& engine,
        infra::SqliteStatsRepository& repository,
        infra::PersistenceWorker& persistence,
        infra::SettingsStore& settings,
        infra::StartupManager& startupManager,
        HICON appIcon,
        bool allowDialogs = true,
        bool allowShellLaunch = true);
    ~MainWindow();

    MainWindow(const MainWindow&) = delete;
    MainWindow& operator=(const MainWindow&) = delete;

    bool Create(bool showNow = true, bool offscreen = false);
    void Show(int tabIndex = -1);
    void Hide();
    void Close();
    void AllowExit() noexcept { allowExit_ = true; }
    HWND Handle() const noexcept { return hwnd_; }
    bool IsVisible() const noexcept;

    void ShowTab(int index);
    void SetChartView(core::ChartRange range, core::ChartGranularity granularity);
    void SetSeriesVisibility(bool kb, bool left, bool right);
    void SetThemeMode(ThemeMode mode, bool persist = true);
    void SetLanguage(AppLanguage lang, bool persist = true);
    void SetSearchText(const std::wstring& text);
    void SortHistoryBy(HistorySortColumn column, bool ascending);
    void SetHistoryScroll(float offsetDip);
    void SetKeysScroll(float offsetDip);
    void SimulateChartHover(int pointIndex);
    void TriggerImportDialog();
    core::ImportResult ImportFile(const std::wstring& selectedPath, bool* outIsSqlite = nullptr);
    void TriggerExportDialog();
    void ReloadAllDataFromDb();
    void NotifySystemThemeChanged();

    // Crisp offscreen Direct2D -> WIC PNG screenshot capture (works headless/offscreen).
    bool RenderToPng(const std::wstring& filePath, UINT pixelWidth = 1040, UINT pixelHeight = 700, float dpi = 96.0f);

    // Hit-test helpers exposed for smoke verification.
    int ActiveTab() const noexcept { return activeTab_; }
    size_t FilteredHistoryCount() const noexcept { return filteredHistory_.size(); }
    size_t FilteredKeysCount() const noexcept { return filteredKeys_.size(); }
    size_t ChartPointCount() const noexcept { return chartPoints_.size(); }

    void SetOnWindowShownOrHidden(std::function<void()> cb) { onVisibilityChanged_ = std::move(cb); }

private:
    enum class HitId {
        None,
        NavOverview,
        NavHistory,
        NavKeys,
        LangBtn,
        ThemeBtn,
        ActionsBtn,
        KpiKb,
        KpiLeft,
        KpiRight,
        Range7D,
        Range30D,
        Range1Y,
        RangeAll,
        ModeDaily,
        ModeWeekly,
        ChipKb,
        ChipLeft,
        ChipRight,
        ChartPlot,
        SearchBox,
        SearchClear,
        ExportBtn,
        HistColDate,
        HistColKb,
        HistColLeft,
        HistColRight,
        HistColTotal,
        HistScrollThumb,
        HistScrollTrack,
        KeysScrollThumb,
        KeysScrollTrack
    };

    struct HitRegion {
        HitId id = HitId::None;
        D2D1_RECT_F rect{};
    };

    struct Layout {
        float width = 1040.0f;
        float height = 700.0f;
        float headerH = 62.0f;
        float statusH = 30.0f;
        D2D1_RECT_F contentRect{};

        // Header
        D2D1_RECT_F logoRect{};
        D2D1_RECT_F titleRect{};
        D2D1_RECT_F livePillRect{};
        bool showLivePill = true;
        D2D1_RECT_F navTrackRect{};
        D2D1_RECT_F navItemRects[3]{};
        D2D1_RECT_F langBtnRect{};
        D2D1_RECT_F themeBtnRect{};
        D2D1_RECT_F actionsBtnRect{};

        // Overview
        D2D1_RECT_F kpiRects[3]{};
        D2D1_RECT_F chartCardRect{};
        D2D1_RECT_F chartTitleRect{};
        D2D1_RECT_F chartInsightRect{};
        bool showChartInsight = false;
        D2D1_RECT_F rangeTrackRect{};
        D2D1_RECT_F rangeItemRects[4]{};
        D2D1_RECT_F modeTrackRect{};
        D2D1_RECT_F modeItemRects[2]{};
        D2D1_RECT_F chipRects[3]{};
        D2D1_RECT_F plotRect{};

        // History / Keys toolbar
        D2D1_RECT_F searchRect{};
        D2D1_RECT_F searchClearRect{};
        D2D1_RECT_F summaryRect{};
        D2D1_RECT_F exportBtnRect{};
        D2D1_RECT_F tableCardRect{};
        float tableHeaderH = 38.0f;
        float histRowH = 35.0f;
        float keyRowH = 46.0f;

        // History columns
        D2D1_RECT_F histColRects[5]{};

        // Scrollbars
        bool histScrollVisible = false;
        D2D1_RECT_F histScrollTrack{};
        D2D1_RECT_F histScrollThumb{};
        float histMaxScroll = 0.0f;

        bool keysScrollVisible = false;
        D2D1_RECT_F keysScrollTrack{};
        D2D1_RECT_F keysScrollThumb{};
        float keysMaxScroll = 0.0f;
    };

    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK StaticEditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    void RegisterWindowClass();
    void CreateSearchEdit();
    void UpdateSearchEditBoundsAndVisibility();
    void UpdateEditColors();
    void SyncSearchTextFromEdit();

    float GetDpi() const noexcept;
    void ComputeLayout(Layout& layout);
    void RenderScene(const Layout& layout, const ThemePalette& palette);
    void RenderHeader(const Layout& layout, const ThemePalette& palette);
    void RenderOverview(const Layout& layout, const ThemePalette& palette);
    void RenderKpiCard(D2D1_RECT_F rect, int kind, const ThemePalette& palette, bool hovered);
    void RenderChartCard(const Layout& layout, const ThemePalette& palette);
    void RenderChartPlot(const Layout& layout, const ThemePalette& palette);
    void RenderChartTooltip(const Layout& layout, const ThemePalette& palette, int hoverIdx, int64_t yMax);
    void RenderHistoryTab(const Layout& layout, const ThemePalette& palette);
    void RenderKeysTab(const Layout& layout, const ThemePalette& palette);
    void RenderStatusBar(const Layout& layout, const ThemePalette& palette);
    void RenderScrollbar(D2D1_RECT_F track, D2D1_RECT_F thumb, const ThemePalette& palette, bool active);
    void RenderSearchBox(const Layout& layout, const ThemePalette& palette, std::wstring_view placeholder, std::wstring_view currentText);

    void Paint();
    void Invalidate();
    void OnLiveTick();
    void EnsureTodayInCache(const core::TotalsSnapshot& snap);
    void ApplySmartInitialRangeIfNeeded(const core::TotalsSnapshot& snap);
    void RebuildChart();
    void RebuildFilteredHistory();
    void RebuildFilteredKeys();
    void SaveWindowSizeIfNormal();
    void UpdateRefreshTimer();

    HitId HitTest(float dipX, float dipY, const Layout& layout) const;
    void HandleMouseMove(float dipX, float dipY);
    void HandleLeftButtonDown(float dipX, float dipY);
    void HandleLeftButtonUp();
    void HandleMouseWheel(short delta);
    void ShowActionsMenu();
    void ToggleStartup();
    void ToggleStartMinimized();
    void OpenDataFolder();
    void PostRedrawAndApplyTheme();
    void RefreshWindowTitle();

    static int64_t ComputeNiceCeiling(int64_t rawMax) noexcept;
    static std::wstring FormatLocalTimeHHMMSS(int64_t unixSecondsUtc);

    core::CounterEngine& engine_;
    infra::SqliteStatsRepository& repository_;
    infra::PersistenceWorker& persistence_;
    infra::SettingsStore& settings_;
    infra::StartupManager& startupManager_;
    HICON appIcon_ = nullptr;
    bool allowDialogs_ = true;
    bool allowShellLaunch_ = true;

    HWND hwnd_ = nullptr;
    HWND searchEdit_ = nullptr;
    WNDPROC origEditProc_ = nullptr;
    HBRUSH editBgBrush_ = nullptr;
    HFONT editFont_ = nullptr;
    bool editFocused_ = false;
    bool suppressEditNotify_ = false;

    D2DRenderer renderer_;
    const ThemePalette* palette_ = &ThemeManager::Dark();

    int activeTab_ = 0;
    core::ChartRange chartRange_ = core::ChartRange::Days30;
    core::ChartGranularity chartMode_ = core::ChartGranularity::Daily;
    bool showKb_ = true;
    bool showLeft_ = true;
    bool showRight_ = true;

    std::vector<core::DailyStats> cachedDailyRows_;
    std::vector<core::DailyStats> filteredHistory_;
    std::vector<core::KeyStat> allKeys_;
    std::vector<core::KeyStat> filteredKeys_;
    int64_t maxKeyCount_ = 1;
    std::vector<core::ChartPoint> chartPoints_;
    core::Date lastLoadedDate_{};
    core::TotalsSnapshot lastSnapshot_{};
    bool hasLastSnapshot_ = false;
    bool initialSmartRangeApplied_ = false;

    HistorySortColumn histSortCol_ = HistorySortColumn::Date;
    bool histSortAsc_ = false;
    std::wstring histSearchText_;
    std::wstring keysSearchText_;

    float histScrollOffset_ = 0.0f;
    float keysScrollOffset_ = 0.0f;
    int hoveredHistRow_ = -1;
    int hoveredKeyRow_ = -1;
    int hoverChartIndex_ = -1;
    HitId hoveredHit_ = HitId::None;

    bool draggingHistScroll_ = false;
    bool draggingKeysScroll_ = false;
    float dragStartMouseY_ = 0.0f;
    float dragStartScrollOffset_ = 0.0f;

    bool allowExit_ = false;
    bool trackingMouseLeave_ = false;
    Layout lastLayout_{};
    std::function<void()> onVisibilityChanged_;
};

} // namespace mcr::ui
