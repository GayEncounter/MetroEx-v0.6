using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Runtime.InteropServices;
using System.Windows.Forms;

namespace MetroEXControls {
    /// <summary>
    /// Borderless, non-activating dark-studio toast notification popped up near the click point
    /// whenever the user copies a VFS path or model filename from the Meshes panel.
    /// Never steals focus from the main form or 3D viewport and auto-dismisses cleanly.
    /// </summary>
    public sealed class MetroCopyToast : Form {
        private const int WS_EX_TOPMOST     = 0x00000008;
        private const int WS_EX_TRANSPARENT = 0x00000020;
        private const int WS_EX_TOOLWINDOW  = 0x00000080;
        private const int WS_EX_LAYERED     = 0x00080000;
        private const int WS_EX_NOACTIVATE  = 0x08000000;
        private const int WM_NCHITTEST      = 0x0084;
        private const int HTTRANSPARENT     = -1;
        private const int SW_SHOWNOACTIVATE = 4;

        [DllImport("user32.dll")]
        private static extern bool ShowWindow(IntPtr hWnd, int nCmdShow);

        private static MetroCopyToast sInstance;

        private readonly Timer mHideTimer;
        private string mTitle = string.Empty;
        private string mDetail = string.Empty;
        private Font mFontTitle;
        private Font mFontDetail;

        public static string LastCopiedText { get; private set; } = string.Empty;
        public static bool IsToastVisible {
            get { return sInstance != null && !sInstance.IsDisposed && sInstance.Visible; }
        }

        private MetroCopyToast() {
            this.Name = "MetroCopyToast";
            this.FormBorderStyle = FormBorderStyle.None;
            this.ShowInTaskbar = false;
            this.StartPosition = FormStartPosition.Manual;
            this.TopMost = true;
            this.Opacity = 0.97;
            this.DoubleBuffered = true;
            this.BackColor = Color.FromArgb(30, 26, 22);
            this.SetStyle(ControlStyles.UserPaint | ControlStyles.AllPaintingInWmPaint | ControlStyles.OptimizedDoubleBuffer, true);

            mFontTitle  = new Font("Segoe UI Semibold", MetroTheme.SF(8.5f), FontStyle.Regular);
            mFontDetail = new Font("Consolas", MetroTheme.SF(8.0f), FontStyle.Regular);

            mHideTimer = new Timer();
            mHideTimer.Interval = 1850;
            mHideTimer.Tick += (s, e) => {
                mHideTimer.Stop();
                if (!this.IsDisposed) {
                    this.Hide();
                }
            };
        }

        protected override bool ShowWithoutActivation {
            get { return true; }
        }

        protected override CreateParams CreateParams {
            get {
                CreateParams cp = base.CreateParams;
                cp.ExStyle |= WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_TRANSPARENT | WS_EX_LAYERED;
                return cp;
            }
        }

        protected override void WndProc(ref Message m) {
            if (m.Msg == WM_NCHITTEST) {
                m.Result = (IntPtr)HTTRANSPARENT;
                return;
            }
            base.WndProc(ref m);
        }

        protected override void Dispose(bool disposing) {
            if (disposing) {
                mHideTimer?.Stop();
                mHideTimer?.Dispose();
                mFontTitle?.Dispose();
                mFontDetail?.Dispose();
            }
            base.Dispose(disposing);
        }

        public static bool TrySetClipboardText(string text) {
            if (string.IsNullOrEmpty(text)) return false;
            for (int attempt = 0; attempt < 4; ++attempt) {
                try {
                    Clipboard.SetText(text, TextDataFormat.UnicodeText);
                    LastCopiedText = text;
                    return true;
                } catch {
                    System.Threading.Thread.Sleep(35);
                }
            }
            return false;
        }

        public static void ShowNear(Point screenPoint, string title, string copiedText) {
            LastCopiedText = copiedText ?? string.Empty;
            if (sInstance == null || sInstance.IsDisposed) {
                sInstance = new MetroCopyToast();
            }
            sInstance.DisplayAt(screenPoint, title, copiedText);
        }

        private void DisplayAt(Point screenPoint, string title, string copiedText) {
            mHideTimer.Stop();
            mTitle = title ?? string.Empty;
            mDetail = MiddleEllipsizeForToast(copiedText ?? string.Empty, 62);

            // Refresh fonts to current UI scale
            float targetTitlePt = MetroTheme.SF(8.5f);
            if (mFontTitle == null || Math.Abs(mFontTitle.Size - targetTitlePt) > 0.2f) {
                mFontTitle?.Dispose();
                mFontDetail?.Dispose();
                mFontTitle  = new Font("Segoe UI Semibold", targetTitlePt, FontStyle.Regular);
                mFontDetail = new Font("Consolas", MetroTheme.SF(8.0f), FontStyle.Regular);
            }

            Size titleSz = TextRenderer.MeasureText(mTitle, mFontTitle, new Size(600, 100), TextFormatFlags.SingleLine | TextFormatFlags.NoPrefix);
            Size detailSz = TextRenderer.MeasureText(mDetail, mFontDetail, new Size(600, 100), TextFormatFlags.SingleLine | TextFormatFlags.NoPrefix);

            int leftAccentW = Math.Max(4, MetroTheme.S(4));
            int checkW = Math.Max(18, MetroTheme.S(20));
            int padX = Math.Max(10, MetroTheme.S(12));
            int padY = Math.Max(7, MetroTheme.S(8));
            int lineGap = Math.Max(3, MetroTheme.S(3));

            int contentW = Math.Max(checkW + titleSz.Width, detailSz.Width);
            int w = Math.Max(MetroTheme.S(210), Math.Min(MetroTheme.S(480), leftAccentW + padX * 2 + contentW));
            int h = padY * 2 + titleSz.Height + lineGap + detailSz.Height;

            Rectangle work = Screen.FromPoint(screenPoint).WorkingArea;
            int x = screenPoint.X - w / 2;
            int y = screenPoint.Y - h - Math.Max(22, MetroTheme.S(24));
            if (y < work.Top + 6) {
                y = screenPoint.Y + Math.Max(18, MetroTheme.S(20));
            }
            if (x < work.Left + 6) x = work.Left + 6;
            if (x + w > work.Right - 6) x = work.Right - w - 6;
            if (y + h > work.Bottom - 6) y = work.Bottom - h - 6;

            this.Bounds = new Rectangle(x, y, w, h);
            if (!this.Visible) {
                ShowWindow(this.Handle, SW_SHOWNOACTIVATE);
                this.Visible = true;
            }
            this.Invalidate();
            this.Update();
            mHideTimer.Start();
        }

        private static string MiddleEllipsizeForToast(string text, int maxChars) {
            if (string.IsNullOrEmpty(text) || text.Length <= maxChars) return text;
            int slash = text.LastIndexOf('\\');
            if (slash > 0 && slash < text.Length - 1) {
                string file = text.Substring(slash); // includes leading '\'
                int budget = maxChars - file.Length - 3;
                if (budget >= 10) {
                    return text.Substring(0, budget) + "..." + file;
                }
            }
            int keepLeft = Math.Max(8, (maxChars - 3) / 2);
            int keepRight = Math.Max(8, maxChars - 3 - keepLeft);
            return text.Substring(0, keepLeft) + "..." + text.Substring(text.Length - keepRight);
        }

        protected override void OnPaint(PaintEventArgs e) {
            Graphics g = e.Graphics;
            int w = ClientSize.Width;
            int h = ClientSize.Height;
            if (w < 8 || h < 8) return;

            int leftAccentW = Math.Max(4, MetroTheme.S(4));
            int padX = Math.Max(10, MetroTheme.S(12));
            int padY = Math.Max(7, MetroTheme.S(8));
            int lineGap = Math.Max(3, MetroTheme.S(3));

            using (var bgBr = new SolidBrush(Color.FromArgb(30, 26, 22)))
            using (var bdPen = new Pen(MetroTheme.AccentPrimary))
            using (var okBr = new SolidBrush(MetroTheme.StatusOk)) {
                g.FillRectangle(bgBr, 0, 0, w, h);
                g.DrawRectangle(bdPen, 0, 0, w - 1, h - 1);
                g.FillRectangle(okBr, 0, 0, leftAccentW, h);
            }

            // Crisp vector checkmark
            int tx = leftAccentW + padX;
            int ty = padY;
            Size titleSz = TextRenderer.MeasureText(g, mTitle, mFontTitle, new Size(w, h), TextFormatFlags.SingleLine | TextFormatFlags.NoPrefix);
            int chkMidY = ty + titleSz.Height / 2;
            var prevSmooth = g.SmoothingMode;
            g.SmoothingMode = SmoothingMode.AntiAlias;
            using (var chkPen = new Pen(MetroTheme.StatusOk, Math.Max(1.8f, 2.0f * MetroTheme.UiScale)) {
                StartCap = LineCap.Round, EndCap = LineCap.Round, LineJoin = LineJoin.Round
            }) {
                float s = MetroTheme.UiScale;
                g.DrawLines(chkPen, new[] {
                    new PointF(tx + 1f * s, chkMidY + 0.5f * s),
                    new PointF(tx + 4.5f * s, chkMidY + 4.0f * s),
                    new PointF(tx + 11.5f * s, chkMidY - 4.0f * s)
                });
            }
            g.SmoothingMode = prevSmooth;

            int titleX = tx + Math.Max(16, MetroTheme.S(18));
            Rectangle titleRc = new Rectangle(titleX, ty, Math.Max(16, w - titleX - padX), titleSz.Height + 2);
            TextRenderer.DrawText(g, mTitle, mFontTitle, titleRc, MetroTheme.StatusOk,
                TextFormatFlags.Left | TextFormatFlags.Top | TextFormatFlags.SingleLine | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix);

            int detailY = ty + titleSz.Height + lineGap;
            Rectangle detailRc = new Rectangle(tx, detailY, Math.Max(16, w - tx - padX), Math.Max(12, h - detailY - padY + 2));
            TextRenderer.DrawText(g, mDetail, mFontDetail, detailRc, MetroTheme.TextPrimary,
                TextFormatFlags.Left | TextFormatFlags.Top | TextFormatFlags.SingleLine | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix);
        }
    }
}
