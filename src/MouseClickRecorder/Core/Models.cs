namespace MouseClickRecorder.Core;

public sealed record DailyStats(
    DateOnly Date,
    long KeyboardPress,
    long MouseLeftClick,
    long MouseRightClick)
{
    public long Total => KeyboardPress + MouseLeftClick + MouseRightClick;
}

public sealed record TotalsSnapshot(
    DateOnly CurrentDate,
    long TodayKeyboard,
    long TodayLeft,
    long TodayRight,
    long TotalKeyboard,
    long TotalLeft,
    long TotalRight,
    int ActiveDays,
    DateTime? LastSavedUtc)
{
    public long TodayTotal => TodayKeyboard + TodayLeft + TodayRight;
    public long AllTimeTotal => TotalKeyboard + TotalLeft + TotalRight;
}

public sealed record KeyStat(
    int KeyCode,
    string KeyName,
    long PressCount,
    double SharePercent);

public sealed record ChartPoint(
    string Label,
    string TooltipTitle,
    long Keyboard,
    long LeftClick,
    long RightClick);

public enum ChartRange
{
    Days7,
    Days30,
    Year1,
    AllTime
}

public enum ChartGranularity
{
    Daily,
    Weekly
}

public sealed record FlushBatch(
    IReadOnlyList<DailyStats> DailySnapshots,
    IReadOnlyDictionary<int, long> KeyDeltas);

public sealed record ImportResult(
    bool Success,
    int ImportedCount,
    int SkippedCount,
    long HomeKeyPresses,
    string? ErrorMessage = null);

public sealed class AppSettings
{
    public int SyncInterval { get; set; } = 10_000;
    public int SyncEventThreshold { get; set; } = 50;
    public int MaxDaysToShow { get; set; } = 365;
    public string Theme { get; set; } = "System";
    public string Language { get; set; } = "en";
    public bool StartMinimized { get; set; } = true;
    public string ChartRange { get; set; } = nameof(Core.ChartRange.Days30);
    public string ChartGranularity { get; set; } = nameof(Core.ChartGranularity.Daily);
    public int WindowWidth { get; set; } = 980;
    public int WindowHeight { get; set; } = 700;

    public void Normalize()
    {
        SyncInterval = Math.Clamp(SyncInterval, 1_000, 300_000);
        SyncEventThreshold = Math.Clamp(SyncEventThreshold, 1, 10_000);
        MaxDaysToShow = Math.Clamp(MaxDaysToShow, 7, 3_650);
        WindowWidth = Math.Clamp(WindowWidth, 720, 4_096);
        WindowHeight = Math.Clamp(WindowHeight, 520, 2_160);

        if (Theme is not ("System" or "Dark" or "Light"))
            Theme = "System";

        if (Language is not ("en" or "zh"))
            Language = "en";

        if (!Enum.TryParse<ChartRange>(ChartRange, true, out _))
            ChartRange = nameof(Core.ChartRange.Days30);

        if (!Enum.TryParse<ChartGranularity>(ChartGranularity, true, out _))
            ChartGranularity = nameof(Core.ChartGranularity.Daily);
    }
}
