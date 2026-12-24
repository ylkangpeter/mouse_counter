using System.Drawing.Drawing2D;

namespace MouseClickRecorder.UI.Controls;

public sealed class SegmentedNavControl : Control
{
    private string[] _items = [];
    private int _selectedIndex;
    private int _hoveredIndex = -1;
    private RectangleF[] _itemRects = [];
    private ThemePalette _palette = ThemeManager.Current;

    public event EventHandler? SelectedIndexChanged;

    public int SelectedIndex
    {
        get => _selectedIndex;
        set
        {
            int clamped = _items.Length == 0 ? 0 : Math.Clamp(value, 0, _items.Length - 1);
            if (_selectedIndex == clamped)
                return;

            _selectedIndex = clamped;
            Invalidate();
            SelectedIndexChanged?.Invoke(this, EventArgs.Empty);
        }
    }

    public bool Compact { get; set; }

    public SegmentedNavControl()
    {
        SetStyle(
            ControlStyles.AllPaintingInWmPaint |
            ControlStyles.OptimizedDoubleBuffer |
            ControlStyles.ResizeRedraw |
            ControlStyles.UserPaint |
            ControlStyles.Selectable,
            true);
        Cursor = Cursors.Hand;
        Font = new Font(DrawHelpers.UiFontFamily, 9f, FontStyle.Regular);
    }

    public void SetItems(string[] items, int? selectedIndex = null)
    {
        _items = items ?? [];
        if (selectedIndex.HasValue && _items.Length > 0)
            _selectedIndex = Math.Clamp(selectedIndex.Value, 0, _items.Length - 1);
        else if (_selectedIndex >= _items.Length)
            _selectedIndex = Math.Max(0, _items.Length - 1);

        UpdatePreferredWidth();
        Invalidate();
    }

    public void ApplyTheme(ThemePalette palette)
    {
        _palette = palette;
        BackColor = palette.HeaderBackground;
        Invalidate();
    }

    public void UpdatePreferredWidth()
    {
        if (_items.Length == 0)
            return;

        float scale = DeviceDpi / 96f;
        int padX = (int)((Compact ? 12 : 18) * scale);
        int containerPad = (int)(6 * scale);
        int total = containerPad * 2;

        using var font = new Font(DrawHelpers.UiFontFamily, Compact ? 8.5f : 9.2f, FontStyle.Bold);
        using var g = CreateGraphics();
        foreach (string item in _items)
        {
            Size measured = TextRenderer.MeasureText(g, item, font);
            total += Math.Max((int)((Compact ? 38 : 66) * scale), measured.Width + padX * 2);
        }

        Width = total;
        Height = (int)((Compact ? 30 : 34) * scale);
    }

    protected override void OnPaint(PaintEventArgs e)
    {
        base.OnPaint(e);
        Graphics g = e.Graphics;
        g.SmoothingMode = SmoothingMode.AntiAlias;
        g.TextRenderingHint = System.Drawing.Text.TextRenderingHint.ClearTypeGridFit;

        using (var bgBrush = new SolidBrush(Parent?.BackColor ?? _palette.Background))
        {
            g.FillRectangle(bgBrush, ClientRectangle);
        }

        if (_items.Length == 0)
            return;

        float scale = DeviceDpi / 96f;
        float radius = (Compact ? 7f : 8f) * scale;
        var trackRect = new RectangleF(0.5f, 0.5f, Width - 1f, Height - 1f);
        DrawHelpers.FillRoundedRect(g, trackRect, radius, _palette.SurfaceAlt);
        DrawHelpers.DrawRoundedRect(g, trackRect, radius, _palette.Border);

        float pad = 3f * scale;
        float innerWidth = Width - pad * 2f;
        float itemHeight = Height - pad * 2f;
        float cellWidth = innerWidth / _items.Length;

        _itemRects = new RectangleF[_items.Length];

        using var activeFont = new Font(DrawHelpers.UiFontFamily, Compact ? 8.5f : 9.2f, FontStyle.Bold);
        using var normalFont = new Font(DrawHelpers.UiFontFamily, Compact ? 8.5f : 9.2f, FontStyle.Regular);

        for (int i = 0; i < _items.Length; i++)
        {
            var rect = new RectangleF(pad + i * cellWidth, pad, cellWidth, itemHeight);
            _itemRects[i] = rect;

            if (i == _selectedIndex)
            {
                Color activeFill = _palette.IsDark ? _palette.SurfaceHover : _palette.Surface;
                DrawHelpers.FillRoundedRect(g, rect, Math.Max(4f, radius - 2f), activeFill);
                DrawHelpers.DrawRoundedRect(g, rect, Math.Max(4f, radius - 2f),
                    _palette.IsDark ? Color.FromArgb(80, _palette.AccentPrimary) : _palette.Border);
            }
            else if (i == _hoveredIndex)
            {
                DrawHelpers.FillRoundedRect(g, rect, Math.Max(4f, radius - 2f),
                    Color.FromArgb(40, _palette.TextSecondary));
            }

            Color textColor = i == _selectedIndex ? _palette.TextPrimary : _palette.TextSecondary;
            Font font = i == _selectedIndex ? activeFont : normalFont;
            TextRenderer.DrawText(
                g,
                _items[i],
                font,
                Rectangle.Round(rect),
                textColor,
                TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix | TextFormatFlags.SingleLine);
        }
    }

    protected override void OnMouseMove(MouseEventArgs e)
    {
        base.OnMouseMove(e);
        int idx = HitTest(e.Location);
        if (idx != _hoveredIndex)
        {
            _hoveredIndex = idx;
            Invalidate();
        }
    }

    protected override void OnMouseLeave(EventArgs e)
    {
        base.OnMouseLeave(e);
        if (_hoveredIndex != -1)
        {
            _hoveredIndex = -1;
            Invalidate();
        }
    }

    protected override void OnMouseDown(MouseEventArgs e)
    {
        base.OnMouseDown(e);
        if (e.Button != MouseButtons.Left)
            return;

        int idx = HitTest(e.Location);
        if (idx >= 0)
            SelectedIndex = idx;
    }

    protected override bool IsInputKey(Keys keyData) =>
        keyData is Keys.Left or Keys.Right || base.IsInputKey(keyData);

    protected override void OnKeyDown(KeyEventArgs e)
    {
        base.OnKeyDown(e);
        if (e.KeyCode == Keys.Left && _selectedIndex > 0)
            SelectedIndex--;
        else if (e.KeyCode == Keys.Right && _selectedIndex < _items.Length - 1)
            SelectedIndex++;
    }

    private int HitTest(Point location)
    {
        for (int i = 0; i < _itemRects.Length; i++)
        {
            if (_itemRects[i].Contains(location))
                return i;
        }
        return -1;
    }
}
