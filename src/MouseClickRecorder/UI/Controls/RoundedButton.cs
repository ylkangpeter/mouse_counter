using System.Drawing.Drawing2D;

namespace MouseClickRecorder.UI.Controls;

public enum RoundedButtonIcon
{
    None,
    Export
}

public sealed class RoundedButton : Control
{
    private ThemePalette _palette = ThemeManager.Current;
    private bool _hovered;
    private bool _pressed;

    public bool IsPrimary { get; set; }
    public RoundedButtonIcon IconKind { get; set; } = RoundedButtonIcon.None;

    public RoundedButton()
    {
        SetStyle(
            ControlStyles.AllPaintingInWmPaint |
            ControlStyles.OptimizedDoubleBuffer |
            ControlStyles.ResizeRedraw |
            ControlStyles.UserPaint |
            ControlStyles.Selectable,
            true);
        Cursor = Cursors.Hand;
        Font = new Font(DrawHelpers.UiFontFamily, 9f, FontStyle.Bold);
    }

    public void ApplyTheme(ThemePalette palette)
    {
        _palette = palette;
        Invalidate();
    }

    protected override void OnTextChanged(EventArgs e)
    {
        base.OnTextChanged(e);
        Invalidate();
    }

    protected override void OnMouseEnter(EventArgs e) { base.OnMouseEnter(e); _hovered = true; Invalidate(); }
    protected override void OnMouseLeave(EventArgs e) { base.OnMouseLeave(e); _hovered = false; _pressed = false; Invalidate(); }
    protected override void OnMouseDown(MouseEventArgs e) { base.OnMouseDown(e); if (e.Button == MouseButtons.Left) { _pressed = true; Invalidate(); } }
    protected override void OnMouseUp(MouseEventArgs e) { base.OnMouseUp(e); _pressed = false; Invalidate(); }

    protected override void OnPaint(PaintEventArgs e)
    {
        base.OnPaint(e);
        Graphics g = e.Graphics;
        g.SmoothingMode = SmoothingMode.AntiAlias;
        g.TextRenderingHint = System.Drawing.Text.TextRenderingHint.ClearTypeGridFit;

        using (var bg = new SolidBrush(Parent?.BackColor ?? _palette.Background))
            g.FillRectangle(bg, ClientRectangle);

        float scale = DeviceDpi / 96f;
        float radius = 8f * scale;
        var rect = new RectangleF(0.75f, 0.75f, Width - 1.5f, Height - 1.5f);

        Color fill;
        Color border;
        Color fg;

        if (IsPrimary)
        {
            fill = _pressed ? ControlPaint.Dark(_palette.AccentPrimary, 0.1f)
                 : _hovered ? ControlPaint.Light(_palette.AccentPrimary, 0.1f)
                 : _palette.AccentPrimary;
            border = fill;
            fg = Color.White;
        }
        else
        {
            fill = _pressed ? _palette.SurfaceAlt
                 : _hovered ? _palette.SurfaceHover
                 : _palette.Surface;
            border = _hovered ? Color.FromArgb(140, _palette.AccentPrimary) : _palette.Border;
            fg = _palette.TextPrimary;
        }

        DrawHelpers.FillRoundedRect(g, rect, radius, fill);
        DrawHelpers.DrawRoundedRect(g, rect, radius, border);

        using var font = new Font(DrawHelpers.UiFontFamily, 8.8f, FontStyle.Bold);
        Size textSz = TextRenderer.MeasureText(g, Text, font);

        if (IconKind == RoundedButtonIcon.Export)
        {
            float iconSize = 13f * scale;
            float gap = 6f * scale;
            float contentW = iconSize + gap + textSz.Width;
            float startX = Math.Max(8f * scale, (Width - contentW) / 2f);

            var iconRect = new RectangleF(startX, (Height - iconSize) / 2f, iconSize, iconSize);
            DrawHelpers.DrawExportIcon(g, iconRect, fg);

            var textRect = new Rectangle((int)(startX + iconSize + gap), 0, Math.Max(10, (int)(Width - startX - iconSize - gap)), Height);
            TextRenderer.DrawText(g, Text, font, textRect, fg,
                TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix | TextFormatFlags.SingleLine);
        }
        else
        {
            TextRenderer.DrawText(g, Text, font, ClientRectangle, fg,
                TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix | TextFormatFlags.SingleLine);
        }
    }
}
