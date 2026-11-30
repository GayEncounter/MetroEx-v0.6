#pragma once

namespace MetroEX {
    using namespace System;
    using namespace System::ComponentModel;
    using namespace System::Collections;
    using namespace System::Windows::Forms;
    using namespace System::Data;
    using namespace System::Drawing;

    /// <summary>
    /// Summary for DlgSettings
    /// </summary>
    public ref class DlgSettings : public System::Windows::Forms::Form {
    public:
        DlgSettings() {
            InitializeComponent();
            InitializeAnimationsTab();
            InitializeSoundTab();
            InitializeMcpTab();
            this->mToolTip = gcnew System::Windows::Forms::ToolTip();
            this->mToolTip->AutoPopDelay = 20000;
            this->mToolTip->InitialDelay = 260;
            this->mToolTip->ReshowDelay = 120;
            this->mToolTip->ShowAlways = true;
            this->btnOK->Tag = L"accent";
            MetroEXControls::MetroTheme::Apply(this);
            this->label2->BorderStyle = System::Windows::Forms::BorderStyle::None;
            this->label2->Width = 1;
            this->label2->BackColor = MetroEXControls::MetroTheme::BorderSubtle;
            this->lblTexDivider->BorderStyle = System::Windows::Forms::BorderStyle::None;
            this->lblTexDivider->Width = 1;
            this->lblTexDivider->BackColor = MetroEXControls::MetroTheme::BorderSubtle;
            this->lblTexBumpHorizDiv->BorderStyle = System::Windows::Forms::BorderStyle::None;
            this->lblTexBumpHorizDiv->Height = 1;
            this->lblTexBumpHorizDiv->BackColor = MetroEXControls::MetroTheme::BorderSubtle;
            this->lblMdlStage2Div->BorderStyle = System::Windows::Forms::BorderStyle::None;
            this->lblMdlStage2Div->Height = 1;
            this->lblMdlStage2Div->BackColor = MetroEXControls::MetroTheme::BorderSubtle;
            this->panel1->BackColor = MetroEXControls::MetroTheme::SurfaceBase;
            this->panel1->Padding = System::Windows::Forms::Padding(8, 4, 8, 4);
        }

    protected:
        /// <summary>
        /// Clean up any resources being used.
        /// </summary>
        ~DlgSettings() {
            if (mToolTip) {
                delete mToolTip;
                mToolTip = nullptr;
            }
            if (components) {
                delete components;
            }
        }
    private: System::Windows::Forms::TableLayoutPanel^  tableLayoutPanel1;
    private: MetroEXControls::DarkTabControl^  tabControl1;
    private: System::Windows::Forms::TabPage^  tabPageExport;
    private: System::Windows::Forms::Panel^  panel1;
    private: System::Windows::Forms::Button^  btnOK;

    private: System::Windows::Forms::Label^  label1;
    private: System::Windows::Forms::Button^  btnCancel;

    private: System::Windows::Forms::GroupBox^  groupBox3;
    private: System::Windows::Forms::RadioButton^  radioSndAsWAV;
    private: System::Windows::Forms::RadioButton^  radioSndAsOGG;
    private: System::Windows::Forms::Button^       btnJumpSoundSettings;
    private: System::Windows::Forms::Label^        lblSndSummary;
    private: System::Windows::Forms::GroupBox^  groupBox2;
    private: System::Windows::Forms::CheckBox^  chkMdlExportAnims;
    private: System::Windows::Forms::Button^    btnJumpAnimSettings;
    private: System::Windows::Forms::RadioButton^  radioMdlAsFBX;
    private: System::Windows::Forms::RadioButton^  radioMdlAsOBJ;
    private: System::Windows::Forms::GroupBox^  groupBox1;
    private: System::Windows::Forms::RadioButton^  radioTexAsPNG;
    private: System::Windows::Forms::RadioButton^  radioTexAsTGA;
    private: System::Windows::Forms::RadioButton^  radioTexAsLegacyDDS;
    private: System::Windows::Forms::RadioButton^  radioTexAsDDS;
    private: System::Windows::Forms::Label^        lblTexDivider;
    private: System::Windows::Forms::Label^        lblTexMipMode;
    private: MetroEXControls::DarkComboBox^        cmbTexMipMode;
    private: System::Windows::Forms::CheckBox^     chkTexExportFallbackLower;
    private: System::Windows::Forms::CheckBox^     chkTexRawFolderInclude;
    private: System::Windows::Forms::Label^        lblTexBumpHorizDiv;
    private: System::Windows::Forms::Label^        lblTexBumpSectionTitle;
    private: System::Windows::Forms::Label^        lblTexBumpHowItWorks;
    private: System::Windows::Forms::Button^       btnTexBumpHelp;
    private: System::Windows::Forms::Label^        lblTexBumpMode;
    private: MetroEXControls::DarkComboBox^        cmbTexBumpMode;
    private: System::Windows::Forms::Label^        lblTexNormalConv;
    private: MetroEXControls::DarkComboBox^        cmbTexNormalConvention;
    private: System::Windows::Forms::Label^        lblTexNormalStrength;
    private: MetroEXControls::DarkComboBox^        cmbTexNormalStrength;
    private: System::Windows::Forms::Label^        lblTexRoughnessMode;
    private: MetroEXControls::DarkComboBox^        cmbTexRoughnessFormula;
    private: System::Windows::Forms::Label^        lblTexPbrMaps;
    private: System::Windows::Forms::CheckBox^     chkTexPbrRoughness;
    private: System::Windows::Forms::CheckBox^     chkTexPbrSpecular;
    private: System::Windows::Forms::CheckBox^     chkTexPbrHeight;
    private: System::Windows::Forms::Label^        lblTexBumpInfo;
    private: System::Windows::Forms::Panel^        pnlTexBumpHelpOverlay;
    private: System::Windows::Forms::Panel^        pnlTexBumpHelpHeader;
    private: System::Windows::Forms::Label^        lblTexBumpHelpTitle;
    private: System::Windows::Forms::Button^       btnTexBumpHelpClose;
    private: System::Windows::Forms::Panel^        pnlTexBumpHelpScroll;
    private: System::Windows::Forms::Panel^        pnlTexBumpHelpContent;
    private: int                                   mHelpOverlayKind;
    private: bool                                  mSuppressTexMipEvents;
    private: System::Windows::Forms::CheckBox^  chkExportAskEveryTime;
    private: System::Windows::Forms::CheckBox^  chkMdlExcludeCollision;
    private: System::Windows::Forms::CheckBox^  chkMdlSaveWithTextures;
    private: System::Windows::Forms::Label^  label2;
    private: System::Windows::Forms::CheckBox^  chkMdlSaveSurfaceTextures;
    private: System::Windows::Forms::CheckBox^  chkMdlExportLods;
    private: System::Windows::Forms::Label^     lblMdlStage2Div;
    private: System::Windows::Forms::Label^     lblMdlScaleMode;
    private: MetroEXControls::DarkComboBox^     cmbMdlScaleMode;
    private: System::Windows::Forms::CheckBox^  chkMdlRelativeTexPaths;
    private: System::Windows::Forms::CheckBox^  chkMdlExportLocators;
    private: System::Windows::Forms::CheckBox^  chkMdlApplyBaseFacePose;
    private: System::Windows::Forms::CheckBox^  chkMdlExportUv1AndVao;
    private: System::Windows::Forms::CheckBox^  chkMdlBakePoseToObj;
    private: System::Windows::Forms::CheckBox^  chkMdlFolderSkipAuxMesh;
    private: System::Windows::Forms::Label^     lblMdlFolderAttachments;
    private: MetroEXControls::DarkComboBox^     cmbMdlFolderAttachments;
    private: System::Windows::Forms::Label^     lblMdlScaleInfo;
    private: System::Windows::Forms::GroupBox^  grpFolderAndGeneral;
    private: System::Windows::Forms::CheckBox^  chkPreserveArchivePaths;
    private: System::Windows::Forms::Label^     lblExportThreads;
    private: MetroEXControls::DarkComboBox^     cmbExportThreads;
    // Stage 4: Animations & FaceFX Tab
    private: System::Windows::Forms::TabPage^   tabPageAnims;
    private: System::Windows::Forms::GroupBox^  grpAnimSelection;
    private: System::Windows::Forms::Label^     lblAnimPolicy;
    private: MetroEXControls::DarkComboBox^     cmbAnimPolicy;
    private: System::Windows::Forms::Label^     lblAnimPackaging;
    private: MetroEXControls::DarkComboBox^     cmbAnimPackaging;
    private: System::Windows::Forms::Label^     lblAnimContentFilter;
    private: MetroEXControls::DarkComboBox^     cmbAnimContentFilter;
    private: System::Windows::Forms::Label^     lblAnimSelHint;
    private: System::Windows::Forms::CheckBox^  chkFolderDedupSkelAnims;
    private: System::Windows::Forms::Label^     lblSkelProfilesSummary;
    private: System::Windows::Forms::Button^    btnOpenSkelProfiles;
    private: System::Windows::Forms::GroupBox^  grpAnimLayers;
    private: System::Windows::Forms::CheckBox^  chkAnimInheritVp;
    private: System::Windows::Forms::Label^     lblAnimInheritHint;
    private: System::Windows::Forms::Label^     lblAnimRootMotion;
    private: MetroEXControls::DarkComboBox^     cmbAnimRootMotion;
    private: System::Windows::Forms::Label^     lblAnimPartition;
    private: MetroEXControls::DarkComboBox^     cmbAnimPartition;
    private: System::Windows::Forms::CheckBox^  chkAnimChunk34;
    private: System::Windows::Forms::CheckBox^  chkAnimFaceDelta;
    private: System::Windows::Forms::CheckBox^  chkAnimDrivenBones;
    private: System::Windows::Forms::CheckBox^  chkAnimHudDelta;
    private: System::Windows::Forms::CheckBox^  chkAnimAuxOverlay;
    private: System::Windows::Forms::GroupBox^  grpAnimFaceFX;
    private: System::Windows::Forms::Label^     lblFaceFxFps;
    private: MetroEXControls::DarkComboBox^     cmbFaceFxFps;
    private: System::Windows::Forms::CheckBox^  chkFaceFxLoopBody;
    private: System::Windows::Forms::CheckBox^  chkFaceFxIncludeHeadBone;
    private: System::Windows::Forms::CheckBox^  chkFaceFxExportAudio;
    // Advanced Sound / WAV DSP Tab
    private: System::Windows::Forms::TabPage^        tabPageSound;
    private: System::Windows::Forms::GroupBox^       grpSndFormat;
    private: System::Windows::Forms::Label^          lblSndHeaderHint;
    private: System::Windows::Forms::Label^          lblSndHowItWorks;
    private: System::Windows::Forms::Button^         btnSndHelp;
    private: System::Windows::Forms::Label^          lblSndPreset;
    private: MetroEXControls::DarkComboBox^          cmbSndPreset;
    private: System::Windows::Forms::Label^          lblSndSampleRate;
    private: MetroEXControls::DarkComboBox^          cmbSndSampleRate;
    private: System::Windows::Forms::Label^          lblSndChannels;
    private: MetroEXControls::DarkComboBox^          cmbSndChannels;
    private: System::Windows::Forms::Label^          lblSndBitDepth;
    private: MetroEXControls::DarkComboBox^          cmbSndBitDepth;
    private: System::Windows::Forms::GroupBox^       grpSndDsp;
    private: System::Windows::Forms::Label^          lblSndNormalize;
    private: MetroEXControls::DarkComboBox^          cmbSndNormalize;
    private: System::Windows::Forms::CheckBox^       chkSndRemoveDc;
    private: System::Windows::Forms::CheckBox^       chkSndTrimSilence;
    private: System::Windows::Forms::Label^          lblSndInfo;
    private: System::Windows::Forms::TabPage^   tabPageMcp;
    private: System::Windows::Forms::GroupBox^  grpUiAppearance;
    private: System::Windows::Forms::Label^     lblUiLanguage;
    private: MetroEXControls::DarkComboBox^     cmbUiLanguage;
    private: System::Windows::Forms::Label^     lblUiScale;
    private: MetroEXControls::DarkComboBox^     cmbUiScale;
    private: System::Windows::Forms::CheckBox^  chkUseMetroArchiveIcons;
    private: System::Windows::Forms::CheckBox^  chkUseNixieTelemetry;
    private: System::Windows::Forms::GroupBox^  grpExplorerBehavior;
    private: System::Windows::Forms::CheckBox^  chkDeepCollapseTree;
    private: System::Windows::Forms::CheckBox^  chkLogUserActions;
    private: System::Windows::Forms::CheckBox^  chkWriteSessionLog;
    private: System::Windows::Forms::CheckBox^  chkAutoSwitchObjectsToTextures;
    private: System::Windows::Forms::GroupBox^  grpMcpServer;
    private: System::Windows::Forms::CheckBox^  chkMcpEnabled;
    private: System::Windows::Forms::CheckBox^  chkMcpAutoStart;
    private: System::Windows::Forms::Label^     lblMcpPort;
    private: System::Windows::Forms::TextBox^   txtMcpPort;
    private: System::Windows::Forms::Label^     lblMcpEndpointHint;
    private: System::Windows::Forms::ToolTip^   mToolTip;


    protected:

    private:
        /// <summary>
        /// Required designer variable.
        /// </summary>
        System::ComponentModel::Container ^components;

#pragma region Windows Form Designer generated code
        /// <summary>
        /// Required method for Designer support - do not modify
        /// the contents of this method with the code editor.
        /// </summary>
        void InitializeComponent(void)
        {
            this->tableLayoutPanel1 = (gcnew System::Windows::Forms::TableLayoutPanel());
            this->tabControl1 = (gcnew MetroEXControls::DarkTabControl());
            this->tabPageExport = (gcnew System::Windows::Forms::TabPage());
            this->chkExportAskEveryTime = (gcnew System::Windows::Forms::CheckBox());
            this->groupBox3 = (gcnew System::Windows::Forms::GroupBox());
            this->radioSndAsWAV = (gcnew System::Windows::Forms::RadioButton());
            this->radioSndAsOGG = (gcnew System::Windows::Forms::RadioButton());
            this->btnJumpSoundSettings = (gcnew System::Windows::Forms::Button());
            this->lblSndSummary = (gcnew System::Windows::Forms::Label());
            this->groupBox2 = (gcnew System::Windows::Forms::GroupBox());
            this->chkMdlSaveSurfaceTextures = (gcnew System::Windows::Forms::CheckBox());
            this->chkMdlExcludeCollision = (gcnew System::Windows::Forms::CheckBox());
            this->chkMdlSaveWithTextures = (gcnew System::Windows::Forms::CheckBox());
            this->label2 = (gcnew System::Windows::Forms::Label());
            this->chkMdlExportAnims = (gcnew System::Windows::Forms::CheckBox());
            this->btnJumpAnimSettings = (gcnew System::Windows::Forms::Button());
            this->radioMdlAsFBX = (gcnew System::Windows::Forms::RadioButton());
            this->radioMdlAsOBJ = (gcnew System::Windows::Forms::RadioButton());
            this->groupBox1 = (gcnew System::Windows::Forms::GroupBox());
            this->radioTexAsPNG = (gcnew System::Windows::Forms::RadioButton());
            this->radioTexAsTGA = (gcnew System::Windows::Forms::RadioButton());
            this->radioTexAsLegacyDDS = (gcnew System::Windows::Forms::RadioButton());
            this->radioTexAsDDS = (gcnew System::Windows::Forms::RadioButton());
            this->lblTexDivider = (gcnew System::Windows::Forms::Label());
            this->lblTexMipMode = (gcnew System::Windows::Forms::Label());
            this->cmbTexMipMode = (gcnew MetroEXControls::DarkComboBox());
            this->chkTexExportFallbackLower = (gcnew System::Windows::Forms::CheckBox());
            this->chkTexRawFolderInclude = (gcnew System::Windows::Forms::CheckBox());
            this->lblTexBumpHorizDiv = (gcnew System::Windows::Forms::Label());
            this->lblTexBumpSectionTitle = (gcnew System::Windows::Forms::Label());
            this->lblTexBumpHowItWorks = (gcnew System::Windows::Forms::Label());
            this->btnTexBumpHelp = (gcnew System::Windows::Forms::Button());
            this->lblTexBumpMode = (gcnew System::Windows::Forms::Label());
            this->cmbTexBumpMode = (gcnew MetroEXControls::DarkComboBox());
            this->lblTexNormalConv = (gcnew System::Windows::Forms::Label());
            this->cmbTexNormalConvention = (gcnew MetroEXControls::DarkComboBox());
            this->lblTexNormalStrength = (gcnew System::Windows::Forms::Label());
            this->cmbTexNormalStrength = (gcnew MetroEXControls::DarkComboBox());
            this->lblTexRoughnessMode = (gcnew System::Windows::Forms::Label());
            this->cmbTexRoughnessFormula = (gcnew MetroEXControls::DarkComboBox());
            this->lblTexPbrMaps = (gcnew System::Windows::Forms::Label());
            this->chkTexPbrRoughness = (gcnew System::Windows::Forms::CheckBox());
            this->chkTexPbrSpecular = (gcnew System::Windows::Forms::CheckBox());
            this->chkTexPbrHeight = (gcnew System::Windows::Forms::CheckBox());
            this->lblTexBumpInfo = (gcnew System::Windows::Forms::Label());
            this->pnlTexBumpHelpOverlay = (gcnew System::Windows::Forms::Panel());
            this->pnlTexBumpHelpHeader = (gcnew System::Windows::Forms::Panel());
            this->lblTexBumpHelpTitle = (gcnew System::Windows::Forms::Label());
            this->btnTexBumpHelpClose = (gcnew System::Windows::Forms::Button());
            this->pnlTexBumpHelpScroll = (gcnew System::Windows::Forms::Panel());
            this->pnlTexBumpHelpContent = (gcnew System::Windows::Forms::Panel());
            this->mHelpOverlayKind = 0;
            this->mSuppressTexMipEvents = false;
            this->panel1 = (gcnew System::Windows::Forms::Panel());
            this->btnOK = (gcnew System::Windows::Forms::Button());
            this->label1 = (gcnew System::Windows::Forms::Label());
            this->btnCancel = (gcnew System::Windows::Forms::Button());
            this->chkMdlExportLods = (gcnew System::Windows::Forms::CheckBox());
            this->lblMdlStage2Div = (gcnew System::Windows::Forms::Label());
            this->lblMdlScaleMode = (gcnew System::Windows::Forms::Label());
            this->cmbMdlScaleMode = (gcnew MetroEXControls::DarkComboBox());
            this->chkMdlRelativeTexPaths = (gcnew System::Windows::Forms::CheckBox());
            this->chkMdlExportLocators = (gcnew System::Windows::Forms::CheckBox());
            this->chkMdlApplyBaseFacePose = (gcnew System::Windows::Forms::CheckBox());
            this->chkMdlExportUv1AndVao = (gcnew System::Windows::Forms::CheckBox());
            this->chkMdlBakePoseToObj = (gcnew System::Windows::Forms::CheckBox());
            this->chkMdlFolderSkipAuxMesh = (gcnew System::Windows::Forms::CheckBox());
            this->lblMdlFolderAttachments = (gcnew System::Windows::Forms::Label());
            this->cmbMdlFolderAttachments = (gcnew MetroEXControls::DarkComboBox());
            this->lblMdlScaleInfo = (gcnew System::Windows::Forms::Label());
            this->grpFolderAndGeneral = (gcnew System::Windows::Forms::GroupBox());
            this->chkPreserveArchivePaths = (gcnew System::Windows::Forms::CheckBox());
            this->chkFolderDedupSkelAnims = (gcnew System::Windows::Forms::CheckBox());
            this->lblExportThreads = (gcnew System::Windows::Forms::Label());
            this->cmbExportThreads = (gcnew MetroEXControls::DarkComboBox());
            this->tableLayoutPanel1->SuspendLayout();
            this->tabControl1->SuspendLayout();
            this->tabPageExport->SuspendLayout();
            this->grpFolderAndGeneral->SuspendLayout();
            this->groupBox3->SuspendLayout();
            this->groupBox2->SuspendLayout();
            this->groupBox1->SuspendLayout();
            this->panel1->SuspendLayout();
            this->SuspendLayout();
            // 
            // tableLayoutPanel1
            // 
            this->tableLayoutPanel1->ColumnCount = 1;
            this->tableLayoutPanel1->ColumnStyles->Add((gcnew System::Windows::Forms::ColumnStyle(System::Windows::Forms::SizeType::Percent,
                100)));
            this->tableLayoutPanel1->Controls->Add(this->tabControl1, 0, 0);
            this->tableLayoutPanel1->Controls->Add(this->panel1, 0, 1);
            this->tableLayoutPanel1->Dock = System::Windows::Forms::DockStyle::Fill;
            this->tableLayoutPanel1->Location = System::Drawing::Point(0, 0);
            this->tableLayoutPanel1->Margin = System::Windows::Forms::Padding(0);
            this->tableLayoutPanel1->Name = L"tableLayoutPanel1";
            this->tableLayoutPanel1->RowCount = 2;
            this->tableLayoutPanel1->RowStyles->Add((gcnew System::Windows::Forms::RowStyle(System::Windows::Forms::SizeType::Percent, 100)));
            this->tableLayoutPanel1->RowStyles->Add((gcnew System::Windows::Forms::RowStyle(System::Windows::Forms::SizeType::Absolute, 36)));
            this->tableLayoutPanel1->Size = System::Drawing::Size(516, 640);
            this->tableLayoutPanel1->TabIndex = 0;
            // 
            // tabControl1
            // 
            this->tabControl1->Controls->Add(this->tabPageExport);
            this->tabControl1->Dock = System::Windows::Forms::DockStyle::Fill;
            this->tabControl1->ItemSize = System::Drawing::Size(142, 26);
            this->tabControl1->Location = System::Drawing::Point(0, 0);
            this->tabControl1->Margin = System::Windows::Forms::Padding(0);
            this->tabControl1->Name = L"tabControl1";
            this->tabControl1->SelectedIndex = 0;
            this->tabControl1->Size = System::Drawing::Size(516, 604);
            this->tabControl1->TabIndex = 1;
            // 
            // tabPageExport
            // 
            this->tabPageExport->Controls->Add(this->grpFolderAndGeneral);
            this->tabPageExport->Controls->Add(this->groupBox3);
            this->tabPageExport->Controls->Add(this->groupBox2);
            this->tabPageExport->Controls->Add(this->groupBox1);
            this->tabPageExport->Location = System::Drawing::Point(4, 22);
            this->tabPageExport->Name = L"tabPageExport";
            this->tabPageExport->Padding = System::Windows::Forms::Padding(3);
            this->tabPageExport->Size = System::Drawing::Size(486, 362);
            this->tabPageExport->TabIndex = 0;
            this->tabPageExport->Text = L"Export options";
            this->tabPageExport->UseVisualStyleBackColor = false;
            //
            // grpFolderAndGeneral
            //
            this->grpFolderAndGeneral->Controls->Add(this->chkExportAskEveryTime);
            this->grpFolderAndGeneral->Controls->Add(this->cmbExportThreads);
            this->grpFolderAndGeneral->Controls->Add(this->lblExportThreads);
            this->grpFolderAndGeneral->Controls->Add(this->chkFolderDedupSkelAnims);
            this->grpFolderAndGeneral->Controls->Add(this->chkPreserveArchivePaths);
            this->grpFolderAndGeneral->Controls->Add(this->chkTexRawFolderInclude);
            this->grpFolderAndGeneral->Controls->Add(this->chkMdlFolderSkipAuxMesh);
            this->grpFolderAndGeneral->Controls->Add(this->cmbMdlFolderAttachments);
            this->grpFolderAndGeneral->Controls->Add(this->lblMdlFolderAttachments);
            this->grpFolderAndGeneral->Name = L"grpFolderAndGeneral";
            this->grpFolderAndGeneral->TabStop = false;
            this->grpFolderAndGeneral->Text = L"Folder Export & General:";
            // 
            // chkExportAskEveryTime
            // 
            this->chkExportAskEveryTime->AutoSize = true;
            this->chkExportAskEveryTime->Location = System::Drawing::Point(15, 336);
            this->chkExportAskEveryTime->Name = L"chkExportAskEveryTime";
            this->chkExportAskEveryTime->Size = System::Drawing::Size(168, 17);
            this->chkExportAskEveryTime->TabIndex = 6;
            this->chkExportAskEveryTime->Text = L"Show this dialog before export";
            this->chkExportAskEveryTime->UseVisualStyleBackColor = true;
            this->chkPreserveArchivePaths->Name = L"chkPreserveArchivePaths";
            this->chkPreserveArchivePaths->UseMnemonic = false;
            this->chkPreserveArchivePaths->UseVisualStyleBackColor = true;
            this->chkFolderDedupSkelAnims->Name = L"chkFolderDedupSkelAnims";
            this->chkFolderDedupSkelAnims->UseMnemonic = false;
            this->chkFolderDedupSkelAnims->UseVisualStyleBackColor = true;
            // 
            // groupBox3
            // 
            this->groupBox3->Controls->Add(this->lblSndSummary);
            this->groupBox3->Controls->Add(this->btnJumpSoundSettings);
            this->groupBox3->Controls->Add(this->radioSndAsWAV);
            this->groupBox3->Controls->Add(this->radioSndAsOGG);
            this->groupBox3->Location = System::Drawing::Point(8, 256);
            this->groupBox3->Name = L"groupBox3";
            this->groupBox3->Size = System::Drawing::Size(467, 71);
            this->groupBox3->TabIndex = 5;
            this->groupBox3->TabStop = false;
            this->groupBox3->Text = L"Sounds options:";
            // 
            // radioSndAsWAV
            // 
            this->radioSndAsWAV->AutoSize = true;
            this->radioSndAsWAV->Location = System::Drawing::Point(7, 44);
            this->radioSndAsWAV->Name = L"radioSndAsWAV";
            this->radioSndAsWAV->Size = System::Drawing::Size(97, 17);
            this->radioSndAsWAV->TabIndex = 1;
            this->radioSndAsWAV->TabStop = true;
            this->radioSndAsWAV->Text = L"Export as WAV";
            this->radioSndAsWAV->UseVisualStyleBackColor = true;
            this->radioSndAsWAV->CheckedChanged += gcnew System::EventHandler(this, &DlgSettings::SoundFormat_Changed);
            // 
            // radioSndAsOGG
            // 
            this->radioSndAsOGG->AutoSize = true;
            this->radioSndAsOGG->Checked = true;
            this->radioSndAsOGG->Location = System::Drawing::Point(7, 20);
            this->radioSndAsOGG->Name = L"radioSndAsOGG";
            this->radioSndAsOGG->Size = System::Drawing::Size(96, 17);
            this->radioSndAsOGG->TabIndex = 0;
            this->radioSndAsOGG->TabStop = true;
            this->radioSndAsOGG->Text = L"Export as OGG";
            this->radioSndAsOGG->UseVisualStyleBackColor = true;
            this->radioSndAsOGG->CheckedChanged += gcnew System::EventHandler(this, &DlgSettings::SoundFormat_Changed);
            //
            // btnJumpSoundSettings / lblSndSummary
            //
            this->btnJumpSoundSettings->Name = L"btnJumpSoundSettings";
            this->btnJumpSoundSettings->Text = L"Configure WAV ->";
            this->btnJumpSoundSettings->UseMnemonic = false;
            this->btnJumpSoundSettings->TabStop = false;
            this->btnJumpSoundSettings->Click += gcnew System::EventHandler(this, &DlgSettings::btnJumpSoundSettings_Click);
            this->lblSndSummary->AutoSize = false;
            this->lblSndSummary->Name = L"lblSndSummary";
            this->lblSndSummary->Tag = L"muted";
            this->lblSndSummary->UseMnemonic = false;
            this->lblSndSummary->Text = L"";
            // 
            // groupBox2
            // 
            this->groupBox2->Controls->Add(this->lblMdlScaleInfo);
            this->groupBox2->Controls->Add(this->chkMdlBakePoseToObj);
            this->groupBox2->Controls->Add(this->chkMdlExportUv1AndVao);
            this->groupBox2->Controls->Add(this->chkMdlExportLocators);
            this->groupBox2->Controls->Add(this->chkMdlRelativeTexPaths);
            this->groupBox2->Controls->Add(this->cmbMdlScaleMode);
            this->groupBox2->Controls->Add(this->lblMdlScaleMode);
            this->groupBox2->Controls->Add(this->lblMdlStage2Div);
            this->groupBox2->Controls->Add(this->chkMdlExportLods);
            this->groupBox2->Controls->Add(this->chkMdlSaveSurfaceTextures);
            this->groupBox2->Controls->Add(this->chkMdlExcludeCollision);
            this->groupBox2->Controls->Add(this->chkMdlSaveWithTextures);
            this->groupBox2->Controls->Add(this->label2);
            this->groupBox2->Controls->Add(this->btnJumpAnimSettings);
            this->groupBox2->Controls->Add(this->chkMdlExportAnims);
            this->groupBox2->Controls->Add(this->radioMdlAsFBX);
            this->groupBox2->Controls->Add(this->radioMdlAsOBJ);
            this->groupBox2->Location = System::Drawing::Point(9, 130);
            this->groupBox2->Name = L"groupBox2";
            this->groupBox2->Size = System::Drawing::Size(467, 120);
            this->groupBox2->TabIndex = 4;
            this->groupBox2->TabStop = false;
            this->groupBox2->Text = L"Models options:";
            // 
            // chkMdlSaveSurfaceTextures
            // 
            this->chkMdlSaveSurfaceTextures->AutoSize = true;
            this->chkMdlSaveSurfaceTextures->Location = System::Drawing::Point(242, 68);
            this->chkMdlSaveSurfaceTextures->Name = L"chkMdlSaveSurfaceTextures";
            this->chkMdlSaveSurfaceTextures->Size = System::Drawing::Size(142, 17);
            this->chkMdlSaveSurfaceTextures->TabIndex = 7;
            this->chkMdlSaveSurfaceTextures->Text = L"Save all surface textures";
            this->chkMdlSaveSurfaceTextures->UseVisualStyleBackColor = true;
            // 
            // chkMdlExcludeCollision
            // 
            this->chkMdlExcludeCollision->AutoSize = true;
            this->chkMdlExcludeCollision->Location = System::Drawing::Point(242, 44);
            this->chkMdlExcludeCollision->Name = L"chkMdlExcludeCollision";
            this->chkMdlExcludeCollision->Size = System::Drawing::Size(150, 17);
            this->chkMdlExcludeCollision->TabIndex = 6;
            this->chkMdlExcludeCollision->Text = L"Exclude collision geometry";
            this->chkMdlExcludeCollision->UseVisualStyleBackColor = true;
            // 
            // chkMdlSaveWithTextures
            // 
            this->chkMdlSaveWithTextures->AutoSize = true;
            this->chkMdlSaveWithTextures->Checked = true;
            this->chkMdlSaveWithTextures->CheckState = System::Windows::Forms::CheckState::Checked;
            this->chkMdlSaveWithTextures->Location = System::Drawing::Point(242, 20);
            this->chkMdlSaveWithTextures->Name = L"chkMdlSaveWithTextures";
            this->chkMdlSaveWithTextures->Size = System::Drawing::Size(113, 17);
            this->chkMdlSaveWithTextures->TabIndex = 5;
            this->chkMdlSaveWithTextures->Text = L"Save with textures";
            this->chkMdlSaveWithTextures->UseVisualStyleBackColor = true;
            this->chkMdlSaveWithTextures->CheckedChanged += gcnew System::EventHandler(this, &DlgSettings::MdlOptions_Changed);
            // 
            // label2
            // 
            this->label2->BorderStyle = System::Windows::Forms::BorderStyle::Fixed3D;
            this->label2->Location = System::Drawing::Point(233, 9);
            this->label2->Name = L"label2";
            this->label2->Size = System::Drawing::Size(2, 106);
            this->label2->TabIndex = 4;
            // 
            // btnJumpAnimSettings
            // 
            this->btnJumpAnimSettings->Name = L"btnJumpAnimSettings";
            this->btnJumpAnimSettings->Text = L"Anim & FaceFX ->";
            this->btnJumpAnimSettings->UseMnemonic = false;
            this->btnJumpAnimSettings->TabStop = false;
            this->btnJumpAnimSettings->Click += gcnew System::EventHandler(this, &DlgSettings::btnJumpAnimSettings_Click);
            // 
            // chkMdlExportAnims
            // 
            this->chkMdlExportAnims->AutoSize = true;
            this->chkMdlExportAnims->Checked = true;
            this->chkMdlExportAnims->CheckState = System::Windows::Forms::CheckState::Checked;
            this->chkMdlExportAnims->Location = System::Drawing::Point(7, 68);
            this->chkMdlExportAnims->Name = L"chkMdlExportAnims";
            this->chkMdlExportAnims->Size = System::Drawing::Size(109, 17);
            this->chkMdlExportAnims->TabIndex = 2;
            this->chkMdlExportAnims->Text = L"Export animations";
            this->chkMdlExportAnims->UseVisualStyleBackColor = true;
            this->chkMdlExportAnims->CheckedChanged += gcnew System::EventHandler(this, &DlgSettings::MdlOptions_Changed);
            // 
            // radioMdlAsFBX
            // 
            this->radioMdlAsFBX->AutoSize = true;
            this->radioMdlAsFBX->Location = System::Drawing::Point(7, 44);
            this->radioMdlAsFBX->Name = L"radioMdlAsFBX";
            this->radioMdlAsFBX->Size = System::Drawing::Size(92, 17);
            this->radioMdlAsFBX->TabIndex = 1;
            this->radioMdlAsFBX->TabStop = true;
            this->radioMdlAsFBX->Text = L"Export as FBX";
            this->radioMdlAsFBX->UseVisualStyleBackColor = true;
            this->radioMdlAsFBX->CheckedChanged += gcnew System::EventHandler(this, &DlgSettings::MdlOptions_Changed);
            // 
            // radioMdlAsOBJ
            // 
            this->radioMdlAsOBJ->AutoSize = true;
            this->radioMdlAsOBJ->Checked = true;
            this->radioMdlAsOBJ->Location = System::Drawing::Point(7, 20);
            this->radioMdlAsOBJ->Name = L"radioMdlAsOBJ";
            this->radioMdlAsOBJ->Size = System::Drawing::Size(92, 17);
            this->radioMdlAsOBJ->TabIndex = 0;
            this->radioMdlAsOBJ->TabStop = true;
            this->radioMdlAsOBJ->Text = L"Export as OBJ";
            this->radioMdlAsOBJ->UseVisualStyleBackColor = true;
            this->radioMdlAsOBJ->CheckedChanged += gcnew System::EventHandler(this, &DlgSettings::MdlOptions_Changed);
            //
            // Stage 2 Models sub-section controls
            //
            this->lblMdlStage2Div->Name = L"lblMdlStage2Div";
            this->lblMdlStage2Div->Location = System::Drawing::Point(12, 114);
            this->lblMdlStage2Div->Size = System::Drawing::Size(440, 1);
            this->lblMdlStage2Div->Text = L"";

            this->lblMdlScaleMode->AutoSize = true;
            this->lblMdlScaleMode->Name = L"lblMdlScaleMode";
            this->lblMdlScaleMode->Text = L"Scale:";

            this->cmbMdlScaleMode->DropDownStyle = System::Windows::Forms::ComboBoxStyle::DropDownList;
            this->cmbMdlScaleMode->Name = L"cmbMdlScaleMode";
            this->cmbMdlScaleMode->Size = System::Drawing::Size(280, 23);
            this->cmbMdlScaleMode->SelectedIndexChanged += gcnew System::EventHandler(this, &DlgSettings::MdlStage2Options_Changed);

            this->chkMdlRelativeTexPaths->AutoSize = false;
            this->chkMdlRelativeTexPaths->Checked = true;
            this->chkMdlRelativeTexPaths->Name = L"chkMdlRelativeTexPaths";
            this->chkMdlRelativeTexPaths->Text = L"Relative texture paths";
            this->chkMdlRelativeTexPaths->UseVisualStyleBackColor = true;

            this->chkMdlExportLocators->AutoSize = false;
            this->chkMdlExportLocators->Checked = true;
            this->chkMdlExportLocators->Name = L"chkMdlExportLocators";
            this->chkMdlExportLocators->Text = L"Locators (loc_*) && aux_bones (FBX)";
            this->chkMdlExportLocators->UseVisualStyleBackColor = true;

            this->chkMdlApplyBaseFacePose->AutoSize = false;
            this->chkMdlApplyBaseFacePose->Checked = true;
            this->chkMdlApplyBaseFacePose->Name = L"chkMdlApplyBaseFacePose";
            this->chkMdlApplyBaseFacePose->Text = L"Apply character face pose (Chunk 34)";
            this->chkMdlApplyBaseFacePose->UseVisualStyleBackColor = true;

            this->chkMdlExportUv1AndVao->AutoSize = false;
            this->chkMdlExportUv1AndVao->Checked = true;
            this->chkMdlExportUv1AndVao->Name = L"chkMdlExportUv1AndVao";
            this->chkMdlExportUv1AndVao->Text = L"UV1 && Vertex AO (VAO) in FBX";
            this->chkMdlExportUv1AndVao->UseVisualStyleBackColor = true;

            this->chkMdlBakePoseToObj->AutoSize = false;
            this->chkMdlBakePoseToObj->Checked = false;
            this->chkMdlBakePoseToObj->Name = L"chkMdlBakePoseToObj";
            this->chkMdlBakePoseToObj->Text = L"Bake current viewport pose to OBJ";
            this->chkMdlBakePoseToObj->UseVisualStyleBackColor = true;

            this->chkMdlFolderSkipAuxMesh->AutoSize = false;
            this->chkMdlFolderSkipAuxMesh->Checked = true;
            this->chkMdlFolderSkipAuxMesh->Name = L"chkMdlFolderSkipAuxMesh";
            this->chkMdlFolderSkipAuxMesh->Text = L"Skip raw .mesh on folder convert";
            this->chkMdlFolderSkipAuxMesh->UseVisualStyleBackColor = true;
            //
            // lblMdlFolderAttachments
            //
            this->lblMdlFolderAttachments->AutoSize = true;
            this->lblMdlFolderAttachments->Name = L"lblMdlFolderAttachments";
            this->lblMdlFolderAttachments->Text = L"Folder attachments:";
            //
            // cmbMdlFolderAttachments
            //
            this->cmbMdlFolderAttachments->DropDownStyle = System::Windows::Forms::ComboBoxStyle::DropDownList;
            this->cmbMdlFolderAttachments->Name = L"cmbMdlFolderAttachments";
            this->cmbMdlFolderAttachments->Size = System::Drawing::Size(280, 23);

            this->lblMdlScaleInfo->AutoSize = false;
            this->lblMdlScaleInfo->UseMnemonic = false;
            this->lblMdlScaleInfo->Name = L"lblMdlScaleInfo";
            this->lblMdlScaleInfo->Tag = L"muted";
            this->lblMdlScaleInfo->Text = L"";
            //
            // lblExportThreads / cmbExportThreads
            //
            this->lblExportThreads->AutoSize = true;
            this->lblExportThreads->Name = L"lblExportThreads";
            this->lblExportThreads->Text = L"Export threads:";
            this->cmbExportThreads->DropDownStyle = System::Windows::Forms::ComboBoxStyle::DropDownList;
            this->cmbExportThreads->Name = L"cmbExportThreads";
            this->cmbExportThreads->Size = System::Drawing::Size(220, 23);
            // 
            // groupBox1
            // 
            this->groupBox1->Controls->Add(this->lblTexBumpInfo);
            this->groupBox1->Controls->Add(this->chkTexPbrHeight);
            this->groupBox1->Controls->Add(this->chkTexPbrSpecular);
            this->groupBox1->Controls->Add(this->chkTexPbrRoughness);
            this->groupBox1->Controls->Add(this->lblTexPbrMaps);
            this->groupBox1->Controls->Add(this->cmbTexRoughnessFormula);
            this->groupBox1->Controls->Add(this->lblTexRoughnessMode);
            this->groupBox1->Controls->Add(this->cmbTexNormalStrength);
            this->groupBox1->Controls->Add(this->lblTexNormalStrength);
            this->groupBox1->Controls->Add(this->cmbTexNormalConvention);
            this->groupBox1->Controls->Add(this->lblTexNormalConv);
            this->groupBox1->Controls->Add(this->cmbTexBumpMode);
            this->groupBox1->Controls->Add(this->lblTexBumpMode);
            this->groupBox1->Controls->Add(this->btnTexBumpHelp);
            this->groupBox1->Controls->Add(this->lblTexBumpHowItWorks);
            this->groupBox1->Controls->Add(this->lblTexBumpSectionTitle);
            this->groupBox1->Controls->Add(this->lblTexBumpHorizDiv);
            this->groupBox1->Controls->Add(this->chkTexExportFallbackLower);
            this->groupBox1->Controls->Add(this->cmbTexMipMode);
            this->groupBox1->Controls->Add(this->lblTexMipMode);
            this->groupBox1->Controls->Add(this->lblTexDivider);
            this->groupBox1->Controls->Add(this->radioTexAsPNG);
            this->groupBox1->Controls->Add(this->radioTexAsTGA);
            this->groupBox1->Controls->Add(this->radioTexAsLegacyDDS);
            this->groupBox1->Controls->Add(this->radioTexAsDDS);
            this->groupBox1->Location = System::Drawing::Point(8, 6);
            this->groupBox1->Name = L"groupBox1";
            this->groupBox1->Size = System::Drawing::Size(468, 250);
            this->groupBox1->TabIndex = 3;
            this->groupBox1->TabStop = false;
            this->groupBox1->Text = L"Textures options:";
            //
            // 4A _bump conversion controls
            //
            this->lblTexBumpHorizDiv->Name = L"lblTexBumpHorizDiv";
            this->lblTexBumpHorizDiv->Size = System::Drawing::Size(440, 1);
            this->lblTexBumpSectionTitle->AutoSize = true;
            this->lblTexBumpSectionTitle->Name = L"lblTexBumpSectionTitle";
            this->lblTexBumpSectionTitle->Tag = L"muted";
            this->lblTexBumpSectionTitle->UseMnemonic = false;
            this->lblTexBumpSectionTitle->Text = L"4A _BUMP -> NORMAL & PBR";
            this->lblTexBumpHowItWorks->AutoSize = true;
            this->lblTexBumpHowItWorks->Name = L"lblTexBumpHowItWorks";
            this->lblTexBumpHowItWorks->Tag = L"muted";
            this->lblTexBumpHowItWorks->Cursor = System::Windows::Forms::Cursors::Hand;
            this->lblTexBumpHowItWorks->Text = L"How does this work?";
            this->lblTexBumpHowItWorks->Click += gcnew System::EventHandler(this, &DlgSettings::btnTexBumpHelp_Click);
            this->btnTexBumpHelp->Name = L"btnTexBumpHelp";
            this->btnTexBumpHelp->Text = L"?";
            this->btnTexBumpHelp->Cursor = System::Windows::Forms::Cursors::Hand;
            this->btnTexBumpHelp->TabStop = false;
            this->btnTexBumpHelp->UseVisualStyleBackColor = false;
            this->btnTexBumpHelp->Click += gcnew System::EventHandler(this, &DlgSettings::btnTexBumpHelp_Click);
            this->lblTexBumpMode->AutoSize = true;
            this->lblTexBumpMode->Name = L"lblTexBumpMode";
            this->lblTexBumpMode->Text = L"4A _bump:";
            this->cmbTexBumpMode->DropDownStyle = System::Windows::Forms::ComboBoxStyle::DropDownList;
            this->cmbTexBumpMode->Name = L"cmbTexBumpMode";
            this->cmbTexBumpMode->SelectedIndexChanged += gcnew System::EventHandler(this, &DlgSettings::TexBumpOptions_Changed);
            this->lblTexNormalConv->AutoSize = true;
            this->lblTexNormalConv->Name = L"lblTexNormalConv";
            this->lblTexNormalConv->Text = L"Normal Y:";
            this->cmbTexNormalConvention->DropDownStyle = System::Windows::Forms::ComboBoxStyle::DropDownList;
            this->cmbTexNormalConvention->Name = L"cmbTexNormalConvention";
            this->cmbTexNormalConvention->SelectedIndexChanged += gcnew System::EventHandler(this, &DlgSettings::TexBumpOptions_Changed);
            this->lblTexNormalStrength->AutoSize = true;
            this->lblTexNormalStrength->Name = L"lblTexNormalStrength";
            this->lblTexNormalStrength->Text = L"Strength:";
            this->cmbTexNormalStrength->DropDownStyle = System::Windows::Forms::ComboBoxStyle::DropDownList;
            this->cmbTexNormalStrength->Name = L"cmbTexNormalStrength";
            this->cmbTexNormalStrength->SelectedIndexChanged += gcnew System::EventHandler(this, &DlgSettings::TexBumpOptions_Changed);
            this->lblTexRoughnessMode->AutoSize = true;
            this->lblTexRoughnessMode->Name = L"lblTexRoughnessMode";
            this->lblTexRoughnessMode->Text = L"Roughness:";
            this->cmbTexRoughnessFormula->DropDownStyle = System::Windows::Forms::ComboBoxStyle::DropDownList;
            this->cmbTexRoughnessFormula->Name = L"cmbTexRoughnessFormula";
            this->cmbTexRoughnessFormula->SelectedIndexChanged += gcnew System::EventHandler(this, &DlgSettings::TexBumpOptions_Changed);
            this->lblTexPbrMaps->AutoSize = true;
            this->lblTexPbrMaps->Name = L"lblTexPbrMaps";
            this->lblTexPbrMaps->Text = L"PBR maps:";
            this->chkTexPbrRoughness->AutoSize = true;
            this->chkTexPbrRoughness->Name = L"chkTexPbrRoughness";
            this->chkTexPbrRoughness->Text = L"Roughness";
            this->chkTexPbrRoughness->UseVisualStyleBackColor = true;
            this->chkTexPbrRoughness->CheckedChanged += gcnew System::EventHandler(this, &DlgSettings::TexBumpOptions_Changed);
            this->chkTexPbrSpecular->AutoSize = true;
            this->chkTexPbrSpecular->Name = L"chkTexPbrSpecular";
            this->chkTexPbrSpecular->Text = L"Specular (G)";
            this->chkTexPbrSpecular->UseVisualStyleBackColor = true;
            this->chkTexPbrSpecular->CheckedChanged += gcnew System::EventHandler(this, &DlgSettings::TexBumpOptions_Changed);
            this->chkTexPbrHeight->AutoSize = true;
            this->chkTexPbrHeight->Name = L"chkTexPbrHeight";
            this->chkTexPbrHeight->Text = L"Height (A)";
            this->chkTexPbrHeight->UseVisualStyleBackColor = true;
            this->chkTexPbrHeight->CheckedChanged += gcnew System::EventHandler(this, &DlgSettings::TexBumpOptions_Changed);
            this->lblTexBumpInfo->AutoSize = false;
            this->lblTexBumpInfo->UseMnemonic = false;
            this->lblTexBumpInfo->Name = L"lblTexBumpInfo";
            this->lblTexBumpInfo->Tag = L"muted";
            this->lblTexBumpInfo->Text = L"";
            //
            // lblTexDivider
            //
            this->lblTexDivider->BorderStyle = System::Windows::Forms::BorderStyle::Fixed3D;
            this->lblTexDivider->Location = System::Drawing::Point(233, 9);
            this->lblTexDivider->Name = L"lblTexDivider";
            this->lblTexDivider->Size = System::Drawing::Size(2, 102);
            this->lblTexDivider->TabIndex = 4;
            //
            // lblTexMipMode / cmbTexMipMode
            //
            this->lblTexMipMode->AutoSize = true;
            this->lblTexMipMode->Name = L"lblTexMipMode";
            this->lblTexMipMode->UseMnemonic = false;
            this->lblTexMipMode->Text = L"Mipmap export:";
            this->cmbTexMipMode->DropDownStyle = System::Windows::Forms::ComboBoxStyle::DropDownList;
            this->cmbTexMipMode->Name = L"cmbTexMipMode";
            this->cmbTexMipMode->Size = System::Drawing::Size(220, 23);
            this->cmbTexMipMode->SelectedIndexChanged += gcnew System::EventHandler(this, &DlgSettings::cmbTexMipMode_SelectedIndexChanged);
            //
            // chkTexExportFallbackLower
            //
            this->chkTexExportFallbackLower->AutoSize = false;
            this->chkTexExportFallbackLower->Location = System::Drawing::Point(254, 68);
            this->chkTexExportFallbackLower->Name = L"chkTexExportFallbackLower";
            this->chkTexExportFallbackLower->Size = System::Drawing::Size(208, 38);
            this->chkTexExportFallbackLower->TabIndex = 7;
            this->chkTexExportFallbackLower->Text = L"Fallback to lower if missing";
            this->chkTexExportFallbackLower->UseVisualStyleBackColor = true;
            //
            // chkTexRawFolderInclude
            //
            this->chkTexRawFolderInclude->AutoSize = false;
            this->chkTexRawFolderInclude->Checked = true;
            this->chkTexRawFolderInclude->Location = System::Drawing::Point(242, 96);
            this->chkTexRawFolderInclude->Name = L"chkTexRawFolderInclude";
            this->chkTexRawFolderInclude->Size = System::Drawing::Size(220, 24);
            this->chkTexRawFolderInclude->TabIndex = 8;
            this->chkTexRawFolderInclude->Text = L"Raw folder export: include textures";
            this->chkTexRawFolderInclude->UseVisualStyleBackColor = true;
            // 
            // radioTexAsPNG
            // 
            this->radioTexAsPNG->AutoSize = true;
            this->radioTexAsPNG->Location = System::Drawing::Point(7, 92);
            this->radioTexAsPNG->Name = L"radioTexAsPNG";
            this->radioTexAsPNG->Size = System::Drawing::Size(95, 17);
            this->radioTexAsPNG->TabIndex = 3;
            this->radioTexAsPNG->Text = L"Export as PNG";
            this->radioTexAsPNG->UseVisualStyleBackColor = true;
            // 
            // radioTexAsTGA
            // 
            this->radioTexAsTGA->AutoSize = true;
            this->radioTexAsTGA->Location = System::Drawing::Point(7, 68);
            this->radioTexAsTGA->Name = L"radioTexAsTGA";
            this->radioTexAsTGA->Size = System::Drawing::Size(94, 17);
            this->radioTexAsTGA->TabIndex = 2;
            this->radioTexAsTGA->Text = L"Export as TGA";
            this->radioTexAsTGA->UseVisualStyleBackColor = true;
            // 
            // radioTexAsLegacyDDS
            // 
            this->radioTexAsLegacyDDS->AutoSize = true;
            this->radioTexAsLegacyDDS->Location = System::Drawing::Point(7, 44);
            this->radioTexAsLegacyDDS->Name = L"radioTexAsLegacyDDS";
            this->radioTexAsLegacyDDS->Size = System::Drawing::Size(129, 17);
            this->radioTexAsLegacyDDS->TabIndex = 1;
            this->radioTexAsLegacyDDS->Text = L"Export as legacy DDS";
            this->radioTexAsLegacyDDS->UseVisualStyleBackColor = true;
            // 
            // radioTexAsDDS
            // 
            this->radioTexAsDDS->AutoSize = true;
            this->radioTexAsDDS->Checked = true;
            this->radioTexAsDDS->Location = System::Drawing::Point(7, 20);
            this->radioTexAsDDS->Name = L"radioTexAsDDS";
            this->radioTexAsDDS->Size = System::Drawing::Size(95, 17);
            this->radioTexAsDDS->TabIndex = 0;
            this->radioTexAsDDS->TabStop = true;
            this->radioTexAsDDS->Text = L"Export as DDS";
            this->radioTexAsDDS->UseVisualStyleBackColor = true;
            // 
            // panel1
            // 
            this->panel1->Controls->Add(this->btnOK);
            this->panel1->Controls->Add(this->label1);
            this->panel1->Controls->Add(this->btnCancel);
            this->panel1->Dock = System::Windows::Forms::DockStyle::Fill;
            this->panel1->Location = System::Drawing::Point(0, 388);
            this->panel1->Margin = System::Windows::Forms::Padding(0, 0, 3, 0);
            this->panel1->Name = L"panel1";
            this->panel1->Size = System::Drawing::Size(491, 25);
            this->panel1->TabIndex = 2;
            // 
            // btnOK
            // 
            this->btnOK->Dock = System::Windows::Forms::DockStyle::Right;
            this->btnOK->Location = System::Drawing::Point(335, 0);
            this->btnOK->Margin = System::Windows::Forms::Padding(3, 3, 5, 3);
            this->btnOK->Name = L"btnOK";
            this->btnOK->Size = System::Drawing::Size(75, 25);
            this->btnOK->TabIndex = 1;
            this->btnOK->Text = L"OK";
            this->btnOK->UseVisualStyleBackColor = true;
            this->btnOK->Click += gcnew System::EventHandler(this, &DlgSettings::btnOK_Click);
            // 
            // label1
            // 
            this->label1->Dock = System::Windows::Forms::DockStyle::Right;
            this->label1->Location = System::Drawing::Point(410, 0);
            this->label1->Name = L"label1";
            this->label1->Size = System::Drawing::Size(6, 25);
            this->label1->TabIndex = 2;
            this->label1->Text = L"";
            // 
            // btnCancel
            // 
            this->btnCancel->Dock = System::Windows::Forms::DockStyle::Right;
            this->btnCancel->Location = System::Drawing::Point(416, 0);
            this->btnCancel->Name = L"btnCancel";
            this->btnCancel->Size = System::Drawing::Size(75, 25);
            this->btnCancel->TabIndex = 0;
            this->btnCancel->Text = L"Cancel";
            this->btnCancel->UseVisualStyleBackColor = true;
            this->btnCancel->Click += gcnew System::EventHandler(this, &DlgSettings::btnCancel_Click);
            // 
            // chkMdlExportLods
            // 
            this->chkMdlExportLods->AutoSize = true;
            this->chkMdlExportLods->Location = System::Drawing::Point(242, 91);
            this->chkMdlExportLods->Name = L"chkMdlExportLods";
            this->chkMdlExportLods->Size = System::Drawing::Size(78, 17);
            this->chkMdlExportLods->TabIndex = 8;
            this->chkMdlExportLods->Text = L"Export lods";
            this->chkMdlExportLods->UseVisualStyleBackColor = true;
            // 
            // DlgSettings
            // 
            this->AutoScaleDimensions = System::Drawing::SizeF(6, 13);
            this->AutoScaleMode = System::Windows::Forms::AutoScaleMode::Font;
            this->ClientSize = System::Drawing::Size(516, 640);
            this->Controls->Add(this->tableLayoutPanel1);
            // Embedded inline help pop-up overlay (non-separate window)
            this->pnlTexBumpHelpOverlay->Name = L"pnlTexBumpHelpOverlay";
            this->pnlTexBumpHelpOverlay->Visible = false;
            this->pnlTexBumpHelpOverlay->Padding = System::Windows::Forms::Padding(1);
            this->pnlTexBumpHelpOverlay->Paint += gcnew System::Windows::Forms::PaintEventHandler(this, &DlgSettings::pnlTexBumpHelpOverlay_Paint);
            this->pnlTexBumpHelpHeader->Name = L"pnlTexBumpHelpHeader";
            this->lblTexBumpHelpTitle->AutoSize = false;
            this->lblTexBumpHelpTitle->Name = L"lblTexBumpHelpTitle";
            this->lblTexBumpHelpTitle->UseMnemonic = false;
            this->lblTexBumpHelpTitle->TextAlign = System::Drawing::ContentAlignment::MiddleLeft;
            this->btnTexBumpHelpClose->Name = L"btnTexBumpHelpClose";
            this->btnTexBumpHelpClose->Text = L"×";
            this->btnTexBumpHelpClose->Cursor = System::Windows::Forms::Cursors::Hand;
            this->btnTexBumpHelpClose->TabStop = false;
            this->btnTexBumpHelpClose->Click += gcnew System::EventHandler(this, &DlgSettings::btnTexBumpHelpClose_Click);
            this->pnlTexBumpHelpHeader->Controls->Add(this->lblTexBumpHelpTitle);
            this->pnlTexBumpHelpHeader->Controls->Add(this->btnTexBumpHelpClose);
            this->pnlTexBumpHelpScroll->Name = L"pnlTexBumpHelpScroll";
            this->pnlTexBumpHelpScroll->AutoScroll = true;
            this->pnlTexBumpHelpContent->Name = L"pnlTexBumpHelpContent";
            this->pnlTexBumpHelpContent->Paint += gcnew System::Windows::Forms::PaintEventHandler(this, &DlgSettings::pnlTexBumpHelpContent_Paint);
            this->pnlTexBumpHelpScroll->Controls->Add(this->pnlTexBumpHelpContent);
            this->pnlTexBumpHelpOverlay->Controls->Add(this->pnlTexBumpHelpHeader);
            this->pnlTexBumpHelpOverlay->Controls->Add(this->pnlTexBumpHelpScroll);
            this->Controls->Add(this->pnlTexBumpHelpOverlay);
            this->pnlTexBumpHelpOverlay->BringToFront();
            this->tabControl1->SelectedIndexChanged += gcnew System::EventHandler(this, &DlgSettings::tabControl1_SelectedIndexChanged);
            this->tabPageExport->MouseDown += gcnew System::Windows::Forms::MouseEventHandler(this, &DlgSettings::DismissTexBumpHelp_MouseDown);
            this->groupBox1->MouseDown += gcnew System::Windows::Forms::MouseEventHandler(this, &DlgSettings::DismissTexBumpHelp_MouseDown);
            this->groupBox2->MouseDown += gcnew System::Windows::Forms::MouseEventHandler(this, &DlgSettings::DismissTexBumpHelp_MouseDown);
            this->groupBox3->MouseDown += gcnew System::Windows::Forms::MouseEventHandler(this, &DlgSettings::DismissTexBumpHelp_MouseDown);
            this->grpFolderAndGeneral->MouseDown += gcnew System::Windows::Forms::MouseEventHandler(this, &DlgSettings::DismissTexBumpHelp_MouseDown);
            this->FormBorderStyle = System::Windows::Forms::FormBorderStyle::FixedSingle;
            this->Name = L"DlgSettings";
            this->StartPosition = System::Windows::Forms::FormStartPosition::CenterParent;
            this->Text = L"MetroEX: Settings";
            this->Load += gcnew System::EventHandler(this, &DlgSettings::DlgSettings_Load);
            this->tableLayoutPanel1->ResumeLayout(false);
            this->tabControl1->ResumeLayout(false);
            this->tabPageExport->ResumeLayout(false);
            this->tabPageExport->PerformLayout();
            this->grpFolderAndGeneral->ResumeLayout(false);
            this->grpFolderAndGeneral->PerformLayout();
            this->groupBox3->ResumeLayout(false);
            this->groupBox3->PerformLayout();
            this->groupBox2->ResumeLayout(false);
            this->groupBox2->PerformLayout();
            this->groupBox1->ResumeLayout(false);
            this->groupBox1->PerformLayout();
            this->panel1->ResumeLayout(false);
            this->ResumeLayout(false);

        }
#pragma endregion

    private:
        void InitializeAnimationsTab() {
            this->tabPageAnims           = gcnew System::Windows::Forms::TabPage();
            this->grpAnimSelection       = gcnew System::Windows::Forms::GroupBox();
            this->lblAnimPolicy          = gcnew System::Windows::Forms::Label();
            this->cmbAnimPolicy          = gcnew MetroEXControls::DarkComboBox();
            this->lblAnimPackaging       = gcnew System::Windows::Forms::Label();
            this->cmbAnimPackaging       = gcnew MetroEXControls::DarkComboBox();
            this->lblAnimContentFilter   = gcnew System::Windows::Forms::Label();
            this->cmbAnimContentFilter   = gcnew MetroEXControls::DarkComboBox();
            this->lblAnimSelHint         = gcnew System::Windows::Forms::Label();
            this->lblSkelProfilesSummary = gcnew System::Windows::Forms::Label();
            this->btnOpenSkelProfiles    = gcnew System::Windows::Forms::Button();

            this->grpAnimLayers          = gcnew System::Windows::Forms::GroupBox();
            this->chkAnimInheritVp       = gcnew System::Windows::Forms::CheckBox();
            this->lblAnimInheritHint     = gcnew System::Windows::Forms::Label();
            this->lblAnimRootMotion      = gcnew System::Windows::Forms::Label();
            this->cmbAnimRootMotion      = gcnew MetroEXControls::DarkComboBox();
            this->lblAnimPartition       = gcnew System::Windows::Forms::Label();
            this->cmbAnimPartition       = gcnew MetroEXControls::DarkComboBox();
            this->chkAnimChunk34         = gcnew System::Windows::Forms::CheckBox();
            this->chkAnimFaceDelta       = gcnew System::Windows::Forms::CheckBox();
            this->chkAnimDrivenBones     = gcnew System::Windows::Forms::CheckBox();
            this->chkAnimHudDelta        = gcnew System::Windows::Forms::CheckBox();
            this->chkAnimAuxOverlay      = gcnew System::Windows::Forms::CheckBox();

            this->grpAnimFaceFX          = gcnew System::Windows::Forms::GroupBox();
            this->lblFaceFxFps           = gcnew System::Windows::Forms::Label();
            this->cmbFaceFxFps           = gcnew MetroEXControls::DarkComboBox();
            this->chkFaceFxLoopBody      = gcnew System::Windows::Forms::CheckBox();
            this->chkFaceFxIncludeHeadBone = gcnew System::Windows::Forms::CheckBox();
            this->chkFaceFxExportAudio   = gcnew System::Windows::Forms::CheckBox();

            this->tabPageAnims->Name = L"tabPageAnims";
            this->tabPageAnims->Text = L"Animations & FaceFX";
            this->tabPageAnims->Padding = System::Windows::Forms::Padding(10);

            this->grpAnimSelection->Name = L"grpAnimSelection";
            this->grpAnimSelection->Text = L"Animation Selection & Packaging";
            this->lblAnimPolicy->Name = L"lblAnimPolicy";
            this->lblAnimPolicy->AutoSize = true;
            this->lblAnimPolicy->UseMnemonic = false;
            this->cmbAnimPolicy->Name = L"cmbAnimPolicy";
            this->cmbAnimPolicy->DropDownStyle = System::Windows::Forms::ComboBoxStyle::DropDownList;
            this->lblAnimPackaging->Name = L"lblAnimPackaging";
            this->lblAnimPackaging->AutoSize = true;
            this->lblAnimPackaging->UseMnemonic = false;
            this->cmbAnimPackaging->Name = L"cmbAnimPackaging";
            this->cmbAnimPackaging->DropDownStyle = System::Windows::Forms::ComboBoxStyle::DropDownList;
            this->cmbAnimPackaging->SelectedIndexChanged += gcnew System::EventHandler(this, &DlgSettings::cmbAnimPackaging_SelectedIndexChanged);
            this->lblAnimContentFilter->Name = L"lblAnimContentFilter";
            this->lblAnimContentFilter->AutoSize = true;
            this->lblAnimContentFilter->UseMnemonic = false;
            this->cmbAnimContentFilter->Name = L"cmbAnimContentFilter";
            this->cmbAnimContentFilter->DropDownStyle = System::Windows::Forms::ComboBoxStyle::DropDownList;
            this->lblAnimSelHint->Name = L"lblAnimSelHint";
            this->lblAnimSelHint->Tag = L"muted";
            this->lblAnimSelHint->UseMnemonic = false;
            this->lblSkelProfilesSummary->Name = L"lblSkelProfilesSummary";
            this->lblSkelProfilesSummary->Tag = L"muted";
            this->lblSkelProfilesSummary->UseMnemonic = false;
            this->btnOpenSkelProfiles->Name = L"btnOpenSkelProfiles";
            this->btnOpenSkelProfiles->UseMnemonic = false;
            this->btnOpenSkelProfiles->Click += gcnew System::EventHandler(this, &DlgSettings::btnOpenSkelProfiles_Click);

            this->grpAnimSelection->Controls->Add(this->lblAnimPolicy);
            this->grpAnimSelection->Controls->Add(this->cmbAnimPolicy);
            this->grpAnimSelection->Controls->Add(this->lblAnimPackaging);
            this->grpAnimSelection->Controls->Add(this->cmbAnimPackaging);
            this->grpAnimSelection->Controls->Add(this->lblAnimContentFilter);
            this->grpAnimSelection->Controls->Add(this->cmbAnimContentFilter);
            this->grpAnimSelection->Controls->Add(this->lblAnimSelHint);
            this->grpAnimSelection->Controls->Add(this->lblSkelProfilesSummary);
            this->grpAnimSelection->Controls->Add(this->btnOpenSkelProfiles);

            this->grpAnimLayers->Name = L"grpAnimLayers";
            this->grpAnimLayers->Text = L"Pose Evaluation Layers & Chunk 34";
            this->chkAnimInheritVp->Name = L"chkAnimInheritVp";
            this->chkAnimInheritVp->UseMnemonic = false;
            this->chkAnimInheritVp->CheckedChanged += gcnew System::EventHandler(this, &DlgSettings::AnimOptions_Changed);
            this->lblAnimInheritHint->Name = L"lblAnimInheritHint";
            this->lblAnimInheritHint->Tag = L"muted";
            this->lblAnimInheritHint->UseMnemonic = false;
            this->lblAnimRootMotion->Name = L"lblAnimRootMotion";
            this->lblAnimRootMotion->AutoSize = true;
            this->lblAnimRootMotion->UseMnemonic = false;
            this->cmbAnimRootMotion->Name = L"cmbAnimRootMotion";
            this->cmbAnimRootMotion->DropDownStyle = System::Windows::Forms::ComboBoxStyle::DropDownList;
            this->lblAnimPartition->Name = L"lblAnimPartition";
            this->lblAnimPartition->AutoSize = true;
            this->lblAnimPartition->UseMnemonic = false;
            this->cmbAnimPartition->Name = L"cmbAnimPartition";
            this->cmbAnimPartition->DropDownStyle = System::Windows::Forms::ComboBoxStyle::DropDownList;
            this->cmbAnimPartition->SelectedIndexChanged += gcnew System::EventHandler(this, &DlgSettings::AnimOptions_Changed);
            this->chkAnimChunk34->Name = L"chkAnimChunk34";
            this->chkAnimChunk34->UseMnemonic = false;
            this->chkAnimFaceDelta->Name = L"chkAnimFaceDelta";
            this->chkAnimFaceDelta->UseMnemonic = false;
            this->chkAnimDrivenBones->Name = L"chkAnimDrivenBones";
            this->chkAnimDrivenBones->UseMnemonic = false;
            this->chkAnimHudDelta->Name = L"chkAnimHudDelta";
            this->chkAnimHudDelta->UseMnemonic = false;
            this->chkAnimAuxOverlay->Name = L"chkAnimAuxOverlay";
            this->chkAnimAuxOverlay->UseMnemonic = false;

            this->grpAnimLayers->Controls->Add(this->chkAnimInheritVp);
            this->grpAnimLayers->Controls->Add(this->lblAnimInheritHint);
            this->grpAnimLayers->Controls->Add(this->lblAnimRootMotion);
            this->grpAnimLayers->Controls->Add(this->cmbAnimRootMotion);
            this->grpAnimLayers->Controls->Add(this->lblAnimPartition);
            this->grpAnimLayers->Controls->Add(this->cmbAnimPartition);
            this->grpAnimLayers->Controls->Add(this->chkMdlApplyBaseFacePose);
            this->grpAnimLayers->Controls->Add(this->chkAnimChunk34);
            this->grpAnimLayers->Controls->Add(this->chkAnimFaceDelta);
            this->grpAnimLayers->Controls->Add(this->chkAnimDrivenBones);
            this->grpAnimLayers->Controls->Add(this->chkAnimHudDelta);
            this->grpAnimLayers->Controls->Add(this->chkAnimAuxOverlay);

            this->grpAnimFaceFX->Name = L"grpAnimFaceFX";
            this->grpAnimFaceFX->Text = L"FaceFX Facial Speech & Companion Audio";
            this->lblFaceFxFps->Name = L"lblFaceFxFps";
            this->lblFaceFxFps->AutoSize = true;
            this->lblFaceFxFps->UseMnemonic = false;
            this->cmbFaceFxFps->Name = L"cmbFaceFxFps";
            this->cmbFaceFxFps->DropDownStyle = System::Windows::Forms::ComboBoxStyle::DropDownList;
            this->chkFaceFxLoopBody->Name = L"chkFaceFxLoopBody";
            this->chkFaceFxLoopBody->UseMnemonic = false;
            this->chkFaceFxIncludeHeadBone->Name = L"chkFaceFxIncludeHeadBone";
            this->chkFaceFxIncludeHeadBone->UseMnemonic = false;
            this->chkFaceFxExportAudio->Name = L"chkFaceFxExportAudio";
            this->chkFaceFxExportAudio->UseMnemonic = false;

            this->grpAnimFaceFX->Controls->Add(this->lblFaceFxFps);
            this->grpAnimFaceFX->Controls->Add(this->cmbFaceFxFps);
            this->grpAnimFaceFX->Controls->Add(this->chkFaceFxLoopBody);
            this->grpAnimFaceFX->Controls->Add(this->chkFaceFxIncludeHeadBone);
            this->grpAnimFaceFX->Controls->Add(this->chkFaceFxExportAudio);

            this->tabPageAnims->Controls->Add(this->grpAnimSelection);
            this->tabPageAnims->Controls->Add(this->grpAnimLayers);
            this->tabPageAnims->Controls->Add(this->grpAnimFaceFX);
            this->tabControl1->Controls->Add(this->tabPageAnims);
        }

        void InitializeSoundTab() {
            this->tabPageSound     = gcnew System::Windows::Forms::TabPage();
            this->grpSndFormat     = gcnew System::Windows::Forms::GroupBox();
            this->lblSndHeaderHint = gcnew System::Windows::Forms::Label();
            this->lblSndHowItWorks = gcnew System::Windows::Forms::Label();
            this->btnSndHelp       = gcnew System::Windows::Forms::Button();
            this->lblSndPreset     = gcnew System::Windows::Forms::Label();
            this->cmbSndPreset     = gcnew MetroEXControls::DarkComboBox();
            this->lblSndSampleRate = gcnew System::Windows::Forms::Label();
            this->cmbSndSampleRate = gcnew MetroEXControls::DarkComboBox();
            this->lblSndChannels   = gcnew System::Windows::Forms::Label();
            this->cmbSndChannels   = gcnew MetroEXControls::DarkComboBox();
            this->lblSndBitDepth   = gcnew System::Windows::Forms::Label();
            this->cmbSndBitDepth   = gcnew MetroEXControls::DarkComboBox();

            this->grpSndDsp        = gcnew System::Windows::Forms::GroupBox();
            this->lblSndNormalize  = gcnew System::Windows::Forms::Label();
            this->cmbSndNormalize  = gcnew MetroEXControls::DarkComboBox();
            this->chkSndRemoveDc   = gcnew System::Windows::Forms::CheckBox();
            this->chkSndTrimSilence = gcnew System::Windows::Forms::CheckBox();
            this->lblSndInfo       = gcnew System::Windows::Forms::Label();

            this->tabPageSound->Name = L"tabPageSound";
            this->tabPageSound->Text = L"Audio";
            this->tabPageSound->Padding = System::Windows::Forms::Padding(10);
            this->tabPageSound->MouseDown += gcnew System::Windows::Forms::MouseEventHandler(this, &DlgSettings::DismissTexBumpHelp_MouseDown);

            this->grpSndFormat->Name = L"grpSndFormat";
            this->grpSndFormat->Text = L"WAV Format & Engine Presets:";
            this->grpSndFormat->MouseDown += gcnew System::Windows::Forms::MouseEventHandler(this, &DlgSettings::DismissTexBumpHelp_MouseDown);

            this->lblSndHeaderHint->AutoSize = true;
            this->lblSndHeaderHint->Name = L"lblSndHeaderHint";
            this->lblSndHeaderHint->Tag = L"muted";
            this->lblSndHeaderHint->UseMnemonic = false;
            this->lblSndHeaderHint->Text = L"WAV EXPORT PIPELINE (FLOAT32 DSP)";

            this->lblSndHowItWorks->AutoSize = true;
            this->lblSndHowItWorks->Name = L"lblSndHowItWorks";
            this->lblSndHowItWorks->Tag = L"muted";
            this->lblSndHowItWorks->Cursor = System::Windows::Forms::Cursors::Hand;
            this->lblSndHowItWorks->Text = L"How does this work?";
            this->lblSndHowItWorks->Click += gcnew System::EventHandler(this, &DlgSettings::btnSndHelp_Click);

            this->btnSndHelp->Name = L"btnSndHelp";
            this->btnSndHelp->Text = L"?";
            this->btnSndHelp->Cursor = System::Windows::Forms::Cursors::Hand;
            this->btnSndHelp->TabStop = false;
            this->btnSndHelp->UseVisualStyleBackColor = false;
            this->btnSndHelp->Click += gcnew System::EventHandler(this, &DlgSettings::btnSndHelp_Click);

            this->lblSndPreset->AutoSize = true;
            this->lblSndPreset->Name = L"lblSndPreset";
            this->lblSndPreset->UseMnemonic = false;
            this->cmbSndPreset->Name = L"cmbSndPreset";
            this->cmbSndPreset->DropDownStyle = System::Windows::Forms::ComboBoxStyle::DropDownList;
            this->cmbSndPreset->SelectedIndexChanged += gcnew System::EventHandler(this, &DlgSettings::cmbSndPreset_SelectedIndexChanged);

            this->lblSndSampleRate->AutoSize = true;
            this->lblSndSampleRate->Name = L"lblSndSampleRate";
            this->lblSndSampleRate->UseMnemonic = false;
            this->cmbSndSampleRate->Name = L"cmbSndSampleRate";
            this->cmbSndSampleRate->DropDownStyle = System::Windows::Forms::ComboBoxStyle::DropDownList;
            this->cmbSndSampleRate->SelectedIndexChanged += gcnew System::EventHandler(this, &DlgSettings::SoundDspOptions_Changed);

            this->lblSndChannels->AutoSize = true;
            this->lblSndChannels->Name = L"lblSndChannels";
            this->lblSndChannels->UseMnemonic = false;
            this->cmbSndChannels->Name = L"cmbSndChannels";
            this->cmbSndChannels->DropDownStyle = System::Windows::Forms::ComboBoxStyle::DropDownList;
            this->cmbSndChannels->SelectedIndexChanged += gcnew System::EventHandler(this, &DlgSettings::SoundDspOptions_Changed);

            this->lblSndBitDepth->AutoSize = true;
            this->lblSndBitDepth->Name = L"lblSndBitDepth";
            this->lblSndBitDepth->UseMnemonic = false;
            this->cmbSndBitDepth->Name = L"cmbSndBitDepth";
            this->cmbSndBitDepth->DropDownStyle = System::Windows::Forms::ComboBoxStyle::DropDownList;
            this->cmbSndBitDepth->SelectedIndexChanged += gcnew System::EventHandler(this, &DlgSettings::SoundDspOptions_Changed);

            this->grpSndFormat->Controls->Add(this->lblSndHeaderHint);
            this->grpSndFormat->Controls->Add(this->lblSndHowItWorks);
            this->grpSndFormat->Controls->Add(this->btnSndHelp);
            this->grpSndFormat->Controls->Add(this->lblSndPreset);
            this->grpSndFormat->Controls->Add(this->cmbSndPreset);
            this->grpSndFormat->Controls->Add(this->lblSndSampleRate);
            this->grpSndFormat->Controls->Add(this->cmbSndSampleRate);
            this->grpSndFormat->Controls->Add(this->lblSndChannels);
            this->grpSndFormat->Controls->Add(this->cmbSndChannels);
            this->grpSndFormat->Controls->Add(this->lblSndBitDepth);
            this->grpSndFormat->Controls->Add(this->cmbSndBitDepth);

            this->grpSndDsp->Name = L"grpSndDsp";
            this->grpSndDsp->Text = L"Signal Processing (DSP):";
            this->grpSndDsp->MouseDown += gcnew System::Windows::Forms::MouseEventHandler(this, &DlgSettings::DismissTexBumpHelp_MouseDown);

            this->lblSndNormalize->AutoSize = true;
            this->lblSndNormalize->Name = L"lblSndNormalize";
            this->lblSndNormalize->UseMnemonic = false;
            this->cmbSndNormalize->Name = L"cmbSndNormalize";
            this->cmbSndNormalize->DropDownStyle = System::Windows::Forms::ComboBoxStyle::DropDownList;
            this->cmbSndNormalize->SelectedIndexChanged += gcnew System::EventHandler(this, &DlgSettings::SoundDspOptions_Changed);

            this->chkSndRemoveDc->Name = L"chkSndRemoveDc";
            this->chkSndRemoveDc->UseMnemonic = false;
            this->chkSndRemoveDc->CheckedChanged += gcnew System::EventHandler(this, &DlgSettings::SoundDspOptions_Changed);

            this->chkSndTrimSilence->Name = L"chkSndTrimSilence";
            this->chkSndTrimSilence->UseMnemonic = false;
            this->chkSndTrimSilence->CheckedChanged += gcnew System::EventHandler(this, &DlgSettings::SoundDspOptions_Changed);

            this->lblSndInfo->AutoSize = false;
            this->lblSndInfo->Name = L"lblSndInfo";
            this->lblSndInfo->Tag = L"muted";
            this->lblSndInfo->UseMnemonic = false;

            this->grpSndDsp->Controls->Add(this->lblSndNormalize);
            this->grpSndDsp->Controls->Add(this->cmbSndNormalize);
            this->grpSndDsp->Controls->Add(this->chkSndRemoveDc);
            this->grpSndDsp->Controls->Add(this->chkSndTrimSilence);
            this->grpSndDsp->Controls->Add(this->lblSndInfo);

            this->tabPageSound->Controls->Add(this->grpSndFormat);
            this->tabPageSound->Controls->Add(this->grpSndDsp);
            this->tabControl1->Controls->Add(this->tabPageSound);
        }

        void InitializeMcpTab() {
            this->tabPageMcp = gcnew System::Windows::Forms::TabPage();
            this->grpUiAppearance = gcnew System::Windows::Forms::GroupBox();
            this->lblUiLanguage = gcnew System::Windows::Forms::Label();
            this->cmbUiLanguage = gcnew MetroEXControls::DarkComboBox();
            this->lblUiScale = gcnew System::Windows::Forms::Label();
            this->cmbUiScale = gcnew MetroEXControls::DarkComboBox();
            this->chkUseMetroArchiveIcons = gcnew System::Windows::Forms::CheckBox();
            this->chkUseNixieTelemetry = gcnew System::Windows::Forms::CheckBox();

            this->grpExplorerBehavior = gcnew System::Windows::Forms::GroupBox();
            this->chkDeepCollapseTree = gcnew System::Windows::Forms::CheckBox();
            this->chkAutoSwitchObjectsToTextures = gcnew System::Windows::Forms::CheckBox();
            this->chkLogUserActions = gcnew System::Windows::Forms::CheckBox();
            this->chkWriteSessionLog = gcnew System::Windows::Forms::CheckBox();

            this->grpMcpServer = gcnew System::Windows::Forms::GroupBox();
            this->chkMcpEnabled = gcnew System::Windows::Forms::CheckBox();
            this->chkMcpAutoStart = gcnew System::Windows::Forms::CheckBox();
            this->lblMcpPort = gcnew System::Windows::Forms::Label();
            this->txtMcpPort = gcnew System::Windows::Forms::TextBox();
            this->lblMcpEndpointHint = gcnew System::Windows::Forms::Label();

            this->tabPageMcp->Text = L"Studio & MCP";
            this->tabPageMcp->Padding = System::Windows::Forms::Padding(10);
            this->tabPageMcp->Name = L"tabPageMcp";

            this->grpUiAppearance->Text = L"Interface & Appearance";
            this->grpUiAppearance->Name = L"grpUiAppearance";
            this->lblUiLanguage->AutoSize = true;
            this->lblUiLanguage->Name = L"lblUiLanguage";
            this->lblUiLanguage->UseMnemonic = false;
            this->lblUiLanguage->Text = L"Language:";
            this->cmbUiLanguage->DropDownStyle = System::Windows::Forms::ComboBoxStyle::DropDownList;
            this->cmbUiLanguage->Name = L"cmbUiLanguage";
            this->cmbUiLanguage->Items->AddRange(gcnew cli::array<Object^>(2) {
                L"Русский (RU)", L"English (EN)"
            });
            this->cmbUiLanguage->SelectedIndex = 0;

            this->lblUiScale->AutoSize = true;
            this->lblUiScale->Name = L"lblUiScale";
            this->lblUiScale->UseMnemonic = false;
            this->lblUiScale->Text = L"UI Scale (50% - 150%, step 25%):";
            this->cmbUiScale->DropDownStyle = System::Windows::Forms::ComboBoxStyle::DropDownList;
            this->cmbUiScale->Name = L"cmbUiScale";
            this->cmbUiScale->Items->AddRange(gcnew cli::array<Object^>(5) {
                L"50%", L"75%", L"100%", L"125%", L"150%"
            });
            this->cmbUiScale->SelectedIndex = 2;

            this->chkUseMetroArchiveIcons->AutoSize = true;
            this->chkUseMetroArchiveIcons->Name = L"chkUseMetroArchiveIcons";
            this->chkUseMetroArchiveIcons->Text = L"Use authentic Metro archive stencils && terminal art in UI";

            this->chkUseNixieTelemetry->AutoSize = true;
            this->chkUseNixieTelemetry->Name = L"chkUseNixieTelemetry";
            this->chkUseNixieTelemetry->Text = L"Nixie tube digits (Artyom's watch) on Dashboard && 3D viewport bar";

            this->grpUiAppearance->Controls->Add(this->lblUiLanguage);
            this->grpUiAppearance->Controls->Add(this->cmbUiLanguage);
            this->grpUiAppearance->Controls->Add(this->lblUiScale);
            this->grpUiAppearance->Controls->Add(this->cmbUiScale);
            this->grpUiAppearance->Controls->Add(this->chkUseMetroArchiveIcons);
            this->grpUiAppearance->Controls->Add(this->chkUseNixieTelemetry);

            this->grpExplorerBehavior->Text = L"Explorer & Audit Log";
            this->grpExplorerBehavior->Name = L"grpExplorerBehavior";

            this->chkDeepCollapseTree->AutoSize = true;
            this->chkDeepCollapseTree->Name = L"chkDeepCollapseTree";
            this->chkDeepCollapseTree->Text = L"Recursively collapse subfolders when collapsing a parent folder";

            this->chkAutoSwitchObjectsToTextures->AutoSize = true;
            this->chkAutoSwitchObjectsToTextures->Name = L"chkAutoSwitchObjectsToTextures";
            this->chkAutoSwitchObjectsToTextures->Text = L"Auto-switch Inspector to Textures tab for objects && 0-anim models";

            this->chkLogUserActions->AutoSize = true;
            this->chkLogUserActions->Name = L"chkLogUserActions";
            this->chkLogUserActions->Text = L"Log all user UI actions && auto-attach decisions to Console";

            this->chkWriteSessionLog->AutoSize = true;
            this->chkWriteSessionLog->Name = L"chkWriteSessionLog";
            this->chkWriteSessionLog->Text = L"Save rotating session audit logs to _build\\logs\\session_*.log (last 20)";

            this->grpExplorerBehavior->Controls->Add(this->chkDeepCollapseTree);
            this->grpExplorerBehavior->Controls->Add(this->chkAutoSwitchObjectsToTextures);
            this->grpExplorerBehavior->Controls->Add(this->chkLogUserActions);
            this->grpExplorerBehavior->Controls->Add(this->chkWriteSessionLog);

            this->grpMcpServer->Text = L"Embedded Streamable HTTP MCP (localhost only)";
            this->grpMcpServer->Name = L"grpMcpServer";

            this->chkMcpEnabled->AutoSize = true;
            this->chkMcpEnabled->Name = L"chkMcpEnabled";
            this->chkMcpEnabled->Text = L"Enable embedded MCP server";
            this->chkMcpEnabled->CheckedChanged += gcnew System::EventHandler(this, &DlgSettings::McpOptions_Changed);

            this->chkMcpAutoStart->AutoSize = true;
            this->chkMcpAutoStart->Name = L"chkMcpAutoStart";
            this->chkMcpAutoStart->Text = L"Auto-start MCP server on launch";

            this->lblMcpPort->AutoSize = true;
            this->lblMcpPort->Name = L"lblMcpPort";
            this->lblMcpPort->Text = L"Localhost port (1024 - 65535):";

            this->txtMcpPort->Size = System::Drawing::Size(90, 22);
            this->txtMcpPort->Name = L"txtMcpPort";
            this->txtMcpPort->Text = L"48080";

            this->lblMcpEndpointHint->AutoSize = true;
            this->lblMcpEndpointHint->Name = L"lblMcpEndpointHint";
            this->lblMcpEndpointHint->Tag = L"muted";
            this->lblMcpEndpointHint->Text = L"Endpoint: http://127.0.0.1:48080/mcp  (Headless: MetroEX.exe --mcp-stdio)";

            this->grpMcpServer->Controls->Add(this->chkMcpEnabled);
            this->grpMcpServer->Controls->Add(this->chkMcpAutoStart);
            this->grpMcpServer->Controls->Add(this->lblMcpPort);
            this->grpMcpServer->Controls->Add(this->txtMcpPort);
            this->grpMcpServer->Controls->Add(this->lblMcpEndpointHint);

            this->tabPageMcp->Controls->Add(this->grpUiAppearance);
            this->tabPageMcp->Controls->Add(this->grpExplorerBehavior);
            this->tabPageMcp->Controls->Add(this->grpMcpServer);
            this->tabControl1->Controls->Add(this->tabPageMcp);
        }

    public:
        System::Windows::Forms::Control^ GetTexBumpHelpOverlay() {
            return this->pnlTexBumpHelpOverlay;
        }
        void SelectTabByName(System::String^ tabKey) {
            if (System::String::IsNullOrEmpty(tabKey) || !this->tabControl1) return;
            System::String^ low = tabKey->Trim()->ToLowerInvariant();
            if (low == L"animations" || low == L"anim" || low == L"facefx") {
                if (this->tabPageAnims) this->tabControl1->SelectedTab = this->tabPageAnims;
            } else if (low == L"sound" || low == L"audio" || low == L"wav") {
                if (this->tabPageSound) this->tabControl1->SelectedTab = this->tabPageSound;
            } else if (low == L"mcp" || low == L"studio") {
                if (this->tabPageMcp) this->tabControl1->SelectedTab = this->tabPageMcp;
            } else {
                this->tabControl1->SelectedIndex = 0;
            }
        }

    protected:
        virtual bool ProcessCmdKey(System::Windows::Forms::Message% msg, System::Windows::Forms::Keys keyData) override {
            if (keyData == System::Windows::Forms::Keys::Escape && this->pnlTexBumpHelpOverlay && this->pnlTexBumpHelpOverlay->Visible) {
                this->pnlTexBumpHelpOverlay->Visible = false;
                return true;
            }
            return Form::ProcessCmdKey(msg, keyData);
        }

    private:
        void LayoutForUiScale();
        void UpdateTexBumpUiState();
        void UpdateMdlStage2UiState();
        void UpdateAnimTabUiState();
        void UpdateSoundTabUiState();
        void SyncSoundPresetComboFromControls();
        void UpdateDependentControlStates();
        void LayoutTexBumpHelpContent();
        int  RenderOrMeasureTexBumpHelp(System::Drawing::Graphics^ g, int contentW);
        int  RenderOrMeasureSoundHelp(System::Drawing::Graphics^ g, int contentW);
        void DlgSettings_Load(System::Object^ sender, System::EventArgs^ e);
        void cmbTexMipMode_SelectedIndexChanged(System::Object^ sender, System::EventArgs^ e);
        void TexBumpOptions_Changed(System::Object^ sender, System::EventArgs^ e);
        void MdlStage2Options_Changed(System::Object^ sender, System::EventArgs^ e);
        void MdlOptions_Changed(System::Object^ sender, System::EventArgs^ e);
        void AnimOptions_Changed(System::Object^ sender, System::EventArgs^ e);
        void SoundFormat_Changed(System::Object^ sender, System::EventArgs^ e);
        void cmbSndPreset_SelectedIndexChanged(System::Object^ sender, System::EventArgs^ e);
        void SoundDspOptions_Changed(System::Object^ sender, System::EventArgs^ e);
        void btnJumpSoundSettings_Click(System::Object^ sender, System::EventArgs^ e);
        void btnSndHelp_Click(System::Object^ sender, System::EventArgs^ e);
        void McpOptions_Changed(System::Object^ sender, System::EventArgs^ e);
        void cmbAnimPackaging_SelectedIndexChanged(System::Object^ sender, System::EventArgs^ e);
        void btnJumpAnimSettings_Click(System::Object^ sender, System::EventArgs^ e);
        void btnOpenSkelProfiles_Click(System::Object^ sender, System::EventArgs^ e);
        void btnTexBumpHelp_Click(System::Object^ sender, System::EventArgs^ e);
        void btnTexBumpHelpClose_Click(System::Object^ sender, System::EventArgs^ e);
        void pnlTexBumpHelpOverlay_Paint(System::Object^ sender, System::Windows::Forms::PaintEventArgs^ e);
        void pnlTexBumpHelpContent_Paint(System::Object^ sender, System::Windows::Forms::PaintEventArgs^ e);
        void tabControl1_SelectedIndexChanged(System::Object^ sender, System::EventArgs^ e);
        void DismissTexBumpHelp_MouseDown(System::Object^ sender, System::Windows::Forms::MouseEventArgs^ e);
        void btnCancel_Click(System::Object^ sender, System::EventArgs^ e);
        void btnOK_Click(System::Object^ sender, System::EventArgs^ e);
    };
}
