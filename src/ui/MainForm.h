#pragma once
#include "mycommon.h"
#include "metro/MetroTypes.h"
#include "metro/MetroFileSystem.h"
#include "core/AppSession.h"
#include "core/ExtractionService.h"

#include <unordered_set>

#include "RenderPanel.h"
#include "ImagePanel.h"
#include "SoundPanel.h"
#include "LocalizationPanel.h"
#include "TextPreviewPanel.h"
#include "DlgModelInfo.h"
#include "DlgExportProgress.h"
#include "tools/DlgLocalizationEditor.h"

class MetroConfigsDatabase;

namespace MetroEX {
    using FileType = mex::MetroAssetType;
    using FileExtractionCtx = mex::ExtractionOptions;

    enum class PanelType {
        Welcome,
        Texture,
        Model,
        Sound,
        Localization,
        Text
    };

    class WaveOutAudioEngine;
    ref class McpHostBridge;

    using namespace System;
    using namespace System::ComponentModel;
    using namespace System::Collections;
    using namespace System::Windows::Forms;
    using namespace System::Data;
    using namespace System::Drawing;

    public ref class MainForm : public System::Windows::Forms::Form {
    public:
        MainForm() {
            mImageHost = nullptr;
            mImageTopBar = nullptr;
            mImagePanel = nullptr;
            mBtnImgChRgba = nullptr;
            mBtnImgChRgb = nullptr;
            mBtnImgChR = nullptr;
            mBtnImgChG = nullptr;
            mBtnImgChB = nullptr;
            mBtnImgChA = nullptr;
            mBtnImgAlpha = nullptr;
            mImgAlphaEnabled = true;
            mCmbImgMip = nullptr;
            mBtnImgFit = nullptr;
            mBtnImg100 = nullptr;
            mBtnImgSurfAlbedo = nullptr;
            mBtnImgSurfBump = nullptr;
            mBtnImgSurfDetail = nullptr;
            mImgSurfAlbedoPath = String::Empty;
            mImgSurfBumpPath = String::Empty;
            mImgSurfDetailPath = String::Empty;
            mUpdatingImgHud = false;
            mViewportHost = nullptr;
            mViewportTopBar = nullptr;
            mViewportPrecisionBar = nullptr;
            mViewportAlphaFxBar = nullptr;
            mViewportHintBar = nullptr;
            mRenderPanel = nullptr;
            mSoundPanel = nullptr;
            mLocalizationPanel = nullptr;
            mDlgLocalizationEditor = nullptr;
            mCurrentLocFileName = String::Empty;
            mTextPreviewPanel = nullptr;
            mSelectedSubFileOffset = kInvalidValue;
            mSelectedSubFileLength = kInvalidValue;
            mSelectedSubFileName = String::Empty;
            mWelcomePanel = nullptr;
            mWelcomeCreditsCard = nullptr;
            mWelcomeEmptyRibbon = nullptr;
            mWelcomeEmptyCard = nullptr;
            mWelcomeRecentPanel = nullptr;
            mDashboardCard = nullptr;
            mDashStatusPill = nullptr;
            mDashTexDbBadge = nullptr;
            mDashGameTitle = nullptr;
            mDashSourcePath = nullptr;
            mDashStatFiles = nullptr;
            mDashStatFolders = nullptr;
            mDashStatVfx = nullptr;
            mDashStatConfigs = nullptr;
            mBtnVpFocus = nullptr;
            mBtnVpCameraMenu = nullptr;
            mBtnVpShadingMenu = nullptr;
            mBtnVpOverlaysMenu = nullptr;
            mBtnVpRigMenu = nullptr;
            mBtnVpAttach = nullptr;
            mBtnVpAutoAttach = nullptr;
            mBtnVpHudProps = nullptr;
            mBtnVpAlphaFxToggle = nullptr;
            mBtnVpPrecisionToggle = nullptr;
            mCtxVpCamera = nullptr;
            mMiCamReset = nullptr;
            mMiCamIso = nullptr;
            mMiCamFront = nullptr;
            mMiCamBack = nullptr;
            mMiCamLeft = nullptr;
            mMiCamRight = nullptr;
            mMiCamTop = nullptr;
            mMiCamBottom = nullptr;
            mMiCamPersp = nullptr;
            mMiCamOrtho = nullptr;
            mCtxVpShading = nullptr;
            mMiShadePbr = nullptr;
            mMiShadeUnlit = nullptr;
            mMiShadeNormals = nullptr;
            mMiShadeClay = nullptr;
            mMiShadeUv = nullptr;
            mMiShadeFxShaders = nullptr;
            mMiShadeEmissiveGlow = nullptr;
            mMiShadeAlphaA2C = nullptr;
            mMiShadeAaMenu = nullptr;
            mMiShadeAaOff = nullptr;
            mMiShadeAa2x = nullptr;
            mMiShadeAa4x = nullptr;
            mMiShadeAa8x = nullptr;
            mMiShadeAlphaFxPanel = nullptr;
            mBtnVpFxToggle = nullptr;
            mCmbVpAlphaMode = nullptr;
            mLblVpAlphaCut = nullptr;
            mTrkVpAlphaCut = nullptr;
            mLblVpAlphaOp = nullptr;
            mTrkVpAlphaOp = nullptr;
            mLblVpAlphaSmooth = nullptr;
            mTrkVpAlphaSmooth = nullptr;
            mLblVpAlphaAngle = nullptr;
            mTrkVpAlphaAngle = nullptr;
            mBtnVpA2CToggle = nullptr;
            mBtnVpAaCycle = nullptr;
            mBtnVpAlphaReset = nullptr;
            mCtxVpOverlays = nullptr;
            mMiOvGrid = nullptr;
            mMiOvWireframe = nullptr;
            mMiOvCollision = nullptr;
            mMiOvBones = nullptr;
            mMiOvBoneNames = nullptr;
            mCtxVpRig = nullptr;
            mMiRigRaw = nullptr;
            mMiRigLockFull = nullptr;
            mMiRigLockPos = nullptr;
            mMiRigXForm = nullptr;
            mAutoAttachHud = true;
            mEnableHudGadgetProps = true;
            mAutoAttachWeaponMagazines = true;
            mHideReloadChamberShells = true;
            mBreakMutantArmorOnHit = true;
            mAttachedWasAutoHud = false;
            mAutoSwitchedToTexturesTab = false;
            mActiveWeaponAttachKey = new CharString();
            mActiveWeaponAttachOnPrimary = false;
            mActiveWeaponAttachIds = new MyArray<CharString>();
            mAutoRecommendedAttachIds = new MyArray<CharString>();
            mActiveCharModuleKey = new CharString();
            mActiveCharModuleIds = new MyArray<CharString>();
            mAutoCharModuleIds = new MyArray<CharString>();
            mLastGasmaskVariantByChar = gcnew System::Collections::Generic::Dictionary<String^, String^>(System::StringComparer::OrdinalIgnoreCase);
            mSelectedHudGrenadeId = new CharString("hud_grenade_low");
            mLblVpModelWarning = nullptr;
            mLastModelLoadWarning = String::Empty;
            mLblWelcomeHeaderStrip = nullptr;
            mLblWelcomeTitle = nullptr;
            mLblWelcomeSub = nullptr;
            mBtnWelcomeOpenGame = nullptr;
            mBtnWelcomeOpenVfx = nullptr;
            mLblDashTileFilesCap = nullptr;
            mLblDashTileFoldersCap = nullptr;
            mLblDashTileVfxCap = nullptr;
            mLblDashTileConfigsCap = nullptr;
            mLblDashQuickHdr = nullptr;
            mBtnDashQuickModels = nullptr;
            mBtnDashQuickTextures = nullptr;
            mBtnDashQuickSounds = nullptr;
            mBtnDashQuickLocs = nullptr;
            mLblDashTip = nullptr;
            mBtnDashSwitchGame = nullptr;
            mBtnDashSwitchVfx = nullptr;
            mBtnDashClearFilter = nullptr;
            mLblHudGrpFace = nullptr;
            mLblImgGrpCh = nullptr;
            mLblImgGrpView = nullptr;
            mLblImgGrpSurf = nullptr;
            mLblVpStepTitle = nullptr;
            mLblVpYawTitle = nullptr;
            mLblVpPitchTitle = nullptr;
            mLblVpHint = nullptr;
            mBtnVpFace = nullptr;
            mCmbVpFacePreset = nullptr;
            mBtnVpFaceBox = nullptr;
            mBtnStep01 = nullptr;
            mBtnStep1 = nullptr;
            mBtnStep5 = nullptr;
            mBtnStep15 = nullptr;
            mBtnYawMinus = nullptr;
            mBtnYawPlus = nullptr;
            mBtnPitchPlus = nullptr;
            mBtnPitchMinus = nullptr;
            mBtnPitchZero = nullptr;
            mUpdatingVpHud = false;
            mLblVpCameraInfo = nullptr;
            mSelectedBonePeakStepM = 0.0f;
            mCurrentFaceFXLang = String::Empty;
            mLastFaceFXUiKey = String::Empty;
            mFaceFXAudioEngine = nullptr;
            mFaceFXAudioEnabled = true;
            mFaceFXAudioVolume = 85;
            mFaceFXAudioLoaded = false;
            mFaceFXAudioPath = String::Empty;
            mFaceFXVoicedCount = 0;
            mLastFaceFXSyncTime = 0.0f;
            mActiveAttachDialog = nullptr;
            mLastAppliedUiScalePct = 100;
            mVpLeftFlow = nullptr;
            mLastDisabledTipCtrl = nullptr;
            mHintKeyFont = nullptr;
            mHintLabelFont = nullptr;
            mHintCamFont = nullptr;
            mLastHintScaleBucket = -1;
            mImageInfoPanel = nullptr;
            mModelInfoPanel = nullptr;
            mInspectorEmptyLabel = nullptr;
            mLogConsolePanel = nullptr;
            mDlgModelInfo = nullptr;
            mMcpPreviewDialog = nullptr;
            mBtnExplorerCollapseAll = nullptr;
            mBtnExplorerDeep = nullptr;
            mBtnExplorerExportFiltered = nullptr;
            mFilteredFiles = new MyArray<MyHandle>();
            mModelMotionSelMask = new MyArray<bool>();
            mTypeFilteredVisibleFolders = new std::unordered_set<MyHandle>();
            mActiveLazyTypeFilter = String::Empty;
            mSuppressTreeAfterSelect = false;
            mToolTip = nullptr;
            mIsDeepCollapsing = false;
            mContextMenuNode = nullptr;

            mExtractionCtx = new FileExtractionCtx();
            mOriginalRootNode = nullptr;
            mActivePanel = PanelType::Welcome;
            mSelectedFileHandle = kInvalidHandle;
            mSelectedFilePath = String::Empty;

            mMcpBridge = nullptr;
            mMcpHttpServer = nullptr;
            mHasMcpOverride = false;
            mMcpOverrideEnabled = true;
            mMcpPortOverride = 0;
            mStartupGamePath = nullptr;
            mStartupVfxPath = nullptr;

            InitializeComponent();
            SetupStudioLayout();

            this->filterableTreeView->TreeView->ImageList = this->imageListMain;
            this->filterableTreeView->TreeView->NodeMouseClick += (gcnew TreeNodeMouseClickEventHandler(this, &MainForm::filterableTreeView_NodeMouseClick));
            this->filterableTreeView->TreeView->BeforeExpand += (gcnew TreeViewCancelEventHandler(this, &MainForm::filterableTreeView_BeforeExpand));
            this->filterableTreeView->TreeView->AfterCollapse += (gcnew TreeViewEventHandler(this, &MainForm::filterableTreeView_AfterCollapse));
            this->filterableTreeView->TreeView->AfterExpand += (gcnew TreeViewEventHandler(this, &MainForm::filterableTreeView_AfterExpand));
            this->filterableTreeView->TreeView->AfterSelect += (gcnew TreeViewEventHandler(this, &MainForm::filterableTreeView_AfterSelect));
            this->filterableTreeView->CustomFilterRequested += (gcnew System::Action<String^>(this, &MainForm::filterableTreeView_CustomFilterRequested));
        }

    protected:
        ~MainForm() {
            StopMcpServer();
            MySafeDelete(mExtractionCtx);
            MySafeDelete(mFilteredFiles);
            MySafeDelete(mModelMotionSelMask);
            MySafeDelete(mTypeFilteredVisibleFolders);
            MySafeDelete(mActiveWeaponAttachKey);
            MySafeDelete(mActiveWeaponAttachIds);
            MySafeDelete(mAutoRecommendedAttachIds);
            MySafeDelete(mActiveCharModuleKey);
            MySafeDelete(mActiveCharModuleIds);
            MySafeDelete(mAutoCharModuleIds);
            MySafeDelete(mSelectedHudGrenadeId);
            this->ShutdownFaceFXAudio();
            if (mHintKeyFont) { delete mHintKeyFont; mHintKeyFont = nullptr; }
            if (mHintLabelFont) { delete mHintLabelFont; mHintLabelFont = nullptr; }
            if (mHintCamFont) { delete mHintCamFont; mHintCamFont = nullptr; }
            if (components) {
                delete components;
            }
        }

    private:
        // View panels
        System::Windows::Forms::Panel^      mImageHost;
        System::Windows::Forms::Panel^      mImageTopBar;
        MetroEX::ImagePanel^                mImagePanel;
        System::Windows::Forms::Button^     mBtnImgChRgba;
        System::Windows::Forms::Button^     mBtnImgChRgb;
        System::Windows::Forms::Button^     mBtnImgChR;
        System::Windows::Forms::Button^     mBtnImgChG;
        System::Windows::Forms::Button^     mBtnImgChB;
        System::Windows::Forms::Button^     mBtnImgChA;
        System::Windows::Forms::Button^     mBtnImgAlpha;
        bool                                mImgAlphaEnabled;
        MetroEXControls::DarkComboBox^      mCmbImgMip;
        System::Windows::Forms::Button^     mBtnImgFit;
        System::Windows::Forms::Button^     mBtnImg100;
        System::Windows::Forms::Button^     mBtnImgSurfAlbedo;
        System::Windows::Forms::Button^     mBtnImgSurfBump;
        System::Windows::Forms::Button^     mBtnImgSurfDetail;
        String^                             mImgSurfAlbedoPath;
        String^                             mImgSurfBumpPath;
        String^                             mImgSurfDetailPath;
        bool                                mUpdatingImgHud;
        System::Windows::Forms::Panel^      mViewportHost;
        System::Windows::Forms::Panel^      mViewportTopBar;
        System::Windows::Forms::FlowLayoutPanel^ mVpLeftFlow;
        System::Windows::Forms::Control^    mLastDisabledTipCtrl;
        System::Drawing::Font^              mHintKeyFont;
        System::Drawing::Font^              mHintLabelFont;
        System::Drawing::Font^              mHintCamFont;
        int                                 mLastHintScaleBucket;
        System::Windows::Forms::Panel^      mViewportPrecisionBar;
        System::Windows::Forms::Panel^      mViewportAlphaFxBar;
        System::Windows::Forms::Panel^      mViewportHintBar;
        MetroEX::RenderPanel^               mRenderPanel;
        MetroEX::SoundPanel^                mSoundPanel;
        MetroEX::LocalizationPanel^         mLocalizationPanel;
        MetroEX::DlgLocalizationEditor^     mDlgLocalizationEditor;
        String^                             mCurrentLocFileName;
        MetroEX::TextPreviewPanel^          mTextPreviewPanel;
        size_t                              mSelectedSubFileOffset;
        size_t                              mSelectedSubFileLength;
        String^                             mSelectedSubFileName;
        System::Windows::Forms::Panel^      mWelcomePanel;
        // Welcome / Dynamic Archive Dashboard controls
        System::Windows::Forms::Panel^      mWelcomeCreditsCard;
        System::Windows::Forms::Panel^      mWelcomeEmptyRibbon;
        System::Windows::Forms::Panel^      mWelcomeEmptyCard;
        System::Windows::Forms::Panel^      mWelcomeRecentPanel;
        System::Windows::Forms::Panel^      mDashboardCard;
        System::Windows::Forms::Panel^      mDashRibbon;
        System::Windows::Forms::Panel^      mDashRadioPanel;
        System::Windows::Forms::Label^      mDashStatusPill;
        System::Windows::Forms::Label^      mDashTexDbBadge;
        System::Windows::Forms::Label^      mDashGameTitle;
        System::Windows::Forms::Label^      mDashSourcePath;
        System::Windows::Forms::Label^      mDashStatFiles;
        System::Windows::Forms::Label^      mDashStatFolders;
        System::Windows::Forms::Label^      mDashStatVfx;
        System::Windows::Forms::Label^      mDashStatConfigs;
        // 3D Viewport HUD controls (clean 8-item tactical context bar + dropdowns + precision drawer toggle)
        System::Windows::Forms::Button^             mBtnVpFocus;
        System::Windows::Forms::Button^             mBtnVpCameraMenu;
        System::Windows::Forms::Button^             mBtnVpShadingMenu;
        System::Windows::Forms::Button^             mBtnVpOverlaysMenu;
        System::Windows::Forms::Button^             mBtnVpRigMenu;
        System::Windows::Forms::Button^             mBtnVpAttach;
        System::Windows::Forms::Button^             mBtnVpAutoAttach;
        System::Windows::Forms::Button^             mBtnVpHudProps;
        System::Windows::Forms::Button^             mBtnVpAlphaFxToggle;
        System::Windows::Forms::Button^             mBtnVpPrecisionToggle;
        System::Windows::Forms::ContextMenuStrip^   mCtxVpCamera;
        System::Windows::Forms::ToolStripMenuItem^  mMiCamReset;
        System::Windows::Forms::ToolStripMenuItem^  mMiCamIso;
        System::Windows::Forms::ToolStripMenuItem^  mMiCamFront;
        System::Windows::Forms::ToolStripMenuItem^  mMiCamBack;
        System::Windows::Forms::ToolStripMenuItem^  mMiCamLeft;
        System::Windows::Forms::ToolStripMenuItem^  mMiCamRight;
        System::Windows::Forms::ToolStripMenuItem^  mMiCamTop;
        System::Windows::Forms::ToolStripMenuItem^  mMiCamBottom;
        System::Windows::Forms::ToolStripMenuItem^  mMiCamPersp;
        System::Windows::Forms::ToolStripMenuItem^  mMiCamOrtho;
        System::Windows::Forms::ContextMenuStrip^   mCtxVpShading;
        System::Windows::Forms::ToolStripMenuItem^  mMiShadePbr;
        System::Windows::Forms::ToolStripMenuItem^  mMiShadeUnlit;
        System::Windows::Forms::ToolStripMenuItem^  mMiShadeNormals;
        System::Windows::Forms::ToolStripMenuItem^  mMiShadeClay;
        System::Windows::Forms::ToolStripMenuItem^  mMiShadeUv;
        System::Windows::Forms::ToolStripMenuItem^  mMiShadeFxShaders;
        System::Windows::Forms::ToolStripMenuItem^  mMiShadeEmissiveGlow;
        System::Windows::Forms::ToolStripMenuItem^  mMiShadeAlphaA2C;
        System::Windows::Forms::ToolStripMenuItem^  mMiShadeAaMenu;
        System::Windows::Forms::ToolStripMenuItem^  mMiShadeAaOff;
        System::Windows::Forms::ToolStripMenuItem^  mMiShadeAa2x;
        System::Windows::Forms::ToolStripMenuItem^  mMiShadeAa4x;
        System::Windows::Forms::ToolStripMenuItem^  mMiShadeAa8x;
        System::Windows::Forms::ToolStripMenuItem^  mMiShadeAlphaFxPanel;
        // Collapsible 3D Viewport Alpha / FX / AA Studio bar controls
        System::Windows::Forms::Button^             mBtnVpFxToggle;
        MetroEXControls::DarkComboBox^              mCmbVpAlphaMode;
        System::Windows::Forms::Label^              mLblVpAlphaCut;
        MetroEXControls::DarkSlider^                mTrkVpAlphaCut;
        System::Windows::Forms::Label^              mLblVpAlphaOp;
        MetroEXControls::DarkSlider^                mTrkVpAlphaOp;
        System::Windows::Forms::Label^              mLblVpAlphaSmooth;
        MetroEXControls::DarkSlider^                mTrkVpAlphaSmooth;
        System::Windows::Forms::Label^              mLblVpAlphaAngle;
        MetroEXControls::DarkSlider^                mTrkVpAlphaAngle;
        System::Windows::Forms::Button^             mBtnVpA2CToggle;
        System::Windows::Forms::Button^             mBtnVpAaCycle;
        System::Windows::Forms::Button^             mBtnVpAlphaReset;
        System::Windows::Forms::ContextMenuStrip^   mCtxVpOverlays;
        System::Windows::Forms::ToolStripMenuItem^  mMiOvGrid;
        System::Windows::Forms::ToolStripMenuItem^  mMiOvWireframe;
        System::Windows::Forms::ToolStripMenuItem^  mMiOvCollision;
        System::Windows::Forms::ToolStripMenuItem^  mMiOvBones;
        System::Windows::Forms::ToolStripMenuItem^  mMiOvBoneNames;
        System::Windows::Forms::ContextMenuStrip^   mCtxVpRig;
        System::Windows::Forms::ToolStripMenuItem^  mMiRigRaw;
        System::Windows::Forms::ToolStripMenuItem^  mMiRigLockFull;
        System::Windows::Forms::ToolStripMenuItem^  mMiRigLockPos;
        System::Windows::Forms::ToolStripMenuItem^  mMiRigXForm;
        bool                                mAutoAttachHud;
        bool                                mEnableHudGadgetProps;
        bool                                mAutoAttachWeaponMagazines;
        bool                                mHideReloadChamberShells;
        bool                                mBreakMutantArmorOnHit;
        bool                                mAttachedWasAutoHud;
        bool                                mAutoSwitchedToTexturesTab;
        CharString*                         mActiveWeaponAttachKey;
        bool                                mActiveWeaponAttachOnPrimary;
        MyArray<CharString>*                mActiveWeaponAttachIds;
        MyArray<CharString>*                mAutoRecommendedAttachIds;
        CharString*                         mActiveCharModuleKey;
        MyArray<CharString>*                mActiveCharModuleIds;
        MyArray<CharString>*                mAutoCharModuleIds;
        System::Collections::Generic::Dictionary<String^, String^>^ mLastGasmaskVariantByChar;
        CharString*                         mSelectedHudGrenadeId;
        System::Windows::Forms::Label^      mLblVpModelWarning;
        String^                             mLastModelLoadWarning;
        // Localizable Welcome / Dashboard / Viewport labels & buttons
        System::Windows::Forms::Label^      mLblWelcomeHeaderStrip;
        System::Windows::Forms::Label^      mLblWelcomeTitle;
        System::Windows::Forms::Label^      mLblWelcomeSub;
        System::Windows::Forms::Button^     mBtnWelcomeOpenGame;
        System::Windows::Forms::Button^     mBtnWelcomeOpenVfx;
        System::Windows::Forms::Label^      mLblDashTileFilesCap;
        System::Windows::Forms::Label^      mLblDashTileFoldersCap;
        System::Windows::Forms::Label^      mLblDashTileVfxCap;
        System::Windows::Forms::Label^      mLblDashTileConfigsCap;
        System::Windows::Forms::Label^      mLblDashQuickHdr;
        System::Windows::Forms::Button^     mBtnDashQuickModels;
        System::Windows::Forms::Button^     mBtnDashQuickTextures;
        System::Windows::Forms::Button^     mBtnDashQuickSounds;
        System::Windows::Forms::Button^     mBtnDashQuickLocs;
        System::Windows::Forms::Label^      mLblDashTip;
        System::Windows::Forms::Button^     mBtnDashSwitchGame;
        System::Windows::Forms::Button^     mBtnDashSwitchVfx;
        System::Windows::Forms::Button^     mBtnDashClearFilter;
        System::Windows::Forms::Label^      mLblHudGrpFace;
        System::Windows::Forms::Label^      mLblImgGrpCh;
        System::Windows::Forms::Label^      mLblImgGrpView;
        System::Windows::Forms::Label^      mLblImgGrpSurf;
        System::Windows::Forms::Label^      mLblVpStepTitle;
        System::Windows::Forms::Label^      mLblVpYawTitle;
        System::Windows::Forms::Label^      mLblVpPitchTitle;
        System::Windows::Forms::Label^      mLblVpHint;
        // 3D Viewport Precision / Face strip controls
        System::Windows::Forms::Button^     mBtnVpFace;
        MetroEXControls::DarkComboBox^      mCmbVpFacePreset;
        System::Windows::Forms::Button^     mBtnVpFaceBox;
        System::Windows::Forms::Button^     mBtnStep01;
        System::Windows::Forms::Button^     mBtnStep1;
        System::Windows::Forms::Button^     mBtnStep5;
        System::Windows::Forms::Button^     mBtnStep15;
        System::Windows::Forms::Button^     mBtnYawMinus;
        System::Windows::Forms::Button^     mBtnYawPlus;
        System::Windows::Forms::Button^     mBtnPitchPlus;
        System::Windows::Forms::Button^     mBtnPitchMinus;
        System::Windows::Forms::Button^     mBtnPitchZero;
        bool                                mUpdatingVpHud;
        System::Windows::Forms::Label^      mLblVpCameraInfo;
        float                               mSelectedBonePeakStepM;
        String^                             mCurrentFaceFXLang;
        String^                             mLastFaceFXUiKey;
        WaveOutAudioEngine*                 mFaceFXAudioEngine;
        bool                                mFaceFXAudioEnabled;
        int                                 mFaceFXAudioVolume;
        bool                                mFaceFXAudioLoaded;
        String^                             mFaceFXAudioPath;
        int                                 mFaceFXVoicedCount;
        float                               mLastFaceFXSyncTime;
        System::Windows::Forms::Form^       mActiveAttachDialog;
        int                                 mLastAppliedUiScalePct;
        // Info panels
        MetroEXControls::ImageInfoPanel^    mImageInfoPanel;
        MetroEXControls::ModelInfoPanel^    mModelInfoPanel;
        System::Windows::Forms::Label^      mInspectorEmptyLabel;
        // Studio Console
        MetroEXControls::LogConsolePanel^   mLogConsolePanel;
        // Dialogs
        MetroEX::DlgModelInfo^              mDlgModelInfo;
        System::Windows::Forms::Form^       mMcpPreviewDialog;
        // Explorer header controls & recursive collapse state
        System::Windows::Forms::Button^     mBtnExplorerCollapseAll;
        System::Windows::Forms::Button^     mBtnExplorerDeep;
        System::Windows::Forms::Button^     mBtnExplorerExportFiltered;
        MyArray<MyHandle>*                  mFilteredFiles;
        MyArray<bool>*                      mModelMotionSelMask;
        std::unordered_set<MyHandle>*       mTypeFilteredVisibleFolders;
        String^                             mActiveLazyTypeFilter;
        bool                                mSuppressTreeAfterSelect;
        System::Windows::Forms::ToolTip^    mToolTip;
        bool                                mIsDeepCollapsing;
        TreeNode^                           mContextMenuNode;

        // Extraction state
        FileExtractionCtx*                  mExtractionCtx;

        TreeNode^                           mOriginalRootNode;
        PanelType                           mActivePanel;
        MyHandle                            mSelectedFileHandle;
        String^                             mSelectedFilePath;

        // Embedded MCP Server
        McpHostBridge^                      mMcpBridge;
        MetroEXMcp::McpHttpServer^          mMcpHttpServer;
        bool                                mHasMcpOverride;
        bool                                mMcpOverrideEnabled;
        int                                 mMcpPortOverride;
        String^                             mStartupGamePath;
        String^                             mStartupVfxPath;

    private:
        // Designer / Studio layout controls
        System::Windows::Forms::StatusStrip^            statusStrip1;
        System::Windows::Forms::SplitContainer^         splitContainer1;
        System::Windows::Forms::SplitContainer^         splitRight;
        System::Windows::Forms::SplitContainer^         splitCenter;
        System::Windows::Forms::Panel^                  pnlExplorerHeader;
        System::Windows::Forms::Label^                  lblExplorerHeader;
        System::Windows::Forms::Panel^                  pnlInspectorHeader;
        System::Windows::Forms::Label^                  lblInspectorHeader;

        System::Windows::Forms::ImageList^              imageListMain;
        System::Windows::Forms::ToolStripStatusLabel^   statusLabel1;
        System::Windows::Forms::ToolStripStatusLabel^   statusLabel2;
        System::Windows::Forms::ToolStripStatusLabel^   statusLabel3;
        System::Windows::Forms::ToolStripStatusLabel^   statusLabel4;
        System::Windows::Forms::ToolStripStatusLabel^   statusLabelGame;
        System::Windows::Forms::ToolStripStatusLabel^   statusMcpBadge;
        System::Windows::Forms::ContextMenuStrip^       ctxMenuExportTexture;
        System::Windows::Forms::ContextMenuStrip^       ctxMenuExportModel;
        System::Windows::Forms::ContextMenuStrip^       ctxMenuExportSound;
        System::Windows::Forms::ContextMenuStrip^       ctxMenuExportRaw;
        System::Windows::Forms::ContextMenuStrip^       ctxMenuExportFolder;
        System::Windows::Forms::ToolStripMenuItem^      saveAsDDSToolStripMenuItem;
        System::Windows::Forms::ToolStripMenuItem^      saveAsLegacyDDSToolStripMenuItem;
        System::Windows::Forms::ToolStripMenuItem^      saveAsTGAToolStripMenuItem;
        System::Windows::Forms::ToolStripMenuItem^      saveAsPNGToolStripMenuItem;
        System::Windows::Forms::ToolStripMenuItem^      extractFileToolStripMenuItem;
        System::Windows::Forms::ToolStripMenuItem^      saveAsOBJToolStripMenuItem;
        System::Windows::Forms::ToolStripMenuItem^      saveAsFBXToolStripMenuItem;
        System::Windows::Forms::ToolStripSeparator^     sepExportViewportScene;
        System::Windows::Forms::ToolStripMenuItem^      exportViewportSceneToolStripMenuItem;
        System::Windows::Forms::ToolStripMenuItem^      saveAsOGGToolStripMenuItem;
        System::Windows::Forms::ToolStripMenuItem^      saveAsWAVToolStripMenuItem;
        System::Windows::Forms::ToolStripMenuItem^      extractFolderToolStripMenuItem;
        System::Windows::Forms::ToolStripMenuItem^      extractFolderWithConversionToolStripMenuItem;
        System::Windows::Forms::ToolStripSeparator^     toolStripSeparatorFolderCollapse;
        System::Windows::Forms::ToolStripMenuItem^      collapseSubfoldersToolStripMenuItem;
        System::Windows::Forms::ToolStripMenuItem^      expandSubfoldersToolStripMenuItem;

        System::Windows::Forms::ToolStrip^              toolStrip1;
        System::Windows::Forms::ToolStripButton^        toolBtnAbout;
        System::Windows::Forms::ToolStripSeparator^     toolStripSeparator1;

        System::Windows::Forms::ContextMenuStrip^       ctxMenuExportBin;
        System::Windows::Forms::ToolStripMenuItem^      extractBinRootToolStripMenuItem;
        System::Windows::Forms::ToolStripMenuItem^      extractBinChunkToolStripMenuItem;
        System::Windows::Forms::Panel^                  pnlViewers;
        System::Windows::Forms::Panel^                  pnlMetaProps;

        System::Windows::Forms::ToolStripButton^        toolBtnTexturesDatabase;
        System::Windows::Forms::ContextMenuStrip^       ctxMenuExportLocalization;
        System::Windows::Forms::ToolStripMenuItem^      saveAsExcel2003XMLToolStripMenuItem;
        MetroEXControls::FilterableTreeView^            filterableTreeView;
        System::Windows::Forms::ToolStripDropDownButton^ toolStripSplitButton1;
        System::Windows::Forms::ToolStripMenuItem^      texturesConverterToolStripMenuItem;
        System::Windows::Forms::ToolStripMenuItem^      archiveToolToolStripMenuItem;
        System::Windows::Forms::ToolStripMenuItem^      localizationEditorToolStripMenuItem;
        System::Windows::Forms::ToolStripMenuItem^      localizationConversionToolStripMenuItem;
        System::Windows::Forms::ToolStripSeparator^     toolStripSeparator5;
        System::Windows::Forms::ToolStripSeparator^     toolStripSeparatorLegacyMotions;
        System::Windows::Forms::ToolStripMenuItem^      repairLegacyMotionsToolStripMenuItem;
        System::Windows::Forms::ToolStripMenuItem^      usePatchedMotionsToolStripMenuItem;
        System::Windows::Forms::ToolStripButton^        toolBtnSettings;
        System::Windows::Forms::ToolStripDropDownButton^ toolBtnFileOpen;
        System::Windows::Forms::ToolStripMenuItem^      openSingleVFXArchiveToolStripMenuItem;
        System::Windows::Forms::ToolStripMenuItem^      openGameFolderToolStripMenuItem;
        System::Windows::Forms::ToolStripSeparator^     toolStripSeparator8;
        System::Windows::Forms::ToolStripSeparator^     toolStripSeparator9;
        System::Windows::Forms::ToolStripMenuItem^      saveSurfaceSetToolStripMenuItem;

        // Studio toolbar additions
        System::Windows::Forms::ToolStripButton^        toolBtnToggleConsole;
        System::Windows::Forms::ToolStripDropDownButton^ toolBtnLanguage;
        System::Windows::Forms::ToolStripMenuItem^      langEnglishMenuItem;
        System::Windows::Forms::ToolStripMenuItem^      langRussianMenuItem;

        System::ComponentModel::IContainer^             components;

    private:
        void InitializeComponent(void)
        {
            this->components = (gcnew System::ComponentModel::Container());
            System::ComponentModel::ComponentResourceManager^ resources = (gcnew System::ComponentModel::ComponentResourceManager(MainForm::typeid));
            this->statusStrip1 = (gcnew System::Windows::Forms::StatusStrip());
            this->statusLabel1 = (gcnew System::Windows::Forms::ToolStripStatusLabel());
            this->statusLabel2 = (gcnew System::Windows::Forms::ToolStripStatusLabel());
            this->statusLabel3 = (gcnew System::Windows::Forms::ToolStripStatusLabel());
            this->statusLabel4 = (gcnew System::Windows::Forms::ToolStripStatusLabel());
            this->statusLabelGame = (gcnew System::Windows::Forms::ToolStripStatusLabel());
            this->statusMcpBadge = (gcnew System::Windows::Forms::ToolStripStatusLabel());
            this->splitContainer1 = (gcnew System::Windows::Forms::SplitContainer());
            this->splitRight = (gcnew System::Windows::Forms::SplitContainer());
            this->splitCenter = (gcnew System::Windows::Forms::SplitContainer());
            this->pnlExplorerHeader = (gcnew System::Windows::Forms::Panel());
            this->lblExplorerHeader = (gcnew System::Windows::Forms::Label());
            this->pnlInspectorHeader = (gcnew System::Windows::Forms::Panel());
            this->lblInspectorHeader = (gcnew System::Windows::Forms::Label());
            this->filterableTreeView = (gcnew MetroEXControls::FilterableTreeView());
            this->pnlViewers = (gcnew System::Windows::Forms::Panel());
            this->pnlMetaProps = (gcnew System::Windows::Forms::Panel());
            this->imageListMain = MetroEXControls::MetroIcons::CreateExplorerImageList();
            this->ctxMenuExportTexture = (gcnew System::Windows::Forms::ContextMenuStrip(this->components));
            this->saveAsDDSToolStripMenuItem = (gcnew System::Windows::Forms::ToolStripMenuItem());
            this->saveAsLegacyDDSToolStripMenuItem = (gcnew System::Windows::Forms::ToolStripMenuItem());
            this->saveAsTGAToolStripMenuItem = (gcnew System::Windows::Forms::ToolStripMenuItem());
            this->saveAsPNGToolStripMenuItem = (gcnew System::Windows::Forms::ToolStripMenuItem());
            this->ctxMenuExportModel = (gcnew System::Windows::Forms::ContextMenuStrip(this->components));
            this->saveAsOBJToolStripMenuItem = (gcnew System::Windows::Forms::ToolStripMenuItem());
            this->saveAsFBXToolStripMenuItem = (gcnew System::Windows::Forms::ToolStripMenuItem());
            this->sepExportViewportScene = (gcnew System::Windows::Forms::ToolStripSeparator());
            this->exportViewportSceneToolStripMenuItem = (gcnew System::Windows::Forms::ToolStripMenuItem());
            this->ctxMenuExportSound = (gcnew System::Windows::Forms::ContextMenuStrip(this->components));
            this->saveAsOGGToolStripMenuItem = (gcnew System::Windows::Forms::ToolStripMenuItem());
            this->saveAsWAVToolStripMenuItem = (gcnew System::Windows::Forms::ToolStripMenuItem());
            this->ctxMenuExportRaw = (gcnew System::Windows::Forms::ContextMenuStrip(this->components));
            this->extractFileToolStripMenuItem = (gcnew System::Windows::Forms::ToolStripMenuItem());
            this->ctxMenuExportFolder = (gcnew System::Windows::Forms::ContextMenuStrip(this->components));
            this->extractFolderToolStripMenuItem = (gcnew System::Windows::Forms::ToolStripMenuItem());
            this->extractFolderWithConversionToolStripMenuItem = (gcnew System::Windows::Forms::ToolStripMenuItem());
            this->toolStripSeparatorFolderCollapse = (gcnew System::Windows::Forms::ToolStripSeparator());
            this->collapseSubfoldersToolStripMenuItem = (gcnew System::Windows::Forms::ToolStripMenuItem());
            this->expandSubfoldersToolStripMenuItem = (gcnew System::Windows::Forms::ToolStripMenuItem());
            this->toolStrip1 = (gcnew System::Windows::Forms::ToolStrip());
            this->toolBtnFileOpen = (gcnew System::Windows::Forms::ToolStripDropDownButton());
            this->openGameFolderToolStripMenuItem = (gcnew System::Windows::Forms::ToolStripMenuItem());
            this->toolStripSeparator8 = (gcnew System::Windows::Forms::ToolStripSeparator());
            this->openSingleVFXArchiveToolStripMenuItem = (gcnew System::Windows::Forms::ToolStripMenuItem());
            this->toolStripSeparator1 = (gcnew System::Windows::Forms::ToolStripSeparator());
            this->toolBtnTexturesDatabase = (gcnew System::Windows::Forms::ToolStripButton());
            this->toolStripSplitButton1 = (gcnew System::Windows::Forms::ToolStripDropDownButton());
            this->texturesConverterToolStripMenuItem = (gcnew System::Windows::Forms::ToolStripMenuItem());
            this->localizationEditorToolStripMenuItem = (gcnew System::Windows::Forms::ToolStripMenuItem());
            this->localizationConversionToolStripMenuItem = (gcnew System::Windows::Forms::ToolStripMenuItem());
            this->toolStripSeparator5 = (gcnew System::Windows::Forms::ToolStripSeparator());
            this->archiveToolToolStripMenuItem = (gcnew System::Windows::Forms::ToolStripMenuItem());
            this->toolStripSeparatorLegacyMotions = (gcnew System::Windows::Forms::ToolStripSeparator());
            this->repairLegacyMotionsToolStripMenuItem = (gcnew System::Windows::Forms::ToolStripMenuItem());
            this->usePatchedMotionsToolStripMenuItem = (gcnew System::Windows::Forms::ToolStripMenuItem());
            this->toolBtnSettings = (gcnew System::Windows::Forms::ToolStripButton());
            this->toolBtnAbout = (gcnew System::Windows::Forms::ToolStripButton());
            this->toolBtnToggleConsole = (gcnew System::Windows::Forms::ToolStripButton());
            this->toolBtnLanguage = (gcnew System::Windows::Forms::ToolStripDropDownButton());
            this->langEnglishMenuItem = (gcnew System::Windows::Forms::ToolStripMenuItem());
            this->langRussianMenuItem = (gcnew System::Windows::Forms::ToolStripMenuItem());
            this->ctxMenuExportBin = (gcnew System::Windows::Forms::ContextMenuStrip(this->components));
            this->extractBinRootToolStripMenuItem = (gcnew System::Windows::Forms::ToolStripMenuItem());
            this->extractBinChunkToolStripMenuItem = (gcnew System::Windows::Forms::ToolStripMenuItem());
            this->ctxMenuExportLocalization = (gcnew System::Windows::Forms::ContextMenuStrip(this->components));
            this->saveAsExcel2003XMLToolStripMenuItem = (gcnew System::Windows::Forms::ToolStripMenuItem());
            this->toolStripSeparator9 = (gcnew System::Windows::Forms::ToolStripSeparator());
            this->saveSurfaceSetToolStripMenuItem = (gcnew System::Windows::Forms::ToolStripMenuItem());

            this->statusStrip1->SuspendLayout();
            (cli::safe_cast<System::ComponentModel::ISupportInitialize^>(this->splitContainer1))->BeginInit();
            (cli::safe_cast<System::ComponentModel::ISupportInitialize^>(this->splitRight))->BeginInit();
            (cli::safe_cast<System::ComponentModel::ISupportInitialize^>(this->splitCenter))->BeginInit();
            this->splitContainer1->Panel1->SuspendLayout();
            this->splitContainer1->Panel2->SuspendLayout();
            this->splitContainer1->SuspendLayout();
            this->splitRight->Panel1->SuspendLayout();
            this->splitRight->Panel2->SuspendLayout();
            this->splitRight->SuspendLayout();
            this->splitCenter->Panel1->SuspendLayout();
            this->splitCenter->Panel2->SuspendLayout();
            this->splitCenter->SuspendLayout();
            this->ctxMenuExportTexture->SuspendLayout();
            this->ctxMenuExportModel->SuspendLayout();
            this->ctxMenuExportSound->SuspendLayout();
            this->ctxMenuExportRaw->SuspendLayout();
            this->ctxMenuExportFolder->SuspendLayout();
            this->toolStrip1->SuspendLayout();
            this->ctxMenuExportBin->SuspendLayout();
            this->ctxMenuExportLocalization->SuspendLayout();
            this->SuspendLayout();

            // statusStrip1
            this->statusStrip1->Items->AddRange(gcnew cli::array< System::Windows::Forms::ToolStripItem^ >(6) {
                this->statusLabel1, this->statusLabel2, this->statusLabel3, this->statusLabel4, this->statusLabelGame, this->statusMcpBadge
            });
            this->statusStrip1->Name = L"statusStrip1";
            this->statusStrip1->SizingGrip = true;
            this->statusStrip1->ShowItemToolTips = true;

            this->statusLabel1->Name = L"statusLabel1";
            this->statusLabel1->Spring = true;
            this->statusLabel1->TextAlign = System::Drawing::ContentAlignment::MiddleLeft;

            this->statusLabel2->Name = L"statusLabel2";
            this->statusLabel2->AutoSize = true;
            this->statusLabel2->Padding = System::Windows::Forms::Padding(8, 0, 8, 0);
            this->statusLabel2->TextAlign = System::Drawing::ContentAlignment::MiddleLeft;

            this->statusLabel3->Name = L"statusLabel3";
            this->statusLabel3->AutoSize = true;
            this->statusLabel3->Padding = System::Windows::Forms::Padding(8, 0, 8, 0);
            this->statusLabel3->TextAlign = System::Drawing::ContentAlignment::MiddleLeft;

            this->statusLabel4->Name = L"statusLabel4";
            this->statusLabel4->AutoSize = true;
            this->statusLabel4->Padding = System::Windows::Forms::Padding(8, 0, 12, 0);
            this->statusLabel4->TextAlign = System::Drawing::ContentAlignment::MiddleLeft;

            this->statusLabelGame->Name = L"statusLabelGame";
            this->statusLabelGame->AutoSize = true;
            this->statusLabelGame->Padding = System::Windows::Forms::Padding(8, 0, 8, 0);
            this->statusLabelGame->Text = L"No archive loaded";
            this->statusLabelGame->ForeColor = MetroEXControls::MetroTheme::AccentPrimary;

            this->statusMcpBadge->Name = L"statusMcpBadge";
            this->statusMcpBadge->AutoSize = true;
            this->statusMcpBadge->Padding = System::Windows::Forms::Padding(8, 0, 8, 0);
            this->statusMcpBadge->Margin = System::Windows::Forms::Padding(4, 1, 6, 1);
            this->statusMcpBadge->Font = (gcnew System::Drawing::Font(L"Segoe UI Semibold", 8.0f));
            this->statusMcpBadge->Text = L"\u25CB MCP OFF";
            this->statusMcpBadge->ForeColor = MetroEXControls::MetroTheme::TextSecondary;
            this->statusMcpBadge->ToolTipText = L"Click to start/stop embedded Streamable HTTP MCP server";
            this->statusMcpBadge->Click += gcnew EventHandler(this, &MainForm::toolBtnMcpStatus_Click);

            // Explorer header
            this->pnlExplorerHeader->Dock = DockStyle::Top;
            this->pnlExplorerHeader->Height = 28;
            this->pnlExplorerHeader->Name = L"pnlExplorerHeader";
            this->pnlExplorerHeader->Tag = L"header";
            this->lblExplorerHeader->AutoSize = true;
            this->lblExplorerHeader->Location = Point(12, 5);
            this->lblExplorerHeader->Name = L"lblExplorerHeader";
            this->lblExplorerHeader->Tag = L"display_sm";
            this->lblExplorerHeader->Text = L"EXPLORER";
            this->pnlExplorerHeader->Controls->Add(this->lblExplorerHeader);

            // Inspector header
            this->pnlInspectorHeader->Dock = DockStyle::Top;
            this->pnlInspectorHeader->Height = 28;
            this->pnlInspectorHeader->Name = L"pnlInspectorHeader";
            this->pnlInspectorHeader->Tag = L"header";
            this->lblInspectorHeader->AutoSize = true;
            this->lblInspectorHeader->Location = Point(12, 5);
            this->lblInspectorHeader->Name = L"lblInspectorHeader";
            this->lblInspectorHeader->Tag = L"display_sm";
            this->lblInspectorHeader->Text = L"INSPECTOR";
            this->pnlInspectorHeader->Controls->Add(this->lblInspectorHeader);

            // filterableTreeView
            this->filterableTreeView->Dock = DockStyle::Fill;
            this->filterableTreeView->FilterPlaceholder = L"Search files...";
            this->filterableTreeView->FilterTimeout = 450;
            this->filterableTreeView->Name = L"filterableTreeView";

            // pnlViewers
            this->pnlViewers->Dock = DockStyle::Fill;
            this->pnlViewers->Name = L"pnlViewers";
            this->pnlViewers->Tag = L"base";

            // pnlMetaProps
            this->pnlMetaProps->Dock = DockStyle::Fill;
            this->pnlMetaProps->Name = L"pnlMetaProps";

            // splitCenter (Top: Viewers, Bottom: LogConsole)
            this->splitCenter->Dock = DockStyle::Fill;
            this->splitCenter->Orientation = Orientation::Horizontal;
            this->splitCenter->SplitterWidth = 4;
            this->splitCenter->FixedPanel = FixedPanel::Panel2;
            this->splitCenter->Name = L"splitCenter";
            this->splitCenter->Panel1->Controls->Add(this->pnlViewers);

            // splitRight (Left: splitCenter, Right: Inspector)
            this->splitRight->Dock = DockStyle::Fill;
            this->splitRight->Orientation = Orientation::Vertical;
            this->splitRight->SplitterWidth = 4;
            this->splitRight->FixedPanel = FixedPanel::Panel2;
            this->splitRight->Name = L"splitRight";
            this->splitRight->Panel1->Controls->Add(this->splitCenter);
            this->splitRight->Panel2->Controls->Add(this->pnlMetaProps);
            this->splitRight->Panel2->Controls->Add(this->pnlInspectorHeader);

            // splitContainer1 (Left: Explorer, Right: splitRight)
            this->splitContainer1->Dock = DockStyle::Fill;
            this->splitContainer1->Orientation = Orientation::Vertical;
            this->splitContainer1->SplitterWidth = 4;
            this->splitContainer1->FixedPanel = FixedPanel::Panel1;
            this->splitContainer1->Name = L"splitContainer1";
            this->splitContainer1->Panel1->Controls->Add(this->filterableTreeView);
            this->splitContainer1->Panel1->Controls->Add(this->pnlExplorerHeader);
            this->splitContainer1->Panel2->Controls->Add(this->splitRight);

            // imageListMain populated procedurally via MetroIcons::CreateExplorerImageList() above

            // Context menus
            this->ctxMenuExportTexture->Items->AddRange(gcnew cli::array< ToolStripItem^ >(6) {
                this->saveAsDDSToolStripMenuItem, this->saveAsLegacyDDSToolStripMenuItem,
                this->saveAsTGAToolStripMenuItem, this->saveAsPNGToolStripMenuItem,
                this->toolStripSeparator9, this->saveSurfaceSetToolStripMenuItem
            });
            this->ctxMenuExportTexture->Name = L"ctxMenuExportTexture";
            this->saveAsDDSToolStripMenuItem->Name = L"saveAsDDSToolStripMenuItem";
            this->saveAsDDSToolStripMenuItem->Text = L"Save as DDS...";
            this->saveAsDDSToolStripMenuItem->Click += gcnew EventHandler(this, &MainForm::saveAsDDSToolStripMenuItem_Click);
            this->saveAsLegacyDDSToolStripMenuItem->Name = L"saveAsLegacyDDSToolStripMenuItem";
            this->saveAsLegacyDDSToolStripMenuItem->Text = L"Save as legacy DDS...";
            this->saveAsLegacyDDSToolStripMenuItem->Click += gcnew EventHandler(this, &MainForm::saveAsLegacyDDSToolStripMenuItem_Click);
            this->saveAsTGAToolStripMenuItem->Name = L"saveAsTGAToolStripMenuItem";
            this->saveAsTGAToolStripMenuItem->Text = L"Save as TGA...";
            this->saveAsTGAToolStripMenuItem->Click += gcnew EventHandler(this, &MainForm::saveAsTGAToolStripMenuItem_Click);
            this->saveAsPNGToolStripMenuItem->Name = L"saveAsPNGToolStripMenuItem";
            this->saveAsPNGToolStripMenuItem->Text = L"Save as PNG...";
            this->saveAsPNGToolStripMenuItem->Click += gcnew EventHandler(this, &MainForm::saveAsPNGToolStripMenuItem_Click);
            this->saveSurfaceSetToolStripMenuItem->Name = L"saveSurfaceSetToolStripMenuItem";
            this->saveSurfaceSetToolStripMenuItem->Text = L"Save surface set...";
            this->saveSurfaceSetToolStripMenuItem->Click += gcnew EventHandler(this, &MainForm::saveSurfaceSetToolStripMenuItem_Click);

            this->ctxMenuExportModel->Items->AddRange(gcnew cli::array< ToolStripItem^ >(4) {
                this->saveAsOBJToolStripMenuItem, this->saveAsFBXToolStripMenuItem,
                this->sepExportViewportScene, this->exportViewportSceneToolStripMenuItem
            });
            this->ctxMenuExportModel->Name = L"ctxMenuExportModel";
            this->saveAsOBJToolStripMenuItem->Name = L"saveAsOBJToolStripMenuItem";
            this->saveAsOBJToolStripMenuItem->Text = L"Save as OBJ...";
            this->saveAsOBJToolStripMenuItem->Click += gcnew EventHandler(this, &MainForm::saveAsOBJToolStripMenuItem_Click);
            this->saveAsFBXToolStripMenuItem->Name = L"saveAsFBXToolStripMenuItem";
            this->saveAsFBXToolStripMenuItem->Text = L"Save as FBX...";
            this->saveAsFBXToolStripMenuItem->Click += gcnew EventHandler(this, &MainForm::saveAsFBXToolStripMenuItem_Click);
            this->sepExportViewportScene->Visible = false;
            this->exportViewportSceneToolStripMenuItem->Name = L"exportViewportSceneToolStripMenuItem";
            this->exportViewportSceneToolStripMenuItem->Text = L"Export Viewport Scene...";
            this->exportViewportSceneToolStripMenuItem->Visible = false;
            this->exportViewportSceneToolStripMenuItem->Click += gcnew EventHandler(this, &MainForm::exportViewportSceneToolStripMenuItem_Click);

            this->ctxMenuExportSound->Items->AddRange(gcnew cli::array< ToolStripItem^ >(2) {
                this->saveAsOGGToolStripMenuItem, this->saveAsWAVToolStripMenuItem
            });
            this->ctxMenuExportSound->Name = L"ctxMenuExportSound";
            this->saveAsOGGToolStripMenuItem->Name = L"saveAsOGGToolStripMenuItem";
            this->saveAsOGGToolStripMenuItem->Text = L"Save as OGG...";
            this->saveAsOGGToolStripMenuItem->Click += gcnew EventHandler(this, &MainForm::saveAsOGGToolStripMenuItem_Click);
            this->saveAsWAVToolStripMenuItem->Name = L"saveAsWAVToolStripMenuItem";
            this->saveAsWAVToolStripMenuItem->Text = L"Save as WAV...";
            this->saveAsWAVToolStripMenuItem->Click += gcnew EventHandler(this, &MainForm::saveAsWAVToolStripMenuItem_Click);

            this->ctxMenuExportRaw->Items->AddRange(gcnew cli::array< ToolStripItem^ >(1) { this->extractFileToolStripMenuItem });
            this->ctxMenuExportRaw->Name = L"ctxMenuExportRaw";
            this->extractFileToolStripMenuItem->Name = L"extractFileToolStripMenuItem";
            this->extractFileToolStripMenuItem->Text = L"Extract file...";
            this->extractFileToolStripMenuItem->Click += gcnew EventHandler(this, &MainForm::extractFileToolStripMenuItem_Click);

            this->ctxMenuExportFolder->Items->AddRange(gcnew cli::array< ToolStripItem^ >(5) {
                this->extractFolderToolStripMenuItem, this->extractFolderWithConversionToolStripMenuItem,
                this->toolStripSeparatorFolderCollapse, this->collapseSubfoldersToolStripMenuItem,
                this->expandSubfoldersToolStripMenuItem
            });
            this->ctxMenuExportFolder->Name = L"ctxMenuExportFolder";
            this->extractFolderToolStripMenuItem->Name = L"extractFolderToolStripMenuItem";
            this->extractFolderToolStripMenuItem->Text = L"Extract folder...";
            this->extractFolderToolStripMenuItem->Click += gcnew EventHandler(this, &MainForm::extractFolderToolStripMenuItem_Click);
            this->extractFolderWithConversionToolStripMenuItem->Name = L"extractFolderWithConversionToolStripMenuItem";
            this->extractFolderWithConversionToolStripMenuItem->Text = L"Extract folder with conversion...";
            this->extractFolderWithConversionToolStripMenuItem->Click += gcnew EventHandler(this, &MainForm::extractFolderWithConversionToolStripMenuItem_Click);
            this->toolStripSeparatorFolderCollapse->Name = L"toolStripSeparatorFolderCollapse";
            this->collapseSubfoldersToolStripMenuItem->Name = L"collapseSubfoldersToolStripMenuItem";
            this->collapseSubfoldersToolStripMenuItem->Text = L"Collapse subfolders";
            this->collapseSubfoldersToolStripMenuItem->Click += gcnew EventHandler(this, &MainForm::collapseSubfoldersToolStripMenuItem_Click);
            this->expandSubfoldersToolStripMenuItem->Name = L"expandSubfoldersToolStripMenuItem";
            this->expandSubfoldersToolStripMenuItem->Text = L"Expand subfolders";
            this->expandSubfoldersToolStripMenuItem->Click += gcnew EventHandler(this, &MainForm::expandSubfoldersToolStripMenuItem_Click);

            this->ctxMenuExportBin->Items->AddRange(gcnew cli::array< ToolStripItem^ >(2) {
                this->extractBinRootToolStripMenuItem, this->extractBinChunkToolStripMenuItem
            });
            this->ctxMenuExportBin->Name = L"ctxMenuExportBin";
            this->extractBinRootToolStripMenuItem->Name = L"extractBinRootToolStripMenuItem";
            this->extractBinRootToolStripMenuItem->Text = L"Extract root file...";
            this->extractBinRootToolStripMenuItem->Click += gcnew EventHandler(this, &MainForm::extractBinRootToolStripMenuItem_Click);
            this->extractBinChunkToolStripMenuItem->Name = L"extractBinChunkToolStripMenuItem";
            this->extractBinChunkToolStripMenuItem->Text = L"Extract this file...";
            this->extractBinChunkToolStripMenuItem->Click += gcnew EventHandler(this, &MainForm::extractBinChunkToolStripMenuItem_Click);

            this->ctxMenuExportLocalization->Items->AddRange(gcnew cli::array< ToolStripItem^ >(1) { this->saveAsExcel2003XMLToolStripMenuItem });
            this->ctxMenuExportLocalization->Name = L"ctxMenuExportLocalization";
            this->saveAsExcel2003XMLToolStripMenuItem->Name = L"saveAsExcel2003XMLToolStripMenuItem";
            this->saveAsExcel2003XMLToolStripMenuItem->Text = L"Save as Excel 2003 XML";
            this->saveAsExcel2003XMLToolStripMenuItem->Click += gcnew EventHandler(this, &MainForm::saveAsExcel2003XMLToolStripMenuItem_Click);

            // Clean 1-Row Global App Toolbar (2D/3D controls live in their context viewport bars; MCP lives in status bar)
            this->toolStrip1->AutoSize = false;
            this->toolStrip1->Height = 36;
            this->toolStrip1->ImageScalingSize = System::Drawing::Size(16, 16);
            this->toolStrip1->Padding = System::Windows::Forms::Padding(6, 0, 6, 0);
            this->toolStrip1->GripStyle = ToolStripGripStyle::Hidden;
            this->toolStrip1->Name = L"toolStrip1";
            this->toolStrip1->Items->AddRange(gcnew cli::array< ToolStripItem^ >(8) {
                this->toolBtnFileOpen,
                this->toolStripSeparator1,
                this->toolBtnTexturesDatabase,
                this->toolStripSplitButton1,
                this->toolBtnSettings,
                this->toolBtnAbout,
                this->toolBtnLanguage,
                this->toolBtnToggleConsole
            });

            this->toolBtnFileOpen->DisplayStyle = ToolStripItemDisplayStyle::ImageAndText;
            this->toolBtnFileOpen->ShowDropDownArrow = false;
            this->toolBtnFileOpen->Text = L"Open";
            this->toolBtnFileOpen->Font = (gcnew System::Drawing::Font(L"Segoe UI Semibold", 8.75f));
            this->toolBtnFileOpen->DropDownItems->AddRange(gcnew cli::array< ToolStripItem^ >(3) {
                this->openGameFolderToolStripMenuItem, this->toolStripSeparator8, this->openSingleVFXArchiveToolStripMenuItem
            });
            this->toolBtnFileOpen->Image = MetroEXControls::MetroIcons::Get(
                MetroEXControls::MetroIconKind::FolderOpen, 16, MetroEXControls::MetroTheme::AccentPrimary);
            this->toolBtnFileOpen->Name = L"toolBtnFileOpen";
            this->toolBtnFileOpen->ToolTipText = L"Open Metro game folder or VFX archive";

            this->openGameFolderToolStripMenuItem->Name = L"openGameFolderToolStripMenuItem";
            this->openGameFolderToolStripMenuItem->Text = L"Open game folder...";
            this->openGameFolderToolStripMenuItem->Click += gcnew EventHandler(this, &MainForm::openGameFolderToolStripMenuItem_Click);

            this->openSingleVFXArchiveToolStripMenuItem->Name = L"openSingleVFXArchiveToolStripMenuItem";
            this->openSingleVFXArchiveToolStripMenuItem->Text = L"Open single VFX archive...";
            this->openSingleVFXArchiveToolStripMenuItem->Click += gcnew EventHandler(this, &MainForm::openSingleVFXArchiveToolStripMenuItem_Click);

            this->toolBtnTexturesDatabase->DisplayStyle = ToolStripItemDisplayStyle::ImageAndText;
            this->toolBtnTexturesDatabase->Enabled = false;
            this->toolBtnTexturesDatabase->Image = MetroEXControls::MetroIcons::Get(
                MetroEXControls::MetroIconKind::TextureDb, 16, MetroEXControls::MetroTheme::TextPrimary);
            this->toolBtnTexturesDatabase->Name = L"toolBtnTexturesDatabase";
            this->toolBtnTexturesDatabase->Text = L"Textures DB";
            this->toolBtnTexturesDatabase->ToolTipText = L"Textures Database Viewer";
            this->toolBtnTexturesDatabase->Click += gcnew EventHandler(this, &MainForm::toolBtnTexturesDatabase_Click);

            this->toolStripSplitButton1->DisplayStyle = ToolStripItemDisplayStyle::ImageAndText;
            this->toolStripSplitButton1->ShowDropDownArrow = false;
            this->toolStripSplitButton1->DropDownItems->AddRange(gcnew cli::array< ToolStripItem^ >(8) {
                this->localizationEditorToolStripMenuItem,
                this->texturesConverterToolStripMenuItem, this->localizationConversionToolStripMenuItem,
                this->toolStripSeparator5, this->archiveToolToolStripMenuItem,
                this->toolStripSeparatorLegacyMotions, this->repairLegacyMotionsToolStripMenuItem,
                this->usePatchedMotionsToolStripMenuItem
            });
            this->toolStripSplitButton1->Image = MetroEXControls::MetroIcons::Get(
                MetroEXControls::MetroIconKind::Tools, 16, MetroEXControls::MetroTheme::TextPrimary);
            this->toolStripSplitButton1->Name = L"toolStripSplitButton1";
            this->toolStripSplitButton1->Text = L"Tools";

            this->localizationEditorToolStripMenuItem->Name = L"localizationEditorToolStripMenuItem";
            this->localizationEditorToolStripMenuItem->Text = L"Localization Editor (Multi-Lang)...";
            this->localizationEditorToolStripMenuItem->Click += gcnew EventHandler(this, &MainForm::localizationEditorToolStripMenuItem_Click);

            this->texturesConverterToolStripMenuItem->Name = L"texturesConverterToolStripMenuItem";
            this->texturesConverterToolStripMenuItem->Text = L"Textures converter (Legacy)...";
            this->texturesConverterToolStripMenuItem->Click += gcnew EventHandler(this, &MainForm::texturesConverterToolStripMenuItem_Click);

            this->localizationConversionToolStripMenuItem->Name = L"localizationConversionToolStripMenuItem";
            this->localizationConversionToolStripMenuItem->Text = L"Localization conversion (Legacy)...";
            this->localizationConversionToolStripMenuItem->Click += gcnew EventHandler(this, &MainForm::localizationConversionToolStripMenuItem_Click);

            this->archiveToolToolStripMenuItem->Name = L"archiveToolToolStripMenuItem";
            this->archiveToolToolStripMenuItem->Text = L"Archive tool (Legacy)...";
            this->archiveToolToolStripMenuItem->Click += gcnew EventHandler(this, &MainForm::archiveToolToolStripMenuItem_Click);

            this->toolStripSeparatorLegacyMotions->Name = L"toolStripSeparatorLegacyMotions";

            this->repairLegacyMotionsToolStripMenuItem->Name = L"repairLegacyMotionsToolStripMenuItem";
            this->repairLegacyMotionsToolStripMenuItem->Text = L"Fix Legacy 2010 Motions...";
            this->repairLegacyMotionsToolStripMenuItem->Click += gcnew EventHandler(this, &MainForm::repairLegacyMotionsToolStripMenuItem_Click);

            this->usePatchedMotionsToolStripMenuItem->Name = L"usePatchedMotionsToolStripMenuItem";
            this->usePatchedMotionsToolStripMenuItem->Text = L"Use Patched Legacy Motions (Local Overlay)";
            this->usePatchedMotionsToolStripMenuItem->Click += gcnew EventHandler(this, &MainForm::usePatchedMotionsToolStripMenuItem_Click);

            this->toolBtnSettings->DisplayStyle = ToolStripItemDisplayStyle::ImageAndText;
            this->toolBtnSettings->Image = MetroEXControls::MetroIcons::Get(
                MetroEXControls::MetroIconKind::Settings, 16, MetroEXControls::MetroTheme::TextPrimary);
            this->toolBtnSettings->Name = L"toolBtnSettings";
            this->toolBtnSettings->Text = L"Settings";
            this->toolBtnSettings->Click += gcnew EventHandler(this, &MainForm::toolBtnSettings_Click);

            this->toolBtnAbout->DisplayStyle = ToolStripItemDisplayStyle::Image;
            this->toolBtnAbout->Image = MetroEXControls::MetroIcons::Get(
                MetroEXControls::MetroIconKind::Info, 16, MetroEXControls::MetroTheme::TextSecondary);
            this->toolBtnAbout->Name = L"toolBtnAbout";
            this->toolBtnAbout->ToolTipText = L"About MetroEX";
            this->toolBtnAbout->Click += gcnew EventHandler(this, &MainForm::toolBtnAbout_Click);

            // Right-aligned Studio utilities (first right-aligned item appears furthest right)
            this->toolBtnLanguage->Alignment = ToolStripItemAlignment::Right;
            this->toolBtnLanguage->DisplayStyle = ToolStripItemDisplayStyle::ImageAndText;
            this->toolBtnLanguage->Image = MetroEXControls::MetroIcons::Get(
                MetroEXControls::MetroIconKind::Language, 15, MetroEXControls::MetroTheme::TextSecondary);
            this->toolBtnLanguage->Font = (gcnew System::Drawing::Font(L"Segoe UI Semibold", 8.5f));
            this->toolBtnLanguage->Name = L"toolBtnLanguage";
            this->toolBtnLanguage->Text = L"Language: EN";
            this->toolBtnLanguage->ToolTipText = L"Switch interface language (English / Русский)";
            this->toolBtnLanguage->DropDownItems->AddRange(gcnew cli::array< ToolStripItem^ >(2) {
                this->langEnglishMenuItem, this->langRussianMenuItem
            });
            this->langEnglishMenuItem->Name = L"langEnglishMenuItem";
            this->langEnglishMenuItem->Text = L"English (EN)";
            this->langEnglishMenuItem->Checked = true;
            this->langEnglishMenuItem->Click += gcnew EventHandler(this, &MainForm::langEnglishMenuItem_Click);
            this->langRussianMenuItem->Name = L"langRussianMenuItem";
            this->langRussianMenuItem->Text = L"Русский (RU)";
            this->langRussianMenuItem->Checked = false;
            this->langRussianMenuItem->Click += gcnew EventHandler(this, &MainForm::langRussianMenuItem_Click);

            this->toolBtnToggleConsole->Alignment = ToolStripItemAlignment::Right;
            this->toolBtnToggleConsole->DisplayStyle = ToolStripItemDisplayStyle::ImageAndText;
            this->toolBtnToggleConsole->Image = MetroEXControls::MetroIcons::Get(
                MetroEXControls::MetroIconKind::Console, 15, MetroEXControls::MetroTheme::TextSecondary);
            this->toolBtnToggleConsole->Checked = false;
            this->toolBtnToggleConsole->Font = (gcnew System::Drawing::Font(L"Segoe UI Semibold", 8.5f));
            this->toolBtnToggleConsole->Name = L"toolBtnToggleConsole";
            this->toolBtnToggleConsole->Text = L"Console";
            this->toolBtnToggleConsole->ToolTipText = L"Toggle Console & MCP Telemetry panel";
            this->toolBtnToggleConsole->Click += gcnew EventHandler(this, &MainForm::toolBtnToggleConsole_Click);

            // MainForm
            this->AutoScaleDimensions = System::Drawing::SizeF(6, 13);
            this->AutoScaleMode = System::Windows::Forms::AutoScaleMode::Font;
            this->ClientSize = System::Drawing::Size(1360, 820);
            this->MinimumSize = System::Drawing::Size(900, 600);
            this->Controls->Add(this->splitContainer1);
            this->Controls->Add(this->toolStrip1);
            this->Controls->Add(this->statusStrip1);
            this->Name = L"MainForm";
            this->StartPosition = FormStartPosition::CenterScreen;
            this->Text = L"MetroEX Studio - Metro Resource Explorer";
            this->Load += gcnew EventHandler(this, &MainForm::MainForm_Load);
            this->Shown += gcnew EventHandler(this, &MainForm::MainForm_Shown);
            this->FormClosing += gcnew FormClosingEventHandler(this, &MainForm::MainForm_FormClosing);

            this->statusStrip1->ResumeLayout(false);
            this->statusStrip1->PerformLayout();
            this->splitCenter->Panel1->ResumeLayout(false);
            this->splitCenter->Panel2->ResumeLayout(false);
            (cli::safe_cast<ISupportInitialize^>(this->splitCenter))->EndInit();
            this->splitCenter->ResumeLayout(false);
            this->splitRight->Panel1->ResumeLayout(false);
            this->splitRight->Panel2->ResumeLayout(false);
            (cli::safe_cast<ISupportInitialize^>(this->splitRight))->EndInit();
            this->splitRight->ResumeLayout(false);
            this->splitContainer1->Panel1->ResumeLayout(false);
            this->splitContainer1->Panel2->ResumeLayout(false);
            (cli::safe_cast<ISupportInitialize^>(this->splitContainer1))->EndInit();
            this->splitContainer1->ResumeLayout(false);
            this->ctxMenuExportTexture->ResumeLayout(false);
            this->ctxMenuExportModel->ResumeLayout(false);
            this->ctxMenuExportSound->ResumeLayout(false);
            this->ctxMenuExportRaw->ResumeLayout(false);
            this->ctxMenuExportFolder->ResumeLayout(false);
            this->toolStrip1->ResumeLayout(false);
            this->toolStrip1->PerformLayout();
            this->ctxMenuExportBin->ResumeLayout(false);
            this->ctxMenuExportLocalization->ResumeLayout(false);
            this->ResumeLayout(false);
            this->PerformLayout();
        }

        void SetupStudioLayout();
        void ApplyStudioTheme();
        void LoadMetroUiArtFromVfs();
        void RefreshAppIcons();
        void UpdateDashboardResponsiveLayout();
        void mDashRibbon_Paint(System::Object^ sender, System::Windows::Forms::PaintEventArgs^ e);
        void mDashRadioPanel_Paint(System::Object^ sender, System::Windows::Forms::PaintEventArgs^ e);
        void mDashStatValue_Paint(System::Object^ sender, System::Windows::Forms::PaintEventArgs^ e);
        void mLblVpCameraInfo_Paint(System::Object^ sender, System::Windows::Forms::PaintEventArgs^ e);
        void UpdateMcpStatusBadge();
        void UpdateWelcomeDashboard();
        void RebuildWelcomeCreditsCard();
        void OnWelcomeCreditLinkClicked(System::Object^ sender, System::Windows::Forms::LinkLabelLinkClickedEventArgs^ e);
        void RecordRecentArchive(String^ path);
        void RefreshRecentArchivesUi();
        void OnRecentArchiveClicked(System::Object^ sender, System::EventArgs^ e);
        void btnExplorerExportFiltered_Click(System::Object^ sender, System::EventArgs^ e);
        void UpdateExplorerExportFilteredButtonUi();
        void UpdateCameraHudLabel();
        void UpdateViewportHud();
        void UpdateExplorerHeaderState();
        void CollapseAllExplorerNodes();
        void CollapseNodeRecursively(TreeNode^ node, bool collapseSelf);
        void ExpandNodeSubfolders(TreeNode^ node);
        void QuickFilterExplorer(String^ filterText);
        void RestoreLayoutFromSettings();
        void SaveLayoutToSettings();

    private:
        void MainForm_Load(System::Object^ sender, System::EventArgs^ e);
        void MainForm_Shown(System::Object^ sender, System::EventArgs^ e);
        void MainForm_FormClosing(System::Object^ sender, System::Windows::Forms::FormClosingEventArgs^ e);
        // Explorer header & folder collapse handlers
        void btnExplorerCollapseAll_Click(System::Object^ sender, System::EventArgs^ e);
        void btnExplorerDeep_Click(System::Object^ sender, System::EventArgs^ e);
        void collapseSubfoldersToolStripMenuItem_Click(System::Object^ sender, System::EventArgs^ e);
        void expandSubfoldersToolStripMenuItem_Click(System::Object^ sender, System::EventArgs^ e);
        // Archive Dashboard quick actions
        void btnDashQuickModels_Click(System::Object^ sender, System::EventArgs^ e);
        void btnDashQuickTextures_Click(System::Object^ sender, System::EventArgs^ e);
        void btnDashQuickSounds_Click(System::Object^ sender, System::EventArgs^ e);
        void btnDashQuickLocs_Click(System::Object^ sender, System::EventArgs^ e);
        void btnDashClearFilter_Click(System::Object^ sender, System::EventArgs^ e);
        // 3D Viewport HUD handlers (clean 8-item bar + 4 dropdowns + precision drawer)
        void btnVpFocus_Click(System::Object^ sender, System::EventArgs^ e);
        void btnVpCameraMenu_Click(System::Object^ sender, System::EventArgs^ e);
        void btnVpShadingMenu_Click(System::Object^ sender, System::EventArgs^ e);
        void btnVpOverlaysMenu_Click(System::Object^ sender, System::EventArgs^ e);
        void btnVpRigMenu_Click(System::Object^ sender, System::EventArgs^ e);
        void btnVpPrecisionToggle_Click(System::Object^ sender, System::EventArgs^ e);
        void btnVpAlphaFxToggle_Click(System::Object^ sender, System::EventArgs^ e);
        void vpAlphaFxFlow_Layout(System::Object^ sender, System::Windows::Forms::LayoutEventArgs^ e);
        void ctxVpOverlays_Closing(System::Object^ sender, System::Windows::Forms::ToolStripDropDownClosingEventArgs^ e);
        void miShadeFxShaders_Click(System::Object^ sender, System::EventArgs^ e);
        void miShadeEmissiveGlow_Click(System::Object^ sender, System::EventArgs^ e);
        void miShadeAlphaA2C_Click(System::Object^ sender, System::EventArgs^ e);
        void miShadeAaOff_Click(System::Object^ sender, System::EventArgs^ e);
        void miShadeAa2x_Click(System::Object^ sender, System::EventArgs^ e);
        void miShadeAa4x_Click(System::Object^ sender, System::EventArgs^ e);
        void miShadeAa8x_Click(System::Object^ sender, System::EventArgs^ e);
        void miShadeAlphaFxPanel_Click(System::Object^ sender, System::EventArgs^ e);
        void btnVpFxToggle_Click(System::Object^ sender, System::EventArgs^ e);
        void cmbVpAlphaMode_SelectedIndexChanged(System::Object^ sender, System::EventArgs^ e);
        void trkVpAlphaCut_ValueChanged(System::Object^ sender, System::EventArgs^ e);
        void trkVpAlphaOp_ValueChanged(System::Object^ sender, System::EventArgs^ e);
        void trkVpAlphaSmooth_ValueChanged(System::Object^ sender, System::EventArgs^ e);
        void trkVpAlphaAngle_ValueChanged(System::Object^ sender, System::EventArgs^ e);
        void btnVpA2CToggle_Click(System::Object^ sender, System::EventArgs^ e);
        void btnVpAaCycle_Click(System::Object^ sender, System::EventArgs^ e);
        void btnVpAlphaReset_Click(System::Object^ sender, System::EventArgs^ e);
        void miCamReset_Click(System::Object^ sender, System::EventArgs^ e);
        void miCamIso_Click(System::Object^ sender, System::EventArgs^ e);
        void miCamFront_Click(System::Object^ sender, System::EventArgs^ e);
        void miCamBack_Click(System::Object^ sender, System::EventArgs^ e);
        void miCamLeft_Click(System::Object^ sender, System::EventArgs^ e);
        void miCamRight_Click(System::Object^ sender, System::EventArgs^ e);
        void miCamTop_Click(System::Object^ sender, System::EventArgs^ e);
        void miCamBottom_Click(System::Object^ sender, System::EventArgs^ e);
        void miCamPersp_Click(System::Object^ sender, System::EventArgs^ e);
        void miCamOrtho_Click(System::Object^ sender, System::EventArgs^ e);
        void miShadePbr_Click(System::Object^ sender, System::EventArgs^ e);
        void miShadeUnlit_Click(System::Object^ sender, System::EventArgs^ e);
        void miShadeNormals_Click(System::Object^ sender, System::EventArgs^ e);
        void miShadeClay_Click(System::Object^ sender, System::EventArgs^ e);
        void miShadeUv_Click(System::Object^ sender, System::EventArgs^ e);
        void miOvGrid_Click(System::Object^ sender, System::EventArgs^ e);
        void miOvWireframe_Click(System::Object^ sender, System::EventArgs^ e);
        void miOvCollision_Click(System::Object^ sender, System::EventArgs^ e);
        void miOvBones_Click(System::Object^ sender, System::EventArgs^ e);
        void miOvBoneNames_Click(System::Object^ sender, System::EventArgs^ e);
        void miRigRaw_Click(System::Object^ sender, System::EventArgs^ e);
        void miRigLockFull_Click(System::Object^ sender, System::EventArgs^ e);
        void miRigLockPos_Click(System::Object^ sender, System::EventArgs^ e);
        void miRigXForm_Click(System::Object^ sender, System::EventArgs^ e);
        void btnVpAttach_Click(System::Object^ sender, System::EventArgs^ e);
        void btnVpAutoAttach_Click(System::Object^ sender, System::EventArgs^ e);
        void btnVpHudProps_Click(System::Object^ sender, System::EventArgs^ e);
        void btnVpFace_Click(System::Object^ sender, System::EventArgs^ e);
        void cmbVpFacePreset_SelectedIndexChanged(System::Object^ sender, System::EventArgs^ e);
        void btnVpFaceBox_Click(System::Object^ sender, System::EventArgs^ e);
        void btnStep01_Click(System::Object^ sender, System::EventArgs^ e);
        void btnStep1_Click(System::Object^ sender, System::EventArgs^ e);
        void btnStep5_Click(System::Object^ sender, System::EventArgs^ e);
        void btnStep15_Click(System::Object^ sender, System::EventArgs^ e);
        void btnYawMinus_Click(System::Object^ sender, System::EventArgs^ e);
        void btnYawPlus_Click(System::Object^ sender, System::EventArgs^ e);
        void btnPitchPlus_Click(System::Object^ sender, System::EventArgs^ e);
        void btnPitchMinus_Click(System::Object^ sender, System::EventArgs^ e);
        void btnPitchZero_Click(System::Object^ sender, System::EventArgs^ e);
        void mRenderPanel_CameraChanged();
        void mRenderPanel_OverlayStateChanged();
        void mRenderPanel_AnimationUpdated();
        void mRenderPanel_BoneSelectionChanged(int boneIdx);
        // 2D texture inspector HUD actions
        void UpdateImageHud();
        void PopulateImageMips(int numMips, int baseW, int baseH);
        void btnImgChRgba_Click(System::Object^ sender, System::EventArgs^ e);
        void btnImgChRgb_Click(System::Object^ sender, System::EventArgs^ e);
        void btnImgChR_Click(System::Object^ sender, System::EventArgs^ e);
        void btnImgChG_Click(System::Object^ sender, System::EventArgs^ e);
        void btnImgChB_Click(System::Object^ sender, System::EventArgs^ e);
        void btnImgChA_Click(System::Object^ sender, System::EventArgs^ e);
        void btnImgAlpha_Click(System::Object^ sender, System::EventArgs^ e);
        void cmbImgMip_SelectedIndexChanged(System::Object^ sender, System::EventArgs^ e);
        void btnImgFit_Click(System::Object^ sender, System::EventArgs^ e);
        void btnImg100_Click(System::Object^ sender, System::EventArgs^ e);
        void btnImgSurfAlbedo_Click(System::Object^ sender, System::EventArgs^ e);
        void btnImgSurfBump_Click(System::Object^ sender, System::EventArgs^ e);
        void btnImgSurfDetail_Click(System::Object^ sender, System::EventArgs^ e);
        void btnImageExport_Click(System::Object^ sender);
        // toolstrip buttons
        void openGameFolderToolStripMenuItem_Click(System::Object^ sender, System::EventArgs^ e);
        void openSingleVFXArchiveToolStripMenuItem_Click(System::Object^ sender, System::EventArgs^ e);
        void toolBtnAbout_Click(System::Object^ sender, System::EventArgs^ e);
        void toolBtnMcpStatus_Click(System::Object^ sender, System::EventArgs^ e);
        void toolBtnToggleConsole_Click(System::Object^ sender, System::EventArgs^ e);
        void langEnglishMenuItem_Click(System::Object^ sender, System::EventArgs^ e);
        void langRussianMenuItem_Click(System::Object^ sender, System::EventArgs^ e);
        void ApplyLocalization();
        // treeview
        void filterableTreeView_AfterSelect(System::Object^ sender, System::Windows::Forms::TreeViewEventArgs^ e);
        void filterableTreeView_BeforeExpand(System::Object^ sender, System::Windows::Forms::TreeViewCancelEventArgs^ e);
        void filterableTreeView_AfterCollapse(System::Object^ sender, System::Windows::Forms::TreeViewEventArgs^ e);
        void filterableTreeView_AfterExpand(System::Object^ sender, System::Windows::Forms::TreeViewEventArgs^ e);
        void filterableTreeView_NodeMouseClick(System::Object^ sender, System::Windows::Forms::TreeNodeMouseClickEventArgs^ e);
        void filterableTreeView_CustomFilterRequested(String^ query);
        // context menu
        void extractFileToolStripMenuItem_Click(System::Object^ sender, System::EventArgs^ e);
        void saveAsDDSToolStripMenuItem_Click(System::Object^ sender, System::EventArgs^ e);
        void saveAsLegacyDDSToolStripMenuItem_Click(System::Object^ sender, System::EventArgs^ e);
        void saveAsTGAToolStripMenuItem_Click(System::Object^ sender, System::EventArgs^ e);
        void saveAsPNGToolStripMenuItem_Click(System::Object^ sender, System::EventArgs^ e);
        void saveSurfaceSetToolStripMenuItem_Click(System::Object^ sender, System::EventArgs^ e);
        void saveAsOBJToolStripMenuItem_Click(System::Object^ sender, System::EventArgs^ e);
        void saveAsFBXToolStripMenuItem_Click(System::Object^ sender, System::EventArgs^ e);
        void exportViewportSceneToolStripMenuItem_Click(System::Object^ sender, System::EventArgs^ e);
        void saveAsOGGToolStripMenuItem_Click(System::Object^ sender, System::EventArgs^ e);
        void saveAsWAVToolStripMenuItem_Click(System::Object^ sender, System::EventArgs^ e);
        void saveAsExcel2003XMLToolStripMenuItem_Click(System::Object^ sender, System::EventArgs^ e);
        void extractBinRootToolStripMenuItem_Click(System::Object^ sender, System::EventArgs^ e);
        void extractBinChunkToolStripMenuItem_Click(System::Object^ sender, System::EventArgs^ e);

        void extractFolderToolStripMenuItem_Click(System::Object^ sender, System::EventArgs^ e);
        void extractFolderWithConversionToolStripMenuItem_Click(System::Object^ sender, System::EventArgs^ e);

    private:
        void UpdateFilesList();
        void PopulateFolderNode(TreeNode^ parentNode, MyHandle folder, const MyHandle configBinFile);
        void PopulateBinaryArchiveNode(TreeNode^ archiveNode, MyHandle file);
        void EnsureNodePopulated(TreeNode^ node);
        void ApplyVfsFilter(String^ query);
        void DetectFileAndShow(MyHandle file);
        void ShowTexture(MyHandle file);
        void ShowModel(MyHandle file);
        void ShowSound(MyHandle file);
        void ShowLocalization(MyHandle file);
        void ShowTextOrBinary(MyHandle file);
        void ShowConfigSubChunk(MyHandle file, size_t subFileIdx);
        void mTextPreviewPanel_ExportRequested();
        void mSoundPanel_ExportRequested();
        void SwitchViewPanel(PanelType t);
        void SwitchInfoPanel(PanelType t);

        // extraction dialogs -> ExtractionService (async Metro Terminal dialog)
        bool EnsureExtractionOptions();
        bool RunExportInTerminal(String^ operationTitle,
                                 String^ routeSubtitle,
                                 const fs::path& openTargetPath,
                                 ExportJobRunnerFn jobRunner);
        bool ExtractFileInteractive(const FileExtractionCtx& ctx);
        bool ExtractTextureInteractive(const FileExtractionCtx& ctx);
        bool ExtractSurfaceSetInteractive(const FileExtractionCtx& ctx, const MetroSurfaceDescription& surface);
        bool ExtractModelInteractive(const FileExtractionCtx& ctx);
        bool ConfirmHugeEmbeddedFbxOrSwitch(mex::ExtractionOptions& opts, const MyArray<MyHandle>& rootsOrFiles, bool isBatchFolder);
        bool ExportViewportSceneInteractive();
        void UpdateViewportSceneFooterUi();
        bool ExtractMotionInteractive();
        bool ExportAnimationsDialogInteractive(bool faceFxMode);
        void mModelInfoPanel_SelectMotionsClicked();
        void mModelInfoPanel_FaceFXExportClicked();
        void OnMotionSelectorPreview(int motionIdx);
        void ResetModelMotionSelectionFromProfile(const MetroModel* mdl);
        void GetModelMotionSelectionIndices(MyArray<size_t>& outIndices);
        bool ExtractSoundInteractive(const FileExtractionCtx& ctx);
        bool ExtractLocalizationInteractive(const FileExtractionCtx& ctx);

        // property panels
        void lstMdlPropMotions_SelectedIndexChanged(int selection);
        void lstLods_SelectedIndexChanged(int selection);
        void btnMdlPropPlayStopAnim_Click(System::Object^ sender);
        void mModelInfoPanel_AutoPlayToggled(bool enabled);
        void mModelInfoPanel_AutoHudToggled(bool enabled);
        void mModelInfoPanel_AutoAttachModsToggled(bool enabled);
        void mModelInfoPanel_WeaponAttachmentToggled(String^ optId, bool enabled);
        void mModelInfoPanel_GasmaskVariantSelected(String^ variantId);
        void mModelInfoPanel_ResetWeaponAttachmentsClicked();
        void mModelInfoPanel_ClearWeaponAttachmentsClicked();
        void mModelInfoPanel_GasmaskGlassStateChanged(int stateIndex);
        void mModelInfoPanel_TextureMipGlobalChanged(int dim);
        void mModelInfoPanel_TextureMipFallbackChanged(int dim);
        void mModelInfoPanel_TextureMipSyncBumpToggled(bool sync);
        void mModelInfoPanel_TextureMipOverrideChanged(String^ texName, int dim);
        void mModelInfoPanel_TextureVariantChanged(String^ rawTexName, String^ overrideTexStem);
        void mModelInfoPanel_TextureMipResetOverridesClicked();
        void mModelInfoPanel_TextureExportMipOptionsChanged(bool allMips, bool selectedOnly, bool fallbackLower);
        void mModelInfoPanel_ExportModelTexturesClicked();
        void UpdateActiveLodStatsUi();
        void RefreshGasmaskGlassStateUi();
        void RefreshModelTexturesPanelUi();
        bool ExportModelTexturesInteractive();
        void mLogConsolePanel_CopyReportClicked(System::Object^ sender, System::EventArgs^ e);
        void mRenderPanel_CameraInteractionFinished(String^ mode);
        void ApplyStudioSettingsRuntime();
        void AttachDefaultSubModelsForWeapon(String^ weaponVfsPath, const MetroModel* weaponModel, bool onPrimary);
        bool GetCurrentHudWeaponContext(String^% outVfsPath, const MetroModel*& outModel, bool& outOnPrimary);
        bool GetCurrentHumanCharacterContext(String^% outVfsPath, const MetroModel*& outModel);
        void SyncWeaponAttachmentsForCurrentMotion(bool forceAutoResolve);
        void SyncHudHandsGadgetSubAttachments();
        void RebuildRenderedWeaponSubAttachments();
        void RefreshWeaponAttachmentsPanelUi();
        void SetViewportModelWarning(String^ text);
        void UpdateViewportModelInfoBanner();
        void LogMotionSelectionAudit(int selection);
        void mModelInfoPanel_TimelineScrubbed(float norm01);
        void mModelInfoPanel_StepFrameClicked(int delta);
        void mModelInfoPanel_SpeedChanged(float speed);
        void mModelInfoPanel_ActiveTabChanged(String^ tabName);
        void mModelInfoPanel_PartitionModeChanged(int mode, int explicitPartIdx);
        void mModelInfoPanel_FaceBaseModeChanged(int mode);
        void mModelInfoPanel_ApplyMotionSubstToggled(bool apply);
        void mModelInfoPanel_FaceDeltaToggled(bool enable);
        void mModelInfoPanel_PatchOverlayToggled(bool enable);
        void mModelInfoPanel_OpenLegacyRepairClicked();
        void mModelInfoPanel_OpenPatchFolderClicked();
        void UpdateMotionSubstBannerUi();
        void UpdateLegacyMotionBannerUi();
        void UpdatePatchOverlayMenuUi();
        void OnRepairDialogOverlayUpdated();
        void mModelInfoPanel_BoneSectionMaskChanged(uint32_t mask);
        void mModelInfoPanel_BoneSelected(int boneIdx);
        void mModelInfoPanel_FocusBoneClicked(int boneIdx);
        void mModelInfoPanel_ShowBoneNamesToggled(bool show);
        void mModelInfoPanel_EvalDrivenBonesToggled(bool eval);
        void mModelInfoPanel_SparklineScrubbed(float norm01);
        void mModelInfoPanel_FaceFXLanguageChanged(String^ lang);
        void mModelInfoPanel_FaceFXAnimSelected(int animIdx);
        void mModelInfoPanel_FaceFXPlayStopClicked();
        void mModelInfoPanel_FaceFXWeightChanged(float weight01);
        void mModelInfoPanel_FaceFXScrubbed(float norm01);
        void mModelInfoPanel_FaceFXAudioToggled(bool enabled);
        void mModelInfoPanel_FaceFXAudioVolumeChanged(int volumePct);
        void mModelInfoPanel_FaceFXAutoPlayToggled(bool enabled);
        void mRenderPanel_BoneFollowFocusChanged(bool active);
        bool RevealPathInCurrentTree(String^ vfsPath);
        void LoadFaceFXAudioForSelectedAnim();
        void SyncFaceFXAudioPlayback(bool forceSeek);
        void StopFaceFXAudio();
        void ShutdownFaceFXAudio();
        void UpdateResponsiveChromeScale();
        void SetAttachDialogUiGuard(bool locked);
        void OnActiveAttachDialogClosed(System::Object^ sender, System::Windows::Forms::FormClosedEventArgs^ e);
        void MainForm_SizeChanged(System::Object^ sender, System::EventArgs^ e);
        void mVpLeftFlow_MouseMove(System::Object^ sender, System::Windows::Forms::MouseEventArgs^ e);
        void mVpLeftFlow_MouseLeave(System::Object^ sender, System::EventArgs^ e);
        int  ResolveViewerBoneIndex(String^ boneNameOrIdx);
        void PopulateBonesListUi();
        void RebuildSelectedBoneTimelineSeries();
        void UpdateSelectedBoneMetricsUi();
        void RefreshFaceFXUi();
        void btnModelExport_Click(System::Object^ sender);
        void btnSceneExport_Click(System::Object^ sender);
        void btnModelInfo_Click(System::Object^ sender);
        void btnModelExportMotion_Click(System::Object^ sender);
        void OnDlgModelInfo_Closed(System::Object^ sender, System::EventArgs^ e);

        // tools
        void archiveToolToolStripMenuItem_Click(System::Object^ sender, System::EventArgs^ e);
        void texturesConverterToolStripMenuItem_Click(System::Object^ sender, System::EventArgs^ e);
        void localizationEditorToolStripMenuItem_Click(System::Object^ sender, System::EventArgs^ e);
        void localizationConversionToolStripMenuItem_Click(System::Object^ sender, System::EventArgs^ e);
        void mLocalizationPanel_OpenInEditorRequested();
        void OnDlgLocalizationEditor_Closed(System::Object^ sender, System::Windows::Forms::FormClosedEventArgs^ e);
        void repairLegacyMotionsToolStripMenuItem_Click(System::Object^ sender, System::EventArgs^ e);
        void usePatchedMotionsToolStripMenuItem_Click(System::Object^ sender, System::EventArgs^ e);
        void toolBtnTexturesDatabase_Click(System::Object^ sender, System::EventArgs^ e);
        void toolBtnSettings_Click(System::Object^ sender, System::EventArgs^ e);
        void mLblVpHint_Paint(System::Object^ sender, System::Windows::Forms::PaintEventArgs^ e);
        void mLblVpModelWarning_Paint(System::Object^ sender, System::Windows::Forms::PaintEventArgs^ e);
        void mHudBarBottomBorder_Paint(System::Object^ sender, System::Windows::Forms::PaintEventArgs^ e);

    public:
        void ResetTreeView();
        bool FindAndSelect(String^ text, array<String^>^ extensions);

        // Programmatic API for CLI startup & MCP Bridge
        void SetStartupOptions(bool hasMcpOverride, bool mcpEnabled, int mcpPortOverride, String^ startupGamePath, String^ startupVfxPath);
        bool OpenGameFolderPath(String^ folderPath);
        bool OpenSingleVfxPath(String^ vfxPath);
        bool SelectFileByVfsPath(String^ vfsPath);

        String^ GetActivePanelName();
        String^ GetSelectedFilePath() { return mSelectedFilePath; }
        MyHandle GetSelectedFileHandle() { return mSelectedFileHandle; }
        RenderPanel^ GetRenderPanel() { return mRenderPanel; }
        ImagePanel^ GetImagePanel() { return mImagePanel; }
        SoundPanel^ GetSoundPanel() { return mSoundPanel; }
        TextPreviewPanel^ GetTextPreviewPanel() { return mTextPreviewPanel; }
        LocalizationPanel^ GetLocalizationPanel() { return mLocalizationPanel; }
        MetroEXControls::ModelInfoPanel^ GetModelInfoPanel() { return mModelInfoPanel; }
        System::Windows::Forms::Form^ GetActiveDialogForm() {
            if (mMcpPreviewDialog && !mMcpPreviewDialog->IsDisposed && mMcpPreviewDialog->Visible) return mMcpPreviewDialog;
            if (mActiveAttachDialog && !mActiveAttachDialog->IsDisposed && mActiveAttachDialog->Visible) return mActiveAttachDialog;
            if (mDlgLocalizationEditor && !mDlgLocalizationEditor->IsDisposed && mDlgLocalizationEditor->Visible) return static_cast<System::Windows::Forms::Form^>(mDlgLocalizationEditor);
            if (mDlgModelInfo && !mDlgModelInfo->IsDisposed && mDlgModelInfo->Visible) return static_cast<System::Windows::Forms::Form^>(mDlgModelInfo);
            return nullptr;
        }

        bool StartMcpServer(int port);
        void StopMcpServer();
        bool IsMcpServerRunning();
        int  GetMcpServerPort();
        void AppendConsoleLog(String^ level, String^ category, String^ message);

        void SetViewerAlpha(bool enable);
        void SetViewerImageZoom(float zoom);
        void SetViewerImageChannel(int mode);
        void SetViewerImageMip(int mip);
        void SetViewerWireframe(bool enable);
        void SetViewerCollision(bool enable);
        void SetViewerGrid(bool enable);
        void SetViewerBones(bool enable);
        void SetViewerLockRoot(bool enable);
        void SetViewerRootMotionMode(String^ mode);
        String^ GetViewerRootMotionModeName();
        void SetViewerShadingMode(int mode);
        void SetViewerProjectionOrtho(bool ortho);
        void SetViewerBoneNames(bool show);
        void SetViewerBoneSectionMask(uint32_t mask);
        bool SetViewerSelectedBone(String^ boneNameOrIdx);
        bool FocusViewerBone(String^ boneNameOrIdx);
        void SetViewerPartitionMode(String^ modeOrPartName);
        void SetViewerEvalDrivenBones(bool eval);
        void SetViewerFaceBaseMode(String^ mode);
        void SetViewerApplyMotionSubst(bool apply);
        void SetViewerEnableFaceDelta(bool enable);
        void SetViewerFaceDeltaTime(float seconds);
        void SetViewerMotionCategory(String^ category);
        void SetViewerMotionGeneration(String^ generation);
        void SetViewerUsePatchedMotions(bool enable);
        bool GetViewerUsePatchedMotions();
        void RefreshLegacyPatchOverlayUi();
        void OpenLegacyMotionRepairDialog();
        void OpenLocalizationEditorDialog(String^ focusLangCode, String^ focusKey, String^ initialSearch);
        String^ GetViewerFaceBaseModeName();
        String^ GetViewerMotionCategoryName();
        String^ GetViewerMotionGenerationName();
        bool SetViewerFaceFXActor(String^ langOrVfsPath);
        bool SetViewerFaceFXAnim(String^ animNameOrIdx);
        void SetViewerFaceFXPlay(bool play);
        void SetViewerFaceFXTime(float seconds);
        void SetViewerFaceFXWeight(float weight01);
        void SetViewerFaceFXAudioEnabled(bool enable);
        void SetViewerFaceFXAudioVolume(int volumePct);
        void SetViewerFaceFXAutoPlay(bool enable);
        bool GetViewerFaceFXAutoPlay();
        bool SetViewerBoneFollowFocus(bool enable, String^ boneNameOrIdx);
        bool GetViewerBoneFollowFocus();
        bool GetViewerFaceFXAudioEnabled() { return mFaceFXAudioEnabled; }
        int  GetViewerFaceFXAudioVolume() { return mFaceFXAudioVolume; }
        String^ GetViewerFaceFXAudioPath() { return mFaceFXAudioPath ? mFaceFXAudioPath : String::Empty; }
        int  GetViewerFaceFXVoicedCount() { return mFaceFXVoicedCount; }
        void SetViewerAutoSwitchObjectsToTextures(bool enable);
        bool GetViewerAutoSwitchObjectsToTextures();
        void SetViewerInspectorTab(String^ tabName);
        String^ GetViewerInspectorTab();
        String^ GetViewerPartitionModeName();
        void SetViewerAnimSpeed(float speed);
        void StepViewerAnimFrame(int delta);
        bool AttachViewerModel(String^ vfsPath, int boneIdx);
        bool AttachViewerModelEx(String^ vfsPath, int targetKind, int targetIdx, bool syncAnim);
        bool AttachViewerModelByTargetSpec(String^ vfsPath, String^ targetSpec, bool syncAnim);
        void DetachViewerModel();
        void SetViewerSyncAttachedAnim(bool sync);
        bool GetViewerAutoAttachHud();
        void SetViewerAutoAttachHud(bool enable);
        bool GetViewerEnableHudGadgetProps();
        void SetViewerEnableHudGadgetProps(bool enable);
        bool GetViewerAutoAttachMags();
        void SetViewerAutoAttachMags(bool enable);
        bool GetViewerHideReloadChamberShells();
        void SetViewerHideReloadChamberShells(bool enable);
        bool GetViewerBreakMutantArmorOnHit();
        void SetViewerBreakMutantArmorOnHit(bool enable);
        bool SetViewerWeaponAttachment(String^ optionId, bool enable);
        void ResetViewerWeaponAttachments();
        void ClearViewerWeaponAttachments();
        String^ GetActiveWeaponAttachKey();
        array<String^>^ GetActiveWeaponAttachmentIds();
        array<String^>^ GetAutoRecommendedWeaponAttachmentIds();
        array<String^>^ GetAvailableWeaponAttachmentIds();
        void PopulateViewportAttachmentSnapshot(mex::ExtractionOptions& opts);
        String^ GetLastModelLoadWarning() { return mLastModelLoadWarning ? mLastModelLoadWarning : String::Empty; }
        String^ GetUiLanguage();
        void SetUiLanguage(String^ lang);
        void RefreshStudioSettingsRuntime() { this->ApplyStudioSettingsRuntime(); }
        void ApplyUiScale(int scalePct);
        int  GetUiScalePct() { return mLastAppliedUiScalePct; }
        bool GetViewerHudDeltaAutoBase();
        void SetViewerHudDeltaAutoBase(bool enable);
        bool GetViewerEnableEmissiveGlow();
        void SetViewerEnableEmissiveGlow(bool enable);
        bool GetViewerEnableFxShaders();
        void SetViewerEnableFxShaders(bool enable);
        bool GetViewerEnableAlphaToCoverage();
        void SetViewerEnableAlphaToCoverage(bool enable);
        int  GetViewerAlphaOverrideMode();
        void SetViewerAlphaOverrideMode(int mode);
        float GetViewerAlphaCutoff();
        void SetViewerAlphaCutoff(float cutoff01);
        float GetViewerAlphaOpacityScale();
        void SetViewerAlphaOpacityScale(float opacity01);
        float GetViewerAlphaEdgeSoftness();
        void SetViewerAlphaEdgeSoftness(float softness);
        float GetViewerAlphaAngleFade();
        void SetViewerAlphaAngleFade(float fade01);
        int  GetViewerMsaaSamples();
        void SetViewerMsaaSamples(int samples);
        void ResetViewerAlphaFxDefaults();
        bool IsAlphaFxBarVisible() { return mViewportAlphaFxBar != nullptr && mViewportAlphaFxBar->Visible; }
        void SetAlphaFxBarVisible(bool visible);
        String^ GetSelectedHudGrenadeId();
        String^ BuildDiagnosticReportText();
        String^ ResolveAutoHudCounterpart(String^ hostVfsPath, String^ motionName);
        void TryAutoAttachHudForCurrentMotion();
        void SetViewerLod(int lodId);
        void SetViewerTextureMipGlobal(int dim);
        void SetViewerTextureMipFallback(int dim);
        void SetViewerTextureMipSyncBump(bool sync);
        void SetViewerTextureMipOverride(String^ texName, int dim);
        void SetViewerTextureVariantOverride(String^ rawTexName, String^ overrideTexStem);
        void SetViewerGasmaskGlassState(int stateIndex);
        void ResetViewerTextureMipOverrides();
        void SetViewerTextureExportMipOptions(bool allMips, bool selectedOnly, bool fallbackLower);
        String^ BuildModelTexturesJson();
        void SetViewerMotion(int motionIdx);
        void SetViewerPlayAnim(bool play);
        void SetViewerAnimTime(float seconds);
        void ResetViewerCamera();
        void FocusViewerModel();
        bool FocusViewerFace(String^ facePresetName);
        void SetViewerShowFaceBounds(bool show);
        void SetViewerCameraPreset(String^ presetName);
        void SetViewerCameraAngles(float yawDeg, float pitchDeg);
        void StepViewerCameraAngles(float deltaYawDeg, float deltaPitchDeg);
        void SetViewerCameraDistance(float distance);
        void SetViewerAngleStepDeg(float stepDeg);
        void OrbitViewerCamera(float dx, float dy, float zoomDelta);
        void PanViewerCamera(float dx, float dy);
        void FlyViewerCamera(float rightUnits, float upUnits, float forwardUnits);
        bool IsArchiveDashboardVisible();
        bool GetDeepCollapseTree();
        void SetDeepCollapseTree(bool enable);
        bool GetAutoPlayAnimations();
        void SetAutoPlayAnimations(bool enable);
        int  GetFilteredFilesCount() { return mFilteredFiles ? scast<int>(mFilteredFiles->size()) : 0; }
        String^ GetSelectedTreeNodeFullPath();
        String^ GetExplorerMeshFoldersSummary();
        int  ExportFilteredFilesHeadless(String^ dstFolder, bool raw);
        String^ PerformUiActionJson(String^ action, String^ target, String^ value);
        array<Byte>^ CaptureScreenshotPng(String^ target);
    };
}
