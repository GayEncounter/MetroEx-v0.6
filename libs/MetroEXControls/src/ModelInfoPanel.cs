using System;
using System.Collections.Generic;
using System.Drawing;
using System.Globalization;
using System.Windows.Forms;

namespace MetroEXControls {
    public partial class ModelInfoPanel : UserControl {
        private sealed class MotionListItem {
            public int Index;
            public string Name;
            public int Category; // 0=Body, 1=FaceModelNative, 2=FaceDelta, 3=FaceOtherCharacter
            public int Generation; // 0=Unknown, 1=Static, 2=Legacy30Fps, 3=Native120Fps
            public bool IsPatched;
            public bool IsDelta;
            public string SubstTarget;
            public string DisplayText;
            public override string ToString() { return DisplayText ?? Name; }
        }

        private sealed class PartitionComboItem {
            public int Mode;
            public int ExplicitPartIdx;
            public string Label;
            public override string ToString() { return Label; }
        }

        private sealed class LodComboItem {
            public int LodId;
            public string Label;
            public override string ToString() { return Label; }
        }

        public delegate void OnButtonClicked(Object sender);
        public delegate void OnListSelectionChanged(int selection);

        // Existing callbacks (preserved 100% intact)
        public OnButtonClicked OnPlayButtonClicked { get; set; }
        public OnButtonClicked OnInfoButtonClicked { get; set; }
        public OnButtonClicked OnModelExportButtonClicked { get; set; }
        public OnButtonClicked OnSceneExportButtonClicked { get; set; }
        public OnButtonClicked OnMotionExportButtonClicked { get; set; }
        public Action OnSelectMotionsClicked { get; set; }
        public Action OnFaceFXExportClicked { get; set; }
        public OnListSelectionChanged OnMotionsListSelectionChanged { get; set; }
        public OnListSelectionChanged OnLodsListSelectionChanged { get; set; }
        public Action<bool> OnAutoPlayToggled { get; set; }
        public Action<bool> OnAutoHudToggled { get; set; }
        public Action<float> OnTimelineScrubbed { get; set; }
        public Action<int> OnStepFrameClicked { get; set; }
        public Action<float> OnSpeedChanged { get; set; }

        // New Studio Inspector callbacks
        public Action<string> OnActiveTabChanged { get; set; }
        public Action<int, int> OnPartitionModeChanged { get; set; }
        public Action<int> OnFaceBaseModeChanged { get; set; }
        public Action<bool> OnApplyMotionSubstToggled { get; set; }
        public Action<bool> OnFaceDeltaToggled { get; set; }
        public Action<bool> OnPatchOverlayToggled { get; set; }
        public Action OnOpenLegacyRepairClicked { get; set; }
        public Action OnOpenPatchFolderClicked { get; set; }
        public Action<string> OnFaceFXLanguageChanged { get; set; }
        public Action<int> OnFaceFXAnimSelected { get; set; }
        public Action OnFaceFXPlayStopClicked { get; set; }
        public Action<float> OnFaceFXWeightChanged { get; set; }
        public Action<float> OnFaceFXScrubbed { get; set; }
        public Action<bool> OnFaceFXAudioToggled { get; set; }
        public Action<int> OnFaceFXAudioVolumeChanged { get; set; }
        public Action<bool> OnFaceFXAutoPlayToggled { get; set; }

        // Forwarding convenience properties for BoneMetricsPanel, WeaponAttachmentsPanel & ModelTexturesPanel callbacks
        public BoneMetricsPanel BonesPanel { get { return mBonesPanel; } }
        public WeaponAttachmentsPanel AttachmentsPanel { get { return mAttachmentsPanel; } }
        public ModelTexturesPanel TexturesPanel { get { return mTexturesPanel; } }

        public Action<int> OnTextureMipGlobalChanged {
            get { return mTexturesPanel.OnGlobalMipChanged; }
            set { mTexturesPanel.OnGlobalMipChanged = value; }
        }
        public Action<int> OnTextureMipFallbackChanged {
            get { return mTexturesPanel.OnFallbackMipChanged; }
            set { mTexturesPanel.OnFallbackMipChanged = value; }
        }
        public Action<bool> OnTextureMipSyncBumpToggled {
            get { return mTexturesPanel.OnSyncBumpToggled; }
            set { mTexturesPanel.OnSyncBumpToggled = value; }
        }
        public Action<string, int> OnTextureMipOverrideChanged {
            get { return mTexturesPanel.OnTextureOverrideChanged; }
            set { mTexturesPanel.OnTextureOverrideChanged = value; }
        }
        public Action<string, string> OnTextureVariantChanged {
            get { return mTexturesPanel.OnTextureVariantChanged; }
            set { mTexturesPanel.OnTextureVariantChanged = value; }
        }
        public Action OnTextureMipResetOverridesClicked {
            get { return mTexturesPanel.OnResetOverridesClicked; }
            set { mTexturesPanel.OnResetOverridesClicked = value; }
        }
        public Action<bool, bool, bool> OnTextureExportMipOptionsChanged {
            get { return mTexturesPanel.OnExportMipOptionsChanged; }
            set { mTexturesPanel.OnExportMipOptionsChanged = value; }
        }
        public Action OnExportModelTexturesClicked {
            get { return mTexturesPanel.OnExportTexturesClicked; }
            set { mTexturesPanel.OnExportTexturesClicked = value; }
        }

        public void SetModelTexturesState(int globalTargetDim, int missingFallbackDim, bool syncBump, IList<ModelTextureItemEntry> items) {
            if (mTexturesPanel != null) {
                mTexturesPanel.SetState(globalTargetDim, missingFallbackDim, syncBump, items);
            }
        }

        public void SetTextureExportMipOptions(bool allMips, bool selectedOnly, bool fallbackLower) {
            if (mTexturesPanel != null) {
                mTexturesPanel.SetExportMipOptions(allMips, selectedOnly, fallbackLower);
            }
        }

        public Action<bool> OnAutoAttachModsToggled {
            get { return mAttachmentsPanel.OnAutoAttachToggled; }
            set { mAttachmentsPanel.OnAutoAttachToggled = value; }
        }
        public Action<string, bool> OnWeaponAttachmentToggled {
            get { return mAttachmentsPanel.OnAttachmentToggled; }
            set { mAttachmentsPanel.OnAttachmentToggled = value; }
        }
        public Action<string> OnGasmaskVariantSelected {
            get { return mAttachmentsPanel.OnGasmaskVariantSelected; }
            set { mAttachmentsPanel.OnGasmaskVariantSelected = value; }
        }
        public Action OnResetWeaponAttachmentsClicked {
            get { return mAttachmentsPanel.OnResetAutoClicked; }
            set { mAttachmentsPanel.OnResetAutoClicked = value; }
        }
        public Action OnClearWeaponAttachmentsClicked {
            get { return mAttachmentsPanel.OnClearAllClicked; }
            set { mAttachmentsPanel.OnClearAllClicked = value; }
        }
        public Action<int> OnGasmaskGlassStateChanged {
            get { return mAttachmentsPanel.OnGasmaskGlassStateChanged; }
            set { mAttachmentsPanel.OnGasmaskGlassStateChanged = value; }
        }
        public void SetGasmaskGlassState(bool visible, int stateIndex) {
            if (mAttachmentsPanel != null) {
                mAttachmentsPanel.SetGasmaskGlassState(visible, stateIndex);
            }
        }

        private int mActiveAttachmentsCount = 0;
        private int mSelectedMotionsCount = 0;
        private bool mHasViewportScene = false;
        private int mSceneExtraPartsCount = 0;
        private int mSceneHiddenBonesCount = 0;
        private bool mSceneHasAttachedModel = false;
        private string mSceneTooltipText = string.Empty;

        public void SetViewportSceneState(bool hasScene, int extraPartsCount, int hiddenBonesCount, bool hasAttachedModel, string tooltipText) {
            mHasViewportScene = hasScene;
            mSceneExtraPartsCount = Math.Max(0, extraPartsCount);
            mSceneHiddenBonesCount = Math.Max(0, hiddenBonesCount);
            mSceneHasAttachedModel = hasAttachedModel;
            mSceneTooltipText = tooltipText ?? string.Empty;
            UpdateViewportSceneFooterUi();
        }

        private void UpdateViewportSceneFooterUi() {
            if (this.pnlSceneExportBar == null || this.btnSceneExport == null || this.btnModelExport == null) return;
            this.pnlSceneExportBar.Visible = mHasViewportScene;
            int barH = Math.Max(36, MetroTheme.S(48));
            int lblH = Math.Max(13, MetroTheme.S(16));
            int baseFooterH = Math.Max(28, MetroTheme.S(38));
            this.lblSceneSummary.Height = lblH;
            this.pnlSceneExportBar.Height = barH;
            this.pnlModelGlobalFooter.Height = mHasViewportScene ? (baseFooterH + barH) : baseFooterH;

            if (mHasViewportScene) {
                string summary = UiStrings.T("VIEWPORT SCENE", "СЦЕНА ВЬЮПОРТА");
                if (mSceneExtraPartsCount > 0) {
                    summary += mSceneHasAttachedModel
                        ? UiStrings.T(" · 1 + " + mSceneExtraPartsCount + " (HUD/att)", " · 1 + " + mSceneExtraPartsCount + " (HUD/мод.)")
                        : UiStrings.T(" · 1 + " + mSceneExtraPartsCount + " mod(s)", " · 1 + " + mSceneExtraPartsCount + " мод.");
                }
                if (mSceneHiddenBonesCount > 0) {
                    summary += UiStrings.T(" · " + mSceneHiddenBonesCount + " hidden", " · скрыто " + mSceneHiddenBonesCount);
                }
                this.lblSceneSummary.Text = summary;
                this.btnSceneExport.Text = (mSceneExtraPartsCount > 0)
                    ? UiStrings.T("Export Scene (+" + mSceneExtraPartsCount + ")...", "Экспорт сцены (+" + mSceneExtraPartsCount + ")...")
                    : UiStrings.T("Export Scene...", "Экспорт сцены...");
                this.btnModelExport.Text = UiStrings.T("Model Only...", "Только модель...");
                this.btnModelExport.Tag = null;
                this.btnSceneExport.Tag = "accent";
            } else {
                this.btnModelExport.Text = UiStrings.T("Export Model...", "Экспорт модели...");
                this.btnModelExport.Tag = "accent";
            }

            MetroTheme.Apply(this.btnModelExport);
            MetroTheme.Apply(this.btnSceneExport);
            if (this.mToolTip != null) {
                this.mToolTip.SetToolTip(this.btnSceneExport,
                    !string.IsNullOrEmpty(mSceneTooltipText)
                        ? mSceneTooltipText
                        : UiStrings.T("Export the full assembled viewport scene (model + attachments + hidden parts)",
                                      "Экспортировать собранную сцену вьюпорта (модель + модули/аттачи + скрытые части)"));
                this.mToolTip.SetToolTip(this.btnModelExport,
                    mHasViewportScene
                        ? UiStrings.T("Export ONLY the bare base .model file without viewport attachments",
                                      "Экспортировать ТОЛЬКО базовый файл .model без модулей вьюпорта")
                        : UiStrings.T("Export current model (FBX/OBJ)", "Экспортировать текущую модель (FBX/OBJ)"));
            }
            this.pnlModelGlobalFooter.PerformLayout();
        }

        public void SetWeaponAttachmentsState(string weaponTitle, string motionHint, bool autoAttachEnabled, IList<WeaponAttachItemEntry> items) {
            SetWeaponAttachmentsState(weaponTitle, motionHint, autoAttachEnabled, items,
                (items != null && items.Count > 0) ? ModuleContextKind.Weapon : ModuleContextKind.None);
        }

        public void SetWeaponAttachmentsState(string weaponTitle, string motionHint, bool autoAttachEnabled, IList<WeaponAttachItemEntry> items, ModuleContextKind contextKind) {
            int active = 0;
            if (items != null) {
                for (int i = 0; i < items.Count; ++i) {
                    if (items[i] != null && items[i].Enabled) active++;
                }
            }
            mActiveAttachmentsCount = active;
            if (mAttachmentsPanel != null) {
                mAttachmentsPanel.SetState(weaponTitle, motionHint, autoAttachEnabled, items, contextKind);
            }
            UpdateAttachmentsTabText();
        }

        private void UpdateAttachmentsTabText() {
            if (this.btnTabAttachments == null) return;
            this.btnTabAttachments.Text = UiStrings.T("Meshes", "Меши");
        }

        public Action<uint> OnBoneSectionMaskChanged {
            get { return mBonesPanel.OnBoneSectionMaskChanged; }
            set { mBonesPanel.OnBoneSectionMaskChanged = value; }
        }

        public Action<int> OnBoneSelected {
            get { return mBonesPanel.OnBoneSelected; }
            set { mBonesPanel.OnBoneSelected = value; }
        }

        public Action<int> OnFocusBoneClicked {
            get { return mBonesPanel.OnFocusBoneClicked; }
            set { mBonesPanel.OnFocusBoneClicked = value; }
        }

        public Action<bool> OnShowBoneNamesToggled {
            get { return mBonesPanel.OnShowBoneNamesToggled; }
            set { mBonesPanel.OnShowBoneNamesToggled = value; }
        }

        public Action<bool> OnEvalDrivenBonesToggled {
            get { return mBonesPanel.OnEvalDrivenBonesToggled; }
            set { mBonesPanel.OnEvalDrivenBonesToggled = value; }
        }

        public Action<float> OnSparklineScrubbed {
            get { return mBonesPanel.OnSparklineScrubbed; }
            set { mBonesPanel.OnSparklineScrubbed = value; }
        }

        public uint SectionMask { get { return mBonesPanel.SectionMask; } }
        public void SetSectionMask(uint mask) { mBonesPanel.SetSectionMask(mask); }
        public void SetShowBoneNames(bool show) { mBonesPanel.SetShowBoneNames(show); }
        public void SetEvalDrivenBones(bool eval) { mBonesPanel.SetEvalDrivenBones(eval); }
        public void SetBonesList(BoneListEntry[] bones) { mBonesPanel.SetBonesList(bones); }
        public void SelectBoneSilently(int boneIdx) { mBonesPanel.SelectBoneSilently(boneIdx); }
        public void UpdateBoneMetrics(BoneMetricsSnapshot snap) { mBonesPanel.UpdateBoneMetrics(snap); }
        public void SetBoneTimelineSeries(BoneTimelineSeries series) { mBonesPanel.SetBoneTimelineSeries(series); }
        public void SetCurrentPlayheadTime(float sec) { mBonesPanel.SetCurrentPlayheadTime(sec); }
        public bool BoneFocusLockActive { get { return mBonesPanel != null && mBonesPanel.BoneFocusLockActive; } }
        public void SetBoneFocusLockActive(bool active) { if (mBonesPanel != null) mBonesPanel.SetBoneFocusLockActive(active); }

        private readonly List<MotionListItem> mAllMotions = new List<MotionListItem>();
        private readonly List<FaceFXAnimEntry> mAllFaceFXAnims = new List<FaceFXAnimEntry>();
        private static readonly float[] kSpeedSteps = new float[] { 0.25f, 0.5f, 1.0f, 2.0f };
        private int mSpeedStepIdx = 2; // 1.0x
        private bool mAutoPlayAnimations = true;
        private bool mAutoHudEnabled = true;
        private int mFaceBaseMode = 0;
        private string mDefaultFaceName = string.Empty;
        private bool mApplyMotionSubst = true;
        private bool mHasFaceDelta = false;
        private bool mEnableFaceDelta = false;
        private int mLastPartMode = -1;
        private int mLastPartExplicitIdx = -2;
        private string mLastFaceAutoLabel = null;
        private string mLastFaceBaseToolTip = null;
        private int mMotionCategoryFilter = 0; // 0=All, 1=Recommended, 2=FaceModel, 3=FaceDelta, 4=FaceOther, 5=Body
        private int mMotionGenFilter = 0;      // 0=All, 1=Native120Fps, 2=Legacy30Fps, 3=PatchedOnly
        private bool mPatchOverlayEnabled = true;
        private bool mPatchCacheExists = false;
        private int mLegacyBannerSeverity = 0; // 0=neutral, 1=warn(amber), 2=patched(green)
        private Color mLegacyBannerAccent = MetroTheme.AccentPrimary;
        private string mLastLegacyBannerTip = null;
        private bool mSuppressMotionEvent = false;
        private bool mSuppressPartitionEvent = false;
        private bool mSuppressFaceBaseEvent = false;
        private bool mSuppressCategoryEvent = false;
        private bool mSuppressGenEvent = false;
        private bool mSuppressFaceFXLangEvent = false;
        private bool mSuppressFaceFXAnimEvent = false;
        private bool mSuppressLodEvent = false;
        private readonly List<int> mAvailableLodIds = new List<int>();
        private int mCurrentLodId = 0;
        private string mActiveTab = "motions";
        private int mSelectedFaceFXAnimIdx = -1;
        private Color mFaceFXBadgeColor = MetroTheme.TextMuted;
        private bool mFaceFXAudioEnabled = true;
        private int mFaceFXAudioVolume = 85;
        private bool mFaceFXHasAudio = false;
        private bool mFaceFXVoicedOnly = false;
        private int mFaceFXVoicedCount = 0;
        private bool mFaceFXIsPlaying = false;
        private bool mFaceFXAutoPlay = true;
        private bool mSuppressFaceFXVolumeEvent = false;
        private bool mCustomResourcesDisposed = false;
        private ToolTip mToolTip;

        // Cached GDI resources (disposed cleanly in DisposeCustomResources)
        private Font mFontTabActive;
        private Font mFontTabNormal;
        private Button mHoveredTabBtn;
        private Font mFontBtnSmall;
        private Font mFontBtnTiny;
        private Font mFontStatCap;
        private Font mFontClearIcon;
        private Font mFontMono8;
        private Font mFontFaceFXList;
        private Pen mBorderStrongPen;
        private SolidBrush mTabAccentBrush;
        private SolidBrush mTabBorderBrush;
        private SolidBrush mListBgBrush;
        private SolidBrush mListSelBrush;
        private bool mRigLayersExpanded = false;

        public bool RigLayersExpanded {
            get { return mRigLayersExpanded; }
            set {
                if (mRigLayersExpanded == value && this.pnlRigLayersDrawer != null && this.pnlRigLayersDrawer.Visible == value) {
                    return;
                }
                mRigLayersExpanded = value;
                if (this.pnlRigLayersDrawer != null) {
                    this.pnlRigLayersDrawer.Visible = mRigLayersExpanded;
                }
                UpdateRigLayersAccordionStyle();
            }
        }

        public ModelInfoPanel() {
            mFontTabActive = new Font("Segoe UI Semibold", 7.6F, FontStyle.Regular);
            mFontTabNormal = new Font("Segoe UI", 7.6F, FontStyle.Regular);
            mFontBtnSmall = new Font("Segoe UI Semibold", 8.0F, FontStyle.Regular);
            mFontBtnTiny = new Font("Segoe UI Semibold", 7.5F, FontStyle.Regular);
            mFontStatCap = new Font("Segoe UI", 7.0F, FontStyle.Regular);
            mFontClearIcon = new Font("Segoe UI Semibold", 10.0F, FontStyle.Regular);
            mFontMono8 = new Font("Consolas", 8.0F, FontStyle.Regular);
            mFontFaceFXList = new Font("Segoe UI", 8.25F, FontStyle.Regular);
            mBorderStrongPen = new Pen(MetroTheme.BorderStrong, 1.0F);
            mTabAccentBrush = new SolidBrush(MetroTheme.AccentPrimary);
            mTabBorderBrush = new SolidBrush(MetroTheme.BorderSubtle);
            mListBgBrush = new SolidBrush(MetroTheme.SurfaceInput);
            mListSelBrush = new SolidBrush(MetroTheme.SurfaceSelected);

            InitializeComponent();

            Button[] tabBtns = new Button[] { this.btnTabMotions, this.btnTabBones, this.btnTabFaceFX, this.btnTabAttachments, this.btnTabTextures };
            for (int ti = 0; ti < tabBtns.Length; ++ti) {
                Button tb = tabBtns[ti];
                if (tb == null) continue;
                tb.MouseEnter += (s, e) => { mHoveredTabBtn = tb; tb.Invalidate(); };
                tb.MouseLeave += (s, e) => { if (mHoveredTabBtn == tb) { mHoveredTabBtn = null; tb.Invalidate(); } };
            }

            this.btnAutoHud.Font = mFontBtnSmall;
            this.btnAutoPlayAnim.Font = mFontBtnSmall;
            this.btnToggleRigLayers.Font = mFontBtnTiny;
            this.btnClearMotionFilter.Font = mFontClearIcon;
            this.btnClearFaceFXFilter.Font = mFontClearIcon;
            this.lblTimelineInfo.Font = mFontMono8;
            this.btnPrevFrame.Font = mFontBtnSmall;
            this.btnNextFrame.Font = mFontBtnSmall;
            this.btnAnimSpeed.Font = mFontBtnTiny;
            this.cmbPartitionMode.Font = mFontBtnSmall;
            this.cmbFaceBase.Font = mFontBtnSmall;
            this.btnFaceDelta.Font = mFontBtnTiny;
            this.btnMotionSubst.Font = mFontBtnTiny;
            this.cmbMotionCategory.Font = mFontBtnSmall;
            this.cmbMotionGen.Font = mFontBtnSmall;
            this.lblMotionSubstInfo.Font = mFontMono8;
            this.lblLegacyBannerTitle.Font = mFontBtnTiny;
            this.btnTogglePatchOverlay.Font = mFontBtnTiny;
            this.btnLegacyFix.Font = mFontBtnTiny;
            this.btnOpenPatchDir.Font = mFontBtnTiny;
            this.lblFaceFXActorPath.Font = mFontMono8;
            this.lblFaceFXBonesBadge.Font = mFontBtnSmall;
            this.lblFaceFXWeightVal.Font = mFontMono8;
            this.btnFaceFXAudioToggle.Font = mFontBtnTiny;
            this.btnFaceFXVoicedOnly.Font = mFontBtnTiny;
            this.lblFaceFXVolumeVal.Font = mFontMono8;
            this.lblFaceFXAudioStatus.Font = mFontMono8;
            this.lblFaceFXTime.Font = mFontMono8;
            this.cmbFaceFXLang.Font = mFontBtnSmall;
            this.label7.Font = mFontStatCap;
            this.label8.Font = mFontStatCap;
            this.label9.Font = mFontStatCap;
            this.label1.Font = mFontStatCap;

            this.OnPlayButtonClicked = null;
            this.OnInfoButtonClicked = null;
            this.OnModelExportButtonClicked = null;
            this.OnMotionExportButtonClicked = null;
            this.OnMotionsListSelectionChanged = null;
            this.OnLodsListSelectionChanged = null;
            this.OnAutoPlayToggled = null;
            this.OnAutoHudToggled = null;
            this.OnTimelineScrubbed = null;
            this.OnStepFrameClicked = null;
            this.OnSpeedChanged = null;
            this.OnActiveTabChanged = null;
            this.OnPartitionModeChanged = null;
            this.OnFaceBaseModeChanged = null;
            this.OnApplyMotionSubstToggled = null;
            this.OnFaceDeltaToggled = null;
            this.OnPatchOverlayToggled = null;
            this.OnOpenLegacyRepairClicked = null;
            this.OnOpenPatchFolderClicked = null;
            this.OnFaceFXLanguageChanged = null;
            this.OnFaceFXAnimSelected = null;
            this.OnFaceFXPlayStopClicked = null;
            this.OnFaceFXWeightChanged = null;
            this.OnFaceFXScrubbed = null;

            this.btnModelSelectMotions.Enabled = false;
            this.btnModelExportMotion.Enabled = false;
            this.btnFaceFXExport.Enabled = false;
            this.lstLods.Enabled = false;

            this.SetPartitions(null);
            this.InitMotionCategoryItems();
            this.InitMotionGenItems();
            this.SetFaceLayerState(0, string.Empty, true, false, false);

            this.txtMotionFilter.HandleCreated += (s, e) => {
                WinApi.SendMessage(this.txtMotionFilter.Handle, WinApi.EM_SETCUEBANNER, 1, "Filter motions...");
            };
            if (this.txtMotionFilter.IsHandleCreated) {
                WinApi.SendMessage(this.txtMotionFilter.Handle, WinApi.EM_SETCUEBANNER, 1, "Filter motions...");
            }

            this.txtFaceFXFilter.HandleCreated += (s, e) => {
                WinApi.SendMessage(this.txtFaceFXFilter.Handle, WinApi.EM_SETCUEBANNER, 1, "Filter FaceFX anims...");
            };
            if (this.txtFaceFXFilter.IsHandleCreated) {
                WinApi.SendMessage(this.txtFaceFXFilter.Handle, WinApi.EM_SETCUEBANNER, 1, "Filter FaceFX anims...");
            }

            this.mToolTip = new ToolTip();
            this.mToolTip.AutoPopDelay = 20000;
            this.mToolTip.InitialDelay = 300;
            this.mToolTip.ReshowDelay = 100;
            this.mToolTip.ShowAlways = true;

            MetroTheme.Apply(this);
            this.ApplyDarkSubStyling();
            this.ApplyTabVisualState();
            this.ApplyLocalization();
        }

        public void ApplyLocalization() {
            this.lblStatsHeader.Text = UiStrings.T("MODEL GEOMETRY", "ГЕОМЕТРИЯ МОДЕЛИ");
            this.label3.Text = UiStrings.T("Type", "Тип");
            this.label7.Text = UiStrings.T("Verts", "Верш.");
            this.label8.Text = UiStrings.T("Tris", "Треуг.");
            this.label9.Text = UiStrings.T("Bones", "Кости");
            this.label1.Text = UiStrings.T("Anims", "Аним.");
            this.labelLods.Text = "LOD";

            this.btnTabMotions.Text = UiStrings.T("Motions", "Анимац.");
            this.btnTabBones.Text = UiStrings.T("Bones", "Кости");
            this.btnTabFaceFX.Text = "FaceFX";
            this.UpdateAttachmentsTabText();
            if (this.btnTabTextures != null) {
                this.btnTabTextures.Text = UiStrings.T("Textures", "Текстуры");
            }

            this.lblAnimsHeader.Text = UiStrings.T("MOTIONS", "АНИМАЦИИ");
            this.btnAutoHud.Text = UiStrings.T("Auto-HUD", "Авто-HUD");
            this.btnAutoPlayAnim.Text = UiStrings.T("Auto-Play", "Автоплей");
            this.lblPartitionMode.Text = UiStrings.T("Partition", "Раздел");
            this.lblFaceBase.Text = UiStrings.T("Face Base", "База лица");
            this.btnFaceDelta.Text = UiStrings.T("Blinks", "Мимика");
            this.btnMotionSubst.Text = UiStrings.T("Substs", "Подмены");
            this.lblMotionCat.Text = UiStrings.T("Filter", "Фильтр");
            this.UpdateRigLayersAccordionStyle();

            this.UpdateSelectMotionsButtonText();
            this.btnModelExportMotion.Text = UiStrings.T("Export Anims...", "Экспорт аним...");
            this.btnModelExport.Text = UiStrings.T("Export Model...", "Экспорт модели...");
            this.btnModelInfo.Text = UiStrings.T("Model Info...", "О модели...");
            this.UpdateViewportSceneFooterUi();
            this.btnLegacyFix.Text = UiStrings.T("Fix...", "Починить...");
            this.btnOpenPatchDir.Text = UiStrings.T("Folder", "Папка");

            this.lblFaceFXHeader.Text = UiStrings.T("FACEFX ACTOR", "FACEFX АКТЁР");
            this.lblFaceFXLang.Text = UiStrings.T("Language", "Язык");
            this.lblFaceFXWeightCap.Text = UiStrings.T("Weight", "Вес");
            this.ApplyFaceFXAudioUiStyle();
            this.ApplyFaceFXAutoPlayStyle();
            this.btnFaceFXPlayStop.Text = mFaceFXIsPlaying
                ? UiStrings.T("Stop FaceFX", "Стоп FaceFX")
                : UiStrings.T("Play FaceFX", "Старт FaceFX");
            this.UpdateFaceFXExportButtonLabel();

            if (this.txtMotionFilter.IsHandleCreated) {
                WinApi.SendMessage(this.txtMotionFilter.Handle, WinApi.EM_SETCUEBANNER, 1, UiStrings.T("Filter motions...", "Фильтр анимаций..."));
            }
            if (this.txtFaceFXFilter.IsHandleCreated) {
                WinApi.SendMessage(this.txtFaceFXFilter.Handle, WinApi.EM_SETCUEBANNER, 1, UiStrings.T("Filter FaceFX anims...", "Фильтр FaceFX..."));
            }

            // Refresh localized dropdown labels preserving selection
            int savedCat = mMotionCategoryFilter;
            this.InitMotionCategoryItems();
            if (savedCat >= 0 && savedCat < this.cmbMotionCategory.Items.Count) {
                mSuppressCategoryEvent = true;
                this.cmbMotionCategory.SelectedIndex = savedCat;
                mSuppressCategoryEvent = false;
            }
            int savedGen = mMotionGenFilter;
            this.InitMotionGenItems();
            if (savedGen >= 0 && savedGen < this.cmbMotionGen.Items.Count) {
                mSuppressGenEvent = true;
                this.cmbMotionGen.SelectedIndex = savedGen;
                mSuppressGenEvent = false;
            }
            mLastFaceAutoLabel = null;
            mLastFaceBaseToolTip = null;
            this.SetFaceLayerState(mFaceBaseMode, mDefaultFaceName, mApplyMotionSubst, mHasFaceDelta, mEnableFaceDelta);

            if (this.mToolTip != null) {
                this.mToolTip.SetToolTip(this.btnAutoHud, UiStrings.T(
                    "Auto-HUD: automatically attach & sync matching HUD weapon / hands when selecting animations",
                    "Авто-HUD: автоматически прикреплять и синхронизировать HUD-оружие / руки при выборе анимации"));
                this.mToolTip.SetToolTip(this.btnAutoPlayAnim, UiStrings.T(
                    "Automatically play animation when selected from the list",
                    "Автоматически запускать анимацию при выборе из списка"));
                this.mToolTip.SetToolTip(this.btnPrevFrame, UiStrings.T("Previous animation frame", "Предыдущий кадр анимации"));
                this.mToolTip.SetToolTip(this.btnNextFrame, UiStrings.T("Next animation frame", "Следующий кадр анимации"));
                this.mToolTip.SetToolTip(this.btnAnimSpeed, UiStrings.T(
                    "Cycle animation playback speed (0.25x / 0.5x / 1.0x / 2.0x)",
                    "Переключить скорость воспроизведения (0.25x / 0.5x / 1.0x / 2.0x)"));
                this.mToolTip.SetToolTip(this.btnToggleRigLayers, UiStrings.T(
                    "Expand/collapse advanced rig partition, base face pose, blink delta, and Chunk 34 substitution settings",
                    "Развернуть/свернуть настройки раздела скелета, базовой позы лица, мимики (+Delta) и подмен Chunk 34"));
                this.mToolTip.SetToolTip(this.cmbPartitionMode, UiStrings.T(
                    "Skeleton partition & facial retargeting mode",
                    "Режим разделов скелета (Partition) и маски костей"));
                this.mToolTip.SetToolTip(this.cmbFaceBase, UiStrings.FaceBaseTooltip(mDefaultFaceName));
                this.mToolTip.SetToolTip(this.btnFaceDelta, UiStrings.FaceDeltaTooltip());
                this.mToolTip.SetToolTip(this.btnMotionSubst, UiStrings.MotionSubstTooltip());
                this.mToolTip.SetToolTip(this.cmbMotionCategory, UiStrings.T(
                    "Filter motions by category (Body, This Model Face, Additive Face Delta, Other Characters)",
                    "Фильтр анимаций по категории (Тело, Лицо этой модели, Лицевые Delta, Другие персонажи)"));
                this.mToolTip.SetToolTip(this.cmbMotionGen, UiStrings.T(
                    "Filter motions by generation (All, 120 FPS New, 30 FPS Legacy 2010, or Locally Patched)",
                    "Фильтр по поколению анимаций (Все, 120fps новые, 30fps Legacy 2010, пропатченные)"));
                this.mToolTip.SetToolTip(this.btnTogglePatchOverlay, UiStrings.T(
                    "Toggle local patched .m2 overlay ON/OFF live to A/B compare Original VFX vs Patched",
                    "Переключить локальный патч-оверлей .m2 ВКЛ/ВЫКЛ для сравнения с оригиналом VFX"));
                this.mToolTip.SetToolTip(this.btnLegacyFix, UiStrings.T(
                    "Open Legacy 2010 Motion Repair wizard (saves local overlay to patches\\m33_legacy_motions\\)",
                    "Открыть мастер исправления Legacy 2010 анимаций (сохраняет локальный оверлей в patches\\m33_legacy_motions\\)"));
                this.mToolTip.SetToolTip(this.btnOpenPatchDir, UiStrings.T(
                    "Open local patches\\m33_legacy_motions\\ folder in Explorer",
                    "Открыть локальную папку патчей patches\\m33_legacy_motions\\ в Проводнике"));
                this.mToolTip.SetToolTip(this.btnTabMotions, UiStrings.T("Animation clips, partitions & playback", "Список анимаций, разделы и управление воспроизведением"));
                this.mToolTip.SetToolTip(this.btnTabBones, UiStrings.T("Bone sections, live transforms & velocity sparkline", "Секции костей, живые координаты и график скорости"));
                this.mToolTip.SetToolTip(this.btnTabFaceFX, UiStrings.T("FaceFX actor facial animations & blend layering", "Лицевые анимации FaceFX и настройка веса смешивания"));
                this.mToolTip.SetToolTip(this.btnModelSelectMotions, UiStrings.T(
                    "Open deterministic Animation Selector for this model (group by VFS folders, name prefixes, or engine flags; preview clips live and optionally save as skeleton array profile)",
                    "Открыть окно выбора анимаций для этой модели (дерево по папкам VFS, префиксам имён или флагам движка; предпросмотр во вьюпорте и сохранение в профиль массива скелета)"));
                this.mToolTip.SetToolTip(this.btnModelExportMotion, UiStrings.T(
                    "Export active, selected, filtered, or full-skeleton animations to FBX with full 3D viewport pose layers (Root Motion, Chunk 34, FaceFX, HUD Delta)",
                    "Экспортировать текущую, выбранные, отфильтрованные или все анимации в FBX с полным паритетом слоёв 3D-вьюпорта (Root Motion, Chunk 34, FaceFX, HUD Delta)"));
                this.mToolTip.SetToolTip(this.btnFaceFXExport, UiStrings.T(
                    "Export current, multi-selected (Ctrl/Shift/Ctrl+A), or all filtered FaceFX speech clips to FBX (clean NLA layer at 60/30 FPS or baked over body) + companion voice audio (.ogg/.wav)",
                    "Экспортировать текущую, выделенные (Ctrl/Shift/Ctrl+A) или все отфильтрованные реплики FaceFX в FBX (чистый NLA-слой 60/30 FPS или поверх тела) + озвучку (.ogg/.wav)"));
                this.mToolTip.SetToolTip(this.btnTabAttachments, UiStrings.T(
                    "Meshes & Modules: HUD weapon attachments, dynamic NPC helmets/armor/gasmask glass, and mutant carapace plates",
                    "Меши и модули: обвес HUD-оружия, шлемы/броня/стекло противогаза NPC и панцирные пластины мутантов"));
                if (this.btnTabTextures != null) {
                    this.mToolTip.SetToolTip(this.btnTabTextures, UiStrings.T(
                        "Model textures: global & per-texture mipmap resolution, alternate texture variants, and mipmap export",
                        "Текстуры модели: mipmap-разрешение, выбор альтернативных вариантов текстур и экспорт"));
                }
            }

            if (this.mAttachmentsPanel != null) {
                this.mAttachmentsPanel.ApplyLocalization();
            }
            if (this.mBonesPanel != null) {
                this.mBonesPanel.ApplyLocalization();
            }
            if (this.mTexturesPanel != null) {
                this.mTexturesPanel.ApplyLocalization();
            }
            this.RefreshLodComboUi();
            this.UpdateFaceFXVoicedFilterUi();
        }

        private static void SafeDisposeOldFont(Font oldFont, Font newFont) {
            if (oldFont != null && !ReferenceEquals(oldFont, newFont) && !oldFont.Equals(newFont)) {
                oldFont.Dispose();
            }
        }

        private int mAppliedUiScalePct = -1;

        public void ApplyUiScale(float scale) {
            if (mCustomResourcesDisposed) return;
            if (mAppliedUiScalePct == MetroTheme.UiScalePct && mFontTabActive != null) {
                if (this.mAttachmentsPanel != null) this.mAttachmentsPanel.ApplyUiScale(scale);
                if (this.mTexturesPanel != null) this.mTexturesPanel.ApplyUiScale(scale);
                return;
            }
            mAppliedUiScalePct = MetroTheme.UiScalePct;

            Font oldTabActive  = mFontTabActive;
            Font oldTabNormal  = mFontTabNormal;
            Font oldBtnSmall   = mFontBtnSmall;
            Font oldBtnTiny    = mFontBtnTiny;
            Font oldStatCap    = mFontStatCap;
            Font oldClearIcon  = mFontClearIcon;
            Font oldMono8      = mFontMono8;
            Font oldFaceFXList = mFontFaceFXList;

            mFontTabActive = new Font("Segoe UI Semibold", MetroTheme.SF(7.6F), FontStyle.Regular);
            mFontTabNormal = new Font("Segoe UI", MetroTheme.SF(7.6F), FontStyle.Regular);
            mFontBtnSmall = new Font("Segoe UI Semibold", MetroTheme.SF(8.0F), FontStyle.Regular);
            mFontBtnTiny = new Font("Segoe UI Semibold", MetroTheme.SF(7.5F), FontStyle.Regular);
            mFontStatCap = new Font("Segoe UI", MetroTheme.SF(7.0F), FontStyle.Regular);
            mFontClearIcon = new Font("Segoe UI Semibold", MetroTheme.SF(10.0F), FontStyle.Regular);
            mFontMono8 = new Font("Consolas", MetroTheme.SF(8.0F), FontStyle.Regular);
            mFontFaceFXList = new Font("Segoe UI", MetroTheme.SF(8.25F), FontStyle.Regular);

            this.Font = MetroTheme.FontUi;
            this.lblStatsHeader.Font = MetroTheme.FontSectionHdr;
            this.lblAnimsHeader.Font = MetroTheme.FontSectionHdr;
            this.lblFaceFXHeader.Font = MetroTheme.FontSectionHdr;
            this.btnAutoHud.Font = mFontBtnSmall;
            this.btnAutoPlayAnim.Font = mFontBtnSmall;
            this.btnToggleRigLayers.Font = mFontBtnTiny;
            this.btnClearMotionFilter.Font = mFontClearIcon;
            this.btnClearFaceFXFilter.Font = mFontClearIcon;
            this.lblTimelineInfo.Font = mFontMono8;
            this.btnPrevFrame.Font = mFontBtnSmall;
            this.btnNextFrame.Font = mFontBtnSmall;
            this.btnAnimSpeed.Font = mFontBtnTiny;
            this.cmbPartitionMode.Font = mFontBtnSmall;
            this.cmbFaceBase.Font = mFontBtnSmall;
            this.btnFaceDelta.Font = mFontBtnTiny;
            this.btnMotionSubst.Font = mFontBtnTiny;
            this.cmbMotionCategory.Font = mFontBtnSmall;
            this.cmbMotionGen.Font = mFontBtnSmall;
            this.lblMotionSubstInfo.Font = mFontMono8;
            this.lblLegacyBannerTitle.Font = mFontBtnTiny;
            this.btnTogglePatchOverlay.Font = mFontBtnTiny;
            this.btnLegacyFix.Font = mFontBtnTiny;
            this.btnOpenPatchDir.Font = mFontBtnTiny;
            this.lblFaceFXActorPath.Font = mFontMono8;
            this.lblFaceFXBonesBadge.Font = mFontBtnSmall;
            this.lblFaceFXWeightVal.Font = mFontMono8;
            this.btnFaceFXAudioToggle.Font = mFontBtnTiny;
            this.btnFaceFXVoicedOnly.Font = mFontBtnTiny;
            this.lblFaceFXVolumeVal.Font = mFontMono8;
            this.lblFaceFXAudioStatus.Font = mFontMono8;
            this.lblFaceFXTime.Font = mFontMono8;
            this.cmbFaceFXLang.Font = mFontBtnSmall;
            this.label7.Font = mFontStatCap;
            this.label8.Font = mFontStatCap;
            this.label9.Font = mFontStatCap;
            this.label1.Font = mFontStatCap;
            this.lblMdlPropType.Font = MetroTheme.FontUiSemiBold;
            this.lblMdlPropVertices.Font = MetroTheme.FontUiSemiBold;
            this.lblMdlPropTriangles.Font = MetroTheme.FontUiSemiBold;
            this.lblMdlPropJoints.Font = MetroTheme.FontUiSemiBold;
            this.lblMdlPropNumAnims.Font = MetroTheme.FontUiSemiBold;
            this.lstMdlPropMotions.Font = MetroTheme.FontMono;
            this.txtMotionFilter.Font = MetroTheme.FontUi;
            this.txtFaceFXFilter.Font = MetroTheme.FontUi;
            this.btnModelExport.Font = MetroTheme.FontUiSemiBold;
            this.btnSceneExport.Font = MetroTheme.FontUiSemiBold;
            this.lblSceneSummary.Font = mFontBtnTiny;
            this.btnModelInfo.Font = MetroTheme.FontUi;
            this.btnMdlPropPlayStopAnim.Font = MetroTheme.FontUiSemiBold;
            this.btnModelSelectMotions.Font = MetroTheme.FontUi;
            this.btnModelExportMotion.Font = MetroTheme.FontUi;
            this.btnFaceFXPlayStop.Font = MetroTheme.FontUiSemiBold;
            this.btnFaceFXAutoPlay.Font = mFontBtnSmall;
            this.btnFaceFXExport.Font = MetroTheme.FontUi;

            this.pnlInspectorTabs.Height = Math.Max(22, MetroTheme.S(30));
            this.pnlStatsTopRow.Height = Math.Max(22, MetroTheme.S(26));
            this.labelLods.Width = Math.Max(28, MetroTheme.S(38));
            this.lstLods.Width = Math.Max(92, MetroTheme.S(126));
            this.lstLods.Font = mFontBtnSmall;
            this.pnlStats.Height = Math.Max(58, MetroTheme.S(84));
            this.UpdateViewportSceneFooterUi();
            this.pnlActions.Height = Math.Max(26, MetroTheme.S(34));
            this.pnlFaceFXSearchBorder.Height = Math.Max(22, MetroTheme.S(28));
            this.pnlMotionSearchBorder.Height = Math.Max(22, MetroTheme.S(28));
            this.lstFaceFXAnims.ItemHeight = Math.Max(14, MetroTheme.S(19));
            this.btnFaceFXVoicedOnly.Width = Math.Max(56, MetroTheme.S(76));
            this.LayoutFaceFXControls();

            this.ApplyTabVisualState();
            this.ApplyFaceFXPlayButtonStyle();
            this.ApplyFaceFXExportButtonStyle();
            this.ApplyFaceFXAutoPlayStyle();
            this.UpdateFaceFXVoicedFilterUi();
            if (this.mAttachmentsPanel != null) {
                this.mAttachmentsPanel.ApplyUiScale(scale);
            }
            if (this.mTexturesPanel != null) {
                this.mTexturesPanel.ApplyUiScale(scale);
            }

            SafeDisposeOldFont(oldTabActive,  mFontTabActive);
            SafeDisposeOldFont(oldTabNormal,  mFontTabNormal);
            SafeDisposeOldFont(oldBtnSmall,   mFontBtnSmall);
            SafeDisposeOldFont(oldBtnTiny,    mFontBtnTiny);
            SafeDisposeOldFont(oldStatCap,    mFontStatCap);
            SafeDisposeOldFont(oldClearIcon,  mFontClearIcon);
            SafeDisposeOldFont(oldMono8,      mFontMono8);
            SafeDisposeOldFont(oldFaceFXList, mFontFaceFXList);

            this.lstFaceFXAnims.Invalidate();
            this.PerformLayout();
            this.Invalidate(true);
        }

        private void DisposeCustomResources() {
            if (mCustomResourcesDisposed) return;
            mCustomResourcesDisposed = true;
            if (mToolTip != null) {
                mToolTip.Dispose();
                mToolTip = null;
            }
            if (mFontTabActive != null) mFontTabActive.Dispose();
            if (mFontTabNormal != null) mFontTabNormal.Dispose();
            if (mFontBtnSmall != null) mFontBtnSmall.Dispose();
            if (mFontBtnTiny != null) mFontBtnTiny.Dispose();
            if (mFontStatCap != null) mFontStatCap.Dispose();
            if (mFontClearIcon != null) mFontClearIcon.Dispose();
            if (mFontMono8 != null) mFontMono8.Dispose();
            if (mFontFaceFXList != null) mFontFaceFXList.Dispose();
            if (mBorderStrongPen != null) mBorderStrongPen.Dispose();
            if (mTabAccentBrush != null) mTabAccentBrush.Dispose();
            if (mTabBorderBrush != null) mTabBorderBrush.Dispose();
            if (mListBgBrush != null) mListBgBrush.Dispose();
            if (mListSelBrush != null) mListSelBrush.Dispose();
        }

        // =====================================================================
        // Custom Dark 3-Tab Strip (Motions | Bones | FaceFX)
        // =====================================================================

        public string ActiveInspectorTab {
            get { return mActiveTab; }
        }

        public void SetActiveTab(string tabName) {
            if (string.IsNullOrEmpty(tabName)) return;
            string norm = tabName.Trim().ToLowerInvariant();
            if (norm == "bone") norm = "bones";
            if (norm == "motion") norm = "motions";
            if (norm == "att" || norm == "mods" || norm == "attachment") norm = "attachments";
            if (norm == "tex" || norm == "texture" || norm == "mip" || norm == "mips") norm = "textures";
            if (norm != "motions" && norm != "bones" && norm != "facefx" && norm != "attachments" && norm != "textures") return;

            bool changed = !string.Equals(mActiveTab, norm, StringComparison.Ordinal);
            mActiveTab = norm;
            ApplyTabVisualState();
            if (changed) {
                OnActiveTabChanged?.Invoke(mActiveTab);
            }
        }

        private void ApplyTabVisualState() {
            this.pnlTabMotions.Visible = (mActiveTab == "motions");
            this.mBonesPanel.Visible = (mActiveTab == "bones");
            this.pnlTabFaceFX.Visible = (mActiveTab == "facefx");
            this.mAttachmentsPanel.Visible = (mActiveTab == "attachments");
            if (this.mTexturesPanel != null) {
                this.mTexturesPanel.Visible = (mActiveTab == "textures");
            }

            StyleTabButton(this.btnTabMotions, mActiveTab == "motions");
            StyleTabButton(this.btnTabBones, mActiveTab == "bones");
            StyleTabButton(this.btnTabFaceFX, mActiveTab == "facefx");
            StyleTabButton(this.btnTabAttachments, mActiveTab == "attachments");
            StyleTabButton(this.btnTabTextures, mActiveTab == "textures");
        }

        private void StyleTabButton(Button btn, bool active) {
            if (btn == null) return;
            btn.FlatStyle = FlatStyle.Flat;
            btn.FlatAppearance.BorderSize = 0;
            btn.Cursor = Cursors.Hand;
            btn.Font = active ? mFontTabActive : mFontTabNormal;
            if (active) {
                btn.BackColor = MetroTheme.SurfaceSelected;
                btn.ForeColor = MetroTheme.AccentHover;
                btn.FlatAppearance.MouseOverBackColor = Color.FromArgb(74, 51, 34);
                btn.FlatAppearance.MouseDownBackColor = MetroTheme.SurfaceSelected;
            } else {
                btn.BackColor = MetroTheme.SurfaceElevated;
                btn.ForeColor = MetroTheme.TextSecondary;
                btn.FlatAppearance.MouseOverBackColor = MetroTheme.SurfaceHover;
                btn.FlatAppearance.MouseDownBackColor = MetroTheme.SurfaceSelected;
            }
            btn.Invalidate();
        }

        private void btnTab_Paint(object sender, PaintEventArgs e) {
            if (mCustomResourcesDisposed) return;
            Button btn = sender as Button;
            if (btn == null) return;
            bool active = (btn == btnTabMotions && mActiveTab == "motions") ||
                          (btn == btnTabBones && mActiveTab == "bones") ||
                          (btn == btnTabFaceFX && mActiveTab == "facefx") ||
                          (btn == btnTabAttachments && mActiveTab == "attachments") ||
                          (btn == btnTabTextures && mActiveTab == "textures");
            bool hovered = (btn == mHoveredTabBtn);
            Color fillCol = active
                ? (hovered ? Color.FromArgb(74, 51, 34) : MetroTheme.SurfaceSelected)
                : (hovered ? MetroTheme.SurfaceHover : MetroTheme.SurfaceElevated);
            Color fgCol = active ? MetroTheme.AccentHover : MetroTheme.TextSecondary;
            Rectangle rc = btn.ClientRectangle;
            using (SolidBrush bgBr = new SolidBrush(fillCol)) {
                e.Graphics.FillRectangle(bgBr, rc);
            }
            Rectangle textRc = new Rectangle(1, 1, Math.Max(1, rc.Width - 2), Math.Max(1, rc.Height - 3));
            TextRenderer.DrawText(
                e.Graphics,
                btn.Text ?? string.Empty,
                active ? mFontTabActive : mFontTabNormal,
                textRc,
                fgCol,
                TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix | TextFormatFlags.NoPadding | TextFormatFlags.SingleLine);
            if (active) {
                e.Graphics.FillRectangle(mTabAccentBrush, 0, 0, btn.Width, 2);
                e.Graphics.FillRectangle(mTabAccentBrush, 0, btn.Height - 2, btn.Width, 2);
            } else {
                e.Graphics.FillRectangle(mTabBorderBrush, 0, btn.Height - 1, btn.Width, 1);
            }
        }

        private void btnTabMotions_Click(object sender, EventArgs e) {
            SetActiveTab("motions");
        }

        private void btnTabBones_Click(object sender, EventArgs e) {
            SetActiveTab("bones");
        }

        private void btnTabFaceFX_Click(object sender, EventArgs e) {
            SetActiveTab("facefx");
        }

        private void btnTabAttachments_Click(object sender, EventArgs e) {
            SetActiveTab("attachments");
        }

        private void btnTabTextures_Click(object sender, EventArgs e) {
            SetActiveTab("textures");
        }

        // =====================================================================
        // Dark Sub-Styling (called after MetroTheme.Apply)
        // =====================================================================

        private void pnlMotionSearchHost_Paint(object sender, PaintEventArgs e) {
            if (!mCustomResourcesDisposed) {
                e.Graphics.DrawRectangle(mBorderStrongPen, 0, 0, this.pnlMotionSearchHost.Width - 1, this.pnlMotionSearchHost.Height - 1);
            }
        }

        private void pnlFaceFXSearchHost_Paint(object sender, PaintEventArgs e) {
            if (!mCustomResourcesDisposed) {
                e.Graphics.DrawRectangle(mBorderStrongPen, 0, 0, this.pnlFaceFXSearchHost.Width - 1, this.pnlFaceFXSearchHost.Height - 1);
            }
        }

        private void pnlRigLayersDrawer_Paint(object sender, PaintEventArgs e) {
            if (mCustomResourcesDisposed) return;
            using (SolidBrush rail = new SolidBrush(MetroTheme.AccentPrimary)) {
                e.Graphics.FillRectangle(rail, 0, 1, 2, Math.Max(1, this.pnlRigLayersDrawer.Height - 2));
            }
        }

        private void pnlModelGlobalFooter_Paint(object sender, PaintEventArgs e) {
            if (mCustomResourcesDisposed) return;
            using (Pen topPen = new Pen(MetroTheme.BorderSubtle)) {
                e.Graphics.DrawLine(topPen, 0, 1, this.pnlModelGlobalFooter.Width, 1);
            }
        }

        private void btnToggleRigLayers_Click(object sender, EventArgs e) {
            this.RigLayersExpanded = !this.RigLayersExpanded;
        }

        private void UpdateRigLayersAccordionStyle() {
            if (this.btnToggleRigLayers == null) return;
            string title = UiStrings.T("Rig & Face Layers", "Слои рига и лица");
            if (mRigLayersExpanded) {
                this.btnToggleRigLayers.Text = "\u25BC " + title;
            } else {
                string partShort = "Auto";
                if (mLastPartMode == 1) partShort = UiStrings.T("Raw", "Сырой");
                else if (mLastPartMode == 2) partShort = "Delta";
                else if (mLastPartMode == 3) partShort = UiStrings.T("Part", "Раздел");
                else partShort = UiStrings.T("Auto", "Авто");

                string flagShort = mApplyMotionSubst
                    ? UiStrings.T("Substs", "Подмены")
                    : UiStrings.T("No Subst", "Без подм.");
                if (mEnableFaceDelta && mHasFaceDelta) {
                    flagShort += " + " + UiStrings.T("Blinks", "Мимика");
                }
                this.btnToggleRigLayers.Text = "\u25B8 " + title + "  [" + partShort + " \u00B7 " + flagShort + "]";
            }

            this.btnToggleRigLayers.FlatStyle = FlatStyle.Flat;
            this.btnToggleRigLayers.FlatAppearance.BorderSize = 1;
            this.btnToggleRigLayers.BackColor = mRigLayersExpanded ? MetroTheme.SurfaceSelected : MetroTheme.SurfaceBase;
            this.btnToggleRigLayers.ForeColor = mRigLayersExpanded ? MetroTheme.AccentHover : MetroTheme.TextSecondary;
            this.btnToggleRigLayers.FlatAppearance.BorderColor = mRigLayersExpanded ? MetroTheme.AccentPrimary : MetroTheme.BorderSubtle;
            this.btnToggleRigLayers.FlatAppearance.MouseOverBackColor = MetroTheme.SurfaceHover;
            this.btnToggleRigLayers.FlatAppearance.MouseDownBackColor = MetroTheme.SurfaceSelected;
        }

        public void ApplyDarkSubStyling() {
            this.pnlStats.BackColor = MetroTheme.SurfaceBase;
            this.pnlStatsTopRow.BackColor = MetroTheme.SurfaceBase;
            this.tblStats.BackColor = MetroTheme.SurfaceBase;
            MetroChrome.EnableTacticalTile(this.pnlStats);
            this.lblMdlPropType.Font = MetroTheme.FontUiSemiBold;
            this.lblMdlPropVertices.Font = MetroTheme.FontMono;
            this.lblMdlPropTriangles.Font = MetroTheme.FontMono;
            this.lblMdlPropJoints.Font = MetroTheme.FontMono;
            this.lblMdlPropNumAnims.Font = MetroTheme.FontMono;
            this.label7.Font = mFontStatCap;
            this.label8.Font = mFontStatCap;
            this.label9.Font = mFontStatCap;
            this.label1.Font = mFontStatCap;
            this.pnlRigLayersDrawer.BackColor = MetroTheme.SurfaceBase;
            this.pnlPartitionRow.BackColor = MetroTheme.SurfaceBase;
            this.pnlFaceLayerRow.BackColor = MetroTheme.SurfaceBase;
            this.pnlFaceLayerBtns.BackColor = MetroTheme.SurfaceBase;
            this.pnlModelGlobalFooter.BackColor = MetroTheme.SurfacePanel;
            this.tblModelGlobalFooter.BackColor = MetroTheme.SurfacePanel;
            this.UpdateRigLayersAccordionStyle();

            this.pnlMotionSearchHost.BackColor = MetroTheme.SurfaceInput;
            this.pnlMotionSearchPad.BackColor = MetroTheme.SurfaceInput;
            this.txtMotionFilter.BackColor = MetroTheme.SurfaceInput;
            this.txtMotionFilter.ForeColor = MetroTheme.TextPrimary;
            this.txtMotionFilter.BorderStyle = BorderStyle.None;
            this.ApplyAutoPlayStyle();
            this.ApplyAutoHudStyle();
            this.ApplyFaceLayerButtonStyles();
            this.lblMotionSubstInfo.ForeColor = MetroTheme.AccentHover;
            this.ApplyLegacyBannerStyles();

            this.pnlFaceFXSearchHost.BackColor = MetroTheme.SurfaceInput;
            this.pnlFaceFXSearchPad.BackColor = MetroTheme.SurfaceInput;
            this.txtFaceFXFilter.BackColor = MetroTheme.SurfaceInput;
            this.txtFaceFXFilter.ForeColor = MetroTheme.TextPrimary;
            this.txtFaceFXFilter.BorderStyle = BorderStyle.None;

            this.lstFaceFXAnims.BackColor = MetroTheme.SurfaceInput;
            this.lstFaceFXAnims.ForeColor = MetroTheme.TextPrimary;
            DarkTitleBar.ApplyDarkExplorerTheme(this.lstFaceFXAnims);
            this.lblFaceFXBonesBadge.ForeColor = mFaceFXBadgeColor;
            this.ApplyFaceFXAudioUiStyle();
            this.ApplyFaceFXPlayButtonStyle();
            this.ApplyFaceFXExportButtonStyle();
            this.ApplyFaceFXAutoPlayStyle();
            this.LayoutFaceFXControls();

            this.ApplyTabVisualState();
            if (this.mBonesPanel != null) {
                this.mBonesPanel.ApplyDarkSubStyling();
            }
            if (this.mAttachmentsPanel != null) {
                this.mAttachmentsPanel.ApplyDarkSubStyling();
            }
            if (this.mTexturesPanel != null) {
                this.mTexturesPanel.ApplyDarkSubStyling();
            }
        }

        private void LayoutFaceFXControls() {
            if (this.pnlFaceFXControls == null) return;
            this.pnlFaceFXWeightRow.Height = Math.Max(22, MetroTheme.S(26));
            this.pnlFaceFXAudioRow.Height = Math.Max(24, MetroTheme.S(28));
            this.btnFaceFXAudioToggle.Width = Math.Max(82, MetroTheme.S(102));
            this.lblFaceFXAudioStatus.Height = Math.Max(16, MetroTheme.S(20));
            this.lblFaceFXTime.Height = Math.Max(15, MetroTheme.S(18));
            this.trkFaceFXTimeline.Height = Math.Max(16, MetroTheme.S(20));
            this.pnlFaceFXTimeline.Padding = new Padding(0, 2, 0, 4);
            this.pnlFaceFXTimeline.Height = this.lblFaceFXTime.Height + this.trkFaceFXTimeline.Height + this.pnlFaceFXTimeline.Padding.Vertical;
            this.pnlFaceFXPlayWrap.Padding = new Padding(0, 6, 0, 2);
            this.pnlFaceFXPlayWrap.Height = Math.Max(28, MetroTheme.S(32)) + this.pnlFaceFXPlayWrap.Padding.Vertical;
            if (this.pnlFaceFXExportWrap != null) {
                this.pnlFaceFXExportWrap.Padding = new Padding(0, 4, 0, 2);
                this.pnlFaceFXExportWrap.Height = Math.Max(26, MetroTheme.S(30)) + this.pnlFaceFXExportWrap.Padding.Vertical;
            }
            if (this.btnFaceFXAutoPlay != null) {
                this.btnFaceFXAutoPlay.Width = Math.Max(68, MetroTheme.S(86));
            }
            if (this.pnlFaceFXPlayGap != null) {
                this.pnlFaceFXPlayGap.BackColor = MetroTheme.SurfacePanel;
            }
            this.pnlFaceFXControls.Padding = new Padding(0, 6, 0, 0);
            this.pnlFaceFXControls.Height =
                this.pnlFaceFXControls.Padding.Vertical +
                this.pnlFaceFXWeightRow.Height +
                this.pnlFaceFXAudioRow.Height +
                this.lblFaceFXAudioStatus.Height +
                this.pnlFaceFXTimeline.Height +
                this.pnlFaceFXPlayWrap.Height +
                (this.pnlFaceFXExportWrap != null ? this.pnlFaceFXExportWrap.Height : 0);
        }

        private void ApplyFaceFXExportButtonStyle() {
            if (this.btnFaceFXExport == null) return;
            MetroTheme.EnableDarkDisabledButton(this.btnFaceFXExport);
            this.btnFaceFXExport.FlatStyle = FlatStyle.Flat;
            this.btnFaceFXExport.FlatAppearance.BorderSize = 1;
            if (this.btnFaceFXExport.Enabled) {
                this.btnFaceFXExport.BackColor = MetroTheme.SurfaceElevated;
                this.btnFaceFXExport.ForeColor = MetroTheme.TextPrimary;
                this.btnFaceFXExport.FlatAppearance.BorderColor = MetroTheme.BorderStrong;
                this.btnFaceFXExport.FlatAppearance.MouseOverBackColor = MetroTheme.SurfaceHover;
                this.btnFaceFXExport.Cursor = Cursors.Hand;
            } else {
                this.btnFaceFXExport.BackColor = MetroTheme.SurfaceDisabled;
                this.btnFaceFXExport.ForeColor = MetroTheme.TextDisabled;
                this.btnFaceFXExport.FlatAppearance.BorderColor = MetroTheme.BorderDisabled;
                this.btnFaceFXExport.Cursor = Cursors.Default;
            }
        }

        private void ApplyFaceFXPlayButtonStyle() {
            if (this.btnFaceFXPlayStop == null) return;
            MetroTheme.EnableDarkDisabledButton(this.btnFaceFXPlayStop);
            if (this.btnFaceFXPlayStop.Enabled) {
                MetroTheme.StyleAccentButton(this.btnFaceFXPlayStop);
            } else {
                this.btnFaceFXPlayStop.FlatStyle = FlatStyle.Flat;
                this.btnFaceFXPlayStop.BackColor = MetroTheme.SurfaceDisabled;
                this.btnFaceFXPlayStop.ForeColor = MetroTheme.TextDisabled;
                this.btnFaceFXPlayStop.FlatAppearance.BorderSize = 1;
                this.btnFaceFXPlayStop.FlatAppearance.BorderColor = MetroTheme.BorderDisabled;
                this.btnFaceFXPlayStop.Cursor = Cursors.Default;
            }
            this.btnFaceFXPlayStop.Padding = Padding.Empty;
            this.btnFaceFXPlayStop.TextAlign = ContentAlignment.MiddleCenter;
        }

        public bool FaceFXAutoPlay {
            get { return mFaceFXAutoPlay; }
            set {
                mFaceFXAutoPlay = value;
                ApplyFaceFXAutoPlayStyle();
            }
        }

        private void ApplyFaceFXAutoPlayStyle() {
            if (this.btnFaceFXAutoPlay == null) return;
            MetroTheme.EnableDarkDisabledButton(this.btnFaceFXAutoPlay);
            string txt = UiStrings.T("Auto-Play", "Автоплей");
            if (!string.Equals(this.btnFaceFXAutoPlay.Text, txt, StringComparison.Ordinal)) {
                this.btnFaceFXAutoPlay.Text = txt;
            }
            this.btnFaceFXAutoPlay.Font = mFontBtnSmall;
            this.btnFaceFXAutoPlay.Padding = Padding.Empty;
            this.btnFaceFXAutoPlay.TextAlign = ContentAlignment.MiddleCenter;
            this.btnFaceFXAutoPlay.FlatStyle = FlatStyle.Flat;
            this.btnFaceFXAutoPlay.FlatAppearance.BorderSize = 1;
            this.btnFaceFXAutoPlay.Cursor = Cursors.Hand;
            if (mFaceFXAutoPlay) {
                this.btnFaceFXAutoPlay.BackColor = MetroTheme.SurfaceSelected;
                this.btnFaceFXAutoPlay.ForeColor = MetroTheme.AccentHover;
                this.btnFaceFXAutoPlay.FlatAppearance.BorderColor = MetroTheme.AccentPrimary;
                this.btnFaceFXAutoPlay.FlatAppearance.MouseOverBackColor = Color.FromArgb(74, 51, 34);
                this.btnFaceFXAutoPlay.FlatAppearance.MouseDownBackColor = MetroTheme.SurfaceSelected;
            } else {
                this.btnFaceFXAutoPlay.BackColor = MetroTheme.SurfaceElevated;
                this.btnFaceFXAutoPlay.ForeColor = MetroTheme.TextSecondary;
                this.btnFaceFXAutoPlay.FlatAppearance.BorderColor = MetroTheme.BorderStrong;
                this.btnFaceFXAutoPlay.FlatAppearance.MouseOverBackColor = MetroTheme.SurfaceHover;
                this.btnFaceFXAutoPlay.FlatAppearance.MouseDownBackColor = MetroTheme.SurfaceSelected;
            }
            if (this.mToolTip != null) {
                this.mToolTip.SetToolTip(this.btnFaceFXAutoPlay, UiStrings.T(
                    "Auto-Play FaceFX (ON/OFF): automatically play the selected FaceFX lip-sync clip (and voice audio if Voice is ON) when clicking an entry in the list.",
                    "Автоплей FaceFX (ВКЛ/ВЫКЛ): автоматически запускать мимику FaceFX (и озвучку, если она включена) сразу при выборе реплики из списка."));
            }
        }

        // =====================================================================
        // Motions Tab: Partition / Face Mode Selector
        // =====================================================================

        public int PartitionComboPaintCount { get { return this.cmbPartitionMode != null ? this.cmbPartitionMode.PaintCount : 0; } }
        public int FaceBaseComboPaintCount { get { return this.cmbFaceBase != null ? this.cmbFaceBase.PaintCount : 0; } }

        public void SetPartitions(string[] partitionNames) {
            int prevMode = 0;
            int prevPart = -1;
            if (this.cmbPartitionMode.SelectedItem is PartitionComboItem prev) {
                prevMode = prev.Mode;
                prevPart = prev.ExplicitPartIdx;
            }

            mLastPartMode = -1;
            mLastPartExplicitIdx = -2;
            mSuppressPartitionEvent = true;
            try {
                this.cmbPartitionMode.BeginUpdate();
                this.cmbPartitionMode.Items.Clear();
                this.cmbPartitionMode.Items.Add(new PartitionComboItem { Mode = 0, ExplicitPartIdx = -1, Label = "Auto (Engine)" });
                this.cmbPartitionMode.Items.Add(new PartitionComboItem { Mode = 1, ExplicitPartIdx = -1, Label = "All Raw" });
                this.cmbPartitionMode.Items.Add(new PartitionComboItem { Mode = 2, ExplicitPartIdx = -1, Label = "Delta-Retarget Face" });
                if (partitionNames != null) {
                    for (int i = 0; i < partitionNames.Length; ++i) {
                        string pn = string.IsNullOrEmpty(partitionNames[i])
                            ? ("#" + i.ToString(CultureInfo.InvariantCulture))
                            : partitionNames[i];
                        this.cmbPartitionMode.Items.Add(new PartitionComboItem {
                            Mode = 3,
                            ExplicitPartIdx = i,
                            Label = "Part: " + pn
                        });
                    }
                }
                this.cmbPartitionMode.EndUpdate();
                SelectPartitionItemSilently(prevMode, prevPart);
                mLastPartMode = prevMode;
                mLastPartExplicitIdx = prevPart;
            } finally {
                mSuppressPartitionEvent = false;
            }
            this.cmbPartitionMode.Invalidate();
        }

        public void SetPartitionSelection(int mode, int explicitPartIdx) {
            int targetIdx = FindPartitionItemIndex(mode, explicitPartIdx);
            if (mLastPartMode == mode && mLastPartExplicitIdx == explicitPartIdx &&
                this.cmbPartitionMode.SelectedIndex == targetIdx) {
                return;
            }
            mLastPartMode = mode;
            mLastPartExplicitIdx = explicitPartIdx;
            mSuppressPartitionEvent = true;
            try {
                if (this.cmbPartitionMode.Items.Count > 0 && this.cmbPartitionMode.SelectedIndex != targetIdx) {
                    this.cmbPartitionMode.SelectedIndex = targetIdx;
                    this.cmbPartitionMode.Invalidate();
                }
            } finally {
                mSuppressPartitionEvent = false;
            }
            UpdateRigLayersAccordionStyle();
        }

        private int FindPartitionItemIndex(int mode, int explicitPartIdx) {
            int targetIdx = 0;
            for (int i = 0; i < this.cmbPartitionMode.Items.Count; ++i) {
                PartitionComboItem item = this.cmbPartitionMode.Items[i] as PartitionComboItem;
                if (item == null) continue;
                if (mode == 3) {
                    if (item.Mode == 3 && item.ExplicitPartIdx == explicitPartIdx) {
                        targetIdx = i;
                        break;
                    }
                } else if (item.Mode == mode) {
                    targetIdx = i;
                    break;
                }
            }
            return targetIdx;
        }

        private void SelectPartitionItemSilently(int mode, int explicitPartIdx) {
            int targetIdx = FindPartitionItemIndex(mode, explicitPartIdx);
            if (this.cmbPartitionMode.Items.Count > 0 && this.cmbPartitionMode.SelectedIndex != targetIdx) {
                this.cmbPartitionMode.SelectedIndex = targetIdx;
            }
        }

        private void cmbPartitionMode_SelectedIndexChanged(object sender, EventArgs e) {
            if (mSuppressPartitionEvent) return;
            if (this.cmbPartitionMode.SelectedItem is PartitionComboItem item) {
                mLastPartMode = item.Mode;
                mLastPartExplicitIdx = item.ExplicitPartIdx;
                UpdateRigLayersAccordionStyle();
                OnPartitionModeChanged?.Invoke(item.Mode, item.ExplicitPartIdx);
            }
        }

        // =====================================================================
        // Motions Tab: Base Face Layer, Motion Subst & Category Filter
        // =====================================================================

        private void InitMotionCategoryItems() {
            mSuppressCategoryEvent = true;
            try {
                this.cmbMotionCategory.BeginUpdate();
                this.cmbMotionCategory.Items.Clear();
                this.cmbMotionCategory.Items.Add(UiStrings.T("All", "Все"));
                this.cmbMotionCategory.Items.Add(UiStrings.T("Body & This Model", "Тело и эта модель"));
                this.cmbMotionCategory.Items.Add(UiStrings.T("Face (This Model)", "Лицо (эта модель)"));
                this.cmbMotionCategory.Items.Add(UiStrings.T("Face (Delta)", "Лицо (Delta)"));
                this.cmbMotionCategory.Items.Add(UiStrings.T("Face (Other)", "Лицо (другие)"));
                this.cmbMotionCategory.Items.Add(UiStrings.T("Body Only", "Только тело"));
                this.cmbMotionCategory.SelectedIndex = 0;
                this.cmbMotionCategory.EndUpdate();
            } finally {
                mSuppressCategoryEvent = false;
            }
        }

        public void SetFaceLayerState(int faceBaseMode, string defaultFaceName, bool applySubst, bool hasFaceDelta, bool enableFaceDelta) {
            int nextMode = (faceBaseMode == 1) ? 1 : 0;
            string nextDefName = defaultFaceName ?? string.Empty;
            string autoLabel = string.IsNullOrEmpty(nextDefName)
                ? UiStrings.T("Auto (Bind)", "Авто (Bind)")
                : (UiStrings.T("Auto: ", "Авто: ") + nextDefName);

            bool itemsNeedRebuild = (this.cmbFaceBase.Items.Count != 2) ||
                                    !string.Equals(mLastFaceAutoLabel, autoLabel, StringComparison.Ordinal);
            bool selNeedsUpdate = (this.cmbFaceBase.SelectedIndex != nextMode);
            bool buttonsChanged = (mApplyMotionSubst != applySubst) ||
                                  (mHasFaceDelta != hasFaceDelta) ||
                                  (mEnableFaceDelta != enableFaceDelta);

            mFaceBaseMode = nextMode;
            mDefaultFaceName = nextDefName;
            mApplyMotionSubst = applySubst;
            mHasFaceDelta = hasFaceDelta;
            mEnableFaceDelta = enableFaceDelta;

            if (itemsNeedRebuild || selNeedsUpdate) {
                mSuppressFaceBaseEvent = true;
                try {
                    if (itemsNeedRebuild) {
                        this.cmbFaceBase.BeginUpdate();
                        this.cmbFaceBase.Items.Clear();
                        this.cmbFaceBase.Items.Add(autoLabel);
                        this.cmbFaceBase.Items.Add(UiStrings.T("Off (Raw Bind)", "Выкл (Bind)"));
                        this.cmbFaceBase.SelectedIndex = mFaceBaseMode;
                        this.cmbFaceBase.EndUpdate();
                        mLastFaceAutoLabel = autoLabel;
                    } else if (this.cmbFaceBase.SelectedIndex != mFaceBaseMode) {
                        this.cmbFaceBase.SelectedIndex = mFaceBaseMode;
                    }
                } finally {
                    mSuppressFaceBaseEvent = false;
                }
                this.cmbFaceBase.Invalidate();
            }

            if (this.mToolTip != null) {
                string nextTip = UiStrings.FaceBaseTooltip(mDefaultFaceName);
                if (!string.Equals(mLastFaceBaseToolTip, nextTip, StringComparison.Ordinal)) {
                    mLastFaceBaseToolTip = nextTip;
                    this.mToolTip.SetToolTip(this.cmbFaceBase, nextTip);
                }
            }

            if (buttonsChanged || itemsNeedRebuild) {
                this.ApplyFaceLayerButtonStyles();
            }
        }

        public void SetActiveSubstInfo(string sourceName, string resolvedName) {
            bool show = !string.IsNullOrEmpty(sourceName) &&
                        !string.IsNullOrEmpty(resolvedName) &&
                        !string.Equals(sourceName, resolvedName, StringComparison.OrdinalIgnoreCase);
            string nextText = show ? ("Subst: " + sourceName + " -> " + resolvedName) : string.Empty;
            if (!string.Equals(this.lblMotionSubstInfo.Text, nextText, StringComparison.Ordinal)) {
                this.lblMotionSubstInfo.Text = nextText;
            }
            if (this.lblMotionSubstInfo.Visible != show) {
                this.lblMotionSubstInfo.Visible = show;
            }
        }

        public string MotionCategoryFilter {
            get {
                switch (mMotionCategoryFilter) {
                    case 1:  return "recommended";
                    case 2:  return "face_model";
                    case 3:  return "face_delta";
                    case 4:  return "face_other";
                    case 5:  return "body";
                    default: return "all";
                }
            }
            set {
                string s = (value ?? string.Empty).Trim().ToLowerInvariant();
                int idx = 0;
                if (s == "recommended" || s == "model" || s == "body_and_model" || s == "body & this model" || s == "1") idx = 1;
                else if (s == "face_model" || s == "face" || s == "face (this model)" || s == "this_model" || s == "2") idx = 2;
                else if (s == "face_delta" || s == "delta" || s == "face (delta)" || s == "3") idx = 3;
                else if (s == "face_other" || s == "other" || s == "face (other)" || s == "4") idx = 4;
                else if (s == "body" || s == "body only" || s == "5") idx = 5;
                if (idx != mMotionCategoryFilter || this.cmbMotionCategory.SelectedIndex != idx) {
                    mMotionCategoryFilter = idx;
                    mSuppressCategoryEvent = true;
                    try {
                        if (idx >= 0 && idx < this.cmbMotionCategory.Items.Count) {
                            this.cmbMotionCategory.SelectedIndex = idx;
                        }
                    } finally {
                        mSuppressCategoryEvent = false;
                    }
                    RebuildFilteredMotions();
                }
            }
        }

        private void ApplyToggleButtonStyle(Button btn, bool active, bool enabled) {
            if (btn == null) return;
            MetroTheme.EnableDarkDisabledButton(btn);
            if (btn.Enabled != enabled) btn.Enabled = enabled;
            if (btn.FlatStyle != FlatStyle.Flat) btn.FlatStyle = FlatStyle.Flat;
            if (btn.FlatAppearance.BorderSize != 1) btn.FlatAppearance.BorderSize = 1;
            Cursor targetCursor = enabled ? Cursors.Hand : Cursors.Default;
            if (btn.Cursor != targetCursor) btn.Cursor = targetCursor;

            Color bg, fg, bdr, hover;
            if (!enabled) {
                bg = MetroTheme.SurfaceDisabled;
                fg = MetroTheme.TextDisabled;
                bdr = MetroTheme.BorderDisabled;
                hover = MetroTheme.SurfaceDisabled;
            } else if (active) {
                bg = MetroTheme.SurfaceSelected;
                fg = MetroTheme.AccentHover;
                bdr = MetroTheme.AccentPrimary;
                hover = Color.FromArgb(74, 51, 34);
            } else {
                bg = MetroTheme.SurfaceElevated;
                fg = MetroTheme.TextSecondary;
                bdr = MetroTheme.BorderStrong;
                hover = MetroTheme.SurfaceHover;
            }
            if (btn.BackColor != bg) btn.BackColor = bg;
            if (btn.ForeColor != fg) btn.ForeColor = fg;
            if (btn.FlatAppearance.BorderColor != bdr) btn.FlatAppearance.BorderColor = bdr;
            if (btn.FlatAppearance.MouseOverBackColor != hover) btn.FlatAppearance.MouseOverBackColor = hover;
        }

        private void ApplyFaceLayerButtonStyles() {
            ApplyToggleButtonStyle(this.btnFaceDelta, mEnableFaceDelta && mHasFaceDelta, mHasFaceDelta);
            ApplyToggleButtonStyle(this.btnMotionSubst, mApplyMotionSubst, true);
            UpdateRigLayersAccordionStyle();
        }

        private void cmbFaceBase_SelectedIndexChanged(object sender, EventArgs e) {
            if (mSuppressFaceBaseEvent) return;
            int idx = this.cmbFaceBase.SelectedIndex;
            if (idx == 0 || idx == 1) {
                mFaceBaseMode = idx;
                OnFaceBaseModeChanged?.Invoke(mFaceBaseMode);
            }
        }

        private void btnFaceDelta_Click(object sender, EventArgs e) {
            if (!mHasFaceDelta) return;
            mEnableFaceDelta = !mEnableFaceDelta;
            ApplyFaceLayerButtonStyles();
            OnFaceDeltaToggled?.Invoke(mEnableFaceDelta);
        }

        private void btnMotionSubst_Click(object sender, EventArgs e) {
            mApplyMotionSubst = !mApplyMotionSubst;
            ApplyFaceLayerButtonStyles();
            OnApplyMotionSubstToggled?.Invoke(mApplyMotionSubst);
        }

        private void InitMotionGenItems() {
            mSuppressGenEvent = true;
            try {
                this.cmbMotionGen.BeginUpdate();
                this.cmbMotionGen.Items.Clear();
                this.cmbMotionGen.Items.Add(UiStrings.T("All Gen", "Все типы"));
                this.cmbMotionGen.Items.Add(UiStrings.T("120fps New", "120fps новые"));
                this.cmbMotionGen.Items.Add("30fps 2010");
                this.cmbMotionGen.Items.Add(UiStrings.T("Patched", "Патч"));
                this.cmbMotionGen.SelectedIndex = 0;
                this.cmbMotionGen.EndUpdate();
            } finally {
                mSuppressGenEvent = false;
            }
        }

        public string MotionGenerationFilter {
            get {
                switch (mMotionGenFilter) {
                    case 1:  return "native_120fps";
                    case 2:  return "legacy_30fps";
                    case 3:  return "patched";
                    default: return "all";
                }
            }
            set {
                string s = (value ?? string.Empty).Trim().ToLowerInvariant();
                int idx = 0;
                if (s == "native_120fps" || s == "120fps" || s == "120fps new" || s == "new" || s == "1") idx = 1;
                else if (s == "legacy_30fps" || s == "30fps" || s == "30fps 2010" || s == "legacy" || s == "2010" || s == "2") idx = 2;
                else if (s == "patched" || s == "patched_only" || s == "overlay" || s == "3") idx = 3;
                if (idx != mMotionGenFilter || this.cmbMotionGen.SelectedIndex != idx) {
                    mMotionGenFilter = idx;
                    mSuppressGenEvent = true;
                    try {
                        if (idx >= 0 && idx < this.cmbMotionGen.Items.Count) {
                            this.cmbMotionGen.SelectedIndex = idx;
                        }
                    } finally {
                        mSuppressGenEvent = false;
                    }
                    RebuildFilteredMotions();
                }
            }
        }

        public bool LegacyBannerVisible { get { return this.pnlLegacyBanner != null && this.pnlLegacyBanner.Visible; } }
        public string LegacyBannerTitleText { get { return this.lblLegacyBannerTitle != null ? (this.lblLegacyBannerTitle.Text ?? string.Empty) : string.Empty; } }
        public string PatchToggleButtonText { get { return this.btnTogglePatchOverlay != null ? (this.btnTogglePatchOverlay.Text ?? string.Empty) : string.Empty; } }

        public void SetLegacyBannerState(bool visible, int severity, string titleText, string tooltipText,
                                         bool patchCacheExists, bool overlayEnabled) {
            bool changed = (this.pnlLegacyBanner.Visible != visible) ||
                           (mLegacyBannerSeverity != severity) ||
                           (mPatchCacheExists != patchCacheExists) ||
                           (mPatchOverlayEnabled != overlayEnabled);

            mLegacyBannerSeverity = severity;
            mPatchCacheExists = patchCacheExists;
            mPatchOverlayEnabled = overlayEnabled;

            string nextTitle = titleText ?? string.Empty;
            if (!string.Equals(this.lblLegacyBannerTitle.Text, nextTitle, StringComparison.Ordinal)) {
                this.lblLegacyBannerTitle.Text = nextTitle;
            }
            if (this.pnlLegacyBanner.Visible != visible) {
                this.pnlLegacyBanner.Visible = visible;
            }

            if (this.mToolTip != null) {
                string nextTip = tooltipText ?? string.Empty;
                if (!string.Equals(mLastLegacyBannerTip, nextTip, StringComparison.Ordinal)) {
                    mLastLegacyBannerTip = nextTip;
                    this.mToolTip.SetToolTip(this.lblLegacyBannerTitle, nextTip);
                    this.mToolTip.SetToolTip(this.pnlLegacyBanner, nextTip);
                }
            }

            if (changed) {
                ApplyLegacyBannerStyles();
            }
        }

        private void ApplyLegacyBannerStyles() {
            if (this.pnlLegacyBanner == null) return;
            Color bg, titleFg, accent;
            if (mLegacyBannerSeverity == 2) {
                // Patched overlay ACTIVE (Artyom Nixie watch phosphor green)
                bg = MetroTheme.SurfaceStatusOk;
                titleFg = MetroTheme.StatusOk;
                accent = MetroTheme.StatusOk;
            } else if (mLegacyBannerSeverity == 1) {
                // Warning: unpatched legacy 30fps w~=0 dead-zone OR local patch paused
                bg = MetroTheme.SurfaceStatusWarn;
                titleFg = MetroTheme.StatusWarn;
                accent = MetroTheme.AccentPrimary;
            } else {
                bg = MetroTheme.SurfaceElevated;
                titleFg = MetroTheme.TextSecondary;
                accent = MetroTheme.BorderStrong;
            }

            mLegacyBannerAccent = accent;
            if (this.pnlLegacyBanner.BackColor != bg) this.pnlLegacyBanner.BackColor = bg;
            if (this.pnlLegacyBannerBtns.BackColor != bg) this.pnlLegacyBannerBtns.BackColor = bg;
            if (this.lblLegacyBannerTitle.BackColor != bg) this.lblLegacyBannerTitle.BackColor = bg;
            if (this.lblLegacyBannerTitle.ForeColor != titleFg) this.lblLegacyBannerTitle.ForeColor = titleFg;

            if (mPatchCacheExists) {
                string toggleTxt = mPatchOverlayEnabled
                    ? UiStrings.T("Patch: ON (View Original)", "Патч: ВКЛ (Оригинал)")
                    : UiStrings.T("Patch: OFF (View Patched)", "Патч: ВЫКЛ (Патч)");
                if (!string.Equals(this.btnTogglePatchOverlay.Text, toggleTxt, StringComparison.Ordinal)) {
                    this.btnTogglePatchOverlay.Text = toggleTxt;
                }
                ApplyToggleButtonStyle(this.btnTogglePatchOverlay, mPatchOverlayEnabled, true);
                if (this.btnTogglePatchOverlay.Visible != true) this.btnTogglePatchOverlay.Visible = true;
                if (this.btnOpenPatchDir.Visible != true) this.btnOpenPatchDir.Visible = true;
            } else {
                string toggleTxt = UiStrings.T("No local patch cache yet", "Нет локального патча");
                if (!string.Equals(this.btnTogglePatchOverlay.Text, toggleTxt, StringComparison.Ordinal)) {
                    this.btnTogglePatchOverlay.Text = toggleTxt;
                }
                ApplyToggleButtonStyle(this.btnTogglePatchOverlay, false, false);
                if (this.btnTogglePatchOverlay.Visible != true) this.btnTogglePatchOverlay.Visible = true;
                if (this.btnOpenPatchDir.Visible != false) this.btnOpenPatchDir.Visible = false;
            }

            ApplyToggleButtonStyle(this.btnLegacyFix, mLegacyBannerSeverity == 1 && !mPatchCacheExists, true);
            ApplyToggleButtonStyle(this.btnOpenPatchDir, false, mPatchCacheExists);
            this.pnlLegacyBanner.Invalidate();
        }

        private void pnlLegacyBanner_Paint(object sender, PaintEventArgs e) {
            if (mCustomResourcesDisposed) return;
            using (SolidBrush br = new SolidBrush(mLegacyBannerAccent)) {
                e.Graphics.FillRectangle(br, 0, 0, 3, this.pnlLegacyBanner.Height);
            }
            e.Graphics.DrawRectangle(mBorderStrongPen, 0, 0, this.pnlLegacyBanner.Width - 1, this.pnlLegacyBanner.Height - 1);
        }

        private void cmbMotionGen_SelectedIndexChanged(object sender, EventArgs e) {
            if (mSuppressGenEvent) return;
            int idx = this.cmbMotionGen.SelectedIndex;
            if (idx >= 0) {
                mMotionGenFilter = idx;
                RebuildFilteredMotions();
            }
        }

        private void btnTogglePatchOverlay_Click(object sender, EventArgs e) {
            if (!mPatchCacheExists) return;
            bool next = !mPatchOverlayEnabled;
            OnPatchOverlayToggled?.Invoke(next);
        }

        private void btnLegacyFix_Click(object sender, EventArgs e) {
            OnOpenLegacyRepairClicked?.Invoke();
        }

        private void btnOpenPatchDir_Click(object sender, EventArgs e) {
            OnOpenPatchFolderClicked?.Invoke();
        }

        private void cmbMotionCategory_SelectedIndexChanged(object sender, EventArgs e) {
            if (mSuppressCategoryEvent) return;
            int idx = this.cmbMotionCategory.SelectedIndex;
            if (idx >= 0) {
                mMotionCategoryFilter = idx;
                RebuildFilteredMotions();
            }
        }

        // =====================================================================
        // Existing Motions Tab Properties & Methods (100% preserved)
        // =====================================================================

        public bool AutoPlayAnimations {
            get { return mAutoPlayAnimations; }
            set {
                mAutoPlayAnimations = value;
                this.ApplyAutoPlayStyle();
            this.ApplyAutoHudStyle();
            }
        }

        public bool AutoHudEnabled {
            get { return mAutoHudEnabled; }
            set {
                mAutoHudEnabled = value;
                this.ApplyAutoHudStyle();
            }
        }

        public bool AutoHudVisible {
            get { return false; }
            set {
                // Auto-HUD lives exclusively on the 3D Viewport Bar to prevent duplicate buttons
                if (this.btnAutoHud != null && this.btnAutoHud.Visible) {
                    this.btnAutoHud.Visible = false;
                }
            }
        }

        public void ApplyAutoHudStyle() {
            if (this.btnAutoHud == null) return;
            this.btnAutoHud.FlatStyle = FlatStyle.Flat;
            this.btnAutoHud.FlatAppearance.BorderSize = 1;
            this.btnAutoHud.Cursor = Cursors.Hand;
            if (mAutoHudEnabled) {
                this.btnAutoHud.BackColor = MetroTheme.SurfaceStatusOk;
                this.btnAutoHud.ForeColor = MetroTheme.StatusOk;
                this.btnAutoHud.FlatAppearance.BorderColor = MetroTheme.StatusOk;
                this.btnAutoHud.FlatAppearance.MouseOverBackColor = Color.FromArgb(34, 56, 31);
            } else {
                this.btnAutoHud.BackColor = MetroTheme.SurfaceElevated;
                this.btnAutoHud.ForeColor = MetroTheme.TextSecondary;
                this.btnAutoHud.FlatAppearance.BorderColor = MetroTheme.BorderStrong;
                this.btnAutoHud.FlatAppearance.MouseOverBackColor = MetroTheme.SurfaceHover;
            }
        }

        public float AnimationSpeed {
            get { return kSpeedSteps[mSpeedStepIdx]; }
            set {
                int best = 2;
                float bestDiff = 999f;
                for (int i = 0; i < kSpeedSteps.Length; ++i) {
                    float d = Math.Abs(kSpeedSteps[i] - value);
                    if (d < bestDiff) { bestDiff = d; best = i; }
                }
                mSpeedStepIdx = best;
                this.btnAnimSpeed.Text = kSpeedSteps[mSpeedStepIdx].ToString("0.##", CultureInfo.InvariantCulture) + "x";
            }
        }

        public void ApplyAutoPlayStyle() {
            if (this.btnAutoPlayAnim == null) return;
            this.btnAutoPlayAnim.FlatStyle = FlatStyle.Flat;
            this.btnAutoPlayAnim.FlatAppearance.BorderSize = 1;
            this.btnAutoPlayAnim.Cursor = Cursors.Hand;
            if (mAutoPlayAnimations) {
                this.btnAutoPlayAnim.BackColor = MetroTheme.SurfaceSelected;
                this.btnAutoPlayAnim.ForeColor = MetroTheme.AccentHover;
                this.btnAutoPlayAnim.FlatAppearance.BorderColor = MetroTheme.AccentPrimary;
                this.btnAutoPlayAnim.FlatAppearance.MouseOverBackColor = Color.FromArgb(74, 51, 34);
            } else {
                this.btnAutoPlayAnim.BackColor = MetroTheme.SurfaceElevated;
                this.btnAutoPlayAnim.ForeColor = MetroTheme.TextSecondary;
                this.btnAutoPlayAnim.FlatAppearance.BorderColor = MetroTheme.BorderStrong;
                this.btnAutoPlayAnim.FlatAppearance.MouseOverBackColor = MetroTheme.SurfaceHover;
            }
        }

        public String MdlPropTypeText { set { this.lblMdlPropType.Text = value; } }
        public String MdlPropVerticesText { set { this.lblMdlPropVertices.Text = value; } }
        public String MdlPropTrianglesText { set { this.lblMdlPropTriangles.Text = value; } }
        public String MdlPropJointsText { set { this.lblMdlPropJoints.Text = value; } }
        public String MdlPropNumAnimsText { set { this.lblMdlPropNumAnims.Text = value; } }
        public String MdlPropPlayStopAnimBtnText { set { this.btnMdlPropPlayStopAnim.Text = value; } }

        public int SelectedMotionIdx {
            get {
                var item = this.lstMdlPropMotions.SelectedItem as MotionListItem;
                return item != null ? item.Index : -1;
            }
        }

        public int MotionsCount { get { return mAllMotions.Count; } }
        public int FilteredMotionsCount { get { return this.lstMdlPropMotions.Items.Count; } }
        public string MotionFilterText { get { return this.txtMotionFilter.Text ?? string.Empty; } }

        public void SetMotionFilter(string text) {
            this.txtMotionFilter.Text = text ?? string.Empty;
        }

        public void SelectMotion(int idx) {
            SelectMotionInternal(idx, false);
        }

        public void SelectMotionSilently(int idx) {
            SelectMotionInternal(idx, true);
        }

        private void SelectMotionInternal(int idx, bool silent) {
            if (idx < 0) {
                if (silent) {
                    mSuppressMotionEvent = true;
                    try {
                        this.lstMdlPropMotions.SelectedIndex = -1;
                        this.btnModelExportMotion.Enabled = false;
                        this.SetActiveSubstInfo(null, null);
                    } finally {
                        mSuppressMotionEvent = false;
                    }
                }
                return;
            }
            if (idx >= mAllMotions.Count) return;

            int listPos = -1;
            for (int i = 0; i < this.lstMdlPropMotions.Items.Count; ++i) {
                if (this.lstMdlPropMotions.Items[i] is MotionListItem mi && mi.Index == idx) {
                    listPos = i;
                    break;
                }
            }

            if (listPos < 0 && (!string.IsNullOrEmpty(this.txtMotionFilter.Text) || mMotionCategoryFilter != 0 || mMotionGenFilter != 0)) {
                mMotionCategoryFilter = 0;
                mMotionGenFilter = 0;
                mSuppressCategoryEvent = true;
                mSuppressGenEvent = true;
                try {
                    if (this.cmbMotionCategory.Items.Count > 0) {
                        this.cmbMotionCategory.SelectedIndex = 0;
                    }
                    if (this.cmbMotionGen.Items.Count > 0) {
                        this.cmbMotionGen.SelectedIndex = 0;
                    }
                } finally {
                    mSuppressCategoryEvent = false;
                    mSuppressGenEvent = false;
                }
                this.txtMotionFilter.Text = string.Empty;
                RebuildFilteredMotions();
                for (int i = 0; i < this.lstMdlPropMotions.Items.Count; ++i) {
                    if (this.lstMdlPropMotions.Items[i] is MotionListItem mi && mi.Index == idx) {
                        listPos = i;
                        break;
                    }
                }
            }

            if (listPos >= 0) {
                if (silent) {
                    mSuppressMotionEvent = true;
                    try {
                        this.lstMdlPropMotions.SelectedIndex = listPos;
                        this.btnModelExportMotion.Enabled = true;
                    } finally {
                        mSuppressMotionEvent = false;
                    }
                } else {
                    if (this.lstMdlPropMotions.SelectedIndex == listPos) {
                        this.OnMotionsListSelectionChanged?.Invoke(idx);
                    } else {
                        this.lstMdlPropMotions.SelectedIndex = listPos;
                    }
                }
            }
        }

        public void ClearMotionsList() {
            mAllMotions.Clear();
            mMotionCategoryFilter = 0;
            mMotionGenFilter = 0;
            mSuppressCategoryEvent = true;
            mSuppressGenEvent = true;
            try {
                if (this.cmbMotionCategory.Items.Count > 0) {
                    this.cmbMotionCategory.SelectedIndex = 0;
                }
                if (this.cmbMotionGen.Items.Count > 0) {
                    this.cmbMotionGen.SelectedIndex = 0;
                }
            } finally {
                mSuppressCategoryEvent = false;
                mSuppressGenEvent = false;
            }
            this.lblMotionSubstInfo.Text = string.Empty;
            this.lblMotionSubstInfo.Visible = false;
            this.pnlLegacyBanner.Visible = false;
            this.txtMotionFilter.TextChanged -= this.txtMotionFilter_TextChanged;
            this.txtMotionFilter.Text = string.Empty;
            this.btnClearMotionFilter.Visible = false;
            this.txtMotionFilter.TextChanged += this.txtMotionFilter_TextChanged;
            this.lstMdlPropMotions.Items.Clear();
            mSelectedMotionsCount = 0;
            this.UpdateSelectMotionsButtonText();
            this.btnModelSelectMotions.Enabled = false;
            this.btnModelExportMotion.Enabled = false;
            this.UpdateTimeline(0, 0, 0f, 0f);
        }

        public void SetSelectedMotionsBadge(int count) {
            mSelectedMotionsCount = Math.Max(0, count);
            this.UpdateSelectMotionsButtonText();
            if (mAllMotions.Count > 0) {
                this.btnModelSelectMotions.Enabled = true;
                this.btnModelExportMotion.Enabled = true;
            }
        }

        private void UpdateSelectMotionsButtonText() {
            if (this.btnModelSelectMotions == null) return;
            if (mSelectedMotionsCount > 0) {
                this.btnModelSelectMotions.Text = UiStrings.T("Sel (", "Выбор (") + mSelectedMotionsCount.ToString(CultureInfo.InvariantCulture) + ")";
                this.btnModelSelectMotions.ForeColor = MetroTheme.AccentHover;
            } else {
                this.btnModelSelectMotions.Text = UiStrings.T("Select...", "Выбор...");
                this.btnModelSelectMotions.ForeColor = this.btnModelSelectMotions.Enabled ? MetroTheme.TextPrimary : MetroTheme.TextDisabled;
            }
        }

        public int[] GetFilteredMotionIndices() {
            int n = this.lstMdlPropMotions.Items.Count;
            int[] res = new int[n];
            for (int i = 0; i < n; ++i) {
                if (this.lstMdlPropMotions.Items[i] is MotionListItem item) {
                    res[i] = item.Index;
                } else {
                    res[i] = -1;
                }
            }
            return res;
        }

        private string FormatMotionDisplayText(string name, int category, string substTarget, int generation, bool isPatched, bool isDelta = false) {
            string n = name ?? string.Empty;
            string st = substTarget ?? string.Empty;
            string disp = n;
            if (category == 1) {
                disp = string.IsNullOrEmpty(st) ? ("[FACE] " + n) : ("[FACE] " + n + " -> " + st);
                if (isDelta) disp = "[DELTA] " + disp;
            } else if (category == 2) {
                disp = "[DELTA] " + n;
            } else if (category == 3) {
                disp = "[OTHER] " + n;
                if (isDelta) disp = "[DELTA] " + disp;
            } else if (isDelta) {
                disp = "[DELTA] " + n;
            }

            if (generation == 2) {
                if (isPatched) {
                    disp = (mPatchOverlayEnabled ? "[30fps|PATCH] " : "[30fps|ORIG] ") + disp;
                } else {
                    disp = "[30fps] " + disp;
                }
            } else if (isPatched) {
                disp = (mPatchOverlayEnabled ? "[PATCH] " : "[ORIG] ") + disp;
            }
            return disp;
        }

        public void AddMotionToList(String name) {
            AddMotionToList(name, 0, null, 0, false);
        }

        public void AddMotionToList(String name, int category, String substTarget) {
            AddMotionToList(name, category, substTarget, 0, false);
        }

        public void AddMotionToList(String name, int category, String substTarget, int generation, bool isPatched) {
            string n = name ?? string.Empty;
            string st = substTarget ?? string.Empty;
            string disp = FormatMotionDisplayText(n, category, st, generation, isPatched);

            var item = new MotionListItem {
                Index = mAllMotions.Count,
                Name = n,
                Category = category,
                Generation = generation,
                IsPatched = isPatched,
                SubstTarget = st,
                DisplayText = disp
            };
            mAllMotions.Add(item);
            if (MatchesMotionFilters(item)) {
                this.lstMdlPropMotions.Items.Add(item);
            }
            if (!this.btnModelSelectMotions.Enabled) {
                this.btnModelSelectMotions.Enabled = true;
                this.UpdateSelectMotionsButtonText();
            }
            if (!this.btnModelExportMotion.Enabled) {
                this.btnModelExportMotion.Enabled = true;
            }
        }

        public void SetMotionsBatch(string[] names, int[] categories, string[] substTargets, int[] generations, bool[] patchedFlags, bool overlayEnabled, bool[] deltaFlags = null) {
            mPatchOverlayEnabled = overlayEnabled;
            mAllMotions.Clear();
            int n = (names != null) ? names.Length : 0;
            if (mAllMotions.Capacity < n) {
                mAllMotions.Capacity = n;
            }
            for (int i = 0; i < n; ++i) {
                string nm = names[i] ?? string.Empty;
                int cat = (categories != null && i < categories.Length) ? categories[i] : 0;
                string st = (substTargets != null && i < substTargets.Length && substTargets[i] != null) ? substTargets[i] : string.Empty;
                int gen = (generations != null && i < generations.Length) ? generations[i] : 0;
                bool patched = (patchedFlags != null && i < patchedFlags.Length) ? patchedFlags[i] : false;
                bool isDelta = (deltaFlags != null && i < deltaFlags.Length) ? deltaFlags[i] : (cat == 2);
                mAllMotions.Add(new MotionListItem {
                    Index = i,
                    Name = nm,
                    Category = cat,
                    Generation = gen,
                    IsPatched = patched,
                    IsDelta = isDelta,
                    SubstTarget = st,
                    DisplayText = FormatMotionDisplayText(nm, cat, st, gen, patched, isDelta)
                });
            }
            bool hasAny = n > 0;
            if (this.btnModelSelectMotions != null && this.btnModelSelectMotions.Enabled != hasAny) {
                this.btnModelSelectMotions.Enabled = hasAny;
                this.UpdateSelectMotionsButtonText();
            }
            if (this.btnModelExportMotion != null && this.btnModelExportMotion.Enabled != hasAny) {
                this.btnModelExportMotion.Enabled = hasAny;
            }
            RebuildFilteredMotions();
        }

        public void UpdateMotionPatchStates(bool[] patchedFlags, bool overlayEnabled) {
            mPatchOverlayEnabled = overlayEnabled;
            int n = mAllMotions.Count;
            for (int i = 0; i < n; ++i) {
                var item = mAllMotions[i];
                bool patched = (patchedFlags != null && i < patchedFlags.Length) ? patchedFlags[i] : false;
                item.IsPatched = patched;
                item.DisplayText = FormatMotionDisplayText(item.Name, item.Category, item.SubstTarget, item.Generation, item.IsPatched, item.IsDelta);
            }
            RebuildFilteredMotions();
        }

        private bool MatchesMotionFilters(MotionListItem item) {
            bool catOk = true;
            switch (mMotionCategoryFilter) {
                case 1: catOk = item.Category != 3; break; // Body + FaceModelNative + FaceDelta
                case 2: catOk = item.Category == 1; break; // Face (This Model)
                case 3: catOk = item.Category == 2; break; // Face (Delta)
                case 4: catOk = item.Category == 3; break; // Face (Other)
                case 5: catOk = item.Category == 0; break; // Body Only
                default: catOk = true; break;
            }
            if (!catOk) return false;

            switch (mMotionGenFilter) {
                case 1: return item.Generation == 3; // 120fps New
                case 2: return item.Generation == 2; // 30fps Legacy 2010
                case 3: return item.IsPatched;       // Patched Only
                default: return true;
            }
        }

        public void UpdateTimeline(int currentFrame, int totalFrames, float currentSec, float totalSec) {
            bool hasMotion = totalFrames > 0 && totalSec > 0f;
            this.trkTimeline.Enabled = hasMotion;
            this.btnPrevFrame.Enabled = hasMotion;
            this.btnNextFrame.Enabled = hasMotion;

            if (!hasMotion) {
                this.lblTimelineInfo.Text = "F 0/0 | 0.00s";
                this.trkTimeline.SetValueSilently(0);
                return;
            }

            this.lblTimelineInfo.Text = string.Format(
                CultureInfo.InvariantCulture,
                "F {0}/{1} | {2:F2}s/{3:F2}s",
                currentFrame, totalFrames, currentSec, totalSec);

            if (!this.trkTimeline.IsDragging) {
                int val = (int)Math.Round(Math.Max(0f, Math.Min(1f, currentSec / totalSec)) * 1000f);
                this.trkTimeline.SetValueSilently(val);
            }
        }

        private void RebuildFilteredMotions() {
            int prevSelectedIdx = this.SelectedMotionIdx;
            string q = (this.txtMotionFilter.Text ?? string.Empty).Trim();
            this.btnClearMotionFilter.Visible = q.Length > 0;

            var filtered = new List<object>(mAllMotions.Count);
            int restorePos = -1;
            for (int i = 0; i < mAllMotions.Count; ++i) {
                var item = mAllMotions[i];
                if (!MatchesMotionFilters(item)) {
                    continue;
                }
                if (q.Length == 0 ||
                    item.Name.IndexOf(q, StringComparison.OrdinalIgnoreCase) >= 0 ||
                    (!string.IsNullOrEmpty(item.SubstTarget) && item.SubstTarget.IndexOf(q, StringComparison.OrdinalIgnoreCase) >= 0)) {
                    if (item.Index == prevSelectedIdx) {
                        restorePos = filtered.Count;
                    }
                    filtered.Add(item);
                }
            }

            mSuppressMotionEvent = true;
            this.lstMdlPropMotions.BeginUpdate();
            this.lstMdlPropMotions.Items.Clear();
            if (filtered.Count > 0) {
                this.lstMdlPropMotions.Items.AddRange(filtered.ToArray());
            }
            if (restorePos >= 0) {
                this.lstMdlPropMotions.SelectedIndex = restorePos;
            }
            this.lstMdlPropMotions.EndUpdate();
            mSuppressMotionEvent = false;
        }

        private void txtMotionFilter_TextChanged(object sender, EventArgs e) {
            RebuildFilteredMotions();
        }

        private void btnClearMotionFilter_Click(object sender, EventArgs e) {
            this.txtMotionFilter.Text = string.Empty;
            this.txtMotionFilter.Focus();
        }

        private void btnAutoHud_Click(object sender, EventArgs e) {
            this.AutoHudEnabled = !this.AutoHudEnabled;
            this.OnAutoHudToggled?.Invoke(this.AutoHudEnabled);
        }

        private void btnAutoPlayAnim_Click(object sender, EventArgs e) {
            this.AutoPlayAnimations = !this.AutoPlayAnimations;
            this.OnAutoPlayToggled?.Invoke(this.AutoPlayAnimations);
        }

        private void trkTimeline_UserScrubbed(object sender, EventArgs e) {
            float norm = (float)this.trkTimeline.Value / 1000f;
            this.OnTimelineScrubbed?.Invoke(norm);
        }

        private void btnPrevFrame_Click(object sender, EventArgs e) {
            this.OnStepFrameClicked?.Invoke(-1);
        }

        private void btnNextFrame_Click(object sender, EventArgs e) {
            this.OnStepFrameClicked?.Invoke(1);
        }

        private void btnAnimSpeed_Click(object sender, EventArgs e) {
            mSpeedStepIdx = (mSpeedStepIdx + 1) % kSpeedSteps.Length;
            float sp = kSpeedSteps[mSpeedStepIdx];
            this.btnAnimSpeed.Text = sp.ToString("0.##", CultureInfo.InvariantCulture) + "x";
            this.OnSpeedChanged?.Invoke(sp);
        }

        private void btnMdlPropPlayStopAnim_Click(object sender, EventArgs e) {
            this.OnPlayButtonClicked?.Invoke(sender);
        }

        private void btnModelInfo_Click(object sender, EventArgs e) {
            this.OnInfoButtonClicked?.Invoke(sender);
        }

        private void btnModelExport_Click(object sender, EventArgs e) {
            this.OnModelExportButtonClicked?.Invoke(sender);
        }

        private void btnSceneExport_Click(object sender, EventArgs e) {
            this.OnSceneExportButtonClicked?.Invoke(sender);
        }

        public void ClearLodsList() {
            mAvailableLodIds.Clear();
            mCurrentLodId = 0;
            mSuppressLodEvent = true;
            try {
                this.lstLods.Items.Clear();
                this.lstLods.Enabled = false;
            } finally {
                mSuppressLodEvent = false;
            }
            this.lstLods.Invalidate();
        }

        public void AddLodIdToList(int lodId) {
            if (!mAvailableLodIds.Contains(lodId)) {
                mAvailableLodIds.Add(lodId);
                mAvailableLodIds.Sort();
            }
            RefreshLodComboUi();
        }

        public void SetAvailableLods(int[] lodIds, int selectedLodId) {
            mAvailableLodIds.Clear();
            if (lodIds != null) {
                for (int i = 0; i < lodIds.Length; ++i) {
                    if (!mAvailableLodIds.Contains(lodIds[i])) {
                        mAvailableLodIds.Add(lodIds[i]);
                    }
                }
            }
            if (mAvailableLodIds.Count == 0) {
                mAvailableLodIds.Add(0);
            }
            mAvailableLodIds.Sort();
            mCurrentLodId = selectedLodId;
            RefreshLodComboUi();
        }

        private void RefreshLodComboUi() {
            if (this.lstLods == null) return;
            mSuppressLodEvent = true;
            try {
                this.lstLods.BeginUpdate();
                this.lstLods.Items.Clear();
                bool onlyLod0 = (mAvailableLodIds.Count == 1 && mAvailableLodIds[0] == 0);
                int selPos = 0;
                for (int i = 0; i < mAvailableLodIds.Count; ++i) {
                    int id = mAvailableLodIds[i];
                    string lbl = onlyLod0
                        ? UiStrings.T("LOD 0 (only)", "LOD 0 (только 0)")
                        : ("LOD " + id.ToString(CultureInfo.InvariantCulture));
                    this.lstLods.Items.Add(new LodComboItem { LodId = id, Label = lbl });
                    if (id == mCurrentLodId) {
                        selPos = i;
                    }
                }
                this.lstLods.EndUpdate();
                this.lstLods.Enabled = (mAvailableLodIds.Count > 1);
                if (this.lstLods.Items.Count > 0) {
                    this.lstLods.SelectedIndex = selPos;
                }
            } finally {
                mSuppressLodEvent = false;
            }
            if (this.mToolTip != null) {
                string lodTip = (mAvailableLodIds.Count <= 1)
                    ? UiStrings.T(
                        "This .model file only contains LOD 0 in the game archive.",
                        "В архиве игры эта модель содержит только LOD 0.")
                    : UiStrings.T(
                        "Switch active 3D mesh LOD level (preserves skeleton & animation playback).",
                        "Переключить активный уровень детализации LOD (с сохранением скелета и анимации).");
                this.mToolTip.SetToolTip(this.lstLods, lodTip);
                this.mToolTip.SetToolTip(this.labelLods, lodTip);
            }
            this.lstLods.Invalidate();
        }

        public void SelectLodSilently(int lodId) {
            mCurrentLodId = lodId;
            int found = -1;
            for (int i = 0; i < this.lstLods.Items.Count; ++i) {
                if (this.lstLods.Items[i] is LodComboItem item && item.LodId == lodId) {
                    found = i;
                    break;
                }
            }
            if (found >= 0) {
                mSuppressLodEvent = true;
                try {
                    this.lstLods.SelectedIndex = found;
                } finally {
                    mSuppressLodEvent = false;
                }
                this.lstLods.Invalidate();
            }
        }

        public void SelectLod(int lodId) {
            mCurrentLodId = lodId;
            int found = -1;
            for (int i = 0; i < this.lstLods.Items.Count; ++i) {
                if (this.lstLods.Items[i] is LodComboItem item && item.LodId == lodId) {
                    found = i;
                    break;
                }
            }
            if (found >= 0) {
                if (this.lstLods.SelectedIndex == found) {
                    this.OnLodsListSelectionChanged?.Invoke(lodId);
                } else {
                    this.lstLods.SelectedIndex = found;
                }
                this.lstLods.Invalidate();
            }
        }

        private void lstMdlLods_SelectedIndexChanged(object sender, EventArgs e) {
            if (mSuppressLodEvent) return;
            if (this.lstLods.SelectedItem is LodComboItem item) {
                mCurrentLodId = item.LodId;
                this.OnLodsListSelectionChanged?.Invoke(item.LodId);
            } else if (this.lstLods.SelectedIndex >= 0) {
                this.OnLodsListSelectionChanged?.Invoke(this.lstLods.SelectedIndex);
            }
        }

        private void lstMdlPropMotions_SelectedIndexChanged(object sender, EventArgs e) {
            if (this.lstMdlPropMotions.SelectedItem is MotionListItem item) {
                this.btnModelExportMotion.Enabled = true;
                if (!mSuppressMotionEvent) {
                    this.OnMotionsListSelectionChanged?.Invoke(item.Index);
                }
            }
        }

        private void btnModelSelectMotions_Click(object sender, EventArgs e) {
            if (mAllMotions.Count > 0) {
                this.OnSelectMotionsClicked?.Invoke();
            }
        }

        private void btnModelExportMotion_Click(object sender, EventArgs e) {
            if (this.SelectedMotionIdx >= 0 || mSelectedMotionsCount > 0 || mAllMotions.Count > 0) {
                this.OnMotionExportButtonClicked?.Invoke(sender);
            }
        }

        // =====================================================================
        // FaceFX Tab Methods & Event Handlers
        // =====================================================================

        public int SelectedFaceFXAnimIdx { get { return mSelectedFaceFXAnimIdx; } }
        public int FaceFXAnimsCount { get { return mAllFaceFXAnims.Count; } }

        public void SetFaceFXInfo(string actorPath, string[] languages, string currentLang, int matchedBones, int totalMasterBones) {
            if (string.IsNullOrEmpty(actorPath)) {
                this.lblFaceFXActorPath.Text = "No FaceFX actor loaded";
                this.lblFaceFXActorPath.ForeColor = MetroTheme.TextMuted;
            } else {
                this.lblFaceFXActorPath.Text = actorPath;
                this.lblFaceFXActorPath.ForeColor = MetroTheme.TextSecondary;
            }

            this.lblFaceFXBonesBadge.Text = string.Format(
                CultureInfo.InvariantCulture,
                "{0}/{1} bones",
                matchedBones, totalMasterBones);

            if (totalMasterBones > 0 && matchedBones == totalMasterBones) {
                mFaceFXBadgeColor = MetroTheme.StatusOk;
            } else if (matchedBones > 0) {
                mFaceFXBadgeColor = MetroTheme.StatusWarn;
            } else {
                mFaceFXBadgeColor = MetroTheme.TextMuted;
            }
            this.lblFaceFXBonesBadge.ForeColor = mFaceFXBadgeColor;

            mSuppressFaceFXLangEvent = true;
            try {
                this.cmbFaceFXLang.BeginUpdate();
                this.cmbFaceFXLang.Items.Clear();
                int selIdx = -1;
                if (languages != null) {
                    for (int i = 0; i < languages.Length; ++i) {
                        string lang = languages[i] ?? string.Empty;
                        int pos = this.cmbFaceFXLang.Items.Add(lang);
                        if (!string.IsNullOrEmpty(currentLang) &&
                            string.Equals(lang, currentLang, StringComparison.OrdinalIgnoreCase)) {
                            selIdx = pos;
                        }
                    }
                }
                this.cmbFaceFXLang.EndUpdate();

                if (selIdx >= 0) {
                    this.cmbFaceFXLang.SelectedIndex = selIdx;
                } else if (this.cmbFaceFXLang.Items.Count > 0) {
                    this.cmbFaceFXLang.SelectedIndex = 0;
                }
                this.cmbFaceFXLang.Enabled = (this.cmbFaceFXLang.Items.Count > 0);
            } finally {
                mSuppressFaceFXLangEvent = false;
            }
            this.cmbFaceFXLang.Invalidate();
        }

        public void SetFaceFXAnims(FaceFXAnimEntry[] anims) {
            mAllFaceFXAnims.Clear();
            mFaceFXVoicedCount = 0;
            if (anims != null) {
                for (int i = 0; i < anims.Length; ++i) {
                    if (anims[i] != null) {
                        mAllFaceFXAnims.Add(anims[i]);
                        if (anims[i].HasAudio) {
                            ++mFaceFXVoicedCount;
                        }
                    }
                }
            }

            mSelectedFaceFXAnimIdx = -1;
            this.txtFaceFXFilter.TextChanged -= this.txtFaceFXFilter_TextChanged;
            this.txtFaceFXFilter.Text = string.Empty;
            this.btnClearFaceFXFilter.Visible = false;
            this.txtFaceFXFilter.TextChanged += this.txtFaceFXFilter_TextChanged;

            UpdateFaceFXVoicedFilterUi();
            RebuildFilteredFaceFXAnims();
            this.btnFaceFXPlayStop.Enabled = (mAllFaceFXAnims.Count > 0);
            this.UpdateFaceFXExportButtonLabel();
            this.ApplyFaceFXPlayButtonStyle();
            this.ApplyFaceFXExportButtonStyle();
            if (mAllFaceFXAnims.Count == 0) {
                this.UpdateFaceFXTimeline(0f, 0f, false);
            }
        }

        public int[] GetSelectedFaceFXIndices() {
            if (this.lstFaceFXAnims == null || this.lstFaceFXAnims.SelectedItems.Count == 0) {
                return (mSelectedFaceFXAnimIdx >= 0) ? new int[] { mSelectedFaceFXAnimIdx } : Array.Empty<int>();
            }
            var res = new List<int>(this.lstFaceFXAnims.SelectedItems.Count);
            foreach (object obj in this.lstFaceFXAnims.SelectedItems) {
                if (obj is FaceFXAnimEntry entry) {
                    res.Add(entry.Index);
                }
            }
            return res.ToArray();
        }

        public int[] GetFilteredFaceFXIndices() {
            if (this.lstFaceFXAnims == null || this.lstFaceFXAnims.Items.Count == 0) {
                return Array.Empty<int>();
            }
            var res = new List<int>(this.lstFaceFXAnims.Items.Count);
            for (int i = 0; i < this.lstFaceFXAnims.Items.Count; ++i) {
                if (this.lstFaceFXAnims.Items[i] is FaceFXAnimEntry entry) {
                    res.Add(entry.Index);
                }
            }
            return res.ToArray();
        }

        private void UpdateFaceFXExportButtonLabel() {
            if (this.btnFaceFXExport == null) return;
            int selCount = (this.lstFaceFXAnims != null) ? this.lstFaceFXAnims.SelectedItems.Count : 0;
            bool hasAny = (mAllFaceFXAnims.Count > 0) &&
                          (this.lstFaceFXAnims != null && this.lstFaceFXAnims.Items.Count > 0 || mSelectedFaceFXAnimIdx >= 0);
            this.btnFaceFXExport.Enabled = hasAny;
            if (selCount > 1) {
                this.btnFaceFXExport.Text = string.Format(
                    CultureInfo.InvariantCulture,
                    UiStrings.T("Export FaceFX ({0})...", "Экспорт FaceFX ({0})..."),
                    selCount);
            } else {
                this.btnFaceFXExport.Text = UiStrings.T("Export FaceFX...", "Экспорт FaceFX...");
            }
        }

        private void UpdateFaceFXVoicedFilterUi() {
            if (this.btnFaceFXVoicedOnly == null) return;
            MetroTheme.EnableDarkDisabledButton(this.btnFaceFXVoicedOnly);
            this.btnFaceFXVoicedOnly.Text = "\u266A " + mFaceFXVoicedCount.ToString(CultureInfo.InvariantCulture);
            this.btnFaceFXVoicedOnly.FlatStyle = FlatStyle.Flat;
            this.btnFaceFXVoicedOnly.FlatAppearance.BorderSize = 1;
            this.btnFaceFXVoicedOnly.Cursor = Cursors.Hand;
            if (mFaceFXVoicedOnly) {
                this.btnFaceFXVoicedOnly.BackColor = MetroTheme.SurfaceStatusOk;
                this.btnFaceFXVoicedOnly.ForeColor = MetroTheme.StatusOk;
                this.btnFaceFXVoicedOnly.FlatAppearance.BorderColor = MetroTheme.StatusOk;
                this.btnFaceFXVoicedOnly.FlatAppearance.MouseOverBackColor = Color.FromArgb(34, 58, 32);
            } else {
                this.btnFaceFXVoicedOnly.BackColor = MetroTheme.SurfaceElevated;
                this.btnFaceFXVoicedOnly.ForeColor = (mFaceFXVoicedCount > 0) ? MetroTheme.TextPrimary : MetroTheme.TextMuted;
                this.btnFaceFXVoicedOnly.FlatAppearance.BorderColor = MetroTheme.BorderStrong;
                this.btnFaceFXVoicedOnly.FlatAppearance.MouseOverBackColor = MetroTheme.SurfaceHover;
            }
            if (this.mToolTip != null) {
                this.mToolTip.SetToolTip(this.btnFaceFXVoicedOnly, string.Format(
                    CultureInfo.InvariantCulture,
                    UiStrings.T(
                        "Show only FaceFX clips that have matching voice audio on the selected language ({0} of {1} clips voiced).\nClick to toggle voiced-only filter.",
                        "Показать только реплики FaceFX с озвучкой на выбранном языке ({0} из {1} имеют звук в архиве).\nНажмите для фильтрации."),
                    mFaceFXVoicedCount, mAllFaceFXAnims.Count));
            }
        }

        public void SelectFaceFXAnimSilently(int idx) {
            mSelectedFaceFXAnimIdx = idx;
            int listPos = FindFaceFXListPosition(idx);
            if (listPos < 0 && idx >= 0 && (!string.IsNullOrEmpty(this.txtFaceFXFilter.Text) || mFaceFXVoicedOnly)) {
                mFaceFXVoicedOnly = false;
                UpdateFaceFXVoicedFilterUi();
                this.txtFaceFXFilter.Text = string.Empty;
                RebuildFilteredFaceFXAnims();
                listPos = FindFaceFXListPosition(idx);
            }

            mSuppressFaceFXAnimEvent = true;
            try {
                this.lstFaceFXAnims.ClearSelected();
                if (listPos >= 0) {
                    this.lstFaceFXAnims.SelectedIndex = listPos;
                }
            } finally {
                mSuppressFaceFXAnimEvent = false;
            }
            if (this.btnFaceFXExport != null) {
                this.UpdateFaceFXExportButtonLabel();
                this.ApplyFaceFXExportButtonStyle();
            }
        }

        public void UpdateFaceFXTimeline(float curSec, float durSec, bool isPlaying) {
            mFaceFXIsPlaying = isPlaying;
            bool hasClip = durSec > 0f;
            if (this.trkFaceFXTimeline.Enabled != hasClip) {
                this.trkFaceFXTimeline.Enabled = hasClip;
            }
            string btnText = isPlaying
                ? UiStrings.T("Stop FaceFX", "Стоп FaceFX")
                : UiStrings.T("Play FaceFX", "Старт FaceFX");
            if (!string.Equals(this.btnFaceFXPlayStop.Text, btnText, StringComparison.Ordinal)) {
                this.btnFaceFXPlayStop.Text = btnText;
            }

            if (!hasClip) {
                if (!string.Equals(this.lblFaceFXTime.Text, "0.00s / 0.00s", StringComparison.Ordinal)) {
                    this.lblFaceFXTime.Text = "0.00s / 0.00s";
                }
                this.trkFaceFXTimeline.SetValueSilently(0);
                return;
            }

            float clampedCur = Math.Max(0f, Math.Min(durSec, curSec));
            string timeText = string.Format(
                CultureInfo.InvariantCulture,
                "{0:F2}s / {1:F2}s",
                clampedCur, durSec);
            if (!string.Equals(this.lblFaceFXTime.Text, timeText, StringComparison.Ordinal)) {
                this.lblFaceFXTime.Text = timeText;
            }

            if (!this.trkFaceFXTimeline.IsDragging) {
                int val = (int)Math.Round((clampedCur / durSec) * 1000f);
                this.trkFaceFXTimeline.SetValueSilently(val);
            }
        }

        public void SetFaceFXWeight(float weight01) {
            float clamped = Math.Max(0f, Math.Min(1f, weight01));
            int pct = (int)Math.Round(clamped * 100f);
            this.trkFaceFXWeight.SetValueSilently(pct);
            this.lblFaceFXWeightVal.Text = pct.ToString(CultureInfo.InvariantCulture) + "%";
        }

        public void SetFaceFXAudioState(bool enabled, int volumePct, string statusText, bool hasAudio) {
            mFaceFXAudioEnabled = enabled;
            mFaceFXAudioVolume = Math.Max(0, Math.Min(100, volumePct));
            mFaceFXHasAudio = hasAudio;

            mSuppressFaceFXVolumeEvent = true;
            try {
                if (this.trkFaceFXVolume != null) {
                    this.trkFaceFXVolume.SetValueSilently(mFaceFXAudioVolume);
                }
                if (this.lblFaceFXVolumeVal != null) {
                    this.lblFaceFXVolumeVal.Text = mFaceFXAudioVolume.ToString(CultureInfo.InvariantCulture) + "%";
                }
            } finally {
                mSuppressFaceFXVolumeEvent = false;
            }

            if (this.lblFaceFXAudioStatus != null) {
                string txt = string.IsNullOrEmpty(statusText)
                    ? UiStrings.T("Voice: select a FaceFX clip", "Озвучка: выберите реплику FaceFX")
                    : statusText;
                if (!string.Equals(this.lblFaceFXAudioStatus.Text, txt, StringComparison.Ordinal)) {
                    this.lblFaceFXAudioStatus.Text = txt;
                }
                this.lblFaceFXAudioStatus.ForeColor = (hasAudio && enabled)
                    ? MetroTheme.StatusOk
                    : (hasAudio ? MetroTheme.TextSecondary : MetroTheme.TextMuted);
            }
            this.ApplyFaceFXAudioUiStyle();
            if (this.lstFaceFXAnims != null) {
                this.lstFaceFXAnims.Invalidate();
            }
        }

        private void ApplyFaceFXAudioUiStyle() {
            if (this.btnFaceFXAudioToggle == null) return;
            MetroTheme.EnableDarkDisabledButton(this.btnFaceFXAudioToggle);
            string txt = mFaceFXAudioEnabled
                ? UiStrings.T("Voice: ON", "Озвучка: ВКЛ")
                : UiStrings.T("Voice: OFF", "Озвучка: ВЫКЛ");
            if (!string.Equals(this.btnFaceFXAudioToggle.Text, txt, StringComparison.Ordinal)) {
                this.btnFaceFXAudioToggle.Text = txt;
            }
            this.btnFaceFXAudioToggle.FlatStyle = FlatStyle.Flat;
            this.btnFaceFXAudioToggle.FlatAppearance.BorderSize = 1;
            this.btnFaceFXAudioToggle.Cursor = Cursors.Hand;
            if (mFaceFXAudioEnabled) {
                this.btnFaceFXAudioToggle.BackColor = mFaceFXHasAudio ? MetroTheme.SurfaceStatusOk : MetroTheme.SurfaceSelected;
                this.btnFaceFXAudioToggle.ForeColor = mFaceFXHasAudio ? MetroTheme.StatusOk : MetroTheme.AccentHover;
                this.btnFaceFXAudioToggle.FlatAppearance.BorderColor = mFaceFXHasAudio ? MetroTheme.StatusOk : MetroTheme.AccentPrimary;
                this.btnFaceFXAudioToggle.FlatAppearance.MouseOverBackColor = mFaceFXHasAudio ? Color.FromArgb(34, 58, 32) : Color.FromArgb(74, 51, 34);
            } else {
                this.btnFaceFXAudioToggle.BackColor = MetroTheme.SurfaceElevated;
                this.btnFaceFXAudioToggle.ForeColor = MetroTheme.TextSecondary;
                this.btnFaceFXAudioToggle.FlatAppearance.BorderColor = MetroTheme.BorderStrong;
                this.btnFaceFXAudioToggle.FlatAppearance.MouseOverBackColor = MetroTheme.SurfaceHover;
            }
            if (this.mToolTip != null) {
                this.mToolTip.SetToolTip(this.btnFaceFXAudioToggle, UiStrings.T(
                    "Toggle synchronized voice audio playback (.vba) for the selected FaceFX lip-sync clip",
                    "Включить/выключить синхронную озвучку (.vba) для выбранной лицевой реплики FaceFX"));
                if (this.trkFaceFXVolume != null) {
                    this.mToolTip.SetToolTip(this.trkFaceFXVolume, UiStrings.T(
                        "FaceFX voice playback volume (0% - 100%)",
                        "Громкость озвучки FaceFX (0% - 100%)"));
                }
            }
        }

        private int FindFaceFXListPosition(int animIdx) {
            if (animIdx < 0) return -1;
            for (int i = 0; i < this.lstFaceFXAnims.Items.Count; ++i) {
                if (this.lstFaceFXAnims.Items[i] is FaceFXAnimEntry entry && entry.Index == animIdx) {
                    return i;
                }
            }
            return -1;
        }

        private void RebuildFilteredFaceFXAnims() {
            string q = (this.txtFaceFXFilter.Text ?? string.Empty).Trim();
            this.btnClearFaceFXFilter.Visible = q.Length > 0;

            var filtered = new List<object>(mAllFaceFXAnims.Count);
            int restorePos = -1;
            for (int i = 0; i < mAllFaceFXAnims.Count; ++i) {
                FaceFXAnimEntry entry = mAllFaceFXAnims[i];
                if (mFaceFXVoicedOnly && !entry.HasAudio) {
                    continue;
                }
                bool match = q.Length == 0 ||
                             (entry.GroupName != null && entry.GroupName.IndexOf(q, StringComparison.OrdinalIgnoreCase) >= 0) ||
                             (entry.AnimName != null && entry.AnimName.IndexOf(q, StringComparison.OrdinalIgnoreCase) >= 0);
                if (match) {
                    if (entry.Index == mSelectedFaceFXAnimIdx) {
                        restorePos = filtered.Count;
                    }
                    filtered.Add(entry);
                }
            }

            mSuppressFaceFXAnimEvent = true;
            this.lstFaceFXAnims.BeginUpdate();
            this.lstFaceFXAnims.Items.Clear();
            if (filtered.Count > 0) {
                this.lstFaceFXAnims.Items.AddRange(filtered.ToArray());
            }
            if (restorePos >= 0) {
                this.lstFaceFXAnims.SelectedIndex = restorePos;
            }
            this.lstFaceFXAnims.EndUpdate();
            mSuppressFaceFXAnimEvent = false;
            this.UpdateFaceFXExportButtonLabel();
            this.ApplyFaceFXExportButtonStyle();
        }

        private void cmbFaceFXLang_SelectedIndexChanged(object sender, EventArgs e) {
            if (mSuppressFaceFXLangEvent) return;
            if (this.cmbFaceFXLang.SelectedItem != null) {
                OnFaceFXLanguageChanged?.Invoke(this.cmbFaceFXLang.SelectedItem.ToString());
            }
        }

        private void txtFaceFXFilter_TextChanged(object sender, EventArgs e) {
            RebuildFilteredFaceFXAnims();
        }

        private void btnClearFaceFXFilter_Click(object sender, EventArgs e) {
            this.txtFaceFXFilter.Text = string.Empty;
            this.txtFaceFXFilter.Focus();
        }

        private void btnFaceFXVoicedOnly_Click(object sender, EventArgs e) {
            mFaceFXVoicedOnly = !mFaceFXVoicedOnly;
            UpdateFaceFXVoicedFilterUi();
            RebuildFilteredFaceFXAnims();
        }

        private void lstFaceFXAnims_KeyDown(object sender, KeyEventArgs e) {
            if (e.Control && e.KeyCode == Keys.A && this.lstFaceFXAnims != null && this.lstFaceFXAnims.Items.Count > 0) {
                e.SuppressKeyPress = true;
                e.Handled = true;
                mSuppressFaceFXAnimEvent = true;
                try {
                    this.lstFaceFXAnims.BeginUpdate();
                    for (int i = 0; i < this.lstFaceFXAnims.Items.Count; ++i) {
                        this.lstFaceFXAnims.SetSelected(i, true);
                    }
                    this.lstFaceFXAnims.EndUpdate();
                } finally {
                    mSuppressFaceFXAnimEvent = false;
                }
                this.UpdateFaceFXExportButtonLabel();
                this.ApplyFaceFXExportButtonStyle();
            }
        }

        private void lstFaceFXAnims_SelectedIndexChanged(object sender, EventArgs e) {
            if (mSuppressFaceFXAnimEvent) return;
            FaceFXAnimEntry primary = this.lstFaceFXAnims.SelectedItem as FaceFXAnimEntry;
            if (primary != null) {
                int prevIdx = mSelectedFaceFXAnimIdx;
                mSelectedFaceFXAnimIdx = primary.Index;
                this.btnFaceFXPlayStop.Enabled = true;
                this.UpdateFaceFXExportButtonLabel();
                this.ApplyFaceFXPlayButtonStyle();
                this.ApplyFaceFXExportButtonStyle();
                if (primary.Index != prevIdx || this.lstFaceFXAnims.SelectedItems.Count <= 1) {
                    OnFaceFXAnimSelected?.Invoke(primary.Index);
                }
            } else {
                this.UpdateFaceFXExportButtonLabel();
                this.ApplyFaceFXExportButtonStyle();
            }
        }

        private void lstFaceFXAnims_DrawItem(object sender, DrawItemEventArgs e) {
            if (mCustomResourcesDisposed) return;
            if (e.Index < 0 || e.Index >= this.lstFaceFXAnims.Items.Count) {
                e.Graphics.FillRectangle(mListBgBrush, e.Bounds);
                return;
            }

            FaceFXAnimEntry entry = this.lstFaceFXAnims.Items[e.Index] as FaceFXAnimEntry;
            bool selected = (e.State & DrawItemState.Selected) == DrawItemState.Selected;
            e.Graphics.FillRectangle(selected ? mListSelBrush : mListBgBrush, e.Bounds);
            if (entry == null) return;

            string durText = string.Format(CultureInfo.InvariantCulture, "[{0:F2}s]", entry.DurationSec);
            string mainText = string.IsNullOrEmpty(entry.GroupName)
                ? (entry.AnimName ?? string.Empty)
                : (entry.GroupName + " / " + (entry.AnimName ?? string.Empty));

            int durW = Math.Max(46, MetroTheme.S(54));
            bool showVoiceCues = mFaceFXAudioEnabled;
            int iconW = showVoiceCues ? Math.Max(14, MetroTheme.S(16)) : 0;
            int noSndW = (showVoiceCues && !entry.HasAudio) ? Math.Max(44, MetroTheme.S(52)) : 0;

            if (showVoiceCues) {
                Rectangle iconRc = new Rectangle(e.Bounds.X + 2, e.Bounds.Y, iconW, e.Bounds.Height);
                string badge = entry.HasAudio ? "\u266A" : "\u00B7";
                Color badgeCol = entry.HasAudio
                    ? (selected ? MetroTheme.StatusOk : Color.FromArgb(94, 196, 82))
                    : Color.FromArgb(95, 89, 82);
                TextRenderer.DrawText(
                    e.Graphics,
                    badge,
                    mFontMono8,
                    iconRc,
                    badgeCol,
                    TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix);
            }

            Rectangle mainRc = new Rectangle(
                e.Bounds.X + 4 + iconW,
                e.Bounds.Y,
                Math.Max(1, e.Bounds.Width - iconW - durW - noSndW - 8),
                e.Bounds.Height);
            Rectangle durRc = new Rectangle(e.Bounds.Right - durW - 2, e.Bounds.Y, durW, e.Bounds.Height);

            Color mainFg;
            if (selected) {
                mainFg = (showVoiceCues && !entry.HasAudio) ? MetroTheme.TextSecondary : MetroTheme.AccentHover;
            } else if (showVoiceCues && !entry.HasAudio) {
                mainFg = Color.FromArgb(108, 101, 93);
            } else {
                mainFg = MetroTheme.TextPrimary;
            }

            TextRenderer.DrawText(
                e.Graphics,
                mainText,
                mFontFaceFXList,
                mainRc,
                mainFg,
                TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix);

            if (noSndW > 0) {
                Rectangle noSndRc = new Rectangle(durRc.Left - noSndW - 2, e.Bounds.Y, noSndW, e.Bounds.Height);
                TextRenderer.DrawText(
                    e.Graphics,
                    UiStrings.T("no snd", "нет зв."),
                    mFontStatCap,
                    noSndRc,
                    Color.FromArgb(118, 106, 94),
                    TextFormatFlags.Right | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix);
            }

            TextRenderer.DrawText(
                e.Graphics,
                durText,
                mFontMono8,
                durRc,
                selected ? MetroTheme.AccentHover : ((showVoiceCues && !entry.HasAudio) ? Color.FromArgb(98, 92, 85) : MetroTheme.TextMuted),
                TextFormatFlags.Right | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix);
        }

        private void btnFaceFXPlayStop_Click(object sender, EventArgs e) {
            OnFaceFXPlayStopClicked?.Invoke();
        }

        private void btnFaceFXExport_Click(object sender, EventArgs e) {
            if (mAllFaceFXAnims.Count > 0 && (mSelectedFaceFXAnimIdx >= 0 || this.lstFaceFXAnims.Items.Count > 0)) {
                OnFaceFXExportClicked?.Invoke();
            }
        }

        private void btnFaceFXAutoPlay_Click(object sender, EventArgs e) {
            mFaceFXAutoPlay = !mFaceFXAutoPlay;
            ApplyFaceFXAutoPlayStyle();
            OnFaceFXAutoPlayToggled?.Invoke(mFaceFXAutoPlay);
        }

        private void trkFaceFXWeight_ValueChanged(object sender, EventArgs e) {
            int pct = this.trkFaceFXWeight.Value;
            this.lblFaceFXWeightVal.Text = pct.ToString(CultureInfo.InvariantCulture) + "%";
            OnFaceFXWeightChanged?.Invoke(pct / 100f);
        }

        private void trkFaceFXTimeline_UserScrubbed(object sender, EventArgs e) {
            float norm = (float)this.trkFaceFXTimeline.Value / 1000f;
            OnFaceFXScrubbed?.Invoke(norm);
        }

        private void btnFaceFXAudioToggle_Click(object sender, EventArgs e) {
            mFaceFXAudioEnabled = !mFaceFXAudioEnabled;
            ApplyFaceFXAudioUiStyle();
            if (this.lstFaceFXAnims != null) {
                this.lstFaceFXAnims.Invalidate();
            }
            OnFaceFXAudioToggled?.Invoke(mFaceFXAudioEnabled);
        }

        private void trkFaceFXVolume_ValueChanged(object sender, EventArgs e) {
            if (mSuppressFaceFXVolumeEvent) return;
            mFaceFXAudioVolume = this.trkFaceFXVolume.Value;
            this.lblFaceFXVolumeVal.Text = mFaceFXAudioVolume.ToString(CultureInfo.InvariantCulture) + "%";
            OnFaceFXAudioVolumeChanged?.Invoke(mFaceFXAudioVolume);
        }
    }
}
