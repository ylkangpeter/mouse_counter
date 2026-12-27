#include "ui/main_window.h"

#include "core/chart_aggregator.h"
#include "core/key_name_resolver.h"
#include "core/utf8.h"
#include "resources/resource.h"

#include <commdlg.h>
#include <shellapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>

namespace mcr::ui {

namespace {

constexpr wchar_t kMainWindowClass[] = L"MouseClickRecorder_MainWindow_v3";
constexpr UINT_PTR kLiveTimerId = 1001;
constexpr UINT kLiveTimerIntervalMs = 500;

bool PointInRect(float x, float y, D2D1_RECT_F r) noexcept {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

std::wstring ToLowerCopy(std::wstring_view sv) {
    std::wstring out(sv);
    if (!out.empty()) {
        CharLowerBuffW(out.data(), static_cast<DWORD>(out.size()));
    }
    return out;
}

bool ContainsIgnoreCase(std::wstring_view haystack, std::wstring_view needle) {
    if (needle.empty()) return true;
    const std::wstring h = ToLowerCopy(haystack);
    const std::wstring n = ToLowerCopy(needle);
    return h.find(n) != std::wstring::npos;
}

std::wstring TrimWhitespace(std::wstring_view sv) {
    while (!sv.empty() && (sv.front() == L' ' || sv.front() == L'\t')) sv.remove_prefix(1);
    while (!sv.empty() && (sv.back() == L' ' || sv.back() == L'\t')) sv.remove_suffix(1);
    return std::wstring(sv);
}

bool HasNonAscii(std::wstring_view sv) noexcept {
    for (wchar_t ch : sv) {
        if (static_cast<unsigned>(ch) > 127u) return true;
    }
    return false;
}

} // namespace

MainWindow::MainWindow(
    core::CounterEngine& engine,
    infra::SqliteStatsRepository& repository,
    infra::PersistenceWorker& persistence,
    infra::SettingsStore& settings,
    infra::StartupManager& startupManager,
    HICON appIcon,
    bool allowDialogs,
    bool allowShellLaunch)
    : engine_(engine),
      repository_(repository),
      persistence_(persistence),
      settings_(settings),
      startupManager_(startupManager),
      appIcon_(appIcon),
      allowDialogs_(allowDialogs),
      allowShellLaunch_(allowShellLaunch) {
    core::TryParseChartRange(settings_.Current().chartRange, chartRange_);
    core::TryParseChartGranularity(settings_.Current().chartGranularity, chartMode_);
    palette_ = &ThemeManager::Current();
}

MainWindow::~MainWindow() {
    if (hwnd_) {
        KillTimer(hwnd_, kLiveTimerId);
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    if (editBgBrush_) {
        DeleteObject(editBgBrush_);
        editBgBrush_ = nullptr;
    }
    if (editFont_) {
        DeleteObject(editFont_);
        editFont_ = nullptr;
    }
}

void MainWindow::RegisterWindowClass() {
    static bool registered = false;
    if (registered) return;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &MainWindow::StaticWndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hIcon = appIcon_;
    wc.hIconSm = appIcon_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kMainWindowClass;
    RegisterClassExW(&wc);
    registered = true;
}

bool MainWindow::Create(bool showNow, bool offscreen) {
    if (hwnd_) return true;

    renderer_.InitializeFactories();
    RegisterWindowClass();

    const int initW = std::max(980, settings_.Current().windowWidth);
    const int initH = std::max(680, settings_.Current().windowHeight);

    int x = CW_USEDEFAULT;
    int y = CW_USEDEFAULT;
    DWORD exStyle = WS_EX_APPWINDOW;
    if (offscreen) {
        x = -32000;
        y = -32000;
        exStyle = WS_EX_TOOLWINDOW;
    } else {
        const int screenW = GetSystemMetrics(SM_CXSCREEN);
        const int screenH = GetSystemMetrics(SM_CYSCREEN);
        x = std::max(0, (screenW - initW) / 2);
        y = std::max(0, (screenH - initH) / 2);
    }

    hwnd_ = CreateWindowExW(
        exStyle,
        kMainWindowClass,
        Localization::T("AppTitle").c_str(),
        WS_OVERLAPPEDWINDOW,
        x, y, initW, initH,
        nullptr,
        nullptr,
        GetModuleHandleW(nullptr),
        this);
    if (!hwnd_) {
        return false;
    }

    CreateSearchEdit();
    palette_ = &ThemeManager::Current();
    ThemeManager::ApplyNativeWindowChrome(hwnd_, *palette_);
    UpdateEditColors();
    ReloadAllDataFromDb();

    if (showNow) {
        ShowWindow(hwnd_, offscreen ? SW_SHOWNOACTIVATE : SW_SHOWNORMAL);
        UpdateWindow(hwnd_);
        UpdateRefreshTimer();
    }
    return true;
}

void MainWindow::CreateSearchEdit() {
    if (!hwnd_ || searchEdit_) return;

    searchEdit_ = CreateWindowExW(
        0,
        L"EDIT",
        L"",
        WS_CHILD | ES_AUTOHSCROLL | ES_LEFT,
        0, 0, 100, 24,
        hwnd_,
        nullptr,
        GetModuleHandleW(nullptr),
        nullptr);
    if (!searchEdit_) return;

    SetWindowLongPtrW(searchEdit_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    origEditProc_ = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(searchEdit_, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&MainWindow::StaticEditProc)));

    const float dpi = GetDpi();
    const int fontH = -MulDiv(10, static_cast<int>(dpi), 72);
    editFont_ = CreateFontW(
        fontH, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS,
        renderer_.FontFamily().c_str());
    if (editFont_) {
        SendMessageW(searchEdit_, WM_SETFONT, reinterpret_cast<WPARAM>(editFont_), TRUE);
    }
    UpdateEditColors();
}

void MainWindow::UpdateEditColors() {
    if (editBgBrush_) {
        DeleteObject(editBgBrush_);
        editBgBrush_ = nullptr;
    }
    editBgBrush_ = CreateSolidBrush(palette_->surface.ToColorRef());
    if (searchEdit_) {
        InvalidateRect(searchEdit_, nullptr, TRUE);
    }
}

void MainWindow::UpdateSearchEditBoundsAndVisibility() {
    if (!searchEdit_ || !hwnd_) return;

    const bool onSearchTab = (activeTab_ == 1 || activeTab_ == 2);
    const std::wstring& curText = (activeTab_ == 1) ? histSearchText_ : keysSearchText_;
    const bool shouldShow = onSearchTab && (editFocused_ || !curText.empty());

    if (!shouldShow) {
        ShowWindow(searchEdit_, SW_HIDE);
        return;
    }

    const float scale = GetDpi() / 96.0f;
    const D2D1_RECT_F r = lastLayout_.searchRect;
    const int x = static_cast<int>(std::lround((r.left + 32.0f) * scale));
    const int w = std::max(20, static_cast<int>(std::lround((r.right - r.left - 60.0f) * scale)));
    const int h = std::max(18, static_cast<int>(std::lround(19.0f * scale)));
    const int y = static_cast<int>(std::lround((r.top + r.bottom) * 0.5f * scale)) - h / 2;

    SetWindowPos(searchEdit_, HWND_TOP, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void MainWindow::SyncSearchTextFromEdit() {
    if (!searchEdit_ || suppressEditNotify_) return;
    const int len = GetWindowTextLengthW(searchEdit_);
    std::wstring text(static_cast<size_t>(std::max(0, len)), L'\0');
    if (len > 0) {
        GetWindowTextW(searchEdit_, text.data(), len + 1);
    }

    if (activeTab_ == 1) {
        histSearchText_ = std::move(text);
        histScrollOffset_ = 0.0f;
        RebuildFilteredHistory();
    } else if (activeTab_ == 2) {
        keysSearchText_ = std::move(text);
        keysScrollOffset_ = 0.0f;
        RebuildFilteredKeys();
    }
    UpdateSearchEditBoundsAndVisibility();
    Invalidate();
}

float MainWindow::GetDpi() const noexcept {
    if (hwnd_) {
        const UINT dpi = GetDpiForWindow(hwnd_);
        if (dpi >= 24) return static_cast<float>(dpi);
    }
    return 96.0f;
}

bool MainWindow::IsVisible() const noexcept {
    return hwnd_ && IsWindowVisible(hwnd_);
}

void MainWindow::Show(int tabIndex) {
    if (!hwnd_) {
        Create(false, false);
    }
    if (tabIndex >= 0 && tabIndex <= 2) {
        ShowTab(tabIndex);
    }
    if (IsIconic(hwnd_)) {
        ShowWindow(hwnd_, SW_RESTORE);
    } else {
        ShowWindow(hwnd_, SW_SHOW);
    }
    SetForegroundWindow(hwnd_);
    BringWindowToTop(hwnd_);
    OnLiveTick();
    UpdateRefreshTimer();
    if (onVisibilityChanged_) onVisibilityChanged_();
}

void MainWindow::Hide() {
    if (!hwnd_) return;
    SaveWindowSizeIfNormal();
    KillTimer(hwnd_, kLiveTimerId);
    ShowWindow(hwnd_, SW_HIDE);
    if (onVisibilityChanged_) onVisibilityChanged_();
}

void MainWindow::Close() {
    allowExit_ = true;
    if (hwnd_) {
        KillTimer(hwnd_, kLiveTimerId);
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
}

void MainWindow::ShowTab(int index) {
    activeTab_ = std::clamp(index, 0, 2);
    hoverChartIndex_ = -1;
    hoveredHistRow_ = -1;
    hoveredKeyRow_ = -1;
    draggingHistScroll_ = false;
    draggingKeysScroll_ = false;

    if (searchEdit_) {
        suppressEditNotify_ = true;
        if (activeTab_ == 1) SetWindowTextW(searchEdit_, histSearchText_.c_str());
        else if (activeTab_ == 2) SetWindowTextW(searchEdit_, keysSearchText_.c_str());
        else SetWindowTextW(searchEdit_, L"");
        suppressEditNotify_ = false;
        editFocused_ = false;
    }

    if (activeTab_ == 2) {
        persistence_.FlushNow(false);
        allKeys_ = repository_.GetKeyDistribution();
        maxKeyCount_ = 1;
        for (const auto& k : allKeys_) maxKeyCount_ = std::max(maxKeyCount_, k.pressCount);
        RebuildFilteredKeys();
    } else if (activeTab_ == 1) {
        const core::TotalsSnapshot snap = engine_.GetSnapshot();
        EnsureTodayInCache(snap);
        RebuildFilteredHistory();
    } else {
        RebuildChart();
    }

    ComputeLayout(lastLayout_);
    UpdateSearchEditBoundsAndVisibility();
    Invalidate();
}

void MainWindow::SetChartView(core::ChartRange range, core::ChartGranularity granularity) {
    chartRange_ = range;
    chartMode_ = granularity;
    hoverChartIndex_ = -1;
    RebuildChart();
    Invalidate();
}

void MainWindow::SetSeriesVisibility(bool kb, bool left, bool right) {
    showKb_ = kb;
    showLeft_ = left;
    showRight_ = right;
    Invalidate();
}

void MainWindow::SetThemeMode(ThemeMode mode, bool persist) {
    ThemeManager::SetMode(mode);
    if (persist) {
        settings_.Current().theme = ThemeManager::ToConfigValue(mode);
        settings_.Save();
    }
    PostRedrawAndApplyTheme();
}

void MainWindow::SetLanguage(AppLanguage lang, bool persist) {
    Localization::SetLanguage(lang);
    if (persist) {
        settings_.Current().language = Localization::ToCode(lang);
        settings_.Save();
    }
    hasLastSnapshot_ = false;
    RefreshWindowTitle();
    ComputeLayout(lastLayout_);
    UpdateSearchEditBoundsAndVisibility();
    Invalidate();
}

void MainWindow::SetSearchText(const std::wstring& text) {
    if (activeTab_ == 1) {
        histSearchText_ = text;
        histScrollOffset_ = 0.0f;
        RebuildFilteredHistory();
    } else if (activeTab_ == 2) {
        keysSearchText_ = text;
        keysScrollOffset_ = 0.0f;
        RebuildFilteredKeys();
    }
    if (searchEdit_ && (activeTab_ == 1 || activeTab_ == 2)) {
        suppressEditNotify_ = true;
        SetWindowTextW(searchEdit_, text.c_str());
        suppressEditNotify_ = false;
    }
    UpdateSearchEditBoundsAndVisibility();
    Invalidate();
}

void MainWindow::SortHistoryBy(HistorySortColumn column, bool ascending) {
    histSortCol_ = column;
    histSortAsc_ = ascending;
    RebuildFilteredHistory();
    Invalidate();
}

void MainWindow::SetHistoryScroll(float offsetDip) {
    ComputeLayout(lastLayout_);
    histScrollOffset_ = std::clamp(offsetDip, 0.0f, lastLayout_.histMaxScroll);
    Invalidate();
}

void MainWindow::SetKeysScroll(float offsetDip) {
    ComputeLayout(lastLayout_);
    keysScrollOffset_ = std::clamp(offsetDip, 0.0f, lastLayout_.keysMaxScroll);
    Invalidate();
}

void MainWindow::SimulateChartHover(int pointIndex) {
    if (chartPoints_.empty() || pointIndex < 0) {
        hoverChartIndex_ = -1;
    } else {
        hoverChartIndex_ = std::clamp(pointIndex, 0, static_cast<int>(chartPoints_.size()) - 1);
    }
    Invalidate();
}

void MainWindow::NotifySystemThemeChanged() {
    if (ThemeManager::CurrentMode() == ThemeMode::System) {
        PostRedrawAndApplyTheme();
    }
}

void MainWindow::PostRedrawAndApplyTheme() {
    palette_ = &ThemeManager::Current();
    if (hwnd_) {
        ThemeManager::ApplyNativeWindowChrome(hwnd_, *palette_);
        UpdateEditColors();
        Invalidate();
    }
}

void MainWindow::RefreshWindowTitle() {
    if (hwnd_) {
        SetWindowTextW(hwnd_, Localization::T("AppTitle").c_str());
    }
}

void MainWindow::ReloadAllDataFromDb() {
    persistence_.FlushNow(false);
    const core::TotalsSnapshot snap = engine_.GetSnapshot();
    lastLoadedDate_ = snap.currentDate;
    std::vector<core::DailyStats> rows;
    if (repository_.TryGetAllDailyStats(rows)) {
        cachedDailyRows_ = std::move(rows);
    }
    EnsureTodayInCache(snap);
    ApplySmartInitialRangeIfNeeded(snap);

    allKeys_ = repository_.GetKeyDistribution();
    maxKeyCount_ = 1;
    for (const auto& k : allKeys_) maxKeyCount_ = std::max(maxKeyCount_, k.pressCount);

    RebuildFilteredHistory();
    RebuildFilteredKeys();
    RebuildChart();
    lastSnapshot_ = snap;
    hasLastSnapshot_ = true;
    ComputeLayout(lastLayout_);
    Invalidate();
}

void MainWindow::EnsureTodayInCache(const core::TotalsSnapshot& snap) {
    core::DailyStats todayStats{snap.currentDate, snap.todayKeyboard, snap.todayLeft, snap.todayRight};
    auto it = std::find_if(cachedDailyRows_.begin(), cachedDailyRows_.end(), [&](const core::DailyStats& d) {
        return d.date == snap.currentDate;
    });
    if (it != cachedDailyRows_.end()) {
        *it = todayStats;
    } else {
        cachedDailyRows_.insert(cachedDailyRows_.begin(), todayStats);
    }
}

void MainWindow::ApplySmartInitialRangeIfNeeded(const core::TotalsSnapshot& snap) {
    if (initialSmartRangeApplied_) return;
    initialSmartRangeApplied_ = true;

    const auto currentSeries = core::ChartAggregator::BuildSeries(cachedDailyRows_, snap.currentDate, chartRange_, chartMode_);
    int64_t windowActivity = 0;
    for (const auto& pt : currentSeries) {
        windowActivity += pt.keyboard + pt.leftClick + pt.rightClick;
    }

    bool hasHistory = false;
    core::Date earliest = snap.currentDate;
    for (const auto& row : cachedDailyRows_) {
        if (row.Total() > 0) {
            if (!hasHistory || row.date < earliest) earliest = row.date;
            hasHistory = true;
        }
    }

    if (windowActivity == 0 && hasHistory) {
        const int64_t spanDays = snap.currentDate.DayNumber() - earliest.DayNumber();
        chartRange_ = core::ChartRange::AllTime;
        chartMode_ = spanDays > 90 ? core::ChartGranularity::Weekly : core::ChartGranularity::Daily;
    }
}

void MainWindow::RebuildChart() {
    const core::TotalsSnapshot snap = engine_.GetSnapshot();
    chartPoints_ = core::ChartAggregator::BuildSeries(cachedDailyRows_, snap.currentDate, chartRange_, chartMode_);
    if (hoverChartIndex_ >= static_cast<int>(chartPoints_.size())) {
        hoverChartIndex_ = -1;
    }
}

void MainWindow::RebuildFilteredHistory() {
    const std::wstring filter = TrimWhitespace(histSearchText_);
    filteredHistory_.clear();
    filteredHistory_.reserve(cachedDailyRows_.size());
    for (const auto& row : cachedDailyRows_) {
        if (filter.empty() || ContainsIgnoreCase(core::Utf8ToWide(row.date.ToIsoString()), filter)) {
            filteredHistory_.push_back(row);
        }
    }

    std::sort(filteredHistory_.begin(), filteredHistory_.end(), [&](const core::DailyStats& a, const core::DailyStats& b) {
        int cmp = 0;
        switch (histSortCol_) {
            case HistorySortColumn::Date:
                cmp = (a.date < b.date) ? -1 : ((a.date > b.date) ? 1 : 0);
                break;
            case HistorySortColumn::Keyboard:
                cmp = (a.keyboardPress < b.keyboardPress) ? -1 : ((a.keyboardPress > b.keyboardPress) ? 1 : 0);
                break;
            case HistorySortColumn::Left:
                cmp = (a.mouseLeftClick < b.mouseLeftClick) ? -1 : ((a.mouseLeftClick > b.mouseLeftClick) ? 1 : 0);
                break;
            case HistorySortColumn::Right:
                cmp = (a.mouseRightClick < b.mouseRightClick) ? -1 : ((a.mouseRightClick > b.mouseRightClick) ? 1 : 0);
                break;
            case HistorySortColumn::Total: {
                const int64_t ta = a.Total();
                const int64_t tb = b.Total();
                cmp = (ta < tb) ? -1 : ((ta > tb) ? 1 : 0);
                break;
            }
        }
        if (cmp == 0) {
            return histSortAsc_ ? (a.date < b.date) : (a.date > b.date);
        }
        return histSortAsc_ ? (cmp < 0) : (cmp > 0);
    });
}

void MainWindow::RebuildFilteredKeys() {
    const std::wstring filter = TrimWhitespace(keysSearchText_);
    filteredKeys_.clear();
    filteredKeys_.reserve(allKeys_.size());
    for (const auto& stat : allKeys_) {
        if (filter.empty() || ContainsIgnoreCase(core::Utf8ToWide(stat.keyName), filter)) {
            filteredKeys_.push_back(stat);
        }
    }
}

void MainWindow::OnLiveTick() {
    const core::TotalsSnapshot snap = engine_.GetSnapshot();
    if (snap.currentDate != lastLoadedDate_) {
        persistence_.FlushNow(false);
        ReloadAllDataFromDb();
        return;
    }

    if (hasLastSnapshot_ && snap == lastSnapshot_) {
        return;
    }

    const bool countsChanged = !hasLastSnapshot_ ||
        snap.todayKeyboard != lastSnapshot_.todayKeyboard ||
        snap.todayLeft != lastSnapshot_.todayLeft ||
        snap.todayRight != lastSnapshot_.todayRight ||
        snap.totalKeyboard != lastSnapshot_.totalKeyboard ||
        snap.totalLeft != lastSnapshot_.totalLeft ||
        snap.totalRight != lastSnapshot_.totalRight;

    lastSnapshot_ = snap;
    hasLastSnapshot_ = true;

    if (countsChanged) {
        EnsureTodayInCache(snap);
        if (activeTab_ == 0) RebuildChart();
        else if (activeTab_ == 1) RebuildFilteredHistory();
    }
    Invalidate();
}

void MainWindow::UpdateRefreshTimer() {
    if (!hwnd_) return;
    if (IsWindowVisible(hwnd_) && !IsIconic(hwnd_)) {
        SetTimer(hwnd_, kLiveTimerId, kLiveTimerIntervalMs, nullptr);
    } else {
        KillTimer(hwnd_, kLiveTimerId);
    }
}

void MainWindow::SaveWindowSizeIfNormal() {
    if (!hwnd_) return;
    WINDOWPLACEMENT wp{};
    wp.length = sizeof(wp);
    if (GetWindowPlacement(hwnd_, &wp) && wp.showCmd == SW_SHOWNORMAL) {
        const int w = wp.rcNormalPosition.right - wp.rcNormalPosition.left;
        const int h = wp.rcNormalPosition.bottom - wp.rcNormalPosition.top;
        if (w >= 720 && h >= 520) {
            settings_.Current().windowWidth = w;
            settings_.Current().windowHeight = h;
            settings_.Save();
        }
    }
}

void MainWindow::Invalidate() {
    if (hwnd_) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::ComputeLayout(Layout& l) {
    RECT rc{};
    if (hwnd_) {
        GetClientRect(hwnd_, &rc);
    }
    const float scale = GetDpi() / 96.0f;
    if (rc.right > 0 && rc.bottom > 0 && (l.width <= 0.0f || hwnd_)) {
        l.width = static_cast<float>(rc.right - rc.left) / scale;
        l.height = static_cast<float>(rc.bottom - rc.top) / scale;
    }

    l.headerH = 62.0f;
    l.statusH = 30.0f;
    const float padX = 20.0f;

    // Header
    const float logoSize = 30.0f;
    l.logoRect = D2D1::RectF(padX, (l.headerH - logoSize) * 0.5f, padX + logoSize, (l.headerH + logoSize) * 0.5f);

    IDWriteTextFormat* titleFmt = renderer_.GetTextFormat(16.2f, DWRITE_FONT_WEIGHT_BOLD);
    const std::wstring appTitle = Localization::T("AppTitle");
    const float titleW = renderer_.MeasureText(appTitle, titleFmt, 300.0f).width + 4.0f;
    l.titleRect = D2D1::RectF(l.logoRect.right + 10.0f, 0.0f, l.logoRect.right + 10.0f + titleW, l.headerH);

    IDWriteTextFormat* pillFmt = renderer_.GetTextFormat(10.5f, DWRITE_FONT_WEIGHT_BOLD);
    const std::wstring liveTxt = Localization::T("Live");
    const float liveW = renderer_.MeasureText(liveTxt, pillFmt, 160.0f).width + 26.0f;
    l.livePillRect = D2D1::RectF(
        l.titleRect.right + 10.0f,
        (l.headerH - 22.0f) * 0.5f,
        l.titleRect.right + 10.0f + liveW,
        (l.headerH + 22.0f) * 0.5f);

    const float btnSize = 34.0f;
    const float btnY = (l.headerH - btnSize) * 0.5f;
    const float btnGap = 7.0f;
    l.actionsBtnRect = D2D1::RectF(l.width - padX - btnSize, btnY, l.width - padX, btnY + btnSize);
    l.themeBtnRect = D2D1::RectF(l.actionsBtnRect.left - btnGap - btnSize, btnY, l.actionsBtnRect.left - btnGap, btnY + btnSize);
    l.langBtnRect = D2D1::RectF(l.themeBtnRect.left - btnGap - 46.0f, btnY, l.themeBtnRect.left - btnGap, btnY + btnSize);

    // Centered segmented nav
    IDWriteTextFormat* navFmt = renderer_.GetTextFormat(12.2f, DWRITE_FONT_WEIGHT_BOLD);
    const std::wstring navLabels[3] = {
        Localization::T("NavOverview"),
        Localization::T("NavHistory"),
        Localization::T("NavKeys")
    };
    float cellW = 72.0f;
    for (int i = 0; i < 3; ++i) {
        const float w = renderer_.MeasureText(navLabels[i], navFmt, 180.0f).width + 30.0f;
        cellW = std::max(cellW, w);
    }
    const float navPad = 3.0f;
    const float navW = cellW * 3.0f + navPad * 2.0f;
    const float navH = 34.0f;
    const float leftLimit = l.livePillRect.right + 16.0f;
    const float rightLimit = l.langBtnRect.left - 16.0f;
    const float centeredX = (l.width - navW) * 0.5f;
    float navX = std::clamp(centeredX, leftLimit, std::max(leftLimit, rightLimit - navW));
    l.showLivePill = (navX + navW <= rightLimit + 2.0f);
    if (!l.showLivePill) {
        const float fallbackLeft = l.titleRect.right + 12.0f;
        navX = std::max(fallbackLeft, std::min(centeredX, rightLimit - navW));
    }
    l.navTrackRect = D2D1::RectF(navX, (l.headerH - navH) * 0.5f, navX + navW, (l.headerH + navH) * 0.5f);
    for (int i = 0; i < 3; ++i) {
        l.navItemRects[i] = D2D1::RectF(
            l.navTrackRect.left + navPad + static_cast<float>(i) * cellW,
            l.navTrackRect.top + navPad,
            l.navTrackRect.left + navPad + static_cast<float>(i + 1) * cellW,
            l.navTrackRect.bottom - navPad);
    }

    // Content area
    l.contentRect = D2D1::RectF(padX, l.headerH + 18.0f, l.width - padX, l.height - l.statusH - 16.0f);
    const float totalW = std::max(100.0f, l.contentRect.right - l.contentRect.left);
    const float totalH = std::max(160.0f, l.contentRect.bottom - l.contentRect.top);

    // Overview
    const float gap = 16.0f;
    const float cardH = 146.0f;
    const float cardW = std::max(140.0f, (totalW - gap * 2.0f) / 3.0f);
    l.kpiRects[0] = D2D1::RectF(l.contentRect.left, l.contentRect.top, l.contentRect.left + cardW, l.contentRect.top + cardH);
    l.kpiRects[1] = D2D1::RectF(l.kpiRects[0].right + gap, l.contentRect.top, l.kpiRects[0].right + gap + cardW, l.contentRect.top + cardH);
    l.kpiRects[2] = D2D1::RectF(l.kpiRects[1].right + gap, l.contentRect.top, l.contentRect.right, l.contentRect.top + cardH);

    const float chartTop = l.contentRect.top + cardH + gap;
    l.chartCardRect = D2D1::RectF(l.contentRect.left, chartTop, l.contentRect.right, l.contentRect.bottom);

    // Chart header controls
    const float cPadX = 20.0f;
    const float row1Y = l.chartCardRect.top + 14.0f;
    const float segH = 30.0f;
    IDWriteTextFormat* segFmt = renderer_.GetTextFormat(11.3f, DWRITE_FONT_WEIGHT_BOLD);

    const std::wstring modeLabels[2] = {Localization::T("ModeDaily"), Localization::T("ModeWeekly")};
    float modeCellW = 54.0f;
    for (int i = 0; i < 2; ++i) modeCellW = std::max(modeCellW, renderer_.MeasureText(modeLabels[i], segFmt, 120.0f).width + 22.0f);
    const float modeW = modeCellW * 2.0f + 6.0f;
    l.modeTrackRect = D2D1::RectF(l.chartCardRect.right - cPadX - modeW, row1Y, l.chartCardRect.right - cPadX, row1Y + segH);
    for (int i = 0; i < 2; ++i) {
        l.modeItemRects[i] = D2D1::RectF(
            l.modeTrackRect.left + 3.0f + static_cast<float>(i) * modeCellW,
            row1Y + 3.0f,
            l.modeTrackRect.left + 3.0f + static_cast<float>(i + 1) * modeCellW,
            row1Y + segH - 3.0f);
    }

    const std::wstring rangeLabels[4] = {
        Localization::T("Range7D"), Localization::T("Range30D"),
        Localization::T("Range1Y"), Localization::T("RangeAll")
    };
    float rangeCellW = 42.0f;
    for (int i = 0; i < 4; ++i) rangeCellW = std::max(rangeCellW, renderer_.MeasureText(rangeLabels[i], segFmt, 100.0f).width + 20.0f);
    const float rangeW = rangeCellW * 4.0f + 6.0f;
    l.rangeTrackRect = D2D1::RectF(l.modeTrackRect.left - 8.0f - rangeW, row1Y, l.modeTrackRect.left - 8.0f, row1Y + segH);
    for (int i = 0; i < 4; ++i) {
        l.rangeItemRects[i] = D2D1::RectF(
            l.rangeTrackRect.left + 3.0f + static_cast<float>(i) * rangeCellW,
            row1Y + 3.0f,
            l.rangeTrackRect.left + 3.0f + static_cast<float>(i + 1) * rangeCellW,
            row1Y + segH - 3.0f);
    }

    IDWriteTextFormat* cTitleFmt = renderer_.GetTextFormat(14.6f, DWRITE_FONT_WEIGHT_BOLD);
    const std::wstring cTitle = Localization::T("ChartTitle");
    const float cTitleW = renderer_.MeasureText(cTitle, cTitleFmt, 240.0f).width + 4.0f;
    l.chartTitleRect = D2D1::RectF(l.chartCardRect.left + cPadX, row1Y, l.chartCardRect.left + cPadX + cTitleW, row1Y + segH);
    l.chartInsightRect = D2D1::RectF(l.chartTitleRect.right + 12.0f, row1Y + 2.0f, l.rangeTrackRect.left - 12.0f, row1Y + segH);
    l.showChartInsight = (!chartPoints_.empty() && (l.chartInsightRect.right - l.chartInsightRect.left) > 90.0f);

    const float row2Y = row1Y + segH + 10.0f;
    const float chipH = 26.0f;
    const std::wstring chipLabels[3] = {
        Localization::T("CardKeyboard"), Localization::T("CardLeftClick"), Localization::T("CardRightClick")
    };
    IDWriteTextFormat* chipFmt = renderer_.GetTextFormat(11.2f, DWRITE_FONT_WEIGHT_BOLD);
    float chipX = l.chartCardRect.left + cPadX;
    for (int i = 0; i < 3; ++i) {
        const float cw = renderer_.MeasureText(chipLabels[i], chipFmt, 180.0f).width + 32.0f;
        l.chipRects[i] = D2D1::RectF(chipX, row2Y, chipX + cw, row2Y + chipH);
        chipX += cw + 8.0f;
    }

    const float plotTop = row2Y + chipH + 16.0f;
    l.plotRect = D2D1::RectF(
        l.chartCardRect.left + 60.0f,
        plotTop,
        l.chartCardRect.right - 26.0f,
        std::max(plotTop + 40.0f, l.chartCardRect.bottom - 38.0f));

    // History & Keys toolbar
    const float tbY = l.contentRect.top + 2.0f;
    const float tbH = 34.0f;
    l.searchRect = D2D1::RectF(l.contentRect.left, tbY, l.contentRect.left + 250.0f, tbY + tbH);
    l.searchClearRect = D2D1::RectF(l.searchRect.right - 26.0f, tbY + (tbH - 18.0f) * 0.5f, l.searchRect.right - 8.0f, tbY + (tbH + 18.0f) * 0.5f);
    l.exportBtnRect = D2D1::RectF(l.contentRect.right - 122.0f, tbY, l.contentRect.right, tbY + tbH);
    if (activeTab_ == 1) {
        l.summaryRect = D2D1::RectF(l.searchRect.right + 14.0f, tbY, l.exportBtnRect.left - 14.0f, tbY + tbH);
    } else {
        l.summaryRect = D2D1::RectF(l.searchRect.right + 14.0f, tbY, l.contentRect.right, tbY + tbH);
    }

    l.tableCardRect = D2D1::RectF(l.contentRect.left, tbY + tbH + 14.0f, l.contentRect.right, l.contentRect.bottom);
    l.tableHeaderH = 38.0f;
    l.histRowH = 35.0f;
    l.keyRowH = 46.0f;

    // History scrollbar + columns
    const float viewH = std::max(1.0f, (l.tableCardRect.bottom - l.tableCardRect.top) - l.tableHeaderH - 8.0f);
    const float histContentH = static_cast<float>(filteredHistory_.size()) * l.histRowH + 8.0f;
    l.histScrollVisible = histContentH > viewH;
    l.histMaxScroll = l.histScrollVisible ? (histContentH - viewH) : 0.0f;
    histScrollOffset_ = std::clamp(histScrollOffset_, 0.0f, l.histMaxScroll);

    const float sbWidth = 10.0f;
    l.histScrollTrack = D2D1::RectF(
        l.tableCardRect.right - sbWidth - 3.0f,
        l.tableCardRect.top + l.tableHeaderH + 4.0f,
        l.tableCardRect.right - 3.0f,
        l.tableCardRect.bottom - 4.0f);
    if (l.histScrollVisible) {
        const float trackH = std::max(20.0f, l.histScrollTrack.bottom - l.histScrollTrack.top);
        const float thumbH = std::max(28.0f, trackH * (viewH / histContentH));
        const float ratio = l.histMaxScroll > 0.0f ? (histScrollOffset_ / l.histMaxScroll) : 0.0f;
        const float thumbTop = l.histScrollTrack.top + ratio * (trackH - thumbH);
        l.histScrollThumb = D2D1::RectF(l.histScrollTrack.left + 2.0f, thumbTop, l.histScrollTrack.right - 2.0f, thumbTop + thumbH);
    }

    const float histUsableW = (l.tableCardRect.right - l.tableCardRect.left) - (l.histScrollVisible ? 16.0f : 0.0f);
    const float weights[5] = {0.22f, 0.20f, 0.20f, 0.20f, 0.18f};
    float colX = l.tableCardRect.left;
    for (int i = 0; i < 5; ++i) {
        const float cw = (i == 4) ? (l.tableCardRect.left + histUsableW - colX) : (histUsableW * weights[i]);
        l.histColRects[i] = D2D1::RectF(colX, l.tableCardRect.top, colX + cw, l.tableCardRect.top + l.tableHeaderH);
        colX += cw;
    }

    // Keys scrollbar
    const float keysContentH = static_cast<float>(filteredKeys_.size()) * l.keyRowH + 8.0f;
    l.keysScrollVisible = keysContentH > viewH;
    l.keysMaxScroll = l.keysScrollVisible ? (keysContentH - viewH) : 0.0f;
    keysScrollOffset_ = std::clamp(keysScrollOffset_, 0.0f, l.keysMaxScroll);

    l.keysScrollTrack = l.histScrollTrack;
    if (l.keysScrollVisible) {
        const float trackH = std::max(20.0f, l.keysScrollTrack.bottom - l.keysScrollTrack.top);
        const float thumbH = std::max(28.0f, trackH * (viewH / keysContentH));
        const float ratio = l.keysMaxScroll > 0.0f ? (keysScrollOffset_ / l.keysMaxScroll) : 0.0f;
        const float thumbTop = l.keysScrollTrack.top + ratio * (trackH - thumbH);
        l.keysScrollThumb = D2D1::RectF(l.keysScrollTrack.left + 2.0f, thumbTop, l.keysScrollTrack.right - 2.0f, thumbTop + thumbH);
    }

    // Ensure unused warning doesn't trigger
    (void)totalH;
}

void MainWindow::Paint() {
    if (!hwnd_) return;
    PAINTSTRUCT ps{};
    BeginPaint(hwnd_, &ps);

    RECT rc{};
    GetClientRect(hwnd_, &rc);
    const UINT pw = static_cast<UINT>(std::max<LONG>(1, rc.right - rc.left));
    const UINT ph = static_cast<UINT>(std::max<LONG>(1, rc.bottom - rc.top));
    const float dpi = GetDpi();

    if (renderer_.BeginDrawHwnd(hwnd_, pw, ph, dpi)) {
        lastLayout_.width = static_cast<float>(pw) / (dpi / 96.0f);
        lastLayout_.height = static_cast<float>(ph) / (dpi / 96.0f);
        ComputeLayout(lastLayout_);
        RenderScene(lastLayout_, *palette_);
        renderer_.EndDraw();
    }

    EndPaint(hwnd_, &ps);
}

bool MainWindow::RenderToPng(const std::wstring& filePath, UINT pixelWidth, UINT pixelHeight, float dpi) {
    if (!renderer_.BeginDrawOffscreen(pixelWidth, pixelHeight, dpi)) {
        return false;
    }
    Layout shotLayout{};
    shotLayout.width = static_cast<float>(pixelWidth) / (dpi / 96.0f);
    shotLayout.height = static_cast<float>(pixelHeight) / (dpi / 96.0f);
    // Compute layout using explicit dimensions rather than hwnd client rect.
    const float savedW = shotLayout.width;
    const float savedH = shotLayout.height;
    HWND savedHwnd = hwnd_;
    hwnd_ = nullptr; // Temporarily force explicit dimensions in ComputeLayout.
    shotLayout.width = savedW;
    shotLayout.height = savedH;
    ComputeLayout(shotLayout);
    hwnd_ = savedHwnd;

    RenderScene(shotLayout, *palette_);
    return renderer_.EndDrawAndSavePng(filePath);
}

void MainWindow::RenderScene(const Layout& l, const ThemePalette& p) {
    renderer_.Target()->Clear(p.background.ToD2D());
    RenderHeader(l, p);
    if (activeTab_ == 0) {
        RenderOverview(l, p);
    } else if (activeTab_ == 1) {
        RenderHistoryTab(l, p);
    } else {
        RenderKeysTab(l, p);
    }
    RenderStatusBar(l, p);
}

void MainWindow::RenderHeader(const Layout& l, const ThemePalette& p) {
    renderer_.FillRect(D2D1::RectF(0.0f, 0.0f, l.width, l.headerH), p.headerBackground);
    renderer_.DrawLine(D2D1::Point2F(0.0f, l.headerH - 0.5f), D2D1::Point2F(l.width, l.headerH - 0.5f), p.border, 1.0f);

    // Brand logo badge
    renderer_.FillLinearGradientRoundedRect(
        l.logoRect,
        9.0f,
        p.accentKeyboard,
        p.accentLeft,
        D2D1::Point2F(l.logoRect.left, l.logoRect.top),
        D2D1::Point2F(l.logoRect.right, l.logoRect.bottom));
    renderer_.DrawMouseButtonIcon(
        D2D1::RectF(l.logoRect.left + 6.5f, l.logoRect.top + 6.5f, l.logoRect.right - 6.5f, l.logoRect.bottom - 6.5f),
        ColorRgba{255, 255, 255},
        true);

    // Title
    renderer_.DrawText(
        Localization::T("AppTitle"),
        renderer_.GetTextFormat(16.2f, DWRITE_FONT_WEIGHT_BOLD),
        l.titleRect,
        p.textPrimary,
        false);

    // Live pill
    if (l.showLivePill) {
        const float r = (l.livePillRect.bottom - l.livePillRect.top) * 0.5f;
        renderer_.FillRoundedRect(l.livePillRect, r, p.liveDot.WithAlpha(p.isDark ? 34 : 22));
        renderer_.DrawRoundedRect(l.livePillRect, r, p.liveDot.WithAlpha(90), 1.0f);

        const float dotCx = l.livePillRect.left + 12.0f;
        const float dotCy = (l.livePillRect.top + l.livePillRect.bottom) * 0.5f;
        renderer_.FillEllipse(dotCx, dotCy, 5.2f, 5.2f, p.liveDot.WithAlpha(65));
        renderer_.FillEllipse(dotCx, dotCy, 3.2f, 3.2f, p.liveDot);

        renderer_.DrawText(
            Localization::T("Live"),
            renderer_.GetTextFormat(10.5f, DWRITE_FONT_WEIGHT_BOLD),
            D2D1::RectF(l.livePillRect.left + 20.0f, l.livePillRect.top, l.livePillRect.right - 6.0f, l.livePillRect.bottom),
            p.liveDot,
            false);
    }

    // Segmented navigation
    renderer_.FillRoundedRect(l.navTrackRect, 8.0f, p.surfaceAlt);
    renderer_.DrawRoundedRect(l.navTrackRect, 8.0f, p.border, 1.0f);
    const std::wstring navLabels[3] = {
        Localization::T("NavOverview"), Localization::T("NavHistory"), Localization::T("NavKeys")
    };
    const HitId navHits[3] = {HitId::NavOverview, HitId::NavHistory, HitId::NavKeys};
    for (int i = 0; i < 3; ++i) {
        const bool selected = (activeTab_ == i);
        const bool hovered = (hoveredHit_ == navHits[i]);
        if (selected) {
            renderer_.FillRoundedRect(l.navItemRects[i], 6.0f, p.isDark ? p.surfaceHover : p.surface);
            renderer_.DrawRoundedRect(l.navItemRects[i], 6.0f, p.isDark ? p.accentPrimary.WithAlpha(95) : p.border, 1.0f);
        } else if (hovered) {
            renderer_.FillRoundedRect(l.navItemRects[i], 6.0f, p.textSecondary.WithAlpha(35));
        }
        renderer_.DrawText(
            navLabels[i],
            renderer_.GetTextFormat(12.2f, selected ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER),
            l.navItemRects[i],
            selected ? p.textPrimary : p.textSecondary,
            false);
    }

    // Header right buttons
    auto drawHeaderBtn = [&](D2D1_RECT_F r, HitId id) {
        const bool hov = (hoveredHit_ == id);
        renderer_.FillRoundedRect(r, 8.0f, hov ? p.surfaceHover : p.surfaceAlt);
        renderer_.DrawRoundedRect(r, 8.0f, hov ? p.accentPrimary.WithAlpha(130) : p.border, 1.0f);
    };

    drawHeaderBtn(l.langBtnRect, HitId::LangBtn);
    renderer_.DrawText(
        Localization::T("LangSwitch"),
        renderer_.GetTextFormat(11.3f, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER),
        l.langBtnRect,
        p.textPrimary,
        false);

    drawHeaderBtn(l.themeBtnRect, HitId::ThemeBtn);
    const D2D1_RECT_F themeIconRect = D2D1::RectF(
        l.themeBtnRect.left + 9.0f, l.themeBtnRect.top + 9.0f,
        l.themeBtnRect.right - 9.0f, l.themeBtnRect.bottom - 9.0f);
    if (p.isDark) renderer_.DrawSunIcon(themeIconRect, p.textPrimary);
    else renderer_.DrawMoonIcon(themeIconRect, p.textPrimary);

    drawHeaderBtn(l.actionsBtnRect, HitId::ActionsBtn);
    const float cx = (l.actionsBtnRect.left + l.actionsBtnRect.right) * 0.5f;
    const float cy = (l.actionsBtnRect.top + l.actionsBtnRect.bottom) * 0.5f;
    renderer_.FillEllipse(cx - 6.0f, cy, 1.8f, 1.8f, p.textPrimary);
    renderer_.FillEllipse(cx, cy, 1.8f, 1.8f, p.textPrimary);
    renderer_.FillEllipse(cx + 6.0f, cy, 1.8f, 1.8f, p.textPrimary);
}

void MainWindow::RenderOverview(const Layout& l, const ThemePalette& p) {
    RenderKpiCard(l.kpiRects[0], 0, p, hoveredHit_ == HitId::KpiKb);
    RenderKpiCard(l.kpiRects[1], 1, p, hoveredHit_ == HitId::KpiLeft);
    RenderKpiCard(l.kpiRects[2], 2, p, hoveredHit_ == HitId::KpiRight);
    RenderChartCard(l, p);
}

void MainWindow::RenderKpiCard(D2D1_RECT_F card, int kind, const ThemePalette& p, bool hovered) {
    const core::TotalsSnapshot snap = engine_.GetSnapshot();
    const ColorRgba accent = (kind == 0) ? p.accentKeyboard : ((kind == 1) ? p.accentLeft : p.accentRight);
    const std::wstring title = (kind == 0) ? Localization::T("CardKeyboard")
                             : (kind == 1) ? Localization::T("CardLeftClick")
                                           : Localization::T("CardRightClick");
    const int64_t todayVal = (kind == 0) ? snap.todayKeyboard : ((kind == 1) ? snap.todayLeft : snap.todayRight);
    const int64_t totalVal = (kind == 0) ? snap.totalKeyboard : ((kind == 1) ? snap.totalLeft : snap.totalRight);

    renderer_.FillRoundedRect(card, 14.0f, p.surface);
    renderer_.FillVerticalGlowInRoundedRect(card, 14.0f, 48.0f, accent.WithAlpha(p.isDark ? 26 : 15));
    renderer_.DrawRoundedRect(
        card,
        14.0f,
        hovered ? accent.WithAlpha(p.isDark ? 125 : 145) : p.border,
        hovered ? 1.3f : 1.0f);

    // Left accent stripe
    renderer_.FillRoundedRect(
        D2D1::RectF(card.left + 1.5f, card.top + 18.0f, card.left + 5.0f, card.bottom - 18.0f),
        2.0f,
        accent);

    const float padX = 20.0f;
    const float padY = 16.0f;
    const D2D1_RECT_F badgeRect = D2D1::RectF(card.left + padX, card.top + padY, card.left + padX + 34.0f, card.top + padY + 34.0f);
    renderer_.FillRoundedRect(badgeRect, 10.0f, accent.WithAlpha(p.isDark ? 36 : 22));

    const D2D1_RECT_F iconRect = D2D1::RectF(badgeRect.left + 8.0f, badgeRect.top + 8.0f, badgeRect.right - 8.0f, badgeRect.bottom - 8.0f);
    if (kind == 0) renderer_.DrawKeyboardIcon(iconRect, accent);
    else renderer_.DrawMouseButtonIcon(iconRect, accent, kind == 1);

    // Today pill
    const std::wstring todayLbl = Localization::T("Today");
    IDWriteTextFormat* pillFmt = renderer_.GetTextFormat(10.4f, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
    const float pillW = renderer_.MeasureText(todayLbl, pillFmt, 120.0f).width + 16.0f;
    const float pillH = 22.0f;
    const D2D1_RECT_F pillRect = D2D1::RectF(
        card.right - padX - pillW,
        badgeRect.top + (34.0f - pillH) * 0.5f,
        card.right - padX,
        badgeRect.top + (34.0f + pillH) * 0.5f);
    renderer_.FillRoundedRect(pillRect, pillH * 0.5f, accent.WithAlpha(p.isDark ? 34 : 20));
    renderer_.DrawText(todayLbl, pillFmt, pillRect, accent, false);

    // Card title
    renderer_.DrawText(
        title,
        renderer_.GetTextFormat(13.3f, DWRITE_FONT_WEIGHT_BOLD),
        D2D1::RectF(badgeRect.right + 10.0f, badgeRect.top, pillRect.left - 8.0f, badgeRect.bottom),
        p.textSecondary,
        true);

    // Large today number
    renderer_.DrawText(
        Localization::FormatInt(todayVal),
        renderer_.GetTextFormat(34.5f, DWRITE_FONT_WEIGHT_BOLD),
        D2D1::RectF(card.left + padX, badgeRect.bottom + 6.0f, card.right - padX, badgeRect.bottom + 52.0f),
        p.textPrimary,
        true);

    // Divider
    const float divY = card.bottom - 36.0f;
    renderer_.DrawLine(D2D1::Point2F(card.left + padX, divY), D2D1::Point2F(card.right - padX, divY), p.gridLine, 1.0f);

    // Footer
    const float midX = (card.left + card.right) * 0.5f;
    renderer_.DrawText(
        Localization::T("AllTime"),
        renderer_.GetTextFormat(11.7f, DWRITE_FONT_WEIGHT_NORMAL),
        D2D1::RectF(card.left + padX, divY, midX, card.bottom - 2.0f),
        p.textMuted,
        false);
    renderer_.DrawText(
        Localization::FormatInt(totalVal),
        renderer_.GetTextFormat(12.0f, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_TRAILING),
        D2D1::RectF(midX - 20.0f, divY, card.right - padX, card.bottom - 2.0f),
        p.textSecondary,
        false);
}

void MainWindow::RenderChartCard(const Layout& l, const ThemePalette& p) {
    renderer_.FillRoundedRect(l.chartCardRect, 14.0f, p.surface);
    renderer_.DrawRoundedRect(l.chartCardRect, 14.0f, p.border, 1.0f);

    renderer_.DrawText(
        Localization::T("ChartTitle"),
        renderer_.GetTextFormat(14.6f, DWRITE_FONT_WEIGHT_BOLD),
        l.chartTitleRect,
        p.textPrimary,
        false);

    if (l.showChartInsight && !chartPoints_.empty()) {
        int64_t peak = 0;
        int64_t sum = 0;
        for (const auto& pt : chartPoints_) {
            const int64_t total = pt.keyboard + pt.leftClick + pt.rightClick;
            peak = std::max(peak, total);
            sum += total;
        }
        const int64_t avg = sum / static_cast<int64_t>(chartPoints_.size());
        renderer_.DrawText(
            Localization::ChartInsight(chartMode_ == core::ChartGranularity::Weekly, peak, avg),
            renderer_.GetTextFormat(11.5f, DWRITE_FONT_WEIGHT_NORMAL),
            l.chartInsightRect,
            p.textMuted,
            true);
    }

    // Range segmented control
    renderer_.FillRoundedRect(l.rangeTrackRect, 7.0f, p.surfaceAlt);
    renderer_.DrawRoundedRect(l.rangeTrackRect, 7.0f, p.border, 1.0f);
    const std::wstring rangeLabels[4] = {
        Localization::T("Range7D"), Localization::T("Range30D"),
        Localization::T("Range1Y"), Localization::T("RangeAll")
    };
    const HitId rangeHits[4] = {HitId::Range7D, HitId::Range30D, HitId::Range1Y, HitId::RangeAll};
    for (int i = 0; i < 4; ++i) {
        const bool sel = (static_cast<int>(chartRange_) == i);
        const bool hov = (hoveredHit_ == rangeHits[i]);
        if (sel) {
            renderer_.FillRoundedRect(l.rangeItemRects[i], 5.0f, p.isDark ? p.surfaceHover : p.surface);
            renderer_.DrawRoundedRect(l.rangeItemRects[i], 5.0f, p.isDark ? p.accentPrimary.WithAlpha(90) : p.border, 1.0f);
        } else if (hov) {
            renderer_.FillRoundedRect(l.rangeItemRects[i], 5.0f, p.textSecondary.WithAlpha(35));
        }
        renderer_.DrawText(
            rangeLabels[i],
            renderer_.GetTextFormat(11.3f, sel ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER),
            l.rangeItemRects[i],
            sel ? p.textPrimary : p.textSecondary,
            false);
    }

    // Mode segmented control
    renderer_.FillRoundedRect(l.modeTrackRect, 7.0f, p.surfaceAlt);
    renderer_.DrawRoundedRect(l.modeTrackRect, 7.0f, p.border, 1.0f);
    const std::wstring modeLabels[2] = {Localization::T("ModeDaily"), Localization::T("ModeWeekly")};
    const HitId modeHits[2] = {HitId::ModeDaily, HitId::ModeWeekly};
    for (int i = 0; i < 2; ++i) {
        const bool sel = ((chartMode_ == core::ChartGranularity::Weekly ? 1 : 0) == i);
        const bool hov = (hoveredHit_ == modeHits[i]);
        if (sel) {
            renderer_.FillRoundedRect(l.modeItemRects[i], 5.0f, p.isDark ? p.surfaceHover : p.surface);
            renderer_.DrawRoundedRect(l.modeItemRects[i], 5.0f, p.isDark ? p.accentPrimary.WithAlpha(90) : p.border, 1.0f);
        } else if (hov) {
            renderer_.FillRoundedRect(l.modeItemRects[i], 5.0f, p.textSecondary.WithAlpha(35));
        }
        renderer_.DrawText(
            modeLabels[i],
            renderer_.GetTextFormat(11.3f, sel ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER),
            l.modeItemRects[i],
            sel ? p.textPrimary : p.textSecondary,
            false);
    }

    // Series toggle chips
    const std::wstring chipLabels[3] = {
        Localization::T("CardKeyboard"), Localization::T("CardLeftClick"), Localization::T("CardRightClick")
    };
    const ColorRgba chipColors[3] = {p.accentKeyboard, p.accentLeft, p.accentRight};
    const bool chipChecked[3] = {showKb_, showLeft_, showRight_};
    const HitId chipHits[3] = {HitId::ChipKb, HitId::ChipLeft, HitId::ChipRight};
    for (int i = 0; i < 3; ++i) {
        const D2D1_RECT_F r = l.chipRects[i];
        const bool checked = chipChecked[i];
        const bool hov = (hoveredHit_ == chipHits[i]);
        const float rad = (r.bottom - r.top) * 0.5f;
        if (checked) {
            renderer_.FillRoundedRect(r, rad, chipColors[i].WithAlpha(p.isDark ? 34 : 20));
            renderer_.DrawRoundedRect(r, rad, chipColors[i].WithAlpha(115), 1.0f);
        } else {
            if (hov) renderer_.FillRoundedRect(r, rad, p.surfaceAlt);
            renderer_.DrawRoundedRect(r, rad, p.border, 1.0f);
        }
        renderer_.FillEllipse(r.left + 14.0f, (r.top + r.bottom) * 0.5f, 4.0f, 4.0f, checked ? chipColors[i] : p.textMuted);
        renderer_.DrawText(
            chipLabels[i],
            renderer_.GetTextFormat(11.2f, checked ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_NORMAL),
            D2D1::RectF(r.left + 23.0f, r.top, r.right - 6.0f, r.bottom),
            checked ? p.textPrimary : p.textMuted,
            false);
    }

    RenderChartPlot(l, p);
}

void MainWindow::RenderChartPlot(const Layout& l, const ThemePalette& p) {
    if (chartPoints_.empty() || (!showKb_ && !showLeft_ && !showRight_)) {
        renderer_.DrawText(
            Localization::T("ChartEmpty"),
            renderer_.GetTextFormat(13.5f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, true),
            l.plotRect,
            p.textMuted,
            false);
        return;
    }

    int64_t rawMax = 0;
    for (const auto& pt : chartPoints_) {
        if (showKb_) rawMax = std::max(rawMax, pt.keyboard);
        if (showLeft_) rawMax = std::max(rawMax, pt.leftClick);
        if (showRight_) rawMax = std::max(rawMax, pt.rightClick);
    }
    const int64_t yMax = ComputeNiceCeiling(rawMax);
    const float plotW = std::max(1.0f, l.plotRect.right - l.plotRect.left);
    const float plotH = std::max(1.0f, l.plotRect.bottom - l.plotRect.top);
    const size_t count = chartPoints_.size();

    auto getX = [&](size_t idx) -> float {
        if (count <= 1) return l.plotRect.left + plotW * 0.5f;
        return l.plotRect.left + (static_cast<float>(idx) / static_cast<float>(count - 1)) * plotW;
    };
    auto getY = [&](int64_t val) -> float {
        const float ratio = yMax > 0 ? std::clamp(static_cast<float>(val) / static_cast<float>(yMax), 0.0f, 1.0f) : 0.0f;
        return l.plotRect.bottom - ratio * plotH;
    };

    // Grid & Y labels
    IDWriteTextFormat* axisFmt = renderer_.GetTextFormat(10.8f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_TRAILING);
    constexpr int kTicks = 4;
    for (int i = 0; i <= kTicks; ++i) {
        const float ratio = static_cast<float>(i) / static_cast<float>(kTicks);
        const float y = l.plotRect.bottom - ratio * plotH;
        const int64_t val = static_cast<int64_t>(std::llround(static_cast<double>(yMax) * ratio));
        renderer_.DrawLine(D2D1::Point2F(l.plotRect.left, y), D2D1::Point2F(l.plotRect.right, y), p.gridLine, 1.0f, i > 0);
        renderer_.DrawText(
            Localization::FormatCompact(val),
            axisFmt,
            D2D1::RectF(l.chartCardRect.left + 4.0f, y - 10.0f, l.plotRect.left - 8.0f, y + 10.0f),
            p.textMuted,
            false);
    }

    // X labels
    IDWriteTextFormat* xFmt = renderer_.GetTextFormat(10.8f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    const int maxLabels = std::max(2, static_cast<int>(plotW / 82.0f));
    const size_t step = std::max<size_t>(1, static_cast<size_t>(std::ceil(static_cast<double>(count) / maxLabels)));
    size_t lastDrawn = 0;
    bool anyDrawn = false;
    for (size_t i = 0; i < count; i += step) {
        const float x = getX(i);
        renderer_.DrawText(
            core::Utf8ToWide(chartPoints_[i].label),
            xFmt,
            D2D1::RectF(x - 40.0f, l.plotRect.bottom + 8.0f, x + 40.0f, l.plotRect.bottom + 28.0f),
            p.textMuted,
            false);
        lastDrawn = i;
        anyDrawn = true;
    }
    if (count > 1 && (!anyDrawn || lastDrawn != count - 1)) {
        const float lastX = getX(count - 1);
        const float prevX = getX(lastDrawn);
        if (lastX - prevX >= 56.0f) {
            renderer_.DrawText(
                core::Utf8ToWide(chartPoints_.back().label),
                xFmt,
                D2D1::RectF(lastX - 40.0f, l.plotRect.bottom + 8.0f, lastX + 40.0f, l.plotRect.bottom + 28.0f),
                p.textMuted,
                false);
        }
    }

    const bool smooth = (count >= 3 && count <= 90);
    const float fillAlpha = p.isDark ? 0.19f : 0.13f;

    auto drawOneSeries = [&](bool visible, ColorRgba color, float width, int which) {
        if (!visible) return;
        std::vector<D2D1_POINT_2F> pts;
        pts.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            const int64_t v = (which == 0) ? chartPoints_[i].keyboard
                            : (which == 1) ? chartPoints_[i].leftClick
                                           : chartPoints_[i].rightClick;
            pts.push_back(D2D1::Point2F(getX(i), getY(v)));
        }
        renderer_.DrawSmoothSeries(pts, l.plotRect.bottom, color, width, fillAlpha, smooth);
        if (count <= 31) {
            const float r = std::max(2.6f, width * 1.15f);
            for (const auto& pt : pts) {
                renderer_.FillEllipse(pt.x, pt.y, r, r, color);
                renderer_.DrawEllipse(pt.x, pt.y, r, r, p.surface, 1.2f);
            }
        }
    };

    drawOneSeries(showRight_, p.accentRight, 2.0f, 2);
    drawOneSeries(showLeft_, p.accentLeft, 2.0f, 1);
    drawOneSeries(showKb_, p.accentKeyboard, 2.3f, 0);

    if (hoverChartIndex_ >= 0 && hoverChartIndex_ < static_cast<int>(count)) {
        RenderChartTooltip(l, p, hoverChartIndex_, yMax);
    }
}

void MainWindow::RenderChartTooltip(const Layout& l, const ThemePalette& p, int hoverIdx, int64_t yMax) {
    const auto& pt = chartPoints_[static_cast<size_t>(hoverIdx)];
    const size_t count = chartPoints_.size();
    const float plotW = std::max(1.0f, l.plotRect.right - l.plotRect.left);
    const float plotH = std::max(1.0f, l.plotRect.bottom - l.plotRect.top);
    const float x = (count <= 1)
        ? (l.plotRect.left + plotW * 0.5f)
        : (l.plotRect.left + (static_cast<float>(hoverIdx) / static_cast<float>(count - 1)) * plotW);
    auto getY = [&](int64_t val) -> float {
        const float ratio = yMax > 0 ? std::clamp(static_cast<float>(val) / static_cast<float>(yMax), 0.0f, 1.0f) : 0.0f;
        return l.plotRect.bottom - ratio * plotH;
    };

    renderer_.DrawLine(D2D1::Point2F(x, l.plotRect.top), D2D1::Point2F(x, l.plotRect.bottom), p.textMuted.WithAlpha(140), 1.0f, true);

    auto drawDot = [&](bool vis, int64_t val, ColorRgba col) {
        if (!vis) return;
        const float y = getY(val);
        renderer_.FillEllipse(x, y, 7.5f, 7.5f, col.WithAlpha(65));
        renderer_.FillEllipse(x, y, 4.0f, 4.0f, col);
        renderer_.DrawEllipse(x, y, 4.0f, 4.0f, p.surface, 1.5f);
    };
    drawDot(showKb_, pt.keyboard, p.accentKeyboard);
    drawDot(showLeft_, pt.leftClick, p.accentLeft);
    drawDot(showRight_, pt.rightClick, p.accentRight);

    struct TipRow {
        ColorRgba color;
        std::wstring label;
        std::wstring value;
    };
    std::vector<TipRow> rows;
    int64_t total = 0;
    if (showKb_) {
        rows.push_back({p.accentKeyboard, Localization::T("CardKeyboard"), Localization::FormatInt(pt.keyboard)});
        total += pt.keyboard;
    }
    if (showLeft_) {
        rows.push_back({p.accentLeft, Localization::T("CardLeftClick"), Localization::FormatInt(pt.leftClick)});
        total += pt.leftClick;
    }
    if (showRight_) {
        rows.push_back({p.accentRight, Localization::T("CardRightClick"), Localization::FormatInt(pt.rightClick)});
        total += pt.rightClick;
    }

    const std::wstring tipTitle = core::Utf8ToWide(pt.tooltipTitle);
    IDWriteTextFormat* titleFmt = renderer_.GetTextFormat(11.7f, DWRITE_FONT_WEIGHT_BOLD);
    IDWriteTextFormat* rowFmt = renderer_.GetTextFormat(11.3f, DWRITE_FONT_WEIGHT_NORMAL);
    IDWriteTextFormat* rowBoldFmt = renderer_.GetTextFormat(11.3f, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_TRAILING);

    const float pad = 12.0f;
    const float lineH = 20.0f;
    const float tipW = std::max(195.0f, renderer_.MeasureText(tipTitle, titleFmt, 320.0f).width + pad * 2.0f);
    const float tipH = pad * 2.0f + 22.0f + static_cast<float>(rows.size()) * lineH + 22.0f;

    float tipX = x + 14.0f;
    if (tipX + tipW > l.chartCardRect.right - 10.0f) {
        tipX = x - tipW - 14.0f;
    }
    tipX = std::max(l.chartCardRect.left + 10.0f, tipX);
    const float tipY = l.plotRect.top + 6.0f;

    const D2D1_RECT_F tipRect = D2D1::RectF(tipX, tipY, tipX + tipW, tipY + tipH);
    renderer_.FillRoundedRect(tipRect, 10.0f, p.tooltipBackground);
    renderer_.DrawRoundedRect(tipRect, 10.0f, p.tooltipBorder, 1.0f);

    float cy = tipY + pad;
    renderer_.DrawText(tipTitle, titleFmt, D2D1::RectF(tipX + pad, cy, tipRect.right - pad, cy + 20.0f), p.textPrimary, false);
    cy += 22.0f;

    for (const auto& r : rows) {
        renderer_.FillEllipse(tipX + pad + 4.0f, cy + lineH * 0.5f, 3.8f, 3.8f, r.color);
        renderer_.DrawText(r.label, rowFmt, D2D1::RectF(tipX + pad + 14.0f, cy, tipRect.right - pad - 60.0f, cy + lineH), p.textSecondary, false);
        renderer_.DrawText(r.value, rowBoldFmt, D2D1::RectF(tipX + pad + 40.0f, cy, tipRect.right - pad, cy + lineH), p.textPrimary, false);
        cy += lineH;
    }

    renderer_.DrawLine(D2D1::Point2F(tipX + pad, cy + 2.0f), D2D1::Point2F(tipRect.right - pad, cy + 2.0f), p.gridLine, 1.0f);
    cy += 5.0f;
    renderer_.DrawText(Localization::T("TotalLabel"), rowFmt, D2D1::RectF(tipX + pad, cy, tipRect.right - pad - 60.0f, cy + 18.0f), p.textMuted, false);
    renderer_.DrawText(Localization::FormatInt(total), rowBoldFmt, D2D1::RectF(tipX + pad + 40.0f, cy, tipRect.right - pad, cy + 18.0f), p.textPrimary, false);
}

void MainWindow::RenderSearchBox(
    const Layout& l,
    const ThemePalette& p,
    std::wstring_view placeholder,
    std::wstring_view currentText) {
    renderer_.FillRoundedRect(l.searchRect, 8.0f, p.surface);
    renderer_.DrawRoundedRect(
        l.searchRect,
        8.0f,
        editFocused_ ? p.accentPrimary : p.border,
        editFocused_ ? 1.5f : 1.0f);

    const float iconSize = 13.0f;
    const float iconY = (l.searchRect.top + l.searchRect.bottom - iconSize) * 0.5f;
    renderer_.DrawSearchIcon(
        D2D1::RectF(l.searchRect.left + 11.0f, iconY, l.searchRect.left + 11.0f + iconSize, iconY + iconSize),
        editFocused_ ? p.accentPrimary : p.textMuted);

    const bool editVisible = (editFocused_ || !currentText.empty()) && hwnd_ != nullptr && searchEdit_ != nullptr && IsWindowVisible(searchEdit_);
    if (!editVisible) {
        renderer_.DrawText(
            currentText.empty() ? placeholder : currentText,
            renderer_.GetTextFormat(12.0f, DWRITE_FONT_WEIGHT_NORMAL),
            D2D1::RectF(l.searchRect.left + 32.0f, l.searchRect.top, l.searchRect.right - 28.0f, l.searchRect.bottom),
            currentText.empty() ? p.textMuted : p.textPrimary,
            true);
    }

    if (!currentText.empty()) {
        const bool hov = (hoveredHit_ == HitId::SearchClear);
        if (hov) {
            renderer_.FillRoundedRect(l.searchClearRect, 9.0f, p.surfaceHover);
        }
        const float px = 5.5f;
        const ColorRgba xc = hov ? p.textPrimary : p.textMuted;
        renderer_.DrawLine(
            D2D1::Point2F(l.searchClearRect.left + px, l.searchClearRect.top + px),
            D2D1::Point2F(l.searchClearRect.right - px, l.searchClearRect.bottom - px),
            xc, 1.4f);
        renderer_.DrawLine(
            D2D1::Point2F(l.searchClearRect.right - px, l.searchClearRect.top + px),
            D2D1::Point2F(l.searchClearRect.left + px, l.searchClearRect.bottom - px),
            xc, 1.4f);
    }
}

void MainWindow::RenderScrollbar(D2D1_RECT_F track, D2D1_RECT_F thumb, const ThemePalette& p, bool active) {
    renderer_.FillRoundedRect(track, 5.0f, p.surfaceAlt.WithAlpha(p.isDark ? 95 : 140));
    const ColorRgba thumbCol = active ? p.accentPrimary.WithAlpha(185) : p.textMuted.WithAlpha(p.isDark ? 120 : 100);
    renderer_.FillRoundedRect(thumb, 3.0f, thumbCol);
}

void MainWindow::RenderHistoryTab(const Layout& l, const ThemePalette& p) {
    RenderSearchBox(l, p, Localization::T("SearchDate"), histSearchText_);

    int64_t totalEvents = 0;
    for (const auto& r : filteredHistory_) totalEvents += r.Total();
    renderer_.DrawText(
        Localization::HistorySummary(filteredHistory_.size(), totalEvents),
        renderer_.GetTextFormat(12.0f, DWRITE_FONT_WEIGHT_NORMAL),
        l.summaryRect,
        p.textSecondary,
        true);

    // Export button
    const bool expHov = (hoveredHit_ == HitId::ExportBtn);
    renderer_.FillRoundedRect(l.exportBtnRect, 8.0f, expHov ? p.surfaceHover : p.surface);
    renderer_.DrawRoundedRect(l.exportBtnRect, 8.0f, expHov ? p.accentPrimary.WithAlpha(140) : p.border, 1.0f);
    IDWriteTextFormat* expFmt = renderer_.GetTextFormat(11.7f, DWRITE_FONT_WEIGHT_BOLD);
    const std::wstring expLbl = Localization::T("ExportCsv");
    const float expTextW = renderer_.MeasureText(expLbl, expFmt, 100.0f).width;
    const float expContentW = 13.0f + 6.0f + expTextW;
    const float expStartX = (l.exportBtnRect.left + l.exportBtnRect.right - expContentW) * 0.5f;
    const float expIconY = (l.exportBtnRect.top + l.exportBtnRect.bottom - 13.0f) * 0.5f;
    renderer_.DrawExportIcon(D2D1::RectF(expStartX, expIconY, expStartX + 13.0f, expIconY + 13.0f), p.textPrimary);
    renderer_.DrawText(expLbl, expFmt, D2D1::RectF(expStartX + 19.0f, l.exportBtnRect.top, l.exportBtnRect.right - 6.0f, l.exportBtnRect.bottom), p.textPrimary, false);

    // Table card
    renderer_.FillRoundedRect(l.tableCardRect, 14.0f, p.surface);

    // Clip to rounded card
    ComPtr<ID2D1RoundedRectangleGeometry> clipGeom;
    ComPtr<ID2D1Layer> cardLayer;
    bool clipped = false;
    if (SUCCEEDED(renderer_.D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(l.tableCardRect, 14.0f, 14.0f), clipGeom.Put())) &&
        SUCCEEDED(renderer_.Target()->CreateLayer(cardLayer.Put()))) {
        renderer_.Target()->PushLayer(D2D1::LayerParameters(l.tableCardRect, clipGeom.Get()), cardLayer.Get());
        clipped = true;
    }

    // Header band
    renderer_.FillRect(
        D2D1::RectF(l.tableCardRect.left, l.tableCardRect.top, l.tableCardRect.right, l.tableCardRect.top + l.tableHeaderH),
        p.surfaceAlt);
    renderer_.DrawLine(
        D2D1::Point2F(l.tableCardRect.left, l.tableCardRect.top + l.tableHeaderH),
        D2D1::Point2F(l.tableCardRect.right, l.tableCardRect.top + l.tableHeaderH),
        p.border, 1.0f);

    const std::wstring colLabels[5] = {
        Localization::T("ColDate"), Localization::T("ColKeyboard"),
        Localization::T("ColLeft"), Localization::T("ColRight"), Localization::T("ColTotal")
    };
    const HitId colHits[5] = {
        HitId::HistColDate, HitId::HistColKb, HitId::HistColLeft, HitId::HistColRight, HitId::HistColTotal
    };
    for (int c = 0; c < 5; ++c) {
        const D2D1_RECT_F cr = l.histColRects[c];
        const bool isSorted = (static_cast<int>(histSortCol_) == c);
        const bool isRight = (c > 0);
        if (hoveredHit_ == colHits[c]) {
            renderer_.FillRect(cr, p.surfaceHover.WithAlpha(110));
        }
        IDWriteTextFormat* fmt = renderer_.GetTextFormat(
            11.5f,
            DWRITE_FONT_WEIGHT_BOLD,
            isRight ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING);
        const float leftPad = (c == 0) ? 18.0f : 12.0f;
        const float rightPad = isRight ? (isSorted ? 24.0f : 14.0f) : 12.0f;
        const D2D1_RECT_F tr = D2D1::RectF(cr.left + leftPad, cr.top, cr.right - rightPad, cr.bottom);
        renderer_.DrawText(colLabels[c], fmt, tr, isSorted ? p.textPrimary : p.textSecondary, false);
        if (isSorted) {
            const float chevX = isRight
                ? (cr.right - 14.0f)
                : (cr.left + leftPad + renderer_.MeasureText(colLabels[c], fmt, 120.0f).width + 10.0f);
            renderer_.DrawSortChevron(chevX, (cr.top + cr.bottom) * 0.5f, 8.0f, histSortAsc_, p.accentPrimary);
        }
    }

    // Virtualized body rows
    const float bodyTop = l.tableCardRect.top + l.tableHeaderH + 1.0f;
    const float bodyBottom = l.tableCardRect.bottom - 1.0f;
    renderer_.Target()->PushAxisAlignedClip(D2D1::RectF(l.tableCardRect.left, bodyTop, l.tableCardRect.right, bodyBottom), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    const core::Date today = engine_.GetSnapshot().currentDate;
    const int startIdx = std::max(0, static_cast<int>(histScrollOffset_ / l.histRowH));
    const int endIdx = std::min(
        static_cast<int>(filteredHistory_.size()) - 1,
        static_cast<int>((histScrollOffset_ + (bodyBottom - bodyTop)) / l.histRowH) + 1);
    const float rightEdge = l.histColRects[4].right;

    IDWriteTextFormat* dateFmt = renderer_.GetTextFormat(12.2f, DWRITE_FONT_WEIGHT_NORMAL);
    IDWriteTextFormat* dateBoldFmt = renderer_.GetTextFormat(12.2f, DWRITE_FONT_WEIGHT_BOLD);
    IDWriteTextFormat* numFmt = renderer_.GetTextFormat(12.2f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_TRAILING);
    IDWriteTextFormat* numBoldFmt = renderer_.GetTextFormat(12.2f, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_TRAILING);

    for (int i = startIdx; i <= endIdx; ++i) {
        const auto& row = filteredHistory_[static_cast<size_t>(i)];
        const float y = bodyTop + 2.0f + static_cast<float>(i) * l.histRowH - histScrollOffset_;
        const bool isToday = (row.date == today);
        const bool isHovered = (i == hoveredHistRow_);

        if (isToday) {
            renderer_.FillRect(D2D1::RectF(l.tableCardRect.left, y, rightEdge, y + l.histRowH), p.selectionBackground.WithAlpha(p.isDark ? 170 : 190));
        } else if (isHovered) {
            renderer_.FillRect(D2D1::RectF(l.tableCardRect.left, y, rightEdge, y + l.histRowH), p.surfaceHover.WithAlpha(160));
        } else if ((i % 2) == 1) {
            renderer_.FillRect(D2D1::RectF(l.tableCardRect.left, y, rightEdge, y + l.histRowH), p.altRow);
        }

        if (i > startIdx) {
            renderer_.DrawLine(D2D1::Point2F(l.tableCardRect.left + 12.0f, y), D2D1::Point2F(rightEdge - 12.0f, y), p.gridLine, 1.0f);
        }

        renderer_.DrawText(
            core::Utf8ToWide(row.date.ToIsoString()),
            isToday ? dateBoldFmt : dateFmt,
            D2D1::RectF(l.histColRects[0].left + 18.0f, y, l.histColRects[0].right - 10.0f, y + l.histRowH),
            isToday ? p.accentPrimary : p.textPrimary,
            false);

        const int64_t vals[4] = {row.keyboardPress, row.mouseLeftClick, row.mouseRightClick, row.Total()};
        for (int c = 1; c < 5; ++c) {
            renderer_.DrawText(
                Localization::FormatInt(vals[c - 1]),
                isToday ? numBoldFmt : numFmt,
                D2D1::RectF(l.histColRects[c].left + 8.0f, y, l.histColRects[c].right - 14.0f, y + l.histRowH),
                p.textPrimary,
                false);
        }
    }

    renderer_.Target()->PopAxisAlignedClip();

    if (l.histScrollVisible) {
        RenderScrollbar(l.histScrollTrack, l.histScrollThumb, p, draggingHistScroll_ || hoveredHit_ == HitId::HistScrollThumb);
    }

    if (clipped) {
        renderer_.Target()->PopLayer();
    }
    renderer_.DrawRoundedRect(l.tableCardRect, 14.0f, p.border, 1.0f);
}

void MainWindow::RenderKeysTab(const Layout& l, const ThemePalette& p) {
    RenderSearchBox(l, p, Localization::T("SearchKey"), keysSearchText_);

    int64_t totalPresses = 0;
    for (const auto& k : filteredKeys_) totalPresses += k.pressCount;
    renderer_.DrawText(
        Localization::KeysSummary(filteredKeys_.size(), totalPresses),
        renderer_.GetTextFormat(12.0f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_TRAILING),
        l.summaryRect,
        p.textSecondary,
        true);

    renderer_.FillRoundedRect(l.tableCardRect, 14.0f, p.surface);

    ComPtr<ID2D1RoundedRectangleGeometry> clipGeom;
    ComPtr<ID2D1Layer> cardLayer;
    bool clipped = false;
    if (SUCCEEDED(renderer_.D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(l.tableCardRect, 14.0f, 14.0f), clipGeom.Put())) &&
        SUCCEEDED(renderer_.Target()->CreateLayer(cardLayer.Put()))) {
        renderer_.Target()->PushLayer(D2D1::LayerParameters(l.tableCardRect, clipGeom.Get()), cardLayer.Get());
        clipped = true;
    }

    const float usableRight = l.tableCardRect.right - (l.keysScrollVisible ? 16.0f : 0.0f);
    const float padX = 18.0f;
    const float rankW = 42.0f;
    const float capW = 46.0f;
    const float capH = 26.0f;
    const float nameW = 140.0f;
    const float statsW = 152.0f;
    const float barX = l.tableCardRect.left + padX + rankW + capW + 12.0f + nameW + 8.0f;
    const float barRight = usableRight - padX - statsW - 14.0f;
    const float countX = usableRight - padX - statsW;

    // Header band
    renderer_.FillRect(
        D2D1::RectF(l.tableCardRect.left, l.tableCardRect.top, l.tableCardRect.right, l.tableCardRect.top + l.tableHeaderH),
        p.surfaceAlt);
    renderer_.DrawLine(
        D2D1::Point2F(l.tableCardRect.left, l.tableCardRect.top + l.tableHeaderH),
        D2D1::Point2F(l.tableCardRect.right, l.tableCardRect.top + l.tableHeaderH),
        p.border, 1.0f);

    IDWriteTextFormat* hFmt = renderer_.GetTextFormat(11.3f, DWRITE_FONT_WEIGHT_BOLD);
    IDWriteTextFormat* hRightFmt = renderer_.GetTextFormat(11.3f, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_TRAILING);
    renderer_.DrawText(Localization::T("KeyColRank"), hFmt, D2D1::RectF(l.tableCardRect.left + padX, l.tableCardRect.top, l.tableCardRect.left + padX + rankW, l.tableCardRect.top + l.tableHeaderH), p.textSecondary, false);
    renderer_.DrawText(Localization::T("KeyColKey"), hFmt, D2D1::RectF(l.tableCardRect.left + padX + rankW, l.tableCardRect.top, l.tableCardRect.left + padX + rankW + capW + nameW, l.tableCardRect.top + l.tableHeaderH), p.textSecondary, false);
    if (barRight - barX > 40.0f) {
        renderer_.DrawText(Localization::T("KeyColDist"), hFmt, D2D1::RectF(barX, l.tableCardRect.top, barRight, l.tableCardRect.top + l.tableHeaderH), p.textSecondary, false);
    }
    renderer_.DrawText(Localization::T("KeyColPresses"), hRightFmt, D2D1::RectF(countX, l.tableCardRect.top, countX + statsW * 0.62f, l.tableCardRect.top + l.tableHeaderH), p.textSecondary, false);
    renderer_.DrawText(Localization::T("KeyColShare"), hRightFmt, D2D1::RectF(countX + statsW * 0.62f, l.tableCardRect.top, usableRight - padX, l.tableCardRect.top + l.tableHeaderH), p.textSecondary, false);

    const float bodyTop = l.tableCardRect.top + l.tableHeaderH + 1.0f;
    const float bodyBottom = l.tableCardRect.bottom - 1.0f;

    if (filteredKeys_.empty()) {
        renderer_.DrawText(
            Localization::T("KeysEmpty"),
            renderer_.GetTextFormat(13.3f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER),
            D2D1::RectF(l.tableCardRect.left, bodyTop, l.tableCardRect.right, bodyBottom),
            p.textMuted,
            false);
    } else {
        renderer_.Target()->PushAxisAlignedClip(D2D1::RectF(l.tableCardRect.left, bodyTop, usableRight, bodyBottom), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

        const int startIdx = std::max(0, static_cast<int>(keysScrollOffset_ / l.keyRowH));
        const int endIdx = std::min(
            static_cast<int>(filteredKeys_.size()) - 1,
            static_cast<int>((keysScrollOffset_ + (bodyBottom - bodyTop)) / l.keyRowH) + 1);

        IDWriteTextFormat* rankFmt = renderer_.GetTextFormat(11.0f, DWRITE_FONT_WEIGHT_BOLD);
        IDWriteTextFormat* rankPillFmt = renderer_.GetTextFormat(11.0f, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
        IDWriteTextFormat* capFmt = renderer_.GetTextFormat(11.0f, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
        IDWriteTextFormat* symCapFmt = renderer_.GetTextFormat(13.8f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER);
        IDWriteTextFormat* nameFmt = renderer_.GetTextFormat(12.3f, DWRITE_FONT_WEIGHT_NORMAL);
        IDWriteTextFormat* countFmt = renderer_.GetTextFormat(12.3f, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_TRAILING);
        IDWriteTextFormat* pctFmt = renderer_.GetTextFormat(11.5f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_TRAILING);

        const ColorRgba barEnd = p.isDark ? p.accentLeft : p.accentKeyboard.Adjust(0.25f);

        for (int i = startIdx; i <= endIdx; ++i) {
            const auto& stat = filteredKeys_[static_cast<size_t>(i)];
            const float y = bodyTop + 4.0f + static_cast<float>(i) * l.keyRowH - keysScrollOffset_;

            if (i == hoveredKeyRow_) {
                renderer_.FillRect(D2D1::RectF(l.tableCardRect.left + 4.0f, y + 1.0f, usableRight - 4.0f, y + l.keyRowH - 1.0f), p.surfaceHover.WithAlpha(180));
            }
            if (i > 0) {
                renderer_.DrawLine(D2D1::Point2F(l.tableCardRect.left + padX, y), D2D1::Point2F(usableRight - padX, y), p.gridLine, 1.0f);
            }

            // Rank
            wchar_t rankBuf[16];
            std::swprintf(rankBuf, 16, L"#%d", i + 1);
            if (i < 3) {
                const float pillW = 30.0f;
                const float pillH = 21.0f;
                const D2D1_RECT_F pillRect = D2D1::RectF(
                    l.tableCardRect.left + padX,
                    y + (l.keyRowH - pillH) * 0.5f,
                    l.tableCardRect.left + padX + pillW,
                    y + (l.keyRowH + pillH) * 0.5f);
                const ColorRgba bc = (i == 0) ? p.accentKeyboard : ((i == 1) ? p.accentLeft : p.accentRight);
                renderer_.FillRoundedRect(pillRect, pillH * 0.5f, bc.WithAlpha(p.isDark ? 42 : 26));
                renderer_.DrawText(rankBuf, rankPillFmt, pillRect, bc, false);
            } else {
                renderer_.DrawText(rankBuf, rankFmt, D2D1::RectF(l.tableCardRect.left + padX, y, l.tableCardRect.left + padX + rankW, y + l.keyRowH), p.textMuted, false);
            }

            // Keycap badge
            const float capX = l.tableCardRect.left + padX + rankW;
            const float capY = y + (l.keyRowH - capH) * 0.5f;
            const D2D1_RECT_F capRect = D2D1::RectF(capX, capY, capX + capW, capY + capH);
            renderer_.FillRoundedRect(capRect, 6.0f, p.keycapBackground);
            renderer_.DrawRoundedRect(capRect, 6.0f, p.keycapBorder, 1.0f);
            const std::wstring badge = core::Utf8ToWide(core::KeyNameResolver::GetKeycapLabel(stat.keyName));
            const bool isSymbol = (badge.size() == 1 && HasNonAscii(badge));
            renderer_.DrawText(badge, isSymbol ? symCapFmt : capFmt, capRect, p.textPrimary, false);

            // Key name
            const float nameX = capX + capW + 12.0f;
            renderer_.DrawText(
                core::Utf8ToWide(stat.keyName),
                nameFmt,
                D2D1::RectF(nameX, y, nameX + nameW, y + l.keyRowH),
                p.textPrimary,
                true);

            // Gradient distribution bar
            const float barW = barRight - barX;
            if (barW > 30.0f) {
                const float barH = 10.0f;
                const float barY = y + (l.keyRowH - barH) * 0.5f;
                renderer_.FillRoundedRect(D2D1::RectF(barX, barY, barRight, barY + barH), barH * 0.5f, p.surfaceAlt);
                const float ratio = maxKeyCount_ > 0 ? std::clamp(static_cast<float>(stat.pressCount) / static_cast<float>(maxKeyCount_), 0.0f, 1.0f) : 0.0f;
                const float fillW = std::min(barW, std::max(barH, barW * ratio));
                renderer_.FillLinearGradientRoundedRect(
                    D2D1::RectF(barX, barY, barX + fillW, barY + barH),
                    barH * 0.5f,
                    p.accentKeyboard,
                    barEnd,
                    D2D1::Point2F(barX, barY),
                    D2D1::Point2F(barX + std::max(2.0f, fillW), barY));
            }

            // Count + share
            renderer_.DrawText(
                Localization::FormatInt(stat.pressCount),
                countFmt,
                D2D1::RectF(countX, y, countX + statsW * 0.62f, y + l.keyRowH),
                p.textPrimary,
                false);
            renderer_.DrawText(
                Localization::FormatOneDecimal(stat.sharePercent),
                pctFmt,
                D2D1::RectF(countX + statsW * 0.62f, y, usableRight - padX, y + l.keyRowH),
                p.textSecondary,
                false);
        }

        renderer_.Target()->PopAxisAlignedClip();
    }

    if (l.keysScrollVisible) {
        RenderScrollbar(l.keysScrollTrack, l.keysScrollThumb, p, draggingKeysScroll_ || hoveredHit_ == HitId::KeysScrollThumb);
    }

    if (clipped) {
        renderer_.Target()->PopLayer();
    }
    renderer_.DrawRoundedRect(l.tableCardRect, 14.0f, p.border, 1.0f);
}

void MainWindow::RenderStatusBar(const Layout& l, const ThemePalette& p) {
    const float top = l.height - l.statusH;
    renderer_.FillRect(D2D1::RectF(0.0f, top, l.width, l.height), p.statusBackground);
    renderer_.DrawLine(D2D1::Point2F(0.0f, top + 0.5f), D2D1::Point2F(l.width, top + 0.5f), p.border, 1.0f);

    const core::TotalsSnapshot snap = engine_.GetSnapshot();
    const float padX = 20.0f;
    IDWriteTextFormat* stFmt = renderer_.GetTextFormat(11.2f, DWRITE_FONT_WEIGHT_NORMAL);
    IDWriteTextFormat* stRightFmt = renderer_.GetTextFormat(11.2f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_TRAILING);

    const std::wstring todayTxt = Localization::StatusToday(snap.TodayTotal());
    const float todayW = renderer_.MeasureText(todayTxt, stFmt, 260.0f).width + 6.0f;
    renderer_.DrawText(todayTxt, stFmt, D2D1::RectF(padX, top, padX + todayW, l.height), p.textSecondary, false);

    const std::wstring daysTxt = Localization::StatusActiveDays(snap.activeDays);
    renderer_.DrawText(daysTxt, stFmt, D2D1::RectF(padX + todayW + 22.0f, top, l.width * 0.6f, l.height), p.textSecondary, false);

    const std::wstring savedTxt = snap.hasLastSaved
        ? Localization::StatusSaved(FormatLocalTimeHHMMSS(snap.lastSavedUnixSeconds))
        : Localization::T("StatusNotSavedYet");
    renderer_.DrawText(savedTxt, stRightFmt, D2D1::RectF(l.width * 0.6f, top, l.width - padX, l.height), p.textMuted, false);
}

MainWindow::HitId MainWindow::HitTest(float x, float y, const Layout& l) const {
    for (int i = 0; i < 3; ++i) {
        if (PointInRect(x, y, l.navItemRects[i])) {
            return (i == 0) ? HitId::NavOverview : ((i == 1) ? HitId::NavHistory : HitId::NavKeys);
        }
    }
    if (PointInRect(x, y, l.langBtnRect)) return HitId::LangBtn;
    if (PointInRect(x, y, l.themeBtnRect)) return HitId::ThemeBtn;
    if (PointInRect(x, y, l.actionsBtnRect)) return HitId::ActionsBtn;

    if (activeTab_ == 0) {
        if (PointInRect(x, y, l.kpiRects[0])) return HitId::KpiKb;
        if (PointInRect(x, y, l.kpiRects[1])) return HitId::KpiLeft;
        if (PointInRect(x, y, l.kpiRects[2])) return HitId::KpiRight;
        if (PointInRect(x, y, l.rangeItemRects[0])) return HitId::Range7D;
        if (PointInRect(x, y, l.rangeItemRects[1])) return HitId::Range30D;
        if (PointInRect(x, y, l.rangeItemRects[2])) return HitId::Range1Y;
        if (PointInRect(x, y, l.rangeItemRects[3])) return HitId::RangeAll;
        if (PointInRect(x, y, l.modeItemRects[0])) return HitId::ModeDaily;
        if (PointInRect(x, y, l.modeItemRects[1])) return HitId::ModeWeekly;
        if (PointInRect(x, y, l.chipRects[0])) return HitId::ChipKb;
        if (PointInRect(x, y, l.chipRects[1])) return HitId::ChipLeft;
        if (PointInRect(x, y, l.chipRects[2])) return HitId::ChipRight;
        if (PointInRect(x, y, l.plotRect)) return HitId::ChartPlot;
    } else if (activeTab_ == 1) {
        if (!histSearchText_.empty() && PointInRect(x, y, l.searchClearRect)) return HitId::SearchClear;
        if (PointInRect(x, y, l.searchRect)) return HitId::SearchBox;
        if (PointInRect(x, y, l.exportBtnRect)) return HitId::ExportBtn;
        if (l.histScrollVisible && PointInRect(x, y, l.histScrollThumb)) return HitId::HistScrollThumb;
        if (l.histScrollVisible && PointInRect(x, y, l.histScrollTrack)) return HitId::HistScrollTrack;
        if (PointInRect(x, y, l.histColRects[0])) return HitId::HistColDate;
        if (PointInRect(x, y, l.histColRects[1])) return HitId::HistColKb;
        if (PointInRect(x, y, l.histColRects[2])) return HitId::HistColLeft;
        if (PointInRect(x, y, l.histColRects[3])) return HitId::HistColRight;
        if (PointInRect(x, y, l.histColRects[4])) return HitId::HistColTotal;
    } else if (activeTab_ == 2) {
        if (!keysSearchText_.empty() && PointInRect(x, y, l.searchClearRect)) return HitId::SearchClear;
        if (PointInRect(x, y, l.searchRect)) return HitId::SearchBox;
        if (l.keysScrollVisible && PointInRect(x, y, l.keysScrollThumb)) return HitId::KeysScrollThumb;
        if (l.keysScrollVisible && PointInRect(x, y, l.keysScrollTrack)) return HitId::KeysScrollTrack;
    }
    return HitId::None;
}

void MainWindow::HandleMouseMove(float x, float y) {
    bool dirty = false;

    if (draggingHistScroll_ && lastLayout_.histScrollVisible) {
        const float trackH = std::max(1.0f, lastLayout_.histScrollTrack.bottom - lastLayout_.histScrollTrack.top);
        const float thumbH = lastLayout_.histScrollThumb.bottom - lastLayout_.histScrollThumb.top;
        const float denom = std::max(1.0f, trackH - thumbH);
        const float delta = y - dragStartMouseY_;
        histScrollOffset_ = std::clamp(dragStartScrollOffset_ + (delta / denom) * lastLayout_.histMaxScroll, 0.0f, lastLayout_.histMaxScroll);
        Invalidate();
        return;
    }
    if (draggingKeysScroll_ && lastLayout_.keysScrollVisible) {
        const float trackH = std::max(1.0f, lastLayout_.keysScrollTrack.bottom - lastLayout_.keysScrollTrack.top);
        const float thumbH = lastLayout_.keysScrollThumb.bottom - lastLayout_.keysScrollThumb.top;
        const float denom = std::max(1.0f, trackH - thumbH);
        const float delta = y - dragStartMouseY_;
        keysScrollOffset_ = std::clamp(dragStartScrollOffset_ + (delta / denom) * lastLayout_.keysMaxScroll, 0.0f, lastLayout_.keysMaxScroll);
        Invalidate();
        return;
    }

    const HitId hit = HitTest(x, y, lastLayout_);
    if (hit != hoveredHit_) {
        hoveredHit_ = hit;
        dirty = true;
    }

    // Cursor feedback
    LPCWSTR cursorId = IDC_ARROW;
    switch (hit) {
        case HitId::NavOverview:
        case HitId::NavHistory:
        case HitId::NavKeys:
        case HitId::LangBtn:
        case HitId::ThemeBtn:
        case HitId::ActionsBtn:
        case HitId::Range7D:
        case HitId::Range30D:
        case HitId::Range1Y:
        case HitId::RangeAll:
        case HitId::ModeDaily:
        case HitId::ModeWeekly:
        case HitId::ChipKb:
        case HitId::ChipLeft:
        case HitId::ChipRight:
        case HitId::SearchClear:
        case HitId::ExportBtn:
        case HitId::HistColDate:
        case HitId::HistColKb:
        case HitId::HistColLeft:
        case HitId::HistColRight:
        case HitId::HistColTotal:
            cursorId = IDC_HAND;
            break;
        case HitId::SearchBox:
            cursorId = IDC_IBEAM;
            break;
        default:
            break;
    }
    SetCursor(LoadCursorW(nullptr, cursorId));

    // Chart hover index
    if (activeTab_ == 0 && !chartPoints_.empty() && PointInRect(x, y, lastLayout_.plotRect)) {
        const float plotW = std::max(1.0f, lastLayout_.plotRect.right - lastLayout_.plotRect.left);
        int idx = (chartPoints_.size() == 1)
            ? 0
            : static_cast<int>(std::lround((x - lastLayout_.plotRect.left) / plotW * static_cast<float>(chartPoints_.size() - 1)));
        idx = std::clamp(idx, 0, static_cast<int>(chartPoints_.size()) - 1);
        if (idx != hoverChartIndex_) {
            hoverChartIndex_ = idx;
            dirty = true;
        }
    } else if (hoverChartIndex_ != -1) {
        hoverChartIndex_ = -1;
        dirty = true;
    }

    // History hover row
    const float bodyTop = lastLayout_.tableCardRect.top + lastLayout_.tableHeaderH + 1.0f;
    const float bodyBottom = lastLayout_.tableCardRect.bottom - 1.0f;
    if (activeTab_ == 1 && y >= bodyTop && y <= bodyBottom && x >= lastLayout_.tableCardRect.left && x <= lastLayout_.histColRects[4].right) {
        int idx = static_cast<int>((y - bodyTop - 2.0f + histScrollOffset_) / lastLayout_.histRowH);
        if (idx < 0 || idx >= static_cast<int>(filteredHistory_.size())) idx = -1;
        if (idx != hoveredHistRow_) { hoveredHistRow_ = idx; dirty = true; }
    } else if (hoveredHistRow_ != -1) {
        hoveredHistRow_ = -1;
        dirty = true;
    }

    // Keys hover row
    const float keysRight = lastLayout_.tableCardRect.right - (lastLayout_.keysScrollVisible ? 16.0f : 0.0f);
    if (activeTab_ == 2 && y >= bodyTop && y <= bodyBottom && x >= lastLayout_.tableCardRect.left && x <= keysRight) {
        int idx = static_cast<int>((y - bodyTop - 4.0f + keysScrollOffset_) / lastLayout_.keyRowH);
        if (idx < 0 || idx >= static_cast<int>(filteredKeys_.size())) idx = -1;
        if (idx != hoveredKeyRow_) { hoveredKeyRow_ = idx; dirty = true; }
    } else if (hoveredKeyRow_ != -1) {
        hoveredKeyRow_ = -1;
        dirty = true;
    }

    if (dirty) Invalidate();
}

void MainWindow::HandleLeftButtonDown(float x, float y) {
    const HitId hit = HitTest(x, y, lastLayout_);

    if (hit != HitId::SearchBox && editFocused_ && hwnd_) {
        SetFocus(hwnd_);
    }

    switch (hit) {
        case HitId::NavOverview: ShowTab(0); break;
        case HitId::NavHistory: ShowTab(1); break;
        case HitId::NavKeys: ShowTab(2); break;
        case HitId::LangBtn:
            SetLanguage(Localization::Current() == AppLanguage::En ? AppLanguage::Zh : AppLanguage::En, true);
            break;
        case HitId::ThemeBtn:
            SetThemeMode(palette_->isDark ? ThemeMode::Light : ThemeMode::Dark, true);
            break;
        case HitId::ActionsBtn:
            ShowActionsMenu();
            break;
        case HitId::Range7D:
        case HitId::Range30D:
        case HitId::Range1Y:
        case HitId::RangeAll: {
            const core::ChartRange next = static_cast<core::ChartRange>(static_cast<int>(hit) - static_cast<int>(HitId::Range7D));
            if (chartRange_ != next) {
                chartRange_ = next;
                settings_.Current().chartRange = core::ChartRangeToString(next);
                settings_.Save();
                RebuildChart();
                Invalidate();
            }
            break;
        }
        case HitId::ModeDaily:
        case HitId::ModeWeekly: {
            const core::ChartGranularity next = (hit == HitId::ModeWeekly) ? core::ChartGranularity::Weekly : core::ChartGranularity::Daily;
            if (chartMode_ != next) {
                chartMode_ = next;
                settings_.Current().chartGranularity = core::ChartGranularityToString(next);
                settings_.Save();
                RebuildChart();
                Invalidate();
            }
            break;
        }
        case HitId::ChipKb: showKb_ = !showKb_; Invalidate(); break;
        case HitId::ChipLeft: showLeft_ = !showLeft_; Invalidate(); break;
        case HitId::ChipRight: showRight_ = !showRight_; Invalidate(); break;
        case HitId::SearchBox:
            if (searchEdit_) {
                editFocused_ = true;
                UpdateSearchEditBoundsAndVisibility();
                SetFocus(searchEdit_);
                Invalidate();
            }
            break;
        case HitId::SearchClear:
            SetSearchText(L"");
            if (searchEdit_) {
                editFocused_ = true;
                UpdateSearchEditBoundsAndVisibility();
                SetFocus(searchEdit_);
            }
            break;
        case HitId::ExportBtn:
            TriggerExportDialog();
            break;
        case HitId::HistColDate:
        case HitId::HistColKb:
        case HitId::HistColLeft:
        case HitId::HistColRight:
        case HitId::HistColTotal: {
            const auto col = static_cast<HistorySortColumn>(static_cast<int>(hit) - static_cast<int>(HitId::HistColDate));
            if (histSortCol_ == col) histSortAsc_ = !histSortAsc_;
            else {
                histSortCol_ = col;
                histSortAsc_ = false;
            }
            RebuildFilteredHistory();
            Invalidate();
            break;
        }
        case HitId::HistScrollThumb:
            draggingHistScroll_ = true;
            dragStartMouseY_ = y;
            dragStartScrollOffset_ = histScrollOffset_;
            SetCapture(hwnd_);
            break;
        case HitId::HistScrollTrack: {
            const float trackH = std::max(1.0f, lastLayout_.histScrollTrack.bottom - lastLayout_.histScrollTrack.top);
            const float ratio = std::clamp((y - lastLayout_.histScrollTrack.top) / trackH, 0.0f, 1.0f);
            histScrollOffset_ = ratio * lastLayout_.histMaxScroll;
            Invalidate();
            break;
        }
        case HitId::KeysScrollThumb:
            draggingKeysScroll_ = true;
            dragStartMouseY_ = y;
            dragStartScrollOffset_ = keysScrollOffset_;
            SetCapture(hwnd_);
            break;
        case HitId::KeysScrollTrack: {
            const float trackH = std::max(1.0f, lastLayout_.keysScrollTrack.bottom - lastLayout_.keysScrollTrack.top);
            const float ratio = std::clamp((y - lastLayout_.keysScrollTrack.top) / trackH, 0.0f, 1.0f);
            keysScrollOffset_ = ratio * lastLayout_.keysMaxScroll;
            Invalidate();
            break;
        }
        default:
            break;
    }
}

void MainWindow::HandleLeftButtonUp() {
    if (draggingHistScroll_ || draggingKeysScroll_) {
        draggingHistScroll_ = false;
        draggingKeysScroll_ = false;
        ReleaseCapture();
        Invalidate();
    }
}

void MainWindow::HandleMouseWheel(short delta) {
    if (activeTab_ == 1 && lastLayout_.histScrollVisible) {
        const float step = -(static_cast<float>(delta) / 120.0f) * lastLayout_.histRowH * 3.0f;
        histScrollOffset_ = std::clamp(histScrollOffset_ + step, 0.0f, lastLayout_.histMaxScroll);
        Invalidate();
    } else if (activeTab_ == 2 && lastLayout_.keysScrollVisible) {
        const float step = -(static_cast<float>(delta) / 120.0f) * lastLayout_.keyRowH * 2.5f;
        keysScrollOffset_ = std::clamp(keysScrollOffset_ + step, 0.0f, lastLayout_.keysMaxScroll);
        Invalidate();
    }
}

void MainWindow::ShowActionsMenu() {
    if (!hwnd_) return;
    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    AppendMenuW(menu, MF_STRING, IDM_IMPORT_DATA, Localization::T("MenuImport").c_str());
    AppendMenuW(menu, MF_STRING, IDM_EXPORT_CSV, Localization::T("MenuExport").c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    const ThemeMode mode = ThemeManager::CurrentMode();
    AppendMenuW(menu, MF_STRING | (mode == ThemeMode::System ? MF_CHECKED : 0), IDM_THEME_SYSTEM, Localization::T("MenuThemeSystem").c_str());
    AppendMenuW(menu, MF_STRING | (mode == ThemeMode::Dark ? MF_CHECKED : 0), IDM_THEME_DARK, Localization::T("MenuThemeDark").c_str());
    AppendMenuW(menu, MF_STRING | (mode == ThemeMode::Light ? MF_CHECKED : 0), IDM_THEME_LIGHT, Localization::T("MenuThemeLight").c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    AppendMenuW(menu, MF_STRING | (startupManager_.IsEnabled() ? MF_CHECKED : 0), IDM_TOGGLE_STARTUP, Localization::T("MenuStartup").c_str());
    AppendMenuW(menu, MF_STRING | (settings_.Current().startMinimized ? MF_CHECKED : 0), IDM_TOGGLE_START_MIN, Localization::T("MenuStartMin").c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_OPEN_FOLDER, Localization::T("MenuOpenFolder").c_str());

    const float scale = GetDpi() / 96.0f;
    POINT pt{
        static_cast<LONG>(std::lround(lastLayout_.actionsBtnRect.right * scale)),
        static_cast<LONG>(std::lround((lastLayout_.actionsBtnRect.bottom + 4.0f) * scale))
    };
    ClientToScreen(hwnd_, &pt);

    ThemeManager::ApplyNativeMenuTheme(palette_->isDark);
    const UINT cmd = TrackPopupMenuEx(
        menu,
        TPM_RIGHTALIGN | TPM_TOPALIGN | TPM_RETURNCMD | TPM_RIGHTBUTTON,
        pt.x, pt.y, hwnd_, nullptr);
    DestroyMenu(menu);

    switch (cmd) {
        case IDM_IMPORT_DATA: TriggerImportDialog(); break;
        case IDM_EXPORT_CSV: TriggerExportDialog(); break;
        case IDM_THEME_SYSTEM: SetThemeMode(ThemeMode::System, true); break;
        case IDM_THEME_DARK: SetThemeMode(ThemeMode::Dark, true); break;
        case IDM_THEME_LIGHT: SetThemeMode(ThemeMode::Light, true); break;
        case IDM_TOGGLE_STARTUP: ToggleStartup(); break;
        case IDM_TOGGLE_START_MIN: ToggleStartMinimized(); break;
        case IDM_OPEN_FOLDER: OpenDataFolder(); break;
        default: break;
    }
}

void MainWindow::ToggleStartup() {
    if (!allowDialogs_) return;
    std::string err;
    if (!startupManager_.SetEnabled(!startupManager_.IsEnabled(), &err)) {
        MessageBoxW(hwnd_, core::Utf8ToWide(err).c_str(), Localization::T("StartupErrorTitle").c_str(), MB_OK | MB_ICONERROR);
    }
}

void MainWindow::ToggleStartMinimized() {
    settings_.Current().startMinimized = !settings_.Current().startMinimized;
    settings_.Save();
}

void MainWindow::OpenDataFolder() {
    if (!allowShellLaunch_) return;
    const std::wstring dir = core::GetExecutableDirectory();
    ShellExecuteW(hwnd_, L"open", L"explorer.exe", dir.c_str(), nullptr, SW_SHOWNORMAL);
}

core::ImportResult MainWindow::ImportFile(const std::wstring& selectedPath, bool* outIsSqlite) {
    const size_t dot = selectedPath.find_last_of(L'.');
    const bool isSqlite = (dot != std::wstring::npos) &&
        (CompareStringOrdinal(selectedPath.c_str() + dot, -1, L".db", -1, TRUE) == CSTR_EQUAL);
    if (outIsSqlite) {
        *outIsSqlite = isSqlite;
    }

    if (!persistence_.FlushNow(true)) {
        return core::ImportResult{
            false, 0, 0, 0, 0, 0, 0, 0,
            core::WideToUtf8(Localization::T("ImportFlushError"))
        };
    }

    // Read the active day after pre-flush succeeds without holding the counter lock across IO.
    const core::Date activeDate = engine_.GetSnapshot().currentDate;
    const core::ImportResult result = isSqlite
        ? repository_.ImportFromSqliteDatabase(selectedPath, activeDate)
        : repository_.ImportLegacyCsv(selectedPath, activeDate);

    if (!result.success) {
        return result;
    }

    engine_.ApplyHistoricalDeltas(
        result.importedKeyboard,
        result.importedLeft,
        result.importedRight,
        result.importedActiveDays);
    return result;
}

void MainWindow::TriggerImportDialog() {
    if (!allowDialogs_ || !hwnd_) return;

    wchar_t fileBuf[MAX_PATH * 2] = L"mouse_clicker.txt";
    static constexpr wchar_t kFilterZh[] =
        L"支持的文件 (*.txt;*.csv;*.db)\0*.txt;*.csv;*.db\0"
        L"文本 / CSV (*.txt;*.csv)\0*.txt;*.csv\0"
        L"SQLite 数据库 (*.db)\0*.db\0"
        L"所有文件 (*.*)\0*.*\0";
    static constexpr wchar_t kFilterEn[] =
        L"Supported files (*.txt;*.csv;*.db)\0*.txt;*.csv;*.db\0"
        L"Text / CSV (*.txt;*.csv)\0*.txt;*.csv\0"
        L"SQLite database (*.db)\0*.db\0"
        L"All files (*.*)\0*.*\0";
    const wchar_t* filter = (Localization::Current() == AppLanguage::Zh) ? kFilterZh : kFilterEn;
    const std::wstring title = Localization::T("ImportDialogTitle");

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = static_cast<DWORD>(std::size(fileBuf));
    ofn.lpstrTitle = title.c_str();
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

    if (!GetOpenFileNameW(&ofn)) return;

    bool isSqlite = false;
    const core::ImportResult result = ImportFile(fileBuf, &isSqlite);

    if (!result.success) {
        MessageBoxW(hwnd_, core::Utf8ToWide(result.errorMessage).c_str(), Localization::T("ImportErrorTitle").c_str(), MB_OK | MB_ICONERROR);
        return;
    }

    initialSmartRangeApplied_ = false;
    ReloadAllDataFromDb();

    const std::wstring body = isSqlite
        ? Localization::ImportDbSuccess(result.importedCount, result.skippedCount)
        : Localization::ImportCsvSuccess(result.importedCount, result.skippedCount, result.homeKeyPresses);
    MessageBoxW(hwnd_, body.c_str(), Localization::T("ImportSuccessTitle").c_str(), MB_OK | MB_ICONINFORMATION);
}

void MainWindow::TriggerExportDialog() {
    if (!allowDialogs_ || !hwnd_) return;

    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t fileBuf[MAX_PATH * 2];
    std::swprintf(fileBuf, std::size(fileBuf), L"mouse_counter_export_%04u%02u%02u.csv", st.wYear, st.wMonth, st.wDay);

    static constexpr wchar_t kFilterZh[] =
        L"CSV 文件 (*.csv)\0*.csv\0"
        L"所有文件 (*.*)\0*.*\0";
    static constexpr wchar_t kFilterEn[] =
        L"CSV files (*.csv)\0*.csv\0"
        L"All files (*.*)\0*.*\0";
    const wchar_t* filter = (Localization::Current() == AppLanguage::Zh) ? kFilterZh : kFilterEn;
    const std::wstring title = Localization::T("ExportDialogTitle");

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = static_cast<DWORD>(std::size(fileBuf));
    ofn.lpstrTitle = title.c_str();
    ofn.lpstrDefExt = L"csv";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

    if (!GetSaveFileNameW(&ofn)) return;

    persistence_.FlushNow(true);
    std::string err;
    if (repository_.ExportDailyCsv(fileBuf, &err)) {
        MessageBoxW(hwnd_, Localization::ExportSuccess(fileBuf).c_str(), Localization::T("ExportSuccessTitle").c_str(), MB_OK | MB_ICONINFORMATION);
    } else {
        MessageBoxW(hwnd_, core::Utf8ToWide(err).c_str(), Localization::T("ExportErrorTitle").c_str(), MB_OK | MB_ICONERROR);
    }
}

int64_t MainWindow::ComputeNiceCeiling(int64_t rawMax) noexcept {
    if (rawMax <= 10) return 10;
    const double mag = std::pow(10.0, std::floor(std::log10(static_cast<double>(rawMax))));
    const double norm = static_cast<double>(rawMax) / mag;
    double nice = 10.0;
    if (norm <= 1.2) nice = 1.2;
    else if (norm <= 2.0) nice = 2.0;
    else if (norm <= 2.5) nice = 2.5;
    else if (norm <= 4.0) nice = 4.0;
    else if (norm <= 5.0) nice = 5.0;
    else if (norm <= 8.0) nice = 8.0;
    return std::max<int64_t>(4, static_cast<int64_t>(std::ceil(nice * mag)));
}

std::wstring MainWindow::FormatLocalTimeHHMMSS(int64_t unixSecondsUtc) {
    const std::time_t t = static_cast<std::time_t>(unixSecondsUtc);
    std::tm tmLocal{};
    localtime_s(&tmLocal, &t);
    wchar_t buf[16];
    std::swprintf(buf, 16, L"%02d:%02d:%02d", tmLocal.tm_hour, tmLocal.tm_min, tmLocal.tm_sec);
    return buf;
}

LRESULT CALLBACK MainWindow::StaticEditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self || !self->origEditProc_) {
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
    if (msg == WM_SETFOCUS) {
        self->editFocused_ = true;
        self->Invalidate();
    } else if (msg == WM_KILLFOCUS) {
        self->editFocused_ = false;
        self->UpdateSearchEditBoundsAndVisibility();
        self->Invalidate();
    } else if (msg == WM_KEYDOWN && wParam == VK_ESCAPE) {
        self->SetSearchText(L"");
        if (self->hwnd_) SetFocus(self->hwnd_);
        return 0;
    }
    return CallWindowProcW(self->origEditProc_, hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK MainWindow::StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    MainWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<MainWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        if (self) self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (self) {
        return self->WndProc(msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT MainWindow::WndProc(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT:
            Paint();
            return 0;

        case WM_SIZE: {
            const UINT w = LOWORD(lParam);
            const UINT h = HIWORD(lParam);
            if (wParam == SIZE_MINIMIZED) {
                KillTimer(hwnd_, kLiveTimerId);
            } else {
                renderer_.ResizeHwndTarget(w, h, GetDpi());
                ComputeLayout(lastLayout_);
                UpdateSearchEditBoundsAndVisibility();
                UpdateRefreshTimer();
                Invalidate();
            }
            return 0;
        }

        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
            const float scale = GetDpi() / 96.0f;
            mmi->ptMinTrackSize.x = static_cast<LONG>(std::lround(800.0f * scale));
            mmi->ptMinTrackSize.y = static_cast<LONG>(std::lround(560.0f * scale));
            return 0;
        }

        case WM_DPICHANGED: {
            const UINT newDpi = HIWORD(wParam);
            const auto* suggested = reinterpret_cast<const RECT*>(lParam);
            if (suggested) {
                SetWindowPos(
                    hwnd_, nullptr,
                    suggested->left, suggested->top,
                    suggested->right - suggested->left,
                    suggested->bottom - suggested->top,
                    SWP_NOZORDER | SWP_NOACTIVATE);
            }
            renderer_.DiscardTarget();
            if (searchEdit_) {
                if (editFont_) DeleteObject(editFont_);
                const int fontH = -MulDiv(10, static_cast<int>(newDpi), 72);
                editFont_ = CreateFontW(
                    fontH, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                    DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                    CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS,
                    renderer_.FontFamily().c_str());
                if (editFont_) {
                    SendMessageW(searchEdit_, WM_SETFONT, reinterpret_cast<WPARAM>(editFont_), TRUE);
                }
            }
            ComputeLayout(lastLayout_);
            UpdateSearchEditBoundsAndVisibility();
            Invalidate();
            return 0;
        }

        case WM_SETTINGCHANGE: {
            if (lParam) {
                const wchar_t* setting = reinterpret_cast<const wchar_t*>(lParam);
                if (CompareStringOrdinal(setting, -1, L"ImmersiveColorSet", -1, TRUE) == CSTR_EQUAL) {
                    NotifySystemThemeChanged();
                }
            }
            return 0;
        }

        case WM_TIMER:
            if (wParam == kLiveTimerId) {
                OnLiveTick();
            }
            return 0;

        case WM_COMMAND:
            if (reinterpret_cast<HWND>(lParam) == searchEdit_ && HIWORD(wParam) == EN_CHANGE) {
                SyncSearchTextFromEdit();
                return 0;
            }
            break;

        case WM_CTLCOLOREDIT: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            SetTextColor(hdc, palette_->textPrimary.ToColorRef());
            SetBkColor(hdc, palette_->surface.ToColorRef());
            return reinterpret_cast<LRESULT>(editBgBrush_);
        }

        case WM_MOUSEMOVE: {
            if (!trackingMouseLeave_) {
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd_, 0};
                TrackMouseEvent(&tme);
                trackingMouseLeave_ = true;
            }
            const float scale = GetDpi() / 96.0f;
            HandleMouseMove(
                static_cast<float>(GET_X_LPARAM(lParam)) / scale,
                static_cast<float>(GET_Y_LPARAM(lParam)) / scale);
            return 0;
        }

        case WM_MOUSELEAVE:
            trackingMouseLeave_ = false;
            if (!draggingHistScroll_ && !draggingKeysScroll_) {
                hoveredHit_ = HitId::None;
                hoverChartIndex_ = -1;
                hoveredHistRow_ = -1;
                hoveredKeyRow_ = -1;
                Invalidate();
            }
            return 0;

        case WM_LBUTTONDOWN: {
            const float scale = GetDpi() / 96.0f;
            HandleLeftButtonDown(
                static_cast<float>(GET_X_LPARAM(lParam)) / scale,
                static_cast<float>(GET_Y_LPARAM(lParam)) / scale);
            return 0;
        }

        case WM_LBUTTONUP:
            HandleLeftButtonUp();
            return 0;

        case WM_MOUSEWHEEL:
            HandleMouseWheel(GET_WHEEL_DELTA_WPARAM(wParam));
            return 0;

        case WM_CLOSE:
            if (!allowExit_) {
                Hide();
                return 0;
            }
            SaveWindowSizeIfNormal();
            DestroyWindow(hwnd_);
            return 0;

        case WM_DESTROY:
            KillTimer(hwnd_, kLiveTimerId);
            renderer_.DiscardTarget();
            searchEdit_ = nullptr;
            hwnd_ = nullptr;
            return 0;

        default:
            break;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

} // namespace mcr::ui
