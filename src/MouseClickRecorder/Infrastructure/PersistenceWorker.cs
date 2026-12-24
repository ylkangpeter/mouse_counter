using MouseClickRecorder.Core;

namespace MouseClickRecorder.Infrastructure;

public sealed class PersistenceWorker : IDisposable
{
    private readonly CounterEngine _engine;
    private readonly SqliteStatsRepository _repository;
    private readonly AppLogger? _logger;
    private readonly object _flushLock = new();
    private readonly ManualResetEventSlim _signal = new(false);
    private readonly CancellationTokenSource _cts = new();
    private readonly int _syncIntervalMs;
    private Task? _loopTask;
    private bool _disposed;

    public PersistenceWorker(
        CounterEngine engine,
        SqliteStatsRepository repository,
        int syncIntervalMs,
        AppLogger? logger = null)
    {
        _engine = engine ?? throw new ArgumentNullException(nameof(engine));
        _repository = repository ?? throw new ArgumentNullException(nameof(repository));
        _syncIntervalMs = Math.Clamp(syncIntervalMs, 1_000, 300_000);
        _logger = logger;
    }

    public void Start()
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        if (_loopTask is not null)
            return;

        _loopTask = Task.Run(RunLoopAsync);
    }

    public void SignalFlush()
    {
        if (!_disposed)
            _signal.Set();
    }

    public void FlushNow(bool forceTodaySnapshot = false)
    {
        FlushOnce(forceTodaySnapshot);
    }

    private async Task RunLoopAsync()
    {
        CancellationToken ct = _cts.Token;
        try
        {
            while (!ct.IsCancellationRequested)
            {
                bool signaled = await Task.Run(() => _signal.Wait(_syncIntervalMs, ct), ct).ConfigureAwait(false);
                if (signaled)
                    _signal.Reset();

                FlushOnce(forceTodaySnapshot: false);
            }
        }
        catch (OperationCanceledException)
        {
            // Normal shutdown.
        }
        catch (Exception ex)
        {
            _logger?.Error("PersistenceWorker loop exited unexpectedly", ex);
        }
    }

    private void FlushOnce(bool forceTodaySnapshot)
    {
        lock (_flushLock)
        {
            FlushBatch? batch = _engine.TakeFlushBatch(forceTodaySnapshot);
            if (batch is null)
                return;

            try
            {
                _repository.FlushBatch(batch);
                _engine.MarkSaved(DateTime.UtcNow);
            }
            catch (Exception ex)
            {
                _logger?.Error("Failed to flush counters batch; restoring in memory", ex);
                _engine.RestoreFailedBatch(batch);
            }
        }
    }

    public void Dispose()
    {
        if (_disposed)
            return;

        _disposed = true;
        _cts.Cancel();
        _signal.Set();

        try
        {
            _loopTask?.Wait(TimeSpan.FromSeconds(5));
        }
        catch
        {
            // Ignore cancellation/wait exceptions during shutdown.
        }

        FlushOnce(forceTodaySnapshot: true);

        _signal.Dispose();
        _cts.Dispose();
    }
}
