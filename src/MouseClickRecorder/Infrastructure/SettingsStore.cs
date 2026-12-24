using System.Text.Json;
using MouseClickRecorder.Core;

namespace MouseClickRecorder.Infrastructure;

public sealed class SettingsStore
{
    private static readonly JsonSerializerOptions ReadOptions = new()
    {
        PropertyNameCaseInsensitive = true
    };

    private static readonly JsonSerializerOptions WriteOptions = new()
    {
        WriteIndented = true
    };

    private readonly object _lock = new();
    private readonly string _filePath;
    private readonly AppLogger? _logger;

    public AppSettings Current { get; private set; }

    public SettingsStore(string? filePath = null, AppLogger? logger = null)
    {
        _filePath = filePath ?? Path.Combine(AppContext.BaseDirectory, "config.json");
        _logger = logger;
        Current = LoadInternal();
    }

    public void Save()
    {
        lock (_lock)
        {
            Current.Normalize();
            string tempPath = _filePath + ".tmp";
            try
            {
                string? dir = Path.GetDirectoryName(_filePath);
                if (!string.IsNullOrEmpty(dir))
                    Directory.CreateDirectory(dir);

                string json = JsonSerializer.Serialize(Current, WriteOptions);
                File.WriteAllText(tempPath, json);
                File.Move(tempPath, _filePath, overwrite: true);
            }
            catch (Exception ex)
            {
                _logger?.Error("Failed to save config.json", ex);
                TryDelete(tempPath);
            }
        }
    }

    private AppSettings LoadInternal()
    {
        if (!File.Exists(_filePath))
        {
            var defaults = new AppSettings();
            defaults.Normalize();
            return defaults;
        }

        try
        {
            string json = File.ReadAllText(_filePath);
            AppSettings settings = JsonSerializer.Deserialize<AppSettings>(json, ReadOptions) ?? new AppSettings();
            settings.Normalize();
            return settings;
        }
        catch (Exception ex)
        {
            _logger?.Error("Failed to load config.json; using defaults", ex);
            var fallback = new AppSettings();
            fallback.Normalize();
            return fallback;
        }
    }

    private static void TryDelete(string path)
    {
        try
        {
            if (File.Exists(path))
                File.Delete(path);
        }
        catch
        {
            // Ignore cleanup failure.
        }
    }
}
