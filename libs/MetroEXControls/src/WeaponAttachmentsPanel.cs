using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.IO;
using System.Windows.Forms;

namespace MetroEXControls {
    public enum ModuleContextKind {
        None = 0,
        Weapon = 1,
        HumanCharacter = 2,
        MutantCharacter = 3,
        Combined = 4
    }

    public enum ModuleIconGroup {
        Weapon = 0,
        HumanArmor = 1,
        MutantArmor = 2
    }

    public sealed class WeaponAttachSubVariant {
        public string OptionId;
        public string DisplayLabel;
        public string ModelVfsPath;
        public string AnchorName;
        public bool AutoRecommended;

        public override string ToString() {
            return DisplayLabel ?? OptionId ?? string.Empty;
        }
    }

    public sealed class WeaponAttachItemEntry {
        public string Id;
        public int CategoryId;
        public string CategoryLabel;
        public string DisplayName;
        public string LocatorHint;
        public string ModelVfsPath;
        public string AnchorName;
        public bool Enabled;
        public bool AutoRecommended;
        public bool ExclusiveInCategory;
        public ModuleIconGroup IconGroup;
        public ModuleIconKind IconKind;
        public bool SupportsGasmaskGlass;
        public bool IsStandaloneReadOnly;
        public string ActiveVariantId;
        public List<WeaponAttachSubVariant> SubVariants;
    }

    /// <summary>
    /// Interactive dark-studio Inspector tab ("Meshes / Workbench") for viewing and toggling
    /// HUD weapon attachments, dynamic human NPC armor/helmets/gear, and armored mutant carapaces.
    /// Features:
    /// - Unified 30-subgroup Metro stencil icon palette (+ 19 weapon silhouettes from ui_attachments.1024c)
    /// - Rich 2-line cards: game display name + full VFS path with independent LMB copy zones (Path+Model vs Model)
    ///   and dark-studio non-activating MetroCopyToast confirmation pop-up
    /// - Consolidated gasmask card with inline collapsible configuration drawer (Mask Type + Visor Glass state)
    /// </summary>
    public class WeaponAttachmentsPanel : UserControl {
        private enum CopyHoverZone {
            None = 0,
            Dir = 1,
            File = 2
        }

        private sealed class MetroWorkbenchCardCheckBox : CheckBox {
            public string OptionId;
            public string DisplayLabel;
            public string ModelVfsPath;
            public string AnchorName;
            public string FallbackTooltip;
            public bool AutoRecommended;
            public bool IsStandaloneReadOnly;
            public bool AttachedDrawerBelow;
            public ModuleIconGroup IconGroup;
            public ModuleIconKind IconKind;
            public Font TitleFontNormal;
            public Font TitleFontBold;
            public Font PrefixFont;
            public Font PathFont;
            public Font PathFontBold;
            public Font BadgeFont;

            public Action<MetroWorkbenchCardCheckBox, bool, Point> CopyRequested;
            public Action<MetroWorkbenchCardCheckBox, string> TooltipUpdateRequested;
            public Action<MetroWorkbenchCardCheckBox> TooltipCancelRequested;

            private bool mHovered;
            private CopyHoverZone mHoverZone = CopyHoverZone.None;
            private CopyHoverZone mMouseDownZone = CopyHoverZone.None;
            private CopyHoverZone mPendingCopyZone = CopyHoverZone.None;
            private Point mPendingCopyScreenPt;
            private Rectangle mDirHitRect = Rectangle.Empty;
            private Rectangle mFileHitRect = Rectangle.Empty;

            public MetroWorkbenchCardCheckBox() {
                SetStyle(ControlStyles.UserPaint | ControlStyles.AllPaintingInWmPaint | ControlStyles.OptimizedDoubleBuffer | ControlStyles.ResizeRedraw, true);
                AutoSize = false;
                AutoCheck = false;
                Cursor = Cursors.Hand;
                TabStop = true;
            }

            public bool HasModelPath {
                get { return !string.IsNullOrEmpty(ModelVfsPath); }
            }

            public string GetCopyText(bool fullPath) {
                if (string.IsNullOrEmpty(ModelVfsPath)) return string.Empty;
                if (fullPath) return ModelVfsPath;
                int slash = ModelVfsPath.LastIndexOfAny(new[] { '\\', '/' });
                return (slash >= 0 && slash + 1 < ModelVfsPath.Length)
                    ? ModelVfsPath.Substring(slash + 1)
                    : ModelVfsPath;
            }

            private CopyHoverZone HitTestCopyZone(Point pt) {
                if (!HasModelPath) return CopyHoverZone.None;
                if (!mFileHitRect.IsEmpty && mFileHitRect.Contains(pt)) return CopyHoverZone.File;
                if (!mDirHitRect.IsEmpty && mDirHitRect.Contains(pt)) return CopyHoverZone.Dir;
                return CopyHoverZone.None;
            }

            private string BuildTooltipForZone(CopyHoverZone zone) {
                if (HasModelPath) {
                    string fn = GetCopyText(false);
                    if (zone == CopyHoverZone.Dir) {
                        return UiStrings.T(
                            "LMB — copy full VFS path + model:\n" + ModelVfsPath,
                            "ЛКМ — скопировать полный путь и модель:\n" + ModelVfsPath);
                    }
                    if (zone == CopyHoverZone.File) {
                        return UiStrings.T(
                            "LMB — copy model filename only:\n" + fn,
                            "ЛКМ — скопировать только имя модели:\n" + fn);
                    }
                    string tip = string.Empty;
                    if (!string.IsNullOrEmpty(AnchorName)) {
                        tip = UiStrings.T("Anchor: ", "Кость / локатор: ") + AnchorName + "\n";
                    }
                    tip += UiStrings.T("Model: ", "Модель: ") + ModelVfsPath + "\n";
                    tip += UiStrings.T(
                        "Click path = copy full path • Click filename = copy filename • Click card = toggle",
                        "ЛКМ по пути — копировать путь • ЛКМ по имени — копировать имя • ЛКМ по карточке — вкл/выкл");
                    return tip;
                }
                return FallbackTooltip ?? string.Empty;
            }

            protected override void OnMouseEnter(EventArgs e) {
                base.OnMouseEnter(e);
                mHovered = true;
                mHoverZone = HitTestCopyZone(this.PointToClient(Cursor.Position));
                TooltipUpdateRequested?.Invoke(this, BuildTooltipForZone(mHoverZone));
                Invalidate();
            }

            protected override void OnMouseMove(MouseEventArgs mevent) {
                base.OnMouseMove(mevent);
                CopyHoverZone nextZone = HitTestCopyZone(mevent.Location);
                if (nextZone != mHoverZone) {
                    mHoverZone = nextZone;
                    TooltipUpdateRequested?.Invoke(this, BuildTooltipForZone(mHoverZone));
                    Invalidate();
                }
            }

            protected override void OnMouseLeave(EventArgs e) {
                base.OnMouseLeave(e);
                mHovered = false;
                mHoverZone = CopyHoverZone.None;
                mMouseDownZone = CopyHoverZone.None;
                TooltipCancelRequested?.Invoke(this);
                Invalidate();
            }

            protected override void OnMouseDown(MouseEventArgs mevent) {
                TooltipCancelRequested?.Invoke(this);
                mPendingCopyZone = CopyHoverZone.None;
                if (mevent.Button == MouseButtons.Left) {
                    mMouseDownZone = HitTestCopyZone(mevent.Location);
                } else {
                    mMouseDownZone = CopyHoverZone.None;
                }
                base.OnMouseDown(mevent);
            }

            protected override void OnMouseUp(MouseEventArgs mevent) {
                if (mevent.Button == MouseButtons.Left && mMouseDownZone != CopyHoverZone.None) {
                    CopyHoverZone upZone = HitTestCopyZone(mevent.Location);
                    if (upZone == mMouseDownZone) {
                        mPendingCopyZone = upZone;
                        mPendingCopyScreenPt = this.PointToScreen(mevent.Location);
                    }
                }
                mMouseDownZone = CopyHoverZone.None;
                base.OnMouseUp(mevent);
            }

            protected override void OnClick(EventArgs e) {
                if (mPendingCopyZone != CopyHoverZone.None) {
                    CopyHoverZone zone = mPendingCopyZone;
                    Point scrPt = mPendingCopyScreenPt;
                    mPendingCopyZone = CopyHoverZone.None;
                    CopyRequested?.Invoke(this, zone == CopyHoverZone.Dir, scrPt);
                    return;
                }
                if (!IsStandaloneReadOnly) {
                    this.Checked = !this.Checked;
                }
                base.OnClick(e);
            }

            protected override void OnCheckedChanged(EventArgs e) {
                base.OnCheckedChanged(e);
                Invalidate();
            }

            private static void SplitVfsPath(string fullPath, out string dirWithSlash, out string fileName) {
                if (string.IsNullOrEmpty(fullPath)) {
                    dirWithSlash = string.Empty;
                    fileName = string.Empty;
                    return;
                }
                int idx = fullPath.LastIndexOfAny(new[] { '\\', '/' });
                if (idx >= 0 && idx + 1 < fullPath.Length) {
                    dirWithSlash = fullPath.Substring(0, idx + 1);
                    fileName = fullPath.Substring(idx + 1);
                } else {
                    dirWithSlash = string.Empty;
                    fileName = fullPath;
                }
            }

            private static string FitDirectoryToWidth(Graphics g, Font f, string dirWithSlash, int maxWidth) {
                if (string.IsNullOrEmpty(dirWithSlash) || maxWidth <= 10) return string.Empty;
                const TextFormatFlags measFlags = TextFormatFlags.SingleLine | TextFormatFlags.NoPadding | TextFormatFlags.NoPrefix;
                if (TextRenderer.MeasureText(g, dirWithSlash, f, new Size(4096, 64), measFlags).Width <= maxWidth) {
                    return dirWithSlash;
                }

                // Middle-ellipsize cleanly by directory segments so beginning + parent folder stay recognizable
                string trimmed = dirWithSlash.TrimEnd('\\', '/');
                string[] segs = trimmed.Split(new[] { '\\', '/' }, StringSplitOptions.RemoveEmptyEntries);
                if (segs.Length >= 3) {
                    string last = segs[segs.Length - 1];
                    string[] candidates = {
                        segs[0] + "\\" + segs[1] + "\\...\\" + last + "\\",
                        segs[0] + "\\...\\" + last + "\\",
                        "...\\" + last + "\\",
                        "...\\"
                    };
                    for (int i = 0; i < candidates.Length; ++i) {
                        if (TextRenderer.MeasureText(g, candidates[i], f, new Size(4096, 64), measFlags).Width <= maxWidth) {
                            return candidates[i];
                        }
                    }
                } else if (segs.Length >= 1) {
                    string c1 = "...\\" + segs[segs.Length - 1] + "\\";
                    if (TextRenderer.MeasureText(g, c1, f, new Size(4096, 64), measFlags).Width <= maxWidth) {
                        return c1;
                    }
                    if (TextRenderer.MeasureText(g, "...\\", f, new Size(4096, 64), measFlags).Width <= maxWidth) {
                        return "...\\";
                    }
                }
                return string.Empty;
            }

            protected override void OnPaint(PaintEventArgs pevent) {
                Graphics g = pevent.Graphics;
                int w = ClientSize.Width;
                int h = ClientSize.Height;
                if (w < 20 || h < 16) return;

                bool chk = Checked;
                bool bodyHovered = mHovered && (mHoverZone == CopyHoverZone.None);
                Color bg = chk
                    ? (bodyHovered ? Color.FromArgb(54, 38, 24) : Color.FromArgb(44, 31, 20))
                    : (bodyHovered ? Color.FromArgb(32, 28, 25) : Color.FromArgb(24, 21, 19));
                Color bdr = chk
                    ? MetroTheme.AccentPrimary
                    : (mHovered ? MetroTheme.BorderStrong : Color.FromArgb(56, 48, 42));

                using (var bgBr = new SolidBrush(bg))
                using (var bdPen = new Pen(bdr)) {
                    g.FillRectangle(bgBr, 0, 0, w, h);
                    g.DrawRectangle(bdPen, 0, 0, w - 1, h - 1);
                }

                if (chk) {
                    using (var accBr = new SolidBrush(MetroTheme.AccentPrimary)) {
                        g.FillRectangle(accBr, 0, 0, 3, h);
                    }
                }

                // Recessed square icon bay centered vertically
                bool twoLine = HasModelPath;
                int baySz = twoLine
                    ? Math.Max(26, Math.Min(48, h - Math.Max(12, MetroTheme.S(14))))
                    : Math.Max(22, Math.Min(42, h - 8));
                int bayX = Math.Max(8, MetroTheme.S(9));
                int bayY = (h - baySz) / 2;
                Rectangle bayRc = new Rectangle(bayX, bayY, baySz, baySz);
                Color bayBg = chk ? Color.FromArgb(28, 21, 15) : Color.FromArgb(19, 17, 15);
                Color bayBd = chk ? Color.FromArgb(130, 80, 34) : Color.FromArgb(52, 45, 40);
                using (var bayBr = new SolidBrush(bayBg))
                using (var bayPen = new Pen(bayBd)) {
                    g.FillRectangle(bayBr, bayRc);
                    g.DrawRectangle(bayPen, bayRc.X, bayRc.Y, bayRc.Width - 1, bayRc.Height - 1);
                }

                // Unified V3 30-subgroup Metro stencil icon (already optically dead-centered inside icSz x icSz!)
                int icSz = Math.Max(16, baySz - 4);
                Color icCol = chk ? MetroTheme.AccentHover : Color.FromArgb(204, 196, 186);
                Image modImg = MetroIcons.GetModuleIcon(IconKind, OptionId, DisplayLabel, icSz, icCol, true);
                if (modImg != null) {
                    if (modImg.Width == icSz && modImg.Height == icSz) {
                        int ix = bayRc.X + (bayRc.Width - icSz) / 2;
                        int iy = bayRc.Y + (bayRc.Height - icSz) / 2;
                        g.DrawImage(modImg, new Rectangle(ix, iy, icSz, icSz), 0, 0, icSz, icSz, GraphicsUnit.Pixel);
                    } else {
                        Rectangle vis = MetroIcons.GetVisibleBounds(modImg);
                        if (vis.Width > 0 && vis.Height > 0) {
                            int maxSide = Math.Max(12, bayRc.Width - 6);
                            float sc = Math.Min(1.0f, Math.Min(maxSide / (float)vis.Width, maxSide / (float)vis.Height));
                            int dw = Math.Max(1, (int)Math.Round(vis.Width * sc));
                            int dh = Math.Max(1, (int)Math.Round(vis.Height * sc));
                            int ix = bayRc.X + (bayRc.Width - dw) / 2;
                            int iy = bayRc.Y + (bayRc.Height - dh) / 2;
                            var prevInterp = g.InterpolationMode;
                            var prevOffset = g.PixelOffsetMode;
                            g.InterpolationMode = InterpolationMode.HighQualityBicubic;
                            g.PixelOffsetMode = PixelOffsetMode.HighQuality;
                            using (var ia = new ImageAttributes()) {
                                ia.SetWrapMode(WrapMode.TileFlipXY);
                                g.DrawImage(modImg, new Rectangle(ix, iy, dw, dh), vis.X, vis.Y, vis.Width, vis.Height, GraphicsUnit.Pixel, ia);
                            }
                            g.InterpolationMode = prevInterp;
                            g.PixelOffsetMode = prevOffset;
                        }
                    }
                }

                int textX = bayRc.Right + Math.Max(8, MetroTheme.S(9));
                int topBandH = twoLine ? Math.Max(22, (int)Math.Round(h * 0.50f)) : h;

                // Right-side ON/OFF toggle pill (top-aligned in 2-line mode so Line 2 gets FULL width!)
                Font fBadge = BadgeFont ?? MetroTheme.FontMono;
                string stTxt = chk ? UiStrings.T("ON", "ВКЛ") : UiStrings.T("OFF", "ВЫКЛ");
                int pillW = Math.Max(MetroTheme.S(40), TextRenderer.MeasureText(g, UiStrings.T("OFF", "ВЫКЛ"), fBadge).Width + MetroTheme.S(10));
                int pillH = twoLine
                    ? Math.Max(15, Math.Min(MetroTheme.S(20), topBandH - 5))
                    : Math.Min(MetroTheme.S(24), Math.Max(15, h - MetroTheme.S(14)));
                int pillX = w - pillW - 7;
                int pillY = twoLine ? Math.Max(4, (topBandH - pillH) / 2 + 1) : (h - pillH) / 2;
                Rectangle pillRc = new Rectangle(pillX, pillY, pillW, pillH);

                Color pillBg = chk ? MetroTheme.AccentPrimary : MetroTheme.SurfaceElevated;
                Color pillBd = chk ? MetroTheme.AccentHover : MetroTheme.BorderStrong;
                Color pillFg = chk ? Color.FromArgb(20, 18, 15) : MetroTheme.TextSecondary;
                using (var pBr = new SolidBrush(pillBg))
                using (var pPen = new Pen(pillBd)) {
                    g.FillRectangle(pBr, pillRc);
                    g.DrawRectangle(pPen, pillRc.X, pillRc.Y, pillRc.Width - 1, pillRc.Height - 1);
                }
                TextRenderer.DrawText(g, stTxt, fBadge, pillRc, pillFg,
                    TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.SingleLine | TextFormatFlags.NoPadding | TextFormatFlags.NoPrefix);

                int rightLimit = pillX - 5;

                // Optional green AUTO pill
                if (AutoRecommended && rightLimit > textX + MetroTheme.S(64)) {
                    string autoTxt = UiStrings.T("AUTO", "АВТО");
                    int autoW = Math.Max(MetroTheme.S(36), TextRenderer.MeasureText(g, autoTxt, fBadge).Width + MetroTheme.S(8));
                    int autoH = Math.Max(14, pillH - 2);
                    int autoX = rightLimit - autoW;
                    int autoY = pillY + (pillH - autoH) / 2;
                    Rectangle autoRc = new Rectangle(autoX, autoY, autoW, autoH);
                    using (var aBr = new SolidBrush(MetroTheme.SurfaceStatusOk))
                    using (var aPen = new Pen(MetroTheme.StatusOk)) {
                        g.FillRectangle(aBr, autoRc);
                        g.DrawRectangle(aPen, autoRc.X, autoRc.Y, autoRc.Width - 1, autoRc.Height - 1);
                    }
                    TextRenderer.DrawText(g, autoTxt, fBadge, autoRc, MetroTheme.StatusOk,
                        TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.SingleLine | TextFormatFlags.NoPadding | TextFormatFlags.NoPrefix);
                    rightLimit = autoX - 5;
                }

                // Line 1: In-game name (with agreed auto-shortened prefix on narrow panels < 340px)
                int titleAvailW = Math.Max(16, rightLimit - textX);
                Font fTitle = chk ? (TitleFontBold ?? Font) : (TitleFontNormal ?? Font);
                Color titleCol = chk ? MetroTheme.TextPrimary : MetroTheme.TextSecondary;
                string rawName = DisplayLabel ?? Text ?? string.Empty;

                if (twoLine) {
                    Font fPref = PrefixFont ?? fTitle;
                    bool narrow = (w < MetroTheme.S(340));
                    string prefTxt = narrow
                        ? UiStrings.T("In-game: ", "В игре: ")
                        : UiStrings.T("In-game name: ", "Название в игре: ");
                    const TextFormatFlags tfNoPad = TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.SingleLine | TextFormatFlags.NoPadding | TextFormatFlags.NoPrefix;
                    int prefW = TextRenderer.MeasureText(g, prefTxt, fPref, new Size(titleAvailW, topBandH), tfNoPad).Width;
                    int curX = textX;
                    int titleTopY = Math.Max(2, MetroTheme.S(3));
                    int titleRowH = Math.Max(14, topBandH - titleTopY);

                    if (prefW + MetroTheme.S(48) <= titleAvailW) {
                        Rectangle prefRc = new Rectangle(curX, titleTopY + 1, prefW, titleRowH);
                        TextRenderer.DrawText(g, prefTxt, fPref, prefRc, MetroTheme.TextMuted, tfNoPad);
                        curX += prefW + 1;
                    }
                    string quoted = UiStrings.T("\"" + rawName + "\"", "«" + rawName + "»");
                    Rectangle nameRc = new Rectangle(curX, titleTopY, Math.Max(12, rightLimit - curX), titleRowH);
                    TextRenderer.DrawText(g, quoted, fTitle, nameRc, titleCol,
                        TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.SingleLine | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPadding | TextFormatFlags.NoPrefix);

                    // Line 2: FULL-WIDTH VFS path (dirRect + fileRect) with independent click-to-copy highlights
                    int line2Y = topBandH + 1;
                    int line2H = Math.Max(14, h - line2Y - 3);
                    int line2W = Math.Max(24, (w - 8) - textX);
                    Font fPath = PathFont ?? MetroTheme.FontMono;
                    Font fPathB = PathFontBold ?? fPath;

                    SplitVfsPath(ModelVfsPath, out string dirFull, out string fileName);
                    const TextFormatFlags pFlags = TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.SingleLine | TextFormatFlags.NoPadding | TextFormatFlags.NoPrefix;
                    int fileW = Math.Min(line2W, TextRenderer.MeasureText(g, fileName, fPathB, new Size(4096, line2H), pFlags).Width + 2);
                    int availDirW = Math.Max(0, line2W - fileW);
                    string dirDisp = FitDirectoryToWidth(g, fPath, dirFull, availDirW);
                    int dirW = string.IsNullOrEmpty(dirDisp)
                        ? 0
                        : Math.Min(availDirW, TextRenderer.MeasureText(g, dirDisp, fPath, new Size(4096, line2H), pFlags).Width);

                    mDirHitRect  = (dirW > 0) ? new Rectangle(textX, line2Y, dirW, line2H) : Rectangle.Empty;
                    mFileHitRect = (fileW > 0) ? new Rectangle(textX + dirW, line2Y, Math.Min(fileW, line2W - dirW), line2H) : Rectangle.Empty;

                    Color dirCol  = MetroTheme.TextMuted;
                    Color fileCol = chk ? MetroTheme.AccentHover : Color.FromArgb(208, 196, 180);

                    if (mHoverZone == CopyHoverZone.Dir && !mDirHitRect.IsEmpty) {
                        Rectangle fullRc = Rectangle.Union(mDirHitRect, mFileHitRect);
                        Rectangle hlRc = new Rectangle(fullRc.X - 2, fullRc.Y, Math.Min(w - 6 - (fullRc.X - 2), fullRc.Width + 4), fullRc.Height);
                        using (var hlBr = new SolidBrush(Color.FromArgb(64, 44, 22)))
                        using (var hlPen = new Pen(MetroTheme.AccentPrimary)) {
                            g.FillRectangle(hlBr, hlRc);
                            g.DrawRectangle(hlPen, hlRc.X, hlRc.Y, hlRc.Width - 1, hlRc.Height - 1);
                        }
                        dirCol = MetroTheme.AccentHover;
                        fileCol = Color.FromArgb(255, 228, 178);
                    } else if (mHoverZone == CopyHoverZone.File && !mFileHitRect.IsEmpty) {
                        Rectangle hlRc = new Rectangle(mFileHitRect.X - 2, mFileHitRect.Y, Math.Min(w - 6 - (mFileHitRect.X - 2), mFileHitRect.Width + 4), mFileHitRect.Height);
                        using (var hlBr = new SolidBrush(Color.FromArgb(64, 44, 22)))
                        using (var hlPen = new Pen(MetroTheme.AccentPrimary)) {
                            g.FillRectangle(hlBr, hlRc);
                            g.DrawRectangle(hlPen, hlRc.X, hlRc.Y, hlRc.Width - 1, hlRc.Height - 1);
                        }
                        fileCol = Color.FromArgb(255, 228, 178);
                    }

                    if (!mDirHitRect.IsEmpty) {
                        TextRenderer.DrawText(g, dirDisp, fPath, mDirHitRect, dirCol, pFlags);
                    }
                    if (!mFileHitRect.IsEmpty) {
                        TextRenderer.DrawText(g, fileName, fPathB, mFileHitRect, fileCol,
                            pFlags | TextFormatFlags.EndEllipsis);
                    }
                } else {
                    mDirHitRect = Rectangle.Empty;
                    mFileHitRect = Rectangle.Empty;
                    Rectangle textRc = new Rectangle(textX, 0, titleAvailW, h);
                    TextRenderer.DrawText(g, rawName, fTitle, textRc, titleCol,
                        TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.SingleLine | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix);
                }
            }
        }

        private sealed class GasmaskGlassOptionItem {
            public int StateIndex;
            public string Label;
            public override string ToString() { return Label ?? string.Empty; }
        }

        private Panel pnlTop;
        private Panel pnlTitleRow;
        private Label lblWeaponTitle;
        private Label lblCountBadge;
        private Panel pnlToolbarRow;
        private Button btnAutoAttachMods;
        private Button btnResetMods;
        private Button btnClearMods;
        private Label lblAutoHint;
        private Panel pnlListHost;
        private FlowLayoutPanel flpItems;
        private Label lblEmptyHint;
        private ToolTip mToolTip;
        private ToolTip mCardToolTip;
        private System.Windows.Forms.Timer mCardTipTimer;
        private MetroWorkbenchCardCheckBox mPendingTipCard;
        private MetroWorkbenchCardCheckBox mActiveTipCard;
        private string mPendingTipText;

        // Live inline gasmask sub-drawer references (mounted directly beneath active gasmask card inside flpItems)
        private Panel mInlineGasmaskDrawer;
        private Label mLblGasmaskType;
        private DarkComboBox mCmbGasmaskType;
        private Label mLblGasmaskGlass;
        private DarkComboBox mCmbGasmaskGlass;

        private Font mFontHeader;
        private Font mFontSmall;
        private Font mFontBtn;
        private Font mFontCat;
        private Font mFontItem;
        private Font mFontItemBold;
        private Font mFontPrefix;
        private Font mFontPath;
        private Font mFontPathBold;
        private Font mFontBadge;

        private bool mAutoAttachEnabled = true;
        private bool mHasWeapon = false;
        private bool mSuppressEvents = false;
        private bool mGasmaskGlassVisible = false;
        private int mGasmaskGlassState = 0;
        private ModuleContextKind mContextKind = ModuleContextKind.None;
        private string mWeaponTitle = string.Empty;
        private string mMotionHint = string.Empty;
        private int mActiveCount = 0;
        private int mTotalCount = 0;
        private IList<WeaponAttachItemEntry> mLastItems;
        private bool mDisposedCustom = false;

        public Action<bool> OnAutoAttachToggled { get; set; }
        public Action<string, bool> OnAttachmentToggled { get; set; }
        public Action<string> OnGasmaskVariantSelected { get; set; }
        public Action OnResetAutoClicked { get; set; }
        public Action OnClearAllClicked { get; set; }
        public Action<int> OnGasmaskGlassStateChanged { get; set; }

        public WeaponAttachmentsPanel() {
            mFontHeader   = new Font("Segoe UI Semibold", 8.5F, FontStyle.Regular);
            mFontSmall    = new Font("Consolas", 7.8F, FontStyle.Regular);
            mFontBtn      = new Font("Segoe UI Semibold", 7.8F, FontStyle.Regular);
            mFontCat      = new Font(MetroTheme.FontSectionHdr.FontFamily, 8.2F, MetroTheme.FontSectionHdr.Style);
            mFontItem     = new Font("Segoe UI", 8.5F, FontStyle.Regular);
            mFontItemBold = new Font("Segoe UI Semibold", 8.5F, FontStyle.Regular);
            mFontPrefix   = new Font("Segoe UI", 7.5F, FontStyle.Regular);
            mFontPath     = new Font("Consolas", 7.5F, FontStyle.Regular);
            mFontPathBold = new Font("Consolas", 7.5F, FontStyle.Bold);
            mFontBadge    = new Font("Consolas", 7.2F, FontStyle.Bold);

            InitializeUi();
            MetroTheme.Apply(this);
            ApplyDarkSubStyling();
            ApplyLocalization();
        }

        protected override void Dispose(bool disposing) {
            if (disposing && !mDisposedCustom) {
                mDisposedCustom = true;
                if (mCardTipTimer != null) { mCardTipTimer.Stop(); mCardTipTimer.Dispose(); mCardTipTimer = null; }
                mPendingTipCard = null;
                mActiveTipCard = null;
                if (mToolTip != null) { mToolTip.Dispose(); mToolTip = null; }
                if (mCardToolTip != null) { mCardToolTip.Dispose(); mCardToolTip = null; }
                mFontHeader?.Dispose();
                mFontSmall?.Dispose();
                mFontBtn?.Dispose();
                mFontCat?.Dispose();
                mFontItem?.Dispose();
                mFontItemBold?.Dispose();
                mFontPrefix?.Dispose();
                mFontPath?.Dispose();
                mFontPathBold?.Dispose();
                mFontBadge?.Dispose();
            }
            base.Dispose(disposing);
        }

        private void InitializeUi() {
            this.Dock = DockStyle.Fill;
            this.Name = "WeaponAttachmentsPanel";
            this.Padding = new Padding(0);

            this.mToolTip = new ToolTip();
            this.mToolTip.AutoPopDelay = 16000;
            this.mToolTip.InitialDelay = 280;
            this.mToolTip.ReshowDelay = 80;
            this.mToolTip.ShowAlways = true;

            this.mCardToolTip = new ToolTip();
            this.mCardToolTip.AutoPopDelay = 16000;
            this.mCardToolTip.InitialDelay = 2500;
            this.mCardToolTip.ReshowDelay = 2500;
            this.mCardToolTip.ShowAlways = true;

            this.mCardTipTimer = new System.Windows.Forms.Timer();
            this.mCardTipTimer.Interval = 2500;
            this.mCardTipTimer.Tick += OnCardTipTimerTick;

            this.pnlTop = new Panel();
            this.pnlTop.Dock = DockStyle.Top;
            this.pnlTop.Height = 86;
            this.pnlTop.Padding = new Padding(0, 0, 0, 4);
            this.pnlTop.Name = "pnlAttTop";

            this.pnlTitleRow = new Panel();
            this.pnlTitleRow.Dock = DockStyle.Top;
            this.pnlTitleRow.Height = 30;
            this.pnlTitleRow.Padding = new Padding(32, 3, 6, 3);
            this.pnlTitleRow.Name = "pnlAttTitleRow";
            this.pnlTitleRow.Paint += pnlTitleRow_Paint;

            this.lblWeaponTitle = new Label();
            this.lblWeaponTitle.Dock = DockStyle.Fill;
            this.lblWeaponTitle.Font = mFontHeader;
            this.lblWeaponTitle.AutoEllipsis = true;
            this.lblWeaponTitle.UseMnemonic = false;
            this.lblWeaponTitle.BackColor = Color.Transparent;
            this.lblWeaponTitle.TextAlign = ContentAlignment.MiddleLeft;
            this.lblWeaponTitle.Name = "lblAttWeaponTitle";
            this.lblWeaponTitle.Text = "No modular model active";

            this.lblCountBadge = new Label();
            this.lblCountBadge.Dock = DockStyle.Right;
            this.lblCountBadge.Width = 54;
            this.lblCountBadge.Font = mFontSmall;
            this.lblCountBadge.TextAlign = ContentAlignment.MiddleCenter;
            this.lblCountBadge.Tag = "accent";
            this.lblCountBadge.Name = "lblAttCountBadge";
            this.lblCountBadge.Text = "0 / 0";
            this.lblCountBadge.Paint += lblCountBadge_Paint;

            this.pnlTitleRow.Controls.Add(this.lblWeaponTitle);
            this.pnlTitleRow.Controls.Add(this.lblCountBadge);

            this.pnlToolbarRow = new Panel();
            this.pnlToolbarRow.Dock = DockStyle.Top;
            this.pnlToolbarRow.Height = 28;
            this.pnlToolbarRow.Padding = new Padding(0, 3, 0, 3);
            this.pnlToolbarRow.Name = "pnlAttToolbarRow";

            this.btnAutoAttachMods = new Button();
            this.btnAutoAttachMods.Dock = DockStyle.Fill;
            this.btnAutoAttachMods.Name = "btnAutoAttachMods";
            this.btnAutoAttachMods.Text = "Auto-Mod: ON";
            this.btnAutoAttachMods.Font = mFontBtn;
            this.btnAutoAttachMods.FlatStyle = FlatStyle.Flat;
            this.btnAutoAttachMods.TextAlign = ContentAlignment.MiddleLeft;
            this.btnAutoAttachMods.Padding = new Padding(8, 0, 4, 0);
            this.btnAutoAttachMods.TabStop = false;
            this.btnAutoAttachMods.Click += btnAutoAttachMods_Click;

            this.btnResetMods = new Button();
            this.btnResetMods.Dock = DockStyle.Right;
            this.btnResetMods.Width = 58;
            this.btnResetMods.Name = "btnResetMods";
            this.btnResetMods.Text = "Auto";
            this.btnResetMods.Font = mFontBtn;
            this.btnResetMods.FlatStyle = FlatStyle.Flat;
            this.btnResetMods.Padding = Padding.Empty;
            this.btnResetMods.TabStop = false;
            this.btnResetMods.Click += btnResetMods_Click;

            this.btnClearMods = new Button();
            this.btnClearMods.Dock = DockStyle.Right;
            this.btnClearMods.Width = 56;
            this.btnClearMods.Name = "btnClearMods";
            this.btnClearMods.Text = "Clear";
            this.btnClearMods.Font = mFontBtn;
            this.btnClearMods.FlatStyle = FlatStyle.Flat;
            this.btnClearMods.Padding = Padding.Empty;
            this.btnClearMods.TabStop = false;
            this.btnClearMods.Click += btnClearMods_Click;

            this.pnlToolbarRow.Controls.Add(this.btnAutoAttachMods);
            this.pnlToolbarRow.Controls.Add(this.btnResetMods);
            this.pnlToolbarRow.Controls.Add(this.btnClearMods);

            this.lblAutoHint = new Label();
            this.lblAutoHint.Dock = DockStyle.Top;
            this.lblAutoHint.Height = 24;
            this.lblAutoHint.Font = mFontSmall;
            this.lblAutoHint.Tag = "muted";
            this.lblAutoHint.AutoEllipsis = true;
            this.lblAutoHint.UseMnemonic = false;
            this.lblAutoHint.TextAlign = ContentAlignment.MiddleLeft;
            this.lblAutoHint.Name = "lblAttAutoHint";
            this.lblAutoHint.Text = string.Empty;

            // Note: pnlGasmaskGlassRow is intentionally removed from pnlTop — gasmask settings now live inline under the Gasmask card!
            this.pnlTop.Controls.Add(this.lblAutoHint);
            this.pnlTop.Controls.Add(this.pnlToolbarRow);
            this.pnlTop.Controls.Add(this.pnlTitleRow);

            this.pnlListHost = new Panel();
            this.pnlListHost.Dock = DockStyle.Fill;
            this.pnlListHost.Padding = new Padding(1);
            this.pnlListHost.Name = "pnlAttListHost";

            this.flpItems = new FlowLayoutPanel();
            this.flpItems.Dock = DockStyle.Fill;
            this.flpItems.FlowDirection = FlowDirection.TopDown;
            this.flpItems.WrapContents = false;
            this.flpItems.AutoScroll = true;
            this.flpItems.HorizontalScroll.Maximum = 0;
            this.flpItems.HorizontalScroll.Enabled = false;
            this.flpItems.HorizontalScroll.Visible = false;
            this.flpItems.Padding = new Padding(5, 4, 5, 6);
            this.flpItems.Name = "flpAttItems";
            this.flpItems.SizeChanged += (s, e) => UpdateRowWidths();
            this.flpItems.Scroll += (s, e) => CancelCardTooltip();
            this.flpItems.MouseWheel += (s, e) => CancelCardTooltip();
            DarkTitleBar.ApplyDarkExplorerTheme(this.flpItems);

            this.lblEmptyHint = new Label();
            this.lblEmptyHint.Dock = DockStyle.Fill;
            this.lblEmptyHint.TextAlign = ContentAlignment.MiddleCenter;
            this.lblEmptyHint.Tag = "muted";
            this.lblEmptyHint.Padding = new Padding(12);
            this.lblEmptyHint.Name = "lblAttEmptyHint";
            this.lblEmptyHint.Visible = true;

            this.pnlListHost.Controls.Add(this.flpItems);
            this.pnlListHost.Controls.Add(this.lblEmptyHint);

            this.Controls.Add(this.pnlListHost);
            this.Controls.Add(this.pnlTop);
        }

        private void pnlTitleRow_Paint(object sender, PaintEventArgs e) {
            Rectangle rc = pnlTitleRow.ClientRectangle;
            if (rc.Width <= 0 || rc.Height <= 0) return;
            MetroGameArtPack.DrawSteelHeader(e.Graphics, rc, MetroTheme.SurfaceElevated, 0.16f);
            using (var botPen = new Pen(MetroTheme.BorderSubtle)) {
                e.Graphics.DrawLine(botPen, 0, rc.Height - 1, rc.Width, rc.Height - 1);
            }
            // Recessed supply-box emblem (exact same FolderOpen crate icon as top-left 'Open' button)
            int baySz = Math.Max(18, Math.Min(34, rc.Height - 6));
            int bx = 4;
            int by = (rc.Height - baySz) / 2;
            Rectangle bayRc = new Rectangle(bx, by, baySz, baySz);
            using (var bgBr = new SolidBrush(MetroTheme.SurfaceSelected))
            using (var bdPen = new Pen(MetroTheme.AccentPrimary)) {
                e.Graphics.FillRectangle(bgBr, bayRc);
                e.Graphics.DrawRectangle(bdPen, bayRc.X, bayRc.Y, bayRc.Width - 1, bayRc.Height - 1);
            }
            int reqIc = Math.Max(14, baySz - 6);
            Image hdrImg = MetroIcons.Get(MetroIconKind.FolderOpen, reqIc, MetroTheme.AccentHover);
            if (hdrImg != null) {
                Rectangle vis = MetroIcons.GetVisibleBounds(hdrImg);
                if (vis.Width > 0 && vis.Height > 0) {
                    int maxSide = Math.Max(12, baySz - 6);
                    float sc = Math.Min(1.0f, Math.Min(maxSide / (float)vis.Width, maxSide / (float)vis.Height));
                    int dw = Math.Max(1, (int)Math.Round(vis.Width * sc));
                    int dh = Math.Max(1, (int)Math.Round(vis.Height * sc));
                    int ix = bayRc.X + (bayRc.Width - dw) / 2;
                    int iy = bayRc.Y + (bayRc.Height - dh) / 2;
                    e.Graphics.DrawImage(hdrImg, new Rectangle(ix, iy, dw, dh), vis.X, vis.Y, vis.Width, vis.Height, GraphicsUnit.Pixel);
                }
            }
        }

        private void lblCountBadge_Paint(object sender, PaintEventArgs e) {
            Rectangle rc = lblCountBadge.ClientRectangle;
            if (rc.Width < 4 || rc.Height < 4) return;
            Color bg = mHasWeapon ? MetroTheme.SurfaceSelected : MetroTheme.SurfaceElevated;
            Color bd = mHasWeapon ? MetroTheme.AccentPrimary : MetroTheme.BorderSubtle;
            Color fg = mHasWeapon ? MetroTheme.AccentHover : MetroTheme.TextSecondary;
            using (var bgBr = new SolidBrush(bg))
            using (var bdPen = new Pen(bd)) {
                e.Graphics.FillRectangle(bgBr, rc);
                e.Graphics.DrawRectangle(bdPen, 0, 0, rc.Width - 1, rc.Height - 1);
            }
            TextRenderer.DrawText(e.Graphics, lblCountBadge.Text, lblCountBadge.Font, rc, fg,
                TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.SingleLine | TextFormatFlags.NoPadding | TextFormatFlags.NoPrefix);
        }

        public void RefreshArt() {
            pnlTitleRow?.Invalidate();
            lblCountBadge?.Invalidate();
            if (flpItems != null) {
                foreach (Control c in flpItems.Controls) {
                    c.Invalidate(true);
                }
            }
        }

        public bool AutoAttachEnabled {
            get { return mAutoAttachEnabled; }
            set {
                if (mAutoAttachEnabled != value) {
                    mAutoAttachEnabled = value;
                    ApplyButtonStyles();
                }
            }
        }

        public void SetState(string weaponTitle, string motionHint, bool autoAttachEnabled, IList<WeaponAttachItemEntry> items) {
            SetState(weaponTitle, motionHint, autoAttachEnabled, items,
                (items != null && items.Count > 0) ? ModuleContextKind.Weapon : ModuleContextKind.None);
        }

        public void SetState(string weaponTitle, string motionHint, bool autoAttachEnabled, IList<WeaponAttachItemEntry> items, ModuleContextKind contextKind) {
            mWeaponTitle = weaponTitle ?? string.Empty;
            mMotionHint = motionHint ?? string.Empty;
            mAutoAttachEnabled = autoAttachEnabled;
            mContextKind = (items != null && items.Count > 0) ? contextKind : ModuleContextKind.None;
            mHasWeapon = !string.IsNullOrEmpty(mWeaponTitle) && items != null && items.Count > 0;
            mLastItems = items;

            mTotalCount = (items != null) ? items.Count : 0;
            mActiveCount = 0;
            if (items != null) {
                for (int i = 0; i < items.Count; ++i) {
                    if (items[i] != null && items[i].Enabled) mActiveCount++;
                }
            }

            this.lblWeaponTitle.Text = !string.IsNullOrEmpty(mWeaponTitle)
                ? mWeaponTitle
                : UiStrings.T("No modular model active", "Нет активной модульной модели");
            this.lblCountBadge.Text = mActiveCount + " / " + mTotalCount;
            this.lblCountBadge.Invalidate();
            this.lblAutoHint.Text = mMotionHint;

            RebuildItemsList(items);
            ApplyButtonStyles();
            this.pnlTitleRow.Invalidate();
        }

        private void RebuildItemsList(IList<WeaponAttachItemEntry> items) {
            int savedScrollY = (this.flpItems != null) ? -this.flpItems.AutoScrollPosition.Y : 0;
            mSuppressEvents = true;
            this.flpItems.SuspendLayout();
            try {
                CancelCardTooltip();
                mInlineGasmaskDrawer = null;
                mLblGasmaskType = null;
                mCmbGasmaskType = null;
                mLblGasmaskGlass = null;
                mCmbGasmaskGlass = null;

                while (this.flpItems.Controls.Count > 0) {
                    Control c = this.flpItems.Controls[0];
                    this.flpItems.Controls.RemoveAt(0);
                    c.Dispose();
                }

                bool hasItems = (items != null && items.Count > 0);
                this.flpItems.Visible = hasItems;
                this.lblEmptyHint.Visible = !hasItems;
                if (!hasItems) return;

                int rowW = Math.Max(180, this.flpItems.ClientSize.Width - SystemInformation.VerticalScrollBarWidth - 14);
                int rowH2Line = Math.Max(46, (int)Math.Round(56.0f * MetroTheme.UiScale));
                int rowH1Line = Math.Max(34, (int)Math.Round(44.0f * MetroTheme.UiScale));
                int catH = Math.Max(16, MetroTheme.S(19));
                int lastCat = int.MinValue;

                for (int i = 0; i < items.Count; ++i) {
                    WeaponAttachItemEntry entry = items[i];
                    if (entry == null) continue;

                    if (entry.CategoryId != lastCat) {
                        lastCat = entry.CategoryId;
                        Label catLbl = new Label();
                        catLbl.Text = (entry.CategoryLabel ?? string.Empty).ToUpperInvariant();
                        catLbl.Font = mFontCat;
                        catLbl.ForeColor = MetroTheme.AccentHover;
                        catLbl.BackColor = Color.Transparent;
                        catLbl.AutoSize = false;
                        catLbl.Size = new Size(rowW, catH);
                        catLbl.Margin = new Padding(0, (i == 0) ? 2 : 8, 0, 2);
                        catLbl.TextAlign = ContentAlignment.BottomLeft;
                        catLbl.UseMnemonic = false;
                        this.flpItems.Controls.Add(catLbl);
                    }

                    bool hasSubVariants = (entry.SubVariants != null && entry.SubVariants.Count >= 2);
                    bool showGlassRow = entry.SupportsGasmaskGlass || (mGasmaskGlassVisible && entry.IconKind == ModuleIconKind.Gasmask);
                    bool attachDrawer = entry.Enabled && (hasSubVariants || showGlassRow);

                    MetroWorkbenchCardCheckBox card = new MetroWorkbenchCardCheckBox();
                    card.Name = "chkAtt_" + (entry.Id ?? i.ToString());
                    card.OptionId = entry.Id ?? string.Empty;
                    card.DisplayLabel = entry.DisplayName ?? entry.Id ?? string.Empty;
                    card.ModelVfsPath = entry.ModelVfsPath ?? string.Empty;
                    card.AnchorName = entry.AnchorName ?? string.Empty;
                    card.FallbackTooltip = entry.LocatorHint ?? string.Empty;
                    card.Text = card.DisplayLabel;
                    card.AutoRecommended = entry.AutoRecommended;
                    card.IsStandaloneReadOnly = entry.IsStandaloneReadOnly;
                    card.AttachedDrawerBelow = attachDrawer;
                    card.IconGroup = entry.IconGroup;
                    card.IconKind = entry.IconKind;
                    card.Checked = entry.Enabled;
                    card.Tag = entry.Id;
                    card.Size = new Size(rowW, string.IsNullOrEmpty(card.ModelVfsPath) ? rowH1Line : rowH2Line);
                    card.Margin = new Padding(0, 2, 0, attachDrawer ? 0 : 3);
                    card.Font = mFontItem;
                    card.TitleFontNormal = mFontItem;
                    card.TitleFontBold = mFontItemBold;
                    card.PrefixFont = mFontPrefix;
                    card.PathFont = mFontPath;
                    card.PathFontBold = mFontPathBold;
                    card.BadgeFont = mFontBadge;
                    card.ForeColor = entry.Enabled ? MetroTheme.TextPrimary : MetroTheme.TextSecondary;
                    card.BackColor = entry.Enabled ? Color.FromArgb(44, 31, 20) : Color.FromArgb(24, 21, 19);
                    card.UseMnemonic = false;
                    card.CheckedChanged += OnItemCheckChanged;
                    card.CopyRequested = OnCardCopyRequested;
                    card.TooltipUpdateRequested = OnCardTooltipUpdateRequested;
                    card.TooltipCancelRequested = OnCardTooltipCancelRequested;

                    this.flpItems.Controls.Add(card);

                    if (attachDrawer) {
                        Panel drawer = BuildInlineGasmaskDrawer(entry, rowW, hasSubVariants, showGlassRow);
                        this.flpItems.Controls.Add(drawer);
                    }
                }
            } finally {
                this.flpItems.ResumeLayout(true);
                if (savedScrollY > 0 && this.flpItems != null) {
                    try {
                        this.flpItems.AutoScrollPosition = new Point(0, savedScrollY);
                    } catch { }
                }
                mSuppressEvents = false;
            }
        }

        private Panel BuildInlineGasmaskDrawer(WeaponAttachItemEntry entry, int rowW, bool showTypeRow, bool showGlassRow) {
            int rowH = Math.Max(26, MetroTheme.S(29));
            int padV = Math.Max(5, MetroTheme.S(6));
            int rowGap = Math.Max(4, MetroTheme.S(4));
            int rowCount = (showTypeRow ? 1 : 0) + (showGlassRow ? 1 : 0);
            int totalH = padV * 2 + rowCount * rowH + Math.Max(0, rowCount - 1) * rowGap;

            Panel drawer = new Panel();
            drawer.Name = "pnlInlineGasmaskDrawer";
            drawer.Size = new Size(rowW, totalH);
            drawer.Margin = new Padding(0, 0, 0, 5);
            drawer.BackColor = Color.FromArgb(31, 23, 16);
            drawer.Padding = new Padding(Math.Max(10, MetroTheme.S(11)), padV, Math.Max(8, MetroTheme.S(9)), padV);
            drawer.Paint += (s, e) => {
                Rectangle rc = drawer.ClientRectangle;
                if (rc.Width < 6 || rc.Height < 6) return;
                using (var bdPen = new Pen(Color.FromArgb(140, 86, 36)))
                using (var accBr = new SolidBrush(MetroTheme.AccentPrimary)) {
                    // Left, right, bottom borders seamlessly continuing from parent card
                    e.Graphics.DrawLine(bdPen, 0, 0, 0, rc.Height - 1);
                    e.Graphics.DrawLine(bdPen, rc.Width - 1, 0, rc.Width - 1, rc.Height - 1);
                    e.Graphics.DrawLine(bdPen, 0, rc.Height - 1, rc.Width - 1, rc.Height - 1);
                    e.Graphics.FillRectangle(accBr, 0, 0, 3, rc.Height);
                }
            };

            string lblTypeTxt  = UiStrings.T("Mask type:", "Тип маски:");
            string lblGlassTxt = UiStrings.T("Visor glass:", "Стекло:");
            int lblW = Math.Max(
                MetroTheme.S(68),
                Math.Max(
                    TextRenderer.MeasureText(lblTypeTxt, mFontBtn).Width,
                    TextRenderer.MeasureText(lblGlassTxt, mFontBtn).Width) + MetroTheme.S(4));

            int y = padV;
            int leftX = drawer.Padding.Left;
            int rightPad = drawer.Padding.Right;
            int comboX = leftX + lblW + 2;
            int comboW = Math.Max(80, rowW - comboX - rightPad);

            if (showTypeRow) {
                Label lblType = new Label();
                lblType.Name = "lblGasmaskType";
                lblType.Text = lblTypeTxt;
                lblType.Font = mFontBtn;
                lblType.ForeColor = MetroTheme.AccentHover;
                lblType.BackColor = Color.Transparent;
                lblType.AutoSize = false;
                lblType.UseMnemonic = false;
                lblType.TextAlign = ContentAlignment.MiddleLeft;
                lblType.Bounds = new Rectangle(leftX, y, lblW, rowH);

                DarkComboBox cmbType = new DarkComboBox();
                cmbType.Name = "cmbGasmaskType";
                cmbType.Font = mFontBtn;
                cmbType.DropDownStyle = ComboBoxStyle.DropDownList;
                cmbType.TabStop = false;
                cmbType.Bounds = new Rectangle(comboX, y + 1, comboW, rowH - 2);
                cmbType.Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right;

                int selIdx = 0;
                string activeId = !string.IsNullOrEmpty(entry.ActiveVariantId) ? entry.ActiveVariantId : entry.Id;
                for (int k = 0; k < entry.SubVariants.Count; ++k) {
                    WeaponAttachSubVariant sv = entry.SubVariants[k];
                    cmbType.Items.Add(sv);
                    if (string.Equals(sv.OptionId, activeId, StringComparison.OrdinalIgnoreCase)) {
                        selIdx = k;
                    }
                }
                if (cmbType.Items.Count > 0) {
                    cmbType.SelectedIndex = selIdx;
                }
                cmbType.SelectedIndexChanged += cmbGasmaskType_SelectedIndexChanged;
                if (mToolTip != null) {
                    mToolTip.SetToolTip(cmbType, UiStrings.T(
                        "Switch between available gasmask variants for this character (e.g., With Filter vs No Filter).",
                        "Переключение между доступными вариантами противогаза для этого персонажа (например, с фильтром или без фильтра)."));
                }

                drawer.Controls.Add(lblType);
                drawer.Controls.Add(cmbType);
                mLblGasmaskType = lblType;
                mCmbGasmaskType = cmbType;
                y += rowH + rowGap;
            }

            if (showGlassRow) {
                Label lblGlass = new Label();
                lblGlass.Name = "lblGasmaskGlass";
                lblGlass.Text = lblGlassTxt;
                lblGlass.Font = mFontBtn;
                lblGlass.ForeColor = MetroTheme.AccentHover;
                lblGlass.BackColor = Color.Transparent;
                lblGlass.AutoSize = false;
                lblGlass.UseMnemonic = false;
                lblGlass.TextAlign = ContentAlignment.MiddleLeft;
                lblGlass.Bounds = new Rectangle(leftX, y, lblW, rowH);

                DarkComboBox cmbGlass = new DarkComboBox();
                cmbGlass.Name = "cmbGasmaskGlass";
                cmbGlass.Font = mFontBtn;
                cmbGlass.DropDownStyle = ComboBoxStyle.DropDownList;
                cmbGlass.TabStop = false;
                cmbGlass.Bounds = new Rectangle(comboX, y + 1, comboW, rowH - 2);
                cmbGlass.Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right;
                PopulateGasmaskGlassCombo(cmbGlass);
                cmbGlass.SelectedIndexChanged += cmbGasmaskGlass_SelectedIndexChanged;
                if (mToolTip != null) {
                    mToolTip.SetToolTip(cmbGlass, UiStrings.T(
                        "Select active gasmask visor glass state (o1bone..o5bone).\nMetro stores all 5 damage stages simultaneously inside the model — choose Intact, Cracked, Shattered, or Hidden for viewport and FBX export.",
                        "Выбор состояния стекла противогаза (кости o1bone..o5bone).\nВ Metro все 5 стадий повреждений лежат в модели одновременно — выберите «Целое», нужную стадию трещин или «Без стекла» для вьюпорта и экспорта FBX."));
                }

                drawer.Controls.Add(lblGlass);
                drawer.Controls.Add(cmbGlass);
                mLblGasmaskGlass = lblGlass;
                mCmbGasmaskGlass = cmbGlass;
            }

            mInlineGasmaskDrawer = drawer;
            return drawer;
        }

        private void OnCardCopyRequested(MetroWorkbenchCardCheckBox card, bool copyFullPath, Point screenPt) {
            if (card == null) return;
            string text = card.GetCopyText(copyFullPath);
            if (string.IsNullOrEmpty(text)) return;

            MetroCopyToast.TrySetClipboardText(text);
            string toastTitle = copyFullPath
                ? UiStrings.T("Copied to clipboard (path + model)", "Скопировано в буфер (путь + модель)")
                : UiStrings.T("Copied to clipboard (model name)", "Скопировано в буфер (имя модели)");
            MetroCopyToast.ShowNear(screenPt, toastTitle, text);
        }

        private void HideCardTooltip() {
            if (mCardToolTip != null && mActiveTipCard != null && !mActiveTipCard.IsDisposed) {
                try { mCardToolTip.Hide(mActiveTipCard); } catch { }
            }
            mActiveTipCard = null;
        }

        private void CancelCardTooltip() {
            if (mCardTipTimer != null) mCardTipTimer.Stop();
            mPendingTipCard = null;
            mPendingTipText = null;
            HideCardTooltip();
        }

        private void OnCardTooltipUpdateRequested(MetroWorkbenchCardCheckBox card, string tipText) {
            if (mCardToolTip == null || mCardTipTimer == null || card == null) return;
            HideCardTooltip();
            mCardTipTimer.Stop();
            if (string.IsNullOrEmpty(tipText)) {
                mPendingTipCard = null;
                mPendingTipText = null;
                return;
            }
            mPendingTipCard = card;
            mPendingTipText = tipText;
            mCardTipTimer.Start();
        }

        private void OnCardTooltipCancelRequested(MetroWorkbenchCardCheckBox card) {
            if (card == null || card == mPendingTipCard || card == mActiveTipCard) {
                CancelCardTooltip();
            }
        }

        private void OnCardTipTimerTick(object sender, EventArgs e) {
            if (mCardTipTimer != null) mCardTipTimer.Stop();
            MetroWorkbenchCardCheckBox card = mPendingTipCard;
            string text = mPendingTipText;
            if (mCardToolTip == null || card == null || card.IsDisposed || !card.Visible || string.IsNullOrEmpty(text)) {
                return;
            }
            Point localPt = card.PointToClient(Cursor.Position);
            if (!card.ClientRectangle.Contains(localPt)) {
                return;
            }
            mActiveTipCard = card;
            try {
                mCardToolTip.Show(text, card, localPt.X + 4, localPt.Y + 20, 16000);
            } catch {
                mActiveTipCard = null;
            }
        }

        private void UpdateRowWidths() {
            if (this.flpItems == null || this.flpItems.Controls.Count == 0) return;
            int rowW = Math.Max(180, this.flpItems.ClientSize.Width - SystemInformation.VerticalScrollBarWidth - 14);
            this.flpItems.SuspendLayout();
            foreach (Control c in this.flpItems.Controls) {
                if (c.Width != rowW) {
                    c.Width = rowW;
                }
            }
            this.flpItems.ResumeLayout(true);
        }

        public void SetGasmaskGlassState(bool visible, int stateIndex) {
            bool visChanged = (mGasmaskGlassVisible != visible);
            mGasmaskGlassVisible = visible;
            mGasmaskGlassState = Math.Max(0, Math.Min(6, stateIndex));

            if (visChanged && mLastItems != null && mLastItems.Count > 0) {
                // Rebuild inline drawer visibility smoothly if glass availability changed after SetState
                bool hasGlassCombo = (mCmbGasmaskGlass != null && !mCmbGasmaskGlass.IsDisposed);
                if (hasGlassCombo != visible) {
                    RebuildItemsList(mLastItems);
                    return;
                }
            }

            if (mCmbGasmaskGlass != null && !mCmbGasmaskGlass.IsDisposed && mCmbGasmaskGlass.Items.Count > 0) {
                mSuppressEvents = true;
                try {
                    int sel = 0;
                    for (int i = 0; i < mCmbGasmaskGlass.Items.Count; ++i) {
                        if (mCmbGasmaskGlass.Items[i] is GasmaskGlassOptionItem opt && opt.StateIndex == mGasmaskGlassState) {
                            sel = i;
                            break;
                        }
                    }
                    if (mCmbGasmaskGlass.SelectedIndex != sel) {
                        mCmbGasmaskGlass.SelectedIndex = sel;
                    }
                    mCmbGasmaskGlass.Invalidate();
                } finally {
                    mSuppressEvents = false;
                }
            }
        }

        private void PopulateGasmaskGlassCombo(DarkComboBox cmb) {
            if (cmb == null) return;
            bool prevSup = mSuppressEvents;
            mSuppressEvents = true;
            try {
                cmb.BeginUpdate();
                cmb.Items.Clear();
                cmb.Items.Add(new GasmaskGlassOptionItem { StateIndex = 0, Label = UiStrings.T("Intact (Clean)", "Целое (чистое)") });
                cmb.Items.Add(new GasmaskGlassOptionItem { StateIndex = 1, Label = UiStrings.T("Scratched (Stage 1)", "Царапины (этап 1)") });
                cmb.Items.Add(new GasmaskGlassOptionItem { StateIndex = 2, Label = UiStrings.T("Cracked (Stage 2)", "Трещины (этап 2)") });
                cmb.Items.Add(new GasmaskGlassOptionItem { StateIndex = 3, Label = UiStrings.T("Heavy Cracks (Stage 3)", "Сильные трещины (этап 3)") });
                cmb.Items.Add(new GasmaskGlassOptionItem { StateIndex = 4, Label = UiStrings.T("Shattered (Stage 4)", "Разбито (этап 4)") });
                cmb.Items.Add(new GasmaskGlassOptionItem { StateIndex = 5, Label = UiStrings.T("No Glass (Hidden)", "Без стекла (скрыто)") });
                cmb.Items.Add(new GasmaskGlassOptionItem { StateIndex = 6, Label = UiStrings.T("All Layers (Raw 5x)", "Все слои (сырой 5x)") });
                cmb.EndUpdate();
                int sel = Math.Max(0, Math.Min(cmb.Items.Count - 1, mGasmaskGlassState));
                if (cmb.Items.Count > 0) {
                    cmb.SelectedIndex = sel;
                }
            } finally {
                mSuppressEvents = prevSup;
            }
            cmb.Invalidate();
        }

        private void UpdateTopPanelHeight() {
            if (this.pnlTop == null) return;
            this.pnlTop.Height = this.pnlTitleRow.Height + this.pnlToolbarRow.Height + this.lblAutoHint.Height + Math.Max(4, MetroTheme.S(4));
        }

        public void ApplyDarkSubStyling() {
            this.BackColor = MetroTheme.SurfacePanel;
            this.pnlTop.BackColor = MetroTheme.SurfacePanel;
            this.pnlTitleRow.BackColor = MetroTheme.SurfaceElevated;
            this.pnlToolbarRow.BackColor = MetroTheme.SurfacePanel;
            this.pnlListHost.BackColor = MetroTheme.BorderSubtle;
            this.flpItems.BackColor = MetroTheme.SurfaceInput;
            this.lblEmptyHint.BackColor = MetroTheme.SurfaceInput;
            this.lblEmptyHint.ForeColor = MetroTheme.TextSecondary;
            this.lblWeaponTitle.BackColor = Color.Transparent;
            this.lblWeaponTitle.ForeColor = MetroTheme.TextPrimary;
            this.lblCountBadge.ForeColor = MetroTheme.AccentHover;
            this.lblAutoHint.ForeColor = MetroTheme.TextSecondary;

            MetroTheme.EnableDarkDisabledButton(this.btnAutoAttachMods);
            MetroTheme.EnableDarkDisabledButton(this.btnResetMods);
            MetroTheme.EnableDarkDisabledButton(this.btnClearMods);
            ApplyButtonStyles();
            RefreshArt();
        }

        public void ApplyLocalization() {
            this.btnClearMods.Text = UiStrings.T("Clear", "Снять");
            if (mLblGasmaskType != null && !mLblGasmaskType.IsDisposed) {
                mLblGasmaskType.Text = UiStrings.T("Mask type:", "Тип маски:");
            }
            if (mLblGasmaskGlass != null && !mLblGasmaskGlass.IsDisposed) {
                mLblGasmaskGlass.Text = UiStrings.T("Visor glass:", "Стекло:");
            }
            if (mCmbGasmaskGlass != null && !mCmbGasmaskGlass.IsDisposed) {
                PopulateGasmaskGlassCombo(mCmbGasmaskGlass);
            }
            this.lblEmptyHint.Text = UiStrings.T(
                "Select a HUD weapon, dynamic NPC character, or armored mutant (aqua/arahind/big_mother) to configure meshes & modules.",
                "Откройте HUD-оружие, персонажа NPC (dynamic\\human) или бронированного мутанта, чтобы настраивать меши и модули."
            );
            if (string.IsNullOrEmpty(mWeaponTitle)) {
                this.lblWeaponTitle.Text = UiStrings.T("No modular model active", "Нет активной модульной модели");
            }
            if (mToolTip != null) {
                mToolTip.SetToolTip(this.btnAutoAttachMods, UiStrings.T(
                    "Auto-Modules mode:\n• ON: automatically mounts the weapon attachments required by each animation and mutant armor defaults.\n• OFF: keeps your manual module selection across animation changes.",
                    "Режим авто-модулей:\n• ВКЛ: автоматически подхватывает нужные модули оружия под анимацию и штатную броню мутантов.\n• ВЫКЛ: сохраняет вашу ручную сборку модулей при смене анимаций."
                ));
                mToolTip.SetToolTip(this.btnClearMods, UiStrings.T(
                    "Detach all active modules from the current model",
                    "Снять все активные модули с текущей модели"
                ));
            }
            ApplyButtonStyles();
            UpdateTopPanelHeight();
            RefreshArt();
        }

        private static void SafeDisposeOldFont(Font oldFont, Font newFont) {
            if (oldFont != null && !ReferenceEquals(oldFont, newFont) && !oldFont.Equals(newFont)) {
                oldFont.Dispose();
            }
        }

        private int mAppliedUiScalePct = -1;

        public void ApplyUiScale(float scale) {
            if (mDisposedCustom) return;
            if (mAppliedUiScalePct == MetroTheme.UiScalePct && mFontHeader != null) {
                ApplyButtonStyles();
                UpdateRowWidths();
                return;
            }
            mAppliedUiScalePct = MetroTheme.UiScalePct;

            Font oldHeader   = mFontHeader;
            Font oldSmall    = mFontSmall;
            Font oldBtn      = mFontBtn;
            Font oldCat      = mFontCat;
            Font oldItem     = mFontItem;
            Font oldItemBold = mFontItemBold;
            Font oldPrefix   = mFontPrefix;
            Font oldPath     = mFontPath;
            Font oldPathBold = mFontPathBold;
            Font oldBadge    = mFontBadge;

            mFontHeader   = new Font("Segoe UI Semibold", MetroTheme.SF(8.5F), FontStyle.Regular);
            mFontSmall    = new Font("Consolas", MetroTheme.SF(7.8F), FontStyle.Regular);
            mFontBtn      = new Font("Segoe UI Semibold", MetroTheme.SF(7.8F), FontStyle.Regular);
            mFontCat      = new Font(MetroTheme.FontSectionHdr.FontFamily, MetroTheme.SF(8.2F), MetroTheme.FontSectionHdr.Style);
            mFontItem     = new Font("Segoe UI", MetroTheme.SF(8.5F), FontStyle.Regular);
            mFontItemBold = new Font("Segoe UI Semibold", MetroTheme.SF(8.5F), FontStyle.Regular);
            mFontPrefix   = new Font("Segoe UI", MetroTheme.SF(7.5F), FontStyle.Regular);
            mFontPath     = new Font("Consolas", MetroTheme.SF(7.5F), FontStyle.Regular);
            mFontPathBold = new Font("Consolas", MetroTheme.SF(7.5F), FontStyle.Bold);
            mFontBadge    = new Font("Consolas", MetroTheme.SF(7.2F), FontStyle.Bold);

            this.Font = MetroTheme.FontUi;
            int titleH = Math.Max(26, MetroTheme.S(30));
            int baySz = Math.Max(18, Math.Min(34, titleH - 6));
            this.pnlTitleRow.Height = titleH;
            this.pnlTitleRow.Padding = new Padding(baySz + 10, 3, 6, 3);
            this.lblWeaponTitle.Font = mFontHeader;
            this.lblCountBadge.Font = mFontSmall;
            this.lblCountBadge.Width = Math.Max(MetroTheme.S(52), TextRenderer.MeasureText("99 / 99", mFontSmall).Width + MetroTheme.S(12));

            int tbH = Math.Max(24, MetroTheme.S(28));
            this.pnlToolbarRow.Height = tbH;
            this.btnAutoAttachMods.Font = mFontBtn;
            this.btnAutoAttachMods.TextAlign = ContentAlignment.MiddleLeft;
            this.btnAutoAttachMods.Padding = new Padding(Math.Max(6, MetroTheme.S(8)), 0, 4, 0);
            this.btnResetMods.Font = mFontBtn;
            this.btnClearMods.Font = mFontBtn;

            int hintH = Math.Max(18, MetroTheme.S(24));
            this.lblAutoHint.Height = hintH;
            this.lblAutoHint.Font = mFontSmall;
            this.lblEmptyHint.Font = MetroTheme.FontUi;
            UpdateTopPanelHeight();

            if (mLastItems != null && mLastItems.Count > 0) {
                RebuildItemsList(mLastItems);
            }

            ApplyButtonStyles();
            UpdateRowWidths();

            SafeDisposeOldFont(oldHeader,   mFontHeader);
            SafeDisposeOldFont(oldSmall,    mFontSmall);
            SafeDisposeOldFont(oldBtn,      mFontBtn);
            SafeDisposeOldFont(oldCat,      mFontCat);
            SafeDisposeOldFont(oldItem,     mFontItem);
            SafeDisposeOldFont(oldItemBold, mFontItemBold);
            SafeDisposeOldFont(oldPrefix,   mFontPrefix);
            SafeDisposeOldFont(oldPath,     mFontPath);
            SafeDisposeOldFont(oldPathBold, mFontPathBold);
            SafeDisposeOldFont(oldBadge,    mFontBadge);

            RefreshArt();
        }

        private void ApplyButtonStyles() {
            if (this.btnAutoAttachMods == null) return;
            this.btnAutoAttachMods.Text = mAutoAttachEnabled
                ? UiStrings.T("Auto-Mod: ON", "Авто-модули: ВКЛ")
                : UiStrings.T("Auto-Mod: OFF", "Авто-модули: ВЫКЛ");
            this.btnAutoAttachMods.TextAlign = ContentAlignment.MiddleLeft;
            this.btnAutoAttachMods.Padding = new Padding(Math.Max(6, MetroTheme.S(8)), 0, 4, 0);

            bool isHumanOnly = (mContextKind == ModuleContextKind.HumanCharacter);
            if (this.btnResetMods != null) {
                this.btnResetMods.Text = isHumanOnly
                    ? UiStrings.T("Kit", "Комплект")
                    : UiStrings.T("Reset", "Сброс");
                int measuredReset = TextRenderer.MeasureText(this.btnResetMods.Text, this.btnResetMods.Font).Width + Math.Max(14, MetroTheme.S(16));
                this.btnResetMods.Width = Math.Max(isHumanOnly ? MetroTheme.S(70) : MetroTheme.S(54), measuredReset);
                if (mToolTip != null) {
                    mToolTip.SetToolTip(this.btnResetMods, isHumanOnly
                        ? UiStrings.T(
                            "Equip the canonical SDK helmet, armor, backpack & gear kit for this character",
                            "Надеть канонический комплект шлема, брони и снаряжения для этого персонажа из SDK")
                        : UiStrings.T(
                            "Re-apply recommended modules / kit for the current model and animation",
                            "Применить рекомендуемые модули / комплект для текущей модели и анимации"));
                }
            }
            if (this.btnClearMods != null) {
                int measuredClear = TextRenderer.MeasureText(this.btnClearMods.Text, this.btnClearMods.Font).Width + Math.Max(14, MetroTheme.S(16));
                this.btnClearMods.Width = Math.Max(MetroTheme.S(52), measuredClear);
            }

            if (mAutoAttachEnabled) {
                this.btnAutoAttachMods.Enabled = true;
                this.btnAutoAttachMods.FlatStyle = FlatStyle.Flat;
                this.btnAutoAttachMods.FlatAppearance.BorderSize = 1;
                this.btnAutoAttachMods.Cursor = Cursors.Hand;
                this.btnAutoAttachMods.BackColor = MetroTheme.SurfaceStatusOk;
                this.btnAutoAttachMods.ForeColor = MetroTheme.StatusOk;
                this.btnAutoAttachMods.FlatAppearance.BorderColor = MetroTheme.StatusOk;
                this.btnAutoAttachMods.FlatAppearance.MouseOverBackColor = Color.FromArgb(34, 56, 31);
                this.btnAutoAttachMods.Invalidate();
            } else {
                StyleToggle(this.btnAutoAttachMods, false, true);
            }
            StyleToggle(this.btnResetMods, false, mHasWeapon);
            StyleToggle(this.btnClearMods, false, mHasWeapon && mActiveCount > 0);
        }

        private static void StyleToggle(Button btn, bool active, bool enabled) {
            if (btn == null) return;
            btn.Enabled = enabled;
            btn.FlatStyle = FlatStyle.Flat;
            btn.FlatAppearance.BorderSize = 1;
            btn.Cursor = enabled ? Cursors.Hand : Cursors.Default;
            if (!enabled) {
                btn.BackColor = MetroTheme.SurfaceDisabled;
                btn.ForeColor = MetroTheme.TextDisabled;
                btn.FlatAppearance.BorderColor = MetroTheme.BorderDisabled;
                btn.FlatAppearance.MouseOverBackColor = MetroTheme.SurfaceDisabled;
            } else if (active) {
                btn.BackColor = MetroTheme.SurfaceSelected;
                btn.ForeColor = MetroTheme.AccentHover;
                btn.FlatAppearance.BorderColor = MetroTheme.AccentPrimary;
                btn.FlatAppearance.MouseOverBackColor = Color.FromArgb(74, 51, 34);
            } else {
                btn.BackColor = MetroTheme.SurfaceElevated;
                btn.ForeColor = MetroTheme.TextPrimary;
                btn.FlatAppearance.BorderColor = MetroTheme.BorderStrong;
                btn.FlatAppearance.MouseOverBackColor = MetroTheme.SurfaceHover;
            }
            btn.Invalidate();
        }

        private void OnItemCheckChanged(object sender, EventArgs e) {
            if (mSuppressEvents) return;
            CheckBox chk = sender as CheckBox;
            if (chk == null) return;
            string id = chk.Tag as string;
            if (!string.IsNullOrEmpty(id)) {
                OnAttachmentToggled?.Invoke(id, chk.Checked);
            }
        }

        private void btnAutoAttachMods_Click(object sender, EventArgs e) {
            mAutoAttachEnabled = !mAutoAttachEnabled;
            ApplyButtonStyles();
            OnAutoAttachToggled?.Invoke(mAutoAttachEnabled);
        }

        private void btnResetMods_Click(object sender, EventArgs e) {
            OnResetAutoClicked?.Invoke();
        }

        private void btnClearMods_Click(object sender, EventArgs e) {
            OnClearAllClicked?.Invoke();
        }

        private void cmbGasmaskType_SelectedIndexChanged(object sender, EventArgs e) {
            if (mSuppressEvents) return;
            if (mCmbGasmaskType != null && mCmbGasmaskType.SelectedItem is WeaponAttachSubVariant sv && !string.IsNullOrEmpty(sv.OptionId)) {
                if (OnGasmaskVariantSelected != null) {
                    OnGasmaskVariantSelected.Invoke(sv.OptionId);
                } else {
                    OnAttachmentToggled?.Invoke(sv.OptionId, true);
                }
            }
        }

        private void cmbGasmaskGlass_SelectedIndexChanged(object sender, EventArgs e) {
            if (mSuppressEvents) return;
            if (mCmbGasmaskGlass != null && mCmbGasmaskGlass.SelectedItem is GasmaskGlassOptionItem opt) {
                mGasmaskGlassState = opt.StateIndex;
                OnGasmaskGlassStateChanged?.Invoke(mGasmaskGlassState);
            }
        }
    }
}
