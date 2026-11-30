using System;
using System.Collections.Generic;
using System.Drawing;
using System.Globalization;
using System.Windows.Forms;

namespace MetroEXControls {
    public sealed class ModelTextureItemEntry {
        public string LogicalName;       // Normalized key (e.g. "veh\\veh_ekskavator_01" or bump key)
        public string DisplayName;       // Short filename (e.g. "veh_ekskavator_01")
        public string SourceName;        // Resolved source texture path (e.g. "veh\\veh_ekskavator_01")
        public string BumpName;          // Associated bump logical name (if any)
        public string NativeTiersLabel;  // e.g. "512 / 1024 / 2048" or "512" or "DDS 1024"
        public int[] AvailableDims;      // All selectable dimensions descending (VFS + sub-mips >= 128)
        public int[] NativeVfsDims;      // Exact VFS tier dimensions descending
        public int EffectiveDim;         // Currently active dimension (0 if missing)
        public int OverrideDim;          // 0 = inherit global/fallback; >0 = manual per-texture override
        public int ResolveSource;        // 0=AutoMax, 1=ExactGlobal, 2=MissingFallback, 3=ManualOverride, 4=MissingAsset
        public bool IsBumpRow;           // True when displayed as independent bump row (SyncBump OFF)
        public int MeshCount;            // Number of meshes referencing this texture
        public string HostLabel;         // "Primary", "Attached", etc.
        public string RawMaterialTex;    // Original raw material texture path key for texture variant overrides
        public string ActiveVariant;     // Empty = default, otherwise overridden VFS texture stem
        public string[] AvailableVariants; // Optional sibling VFS texture stems available for swapping
    }

    /// <summary>
    /// Dark-studio Inspector tab for configuring 3D model texture mipmaps (Global Target, Missing-Tier Fallback,
    /// Bump sync toggle, per-texture overrides), texture variant overrides, and exporting model textures.
    /// </summary>
    public class ModelTexturesPanel : UserControl {
        private sealed class MipChoiceItem {
            public int Dim;
            public string Label;
            public override string ToString() { return Label ?? string.Empty; }
        }

        private sealed class VariantChoiceItem {
            public string Value;
            public string Label;
            public override string ToString() { return Label ?? string.Empty; }
        }

        private Panel pnlTop;
        private Panel pnlTitleRow;
        private Label lblTitle;
        private Label lblCountBadge;
        private Panel pnlGlobalRow;
        private Label lblGlobal;
        private DarkComboBox cmbGlobalMip;
        private Panel pnlFallbackRow;
        private Label lblFallback;
        private DarkComboBox cmbFallbackMip;
        private Panel pnlActionsRow;
        private Button btnSyncBump;
        private Button btnResetOverrides;
        private Label lblSummaryHint;

        private Panel pnlListHost;
        private FlowLayoutPanel flpItems;
        private Label lblEmptyHint;

        private Panel pnlExportBox;
        private Label lblExportHeader;
        private Panel pnlExportMipModeWrap;
        private DarkComboBox cmbExportMipMode;
        private CheckBox chkExportFallbackLower;
        private Panel pnlExportBtnWrap;
        private Button btnExportModelTextures;

        private ToolTip mToolTip;
        private Font mFontSmall;
        private Font mFontMono;
        private Font mFontBtn;
        private Font mFontItemName;
        private Font mFontItemMeta;
        private Font mFontBadge;
        private Font mFontCheck;
        private Pen mSepPen;

        private bool mSuppressEvents = false;
        private bool mDisposedCustom = false;
        private int mGlobalTargetDim = 0;
        private int mMissingFallbackDim = 0;
        private bool mSyncBump = true;
        private bool mExportAllMips = false;
        private bool mExportSelectedOnly = false;
        private bool mExportFallbackLower = true;
        private int mOverrideCount = 0;
        private int mFallbackCount = 0;
        private int mMissingCount = 0;
        private List<ModelTextureItemEntry> mItems = new List<ModelTextureItemEntry>();

        public Action<int> OnGlobalMipChanged { get; set; }
        public Action<int> OnFallbackMipChanged { get; set; }
        public Action<bool> OnSyncBumpToggled { get; set; }
        public Action<string, int> OnTextureOverrideChanged { get; set; }
        public Action<string, string> OnTextureVariantChanged { get; set; }
        public Action OnResetOverridesClicked { get; set; }
        public Action<bool, bool, bool> OnExportMipOptionsChanged { get; set; }
        public Action OnExportTexturesClicked { get; set; }

        public ModelTexturesPanel() {
            mFontSmall = new Font("Segoe UI", 8.0F, FontStyle.Regular);
            mFontMono = new Font("Consolas", 7.6F, FontStyle.Regular);
            mFontBtn = new Font("Segoe UI Semibold", 7.8F, FontStyle.Regular);
            mFontItemName = new Font("Segoe UI Semibold", 8.2F, FontStyle.Regular);
            mFontItemMeta = new Font("Consolas", 7.3F, FontStyle.Regular);
            mFontBadge = new Font("Consolas", 7.1F, FontStyle.Bold);
            mFontCheck = new Font("Segoe UI", 8.0F, FontStyle.Regular);
            mSepPen = new Pen(MetroTheme.BorderSubtle, 1.0F);

            InitializeUi();
            PopulateGlobalAndFallbackCombos();
            MetroTheme.Apply(this);
            ApplyDarkSubStyling();
            ApplyLocalization();
        }

        protected override void Dispose(bool disposing) {
            if (disposing && !mDisposedCustom) {
                mDisposedCustom = true;
                if (mToolTip != null) { mToolTip.Dispose(); mToolTip = null; }
                mFontSmall?.Dispose();
                mFontMono?.Dispose();
                mFontBtn?.Dispose();
                mFontItemName?.Dispose();
                mFontItemMeta?.Dispose();
                mFontBadge?.Dispose();
                mFontCheck?.Dispose();
                mSepPen?.Dispose();
            }
            base.Dispose(disposing);
        }

        private void InitializeUi() {
            this.Dock = DockStyle.Fill;
            this.Name = "ModelTexturesPanel";
            this.Padding = new Padding(0);

            this.mToolTip = new ToolTip();
            this.mToolTip.AutoPopDelay = 20000;
            this.mToolTip.InitialDelay = 300;
            this.mToolTip.ReshowDelay = 100;
            this.mToolTip.ShowAlways = true;

            // --- TOP POLICY CONTROLS ---
            this.pnlTop = new Panel();
            this.pnlTop.Dock = DockStyle.Top;
            this.pnlTop.Height = 118;
            this.pnlTop.Padding = new Padding(0, 0, 0, 4);
            this.pnlTop.Name = "pnlTexTop";

            this.pnlTitleRow = new Panel();
            this.pnlTitleRow.Dock = DockStyle.Top;
            this.pnlTitleRow.Height = 18;
            this.pnlTitleRow.Name = "pnlTexTitleRow";

            this.lblTitle = new Label();
            this.lblTitle.Dock = DockStyle.Fill;
            this.lblTitle.Tag = "section";
            this.lblTitle.TextAlign = ContentAlignment.MiddleLeft;
            this.lblTitle.Name = "lblTexTitle";
            this.lblTitle.Text = "MODEL TEXTURES";

            this.lblCountBadge = new Label();
            this.lblCountBadge.Dock = DockStyle.Right;
            this.lblCountBadge.Width = 68;
            this.lblCountBadge.Font = mFontMono;
            this.lblCountBadge.Tag = "accent";
            this.lblCountBadge.TextAlign = ContentAlignment.MiddleRight;
            this.lblCountBadge.Name = "lblTexCountBadge";
            this.lblCountBadge.Text = "0";

            this.pnlTitleRow.Controls.Add(this.lblTitle);
            this.pnlTitleRow.Controls.Add(this.lblCountBadge);

            // Global target row
            this.pnlGlobalRow = new Panel();
            this.pnlGlobalRow.Dock = DockStyle.Top;
            this.pnlGlobalRow.Height = 26;
            this.pnlGlobalRow.Padding = new Padding(0, 2, 0, 2);
            this.pnlGlobalRow.Name = "pnlTexGlobalRow";

            this.lblGlobal = new Label();
            this.lblGlobal.Dock = DockStyle.Left;
            this.lblGlobal.Width = 74;
            this.lblGlobal.Font = mFontSmall;
            this.lblGlobal.Tag = "muted";
            this.lblGlobal.TextAlign = ContentAlignment.MiddleLeft;
            this.lblGlobal.Name = "lblTexGlobal";
            this.lblGlobal.Text = "Global Mip";

            this.cmbGlobalMip = new DarkComboBox();
            this.cmbGlobalMip.Dock = DockStyle.Fill;
            this.cmbGlobalMip.Font = mFontBtn;
            this.cmbGlobalMip.DropDownStyle = ComboBoxStyle.DropDownList;
            this.cmbGlobalMip.TabStop = false;
            this.cmbGlobalMip.Name = "cmbTexGlobalMip";
            this.cmbGlobalMip.SelectedIndexChanged += cmbGlobalMip_SelectedIndexChanged;

            this.pnlGlobalRow.Controls.Add(this.cmbGlobalMip);
            this.pnlGlobalRow.Controls.Add(this.lblGlobal);

            // Fallback row
            this.pnlFallbackRow = new Panel();
            this.pnlFallbackRow.Dock = DockStyle.Top;
            this.pnlFallbackRow.Height = 26;
            this.pnlFallbackRow.Padding = new Padding(0, 2, 0, 2);
            this.pnlFallbackRow.Name = "pnlTexFallbackRow";

            this.lblFallback = new Label();
            this.lblFallback.Dock = DockStyle.Left;
            this.lblFallback.Width = 74;
            this.lblFallback.Font = mFontSmall;
            this.lblFallback.Tag = "muted";
            this.lblFallback.TextAlign = ContentAlignment.MiddleLeft;
            this.lblFallback.Name = "lblTexFallback";
            this.lblFallback.Text = "If Missing";

            this.cmbFallbackMip = new DarkComboBox();
            this.cmbFallbackMip.Dock = DockStyle.Fill;
            this.cmbFallbackMip.Font = mFontBtn;
            this.cmbFallbackMip.DropDownStyle = ComboBoxStyle.DropDownList;
            this.cmbFallbackMip.TabStop = false;
            this.cmbFallbackMip.Name = "cmbTexFallbackMip";
            this.cmbFallbackMip.SelectedIndexChanged += cmbFallbackMip_SelectedIndexChanged;

            this.pnlFallbackRow.Controls.Add(this.cmbFallbackMip);
            this.pnlFallbackRow.Controls.Add(this.lblFallback);

            // Bump sync + Reset overrides row
            this.pnlActionsRow = new Panel();
            this.pnlActionsRow.Dock = DockStyle.Top;
            this.pnlActionsRow.Height = 26;
            this.pnlActionsRow.Padding = new Padding(0, 2, 0, 2);
            this.pnlActionsRow.Name = "pnlTexActionsRow";

            this.btnSyncBump = new Button();
            this.btnSyncBump.Dock = DockStyle.Fill;
            this.btnSyncBump.Font = mFontBtn;
            this.btnSyncBump.FlatStyle = FlatStyle.Flat;
            this.btnSyncBump.Padding = Padding.Empty;
            this.btnSyncBump.TabStop = false;
            this.btnSyncBump.Name = "btnTexSyncBump";
            this.btnSyncBump.Text = "Bump: Synced";
            this.btnSyncBump.Click += btnSyncBump_Click;

            this.btnResetOverrides = new Button();
            this.btnResetOverrides.Dock = DockStyle.Right;
            this.btnResetOverrides.Width = 68;
            this.btnResetOverrides.Font = mFontBtn;
            this.btnResetOverrides.FlatStyle = FlatStyle.Flat;
            this.btnResetOverrides.Padding = Padding.Empty;
            this.btnResetOverrides.TabStop = false;
            this.btnResetOverrides.Name = "btnTexResetOverrides";
            this.btnResetOverrides.Text = "Reset";
            this.btnResetOverrides.Click += btnResetOverrides_Click;

            this.pnlActionsRow.Controls.Add(this.btnSyncBump);
            this.pnlActionsRow.Controls.Add(this.btnResetOverrides);

            // Summary status hint
            this.lblSummaryHint = new Label();
            this.lblSummaryHint.Dock = DockStyle.Top;
            this.lblSummaryHint.Height = 18;
            this.lblSummaryHint.Font = mFontMono;
            this.lblSummaryHint.Tag = "muted";
            this.lblSummaryHint.AutoEllipsis = true;
            this.lblSummaryHint.UseMnemonic = false;
            this.lblSummaryHint.TextAlign = ContentAlignment.MiddleLeft;
            this.lblSummaryHint.Name = "lblTexSummaryHint";
            this.lblSummaryHint.Text = string.Empty;

            // Dock Top inner-first -> outer-last
            this.pnlTop.Controls.Add(this.lblSummaryHint);
            this.pnlTop.Controls.Add(this.pnlActionsRow);
            this.pnlTop.Controls.Add(this.pnlFallbackRow);
            this.pnlTop.Controls.Add(this.pnlGlobalRow);
            this.pnlTop.Controls.Add(this.pnlTitleRow);

            // --- BOTTOM EXPORT BOX ---
            this.pnlExportBox = new Panel();
            this.pnlExportBox.Dock = DockStyle.Bottom;
            this.pnlExportBox.Height = 104;
            this.pnlExportBox.Padding = new Padding(0, 6, 0, 0);
            this.pnlExportBox.Name = "pnlTexExportBox";
            this.pnlExportBox.Paint += pnlExportBox_Paint;

            this.lblExportHeader = new Label();
            this.lblExportHeader.Dock = DockStyle.Top;
            this.lblExportHeader.Height = 16;
            this.lblExportHeader.Tag = "section";
            this.lblExportHeader.TextAlign = ContentAlignment.MiddleLeft;
            this.lblExportHeader.Name = "lblTexExportHeader";
            this.lblExportHeader.Text = "EXPORT MIPMAPS";

            this.pnlExportMipModeWrap = new Panel();
            this.pnlExportMipModeWrap.Dock = DockStyle.Top;
            this.pnlExportMipModeWrap.Height = 26;
            this.pnlExportMipModeWrap.Padding = new Padding(0, 2, 0, 2);
            this.pnlExportMipModeWrap.Name = "pnlTexExportMipModeWrap";

            this.cmbExportMipMode = new DarkComboBox();
            this.cmbExportMipMode.Dock = DockStyle.Fill;
            this.cmbExportMipMode.DropDownStyle = ComboBoxStyle.DropDownList;
            this.cmbExportMipMode.Font = mFontCheck;
            this.cmbExportMipMode.Name = "cmbTexExportMipMode";
            this.cmbExportMipMode.SelectedIndexChanged += cmbExportMipMode_SelectedIndexChanged;
            this.pnlExportMipModeWrap.Controls.Add(this.cmbExportMipMode);

            this.chkExportFallbackLower = new CheckBox();
            this.chkExportFallbackLower.Dock = DockStyle.Top;
            this.chkExportFallbackLower.Height = 20;
            this.chkExportFallbackLower.Padding = new Padding(4, 0, 0, 0);
            this.chkExportFallbackLower.Font = mFontCheck;
            this.chkExportFallbackLower.UseMnemonic = false;
            this.chkExportFallbackLower.Checked = true;
            this.chkExportFallbackLower.Enabled = false;
            this.chkExportFallbackLower.Name = "chkTexExportFallbackLower";
            this.chkExportFallbackLower.Text = "Fallback to lower if missing";
            this.chkExportFallbackLower.CheckedChanged += chkExportFallbackLower_CheckedChanged;

            this.pnlExportBtnWrap = new Panel();
            this.pnlExportBtnWrap.Dock = DockStyle.Bottom;
            this.pnlExportBtnWrap.Height = 30;
            this.pnlExportBtnWrap.Padding = new Padding(0, 4, 0, 0);
            this.pnlExportBtnWrap.Name = "pnlTexExportBtnWrap";

            this.btnExportModelTextures = new Button();
            this.btnExportModelTextures.Dock = DockStyle.Fill;
            this.btnExportModelTextures.Tag = "accent";
            this.btnExportModelTextures.Name = "btnExportModelTextures";
            this.btnExportModelTextures.Text = "Export Model Textures...";
            this.btnExportModelTextures.Enabled = false;
            this.btnExportModelTextures.Click += btnExportModelTextures_Click;

            this.pnlExportBtnWrap.Controls.Add(this.btnExportModelTextures);

            this.pnlExportBox.Controls.Add(this.chkExportFallbackLower);
            this.pnlExportBox.Controls.Add(this.pnlExportMipModeWrap);
            this.pnlExportBox.Controls.Add(this.lblExportHeader);
            this.pnlExportBox.Controls.Add(this.pnlExportBtnWrap);

            // --- CENTER SCROLLABLE LIST ---
            this.pnlListHost = new Panel();
            this.pnlListHost.Dock = DockStyle.Fill;
            this.pnlListHost.Padding = new Padding(1);
            this.pnlListHost.Name = "pnlTexListHost";

            this.flpItems = new FlowLayoutPanel();
            this.flpItems.Dock = DockStyle.Fill;
            this.flpItems.FlowDirection = FlowDirection.TopDown;
            this.flpItems.WrapContents = false;
            this.flpItems.AutoScroll = true;
            this.flpItems.HorizontalScroll.Maximum = 0;
            this.flpItems.HorizontalScroll.Enabled = false;
            this.flpItems.HorizontalScroll.Visible = false;
            this.flpItems.Padding = new Padding(4, 4, 4, 4);
            this.flpItems.Name = "flpTexItems";
            this.flpItems.SizeChanged += (s, e) => UpdateRowWidths();
            DarkTitleBar.ApplyDarkExplorerTheme(this.flpItems);

            this.lblEmptyHint = new Label();
            this.lblEmptyHint.Dock = DockStyle.Fill;
            this.lblEmptyHint.TextAlign = ContentAlignment.MiddleCenter;
            this.lblEmptyHint.Tag = "muted";
            this.lblEmptyHint.Padding = new Padding(12);
            this.lblEmptyHint.Name = "lblTexEmptyHint";
            this.lblEmptyHint.Visible = true;

            this.pnlListHost.Controls.Add(this.flpItems);
            this.pnlListHost.Controls.Add(this.lblEmptyHint);

            // Assemble root (Fill first, then Top & Bottom)
            this.Controls.Add(this.pnlListHost);
            this.Controls.Add(this.pnlTop);
            this.Controls.Add(this.pnlExportBox);
        }

        private void pnlExportBox_Paint(object sender, PaintEventArgs e) {
            if (!mDisposedCustom && mSepPen != null) {
                e.Graphics.DrawLine(mSepPen, 0, 1, this.pnlExportBox.Width, 1);
            }
        }

        private void PopulateGlobalAndFallbackCombos() {
            mSuppressEvents = true;
            try {
                this.cmbGlobalMip.BeginUpdate();
                this.cmbGlobalMip.Items.Clear();
                this.cmbGlobalMip.Items.Add(new MipChoiceItem { Dim = 0, Label = UiStrings.T("Auto (Max)", "Авто (Макс.)") });
                this.cmbGlobalMip.Items.Add(new MipChoiceItem { Dim = 2048, Label = "2048 px" });
                this.cmbGlobalMip.Items.Add(new MipChoiceItem { Dim = 1024, Label = "1024 px" });
                this.cmbGlobalMip.Items.Add(new MipChoiceItem { Dim = 512, Label = "512 px" });
                this.cmbGlobalMip.Items.Add(new MipChoiceItem { Dim = 256, Label = "256 px" });
                this.cmbGlobalMip.Items.Add(new MipChoiceItem { Dim = 128, Label = "128 px" });
                this.cmbGlobalMip.EndUpdate();
                SelectComboByDim(this.cmbGlobalMip, mGlobalTargetDim);

                this.cmbFallbackMip.BeginUpdate();
                this.cmbFallbackMip.Items.Clear();
                this.cmbFallbackMip.Items.Add(new MipChoiceItem { Dim = 0, Label = UiStrings.T("Max Available", "Макс. доступный") });
                this.cmbFallbackMip.Items.Add(new MipChoiceItem { Dim = 1024, Label = "1024 px" });
                this.cmbFallbackMip.Items.Add(new MipChoiceItem { Dim = 512, Label = "512 px" });
                this.cmbFallbackMip.Items.Add(new MipChoiceItem { Dim = 256, Label = "256 px" });
                this.cmbFallbackMip.Items.Add(new MipChoiceItem { Dim = 128, Label = "128 px" });
                this.cmbFallbackMip.EndUpdate();
                SelectComboByDim(this.cmbFallbackMip, mMissingFallbackDim);
            } finally {
                mSuppressEvents = false;
            }
            this.cmbGlobalMip.Invalidate();
            this.cmbFallbackMip.Invalidate();
        }

        private static void SelectComboByDim(ComboBox cmb, int dim) {
            int found = 0;
            for (int i = 0; i < cmb.Items.Count; ++i) {
                if (cmb.Items[i] is MipChoiceItem item && item.Dim == dim) {
                    found = i;
                    break;
                }
            }
            if (cmb.Items.Count > 0 && cmb.SelectedIndex != found) {
                cmb.SelectedIndex = found;
            }
        }

        public void SetExportMipOptions(bool allMips, bool selectedOnly, bool fallbackLower) {
            if (allMips && selectedOnly) {
                selectedOnly = false;
            }
            mExportAllMips = allMips;
            mExportSelectedOnly = selectedOnly;
            mExportFallbackLower = fallbackLower;
            mSuppressEvents = true;
            try {
                if (this.cmbExportMipMode != null && this.cmbExportMipMode.Items.Count >= 3) {
                    this.cmbExportMipMode.SelectedIndex = mExportAllMips ? 2 : (mExportSelectedOnly ? 1 : 0);
                }
                this.chkExportFallbackLower.Checked = mExportFallbackLower;
                this.chkExportFallbackLower.Enabled = mExportSelectedOnly;
                this.chkExportFallbackLower.Invalidate();
            } finally {
                mSuppressEvents = false;
            }
        }

        public void SetState(int globalTargetDim, int missingFallbackDim, bool syncBump, IList<ModelTextureItemEntry> items) {
            mGlobalTargetDim = globalTargetDim;
            mMissingFallbackDim = missingFallbackDim;
            mSyncBump = syncBump;

            mItems.Clear();
            mOverrideCount = 0;
            mFallbackCount = 0;
            mMissingCount = 0;
            if (items != null) {
                for (int i = 0; i < items.Count; ++i) {
                    ModelTextureItemEntry entry = items[i];
                    if (entry == null) continue;
                    mItems.Add(entry);
                    if (entry.OverrideDim > 0 || !string.IsNullOrEmpty(entry.ActiveVariant)) mOverrideCount++;
                    if (entry.ResolveSource == 2) mFallbackCount++;
                    if (entry.ResolveSource == 4) mMissingCount++;
                }
            }

            mSuppressEvents = true;
            try {
                SelectComboByDim(this.cmbGlobalMip, mGlobalTargetDim);
                SelectComboByDim(this.cmbFallbackMip, mMissingFallbackDim);
                this.cmbFallbackMip.Enabled = (mGlobalTargetDim > 0);
                this.cmbGlobalMip.Invalidate();
                this.cmbFallbackMip.Invalidate();
            } finally {
                mSuppressEvents = false;
            }

            UpdateSummaryText();
            RebuildItemsList();
            ApplyButtonStyles();
        }

        private void UpdateSummaryText() {
            int total = mItems.Count;
            this.lblCountBadge.Text = total.ToString(CultureInfo.InvariantCulture) + " " + UiStrings.T("tex", "текст.");
            if (total == 0) {
                this.lblSummaryHint.Text = UiStrings.T("No textures on active LOD", "Нет текстур на текущем LOD");
                this.lblSummaryHint.ForeColor = MetroTheme.TextSecondary;
                return;
            }

            List<string> parts = new List<string>();
            if (mGlobalTargetDim == 0) {
                parts.Add(UiStrings.T("Global: Auto (Max)", "Глобально: Авто"));
            } else {
                parts.Add(UiStrings.T("Target: ", "Цель: ") + mGlobalTargetDim + "px");
            }
            if (mFallbackCount > 0) {
                parts.Add(mFallbackCount + " " + UiStrings.T("fallback", "резерв"));
            }
            if (mOverrideCount > 0) {
                parts.Add(mOverrideCount + " " + UiStrings.T("manual", "ручн."));
            }
            if (mMissingCount > 0) {
                parts.Add(mMissingCount + " " + UiStrings.T("missing", "нет"));
            }
            this.lblSummaryHint.Text = string.Join("  |  ", parts);
            if (mMissingCount > 0) {
                this.lblSummaryHint.ForeColor = MetroTheme.StatusErr;
            } else if (mOverrideCount > 0) {
                this.lblSummaryHint.ForeColor = MetroTheme.AccentPrimary;
            } else if (mFallbackCount > 0) {
                this.lblSummaryHint.ForeColor = MetroTheme.StatusWarn;
            } else {
                this.lblSummaryHint.ForeColor = MetroTheme.StatusOk;
            }
        }

        private static bool ArrayContains(int[] arr, int val) {
            if (arr == null) return false;
            for (int i = 0; i < arr.Length; ++i) {
                if (arr[i] == val) return true;
            }
            return false;
        }

        private void RebuildItemsList() {
            mSuppressEvents = true;
            this.flpItems.SuspendLayout();
            try {
                while (this.flpItems.Controls.Count > 0) {
                    Control c = this.flpItems.Controls[0];
                    this.flpItems.Controls.RemoveAt(0);
                    c.Dispose();
                }

                bool hasItems = (mItems.Count > 0);
                this.flpItems.Visible = hasItems;
                this.lblEmptyHint.Visible = !hasItems;
                this.btnExportModelTextures.Enabled = hasItems;
                if (!hasItems) return;

                int rowW = Math.Max(190, this.flpItems.ClientSize.Width - SystemInformation.VerticalScrollBarWidth - 10);
                int topH = Math.Max(18, MetroTheme.S(20));
                int lineH = Math.Max(22, MetroTheme.S(24));

                for (int i = 0; i < mItems.Count; ++i) {
                    ModelTextureItemEntry entry = mItems[i];
                    bool hasVariants = !entry.IsBumpRow && !string.IsNullOrEmpty(entry.RawMaterialTex) &&
                                       entry.AvailableVariants != null && entry.AvailableVariants.Length > 0;
                    bool hasVariantOverride = !string.IsNullOrEmpty(entry.ActiveVariant);

                    Panel row = new Panel();
                    row.Size = new Size(rowW, hasVariants ? (topH + lineH * 2 + 12) : (topH + lineH + 10));
                    row.Margin = new Padding(0, 2, 0, 2);
                    row.Padding = new Padding(6, 4, 6, 4);
                    if (entry.ResolveSource == 3 || hasVariantOverride) {
                        row.BackColor = Color.FromArgb(52, 37, 24); // warm amber tint for manual override
                    } else if (entry.ResolveSource == 2) {
                        row.BackColor = Color.FromArgb(44, 36, 22); // warm brass tint for fallback
                    } else if (entry.ResolveSource == 4) {
                        row.BackColor = Color.FromArgb(48, 26, 24); // warm rust-red tint for missing asset
                    } else {
                        row.BackColor = MetroTheme.SurfacePanel;
                    }

                    // Top line: Texture name + resolve badge
                    Panel topLine = new Panel();
                    topLine.Dock = DockStyle.Top;
                    topLine.Height = topH;
                    topLine.BackColor = Color.Transparent;

                    Label lblName = new Label();
                    lblName.Dock = DockStyle.Fill;
                    lblName.Font = mFontItemName;
                    lblName.ForeColor = entry.IsBumpRow ? MetroTheme.TextSecondary : MetroTheme.TextPrimary;
                    lblName.BackColor = Color.Transparent;
                    lblName.AutoEllipsis = true;
                    lblName.UseMnemonic = false;
                    lblName.TextAlign = ContentAlignment.MiddleLeft;
                    lblName.Text = entry.IsBumpRow ? ("[BUMP] " + (entry.DisplayName ?? entry.LogicalName)) : (entry.DisplayName ?? entry.LogicalName);

                    Label lblBadge = new Label();
                    lblBadge.Dock = DockStyle.Right;
                    lblBadge.Width = Math.Max(68, MetroTheme.S(74));
                    lblBadge.Font = mFontBadge;
                    lblBadge.BackColor = Color.Transparent;
                    lblBadge.TextAlign = ContentAlignment.MiddleRight;
                    lblBadge.UseMnemonic = false;
                    if (hasVariantOverride) {
                        lblBadge.Text = UiStrings.T("VARIANT", "ВАРИАНТ");
                        lblBadge.ForeColor = MetroTheme.AccentPrimary;
                    } else {
                        switch (entry.ResolveSource) {
                            case 3: // ManualOverride
                                lblBadge.Text = UiStrings.T("MANUAL", "РУЧН.");
                                lblBadge.ForeColor = MetroTheme.AccentPrimary;
                                break;
                            case 2: // MissingFallback
                                lblBadge.Text = UiStrings.T("FALLBACK", "РЕЗЕРВ");
                                lblBadge.ForeColor = MetroTheme.StatusWarn;
                                break;
                            case 1: // ExactGlobal
                                lblBadge.Text = entry.EffectiveDim > 0 ? (entry.EffectiveDim + "px") : "OK";
                                lblBadge.ForeColor = MetroTheme.StatusOk;
                                break;
                            case 4: // MissingAsset
                                lblBadge.Text = UiStrings.T("MISSING", "НЕТ");
                                lblBadge.ForeColor = MetroTheme.StatusErr;
                                break;
                            default: // AutoMax
                                lblBadge.Text = entry.EffectiveDim > 0 ? ("AUTO " + entry.EffectiveDim) : "AUTO";
                                lblBadge.ForeColor = MetroTheme.StatusOk;
                                break;
                        }
                    }

                    topLine.Controls.Add(lblName);
                    topLine.Controls.Add(lblBadge);

                    // Middle/bottom line: VFS tiers info + per-texture resolution selector
                    Panel botLine = new Panel();
                    botLine.Dock = DockStyle.Top;
                    botLine.Height = lineH;
                    botLine.BackColor = Color.Transparent;

                    Label lblTiers = new Label();
                    lblTiers.Dock = DockStyle.Fill;
                    lblTiers.Font = mFontItemMeta;
                    lblTiers.ForeColor = MetroTheme.TextSecondary;
                    lblTiers.BackColor = Color.Transparent;
                    lblTiers.AutoEllipsis = true;
                    lblTiers.UseMnemonic = false;
                    lblTiers.TextAlign = ContentAlignment.MiddleLeft;
                    lblTiers.Text = string.IsNullOrEmpty(entry.NativeTiersLabel)
                        ? UiStrings.T("VFS: none", "VFS: нет")
                        : ("VFS: " + entry.NativeTiersLabel);

                    DarkComboBox cmb = new DarkComboBox();
                    cmb.Name = "cmbTexItem_" + i.ToString(CultureInfo.InvariantCulture);
                    cmb.Dock = DockStyle.Right;
                    cmb.Width = Math.Max(96, MetroTheme.S(102));
                    cmb.Font = mFontItemMeta;
                    cmb.DropDownStyle = ComboBoxStyle.DropDownList;
                    cmb.TabStop = false;
                    cmb.Tag = entry.LogicalName;

                    string inheritStr = (entry.OverrideDim == 0 && entry.EffectiveDim > 0)
                        ? (UiStrings.T("Auto (", "Общ. (") + entry.EffectiveDim + ")")
                        : UiStrings.T("Inherit", "Общий");
                    cmb.Items.Add(new MipChoiceItem { Dim = 0, Label = inheritStr });

                    if (entry.AvailableDims != null) {
                        for (int dIdx = 0; dIdx < entry.AvailableDims.Length; ++dIdx) {
                            int dim = entry.AvailableDims[dIdx];
                            bool isNative = ArrayContains(entry.NativeVfsDims, dim);
                            string dLabel = isNative
                                ? (dim.ToString(CultureInfo.InvariantCulture) + " px")
                                : (dim.ToString(CultureInfo.InvariantCulture) + " (mip)");
                            cmb.Items.Add(new MipChoiceItem { Dim = dim, Label = dLabel });
                        }
                    }

                    SelectComboByDim(cmb, entry.OverrideDim);
                    cmb.Enabled = (entry.AvailableDims != null && entry.AvailableDims.Length > 0);
                    cmb.SelectedIndexChanged += OnItemMipComboChanged;

                    string tip = (entry.LogicalName ?? string.Empty);
                    if (!string.IsNullOrEmpty(entry.SourceName) && !string.Equals(entry.SourceName, entry.LogicalName, StringComparison.OrdinalIgnoreCase)) {
                        tip += "\nSource: " + entry.SourceName;
                    }
                    if (!string.IsNullOrEmpty(entry.ActiveVariant)) {
                        tip += "\nVariant override: " + entry.ActiveVariant;
                    }
                    if (!string.IsNullOrEmpty(entry.BumpName)) {
                        tip += "\nBump: " + entry.BumpName;
                    }
                    tip += "\nVFS tiers: " + (string.IsNullOrEmpty(entry.NativeTiersLabel) ? "none" : entry.NativeTiersLabel);
                    if (entry.EffectiveDim > 0) {
                        tip += "\nActive mip: " + entry.EffectiveDim + " px";
                    }
                    if (entry.MeshCount > 0) {
                        tip += "\nMeshes: " + entry.MeshCount;
                    }
                    if (!string.IsNullOrEmpty(entry.HostLabel)) {
                        tip += " (" + entry.HostLabel + ")";
                    }
                    if (mToolTip != null) {
                        mToolTip.SetToolTip(lblName, tip);
                        mToolTip.SetToolTip(lblTiers, tip);
                        mToolTip.SetToolTip(cmb, tip);
                    }

                    botLine.Controls.Add(lblTiers);
                    botLine.Controls.Add(cmb);

                    Panel varLine = null;
                    if (hasVariants) {
                        varLine = new Panel();
                        varLine.Dock = DockStyle.Top;
                        varLine.Height = lineH;
                        varLine.Padding = new Padding(0, 2, 0, 0);
                        varLine.BackColor = Color.Transparent;

                        Label lblVar = new Label();
                        lblVar.Dock = DockStyle.Left;
                        lblVar.Font = mFontItemMeta;
                        lblVar.ForeColor = MetroTheme.TextSecondary;
                        lblVar.BackColor = Color.Transparent;
                        lblVar.UseMnemonic = false;
                        lblVar.TextAlign = ContentAlignment.MiddleLeft;
                        lblVar.Text = UiStrings.T("Variant:", "Вариант:");
                        lblVar.Width = Math.Max(MetroTheme.S(58), TextRenderer.MeasureText(lblVar.Text, mFontItemMeta).Width + MetroTheme.S(8));

                        DarkComboBox cmbVar = new DarkComboBox();
                        cmbVar.Name = "cmbTexVariant_" + i.ToString(CultureInfo.InvariantCulture);
                        cmbVar.Dock = DockStyle.Fill;
                        cmbVar.Font = mFontItemMeta;
                        cmbVar.DropDownStyle = ComboBoxStyle.DropDownList;
                        cmbVar.TabStop = false;
                        cmbVar.Tag = entry.RawMaterialTex;

                        cmbVar.Items.Add(new VariantChoiceItem {
                            Value = string.Empty,
                            Label = UiStrings.T("(Default)", "(По умолчанию)")
                        });
                        int selVarIdx = 0;
                        for (int vIdx = 0; vIdx < entry.AvailableVariants.Length; ++vIdx) {
                            string vStem = entry.AvailableVariants[vIdx];
                            if (string.IsNullOrEmpty(vStem)) continue;
                            int slash = vStem.LastIndexOfAny(new[] { '\\', '/' });
                            string shortLabel = (slash >= 0 && slash + 1 < vStem.Length) ? vStem.Substring(slash + 1) : vStem;
                            cmbVar.Items.Add(new VariantChoiceItem { Value = vStem, Label = shortLabel });
                            if (!string.IsNullOrEmpty(entry.ActiveVariant) &&
                                string.Equals(vStem, entry.ActiveVariant, StringComparison.OrdinalIgnoreCase)) {
                                selVarIdx = cmbVar.Items.Count - 1;
                            }
                        }
                        cmbVar.SelectedIndex = selVarIdx;
                        cmbVar.SelectedIndexChanged += OnItemVariantComboChanged;
                        if (mToolTip != null) {
                            mToolTip.SetToolTip(cmbVar, UiStrings.T(
                                "Swap this material's texture with an alternate VFS variant (applies live in viewport & FBX/Scene export).",
                                "Заменить текстуру этого материала на другой вариант из VFS (сразу применяется во вьюпорте и при экспорте FBX/сцены)."));
                        }

                        varLine.Controls.Add(cmbVar);
                        varLine.Controls.Add(lblVar);
                    }

                    // Dock Top order: inner-most added first, top-most added last
                    if (varLine != null) {
                        row.Controls.Add(varLine);
                    }
                    row.Controls.Add(botLine);
                    row.Controls.Add(topLine);
                    this.flpItems.Controls.Add(row);
                }
            } finally {
                this.flpItems.ResumeLayout(true);
                mSuppressEvents = false;
            }
        }

        private void UpdateRowWidths() {
            if (this.flpItems == null || this.flpItems.Controls.Count == 0) return;
            int rowW = Math.Max(190, this.flpItems.ClientSize.Width - SystemInformation.VerticalScrollBarWidth - 10);
            this.flpItems.SuspendLayout();
            foreach (Control c in this.flpItems.Controls) {
                if (c.Width != rowW) {
                    c.Width = rowW;
                }
            }
            this.flpItems.ResumeLayout(true);
        }

        public void ApplyDarkSubStyling() {
            this.BackColor = MetroTheme.SurfacePanel;
            this.pnlTop.BackColor = MetroTheme.SurfacePanel;
            this.pnlTitleRow.BackColor = MetroTheme.SurfacePanel;
            this.pnlGlobalRow.BackColor = MetroTheme.SurfacePanel;
            this.pnlFallbackRow.BackColor = MetroTheme.SurfacePanel;
            this.pnlActionsRow.BackColor = MetroTheme.SurfacePanel;
            this.pnlExportBox.BackColor = MetroTheme.SurfacePanel;
            this.pnlExportMipModeWrap.BackColor = MetroTheme.SurfacePanel;
            this.pnlExportBtnWrap.BackColor = MetroTheme.SurfacePanel;
            this.pnlListHost.BackColor = MetroTheme.BorderSubtle;
            this.flpItems.BackColor = MetroTheme.SurfaceInput;
            this.lblEmptyHint.BackColor = MetroTheme.SurfaceInput;
            this.lblEmptyHint.ForeColor = MetroTheme.TextSecondary;

            MetroTheme.EnableDarkDisabledButton(this.btnSyncBump);
            MetroTheme.EnableDarkDisabledButton(this.btnResetOverrides);
            MetroTheme.EnableDarkDisabledButton(this.btnExportModelTextures);
            MetroTheme.EnableDarkDisabledCheckBox(this.chkExportFallbackLower);
            ApplyButtonStyles();
        }

        public void ApplyLocalization() {
            this.lblTitle.Text = UiStrings.T("MODEL TEXTURES", "ТЕКСТУРЫ МОДЕЛИ");
            this.lblGlobal.Text = UiStrings.T("Global Mip", "Глоб. mip");
            this.lblFallback.Text = UiStrings.T("If Missing", "Если нет");
            this.btnResetOverrides.Text = UiStrings.T("Reset", "Сброс");
            this.lblExportHeader.Text = UiStrings.T("EXPORT MIPMAPS", "ЭКСПОРТ MIPMAP'ОВ");
            mSuppressEvents = true;
            try {
                this.cmbExportMipMode.Items.Clear();
                this.cmbExportMipMode.Items.Add(UiStrings.T("Highest mipmap (default)", "Максимальный (по умолч.)"));
                this.cmbExportMipMode.Items.Add(UiStrings.T("Selected mipmap only", "Только выбранный mipmap"));
                this.cmbExportMipMode.Items.Add(UiStrings.T("All mipmaps (full chain)", "Все mipmap'ы (цепочка)"));
                this.cmbExportMipMode.SelectedIndex = mExportAllMips ? 2 : (mExportSelectedOnly ? 1 : 0);
            } finally {
                mSuppressEvents = false;
            }
            this.chkExportFallbackLower.Text = UiStrings.T("Fallback to lower if missing", "Заменять на меньший, если нет");
            this.btnExportModelTextures.Text = UiStrings.T("Export Model Textures...", "Экспорт текстур модели...");
            this.lblEmptyHint.Text = UiStrings.T(
                "Select a 3D model to inspect its textures and choose mipmap resolutions (2048 / 1024 / 512 / 256 / 128).",
                "Откройте 3D-модель, чтобы настроить разрешение mipmap'ов (2048 / 1024 / 512 / 256 / 128) глобально или для каждой текстуры."
            );

            PopulateGlobalAndFallbackCombos();
            UpdateSummaryText();
            RebuildItemsList();
            ApplyButtonStyles();

            if (mToolTip != null) {
                mToolTip.SetToolTip(this.cmbGlobalMip, UiStrings.T(
                    "Global target mipmap resolution for all textures on this model (e.g. 2048, 1024, 512).\nAuto (Max) loads the highest native tier available in VFS.",
                    "Глобальное целевое разрешение mipmap для всех текстур модели (2048, 1024, 512 и т.д.).\nАвто (Макс.) загружает максимальный доступный тир из архива."));
                mToolTip.SetToolTip(this.cmbFallbackMip, UiStrings.T(
                    "Fallback mipmap applied to all textures that do NOT have the chosen Global Mip tier in VFS (e.g. Global=2048 while a texture only has 512).\nYou can still override any individual texture below.",
                    "Резервный mipmap для всех текстур, у которых отсутствует выбранный глобальный тир (например, стоит 2048, а у текстуры есть только 512).\nЛюбую текстуру всё равно можно переопределить отдельно в списке ниже."));
                mToolTip.SetToolTip(this.btnSyncBump, UiStrings.T(
                    "Sync Bump/Normal map resolution with its Albedo texture, or unlock separate per-bump mipmap rows.",
                    "Синхронизировать разрешение карт нормалей (Bump) с основной текстурой (Albedo) или настраивать их отдельными строками."));
                mToolTip.SetToolTip(this.btnResetOverrides, UiStrings.T(
                    "Clear all per-texture manual mipmap overrides and return to Global + Fallback rules.",
                    "Сбросить все ручные переопределения текстур и вернуться к глобальному правилу."));
                mToolTip.SetToolTip(this.cmbExportMipMode, UiStrings.T(
                    "Choose which mipmap tiers are exported (synced with Settings):\n• Highest (default): single best resolution.\n• Selected only: strictly the mipmap chosen above.\n• All mipmaps: every available tier as separate files.",
                    "Режим выгрузки mipmap-уровней (синхронизирован с Настройками):\n• Максимальный — одно лучшее разрешение.\n• Только выбранный — строго размер, выбранный выше.\n• Все mipmap'ы — все доступные тиры отдельными файлами."));
                mToolTip.SetToolTip(this.chkExportFallbackLower, UiStrings.T(
                    "When 'Selected mipmap only' is chosen:\n• Checked: if a texture lacks the selected higher tier, export its lower fallback tier.\n• Unchecked: strictly skip textures that lack the selected tier.",
                    "В режиме «Только выбранный mipmap»:\n• Вкл: если у текстуры нет выбранного большего тира — выгрузить меньший доступный.\n• Выкл: пропускать текстуры, у которых нет выбранного тира."));
                mToolTip.SetToolTip(this.btnExportModelTextures, UiStrings.T(
                    "Export all textures of the currently displayed model LOD to a folder using your active format and mipmap options.",
                    "Экспортировать все текстуры текущей модели (активного LOD) в выбранную папку с учётом формата и настроек mipmap'ов."));
            }
        }

        private static void SafeDisposeOldFont(Font oldFont, Font newFont) {
            if (oldFont != null && !ReferenceEquals(oldFont, newFont) && !oldFont.Equals(newFont)) {
                oldFont.Dispose();
            }
        }

        private int mAppliedUiScalePct = -1;

        public void ApplyUiScale(float scale) {
            if (mDisposedCustom) return;
            if (mAppliedUiScalePct == MetroTheme.UiScalePct && mFontSmall != null) {
                return;
            }
            mAppliedUiScalePct = MetroTheme.UiScalePct;

            Font oldSmall    = mFontSmall;
            Font oldMono     = mFontMono;
            Font oldBtn      = mFontBtn;
            Font oldItemName = mFontItemName;
            Font oldItemMeta = mFontItemMeta;
            Font oldBadge    = mFontBadge;
            Font oldCheck    = mFontCheck;

            mFontSmall    = new Font("Segoe UI", MetroTheme.SF(8.0F), FontStyle.Regular);
            mFontMono     = new Font("Consolas", MetroTheme.SF(7.6F), FontStyle.Regular);
            mFontBtn      = new Font("Segoe UI Semibold", MetroTheme.SF(7.8F), FontStyle.Regular);
            mFontItemName = new Font("Segoe UI Semibold", MetroTheme.SF(8.2F), FontStyle.Regular);
            mFontItemMeta = new Font("Consolas", MetroTheme.SF(7.3F), FontStyle.Regular);
            mFontBadge    = new Font("Consolas", MetroTheme.SF(7.1F), FontStyle.Bold);
            mFontCheck    = new Font("Segoe UI", MetroTheme.SF(8.0F), FontStyle.Regular);

            this.Font = MetroTheme.FontUi;
            int lblW = Math.Max(MetroTheme.S(74), Math.Max(
                TextRenderer.MeasureText(this.lblGlobal.Text, mFontSmall).Width,
                TextRenderer.MeasureText(this.lblFallback.Text, mFontSmall).Width) + MetroTheme.S(8));
            this.lblTitle.Font = MetroTheme.FontSectionHdr;
            this.lblCountBadge.Font = mFontMono;
            this.lblGlobal.Font = mFontSmall;
            this.lblGlobal.Width = lblW;
            this.lblFallback.Font = mFontSmall;
            this.lblFallback.Width = lblW;
            this.cmbGlobalMip.Font = mFontBtn;
            this.cmbFallbackMip.Font = mFontBtn;
            this.btnSyncBump.Font = mFontBtn;
            this.btnResetOverrides.Font = mFontBtn;
            this.btnResetOverrides.Width = Math.Max(MetroTheme.S(64),
                TextRenderer.MeasureText(this.btnResetOverrides.Text, mFontBtn).Width + MetroTheme.S(16));
            this.lblSummaryHint.Font = mFontMono;
            this.lblExportHeader.Font = MetroTheme.FontSectionHdr;
            this.cmbExportMipMode.Font = mFontCheck;
            this.chkExportFallbackLower.Font = mFontCheck;
            this.btnExportModelTextures.Font = MetroTheme.FontUiSemiBold;
            this.lblEmptyHint.Font = MetroTheme.FontUi;

            int rTitle = Math.Max(16, MetroTheme.S(20));
            int rRow   = Math.Max(22, MetroTheme.S(28));
            int rHint  = Math.Max(16, MetroTheme.S(20));
            this.pnlTitleRow.Height = rTitle;
            this.pnlGlobalRow.Height = rRow;
            this.pnlFallbackRow.Height = rRow;
            this.pnlActionsRow.Height = rRow;
            this.lblSummaryHint.Height = rHint;
            this.pnlTop.Height = rTitle + rRow * 3 + rHint + MetroTheme.S(4);

            int rChk = Math.Max(18, MetroTheme.S(22));
            int rMipCmb = Math.Max(24, MetroTheme.S(28));
            int rExpBtn = Math.Max(26, MetroTheme.S(32));
            this.lblExportHeader.Height = rTitle;
            this.pnlExportMipModeWrap.Height = rMipCmb;
            this.chkExportFallbackLower.Height = rChk;
            this.pnlExportBtnWrap.Height = rExpBtn + MetroTheme.S(4);
            this.pnlExportBox.Height = rTitle + rMipCmb + rChk + this.pnlExportBtnWrap.Height + MetroTheme.S(12);

            // Rebuild item cards with the new scaled fonts BEFORE disposing old Font handles!
            RebuildItemsList();

            SafeDisposeOldFont(oldSmall,    mFontSmall);
            SafeDisposeOldFont(oldMono,     mFontMono);
            SafeDisposeOldFont(oldBtn,      mFontBtn);
            SafeDisposeOldFont(oldItemName, mFontItemName);
            SafeDisposeOldFont(oldItemMeta, mFontItemMeta);
            SafeDisposeOldFont(oldBadge,    mFontBadge);
            SafeDisposeOldFont(oldCheck,    mFontCheck);

            this.PerformLayout();
            this.Invalidate(true);
        }

        private void ApplyButtonStyles() {
            if (this.btnSyncBump == null) return;
            this.btnSyncBump.Text = mSyncBump
                ? UiStrings.T("Bump: Synced", "Bump: Синхр.")
                : UiStrings.T("Bump: Separate", "Bump: Отдельно");
            StyleToggle(this.btnSyncBump, mSyncBump, true);
            StyleToggle(this.btnResetOverrides, false, mOverrideCount > 0);
            MetroTheme.StyleAccentButton(this.btnExportModelTextures);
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

        private void cmbGlobalMip_SelectedIndexChanged(object sender, EventArgs e) {
            if (mSuppressEvents) return;
            if (this.cmbGlobalMip.SelectedItem is MipChoiceItem item) {
                mGlobalTargetDim = item.Dim;
                this.cmbFallbackMip.Enabled = (mGlobalTargetDim > 0);
                this.cmbFallbackMip.Invalidate();
                OnGlobalMipChanged?.Invoke(mGlobalTargetDim);
            }
        }

        private void cmbFallbackMip_SelectedIndexChanged(object sender, EventArgs e) {
            if (mSuppressEvents) return;
            if (this.cmbFallbackMip.SelectedItem is MipChoiceItem item) {
                mMissingFallbackDim = item.Dim;
                OnFallbackMipChanged?.Invoke(mMissingFallbackDim);
            }
        }

        private void btnSyncBump_Click(object sender, EventArgs e) {
            mSyncBump = !mSyncBump;
            ApplyButtonStyles();
            OnSyncBumpToggled?.Invoke(mSyncBump);
        }

        private void btnResetOverrides_Click(object sender, EventArgs e) {
            OnResetOverridesClicked?.Invoke();
        }

        private void OnItemMipComboChanged(object sender, EventArgs e) {
            if (mSuppressEvents) return;
            DarkComboBox cmb = sender as DarkComboBox;
            if (cmb == null) return;
            string texKey = cmb.Tag as string;
            if (!string.IsNullOrEmpty(texKey) && cmb.SelectedItem is MipChoiceItem item) {
                OnTextureOverrideChanged?.Invoke(texKey, item.Dim);
            }
        }

        private void OnItemVariantComboChanged(object sender, EventArgs e) {
            if (mSuppressEvents) return;
            DarkComboBox cmb = sender as DarkComboBox;
            if (cmb == null) return;
            string rawMatTex = cmb.Tag as string;
            if (!string.IsNullOrEmpty(rawMatTex) && cmb.SelectedItem is VariantChoiceItem item) {
                OnTextureVariantChanged?.Invoke(rawMatTex, item.Value ?? string.Empty);
            }
        }

        private void cmbExportMipMode_SelectedIndexChanged(object sender, EventArgs e) {
            if (mSuppressEvents) return;
            int idx = this.cmbExportMipMode.SelectedIndex;
            mExportAllMips = (idx == 2);
            mExportSelectedOnly = (idx == 1);
            this.chkExportFallbackLower.Enabled = mExportSelectedOnly;
            this.chkExportFallbackLower.Invalidate();
            OnExportMipOptionsChanged?.Invoke(mExportAllMips, mExportSelectedOnly, mExportFallbackLower);
        }

        private void chkExportFallbackLower_CheckedChanged(object sender, EventArgs e) {
            if (mSuppressEvents) return;
            mExportFallbackLower = this.chkExportFallbackLower.Checked;
            OnExportMipOptionsChanged?.Invoke(mExportAllMips, mExportSelectedOnly, mExportFallbackLower);
        }

        private void btnExportModelTextures_Click(object sender, EventArgs e) {
            OnExportTexturesClicked?.Invoke();
        }
    }
}
