using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Windows.Forms;

namespace MetroEXControls {
    internal class DarkColorTable : ProfessionalColorTable {
        public override Color ToolStripGradientBegin => MetroTheme.SurfacePanel;
        public override Color ToolStripGradientMiddle => MetroTheme.SurfacePanel;
        public override Color ToolStripGradientEnd => MetroTheme.SurfacePanel;
        public override Color ToolStripBorder => MetroTheme.BorderSubtle;
        public override Color ToolStripContentPanelGradientBegin => MetroTheme.SurfacePanel;
        public override Color ToolStripContentPanelGradientEnd => MetroTheme.SurfacePanel;

        public override Color MenuStripGradientBegin => MetroTheme.SurfacePanel;
        public override Color MenuStripGradientEnd => MetroTheme.SurfacePanel;
        public override Color ToolStripDropDownBackground => MetroTheme.SurfaceElevated;
        public override Color MenuBorder => MetroTheme.BorderStrong;
        public override Color MenuItemBorder => MetroTheme.AccentPrimary;
        public override Color MenuItemSelected => MetroTheme.SurfaceHover;
        public override Color MenuItemSelectedGradientBegin => MetroTheme.SurfaceHover;
        public override Color MenuItemSelectedGradientEnd => MetroTheme.SurfaceHover;
        public override Color MenuItemPressedGradientBegin => MetroTheme.SurfaceSelected;
        public override Color MenuItemPressedGradientMiddle => MetroTheme.SurfaceSelected;
        public override Color MenuItemPressedGradientEnd => MetroTheme.SurfaceSelected;

        public override Color ButtonSelectedHighlight => MetroTheme.SurfaceHover;
        public override Color ButtonSelectedHighlightBorder => MetroTheme.BorderStrong;
        public override Color ButtonSelectedGradientBegin => MetroTheme.SurfaceHover;
        public override Color ButtonSelectedGradientMiddle => MetroTheme.SurfaceHover;
        public override Color ButtonSelectedGradientEnd => MetroTheme.SurfaceHover;
        public override Color ButtonSelectedBorder => MetroTheme.BorderStrong;

        public override Color ButtonPressedHighlight => MetroTheme.SurfaceSelected;
        public override Color ButtonPressedGradientBegin => MetroTheme.SurfaceSelected;
        public override Color ButtonPressedGradientMiddle => MetroTheme.SurfaceSelected;
        public override Color ButtonPressedGradientEnd => MetroTheme.SurfaceSelected;
        public override Color ButtonPressedBorder => MetroTheme.AccentPrimary;

        public override Color ButtonCheckedHighlight => MetroTheme.SurfaceSelected;
        public override Color ButtonCheckedGradientBegin => MetroTheme.SurfaceSelected;
        public override Color ButtonCheckedGradientMiddle => MetroTheme.SurfaceSelected;
        public override Color ButtonCheckedGradientEnd => MetroTheme.SurfaceSelected;
        public override Color ButtonCheckedHighlightBorder => MetroTheme.AccentPrimary;

        public override Color ImageMarginGradientBegin => MetroTheme.SurfaceElevated;
        public override Color ImageMarginGradientMiddle => MetroTheme.SurfaceElevated;
        public override Color ImageMarginGradientEnd => MetroTheme.SurfaceElevated;

        public override Color SeparatorDark => MetroTheme.BorderStrong;
        public override Color SeparatorLight => MetroTheme.SurfacePanel;
        public override Color StatusStripGradientBegin => MetroTheme.SurfaceBase;
        public override Color StatusStripGradientEnd => MetroTheme.SurfaceBase;
    }

    public class DarkToolStripRenderer : ToolStripProfessionalRenderer {
        public DarkToolStripRenderer() : base(new DarkColorTable()) {
            this.RoundedEdges = false;
        }

        private static bool IsMcpBadge(ToolStripItem item) {
            return item != null &&
                   (item.ForeColor == MetroTheme.StatusMcp ||
                    string.Equals(item.Name, "toolBtnMcpStatus", System.StringComparison.OrdinalIgnoreCase) ||
                    string.Equals(item.Name, "statusMcpBadge", System.StringComparison.OrdinalIgnoreCase));
        }

        protected override void OnRenderLabelBackground(ToolStripItemRenderEventArgs e) {
            if (e.Item != null && string.Equals(e.Item.Name, "statusMcpBadge", System.StringComparison.OrdinalIgnoreCase)) {
                var rc = new Rectangle(1, 2, Math.Max(1, e.Item.Width - 3), Math.Max(1, e.Item.Height - 5));
                bool isRunning = (e.Item.ForeColor == MetroTheme.StatusMcp);
                Color bg = isRunning
                    ? (e.Item.Selected ? Color.FromArgb(30, 50, 29) : MetroTheme.SurfaceStatusOk)
                    : (e.Item.Selected ? MetroTheme.SurfaceHover : MetroTheme.SurfaceElevated);
                Color bdr = isRunning ? MetroTheme.StatusMcp : MetroTheme.BorderStrong;
                using (var br = new SolidBrush(bg))
                using (var pen = new Pen(bdr)) {
                    e.Graphics.FillRectangle(br, rc);
                    e.Graphics.DrawRectangle(pen, rc);
                }
                return;
            }
            base.OnRenderLabelBackground(e);
        }

        private static bool IsVisibilityLayerItem(ToolStrip ts, ToolStripItem item) {
            return ts != null &&
                   string.Equals(ts.Tag as string, "visibility_layers", StringComparison.OrdinalIgnoreCase) &&
                   item is ToolStripMenuItem &&
                   item.Name != null &&
                   item.Name.StartsWith("miLayer_", StringComparison.Ordinal);
        }

        private static Rectangle ComputeLayerBadgeRect(ToolStripItem item) {
            int sz = Math.Max(13, Math.Min(20, (int)Math.Round(14.0f * MetroTheme.UiScale)));
            int bx = 8;
            int by = Math.Max(1, (item.Height - sz) / 2);
            return new Rectangle(bx, by, sz, sz);
        }

        protected override void OnRenderItemCheck(ToolStripItemImageRenderEventArgs e) {
            bool isVisLayer = IsVisibilityLayerItem(e.ToolStrip, e.Item);
            int sz = Math.Max(12, Math.Min(20, (int)Math.Round(14.0f * MetroTheme.UiScale)));
            Rectangle rc = isVisLayer
                ? ComputeLayerBadgeRect(e.Item)
                : new Rectangle(
                    e.ImageRectangle.X + Math.Max(0, (e.ImageRectangle.Width - sz) / 2),
                    Math.Max(1, (e.Item.Height - sz) / 2),
                    sz, sz);

            if (isVisLayer) {
                // Crisp green left status bar + green check box for visible skeleton layer
                using (var edgeBr = new SolidBrush(MetroTheme.StatusOk)) {
                    e.Graphics.FillRectangle(edgeBr, 2, 2, 3, Math.Max(4, e.Item.Height - 4));
                }
            }

            bool isGreen = isVisLayer || string.Equals(e.Item?.Tag as string, "status_ok", StringComparison.OrdinalIgnoreCase);
            Color fill = isGreen ? MetroTheme.SurfaceStatusOk : MetroTheme.SurfaceSelected;
            Color accent = isGreen ? MetroTheme.StatusOk : MetroTheme.AccentPrimary;
            float strokeW = Math.Max(1.5f, 1.8f * (sz / 14.0f));
            var prevSmooth = e.Graphics.SmoothingMode;
            using (var br = new SolidBrush(fill))
            using (var borderPen = new Pen(accent, 1.0f))
            using (var checkPen = new Pen(isGreen ? MetroTheme.StatusOk : MetroTheme.AccentHover, strokeW)) {
                e.Graphics.SmoothingMode = SmoothingMode.AntiAlias;
                e.Graphics.FillRectangle(br, rc);
                e.Graphics.DrawRectangle(borderPen, rc);
                float k = sz / 14.0f;
                e.Graphics.DrawLines(checkPen, new[] {
                    new PointF(rc.X + 3.0f * k, rc.Y + 7.2f * k),
                    new PointF(rc.X + 5.8f * k, rc.Y + 10.2f * k),
                    new PointF(rc.X + 11.0f * k, rc.Y + 4.0f * k)
                });
            }
            e.Graphics.SmoothingMode = prevSmooth;
        }

        protected override void OnRenderToolStripBorder(ToolStripRenderEventArgs e) {
            using (var pen = new Pen(MetroTheme.BorderStrong))
            using (var subtlePen = new Pen(MetroTheme.BorderSubtle)) {
                if (e.ToolStrip is ToolStripDropDown) {
                    var rc = new Rectangle(0, 0, e.ToolStrip.Width - 1, e.ToolStrip.Height - 1);
                    e.Graphics.DrawRectangle(pen, rc);
                } else if (e.ToolStrip is StatusStrip) {
                    e.Graphics.DrawLine(subtlePen, 0, 0, e.ToolStrip.Width, 0);
                } else {
                    e.Graphics.DrawLine(subtlePen, 0, e.ToolStrip.Height - 1, e.ToolStrip.Width, e.ToolStrip.Height - 1);
                }
            }
        }

        protected override void OnRenderButtonBackground(ToolStripItemRenderEventArgs e) {
            var btn = e.Item as ToolStripButton;
            var rc = new Rectangle(1, 2, Math.Max(1, e.Item.Width - 3), Math.Max(1, e.Item.Height - 5));
            if (btn != null && btn.Checked) {
                bool isMcp = IsMcpBadge(btn) && btn.ForeColor == MetroTheme.StatusMcp;
                Color bg = isMcp ? MetroTheme.SurfaceStatusOk : MetroTheme.SurfaceSelected;
                Color bdr = isMcp ? MetroTheme.StatusMcp : MetroTheme.AccentPrimary;
                using (var br = new SolidBrush(bg))
                using (var pen = new Pen(bdr))
                using (var bar = new SolidBrush(bdr)) {
                    e.Graphics.FillRectangle(br, rc);
                    e.Graphics.DrawRectangle(pen, rc);
                    e.Graphics.FillRectangle(bar, rc.X, rc.Bottom - 1, rc.Width + 1, 2);
                }
                return;
            }
            if (e.Item.Selected || e.Item.Pressed) {
                using (var br = new SolidBrush(e.Item.Pressed ? MetroTheme.SurfaceSelected : MetroTheme.SurfaceHover))
                using (var pen = new Pen(e.Item.Pressed ? MetroTheme.AccentPrimary : MetroTheme.BorderStrong)) {
                    e.Graphics.FillRectangle(br, rc);
                    e.Graphics.DrawRectangle(pen, rc);
                }
                return;
            }
        }

        protected override void OnRenderSplitButtonBackground(ToolStripItemRenderEventArgs e) {
            var rc = new Rectangle(1, 2, Math.Max(1, e.Item.Width - 3), Math.Max(1, e.Item.Height - 5));
            if (e.Item.Selected || e.Item.Pressed) {
                using (var br = new SolidBrush(e.Item.Pressed ? MetroTheme.SurfaceSelected : MetroTheme.SurfaceHover))
                using (var pen = new Pen(e.Item.Pressed ? MetroTheme.AccentPrimary : MetroTheme.BorderStrong)) {
                    e.Graphics.FillRectangle(br, rc);
                    e.Graphics.DrawRectangle(pen, rc);
                }
            }
            if (e.Item is ToolStripSplitButton sb) {
                DrawArrow(new ToolStripArrowRenderEventArgs(
                    e.Graphics, sb, sb.DropDownButtonBounds,
                    (e.Item.Selected || e.Item.Pressed) ? MetroTheme.AccentHover : MetroTheme.TextSecondary,
                    ArrowDirection.Down));
            }
        }

        protected override void OnRenderDropDownButtonBackground(ToolStripItemRenderEventArgs e) {
            var rc = new Rectangle(1, 2, Math.Max(1, e.Item.Width - 3), Math.Max(1, e.Item.Height - 5));
            bool dropOpen = (e.Item is ToolStripDropDownItem ddi) && ddi.DropDown != null && ddi.DropDown.Visible;
            if (e.Item.Selected || e.Item.Pressed || dropOpen) {
                bool active = e.Item.Pressed || dropOpen;
                using (var br = new SolidBrush(active ? MetroTheme.SurfaceSelected : MetroTheme.SurfaceHover))
                using (var pen = new Pen(active ? MetroTheme.AccentPrimary : MetroTheme.BorderStrong)) {
                    e.Graphics.FillRectangle(br, rc);
                    e.Graphics.DrawRectangle(pen, rc);
                }
            }
        }

        protected override void OnRenderMenuItemBackground(ToolStripItemRenderEventArgs e) {
            bool isVisLayer = IsVisibilityLayerItem(e.ToolStrip, e.Item);
            bool isHiddenLayer = isVisLayer && e.Item is ToolStripMenuItem lm && !lm.Checked;

            if (isHiddenLayer && !e.Item.Selected && !e.Item.Pressed) {
                var hrc = new Rectangle(2, 1, Math.Max(1, e.Item.Width - 4), Math.Max(1, e.Item.Height - 2));
                using (var hbg = new SolidBrush(Color.FromArgb(46, 22, 20))) {
                    e.Graphics.FillRectangle(hbg, hrc);
                }
            }

            if (e.Item.Selected || e.Item.Pressed) {
                var rc = new Rectangle(2, 1, Math.Max(1, e.Item.Width - 4), Math.Max(1, e.Item.Height - 2));
                Color bg = e.Item.Pressed ? MetroTheme.SurfaceSelected : MetroTheme.SurfaceHover;
                Color barCol = isHiddenLayer ? MetroTheme.StatusErr : MetroTheme.AccentPrimary;
                using (var br = new SolidBrush(bg))
                using (var bar = new SolidBrush(barCol)) {
                    e.Graphics.FillRectangle(br, rc);
                    e.Graphics.FillRectangle(bar, rc.X, rc.Y, 2, rc.Height);
                }
            }

            if (isHiddenLayer) {
                // Vivid red left bar + red [x] hidden indicator badge in the left icon/check margin
                Rectangle rc = ComputeLayerBadgeRect(e.Item);
                float k = rc.Width / 14.0f;
                float strokeW = Math.Max(1.5f, 1.8f * k);
                var prevSmooth = e.Graphics.SmoothingMode;
                using (var edgeBr = new SolidBrush(MetroTheme.StatusErr))
                using (var fillBr = new SolidBrush(Color.FromArgb(92, 24, 22)))
                using (var bdrPen = new Pen(MetroTheme.StatusErr, 1.1f))
                using (var xPen = new Pen(Color.FromArgb(255, 118, 108), strokeW)) {
                    e.Graphics.FillRectangle(edgeBr, 2, 2, 3, Math.Max(4, e.Item.Height - 4));
                    e.Graphics.SmoothingMode = SmoothingMode.AntiAlias;
                    e.Graphics.FillRectangle(fillBr, rc);
                    e.Graphics.DrawRectangle(bdrPen, rc);
                    float p = 3.4f * k;
                    e.Graphics.DrawLine(xPen, rc.X + p, rc.Y + p, rc.Right - p, rc.Bottom - p);
                    e.Graphics.DrawLine(xPen, rc.Right - p, rc.Y + p, rc.X + p, rc.Bottom - p);
                }
                e.Graphics.SmoothingMode = prevSmooth;
            }
        }

        protected override void OnRenderSeparator(ToolStripSeparatorRenderEventArgs e) {
            if (e.Vertical) {
                int x = e.Item.Width / 2;
                using (var pen = new Pen(MetroTheme.BorderStrong)) {
                    e.Graphics.DrawLine(pen, x, 6, x, e.Item.Height - 7);
                }
            } else {
                int y = e.Item.Height / 2;
                using (var pen = new Pen(MetroTheme.BorderSubtle)) {
                    e.Graphics.DrawLine(pen, 8, y, e.Item.Width - 8, y);
                }
            }
        }

        protected override void OnRenderItemImage(ToolStripItemImageRenderEventArgs e) {
            if (e.Image == null) return;
            if (e.ToolStrip is ToolStripDropDown) {
                base.OnRenderItemImage(e);
                return;
            }
            Rectangle vis = MetroIcons.GetVisibleBounds(e.Image);
            if (vis.Width <= 0 || vis.Height <= 0) {
                base.OnRenderItemImage(e);
                return;
            }
            Rectangle box = e.ImageRectangle;
            int itemH = (e.Item != null && e.Item.Height > 8) ? e.Item.Height : Math.Max(20, box.Height + 6);
            // Match hover/active button frame (y = 2, h = itemH - 5) so every toolbar icon shares one crisp vertical center
            int frameTop = 2;
            int frameH = Math.Max(12, itemH - 5);
            int maxW = Math.Max(12, box.Width);
            int maxH = Math.Max(12, Math.Min(box.Height, frameH - 4));
            float sc = Math.Min(1.0f, Math.Min(maxW / (float)vis.Width, maxH / (float)vis.Height));
            int dw = Math.Max(1, (int)Math.Round(vis.Width * sc));
            int dh = Math.Max(1, (int)Math.Round(vis.Height * sc));
            int dx = box.X + (box.Width - dw) / 2;
            int dy = frameTop + (frameH - dh) / 2;
            Rectangle dst = new Rectangle(dx, dy, dw, dh);

            Graphics g = e.Graphics;
            var prevInterp = g.InterpolationMode;
            var prevSmooth = g.SmoothingMode;
            var prevOffset = g.PixelOffsetMode;
            bool disabled = (e.Item != null && !e.Item.Enabled);
            try {
                if (!disabled && dw == vis.Width && dh == vis.Height) {
                    g.InterpolationMode = InterpolationMode.NearestNeighbor;
                    g.PixelOffsetMode = PixelOffsetMode.None;
                    g.DrawImage(e.Image, dst, vis.X, vis.Y, vis.Width, vis.Height, GraphicsUnit.Pixel);
                } else {
                    g.InterpolationMode = InterpolationMode.HighQualityBicubic;
                    g.SmoothingMode = SmoothingMode.HighQuality;
                    g.PixelOffsetMode = PixelOffsetMode.HighQuality;
                    using (var ia = new ImageAttributes()) {
                        ia.SetWrapMode(WrapMode.TileFlipXY);
                        if (disabled) {
                            var cm = new ColorMatrix { Matrix33 = 0.40f };
                            ia.SetColorMatrix(cm, ColorMatrixFlag.Default, ColorAdjustType.Bitmap);
                        }
                        g.DrawImage(e.Image, dst, vis.X, vis.Y, vis.Width, vis.Height, GraphicsUnit.Pixel, ia);
                    }
                }
            } finally {
                g.InterpolationMode = prevInterp;
                g.SmoothingMode = prevSmooth;
                g.PixelOffsetMode = prevOffset;
            }
        }

        protected override void OnRenderItemText(ToolStripItemTextRenderEventArgs e) {
            if (!e.Item.Enabled) {
                e.TextColor = MetroTheme.TextDisabled;
            } else if (IsVisibilityLayerItem(e.ToolStrip, e.Item) && e.Item is ToolStripMenuItem layerMi && !layerMi.Checked) {
                e.TextColor = Color.FromArgb(224, 134, 126);
            } else if (e.Item is ToolStripButton btn && btn.Checked) {
                e.TextColor = (IsMcpBadge(btn) && btn.ForeColor == MetroTheme.StatusMcp)
                    ? MetroTheme.StatusMcp
                    : MetroTheme.AccentHover;
            } else if (e.TextColor == SystemColors.ControlText || e.TextColor == Color.Black) {
                e.TextColor = MetroTheme.TextPrimary;
            }
            base.OnRenderItemText(e);
        }

        protected override void OnRenderArrow(ToolStripArrowRenderEventArgs e) {
            e.ArrowColor = e.Item.Enabled ? MetroTheme.TextSecondary : MetroTheme.TextDisabled;
            base.OnRenderArrow(e);
        }
    }
}
