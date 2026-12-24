using System.Diagnostics;
using System.Drawing.Drawing2D;
using MouseClickRecorder.Core;
using MouseClickRecorder.Infrastructure;
using MouseClickRecorder.UI.Controls;

namespace MouseClickRecorder.UI;

public sealed class MainForm : Form
{
    private readonly CounterEngine _engine;
    private readonly SqliteStatsRepository _repository;
    private readonly PersistenceWorker _persistence;
    private readonly SettingsStore _settings;
    private readonly StartupManager _startupManager;
    private readonly Icon _appIcon;

    private readonly Panel _headerPanel;
    private readonly BrandLogoBadge _logoBadge;
    private readonly Label _titleLabel;
    private readonly LiveStatusPill _livePill;
    private readonly SegmentedNavControl _navTabs;
    private readonly PillIconButton _langButton;
    private readonly PillIconButton _themeButton;
    private readonly PillIconButton _actionsButton;
    private readonly ContextMenuStrip _actionsMenu;

    private readonly ToolStripMenuItem _menuImport;
    private readonly ToolStripMenuItem _menuExport;
    private readonly ToolStripMenuItem _menuThemeSystem;
    private readonly ToolStripMenuItem _menuThemeDark;
    private readonly ToolStripMenuItem _menuThemeLight;
    private readonly ToolStripMenuItem _menuStartup;
    private readonly ToolStripMenuItem _menuStartMin;
    private readonly ToolStripMenuItem _menuOpenFolder;

    private readonly Panel _contentHost;
    private readonly Panel _overviewPage;
    private readonly KpiCardControl _kbCard;
    private readonly KpiCardControl _leftCard;
    private readonly KpiCardControl _rightCard;
    private readonly TrendChartControl _chart;
    private readonly DailyHistoryView _historyView;
    private readonly KeyDistributionView _keysView;

    private readonly Panel _statusPanel;
    private readonly Label _statusTodayLabel;
    private readonly Label _statusActiveDaysLabel;
    private readonly Label _statusSavedLabel;

    private readonly System.Windows.Forms.Timer _refreshTimer;

    private List<DailyStats> _cachedDailyRows = [];
    private DateOnly _lastLoadedDate;
    private TotalsSnapshot? _lastRenderedSnapshot;
    private bool _allowExit;
    private bool _isImporting;
    private bool _initialSmartRangeApplied;
    private ThemePalette _palette = ThemeManager.Current;

    public MainForm(
        CounterEngine engine,
        SqliteStatsRepository repository,
        PersistenceWorker persistence,
        SettingsStore settings,
        StartupManager startupManager,
        Icon appIcon)
    {
        _engine = engine;
        _repository = repository;
        _persistence = persistence;
        _settings = settings;
        _startupManager = startupManager;
        _appIcon = appIcon;

        AutoScaleMode = AutoScaleMode.Dpi;
        DoubleBuffered = true;
        MinimumSize = new Size(800, 560);
        Size = new Size(Math.Max(980, _settings.Current.WindowWidth), Math.Max(680, _settings.Current.WindowHeight));
        StartPosition = FormStartPosition.CenterScreen;
        Icon = _appIcon;
        Font = new Font(DrawHelpers.UiFontFamily, 9f);

        _headerPanel = new Panel { Dock = DockStyle.Top, Height = 62 };
        _logoBadge = new BrandLogoBadge();
        _titleLabel = new Label { AutoSize = true, Font = new Font(DrawHelpers.UiFontFamily, 12.2f, FontStyle.Bold) };
        _livePill = new LiveStatusPill();

        _navTabs = new SegmentedNavControl();
        _navTabs.SelectedIndexChanged += (_, _) => SwitchTab(_navTabs.SelectedIndex);

        _langButton = new PillIconButton(PillButtonKind.Text);
        _langButton.Click += (_, _) => ToggleLanguage();

        _themeButton = new PillIconButton(PillButtonKind.ThemeIcon);
        _themeButton.Click += (_, _) => ToggleThemeQuick();

        _actionsButton = new PillIconButton(PillButtonKind.Dots);
        _actionsButton.Click += (_, _) => ShowActionsMenu();

        _headerPanel.Controls.Add(_logoBadge);
        _headerPanel.Controls.Add(_titleLabel);
        _headerPanel.Controls.Add(_livePill);
        _headerPanel.Controls.Add(_navTabs);
        _headerPanel.Controls.Add(_langButton);
        _headerPanel.Controls.Add(_themeButton);
        _headerPanel.Controls.Add(_actionsButton);
        _headerPanel.Paint += OnHeaderPaint;
        _headerPanel.Resize += (_, _) => LayoutHeader();

        // Actions dropdown menu
        _actionsMenu = new ContextMenuStrip { Renderer = new ThemedMenuRenderer(() => _palette) };
        _menuImport = new ToolStripMenuItem();
        _menuImport.Click += async (_, _) => await RunImportDialogAsync();
        _menuExport = new ToolStripMenuItem();
        _menuExport.Click += (_, _) => RunExportDialog();
        _menuThemeSystem = new ToolStripMenuItem();
        _menuThemeSystem.Click += (_, _) => SetThemeMode(ThemeMode.System);
        _menuThemeDark = new ToolStripMenuItem();
        _menuThemeDark.Click += (_, _) => SetThemeMode(ThemeMode.Dark);
        _menuThemeLight = new ToolStripMenuItem();
        _menuThemeLight.Click += (_, _) => SetThemeMode(ThemeMode.Light);
        _menuStartup = new ToolStripMenuItem();
        _menuStartup.Click += (_, _) => ToggleStartup();
        _menuStartMin = new ToolStripMenuItem();
        _menuStartMin.Click += (_, _) => ToggleStartMinimized();
        _menuOpenFolder = new ToolStripMenuItem();
        _menuOpenFolder.Click += (_, _) => OpenDataFolder();

        _actionsMenu.Items.Add(_menuImport);
        _actionsMenu.Items.Add(_menuExport);
        _actionsMenu.Items.Add(new ToolStripSeparator());
        _actionsMenu.Items.Add(_menuThemeSystem);
        _actionsMenu.Items.Add(_menuThemeDark);
        _actionsMenu.Items.Add(_menuThemeLight);
        _actionsMenu.Items.Add(new ToolStripSeparator());
        _actionsMenu.Items.Add(_menuStartup);
        _actionsMenu.Items.Add(_menuStartMin);
        _actionsMenu.Items.Add(new ToolStripSeparator());
        _actionsMenu.Items.Add(_menuOpenFolder);

        // Status bar
        _statusPanel = new Panel { Dock = DockStyle.Bottom, Height = 30 };
        _statusTodayLabel = new Label { AutoSize = true, Font = new Font(DrawHelpers.UiFontFamily, 8.4f) };
        _statusActiveDaysLabel = new Label { AutoSize = true, Font = new Font(DrawHelpers.UiFontFamily, 8.4f) };
        _statusSavedLabel = new Label { AutoSize = true, Font = new Font(DrawHelpers.UiFontFamily, 8.4f) };
        _statusPanel.Controls.Add(_statusTodayLabel);
        _statusPanel.Controls.Add(_statusActiveDaysLabel);
        _statusPanel.Controls.Add(_statusSavedLabel);
        _statusPanel.Paint += OnStatusPaint;
        _statusPanel.Resize += (_, _) => LayoutStatusBar();

        // Views host
        _contentHost = new Panel { Dock = DockStyle.Fill, Padding = new Padding(20, 18, 20, 16) };

        _overviewPage = new Panel { Dock = DockStyle.Fill };
        _kbCard = new KpiCardControl(KpiCardKind.Keyboard);
        _leftCard = new KpiCardControl(KpiCardKind.LeftClick);
        _rightCard = new KpiCardControl(KpiCardKind.RightClick);

        Enum.TryParse(_settings.Current.ChartRange, true, out ChartRange initialRange);
        Enum.TryParse(_settings.Current.ChartGranularity, true, out ChartGranularity initialMode);
        _chart = new TrendChartControl(initialRange, initialMode);
        _chart.RangeChanged += (_, range) =>
        {
            _settings.Current.ChartRange = range.ToString();
            _settings.Save();
            RebuildChart();
        };
        _chart.GranularityChanged += (_, mode) =>
        {
            _settings.Current.ChartGranularity = mode.ToString();
            _settings.Save();
            RebuildChart();
        };

        _overviewPage.Controls.Add(_kbCard);
        _overviewPage.Controls.Add(_leftCard);
        _overviewPage.Controls.Add(_rightCard);
        _overviewPage.Controls.Add(_chart);
        _overviewPage.Resize += (_, _) => LayoutOverview();

        _historyView = new DailyHistoryView { Dock = DockStyle.Fill, Visible = false };
        _historyView.ExportRequested += (_, _) => RunExportDialog();

        _keysView = new KeyDistributionView { Dock = DockStyle.Fill, Visible = false };

        _contentHost.Controls.Add(_overviewPage);
        _contentHost.Controls.Add(_historyView);
        _contentHost.Controls.Add(_keysView);

        Controls.Add(_contentHost);
        Controls.Add(_headerPanel);
        Controls.Add(_statusPanel);

        _refreshTimer = new System.Windows.Forms.Timer { Interval = 500 };
        _refreshTimer.Tick += (_, _) => OnLiveTick();

        ThemeManager.ThemeChanged += OnThemeChanged;
        Localization.LanguageChanged += OnLanguageChanged;

        ApplyLocalization();
        ApplyTheme(ThemeManager.Current);
        ReloadAllDataFromDb();
        SwitchTab(0);
    }

    public void AllowExit() => _allowExit = true;

    public void ShowTab(int index)
    {
        _navTabs.SelectedIndex = index;
        SwitchTab(index);
    }

    public void SetChartView(ChartRange range, ChartGranularity granularity)
    {
        _chart.SetRangeAndModeSilent(range, granularity);
        RebuildChart();
    }

    public async Task TriggerImportAsync() => await RunImportDialogAsync();

    protected override void OnHandleCreated(EventArgs e)
    {
        base.OnHandleCreated(e);
        ThemeManager.ApplyNativeWindowChrome(this, _palette);
    }

    protected override void OnVisibleChanged(EventArgs e)
    {
        base.OnVisibleChanged(e);
        if (Visible && WindowState != FormWindowState.Minimized)
        {
            OnLiveTick();
            if (_navTabs.SelectedIndex == 2)
                _keysView.SetData(_repository.GetKeyDistribution());
            _refreshTimer.Start();
        }
        else
        {
            _refreshTimer.Stop();
        }
    }

    protected override void OnResize(EventArgs e)
    {
        base.OnResize(e);
        if (WindowState == FormWindowState.Minimized)
            _refreshTimer.Stop();
        else if (Visible)
            _refreshTimer.Start();
    }

    protected override void OnFormClosing(FormClosingEventArgs e)
    {
        if (!_allowExit && e.CloseReason == CloseReason.UserClosing)
        {
            e.Cancel = true;
            SaveWindowSizeIfNormal();
            _refreshTimer.Stop();
            Hide();
            return;
        }

        SaveWindowSizeIfNormal();
        _refreshTimer.Stop();
        ThemeManager.ThemeChanged -= OnThemeChanged;
        Localization.LanguageChanged -= OnLanguageChanged;
        base.OnFormClosing(e);
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing)
        {
            _refreshTimer.Dispose();
            _actionsMenu.Dispose();
        }
        base.Dispose(disposing);
    }

    private void SaveWindowSizeIfNormal()
    {
        if (WindowState == FormWindowState.Normal)
        {
            _settings.Current.WindowWidth = Width;
            _settings.Current.WindowHeight = Height;
            _settings.Save();
        }
    }

    private void OnThemeChanged(object? sender, EventArgs e)
    {
        if (IsDisposed) return;
        ApplyTheme(ThemeManager.Current);
    }

    private void OnLanguageChanged(object? sender, EventArgs e)
    {
        if (IsDisposed) return;
        _lastRenderedSnapshot = null;
        ApplyLocalization();
        OnLiveTick();
    }

    private void ApplyTheme(ThemePalette palette)
    {
        _palette = palette;
        BackColor = palette.Background;
        ForeColor = palette.TextPrimary;

        _headerPanel.BackColor = palette.HeaderBackground;
        _logoBadge.ApplyTheme(palette);
        _titleLabel.BackColor = palette.HeaderBackground;
        _titleLabel.ForeColor = palette.TextPrimary;
        _livePill.ApplyTheme(palette);
        _navTabs.ApplyTheme(palette);
        _langButton.ApplyTheme(palette);
        _themeButton.ApplyTheme(palette);
        _actionsButton.ApplyTheme(palette);

        _actionsMenu.BackColor = palette.Surface;
        _actionsMenu.ForeColor = palette.TextPrimary;

        _contentHost.BackColor = palette.Background;
        _overviewPage.BackColor = palette.Background;
        _kbCard.ApplyTheme(palette);
        _leftCard.ApplyTheme(palette);
        _rightCard.ApplyTheme(palette);
        _chart.ApplyTheme(palette);
        _historyView.ApplyTheme(palette);
        _keysView.ApplyTheme(palette);

        _statusPanel.BackColor = palette.StatusBackground;
        _statusTodayLabel.BackColor = palette.StatusBackground;
        _statusTodayLabel.ForeColor = palette.TextSecondary;
        _statusActiveDaysLabel.BackColor = palette.StatusBackground;
        _statusActiveDaysLabel.ForeColor = palette.TextSecondary;
        _statusSavedLabel.BackColor = palette.StatusBackground;
        _statusSavedLabel.ForeColor = palette.TextMuted;

        ThemeManager.ApplyNativeWindowChrome(this, palette);
        _themeButton.ToolTipText = palette.IsDark ? Localization.T("ThemeTooltipDark") : Localization.T("ThemeTooltipLight");
        _headerPanel.Invalidate();
        _statusPanel.Invalidate();
    }

    private void ApplyLocalization()
    {
        Text = Localization.T("AppTitle");
        _titleLabel.Text = Localization.T("AppTitle");
        _livePill.SetText(Localization.T("Live"));
        _navTabs.SetItems([
            Localization.T("NavOverview"),
            Localization.T("NavHistory"),
            Localization.T("NavKeys")
        ]);
        _langButton.SetText(Localization.T("LangSwitch"));
        _themeButton.ToolTipText = _palette.IsDark ? Localization.T("ThemeTooltipDark") : Localization.T("ThemeTooltipLight");

        _kbCard.SetLabels(Localization.T("CardKeyboard"), Localization.T("Today"), Localization.T("AllTime"));
        _leftCard.SetLabels(Localization.T("CardLeftClick"), Localization.T("Today"), Localization.T("AllTime"));
        _rightCard.SetLabels(Localization.T("CardRightClick"), Localization.T("Today"), Localization.T("AllTime"));

        _chart.ApplyLocalization();
        _historyView.ApplyLocalization();
        _keysView.ApplyLocalization();

        _menuImport.Text = Localization.T("MenuImport");
        _menuExport.Text = Localization.T("MenuExport");
        _menuThemeSystem.Text = Localization.T("MenuThemeSystem");
        _menuThemeDark.Text = Localization.T("MenuThemeDark");
        _menuThemeLight.Text = Localization.T("MenuThemeLight");
        _menuStartup.Text = Localization.T("MenuStartup");
        _menuStartMin.Text = Localization.T("MenuStartMin");
        _menuOpenFolder.Text = Localization.T("MenuOpenFolder");

        LayoutHeader();
        LayoutStatusBar();
    }

    private void SwitchTab(int index)
    {
        _overviewPage.Visible = index == 0;
        _historyView.Visible = index == 1;
        _keysView.Visible = index == 2;

        if (index == 2)
        {
            _persistence.FlushNow();
            _keysView.SetData(_repository.GetKeyDistribution());
        }
        else if (index == 1)
        {
            var snap = _engine.GetSnapshot();
            _historyView.UpdateTodayLive(snap.CurrentDate, snap.TodayKeyboard, snap.TodayLeft, snap.TodayRight);
        }
        else
        {
            LayoutOverview();
        }
    }

    private void ReloadAllDataFromDb()
    {
        _persistence.FlushNow();
        TotalsSnapshot snap = _engine.GetSnapshot();
        _lastLoadedDate = snap.CurrentDate;
        _cachedDailyRows = _repository.GetAllDailyStats();

        EnsureTodayInCache(snap);
        ApplySmartInitialRangeIfNeeded(snap);
        _historyView.SetData(_cachedDailyRows, snap.CurrentDate);
        _keysView.SetData(_repository.GetKeyDistribution());
        RebuildChart();
        _lastRenderedSnapshot = snap;
        UpdateKpisAndStatus(snap);
    }

    private void ApplySmartInitialRangeIfNeeded(TotalsSnapshot snap)
    {
        if (_initialSmartRangeApplied)
            return;

        _initialSmartRangeApplied = true;
        var currentSeries = ChartAggregator.BuildSeries(_cachedDailyRows, snap.CurrentDate, _chart.Range, _chart.Granularity);
        long windowActivity = currentSeries.Sum(p => p.Keyboard + p.LeftClick + p.RightClick);
        bool hasHistoricalData = _cachedDailyRows.Any(r => r.Total > 0);

        if (windowActivity == 0 && hasHistoricalData)
        {
            DateOnly earliest = _cachedDailyRows.Where(r => r.Total > 0).Min(r => r.Date);
            int spanDays = snap.CurrentDate.DayNumber - earliest.DayNumber;
            ChartGranularity smartMode = spanDays > 90 ? ChartGranularity.Weekly : ChartGranularity.Daily;
            _chart.SetRangeAndModeSilent(ChartRange.AllTime, smartMode);
        }
    }

    private void OnLiveTick()
    {
        TotalsSnapshot snap = _engine.GetSnapshot();
        if (snap.CurrentDate != _lastLoadedDate)
        {
            _persistence.FlushNow();
            ReloadAllDataFromDb();
            return;
        }

        if (snap == _lastRenderedSnapshot)
            return;

        bool countsChanged = _lastRenderedSnapshot is null
            || snap.TodayKeyboard != _lastRenderedSnapshot.TodayKeyboard
            || snap.TodayLeft != _lastRenderedSnapshot.TodayLeft
            || snap.TodayRight != _lastRenderedSnapshot.TodayRight
            || snap.TotalKeyboard != _lastRenderedSnapshot.TotalKeyboard
            || snap.TotalLeft != _lastRenderedSnapshot.TotalLeft
            || snap.TotalRight != _lastRenderedSnapshot.TotalRight;

        _lastRenderedSnapshot = snap;
        UpdateKpisAndStatus(snap);

        if (!countsChanged)
            return;

        EnsureTodayInCache(snap);
        if (_overviewPage.Visible)
            RebuildChart();
        else if (_historyView.Visible)
            _historyView.UpdateTodayLive(snap.CurrentDate, snap.TodayKeyboard, snap.TodayLeft, snap.TodayRight);
    }

    private void EnsureTodayInCache(TotalsSnapshot snap)
    {
        int idx = _cachedDailyRows.FindIndex(r => r.Date == snap.CurrentDate);
        var todayStats = new DailyStats(snap.CurrentDate, snap.TodayKeyboard, snap.TodayLeft, snap.TodayRight);
        if (idx >= 0)
            _cachedDailyRows[idx] = todayStats;
        else
            _cachedDailyRows.Insert(0, todayStats);
    }

    private void RebuildChart()
    {
        TotalsSnapshot snap = _engine.GetSnapshot();
        var points = ChartAggregator.BuildSeries(_cachedDailyRows, snap.CurrentDate, _chart.Range, _chart.Granularity);
        _chart.SetSeries(points);
    }

    private void UpdateKpisAndStatus(TotalsSnapshot snap)
    {
        _kbCard.SetValues(snap.TodayKeyboard, snap.TotalKeyboard);
        _leftCard.SetValues(snap.TodayLeft, snap.TotalLeft);
        _rightCard.SetValues(snap.TodayRight, snap.TotalRight);

        _statusTodayLabel.Text = Localization.F("StatusToday", snap.TodayTotal);
        _statusActiveDaysLabel.Text = Localization.F("StatusActiveDays", snap.ActiveDays);
        _statusSavedLabel.Text = snap.LastSavedUtc.HasValue
            ? Localization.F("StatusSaved", snap.LastSavedUtc.Value.ToLocalTime().ToString("HH:mm:ss"))
            : Localization.T("StatusNotSavedYet");

        LayoutStatusBar();
    }

    private void ToggleLanguage()
    {
        AppLanguage next = Localization.Current == AppLanguage.En ? AppLanguage.Zh : AppLanguage.En;
        _settings.Current.Language = Localization.ToCode(next);
        _settings.Save();
        Localization.SetLanguage(next);
    }

    private void ToggleThemeQuick()
    {
        ThemeMode next = _palette.IsDark ? ThemeMode.Light : ThemeMode.Dark;
        SetThemeMode(next);
    }

    private void SetThemeMode(ThemeMode mode)
    {
        _settings.Current.Theme = ThemeManager.ToConfigValue(mode);
        _settings.Save();
        ThemeManager.SetMode(mode);
    }

    private void ShowActionsMenu()
    {
        _menuThemeSystem.Checked = ThemeManager.CurrentMode == ThemeMode.System;
        _menuThemeDark.Checked = ThemeManager.CurrentMode == ThemeMode.Dark;
        _menuThemeLight.Checked = ThemeManager.CurrentMode == ThemeMode.Light;
        _menuStartup.Checked = _startupManager.IsEnabled();
        _menuStartMin.Checked = _settings.Current.StartMinimized;

        Point screenPt = _actionsButton.PointToScreen(new Point(_actionsButton.Width, _actionsButton.Height + 4));
        _actionsMenu.Show(screenPt, ToolStripDropDownDirection.BelowLeft);
    }

    private void ToggleStartup()
    {
        try
        {
            _startupManager.SetEnabled(!_startupManager.IsEnabled());
        }
        catch (Exception ex)
        {
            MessageBox.Show(this, ex.Message, Localization.T("StartupErrorTitle"), MessageBoxButtons.OK, MessageBoxIcon.Error);
        }
    }

    private void ToggleStartMinimized()
    {
        _settings.Current.StartMinimized = !_settings.Current.StartMinimized;
        _settings.Save();
    }

    private static void OpenDataFolder()
    {
        try
        {
            Process.Start(new ProcessStartInfo("explorer.exe", AppContext.BaseDirectory) { UseShellExecute = true });
        }
        catch
        {
            // Ignore shell launch errors.
        }
    }

    private async Task RunImportDialogAsync()
    {
        if (_isImporting)
            return;

        using var dialog = new OpenFileDialog
        {
            Title = Localization.T("ImportDialogTitle"),
            Filter = Localization.T("ImportFilter"),
            FileName = "mouse_clicker.txt"
        };

        if (dialog.ShowDialog(this) != DialogResult.OK)
            return;

        _isImporting = true;
        Cursor = Cursors.WaitCursor;
        try
        {
            _persistence.FlushNow(forceTodaySnapshot: true);
            string selectedFile = dialog.FileName;
            bool isSqlite = string.Equals(Path.GetExtension(selectedFile), ".db", StringComparison.OrdinalIgnoreCase);

            ImportResult result = await Task.Run(() =>
                isSqlite ? _repository.ImportFromSqliteDatabase(selectedFile) : _repository.ImportLegacyCsv(selectedFile));

            if (!result.Success)
            {
                MessageBox.Show(this, result.ErrorMessage ?? "Unknown error.",
                    Localization.T("ImportErrorTitle"), MessageBoxButtons.OK, MessageBoxIcon.Error);
                return;
            }

            DateOnly today = DateOnly.FromDateTime(DateTime.Now);
            DailyStats? todayStats = _repository.GetDailyStats(today);
            var (histKb, histLeft, histRight, histDays) = _repository.GetHistoricalTotalsExcluding(today);
            _engine.ReloadTotals(today, todayStats, histKb, histLeft, histRight, histDays);

            _initialSmartRangeApplied = false;
            ReloadAllDataFromDb();

            string body = isSqlite
                ? Localization.F("ImportDbSuccessBody", result.ImportedCount, result.SkippedCount)
                : Localization.F("ImportSuccessBody", result.ImportedCount, result.SkippedCount, result.HomeKeyPresses);

            MessageBox.Show(this, body, Localization.T("ImportSuccessTitle"), MessageBoxButtons.OK, MessageBoxIcon.Information);
        }
        finally
        {
            Cursor = Cursors.Default;
            _isImporting = false;
        }
    }

    private void RunExportDialog()
    {
        using var dialog = new SaveFileDialog
        {
            Title = Localization.T("ExportDialogTitle"),
            Filter = Localization.T("ExportFilter"),
            FileName = $"mouse_counter_export_{DateTime.Now:yyyyMMdd}.csv"
        };

        if (dialog.ShowDialog(this) != DialogResult.OK)
            return;

        try
        {
            _persistence.FlushNow(forceTodaySnapshot: true);
            _repository.ExportDailyCsv(dialog.FileName);
            MessageBox.Show(this, Localization.F("ExportSuccessBody", dialog.FileName),
                Localization.T("ExportSuccessTitle"), MessageBoxButtons.OK, MessageBoxIcon.Information);
        }
        catch (Exception ex)
        {
            MessageBox.Show(this, ex.Message, Localization.T("ExportErrorTitle"), MessageBoxButtons.OK, MessageBoxIcon.Error);
        }
    }

    private void LayoutHeader()
    {
        float scale = DeviceDpi / 96f;
        _headerPanel.Height = (int)(62 * scale);
        int padX = (int)(20 * scale);

        int iconSize = (int)(30 * scale);
        _logoBadge.SetBounds(padX, (_headerPanel.Height - iconSize) / 2, iconSize, iconSize);
        _titleLabel.Location = new Point(_logoBadge.Right + (int)(10 * scale), (_headerPanel.Height - _titleLabel.Height) / 2);
        _livePill.Location = new Point(_titleLabel.Right + (int)(10 * scale), (_headerPanel.Height - _livePill.Height) / 2);

        int btnSize = (int)(34 * scale);
        int btnY = (_headerPanel.Height - btnSize) / 2;
        int gap = (int)(7 * scale);

        _actionsButton.SetBounds(_headerPanel.Width - padX - btnSize, btnY, btnSize, btnSize);
        _themeButton.SetBounds(_actionsButton.Left - gap - btnSize, btnY, btnSize, btnSize);
        _langButton.SetBounds(_themeButton.Left - gap - (int)(46 * scale), btnY, (int)(46 * scale), btnSize);

        _navTabs.UpdatePreferredWidth();
        int leftLimit = _livePill.Right + (int)(16 * scale);
        int rightLimit = _langButton.Left - (int)(16 * scale);
        int centeredX = (_headerPanel.Width - _navTabs.Width) / 2;
        int navX = Math.Clamp(centeredX, leftLimit, Math.Max(leftLimit, rightLimit - _navTabs.Width));
        _livePill.Visible = navX + _navTabs.Width <= rightLimit + 2;
        if (!_livePill.Visible)
        {
            int fallbackLeft = _titleLabel.Right + (int)(12 * scale);
            navX = Math.Max(fallbackLeft, Math.Min(centeredX, rightLimit - _navTabs.Width));
        }

        _navTabs.Location = new Point(navX, (_headerPanel.Height - _navTabs.Height) / 2);
        _headerPanel.Invalidate();
    }

    private void LayoutOverview()
    {
        float scale = DeviceDpi / 96f;
        int gap = (int)(16 * scale);
        int cardHeight = (int)(146 * scale);
        int totalW = _overviewPage.ClientSize.Width;
        int totalH = _overviewPage.ClientSize.Height;
        int cardW = Math.Max(140, (totalW - gap * 2) / 3);

        _kbCard.SetBounds(0, 0, cardW, cardHeight);
        _leftCard.SetBounds(cardW + gap, 0, cardW, cardHeight);
        _rightCard.SetBounds((cardW + gap) * 2, 0, Math.Max(140, totalW - (cardW + gap) * 2), cardHeight);

        int chartTop = cardHeight + gap;
        _chart.SetBounds(0, chartTop, Math.Max(100, totalW), Math.Max(160, totalH - chartTop));
    }

    private void LayoutStatusBar()
    {
        float scale = DeviceDpi / 96f;
        _statusPanel.Height = (int)(30 * scale);
        int padX = (int)(20 * scale);
        int y = (_statusPanel.Height - _statusTodayLabel.Height) / 2;

        _statusTodayLabel.Location = new Point(padX, y);
        _statusActiveDaysLabel.Location = new Point(_statusTodayLabel.Right + (int)(22 * scale), y);
        _statusSavedLabel.Location = new Point(_statusPanel.Width - padX - _statusSavedLabel.Width, y);
    }

    private void OnHeaderPaint(object? sender, PaintEventArgs e)
    {
        using var borderPen = new Pen(_palette.Border);
        e.Graphics.DrawLine(borderPen, 0, _headerPanel.Height - 1, _headerPanel.Width, _headerPanel.Height - 1);
    }

    private void OnStatusPaint(object? sender, PaintEventArgs e)
    {
        using var borderPen = new Pen(_palette.Border);
        e.Graphics.DrawLine(borderPen, 0, 0, _statusPanel.Width, 0);
    }

    private sealed class BrandLogoBadge : Control
    {
        private ThemePalette _palette = ThemeManager.Current;

        public BrandLogoBadge()
        {
            SetStyle(
                ControlStyles.AllPaintingInWmPaint |
                ControlStyles.OptimizedDoubleBuffer |
                ControlStyles.ResizeRedraw |
                ControlStyles.UserPaint,
                true);
        }

        public void ApplyTheme(ThemePalette palette)
        {
            _palette = palette;
            Invalidate();
        }

        protected override void OnPaint(PaintEventArgs e)
        {
            base.OnPaint(e);
            Graphics g = e.Graphics;
            g.SmoothingMode = SmoothingMode.AntiAlias;

            using (var bg = new SolidBrush(Parent?.BackColor ?? _palette.HeaderBackground))
                g.FillRectangle(bg, ClientRectangle);

            float scale = DeviceDpi / 96f;
            var rect = new RectangleF(1f, 1f, Width - 2f, Height - 2f);
            using var path = DrawHelpers.CreateRoundedRectPath(rect, 9f * scale);
            using (var grad = new LinearGradientBrush(rect, _palette.AccentKeyboard, _palette.AccentLeft, LinearGradientMode.ForwardDiagonal))
                g.FillPath(grad, path);

            float pad = 6.5f * scale;
            var mouseRect = new RectangleF(pad, pad, Width - pad * 2f, Height - pad * 2f);
            DrawHelpers.DrawMouseButtonIcon(g, mouseRect, Color.White, isLeft: true);
        }
    }

    private sealed class LiveStatusPill : Control
    {
        private string _text = "Live";
        private ThemePalette _palette = ThemeManager.Current;

        public LiveStatusPill()
        {
            SetStyle(
                ControlStyles.AllPaintingInWmPaint |
                ControlStyles.OptimizedDoubleBuffer |
                ControlStyles.ResizeRedraw |
                ControlStyles.UserPaint,
                true);
        }

        public void SetText(string text)
        {
            _text = text;
            float scale = DeviceDpi / 96f;
            using var font = new Font(DrawHelpers.UiFontFamily, 7.8f, FontStyle.Bold);
            Size sz = TextRenderer.MeasureText(_text, font);
            Size = new Size(sz.Width + (int)(26 * scale), (int)(22 * scale));
            Invalidate();
        }

        public void ApplyTheme(ThemePalette palette)
        {
            _palette = palette;
            Invalidate();
        }

        protected override void OnPaint(PaintEventArgs e)
        {
            base.OnPaint(e);
            Graphics g = e.Graphics;
            g.SmoothingMode = SmoothingMode.AntiAlias;
            g.TextRenderingHint = System.Drawing.Text.TextRenderingHint.ClearTypeGridFit;

            using (var bg = new SolidBrush(Parent?.BackColor ?? _palette.HeaderBackground))
                g.FillRectangle(bg, ClientRectangle);

            float scale = DeviceDpi / 96f;
            var rect = new RectangleF(0.5f, 0.5f, Width - 1f, Height - 1f);
            DrawHelpers.FillRoundedRect(g, rect, rect.Height / 2f, Color.FromArgb(_palette.IsDark ? 34 : 22, _palette.LiveDot));
            DrawHelpers.DrawRoundedRect(g, rect, rect.Height / 2f, Color.FromArgb(90, _palette.LiveDot));

            float dot = 6.5f * scale;
            float dotX = 9f * scale;
            float dotY = (Height - dot) / 2f;
            using (var halo = new SolidBrush(Color.FromArgb(65, _palette.LiveDot)))
                g.FillEllipse(halo, dotX - 2, dotY - 2, dot + 4, dot + 4);
            using (var core = new SolidBrush(_palette.LiveDot))
                g.FillEllipse(core, dotX, dotY, dot, dot);

            using var font = new Font(DrawHelpers.UiFontFamily, 7.8f, FontStyle.Bold);
            var textRect = new Rectangle((int)(dotX + dot + 5 * scale), 0, Width - (int)(dotX + dot + 8 * scale), Height);
            TextRenderer.DrawText(g, _text, font, textRect, _palette.LiveDot,
                TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix | TextFormatFlags.SingleLine);
        }
    }

    private enum PillButtonKind
    {
        Text,
        ThemeIcon,
        Dots
    }

    private sealed class PillIconButton : Control
    {
        private readonly PillButtonKind _kind;
        private readonly ToolTip _toolTip = new();
        private ThemePalette _palette = ThemeManager.Current;
        private string _text = string.Empty;
        private bool _hovered;

        public string ToolTipText
        {
            set => _toolTip.SetToolTip(this, value);
        }

        public PillIconButton(PillButtonKind kind)
        {
            _kind = kind;
            SetStyle(
                ControlStyles.AllPaintingInWmPaint |
                ControlStyles.OptimizedDoubleBuffer |
                ControlStyles.ResizeRedraw |
                ControlStyles.UserPaint,
                true);
            Cursor = Cursors.Hand;
        }

        public void SetText(string text)
        {
            _text = text;
            Invalidate();
        }

        public void ApplyTheme(ThemePalette palette)
        {
            _palette = palette;
            Invalidate();
        }

        protected override void OnMouseEnter(EventArgs e) { base.OnMouseEnter(e); _hovered = true; Invalidate(); }
        protected override void OnMouseLeave(EventArgs e) { base.OnMouseLeave(e); _hovered = false; Invalidate(); }

        protected override void OnPaint(PaintEventArgs e)
        {
            base.OnPaint(e);
            Graphics g = e.Graphics;
            g.SmoothingMode = SmoothingMode.AntiAlias;
            g.TextRenderingHint = System.Drawing.Text.TextRenderingHint.ClearTypeGridFit;

            using (var bg = new SolidBrush(Parent?.BackColor ?? _palette.HeaderBackground))
                g.FillRectangle(bg, ClientRectangle);

            float scale = DeviceDpi / 96f;
            var rect = new RectangleF(0.5f, 0.5f, Width - 1f, Height - 1f);
            DrawHelpers.FillRoundedRect(g, rect, 8f * scale, _hovered ? _palette.SurfaceHover : _palette.SurfaceAlt);
            DrawHelpers.DrawRoundedRect(g, rect, 8f * scale, _hovered ? Color.FromArgb(120, _palette.AccentPrimary) : _palette.Border);

            switch (_kind)
            {
                case PillButtonKind.Text:
                    using (var font = new Font(DrawHelpers.UiFontFamily, 8.5f, FontStyle.Bold))
                        TextRenderer.DrawText(g, _text, font, ClientRectangle, _palette.TextPrimary,
                            TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix | TextFormatFlags.SingleLine);
                    break;

                case PillButtonKind.ThemeIcon:
                    float pad = 9f * scale;
                    var iconRect = new RectangleF(pad, pad, Width - pad * 2f, Height - pad * 2f);
                    if (_palette.IsDark)
                        DrawHelpers.DrawSunIcon(g, iconRect, _palette.TextPrimary);
                    else
                        DrawHelpers.DrawMoonIcon(g, iconRect, _palette.TextPrimary);
                    break;

                case PillButtonKind.Dots:
                    float dot = 3.5f * scale;
                    float cy = Height / 2f - dot / 2f;
                    float cx = Width / 2f;
                    float spacing = 6f * scale;
                    using (var brush = new SolidBrush(_palette.TextPrimary))
                    {
                        g.FillEllipse(brush, cx - spacing - dot / 2f, cy, dot, dot);
                        g.FillEllipse(brush, cx - dot / 2f, cy, dot, dot);
                        g.FillEllipse(brush, cx + spacing - dot / 2f, cy, dot, dot);
                    }
                    break;
            }
        }

        protected override void Dispose(bool disposing)
        {
            if (disposing)
                _toolTip.Dispose();
            base.Dispose(disposing);
        }
    }
}
