namespace MouseClickRecorder.Infrastructure;

public sealed class SingleInstanceGuard : IDisposable
{
    private const string MutexName = @"Local\MouseClickRecorder_SingleInstance_v2";
    private const string ActivateEventName = @"Local\MouseClickRecorder_Activate_v2";

    private readonly Mutex _mutex;
    private readonly EventWaitHandle _activateEvent;
    private readonly CancellationTokenSource _cts = new();
    private Thread? _listenerThread;
    private bool _disposed;

    public bool IsPrimaryInstance { get; }

    public event EventHandler? ActivateRequested;

    public SingleInstanceGuard()
    {
        _mutex = new Mutex(initiallyOwned: true, MutexName, out bool createdNew);
        IsPrimaryInstance = createdNew;
        _activateEvent = new EventWaitHandle(initialState: false, EventResetMode.AutoReset, ActivateEventName);

        if (!IsPrimaryInstance)
        {
            try
            {
                _activateEvent.Set();
            }
            catch
            {
                // Best effort signal to running instance.
            }
        }
        else
        {
            _listenerThread = new Thread(ListenLoop)
            {
                IsBackground = true,
                Name = "SingleInstanceListener"
            };
            _listenerThread.Start();
        }
    }

    private void ListenLoop()
    {
        WaitHandle[] handles = [_activateEvent, _cts.Token.WaitHandle];
        while (true)
        {
            int index = WaitHandle.WaitAny(handles);
            if (index != 0)
                break;

            ActivateRequested?.Invoke(this, EventArgs.Empty);
        }
    }

    public void Dispose()
    {
        if (_disposed)
            return;

        _disposed = true;
        _cts.Cancel();
        _listenerThread?.Join(TimeSpan.FromSeconds(1));

        if (IsPrimaryInstance)
        {
            try
            {
                _mutex.ReleaseMutex();
            }
            catch
            {
                // Ignore if released from a different thread or already abandoned.
            }
        }

        _activateEvent.Dispose();
        _mutex.Dispose();
        _cts.Dispose();
    }
}
