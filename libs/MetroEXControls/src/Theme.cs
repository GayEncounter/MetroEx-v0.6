using System;
using System.Drawing;
using System.Runtime.CompilerServices;
using System.Windows.Forms;

namespace MetroEXControls {
    public static class MetroTheme {
        // Metro 2033 Redux Tactical Dark Palette (warm tunnel charcoal / oiled gunmetal / burnt amber / Nixie phosphor)
        public static readonly Color SurfaceBase       = Color.FromArgb(17, 16, 14);   // #11100E
        public static readonly Color SurfacePanel      = Color.FromArgb(25, 23, 20);   // #191714
        public static readonly Color SurfaceElevated   = Color.FromArgb(35, 32, 27);   // #23201B
        public static readonly Color SurfaceInput      = Color.FromArgb(14, 13, 11);   // #0E0D0B
        public static readonly Color SurfaceDisabled   = Color.FromArgb(27, 25, 22);   // #1B1916
        public static readonly Color SurfaceHover      = Color.FromArgb(47, 41, 34);   // #2F2922
        public static readonly Color SurfaceSelected   = Color.FromArgb(61, 42, 29);   // #3D2A1D (Metro notepad active umber)
        public static readonly Color SurfaceStatusOk   = Color.FromArgb(26, 43, 24);   // #1A2B18 (Nixie phosphor backing)
        public static readonly Color SurfaceStatusWarn = Color.FromArgb(51, 37, 20);   // #332514 (Warm amber alert backing)
        public static readonly Color BorderSubtle      = Color.FromArgb(51, 46, 39);   // #332E27
        public static readonly Color BorderDisabled    = Color.FromArgb(64, 58, 50);   // #403A32
        public static readonly Color BorderStrong      = Color.FromArgb(84, 75, 64);   // #544B40

        public static readonly Color TextPrimary       = Color.FromArgb(239, 234, 224); // #EFEAE0 (Military bone off-white, 14.9:1 on SurfacePanel)
        public static readonly Color TextSecondary     = Color.FromArgb(180, 171, 160); // #B4ABA0 (7.9:1 on SurfacePanel)
        public static readonly Color TextDisabled      = Color.FromArgb(166, 157, 145); // #A69D91 (6.5:1 WCAG on SurfaceDisabled)
        public static readonly Color TextMuted         = Color.FromArgb(140, 131, 120); // #8C8378 (4.8:1 WCAG on SurfacePanel)

        public static readonly Color AccentPrimary     = Color.FromArgb(226, 124, 39);  // #E27C27 (Burnt amber / rust orange, 6.3:1 with dark text)
        public static readonly Color AccentHover       = Color.FromArgb(242, 155, 56);  // #F29B38 (MGR warm gold, 6.0:1 on SurfaceSelected)
        public static readonly Color AccentPressed     = Color.FromArgb(184, 86, 20);   // #B85614
        public static readonly Color AccentSteel       = Color.FromArgb(108, 149, 173); // #6C95AD (Metro settings steel-slate)

        public static readonly Color StatusOk          = Color.FromArgb(94, 196, 82);   // #5EC452 (Artyom watch phosphor green)
        public static readonly Color StatusWarn        = Color.FromArgb(232, 168, 56);  // #E8A838 (Filter warning amber)
        public static readonly Color StatusErr         = Color.FromArgb(224, 90, 82);   // #E05A52 (Radiation / error red)
        public static readonly Color StatusMcp         = Color.FromArgb(99, 209, 86);   // #63D156 (Active MCP watch LED)

        public static float UiScale { get; private set; } = 1.0f;
        public static int UiScalePct { get; private set; } = 100;

        public static Font FontUi             { get; private set; } = new Font("Segoe UI", 9.0f, FontStyle.Regular);
        public static Font FontUiSemiBold     { get; private set; } = new Font("Segoe UI Semibold", 9.0f, FontStyle.Regular);
        public static Font FontDisplay        { get; private set; } = CreateDisplayFont(14.5f, "Segoe UI", 13.5f, FontStyle.Bold);
        public static Font FontDisplaySmall   { get; private set; } = CreateDisplayFont(10.5f, "Segoe UI", 9.5f, FontStyle.Bold);
        public static Font FontSectionHdr     { get; private set; } = CreateDisplayFont(8.75f, "Segoe UI", 8.0f, FontStyle.Bold);
        public static Font FontMono           { get; private set; } = new Font("Consolas", 8.5f, FontStyle.Regular);

        public static int S(int basePx) {
            return Math.Max(1, (int)Math.Round(basePx * UiScale));
        }

        public static float SF(float basePt) {
            return Math.Max(5.25f, Math.Min(22.0f, basePt * UiScale));
        }

        public static int NormalizeUiScalePct(int scalePct) {
            if (scalePct < 50) scalePct = 50;
            if (scalePct > 150) scalePct = 150;
            int snapped = ((scalePct + 12) / 25) * 25;
            if (snapped < 50) snapped = 50;
            if (snapped > 150) snapped = 150;
            return snapped;
        }

        public static void SetUiScale(int scalePct) {
            int norm = NormalizeUiScalePct(scalePct);
            if (norm == UiScalePct) return;
            UiScalePct = norm;
            UiScale = norm / 100.0f;
            FontUi           = new Font("Segoe UI", SF(9.0f), FontStyle.Regular);
            FontUiSemiBold   = new Font("Segoe UI Semibold", SF(9.0f), FontStyle.Regular);
            FontDisplay      = CreateDisplayFont(SF(14.5f), "Segoe UI", SF(13.5f), FontStyle.Bold);
            FontDisplaySmall = CreateDisplayFont(SF(10.5f), "Segoe UI", SF(9.5f), FontStyle.Bold);
            FontSectionHdr   = CreateDisplayFont(SF(8.75f), "Segoe UI", SF(8.0f), FontStyle.Bold);
            FontMono         = new Font("Consolas", SF(8.5f), FontStyle.Regular);
        }

        private static Font CreateDisplayFont(float size, string fallbackFamily, float fallbackSize, FontStyle fallbackStyle) {
            try {
                var f = new Font("Bahnschrift SemiBold Condensed", size, FontStyle.Regular);
                if (string.Equals(f.Name, "Bahnschrift SemiBold Condensed", StringComparison.OrdinalIgnoreCase) ||
                    f.Name.StartsWith("Bahnschrift", StringComparison.OrdinalIgnoreCase)) {
                    return f;
                }
                f.Dispose();
            } catch {
            }
            return new Font(fallbackFamily, fallbackSize, fallbackStyle);
        }

        private static DarkToolStripRenderer _renderer;
        public static ToolStripRenderer ToolStripRenderer => _renderer ?? (_renderer = new DarkToolStripRenderer());

        public static void Apply(Control root) {
            if (root == null) return;

            if (root is Form form) {
                form.BackColor = SurfaceBase;
                form.ForeColor = TextPrimary;
                form.Font = FontUi;
                DarkTitleBar.ApplyToForm(form);
            }

            ApplyControl(root);

            foreach (Control child in root.Controls) {
                Apply(child);
            }
        }

        public static void StyleMenuStrip(ToolStrip strip) {
            if (strip == null) return;
            strip.Renderer = ToolStripRenderer;
            strip.BackColor = SurfacePanel;
            strip.ForeColor = TextPrimary;
            foreach (ToolStripItem item in strip.Items) {
                StyleToolStripItem(item);
            }
        }

        public static void StyleContextMenu(ContextMenuStrip menu) {
            if (menu == null) return;
            menu.Renderer = ToolStripRenderer;
            menu.BackColor = SurfaceElevated;
            menu.ForeColor = TextPrimary;
            menu.ShowImageMargin = false;
            foreach (ToolStripItem item in menu.Items) {
                StyleToolStripItem(item);
            }
        }

        private static void StyleToolStripItem(ToolStripItem item) {
            item.ForeColor = TextPrimary;
            if (item is ToolStripDropDownItem dd) {
                dd.DropDown.BackColor = SurfaceElevated;
                dd.DropDown.ForeColor = TextPrimary;
                foreach (ToolStripItem sub in dd.DropDownItems) {
                    StyleToolStripItem(sub);
                }
            }
        }

        private static readonly ConditionalWeakTable<Button, object> _darkDisabledButtons =
            new ConditionalWeakTable<Button, object>();
        private static readonly ConditionalWeakTable<CheckBox, object> _darkDisabledCheckBoxes =
            new ConditionalWeakTable<CheckBox, object>();

        /// <summary>
        /// Ensures WinForms CheckBoxes remain clearly readable (WCAG >= 5.5:1) in dark theme when Enabled == false.
        /// Safe to call repeatedly; attaches Paint handler at most once per CheckBox instance.
        /// </summary>
        public static void EnableDarkDisabledCheckBox(CheckBox chk) {
            if (chk == null) return;
            if (_darkDisabledCheckBoxes.TryGetValue(chk, out _)) return;
            _darkDisabledCheckBoxes.Add(chk, new object());
            chk.Paint += OnCheckBoxPaintDarkDisabled;
        }

        private static void OnCheckBoxPaintDarkDisabled(object sender, PaintEventArgs e) {
            CheckBox chk = sender as CheckBox;
            if (chk == null || chk.Enabled) return;

            Rectangle rc = chk.ClientRectangle;
            Color bg = SurfacePanel;
            if (chk.BackColor != Color.Transparent && chk.BackColor != Color.Empty) {
                bg = chk.BackColor;
            } else if (chk.Parent != null && chk.Parent.BackColor != Color.Transparent && chk.Parent.BackColor != Color.Empty) {
                bg = chk.Parent.BackColor;
            }
            using (var bgBrush = new SolidBrush(bg)) {
                e.Graphics.FillRectangle(bgBrush, rc);
            }

            int boxSize = 13;
            int boxX = chk.Padding.Left;
            int boxY = Math.Max(1, (rc.Height - boxSize) / 2);
            Rectangle boxRc = new Rectangle(boxX, boxY, boxSize, boxSize);
            using (var boxFill = new SolidBrush(SurfaceDisabled))
            using (var boxBorder = new Pen(BorderDisabled, 1f)) {
                e.Graphics.FillRectangle(boxFill, boxRc);
                e.Graphics.DrawRectangle(boxBorder, boxRc.X, boxRc.Y, boxRc.Width - 1, boxRc.Height - 1);
            }

            if (chk.Checked) {
                using (var checkPen = new Pen(TextDisabled, 1.8f)) {
                    e.Graphics.DrawLine(checkPen, boxX + 3, boxY + 6, boxX + 5, boxY + 9);
                    e.Graphics.DrawLine(checkPen, boxX + 5, boxY + 9, boxX + 10, boxY + 3);
                }
            }

            if (!string.IsNullOrEmpty(chk.Text)) {
                Rectangle textRc = new Rectangle(
                    boxX + boxSize + 4,
                    0,
                    Math.Max(1, rc.Width - (boxX + boxSize + 4)),
                    rc.Height);
                TextFormatFlags flags = TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.WordBreak | TextFormatFlags.NoPrefix;
                TextRenderer.DrawText(e.Graphics, chk.Text, chk.Font, textRc, TextDisabled, flags);
            }
        }

        /// <summary>
        /// Ensures WinForms FlatStyle.Flat buttons remain clearly readable in dark theme when Enabled == false
        /// instead of falling back to Windows ControlPaint.DrawStringDisabled (near-black text on dark fill).
        /// Safe to call repeatedly; attaches Paint handler at most once per Button instance.
        /// </summary>
        public static void EnableDarkDisabledButton(Button btn) {
            if (btn == null) return;
            if (_darkDisabledButtons.TryGetValue(btn, out _)) return;
            _darkDisabledButtons.Add(btn, new object());
            btn.Paint += OnButtonPaintDarkDisabled;
        }

        private static void OnButtonPaintDarkDisabled(object sender, PaintEventArgs e) {
            Button btn = sender as Button;
            if (btn == null || btn.Enabled) return;
            if (MetroChrome.IsCenteredIconButton(btn)) return;

            Rectangle rc = btn.ClientRectangle;
            using (var bgBrush = new SolidBrush(SurfaceDisabled)) {
                e.Graphics.FillRectangle(bgBrush, rc);
            }
            if (btn.FlatAppearance.BorderSize > 0) {
                using (var pen = new Pen(BorderDisabled, 1f)) {
                    e.Graphics.DrawRectangle(pen, 0, 0, Math.Max(0, rc.Width - 1), Math.Max(0, rc.Height - 1));
                }
            }

            Image img = btn.Image;
            bool hasText = !string.IsNullOrEmpty(btn.Text);
            int textOffsetLeft = 0;

            if (img != null) {
                if (!hasText) {
                    int ix = rc.X + (rc.Width - img.Width) / 2;
                    int iy = rc.Y + (rc.Height - img.Height) / 2;
                    e.Graphics.DrawImage(img, new Rectangle(ix, iy, img.Width, img.Height));
                } else {
                    int ix = rc.X + btn.Padding.Left + 3;
                    int iy = rc.Y + (rc.Height - img.Height) / 2;
                    e.Graphics.DrawImage(img, new Rectangle(ix, iy, img.Width, img.Height));
                    textOffsetLeft = img.Width + 5;
                }
            }

            if (hasText) {
                TextFormatFlags flags = TextFormatFlags.SingleLine | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix;
                ContentAlignment align = btn.TextAlign;
                if (img != null && btn.TextImageRelation == TextImageRelation.ImageBeforeText) {
                    flags |= TextFormatFlags.Left;
                } else if (align == ContentAlignment.TopLeft || align == ContentAlignment.MiddleLeft || align == ContentAlignment.BottomLeft) {
                    flags |= TextFormatFlags.Left;
                } else if (align == ContentAlignment.TopRight || align == ContentAlignment.MiddleRight || align == ContentAlignment.BottomRight) {
                    flags |= TextFormatFlags.Right;
                } else {
                    flags |= TextFormatFlags.HorizontalCenter;
                }

                if (align == ContentAlignment.TopLeft || align == ContentAlignment.TopCenter || align == ContentAlignment.TopRight) {
                    flags |= TextFormatFlags.Top;
                } else if (align == ContentAlignment.BottomLeft || align == ContentAlignment.BottomCenter || align == ContentAlignment.BottomRight) {
                    flags |= TextFormatFlags.Bottom;
                } else {
                    flags |= TextFormatFlags.VerticalCenter;
                }

                int leftPad = btn.Padding.Left + 2 + textOffsetLeft;
                Rectangle textRc = new Rectangle(
                    rc.X + leftPad,
                    rc.Y + btn.Padding.Top,
                    Math.Max(1, rc.Width - leftPad - btn.Padding.Right - 2),
                    Math.Max(1, rc.Height - btn.Padding.Vertical));
                TextRenderer.DrawText(e.Graphics, btn.Text, btn.Font, textRc, TextDisabled, flags);
            }
        }

        public static void StyleAccentButton(Button btn) {
            if (btn == null) return;
            btn.FlatStyle = FlatStyle.Flat;
            btn.BackColor = AccentPrimary;
            btn.ForeColor = Color.FromArgb(20, 18, 15);
            btn.Font = FontUiSemiBold;
            btn.FlatAppearance.BorderSize = 0;
            btn.FlatAppearance.MouseOverBackColor = AccentHover;
            btn.FlatAppearance.MouseDownBackColor = AccentPressed;
            btn.Cursor = Cursors.Hand;
            EnableDarkDisabledButton(btn);
        }

        public static void StyleSecondaryButton(Button btn) {
            if (btn == null) return;
            btn.FlatStyle = FlatStyle.Flat;
            btn.BackColor = SurfaceElevated;
            btn.ForeColor = TextPrimary;
            btn.FlatAppearance.BorderSize = 1;
            btn.FlatAppearance.BorderColor = BorderStrong;
            btn.FlatAppearance.MouseOverBackColor = SurfaceHover;
            btn.FlatAppearance.MouseDownBackColor = SurfaceSelected;
            btn.Cursor = Cursors.Hand;
            EnableDarkDisabledButton(btn);
        }

        private static void ApplyControl(Control c) {
            if (c is ToolStrip ts) {
                StyleMenuStrip(ts);
                if (ts is StatusStrip) {
                    ts.BackColor = SurfaceBase;
                }
            } else if (c is Button btn) {
                string tag = btn.Tag as string;
                if (string.Equals(tag, "accent", StringComparison.OrdinalIgnoreCase)) {
                    StyleAccentButton(btn);
                } else if (string.Equals(tag, "icon_ghost", StringComparison.OrdinalIgnoreCase)) {
                    btn.FlatStyle = FlatStyle.Flat;
                    btn.BackColor = SurfaceInput;
                    btn.ForeColor = TextSecondary;
                    btn.FlatAppearance.BorderSize = 0;
                    btn.FlatAppearance.MouseOverBackColor = SurfaceHover;
                    btn.FlatAppearance.MouseDownBackColor = SurfaceSelected;
                    btn.Cursor = Cursors.Hand;
                    EnableDarkDisabledButton(btn);
                } else {
                    StyleSecondaryButton(btn);
                }
            } else if (c is TextBox tb) {
                tb.BackColor = SurfaceInput;
                tb.ForeColor = TextPrimary;
                tb.BorderStyle = string.Equals(tb.Tag as string, "borderless", StringComparison.OrdinalIgnoreCase)
                    ? BorderStyle.None
                    : BorderStyle.FixedSingle;
                DarkTitleBar.ApplyDarkExplorerTheme(tb);
            } else if (c is RichTextBox rtb) {
                rtb.BackColor = SurfaceInput;
                rtb.ForeColor = TextPrimary;
                rtb.BorderStyle = BorderStyle.None;
                DarkTitleBar.ApplyDarkExplorerTheme(rtb);
            } else if (c is TreeView tv) {
                tv.BackColor = SurfaceInput;
                tv.ForeColor = TextPrimary;
                tv.LineColor = BorderSubtle;
                tv.BorderStyle = BorderStyle.None;
                tv.FullRowSelect = true;
                tv.ItemHeight = 20;
                tv.Indent = 14;
                DarkTitleBar.ApplyDarkExplorerTheme(tv);
            } else if (c is ListView lv) {
                lv.BackColor = SurfaceInput;
                lv.ForeColor = TextPrimary;
                lv.BorderStyle = BorderStyle.None;
                DarkTitleBar.ApplyDarkExplorerTheme(lv);
                MetroChrome.EnableDarkListViewHeaders(lv);
            } else if (c is ListBox lb) {
                lb.BackColor = SurfaceInput;
                lb.ForeColor = TextPrimary;
                lb.BorderStyle = BorderStyle.FixedSingle;
                DarkTitleBar.ApplyDarkExplorerTheme(lb);
            } else if (c is ComboBox cb) {
                cb.BackColor = SurfaceElevated;
                cb.ForeColor = TextPrimary;
                cb.FlatStyle = FlatStyle.Flat;
            } else if (c is PropertyGrid pg) {
                pg.BackColor = SurfacePanel;
                pg.ViewBackColor = SurfaceInput;
                pg.ViewForeColor = TextPrimary;
                pg.ViewBorderColor = BorderSubtle;
                pg.LineColor = BorderSubtle;
                pg.CategoryForeColor = AccentPrimary;
                pg.CategorySplitterColor = BorderSubtle;
                pg.HelpBackColor = SurfacePanel;
                pg.HelpForeColor = TextSecondary;
                pg.HelpBorderColor = BorderSubtle;
                pg.CommandsBackColor = SurfacePanel;
                pg.CommandsForeColor = TextPrimary;
            } else if (c is GroupBox gb) {
                gb.BackColor = SurfacePanel;
                gb.ForeColor = TextSecondary;
                MetroChrome.EnableDarkGroupBox(gb);
            } else if (c is TabControl tc) {
                tc.BackColor = SurfacePanel;
                tc.ForeColor = TextPrimary;
            } else if (c is TabPage tp) {
                tp.BackColor = SurfacePanel;
                tp.ForeColor = TextPrimary;
            } else if (c is SplitContainer sc) {
                sc.BackColor = BorderSubtle;
                sc.Panel1.BackColor = SurfacePanel;
                sc.Panel2.BackColor = SurfaceBase;
            } else if (c is CheckBox chk) {
                chk.ForeColor = TextPrimary;
                chk.BackColor = Color.Transparent;
                EnableDarkDisabledCheckBox(chk);
            } else if (c is RadioButton rb) {
                rb.ForeColor = TextPrimary;
                rb.BackColor = Color.Transparent;
            } else if (c is LinkLabel ll) {
                ll.BackColor = Color.Transparent;
                ll.ForeColor = TextPrimary;
                ll.LinkColor = AccentHover;
                ll.ActiveLinkColor = TextPrimary;
                ll.VisitedLinkColor = AccentHover;
                ll.DisabledLinkColor = TextDisabled;
                ll.LinkBehavior = LinkBehavior.HoverUnderline;
            } else if (c is Label lbl) {
                string ltag = lbl.Tag as string;
                if (string.Equals(ltag, "muted", StringComparison.OrdinalIgnoreCase)) {
                    lbl.ForeColor = TextSecondary;
                } else if (string.Equals(ltag, "section", StringComparison.OrdinalIgnoreCase)) {
                    lbl.ForeColor = TextSecondary;
                    lbl.Font = FontSectionHdr;
                } else if (string.Equals(ltag, "display", StringComparison.OrdinalIgnoreCase)) {
                    lbl.ForeColor = AccentPrimary;
                    lbl.Font = FontDisplay;
                } else if (string.Equals(ltag, "display_sm", StringComparison.OrdinalIgnoreCase)) {
                    lbl.ForeColor = TextPrimary;
                    lbl.Font = FontDisplaySmall;
                } else if (string.Equals(ltag, "accent", StringComparison.OrdinalIgnoreCase)) {
                    lbl.ForeColor = AccentPrimary;
                } else {
                    lbl.ForeColor = TextPrimary;
                }
            } else if (c is TableLayoutPanel || c is Panel || c is UserControl) {
                if (c.GetType().Name != "RenderPanel" && c.GetType().Name != "ImagePanel") {
                    string ptag = c.Tag as string;
                    if (string.Equals(ptag, "elevated", StringComparison.OrdinalIgnoreCase)) {
                        c.BackColor = SurfaceElevated;
                    } else if (string.Equals(ptag, "base", StringComparison.OrdinalIgnoreCase)) {
                        c.BackColor = SurfaceBase;
                    } else if (string.Equals(ptag, "panel", StringComparison.OrdinalIgnoreCase)) {
                        c.BackColor = SurfacePanel;
                    } else if (string.Equals(ptag, "header", StringComparison.OrdinalIgnoreCase)) {
                        c.BackColor = SurfaceBase;
                        MetroChrome.EnableTacticalHeaderStrip(c);
                    } else if (string.Equals(ptag, "card", StringComparison.OrdinalIgnoreCase)) {
                        c.BackColor = SurfaceElevated;
                        MetroChrome.EnableTacticalCard(c);
                    } else if (string.Equals(ptag, "tile", StringComparison.OrdinalIgnoreCase)) {
                        c.BackColor = SurfaceBase;
                        MetroChrome.EnableTacticalTile(c);
                    } else if (c.BackColor == SystemColors.Control || c.BackColor == Color.Empty || c.BackColor == Color.White) {
                        c.BackColor = SurfacePanel;
                    }
                    c.ForeColor = TextPrimary;
                }
            }
        }
    }
}
