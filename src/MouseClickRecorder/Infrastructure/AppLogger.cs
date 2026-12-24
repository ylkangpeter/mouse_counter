using System.Text;

namespace MouseClickRecorder.Infrastructure;

public sealed class AppLogger : IDisposable
{
    private const long MaxLogBytes = 2L * 1024 * 1024;
    private readonly object _lock = new();
    private readonly string _logPath;
    private readonly string _backupPath;
    private StreamWriter? _writer;
    private bool _disposed;

    public AppLogger(string? logPath = null)
    {
        _logPath = logPath ?? Path.Combine(AppContext.BaseDirectory, "log.txt");
        _backupPath = Path.Combine(
            Path.GetDirectoryName(_logPath) ?? AppContext.BaseDirectory,
            Path.GetFileNameWithoutExtension(_logPath) + ".1" + Path.GetExtension(_logPath));
        OpenWriter();
    }

    public void Info(string message) => Write("INFO", message);

    public void Warn(string message) => Write("WARN", message);

    public void Error(string message, Exception? ex = null)
    {
        string text = ex is null ? message : $"{message}: {ex.Message}";
        Write("ERROR", text);
    }

    private void Write(string level, string message)
    {
        lock (_lock)
        {
            if (_disposed)
                return;

            try
            {
                RotateIfNeeded();
                if (_writer is null)
                    OpenWriter();

                _writer?.WriteLine($"{DateTime.Now:yyyy-MM-dd HH:mm:ss.fff} [{level}] {message}");
                _writer?.Flush();
            }
            catch
            {
                // Logging must never crash the application or show blocking popups.
            }
        }
    }

    private void RotateIfNeeded()
    {
        try
        {
            if (_writer is null || !File.Exists(_logPath))
                return;

            var info = new FileInfo(_logPath);
            if (info.Length < MaxLogBytes)
                return;

            _writer.Dispose();
            _writer = null;

            File.Move(_logPath, _backupPath, overwrite: true);
        }
        catch
        {
            // Ignore rotation errors and keep running.
        }
    }

    private void OpenWriter()
    {
        try
        {
            string? dir = Path.GetDirectoryName(_logPath);
            if (!string.IsNullOrEmpty(dir))
                Directory.CreateDirectory(dir);

            var stream = new FileStream(_logPath, FileMode.Append, FileAccess.Write, FileShare.ReadWrite);
            _writer = new StreamWriter(stream, new UTF8Encoding(encoderShouldEmitUTF8Identifier: false));
        }
        catch
        {
            _writer = null;
        }
    }

    public void Dispose()
    {
        lock (_lock)
        {
            if (_disposed)
                return;

            _disposed = true;
            try
            {
                _writer?.Dispose();
            }
            catch
            {
                // Ignore dispose errors.
            }
            _writer = null;
        }
    }
}
