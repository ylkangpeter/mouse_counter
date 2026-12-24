using System.Globalization;

namespace MouseClickRecorder.Core;

public static class CsvHistoryService
{
    public static (List<DailyStats> Rows, int SkippedInvalidLines) ParseLegacyCsv(TextReader reader)
    {
        ArgumentNullException.ThrowIfNull(reader);

        var rows = new List<DailyStats>();
        var seenDates = new HashSet<DateOnly>();
        int skippedInvalid = 0;

        string? line;
        while ((line = reader.ReadLine()) is not null)
        {
            if (string.IsNullOrWhiteSpace(line))
                continue;

            string[] parts = line.Split(',');
            if (parts.Length != 4)
            {
                skippedInvalid++;
                continue;
            }

            string dateToken = parts[0].Trim();
            if (!TryParseDate(dateToken, out DateOnly date))
            {
                skippedInvalid++;
                continue;
            }

            if (!long.TryParse(parts[1].Trim(), NumberStyles.Integer, CultureInfo.InvariantCulture, out long keyboard) || keyboard < 0 ||
                !long.TryParse(parts[2].Trim(), NumberStyles.Integer, CultureInfo.InvariantCulture, out long left) || left < 0 ||
                !long.TryParse(parts[3].Trim(), NumberStyles.Integer, CultureInfo.InvariantCulture, out long right) || right < 0)
            {
                skippedInvalid++;
                continue;
            }

            if (seenDates.Add(date))
            {
                rows.Add(new DailyStats(date, keyboard, left, right));
            }
        }

        return (rows, skippedInvalid);
    }

    public static void WriteDailyCsv(TextWriter writer, IReadOnlyList<DailyStats> rows)
    {
        ArgumentNullException.ThrowIfNull(writer);
        ArgumentNullException.ThrowIfNull(rows);

        writer.WriteLine("date,keyboard_press,mouse_left_click,mouse_right_click");
        foreach (DailyStats row in rows)
        {
            writer.WriteLine(string.Create(
                CultureInfo.InvariantCulture,
                $"{row.Date:yyyy-MM-dd},{row.KeyboardPress},{row.MouseLeftClick},{row.MouseRightClick}"));
        }
    }

    private static bool TryParseDate(string value, out DateOnly date)
    {
        if (DateOnly.TryParseExact(value, ["yyyy-MM-dd", "yyyy/MM/dd", "yyyy/M/d", "yyyy-M-d"],
                CultureInfo.InvariantCulture, DateTimeStyles.None, out date))
        {
            return true;
        }

        if (DateOnly.TryParse(value, CultureInfo.InvariantCulture, DateTimeStyles.None, out date))
            return true;

        if (DateTime.TryParse(value, CultureInfo.InvariantCulture, DateTimeStyles.None, out DateTime dt))
        {
            date = DateOnly.FromDateTime(dt);
            return true;
        }

        return false;
    }
}
