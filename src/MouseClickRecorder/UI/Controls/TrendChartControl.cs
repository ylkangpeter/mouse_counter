using System.Drawing.Drawing2D;
using MouseClickRecorder.Core;

namespace MouseClickRecorder.UI.Controls;

public sealed class TrendChartControl : UserControl
{
    private readonly Label _titleLabel;
    private readonly Label _insightLabel;
    private readonly SegmentedNavControl _rangeNav;
    private readonly SegmentedNavControl _modeNav;
    private readonly SeriesToggleChip _kbChip;
    private readonly SeriesToggleChip _leftChip;
    private readonly SeriesToggleChip _rightChip;
    private readonly ChartPlotSurface _plot;

    private ThemePalette _palette = ThemeManager.Current;
    private ChartRange _range = ChartRange.Days30;
    private ChartGranularity _granularity = ChartGranularity.Daily;
    private IReadOnlyList<ChartPoint> _lastPoints = Array.Empty<ChartPoint>();

    public event EventHandler<ChartRange>? RangeChanged;
    public event EventHandler<ChartGranularity>? GranularityChanged;

    public ChartRange Range => _range;
    public ChartGranularity Granularity => _granularity;

    public TrendChartControl(ChartRange initialRange, ChartGranularity initialGranularity)
    {
        _range = initialRange;
        _granularity = initialGranularity;

        SetStyle(
            ControlStyles.AllPaintingInWmPaint |
            ControlStyles.OptimizedDoubleBuffer |
            ControlStyles.ResizeRedraw |
            ControlStyles.UserPaint,
            true);

        _titleLabel = new Label
        {
            AutoSize = true,
            Font = new Font(DrawHelpers.UiFontFamily, 11f, FontStyle.Bold)
        };
        _insightLabel = new Label
        {
            AutoSize = true,
            Font = new Font(DrawHelpers.UiFontFamily, 8.6f, FontStyle.Regular)
        };

        _rangeNav = new SegmentedNavControl { Compact = true };
        _modeNav = new SegmentedNavControl { Compact = true };
        _kbChip = new SeriesToggleChip(true);
        _leftChip = new SeriesToggleChip(true);
        _rightChip = new SeriesToggleChip(true);
        _plot = new ChartPlotSurface();

        _rangeNav.SelectedIndexChanged += (_, _) =>
        {
            ChartRange next = _rangeNav.SelectedIndex switch
            {
                0 => ChartRange.Days7,
                1 => ChartRange.Days30,
                2 => ChartRange.Year1,
                _ => ChartRange.AllTime
            };
            if (_range != next)
            {
                _range = next;
                RangeChanged?.Invoke(this, next);
            }
        };

        _modeNav.SelectedIndexChanged += (_, _) =>
        {
            ChartGranularity next = _modeNav.SelectedIndex == 1 ? ChartGranularity.Weekly : ChartGranularity.Daily;
            if (_granularity != next)
            {
                _granularity = next;
                GranularityChanged?.Invoke(this, next);
            }
        };

        _kbChip.Toggled += (_, _) => _plot.SetSeriesVisibility(_kbChip.IsChecked, _leftChip.IsChecked, _rightChip.IsChecked);
        _leftChip.Toggled += (_, _) => _plot.SetSeriesVisibility(_kbChip.IsChecked, _leftChip.IsChecked, _rightChip.IsChecked);
        _rightChip.Toggled += (_, _) => _plot.SetSeriesVisibility(_kbChip.IsChecked, _leftChip.IsChecked, _rightChip.IsChecked);

        Controls.Add(_plot);
        Controls.Add(_titleLabel);
        Controls.Add(_insightLabel);
        Controls.Add(_rangeNav);
        Controls.Add(_modeNav);
        Controls.Add(_kbChip);
        Controls.Add(_leftChip);
        Controls.Add(_rightChip);

        ApplyLocalization();
        ApplyTheme(_palette);
        LayoutHeader();
    }

    public void SetRangeAndModeSilent(ChartRange range, ChartGranularity mode)
    {
        _range = range;
        _granularity = mode;
        _rangeNav.SelectedIndex = (int)range;
        _modeNav.SelectedIndex = mode == ChartGranularity.Weekly ? 1 : 0;
    }

    public void SetSeries(IReadOnlyList<ChartPoint> points)
    {
        _lastPoints = points ?? Array.Empty<ChartPoint>();
        _plot.SetSeries(_lastPoints);
        UpdateInsight();
    }

    public void ApplyLocalization()
    {
        _titleLabel.Text = Localization.T("ChartTitle");
        _rangeNav.SetItems(
            [Localization.T("Range7D"), Localization.T("Range30D"), Localization.T("Range1Y"), Localization.T("RangeAll")],
            (int)_range);
        _modeNav.SetItems(
            [Localization.T("ModeDaily"), Localization.T("ModeWeekly")],
            _granularity == ChartGranularity.Weekly ? 1 : 0);

        _kbChip.SetText(Localization.T("CardKeyboard"));
        _leftChip.SetText(Localization.T("CardLeftClick"));
        _rightChip.SetText(Localization.T("CardRightClick"));
        _plot.SetEmptyMessage(Localization.T("ChartEmpty"));
        UpdateInsight();
        LayoutHeader();
    }

    public void ApplyTheme(ThemePalette palette)
    {
        _palette = palette;
        BackColor = palette.Surface;
        _titleLabel.BackColor = palette.Surface;
        _titleLabel.ForeColor = palette.TextPrimary;
        _insightLabel.BackColor = palette.Surface;
        _insightLabel.ForeColor = palette.TextMuted;
        _rangeNav.ApplyTheme(palette);
        _modeNav.ApplyTheme(palette);
        _kbChip.ApplyTheme(palette, palette.AccentKeyboard);
        _leftChip.ApplyTheme(palette, palette.AccentLeft);
        _rightChip.ApplyTheme(palette, palette.AccentRight);
        _plot.ApplyTheme(palette);
        Invalidate();
    }

    protected override void OnResize(EventArgs e)
    {
        base.OnResize(e);
        LayoutHeader();
    }

    private void UpdateInsight()
    {
        if (_lastPoints.Count == 0)
        {
            _insightLabel.Text = string.Empty;
            return;
        }

        long peak = 0;
        long sum = 0;
        for (int i = 0; i < _lastPoints.Count; i++)
        {
            long total = _lastPoints[i].Keyboard + _lastPoints[i].LeftClick + _lastPoints[i].RightClick;
            if (total > peak) peak = total;
            sum += total;
        }

        long avg = _lastPoints.Count > 0 ? sum / _lastPoints.Count : 0;
        string key = _granularity == ChartGranularity.Weekly ? "ChartInsightWeekly" : "ChartInsightDaily";
        _insightLabel.Text = Localization.F(key, DrawHelpers.FormatCompact(peak), DrawHelpers.FormatCompact(avg));
        LayoutHeader();
    }

    private void LayoutHeader()
    {
        float scale = DeviceDpi / 96f;
        int padX = (int)(20 * scale);
        int row1Y = (int)(14 * scale);

        _rangeNav.UpdatePreferredWidth();
        _modeNav.UpdatePreferredWidth();

        _modeNav.Location = new Point(Width - padX - _modeNav.Width, row1Y);
        _rangeNav.Location = new Point(_modeNav.Left - (int)(8 * scale) - _rangeNav.Width, row1Y);

        _titleLabel.Location = new Point(padX, row1Y + (int)(2 * scale));
        int insightX = _titleLabel.Right + (int)(12 * scale);
        _insightLabel.Location = new Point(insightX, row1Y + (int)(6 * scale));
        _insightLabel.Visible = !string.IsNullOrEmpty(_insightLabel.Text) &&
                                _insightLabel.Right < _rangeNav.Left - (int)(12 * scale);

        int row2Y = row1Y + _rangeNav.Height + (int)(10 * scale);
        int gap = (int)(8 * scale);
        _kbChip.Location = new Point(padX, row2Y);
        _leftChip.Location = new Point(_kbChip.Right + gap, row2Y);
        _rightChip.Location = new Point(_leftChip.Right + gap, row2Y);

        int plotTop = row2Y + _kbChip.Height + (int)(8 * scale);
        _plot.SetBounds(4, plotTop, Math.Max(10, Width - 8), Math.Max(10, Height - plotTop - 6));
    }

    protected override void OnPaint(PaintEventArgs e)
    {
        base.OnPaint(e);
        Graphics g = e.Graphics;
        g.SmoothingMode = SmoothingMode.AntiAlias;
        using (var bg = new SolidBrush(Parent?.BackColor ?? _palette.Background))
            g.FillRectangle(bg, ClientRectangle);

        float scale = DeviceDpi / 96f;
        var cardRect = new RectangleF(1f, 1f, Width - 2f, Height - 2f);
        DrawHelpers.FillRoundedRect(g, cardRect, 14f * scale, _palette.Surface);
        DrawHelpers.DrawRoundedRect(g, cardRect, 14f * scale, _palette.Border);
    }

    private sealed class SeriesToggleChip : Control
    {
        private bool _isChecked;
        private bool _hovered;
        private string _text = string.Empty;
        private ThemePalette _palette = ThemeManager.Current;
        private Color _accent = Color.CornflowerBlue;

        public bool IsChecked => _isChecked;
        public event EventHandler? Toggled;

        public SeriesToggleChip(bool initialChecked)
        {
            _isChecked = initialChecked;
            SetStyle(
                ControlStyles.AllPaintingInWmPaint |
                ControlStyles.OptimizedDoubleBuffer |
                ControlStyles.ResizeRedraw |
                ControlStyles.UserPaint,
                true);
            Cursor = Cursors.Hand;
        }

        public void SetText(string text)
        {
            _text = text;
            UpdateWidth();
            Invalidate();
        }

        public void ApplyTheme(ThemePalette palette, Color accent)
        {
            _palette = palette;
            _accent = accent;
            Invalidate();
        }

        private void UpdateWidth()
        {
            float scale = DeviceDpi / 96f;
            using var font = new Font(DrawHelpers.UiFontFamily, 8.4f, FontStyle.Bold);
            Size sz = TextRenderer.MeasureText(_text, font);
            Width = sz.Width + (int)(32 * scale);
            Height = (int)(26 * scale);
        }

        protected override void OnPaint(PaintEventArgs e)
        {
            base.OnPaint(e);
            Graphics g = e.Graphics;
            g.SmoothingMode = SmoothingMode.AntiAlias;
            g.TextRenderingHint = System.Drawing.Text.TextRenderingHint.ClearTypeGridFit;

            using (var bg = new SolidBrush(Parent?.BackColor ?? _palette.Surface))
                g.FillRectangle(bg, ClientRectangle);

            float scale = DeviceDpi / 96f;
            var rect = new RectangleF(0.5f, 0.5f, Width - 1f, Height - 1f);
            Color fill = _isChecked
                ? Color.FromArgb(_palette.IsDark ? 34 : 20, _accent)
                : (_hovered ? _palette.SurfaceAlt : Color.Transparent);
            Color border = _isChecked ? Color.FromArgb(110, _accent) : _palette.Border;

            DrawHelpers.FillRoundedRect(g, rect, rect.Height / 2f, fill);
            DrawHelpers.DrawRoundedRect(g, rect, rect.Height / 2f, border);

            float dotSize = 8f * scale;
            var dotRect = new RectangleF(10f * scale, (Height - dotSize) / 2f, dotSize, dotSize);
            using (var dotBrush = new SolidBrush(_isChecked ? _accent : _palette.TextMuted))
                g.FillEllipse(dotBrush, dotRect);

            using var font = new Font(DrawHelpers.UiFontFamily, 8.4f, _isChecked ? FontStyle.Bold : FontStyle.Regular);
            var textRect = new Rectangle((int)(dotRect.Right + 5f * scale), 0, Width - (int)(dotRect.Right + 8f * scale), Height);
            TextRenderer.DrawText(g, _text, font, textRect,
                _isChecked ? _palette.TextPrimary : _palette.TextMuted,
                TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix | TextFormatFlags.SingleLine);
        }

        protected override void OnMouseEnter(EventArgs e) { base.OnMouseEnter(e); _hovered = true; Invalidate(); }
        protected override void OnMouseLeave(EventArgs e) { base.OnMouseLeave(e); _hovered = false; Invalidate(); }
        protected override void OnClick(EventArgs e)
        {
            base.OnClick(e);
            _isChecked = !_isChecked;
            Invalidate();
            Toggled?.Invoke(this, EventArgs.Empty);
        }
    }

    private sealed class ChartPlotSurface : Control
    {
        private IReadOnlyList<ChartPoint> _points = Array.Empty<ChartPoint>();
        private ThemePalette _palette = ThemeManager.Current;
        private bool _showKb = true;
        private bool _showLeft = true;
        private bool _showRight = true;
        private int _hoverIndex = -1;
        private string _emptyMessage = string.Empty;
        private RectangleF _plotRect;

        public ChartPlotSurface()
        {
            SetStyle(
                ControlStyles.AllPaintingInWmPaint |
                ControlStyles.OptimizedDoubleBuffer |
                ControlStyles.ResizeRedraw |
                ControlStyles.UserPaint,
                true);
        }

        public void SetSeries(IReadOnlyList<ChartPoint> points)
        {
            _points = points ?? Array.Empty<ChartPoint>();
            if (_hoverIndex >= _points.Count)
                _hoverIndex = -1;
            Invalidate();
        }

        public void SetSeriesVisibility(bool kb, bool left, bool right)
        {
            _showKb = kb;
            _showLeft = left;
            _showRight = right;
            Invalidate();
        }

        public void SetEmptyMessage(string message)
        {
            _emptyMessage = message;
            Invalidate();
        }

        public void ApplyTheme(ThemePalette palette)
        {
            _palette = palette;
            BackColor = palette.Surface;
            Invalidate();
        }

        protected override void OnMouseMove(MouseEventArgs e)
        {
            base.OnMouseMove(e);
            if (_points.Count == 0 || _plotRect.Width <= 1)
                return;

            if (!_plotRect.Contains(e.Location))
            {
                if (_hoverIndex != -1)
                {
                    _hoverIndex = -1;
                    Invalidate();
                }
                return;
            }

            int idx = _points.Count == 1
                ? 0
                : (int)Math.Round((e.X - _plotRect.Left) / _plotRect.Width * (_points.Count - 1));
            idx = Math.Clamp(idx, 0, _points.Count - 1);

            if (idx != _hoverIndex)
            {
                _hoverIndex = idx;
                Invalidate();
            }
        }

        protected override void OnMouseLeave(EventArgs e)
        {
            base.OnMouseLeave(e);
            if (_hoverIndex != -1)
            {
                _hoverIndex = -1;
                Invalidate();
            }
        }

        protected override void OnPaint(PaintEventArgs e)
        {
            base.OnPaint(e);
            Graphics g = e.Graphics;
            g.SmoothingMode = SmoothingMode.AntiAlias;
            g.TextRenderingHint = System.Drawing.Text.TextRenderingHint.ClearTypeGridFit;

            using (var bg = new SolidBrush(_palette.Surface))
                g.FillRectangle(bg, ClientRectangle);

            if (_points.Count == 0 || (!_showKb && !_showLeft && !_showRight))
            {
                using var emptyFont = new Font(DrawHelpers.UiFontFamily, 10f, FontStyle.Regular);
                TextRenderer.DrawText(g, _emptyMessage, emptyFont, ClientRectangle, _palette.TextMuted,
                    TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.WordBreak);
                return;
            }

            float scale = DeviceDpi / 96f;
            float leftPad = 56f * scale;
            float rightPad = 24f * scale;
            float topPad = 14f * scale;
            float bottomPad = 34f * scale;

            _plotRect = new RectangleF(leftPad, topPad, Math.Max(20f, Width - leftPad - rightPad), Math.Max(20f, Height - topPad - bottomPad));

            long rawMax = 0;
            for (int i = 0; i < _points.Count; i++)
            {
                if (_showKb && _points[i].Keyboard > rawMax) rawMax = _points[i].Keyboard;
                if (_showLeft && _points[i].LeftClick > rawMax) rawMax = _points[i].LeftClick;
                if (_showRight && _points[i].RightClick > rawMax) rawMax = _points[i].RightClick;
            }

            long yMax = ComputeNiceCeiling(rawMax);
            DrawGridAndAxes(g, yMax, scale);

            if (_showRight)
                DrawSeries(g, _points, p => p.RightClick, yMax, _palette.AccentRight, 2.0f * scale);
            if (_showLeft)
                DrawSeries(g, _points, p => p.LeftClick, yMax, _palette.AccentLeft, 2.0f * scale);
            if (_showKb)
                DrawSeries(g, _points, p => p.Keyboard, yMax, _palette.AccentKeyboard, 2.3f * scale);

            if (_hoverIndex >= 0 && _hoverIndex < _points.Count)
                DrawHoverOverlay(g, _hoverIndex, yMax, scale);
        }

        private void DrawGridAndAxes(Graphics g, long yMax, float scale)
        {
            const int ticks = 4;
            using var gridPen = new Pen(_palette.GridLine, 1f);
            using var dashPen = new Pen(_palette.GridLine, 1f) { DashPattern = [4f, 4f] };
            using var axisFont = new Font(DrawHelpers.UiFontFamily, 8.2f, FontStyle.Regular);

            for (int i = 0; i <= ticks; i++)
            {
                float ratio = (float)i / ticks;
                float y = _plotRect.Bottom - ratio * _plotRect.Height;
                long val = (long)Math.Round(yMax * ratio);

                g.DrawLine(i == 0 ? gridPen : dashPen, _plotRect.Left, y, _plotRect.Right, y);

                var labelRect = new Rectangle(0, (int)(y - 10 * scale), (int)(_plotRect.Left - 8 * scale), (int)(20 * scale));
                TextRenderer.DrawText(g, DrawHelpers.FormatCompact(val), axisFont, labelRect, _palette.TextMuted,
                    TextFormatFlags.Right | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix);
            }

            int maxLabels = Math.Max(2, (int)(_plotRect.Width / (82f * scale)));
            int step = Math.Max(1, (int)Math.Ceiling((double)_points.Count / maxLabels));

            int lastDrawn = -1;
            for (int i = 0; i < _points.Count; i += step)
            {
                DrawXLabel(g, i, axisFont, scale);
                lastDrawn = i;
            }

            if (_points.Count > 1 && lastDrawn != _points.Count - 1)
            {
                float lastX = GetPointX(_points.Count - 1);
                float prevX = GetPointX(Math.Max(0, lastDrawn));
                if (lastX - prevX >= 56f * scale)
                    DrawXLabel(g, _points.Count - 1, axisFont, scale);
            }
        }

        private void DrawXLabel(Graphics g, int index, Font font, float scale)
        {
            float x = GetPointX(index);
            var labelRect = new Rectangle((int)(x - 38 * scale), (int)(_plotRect.Bottom + 8 * scale), (int)(76 * scale), (int)(20 * scale));
            TextRenderer.DrawText(g, _points[index].Label, font, labelRect, _palette.TextMuted,
                TextFormatFlags.HorizontalCenter | TextFormatFlags.Top | TextFormatFlags.NoPrefix | TextFormatFlags.SingleLine);
        }

        private void DrawSeries(
            Graphics g,
            IReadOnlyList<ChartPoint> points,
            Func<ChartPoint, long> selector,
            long yMax,
            Color color,
            float lineWidth)
        {
            if (points.Count == 1)
            {
                float x = GetPointX(0);
                float y = GetPointY(selector(points[0]), yMax);
                using var brush = new SolidBrush(color);
                g.FillEllipse(brush, x - 4, y - 4, 8, 8);
                return;
            }

            var linePts = new PointF[points.Count];
            for (int i = 0; i < points.Count; i++)
                linePts[i] = new PointF(GetPointX(i), GetPointY(selector(points[i]), yMax));

            bool useSmoothSpline = points.Count is >= 3 and <= 90;

            using var linePath = new GraphicsPath();
            if (useSmoothSpline)
                AddMonotoneCubicPath(linePath, linePts);
            else
                linePath.AddLines(linePts);

            using (var fillPath = (GraphicsPath)linePath.Clone())
            {
                fillPath.AddLine(linePts[^1].X, _plotRect.Bottom, linePts[0].X, _plotRect.Bottom);
                fillPath.CloseFigure();

                using var areaBrush = new LinearGradientBrush(
                    new RectangleF(_plotRect.Left, _plotRect.Top, _plotRect.Width, Math.Max(1f, _plotRect.Height)),
                    Color.FromArgb(_palette.IsDark ? 48 : 34, color),
                    Color.FromArgb(0, color),
                    LinearGradientMode.Vertical);
                g.FillPath(areaBrush, fillPath);
            }

            using var pen = new Pen(color, lineWidth) { LineJoin = LineJoin.Round, StartCap = LineCap.Round, EndCap = LineCap.Round };
            g.DrawPath(pen, linePath);

            if (points.Count <= 31)
            {
                float r = Math.Max(2.5f, lineWidth * 1.15f);
                using var dotBrush = new SolidBrush(color);
                using var ringPen = new Pen(_palette.Surface, 1.2f);
                for (int i = 0; i < linePts.Length; i++)
                {
                    g.FillEllipse(dotBrush, linePts[i].X - r, linePts[i].Y - r, r * 2, r * 2);
                    g.DrawEllipse(ringPen, linePts[i].X - r, linePts[i].Y - r, r * 2, r * 2);
                }
            }
        }

        // Fritsch-Carlson monotone cubic Hermite spline (never overshoots below 0 or past peaks).
        private static void AddMonotoneCubicPath(GraphicsPath path, PointF[] pts)
        {
            int n = pts.Length;
            float[] dx = new float[n - 1];
            float[] dy = new float[n - 1];
            float[] slopes = new float[n - 1];

            for (int i = 0; i < n - 1; i++)
            {
                dx[i] = pts[i + 1].X - pts[i].X;
                dy[i] = pts[i + 1].Y - pts[i].Y;
                slopes[i] = Math.Abs(dx[i]) > 1e-5f ? dy[i] / dx[i] : 0f;
            }

            float[] tangents = new float[n];
            tangents[0] = slopes[0];
            tangents[n - 1] = slopes[n - 2];

            for (int i = 1; i < n - 1; i++)
            {
                if (slopes[i - 1] * slopes[i] <= 0f)
                {
                    tangents[i] = 0f;
                }
                else
                {
                    tangents[i] = (slopes[i - 1] + slopes[i]) * 0.5f;
                }
            }

            for (int i = 0; i < n - 1; i++)
            {
                if (Math.Abs(slopes[i]) < 1e-5f)
                {
                    tangents[i] = 0f;
                    tangents[i + 1] = 0f;
                    continue;
                }

                float a = tangents[i] / slopes[i];
                float b = tangents[i + 1] / slopes[i];
                float sumSq = a * a + b * b;
                if (sumSq > 9f)
                {
                    float tau = 3f / MathF.Sqrt(sumSq);
                    tangents[i] = tau * a * slopes[i];
                    tangents[i + 1] = tau * b * slopes[i];
                }
            }

            for (int i = 0; i < n - 1; i++)
            {
                float h = dx[i];
                var c1 = new PointF(pts[i].X + h / 3f, pts[i].Y + tangents[i] * h / 3f);
                var c2 = new PointF(pts[i + 1].X - h / 3f, pts[i + 1].Y - tangents[i + 1] * h / 3f);
                path.AddBezier(pts[i], c1, c2, pts[i + 1]);
            }
        }

        private void DrawHoverOverlay(Graphics g, int idx, long yMax, float scale)
        {
            ChartPoint pt = _points[idx];
            float x = GetPointX(idx);

            using (var crossPen = new Pen(Color.FromArgb(140, _palette.TextMuted), 1f) { DashStyle = DashStyle.Dash })
            {
                g.DrawLine(crossPen, x, _plotRect.Top, x, _plotRect.Bottom);
            }

            DrawHoverDot(g, _showKb, x, GetPointY(pt.Keyboard, yMax), _palette.AccentKeyboard, scale);
            DrawHoverDot(g, _showLeft, x, GetPointY(pt.LeftClick, yMax), _palette.AccentLeft, scale);
            DrawHoverDot(g, _showRight, x, GetPointY(pt.RightClick, yMax), _palette.AccentRight, scale);

            using var titleFont = new Font(DrawHelpers.UiFontFamily, 8.8f, FontStyle.Bold);
            using var rowFont = new Font(DrawHelpers.UiFontFamily, 8.5f, FontStyle.Regular);
            using var rowBold = new Font(DrawHelpers.UiFontFamily, 8.5f, FontStyle.Bold);

            var rows = new List<(Color Color, string Name, string Value)>();
            if (_showKb) rows.Add((_palette.AccentKeyboard, Localization.T("CardKeyboard"), pt.Keyboard.ToString("N0")));
            if (_showLeft) rows.Add((_palette.AccentLeft, Localization.T("CardLeftClick"), pt.LeftClick.ToString("N0")));
            if (_showRight) rows.Add((_palette.AccentRight, Localization.T("CardRightClick"), pt.RightClick.ToString("N0")));

            long visibleTotal = (_showKb ? pt.Keyboard : 0) + (_showLeft ? pt.LeftClick : 0) + (_showRight ? pt.RightClick : 0);

            float pad = 12f * scale;
            float tipW = Math.Max(190f * scale, TextRenderer.MeasureText(pt.TooltipTitle, titleFont).Width + pad * 2f);
            float lineH = 20f * scale;
            float tipH = pad * 2f + 22f * scale + rows.Count * lineH + 22f * scale;

            float tipX = x + 14f * scale;
            if (tipX + tipW > Width - 8f * scale)
                tipX = x - tipW - 14f * scale;
            tipX = Math.Max(8f * scale, tipX);
            float tipY = _plotRect.Top + 8f * scale;

            var tipRect = new RectangleF(tipX, tipY, tipW, tipH);
            DrawHelpers.FillRoundedRect(g, tipRect, 10f * scale, _palette.TooltipBackground);
            DrawHelpers.DrawRoundedRect(g, tipRect, 10f * scale, _palette.TooltipBorder);

            float cy = tipY + pad;
            TextRenderer.DrawText(g, pt.TooltipTitle, titleFont,
                new Rectangle((int)(tipX + pad), (int)cy, (int)(tipW - pad * 2), (int)(20 * scale)),
                _palette.TextPrimary, TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix);
            cy += 22f * scale;

            foreach (var row in rows)
            {
                float dot = 8f * scale;
                using (var db = new SolidBrush(row.Color))
                    g.FillEllipse(db, tipX + pad, cy + (lineH - dot) / 2f, dot, dot);

                TextRenderer.DrawText(g, row.Name, rowFont,
                    new Rectangle((int)(tipX + pad + dot + 6 * scale), (int)cy, (int)(tipW * 0.55f), (int)lineH),
                    _palette.TextSecondary, TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix);

                TextRenderer.DrawText(g, row.Value, rowBold,
                    new Rectangle((int)(tipX + pad), (int)cy, (int)(tipW - pad * 2), (int)lineH),
                    _palette.TextPrimary, TextFormatFlags.Right | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix);
                cy += lineH;
            }

            using (var sep = new Pen(_palette.GridLine))
                g.DrawLine(sep, tipX + pad, cy + 2f * scale, tipRect.Right - pad, cy + 2f * scale);
            cy += 5f * scale;

            TextRenderer.DrawText(g, Localization.T("TotalLabel"), rowFont,
                new Rectangle((int)(tipX + pad), (int)cy, (int)(tipW * 0.5f), (int)(18 * scale)),
                _palette.TextMuted, TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix);
            TextRenderer.DrawText(g, visibleTotal.ToString("N0"), rowBold,
                new Rectangle((int)(tipX + pad), (int)cy, (int)(tipW - pad * 2), (int)(18 * scale)),
                _palette.TextPrimary, TextFormatFlags.Right | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix);
        }

        private void DrawHoverDot(Graphics g, bool visible, float x, float y, Color color, float scale)
        {
            if (!visible)
                return;

            float halo = 7.5f * scale;
            float core = 4f * scale;
            using (var haloBrush = new SolidBrush(Color.FromArgb(65, color)))
                g.FillEllipse(haloBrush, x - halo, y - halo, halo * 2, halo * 2);
            using (var coreBrush = new SolidBrush(color))
                g.FillEllipse(coreBrush, x - core, y - core, core * 2, core * 2);
            using (var ringPen = new Pen(_palette.Surface, 1.5f))
                g.DrawEllipse(ringPen, x - core, y - core, core * 2, core * 2);
        }

        private float GetPointX(int index)
        {
            if (_points.Count <= 1)
                return _plotRect.Left + _plotRect.Width / 2f;

            return _plotRect.Left + (float)index / (_points.Count - 1) * _plotRect.Width;
        }

        private float GetPointY(long value, long yMax)
        {
            float ratio = yMax > 0 ? Math.Clamp((float)value / yMax, 0f, 1f) : 0f;
            return _plotRect.Bottom - ratio * _plotRect.Height;
        }

        private static long ComputeNiceCeiling(long rawMax)
        {
            if (rawMax <= 10) return 10;
            double mag = Math.Pow(10, Math.Floor(Math.Log10(rawMax)));
            double norm = rawMax / mag;
            double nice = norm <= 1.2 ? 1.2
                : norm <= 2 ? 2
                : norm <= 2.5 ? 2.5
                : norm <= 4 ? 4
                : norm <= 5 ? 5
                : norm <= 8 ? 8
                : 10;
            return Math.Max(4, (long)Math.Ceiling(nice * mag));
        }
    }
}
