using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Globalization;
using System.Text;
using System.Windows.Forms;

namespace MetroEXControls {
    public enum BoneSectionIndex {
        Root = 0,
        Spine = 1,
        Head = 2,
        Face = 3,
        LeftArm = 4,
        RightArm = 5,
        Legs = 6,
        Gear = 7,
        LocAux = 8
    }

    public sealed class BoneListEntry {
        public int Index;
        public string Name;
        public int Section;
        public bool HasAnomaly;
        public string AnomalyTag;

        public override string ToString() {
            return string.Format(CultureInfo.InvariantCulture, "[{0}] {1}", Index, Name ?? string.Empty);
        }
    }

    public sealed class BoneMetricsSnapshot {
        public int BoneIndex;
        public string BoneName;
        public string ParentName;
        public string SectionName;
        public string PartitionSummary;
        public string CurveSummary;
        public float LocalX, LocalY, LocalZ;
        public float WorldX, WorldY, WorldZ;
        public float EulerX, EulerY, EulerZ;
        public float QuatX, QuatY, QuatZ, QuatW;
        public float BindDeltaMm, BindDeltaDeg, LinVelMps, AngVelDps, LinAccelMps2, PeakStepM;
    }

    public sealed class BoneTimelineSeries {
        public float DurationSec;
        public float[] Times;
        public float[] SpeedMps;
        public float[] BindDeltaMm;
        public float[] PosX;
        public float[] PosY;
        public float[] PosZ;
        public float[] AngVelDps;
        public float[] AccelMps2;
        public float WarnThresholdSpeed;
        public float WarnThresholdBindMm;
        public float WarnThresholdAccel;
    }

    public sealed class FaceFXAnimEntry {
        public int Index;
        public string GroupName;
        public string AnimName;
        public float DurationSec;
        public bool HasAudio;

        public override string ToString() {
            string label = string.IsNullOrEmpty(GroupName)
                ? (AnimName ?? string.Empty)
                : (GroupName + " / " + (AnimName ?? string.Empty));
            return string.Format(CultureInfo.InvariantCulture, "{0} [{1:F2}s]", label, DurationSec);
        }
    }

    public enum SparklineMetric {
        Speed = 0,
        BindDelta = 1,
        PositionXYZ = 2,
        AngVel = 3,
        Accel = 4
    }

    /// <summary>
    /// Custom double-buffered Metro Dark Studio 2D sparkline chart with interactive playhead scrubbing.
    /// </summary>
    public class BoneSparklineControl : Control {
        private BoneTimelineSeries mSeries;
        private SparklineMetric mMetric = SparklineMetric.Speed;
        private float mPlayheadSec = 0f;
        private bool mDragging = false;
        private bool mDisposed = false;

        // Cached GDI resources (disposed cleanly in Dispose(bool))
        private readonly SolidBrush mBgBrush;
        private readonly Pen mBorderPen;
        private readonly Pen mGridPen;
        private readonly Pen mSpeedPen;
        private readonly Pen mBindPen;
        private readonly Pen mAngPen;
        private readonly Pen mAccelPen;
        private readonly Pen mPosXPen;
        private readonly Pen mPosYPen;
        private readonly Pen mPosZPen;
        private readonly Pen mThresholdPen;
        private readonly Pen mPlayheadPen;
        private readonly SolidBrush mPlayheadBrush;
        private readonly Font mLabelFont;

        public Action<float> OnScrubbed { get; set; }

        public BoneSparklineControl() {
            this.SetStyle(
                ControlStyles.OptimizedDoubleBuffer |
                ControlStyles.AllPaintingInWmPaint |
                ControlStyles.UserPaint |
                ControlStyles.ResizeRedraw, true);
            this.BackColor = MetroTheme.SurfaceInput;
            this.ForeColor = MetroTheme.TextPrimary;
            this.Cursor = Cursors.Hand;
            this.TabStop = false;

            mBgBrush = new SolidBrush(MetroTheme.SurfaceInput);
            mBorderPen = new Pen(MetroTheme.BorderStrong, 1.0f);
            mGridPen = new Pen(MetroTheme.BorderSubtle, 1.0f);
            mSpeedPen = new Pen(Color.FromArgb(64, 212, 196), 1.5f);
            mBindPen = new Pen(MetroTheme.AccentPrimary, 1.5f);
            mAngPen = new Pen(Color.FromArgb(168, 122, 232), 1.5f);
            mAccelPen = new Pen(Color.FromArgb(245, 118, 92), 1.5f);
            mPosXPen = new Pen(Color.FromArgb(224, 90, 90), 1.35f);
            mPosYPen = new Pen(Color.FromArgb(88, 200, 118), 1.35f);
            mPosZPen = new Pen(Color.FromArgb(86, 180, 233), 1.35f);
            mThresholdPen = new Pen(MetroTheme.StatusErr, 1.0f);
            mThresholdPen.DashStyle = DashStyle.Dash;
            mPlayheadPen = new Pen(MetroTheme.AccentPrimary, 1.5f);
            mPlayheadBrush = new SolidBrush(MetroTheme.AccentPrimary);
            mLabelFont = new Font("Consolas", 7.0f, FontStyle.Regular);
        }

        protected override void Dispose(bool disposing) {
            if (disposing && !mDisposed) {
                mDisposed = true;
                mBgBrush.Dispose();
                mBorderPen.Dispose();
                mGridPen.Dispose();
                mSpeedPen.Dispose();
                mBindPen.Dispose();
                mAngPen.Dispose();
                mAccelPen.Dispose();
                mPosXPen.Dispose();
                mPosYPen.Dispose();
                mPosZPen.Dispose();
                mThresholdPen.Dispose();
                mPlayheadPen.Dispose();
                mPlayheadBrush.Dispose();
                mLabelFont.Dispose();
            }
            base.Dispose(disposing);
        }

        public SparklineMetric Metric {
            get { return mMetric; }
            set {
                if (mMetric != value) {
                    mMetric = value;
                    Invalidate();
                }
            }
        }

        public void SetSeries(BoneTimelineSeries series) {
            mSeries = series;
            Invalidate();
        }

        public void SetPlayheadTime(float sec) {
            if (float.IsNaN(sec) || float.IsInfinity(sec)) sec = 0f;
            if (Math.Abs(mPlayheadSec - sec) > 0.0005f) {
                mPlayheadSec = sec;
                Invalidate();
            }
        }

        private Rectangle GetPlotRect() {
            int left = 5;
            int top = 14;
            int right = Math.Max(left + 10, this.Width - 5);
            int bottom = Math.Max(top + 10, this.Height - 13);
            return new Rectangle(left, top, right - left, bottom - top);
        }

        private void ScrubFromMouseX(int mouseX) {
            Rectangle plot = GetPlotRect();
            if (plot.Width <= 1) return;
            float norm = (float)(mouseX - plot.Left) / (float)plot.Width;
            if (norm < 0f) norm = 0f;
            if (norm > 1f) norm = 1f;

            if (mSeries != null && mSeries.DurationSec > 0f) {
                mPlayheadSec = norm * mSeries.DurationSec;
                Invalidate();
            }
            OnScrubbed?.Invoke(norm);
        }

        protected override void OnMouseDown(MouseEventArgs e) {
            if (e.Button == MouseButtons.Left && this.Enabled) {
                mDragging = true;
                this.Capture = true;
                ScrubFromMouseX(e.X);
            }
            base.OnMouseDown(e);
        }

        protected override void OnMouseMove(MouseEventArgs e) {
            if (mDragging) {
                ScrubFromMouseX(e.X);
            }
            base.OnMouseMove(e);
        }

        protected override void OnMouseUp(MouseEventArgs e) {
            if (mDragging && e.Button == MouseButtons.Left) {
                mDragging = false;
                this.Capture = false;
            }
            base.OnMouseUp(e);
        }

        private static bool IsFinite(float v) {
            return !float.IsNaN(v) && !float.IsInfinity(v);
        }

        private static void ScanMinMax(float[] values, ref float minVal, ref float maxVal, ref bool hasAny) {
            if (values == null) return;
            for (int i = 0; i < values.Length; ++i) {
                float v = values[i];
                if (!IsFinite(v)) continue;
                if (!hasAny) {
                    minVal = v;
                    maxVal = v;
                    hasAny = true;
                } else {
                    if (v < minVal) minVal = v;
                    if (v > maxVal) maxVal = v;
                }
            }
        }

        private static void DrawCurveSeries(Graphics g, Rectangle plot, float[] times, float[] values, float duration, float minVal, float maxVal, Pen pen) {
            if (times == null || values == null) return;
            int n = Math.Min(times.Length, values.Length);
            if (n < 2) return;

            float invDur = duration > 1e-6f ? (1f / duration) : 0f;
            float range = maxVal - minVal;
            if (range < 1e-6f) range = 1f;

            List<PointF> seg = new List<PointF>(n);
            for (int i = 0; i < n; ++i) {
                float tv = times[i];
                float vv = values[i];
                if (!IsFinite(tv) || !IsFinite(vv)) {
                    if (seg.Count >= 2) {
                        g.DrawLines(pen, seg.ToArray());
                    }
                    seg.Clear();
                    continue;
                }
                float nx = invDur > 0f ? (tv * invDur) : ((float)i / (float)(n - 1));
                if (nx < 0f) nx = 0f;
                if (nx > 1f) nx = 1f;

                float ny = (vv - minVal) / range;
                if (ny < 0f) ny = 0f;
                if (ny > 1f) ny = 1f;

                float px = plot.Left + nx * plot.Width;
                float py = plot.Bottom - ny * plot.Height;
                seg.Add(new PointF(px, py));
            }
            if (seg.Count >= 2) {
                g.DrawLines(pen, seg.ToArray());
            }
        }

        protected override void OnPaint(PaintEventArgs e) {
            if (mDisposed) return;

            Graphics g = e.Graphics;
            g.FillRectangle(mBgBrush, this.ClientRectangle);

            Rectangle plot = GetPlotRect();

            // Subtle dark grid
            for (int r = 0; r <= 2; ++r) {
                int gy = plot.Top + (plot.Height * r) / 2;
                g.DrawLine(mGridPen, plot.Left, gy, plot.Right, gy);
            }
            for (int c = 1; c <= 3; ++c) {
                int gx = plot.Left + (plot.Width * c) / 4;
                g.DrawLine(mGridPen, gx, plot.Top, gx, plot.Bottom);
            }

            bool hasSeries = mSeries != null && mSeries.Times != null && mSeries.Times.Length >= 2;
            if (!hasSeries) {
                TextRenderer.DrawText(
                    g,
                    "No timeline data",
                    mLabelFont,
                    this.ClientRectangle,
                    MetroTheme.TextMuted,
                    TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix);
                g.DrawRectangle(mBorderPen, 0, 0, Math.Max(1, this.Width - 1), Math.Max(1, this.Height - 1));
                return;
            }

            float duration = mSeries.DurationSec;
            if (duration <= 1e-6f && mSeries.Times.Length > 0) {
                duration = mSeries.Times[mSeries.Times.Length - 1];
            }

            float minVal = 0f;
            float maxVal = 1f;
            bool hasAny = false;
            float threshold = 0f;
            string unit = string.Empty;

            if (mMetric == SparklineMetric.Speed) {
                ScanMinMax(mSeries.SpeedMps, ref minVal, ref maxVal, ref hasAny);
                threshold = mSeries.WarnThresholdSpeed;
                unit = "m/s";
            } else if (mMetric == SparklineMetric.BindDelta) {
                ScanMinMax(mSeries.BindDeltaMm, ref minVal, ref maxVal, ref hasAny);
                threshold = mSeries.WarnThresholdBindMm;
                unit = "mm";
            } else if (mMetric == SparklineMetric.AngVel) {
                ScanMinMax(mSeries.AngVelDps, ref minVal, ref maxVal, ref hasAny);
                unit = "\u00B0/s";
            } else if (mMetric == SparklineMetric.Accel) {
                ScanMinMax(mSeries.AccelMps2, ref minVal, ref maxVal, ref hasAny);
                threshold = mSeries.WarnThresholdAccel;
                unit = "m/s\u00B2";
            } else {
                ScanMinMax(mSeries.PosX, ref minVal, ref maxVal, ref hasAny);
                ScanMinMax(mSeries.PosY, ref minVal, ref maxVal, ref hasAny);
                ScanMinMax(mSeries.PosZ, ref minVal, ref maxVal, ref hasAny);
                unit = "m";
            }

            if (!hasAny) {
                minVal = 0f;
                maxVal = 1f;
            }

            if (mMetric != SparklineMetric.PositionXYZ) {
                minVal = 0f;
                if (threshold > 0f && (maxVal >= threshold * 0.55f || maxVal < 1e-4f)) {
                    maxVal = Math.Max(maxVal, threshold) * 1.15f;
                } else {
                    maxVal = Math.Max(maxVal * 1.12f, 0.01f);
                }
            } else {
                float span = maxVal - minVal;
                if (span < 0.002f) {
                    float mid = 0.5f * (minVal + maxVal);
                    minVal = mid - 0.005f;
                    maxVal = mid + 0.005f;
                } else {
                    float pad = span * 0.1f;
                    minVal -= pad;
                    maxVal += pad;
                }
            }

            // Threshold dashed red line when within plotted range
            if (threshold > 0f && threshold >= minVal && threshold <= maxVal) {
                float tNorm = (threshold - minVal) / (maxVal - minVal);
                int ty = plot.Bottom - (int)Math.Round(tNorm * plot.Height);
                g.DrawLine(mThresholdPen, plot.Left, ty, plot.Right, ty);
            }

            // Anti-aliased curves
            SmoothingMode prevSmooth = g.SmoothingMode;
            g.SmoothingMode = SmoothingMode.AntiAlias;
            if (mMetric == SparklineMetric.Speed) {
                DrawCurveSeries(g, plot, mSeries.Times, mSeries.SpeedMps, duration, minVal, maxVal, mSpeedPen);
            } else if (mMetric == SparklineMetric.BindDelta) {
                DrawCurveSeries(g, plot, mSeries.Times, mSeries.BindDeltaMm, duration, minVal, maxVal, mBindPen);
            } else if (mMetric == SparklineMetric.AngVel) {
                DrawCurveSeries(g, plot, mSeries.Times, mSeries.AngVelDps, duration, minVal, maxVal, mAngPen);
            } else if (mMetric == SparklineMetric.Accel) {
                DrawCurveSeries(g, plot, mSeries.Times, mSeries.AccelMps2, duration, minVal, maxVal, mAccelPen);
            } else {
                DrawCurveSeries(g, plot, mSeries.Times, mSeries.PosX, duration, minVal, maxVal, mPosXPen);
                DrawCurveSeries(g, plot, mSeries.Times, mSeries.PosY, duration, minVal, maxVal, mPosYPen);
                DrawCurveSeries(g, plot, mSeries.Times, mSeries.PosZ, duration, minVal, maxVal, mPosZPen);
            }

            // Amber vertical playhead line + top indicator triangle
            if (duration > 1e-6f) {
                float pNorm = mPlayheadSec / duration;
                if (pNorm < 0f) pNorm = 0f;
                if (pNorm > 1f) pNorm = 1f;
                int px = plot.Left + (int)Math.Round(pNorm * plot.Width);
                g.DrawLine(mPlayheadPen, px, plot.Top - 1, px, plot.Bottom + 1);
                Point[] tri = new Point[] {
                    new Point(px - 3, plot.Top - 4),
                    new Point(px + 3, plot.Top - 4),
                    new Point(px, plot.Top)
                };
                g.FillPolygon(mPlayheadBrush, tri);
            }
            g.SmoothingMode = prevSmooth;

            // Header / footer labels (max, min, legend/threshold, time)
            string maxLbl = string.Format(CultureInfo.InvariantCulture, "max {0:0.##} {1}", maxVal, unit);
            string minLbl = string.Format(CultureInfo.InvariantCulture, "min {0:0.##}", minVal);
            string durLbl = string.Format(CultureInfo.InvariantCulture, "{0:F2}s / {1:F2}s", Math.Max(0f, mPlayheadSec), Math.Max(0f, duration));

            TextRenderer.DrawText(
                g,
                maxLbl,
                mLabelFont,
                new Rectangle(4, 1, Math.Max(1, this.Width - 80), 12),
                MetroTheme.TextSecondary,
                TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix);

            if (mMetric == SparklineMetric.PositionXYZ) {
                int lx = this.Width - 46;
                TextRenderer.DrawText(g, "X", mLabelFont, new Rectangle(lx, 1, 14, 12), Color.FromArgb(224, 90, 90), TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix);
                TextRenderer.DrawText(g, "Y", mLabelFont, new Rectangle(lx + 14, 1, 14, 12), Color.FromArgb(88, 200, 118), TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix);
                TextRenderer.DrawText(g, "Z", mLabelFont, new Rectangle(lx + 28, 1, 14, 12), Color.FromArgb(86, 180, 233), TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix);
            } else if (threshold > 0f) {
                string thrLbl = string.Format(CultureInfo.InvariantCulture, "thr {0:0.##}", threshold);
                TextRenderer.DrawText(
                    g,
                    thrLbl,
                    mLabelFont,
                    new Rectangle(this.Width - 78, 1, 74, 12),
                    MetroTheme.StatusErr,
                    TextFormatFlags.Right | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix);
            }

            TextRenderer.DrawText(
                g,
                minLbl,
                mLabelFont,
                new Rectangle(4, Math.Max(0, this.Height - 13), Math.Max(1, this.Width / 2 - 4), 12),
                MetroTheme.TextMuted,
                TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix);

            TextRenderer.DrawText(
                g,
                durLbl,
                mLabelFont,
                new Rectangle(this.Width / 2, Math.Max(0, this.Height - 13), Math.Max(1, this.Width / 2 - 4), 12),
                MetroTheme.TextSecondary,
                TextFormatFlags.Right | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix);

            g.DrawRectangle(mBorderPen, 0, 0, Math.Max(1, this.Width - 1), Math.Max(1, this.Height - 1));
        }
    }

    /// <summary>
    /// Label subclass that renders each line of multi-line text strictly on a single line with
    /// pixel-accurate EndEllipsis so long values never word-wrap and push lower lines out of view.
    /// </summary>
    internal sealed class SingleLineRowsLabel : Label {
        public SingleLineRowsLabel() {
            this.DoubleBuffered = true;
        }

        protected override void OnPaint(PaintEventArgs e) {
            Graphics g = e.Graphics;
            g.Clear(this.BackColor);
            string text = this.Text;
            if (string.IsNullOrEmpty(text)) return;

            int x = this.Padding.Left;
            int y = this.Padding.Top;
            int w = Math.Max(1, this.ClientSize.Width - this.Padding.Horizontal);
            int lineH = Math.Max(11, TextRenderer.MeasureText(g, "Ay", this.Font, new Size(int.MaxValue, int.MaxValue), TextFormatFlags.NoPadding).Height);

            string[] lines = text.Split(new string[] { "\r\n", "\n" }, StringSplitOptions.None);
            TextFormatFlags flags = TextFormatFlags.Left | TextFormatFlags.Top | TextFormatFlags.SingleLine | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix | TextFormatFlags.NoPadding;

            for (int i = 0; i < lines.Length; ++i) {
                if (y + 4 > this.ClientSize.Height) break;
                Rectangle rc = new Rectangle(x, y, w, lineH);
                TextRenderer.DrawText(g, lines[i], this.Font, rc, this.ForeColor, flags);
                y += lineH;
            }
        }
    }

    /// <summary>
    /// Custom double-buffered bone-focus toggle button with animated purple marching-ants dashed border
    /// when camera bone-follow focus lock is active. Timer runs ONLY while active (zero idle overhead).
    /// </summary>
    internal sealed class MarchingFocusButton : Button {
        private bool mActive = false;
        private bool mHovered = false;
        private float mDashOffset = 0f;
        private Timer mAnimTimer;

        public MarchingFocusButton() {
            this.SetStyle(
                ControlStyles.OptimizedDoubleBuffer |
                ControlStyles.AllPaintingInWmPaint |
                ControlStyles.UserPaint |
                ControlStyles.ResizeRedraw, true);
            this.FlatStyle = FlatStyle.Flat;
            this.FlatAppearance.BorderSize = 0;
            this.Cursor = Cursors.Hand;
            this.TabStop = false;
        }

        public bool IsFocusActive {
            get { return mActive; }
            set {
                if (mActive == value) return;
                mActive = value;
                if (mActive) {
                    EnsureTimerRunning();
                } else {
                    StopTimer();
                }
                UpdateThemeColors();
                Invalidate();
            }
        }

        private void EnsureTimerRunning() {
            if (mAnimTimer == null) {
                mAnimTimer = new Timer();
                mAnimTimer.Interval = 33; // ~30 FPS smooth marching ants along entire perimeter
                mAnimTimer.Tick += (s, e) => {
                    if (this.IsDisposed || !mActive) {
                        StopTimer();
                        return;
                    }
                    mDashOffset -= 0.75f;
                    if (mDashOffset < -1000f) mDashOffset = 0f;
                    if (this.Visible) {
                        Invalidate();
                    }
                };
            }
            if (!mAnimTimer.Enabled) {
                mAnimTimer.Start();
            }
        }

        private void StopTimer() {
            if (mAnimTimer != null && mAnimTimer.Enabled) {
                mAnimTimer.Stop();
            }
        }

        private void UpdateThemeColors() {
            if (mActive) {
                this.BackColor = Color.FromArgb(72, 30, 114);
                this.ForeColor = Color.FromArgb(248, 240, 255);
            } else {
                this.BackColor = MetroTheme.SurfaceElevated;
                this.ForeColor = MetroTheme.TextPrimary;
            }
        }

        protected override void OnMouseEnter(EventArgs e) { mHovered = true; Invalidate(); base.OnMouseEnter(e); }
        protected override void OnMouseLeave(EventArgs e) { mHovered = false; Invalidate(); base.OnMouseLeave(e); }
        protected override void OnEnabledChanged(EventArgs e) {
            if (!this.Enabled && mActive) {
                IsFocusActive = false;
            }
            Invalidate();
            base.OnEnabledChanged(e);
        }

        protected override void OnPaint(PaintEventArgs e) {
            Graphics g = e.Graphics;
            Rectangle rc = this.ClientRectangle;
            if (rc.Width <= 0 || rc.Height <= 0) return;

            Color bg;
            Color fg;
            if (!this.Enabled) {
                bg = MetroTheme.SurfacePanel;
                fg = MetroTheme.TextDisabled;
            } else if (mActive) {
                bg = mHovered ? Color.FromArgb(92, 42, 146) : Color.FromArgb(72, 30, 114);
                fg = Color.FromArgb(248, 240, 255);
            } else {
                bg = mHovered ? MetroTheme.SurfaceHover : MetroTheme.SurfaceElevated;
                fg = MetroTheme.TextPrimary;
            }

            using (SolidBrush br = new SolidBrush(bg)) {
                g.FillRectangle(br, rc);
            }

            if (mActive && this.Enabled) {
                // Solid base purple outline + animated bright purple marching-ants dashed perimeter
                using (Pen basePen = new Pen(Color.FromArgb(128, 62, 198), 1.5f)) {
                    g.DrawRectangle(basePen, 0, 0, Math.Max(1, rc.Width - 1), Math.Max(1, rc.Height - 1));
                }
                using (Pen dashPen = new Pen(Color.FromArgb(228, 176, 255), 2.0f)) {
                    dashPen.DashStyle = DashStyle.Custom;
                    dashPen.DashPattern = new float[] { 4.0f, 2.8f };
                    dashPen.DashOffset = mDashOffset;
                    g.DrawRectangle(dashPen, 1, 1, Math.Max(1, rc.Width - 2), Math.Max(1, rc.Height - 2));
                }
            } else {
                Color bdr = this.Enabled ? MetroTheme.BorderStrong : MetroTheme.BorderSubtle;
                using (Pen borderPen = new Pen(bdr, 1.0f)) {
                    g.DrawRectangle(borderPen, 0, 0, Math.Max(1, rc.Width - 1), Math.Max(1, rc.Height - 1));
                }
            }

            TextRenderer.DrawText(
                g,
                this.Text ?? string.Empty,
                this.Font,
                rc,
                fg,
                TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.SingleLine | TextFormatFlags.NoPrefix);
        }

        protected override void Dispose(bool disposing) {
            if (disposing) {
                StopTimer();
                if (mAnimTimer != null) {
                    mAnimTimer.Dispose();
                    mAnimTimer = null;
                }
            }
            base.Dispose(disposing);
        }
    }

    /// <summary>
    /// Forensic Bones & Live Metrics inspector tab panel for MetroEX Dark Studio.
    /// </summary>
    public class BoneMetricsPanel : UserControl {
        public const uint AllSectionsMask = 0x1FFu;

        public static readonly string[] SectionLabels = new string[9] {
            "Root", "Spine", "Head",
            "Face", "L.Arm", "R.Arm",
            "Legs", "Gear", "Loc/Aux"
        };

        private static readonly string[] SectionButtonNames = new string[9] {
            "btnSecRoot", "btnSecSpine", "btnSecHead",
            "btnSecFace", "btnSecLeftArm", "btnSecRightArm",
            "btnSecLegs", "btnSecGear", "btnSecLocAux"
        };

        public static readonly Color[] SectionColors = new Color[9] {
            Color.FromArgb(232, 145, 45),  // 0 Root - Amber
            Color.FromArgb(224, 196, 76),  // 1 Spine - Gold
            Color.FromArgb(86, 180, 233),  // 2 Head - Sky Blue
            Color.FromArgb(64, 212, 196),  // 3 Face - Teal
            Color.FromArgb(88, 200, 118),  // 4 L.Arm - Green
            Color.FromArgb(242, 128, 72),  // 5 R.Arm - Orange
            Color.FromArgb(168, 122, 232), // 6 Legs - Purple
            Color.FromArgb(148, 156, 170), // 7 Gear - Cool Gray
            Color.FromArgb(232, 112, 178)  // 8 Loc/Aux - Pink
        };

        public static Color GetSectionColor(int section) {
            if (section >= 0 && section < SectionColors.Length) {
                return SectionColors[section];
            }
            return MetroTheme.TextSecondary;
        }

        // Callbacks matching frozen interface contract
        public Action<uint> OnBoneSectionMaskChanged { get; set; }
        public Action<int> OnBoneSelected { get; set; }
        public Action<int> OnFocusBoneClicked { get; set; }
        public Action<bool> OnShowBoneNamesToggled { get; set; }
        public Action<bool> OnEvalDrivenBonesToggled { get; set; }
        public Action<float> OnSparklineScrubbed { get; set; }

        // State
        private uint mSectionMask = AllSectionsMask;
        private int mSelectedBoneIdx = -1;
        private bool mSuppressBoneEvent = false;
        private bool mSuppressToggleEvent = false;
        private bool mDisposed = false;
        private readonly List<BoneListEntry> mAllBones = new List<BoneListEntry>();
        private BoneMetricsSnapshot mLastSnapshot;

        // Controls
        private TableLayoutPanel tblBoneSections;
        private Button[] mSectionButtons = new Button[9];
        private TableLayoutPanel pnlBoneQuickRow;
        private Button btnSecAll;
        private Button btnSecNone;
        private Button btnSecSolo;
        private CheckBox chkBoneNames;
        private CheckBox chkDrivenTwist;
        private Panel pnlBoneSearchBorder;
        private Panel pnlBoneSearchHost;
        private Panel pnlBoneSearchPad;
        private TextBox txtBoneFilter;
        private Button btnClearBoneFilter;
        private ListBox lstBones;
        private Panel pnlBoneMetricsCard;
        private Panel pnlBoneCardHeader;
        private Label lblBoneCardTitle;
        private MarchingFocusButton btnFocusBone;
        private Button btnCopyBoneMetrics;
        private Label lblBoneMetricsBody;
        private Panel pnlSparklineWrap;
        private Panel pnlSparklineHeader;
        private Label lblSparklineHdr;
        private DarkComboBox cmbSparklineMetric;
        private BoneSparklineControl pnlSparkline;
        private ToolTip mToolTip;

        // Cached GDI resources (disposed in Dispose(bool))
        private readonly SolidBrush[] mSectionBrushes = new SolidBrush[9];
        private readonly SolidBrush[] mSectionDimBrushes = new SolidBrush[9];
        private readonly SolidBrush mPanelBgBrush;
        private readonly SolidBrush mListBgBrush;
        private readonly SolidBrush mListSelBrush;
        private readonly SolidBrush mAnomalyErrBrush;
        private readonly SolidBrush mAnomalyWarnBrush;
        private readonly Pen mBorderStrongPen;
        private readonly Pen mBorderSubtlePen;
        private readonly Font mFontSmallUi;
        private readonly Font mFontMonoCard;
        private readonly Font mFontMonoList;
        private readonly Font mFontBadge;

        public BoneMetricsPanel() {
            mPanelBgBrush = new SolidBrush(MetroTheme.SurfacePanel);
            mListBgBrush = new SolidBrush(MetroTheme.SurfaceInput);
            mListSelBrush = new SolidBrush(MetroTheme.SurfaceSelected);
            mAnomalyErrBrush = new SolidBrush(MetroTheme.StatusErr);
            mAnomalyWarnBrush = new SolidBrush(MetroTheme.StatusWarn);
            mBorderStrongPen = new Pen(MetroTheme.BorderStrong, 1.0f);
            mBorderSubtlePen = new Pen(MetroTheme.BorderSubtle, 1.0f);
            mFontSmallUi = new Font("Segoe UI Semibold", 7.5f, FontStyle.Regular);
            mFontMonoCard = new Font("Consolas", 8.0f, FontStyle.Regular);
            mFontMonoList = new Font("Consolas", 8.0f, FontStyle.Regular);
            mFontBadge = new Font("Segoe UI", 7.0f, FontStyle.Bold);

            for (int i = 0; i < 9; ++i) {
                Color c = SectionColors[i];
                mSectionBrushes[i] = new SolidBrush(c);
                mSectionDimBrushes[i] = new SolidBrush(Color.FromArgb(c.R / 3, c.G / 3, c.B / 3));
            }

            BuildLayout();
            ApplyDarkSubStyling();
            ApplyLocalization();
        }

        private static readonly string[] SectionLabelsRu = new string[] {
            "Корень", "Торс", "Голова", "Лицо", "Л. рука", "П. рука", "Ноги", "Снаряж.", "Локаторы"
        };

        public void ApplyLocalization() {
            for (int i = 0; i < 9 && i < mSectionButtons.Length; ++i) {
                if (mSectionButtons[i] != null) {
                    mSectionButtons[i].Text = UiStrings.IsRussian ? SectionLabelsRu[i] : SectionLabels[i];
                }
            }
            if (btnSecAll != null) btnSecAll.Text = UiStrings.T("All", "Все");
            if (btnSecNone != null) btnSecNone.Text = UiStrings.T("None", "Скрыть");
            if (btnSecSolo != null) btnSecSolo.Text = UiStrings.T("Solo", "Соло");
            if (chkBoneNames != null) chkBoneNames.Text = UiStrings.T("Names", "Имена");
            if (chkDrivenTwist != null) {
                chkDrivenTwist.Text = UiStrings.T("Driven Twist", "Twist-кости");
                if (mToolTip != null) {
                    mToolTip.SetToolTip(chkDrivenTwist, UiStrings.T(
                        "Procedural Driven Bones (4A Engine uSkeleton_m.dll math via twist.m2):\n" +
                        "In Metro .m2 files, helper forearm/upperarm twist bones (bip01_*_foretwist) have NO keyframes — the engine computes them live from hand/wrist rotation.\n" +
                        "• ON (recommended for Blender render, UE, Unity): bakes twist bones into every frame so wrists/sleeves never candy-wrapper twist.\n" +
                        "• OFF: leaves twist bones unkeyed (use only if you plan to rig your own Blender/Maya twist drivers and animate from scratch).",
                        "Процедурные кости (Driven Bones — точный расчёт 4A Engine через twist.m2):\n" +
                        "В файлах .m2 вспомогательные кости скручивания предплечья и плеча (bip01_*_foretwist) НЕ имеют ключей — движок вычисляет их на лету по повороту кисти.\n" +
                        "• ВКЛ (рекомендуется для рендера в Blender, UE, Unity): запекает скручивание в ключи FBX — рукава и запястья не перекручиваются «фантиком».\n" +
                        "• ВЫКЛ: ключи на twist-кости не пишутся (нужно, только если вы хотите повесить свои драйверы в Blender/Maya и анимировать руками с нуля)."));
                }
            }
            if (btnFocusBone != null) {
                btnFocusBone.Text = UiStrings.T("Focus", "Фокус");
                UpdateFocusBoneTooltip();
            }
            if (btnCopyBoneMetrics != null) btnCopyBoneMetrics.Text = UiStrings.T("Copy", "Копир.");
            if (lblSparklineHdr != null) lblSparklineHdr.Text = UiStrings.T("TIMELINE", "ГРАФИК");
            if (mSelectedBoneIdx < 0) {
                if (lblBoneCardTitle != null) lblBoneCardTitle.Text = UiStrings.T("No bone selected", "Кость не выбрана");
                if (lblBoneMetricsBody != null) lblBoneMetricsBody.Text = UiStrings.T(
                    "Select a bone in 3D or the list\r\nto inspect live transforms & velocity.",
                    "Выберите кость в 3D или списке,\r\nчтобы видеть координаты и скорость.");
            }
            if (txtBoneFilter != null && txtBoneFilter.IsHandleCreated) {
                WinApi.SendMessage(txtBoneFilter.Handle, WinApi.EM_SETCUEBANNER, 1, UiStrings.T("Filter bones...", "Фильтр костей..."));
            }
        }

        protected override void Dispose(bool disposing) {
            if (disposing && !mDisposed) {
                mDisposed = true;
                if (mToolTip != null) {
                    mToolTip.Dispose();
                    mToolTip = null;
                }
                for (int i = 0; i < 9; ++i) {
                    if (mSectionBrushes[i] != null) mSectionBrushes[i].Dispose();
                    if (mSectionDimBrushes[i] != null) mSectionDimBrushes[i].Dispose();
                }
                mPanelBgBrush.Dispose();
                mListBgBrush.Dispose();
                mListSelBrush.Dispose();
                mAnomalyErrBrush.Dispose();
                mAnomalyWarnBrush.Dispose();
                mBorderStrongPen.Dispose();
                mBorderSubtlePen.Dispose();
                mFontSmallUi.Dispose();
                mFontMonoCard.Dispose();
                mFontMonoList.Dispose();
                mFontBadge.Dispose();
            }
            base.Dispose(disposing);
        }

        private void BuildLayout() {
            this.SuspendLayout();
            this.AutoScaleDimensions = new SizeF(6F, 13F);
            this.AutoScaleMode = AutoScaleMode.Font;
            this.Name = "bonesPanel";
            this.BackColor = MetroTheme.SurfacePanel;
            this.ForeColor = MetroTheme.TextPrimary;
            this.Margin = Padding.Empty;
            this.Padding = Padding.Empty;

            mToolTip = new ToolTip();

            // 1. 3x3 compact section toggle grid
            tblBoneSections = new TableLayoutPanel();
            tblBoneSections.Name = "tblBoneSections";
            tblBoneSections.Dock = DockStyle.Top;
            tblBoneSections.Height = 66;
            tblBoneSections.ColumnCount = 3;
            tblBoneSections.RowCount = 3;
            tblBoneSections.Padding = new Padding(0, 0, 0, 3);
            for (int c = 0; c < 3; ++c) {
                tblBoneSections.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 33.333f));
            }
            for (int r = 0; r < 3; ++r) {
                tblBoneSections.RowStyles.Add(new RowStyle(SizeType.Absolute, 21f));
            }

            for (int i = 0; i < 9; ++i) {
                int secIdx = i;
                Button btn = new Button();
                btn.Name = SectionButtonNames[i];
                btn.Text = SectionLabels[i];
                btn.Dock = DockStyle.Fill;
                btn.Margin = new Padding(i % 3 == 0 ? 0 : 2, 1, i % 3 == 2 ? 0 : 2, 1);
                btn.Padding = new Padding(4, 0, 0, 0);
                btn.Font = mFontSmallUi;
                btn.FlatStyle = FlatStyle.Flat;
                btn.TextAlign = ContentAlignment.MiddleCenter;
                btn.TabStop = false;
                btn.Cursor = Cursors.Hand;
                btn.Click += (s, e) => ToggleSection(secIdx);
                btn.Paint += (s, e) => PaintSectionButtonIndicator(btn, secIdx, e.Graphics);
                mToolTip.SetToolTip(btn, "Toggle " + SectionLabels[i] + " skeleton section in 3D");
                mSectionButtons[i] = btn;
                tblBoneSections.Controls.Add(btn, i % 3, i / 3);
            }

            // 2. Quick row: All | None | Solo | Names | Driven Twist
            pnlBoneQuickRow = new TableLayoutPanel();
            pnlBoneQuickRow.Name = "pnlBoneQuickRow";
            pnlBoneQuickRow.Dock = DockStyle.Top;
            pnlBoneQuickRow.Height = 25;
            pnlBoneQuickRow.ColumnCount = 5;
            pnlBoneQuickRow.RowCount = 1;
            pnlBoneQuickRow.Padding = new Padding(0, 0, 0, 3);
            pnlBoneQuickRow.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 14f));
            pnlBoneQuickRow.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 16f));
            pnlBoneQuickRow.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 15f));
            pnlBoneQuickRow.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 21f));
            pnlBoneQuickRow.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 34f));
            pnlBoneQuickRow.RowStyles.Add(new RowStyle(SizeType.Percent, 100f));

            btnSecAll = CreateQuickButton("btnSecAll", "All");
            btnSecAll.Click += (s, e) => {
                mSectionMask = AllSectionsMask;
                ApplySectionButtonStyles();
                lstBones.Invalidate();
                OnBoneSectionMaskChanged?.Invoke(mSectionMask);
            };
            mToolTip.SetToolTip(btnSecAll, "Show all 9 bone sections");

            btnSecNone = CreateQuickButton("btnSecNone", "None");
            btnSecNone.Click += (s, e) => {
                mSectionMask = 0u;
                ApplySectionButtonStyles();
                lstBones.Invalidate();
                OnBoneSectionMaskChanged?.Invoke(mSectionMask);
            };
            mToolTip.SetToolTip(btnSecNone, "Hide all bone sections");

            btnSecSolo = CreateQuickButton("btnSecSolo", "Solo");
            btnSecSolo.Click += (s, e) => SoloSelectedBoneSection();
            mToolTip.SetToolTip(btnSecSolo, "Isolate section of the currently selected bone");

            chkBoneNames = CreateDarkToggleCheckBox("chkBoneNames", "Names", false);
            chkBoneNames.CheckedChanged += (s, e) => {
                StyleDarkToggleCheckBox(chkBoneNames);
                if (!mSuppressToggleEvent) {
                    OnShowBoneNamesToggled?.Invoke(chkBoneNames.Checked);
                }
            };
            mToolTip.SetToolTip(chkBoneNames, "Toggle 3D bone name labels overlay [N]");

            chkDrivenTwist = CreateDarkToggleCheckBox("chkDrivenTwist", "Driven Twist", true);
            chkDrivenTwist.CheckedChanged += (s, e) => {
                StyleDarkToggleCheckBox(chkDrivenTwist);
                if (!mSuppressToggleEvent) {
                    OnEvalDrivenBonesToggled?.Invoke(chkDrivenTwist.Checked);
                }
            };
            mToolTip.SetToolTip(chkDrivenTwist, "Enable procedural driven twist bones evaluation");

            pnlBoneQuickRow.Controls.Add(btnSecAll, 0, 0);
            pnlBoneQuickRow.Controls.Add(btnSecNone, 1, 0);
            pnlBoneQuickRow.Controls.Add(btnSecSolo, 2, 0);
            pnlBoneQuickRow.Controls.Add(chkBoneNames, 3, 0);
            pnlBoneQuickRow.Controls.Add(chkDrivenTwist, 4, 0);

            // 3. Bone filter search box
            pnlBoneSearchBorder = new Panel();
            pnlBoneSearchBorder.Name = "pnlBoneSearchBorder";
            pnlBoneSearchBorder.Dock = DockStyle.Top;
            pnlBoneSearchBorder.Height = 27;
            pnlBoneSearchBorder.Padding = new Padding(0, 0, 0, 4);

            pnlBoneSearchHost = new Panel();
            pnlBoneSearchHost.Name = "pnlBoneSearchHost";
            pnlBoneSearchHost.Dock = DockStyle.Fill;
            pnlBoneSearchHost.Padding = new Padding(1);
            pnlBoneSearchHost.Paint += (s, e) => {
                if (!mDisposed) {
                    e.Graphics.DrawRectangle(mBorderStrongPen, 0, 0, pnlBoneSearchHost.Width - 1, pnlBoneSearchHost.Height - 1);
                }
            };

            pnlBoneSearchPad = new Panel();
            pnlBoneSearchPad.Name = "pnlBoneSearchPad";
            pnlBoneSearchPad.Dock = DockStyle.Fill;
            pnlBoneSearchPad.Padding = new Padding(5, 3, 2, 0);

            txtBoneFilter = new TextBox();
            txtBoneFilter.Name = "txtBoneFilter";
            txtBoneFilter.Dock = DockStyle.Fill;
            txtBoneFilter.BorderStyle = BorderStyle.None;
            txtBoneFilter.Tag = "borderless";
            txtBoneFilter.TextChanged += (s, e) => RebuildFilteredBones();
            txtBoneFilter.HandleCreated += (s, e) => {
                WinApi.SendMessage(txtBoneFilter.Handle, WinApi.EM_SETCUEBANNER, 1, "Filter bones...");
            };

            btnClearBoneFilter = new Button();
            btnClearBoneFilter.Name = "btnClearBoneFilter";
            btnClearBoneFilter.Dock = DockStyle.Right;
            btnClearBoneFilter.Width = 20;
            btnClearBoneFilter.Text = "\u00D7";
            btnClearBoneFilter.Tag = "icon_ghost";
            btnClearBoneFilter.Font = mFontSmallUi;
            btnClearBoneFilter.Padding = Padding.Empty;
            btnClearBoneFilter.TextAlign = ContentAlignment.MiddleCenter;
            btnClearBoneFilter.UseCompatibleTextRendering = true;
            btnClearBoneFilter.Visible = false;
            btnClearBoneFilter.TabStop = false;
            btnClearBoneFilter.FlatStyle = FlatStyle.Flat;
            btnClearBoneFilter.Click += (s, e) => {
                txtBoneFilter.Text = string.Empty;
                txtBoneFilter.Focus();
            };

            pnlBoneSearchPad.Controls.Add(txtBoneFilter);
            pnlBoneSearchHost.Controls.Add(pnlBoneSearchPad);
            pnlBoneSearchHost.Controls.Add(btnClearBoneFilter);
            pnlBoneSearchBorder.Controls.Add(pnlBoneSearchHost);

            // 4. Owner-drawn dark bones ListBox
            lstBones = new ListBox();
            lstBones.Name = "lstBones";
            lstBones.Dock = DockStyle.Fill;
            lstBones.IntegralHeight = false;
            lstBones.DrawMode = DrawMode.OwnerDrawFixed;
            lstBones.ItemHeight = 19;
            lstBones.BorderStyle = BorderStyle.FixedSingle;
            lstBones.BackColor = MetroTheme.SurfaceInput;
            lstBones.ForeColor = MetroTheme.TextPrimary;
            lstBones.DrawItem += lstBones_DrawItem;
            lstBones.SelectedIndexChanged += lstBones_SelectedIndexChanged;

            // 5. Compact live metrics card (8 strictly single-line Consolas 8pt rows + header with Focus Bone & Copy)
            pnlBoneMetricsCard = new Panel();
            pnlBoneMetricsCard.Name = "pnlBoneMetricsCard";
            pnlBoneMetricsCard.Dock = DockStyle.Bottom;
            pnlBoneMetricsCard.Height = 144;
            pnlBoneMetricsCard.Padding = new Padding(6, 7, 6, 4);
            pnlBoneMetricsCard.Paint += (s, e) => {
                if (!mDisposed) {
                    e.Graphics.FillRectangle(mPanelBgBrush, 0, 0, pnlBoneMetricsCard.Width, 4);
                    e.Graphics.DrawRectangle(mBorderSubtlePen, 0, 4, pnlBoneMetricsCard.Width - 1, Math.Max(1, pnlBoneMetricsCard.Height - 5));
                }
            };

            pnlBoneCardHeader = new Panel();
            pnlBoneCardHeader.Name = "pnlBoneCardHeader";
            pnlBoneCardHeader.Dock = DockStyle.Top;
            pnlBoneCardHeader.Height = 22;
            pnlBoneCardHeader.Padding = new Padding(0, 1, 0, 1);

            lblBoneCardTitle = new Label();
            lblBoneCardTitle.Name = "lblBoneCardTitle";
            lblBoneCardTitle.Dock = DockStyle.Fill;
            lblBoneCardTitle.Tag = "accent";
            lblBoneCardTitle.Font = mFontSmallUi;
            lblBoneCardTitle.TextAlign = ContentAlignment.MiddleLeft;
            lblBoneCardTitle.AutoEllipsis = true;
            lblBoneCardTitle.UseMnemonic = false;
            lblBoneCardTitle.Text = "No bone selected";

            btnFocusBone = new MarchingFocusButton();
            btnFocusBone.Name = "btnFocusBone";
            btnFocusBone.Dock = DockStyle.Right;
            btnFocusBone.Width = 74;
            btnFocusBone.Text = "Focus";
            btnFocusBone.Font = mFontSmallUi;
            btnFocusBone.Padding = Padding.Empty;
            btnFocusBone.TabStop = false;
            btnFocusBone.Enabled = false;
            btnFocusBone.Click += (s, e) => {
                if (mSelectedBoneIdx >= 0) {
                    OnFocusBoneClicked?.Invoke(mSelectedBoneIdx);
                }
            };
            UpdateFocusBoneTooltip();

            Panel pnlCardBtnGap = new Panel();
            pnlCardBtnGap.Name = "pnlCardBtnGap";
            pnlCardBtnGap.Dock = DockStyle.Right;
            pnlCardBtnGap.Width = 3;
            pnlCardBtnGap.BackColor = MetroTheme.SurfaceInput;

            btnCopyBoneMetrics = new Button();
            btnCopyBoneMetrics.Name = "btnCopyBoneMetrics";
            btnCopyBoneMetrics.Dock = DockStyle.Right;
            btnCopyBoneMetrics.Width = 40;
            btnCopyBoneMetrics.Text = "Copy";
            btnCopyBoneMetrics.Font = mFontSmallUi;
            btnCopyBoneMetrics.Padding = Padding.Empty;
            btnCopyBoneMetrics.TabStop = false;
            btnCopyBoneMetrics.Enabled = false;
            btnCopyBoneMetrics.Click += btnCopyBoneMetrics_Click;
            mToolTip.SetToolTip(btnCopyBoneMetrics, "Copy live bone metrics snapshot to clipboard");

            // Right-docked order: added last appears rightmost -> [Title] [Focus Bone] [gap] [Copy]
            pnlBoneCardHeader.Controls.Add(lblBoneCardTitle);
            pnlBoneCardHeader.Controls.Add(btnFocusBone);
            pnlBoneCardHeader.Controls.Add(pnlCardBtnGap);
            pnlBoneCardHeader.Controls.Add(btnCopyBoneMetrics);

            lblBoneMetricsBody = new SingleLineRowsLabel();
            lblBoneMetricsBody.Name = "lblBoneMetricsBody";
            lblBoneMetricsBody.Dock = DockStyle.Fill;
            lblBoneMetricsBody.Font = mFontMonoCard;
            lblBoneMetricsBody.ForeColor = MetroTheme.TextPrimary;
            lblBoneMetricsBody.TextAlign = ContentAlignment.TopLeft;
            lblBoneMetricsBody.UseMnemonic = false;
            lblBoneMetricsBody.Padding = new Padding(0, 2, 0, 0);
            lblBoneMetricsBody.Text = "Select a bone in 3D or the list\r\nto inspect live transforms & velocity.";

            pnlBoneMetricsCard.Controls.Add(lblBoneMetricsBody);
            pnlBoneMetricsCard.Controls.Add(pnlBoneCardHeader);

            // 6. Sparkline block
            pnlSparklineWrap = new Panel();
            pnlSparklineWrap.Name = "pnlSparklineWrap";
            pnlSparklineWrap.Dock = DockStyle.Bottom;
            pnlSparklineWrap.Height = 98;
            pnlSparklineWrap.Padding = new Padding(0, 4, 0, 0);

            pnlSparklineHeader = new Panel();
            pnlSparklineHeader.Name = "pnlSparklineHeader";
            pnlSparklineHeader.Dock = DockStyle.Top;
            pnlSparklineHeader.Height = 24;
            pnlSparklineHeader.Padding = new Padding(0, 0, 0, 3);

            lblSparklineHdr = new Label();
            lblSparklineHdr.Name = "lblSparklineHdr";
            lblSparklineHdr.Dock = DockStyle.Fill;
            lblSparklineHdr.Text = "TIMELINE";
            lblSparklineHdr.Tag = "section";
            lblSparklineHdr.TextAlign = ContentAlignment.MiddleLeft;

            cmbSparklineMetric = new DarkComboBox();
            cmbSparklineMetric.Name = "cmbSparklineMetric";
            cmbSparklineMetric.Dock = DockStyle.Right;
            cmbSparklineMetric.Width = 128;
            cmbSparklineMetric.Font = mFontSmallUi;
            cmbSparklineMetric.Items.Add("Speed m/s");
            cmbSparklineMetric.Items.Add("Bind \u0394T mm");
            cmbSparklineMetric.Items.Add("Pos X/Y/Z");
            cmbSparklineMetric.Items.Add("AngVel \u00B0/s");
            cmbSparklineMetric.Items.Add("Accel m/s\u00B2");
            cmbSparklineMetric.SelectedIndex = 0;
            cmbSparklineMetric.SelectedIndexChanged += (s, e) => {
                if (cmbSparklineMetric.SelectedIndex >= 0 && cmbSparklineMetric.SelectedIndex <= 4) {
                    pnlSparkline.Metric = (SparklineMetric)cmbSparklineMetric.SelectedIndex;
                }
            };

            pnlSparklineHeader.Controls.Add(lblSparklineHdr);
            pnlSparklineHeader.Controls.Add(cmbSparklineMetric);

            pnlSparkline = new BoneSparklineControl();
            pnlSparkline.Name = "pnlSparkline";
            pnlSparkline.Dock = DockStyle.Fill;
            pnlSparkline.OnScrubbed = (norm01) => {
                OnSparklineScrubbed?.Invoke(norm01);
            };

            pnlSparklineWrap.Controls.Add(pnlSparkline);
            pnlSparklineWrap.Controls.Add(pnlSparklineHeader);

            // Dock z-order: Fill first, inner Top -> outer Top, inner Bottom -> outer Bottom
            this.Controls.Add(lstBones);
            this.Controls.Add(pnlBoneSearchBorder);
            this.Controls.Add(pnlBoneQuickRow);
            this.Controls.Add(tblBoneSections);
            this.Controls.Add(pnlBoneMetricsCard);
            this.Controls.Add(pnlSparklineWrap);

            this.ResumeLayout(false);
        }

        private Button CreateQuickButton(string name, string text) {
            Button b = new Button();
            b.Name = name;
            b.Text = text;
            b.Dock = DockStyle.Fill;
            b.Margin = new Padding(0, 0, 2, 0);
            b.Padding = Padding.Empty;
            b.Font = mFontSmallUi;
            b.FlatStyle = FlatStyle.Flat;
            b.TextAlign = ContentAlignment.MiddleCenter;
            b.TabStop = false;
            b.Cursor = Cursors.Hand;
            return b;
        }

        private CheckBox CreateDarkToggleCheckBox(string name, string text, bool initialChecked) {
            CheckBox chk = new CheckBox();
            chk.Name = name;
            chk.Text = text;
            chk.Appearance = Appearance.Button;
            chk.FlatStyle = FlatStyle.Flat;
            chk.Dock = DockStyle.Fill;
            chk.Margin = new Padding(2, 0, 0, 0);
            chk.Padding = Padding.Empty;
            chk.Font = mFontSmallUi;
            chk.TextAlign = ContentAlignment.MiddleCenter;
            chk.TabStop = false;
            chk.Cursor = Cursors.Hand;
            chk.Checked = initialChecked;
            return chk;
        }

        private void PaintSectionButtonIndicator(Button btn, int secIdx, Graphics g) {
            if (mDisposed || btn == null) return;
            bool enabled = ((mSectionMask >> secIdx) & 1u) != 0;
            SolidBrush br = enabled ? mSectionBrushes[secIdx] : mSectionDimBrushes[secIdx];
            g.FillRectangle(br, 1, 2, 3, Math.Max(1, btn.Height - 4));
        }

        private void ApplySectionButtonStyles() {
            for (int i = 0; i < 9; ++i) {
                Button btn = mSectionButtons[i];
                if (btn == null) continue;
                bool active = ((mSectionMask >> i) & 1u) != 0;
                Color secColor = SectionColors[i];

                btn.FlatStyle = FlatStyle.Flat;
                btn.FlatAppearance.BorderSize = 1;
                btn.Cursor = Cursors.Hand;

                if (active) {
                    // Subtle section-tinted elevated surface
                    Color tintBg = Color.FromArgb(
                        Math.Min(255, 34 + secColor.R / 10),
                        Math.Min(255, 36 + secColor.G / 10),
                        Math.Min(255, 42 + secColor.B / 10));
                    btn.BackColor = tintBg;
                    btn.ForeColor = MetroTheme.TextPrimary;
                    btn.FlatAppearance.BorderColor = Color.FromArgb(
                        (secColor.R + 72) / 2,
                        (secColor.G + 78) / 2,
                        (secColor.B + 90) / 2);
                    btn.FlatAppearance.MouseOverBackColor = MetroTheme.SurfaceHover;
                    btn.FlatAppearance.MouseDownBackColor = MetroTheme.SurfaceSelected;
                } else {
                    btn.BackColor = MetroTheme.SurfaceInput;
                    btn.ForeColor = MetroTheme.TextMuted;
                    btn.FlatAppearance.BorderColor = MetroTheme.BorderSubtle;
                    btn.FlatAppearance.MouseOverBackColor = MetroTheme.SurfaceElevated;
                    btn.FlatAppearance.MouseDownBackColor = MetroTheme.SurfaceHover;
                }
                btn.Invalidate();
            }
        }

        private static void StyleDarkToggleCheckBox(CheckBox chk) {
            if (chk == null) return;
            chk.Appearance = Appearance.Button;
            chk.FlatStyle = FlatStyle.Flat;
            chk.FlatAppearance.BorderSize = 1;
            chk.Cursor = Cursors.Hand;
            if (chk.Checked) {
                chk.BackColor = MetroTheme.SurfaceSelected;
                chk.ForeColor = MetroTheme.AccentPrimary;
                chk.FlatAppearance.CheckedBackColor = MetroTheme.SurfaceSelected;
                chk.FlatAppearance.BorderColor = MetroTheme.AccentPrimary;
                chk.FlatAppearance.MouseOverBackColor = Color.FromArgb(78, 56, 30);
                chk.FlatAppearance.MouseDownBackColor = MetroTheme.SurfaceSelected;
            } else {
                chk.BackColor = MetroTheme.SurfaceElevated;
                chk.ForeColor = MetroTheme.TextSecondary;
                chk.FlatAppearance.CheckedBackColor = MetroTheme.SurfaceSelected;
                chk.FlatAppearance.BorderColor = MetroTheme.BorderStrong;
                chk.FlatAppearance.MouseOverBackColor = MetroTheme.SurfaceHover;
                chk.FlatAppearance.MouseDownBackColor = MetroTheme.SurfaceSelected;
            }
        }

        public void ApplyDarkSubStyling() {
            this.BackColor = MetroTheme.SurfacePanel;
            this.ForeColor = MetroTheme.TextPrimary;

            ApplySectionButtonStyles();
            MetroTheme.StyleSecondaryButton(btnSecAll);
            MetroTheme.StyleSecondaryButton(btnSecNone);
            MetroTheme.StyleSecondaryButton(btnSecSolo);
            StyleDarkToggleCheckBox(chkBoneNames);
            StyleDarkToggleCheckBox(chkDrivenTwist);

            pnlBoneSearchHost.BackColor = MetroTheme.SurfaceInput;
            pnlBoneSearchPad.BackColor = MetroTheme.SurfaceInput;
            txtBoneFilter.BackColor = MetroTheme.SurfaceInput;
            txtBoneFilter.ForeColor = MetroTheme.TextPrimary;
            txtBoneFilter.BorderStyle = BorderStyle.None;

            lstBones.BackColor = MetroTheme.SurfaceInput;
            lstBones.ForeColor = MetroTheme.TextPrimary;
            DarkTitleBar.ApplyDarkExplorerTheme(lstBones);

            pnlBoneMetricsCard.BackColor = MetroTheme.SurfaceInput;
            pnlBoneCardHeader.BackColor = MetroTheme.SurfaceInput;
            lblBoneCardTitle.ForeColor = MetroTheme.AccentPrimary;
            lblBoneMetricsBody.BackColor = MetroTheme.SurfaceInput;
            lblBoneMetricsBody.ForeColor = MetroTheme.TextPrimary;
            btnFocusBone.Invalidate();
            MetroTheme.StyleSecondaryButton(btnCopyBoneMetrics);

            pnlSparklineWrap.BackColor = MetroTheme.SurfacePanel;
            pnlSparklineHeader.BackColor = MetroTheme.SurfacePanel;
            pnlSparkline.BackColor = MetroTheme.SurfaceInput;
            pnlSparkline.Invalidate();
        }

        public uint SectionMask { get { return mSectionMask; } }
        public int SelectedBoneIndex { get { return mSelectedBoneIdx; } }
        public bool ShowBoneNames { get { return chkBoneNames.Checked; } }
        public bool EvalDrivenBones { get { return chkDrivenTwist.Checked; } }
        public bool BoneFocusLockActive { get { return btnFocusBone != null && btnFocusBone.IsFocusActive; } }

        public void SetBoneFocusLockActive(bool active) {
            if (btnFocusBone != null) {
                btnFocusBone.IsFocusActive = active && btnFocusBone.Enabled;
                UpdateFocusBoneTooltip();
            }
        }

        private void UpdateFocusBoneTooltip() {
            if (mToolTip == null || btnFocusBone == null) return;
            bool isLocked = btnFocusBone.IsFocusActive;
            string tip = isLocked
                ? UiStrings.T(
                    "Bone Follow Focus: ACTIVE (purple animated outline).\nThe 3D camera is locked onto the selected bone and follows its animation movement while letting you freely orbit (LMB) and zoom (Wheel) around it.\nClick again, switch model, or switch Inspector tab to release.",
                    "Автофокус на кости: АКТИВЕН (фиолетовая бегущая рамка).\nКамера закреплена за выбранной костью и следует за её движением в анимации — можно свободно вращаться (ЛКМ) и приближать (Колесо) вокруг этой кости.\nПовторное нажатие, смена модели или переход на другую вкладку инспектора отключают слежение.")
                : UiStrings.T(
                    "Bone Follow Focus (ON/OFF): locks the 3D camera onto the selected bone so the camera tracks its movement during animation while letting you orbit (LMB) and zoom (Wheel) around it.\nClick again, switch model, or switch Inspector tab (Motions, FaceFX, Mods, Textures) to exit.",
                    "Автофокус на кости (ВКЛ/ВЫКЛ): закрепляет 3D-камеру за выбранной костью — камера следует за её движением в анимации и позволяет вращаться (ЛКМ) и приближать (Колесо) вокруг неё.\nПовторное нажатие, смена модели или переход в другую вкладку (Анимации, FaceFX, Обвес, Текстуры) автоматически выключают режим.");
            mToolTip.SetToolTip(btnFocusBone, tip);
        }

        public void SetSectionMask(uint mask) {
            uint clamped = mask & AllSectionsMask;
            if (clamped != mSectionMask) {
                mSectionMask = clamped;
                ApplySectionButtonStyles();
                lstBones.Invalidate();
            }
        }

        public void SetShowBoneNames(bool show) {
            if (chkBoneNames.Checked == show) return;
            mSuppressToggleEvent = true;
            try {
                chkBoneNames.Checked = show;
                StyleDarkToggleCheckBox(chkBoneNames);
            } finally {
                mSuppressToggleEvent = false;
            }
        }

        public void SetEvalDrivenBones(bool eval) {
            if (chkDrivenTwist.Checked == eval) return;
            mSuppressToggleEvent = true;
            try {
                chkDrivenTwist.Checked = eval;
                StyleDarkToggleCheckBox(chkDrivenTwist);
            } finally {
                mSuppressToggleEvent = false;
            }
        }

        public void SetBonesList(BoneListEntry[] bones) {
            int prevSelected = mSelectedBoneIdx;
            mAllBones.Clear();
            bool hasPrev = false;
            if (bones != null) {
                for (int i = 0; i < bones.Length; ++i) {
                    if (bones[i] != null) {
                        mAllBones.Add(bones[i]);
                        if (bones[i].Index == prevSelected) {
                            hasPrev = true;
                        }
                    }
                }
            }

            if (mAllBones.Count == 0) {
                txtBoneFilter.Text = string.Empty;
                pnlSparkline.SetSeries(null);
            }

            if (!hasPrev) {
                mSelectedBoneIdx = -1;
                mLastSnapshot = null;
                btnFocusBone.Enabled = false;
                btnCopyBoneMetrics.Enabled = false;
                lblBoneCardTitle.Text = mAllBones.Count > 0
                    ? string.Format(CultureInfo.InvariantCulture, "Bones ({0})", mAllBones.Count)
                    : "No bone selected";
                lblBoneMetricsBody.Text = mAllBones.Count > 0
                    ? "Select a bone in 3D or the list\r\nto inspect live transforms & velocity."
                    : "Model has no skeleton bones.";
            }

            RebuildFilteredBones();
        }

        public void SelectBoneSilently(int boneIdx) {
            mSelectedBoneIdx = boneIdx;
            btnFocusBone.Enabled = (boneIdx >= 0);

            int listPos = FindBoneListPosition(boneIdx);
            if (listPos < 0 && boneIdx >= 0 && !string.IsNullOrEmpty(txtBoneFilter.Text)) {
                txtBoneFilter.Text = string.Empty;
                listPos = FindBoneListPosition(boneIdx);
            }

            mSuppressBoneEvent = true;
            try {
                if (listPos >= 0) {
                    lstBones.SelectedIndex = listPos;
                } else {
                    lstBones.ClearSelected();
                }
            } finally {
                mSuppressBoneEvent = false;
            }
        }

        private static string CompactCurveSummary(string curves) {
            if (string.IsNullOrEmpty(curves)) return "-";
            string s = curves.Trim();
            if (s.Length <= 28) return s;
            // Compact verbose separators & tokens so Q/T/S all remain legible on one line
            s = s.Replace(" | ", " ");
            s = s.Replace("S:empty", "S:-");
            s = s.Replace("T:empty", "T:-");
            s = s.Replace("Q:empty", "Q:-");
            s = s.Replace(" d2 k", "d2/");
            s = s.Replace(" d1 k", "d1/");
            s = s.Replace(" d0 k", "d0/");
            return s;
        }

        public void UpdateBoneMetrics(BoneMetricsSnapshot snap) {
            mLastSnapshot = snap;
            if (snap == null) {
                lblBoneCardTitle.Text = "No bone selected";
                lblBoneMetricsBody.Text = "Select a bone in 3D or the list\r\nto inspect live transforms & velocity.";
                btnFocusBone.Enabled = false;
                btnCopyBoneMetrics.Enabled = false;
                return;
            }

            mSelectedBoneIdx = snap.BoneIndex;
            btnFocusBone.Enabled = (snap.BoneIndex >= 0);
            btnCopyBoneMetrics.Enabled = true;

            lblBoneCardTitle.Text = string.Format(
                CultureInfo.InvariantCulture,
                "[{0}] {1}",
                snap.BoneIndex,
                string.IsNullOrEmpty(snap.BoneName) ? "bone" : snap.BoneName);

            string parent = string.IsNullOrEmpty(snap.ParentName) ? "(root)" : snap.ParentName;
            string sec = string.IsNullOrEmpty(snap.SectionName) ? "-" : snap.SectionName;
            string parts = string.IsNullOrEmpty(snap.PartitionSummary) ? "-" : snap.PartitionSummary;
            string curves = CompactCurveSummary(snap.CurveSummary);

            lblBoneMetricsBody.Text = string.Format(
                CultureInfo.InvariantCulture,
                "Parent: {0} [{1}]\r\n" +
                "Parts : {2}\r\n" +
                "Curves: {3}\r\n" +
                "World : {4,6:F3}, {5,6:F3}, {6,6:F3} m\r\n" +
                "Local : {7,6:F3}, {8,6:F3}, {9,6:F3} m\r\n" +
                "Euler : {10,6:F1}, {11,6:F1}, {12,6:F1}\u00B0\r\n" +
                "Bind \u0394: {13,6:F2} mm | {14,5:F1}\u00B0\r\n" +
                "Vel   : {15:F2}m/s | {16:F0}\u00B0/s | {17:F1}m/s\u00B2",
                parent, sec,
                parts,
                curves,
                snap.WorldX, snap.WorldY, snap.WorldZ,
                snap.LocalX, snap.LocalY, snap.LocalZ,
                snap.EulerX, snap.EulerY, snap.EulerZ,
                snap.BindDeltaMm, snap.BindDeltaDeg,
                snap.LinVelMps, snap.AngVelDps, snap.LinAccelMps2);
        }

        public void SetBoneTimelineSeries(BoneTimelineSeries series) {
            pnlSparkline.SetSeries(series);
        }

        public void SetCurrentPlayheadTime(float sec) {
            pnlSparkline.SetPlayheadTime(sec);
        }

        private void ToggleSection(int secIdx) {
            if (secIdx < 0 || secIdx >= 9) return;
            mSectionMask ^= (1u << secIdx);
            ApplySectionButtonStyles();
            lstBones.Invalidate();
            OnBoneSectionMaskChanged?.Invoke(mSectionMask);
        }

        private void SoloSelectedBoneSection() {
            int sec = -1;
            if (mSelectedBoneIdx >= 0) {
                for (int i = 0; i < mAllBones.Count; ++i) {
                    if (mAllBones[i].Index == mSelectedBoneIdx) {
                        sec = mAllBones[i].Section;
                        break;
                    }
                }
            }
            if (sec < 0 && lstBones.SelectedItem is BoneListEntry sel) {
                sec = sel.Section;
            }
            if (sec < 0 || sec >= 9) return;

            mSectionMask = (1u << sec);
            ApplySectionButtonStyles();
            lstBones.Invalidate();
            OnBoneSectionMaskChanged?.Invoke(mSectionMask);
        }

        private int FindBoneListPosition(int boneIdx) {
            if (boneIdx < 0) return -1;
            for (int i = 0; i < lstBones.Items.Count; ++i) {
                if (lstBones.Items[i] is BoneListEntry entry && entry.Index == boneIdx) {
                    return i;
                }
            }
            return -1;
        }

        private void RebuildFilteredBones() {
            string q = (txtBoneFilter.Text ?? string.Empty).Trim();
            btnClearBoneFilter.Visible = q.Length > 0;

            mSuppressBoneEvent = true;
            lstBones.BeginUpdate();
            lstBones.Items.Clear();
            int restorePos = -1;
            for (int i = 0; i < mAllBones.Count; ++i) {
                BoneListEntry entry = mAllBones[i];
                bool match = q.Length == 0;
                if (!match) {
                    if (entry.Name != null && entry.Name.IndexOf(q, StringComparison.OrdinalIgnoreCase) >= 0) {
                        match = true;
                    } else if (entry.Index.ToString(CultureInfo.InvariantCulture).IndexOf(q, StringComparison.OrdinalIgnoreCase) >= 0) {
                        match = true;
                    } else if (entry.Section >= 0 && entry.Section < SectionLabels.Length &&
                               SectionLabels[entry.Section].IndexOf(q, StringComparison.OrdinalIgnoreCase) >= 0) {
                        match = true;
                    }
                }

                if (match) {
                    int pos = lstBones.Items.Add(entry);
                    if (entry.Index == mSelectedBoneIdx) {
                        restorePos = pos;
                    }
                }
            }
            if (restorePos >= 0) {
                lstBones.SelectedIndex = restorePos;
            }
            lstBones.EndUpdate();
            mSuppressBoneEvent = false;
        }

        private void lstBones_SelectedIndexChanged(object sender, EventArgs e) {
            if (mSuppressBoneEvent) return;
            if (lstBones.SelectedItem is BoneListEntry entry) {
                mSelectedBoneIdx = entry.Index;
                btnFocusBone.Enabled = true;
                OnBoneSelected?.Invoke(entry.Index);
            }
        }

        private void lstBones_DrawItem(object sender, DrawItemEventArgs e) {
            if (mDisposed) return;
            if (e.Index < 0 || e.Index >= lstBones.Items.Count) {
                e.Graphics.FillRectangle(mListBgBrush, e.Bounds);
                return;
            }

            BoneListEntry entry = lstBones.Items[e.Index] as BoneListEntry;
            bool selected = (e.State & DrawItemState.Selected) == DrawItemState.Selected;
            e.Graphics.FillRectangle(selected ? mListSelBrush : mListBgBrush, e.Bounds);
            if (entry == null) return;

            int sec = (entry.Section >= 0 && entry.Section < 9) ? entry.Section : 7;
            bool secEnabled = ((mSectionMask >> sec) & 1u) != 0;

            // Colored section dot
            SmoothingMode prev = e.Graphics.SmoothingMode;
            e.Graphics.SmoothingMode = SmoothingMode.AntiAlias;
            int dotY = e.Bounds.Y + (e.Bounds.Height - 6) / 2;
            e.Graphics.FillEllipse(secEnabled ? mSectionBrushes[sec] : mSectionDimBrushes[sec], e.Bounds.X + 5, dotY, 6, 6);
            e.Graphics.SmoothingMode = prev;

            int rightReserve = 4;
            if (entry.HasAnomaly) {
                rightReserve = 22;
                Rectangle badgeRc = new Rectangle(e.Bounds.Right - 18, e.Bounds.Y + 2, 14, Math.Max(10, e.Bounds.Height - 4));
                bool isWarnOnly = !string.IsNullOrEmpty(entry.AnomalyTag) &&
                                  entry.AnomalyTag.IndexOf("WARN", StringComparison.OrdinalIgnoreCase) >= 0 &&
                                  entry.AnomalyTag.IndexOf("ERR", StringComparison.OrdinalIgnoreCase) < 0 &&
                                  entry.AnomalyTag.IndexOf("TELEPORT", StringComparison.OrdinalIgnoreCase) < 0;
                e.Graphics.FillRectangle(isWarnOnly ? mAnomalyWarnBrush : mAnomalyErrBrush, badgeRc);
                TextRenderer.DrawText(
                    e.Graphics,
                    "!",
                    mFontBadge,
                    badgeRc,
                    Color.FromArgb(20, 20, 22),
                    TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix);
            }

            Color textCol = selected
                ? MetroTheme.AccentPrimary
                : (secEnabled ? MetroTheme.TextPrimary : MetroTheme.TextMuted);

            Rectangle textRc = new Rectangle(
                e.Bounds.X + 15,
                e.Bounds.Y,
                Math.Max(1, e.Bounds.Width - 15 - rightReserve),
                e.Bounds.Height);

            string text = string.Format(CultureInfo.InvariantCulture, "[{0}] {1}", entry.Index, entry.Name ?? string.Empty);
            TextRenderer.DrawText(
                e.Graphics,
                text,
                mFontMonoList,
                textRc,
                textCol,
                TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix);
        }

        private void btnCopyBoneMetrics_Click(object sender, EventArgs e) {
            if (mLastSnapshot == null) return;
            BoneMetricsSnapshot s = mLastSnapshot;
            StringBuilder sb = new StringBuilder(256);
            sb.AppendFormat(CultureInfo.InvariantCulture, "Bone      : [{0}] {1}\r\n", s.BoneIndex, s.BoneName ?? string.Empty);
            sb.AppendFormat(CultureInfo.InvariantCulture, "Parent    : {0}\r\n", string.IsNullOrEmpty(s.ParentName) ? "(root)" : s.ParentName);
            sb.AppendFormat(CultureInfo.InvariantCulture, "Section   : {0}\r\n", s.SectionName ?? "-");
            sb.AppendFormat(CultureInfo.InvariantCulture, "Partitions: {0}\r\n", s.PartitionSummary ?? "-");
            sb.AppendFormat(CultureInfo.InvariantCulture, "Curves    : {0}\r\n", s.CurveSummary ?? "-");
            sb.AppendFormat(CultureInfo.InvariantCulture, "World Pos : ({0:F4}, {1:F4}, {2:F4}) m\r\n", s.WorldX, s.WorldY, s.WorldZ);
            sb.AppendFormat(CultureInfo.InvariantCulture, "Local Pos : ({0:F4}, {1:F4}, {2:F4}) m\r\n", s.LocalX, s.LocalY, s.LocalZ);
            sb.AppendFormat(CultureInfo.InvariantCulture, "Euler Deg : ({0:F2}, {1:F2}, {2:F2})\r\n", s.EulerX, s.EulerY, s.EulerZ);
            sb.AppendFormat(CultureInfo.InvariantCulture, "Local Quat: ({0:F5}, {1:F5}, {2:F5}, {3:F5})\r\n", s.QuatX, s.QuatY, s.QuatZ, s.QuatW);
            sb.AppendFormat(CultureInfo.InvariantCulture, "Bind Delta: {0:F2} mm | {1:F2} deg\r\n", s.BindDeltaMm, s.BindDeltaDeg);
            sb.AppendFormat(CultureInfo.InvariantCulture, "Velocity  : {0:F3} m/s | {1:F2} deg/s | Accel {2:F2} m/s^2 | Peak Step {3:F4} m\r\n", s.LinVelMps, s.AngVelDps, s.LinAccelMps2, s.PeakStepM);

            try {
                Clipboard.SetText(sb.ToString());
            } catch {
                // Clipboard can be transiently locked by external apps on Windows
            }
        }
    }
}
