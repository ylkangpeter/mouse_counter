using System.Drawing.Drawing2D;

namespace MouseClickRecorder.UI.Controls;

public enum KpiCardKind
{
    Keyboard,
    LeftClick,
    RightClick
}

public sealed class KpiCardControl : Control
{
    private readonly KpiCardKind _kind;
    private ThemePalette _palette = ThemeManager.Current;
    private string _title = string.Empty;
    private string _todayLabel = "Today";
    private string _allTimeLabel = "All-time";
    private long _todayCount;
    private long _allTimeCount;
    private bool _hovered;

    public KpiCardControl(KpiCardKind kind)
    {
        _kind = kind;
        SetStyle(
            ControlStyles.AllPaintingInWmPaint |
            ControlStyles.OptimizedDoubleBuffer |
            ControlStyles.ResizeRedraw |
            ControlStyles.UserPaint,
            true);
    }

    public void ApplyTheme(ThemePalette palette)
    {
        _palette = palette;
        Invalidate();
    }

    public void SetLabels(string title, string todayLabel, string allTimeLabel)
    {
        if (_title == title && _todayLabel == todayLabel && _allTimeLabel == allTimeLabel)
            return;

        _title = title;
        _todayLabel = todayLabel;
        _allTimeLabel = allTimeLabel;
        Invalidate();
    }

    public void SetValues(long todayCount, long allTimeCount)
    {
        if (_todayCount == todayCount && _allTimeCount == allTimeCount)
            return;

        _todayCount = todayCount;
        _allTimeCount = allTimeCount;
        Invalidate();
    }

    protected override void OnMouseEnter(EventArgs e)
    {
        base.OnMouseEnter(e);
        _hovered = true;
        Invalidate();
    }

    protected override void OnMouseLeave(EventArgs e)
    {
        base.OnMouseLeave(e);
        _hovered = false;
        Invalidate();
    }

    protected override void OnPaint(PaintEventArgs e)
    {
        base.OnPaint(e);
        Graphics g = e.Graphics;
        g.SmoothingMode = SmoothingMode.AntiAlias;
        g.TextRenderingHint = System.Drawing.Text.TextRenderingHint.ClearTypeGridFit;

        using (var bg = new SolidBrush(Parent?.BackColor ?? _palette.Background))
            g.FillRectangle(bg, ClientRectangle);

        float scale = DeviceDpi / 96f;
        float radius = 14f * scale;
        var cardRect = new RectangleF(1f, 1f, Width - 2f, Height - 2f);

        Color accent = _kind switch
        {
            KpiCardKind.Keyboard => _palette.AccentKeyboard,
            KpiCardKind.LeftClick => _palette.AccentLeft,
            _ => _palette.AccentRight
        };

        using (var cardPath = DrawHelpers.CreateRoundedRectPath(cardRect, radius))
        {
            using (var fillBrush = new SolidBrush(_palette.Surface))
                g.FillPath(fillBrush, cardPath);

            // Subtle accent top glow for modern depth
            var oldClip = g.Clip;
            g.SetClip(cardPath, CombineMode.Intersect);
            float glowH = 44f * scale;
            using (var glow = new LinearGradientBrush(
                new RectangleF(cardRect.X, cardRect.Y, cardRect.Width, glowH),
                Color.FromArgb(_palette.IsDark ? 24 : 14, accent),
                Color.FromArgb(0, accent),
                LinearGradientMode.Vertical))
            {
                g.FillRectangle(glow, cardRect.X, cardRect.Y, cardRect.Width, glowH);
            }
            g.Clip = oldClip;

            Color borderCol = _hovered ? Color.FromArgb(_palette.IsDark ? 120 : 140, accent) : _palette.Border;
            using var borderPen = new Pen(borderCol, _hovered ? 1.3f : 1f);
            g.DrawPath(borderPen, cardPath);
        }

        // Left accent pill
        float stripeW = 3.5f * scale;
        float stripePad = 18f * scale;
        var stripe = new RectangleF(cardRect.X + 1.5f, cardRect.Y + stripePad, stripeW, cardRect.Height - stripePad * 2f);
        DrawHelpers.FillRoundedRect(g, stripe, stripeW / 2f, accent);

        float padX = 20f * scale;
        float padY = 16f * scale;

        // Icon badge
        float badgeSize = 34f * scale;
        var badgeRect = new RectangleF(padX, padY, badgeSize, badgeSize);
        DrawHelpers.FillRoundedRect(g, badgeRect, 10f * scale, Color.FromArgb(_palette.IsDark ? 36 : 22, accent));

        float iconPad = 8f * scale;
        var iconRect = new RectangleF(
            badgeRect.X + iconPad,
            badgeRect.Y + iconPad,
            badgeRect.Width - iconPad * 2f,
            badgeRect.Height - iconPad * 2f);

        if (_kind == KpiCardKind.Keyboard)
            DrawHelpers.DrawKeyboardIcon(g, iconRect, accent);
        else
            DrawHelpers.DrawMouseButtonIcon(g, iconRect, accent, _kind == KpiCardKind.LeftClick);

        // Title
        using var titleFont = new Font(DrawHelpers.UiFontFamily, 10f, FontStyle.Bold);
        var titleRect = new Rectangle(
            (int)(badgeRect.Right + 10f * scale),
            (int)badgeRect.Y,
            Math.Max(10, (int)(Width - badgeRect.Right - 78f * scale)),
            (int)badgeSize);
        TextRenderer.DrawText(g, _title, titleFont, titleRect, _palette.TextSecondary,
            TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix | TextFormatFlags.EndEllipsis);

        // Today pill
        using var pillFont = new Font(DrawHelpers.UiFontFamily, 7.8f, FontStyle.Bold);
        Size pillText = TextRenderer.MeasureText(g, _todayLabel, pillFont);
        float pillW = pillText.Width + 14f * scale;
        float pillH = 22f * scale;
        var pillRect = new RectangleF(Width - padX - pillW, padY + (badgeSize - pillH) / 2f, pillW, pillH);
        DrawHelpers.FillRoundedRect(g, pillRect, pillH / 2f, Color.FromArgb(_palette.IsDark ? 34 : 20, accent));
        TextRenderer.DrawText(g, _todayLabel, pillFont, Rectangle.Round(pillRect), accent,
            TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix | TextFormatFlags.SingleLine);

        // Large today count
        using var valueFont = new Font(DrawHelpers.UiFontFamily, 26f, FontStyle.Bold);
        var valueRect = new Rectangle(
            (int)padX,
            (int)(badgeRect.Bottom + 6f * scale),
            Math.Max(10, (int)(Width - padX * 2f)),
            (int)(46f * scale));
        TextRenderer.DrawText(g, _todayCount.ToString("N0"), valueFont, valueRect, _palette.TextPrimary,
            TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix | TextFormatFlags.SingleLine);

        // Divider
        float divY = Height - 36f * scale;
        using (var divPen = new Pen(_palette.GridLine))
            g.DrawLine(divPen, padX, divY, Width - padX, divY);

        // All-time footer
        using var footerFont = new Font(DrawHelpers.UiFontFamily, 8.8f, FontStyle.Regular);
        using var footerBoldFont = new Font(DrawHelpers.UiFontFamily, 9.0f, FontStyle.Bold);
        var footerLeft = new Rectangle((int)padX, (int)divY, (int)(Width * 0.48f), (int)(Height - divY - 2));
        var footerRight = new Rectangle((int)(Width * 0.42f), (int)divY, (int)(Width * 0.58f - padX), (int)(Height - divY - 2));

        TextRenderer.DrawText(g, _allTimeLabel, footerFont, footerLeft, _palette.TextMuted,
            TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix);
        TextRenderer.DrawText(g, _allTimeCount.ToString("N0"), footerBoldFont, footerRight, _palette.TextSecondary,
            TextFormatFlags.Right | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix);
    }
}
