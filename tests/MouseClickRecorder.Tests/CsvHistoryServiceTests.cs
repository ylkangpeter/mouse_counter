using MouseClickRecorder.Core;
using Xunit;

namespace MouseClickRecorder.Tests;

public sealed class CsvHistoryServiceTests
{
    [Fact]
    public void ParseLegacyCsv_SkipsHeaderInvalidAndDuplicates()
    {
        const string sample = """
            date,keyboard_press,mouse_left_click,mouse_right_click
            2026-02-01,100,50,10
            2026-02-01,200,60,20
            2026/2/2,300,70,15
            invalid,row,here
            2026-02-03,-5,10,1
            """;

        using var reader = new StringReader(sample);
        var (rows, skipped) = CsvHistoryService.ParseLegacyCsv(reader);

        Assert.Equal(2, rows.Count);
        Assert.Equal(3, skipped);
        Assert.Equal(new DateOnly(2026, 2, 1), rows[0].Date);
        Assert.Equal(100, rows[0].KeyboardPress);
        Assert.Equal(new DateOnly(2026, 2, 2), rows[1].Date);
        Assert.Equal(300, rows[1].KeyboardPress);
    }

    [Fact]
    public void WriteAndParseCsv_RoundTripsCleanly()
    {
        var original = new List<DailyStats>
        {
            new(new DateOnly(2026, 3, 1), 1234, 567, 89),
            new(new DateOnly(2026, 3, 2), 0, 12, 0)
        };

        using var writer = new StringWriter();
        CsvHistoryService.WriteDailyCsv(writer, original);

        using var reader = new StringReader(writer.ToString());
        var (parsed, skipped) = CsvHistoryService.ParseLegacyCsv(reader);

        Assert.Equal(1, skipped); // header row
        Assert.Equal(original, parsed);
    }
}
