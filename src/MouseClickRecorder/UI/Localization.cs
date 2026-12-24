namespace MouseClickRecorder.UI;

public enum AppLanguage
{
    En,
    Zh
}

public static class Localization
{
    private static readonly Dictionary<string, (string En, string Zh)> Strings = new(StringComparer.Ordinal)
    {
        ["AppTitle"] = ("Mouse Counter", "键鼠计数器"),
        ["Live"] = ("Live", "实时监控中"),
        ["NavOverview"] = ("Overview", "总览"),
        ["NavHistory"] = ("History", "历史记录"),
        ["NavKeys"] = ("Keys", "按键分布"),

        ["CardKeyboard"] = ("Keyboard", "键盘按键"),
        ["CardLeftClick"] = ("Left Click", "鼠标左键"),
        ["CardRightClick"] = ("Right Click", "鼠标右键"),
        ["Today"] = ("Today", "今日"),
        ["AllTime"] = ("All-time", "累计"),

        ["ChartTitle"] = ("Activity Trend", "活动趋势"),
        ["ChartInsightDaily"] = ("Peak {0}  ·  Avg {1}/day", "峰值 {0}  ·  日均 {1}"),
        ["ChartInsightWeekly"] = ("Peak {0}  ·  Avg {1}/wk", "峰值 {0}  ·  周均 {1}"),
        ["Range7D"] = ("7D", "7天"),
        ["Range30D"] = ("30D", "30天"),
        ["Range1Y"] = ("1Y", "1年"),
        ["RangeAll"] = ("All", "全部"),
        ["ModeDaily"] = ("Daily", "按日"),
        ["ModeWeekly"] = ("Weekly", "按周"),
        ["ChartEmpty"] = ("No activity recorded yet. Start typing or clicking!", "暂无统计数据，开始打字或点击即可记录！"),
        ["TotalLabel"] = ("Total", "总计"),

        ["SearchDate"] = ("Search date (e.g. 2026-03)...", "搜索日期（如 2026-03）..."),
        ["SearchKey"] = ("Search key name...", "搜索按键名称..."),
        ["ExportCsv"] = ("Export CSV", "导出 CSV"),
        ["ColDate"] = ("Date", "日期"),
        ["ColKeyboard"] = ("Keyboard", "键盘按键"),
        ["ColLeft"] = ("Left Click", "鼠标左键"),
        ["ColRight"] = ("Right Click", "鼠标右键"),
        ["ColTotal"] = ("Total", "总计"),
        ["HistorySummary"] = ("{0:N0} days  ·  {1:N0} events", "{0:N0} 天  ·  {1:N0} 次操作"),
        ["KeysSummary"] = ("{0:N0} keys  ·  {1:N0} presses", "{0:N0} 个按键  ·  {1:N0} 次按压"),
        ["KeysEmpty"] = ("No key presses recorded yet.", "暂无按键分布数据。"),
        ["KeyColRank"] = ("#", "#"),
        ["KeyColKey"] = ("Key", "按键"),
        ["KeyColDist"] = ("Distribution", "分布比例"),
        ["KeyColPresses"] = ("Presses", "按压次数"),
        ["KeyColShare"] = ("Share", "占比"),

        ["StatusToday"] = ("Today: {0:N0}", "今日总计: {0:N0}"),
        ["StatusActiveDays"] = ("Active Days: {0:N0}", "活跃天数: {0:N0}"),
        ["StatusSaved"] = ("Saved {0}", "已保存 {0}"),
        ["StatusNotSavedYet"] = ("Ready", "就绪"),

        ["LangSwitch"] = ("中文", "EN"),
        ["ThemeTooltipDark"] = ("Switch to Light theme", "切换到浅色主题"),
        ["ThemeTooltipLight"] = ("Switch to Dark theme", "切换到深色主题"),

        ["MenuImport"] = ("Import Historical Data (.txt / .csv / .db)...", "导入历史数据 (.txt / .csv / .db)..."),
        ["MenuExport"] = ("Export Daily Data (CSV)...", "导出每日数据 (CSV)..."),
        ["MenuStartup"] = ("Launch at Windows Startup", "开机自动启动"),
        ["MenuStartMin"] = ("Start Minimized to Tray", "启动时最小化到托盘"),
        ["MenuOpenFolder"] = ("Open Data Folder", "打开数据目录"),
        ["MenuThemeSystem"] = ("Theme: Follow System", "主题：跟随系统"),
        ["MenuThemeDark"] = ("Theme: Dark", "主题：深色"),
        ["MenuThemeLight"] = ("Theme: Light", "主题：浅色"),

        ["TrayOpen"] = ("Open Dashboard", "打开主界面"),
        ["TrayTodayFmt"] = ("Today: K {0:N0} · L {1:N0} · R {2:N0}", "今日: 键 {0:N0} · 左 {1:N0} · 右 {2:N0}"),
        ["TrayKeys"] = ("Key Distribution", "按键分布统计"),
        ["TrayImport"] = ("Import Historical Data...", "导入历史数据..."),
        ["TrayExit"] = ("Exit", "退出程序"),

        ["ImportDialogTitle"] = ("Select Historical Data File", "选择历史数据文件"),
        ["ImportFilter"] = ("Supported files (*.txt;*.csv;*.db)|*.txt;*.csv;*.db|Text / CSV (*.txt;*.csv)|*.txt;*.csv|SQLite database (*.db)|*.db|All files (*.*)|*.*", "支持的文件 (*.txt;*.csv;*.db)|*.txt;*.csv;*.db|文本 / CSV (*.txt;*.csv)|*.txt;*.csv|SQLite 数据库 (*.db)|*.db|所有文件 (*.*)|*.*"),
        ["ImportSuccessTitle"] = ("Import Complete", "导入完成"),
        ["ImportSuccessBody"] = ("Imported {0:N0} day(s).\nSkipped {1:N0} existing day(s).\nMapped {2:N0} key presses to Home.", "已导入 {0:N0} 天数据。\n跳过 {1:N0} 天已存在记录。\n已映射 {2:N0} 次键盘按键到 Home 键。"),
        ["ImportDbSuccessBody"] = ("Imported {0:N0} day(s) from database.\nSkipped {1:N0} existing day(s).", "已从数据库导入 {0:N0} 天数据。\n跳过 {1:N0} 天已存在记录。"),
        ["ImportErrorTitle"] = ("Import Failed", "导入失败"),

        ["ExportDialogTitle"] = ("Export Daily Statistics", "导出每日统计数据"),
        ["ExportFilter"] = ("CSV files (*.csv)|*.csv|All files (*.*)|*.*", "CSV 文件 (*.csv)|*.csv|所有文件 (*.*)|*.*"),
        ["ExportSuccessTitle"] = ("Export Complete", "导出完成"),
        ["ExportSuccessBody"] = ("Daily statistics saved to:\n{0}", "每日统计数据已导出至：\n{0}"),
        ["ExportErrorTitle"] = ("Export Failed", "导出失败"),

        ["StartupErrorTitle"] = ("Startup Setting Error", "开机启动设置失败"),
        ["ThemeDarkLabel"] = ("Dark", "深色"),
        ["ThemeLightLabel"] = ("Light", "浅色")
    };

    public static AppLanguage Current { get; private set; } = AppLanguage.En;

    public static event EventHandler? LanguageChanged;

    public static void SetLanguage(AppLanguage language)
    {
        if (Current == language)
            return;

        Current = language;
        LanguageChanged?.Invoke(null, EventArgs.Empty);
    }

    public static AppLanguage Parse(string? code) =>
        string.Equals(code, "zh", StringComparison.OrdinalIgnoreCase) ? AppLanguage.Zh : AppLanguage.En;

    public static string ToCode(AppLanguage language) =>
        language == AppLanguage.Zh ? "zh" : "en";

    public static string T(string key)
    {
        if (Strings.TryGetValue(key, out var pair))
            return Current == AppLanguage.Zh ? pair.Zh : pair.En;

        return key;
    }

    public static string F(string key, params object[] args) =>
        string.Format(T(key), args);
}
