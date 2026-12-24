using System.Drawing.Drawing2D;

namespace MouseClickRecorder.UI.Controls;

public sealed class RoundedSearchBox : UserControl
{
    private readonly TextBox _inner;
    private ThemePalette _palette = ThemeManager.Current;
    private string _placeholderText = string.Empty;
    private bool _focused;
    private bool _clearHovered;
    private RectangleF _clearRect;

    public event EventHandler? SearchTextChanged;

    public string SearchText
    {
        get => _inner.Text;
        set
        {
            _inner.Text = value;
            UpdateInnerVisibility();
        }
    }

    public string PlaceholderText
    {
        get => _placeholderText;
        set
        {
            _placeholderText = value ?? string.Empty;
            Invalidate();
        }
    }

    public RoundedSearchBox()
    {
        SetStyle(
            ControlStyles.AllPaintingInWmPaint |
            ControlStyles.OptimizedDoubleBuffer |
            ControlStyles.ResizeRedraw |
            ControlStyles.UserPaint,
            true);

        Cursor = Cursors.IBeam;
        _inner = new TextBox
        {
            BorderStyle = BorderStyle.None,
            Font = new Font(DrawHelpers.UiFontFamily, 9.2f, FontStyle.Regular),
            Visible = false
        };

        _inner.TextChanged += (_, _) =>
        {
            UpdateInnerVisibility();
            Invalidate();
            SearchTextChanged?.Invoke(this, EventArgs.Empty);
        };
        _inner.GotFocus += (_, _) =>
        {
            _focused = true;
            UpdateInnerVisibility();
            Invalidate();
        };
        _inner.LostFocus += (_, _) =>
        {
            _focused = false;
            UpdateInnerVisibility();
            Invalidate();
        };

        Controls.Add(_inner);
        ApplyTheme(_palette);
        LayoutInner();
    }

    private void UpdateInnerVisibility()
    {
        _inner.Visible = _focused || !string.IsNullOrEmpty(_inner.Text);
    }

    public void ApplyTheme(ThemePalette palette)
    {
        _palette = palette;
        BackColor = palette.Background;
        _inner.BackColor = palette.Surface;
        _inner.ForeColor = palette.TextPrimary;
        Invalidate();
    }

    protected override void OnResize(EventArgs e)
    {
        base.OnResize(e);
        LayoutInner();
    }

    protected override void OnClick(EventArgs e)
    {
        base.OnClick(e);
        _inner.Focus();
    }

    protected override void OnMouseMove(MouseEventArgs e)
    {
        base.OnMouseMove(e);
        bool showClear = !string.IsNullOrEmpty(_inner.Text);
        bool hit = showClear && _clearRect.Contains(e.Location);
        if (hit != _clearHovered)
        {
            _clearHovered = hit;
            Cursor = hit ? Cursors.Hand : Cursors.IBeam;
            Invalidate();
        }
    }

    protected override void OnMouseLeave(EventArgs e)
    {
        base.OnMouseLeave(e);
        if (_clearHovered)
        {
            _clearHovered = false;
            Cursor = Cursors.IBeam;
            Invalidate();
        }
    }

    protected override void OnMouseDown(MouseEventArgs e)
    {
        base.OnMouseDown(e);
        if (e.Button == MouseButtons.Left && !string.IsNullOrEmpty(_inner.Text) && _clearRect.Contains(e.Location))
        {
            _inner.Clear();
            _inner.Focus();
        }
        else
        {
            _inner.Visible = true;
            _inner.Focus();
        }
    }

    private void LayoutInner()
    {
        float scale = DeviceDpi / 96f;
        int leftPad = (int)(32 * scale);
        int rightPad = (int)(28 * scale);
        int innerH = _inner.PreferredHeight;
        _inner.SetBounds(
            leftPad,
            Math.Max(2, (Height - innerH) / 2),
            Math.Max(20, Width - leftPad - rightPad),
            innerH);
        _clearRect = new RectangleF(Width - 26f * scale, (Height - 18f * scale) / 2f, 18f * scale, 18f * scale);
    }

    protected override void OnPaint(PaintEventArgs e)
    {
        base.OnPaint(e);
        Graphics g = e.Graphics;
        g.SmoothingMode = SmoothingMode.AntiAlias;

        using (var bg = new SolidBrush(Parent?.BackColor ?? _palette.Background))
            g.FillRectangle(bg, ClientRectangle);

        float scale = DeviceDpi / 96f;
        float radius = 8f * scale;
        var rect = new RectangleF(0.75f, 0.75f, Width - 1.5f, Height - 1.5f);

        DrawHelpers.FillRoundedRect(g, rect, radius, _palette.Surface);
        Color borderColor = _focused ? _palette.AccentPrimary : _palette.Border;
        DrawHelpers.DrawRoundedRect(g, rect, radius, borderColor, _focused ? 1.5f : 1f);

        float iconSize = 13f * scale;
        var iconRect = new RectangleF(11f * scale, (Height - iconSize) / 2f, iconSize, iconSize);
        DrawHelpers.DrawSearchIcon(g, iconRect, _focused ? _palette.AccentPrimary : _palette.TextMuted);

        if (!_inner.Visible && !string.IsNullOrEmpty(_placeholderText))
        {
            using var phFont = new Font(DrawHelpers.UiFontFamily, 9.0f, FontStyle.Regular);
            var phRect = new Rectangle((int)(32 * scale), 0, Math.Max(10, Width - (int)(44 * scale)), Height);
            TextRenderer.DrawText(g, _placeholderText, phFont, phRect, _palette.TextMuted,
                TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix | TextFormatFlags.EndEllipsis);
        }

        if (!string.IsNullOrEmpty(_inner.Text))
        {
            if (_clearHovered)
                DrawHelpers.FillRoundedRect(g, _clearRect, _clearRect.Height / 2f, _palette.SurfaceHover);

            float p = 5.5f * scale;
            using var pen = new Pen(_clearHovered ? _palette.TextPrimary : _palette.TextMuted, 1.4f)
            {
                StartCap = LineCap.Round,
                EndCap = LineCap.Round
            };
            g.DrawLine(pen, _clearRect.Left + p, _clearRect.Top + p, _clearRect.Right - p, _clearRect.Bottom - p);
            g.DrawLine(pen, _clearRect.Right - p, _clearRect.Top + p, _clearRect.Left + p, _clearRect.Bottom - p);
        }
    }
}
