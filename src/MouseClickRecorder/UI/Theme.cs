using System.Drawing.Drawing2D;
using System.Drawing.Text;
using System.Runtime.InteropServices;
using Microsoft.Win32;

namespace MouseClickRecorder.UI;

public enum ThemeMode
{
    System,
    Dark,
    Light
}

public sealed record ThemePalette(
    bool IsDark,
    Color Background,
    Color Surface,
    Color SurfaceAlt,
    Color SurfaceHover,
    Color Border,
    Color TextPrimary,
    Color TextSecondary,
    Color TextMuted,
    Color AccentKeyboard,
    Color AccentLeft,
    Color AccentRight,
    Color AccentPrimary,
    Color GridLine,
    Color TooltipBackground,
    Color TooltipBorder,
    Color KeycapBackground,
    Color KeycapBorder,
    Color SelectionBackground,
    Color HeaderBackground,
    Color StatusBackground,
    Color LiveDot);

public static class ThemeManager
{
    public static readonly ThemePalette Dark = new(
        IsDark: true,
        Background: Color.FromArgb(13, 17, 23),
        Surface: Color.FromArgb(22, 27, 36),
        SurfaceAlt: Color.FromArgb(30, 36, 48),
        SurfaceHover: Color.FromArgb(38, 46, 61),
        Border: Color.FromArgb(44, 53, 69),
        TextPrimary: Color.FromArgb(238, 242, 249),
        TextSecondary: Color.FromArgb(160, 174, 194),
        TextMuted: Color.FromArgb(110, 124, 145),
        AccentKeyboard: Color.FromArgb(88, 166, 255),
        AccentLeft: Color.FromArgb(52, 211, 153),
        AccentRight: Color.FromArgb(251, 113, 133),
        AccentPrimary: Color.FromArgb(88, 166, 255),
        GridLine: Color.FromArgb(35, 43, 56),
        TooltipBackground: Color.FromArgb(245, 19, 24, 33),
        TooltipBorder: Color.FromArgb(63, 77, 99),
        KeycapBackground: Color.FromArgb(36, 44, 58),
        KeycapBorder: Color.FromArgb(62, 75, 97),
        SelectionBackground: Color.FromArgb(38, 63, 99),
        HeaderBackground: Color.FromArgb(18, 22, 30),
        StatusBackground: Color.FromArgb(17, 21, 28),
        LiveDot: Color.FromArgb(52, 211, 153));

    public static readonly ThemePalette Light = new(
        IsDark: false,
        Background: Color.FromArgb(242, 245, 250),
        Surface: Color.FromArgb(255, 255, 255),
        SurfaceAlt: Color.FromArgb(236, 241, 248),
        SurfaceHover: Color.FromArgb(227, 234, 244),
        Border: Color.FromArgb(216, 223, 234),
        TextPrimary: Color.FromArgb(21, 28, 39),
        TextSecondary: Color.FromArgb(85, 98, 117),
        TextMuted: Color.FromArgb(132, 145, 164),
        AccentKeyboard: Color.FromArgb(37, 99, 235),
        AccentLeft: Color.FromArgb(13, 148, 108),
        AccentRight: Color.FromArgb(225, 29, 72),
        AccentPrimary: Color.FromArgb(37, 99, 235),
        GridLine: Color.FromArgb(228, 233, 242),
        TooltipBackground: Color.FromArgb(250, 255, 255, 255),
        TooltipBorder: Color.FromArgb(199, 209, 224),
        KeycapBackground: Color.FromArgb(241, 245, 250),
        KeycapBorder: Color.FromArgb(201, 211, 226),
        SelectionBackground: Color.FromArgb(219, 234, 254),
        HeaderBackground: Color.FromArgb(255, 255, 255),
        StatusBackground: Color.FromArgb(248, 250, 252),
        LiveDot: Color.FromArgb(16, 163, 117));

    public static ThemeMode CurrentMode { get; private set; } = ThemeMode.System;

    public static ThemePalette Current => ResolvePalette(CurrentMode);

    public static event EventHandler? ThemeChanged;

    public static ThemeMode Parse(string? value) => value?.ToLowerInvariant() switch
    {
        "dark" => ThemeMode.Dark,
        "light" => ThemeMode.Light,
        _ => ThemeMode.System
    };

    public static string ToConfigValue(ThemeMode mode) => mode switch
    {
        ThemeMode.Dark => "Dark",
        ThemeMode.Light => "Light",
        _ => "System"
    };

    public static void SetMode(ThemeMode mode)
    {
        if (CurrentMode == mode)
            return;

        CurrentMode = mode;
        ThemeChanged?.Invoke(null, EventArgs.Empty);
    }

    public static void NotifySystemThemeChanged()
    {
        if (CurrentMode == ThemeMode.System)
            ThemeChanged?.Invoke(null, EventArgs.Empty);
    }

    public static ThemePalette ResolvePalette(ThemeMode mode) => mode switch
    {
        ThemeMode.Dark => Dark,
        ThemeMode.Light => Light,
        _ => ResolveSystemIsDark() ? Dark : Light
    };

    public static bool ResolveSystemIsDark()
    {
        try
        {
            using RegistryKey? key = Registry.CurrentUser.OpenSubKey(
                @"Software\Microsoft\Windows\CurrentVersion\Themes\Personalize", writable: false);
            if (key?.GetValue("AppsUseLightTheme") is int value)
                return value == 0;
        }
        catch
        {
            // Fall back to dark.
        }

        return false;
    }

    public static void ApplyNativeWindowChrome(Form form, ThemePalette palette)
    {
        if (!form.IsHandleCreated)
            return;

        try
        {
            int useDark = palette.IsDark ? 1 : 0;
            const int DwmwaUseImmersiveDarkMode = 20;
            const int DwmwaUseImmersiveDarkModeOld = 19;
            if (DwmSetWindowAttribute(form.Handle, DwmwaUseImmersiveDarkMode, ref useDark, sizeof(int)) != 0)
            {
                DwmSetWindowAttribute(form.Handle, DwmwaUseImmersiveDarkModeOld, ref useDark, sizeof(int));
            }
        }
        catch
        {
            // Older Windows builds ignore this attribute safely.
        }
    }

    public static void ApplyNativeScrollBarTheme(Control control, bool isDark)
    {
        if (!control.IsHandleCreated)
            return;

        try
        {
            SetWindowTheme(control.Handle, isDark ? "DarkMode_Explorer" : "Explorer", null);
            foreach (Control child in control.Controls)
            {
                if (child is ScrollBar)
                    SetWindowTheme(child.Handle, isDark ? "DarkMode_Explorer" : "Explorer", null);
            }
        }
        catch
        {
            // Ignore on older Windows versions.
        }
    }

    [DllImport("uxtheme.dll", CharSet = CharSet.Unicode)]
    private static extern int SetWindowTheme(IntPtr hwnd, string pszSubAppName, string? pszSubIdList);

    [DllImport("dwmapi.dll")]
    private static extern int DwmSetWindowAttribute(IntPtr hwnd, int attr, ref int attrValue, int attrSize);
}

public sealed class ThemedMenuRenderer : ToolStripProfessionalRenderer
{
    private readonly Func<ThemePalette> _paletteProvider;

    public ThemedMenuRenderer(Func<ThemePalette> paletteProvider)
        : base(new ThemedColorTable(paletteProvider))
    {
        _paletteProvider = paletteProvider;
        RoundedEdges = false;
    }

    protected override void OnRenderToolStripBackground(ToolStripRenderEventArgs e)
    {
        ThemePalette p = _paletteProvider();
        using var brush = new SolidBrush(p.Surface);
        e.Graphics.FillRectangle(brush, e.AffectedBounds);
    }

    protected override void OnRenderToolStripBorder(ToolStripRenderEventArgs e)
    {
        ThemePalette p = _paletteProvider();
        using var pen = new Pen(p.Border);
        var rect = e.AffectedBounds;
        e.Graphics.DrawRectangle(pen, rect.X, rect.Y, rect.Width - 1, rect.Height - 1);
    }

    protected override void OnRenderMenuItemBackground(ToolStripItemRenderEventArgs e)
    {
        ThemePalette p = _paletteProvider();
        var rect = new Rectangle(4, 1, e.Item.Width - 8, e.Item.Height - 2);
        if (e.Item.Selected && e.Item.Enabled)
        {
            DrawHelpers.FillRoundedRect(e.Graphics, rect, 5, p.SurfaceHover);
        }
    }

    protected override void OnRenderItemText(ToolStripItemTextRenderEventArgs e)
    {
        ThemePalette p = _paletteProvider();
        e.TextColor = e.Item.Enabled ? p.TextPrimary : p.TextMuted;
        base.OnRenderItemText(e);
    }

    protected override void OnRenderItemCheck(ToolStripItemImageRenderEventArgs e)
    {
        ThemePalette p = _paletteProvider();
        var g = e.Graphics;
        g.SmoothingMode = SmoothingMode.AntiAlias;
        var rect = e.ImageRectangle;
        using var pen = new Pen(p.AccentPrimary, 2f) { StartCap = LineCap.Round, EndCap = LineCap.Round };
        g.DrawLines(pen, [
            new PointF(rect.Left + rect.Width * 0.2f, rect.Top + rect.Height * 0.52f),
            new PointF(rect.Left + rect.Width * 0.42f, rect.Top + rect.Height * 0.74f),
            new PointF(rect.Left + rect.Width * 0.82f, rect.Top + rect.Height * 0.28f)
        ]);
    }

    protected override void OnRenderSeparator(ToolStripSeparatorRenderEventArgs e)
    {
        ThemePalette p = _paletteProvider();
        int y = e.Item.Height / 2;
        using var pen = new Pen(p.Border);
        e.Graphics.DrawLine(pen, 10, y, e.Item.Width - 10, y);
    }

    private sealed class ThemedColorTable(Func<ThemePalette> paletteProvider) : ProfessionalColorTable
    {
        public override Color MenuBorder => paletteProvider().Border;
        public override Color MenuItemBorder => Color.Transparent;
        public override Color ToolStripDropDownBackground => paletteProvider().Surface;
        public override Color ImageMarginGradientBegin => paletteProvider().Surface;
        public override Color ImageMarginGradientMiddle => paletteProvider().Surface;
        public override Color ImageMarginGradientEnd => paletteProvider().Surface;
        public override Color MenuItemSelected => paletteProvider().SurfaceHover;
        public override Color SeparatorDark => paletteProvider().Border;
        public override Color SeparatorLight => Color.Transparent;
    }
}

public static class DrawHelpers
{
    public static string UiFontFamily { get; } = ResolveUiFontFamily();

    private static string ResolveUiFontFamily()
    {
        try
        {
            using var fonts = new InstalledFontCollection();
            foreach (var family in fonts.Families)
            {
                if (string.Equals(family.Name, "Segoe UI Variable Text", StringComparison.OrdinalIgnoreCase))
                    return family.Name;
            }
        }
        catch
        {
            // Fall back safely.
        }

        return "Segoe UI";
    }

    public static GraphicsPath CreateRoundedRectPath(RectangleF rect, float radius)
    {
        var path = new GraphicsPath();
        float d = Math.Min(radius * 2f, Math.Min(rect.Width, rect.Height));
        if (d <= 0.5f)
        {
            path.AddRectangle(rect);
            return path;
        }

        path.AddArc(rect.X, rect.Y, d, d, 180, 90);
        path.AddArc(rect.Right - d, rect.Y, d, d, 270, 90);
        path.AddArc(rect.Right - d, rect.Bottom - d, d, d, 0, 90);
        path.AddArc(rect.X, rect.Bottom - d, d, d, 90, 90);
        path.CloseFigure();
        return path;
    }

    public static void FillRoundedRect(Graphics g, RectangleF rect, float radius, Color color)
    {
        using var path = CreateRoundedRectPath(rect, radius);
        using var brush = new SolidBrush(color);
        g.FillPath(brush, path);
    }

    public static void DrawRoundedRect(Graphics g, RectangleF rect, float radius, Color color, float width = 1f)
    {
        using var path = CreateRoundedRectPath(rect, radius);
        using var pen = new Pen(color, width);
        g.DrawPath(pen, path);
    }

    public static string FormatCompact(long value)
    {
        if (value >= 1_000_000)
            return (value / 1_000_000.0).ToString("0.#") + "M";
        if (value >= 1_000)
            return (value / 1_000.0).ToString("0.#") + "K";
        return value.ToString("N0");
    }

    public static void DrawKeyboardIcon(Graphics g, RectangleF bounds, Color color)
    {
        g.SmoothingMode = SmoothingMode.AntiAlias;
        float w = bounds.Width;
        float h = bounds.Height * 0.68f;
        float y = bounds.Y + (bounds.Height - h) * 0.5f;
        var body = new RectangleF(bounds.X, y, w, h);

        using var pen = new Pen(color, Math.Max(1.4f, w * 0.08f));
        using var path = CreateRoundedRectPath(body, w * 0.16f);
        g.DrawPath(pen, path);

        using var brush = new SolidBrush(color);
        float keyW = w * 0.13f;
        float keyH = h * 0.16f;
        float startX = body.X + w * 0.16f;
        float row1Y = body.Y + h * 0.24f;
        float gap = w * 0.06f;

        for (int i = 0; i < 4; i++)
            g.FillRectangle(brush, startX + i * (keyW + gap), row1Y, keyW, keyH);

        float row2Y = body.Y + h * 0.58f;
        g.FillRectangle(brush, startX + keyW * 0.6f, row2Y, w * 0.52f, keyH);
    }

    public static void DrawMouseButtonIcon(Graphics g, RectangleF bounds, Color color, bool isLeft)
    {
        g.SmoothingMode = SmoothingMode.AntiAlias;
        float w = bounds.Width * 0.68f;
        float h = bounds.Height * 0.94f;
        float x = bounds.X + (bounds.Width - w) * 0.5f;
        float y = bounds.Y + (bounds.Height - h) * 0.5f;
        var body = new RectangleF(x, y, w, h);

        using var path = CreateRoundedRectPath(body, w * 0.45f);
        using var pen = new Pen(color, Math.Max(1.4f, bounds.Width * 0.08f));

        float midX = body.X + body.Width * 0.5f;
        float splitY = body.Y + body.Height * 0.44f;

        var oldClip = g.Clip;
        g.SetClip(path, CombineMode.Intersect);
        var highlightRect = isLeft
            ? new RectangleF(body.X, body.Y, body.Width * 0.5f, body.Height * 0.44f)
            : new RectangleF(midX, body.Y, body.Width * 0.5f, body.Height * 0.44f);
        using (var fill = new SolidBrush(Color.FromArgb(145, color)))
        {
            g.FillRectangle(fill, highlightRect);
        }
        g.Clip = oldClip;

        g.DrawPath(pen, path);
        g.DrawLine(pen, body.X, splitY, body.Right, splitY);
        g.DrawLine(pen, midX, body.Y, midX, splitY);
    }

    public static void DrawSearchIcon(Graphics g, RectangleF bounds, Color color)
    {
        g.SmoothingMode = SmoothingMode.AntiAlias;
        float d = Math.Min(bounds.Width, bounds.Height) * 0.72f;
        using var pen = new Pen(color, 1.5f) { StartCap = LineCap.Round, EndCap = LineCap.Round };
        g.DrawEllipse(pen, bounds.X, bounds.Y, d, d);
        g.DrawLine(pen, bounds.X + d * 0.85f, bounds.Y + d * 0.85f, bounds.Right, bounds.Bottom);
    }

    public static void DrawExportIcon(Graphics g, RectangleF bounds, Color color)
    {
        g.SmoothingMode = SmoothingMode.AntiAlias;
        using var pen = new Pen(color, 1.5f) { StartCap = LineCap.Round, EndCap = LineCap.Round, LineJoin = LineJoin.Round };
        float midX = bounds.X + bounds.Width / 2f;
        float trayTop = bounds.Y + bounds.Height * 0.58f;

        // Tray
        g.DrawLines(pen, [
            new PointF(bounds.Left, trayTop),
            new PointF(bounds.Left, bounds.Bottom),
            new PointF(bounds.Right, bounds.Bottom),
            new PointF(bounds.Right, trayTop)
        ]);

        // Down arrow
        g.DrawLine(pen, midX, bounds.Top, midX, bounds.Y + bounds.Height * 0.68f);
        g.DrawLines(pen, [
            new PointF(midX - bounds.Width * 0.24f, bounds.Y + bounds.Height * 0.44f),
            new PointF(midX, bounds.Y + bounds.Height * 0.68f),
            new PointF(midX + bounds.Width * 0.24f, bounds.Y + bounds.Height * 0.44f)
        ]);
    }

    public static void DrawSunIcon(Graphics g, RectangleF bounds, Color color)
    {
        g.SmoothingMode = SmoothingMode.AntiAlias;
        float cx = bounds.X + bounds.Width / 2f;
        float cy = bounds.Y + bounds.Height / 2f;
        float r = Math.Min(bounds.Width, bounds.Height) * 0.22f;

        using var pen = new Pen(color, 1.5f) { StartCap = LineCap.Round, EndCap = LineCap.Round };
        g.DrawEllipse(pen, cx - r, cy - r, r * 2, r * 2);

        float r1 = r * 1.45f;
        float r2 = r * 2.0f;
        for (int i = 0; i < 8; i++)
        {
            double angle = i * Math.PI / 4.0;
            float cos = (float)Math.Cos(angle);
            float sin = (float)Math.Sin(angle);
            g.DrawLine(pen, cx + cos * r1, cy + sin * r1, cx + cos * r2, cy + sin * r2);
        }
    }

    public static void DrawMoonIcon(Graphics g, RectangleF bounds, Color color)
    {
        g.SmoothingMode = SmoothingMode.AntiAlias;
        float size = Math.Min(bounds.Width, bounds.Height) * 0.72f;
        float x = bounds.X + (bounds.Width - size) / 2f;
        float y = bounds.Y + (bounds.Height - size) / 2f;

        using var outer = new GraphicsPath();
        outer.AddEllipse(x, y, size, size);
        using var cut = new GraphicsPath();
        cut.AddEllipse(x + size * 0.30f, y - size * 0.06f, size * 0.76f, size * 0.76f);
        using var region = new Region(outer);
        region.Exclude(cut);
        using var brush = new SolidBrush(color);
        g.FillRegion(brush, region);
    }

    public static void EnableDoubleBuffering(Control control)
    {
        typeof(Control).GetProperty(
            "DoubleBuffered",
            System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic)
            ?.SetValue(control, true);
    }
}
