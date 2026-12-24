using MouseClickRecorder.Core;
using Xunit;

namespace MouseClickRecorder.Tests;

public sealed class CounterEngineTests
{
    [Fact]
    public void RecordKeyDown_SuppressesAutoRepeatUntilKeyUp()
    {
        long ticks = 0;
        var engine = new CounterEngine(
            clock: () => new DateTime(2026, 4, 1, 10, 0, 0),
            tickProvider: () => ticks,
            tickFrequency: 1000,
            stuckKeyTimeoutSeconds: 1.5);

        for (int i = 0; i < 10; i++)
        {
            ticks += 50; // 50ms repeat interval
            engine.RecordKeyDown(0x41); // 'A'
        }

        Assert.Equal(1, engine.GetSnapshot().TodayKeyboard);

        engine.RecordKeyUp(0x41);
        ticks += 50;
        engine.RecordKeyDown(0x41);

        Assert.Equal(2, engine.GetSnapshot().TodayKeyboard);
    }

    [Fact]
    public void RecordKeyDown_RecoversFromLostKeyUpAfterTimeout()
    {
        long ticks = 0;
        var engine = new CounterEngine(
            clock: () => new DateTime(2026, 4, 1, 10, 0, 0),
            tickProvider: () => ticks,
            tickFrequency: 1000,
            stuckKeyTimeoutSeconds: 1.5);

        engine.RecordKeyDown(0x42); // 'B'
        ticks += 2000; // 2.0s elapsed without WM_KEYUP
        engine.RecordKeyDown(0x42);

        Assert.Equal(2, engine.GetSnapshot().TodayKeyboard);
    }

    [Fact]
    public void ResetPressedKeys_AllowsImmediateRecount()
    {
        long ticks = 0;
        var engine = new CounterEngine(
            clock: () => new DateTime(2026, 4, 1, 10, 0, 0),
            tickProvider: () => ticks,
            tickFrequency: 1000);

        engine.RecordKeyDown(0x43);
        engine.ResetPressedKeys();
        ticks += 10;
        engine.RecordKeyDown(0x43);

        Assert.Equal(2, engine.GetSnapshot().TodayKeyboard);
    }

    [Fact]
    public void MouseClicks_IncrementAndSignalAtThreshold()
    {
        var engine = new CounterEngine(
            clock: () => new DateTime(2026, 4, 1, 12, 0, 0),
            syncEventThreshold: 3);

        Assert.False(engine.RecordMouseLeftClick());
        Assert.False(engine.RecordMouseRightClick());
        Assert.True(engine.RecordMouseLeftClick());

        TotalsSnapshot snap = engine.GetSnapshot();
        Assert.Equal(2, snap.TodayLeft);
        Assert.Equal(1, snap.TodayRight);
        Assert.Equal(3, snap.TodayTotal);
    }

    [Fact]
    public void DateRollover_PreservesPreviousDayAndExactTotals()
    {
        var now = new DateTime(2026, 4, 1, 23, 59, 55);
        var engine = new CounterEngine(clock: () => now, syncEventThreshold: 100);
        engine.Initialize(
            new DateOnly(2026, 4, 1),
            new DailyStats(new DateOnly(2026, 4, 1), 10, 5, 2),
            historicalKeyboard: 100,
            historicalLeft: 50,
            historicalRight: 20,
            historicalActiveDays: 4);

        engine.RecordKeyDown(0x41);
        engine.RecordMouseLeftClick();

        // Cross midnight
        now = new DateTime(2026, 4, 2, 0, 0, 5);
        engine.RecordMouseRightClick();

        TotalsSnapshot snap = engine.GetSnapshot();
        Assert.Equal(new DateOnly(2026, 4, 2), snap.CurrentDate);
        Assert.Equal(0, snap.TodayKeyboard);
        Assert.Equal(0, snap.TodayLeft);
        Assert.Equal(1, snap.TodayRight);
        Assert.Equal(111, snap.TotalKeyboard);
        Assert.Equal(56, snap.TotalLeft);
        Assert.Equal(23, snap.TotalRight);
        Assert.Equal(6, snap.ActiveDays);

        FlushBatch? batch = engine.TakeFlushBatch();
        Assert.NotNull(batch);
        Assert.Contains(batch.DailySnapshots, d => d.Date == new DateOnly(2026, 4, 1) && d.KeyboardPress == 11 && d.MouseLeftClick == 6 && d.MouseRightClick == 2);
        Assert.Contains(batch.DailySnapshots, d => d.Date == new DateOnly(2026, 4, 2) && d.MouseRightClick == 1);
        Assert.Equal(1, batch.KeyDeltas[0x41]);
    }

    [Fact]
    public void TakeAndRestoreFailedBatch_DoesNotLoseCounts()
    {
        var engine = new CounterEngine(clock: () => new DateTime(2026, 4, 1, 9, 0, 0));
        engine.RecordKeyDown(0x20); // Space
        engine.RecordMouseLeftClick();

        FlushBatch? batch = engine.TakeFlushBatch();
        Assert.NotNull(batch);
        Assert.Null(engine.TakeFlushBatch());

        engine.RestoreFailedBatch(batch);

        FlushBatch? restored = engine.TakeFlushBatch();
        Assert.NotNull(restored);
        Assert.Equal(1, restored.KeyDeltas[0x20]);
        Assert.Single(restored.DailySnapshots);
        Assert.Equal(1, restored.DailySnapshots[0].KeyboardPress);
        Assert.Equal(1, restored.DailySnapshots[0].MouseLeftClick);
    }

    [Fact]
    public void MultiThreadedStress_ConservesExactCounts()
    {
        var engine = new CounterEngine(
            clock: () => new DateTime(2026, 4, 1, 14, 0, 0),
            syncEventThreshold: 10);

        const int workers = 4;
        const int perWorker = 500;
        var flushedKeys = new Dictionary<int, long>();
        var mergeLock = new object();

        void Merge(FlushBatch? b)
        {
            if (b is null) return;
            lock (mergeLock)
            {
                foreach (var (k, v) in b.KeyDeltas)
                {
                    flushedKeys.TryGetValue(k, out long prev);
                    flushedKeys[k] = prev + v;
                }
            }
        }

        Parallel.For(0, workers, w =>
        {
            int vk = 0x41 + w;
            for (int i = 0; i < perWorker; i++)
            {
                engine.RecordKeyDown(vk);
                engine.RecordKeyUp(vk);
                engine.RecordMouseLeftClick();
                engine.RecordMouseRightClick();

                if (i % 50 == 0)
                    Merge(engine.TakeFlushBatch());
                if (i % 25 == 0)
                    _ = engine.GetSnapshot();
            }
        });

        Merge(engine.TakeFlushBatch(forceTodaySnapshot: true));

        TotalsSnapshot snap = engine.GetSnapshot();
        Assert.Equal(workers * perWorker, snap.TodayKeyboard);
        Assert.Equal(workers * perWorker, snap.TodayLeft);
        Assert.Equal(workers * perWorker, snap.TodayRight);
        Assert.Equal(workers * perWorker, flushedKeys.Values.Sum());
    }
}
