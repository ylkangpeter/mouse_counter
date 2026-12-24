using System.Drawing;
using System.Drawing.Imaging;
using System.Reflection;
using System.Windows.Forms;
using Microsoft.Data.Sqlite;
using MouseClickRecorder.Core;
using MouseClickRecorder.Infrastructure;
using MouseClickRecorder.UI;
using Xunit;

namespace MouseClickRecorder.Tests;

public sealed class UiSmokeAndRenderTests
{
    [Fact]
    public void MainForm_RendersThemesLanguagesAndTabsCleanly()
    {
        Exception? failure = null;

        var thread = new Thread(() =>
        {
            string tempDir = Path.Combine(Path.GetTempPath(), "MouseCounterUiTest_" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(tempDir);
            string dbPath = Path.Combine(tempDir, "mouse_clicker.db");
            string cfgPath = Path.Combine(tempDir, "config.json");

            try
            {
                string? captureDb = Environment.GetEnvironmentVariable("MOUSE_COUNTER_CAPTURE_DB");
                if (!string.IsNullOrWhiteSpace(captureDb) && File.Exists(captureDb))
                {
                    File.Copy(captureDb, dbPath, overwrite: true);
                }

                using var repo = new SqliteStatsRepository(dbPath);
                if (repo.GetAllDailyStats().Count == 0)
                    SeedSyntheticData(repo);

                DateOnly today = DateOnly.FromDateTime(DateTime.Now);
                DailyStats? todayStats = repo.GetDailyStats(today);
                var (histKb, histLeft, histRight, histDays) = repo.GetHistoricalTotalsExcluding(today);

                var engine = new CounterEngine();
                engine.Initialize(today, todayStats, histKb, histLeft, histRight, histDays);

                var settings = new SettingsStore(cfgPath);
                settings.Current.WindowWidth = 1040;
                settings.Current.WindowHeight = 700;
                settings.Current.StartMinimized = false;

                using var persistence = new PersistenceWorker(engine, repo, 60_000);
                var startup = new StartupManager();
                using Icon icon = LoadAppIcon();

                ThemeManager.SetMode(ThemeMode.Dark);
                Localization.SetLanguage(AppLanguage.En);

                using var form = new MainForm(engine, repo, persistence, settings, startup, icon);
                form.StartPosition = FormStartPosition.Manual;
                form.Location = new Point(-32000, -32000);
                form.ShowInTaskbar = false;
                form.Size = new Size(1040, 700);
                form.Show();
                Application.DoEvents();

                string? captureDir = Environment.GetEnvironmentVariable("MOUSE_COUNTER_CAPTURE_DIR");
                bool capture = !string.IsNullOrWhiteSpace(captureDir);
                if (capture)
                    Directory.CreateDirectory(captureDir!);

                // 1. Overview - Dark - EN
                form.ShowTab(0);
                PumpAndCapture(form, capture ? Path.Combine(captureDir!, "overview-dark.png") : null);

                // 2. Overview - Light - EN
                ThemeManager.SetMode(ThemeMode.Light);
                PumpAndCapture(form, capture ? Path.Combine(captureDir!, "overview-light.png") : null);

                // 3. History - Dark - EN
                ThemeManager.SetMode(ThemeMode.Dark);
                form.ShowTab(1);
                PumpAndCapture(form, capture ? Path.Combine(captureDir!, "history-dark.png") : null);

                // 4. Keys - Dark - EN
                form.ShowTab(2);
                PumpAndCapture(form, capture ? Path.Combine(captureDir!, "keys-dark.png") : null);

                // 5. Overview - Dark - ZH
                Localization.SetLanguage(AppLanguage.Zh);
                form.ShowTab(0);
                PumpAndCapture(form, capture ? Path.Combine(captureDir!, "overview-zh-dark.png") : null);

                form.AllowExit();
                form.Close();
            }
            catch (Exception ex)
            {
                failure = ex;
            }
            finally
            {
                SqliteConnection.ClearAllPools();
                try
                {
                    if (Directory.Exists(tempDir))
                        Directory.Delete(tempDir, recursive: true);
                }
                catch
                {
                    // Ignore temp cleanup races.
                }
            }
        });

        thread.SetApartmentState(ApartmentState.STA);
        thread.Start();
        Assert.True(thread.Join(TimeSpan.FromSeconds(30)), "UI smoke test timed out.");
        Assert.Null(failure);
    }

    private static void PumpAndCapture(Form form, string? outputPath)
    {
        form.PerformLayout();
        form.Refresh();
        Application.DoEvents();
        Application.DoEvents();

        if (outputPath is null)
            return;

        int w = Math.Max(1, form.ClientSize.Width);
        int h = Math.Max(1, form.ClientSize.Height);
        using var full = new Bitmap(form.Width, form.Height);
        form.DrawToBitmap(full, new Rectangle(0, 0, form.Width, form.Height));

        // Crop window chrome so screenshots show the crisp client canvas cleanly.
        Point clientOrigin = form.PointToScreen(Point.Empty);
        int cropX = Math.Clamp(clientOrigin.X - form.Left, 0, Math.Max(0, form.Width - w));
        int cropY = Math.Clamp(clientOrigin.Y - form.Top, 0, Math.Max(0, form.Height - h));
        var cropRect = new Rectangle(cropX, cropY, Math.Min(w, form.Width - cropX), Math.Min(h, form.Height - cropY));

        using var cropped = full.Clone(cropRect, full.PixelFormat);
        cropped.Save(outputPath, ImageFormat.Png);
    }

    private static void SeedSyntheticData(SqliteStatsRepository repo)
    {
        DateOnly today = DateOnly.FromDateTime(DateTime.Now);
        var rng = new Random(42);
        var days = new List<DailyStats>(45);
        for (int i = 44; i >= 0; i--)
        {
            DateOnly d = today.AddDays(-i);
            long kb = rng.Next(8_000, 32_000);
            long left = rng.Next(2_000, 8_500);
            long right = rng.Next(300, 1_800);
            days.Add(new DailyStats(d, kb, left, right));
        }

        var keys = new Dictionary<int, long>
        {
            [0x41] = 18_420, // A
            [0x20] = 14_210, // Space
            [0x45] = 11_350, // E
            [0x08] = 9_640,  // Backspace
            [0x0D] = 7_820,  // Enter
            [0x54] = 6_410,  // T
            [0x53] = 5_880,  // S
            [0xA0] = 4_920,  // Left Shift
            [0xA2] = 3_760,  // Left Ctrl
            [0x09] = 2_690   // Tab
        };

        repo.FlushBatch(new FlushBatch(days, keys));
    }

    private static Icon LoadAppIcon()
    {
        Assembly asm = typeof(MainForm).Assembly;
        using Stream? s = asm.GetManifestResourceStream("MouseClickRecorder.Resources.mouse.ico");
        return s is not null ? new Icon(s) : (Icon)SystemIcons.Application.Clone();
    }
}
