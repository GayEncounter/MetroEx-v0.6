using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Runtime.CompilerServices;
using System.Windows.Forms;

namespace MetroEXControls {
    /// <summary>
    /// Shared Metro 2033 Redux tactical chrome & GDI+ drawing helpers:
    /// corner brackets, ribbon headers, dark GroupBox framing, dark ListView column headers,
    /// segmented slider end-caps, mathematically centered icon buttons, and two-tone keybind prompt bars.
    /// </summary>
    public static class MetroChrome {
        private static readonly ConditionalWeakTable<GroupBox, object> _darkGroupBoxes =
            new ConditionalWeakTable<GroupBox, object>();
        private static readonly ConditionalWeakTable<ListView, object> _darkListViews =
            new ConditionalWeakTable<ListView, object>();
        private static readonly ConditionalWeakTable<Control, object> _tacticalHeaders =
            new ConditionalWeakTable<Control, object>();
        private static readonly ConditionalWeakTable<Control, ColorBox> _tacticalCards =
            new ConditionalWeakTable<Control, ColorBox>();
        private static readonly ConditionalWeakTable<Control, object> _tacticalTiles =
            new ConditionalWeakTable<Control, object>();
        private static readonly ConditionalWeakTable<Button, CenteredButtonState> _centeredButtons =
            new ConditionalWeakTable<Button, CenteredButtonState>();

        private sealed class ColorBox {
            public Color Accent;
            public ColorBox(Color accent) { Accent = accent; }
        }

        private sealed class CenteredButtonState {
            public bool LeftAligned;
            public bool Hovered;
            public bool Pressed;
            public CenteredButtonState(bool leftAligned) { LeftAligned = leftAligned; }
        }

        /// <summary>
        /// Returns true if the button uses MetroChrome's owner-drawn exact icon+text centering.
        /// </summary>
        public static bool IsCenteredIconButton(Button btn) {
            return btn != null && _centeredButtons.TryGetValue(btn, out _);
        }

        /// <summary>
        /// Replaces WinForms ButtonFlatAdapter layout with mathematically exact pixel-centered icon+text painting
        /// (both Enabled and Disabled states), using MetroIcons.GetVisibleBounds so zero icons are clipped or shifted.
        /// </summary>
        public static void EnableCenteredIconButton(Button btn, bool leftAligned = false) {
            if (btn == null) return;
            if (_centeredButtons.TryGetValue(btn, out CenteredButtonState existing)) {
                existing.LeftAligned = leftAligned;
                btn.Invalidate();
                return;
            }
            var st = new CenteredButtonState(leftAligned);
            _centeredButtons.Add(btn, st);
            btn.MouseEnter += (s, e) => { st.Hovered = true; btn.Invalidate(); };
            btn.MouseLeave += (s, e) => { st.Hovered = false; st.Pressed = false; btn.Invalidate(); };
            btn.MouseDown += (s, e) => { if (e.Button == MouseButtons.Left) { st.Pressed = true; btn.Invalidate(); } };
            btn.MouseUp += (s, e) => { st.Pressed = false; btn.Invalidate(); };
            btn.EnabledChanged += (s, e) => { if (!btn.Enabled) { st.Hovered = false; st.Pressed = false; } btn.Invalidate(); };
            btn.Paint += OnCenteredIconButtonPaint;
            btn.Invalidate();
        }

        private static void OnCenteredIconButtonPaint(object sender, PaintEventArgs e) {
            Button btn = sender as Button;
            if (btn == null || !_centeredButtons.TryGetValue(btn, out CenteredButtonState st)) return;

            Graphics g = e.Graphics;
            Rectangle rc = btn.ClientRectangle;
            if (rc.Width < 2 || rc.Height < 2) return;

            // 1. Background fill (consistent dark-theme states for Enabled, Hover, Pressed, Disabled)
            Color bg;
            if (!btn.Enabled) {
                bg = MetroTheme.SurfaceDisabled;
            } else if (st.Pressed && btn.FlatAppearance.MouseDownBackColor != Color.Empty) {
                bg = btn.FlatAppearance.MouseDownBackColor;
            } else if (st.Hovered && btn.FlatAppearance.MouseOverBackColor != Color.Empty) {
                bg = btn.FlatAppearance.MouseOverBackColor;
            } else {
                bg = btn.BackColor;
            }
            using (var bgBr = new SolidBrush(bg)) {
                g.FillRectangle(bgBr, rc);
            }

            // 2. Crisp border
            int bdr = Math.Max(0, btn.FlatAppearance.BorderSize);
            if (bdr > 0) {
                Color bdrCol = !btn.Enabled
                    ? MetroTheme.BorderDisabled
                    : (btn.FlatAppearance.BorderColor != Color.Empty ? btn.FlatAppearance.BorderColor : MetroTheme.BorderStrong);
                using (var pen = new Pen(bdrCol, 1f)) {
                    g.DrawRectangle(pen, 0, 0, Math.Max(0, rc.Width - 1), Math.Max(0, rc.Height - 1));
                }
            }

            Rectangle inner = new Rectangle(bdr, bdr, Math.Max(1, rc.Width - bdr * 2), Math.Max(1, rc.Height - bdr * 2));
            Image img = btn.Image;
            string txt = btn.Text ?? string.Empty;
            bool hasImg = false;
            Rectangle vis = Rectangle.Empty;
            if (img != null) {
                try {
                    if (img.Width > 0 && img.Height > 0) {
                        vis = MetroIcons.GetVisibleBounds(img);
                        hasImg = (vis.Width > 0 && vis.Height > 0);
                    }
                } catch {
                    hasImg = false;
                }
            }
            bool hasTxt = !string.IsNullOrEmpty(txt);

            int drawW = 0, drawH = 0;
            if (hasImg) {
                int vPad = (inner.Height >= 24) ? 3 : 2;
                int maxH = Math.Max(10, inner.Height - vPad * 2);
                int maxW = hasTxt
                    ? Math.Max(10, Math.Min(maxH + 6, inner.Width / 2))
                    : Math.Max(10, inner.Width - vPad * 2);
                float sc = Math.Min(1.0f, Math.Min(maxW / (float)vis.Width, maxH / (float)vis.Height));
                drawW = Math.Max(1, (int)Math.Round(vis.Width * sc));
                drawH = Math.Max(1, (int)Math.Round(vis.Height * sc));
            }

            TextFormatFlags mFlags = TextFormatFlags.SingleLine | TextFormatFlags.NoPadding | TextFormatFlags.NoPrefix;
            Size tSz = hasTxt
                ? TextRenderer.MeasureText(g, txt, btn.Font, new Size(int.MaxValue, inner.Height), mFlags)
                : Size.Empty;

            int gap = (hasImg && hasTxt)
                ? (st.LeftAligned ? Math.Max(8, (int)Math.Round(10.0f * MetroTheme.UiScale)) : Math.Max(5, (int)Math.Round(6.0f * MetroTheme.UiScale)))
                : 0;

            Color fg = btn.Enabled ? btn.ForeColor : MetroTheme.TextDisabled;

            if (hasImg && !hasTxt) {
                int ix = inner.X + (inner.Width - drawW) / 2;
                int iy = inner.Y + (inner.Height - drawH) / 2;
                DrawIconSlice(g, img, vis, new Rectangle(ix, iy, drawW, drawH));
            } else if (!hasImg && hasTxt) {
                TextFormatFlags dFlags = (st.LeftAligned ? TextFormatFlags.Left : TextFormatFlags.HorizontalCenter)
                    | TextFormatFlags.VerticalCenter | TextFormatFlags.SingleLine | TextFormatFlags.EndEllipsis
                    | TextFormatFlags.NoPadding | TextFormatFlags.NoPrefix;
                Rectangle tr = st.LeftAligned
                    ? new Rectangle(inner.X + Math.Max(10, btn.Padding.Left), inner.Y, Math.Max(1, inner.Width - Math.Max(10, btn.Padding.Left) - 4), inner.Height)
                    : inner;
                TextRenderer.DrawText(g, txt, btn.Font, tr, fg, dFlags);
            } else if (hasImg && hasTxt) {
                int totalW = drawW + gap + tSz.Width;
                int startX;
                if (st.LeftAligned) {
                    int padL = Math.Max(12, btn.Padding.Left);
                    startX = inner.X + padL;
                } else {
                    startX = inner.X + Math.Max(3, (inner.Width - totalW) / 2);
                }
                int iy = inner.Y + (inner.Height - drawH) / 2;
                DrawIconSlice(g, img, vis, new Rectangle(startX, iy, drawW, drawH));

                int textX = startX + drawW + gap;
                int textW = Math.Max(1, inner.Right - textX - 2);
                Rectangle tr = new Rectangle(textX, inner.Y, textW, inner.Height);
                TextRenderer.DrawText(g, txt, btn.Font, tr, fg,
                    TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.SingleLine |
                    TextFormatFlags.EndEllipsis | TextFormatFlags.NoPadding | TextFormatFlags.NoPrefix);
            }
        }

        private static void DrawIconSlice(Graphics g, Image img, Rectangle srcVis, Rectangle dst) {
            if (img == null || dst.Width <= 0 || dst.Height <= 0 || srcVis.Width <= 0 || srcVis.Height <= 0) return;
            var prevInterp = g.InterpolationMode;
            var prevSmooth = g.SmoothingMode;
            var prevOffset = g.PixelOffsetMode;
            try {
                if (dst.Width == srcVis.Width && dst.Height == srcVis.Height) {
                    g.InterpolationMode = InterpolationMode.NearestNeighbor;
                    g.PixelOffsetMode = PixelOffsetMode.None;
                    g.DrawImage(img, dst, srcVis.X, srcVis.Y, srcVis.Width, srcVis.Height, GraphicsUnit.Pixel);
                } else {
                    g.InterpolationMode = InterpolationMode.HighQualityBicubic;
                    g.SmoothingMode = SmoothingMode.HighQuality;
                    g.PixelOffsetMode = PixelOffsetMode.HighQuality;
                    using (var ia = new ImageAttributes()) {
                        ia.SetWrapMode(WrapMode.TileFlipXY);
                        g.DrawImage(img, dst, srcVis.X, srcVis.Y, srcVis.Width, srcVis.Height, GraphicsUnit.Pixel, ia);
                    }
                }
            } catch {
                // Ignore transient disposed-bitmap race during hot icon reload
            } finally {
                g.InterpolationMode = prevInterp;
                g.SmoothingMode = prevSmooth;
                g.PixelOffsetMode = prevOffset;
            }
        }

        /// <summary>
        /// Draws sharp 90-degree tactical corner brackets (┌ ┐ └ ┘) inside the given rectangle.
        /// </summary>
        public static void DrawCornerBrackets(Graphics g, Rectangle rc, Color color, int armLen = 8, int thickness = 1) {
            if (g == null || rc.Width < 4 || rc.Height < 4) return;
            int len = Math.Max(2, Math.Min(armLen, Math.Min(rc.Width / 3, rc.Height / 3)));
            int l = rc.Left;
            int t = rc.Top;
            int r = rc.Right - 1;
            int b = rc.Bottom - 1;

            using (var pen = new Pen(color, thickness)) {
                // Top-left
                g.DrawLine(pen, l, t, l + len, t);
                g.DrawLine(pen, l, t, l, t + len);
                // Top-right
                g.DrawLine(pen, r - len, t, r, t);
                g.DrawLine(pen, r, t, r, t + len);
                // Bottom-left
                g.DrawLine(pen, l, b, l + len, b);
                g.DrawLine(pen, l, b - len, l, b);
                // Bottom-right
                g.DrawLine(pen, r - len, b, r, b);
                g.DrawLine(pen, r, b - len, r, b);
            }
        }

        /// <summary>
        /// Draws the Metro 2033 Redux left/right triangular end-caps (◀ ▶) around a segmented slider.
        /// </summary>
        public static void DrawSliderEndCaps(Graphics g, Rectangle rc, int padX, bool hot, bool enabled) {
            if (g == null || padX < 8 || rc.Height < 8) return;
            int cy = rc.Height / 2;
            Color col = !enabled
                ? MetroTheme.TextMuted
                : (hot ? MetroTheme.AccentHover : MetroTheme.TextSecondary);

            g.SmoothingMode = SmoothingMode.AntiAlias;
            using (var br = new SolidBrush(col)) {
                // Left arrow ◀
                Point[] leftTri = new Point[] {
                    new Point(3, cy),
                    new Point(padX - 4, cy - 3),
                    new Point(padX - 4, cy + 3)
                };
                g.FillPolygon(br, leftTri);

                // Right arrow ▶
                int rx = rc.Width - 3;
                Point[] rightTri = new Point[] {
                    new Point(rx, cy),
                    new Point(rc.Width - padX + 4, cy - 3),
                    new Point(rc.Width - padX + 4, cy + 3)
                };
                g.FillPolygon(br, rightTri);
            }
            g.SmoothingMode = SmoothingMode.None;
        }

        /// <summary>
        /// Draws a Metro 2033 Redux ribbon header background: subtle scratched dark steel plate
        /// (when loaded from Metro archive), 3px left accent stripe, and 1px etched bottom hairline.
        /// </summary>
        public static void DrawTacticalHeaderStrip(Graphics g, Rectangle rc, Color accentColor) {
            if (g == null || rc.Width <= 0 || rc.Height <= 0) return;
            MetroGameArtPack.DrawSteelHeader(g, rc, MetroTheme.SurfaceElevated, 0.14f);
            using (var stripe = new SolidBrush(accentColor)) {
                g.FillRectangle(stripe, 0, 0, 3, rc.Height);
            }
            using (var botPen = new Pen(MetroTheme.BorderSubtle)) {
                g.DrawLine(botPen, 0, rc.Height - 1, rc.Width, rc.Height - 1);
            }
        }

        /// <summary>
        /// Attaches Metro 2033 tactical header strip chrome (3px left amber stripe + 1px bottom rule)
        /// to a panel header control. Safe to call repeatedly.
        /// </summary>
        public static void EnableTacticalHeaderStrip(Control panel) {
            if (panel == null) return;
            if (_tacticalHeaders.TryGetValue(panel, out _)) return;
            _tacticalHeaders.Add(panel, new object());
            panel.Paint += OnTacticalHeaderPaint;
        }

        private static void OnTacticalHeaderPaint(object sender, PaintEventArgs e) {
            Control c = sender as Control;
            if (c == null) return;
            DrawTacticalHeaderStrip(e.Graphics, c.ClientRectangle, MetroTheme.AccentPrimary);
        }

        /// <summary>
        /// Attaches Metro 2033 tactical hero card framing (top 2px amber bar, 1px weathered border,
        /// and crisp corner brackets). Safe to call repeatedly.
        /// </summary>
        public static void EnableTacticalCard(Control panel, Color? accent = null) {
            if (panel == null) return;
            Color col = accent ?? MetroTheme.AccentPrimary;
            if (_tacticalCards.TryGetValue(panel, out ColorBox existing)) {
                existing.Accent = col;
                panel.Invalidate();
                return;
            }
            _tacticalCards.Add(panel, new ColorBox(col));
            panel.Paint += OnTacticalCardPaint;
        }

        private static void OnTacticalCardPaint(object sender, PaintEventArgs e) {
            Control c = sender as Control;
            if (c == null || !_tacticalCards.TryGetValue(c, out ColorBox box)) return;
            Rectangle rc = c.ClientRectangle;
            if (rc.Width < 6 || rc.Height < 6) return;

            using (var border = new Pen(MetroTheme.BorderSubtle)) {
                e.Graphics.DrawRectangle(border, 0, 0, rc.Width - 1, rc.Height - 1);
            }
            using (var topBar = new SolidBrush(box.Accent)) {
                e.Graphics.FillRectangle(topBar, 0, 0, rc.Width, 2);
            }
            DrawCornerBrackets(e.Graphics, rc, MetroTheme.BorderStrong, 10, 1);
            // Highlight top corners in subtle accent
            using (var pen = new Pen(box.Accent, 1f)) {
                e.Graphics.DrawLine(pen, 0, 0, 12, 0);
                e.Graphics.DrawLine(pen, 0, 0, 0, 10);
                e.Graphics.DrawLine(pen, rc.Width - 13, 0, rc.Width - 1, 0);
                e.Graphics.DrawLine(pen, rc.Width - 1, 0, rc.Width - 1, 10);
            }
        }

        /// <summary>
        /// Attaches Metro 2033 KPI stat tile framing (1px border, 2px left amber accent bar, subtle bottom-right tick).
        /// </summary>
        public static void EnableTacticalTile(Control panel) {
            if (panel == null) return;
            if (_tacticalTiles.TryGetValue(panel, out _)) return;
            _tacticalTiles.Add(panel, new object());
            panel.Paint += OnTacticalTilePaint;
        }

        private static void OnTacticalTilePaint(object sender, PaintEventArgs e) {
            Control c = sender as Control;
            if (c == null) return;
            Rectangle rc = c.ClientRectangle;
            if (rc.Width < 6 || rc.Height < 6) return;

            using (var border = new Pen(MetroTheme.BorderSubtle)) {
                e.Graphics.DrawRectangle(border, 0, 0, rc.Width - 1, rc.Height - 1);
            }
            using (var leftBar = new SolidBrush(MetroTheme.AccentPrimary)) {
                e.Graphics.FillRectangle(leftBar, 0, 0, 2, rc.Height);
            }
            using (var tickPen = new Pen(MetroTheme.BorderStrong)) {
                int r = rc.Width - 1, b = rc.Height - 1;
                e.Graphics.DrawLine(tickPen, r - 6, b, r, b);
                e.Graphics.DrawLine(tickPen, r, b - 6, r, b);
            }
        }

        /// <summary>
        /// Draws a Metro 2033 Redux two-tone keybind prompt strip from a bullet-separated hint string
        /// such as "LMB: Orbit • RMB+WASD: Fly • F: Focus • H: Face". Works seamlessly for EN & RU strings.
        /// </summary>
        public static void DrawKeybindStrip(Graphics g, Rectangle rc, string hintText, Font keyFont, Font labelFont) {
            if (g == null || rc.Width <= 4 || rc.Height <= 4 || string.IsNullOrEmpty(hintText)) return;

            string[] segments = hintText.Split(new[] { '\u2022', '|' }, StringSplitOptions.RemoveEmptyEntries);
            TextFormatFlags measureFlags = TextFormatFlags.SingleLine | TextFormatFlags.NoPadding | TextFormatFlags.NoPrefix;
            TextFormatFlags drawFlags = TextFormatFlags.SingleLine | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPadding | TextFormatFlags.NoPrefix;

            Size probeSz = TextRenderer.MeasureText(g, "Mg", keyFont, new Size(int.MaxValue, rc.Height), measureFlags);
            int x = rc.X + Math.Max(8, (int)Math.Round(probeSz.Height * 0.65));
            int maxX = rc.Right - 6;

            // Authentic Metro mouse stencil icon on left when archive art is active
            if (MetroGameArtPack.Enabled && MetroGameArtPack.IsLoaded && rc.Height >= 20) {
                int mouseSz = Math.Max(14, Math.Min(24, rc.Height - 8));
                Image mouseImg = MetroIcons.Get(MetroIconKind.Mouse, mouseSz, MetroTheme.AccentHover);
                if (mouseImg != null && x + mouseSz + 8 < maxX) {
                    int my = rc.Y + (rc.Height - mouseImg.Height) / 2;
                    g.DrawImage(mouseImg, x, my, mouseImg.Width, mouseImg.Height);
                    x += mouseImg.Width + 8;
                }
            }

            int capH = Math.Min(Math.Max(14, rc.Height - 6), Math.Max(17, probeSz.Height + 6));
            int capY = rc.Y + (rc.Height - capH) / 2;
            int capPadX = Math.Max(8, (int)Math.Round(probeSz.Height * 0.65));
            int gapAfterCap = Math.Max(5, (int)Math.Round(probeSz.Height * 0.40));
            int gapBetween = Math.Max(12, (int)Math.Round(probeSz.Height * 0.90));
            int dotSize = (capH >= 21) ? 3 : 2;

            using (var capFill = new SolidBrush(MetroTheme.SurfaceElevated))
            using (var capBorder = new Pen(MetroTheme.BorderStrong))
            using (var sepBrush = new SolidBrush(MetroTheme.AccentPrimary)) {
                for (int i = 0; i < segments.Length; ++i) {
                    string seg = segments[i].Trim();
                    if (seg.Length == 0) continue;

                    int colon = seg.IndexOf(':');
                    if (colon > 0 && colon < seg.Length - 1) {
                        string keyPart = seg.Substring(0, colon).Trim();
                        string actPart = seg.Substring(colon + 1).Trim();

                        Size keySz = TextRenderer.MeasureText(g, keyPart, keyFont, new Size(int.MaxValue, capH), measureFlags);
                        int capW = keySz.Width + capPadX;
                        Size actSz = TextRenderer.MeasureText(g, actPart, labelFont, new Size(int.MaxValue, rc.Height), measureFlags);

                        if (x + capW + gapAfterCap + actSz.Width > maxX) {
                            break;
                        }

                        // Keycap pill (sharp 90 deg)
                        Rectangle capRc = new Rectangle(x, capY, capW, capH);
                        g.FillRectangle(capFill, capRc);
                        g.DrawRectangle(capBorder, capRc.X, capRc.Y, capRc.Width - 1, capRc.Height - 1);
                        TextRenderer.DrawText(g, keyPart, keyFont, capRc, MetroTheme.TextPrimary,
                            TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.SingleLine | TextFormatFlags.NoPadding | TextFormatFlags.NoPrefix);

                        x += capW + gapAfterCap;
                        Rectangle actRc = new Rectangle(x, rc.Y, actSz.Width + 2, rc.Height);
                        TextRenderer.DrawText(g, actPart, labelFont, actRc, MetroTheme.TextSecondary, drawFlags);
                        x += actSz.Width + gapBetween;

                        if (i + 1 < segments.Length && x + 6 < maxX) {
                            int dotX = x - (gapBetween / 2) - (dotSize / 2);
                            g.FillRectangle(sepBrush, dotX, rc.Y + (rc.Height - dotSize) / 2, dotSize, dotSize);
                        }
                    } else {
                        Size sz = TextRenderer.MeasureText(g, seg, labelFont, new Size(int.MaxValue, rc.Height), measureFlags);
                        if (x + sz.Width > maxX) break;
                        TextRenderer.DrawText(g, seg, labelFont, new Rectangle(x, rc.Y, sz.Width + 2, rc.Height), MetroTheme.TextSecondary, drawFlags);
                        x += sz.Width + gapBetween;
                    }
                }
            }
        }

        /// <summary>
        /// Replaces native WinForms GroupBox light/blue border chrome with a sharp Metro 2033 Redux
        /// weathered-steel border, 2px burnt-amber title tick, and Bahnschrift Condensed heading.
        /// Safe to call repeatedly.
        /// </summary>
        public static void EnableDarkGroupBox(GroupBox gb) {
            if (gb == null) return;
            if (_darkGroupBoxes.TryGetValue(gb, out _)) return;
            _darkGroupBoxes.Add(gb, new object());
            gb.Paint += OnDarkGroupBoxPaint;
        }

        private static void OnDarkGroupBoxPaint(object sender, PaintEventArgs e) {
            GroupBox gb = sender as GroupBox;
            if (gb == null) return;

            Graphics g = e.Graphics;
            Color bg = (gb.BackColor != Color.Transparent && gb.BackColor != Color.Empty)
                ? gb.BackColor
                : MetroTheme.SurfacePanel;

            using (var bgBrush = new SolidBrush(bg)) {
                g.FillRectangle(bgBrush, gb.ClientRectangle);
            }

            string title = (gb.Text ?? string.Empty).Trim();
            string displayTitle = title.Length > 0 ? title.ToUpperInvariant() : string.Empty;
            Font hdrFont = MetroTheme.FontSectionHdr;
            Size txtSz = displayTitle.Length > 0
                ? TextRenderer.MeasureText(g, displayTitle, hdrFont, new Size(Math.Max(1, gb.Width - 28), 24),
                    TextFormatFlags.SingleLine | TextFormatFlags.NoPadding | TextFormatFlags.NoPrefix)
                : new Size(0, 12);

            int topY = Math.Max(7, txtSz.Height / 2);
            int frameW = Math.Max(1, gb.Width - 1);
            int frameH = Math.Max(1, gb.Height - topY - 1);
            Rectangle frameRc = new Rectangle(0, topY, frameW, frameH);

            using (var borderPen = new Pen(MetroTheme.BorderStrong)) {
                g.DrawRectangle(borderPen, frameRc);
            }
            // Subtle bottom-right tactical corner tick
            using (var cornerPen = new Pen(MetroTheme.BorderSubtle)) {
                g.DrawLine(cornerPen, frameRc.Right - 6, frameRc.Bottom - 2, frameRc.Right - 2, frameRc.Bottom - 2);
            }

            if (displayTitle.Length > 0) {
                int labelX = 10;
                int labelW = Math.Min(gb.Width - 20, txtSz.Width + 20);
                Rectangle clearRc = new Rectangle(labelX, 0, labelW, txtSz.Height + 3);
                using (var bgBrush = new SolidBrush(bg))
                using (var accentBrush = new SolidBrush(MetroTheme.AccentPrimary)) {
                    g.FillRectangle(bgBrush, clearRc);
                    g.FillRectangle(accentBrush, labelX + 2, Math.Max(2, topY - 3), 2, 7);
                }
                Rectangle textRc = new Rectangle(labelX + 8, 0, Math.Max(1, labelW - 10), txtSz.Height + 2);
                TextRenderer.DrawText(g, displayTitle, hdrFont, textRc, MetroTheme.TextSecondary,
                    TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.SingleLine | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPadding | TextFormatFlags.NoPrefix);
            }
        }

        /// <summary>
        /// Replaces native light-gray Win32 ListView column headers with Metro 2033 Redux dark gunmetal headers
        /// and espresso-umber selection rows. Safe to call repeatedly.
        /// </summary>
        public static void EnableDarkListViewHeaders(ListView lv) {
            if (lv == null) return;
            if (_darkListViews.TryGetValue(lv, out _)) return;
            _darkListViews.Add(lv, new object());
            lv.OwnerDraw = true;
            lv.DrawColumnHeader += OnListViewDrawColumnHeader;
            lv.DrawItem += OnListViewDrawItem;
            lv.DrawSubItem += OnListViewDrawSubItem;
        }

        private static void OnListViewDrawColumnHeader(object sender, DrawListViewColumnHeaderEventArgs e) {
            Graphics g = e.Graphics;
            Rectangle rc = e.Bounds;
            using (var bg = new SolidBrush(MetroTheme.SurfaceElevated))
            using (var sep = new Pen(MetroTheme.BorderSubtle))
            using (var bot = new Pen(MetroTheme.BorderStrong)) {
                g.FillRectangle(bg, rc);
                g.DrawLine(sep, rc.Right - 1, rc.Top + 3, rc.Right - 1, rc.Bottom - 4);
                g.DrawLine(bot, rc.Left, rc.Bottom - 1, rc.Right, rc.Bottom - 1);
            }
            string hdr = (e.Header != null && e.Header.Text != null) ? e.Header.Text.ToUpperInvariant() : string.Empty;
            Rectangle txtRc = new Rectangle(rc.X + 6, rc.Y, Math.Max(1, rc.Width - 10), rc.Height);
            TextRenderer.DrawText(g, hdr, MetroTheme.FontSectionHdr, txtRc, MetroTheme.TextPrimary,
                TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix);
        }

        private static void OnListViewDrawItem(object sender, DrawListViewItemEventArgs e) {
            ListView lv = sender as ListView;
            if (lv == null || lv.View == View.Details) return;
            e.DrawDefault = true;
        }

        private static void OnListViewDrawSubItem(object sender, DrawListViewSubItemEventArgs e) {
            ListView lv = sender as ListView;
            if (lv == null) return;

            bool selected = e.Item != null && e.Item.Selected;
            Color bg;
            if (selected) {
                bg = MetroTheme.SurfaceSelected;
            } else if (e.Item != null && (e.ItemIndex % 2) == 1) {
                bg = Color.FromArgb(19, 17, 15);
            } else {
                bg = MetroTheme.SurfaceInput;
            }

            Color fg = selected
                ? MetroTheme.TextPrimary
                : ((e.SubItem != null && e.SubItem.ForeColor != Color.Empty && e.SubItem.ForeColor != SystemColors.WindowText)
                    ? e.SubItem.ForeColor
                    : MetroTheme.TextPrimary);

            using (var bgBrush = new SolidBrush(bg)) {
                e.Graphics.FillRectangle(bgBrush, e.Bounds);
            }
            if (selected && e.ColumnIndex == 0) {
                using (var bar = new SolidBrush(MetroTheme.AccentPrimary)) {
                    e.Graphics.FillRectangle(bar, e.Bounds.X, e.Bounds.Y, 2, e.Bounds.Height);
                }
            }
            using (var rowSep = new Pen(Color.FromArgb(30, 27, 23))) {
                e.Graphics.DrawLine(rowSep, e.Bounds.Left, e.Bounds.Bottom - 1, e.Bounds.Right, e.Bounds.Bottom - 1);
            }

            string text = string.Empty;
            if (e.SubItem != null) {
                text = e.SubItem.Text ?? string.Empty;
            } else if (e.ColumnIndex == 0 && e.Item != null) {
                text = e.Item.Text ?? string.Empty;
            }

            int leftPad = 6;
            if (e.ColumnIndex == 0 && lv.SmallImageList != null && e.Item != null &&
                e.Item.ImageIndex >= 0 && e.Item.ImageIndex < lv.SmallImageList.Images.Count) {
                int imgY = e.Bounds.Y + Math.Max(0, (e.Bounds.Height - lv.SmallImageList.ImageSize.Height) / 2);
                lv.SmallImageList.Draw(e.Graphics, e.Bounds.X + 4, imgY, e.Item.ImageIndex);
                leftPad = lv.SmallImageList.ImageSize.Width + 8;
            }

            Rectangle txtRc = new Rectangle(e.Bounds.X + leftPad, e.Bounds.Y, Math.Max(1, e.Bounds.Width - leftPad - 4), e.Bounds.Height);
            Font f = (e.SubItem != null && e.SubItem.Font != null) ? e.SubItem.Font : lv.Font;
            TextRenderer.DrawText(e.Graphics, text, f, txtRc, fg,
                TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix);
        }
    }
}
