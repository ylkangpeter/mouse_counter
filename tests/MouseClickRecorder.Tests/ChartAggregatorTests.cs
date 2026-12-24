using MouseClickRecorder.Core;
using Xunit;

namespace MouseClickRecorder.Tests;

public sealed class ChartAggregatorTests
{
    [Fact]
    public void BuildSeries_Days7_ZeroFillsMissingDays()
    {
        var today = new DateOnly(2026, 4, 7);
        var rows = new List<DailyStats>
        {
            new(new DateOnly(2026, 4, 1), 100, 20, 5),
            new(new DateOnly(2026, 4, 7), 200, 40, 10)
        };

        var points = ChartAggregator.BuildSeries(rows, today, ChartRange.Days7, ChartGranularity.Daily);
        Assert.Equal(7, points.Count);
        Assert.Equal(100, points[0].Keyboard);
        Assert.Equal(0, points[3].Keyboard);
        Assert.Equal(200, points[6].Keyboard);
    }

    [Fact]
    public void BuildSeries_Weekly_SumsIsoWeeksChronologically()
    {
        var today = new DateOnly(2026, 4, 12); // Sunday of ISO week 15
        var rows = new List<DailyStats>
        {
            new(new DateOnly(2026, 4, 6), 100, 10, 1),   // W15 Mon
            new(new DateOnly(2026, 4, 8), 250, 20, 2),   // W15 Wed
            new(new DateOnly(2026, 3, 30), 50, 5, 1)     // W14 Mon
        };

        var points = ChartAggregator.BuildSeries(rows, today, ChartRange.AllTime, ChartGranularity.Weekly);
        Assert.Equal(2, points.Count);
        Assert.StartsWith("2026-W14", points[0].Label);
        Assert.Equal(50, points[0].Keyboard);
        Assert.StartsWith("2026-W15", points[1].Label);
        Assert.Equal(350, points[1].Keyboard);
        Assert.Equal(30, points[1].LeftClick);
        Assert.Equal(3, points[1].RightClick);
    }

    [Fact]
    public void BuildSeries_EmptyRows_ReturnsEmpty()
    {
        var points = ChartAggregator.BuildSeries([], new DateOnly(2026, 4, 7), ChartRange.Days30, ChartGranularity.Daily);
        Assert.Empty(points);
    }
}
