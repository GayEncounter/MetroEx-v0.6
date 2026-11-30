using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Runtime.InteropServices;
using System.Windows.Forms;

namespace MetroEXControls {
    /// <summary>
    /// Custom double-buffered Metro 2033 Redux segmented tick-bar slider for animation scrubbing,
    /// audio seeking, FaceFX weight, and volume control (inspired by Metro 2033 Sound/Gamma gauges).
    /// </summary>
    public class DarkSlider : Control {
        private int _min = 0;
        private int _max = 100;
        private int _value = 0;
        private bool _dragging = false;
        private bool _hovering = false;

        public event EventHandler ValueChanged;
        public event EventHandler UserScrubbed;

        public DarkSlider() {
            this.SetStyle(
                ControlStyles.AllPaintingInWmPaint |
                ControlStyles.UserPaint |
                ControlStyles.OptimizedDoubleBuffer |
                ControlStyles.ResizeRedraw, true);
            this.Height = 20;
            this.Cursor = Cursors.Hand;
            this.TabStop = false;
        }

        public int Minimum {
            get { return _min; }
            set { _min = value; if (_max < _min) _max = _min; ClampValue(); Invalidate(); }
        }

        public int Maximum {
            get { return _max; }
            set { _max = value < _min ? _min : value; ClampValue(); Invalidate(); }
        }

        public int Value {
            get { return _value; }
            set {
                int v = Math.Max(_min, Math.Min(_max, value));
                if (v != _value) {
                    _value = v;
                    Invalidate();
                    ValueChanged?.Invoke(this, EventArgs.Empty);
                }
            }
        }

        public bool IsDragging { get { return _dragging; } }

        public void SetValueSilently(int value) {
            int v = Math.Max(_min, Math.Min(_max, value));
            if (v != _value) {
                _value = v;
                Invalidate();
            }
        }

        private void ClampValue() {
            if (_value < _min) _value = _min;
            if (_value > _max) _value = _max;
        }

        private void UpdateFromMouseX(int x) {
            int pad = 12;
            int trackW = Math.Max(1, this.Width - pad * 2);
            float t = (float)(x - pad) / (float)trackW;
            if (t < 0f) t = 0f;
            if (t > 1f) t = 1f;
            int newVal = _min + (int)Math.Round(t * (_max - _min));
            if (newVal != _value) {
                _value = newVal;
                Invalidate();
                ValueChanged?.Invoke(this, EventArgs.Empty);
            }
            UserScrubbed?.Invoke(this, EventArgs.Empty);
        }

        protected override void OnMouseDown(MouseEventArgs e) {
            if (e.Button == MouseButtons.Left && this.Enabled) {
                _dragging = true;
                this.Capture = true;
                UpdateFromMouseX(e.X);
            }
            base.OnMouseDown(e);
        }

        protected override void OnMouseMove(MouseEventArgs e) {
            if (_dragging) {
                UpdateFromMouseX(e.X);
            }
            base.OnMouseMove(e);
        }

        protected override void OnMouseUp(MouseEventArgs e) {
            if (_dragging && e.Button == MouseButtons.Left) {
                _dragging = false;
                this.Capture = false;
                Invalidate();
            }
            base.OnMouseUp(e);
        }

        protected override void OnMouseEnter(EventArgs e) {
            _hovering = true;
            Invalidate();
            base.OnMouseEnter(e);
        }

        protected override void OnMouseLeave(EventArgs e) {
            _hovering = false;
            Invalidate();
            base.OnMouseLeave(e);
        }

        protected override void OnPaint(PaintEventArgs e) {
            Graphics g = e.Graphics;
            g.SmoothingMode = SmoothingMode.None;

            Color bg = (this.Parent != null && this.Parent.BackColor != Color.Transparent)
                ? this.Parent.BackColor
                : MetroTheme.SurfacePanel;
            using (var bgBrush = new SolidBrush(bg)) {
                g.FillRectangle(bgBrush, this.ClientRectangle);
            }

            int pad = 12;
            int trackW = Math.Max(8, this.Width - pad * 2);
            int trackH = Math.Min(10, Math.Max(6, this.Height - 8));
            int trackY = (this.Height - trackH) / 2;
            Rectangle trackRc = new Rectangle(pad, trackY, trackW, trackH);

            bool hot = this.Enabled && (_dragging || _hovering);
            Color frameCol = !this.Enabled
                ? MetroTheme.BorderDisabled
                : (hot ? MetroTheme.AccentPrimary : MetroTheme.BorderStrong);

            using (var troughBrush = new SolidBrush(MetroTheme.SurfaceInput))
            using (var framePen = new Pen(frameCol)) {
                g.FillRectangle(troughBrush, trackRc);
                g.DrawRectangle(framePen, trackRc.X, trackRc.Y, trackRc.Width - 1, trackRc.Height - 1);
            }

            float frac = (_max > _min) ? (float)(_value - _min) / (float)(_max - _min) : 0f;
            if (frac < 0f) frac = 0f;
            if (frac > 1f) frac = 1f;

            int innerLeft = pad + 2;
            int innerRight = pad + trackW - 3;
            int innerSpan = Math.Max(1, innerRight - innerLeft);
            int fillX = innerLeft + (int)Math.Round(innerSpan * frac);

            Color activeCol = this.Enabled
                ? (hot ? MetroTheme.AccentHover : MetroTheme.AccentPrimary)
                : MetroTheme.TextDisabled;

            using (var activeBr = new SolidBrush(activeCol))
            using (var idleBr = new SolidBrush(MetroTheme.BorderSubtle)) {
                int tickH = Math.Max(2, trackH - 4);
                int tickY = trackY + 2;
                for (int x = innerLeft; x <= innerRight - 1; x += 4) {
                    int w = Math.Min(2, innerRight - x + 1);
                    bool filled = (frac > 0f) && (x <= fillX);
                    g.FillRectangle(filled ? activeBr : idleBr, x, tickY, w, tickH);
                }
            }

            // Sharp bone-white tactical cursor needle
            if (this.Enabled) {
                int cx = Math.Max(pad + 1, Math.Min(pad + trackW - 3, fillX));
                using (var curBr = new SolidBrush(MetroTheme.TextPrimary)) {
                    g.FillRectangle(curBr, cx, Math.Max(1, trackY - 2), 2, Math.Min(this.Height - 2, trackH + 4));
                }
            }

            // Metro 2033 Settings ◀ / ▶ end-caps
            MetroChrome.DrawSliderEndCaps(g, this.ClientRectangle, pad, hot, this.Enabled);
        }
    }

    /// <summary>
    /// Dark owner-drawn ComboBox styled in Metro 2033 Redux gunmetal with burnt-amber focus highlight
    /// and espresso-umber dropdown selection. Never flashes native Win32 white chrome.
    /// </summary>
    public class DarkComboBox : ComboBox {
        private const int WM_SETFOCUS = 0x0007;
        private const int WM_KILLFOCUS = 0x0008;
        private const int WM_ENABLE = 0x000A;
        private const int WM_PAINT = 0x000F;
        private const int WM_ERASEBKGND = 0x0014;
        private const int WM_MOUSELEAVE = 0x02A3;
        private const int WM_PRINT = 0x0317;
        private const int WM_PRINTCLIENT = 0x0318;
        private const int CB_SETCURSEL = 0x014E;

        [StructLayout(LayoutKind.Sequential)]
        private struct RECT {
            public int Left, Top, Right, Bottom;
        }

        [StructLayout(LayoutKind.Sequential)]
        private struct PAINTSTRUCT {
            public IntPtr hdc;
            public int fErase;
            public RECT rcPaint;
            public int fRestore;
            public int fIncUpdate;
            [MarshalAs(UnmanagedType.ByValArray, SizeConst = 32)]
            public byte[] rgbReserved;
        }

        [DllImport("user32.dll")]
        private static extern IntPtr BeginPaint(IntPtr hWnd, out PAINTSTRUCT lpPaint);

        [DllImport("user32.dll")]
        private static extern bool EndPaint(IntPtr hWnd, ref PAINTSTRUCT lpPaint);

        private int mPaintCount = 0;
        public int PaintCount { get { return mPaintCount; } }

        public DarkComboBox() {
            this.DrawMode = DrawMode.OwnerDrawFixed;
            this.DropDownStyle = ComboBoxStyle.DropDownList;
            this.FlatStyle = FlatStyle.Flat;
            this.BackColor = MetroTheme.SurfaceElevated;
            this.ForeColor = MetroTheme.TextPrimary;
            this.ItemHeight = 18;
        }

        private void PaintDarkChromeToHwnd() {
            if (!this.IsHandleCreated || !this.Visible || this.Width <= 0 || this.Height <= 0) {
                return;
            }
            using (Graphics g = Graphics.FromHwnd(this.Handle)) {
                PaintDarkChrome(g);
            }
        }

        private void PaintDarkChrome(Graphics g) {
            bool focused = this.Focused || this.DroppedDown;
            Color bg = this.Enabled ? MetroTheme.SurfaceElevated : MetroTheme.SurfaceDisabled;
            Color border = !this.Enabled
                ? MetroTheme.BorderDisabled
                : (focused ? MetroTheme.AccentPrimary : MetroTheme.BorderStrong);
            Color textCol = this.Enabled ? MetroTheme.TextPrimary : MetroTheme.TextDisabled;

            using (var bgBrush = new SolidBrush(bg)) {
                g.FillRectangle(bgBrush, this.ClientRectangle);
            }

            string text = this.SelectedIndex >= 0 ? this.GetItemText(this.SelectedItem) : this.Text;
            if (!string.IsNullOrEmpty(text)) {
                TextRenderer.DrawText(
                    g,
                    text,
                    this.Font,
                    new Rectangle(6, 1, Math.Max(1, this.Width - 24), Math.Max(1, this.Height - 2)),
                    textCol,
                    TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix);
            }

            // Subtle divider before chevron
            using (var divPen = new Pen(MetroTheme.BorderSubtle)) {
                g.DrawLine(divPen, this.Width - 19, 3, this.Width - 19, this.Height - 4);
            }

            // Crisp tactical chevron arrow on right
            int ax = this.Width - 13;
            int ay = this.Height / 2 - 2;
            Point[] tri = new Point[] {
                new Point(ax, ay),
                new Point(ax + 7, ay),
                new Point(ax + 3, ay + 4)
            };
            g.SmoothingMode = SmoothingMode.AntiAlias;
            Color arrowCol = !this.Enabled
                ? MetroTheme.TextMuted
                : (focused ? MetroTheme.AccentHover : MetroTheme.TextSecondary);
            using (var arrowBrush = new SolidBrush(arrowCol)) {
                g.FillPolygon(arrowBrush, tri);
            }
            g.SmoothingMode = SmoothingMode.None;

            using (var pen = new Pen(border)) {
                g.DrawRectangle(pen, 0, 0, this.Width - 1, this.Height - 1);
            }
        }

        protected override void OnDrawItem(DrawItemEventArgs e) {
            if (e.Index < 0) {
                using (var bg = new SolidBrush(this.Enabled ? MetroTheme.SurfaceElevated : MetroTheme.SurfaceDisabled)) {
                    e.Graphics.FillRectangle(bg, e.Bounds);
                }
                return;
            }

            bool selected = (e.State & DrawItemState.Selected) == DrawItemState.Selected &&
                            (e.State & DrawItemState.ComboBoxEdit) == 0;
            Color back = selected
                ? MetroTheme.SurfaceSelected
                : (this.Enabled ? MetroTheme.SurfaceElevated : MetroTheme.SurfaceDisabled);
            Color fore = selected
                ? MetroTheme.AccentHover
                : (this.Enabled ? MetroTheme.TextPrimary : MetroTheme.TextDisabled);

            using (var bg = new SolidBrush(back)) {
                e.Graphics.FillRectangle(bg, e.Bounds);
            }
            if (selected) {
                using (var bar = new SolidBrush(MetroTheme.AccentPrimary)) {
                    e.Graphics.FillRectangle(bar, e.Bounds.X, e.Bounds.Y, 2, e.Bounds.Height);
                }
            }

            string text = this.GetItemText(this.Items[e.Index]);
            TextRenderer.DrawText(
                e.Graphics,
                text,
                this.Font,
                new Rectangle(e.Bounds.X + 6, e.Bounds.Y, Math.Max(1, e.Bounds.Width - 8), e.Bounds.Height),
                fore,
                TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix);
        }

        protected override void WndProc(ref Message m) {
            if (m.Msg == WM_ERASEBKGND) {
                m.Result = (IntPtr)1;
                return;
            }

            if (m.Msg == WM_PAINT && this.DropDownStyle == ComboBoxStyle.DropDownList) {
                PAINTSTRUCT ps;
                IntPtr hdc = BeginPaint(this.Handle, out ps);
                if (hdc != IntPtr.Zero) {
                    try {
                        mPaintCount++;
                        Rectangle rc = this.ClientRectangle;
                        if (rc.Width > 0 && rc.Height > 0) {
                            using (BufferedGraphics bg = BufferedGraphicsManager.Current.Allocate(hdc, rc)) {
                                PaintDarkChrome(bg.Graphics);
                                bg.Render(hdc);
                            }
                        }
                    } finally {
                        EndPaint(this.Handle, ref ps);
                    }
                }
                m.Result = IntPtr.Zero;
                return;
            }

            base.WndProc(ref m);

            if ((m.Msg == WM_PRINT || m.Msg == WM_PRINTCLIENT) && m.WParam != IntPtr.Zero) {
                using (Graphics g = Graphics.FromHdc(m.WParam)) {
                    PaintDarkChrome(g);
                }
            } else if (m.Msg == CB_SETCURSEL || m.Msg == WM_SETFOCUS || m.Msg == WM_KILLFOCUS ||
                       m.Msg == WM_ENABLE || m.Msg == WM_MOUSELEAVE) {
                PaintDarkChromeToHwnd();
            }
        }
    }

    /// <summary>
    /// Dark owner-drawn TabControl styled with Metro 2033 Redux Bahnschrift Condensed headers,
    /// active espresso/amber highlight bar, and weathered-steel borders.
    /// </summary>
    public class DarkTabControl : TabControl {
        public DarkTabControl() {
            this.SetStyle(
                ControlStyles.UserPaint |
                ControlStyles.AllPaintingInWmPaint |
                ControlStyles.OptimizedDoubleBuffer |
                ControlStyles.ResizeRedraw, true);
            this.DrawMode = TabDrawMode.OwnerDrawFixed;
            this.ItemSize = new Size(124, 28);
            this.SizeMode = TabSizeMode.Fixed;
        }

        /// <summary>
        /// Dynamically measures all tab captions with the scaled display font so tab titles never truncate at 50%..150% UI scale.
        /// </summary>
        public void FitTabItemSize() {
            if (this.TabCount <= 0) return;
            Font f = MetroTheme.FontDisplaySmall ?? this.Font;
            int padX = Math.Max(22, MetroTheme.S(26));
            int maxW = Math.Max(110, MetroTheme.S(124));
            int maxTextH = 16;
            for (int i = 0; i < this.TabCount; ++i) {
                string label = (this.TabPages[i].Text ?? string.Empty).ToUpperInvariant();
                Size sz = TextRenderer.MeasureText(label, f, new Size(int.MaxValue, 64),
                    TextFormatFlags.SingleLine | TextFormatFlags.NoPrefix);
                if (sz.Width + padX > maxW) maxW = sz.Width + padX;
                if (sz.Height > maxTextH) maxTextH = sz.Height;
            }
            if (this.ClientSize.Width > 80) {
                int maxPerTab = Math.Max(80, (this.ClientSize.Width - 10) / Math.Max(1, this.TabCount));
                if (maxW > maxPerTab) maxW = maxPerTab;
            }
            int targetH = Math.Max(24, Math.Max(MetroTheme.S(28), maxTextH + Math.Max(8, MetroTheme.S(10))));
            Size target = new Size(maxW, targetH);
            if (this.ItemSize != target) {
                this.ItemSize = target;
            }
        }

        protected override void OnPaint(PaintEventArgs e) {
            Graphics g = e.Graphics;
            using (var bg = new SolidBrush(MetroTheme.SurfaceBase)) {
                g.FillRectangle(bg, this.ClientRectangle);
            }

            Rectangle pageArea = this.DisplayRectangle;
            Rectangle borderRect = new Rectangle(
                Math.Max(0, pageArea.X - 2),
                Math.Max(0, pageArea.Y - 1),
                Math.Max(1, pageArea.Width + 3),
                Math.Max(1, pageArea.Height + 2));

            using (var panelBg = new SolidBrush(MetroTheme.SurfacePanel))
            using (var borderPen = new Pen(MetroTheme.BorderStrong)) {
                g.FillRectangle(panelBg, borderRect);
                g.DrawRectangle(borderPen, borderRect);
            }

            for (int i = 0; i < this.TabCount; ++i) {
                Rectangle tabRc = this.GetTabRect(i);
                bool active = (i == this.SelectedIndex);
                Color tabBg = active ? MetroTheme.SurfaceSelected : MetroTheme.SurfaceElevated;
                Color tabFg = active ? MetroTheme.AccentHover : MetroTheme.TextSecondary;

                using (var b = new SolidBrush(tabBg)) {
                    g.FillRectangle(b, tabRc);
                }
                using (var p = new Pen(active ? MetroTheme.BorderStrong : MetroTheme.BorderSubtle)) {
                    g.DrawRectangle(p, tabRc.X, tabRc.Y, tabRc.Width - 1, tabRc.Height - 1);
                }
                if (active) {
                    using (var accentBrush = new SolidBrush(MetroTheme.AccentPrimary)) {
                        g.FillRectangle(accentBrush, tabRc.X + 1, tabRc.Y, Math.Max(1, tabRc.Width - 2), 2);
                    }
                }

                string label = (this.TabPages[i].Text ?? string.Empty).ToUpperInvariant();
                TextRenderer.DrawText(
                    g,
                    label,
                    MetroTheme.FontDisplaySmall,
                    tabRc,
                    tabFg,
                    TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix);
            }
        }
    }

    /// <summary>
    /// Double-buffered Metro 2033 Redux segmented tactical ProgressBar replacing glaring white native Win32 chrome.
    /// Drop-in compatible with Minimum / Maximum / Value / Step / PerformStep().
    /// </summary>
    public class DarkProgressBar : Control {
        private int _min = 0;
        private int _max = 100;
        private int _value = 0;
        private int _step = 1;

        public DarkProgressBar() {
            this.SetStyle(
                ControlStyles.AllPaintingInWmPaint |
                ControlStyles.UserPaint |
                ControlStyles.OptimizedDoubleBuffer |
                ControlStyles.ResizeRedraw, true);
            this.Height = 20;
            this.TabStop = false;
        }

        public int Minimum {
            get { return _min; }
            set {
                _min = value;
                if (_max < _min) _max = _min;
                if (_value < _min) _value = _min;
                Invalidate();
            }
        }

        public int Maximum {
            get { return _max; }
            set {
                _max = value < _min ? _min : value;
                if (_value > _max) _value = _max;
                Invalidate();
            }
        }

        public int Value {
            get { return _value; }
            set {
                int clamped = Math.Max(_min, Math.Min(_max, value));
                if (clamped != _value) {
                    _value = clamped;
                    Invalidate();
                }
            }
        }

        public int Step {
            get { return _step; }
            set { _step = value; }
        }

        public void PerformStep() {
            this.Value = _value + _step;
        }

        protected override void OnPaint(PaintEventArgs e) {
            Graphics g = e.Graphics;
            Rectangle rc = this.ClientRectangle;
            using (var bg = new SolidBrush(MetroTheme.SurfaceInput)) {
                g.FillRectangle(bg, rc);
            }

            int span = _max - _min;
            float frac = (span > 0) ? (float)(_value - _min) / (float)span : 0f;
            if (frac < 0f) frac = 0f;
            if (frac > 1f) frac = 1f;

            int innerLeft = 2;
            int innerW = Math.Max(0, rc.Width - 4);
            int innerH = Math.Max(0, rc.Height - 4);
            int fillW = (int)Math.Round(innerW * frac);

            if (innerW > 0 && innerH > 0) {
                // Subtle unlit tactical tick grid inside trough
                using (var idleBr = new SolidBrush(Color.FromArgb(30, 27, 23)))
                using (var fillBr = new SolidBrush(MetroTheme.AccentPrimary)) {
                    for (int x = innerLeft; x < innerLeft + innerW; x += 6) {
                        int segW = Math.Min(4, innerLeft + innerW - x);
                        bool active = (fillW > 0) && ((x - innerLeft) < fillW);
                        if (active) {
                            int clippedW = Math.Min(segW, fillW - (x - innerLeft));
                            if (clippedW > 0) {
                                g.FillRectangle(fillBr, x, 2, clippedW, innerH);
                            }
                            if (clippedW < segW) {
                                g.FillRectangle(idleBr, x + clippedW, 2, segW - clippedW, innerH);
                            }
                        } else {
                            g.FillRectangle(idleBr, x, 2, segW, innerH);
                        }
                    }
                }
            }

            using (var border = new Pen(MetroTheme.BorderStrong)) {
                g.DrawRectangle(border, 0, 0, Math.Max(0, rc.Width - 1), Math.Max(0, rc.Height - 1));
            }
        }
    }
}
