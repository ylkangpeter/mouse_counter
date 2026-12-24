using System.Globalization;

namespace MouseClickRecorder.Core;

public static class ChartAggregator
{
    public static IReadOnlyList<ChartPoint> BuildSeries(
        IReadOnlyList<DailyStats> rows,
        DateOnly today,
        ChartRange range,
        ChartGranularity granularity)
    {
        if (rows.Count == 0)
            return Array.Empty<ChartPoint>();

        var lookup = new Dictionary<DateOnly, DailyStats>(rows.Count);
        DateOnly earliest = rows[0].Date;
        for (int i = 0; i < rows.Count; i++)
        {
            DailyStats row = rows[i];
            lookup[row.Date] = row;
            if (row.Date < earliest)
                earliest = row.Date;
        }

        DateOnly startDate = range switch
        {
            ChartRange.Days7 => today.AddDays(-6),
            ChartRange.Days30 => today.AddDays(-29),
            ChartRange.Year1 => today.AddDays(-364),
            ChartRange.AllTime => earliest,
            _ => today.AddDays(-29)
        };

        if (startDate > today)
            startDate = today;

        return granularity == ChartGranularity.Weekly
            ? BuildWeeklySeries(lookup, startDate, today)
            : BuildDailySeries(lookup, startDate, today, range);
    }

    private static List<ChartPoint> BuildDailySeries(
        Dictionary<DateOnly, DailyStats> lookup,
        DateOnly startDate,
        DateOnly endDate,
        ChartRange range)
    {
        int totalDays = endDate.DayNumber - startDate.DayNumber + 1;
        var points = new List<ChartPoint>(totalDays);
        string labelFormat = range is ChartRange.Year1 or ChartRange.AllTime ? "yyyy-MM" : "MM-dd";

        for (DateOnly d = startDate; d <= endDate; d = d.AddDays(1))
        {
            lookup.TryGetValue(d, out DailyStats? stats);
            string label = d.ToString(labelFormat, CultureInfo.InvariantCulture);
            string tooltip = d.ToString("yyyy-MM-dd (ddd)", CultureInfo.InvariantCulture);
            points.Add(new ChartPoint(
                label,
                tooltip,
                stats?.KeyboardPress ?? 0,
                stats?.MouseLeftClick ?? 0,
                stats?.MouseRightClick ?? 0));
        }

        return points;
    }

    private static List<ChartPoint> BuildWeeklySeries(
        Dictionary<DateOnly, DailyStats> lookup,
        DateOnly startDate,
        DateOnly endDate)
    {
        var buckets = new Dictionary<(int IsoYear, int IsoWeek), WeeklyBucket>();
        var order = new List<(int IsoYear, int IsoWeek)>();

        for (DateOnly d = startDate; d <= endDate; d = d.AddDays(1))
        {
            DateTime dt = d.ToDateTime(TimeOnly.MinValue);
            var key = (ISOWeek.GetYear(dt), ISOWeek.GetWeekOfYear(dt));
            if (!buckets.TryGetValue(key, out WeeklyBucket? bucket))
            {
                bucket = new WeeklyBucket(d, d);
                buckets[key] = bucket;
                order.Add(key);
            }
            else
            {
                bucket.End = d;
            }

            if (lookup.TryGetValue(d, out DailyStats? stats))
            {
                bucket.Keyboard += stats.KeyboardPress;
                bucket.Left += stats.MouseLeftClick;
                bucket.Right += stats.MouseRightClick;
            }
        }

        var points = new List<ChartPoint>(order.Count);
        foreach (var key in order)
        {
            WeeklyBucket b = buckets[key];
            string label = $"{key.IsoYear}-W{key.IsoWeek:D2}";
            string tooltip = $"{label} ({b.Start:yyyy-MM-dd} ~ {b.End:MM-dd})";
            points.Add(new ChartPoint(label, tooltip, b.Keyboard, b.Left, b.Right));
        }

        return points;
    }

    private sealed class WeeklyBucket(DateOnly start, DateOnly end)
    {
        public DateOnly Start { get; } = start;
        public DateOnly End { get; set; } = end;
        public long Keyboard { get; set; }
        public long Left { get; set; }
        public long Right { get; set; }
    }
}
