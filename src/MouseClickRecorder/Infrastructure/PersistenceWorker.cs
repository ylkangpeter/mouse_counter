using MouseClickRecorder.Core;

namespace MouseClickRecorder.Infrastructure;

public sealed class PersistenceWorker : IDisposable
{
    private readonly CounterEngine _engine;
    private readonly SqliteStatsRepository _repository;
    private readonly AppLogger? _logger;
    private readonly object _flushLock = new();
    private readonly SemaphoreSlim _signal = new(0, 1);
    private readonly CancellationTokenSource _cts = new();
    private readonly int _syncIntervalMs;
    private int _signalPending;
    private Task? _loopTask;
    private volatile bool _disposed;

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
        if (_disposed)
            return;

        if (Interlocked.Exchange(ref _signalPending, 1) != 0)
            return;

        try
        {
            _signal.Release();
        }
        catch (ObjectDisposedException)
        {
            // Worker is shutting down.
        }
        catch (SemaphoreFullException)
        {
            // Signal already queued.
        }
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
                await _signal.WaitAsync(_syncIntervalMs, ct).ConfigureAwait(false);
                Interlocked.Exchange(ref _signalPending, 0);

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
