using System.Globalization;
using System.Text;
using Microsoft.Data.Sqlite;
using MouseClickRecorder.Core;

namespace MouseClickRecorder.Infrastructure;

public sealed class SqliteStatsRepository : IDisposable
{
    private const int HomeVirtualKey = 0x24;

    private readonly object _dbLock = new();
    private readonly AppLogger? _logger;
    private readonly SqliteConnection _connection;
    private bool _disposed;

    public string DatabasePath { get; }

    public SqliteStatsRepository(string dbPath, AppLogger? logger = null)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(dbPath);
        DatabasePath = dbPath;
        _logger = logger;

        string? dir = Path.GetDirectoryName(dbPath);
        if (!string.IsNullOrEmpty(dir))
            Directory.CreateDirectory(dir);

        var builder = new SqliteConnectionStringBuilder
        {
            DataSource = dbPath,
            Mode = SqliteOpenMode.ReadWriteCreate,
            Pooling = false
        };

        _connection = new SqliteConnection(builder.ToString());
        _connection.Open();
        InitializeSchema();
    }

    private void InitializeSchema()
    {
        lock (_dbLock)
        {
            using var cmd = _connection.CreateCommand();
            cmd.CommandText = """
                PRAGMA journal_mode = WAL;
                PRAGMA synchronous = NORMAL;
                PRAGMA busy_timeout = 5000;

                CREATE TABLE IF NOT EXISTS click_data (
                    date TEXT PRIMARY KEY,
                    keyboard_press INTEGER,
                    mouse_left_click INTEGER,
                    mouse_right_click INTEGER
                );

                CREATE TABLE IF NOT EXISTS key_distribution (
                    key_code INTEGER,
                    key_name TEXT,
                    press_count INTEGER DEFAULT 0,
                    PRIMARY KEY (key_code)
                );
                """;
            cmd.ExecuteNonQuery();
        }
    }

    public string GetJournalMode()
    {
        lock (_dbLock)
        {
            using var cmd = _connection.CreateCommand();
            cmd.CommandText = "PRAGMA journal_mode;";
            return Convert.ToString(cmd.ExecuteScalar(), CultureInfo.InvariantCulture) ?? string.Empty;
        }
    }

    public DailyStats? GetDailyStats(DateOnly date)
    {
        lock (_dbLock)
        {
            using var cmd = _connection.CreateCommand();
            cmd.CommandText = """
                SELECT keyboard_press, mouse_left_click, mouse_right_click
                FROM click_data
                WHERE date = @date;
                """;
            cmd.Parameters.AddWithValue("@date", FormatDate(date));

            using var reader = cmd.ExecuteReader();
            if (!reader.Read())
                return null;

            return new DailyStats(
                date,
                ReadInt64(reader, 0),
                ReadInt64(reader, 1),
                ReadInt64(reader, 2));
        }
    }

    public List<DailyStats> GetAllDailyStats()
    {
        lock (_dbLock)
        {
            var list = new List<DailyStats>();
            using var cmd = _connection.CreateCommand();
            cmd.CommandText = """
                SELECT date, keyboard_press, mouse_left_click, mouse_right_click
                FROM click_data
                ORDER BY date DESC;
                """;

            using var reader = cmd.ExecuteReader();
            while (reader.Read())
            {
                if (reader.IsDBNull(0))
                    continue;

                string dateText = reader.GetString(0);
                if (!TryParseDbDate(dateText, out DateOnly date))
                    continue;

                list.Add(new DailyStats(
                    date,
                    ReadInt64(reader, 1),
                    ReadInt64(reader, 2),
                    ReadInt64(reader, 3)));
            }

            return list;
        }
    }

    public (long Keyboard, long Left, long Right, int ActiveDays) GetHistoricalTotalsExcluding(DateOnly excludeDate)
    {
        lock (_dbLock)
        {
            using var cmd = _connection.CreateCommand();
            cmd.CommandText = """
                SELECT
                    COALESCE(SUM(COALESCE(keyboard_press, 0)), 0),
                    COALESCE(SUM(COALESCE(mouse_left_click, 0)), 0),
                    COALESCE(SUM(COALESCE(mouse_right_click, 0)), 0),
                    COALESCE(SUM(CASE WHEN (COALESCE(keyboard_press, 0) + COALESCE(mouse_left_click, 0) + COALESCE(mouse_right_click, 0)) > 0 THEN 1 ELSE 0 END), 0)
                FROM click_data
                WHERE date <> @excludeDate;
                """;
            cmd.Parameters.AddWithValue("@excludeDate", FormatDate(excludeDate));

            using var reader = cmd.ExecuteReader();
            if (!reader.Read())
                return (0, 0, 0, 0);

            return (
                ReadInt64(reader, 0),
                ReadInt64(reader, 1),
                ReadInt64(reader, 2),
                checked((int)ReadInt64(reader, 3)));
        }
    }

    public void FlushBatch(FlushBatch batch)
    {
        ArgumentNullException.ThrowIfNull(batch);
        if (batch.DailySnapshots.Count == 0 && batch.KeyDeltas.Count == 0)
            return;

        lock (_dbLock)
        {
            using var tx = _connection.BeginTransaction();

            if (batch.DailySnapshots.Count > 0)
            {
                using var dailyCmd = _connection.CreateCommand();
                dailyCmd.Transaction = tx;
                dailyCmd.CommandText = """
                    INSERT INTO click_data (date, keyboard_press, mouse_left_click, mouse_right_click)
                    VALUES (@date, @kb, @left, @right)
                    ON CONFLICT(date) DO UPDATE SET
                        keyboard_press = excluded.keyboard_press,
                        mouse_left_click = excluded.mouse_left_click,
                        mouse_right_click = excluded.mouse_right_click;
                    """;

                var pDate = dailyCmd.Parameters.Add("@date", SqliteType.Text);
                var pKb = dailyCmd.Parameters.Add("@kb", SqliteType.Integer);
                var pLeft = dailyCmd.Parameters.Add("@left", SqliteType.Integer);
                var pRight = dailyCmd.Parameters.Add("@right", SqliteType.Integer);

                foreach (DailyStats stats in batch.DailySnapshots)
                {
                    pDate.Value = FormatDate(stats.Date);
                    pKb.Value = stats.KeyboardPress;
                    pLeft.Value = stats.MouseLeftClick;
                    pRight.Value = stats.MouseRightClick;
                    dailyCmd.ExecuteNonQuery();
                }
            }

            if (batch.KeyDeltas.Count > 0)
            {
                using var keyCmd = _connection.CreateCommand();
                keyCmd.Transaction = tx;
                keyCmd.CommandText = """
                    INSERT INTO key_distribution (key_code, key_name, press_count)
                    VALUES (@code, @name, @delta)
                    ON CONFLICT(key_code) DO UPDATE SET
                        key_name = excluded.key_name,
                        press_count = COALESCE(key_distribution.press_count, 0) + excluded.press_count;
                    """;

                var pCode = keyCmd.Parameters.Add("@code", SqliteType.Integer);
                var pName = keyCmd.Parameters.Add("@name", SqliteType.Text);
                var pDelta = keyCmd.Parameters.Add("@delta", SqliteType.Integer);

                foreach (var (vkCode, delta) in batch.KeyDeltas)
                {
                    if (delta <= 0)
                        continue;

                    pCode.Value = vkCode;
                    pName.Value = KeyNameResolver.GetKeyName(vkCode);
                    pDelta.Value = delta;
                    keyCmd.ExecuteNonQuery();
                }
            }

            tx.Commit();
        }
    }

    public List<KeyStat> GetKeyDistribution()
    {
        lock (_dbLock)
        {
            var raw = new List<(int KeyCode, string KeyName, long PressCount)>();
            long totalPresses = 0;

            using var cmd = _connection.CreateCommand();
            cmd.CommandText = """
                SELECT key_code, key_name, COALESCE(press_count, 0)
                FROM key_distribution
                ORDER BY COALESCE(press_count, 0) DESC, key_name ASC;
                """;

            using var reader = cmd.ExecuteReader();
            while (reader.Read())
            {
                int keyCode = checked((int)ReadInt64(reader, 0));
                string keyName = keyCode is >= 1 and <= 254
                    ? KeyNameResolver.GetKeyName(keyCode)
                    : (reader.IsDBNull(1) || string.IsNullOrWhiteSpace(reader.GetString(1))
                        ? KeyNameResolver.GetKeyName(keyCode)
                        : reader.GetString(1));
                long count = Math.Max(0, ReadInt64(reader, 2));
                totalPresses += count;
                raw.Add((keyCode, keyName, count));
            }

            var result = new List<KeyStat>(raw.Count);
            foreach (var item in raw)
            {
                double share = totalPresses > 0 ? item.PressCount * 100.0 / totalPresses : 0.0;
                result.Add(new KeyStat(item.KeyCode, item.KeyName, item.PressCount, share));
            }

            return result;
        }
    }

    public ImportResult ImportLegacyCsv(string filePath)
    {
        if (string.IsNullOrWhiteSpace(filePath) || !File.Exists(filePath))
            return new ImportResult(false, 0, 0, 0, "Historical data file not found.");

        try
        {
            List<DailyStats> parsedRows;
            using (var reader = new StreamReader(filePath, Encoding.UTF8, detectEncodingFromByteOrderMarks: true))
            {
                (parsedRows, _) = CsvHistoryService.ParseLegacyCsv(reader);
            }

            int imported = 0;
            int skipped = 0;
            long homeKeyPresses = 0;

            lock (_dbLock)
            {
                using var tx = _connection.BeginTransaction();

                var existingDates = new HashSet<string>(StringComparer.Ordinal);
                using (var existingCmd = _connection.CreateCommand())
                {
                    existingCmd.Transaction = tx;
                    existingCmd.CommandText = "SELECT date FROM click_data;";
                    using var reader = existingCmd.ExecuteReader();
                    while (reader.Read())
                    {
                        if (!reader.IsDBNull(0))
                            existingDates.Add(reader.GetString(0));
                    }
                }

                using (var insertCmd = _connection.CreateCommand())
                {
                    insertCmd.Transaction = tx;
                    insertCmd.CommandText = """
                        INSERT INTO click_data (date, keyboard_press, mouse_left_click, mouse_right_click)
                        VALUES (@date, @kb, @left, @right);
                        """;

                    var pDate = insertCmd.Parameters.Add("@date", SqliteType.Text);
                    var pKb = insertCmd.Parameters.Add("@kb", SqliteType.Integer);
                    var pLeft = insertCmd.Parameters.Add("@left", SqliteType.Integer);
                    var pRight = insertCmd.Parameters.Add("@right", SqliteType.Integer);

                    foreach (DailyStats row in parsedRows)
                    {
                        string dateKey = FormatDate(row.Date);
                        if (existingDates.Contains(dateKey))
                        {
                            skipped++;
                            continue;
                        }

                        pDate.Value = dateKey;
                        pKb.Value = row.KeyboardPress;
                        pLeft.Value = row.MouseLeftClick;
                        pRight.Value = row.MouseRightClick;
                        insertCmd.ExecuteNonQuery();

                        existingDates.Add(dateKey);
                        imported++;
                        homeKeyPresses += row.KeyboardPress;
                    }
                }

                if (homeKeyPresses > 0)
                {
                    using var homeCmd = _connection.CreateCommand();
                    homeCmd.Transaction = tx;
                    homeCmd.CommandText = """
                        INSERT INTO key_distribution (key_code, key_name, press_count)
                        VALUES (@code, @name, @delta)
                        ON CONFLICT(key_code) DO UPDATE SET
                            key_name = excluded.key_name,
                            press_count = COALESCE(key_distribution.press_count, 0) + excluded.press_count;
                        """;
                    homeCmd.Parameters.AddWithValue("@code", HomeVirtualKey);
                    homeCmd.Parameters.AddWithValue("@name", KeyNameResolver.GetKeyName(HomeVirtualKey));
                    homeCmd.Parameters.AddWithValue("@delta", homeKeyPresses);
                    homeCmd.ExecuteNonQuery();
                }

                tx.Commit();
            }

            _logger?.Info($"Imported CSV: {imported} added, {skipped} skipped, {homeKeyPresses} mapped to Home.");
            return new ImportResult(true, imported, skipped, homeKeyPresses);
        }
        catch (Exception ex)
        {
            _logger?.Error("Failed to import historical CSV", ex);
            return new ImportResult(false, 0, 0, 0, ex.Message);
        }
    }

    public ImportResult ImportFromSqliteDatabase(string sourceDbPath)
    {
        if (string.IsNullOrWhiteSpace(sourceDbPath) || !File.Exists(sourceDbPath))
            return new ImportResult(false, 0, 0, 0, "Database file not found.");

        if (string.Equals(Path.GetFullPath(sourceDbPath), Path.GetFullPath(DatabasePath), StringComparison.OrdinalIgnoreCase))
            return new ImportResult(false, 0, 0, 0, "Cannot import the currently active database into itself.");

        try
        {
            var srcDaily = new List<DailyStats>();
            var srcKeys = new List<(int KeyCode, string KeyName, long PressCount)>();

            var srcBuilder = new SqliteConnectionStringBuilder
            {
                DataSource = sourceDbPath,
                Mode = SqliteOpenMode.ReadOnly,
                Pooling = false
            };

            using (var srcConn = new SqliteConnection(srcBuilder.ToString()))
            {
                srcConn.Open();

                using (var cmd = srcConn.CreateCommand())
                {
                    cmd.CommandText = "SELECT date, keyboard_press, mouse_left_click, mouse_right_click FROM click_data ORDER BY date ASC;";
                    using var reader = cmd.ExecuteReader();
                    while (reader.Read())
                    {
                        if (reader.IsDBNull(0) || !TryParseDbDate(reader.GetString(0), out DateOnly date))
                            continue;

                        srcDaily.Add(new DailyStats(date, ReadInt64(reader, 1), ReadInt64(reader, 2), ReadInt64(reader, 3)));
                    }
                }

                bool hasKeyTable = false;
                using (var tblCmd = srcConn.CreateCommand())
                {
                    tblCmd.CommandText = "SELECT 1 FROM sqlite_master WHERE type='table' AND name='key_distribution' LIMIT 1;";
                    hasKeyTable = tblCmd.ExecuteScalar() is not null;
                }

                if (hasKeyTable)
                {
                    using var keyCmd = srcConn.CreateCommand();
                    keyCmd.CommandText = "SELECT key_code, key_name, COALESCE(press_count, 0) FROM key_distribution;";
                    using var reader = keyCmd.ExecuteReader();
                    while (reader.Read())
                    {
                        int keyCode = checked((int)ReadInt64(reader, 0));
                        string keyName = reader.IsDBNull(1) || string.IsNullOrWhiteSpace(reader.GetString(1))
                            ? KeyNameResolver.GetKeyName(keyCode)
                            : reader.GetString(1);
                        long count = Math.Max(0, ReadInt64(reader, 2));
                        if (count > 0)
                            srcKeys.Add((keyCode, keyName, count));
                    }
                }
            }

            int imported = 0;
            int skipped = 0;

            lock (_dbLock)
            {
                using var tx = _connection.BeginTransaction();

                var existingDates = new HashSet<string>(StringComparer.Ordinal);
                using (var existingCmd = _connection.CreateCommand())
                {
                    existingCmd.Transaction = tx;
                    existingCmd.CommandText = "SELECT date FROM click_data;";
                    using var reader = existingCmd.ExecuteReader();
                    while (reader.Read())
                    {
                        if (!reader.IsDBNull(0))
                            existingDates.Add(reader.GetString(0));
                    }
                }

                using (var insertCmd = _connection.CreateCommand())
                {
                    insertCmd.Transaction = tx;
                    insertCmd.CommandText = """
                        INSERT INTO click_data (date, keyboard_press, mouse_left_click, mouse_right_click)
                        VALUES (@date, @kb, @left, @right);
                        """;

                    var pDate = insertCmd.Parameters.Add("@date", SqliteType.Text);
                    var pKb = insertCmd.Parameters.Add("@kb", SqliteType.Integer);
                    var pLeft = insertCmd.Parameters.Add("@left", SqliteType.Integer);
                    var pRight = insertCmd.Parameters.Add("@right", SqliteType.Integer);

                    foreach (DailyStats row in srcDaily)
                    {
                        string dateKey = FormatDate(row.Date);
                        if (existingDates.Contains(dateKey))
                        {
                            skipped++;
                            continue;
                        }

                        pDate.Value = dateKey;
                        pKb.Value = row.KeyboardPress;
                        pLeft.Value = row.MouseLeftClick;
                        pRight.Value = row.MouseRightClick;
                        insertCmd.ExecuteNonQuery();

                        existingDates.Add(dateKey);
                        imported++;
                    }
                }

                // Merge key_distribution when new days were imported (or target table is empty).
                long existingKeyRows;
                using (var countCmd = _connection.CreateCommand())
                {
                    countCmd.Transaction = tx;
                    countCmd.CommandText = "SELECT COUNT(*) FROM key_distribution;";
                    existingKeyRows = Convert.ToInt64(countCmd.ExecuteScalar(), CultureInfo.InvariantCulture);
                }

                if ((imported > 0 || existingKeyRows == 0) && srcKeys.Count > 0)
                {
                    using var keyUpsert = _connection.CreateCommand();
                    keyUpsert.Transaction = tx;
                    keyUpsert.CommandText = """
                        INSERT INTO key_distribution (key_code, key_name, press_count)
                        VALUES (@code, @name, @delta)
                        ON CONFLICT(key_code) DO UPDATE SET
                            key_name = excluded.key_name,
                            press_count = COALESCE(key_distribution.press_count, 0) + excluded.press_count;
                        """;

                    var pCode = keyUpsert.Parameters.Add("@code", SqliteType.Integer);
                    var pName = keyUpsert.Parameters.Add("@name", SqliteType.Text);
                    var pDelta = keyUpsert.Parameters.Add("@delta", SqliteType.Integer);

                    foreach (var (code, name, count) in srcKeys)
                    {
                        pCode.Value = code;
                        pName.Value = name;
                        pDelta.Value = count;
                        keyUpsert.ExecuteNonQuery();
                    }
                }

                tx.Commit();
            }

            _logger?.Info($"Imported SQLite DB: {imported} added, {skipped} skipped.");
            return new ImportResult(true, imported, skipped, 0);
        }
        catch (Exception ex)
        {
            _logger?.Error("Failed to import SQLite database", ex);
            return new ImportResult(false, 0, 0, 0, ex.Message);
        }
    }

    public void ExportDailyCsv(string filePath)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(filePath);
        List<DailyStats> rows = GetAllDailyStats();
        rows.Sort((a, b) => a.Date.CompareTo(b.Date));

        string? dir = Path.GetDirectoryName(filePath);
        if (!string.IsNullOrEmpty(dir))
            Directory.CreateDirectory(dir);

        using var writer = new StreamWriter(filePath, append: false, new UTF8Encoding(encoderShouldEmitUTF8Identifier: true));
        CsvHistoryService.WriteDailyCsv(writer, rows);
    }

    private static string FormatDate(DateOnly date) => date.ToString("yyyy-MM-dd", CultureInfo.InvariantCulture);

    private static long ReadInt64(SqliteDataReader reader, int ordinal) =>
        reader.IsDBNull(ordinal) ? 0 : reader.GetInt64(ordinal);

    private static bool TryParseDbDate(string text, out DateOnly date)
    {
        if (DateOnly.TryParseExact(text, "yyyy-MM-dd", CultureInfo.InvariantCulture, DateTimeStyles.None, out date))
            return true;

        if (DateOnly.TryParse(text, CultureInfo.InvariantCulture, DateTimeStyles.None, out date))
            return true;

        if (DateTime.TryParse(text, CultureInfo.InvariantCulture, DateTimeStyles.None, out DateTime dt))
        {
            date = DateOnly.FromDateTime(dt);
            return true;
        }

        return false;
    }

    public void Dispose()
    {
        lock (_dbLock)
        {
            if (_disposed)
                return;

            _disposed = true;
            try
            {
                using var cmd = _connection.CreateCommand();
                cmd.CommandText = "PRAGMA wal_checkpoint(TRUNCATE);";
                cmd.ExecuteNonQuery();
            }
            catch (Exception ex)
            {
                _logger?.Warn($"WAL checkpoint skipped on dispose: {ex.Message}");
            }

            try
            {
                _connection.Close();
                _connection.Dispose();
            }
            catch (Exception ex)
            {
                _logger?.Error("Error closing SQLite connection", ex);
            }
        }
    }
}
