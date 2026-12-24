using System.Diagnostics;

namespace MouseClickRecorder.Core;

public sealed class CounterEngine
{
    private readonly object _gate = new();
    private readonly Func<DateTime> _clock;
    private readonly Func<long> _tickProvider;
    private readonly long _stuckKeyThresholdTicks;
    private int _syncEventThreshold;

    private DateOnly _currentDate;
    private long _todayKeyboard;
    private long _todayLeft;
    private long _todayRight;

    private long _historicalKeyboard;
    private long _historicalLeft;
    private long _historicalRight;
    private int _historicalActiveDays;

    private readonly bool[] _keyPressed = new bool[256];
    private readonly long[] _lastKeyDownTicks = new long[256];

    private readonly Dictionary<int, long> _dirtyKeyDeltas = new();
    private readonly Dictionary<DateOnly, DailyStats> _pendingRolloverDays = new();

    private bool _todayDirty;
    private int _pendingEvents;
    private DateTime? _lastSavedUtc;

    public CounterEngine(
        Func<DateTime>? clock = null,
        Func<long>? tickProvider = null,
        long tickFrequency = 0,
        double stuckKeyTimeoutSeconds = 1.5,
        int syncEventThreshold = 50)
    {
        _clock = clock ?? (() => DateTime.Now);
        _tickProvider = tickProvider ?? Stopwatch.GetTimestamp;
        long freq = tickFrequency > 0 ? tickFrequency : Stopwatch.Frequency;
        _stuckKeyThresholdTicks = Math.Max(1, (long)(freq * Math.Max(0.1, stuckKeyTimeoutSeconds)));
        _syncEventThreshold = Math.Max(1, syncEventThreshold);
        _currentDate = DateOnly.FromDateTime(_clock());
    }

    public int SyncEventThreshold
    {
        get
        {
            lock (_gate) return _syncEventThreshold;
        }
        set
        {
            lock (_gate) _syncEventThreshold = Math.Max(1, value);
        }
    }

    public void Initialize(
        DateOnly currentDate,
        DailyStats? todayStats,
        long historicalKeyboard,
        long historicalLeft,
        long historicalRight,
        int historicalActiveDays)
    {
        lock (_gate)
        {
            _currentDate = currentDate;
            _todayKeyboard = todayStats?.KeyboardPress ?? 0;
            _todayLeft = todayStats?.MouseLeftClick ?? 0;
            _todayRight = todayStats?.MouseRightClick ?? 0;
            _historicalKeyboard = historicalKeyboard;
            _historicalLeft = historicalLeft;
            _historicalRight = historicalRight;
            _historicalActiveDays = historicalActiveDays;
            _todayDirty = false;
            _pendingEvents = 0;
            _dirtyKeyDeltas.Clear();
            _pendingRolloverDays.Clear();
            Array.Clear(_keyPressed);
            Array.Clear(_lastKeyDownTicks);
        }
    }

    public void ReloadTotals(
        DateOnly currentDate,
        DailyStats? todayStats,
        long historicalKeyboard,
        long historicalLeft,
        long historicalRight,
        int historicalActiveDays)
    {
        lock (_gate)
        {
            _currentDate = currentDate;
            _todayKeyboard = todayStats?.KeyboardPress ?? 0;
            _todayLeft = todayStats?.MouseLeftClick ?? 0;
            _todayRight = todayStats?.MouseRightClick ?? 0;
            _historicalKeyboard = historicalKeyboard;
            _historicalLeft = historicalLeft;
            _historicalRight = historicalRight;
            _historicalActiveDays = historicalActiveDays;
        }
    }

    public bool RecordKeyDown(int vkCode)
    {
        if ((uint)vkCode >= 256)
            return false;

        long nowTicks = _tickProvider();
        lock (_gate)
        {
            CheckDateRolloverUnlocked();

            if (_keyPressed[vkCode] && unchecked(nowTicks - _lastKeyDownTicks[vkCode]) < _stuckKeyThresholdTicks)
            {
                // Auto-repeat while physically held down; refresh timestamp to keep suppression active.
                _lastKeyDownTicks[vkCode] = nowTicks;
                return false;
            }

            _keyPressed[vkCode] = true;
            _lastKeyDownTicks[vkCode] = nowTicks;
            _todayKeyboard++;
            _dirtyKeyDeltas.TryGetValue(vkCode, out long existing);
            _dirtyKeyDeltas[vkCode] = existing + 1;
            _todayDirty = true;
            _pendingEvents++;
            return _pendingEvents >= _syncEventThreshold;
        }
    }

    public void RecordKeyUp(int vkCode)
    {
        if ((uint)vkCode >= 256)
            return;

        lock (_gate)
        {
            _keyPressed[vkCode] = false;
        }
    }

    public void ResetPressedKeys()
    {
        lock (_gate)
        {
            Array.Clear(_keyPressed);
        }
    }

    public bool RecordMouseLeftClick()
    {
        lock (_gate)
        {
            CheckDateRolloverUnlocked();
            _todayLeft++;
            _todayDirty = true;
            _pendingEvents++;
            return _pendingEvents >= _syncEventThreshold;
        }
    }

    public bool RecordMouseRightClick()
    {
        lock (_gate)
        {
            CheckDateRolloverUnlocked();
            _todayRight++;
            _todayDirty = true;
            _pendingEvents++;
            return _pendingEvents >= _syncEventThreshold;
        }
    }

    public bool CheckDateRollover()
    {
        lock (_gate)
        {
            return CheckDateRolloverUnlocked();
        }
    }

    public FlushBatch? TakeFlushBatch(bool forceTodaySnapshot = false)
    {
        lock (_gate)
        {
            CheckDateRolloverUnlocked();

            bool hasRollovers = _pendingRolloverDays.Count > 0;
            bool includeToday = _todayDirty || forceTodaySnapshot;
            bool hasKeyDeltas = _dirtyKeyDeltas.Count > 0;

            if (!hasRollovers && !includeToday && !hasKeyDeltas)
                return null;

            var dailyList = new List<DailyStats>(_pendingRolloverDays.Count + (includeToday ? 1 : 0));
            foreach (var stats in _pendingRolloverDays.Values)
                dailyList.Add(stats);

            if (includeToday)
            {
                dailyList.Add(new DailyStats(_currentDate, _todayKeyboard, _todayLeft, _todayRight));
            }

            var keyCopy = new Dictionary<int, long>(_dirtyKeyDeltas);

            _pendingRolloverDays.Clear();
            _dirtyKeyDeltas.Clear();
            _todayDirty = false;
            _pendingEvents = 0;

            return new FlushBatch(dailyList, keyCopy);
        }
    }

    public void RestoreFailedBatch(FlushBatch batch)
    {
        ArgumentNullException.ThrowIfNull(batch);

        lock (_gate)
        {
            foreach (var (vkCode, delta) in batch.KeyDeltas)
            {
                if (delta <= 0)
                    continue;

                _dirtyKeyDeltas.TryGetValue(vkCode, out long current);
                _dirtyKeyDeltas[vkCode] = current + delta;
            }

            foreach (var snapshot in batch.DailySnapshots)
            {
                if (snapshot.Date == _currentDate)
                {
                    _todayDirty = true;
                }
                else
                {
                    if (_pendingRolloverDays.TryGetValue(snapshot.Date, out var existing))
                    {
                        // Keep the newer/higher counts if multiple rollovers collided.
                        _pendingRolloverDays[snapshot.Date] = new DailyStats(
                            snapshot.Date,
                            Math.Max(existing.KeyboardPress, snapshot.KeyboardPress),
                            Math.Max(existing.MouseLeftClick, snapshot.MouseLeftClick),
                            Math.Max(existing.MouseRightClick, snapshot.MouseRightClick));
                    }
                    else
                    {
                        _pendingRolloverDays[snapshot.Date] = snapshot;
                    }
                }
            }
        }
    }

    public void MarkSaved(DateTime utcNow)
    {
        lock (_gate)
        {
            _lastSavedUtc = utcNow;
        }
    }

    public TotalsSnapshot GetSnapshot()
    {
        lock (_gate)
        {
            CheckDateRolloverUnlocked();

            int activeDays = _historicalActiveDays + ((_todayKeyboard + _todayLeft + _todayRight) > 0 ? 1 : 0);
            return new TotalsSnapshot(
                _currentDate,
                _todayKeyboard,
                _todayLeft,
                _todayRight,
                _historicalKeyboard + _todayKeyboard,
                _historicalLeft + _todayLeft,
                _historicalRight + _todayRight,
                activeDays,
                _lastSavedUtc);
        }
    }

    private bool CheckDateRolloverUnlocked()
    {
        DateOnly today = DateOnly.FromDateTime(_clock());
        if (today == _currentDate)
            return false;

        bool hasTodayActivity = (_todayKeyboard + _todayLeft + _todayRight) > 0;
        if (hasTodayActivity || _todayDirty)
        {
            _pendingRolloverDays[_currentDate] = new DailyStats(
                _currentDate,
                _todayKeyboard,
                _todayLeft,
                _todayRight);

            _historicalKeyboard += _todayKeyboard;
            _historicalLeft += _todayLeft;
            _historicalRight += _todayRight;
            if (hasTodayActivity)
                _historicalActiveDays++;
        }

        _currentDate = today;
        _todayKeyboard = 0;
        _todayLeft = 0;
        _todayRight = 0;
        _todayDirty = false;
        return true;
    }
}
