using Microsoft.Data.Sqlite;
using MouseClickRecorder.Core;
using MouseClickRecorder.Infrastructure;
using Xunit;

namespace MouseClickRecorder.Tests;

public sealed class SqliteStatsRepositoryTests : IDisposable
{
    private readonly string _tempDir;
    private readonly string _dbPath;

    public SqliteStatsRepositoryTests()
    {
        _tempDir = Path.Combine(Path.GetTempPath(), "MouseCounterTests_" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(_tempDir);
        _dbPath = Path.Combine(_tempDir, "mouse_clicker.db");
    }

    [Fact]
    public void LegacySchemaDatabase_LoadsAndUpdatesAdditivelyInWalMode()
    {
        // Create a database with the exact legacy schema and sample rows.
        using (var conn = new SqliteConnection($"Data Source={_dbPath};Pooling=False"))
        {
            conn.Open();
            using var cmd = conn.CreateCommand();
            cmd.CommandText = """
                CREATE TABLE click_data (
                    date TEXT PRIMARY KEY,
                    keyboard_press INTEGER,
                    mouse_left_click INTEGER,
                    mouse_right_click INTEGER
                );
                CREATE TABLE key_distribution (
                    key_code INTEGER,
                    key_name TEXT,
                    press_count INTEGER DEFAULT 0,
                    PRIMARY KEY (key_code)
                );
                INSERT INTO click_data VALUES ('2026-03-30', 1000, 400, 50);
                INSERT INTO click_data VALUES ('2026-03-31', 2000, 800, 100);
                INSERT INTO key_distribution VALUES (65, 'A', 120);
                INSERT INTO key_distribution VALUES (32, 'Space', 300);
                """;
            cmd.ExecuteNonQuery();
        }

        using var repo = new SqliteStatsRepository(_dbPath);

        Assert.Equal("wal", repo.GetJournalMode().ToLowerInvariant());

        List<DailyStats> all = repo.GetAllDailyStats();
        Assert.Equal(2, all.Count);
        Assert.Equal(new DateOnly(2026, 3, 31), all[0].Date);
        Assert.Equal(2000, all[0].KeyboardPress);

        var (histKb, histLeft, histRight, histDays) = repo.GetHistoricalTotalsExcluding(new DateOnly(2026, 3, 31));
        Assert.Equal(1000, histKb);
        Assert.Equal(400, histLeft);
        Assert.Equal(50, histRight);
        Assert.Equal(1, histDays);

        // Flush batch: update existing day and add additive key deltas + new key
        var batch = new FlushBatch(
            [
                new DailyStats(new DateOnly(2026, 3, 31), 2050, 810, 105),
                new DailyStats(new DateOnly(2026, 4, 1), 15, 7, 2)
            ],
            new Dictionary<int, long>
            {
                [65] = 30,  // A: 120 + 30 = 150
                [13] = 20   // Enter: new -> 20
            });
        repo.FlushBatch(batch);

        DailyStats? updated = repo.GetDailyStats(new DateOnly(2026, 3, 31));
        Assert.NotNull(updated);
        Assert.Equal(2050, updated.KeyboardPress);
        Assert.Equal(810, updated.MouseLeftClick);
        Assert.Equal(105, updated.MouseRightClick);

        DailyStats? inserted = repo.GetDailyStats(new DateOnly(2026, 4, 1));
        Assert.NotNull(inserted);
        Assert.Equal(15, inserted.KeyboardPress);

        List<KeyStat> keys = repo.GetKeyDistribution();
        Assert.Equal(3, keys.Count);
        Assert.Equal("Space", keys[0].KeyName);
        Assert.Equal(300, keys[0].PressCount);
        Assert.Equal("A", keys[1].KeyName);
        Assert.Equal(150, keys[1].PressCount);
        Assert.Equal("Enter", keys[2].KeyName);
        Assert.Equal(20, keys[2].PressCount);
        Assert.InRange(keys.Sum(k => k.SharePercent), 99.9, 100.1);
    }

    [Fact]
    public void ImportLegacyCsv_SkipsExistingDatesAndMapsKeyboardToHome()
    {
        using var repo = new SqliteStatsRepository(_dbPath);
        repo.FlushBatch(new FlushBatch(
            [new DailyStats(new DateOnly(2026, 1, 2), 500, 100, 20)],
            new Dictionary<int, long> { [0x24] = 10 }));

        string csvPath = Path.Combine(_tempDir, "mouse_clicker.txt");
        File.WriteAllText(csvPath, """
            date,keyboard_press,mouse_left_click,mouse_right_click
            2026-01-01,100,20,5
            2026-01-02,999,999,999
            2026-01-03,250,40,10
            bad-line-here
            """);

        ImportResult result = repo.ImportLegacyCsv(csvPath);
        Assert.True(result.Success);
        Assert.Equal(2, result.ImportedCount);
        Assert.Equal(1, result.SkippedCount);
        Assert.Equal(350, result.HomeKeyPresses);

        // Existing date must remain untouched
        DailyStats? jan2 = repo.GetDailyStats(new DateOnly(2026, 1, 2));
        Assert.Equal(500, jan2!.KeyboardPress);

        // Home key should be 10 (existing) + 350 (imported) = 360
        KeyStat? home = repo.GetKeyDistribution().SingleOrDefault(k => k.KeyCode == 0x24);
        Assert.NotNull(home);
        Assert.Equal("Home", home.KeyName);
        Assert.Equal(360, home.PressCount);
    }

    [Fact]
    public void ImportFromSqliteDatabase_MergesMissingDatesCleanly()
    {
        string sourceDb = Path.Combine(_tempDir, "legacy_source.db");
        using (var conn = new SqliteConnection($"Data Source={sourceDb};Pooling=False"))
        {
            conn.Open();
            using var cmd = conn.CreateCommand();
            cmd.CommandText = """
                CREATE TABLE click_data (
                    date TEXT PRIMARY KEY,
                    keyboard_press INTEGER,
                    mouse_left_click INTEGER,
                    mouse_right_click INTEGER
                );
                CREATE TABLE key_distribution (
                    key_code INTEGER,
                    key_name TEXT,
                    press_count INTEGER DEFAULT 0,
                    PRIMARY KEY (key_code)
                );
                INSERT INTO click_data VALUES ('2025-12-01', 1200, 300, 40);
                INSERT INTO click_data VALUES ('2026-01-02', 9999, 9999, 9999);
                INSERT INTO key_distribution VALUES (65, 'A', 500);
                """;
            cmd.ExecuteNonQuery();
        }

        using var repo = new SqliteStatsRepository(_dbPath);
        repo.FlushBatch(new FlushBatch(
            [new DailyStats(new DateOnly(2026, 1, 2), 100, 50, 10)],
            new Dictionary<int, long> { [65] = 20 }));

        ImportResult result = repo.ImportFromSqliteDatabase(sourceDb);
        Assert.True(result.Success);
        Assert.Equal(1, result.ImportedCount);
        Assert.Equal(1, result.SkippedCount);

        Assert.Equal(1200, repo.GetDailyStats(new DateOnly(2025, 12, 1))!.KeyboardPress);
        Assert.Equal(100, repo.GetDailyStats(new DateOnly(2026, 1, 2))!.KeyboardPress);
        Assert.Equal(520, repo.GetKeyDistribution().Single(k => k.KeyCode == 65).PressCount);
    }

    public void Dispose()
    {
        SqliteConnection.ClearAllPools();
        try
        {
            if (Directory.Exists(_tempDir))
                Directory.Delete(_tempDir, recursive: true);
        }
        catch
        {
            // Ignore temp cleanup races on Windows.
        }
    }
}
