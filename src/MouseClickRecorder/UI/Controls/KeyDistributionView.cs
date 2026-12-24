using System.Drawing.Drawing2D;
using MouseClickRecorder.Core;

namespace MouseClickRecorder.UI.Controls;

public sealed class KeyDistributionView : UserControl
{
    private readonly Panel _toolbar;
    private readonly RoundedSearchBox _searchBox;
    private readonly Label _summaryLabel;
    private readonly KeyListSurface _listSurface;

    private List<KeyStat> _allStats = [];
    private ThemePalette _palette = ThemeManager.Current;

    public KeyDistributionView()
    {
        SetStyle(ControlStyles.AllPaintingInWmPaint | ControlStyles.OptimizedDoubleBuffer | ControlStyles.ResizeRedraw, true);

        _toolbar = new Panel { Dock = DockStyle.Top, Height = 50 };
        _searchBox = new RoundedSearchBox();
        _searchBox.SearchTextChanged += (_, _) => ApplyFilter();

        _summaryLabel = new Label
        {
            AutoSize = false,
            TextAlign = ContentAlignment.MiddleRight,
            Font = new Font(DrawHelpers.UiFontFamily, 9f)
        };

        _toolbar.Controls.Add(_searchBox);
        _toolbar.Controls.Add(_summaryLabel);
        _toolbar.Resize += (_, _) => LayoutToolbar();

        _listSurface = new KeyListSurface { Dock = DockStyle.Fill };

        Controls.Add(_listSurface);
        Controls.Add(_toolbar);

        ApplyLocalization();
        ApplyTheme(_palette);
        LayoutToolbar();
    }

    public void SetData(List<KeyStat> stats)
    {
        _allStats = stats ?? [];
        ApplyFilter();
    }

    public void ApplyLocalization()
    {
        _searchBox.PlaceholderText = Localization.T("SearchKey");
        _listSurface.SetEmptyMessage(Localization.T("KeysEmpty"));
        _listSurface.Invalidate();
        ApplyFilter();
    }

    public void ApplyTheme(ThemePalette palette)
    {
        _palette = palette;
        BackColor = palette.Background;
        _toolbar.BackColor = palette.Background;
        _searchBox.ApplyTheme(palette);
        _summaryLabel.ForeColor = palette.TextSecondary;
        _listSurface.ApplyTheme(palette);
    }

    private void LayoutToolbar()
    {
        float scale = DeviceDpi / 96f;
        _toolbar.Height = (int)(50 * scale);
        int h = (int)(34 * scale);
        int y = (int)(4 * scale);
        _searchBox.SetBounds(0, y, (int)(250 * scale), h);
        _summaryLabel.SetBounds(
            _searchBox.Right + (int)(12 * scale),
            y,
            Math.Max(10, _toolbar.Width - _searchBox.Right - (int)(12 * scale)),
            h);
    }

    private void ApplyFilter()
    {
        string filter = _searchBox.SearchText.Trim();
        List<KeyStat> filtered = string.IsNullOrEmpty(filter)
            ? _allStats
            : _allStats.Where(s => s.KeyName.Contains(filter, StringComparison.OrdinalIgnoreCase)).ToList();

        long maxCount = _allStats.Count > 0 ? _allStats.Max(s => s.PressCount) : 0;
        long totalPresses = filtered.Sum(s => s.PressCount);
        _summaryLabel.Text = Localization.F("KeysSummary", filtered.Count, totalPresses);
        _listSurface.SetItems(filtered, maxCount);
    }

    private sealed class KeyListSurface : UserControl
    {
        private readonly VScrollBar _scrollBar;
        private List<KeyStat> _items = [];
        private long _maxCount;
        private ThemePalette _palette = ThemeManager.Current;
        private string _emptyMessage = string.Empty;
        private int _hoveredIndex = -1;

        public KeyListSurface()
        {
            SetStyle(
                ControlStyles.AllPaintingInWmPaint |
                ControlStyles.OptimizedDoubleBuffer |
                ControlStyles.ResizeRedraw |
                ControlStyles.UserPaint,
                true);

            _scrollBar = new VScrollBar { Dock = DockStyle.Right, Visible = false };
            _scrollBar.ValueChanged += (_, _) => Invalidate();
            _scrollBar.HandleCreated += (_, _) => ThemeManager.ApplyNativeScrollBarTheme(_scrollBar, _palette.IsDark);
            Controls.Add(_scrollBar);
        }

        private int HeaderHeight => (int)(36 * (DeviceDpi / 96f));
        private int RowHeight => (int)(46 * (DeviceDpi / 96f));

        public void SetItems(List<KeyStat> items, long maxCount)
        {
            _items = items;
            _maxCount = Math.Max(1, maxCount);
            if (_hoveredIndex >= _items.Count)
                _hoveredIndex = -1;
            UpdateScrollBar();
            Invalidate();
        }

        public void SetEmptyMessage(string msg)
        {
            _emptyMessage = msg;
            Invalidate();
        }

        public void ApplyTheme(ThemePalette palette)
        {
            _palette = palette;
            BackColor = palette.Background;
            ThemeManager.ApplyNativeScrollBarTheme(_scrollBar, palette.IsDark);
            Invalidate();
        }

        protected override void OnResize(EventArgs e)
        {
            base.OnResize(e);
            UpdateScrollBar();
        }

        protected override void OnMouseWheel(MouseEventArgs e)
        {
            base.OnMouseWheel(e);
            if (!_scrollBar.Visible)
                return;

            int delta = -(e.Delta / 120) * RowHeight * 2;
            int max = Math.Max(0, _scrollBar.Maximum - _scrollBar.LargeChange + 1);
            _scrollBar.Value = Math.Clamp(_scrollBar.Value + delta, 0, max);
        }

        protected override void OnMouseMove(MouseEventArgs e)
        {
            base.OnMouseMove(e);
            int headerH = HeaderHeight;
            if (e.Y < headerH + 2 || _items.Count == 0)
            {
                if (_hoveredIndex != -1) { _hoveredIndex = -1; Invalidate(); }
                return;
            }

            int scrollOffset = _scrollBar.Visible ? _scrollBar.Value : 0;
            int idx = (e.Y - headerH - 4 + scrollOffset) / RowHeight;
            if (idx < 0 || idx >= _items.Count)
                idx = -1;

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

        private void UpdateScrollBar()
        {
            int contentHeight = _items.Count * RowHeight + 8;
            int viewHeight = Math.Max(1, Height - HeaderHeight - 6);
            if (contentHeight <= viewHeight)
            {
                _scrollBar.Visible = false;
                _scrollBar.Value = 0;
            }
            else
            {
                _scrollBar.Visible = true;
                _scrollBar.Minimum = 0;
                _scrollBar.LargeChange = viewHeight;
                _scrollBar.SmallChange = RowHeight;
                _scrollBar.Maximum = contentHeight;
                int maxVal = Math.Max(0, contentHeight - viewHeight);
                if (_scrollBar.Value > maxVal)
                    _scrollBar.Value = maxVal;
            }
        }

        protected override void OnPaint(PaintEventArgs e)
        {
            base.OnPaint(e);
            Graphics g = e.Graphics;
            g.SmoothingMode = SmoothingMode.AntiAlias;
            g.TextRenderingHint = System.Drawing.Text.TextRenderingHint.ClearTypeGridFit;

            using (var bg = new SolidBrush(_palette.Background))
                g.FillRectangle(bg, ClientRectangle);

            float scale = DeviceDpi / 96f;
            var cardRect = new RectangleF(1f, 1f, Width - 2f, Height - 2f);
            using (var cardPath = DrawHelpers.CreateRoundedRectPath(cardRect, 14f * scale))
            {
                using (var fill = new SolidBrush(_palette.Surface))
                    g.FillPath(fill, cardPath);

                int headerH = HeaderHeight;
                int usableW = Width - (_scrollBar.Visible ? _scrollBar.Width : 0) - 4;
                float padX = 18f * scale;
                float rankW = 42f * scale;
                float capW = 46f * scale;
                float capH = 26f * scale;
                float nameW = 140f * scale;
                float statsW = 152f * scale;
                float barX = padX + rankW + capW + 12f * scale + nameW + 8f * scale;
                float barRight = usableW - padX - statsW - 14f * scale;

                // Header band clipped to rounded card
                var oldClip = g.Clip;
                g.SetClip(cardPath, CombineMode.Intersect);
                using (var hBrush = new SolidBrush(_palette.SurfaceAlt))
                    g.FillRectangle(hBrush, 0, 0, Width, headerH + 2);
                using (var hLine = new Pen(_palette.Border))
                    g.DrawLine(hLine, 0, headerH + 2, Width, headerH + 2);

                using (var hFont = new Font(DrawHelpers.UiFontFamily, 8.4f, FontStyle.Bold))
                {
                    TextRenderer.DrawText(g, Localization.T("KeyColRank"), hFont,
                        new Rectangle((int)padX, 2, (int)rankW, headerH), _palette.TextSecondary,
                        TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix);
                    TextRenderer.DrawText(g, Localization.T("KeyColKey"), hFont,
                        new Rectangle((int)(padX + rankW), 2, (int)(capW + nameW), headerH), _palette.TextSecondary,
                        TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix);
                    if (barRight - barX > 40f * scale)
                    {
                        TextRenderer.DrawText(g, Localization.T("KeyColDist"), hFont,
                            new Rectangle((int)barX, 2, (int)(barRight - barX), headerH), _palette.TextSecondary,
                            TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix);
                    }
                    float countX = usableW - padX - statsW;
                    TextRenderer.DrawText(g, Localization.T("KeyColPresses"), hFont,
                        new Rectangle((int)countX, 2, (int)(statsW * 0.62f), headerH), _palette.TextSecondary,
                        TextFormatFlags.Right | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix);
                    TextRenderer.DrawText(g, Localization.T("KeyColShare"), hFont,
                        new Rectangle((int)(countX + statsW * 0.62f), 2, (int)(statsW * 0.38f), headerH), _palette.TextSecondary,
                        TextFormatFlags.Right | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix);
                }

                if (_items.Count == 0)
                {
                    g.Clip = oldClip;
                    using var emptyFont = new Font(DrawHelpers.UiFontFamily, 10f);
                    TextRenderer.DrawText(g, _emptyMessage, emptyFont,
                        new Rectangle(0, headerH, Width, Height - headerH), _palette.TextMuted,
                        TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter);
                }
                else
                {
                    g.SetClip(new Rectangle(2, headerH + 3, usableW, Height - headerH - 5), CombineMode.Intersect);

                    int scrollOffset = _scrollBar.Visible ? _scrollBar.Value : 0;
                    int rowH = RowHeight;
                    int startIdx = Math.Max(0, scrollOffset / rowH);
                    int endIdx = Math.Min(_items.Count - 1, (scrollOffset + Height) / rowH + 1);

                    using var rankFont = new Font(DrawHelpers.UiFontFamily, 8.2f, FontStyle.Bold);
                    using var keycapFont = new Font(DrawHelpers.UiFontFamily, 8.2f, FontStyle.Bold);
                    using var symbolKeycapFont = new Font(DrawHelpers.UiFontFamily, 10.5f, FontStyle.Regular);
                    using var nameFont = new Font(DrawHelpers.UiFontFamily, 9.3f, FontStyle.Regular);
                    using var countFont = new Font(DrawHelpers.UiFontFamily, 9.3f, FontStyle.Bold);
                    using var pctFont = new Font(DrawHelpers.UiFontFamily, 8.6f, FontStyle.Regular);
                    using var sepPen = new Pen(_palette.GridLine);

                    Color barEnd = _palette.IsDark ? _palette.AccentLeft : ControlPaint.Light(_palette.AccentKeyboard, 0.25f);

                    for (int i = startIdx; i <= endIdx; i++)
                    {
                        KeyStat stat = _items[i];
                        int y = headerH + 4 + i * rowH - scrollOffset;

                        if (i == _hoveredIndex)
                        {
                            using var hoverBrush = new SolidBrush(_palette.SurfaceHover);
                            g.FillRectangle(hoverBrush, 4, y + 1, usableW - 8, rowH - 2);
                        }

                        if (i > 0)
                            g.DrawLine(sepPen, padX, y, usableW - padX, y);

                        // Rank (pill badge for Top 3)
                        if (i < 3)
                        {
                            float pillW = 28f * scale;
                            float pillH = 21f * scale;
                            var pillRect = new RectangleF(padX, y + (rowH - pillH) / 2f, pillW, pillH);
                            Color badgeColor = i == 0 ? _palette.AccentKeyboard
                                : i == 1 ? _palette.AccentLeft
                                : _palette.AccentRight;
                            DrawHelpers.FillRoundedRect(g, pillRect, pillH / 2f, Color.FromArgb(_palette.IsDark ? 42 : 26, badgeColor));
                            TextRenderer.DrawText(g, $"#{i + 1}", rankFont, Rectangle.Round(pillRect), badgeColor,
                                TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix);
                        }
                        else
                        {
                            var rankRect = new Rectangle((int)padX, y, (int)rankW, rowH);
                            TextRenderer.DrawText(g, $"#{i + 1}", rankFont, rankRect, _palette.TextMuted,
                                TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix);
                        }

                        // Keycap badge
                        float capX = padX + rankW;
                        float capY = y + (rowH - capH) / 2f;
                        var capRect = new RectangleF(capX, capY, capW, capH);
                        DrawHelpers.FillRoundedRect(g, capRect, 6f * scale, _palette.KeycapBackground);
                        DrawHelpers.DrawRoundedRect(g, capRect, 6f * scale, _palette.KeycapBorder);
                        string badge = KeyNameResolver.GetKeycapLabel(stat.KeyName);
                        bool isSymbol = badge.Length == 1 && badge[0] > 127;
                        TextRenderer.DrawText(g, badge, isSymbol ? symbolKeycapFont : keycapFont, Rectangle.Round(capRect), _palette.TextPrimary,
                            TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix | TextFormatFlags.SingleLine);

                        // Key name
                        float nameX = capX + capW + 12f * scale;
                        var nameRect = new Rectangle((int)nameX, y, (int)nameW, rowH);
                        TextRenderer.DrawText(g, stat.KeyName, nameFont, nameRect, _palette.TextPrimary,
                            TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix | TextFormatFlags.EndEllipsis);

                        // Proportional gradient bar
                        float barW = barRight - barX;
                        if (barW > 30f * scale)
                        {
                            float barH = 10f * scale;
                            float barY = y + (rowH - barH) / 2f;
                            var track = new RectangleF(barX, barY, barW, barH);
                            DrawHelpers.FillRoundedRect(g, track, barH / 2f, _palette.SurfaceAlt);

                            float fillRatio = Math.Clamp((float)stat.PressCount / _maxCount, 0f, 1f);
                            float fillW = Math.Min(barW, Math.Max(barH, barW * fillRatio));
                            var fillRect = new RectangleF(barX, barY, fillW, barH);
                            using var fillPath = DrawHelpers.CreateRoundedRectPath(fillRect, barH / 2f);
                            using var barBrush = new LinearGradientBrush(
                                new RectangleF(barX, barY, Math.Max(2f, fillW), barH),
                                _palette.AccentKeyboard,
                                barEnd,
                                LinearGradientMode.Horizontal);
                            g.FillPath(barBrush, fillPath);
                        }

                        // Count + share percentage
                        float countX = usableW - padX - statsW;
                        var countRect = new Rectangle((int)countX, y, (int)(statsW * 0.62f), rowH);
                        var pctRect = new Rectangle((int)(countX + statsW * 0.62f), y, (int)(statsW * 0.38f), rowH);

                        TextRenderer.DrawText(g, stat.PressCount.ToString("N0"), countFont, countRect, _palette.TextPrimary,
                            TextFormatFlags.Right | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix);
                        TextRenderer.DrawText(g, $"{stat.SharePercent:0.0}%", pctFont, pctRect, _palette.TextSecondary,
                            TextFormatFlags.Right | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix);
                    }
                }

                g.Clip = oldClip;
                using var borderPen = new Pen(_palette.Border);
                g.DrawPath(borderPen, cardPath);
            }
        }
    }
}
