using System.ComponentModel;
using System.Runtime.InteropServices;
using Microsoft.Win32;
using MouseClickRecorder.Core;

namespace MouseClickRecorder.Infrastructure;

public sealed class GlobalInputHookService : IDisposable
{
    private const int WhKeyboardLl = 13;
    private const int WhMouseLl = 14;

    private const int WmQuit = 0x0012;
    private const int WmKeyDown = 0x0100;
    private const int WmKeyUp = 0x0101;
    private const int WmSysKeyDown = 0x0104;
    private const int WmSysKeyUp = 0x0105;
    private const int WmLButtonDown = 0x0201;
    private const int WmRButtonDown = 0x0204;

    private readonly CounterEngine _engine;
    private readonly Action _onFlushThreshold;
    private readonly AppLogger? _logger;
    private readonly ManualResetEventSlim _startedEvent = new(false);

    private LowLevelProc? _mouseProc;
    private LowLevelProc? _keyboardProc;
    private IntPtr _mouseHookHandle;
    private IntPtr _keyboardHookHandle;
    private Thread? _hookThread;
    private uint _nativeThreadId;
    private bool _disposed;

    public bool IsRunning => _hookThread is { IsAlive: true };

    public GlobalInputHookService(CounterEngine engine, Action onFlushThreshold, AppLogger? logger = null)
    {
        _engine = engine ?? throw new ArgumentNullException(nameof(engine));
        _onFlushThreshold = onFlushThreshold ?? throw new ArgumentNullException(nameof(onFlushThreshold));
        _logger = logger;
    }

    public void Start()
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        if (_hookThread is not null)
            return;

        _mouseProc = MouseHookCallback;
        _keyboardProc = KeyboardHookCallback;

        SystemEvents.SessionSwitch += OnSessionSwitch;

        _hookThread = new Thread(HookThreadMain)
        {
            IsBackground = true,
            Priority = ThreadPriority.AboveNormal,
            Name = "InputHookThread"
        };
        _hookThread.Start();
        _startedEvent.Wait(TimeSpan.FromSeconds(5));
    }

    private void OnSessionSwitch(object? sender, SessionSwitchEventArgs e)
    {
        if (e.Reason is SessionSwitchReason.SessionLock or SessionSwitchReason.SessionUnlock
            or SessionSwitchReason.ConsoleDisconnect or SessionSwitchReason.RemoteDisconnect)
        {
            _engine.ResetPressedKeys();
        }
    }

    private void HookThreadMain()
    {
        _nativeThreadId = GetCurrentThreadId();
        IntPtr moduleHandle = GetModuleHandle(null);

        _mouseHookHandle = SetWindowsHookEx(WhMouseLl, _mouseProc!, moduleHandle, 0);
        if (_mouseHookHandle == IntPtr.Zero)
        {
            int err = Marshal.GetLastWin32Error();
            _logger?.Error($"Failed to install WH_MOUSE_LL hook", new Win32Exception(err));
        }

        _keyboardHookHandle = SetWindowsHookEx(WhKeyboardLl, _keyboardProc!, moduleHandle, 0);
        if (_keyboardHookHandle == IntPtr.Zero)
        {
            int err = Marshal.GetLastWin32Error();
            _logger?.Error($"Failed to install WH_KEYBOARD_LL hook", new Win32Exception(err));
        }

        // Force message queue creation before signaling startup completion.
        _ = PeekMessage(out _, IntPtr.Zero, 0, 0, 0);
        _startedEvent.Set();

        try
        {
            while (GetMessage(out MSG msg, IntPtr.Zero, 0, 0) > 0)
            {
                TranslateMessage(ref msg);
                DispatchMessage(ref msg);
            }
        }
        finally
        {
            if (_mouseHookHandle != IntPtr.Zero)
            {
                UnhookWindowsHookEx(_mouseHookHandle);
                _mouseHookHandle = IntPtr.Zero;
            }

            if (_keyboardHookHandle != IntPtr.Zero)
            {
                UnhookWindowsHookEx(_keyboardHookHandle);
                _keyboardHookHandle = IntPtr.Zero;
            }

            GC.KeepAlive(_mouseProc);
            GC.KeepAlive(_keyboardProc);
        }
    }

    private IntPtr MouseHookCallback(int nCode, IntPtr wParam, IntPtr lParam)
    {
        if (nCode >= 0)
        {
            int msg = unchecked((int)(long)wParam);
            if (msg == WmLButtonDown)
            {
                if (_engine.RecordMouseLeftClick())
                    _onFlushThreshold();
            }
            else if (msg == WmRButtonDown)
            {
                if (_engine.RecordMouseRightClick())
                    _onFlushThreshold();
            }
        }

        return CallNextHookEx(_mouseHookHandle, nCode, wParam, lParam);
    }

    private IntPtr KeyboardHookCallback(int nCode, IntPtr wParam, IntPtr lParam)
    {
        if (nCode >= 0)
        {
            int msg = unchecked((int)(long)wParam);
            int vkCode = Marshal.ReadInt32(lParam);

            if (msg is WmKeyDown or WmSysKeyDown)
            {
                if (_engine.RecordKeyDown(vkCode))
                    _onFlushThreshold();
            }
            else if (msg is WmKeyUp or WmSysKeyUp)
            {
                _engine.RecordKeyUp(vkCode);
            }
        }

        return CallNextHookEx(_keyboardHookHandle, nCode, wParam, lParam);
    }

    public void Dispose()
    {
        if (_disposed)
            return;

        _disposed = true;
        SystemEvents.SessionSwitch -= OnSessionSwitch;

        if (_nativeThreadId != 0)
        {
            PostThreadMessage(_nativeThreadId, WmQuit, IntPtr.Zero, IntPtr.Zero);
        }

        if (_hookThread is { IsAlive: true })
        {
            _hookThread.Join(TimeSpan.FromSeconds(2));
        }

        _startedEvent.Dispose();
    }

    private delegate IntPtr LowLevelProc(int nCode, IntPtr wParam, IntPtr lParam);

    [StructLayout(LayoutKind.Sequential)]
    private struct POINT
    {
        public int X;
        public int Y;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct MSG
    {
        public IntPtr Hwnd;
        public uint Message;
        public IntPtr WParam;
        public IntPtr LParam;
        public uint Time;
        public POINT Pt;
    }

    [DllImport("user32.dll", SetLastError = true)]
    private static extern IntPtr SetWindowsHookEx(int idHook, LowLevelProc lpfn, IntPtr hMod, uint dwThreadId);

    [DllImport("user32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool UnhookWindowsHookEx(IntPtr hhk);

    [DllImport("user32.dll", SetLastError = true)]
    private static extern IntPtr CallNextHookEx(IntPtr hhk, int nCode, IntPtr wParam, IntPtr lParam);

    [DllImport("user32.dll")]
    private static extern int GetMessage(out MSG lpMsg, IntPtr hWnd, uint wMsgFilterMin, uint wMsgFilterMax);

    [DllImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool PeekMessage(out MSG lpMsg, IntPtr hWnd, uint wMsgFilterMin, uint wMsgFilterMax, uint wRemoveMsg);

    [DllImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool TranslateMessage(ref MSG lpMsg);

    [DllImport("user32.dll")]
    private static extern IntPtr DispatchMessage(ref MSG lpMsg);

    [DllImport("user32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool PostThreadMessage(uint idThread, uint msg, IntPtr wParam, IntPtr lParam);

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern IntPtr GetModuleHandle(string? lpModuleName);

    [DllImport("kernel32.dll")]
    private static extern uint GetCurrentThreadId();
}
