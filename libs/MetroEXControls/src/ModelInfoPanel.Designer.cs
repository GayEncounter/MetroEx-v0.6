using System.Drawing;
using System.Windows.Forms;

namespace MetroEXControls {
    partial class ModelInfoPanel {
        private System.ComponentModel.IContainer components = null;

        protected override void Dispose(bool disposing) {
            if (disposing) {
                DisposeCustomResources();
                if (components != null) {
                    components.Dispose();
                }
            }
            base.Dispose(disposing);
        }

        #region Component Designer generated code

        private void InitializeComponent() {
            this.pnlMdlProps = new Panel();
            this.pnlStats = new Panel();
            this.pnlStatsTopRow = new Panel();
            this.lblStatsHeader = new Label();
            this.tblStats = new TableLayoutPanel();
            this.label3 = new Label();
            this.lblMdlPropType = new Label();
            this.label7 = new Label();
            this.lblMdlPropVertices = new Label();
            this.label8 = new Label();
            this.lblMdlPropTriangles = new Label();
            this.label9 = new Label();
            this.lblMdlPropJoints = new Label();
            this.label1 = new Label();
            this.lblMdlPropNumAnims = new Label();
            this.labelLods = new Label();
            this.lstLods = new DarkComboBox();

            // Custom dark 5-button studio tab strip
            this.pnlInspectorTabs = new Panel();
            this.tblInspectorTabs = new TableLayoutPanel();
            this.btnTabMotions = new Button();
            this.btnTabBones = new Button();
            this.btnTabFaceFX = new Button();
            this.btnTabAttachments = new Button();
            this.btnTabTextures = new Button();
            this.pnlTabHost = new Panel();

            // Global persistent model footer (visible across all 5 tabs)
            this.pnlModelGlobalFooter = new Panel();
            this.pnlSceneExportBar = new Panel();
            this.lblSceneSummary = new Label();
            this.btnSceneExport = new Button();
            this.tblModelGlobalFooter = new TableLayoutPanel();

            // Tab 1: Motions
            this.pnlTabMotions = new Panel();
            this.pnlMotionsHeader = new Panel();
            this.lblAnimsHeader = new Label();
            this.btnAutoHud = new Button();
            this.btnAutoPlayAnim = new Button();
            this.pnlRigAccordionHeader = new Panel();
            this.btnToggleRigLayers = new Button();
            this.pnlRigLayersDrawer = new Panel();
            this.pnlPartitionRow = new Panel();
            this.lblPartitionMode = new Label();
            this.cmbPartitionMode = new DarkComboBox();
            this.pnlFaceLayerRow = new Panel();
            this.lblFaceBase = new Label();
            this.cmbFaceBase = new DarkComboBox();
            this.pnlFaceLayerBtns = new Panel();
            this.btnFaceDelta = new Button();
            this.btnMotionSubst = new Button();
            this.pnlMotionCatRow = new Panel();
            this.lblMotionCat = new Label();
            this.cmbMotionCategory = new DarkComboBox();
            this.cmbMotionGen = new DarkComboBox();
            this.lblMotionSubstInfo = new Label();
            this.pnlLegacyBanner = new Panel();
            this.lblLegacyBannerTitle = new Label();
            this.pnlLegacyBannerBtns = new Panel();
            this.btnTogglePatchOverlay = new Button();
            this.btnLegacyFix = new Button();
            this.btnOpenPatchDir = new Button();
            this.pnlMotionSearchBorder = new Panel();
            this.pnlMotionSearchHost = new Panel();
            this.pnlMotionSearchPad = new Panel();
            this.txtMotionFilter = new TextBox();
            this.btnClearMotionFilter = new Button();
            this.lstMdlPropMotions = new ListBox();
            this.pnlTimeline = new Panel();
            this.pnlTimelineTop = new Panel();
            this.lblTimelineInfo = new Label();
            this.btnPrevFrame = new Button();
            this.btnNextFrame = new Button();
            this.btnAnimSpeed = new Button();
            this.trkTimeline = new DarkSlider();
            this.pnlActions = new TableLayoutPanel();
            this.btnMdlPropPlayStopAnim = new Button();
            this.btnModelSelectMotions = new Button();
            this.btnModelExportMotion = new Button();
            this.btnModelExport = new Button();
            this.btnModelInfo = new Button();

            // Tab 2: Bones & Live Metrics
            this.mBonesPanel = new BoneMetricsPanel();

            // Tab 4: Weapon Attachments
            this.mAttachmentsPanel = new WeaponAttachmentsPanel();

            // Tab 5: Model Textures & Mipmaps
            this.mTexturesPanel = new ModelTexturesPanel();

            // Tab 3: FaceFX
            this.pnlTabFaceFX = new Panel();
            this.pnlFaceFXInfo = new Panel();
            this.pnlFaceFXHeaderRow = new Panel();
            this.lblFaceFXHeader = new Label();
            this.lblFaceFXBonesBadge = new Label();
            this.lblFaceFXActorPath = new Label();
            this.pnlFaceFXLangRow = new Panel();
            this.lblFaceFXLang = new Label();
            this.cmbFaceFXLang = new DarkComboBox();
            this.pnlFaceFXSearchBorder = new Panel();
            this.pnlFaceFXSearchHost = new Panel();
            this.pnlFaceFXSearchPad = new Panel();
            this.txtFaceFXFilter = new TextBox();
            this.btnClearFaceFXFilter = new Button();
            this.btnFaceFXVoicedOnly = new Button();
            this.lstFaceFXAnims = new ListBox();
            this.pnlFaceFXControls = new Panel();
            this.pnlFaceFXWeightRow = new Panel();
            this.lblFaceFXWeightCap = new Label();
            this.lblFaceFXWeightVal = new Label();
            this.trkFaceFXWeight = new DarkSlider();
            this.pnlFaceFXAudioRow = new Panel();
            this.btnFaceFXAudioToggle = new Button();
            this.lblFaceFXVolumeVal = new Label();
            this.trkFaceFXVolume = new DarkSlider();
            this.lblFaceFXAudioStatus = new Label();
            this.pnlFaceFXTimeline = new Panel();
            this.lblFaceFXTime = new Label();
            this.trkFaceFXTimeline = new DarkSlider();
            this.pnlFaceFXPlayWrap = new Panel();
            this.btnFaceFXPlayStop = new Button();
            this.pnlFaceFXPlayGap = new Panel();
            this.btnFaceFXAutoPlay = new Button();
            this.pnlFaceFXExportWrap = new Panel();
            this.btnFaceFXExport = new Button();

            this.pnlMdlProps.SuspendLayout();
            this.pnlStats.SuspendLayout();
            this.pnlStatsTopRow.SuspendLayout();
            this.tblStats.SuspendLayout();
            this.pnlInspectorTabs.SuspendLayout();
            this.tblInspectorTabs.SuspendLayout();
            this.pnlModelGlobalFooter.SuspendLayout();
            this.pnlSceneExportBar.SuspendLayout();
            this.tblModelGlobalFooter.SuspendLayout();
            this.pnlTabHost.SuspendLayout();
            this.pnlTabMotions.SuspendLayout();
            this.pnlMotionsHeader.SuspendLayout();
            this.pnlRigAccordionHeader.SuspendLayout();
            this.pnlRigLayersDrawer.SuspendLayout();
            this.pnlPartitionRow.SuspendLayout();
            this.pnlFaceLayerRow.SuspendLayout();
            this.pnlFaceLayerBtns.SuspendLayout();
            this.pnlMotionCatRow.SuspendLayout();
            this.pnlLegacyBanner.SuspendLayout();
            this.pnlLegacyBannerBtns.SuspendLayout();
            this.pnlMotionSearchBorder.SuspendLayout();
            this.pnlMotionSearchHost.SuspendLayout();
            this.pnlMotionSearchPad.SuspendLayout();
            this.pnlTimeline.SuspendLayout();
            this.pnlTimelineTop.SuspendLayout();
            this.pnlActions.SuspendLayout();
            this.pnlTabFaceFX.SuspendLayout();
            this.pnlFaceFXInfo.SuspendLayout();
            this.pnlFaceFXHeaderRow.SuspendLayout();
            this.pnlFaceFXLangRow.SuspendLayout();
            this.pnlFaceFXSearchBorder.SuspendLayout();
            this.pnlFaceFXSearchHost.SuspendLayout();
            this.pnlFaceFXSearchPad.SuspendLayout();
            this.pnlFaceFXControls.SuspendLayout();
            this.pnlFaceFXWeightRow.SuspendLayout();
            this.pnlFaceFXTimeline.SuspendLayout();
            this.pnlFaceFXPlayWrap.SuspendLayout();
            this.pnlFaceFXExportWrap.SuspendLayout();
            this.SuspendLayout();

            // pnlMdlProps (root vertical layout)
            this.pnlMdlProps.Dock = DockStyle.Fill;
            this.pnlMdlProps.Padding = new Padding(10, 6, 10, 8);
            this.pnlMdlProps.Name = "pnlMdlProps";

            // Compact 2-row Model Spec Header (Type + LOD on top, 4-column KPI strip below)
            this.lblStatsHeader.Text = "MODEL GEOMETRY";
            this.lblStatsHeader.Visible = false;
            this.lblStatsHeader.Name = "lblStatsHeader";
            this.label3.Text = "Type";
            this.label3.Visible = false;
            this.label3.Name = "label3";

            this.pnlStatsTopRow.Dock = DockStyle.Top;
            this.pnlStatsTopRow.Height = 25;
            this.pnlStatsTopRow.Padding = new Padding(0, 0, 0, 2);
            this.pnlStatsTopRow.Name = "pnlStatsTopRow";

            this.lblMdlPropType.Text = "Static";
            this.lblMdlPropType.Tag = "accent";
            this.lblMdlPropType.Dock = DockStyle.Fill;
            this.lblMdlPropType.TextAlign = ContentAlignment.MiddleLeft;
            this.lblMdlPropType.AutoEllipsis = true;
            this.lblMdlPropType.UseMnemonic = false;
            this.lblMdlPropType.Name = "lblMdlPropType";

            this.labelLods.Text = "LOD";
            this.labelLods.Tag = "muted";
            this.labelLods.Dock = DockStyle.Right;
            this.labelLods.AutoSize = false;
            this.labelLods.Width = 30;
            this.labelLods.TextAlign = ContentAlignment.MiddleRight;
            this.labelLods.Padding = new Padding(0, 0, 4, 0);
            this.labelLods.Name = "labelLods";

            this.lstLods.DropDownStyle = ComboBoxStyle.DropDownList;
            this.lstLods.Dock = DockStyle.Right;
            this.lstLods.Width = 114;
            this.lstLods.Enabled = false;
            this.lstLods.Name = "lstLods";
            this.lstLods.SelectedIndexChanged += new System.EventHandler(this.lstMdlLods_SelectedIndexChanged);

            this.pnlStatsTopRow.Controls.Add(this.lblMdlPropType);
            this.pnlStatsTopRow.Controls.Add(this.labelLods);
            this.pnlStatsTopRow.Controls.Add(this.lstLods);

            // tblStats (4 compact KPI columns x 2 rows: numeric value + muted caption)
            this.tblStats.Dock = DockStyle.Fill;
            this.tblStats.ColumnCount = 4;
            this.tblStats.RowCount = 2;
            this.tblStats.Margin = new Padding(0);
            for (int c = 0; c < 4; c++) this.tblStats.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 25F));
            this.tblStats.RowStyles.Add(new RowStyle(SizeType.Absolute, 18F));
            this.tblStats.RowStyles.Add(new RowStyle(SizeType.Absolute, 14F));
            this.tblStats.Name = "tblStats";

            this.lblMdlPropVertices.Text = "0"; this.lblMdlPropVertices.Dock = DockStyle.Fill; this.lblMdlPropVertices.TextAlign = ContentAlignment.BottomCenter; this.lblMdlPropVertices.Name = "lblMdlPropVertices";
            this.label7.Text = "Verts"; this.label7.Tag = "muted"; this.label7.Dock = DockStyle.Fill; this.label7.TextAlign = ContentAlignment.TopCenter; this.label7.Name = "label7";

            this.lblMdlPropTriangles.Text = "0"; this.lblMdlPropTriangles.Dock = DockStyle.Fill; this.lblMdlPropTriangles.TextAlign = ContentAlignment.BottomCenter; this.lblMdlPropTriangles.Name = "lblMdlPropTriangles";
            this.label8.Text = "Tris"; this.label8.Tag = "muted"; this.label8.Dock = DockStyle.Fill; this.label8.TextAlign = ContentAlignment.TopCenter; this.label8.Name = "label8";

            this.lblMdlPropJoints.Text = "0"; this.lblMdlPropJoints.Dock = DockStyle.Fill; this.lblMdlPropJoints.TextAlign = ContentAlignment.BottomCenter; this.lblMdlPropJoints.Name = "lblMdlPropJoints";
            this.label9.Text = "Bones"; this.label9.Tag = "muted"; this.label9.Dock = DockStyle.Fill; this.label9.TextAlign = ContentAlignment.TopCenter; this.label9.Name = "label9";

            this.lblMdlPropNumAnims.Text = "0"; this.lblMdlPropNumAnims.Dock = DockStyle.Fill; this.lblMdlPropNumAnims.TextAlign = ContentAlignment.BottomCenter; this.lblMdlPropNumAnims.Name = "lblMdlPropNumAnims";
            this.label1.Text = "Anims"; this.label1.Tag = "muted"; this.label1.Dock = DockStyle.Fill; this.label1.TextAlign = ContentAlignment.TopCenter; this.label1.Name = "label1";

            this.tblStats.Controls.Add(this.lblMdlPropVertices, 0, 0);
            this.tblStats.Controls.Add(this.lblMdlPropTriangles, 1, 0);
            this.tblStats.Controls.Add(this.lblMdlPropJoints, 2, 0);
            this.tblStats.Controls.Add(this.lblMdlPropNumAnims, 3, 0);
            this.tblStats.Controls.Add(this.label7, 0, 1);
            this.tblStats.Controls.Add(this.label8, 1, 1);
            this.tblStats.Controls.Add(this.label9, 2, 1);
            this.tblStats.Controls.Add(this.label1, 3, 1);

            // pnlStats wrapper (compact Metro 2033 tactical spec card: 68px instead of 160px!)
            this.pnlStats.Dock = DockStyle.Top;
            this.pnlStats.Height = 68;
            this.pnlStats.Padding = new Padding(8, 5, 8, 5);
            this.pnlStats.Name = "pnlStats";
            this.pnlStats.Controls.Add(this.tblStats);
            this.pnlStats.Controls.Add(this.pnlStatsTopRow);

            // Custom dark flat 5-button tab strip (weighted widths so EN/RU labels never clip)
            this.pnlInspectorTabs.Dock = DockStyle.Top;
            this.pnlInspectorTabs.Height = 32;
            this.pnlInspectorTabs.Padding = new Padding(0, 4, 0, 4);
            this.pnlInspectorTabs.Name = "pnlInspectorTabs";

            this.tblInspectorTabs.Dock = DockStyle.Fill;
            this.tblInspectorTabs.ColumnCount = 5;
            this.tblInspectorTabs.RowCount = 1;
            this.tblInspectorTabs.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 21F));
            this.tblInspectorTabs.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 17F));
            this.tblInspectorTabs.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 18F));
            this.tblInspectorTabs.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 21F));
            this.tblInspectorTabs.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 23F));
            this.tblInspectorTabs.RowStyles.Add(new RowStyle(SizeType.Percent, 100F));
            this.tblInspectorTabs.Name = "tblInspectorTabs";

            this.btnTabMotions.Name = "btnTabMotions";
            this.btnTabMotions.Text = "Motions";
            this.btnTabMotions.Dock = DockStyle.Fill;
            this.btnTabMotions.Margin = new Padding(0, 0, 1, 0);
            this.btnTabMotions.Padding = Padding.Empty;
            this.btnTabMotions.FlatStyle = FlatStyle.Flat;
            this.btnTabMotions.TabStop = false;
            this.btnTabMotions.Cursor = Cursors.Hand;
            this.btnTabMotions.Click += new System.EventHandler(this.btnTabMotions_Click);
            this.btnTabMotions.Paint += new PaintEventHandler(this.btnTab_Paint);

            this.btnTabBones.Name = "btnTabBones";
            this.btnTabBones.Text = "Bones";
            this.btnTabBones.Dock = DockStyle.Fill;
            this.btnTabBones.Margin = new Padding(1, 0, 1, 0);
            this.btnTabBones.Padding = Padding.Empty;
            this.btnTabBones.FlatStyle = FlatStyle.Flat;
            this.btnTabBones.TabStop = false;
            this.btnTabBones.Cursor = Cursors.Hand;
            this.btnTabBones.Click += new System.EventHandler(this.btnTabBones_Click);
            this.btnTabBones.Paint += new PaintEventHandler(this.btnTab_Paint);

            this.btnTabFaceFX.Name = "btnTabFaceFX";
            this.btnTabFaceFX.Text = "FaceFX";
            this.btnTabFaceFX.Dock = DockStyle.Fill;
            this.btnTabFaceFX.Margin = new Padding(1, 0, 1, 0);
            this.btnTabFaceFX.Padding = Padding.Empty;
            this.btnTabFaceFX.FlatStyle = FlatStyle.Flat;
            this.btnTabFaceFX.TabStop = false;
            this.btnTabFaceFX.Cursor = Cursors.Hand;
            this.btnTabFaceFX.Click += new System.EventHandler(this.btnTabFaceFX_Click);
            this.btnTabFaceFX.Paint += new PaintEventHandler(this.btnTab_Paint);

            this.btnTabAttachments.Name = "btnTabAttachments";
            this.btnTabAttachments.Text = "Meshes";
            this.btnTabAttachments.Dock = DockStyle.Fill;
            this.btnTabAttachments.Margin = new Padding(1, 0, 1, 0);
            this.btnTabAttachments.Padding = Padding.Empty;
            this.btnTabAttachments.FlatStyle = FlatStyle.Flat;
            this.btnTabAttachments.TabStop = false;
            this.btnTabAttachments.Cursor = Cursors.Hand;
            this.btnTabAttachments.Click += new System.EventHandler(this.btnTabAttachments_Click);
            this.btnTabAttachments.Paint += new PaintEventHandler(this.btnTab_Paint);

            this.btnTabTextures.Name = "btnTabTextures";
            this.btnTabTextures.Text = "Textures";
            this.btnTabTextures.Dock = DockStyle.Fill;
            this.btnTabTextures.Margin = new Padding(1, 0, 0, 0);
            this.btnTabTextures.Padding = Padding.Empty;
            this.btnTabTextures.FlatStyle = FlatStyle.Flat;
            this.btnTabTextures.TabStop = false;
            this.btnTabTextures.Cursor = Cursors.Hand;
            this.btnTabTextures.Click += new System.EventHandler(this.btnTabTextures_Click);
            this.btnTabTextures.Paint += new PaintEventHandler(this.btnTab_Paint);

            this.tblInspectorTabs.Controls.Add(this.btnTabMotions, 0, 0);
            this.tblInspectorTabs.Controls.Add(this.btnTabBones, 1, 0);
            this.tblInspectorTabs.Controls.Add(this.btnTabFaceFX, 2, 0);
            this.tblInspectorTabs.Controls.Add(this.btnTabAttachments, 3, 0);
            this.tblInspectorTabs.Controls.Add(this.btnTabTextures, 4, 0);
            this.pnlInspectorTabs.Controls.Add(this.tblInspectorTabs);

            // Tab host
            this.pnlTabHost.Dock = DockStyle.Fill;
            this.pnlTabHost.Name = "pnlTabHost";

            // =================================================================
            // TAB 1: MOTIONS
            // =================================================================
            this.pnlTabMotions.Dock = DockStyle.Fill;
            this.pnlTabMotions.Name = "pnlTabMotions";

            // pnlMotionsHeader (MOTIONS label left + Auto-Play toggle button right)
            this.pnlMotionsHeader.Dock = DockStyle.Top;
            this.pnlMotionsHeader.Height = 24;
            this.pnlMotionsHeader.Padding = new Padding(0, 0, 0, 3);
            this.pnlMotionsHeader.Name = "pnlMotionsHeader";

            this.lblAnimsHeader.Dock = DockStyle.Fill;
            this.lblAnimsHeader.TextAlign = ContentAlignment.MiddleLeft;
            this.lblAnimsHeader.Text = "MOTIONS";
            this.lblAnimsHeader.Tag = "section";
            this.lblAnimsHeader.Name = "lblAnimsHeader";

            this.btnAutoHud.Dock = DockStyle.Right;
            this.btnAutoHud.Width = 66;
            this.btnAutoHud.Text = "Auto-HUD";
            this.btnAutoHud.Name = "btnAutoHud";
            this.btnAutoHud.Padding = Padding.Empty;
            this.btnAutoHud.TextAlign = ContentAlignment.MiddleCenter;
            this.btnAutoHud.TabStop = false;
            this.btnAutoHud.FlatStyle = FlatStyle.Flat;
            this.btnAutoHud.Visible = false;
            this.btnAutoHud.Click += new System.EventHandler(this.btnAutoHud_Click);

            this.btnAutoPlayAnim.Dock = DockStyle.Right;
            this.btnAutoPlayAnim.Width = 74;
            this.btnAutoPlayAnim.Text = "Auto-Play";
            this.btnAutoPlayAnim.Name = "btnAutoPlayAnim";
            this.btnAutoPlayAnim.Padding = Padding.Empty;
            this.btnAutoPlayAnim.TextAlign = ContentAlignment.MiddleCenter;
            this.btnAutoPlayAnim.TabStop = false;
            this.btnAutoPlayAnim.FlatStyle = FlatStyle.Flat;
            this.btnAutoPlayAnim.Click += new System.EventHandler(this.btnAutoPlayAnim_Click);

            this.pnlMotionsHeader.Controls.Add(this.lblAnimsHeader);
            this.pnlMotionsHeader.Controls.Add(this.btnAutoPlayAnim);

            // pnlRigAccordionHeader (collapsible Rig & Face Layers toggle — collapsed by default!)
            this.pnlRigAccordionHeader.Dock = DockStyle.Top;
            this.pnlRigAccordionHeader.Height = 25;
            this.pnlRigAccordionHeader.Padding = new Padding(0, 0, 0, 3);
            this.pnlRigAccordionHeader.Name = "pnlRigAccordionHeader";

            this.btnToggleRigLayers.Dock = DockStyle.Fill;
            this.btnToggleRigLayers.Name = "btnToggleRigLayers";
            this.btnToggleRigLayers.Text = "\u25B8 Rig & Face Layers";
            this.btnToggleRigLayers.TextAlign = ContentAlignment.MiddleLeft;
            this.btnToggleRigLayers.Padding = new Padding(6, 0, 6, 0);
            this.btnToggleRigLayers.FlatStyle = FlatStyle.Flat;
            this.btnToggleRigLayers.TabStop = false;
            this.btnToggleRigLayers.Cursor = Cursors.Hand;
            this.btnToggleRigLayers.UseMnemonic = false;
            this.btnToggleRigLayers.Click += new System.EventHandler(this.btnToggleRigLayers_Click);
            this.pnlRigAccordionHeader.Controls.Add(this.btnToggleRigLayers);

            // pnlRigLayersDrawer (hidden by default; contains Partition + Face Base + Blinks + Substs)
            this.pnlRigLayersDrawer.Dock = DockStyle.Top;
            this.pnlRigLayersDrawer.Height = 58;
            this.pnlRigLayersDrawer.Padding = new Padding(7, 3, 2, 3);
            this.pnlRigLayersDrawer.Visible = false;
            this.pnlRigLayersDrawer.Name = "pnlRigLayersDrawer";
            this.pnlRigLayersDrawer.Paint += new PaintEventHandler(this.pnlRigLayersDrawer_Paint);

            // pnlPartitionRow (compact Partition / Face Mode dropdown)
            this.pnlPartitionRow.Dock = DockStyle.Top;
            this.pnlPartitionRow.Height = 26;
            this.pnlPartitionRow.Padding = new Padding(0, 0, 0, 4);
            this.pnlPartitionRow.Name = "pnlPartitionRow";

            this.lblPartitionMode.Dock = DockStyle.Left;
            this.lblPartitionMode.Width = 60;
            this.lblPartitionMode.Text = "Partition";
            this.lblPartitionMode.Tag = "muted";
            this.lblPartitionMode.TextAlign = ContentAlignment.MiddleLeft;
            this.lblPartitionMode.Name = "lblPartitionMode";

            this.cmbPartitionMode.Dock = DockStyle.Fill;
            this.cmbPartitionMode.DropDownStyle = ComboBoxStyle.DropDownList;
            this.cmbPartitionMode.Name = "cmbPartitionMode";
            this.cmbPartitionMode.SelectedIndexChanged += new System.EventHandler(this.cmbPartitionMode_SelectedIndexChanged);

            this.pnlPartitionRow.Controls.Add(this.cmbPartitionMode);
            this.pnlPartitionRow.Controls.Add(this.lblPartitionMode);

            // pnlFaceLayerRow (Base Face Pose selector + Blinks (+Delta) + Substs toggles)
            this.pnlFaceLayerRow.Dock = DockStyle.Top;
            this.pnlFaceLayerRow.Height = 26;
            this.pnlFaceLayerRow.Padding = new Padding(0, 0, 0, 2);
            this.pnlFaceLayerRow.Name = "pnlFaceLayerRow";

            this.lblFaceBase.Dock = DockStyle.Left;
            this.lblFaceBase.Width = 60;
            this.lblFaceBase.Text = "Face Base";
            this.lblFaceBase.Tag = "muted";
            this.lblFaceBase.TextAlign = ContentAlignment.MiddleLeft;
            this.lblFaceBase.Name = "lblFaceBase";

            this.cmbFaceBase.Dock = DockStyle.Fill;
            this.cmbFaceBase.DropDownStyle = ComboBoxStyle.DropDownList;
            this.cmbFaceBase.Name = "cmbFaceBase";
            this.cmbFaceBase.SelectedIndexChanged += new System.EventHandler(this.cmbFaceBase_SelectedIndexChanged);

            this.pnlFaceLayerBtns.Dock = DockStyle.Right;
            this.pnlFaceLayerBtns.Width = 114;
            this.pnlFaceLayerBtns.Padding = new Padding(4, 0, 0, 0);
            this.pnlFaceLayerBtns.Name = "pnlFaceLayerBtns";

            this.btnFaceDelta.Dock = DockStyle.Left;
            this.btnFaceDelta.Width = 52;
            this.btnFaceDelta.Text = "Blinks";
            this.btnFaceDelta.Name = "btnFaceDelta";
            this.btnFaceDelta.Padding = Padding.Empty;
            this.btnFaceDelta.TextAlign = ContentAlignment.MiddleCenter;
            this.btnFaceDelta.TabStop = false;
            this.btnFaceDelta.FlatStyle = FlatStyle.Flat;
            this.btnFaceDelta.Click += new System.EventHandler(this.btnFaceDelta_Click);

            this.btnMotionSubst.Dock = DockStyle.Right;
            this.btnMotionSubst.Width = 56;
            this.btnMotionSubst.Text = "Substs";
            this.btnMotionSubst.Name = "btnMotionSubst";
            this.btnMotionSubst.Padding = Padding.Empty;
            this.btnMotionSubst.TextAlign = ContentAlignment.MiddleCenter;
            this.btnMotionSubst.TabStop = false;
            this.btnMotionSubst.FlatStyle = FlatStyle.Flat;
            this.btnMotionSubst.Click += new System.EventHandler(this.btnMotionSubst_Click);

            this.pnlFaceLayerBtns.Controls.Add(this.btnFaceDelta);
            this.pnlFaceLayerBtns.Controls.Add(this.btnMotionSubst);

            this.pnlFaceLayerRow.Controls.Add(this.cmbFaceBase);
            this.pnlFaceLayerRow.Controls.Add(this.lblFaceBase);
            this.pnlFaceLayerRow.Controls.Add(this.pnlFaceLayerBtns);

            this.pnlRigLayersDrawer.Controls.Add(this.pnlFaceLayerRow);
            this.pnlRigLayersDrawer.Controls.Add(this.pnlPartitionRow);

            // pnlMotionCatRow (Motion category + generation filter dropdowns)
            this.pnlMotionCatRow.Dock = DockStyle.Top;
            this.pnlMotionCatRow.Height = 26;
            this.pnlMotionCatRow.Padding = new Padding(0, 0, 0, 4);
            this.pnlMotionCatRow.Name = "pnlMotionCatRow";

            this.lblMotionCat.Dock = DockStyle.Left;
            this.lblMotionCat.Width = 56;
            this.lblMotionCat.Text = "Filter";
            this.lblMotionCat.Tag = "muted";
            this.lblMotionCat.TextAlign = ContentAlignment.MiddleLeft;
            this.lblMotionCat.Name = "lblMotionCat";

            this.cmbMotionCategory.Dock = DockStyle.Fill;
            this.cmbMotionCategory.DropDownStyle = ComboBoxStyle.DropDownList;
            this.cmbMotionCategory.TabStop = false;
            this.cmbMotionCategory.Name = "cmbMotionCategory";
            this.cmbMotionCategory.SelectedIndexChanged += new System.EventHandler(this.cmbMotionCategory_SelectedIndexChanged);

            this.cmbMotionGen.Dock = DockStyle.Right;
            this.cmbMotionGen.Width = 96;
            this.cmbMotionGen.DropDownStyle = ComboBoxStyle.DropDownList;
            this.cmbMotionGen.TabStop = false;
            this.cmbMotionGen.Name = "cmbMotionGen";
            this.cmbMotionGen.SelectedIndexChanged += new System.EventHandler(this.cmbMotionGen_SelectedIndexChanged);

            this.pnlMotionCatRow.Controls.Add(this.cmbMotionCategory);
            this.pnlMotionCatRow.Controls.Add(this.lblMotionCat);
            this.pnlMotionCatRow.Controls.Add(this.cmbMotionGen);

            // lblMotionSubstInfo (shown only when Chunk 34 substitution redirected the selected clip)
            this.lblMotionSubstInfo.Dock = DockStyle.Top;
            this.lblMotionSubstInfo.Height = 18;
            this.lblMotionSubstInfo.Text = "";
            this.lblMotionSubstInfo.Tag = "accent";
            this.lblMotionSubstInfo.AutoEllipsis = true;
            this.lblMotionSubstInfo.UseMnemonic = false;
            this.lblMotionSubstInfo.TextAlign = ContentAlignment.MiddleLeft;
            this.lblMotionSubstInfo.Visible = false;
            this.lblMotionSubstInfo.Name = "lblMotionSubstInfo";

            // pnlLegacyBanner (non-blocking local patch overlay / legacy 2010 30fps banner + live A/B toggle)
            this.pnlLegacyBanner.Dock = DockStyle.Top;
            this.pnlLegacyBanner.Height = 44;
            this.pnlLegacyBanner.Padding = new Padding(6, 2, 4, 4);
            this.pnlLegacyBanner.Visible = false;
            this.pnlLegacyBanner.Name = "pnlLegacyBanner";
            this.pnlLegacyBanner.Paint += new PaintEventHandler(this.pnlLegacyBanner_Paint);

            this.lblLegacyBannerTitle.Dock = DockStyle.Top;
            this.lblLegacyBannerTitle.Height = 17;
            this.lblLegacyBannerTitle.Text = "";
            this.lblLegacyBannerTitle.AutoEllipsis = true;
            this.lblLegacyBannerTitle.UseMnemonic = false;
            this.lblLegacyBannerTitle.TextAlign = ContentAlignment.MiddleLeft;
            this.lblLegacyBannerTitle.Name = "lblLegacyBannerTitle";

            this.pnlLegacyBannerBtns.Dock = DockStyle.Bottom;
            this.pnlLegacyBannerBtns.Height = 20;
            this.pnlLegacyBannerBtns.Name = "pnlLegacyBannerBtns";

            this.btnTogglePatchOverlay.Dock = DockStyle.Fill;
            this.btnTogglePatchOverlay.Text = "Patch: ON (View Original)";
            this.btnTogglePatchOverlay.Name = "btnTogglePatchOverlay";
            this.btnTogglePatchOverlay.Padding = Padding.Empty;
            this.btnTogglePatchOverlay.TextAlign = ContentAlignment.MiddleCenter;
            this.btnTogglePatchOverlay.TabStop = false;
            this.btnTogglePatchOverlay.FlatStyle = FlatStyle.Flat;
            this.btnTogglePatchOverlay.Click += new System.EventHandler(this.btnTogglePatchOverlay_Click);

            this.btnLegacyFix.Dock = DockStyle.Right;
            this.btnLegacyFix.Width = 52;
            this.btnLegacyFix.Text = "Fix...";
            this.btnLegacyFix.Name = "btnLegacyFix";
            this.btnLegacyFix.Padding = Padding.Empty;
            this.btnLegacyFix.TextAlign = ContentAlignment.MiddleCenter;
            this.btnLegacyFix.TabStop = false;
            this.btnLegacyFix.FlatStyle = FlatStyle.Flat;
            this.btnLegacyFix.Click += new System.EventHandler(this.btnLegacyFix_Click);

            this.btnOpenPatchDir.Dock = DockStyle.Right;
            this.btnOpenPatchDir.Width = 56;
            this.btnOpenPatchDir.Text = "Folder";
            this.btnOpenPatchDir.Name = "btnOpenPatchDir";
            this.btnOpenPatchDir.Padding = Padding.Empty;
            this.btnOpenPatchDir.TextAlign = ContentAlignment.MiddleCenter;
            this.btnOpenPatchDir.TabStop = false;
            this.btnOpenPatchDir.FlatStyle = FlatStyle.Flat;
            this.btnOpenPatchDir.Visible = false;
            this.btnOpenPatchDir.Click += new System.EventHandler(this.btnOpenPatchDir_Click);

            this.pnlLegacyBannerBtns.Controls.Add(this.btnTogglePatchOverlay);
            this.pnlLegacyBannerBtns.Controls.Add(this.btnOpenPatchDir);
            this.pnlLegacyBannerBtns.Controls.Add(this.btnLegacyFix);

            this.pnlLegacyBanner.Controls.Add(this.pnlLegacyBannerBtns);
            this.pnlLegacyBanner.Controls.Add(this.lblLegacyBannerTitle);

            // pnlMotionSearch (compact live filter above MOTIONS list)
            this.pnlMotionSearchBorder.Dock = DockStyle.Top;
            this.pnlMotionSearchBorder.Height = 28;
            this.pnlMotionSearchBorder.Padding = new Padding(0, 0, 0, 4);
            this.pnlMotionSearchBorder.Name = "pnlMotionSearchBorder";

            this.pnlMotionSearchHost.Dock = DockStyle.Fill;
            this.pnlMotionSearchHost.Padding = new Padding(1, 1, 1, 1);
            this.pnlMotionSearchHost.Name = "pnlMotionSearchHost";
            this.pnlMotionSearchHost.Paint += new PaintEventHandler(this.pnlMotionSearchHost_Paint);

            this.pnlMotionSearchPad.Dock = DockStyle.Fill;
            this.pnlMotionSearchPad.Padding = new Padding(6, 3, 2, 0);
            this.pnlMotionSearchPad.Name = "pnlMotionSearchPad";

            this.txtMotionFilter.Dock = DockStyle.Fill;
            this.txtMotionFilter.BorderStyle = BorderStyle.None;
            this.txtMotionFilter.Tag = "borderless";
            this.txtMotionFilter.Name = "txtMotionFilter";
            this.txtMotionFilter.TextChanged += new System.EventHandler(this.txtMotionFilter_TextChanged);

            this.btnClearMotionFilter.Dock = DockStyle.Right;
            this.btnClearMotionFilter.Width = 22;
            this.btnClearMotionFilter.Text = "\u00D7";
            this.btnClearMotionFilter.Tag = "icon_ghost";
            this.btnClearMotionFilter.Name = "btnClearMotionFilter";
            this.btnClearMotionFilter.Padding = Padding.Empty;
            this.btnClearMotionFilter.TextAlign = ContentAlignment.MiddleCenter;
            this.btnClearMotionFilter.UseCompatibleTextRendering = true;
            this.btnClearMotionFilter.Visible = false;
            this.btnClearMotionFilter.TabStop = false;
            this.btnClearMotionFilter.FlatStyle = FlatStyle.Flat;
            this.btnClearMotionFilter.Click += new System.EventHandler(this.btnClearMotionFilter_Click);

            this.pnlMotionSearchPad.Controls.Add(this.txtMotionFilter);
            this.pnlMotionSearchHost.Controls.Add(this.pnlMotionSearchPad);
            this.pnlMotionSearchHost.Controls.Add(this.btnClearMotionFilter);
            this.pnlMotionSearchBorder.Controls.Add(this.pnlMotionSearchHost);

            // pnlTimeline (frame scrubber + < / > frame step + playback speed)
            this.pnlTimeline.Dock = DockStyle.Bottom;
            this.pnlTimeline.Height = 44;
            this.pnlTimeline.Padding = new Padding(0, 5, 0, 2);
            this.pnlTimeline.Name = "pnlTimeline";

            this.pnlTimelineTop.Dock = DockStyle.Top;
            this.pnlTimelineTop.Height = 20;
            this.pnlTimelineTop.Name = "pnlTimelineTop";

            this.lblTimelineInfo.Dock = DockStyle.Fill;
            this.lblTimelineInfo.TextAlign = ContentAlignment.MiddleLeft;
            this.lblTimelineInfo.Tag = "muted";
            this.lblTimelineInfo.Text = "F 0/0 | 0.00s";
            this.lblTimelineInfo.Name = "lblTimelineInfo";

            this.btnPrevFrame.Dock = DockStyle.Right;
            this.btnPrevFrame.Width = 24;
            this.btnPrevFrame.Text = "<";
            this.btnPrevFrame.Name = "btnPrevFrame";
            this.btnPrevFrame.Padding = Padding.Empty;
            this.btnPrevFrame.Click += new System.EventHandler(this.btnPrevFrame_Click);

            this.btnNextFrame.Dock = DockStyle.Right;
            this.btnNextFrame.Width = 24;
            this.btnNextFrame.Text = ">";
            this.btnNextFrame.Name = "btnNextFrame";
            this.btnNextFrame.Padding = Padding.Empty;
            this.btnNextFrame.Click += new System.EventHandler(this.btnNextFrame_Click);

            this.btnAnimSpeed.Dock = DockStyle.Right;
            this.btnAnimSpeed.Width = 42;
            this.btnAnimSpeed.Text = "1.0x";
            this.btnAnimSpeed.Name = "btnAnimSpeed";
            this.btnAnimSpeed.Padding = Padding.Empty;
            this.btnAnimSpeed.Click += new System.EventHandler(this.btnAnimSpeed_Click);

            // WinForms DockStyle.Right places last-added rightmost -> visual: [lblTimelineInfo] [<] [>] [1.0x]
            this.pnlTimelineTop.Controls.Add(this.lblTimelineInfo);
            this.pnlTimelineTop.Controls.Add(this.btnPrevFrame);
            this.pnlTimelineTop.Controls.Add(this.btnNextFrame);
            this.pnlTimelineTop.Controls.Add(this.btnAnimSpeed);

            this.trkTimeline.Dock = DockStyle.Bottom;
            this.trkTimeline.Height = 18;
            this.trkTimeline.Minimum = 0;
            this.trkTimeline.Maximum = 1000;
            this.trkTimeline.Value = 0;
            this.trkTimeline.Enabled = false;
            this.trkTimeline.Name = "trkTimeline";
            this.trkTimeline.UserScrubbed += new System.EventHandler(this.trkTimeline_UserScrubbed);

            this.pnlTimeline.Controls.Add(this.trkTimeline);
            this.pnlTimeline.Controls.Add(this.pnlTimelineTop);

            // pnlActions (Motions tab 1-row transport + clip selector + motion export)
            this.pnlActions.Dock = DockStyle.Bottom;
            this.pnlActions.Height = 34;
            this.pnlActions.ColumnCount = 3;
            this.pnlActions.RowCount = 1;
            this.pnlActions.Padding = new Padding(0, 4, 0, 0);
            this.pnlActions.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 28F));
            this.pnlActions.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 33F));
            this.pnlActions.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 39F));
            this.pnlActions.RowStyles.Add(new RowStyle(SizeType.Absolute, 30F));
            this.pnlActions.Name = "pnlActions";

            this.btnMdlPropPlayStopAnim.Dock = DockStyle.Fill;
            this.btnMdlPropPlayStopAnim.Margin = new Padding(0, 0, 3, 0);
            this.btnMdlPropPlayStopAnim.Name = "btnMdlPropPlayStopAnim";
            this.btnMdlPropPlayStopAnim.Text = "Play";
            this.btnMdlPropPlayStopAnim.Tag = "accent";
            this.btnMdlPropPlayStopAnim.Click += new System.EventHandler(this.btnMdlPropPlayStopAnim_Click);

            this.btnModelSelectMotions.Dock = DockStyle.Fill;
            this.btnModelSelectMotions.Margin = new Padding(2, 0, 2, 0);
            this.btnModelSelectMotions.Name = "btnModelSelectMotions";
            this.btnModelSelectMotions.Text = "Select...";
            this.btnModelSelectMotions.UseMnemonic = false;
            this.btnModelSelectMotions.Enabled = false;
            this.btnModelSelectMotions.Click += new System.EventHandler(this.btnModelSelectMotions_Click);

            this.btnModelExportMotion.Dock = DockStyle.Fill;
            this.btnModelExportMotion.Margin = new Padding(3, 0, 0, 0);
            this.btnModelExportMotion.Name = "btnModelExportMotion";
            this.btnModelExportMotion.Text = "Export Anims...";
            this.btnModelExportMotion.UseMnemonic = false;
            this.btnModelExportMotion.Click += new System.EventHandler(this.btnModelExportMotion_Click);

            this.pnlActions.Controls.Add(this.btnMdlPropPlayStopAnim, 0, 0);
            this.pnlActions.Controls.Add(this.btnModelSelectMotions, 1, 0);
            this.pnlActions.Controls.Add(this.btnModelExportMotion, 2, 0);

            // Global Model Footer (persistent across ALL 5 tabs: Motions, Bones, FaceFX, Mods, Textures)
            this.pnlModelGlobalFooter.Dock = DockStyle.Bottom;
            this.pnlModelGlobalFooter.Height = 38;
            this.pnlModelGlobalFooter.Padding = new Padding(0, 7, 0, 0);
            this.pnlModelGlobalFooter.Name = "pnlModelGlobalFooter";
            this.pnlModelGlobalFooter.Paint += new PaintEventHandler(this.pnlModelGlobalFooter_Paint);

            this.tblModelGlobalFooter.Dock = DockStyle.Fill;
            this.tblModelGlobalFooter.ColumnCount = 2;
            this.tblModelGlobalFooter.RowCount = 1;
            this.tblModelGlobalFooter.Margin = new Padding(0);
            this.tblModelGlobalFooter.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 54F));
            this.tblModelGlobalFooter.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 46F));
            this.tblModelGlobalFooter.RowStyles.Add(new RowStyle(SizeType.Percent, 100F));
            this.tblModelGlobalFooter.Name = "tblModelGlobalFooter";

            this.btnModelExport.Dock = DockStyle.Fill;
            this.btnModelExport.Margin = new Padding(0, 0, 3, 0);
            this.btnModelExport.Name = "btnModelExport";
            this.btnModelExport.Tag = "accent";
            this.btnModelExport.Text = "Export Model...";
            this.btnModelExport.Click += new System.EventHandler(this.btnModelExport_Click);

            this.btnModelInfo.Dock = DockStyle.Fill;
            this.btnModelInfo.Margin = new Padding(3, 0, 0, 0);
            this.btnModelInfo.Name = "btnModelInfo";
            this.btnModelInfo.Text = "Model Info...";
            this.btnModelInfo.Click += new System.EventHandler(this.btnModelInfo_Click);

            this.pnlSceneExportBar.Dock = DockStyle.Top;
            this.pnlSceneExportBar.Height = 48;
            this.pnlSceneExportBar.Padding = new Padding(0, 0, 0, 5);
            this.pnlSceneExportBar.Name = "pnlSceneExportBar";
            this.pnlSceneExportBar.Visible = false;

            this.lblSceneSummary.Dock = DockStyle.Top;
            this.lblSceneSummary.Height = 15;
            this.lblSceneSummary.AutoEllipsis = true;
            this.lblSceneSummary.UseMnemonic = false;
            this.lblSceneSummary.Tag = "accent";
            this.lblSceneSummary.TextAlign = ContentAlignment.MiddleLeft;
            this.lblSceneSummary.Name = "lblSceneSummary";
            this.lblSceneSummary.Text = "VIEWPORT SCENE";

            this.btnSceneExport.Dock = DockStyle.Fill;
            this.btnSceneExport.Margin = new Padding(0, 2, 0, 0);
            this.btnSceneExport.Name = "btnSceneExport";
            this.btnSceneExport.Tag = "accent";
            this.btnSceneExport.Text = "Export Scene...";
            this.btnSceneExport.Click += new System.EventHandler(this.btnSceneExport_Click);

            this.pnlSceneExportBar.Controls.Add(this.btnSceneExport);
            this.pnlSceneExportBar.Controls.Add(this.lblSceneSummary);

            this.tblModelGlobalFooter.Controls.Add(this.btnModelExport, 0, 0);
            this.tblModelGlobalFooter.Controls.Add(this.btnModelInfo, 1, 0);
            this.pnlModelGlobalFooter.Controls.Add(this.tblModelGlobalFooter);
            this.pnlModelGlobalFooter.Controls.Add(this.pnlSceneExportBar);

            // lstMdlPropMotions (fills remaining vertical space)
            this.lstMdlPropMotions.Dock = DockStyle.Fill;
            this.lstMdlPropMotions.IntegralHeight = false;
            this.lstMdlPropMotions.FormattingEnabled = true;
            this.lstMdlPropMotions.Name = "lstMdlPropMotions";
            this.lstMdlPropMotions.SelectedIndexChanged += new System.EventHandler(this.lstMdlPropMotions_SelectedIndexChanged);

            this.pnlTabMotions.Controls.Add(this.lstMdlPropMotions);
            this.pnlTabMotions.Controls.Add(this.pnlLegacyBanner);
            this.pnlTabMotions.Controls.Add(this.lblMotionSubstInfo);
            this.pnlTabMotions.Controls.Add(this.pnlMotionSearchBorder);
            this.pnlTabMotions.Controls.Add(this.pnlMotionCatRow);
            this.pnlTabMotions.Controls.Add(this.pnlRigLayersDrawer);
            this.pnlTabMotions.Controls.Add(this.pnlRigAccordionHeader);
            this.pnlTabMotions.Controls.Add(this.pnlMotionsHeader);
            this.pnlTabMotions.Controls.Add(this.pnlTimeline);
            this.pnlTabMotions.Controls.Add(this.pnlActions);

            // =================================================================
            // TAB 2: BONES & LIVE METRICS
            // =================================================================
            this.mBonesPanel.Dock = DockStyle.Fill;
            this.mBonesPanel.Name = "bonesPanel";
            this.mBonesPanel.Visible = false;

            // =================================================================
            // TAB 3: FACEFX
            // =================================================================
            this.pnlTabFaceFX.Dock = DockStyle.Fill;
            this.pnlTabFaceFX.Name = "pnlTabFaceFX";
            this.pnlTabFaceFX.Visible = false;

            // pnlFaceFXInfo (actor path + matched bones badge + language combo)
            this.pnlFaceFXInfo.Dock = DockStyle.Top;
            this.pnlFaceFXInfo.Height = 68;
            this.pnlFaceFXInfo.Padding = new Padding(0, 0, 0, 4);
            this.pnlFaceFXInfo.Name = "pnlFaceFXInfo";

            this.pnlFaceFXHeaderRow.Dock = DockStyle.Top;
            this.pnlFaceFXHeaderRow.Height = 18;
            this.pnlFaceFXHeaderRow.Name = "pnlFaceFXHeaderRow";

            this.lblFaceFXHeader.Dock = DockStyle.Fill;
            this.lblFaceFXHeader.Text = "FACEFX ACTOR";
            this.lblFaceFXHeader.Tag = "section";
            this.lblFaceFXHeader.TextAlign = ContentAlignment.MiddleLeft;
            this.lblFaceFXHeader.Name = "lblFaceFXHeader";

            this.lblFaceFXBonesBadge.Dock = DockStyle.Right;
            this.lblFaceFXBonesBadge.Width = 96;
            this.lblFaceFXBonesBadge.Text = "0/0 bones";
            this.lblFaceFXBonesBadge.Tag = "muted";
            this.lblFaceFXBonesBadge.TextAlign = ContentAlignment.MiddleRight;
            this.lblFaceFXBonesBadge.UseMnemonic = false;
            this.lblFaceFXBonesBadge.Name = "lblFaceFXBonesBadge";

            this.pnlFaceFXHeaderRow.Controls.Add(this.lblFaceFXHeader);
            this.pnlFaceFXHeaderRow.Controls.Add(this.lblFaceFXBonesBadge);

            this.lblFaceFXActorPath.Dock = DockStyle.Top;
            this.lblFaceFXActorPath.Height = 20;
            this.lblFaceFXActorPath.Text = "No FaceFX actor loaded";
            this.lblFaceFXActorPath.Tag = "muted";
            this.lblFaceFXActorPath.AutoEllipsis = true;
            this.lblFaceFXActorPath.UseMnemonic = false;
            this.lblFaceFXActorPath.TextAlign = ContentAlignment.MiddleLeft;
            this.lblFaceFXActorPath.Name = "lblFaceFXActorPath";

            this.pnlFaceFXLangRow.Dock = DockStyle.Top;
            this.pnlFaceFXLangRow.Height = 24;
            this.pnlFaceFXLangRow.Padding = new Padding(0, 2, 0, 0);
            this.pnlFaceFXLangRow.Name = "pnlFaceFXLangRow";

            this.lblFaceFXLang.Dock = DockStyle.Left;
            this.lblFaceFXLang.Width = 60;
            this.lblFaceFXLang.Text = "Language";
            this.lblFaceFXLang.Tag = "muted";
            this.lblFaceFXLang.TextAlign = ContentAlignment.MiddleLeft;
            this.lblFaceFXLang.Name = "lblFaceFXLang";

            this.cmbFaceFXLang.Dock = DockStyle.Fill;
            this.cmbFaceFXLang.DropDownStyle = ComboBoxStyle.DropDownList;
            this.cmbFaceFXLang.Enabled = false;
            this.cmbFaceFXLang.Name = "cmbFaceFXLang";
            this.cmbFaceFXLang.SelectedIndexChanged += new System.EventHandler(this.cmbFaceFXLang_SelectedIndexChanged);

            this.pnlFaceFXLangRow.Controls.Add(this.cmbFaceFXLang);
            this.pnlFaceFXLangRow.Controls.Add(this.lblFaceFXLang);

            // Top dock order: inner first, outer last
            this.pnlFaceFXInfo.Controls.Add(this.pnlFaceFXLangRow);
            this.pnlFaceFXInfo.Controls.Add(this.lblFaceFXActorPath);
            this.pnlFaceFXInfo.Controls.Add(this.pnlFaceFXHeaderRow);

            // FaceFX search filter
            this.pnlFaceFXSearchBorder.Dock = DockStyle.Top;
            this.pnlFaceFXSearchBorder.Height = 28;
            this.pnlFaceFXSearchBorder.Padding = new Padding(0, 0, 0, 4);
            this.pnlFaceFXSearchBorder.Name = "pnlFaceFXSearchBorder";

            this.pnlFaceFXSearchHost.Dock = DockStyle.Fill;
            this.pnlFaceFXSearchHost.Padding = new Padding(1, 1, 1, 1);
            this.pnlFaceFXSearchHost.Name = "pnlFaceFXSearchHost";
            this.pnlFaceFXSearchHost.Paint += new PaintEventHandler(this.pnlFaceFXSearchHost_Paint);

            this.pnlFaceFXSearchPad.Dock = DockStyle.Fill;
            this.pnlFaceFXSearchPad.Padding = new Padding(6, 3, 2, 0);
            this.pnlFaceFXSearchPad.Name = "pnlFaceFXSearchPad";

            this.txtFaceFXFilter.Dock = DockStyle.Fill;
            this.txtFaceFXFilter.BorderStyle = BorderStyle.None;
            this.txtFaceFXFilter.Tag = "borderless";
            this.txtFaceFXFilter.Name = "txtFaceFXFilter";
            this.txtFaceFXFilter.TextChanged += new System.EventHandler(this.txtFaceFXFilter_TextChanged);

            this.btnClearFaceFXFilter.Dock = DockStyle.Right;
            this.btnClearFaceFXFilter.Width = 22;
            this.btnClearFaceFXFilter.Text = "\u00D7";
            this.btnClearFaceFXFilter.Tag = "icon_ghost";
            this.btnClearFaceFXFilter.Name = "btnClearFaceFXFilter";
            this.btnClearFaceFXFilter.Padding = Padding.Empty;
            this.btnClearFaceFXFilter.TextAlign = ContentAlignment.MiddleCenter;
            this.btnClearFaceFXFilter.UseCompatibleTextRendering = true;
            this.btnClearFaceFXFilter.Visible = false;
            this.btnClearFaceFXFilter.TabStop = false;
            this.btnClearFaceFXFilter.FlatStyle = FlatStyle.Flat;
            this.btnClearFaceFXFilter.Click += new System.EventHandler(this.btnClearFaceFXFilter_Click);

            this.btnFaceFXVoicedOnly.Dock = DockStyle.Right;
            this.btnFaceFXVoicedOnly.Width = 72;
            this.btnFaceFXVoicedOnly.Text = "\u266A 0";
            this.btnFaceFXVoicedOnly.Name = "btnFaceFXVoicedOnly";
            this.btnFaceFXVoicedOnly.Padding = Padding.Empty;
            this.btnFaceFXVoicedOnly.TextAlign = ContentAlignment.MiddleCenter;
            this.btnFaceFXVoicedOnly.TabStop = false;
            this.btnFaceFXVoicedOnly.FlatStyle = FlatStyle.Flat;
            this.btnFaceFXVoicedOnly.UseMnemonic = false;
            this.btnFaceFXVoicedOnly.Click += new System.EventHandler(this.btnFaceFXVoicedOnly_Click);

            this.pnlFaceFXSearchPad.Controls.Add(this.txtFaceFXFilter);
            this.pnlFaceFXSearchHost.Controls.Add(this.pnlFaceFXSearchPad);
            this.pnlFaceFXSearchHost.Controls.Add(this.btnClearFaceFXFilter);
            this.pnlFaceFXSearchBorder.Controls.Add(this.pnlFaceFXSearchHost);
            this.pnlFaceFXSearchBorder.Controls.Add(this.btnFaceFXVoicedOnly);

            // FaceFX animations list (owner-drawn)
            this.lstFaceFXAnims.Dock = DockStyle.Fill;
            this.lstFaceFXAnims.IntegralHeight = false;
            this.lstFaceFXAnims.DrawMode = DrawMode.OwnerDrawFixed;
            this.lstFaceFXAnims.SelectionMode = SelectionMode.MultiExtended;
            this.lstFaceFXAnims.ItemHeight = 19;
            this.lstFaceFXAnims.BorderStyle = BorderStyle.FixedSingle;
            this.lstFaceFXAnims.Name = "lstFaceFXAnims";
            this.lstFaceFXAnims.DrawItem += new DrawItemEventHandler(this.lstFaceFXAnims_DrawItem);
            this.lstFaceFXAnims.SelectedIndexChanged += new System.EventHandler(this.lstFaceFXAnims_SelectedIndexChanged);
            this.lstFaceFXAnims.KeyDown += new System.Windows.Forms.KeyEventHandler(this.lstFaceFXAnims_KeyDown);

            // FaceFX bottom controls: Weight + Voice Audio/Volume + Timeline + Play/Stop & AutoPlay
            this.pnlFaceFXControls.Dock = DockStyle.Bottom;
            this.pnlFaceFXControls.Height = 166;
            this.pnlFaceFXControls.Padding = new Padding(0, 6, 0, 0);
            this.pnlFaceFXControls.Name = "pnlFaceFXControls";

            this.pnlFaceFXWeightRow.Dock = DockStyle.Top;
            this.pnlFaceFXWeightRow.Height = 26;
            this.pnlFaceFXWeightRow.Name = "pnlFaceFXWeightRow";

            this.lblFaceFXWeightCap.Dock = DockStyle.Left;
            this.lblFaceFXWeightCap.Width = 54;
            this.lblFaceFXWeightCap.Text = "Weight";
            this.lblFaceFXWeightCap.Tag = "muted";
            this.lblFaceFXWeightCap.TextAlign = ContentAlignment.MiddleLeft;
            this.lblFaceFXWeightCap.Name = "lblFaceFXWeightCap";

            this.lblFaceFXWeightVal.Dock = DockStyle.Right;
            this.lblFaceFXWeightVal.Width = 38;
            this.lblFaceFXWeightVal.Text = "100%";
            this.lblFaceFXWeightVal.Tag = "muted";
            this.lblFaceFXWeightVal.TextAlign = ContentAlignment.MiddleRight;
            this.lblFaceFXWeightVal.Name = "lblFaceFXWeightVal";

            this.trkFaceFXWeight.Dock = DockStyle.Fill;
            this.trkFaceFXWeight.Minimum = 0;
            this.trkFaceFXWeight.Maximum = 100;
            this.trkFaceFXWeight.Value = 100;
            this.trkFaceFXWeight.Name = "trkFaceFXWeight";
            this.trkFaceFXWeight.ValueChanged += new System.EventHandler(this.trkFaceFXWeight_ValueChanged);

            this.pnlFaceFXWeightRow.Controls.Add(this.trkFaceFXWeight);
            this.pnlFaceFXWeightRow.Controls.Add(this.lblFaceFXWeightCap);
            this.pnlFaceFXWeightRow.Controls.Add(this.lblFaceFXWeightVal);

            // FaceFX voice audio toggle + volume slider row
            this.pnlFaceFXAudioRow.Dock = DockStyle.Top;
            this.pnlFaceFXAudioRow.Height = 28;
            this.pnlFaceFXAudioRow.Padding = new Padding(0, 2, 0, 2);
            this.pnlFaceFXAudioRow.Name = "pnlFaceFXAudioRow";

            this.btnFaceFXAudioToggle.Dock = DockStyle.Left;
            this.btnFaceFXAudioToggle.Width = 102;
            this.btnFaceFXAudioToggle.Text = "Voice: ON";
            this.btnFaceFXAudioToggle.Name = "btnFaceFXAudioToggle";
            this.btnFaceFXAudioToggle.Padding = Padding.Empty;
            this.btnFaceFXAudioToggle.TextAlign = ContentAlignment.MiddleCenter;
            this.btnFaceFXAudioToggle.TabStop = false;
            this.btnFaceFXAudioToggle.FlatStyle = FlatStyle.Flat;
            this.btnFaceFXAudioToggle.UseMnemonic = false;
            this.btnFaceFXAudioToggle.Click += new System.EventHandler(this.btnFaceFXAudioToggle_Click);

            this.lblFaceFXVolumeVal.Dock = DockStyle.Right;
            this.lblFaceFXVolumeVal.Width = 38;
            this.lblFaceFXVolumeVal.Text = "85%";
            this.lblFaceFXVolumeVal.Tag = "muted";
            this.lblFaceFXVolumeVal.TextAlign = ContentAlignment.MiddleRight;
            this.lblFaceFXVolumeVal.Name = "lblFaceFXVolumeVal";

            this.trkFaceFXVolume.Dock = DockStyle.Fill;
            this.trkFaceFXVolume.Minimum = 0;
            this.trkFaceFXVolume.Maximum = 100;
            this.trkFaceFXVolume.Value = 85;
            this.trkFaceFXVolume.Name = "trkFaceFXVolume";
            this.trkFaceFXVolume.ValueChanged += new System.EventHandler(this.trkFaceFXVolume_ValueChanged);

            this.pnlFaceFXAudioRow.Controls.Add(this.trkFaceFXVolume);
            this.pnlFaceFXAudioRow.Controls.Add(this.btnFaceFXAudioToggle);
            this.pnlFaceFXAudioRow.Controls.Add(this.lblFaceFXVolumeVal);

            this.lblFaceFXAudioStatus.Dock = DockStyle.Top;
            this.lblFaceFXAudioStatus.Height = 20;
            this.lblFaceFXAudioStatus.Text = "Voice: select a FaceFX clip";
            this.lblFaceFXAudioStatus.Tag = "muted";
            this.lblFaceFXAudioStatus.AutoEllipsis = true;
            this.lblFaceFXAudioStatus.UseMnemonic = false;
            this.lblFaceFXAudioStatus.TextAlign = ContentAlignment.MiddleLeft;
            this.lblFaceFXAudioStatus.Name = "lblFaceFXAudioStatus";

            this.pnlFaceFXTimeline.Dock = DockStyle.Top;
            this.pnlFaceFXTimeline.Height = 44;
            this.pnlFaceFXTimeline.Padding = new Padding(0, 2, 0, 4);
            this.pnlFaceFXTimeline.Name = "pnlFaceFXTimeline";

            this.lblFaceFXTime.Dock = DockStyle.Top;
            this.lblFaceFXTime.Height = 18;
            this.lblFaceFXTime.Text = "0.00s / 0.00s";
            this.lblFaceFXTime.Tag = "muted";
            this.lblFaceFXTime.TextAlign = ContentAlignment.MiddleLeft;
            this.lblFaceFXTime.Name = "lblFaceFXTime";

            this.trkFaceFXTimeline.Dock = DockStyle.Bottom;
            this.trkFaceFXTimeline.Height = 20;
            this.trkFaceFXTimeline.Minimum = 0;
            this.trkFaceFXTimeline.Maximum = 1000;
            this.trkFaceFXTimeline.Value = 0;
            this.trkFaceFXTimeline.Enabled = false;
            this.trkFaceFXTimeline.Name = "trkFaceFXTimeline";
            this.trkFaceFXTimeline.UserScrubbed += new System.EventHandler(this.trkFaceFXTimeline_UserScrubbed);

            this.pnlFaceFXTimeline.Controls.Add(this.trkFaceFXTimeline);
            this.pnlFaceFXTimeline.Controls.Add(this.lblFaceFXTime);

            this.pnlFaceFXPlayWrap.Dock = DockStyle.Bottom;
            this.pnlFaceFXPlayWrap.Height = 40;
            this.pnlFaceFXPlayWrap.Padding = new Padding(0, 6, 0, 2);
            this.pnlFaceFXPlayWrap.Name = "pnlFaceFXPlayWrap";

            this.btnFaceFXPlayStop.Dock = DockStyle.Fill;
            this.btnFaceFXPlayStop.Name = "btnFaceFXPlayStop";
            this.btnFaceFXPlayStop.Text = "Play FaceFX";
            this.btnFaceFXPlayStop.Tag = "accent";
            this.btnFaceFXPlayStop.Padding = Padding.Empty;
            this.btnFaceFXPlayStop.TextAlign = ContentAlignment.MiddleCenter;
            this.btnFaceFXPlayStop.UseMnemonic = false;
            this.btnFaceFXPlayStop.Enabled = false;
            this.btnFaceFXPlayStop.Click += new System.EventHandler(this.btnFaceFXPlayStop_Click);

            this.pnlFaceFXPlayGap.Dock = DockStyle.Right;
            this.pnlFaceFXPlayGap.Width = 6;
            this.pnlFaceFXPlayGap.Name = "pnlFaceFXPlayGap";

            this.btnFaceFXAutoPlay.Dock = DockStyle.Right;
            this.btnFaceFXAutoPlay.Width = 84;
            this.btnFaceFXAutoPlay.Name = "btnFaceFXAutoPlay";
            this.btnFaceFXAutoPlay.Text = "Auto-Play";
            this.btnFaceFXAutoPlay.Padding = Padding.Empty;
            this.btnFaceFXAutoPlay.TextAlign = ContentAlignment.MiddleCenter;
            this.btnFaceFXAutoPlay.TabStop = false;
            this.btnFaceFXAutoPlay.FlatStyle = FlatStyle.Flat;
            this.btnFaceFXAutoPlay.UseMnemonic = false;
            this.btnFaceFXAutoPlay.Click += new System.EventHandler(this.btnFaceFXAutoPlay_Click);

            this.pnlFaceFXPlayWrap.Controls.Add(this.btnFaceFXPlayStop);
            this.pnlFaceFXPlayWrap.Controls.Add(this.pnlFaceFXPlayGap);
            this.pnlFaceFXPlayWrap.Controls.Add(this.btnFaceFXAutoPlay);

            this.pnlFaceFXExportWrap.Dock = DockStyle.Bottom;
            this.pnlFaceFXExportWrap.Height = 34;
            this.pnlFaceFXExportWrap.Padding = new Padding(0, 4, 0, 2);
            this.pnlFaceFXExportWrap.Name = "pnlFaceFXExportWrap";

            this.btnFaceFXExport.Dock = DockStyle.Fill;
            this.btnFaceFXExport.Name = "btnFaceFXExport";
            this.btnFaceFXExport.Text = "Export FaceFX...";
            this.btnFaceFXExport.Padding = Padding.Empty;
            this.btnFaceFXExport.TextAlign = ContentAlignment.MiddleCenter;
            this.btnFaceFXExport.UseMnemonic = false;
            this.btnFaceFXExport.Enabled = false;
            this.btnFaceFXExport.Click += new System.EventHandler(this.btnFaceFXExport_Click);

            this.pnlFaceFXExportWrap.Controls.Add(this.btnFaceFXExport);

            this.pnlFaceFXControls.Controls.Add(this.pnlFaceFXTimeline);
            this.pnlFaceFXControls.Controls.Add(this.lblFaceFXAudioStatus);
            this.pnlFaceFXControls.Controls.Add(this.pnlFaceFXAudioRow);
            this.pnlFaceFXControls.Controls.Add(this.pnlFaceFXWeightRow);
            this.pnlFaceFXControls.Controls.Add(this.pnlFaceFXPlayWrap);
            this.pnlFaceFXControls.Controls.Add(this.pnlFaceFXExportWrap);

            // Assemble FaceFX tab
            this.pnlTabFaceFX.Controls.Add(this.lstFaceFXAnims);
            this.pnlTabFaceFX.Controls.Add(this.pnlFaceFXSearchBorder);
            this.pnlTabFaceFX.Controls.Add(this.pnlFaceFXInfo);
            this.pnlTabFaceFX.Controls.Add(this.pnlFaceFXControls);

            // Add all 5 tabs to pnlTabHost
            this.mTexturesPanel.Dock = DockStyle.Fill;
            this.mTexturesPanel.Name = "texturesPanel";
            this.mTexturesPanel.Visible = false;
            this.pnlTabHost.Controls.Add(this.pnlTabMotions);
            this.pnlTabHost.Controls.Add(this.mBonesPanel);
            this.pnlTabHost.Controls.Add(this.pnlTabFaceFX);
            this.pnlTabHost.Controls.Add(this.mAttachmentsPanel);
            this.pnlTabHost.Controls.Add(this.mTexturesPanel);

            // Assemble root dock order: Fill first, then Bottom global footer, then inner Top, then outer Top
            this.pnlMdlProps.Controls.Add(this.pnlTabHost);
            this.pnlMdlProps.Controls.Add(this.pnlModelGlobalFooter);
            this.pnlMdlProps.Controls.Add(this.pnlInspectorTabs);
            this.pnlMdlProps.Controls.Add(this.pnlStats);

            // ModelInfoPanel
            this.AutoScaleDimensions = new SizeF(6F, 13F);
            this.AutoScaleMode = AutoScaleMode.Font;
            this.Controls.Add(this.pnlMdlProps);
            this.Margin = new Padding(0);
            this.Name = "ModelInfoPanel";
            this.Size = new Size(300, 620);

            this.pnlFaceFXExportWrap.ResumeLayout(false);
            this.pnlFaceFXPlayWrap.ResumeLayout(false);
            this.pnlFaceFXTimeline.ResumeLayout(false);
            this.pnlFaceFXWeightRow.ResumeLayout(false);
            this.pnlFaceFXControls.ResumeLayout(false);
            this.pnlFaceFXSearchPad.ResumeLayout(false);
            this.pnlFaceFXSearchPad.PerformLayout();
            this.pnlFaceFXSearchHost.ResumeLayout(false);
            this.pnlFaceFXSearchHost.PerformLayout();
            this.pnlFaceFXSearchBorder.ResumeLayout(false);
            this.pnlFaceFXLangRow.ResumeLayout(false);
            this.pnlFaceFXHeaderRow.ResumeLayout(false);
            this.pnlFaceFXInfo.ResumeLayout(false);
            this.pnlTabFaceFX.ResumeLayout(false);
            this.pnlTimelineTop.ResumeLayout(false);
            this.pnlTimeline.ResumeLayout(false);
            this.pnlMotionSearchPad.ResumeLayout(false);
            this.pnlMotionSearchPad.PerformLayout();
            this.pnlMotionSearchHost.ResumeLayout(false);
            this.pnlMotionSearchHost.PerformLayout();
            this.pnlMotionSearchBorder.ResumeLayout(false);
            this.pnlLegacyBannerBtns.ResumeLayout(false);
            this.pnlLegacyBanner.ResumeLayout(false);
            this.pnlMotionCatRow.ResumeLayout(false);
            this.pnlFaceLayerBtns.ResumeLayout(false);
            this.pnlFaceLayerRow.ResumeLayout(false);
            this.pnlPartitionRow.ResumeLayout(false);
            this.pnlRigLayersDrawer.ResumeLayout(false);
            this.pnlRigAccordionHeader.ResumeLayout(false);
            this.pnlMotionsHeader.ResumeLayout(false);
            this.pnlActions.ResumeLayout(false);
            this.pnlTabMotions.ResumeLayout(false);
            this.pnlTabHost.ResumeLayout(false);
            this.tblModelGlobalFooter.ResumeLayout(false);
            this.pnlSceneExportBar.ResumeLayout(false);
            this.pnlModelGlobalFooter.ResumeLayout(false);
            this.tblInspectorTabs.ResumeLayout(false);
            this.pnlInspectorTabs.ResumeLayout(false);
            this.tblStats.ResumeLayout(false);
            this.pnlStatsTopRow.ResumeLayout(false);
            this.pnlStats.ResumeLayout(false);
            this.pnlMdlProps.ResumeLayout(false);
            this.ResumeLayout(false);
        }

        #endregion

        private Panel pnlMdlProps;
        private Panel pnlStats;
        private Panel pnlStatsTopRow;
        private Label lblStatsHeader;
        private TableLayoutPanel tblStats;
        private Panel pnlInspectorTabs;
        private TableLayoutPanel tblInspectorTabs;
        private Button btnTabMotions;
        private Button btnTabBones;
        private Button btnTabFaceFX;
        private Button btnTabAttachments;
        private Button btnTabTextures;
        private Panel pnlTabHost;
        private Panel pnlModelGlobalFooter;
        private Panel pnlSceneExportBar;
        private Label lblSceneSummary;
        private Button btnSceneExport;
        private TableLayoutPanel tblModelGlobalFooter;
        private Panel pnlTabMotions;
        private Panel pnlMotionsHeader;
        private Label lblAnimsHeader;
        private Button btnAutoHud;
        private Button btnAutoPlayAnim;
        private Panel pnlRigAccordionHeader;
        private Button btnToggleRigLayers;
        private Panel pnlRigLayersDrawer;
        private Panel pnlPartitionRow;
        private Label lblPartitionMode;
        private DarkComboBox cmbPartitionMode;
        private Panel pnlFaceLayerRow;
        private Label lblFaceBase;
        private DarkComboBox cmbFaceBase;
        private Panel pnlFaceLayerBtns;
        private Button btnFaceDelta;
        private Button btnMotionSubst;
        private Panel pnlMotionCatRow;
        private Label lblMotionCat;
        private DarkComboBox cmbMotionCategory;
        private DarkComboBox cmbMotionGen;
        private Label lblMotionSubstInfo;
        private Panel pnlLegacyBanner;
        private Label lblLegacyBannerTitle;
        private Panel pnlLegacyBannerBtns;
        private Button btnTogglePatchOverlay;
        private Button btnLegacyFix;
        private Button btnOpenPatchDir;
        private Panel pnlMotionSearchBorder;
        private Panel pnlMotionSearchHost;
        private Panel pnlMotionSearchPad;
        private TextBox txtMotionFilter;
        private Button btnClearMotionFilter;
        private Panel pnlTimeline;
        private Panel pnlTimelineTop;
        private Label lblTimelineInfo;
        private Button btnPrevFrame;
        private Button btnNextFrame;
        private Button btnAnimSpeed;
        private DarkSlider trkTimeline;
        private TableLayoutPanel pnlActions;
        private Button btnModelInfo;
        private Button btnModelExport;
        private Button btnMdlPropPlayStopAnim;
        private ListBox lstMdlPropMotions;
        private Label lblMdlPropJoints;
        private Label label9;
        private Label lblMdlPropTriangles;
        private Label label8;
        private Label lblMdlPropVertices;
        private Label label7;
        private Label lblMdlPropType;
        private Label label3;
        private Label lblMdlPropNumAnims;
        private Label label1;
        private Button btnModelSelectMotions;
        private Button btnModelExportMotion;
        private DarkComboBox lstLods;
        private Label labelLods;

        private BoneMetricsPanel mBonesPanel;
        private WeaponAttachmentsPanel mAttachmentsPanel;
        private ModelTexturesPanel mTexturesPanel;

        private Panel pnlTabFaceFX;
        private Panel pnlFaceFXInfo;
        private Panel pnlFaceFXHeaderRow;
        private Label lblFaceFXHeader;
        private Label lblFaceFXBonesBadge;
        private Label lblFaceFXActorPath;
        private Panel pnlFaceFXLangRow;
        private Label lblFaceFXLang;
        private DarkComboBox cmbFaceFXLang;
        private Panel pnlFaceFXSearchBorder;
        private Panel pnlFaceFXSearchHost;
        private Panel pnlFaceFXSearchPad;
        private TextBox txtFaceFXFilter;
        private Button btnClearFaceFXFilter;
        private Button btnFaceFXVoicedOnly;
        private ListBox lstFaceFXAnims;
        private Panel pnlFaceFXControls;
        private Panel pnlFaceFXWeightRow;
        private Label lblFaceFXWeightCap;
        private Label lblFaceFXWeightVal;
        private DarkSlider trkFaceFXWeight;
        private Panel pnlFaceFXAudioRow;
        private Button btnFaceFXAudioToggle;
        private Label lblFaceFXVolumeVal;
        private DarkSlider trkFaceFXVolume;
        private Label lblFaceFXAudioStatus;
        private Panel pnlFaceFXTimeline;
        private Label lblFaceFXTime;
        private DarkSlider trkFaceFXTimeline;
        private Panel pnlFaceFXPlayWrap;
        private Button btnFaceFXPlayStop;
        private Panel pnlFaceFXPlayGap;
        private Button btnFaceFXAutoPlay;
        private Panel pnlFaceFXExportWrap;
        private Button btnFaceFXExport;
    }
}
