using System.Reflection;
using Microsoft.Win32;
using MouseClickRecorder.Core;
using MouseClickRecorder.Infrastructure;

namespace MouseClickRecorder.UI;

public sealed class TrayAppContext : ApplicationContext
{
    private readonly AppLogger _logger;
    private readonly SettingsStore _settings;
    private readonly SqliteStatsRepository _repository;
    private readonly CounterEngine _engine;
    private readonly PersistenceWorker _persistence;
    private readonly GlobalInputHookService _hookService;
    private readonly StartupManager _startupManager;
    private readonly SingleInstanceGuard _singleInstance;
    private readonly SynchronizationContext _uiContext;
    private readonly Icon _appIcon;

    private readonly NotifyIcon _trayIcon;
    private readonly ContextMenuStrip _trayMenu;
    private readonly ToolStripMenuItem _openItem;
    private readonly ToolStripMenuItem _todayItem;
    private readonly ToolStripMenuItem _keysItem;
    private readonly ToolStripMenuItem _importItem;
    private readonly ToolStripMenuItem _startupItem;
    private readonly ToolStripMenuItem _exitItem;

    private MainForm? _mainForm;
    private bool _exiting;

    public TrayAppContext(SingleInstanceGuard singleInstance)
    {
        _singleInstance = singleInstance;
        _uiContext = SynchronizationContext.Current ?? new WindowsFormsSynchronizationContext();

        _logger = new AppLogger();
        _settings = new SettingsStore(logger: _logger);
        _startupManager = new StartupManager();

        Localization.SetLanguage(Localization.Parse(_settings.Current.Language));
        ThemeManager.SetMode(ThemeManager.Parse(_settings.Current.Theme));

        string dbPath = Path.Combine(AppContext.BaseDirectory, "mouse_clicker.db");
        _repository = new SqliteStatsRepository(dbPath, _logger);

        DateOnly today = DateOnly.FromDateTime(DateTime.Now);
        DailyStats? todayStats = _repository.GetDailyStats(today);
        var (histKb, histLeft, histRight, histDays) = _repository.GetHistoricalTotalsExcluding(today);

        _engine = new CounterEngine(syncEventThreshold: _settings.Current.SyncEventThreshold);
        _engine.Initialize(today, todayStats, histKb, histLeft, histRight, histDays);

        _persistence = new PersistenceWorker(_engine, _repository, _settings.Current.SyncInterval, _logger);
        _persistence.Start();

        _hookService = new GlobalInputHookService(_engine, _persistence.SignalFlush, _logger);
        _hookService.Start();

        _appIcon = LoadEmbeddedIcon();

        _trayMenu = new ContextMenuStrip { Renderer = new ThemedMenuRenderer(() => ThemeManager.Current) };
        _openItem = new ToolStripMenuItem { Font = new Font("Segoe UI", 9f, FontStyle.Bold) };
        _openItem.Click += (_, _) => ShowMainWindow(0);

        _todayItem = new ToolStripMenuItem { Enabled = false };

        _keysItem = new ToolStripMenuItem();
        _keysItem.Click += (_, _) => ShowMainWindow(2);

        _importItem = new ToolStripMenuItem();
        _importItem.Click += async (_, _) =>
        {
            ShowMainWindow(0);
            if (_mainForm is not null)
                await _mainForm.TriggerImportAsync();
        };

        _startupItem = new ToolStripMenuItem();
        _startupItem.Click += (_, _) => ToggleStartup();

        _exitItem = new ToolStripMenuItem();
        _exitItem.Click += (_, _) => ExitApplication();

        _trayMenu.Items.Add(_openItem);
        _trayMenu.Items.Add(_todayItem);
        _trayMenu.Items.Add(new ToolStripSeparator());
        _trayMenu.Items.Add(_keysItem);
        _trayMenu.Items.Add(_importItem);
        _trayMenu.Items.Add(_startupItem);
        _trayMenu.Items.Add(new ToolStripSeparator());
        _trayMenu.Items.Add(_exitItem);
        _trayMenu.Opening += OnTrayMenuOpening;

        _trayIcon = new NotifyIcon
        {
            Text = "Mouse Counter",
            Icon = _appIcon,
            ContextMenuStrip = _trayMenu,
            Visible = true
        };
        _trayIcon.DoubleClick += (_, _) => ShowMainWindow(0);

        Localization.LanguageChanged += OnLanguageChanged;
        SystemEvents.UserPreferenceChanged += OnUserPreferenceChanged;
        SystemEvents.SessionEnding += OnSessionEnding;
        _singleInstance.ActivateRequested += OnActivateRequested;

        ApplyLocalization();
        _logger.Info("MouseClickRecorder started.");

        if (!_settings.Current.StartMinimized)
            ShowMainWindow(0);
    }

    private void OnLanguageChanged(object? sender, EventArgs e) => ApplyLocalization();

    private void OnUserPreferenceChanged(object? sender, UserPreferenceChangedEventArgs e)
    {
        if (e.Category == UserPreferenceCategory.General)
        {
            _uiContext.Post(_ => ThemeManager.NotifySystemThemeChanged(), null);
        }
    }

    private void OnSessionEnding(object? sender, SessionEndingEventArgs e)
    {
        _logger.Info($"Windows session ending ({e.Reason}); flushing counters.");
        _persistence.FlushNow(forceTodaySnapshot: true);
    }

    private void OnActivateRequested(object? sender, EventArgs e)
    {
        _uiContext.Post(_ => ShowMainWindow(0), null);
    }

    private void OnTrayMenuOpening(object? sender, System.ComponentModel.CancelEventArgs e)
    {
        TotalsSnapshot snap = _engine.GetSnapshot();
        _todayItem.Text = Localization.F("TrayTodayFmt", snap.TodayKeyboard, snap.TodayLeft, snap.TodayRight);
        _startupItem.Checked = _startupManager.IsEnabled();
    }

    private void ApplyLocalization()
    {
        _openItem.Text = Localization.T("TrayOpen");
        _keysItem.Text = Localization.T("TrayKeys");
        _importItem.Text = Localization.T("TrayImport");
        _startupItem.Text = Localization.T("MenuStartup");
        _exitItem.Text = Localization.T("TrayExit");
        TotalsSnapshot snap = _engine.GetSnapshot();
        _todayItem.Text = Localization.F("TrayTodayFmt", snap.TodayKeyboard, snap.TodayLeft, snap.TodayRight);
    }

    private void ShowMainWindow(int tabIndex)
    {
        if (_exiting)
            return;

        if (_mainForm is null || _mainForm.IsDisposed)
        {
            _mainForm = new MainForm(_engine, _repository, _persistence, _settings, _startupManager, _appIcon);
        }

        _mainForm.ShowTab(tabIndex);
        if (!_mainForm.Visible)
            _mainForm.Show();
        if (_mainForm.WindowState == FormWindowState.Minimized)
            _mainForm.WindowState = FormWindowState.Normal;
        _mainForm.BringToFront();
        _mainForm.Activate();
    }

    private void ToggleStartup()
    {
        try
        {
            _startupManager.SetEnabled(!_startupManager.IsEnabled());
        }
        catch (Exception ex)
        {
            _logger.Error("Failed toggling startup setting from tray", ex);
            MessageBox.Show(ex.Message, Localization.T("StartupErrorTitle"), MessageBoxButtons.OK, MessageBoxIcon.Error);
        }
    }

    private void ExitApplication()
    {
        if (_exiting)
            return;

        _exiting = true;
        _logger.Info("Shutting down MouseClickRecorder.");

        Localization.LanguageChanged -= OnLanguageChanged;
        SystemEvents.UserPreferenceChanged -= OnUserPreferenceChanged;
        SystemEvents.SessionEnding -= OnSessionEnding;
        _singleInstance.ActivateRequested -= OnActivateRequested;

        if (_mainForm is not null && !_mainForm.IsDisposed)
        {
            _mainForm.AllowExit();
            _mainForm.Close();
            _mainForm.Dispose();
            _mainForm = null;
        }

        // Order matters: stop hooks first, flush final batch, checkpoint & close DB.
        _hookService.Dispose();
        _persistence.Dispose();
        _repository.Dispose();

        _trayIcon.Visible = false;
        _trayIcon.Dispose();
        _trayMenu.Dispose();
        _appIcon.Dispose();
        _logger.Dispose();

        ExitThread();
    }

    private static Icon LoadEmbeddedIcon()
    {
        try
        {
            Assembly asm = Assembly.GetExecutingAssembly();
            using Stream? stream = asm.GetManifestResourceStream("MouseClickRecorder.Resources.mouse.ico");
            if (stream is not null)
                return new Icon(stream);
        }
        catch
        {
            // Fall back to system icon.
        }

        return (Icon)SystemIcons.Application.Clone();
    }
}
