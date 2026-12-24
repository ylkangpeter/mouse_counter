using System.Data;
using System.Drawing.Drawing2D;
using MouseClickRecorder.Core;

namespace MouseClickRecorder.UI.Controls;

public sealed class DailyHistoryView : UserControl
{
    private readonly Panel _toolbar;
    private readonly RoundedSearchBox _searchBox;
    private readonly Label _summaryLabel;
    private readonly RoundedButton _exportButton;
    private readonly RoundedCardHost _cardHost;
    private readonly DataGridView _grid;
    private readonly DataTable _table;
    private readonly Font _todayBoldFont;

    private ThemePalette _palette = ThemeManager.Current;
    private List<DailyStats> _allRows = [];
    private DateOnly _today = DateOnly.FromDateTime(DateTime.Now);

    public event EventHandler? ExportRequested;

    public DailyHistoryView()
    {
        SetStyle(ControlStyles.AllPaintingInWmPaint | ControlStyles.OptimizedDoubleBuffer | ControlStyles.ResizeRedraw, true);

        _todayBoldFont = new Font(DrawHelpers.UiFontFamily, 9.2f, FontStyle.Bold);

        _table = new DataTable();
        _table.Columns.Add("Date", typeof(string));
        _table.Columns.Add("Keyboard", typeof(long));
        _table.Columns.Add("Left", typeof(long));
        _table.Columns.Add("Right", typeof(long));
        _table.Columns.Add("Total", typeof(long));

        _toolbar = new Panel { Dock = DockStyle.Top, Height = 50 };
        _searchBox = new RoundedSearchBox();
        _searchBox.SearchTextChanged += (_, _) => ApplyFilter();

        _summaryLabel = new Label
        {
            AutoSize = false,
            TextAlign = ContentAlignment.MiddleLeft,
            Font = new Font(DrawHelpers.UiFontFamily, 9f)
        };

        _exportButton = new RoundedButton { IconKind = RoundedButtonIcon.Export };
        _exportButton.Click += (_, _) => ExportRequested?.Invoke(this, EventArgs.Empty);

        _toolbar.Controls.Add(_searchBox);
        _toolbar.Controls.Add(_summaryLabel);
        _toolbar.Controls.Add(_exportButton);
        _toolbar.Resize += (_, _) => LayoutToolbar();

        _grid = new DataGridView
        {
            Dock = DockStyle.Fill,
            DataSource = _table,
            ReadOnly = true,
            AllowUserToAddRows = false,
            AllowUserToDeleteRows = false,
            AllowUserToResizeRows = false,
            RowHeadersVisible = false,
            BorderStyle = BorderStyle.None,
            CellBorderStyle = DataGridViewCellBorderStyle.SingleHorizontal,
            ColumnHeadersBorderStyle = DataGridViewHeaderBorderStyle.None,
            SelectionMode = DataGridViewSelectionMode.FullRowSelect,
            MultiSelect = false,
            EnableHeadersVisualStyles = false,
            AutoSizeColumnsMode = DataGridViewAutoSizeColumnsMode.Fill,
            AutoGenerateColumns = false
        };
        DrawHelpers.EnableDoubleBuffering(_grid);

        AddColumn("Date", "ColDate", 22, DataGridViewContentAlignment.MiddleLeft, null);
        AddColumn("Keyboard", "ColKeyboard", 20, DataGridViewContentAlignment.MiddleRight, "N0");
        AddColumn("Left", "ColLeft", 20, DataGridViewContentAlignment.MiddleRight, "N0");
        AddColumn("Right", "ColRight", 20, DataGridViewContentAlignment.MiddleRight, "N0");
        AddColumn("Total", "ColTotal", 18, DataGridViewContentAlignment.MiddleRight, "N0");

        _grid.CellFormatting += OnCellFormatting;
        _grid.HandleCreated += (_, _) => ThemeManager.ApplyNativeScrollBarTheme(_grid, _palette.IsDark);

        _cardHost = new RoundedCardHost { Dock = DockStyle.Fill, Padding = new Padding(8, 8, 8, 8) };
        _cardHost.Controls.Add(_grid);

        Controls.Add(_cardHost);
        Controls.Add(_toolbar);

        ApplyLocalization();
        ApplyTheme(_palette);
        LayoutToolbar();
    }

    private void AddColumn(string dataProp, string headerKey, float fillWeight, DataGridViewContentAlignment align, string? format)
    {
        var col = new DataGridViewTextBoxColumn
        {
            Name = dataProp,
            DataPropertyName = dataProp,
            HeaderText = Localization.T(headerKey),
            FillWeight = fillWeight,
            SortMode = DataGridViewColumnSortMode.Automatic
        };
        col.DefaultCellStyle.Alignment = align;
        if (format is not null)
            col.DefaultCellStyle.Format = format;
        col.HeaderCell.Style.Alignment = align == DataGridViewContentAlignment.MiddleRight
            ? DataGridViewContentAlignment.MiddleRight
            : DataGridViewContentAlignment.MiddleLeft;
        _grid.Columns.Add(col);
    }

    public void SetData(List<DailyStats> rows, DateOnly today)
    {
        _today = today;
        _allRows = rows;
        ApplyFilter();
    }

    public void UpdateTodayLive(DateOnly today, long kb, long left, long right)
    {
        _today = today;
        string todayStr = today.ToString("yyyy-MM-dd");
        int idx = _allRows.FindIndex(r => r.Date == today);
        var updated = new DailyStats(today, kb, left, right);
        if (idx >= 0)
            _allRows[idx] = updated;
        else
            _allRows.Insert(0, updated);

        string filter = _searchBox.SearchText.Trim();
        if (!string.IsNullOrEmpty(filter) && !todayStr.Contains(filter, StringComparison.OrdinalIgnoreCase))
            return;

        DataRow? target = null;
        foreach (DataRow row in _table.Rows)
        {
            if (string.Equals(row["Date"] as string, todayStr, StringComparison.Ordinal))
            {
                target = row;
                break;
            }
        }

        if (target is not null)
        {
            target["Keyboard"] = kb;
            target["Left"] = left;
            target["Right"] = right;
            target["Total"] = kb + left + right;
        }
        else
        {
            _table.Rows.InsertAt(CreateDataRow(updated), 0);
        }

        UpdateSummaryLabel();
    }

    public void ApplyLocalization()
    {
        _searchBox.PlaceholderText = Localization.T("SearchDate");
        _exportButton.Text = Localization.T("ExportCsv");
        _grid.Columns["Date"]!.HeaderText = Localization.T("ColDate");
        _grid.Columns["Keyboard"]!.HeaderText = Localization.T("ColKeyboard");
        _grid.Columns["Left"]!.HeaderText = Localization.T("ColLeft");
        _grid.Columns["Right"]!.HeaderText = Localization.T("ColRight");
        _grid.Columns["Total"]!.HeaderText = Localization.T("ColTotal");
        UpdateSummaryLabel();
    }

    public void ApplyTheme(ThemePalette palette)
    {
        _palette = palette;
        BackColor = palette.Background;
        _toolbar.BackColor = palette.Background;
        _cardHost.ApplyTheme(palette);

        _searchBox.ApplyTheme(palette);
        _summaryLabel.ForeColor = palette.TextSecondary;
        _exportButton.ApplyTheme(palette);

        float scale = DeviceDpi / 96f;
        _grid.BackgroundColor = palette.Surface;
        _grid.GridColor = palette.GridLine;
        _grid.ColumnHeadersHeight = (int)(38 * scale);
        _grid.RowTemplate.Height = (int)(35 * scale);

        _grid.ColumnHeadersDefaultCellStyle = new DataGridViewCellStyle
        {
            BackColor = palette.SurfaceAlt,
            ForeColor = palette.TextSecondary,
            SelectionBackColor = palette.SurfaceAlt,
            SelectionForeColor = palette.TextSecondary,
            Font = new Font(DrawHelpers.UiFontFamily, 8.8f, FontStyle.Bold),
            Padding = new Padding((int)(14 * scale), 0, (int)(14 * scale), 0)
        };

        _grid.DefaultCellStyle = new DataGridViewCellStyle
        {
            BackColor = palette.Surface,
            ForeColor = palette.TextPrimary,
            SelectionBackColor = palette.SelectionBackground,
            SelectionForeColor = palette.TextPrimary,
            Font = new Font(DrawHelpers.UiFontFamily, 9.2f),
            Padding = new Padding((int)(14 * scale), 0, (int)(14 * scale), 0)
        };

        _grid.AlternatingRowsDefaultCellStyle = new DataGridViewCellStyle
        {
            BackColor = palette.IsDark ? Color.FromArgb(26, 32, 42) : Color.FromArgb(248, 250, 253),
            ForeColor = palette.TextPrimary,
            SelectionBackColor = palette.SelectionBackground,
            SelectionForeColor = palette.TextPrimary,
            Font = new Font(DrawHelpers.UiFontFamily, 9.2f),
            Padding = new Padding((int)(14 * scale), 0, (int)(14 * scale), 0)
        };

        _grid.Invalidate();
        ThemeManager.ApplyNativeScrollBarTheme(_grid, palette.IsDark);
    }

    private void LayoutToolbar()
    {
        float scale = DeviceDpi / 96f;
        _toolbar.Height = (int)(50 * scale);
        int h = (int)(34 * scale);
        int y = (int)(4 * scale);
        _searchBox.SetBounds(0, y, (int)(250 * scale), h);
        _exportButton.SetBounds(_toolbar.Width - (int)(122 * scale), y, (int)(122 * scale), h);
        _summaryLabel.SetBounds(
            _searchBox.Right + (int)(14 * scale),
            y,
            Math.Max(10, _exportButton.Left - _searchBox.Right - (int)(24 * scale)),
            h);
    }

    private void ApplyFilter()
    {
        string filter = _searchBox.SearchText.Trim();
        _table.BeginLoadData();
        _table.Rows.Clear();

        foreach (DailyStats row in _allRows.OrderByDescending(r => r.Date))
        {
            string dateStr = row.Date.ToString("yyyy-MM-dd");
            if (!string.IsNullOrEmpty(filter) && !dateStr.Contains(filter, StringComparison.OrdinalIgnoreCase))
                continue;

            _table.Rows.Add(dateStr, row.KeyboardPress, row.MouseLeftClick, row.MouseRightClick, row.Total);
        }

        _table.EndLoadData();
        UpdateSummaryLabel();
    }

    private DataRow CreateDataRow(DailyStats stats)
    {
        DataRow dr = _table.NewRow();
        dr["Date"] = stats.Date.ToString("yyyy-MM-dd");
        dr["Keyboard"] = stats.KeyboardPress;
        dr["Left"] = stats.MouseLeftClick;
        dr["Right"] = stats.MouseRightClick;
        dr["Total"] = stats.Total;
        return dr;
    }

    private void UpdateSummaryLabel()
    {
        long total = 0;
        foreach (DataRow row in _table.Rows)
            total += (long)row["Total"];

        _summaryLabel.Text = Localization.F("HistorySummary", _table.Rows.Count, total);
    }

    private void OnCellFormatting(object? sender, DataGridViewCellFormattingEventArgs e)
    {
        if (e.RowIndex < 0 || e.ColumnIndex < 0)
            return;

        string? dateVal = _grid.Rows[e.RowIndex].Cells["Date"].Value as string;
        if (dateVal == _today.ToString("yyyy-MM-dd"))
        {
            e.CellStyle!.Font = _todayBoldFont;
            if (_grid.Columns[e.ColumnIndex].Name == "Date")
                e.CellStyle.ForeColor = _palette.AccentPrimary;
        }
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing)
        {
            _todayBoldFont.Dispose();
            _table.Dispose();
        }
        base.Dispose(disposing);
    }

    private sealed class RoundedCardHost : Panel
    {
        private ThemePalette _palette = ThemeManager.Current;

        public RoundedCardHost()
        {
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
            BackColor = palette.Background;
            Invalidate();
        }

        protected override void OnPaint(PaintEventArgs e)
        {
            base.OnPaint(e);
            Graphics g = e.Graphics;
            g.SmoothingMode = SmoothingMode.AntiAlias;
            using (var bg = new SolidBrush(_palette.Background))
                g.FillRectangle(bg, ClientRectangle);

            float scale = DeviceDpi / 96f;
            var rect = new RectangleF(1f, 1f, Width - 2f, Height - 2f);
            DrawHelpers.FillRoundedRect(g, rect, 14f * scale, _palette.Surface);
            DrawHelpers.DrawRoundedRect(g, rect, 14f * scale, _palette.Border);
        }
    }
}
