#include "core/AppSession.h"
#include "core/ExtractionService.h"
#include "core/ToolsService.h"
#include "core/LegacyMotionRepair.h"
#include "core/TelemetryLog.h"
#include "core/SimpleJson.h"

#include "metro/MetroTexture.h"
#include "metro/MetroModel.h"
#include "metro/MetroSound.h"
#include "metro/MetroSkeleton.h"
#include "metro/MetroMotion.h"
#include "metro/MetroPoseEvaluator.h"
#include "metro/MetroFaceFX.h"
#include "metro/MetroLocalization.h"
#include "metro/MetroTexturesDatabase.h"
#include "metro/TextureMipPolicy.h"
#include "metro/MetroConfigDatabase.h"
#include "metro/WeaponAttachmentCatalog.h"

#include "mex_settings.h"

#include <chrono>
#include <cmath>
#include <cctype>
#include <memory>
#include <msclr/gcroot.h>

#include "ChooseFolderDlg.h"
#include "MainForm.h"
#include "AboutDlg.h"
#include "TexturesDatabaseViewer.h"
#include "NodeSorter.h"
#include "DlgSettings.h"
#include "DlgAttachModel.h"
#include "DlgExportScene.h"
#include "DlgMotionSelector.h"
#include "DlgExportAnimation.h"
#include "ui/tools/DlgConvertTextures.h"
#include "ui/tools/DlgCreateArchive.h"
#include "ui/tools/DlgRepairLegacyMotions.h"
#include "core/LocalizationWorkspace.h"
#include "ui/UIHelpers.h"
#include "ui/WaveOutAudioEngine.h"
#include "mcp/McpHostBridge.h"

enum class eNodeEventType : size_t {
    Default,
    Open,
    Close
};

static const int    kImageIdxFolderClosed   = 0;
static const int    kImageIdxFolderOpen     = 1;
static const int    kImageIdxFile           = 2;
static const int    kImageIdxBinUnkn        = 3;
static const int    kImageIdxBinArchive     = 4;
static const int    kImageIdxBinEditable    = 5;
static const int    kImageIdxTexture        = 6;
static const int    kImageIdxMotion         = 7;
static const int    kImageIdxSound          = 8;
static const int    kImageIdxModel          = 9;
static const int    kImageIdxLocalization   = 10;

static const size_t kFileHandleMask         = size_t(~0) >> 1;
static const size_t kFolderSortedFlag       = size_t(1) << ((sizeof(size_t) * 8) - 1);

namespace MetroEX {
    ref struct FileTagData {
        FileType    fileType;       // type of file
        MyHandle    fileHandle;     // file system file handle
        size_t      subFileIdx;     // index inside .bin database

        FileTagData(const FileType _fileType, MyHandle _file, const size_t _subFileIdx)
            : fileType(_fileType)
            , fileHandle(_file)
            , subFileIdx(_subFileIdx)
        { }
    };

    static void UpdateNodeIcon(TreeNode^ Node, eNodeEventType eventType = eNodeEventType::Default) {
        FileTagData^ fileData = safe_cast<FileTagData^>(Node->Tag);
        FileType fileType = fileData->fileType;

        Node->ImageIndex = kImageIdxFile;
        Node->SelectedImageIndex = kImageIdxFile;

        switch (fileType) {
            case FileType::Unknown:
                break;

            case FileType::Folder:
            case FileType::FolderBin:
                Node->ImageIndex = (eventType == eNodeEventType::Open) ? kImageIdxFolderOpen : kImageIdxFolderClosed;
                Node->SelectedImageIndex = Node->ImageIndex;
                break;

            case FileType::Bin:
                Node->ImageIndex = kImageIdxBinUnkn;
                Node->SelectedImageIndex = kImageIdxBinUnkn;
                break;

            case FileType::BinArchive:
                Node->ImageIndex = kImageIdxBinArchive;
                Node->SelectedImageIndex = kImageIdxBinArchive;
                break;

            case FileType::BinEditable:
                Node->ImageIndex = kImageIdxBinEditable;
                Node->SelectedImageIndex = kImageIdxBinEditable;
                break;

            case FileType::Model:
                Node->ImageIndex = kImageIdxModel;
                Node->SelectedImageIndex = kImageIdxModel;
                break;

            case FileType::Texture:
                Node->ImageIndex = kImageIdxTexture;
                Node->SelectedImageIndex = kImageIdxTexture;
                break;

            case FileType::Sound:
                Node->ImageIndex = kImageIdxSound;
                Node->SelectedImageIndex = kImageIdxSound;
                break;

            case FileType::Localization:
                Node->ImageIndex = kImageIdxLocalization;
                Node->SelectedImageIndex = kImageIdxLocalization;
                break;
        }
    }

    struct MainFormLogListener {
        msclr::gcroot<MainForm^> form;
        void operator()(const mex::TelemetryLogEntry& e) const {
            MainForm^ f = form;
            if (f && !f->IsDisposed) {
                f->AppendConsoleLog(
                    ToNetString(mex::TelemetryLog::LevelToString(e.level)),
                    ToNetString(e.category),
                    ToNetString(e.message));
            }
        }
    };

    struct VfsChildItem {
        MyHandle    handle;
        bool        isFolder;
        CharString  name;
    };

    struct VfsChildLess {
        bool operator()(const VfsChildItem& a, const VfsChildItem& b) const {
            if (a.isFolder != b.isFolder) {
                return a.isFolder > b.isFolder;
            }
            return _stricmp(a.name.c_str(), b.name.c_str()) < 0;
        }
    };

    static String^ TexturePixelFormatToLabel(const MetroTexture& tex) {
        switch (tex.GetFormat()) {
            case MetroTexture::PixelFormat::BC1:        return L"BC1 (DXT1)";
            case MetroTexture::PixelFormat::BC3:        return L"BC3 (DXT5)";
            case MetroTexture::PixelFormat::BC6H:       return L"BC6H";
            case MetroTexture::PixelFormat::BC7:        return L"BC7";
            case MetroTexture::PixelFormat::RGBA8_UNORM:return L"RGBA8";
            case MetroTexture::PixelFormat::BGRA8_UNORM:return L"BGRA8";
            default:                                    return tex.IsCubemap() ? L"BC6H" : L"BC7";
        }
    }

    static Panel^ CreateDashboardStatTile(String^ caption, Label^% outCaptionLabel, Label^% outValueLabel, int x, int y, int width, int height) {
        Panel^ tile = gcnew Panel();
        tile->Tag = L"tile";
        tile->BorderStyle = BorderStyle::None;
        tile->Location = Point(x, y);
        tile->Size = System::Drawing::Size(width, height);

        Label^ lblCap = gcnew Label();
        lblCap->Text = caption;
        lblCap->Tag = L"section";
        lblCap->UseMnemonic = false;
        lblCap->TextAlign = ContentAlignment::MiddleCenter;
        lblCap->Location = Point(6, 7);
        lblCap->Size = System::Drawing::Size(width - 12, 16);

        Label^ lblVal = gcnew Label();
        lblVal->Text = L"0";
        lblVal->UseMnemonic = false;
        lblVal->TextAlign = ContentAlignment::MiddleCenter;
        lblVal->Font = gcnew System::Drawing::Font(
            MetroEXControls::MetroTheme::FontDisplay->FontFamily,
            15.5f,
            MetroEXControls::MetroTheme::FontDisplay->Style);
        lblVal->Location = Point(6, 25);
        lblVal->Size = System::Drawing::Size(width - 12, height - 30);

        tile->Controls->Add(lblCap);
        tile->Controls->Add(lblVal);
        outCaptionLabel = lblCap;
        outValueLabel = lblVal;
        return tile;
    }

    static System::Drawing::Bitmap^ DecodeVfsTextureToBitmap(const char* const* vfsPaths, int count) {
        MetroFileSystem& mfs = MetroFileSystem::Get();
        for (int i = 0; i < count; ++i) {
            const MyHandle h = mfs.FindFile(vfsPaths[i]);
            if (h == kInvalidHandle) continue;
            MemStream st = mfs.OpenFileStream(h);
            if (!st.Good()) continue;
            MetroTexture tex;
            if (!tex.LoadFromData(st, h)) continue;
            BytesArray bgra;
            if (!tex.GetBGRA(bgra)) continue;
            const int w = scast<int>(tex.GetWidth());
            const int hPx = scast<int>(tex.GetHeight());
            if (w <= 0 || hPx <= 0 || bgra.size() < scast<size_t>(w) * scast<size_t>(hPx) * 4) continue;
            auto bmp = gcnew System::Drawing::Bitmap(w, hPx, System::Drawing::Imaging::PixelFormat::Format32bppArgb);
            auto bd = bmp->LockBits(
                System::Drawing::Rectangle(0, 0, w, hPx),
                System::Drawing::Imaging::ImageLockMode::WriteOnly,
                System::Drawing::Imaging::PixelFormat::Format32bppArgb);
            try {
                const int rowBytes = w * 4;
                for (int y = 0; y < hPx; ++y) {
                    uint8_t* dstRow = rcast<uint8_t*>(bd->Scan0.ToPointer()) + scast<ptrdiff_t>(y) * bd->Stride;
                    std::memcpy(dstRow, bgra.data() + scast<size_t>(y) * scast<size_t>(rowBytes), scast<size_t>(rowBytes));
                }
            } finally {
                bmp->UnlockBits(bd);
            }
            return bmp;
        }
        return nullptr;
    }

    static Panel^ AddHudDivider(FlowLayoutPanel^ bar) {
        Panel^ sep = gcnew Panel();
        sep->Width = 1;
        sep->Height = 16;
        sep->Margin = System::Windows::Forms::Padding(4, 4, 4, 0);
        sep->BackColor = MetroEXControls::MetroTheme::BorderStrong;
        bar->Controls->Add(sep);
        return sep;
    }

    static Label^ AddHudGroupCaption(FlowLayoutPanel^ bar, String^ caption) {
        Label^ lbl = gcnew Label();
        lbl->AutoSize = true;
        lbl->Text = caption;
        lbl->UseMnemonic = false;
        lbl->Tag = L"section";
        lbl->Font = MetroEXControls::MetroTheme::FontSectionHdr;
        lbl->ForeColor = MetroEXControls::MetroTheme::TextMuted;
        lbl->Margin = System::Windows::Forms::Padding(1, 5, 3, 0);
        bar->Controls->Add(lbl);
        return lbl;
    }

    static Button^ CreateViewportBarButton(String^ name, String^ text, int width, int rightMargin, bool isAccent) {
        Button^ btn = gcnew Button();
        btn->Name = name;
        btn->Text = text;
        btn->UseMnemonic = false;
        btn->TextAlign = ContentAlignment::MiddleCenter;
        btn->Size = System::Drawing::Size(width, 24);
        btn->Margin = System::Windows::Forms::Padding(0, 0, rightMargin, 0);
        btn->Padding = System::Windows::Forms::Padding(0);
        btn->Font = gcnew System::Drawing::Font(L"Segoe UI Semibold", 8.0f);
        if (isAccent) {
            btn->Tag = L"accent";
        }
        return btn;
    }

    static void StyleViewportIconButton(Button^ btn, MetroEXControls::MetroIconKind kind, Color tint, int minWidth, bool shadow = true) {
        if (!btn) return;
        const float sc = MetroEXControls::MetroTheme::UiScale;
        const int baseIc = (std::max)(14, (std::min)(24, scast<int>(std::round(18.0f * sc))));
        const int maxFit = (std::max)(12, btn->Height - 6);
        const int icSz = (std::min)(baseIc, maxFit);
        btn->Image = MetroEXControls::MetroIcons::Get(kind, icSz, tint, shadow);
        btn->ImageAlign = ContentAlignment::MiddleLeft;
        btn->TextAlign = ContentAlignment::MiddleLeft;
        btn->TextImageRelation = TextImageRelation::ImageBeforeText;
        btn->Padding = System::Windows::Forms::Padding(0);
        MetroEXControls::MetroChrome::EnableCenteredIconButton(btn, false);
        const int gap = (std::max)(5, scast<int>(std::round(6.0f * sc)));
        const int txtW = TextRenderer::MeasureText(
            btn->Text,
            btn->Font,
            System::Drawing::Size(INT_MAX, (std::max)(16, btn->Height)),
            TextFormatFlags::SingleLine | TextFormatFlags::NoPadding | TextFormatFlags::NoPrefix).Width;
        System::Drawing::Rectangle vis = MetroEXControls::MetroIcons::GetVisibleBounds(btn->Image);
        const int drawW = (vis.Width > 0) ? (std::min)(icSz, vis.Width) : icSz;
        const int measured = drawW + gap + txtW + 18;
        btn->Width = (std::max)(minWidth, measured);
        btn->Invalidate();
    }

    static void StyleCheckableContextMenu(System::Windows::Forms::ContextMenuStrip^ cm) {
        if (!cm) return;
        MetroEXControls::MetroTheme::StyleContextMenu(cm);
        cm->ShowImageMargin = false;
        cm->ShowCheckMargin = true;
    }

    void MainForm::SetupStudioLayout() {
        mToolTip = gcnew System::Windows::Forms::ToolTip(this->components);
        mToolTip->AutoPopDelay = 8000;
        mToolTip->InitialDelay = 300;

        // Explorer header right-aligned crisp vector icon actions: [Export] + [Deep Collapse] + [Collapse All]
        this->pnlExplorerHeader->Height = 28;
        this->lblExplorerHeader->Location = Point(12, 5);

        FlowLayoutPanel^ expActions = gcnew FlowLayoutPanel();
        expActions->Name = L"pnlExplorerActions";
        expActions->Tag = L"base";
        expActions->Dock = DockStyle::Right;
        expActions->AutoSize = true;
        expActions->AutoSizeMode = System::Windows::Forms::AutoSizeMode::GrowAndShrink;
        expActions->FlowDirection = FlowDirection::LeftToRight;
        expActions->WrapContents = false;
        expActions->Padding = System::Windows::Forms::Padding(0, 3, 6, 0);

        mBtnExplorerExportFiltered = CreateViewportBarButton(L"btnExplorerExportFiltered", L"All", 68, 4, false);
        mBtnExplorerExportFiltered->Height = 22;
        mBtnExplorerExportFiltered->Visible = false;
        StyleViewportIconButton(mBtnExplorerExportFiltered, MetroEXControls::MetroIconKind::ExportFiltered, MetroEXControls::MetroTheme::TextPrimary, 68, false);
        mBtnExplorerExportFiltered->Click += gcnew EventHandler(this, &MainForm::btnExplorerExportFiltered_Click);
        mToolTip->SetToolTip(mBtnExplorerExportFiltered, L"Batch-export ALL files matching the current search/type filter");

        mBtnExplorerDeep = CreateViewportBarButton(L"btnExplorerDeep", L"", 24, 4, false);
        mBtnExplorerDeep->Height = 22;
        mBtnExplorerDeep->ImageAlign = ContentAlignment::MiddleCenter;
        mBtnExplorerDeep->Image = MetroEXControls::MetroIcons::Get(
            MetroEXControls::MetroIconKind::DeepCollapse, 14, MetroEXControls::MetroTheme::AccentHover);
        MetroEXControls::MetroChrome::EnableCenteredIconButton(mBtnExplorerDeep, false);
        mBtnExplorerDeep->Click += gcnew EventHandler(this, &MainForm::btnExplorerDeep_Click);
        mToolTip->SetToolTip(mBtnExplorerDeep, L"Deep Collapse: auto-collapse all subfolders when closing a parent folder");

        mBtnExplorerCollapseAll = CreateViewportBarButton(L"btnExplorerCollapseAll", L"", 24, 0, false);
        mBtnExplorerCollapseAll->Height = 22;
        mBtnExplorerCollapseAll->ImageAlign = ContentAlignment::MiddleCenter;
        mBtnExplorerCollapseAll->Image = MetroEXControls::MetroIcons::Get(
            MetroEXControls::MetroIconKind::CollapseAll, 14, MetroEXControls::MetroTheme::TextPrimary);
        MetroEXControls::MetroChrome::EnableCenteredIconButton(mBtnExplorerCollapseAll, false);
        mBtnExplorerCollapseAll->Click += gcnew EventHandler(this, &MainForm::btnExplorerCollapseAll_Click);
        mToolTip->SetToolTip(mBtnExplorerCollapseAll, L"Collapse all expanded folders in Explorer");

        expActions->Controls->Add(mBtnExplorerExportFiltered);
        expActions->Controls->Add(mBtnExplorerDeep);
        expActions->Controls->Add(mBtnExplorerCollapseAll);
        this->pnlExplorerHeader->Controls->Add(expActions);

        // Console panel
        mLogConsolePanel = gcnew MetroEXControls::LogConsolePanel();
        mLogConsolePanel->Dock = DockStyle::Fill;
        mLogConsolePanel->Name = L"logConsolePanel";
        mLogConsolePanel->OnCopyReportClicked += gcnew EventHandler(this, &MainForm::mLogConsolePanel_CopyReportClicked);
        this->splitCenter->Panel2->Controls->Add(mLogConsolePanel);

        // Welcome / Dynamic Archive Dashboard panel with dead-center 3x3 TableLayoutPanel
        mWelcomePanel = gcnew Panel();
        mWelcomePanel->Dock = DockStyle::Fill;
        mWelcomePanel->Name = L"mWelcomePanel";
        mWelcomePanel->Tag = L"base";

        TableLayoutPanel^ centerGrid = gcnew TableLayoutPanel();
        centerGrid->Dock = DockStyle::Fill;
        centerGrid->Tag = L"base";
        centerGrid->ColumnCount = 3;
        centerGrid->RowCount = 3;
        centerGrid->ColumnStyles->Add(gcnew ColumnStyle(SizeType::Percent, 50.0f));
        centerGrid->ColumnStyles->Add(gcnew ColumnStyle(SizeType::AutoSize));
        centerGrid->ColumnStyles->Add(gcnew ColumnStyle(SizeType::Percent, 50.0f));
        centerGrid->RowStyles->Add(gcnew RowStyle(SizeType::Percent, 50.0f));
        centerGrid->RowStyles->Add(gcnew RowStyle(SizeType::AutoSize));
        centerGrid->RowStyles->Add(gcnew RowStyle(SizeType::Percent, 50.0f));

        Panel^ cardHost = gcnew Panel();
        cardHost->Name = L"pnlWelcomeCardHost";
        cardHost->Tag = L"base";
        cardHost->AutoSize = true;
        cardHost->AutoSizeMode = System::Windows::Forms::AutoSizeMode::GrowAndShrink;
        cardHost->Anchor = AnchorStyles::None;

        // State 1a: Creators & Edition Credits card positioned directly above the startup Field Terminal card
        mWelcomeCreditsCard = gcnew Panel();
        mWelcomeCreditsCard->Name = L"pnlWelcomeCredits";
        mWelcomeCreditsCard->Tag = L"card";
        mWelcomeCreditsCard->Location = Point(0, 0);
        mWelcomeCreditsCard->Size = System::Drawing::Size(520, 180);
        mWelcomeCreditsCard->BorderStyle = BorderStyle::None;

        // State 1b: Empty startup Field Terminal card (no archive loaded yet)
        mWelcomeEmptyCard = gcnew Panel();
        mWelcomeEmptyCard->Name = L"pnlWelcomeCard";
        mWelcomeEmptyCard->Tag = L"card";
        mWelcomeEmptyCard->Location = Point(0, 192);
        mWelcomeEmptyCard->Size = System::Drawing::Size(520, 224);
        mWelcomeEmptyCard->BorderStyle = BorderStyle::None;

        mWelcomeEmptyRibbon = gcnew Panel();
        mWelcomeEmptyRibbon->Name = L"pnlWelcomeRibbon";
        mWelcomeEmptyRibbon->Tag = L"header";
        mWelcomeEmptyRibbon->Location = Point(1, 2);
        mWelcomeEmptyRibbon->Size = System::Drawing::Size(518, 32);

        mLblWelcomeHeaderStrip = gcnew Label();
        mLblWelcomeHeaderStrip->Name = L"lblWelcomeHeaderStrip";
        mLblWelcomeHeaderStrip->Text = L"METROEX STUDIO v0.6  //  4A ENGINE RESOURCE TERMINAL";
        mLblWelcomeHeaderStrip->Tag = L"accent";
        mLblWelcomeHeaderStrip->Font = MetroEXControls::MetroTheme::FontDisplaySmall;
        mLblWelcomeHeaderStrip->UseMnemonic = false;
        mLblWelcomeHeaderStrip->Location = Point(14, 6);
        mLblWelcomeHeaderStrip->Size = System::Drawing::Size(490, 20);
        mWelcomeEmptyRibbon->Controls->Add(mLblWelcomeHeaderStrip);

        mLblWelcomeTitle = gcnew Label();
        mLblWelcomeTitle->Text = L"METROEX STUDIO v0.6";
        mLblWelcomeTitle->Tag = L"display";
        mLblWelcomeTitle->UseMnemonic = false;
        mLblWelcomeTitle->Font = MetroEXControls::MetroTheme::FontDisplay;
        mLblWelcomeTitle->Location = Point(24, 46);
        mLblWelcomeTitle->Size = System::Drawing::Size(472, 28);

        mLblWelcomeSub = gcnew Label();
        mLblWelcomeSub->Text = L"Metro 2033 / Last Light Redux & Metro Exodus Resource Explorer\r\nOpen a game folder or single .vfx archive to inspect and export assets.";
        mLblWelcomeSub->Tag = L"muted";
        mLblWelcomeSub->UseMnemonic = false;
        mLblWelcomeSub->Location = Point(24, 78);
        mLblWelcomeSub->Size = System::Drawing::Size(472, 42);

        mBtnWelcomeOpenGame = gcnew Button();
        mBtnWelcomeOpenGame->Name = L"btnWelcomeOpenGame";
        mBtnWelcomeOpenGame->Text = L"Open Game Folder...";
        mBtnWelcomeOpenGame->Tag = L"accent";
        mBtnWelcomeOpenGame->Location = Point(24, 134);
        mBtnWelcomeOpenGame->Size = System::Drawing::Size(230, 38);
        mBtnWelcomeOpenGame->Click += gcnew EventHandler(this, &MainForm::openGameFolderToolStripMenuItem_Click);

        mBtnWelcomeOpenVfx = gcnew Button();
        mBtnWelcomeOpenVfx->Name = L"btnWelcomeOpenVfx";
        mBtnWelcomeOpenVfx->Text = L"Open Single VFX...";
        mBtnWelcomeOpenVfx->Location = Point(266, 134);
        mBtnWelcomeOpenVfx->Size = System::Drawing::Size(230, 38);
        mBtnWelcomeOpenVfx->Click += gcnew EventHandler(this, &MainForm::openSingleVFXArchiveToolStripMenuItem_Click);

        mWelcomeRecentPanel = gcnew Panel();
        mWelcomeRecentPanel->Name = L"pnlWelcomeRecent";
        mWelcomeRecentPanel->Tag = L"elevated";
        mWelcomeRecentPanel->Location = Point(24, 186);
        mWelcomeRecentPanel->Size = System::Drawing::Size(472, 10);
        mWelcomeRecentPanel->Visible = false;

        mWelcomeEmptyCard->Controls->Add(mWelcomeEmptyRibbon);
        mWelcomeEmptyCard->Controls->Add(mLblWelcomeTitle);
        mWelcomeEmptyCard->Controls->Add(mLblWelcomeSub);
        mWelcomeEmptyCard->Controls->Add(mBtnWelcomeOpenGame);
        mWelcomeEmptyCard->Controls->Add(mBtnWelcomeOpenVfx);
        mWelcomeEmptyCard->Controls->Add(mWelcomeRecentPanel);

        // State 2: Loaded Archive Dossier Dashboard ("D-6 Field Terminal")
        mDashboardCard = gcnew Panel();
        mDashboardCard->Name = L"pnlArchiveDashboard";
        mDashboardCard->Tag = L"card";
        mDashboardCard->Location = Point(0, 0);
        mDashboardCard->Size = System::Drawing::Size(564, 384);
        mDashboardCard->BorderStyle = BorderStyle::None;
        mDashboardCard->Visible = false;

        mDashRibbon = gcnew Panel();
        mDashRibbon->Name = L"pnlDashRibbon";
        mDashRibbon->Tag = L"header";
        mDashRibbon->Location = Point(1, 2);
        mDashRibbon->Size = System::Drawing::Size(562, 36);

        mDashStatusPill = gcnew Label();
        mDashStatusPill->Name = L"lblDashStatusPill";
        mDashStatusPill->Text = L"\u25CF ARCHIVE LOADED";
        mDashStatusPill->UseMnemonic = false;
        mDashStatusPill->BackColor = Color::Transparent;
        mDashStatusPill->Font = MetroEXControls::MetroTheme::FontDisplaySmall;
        mDashStatusPill->TextAlign = ContentAlignment::MiddleLeft;
        mDashStatusPill->Location = Point(14, 7);
        mDashStatusPill->Size = System::Drawing::Size(320, 22);

        mDashTexDbBadge = gcnew Label();
        mDashTexDbBadge->Name = L"lblDashTexDbBadge";
        mDashTexDbBadge->Text = L"";
        mDashTexDbBadge->Tag = L"muted";
        mDashTexDbBadge->UseMnemonic = false;
        mDashTexDbBadge->BackColor = Color::Transparent;
        mDashTexDbBadge->TextAlign = ContentAlignment::MiddleRight;
        mDashTexDbBadge->Font = MetroEXControls::MetroTheme::FontSectionHdr;
        mDashTexDbBadge->Location = Point(236, 9);
        mDashTexDbBadge->Size = System::Drawing::Size(312, 18);

        mDashRibbon->Controls->Add(mDashStatusPill);
        mDashRibbon->Controls->Add(mDashTexDbBadge);

        mDashGameTitle = gcnew Label();
        mDashGameTitle->Name = L"lblDashGameTitle";
        mDashGameTitle->Text = L"Metro Archive";
        mDashGameTitle->Tag = L"display";
        mDashGameTitle->UseMnemonic = false;
        mDashGameTitle->Font = MetroEXControls::MetroTheme::FontDisplay;
        mDashGameTitle->Location = Point(24, 50);
        mDashGameTitle->Size = System::Drawing::Size(516, 28);

        mDashSourcePath = gcnew Label();
        mDashSourcePath->Name = L"lblDashSourcePath";
        mDashSourcePath->Text = L"";
        mDashSourcePath->Tag = L"muted";
        mDashSourcePath->UseMnemonic = false;
        mDashSourcePath->AutoEllipsis = true;
        mDashSourcePath->Font = MetroEXControls::MetroTheme::FontMono;
        mDashSourcePath->Location = Point(24, 80);
        mDashSourcePath->Size = System::Drawing::Size(516, 20);

        Panel^ tileFiles   = CreateDashboardStatTile(L"FILES",     mLblDashTileFilesCap,   mDashStatFiles,   24,  110, 122, 66);
        Panel^ tileFolders = CreateDashboardStatTile(L"FOLDERS",   mLblDashTileFoldersCap, mDashStatFolders, 155, 110, 122, 66);
        Panel^ tileVfx     = CreateDashboardStatTile(L"VFX PACKS", mLblDashTileVfxCap,     mDashStatVfx,     286, 110, 122, 66);
        Panel^ tileConfigs = CreateDashboardStatTile(L"CONFIGS",   mLblDashTileConfigsCap, mDashStatConfigs, 417, 110, 122, 66);
        mDashStatFiles->Paint   += gcnew PaintEventHandler(this, &MainForm::mDashStatValue_Paint);
        mDashStatFolders->Paint += gcnew PaintEventHandler(this, &MainForm::mDashStatValue_Paint);
        mDashStatVfx->Paint     += gcnew PaintEventHandler(this, &MainForm::mDashStatValue_Paint);
        mDashStatConfigs->Paint += gcnew PaintEventHandler(this, &MainForm::mDashStatValue_Paint);

        mLblDashQuickHdr = gcnew Label();
        mLblDashQuickHdr->Text = L"QUICK BROWSE";
        mLblDashQuickHdr->Tag = L"section";
        mLblDashQuickHdr->UseMnemonic = false;
        mLblDashQuickHdr->Location = Point(24, 188);
        mLblDashQuickHdr->Size = System::Drawing::Size(280, 18);

        // 2x2 unified Metro stencil quick-browse cards (matches Demo 3)
        mBtnDashQuickModels = gcnew Button();
        mBtnDashQuickModels->Name = L"btnDashQuickModels";
        mBtnDashQuickModels->Text = L"Models (.model)";
        mBtnDashQuickModels->Location = Point(24, 210);
        mBtnDashQuickModels->Size = System::Drawing::Size(252, 38);
        mBtnDashQuickModels->Click += gcnew EventHandler(this, &MainForm::btnDashQuickModels_Click);

        mBtnDashQuickTextures = gcnew Button();
        mBtnDashQuickTextures->Name = L"btnDashQuickTextures";
        mBtnDashQuickTextures->Text = L"Textures (.512)";
        mBtnDashQuickTextures->Location = Point(287, 210);
        mBtnDashQuickTextures->Size = System::Drawing::Size(252, 38);
        mBtnDashQuickTextures->Click += gcnew EventHandler(this, &MainForm::btnDashQuickTextures_Click);

        mBtnDashQuickSounds = gcnew Button();
        mBtnDashQuickSounds->Name = L"btnDashQuickSounds";
        mBtnDashQuickSounds->Text = L"Sounds (.vba)";
        mBtnDashQuickSounds->Location = Point(24, 254);
        mBtnDashQuickSounds->Size = System::Drawing::Size(252, 38);
        mBtnDashQuickSounds->Click += gcnew EventHandler(this, &MainForm::btnDashQuickSounds_Click);

        mBtnDashQuickLocs = gcnew Button();
        mBtnDashQuickLocs->Name = L"btnDashQuickLocs";
        mBtnDashQuickLocs->Text = L"Strings (.lng)";
        mBtnDashQuickLocs->Location = Point(287, 254);
        mBtnDashQuickLocs->Size = System::Drawing::Size(252, 38);
        mBtnDashQuickLocs->Click += gcnew EventHandler(this, &MainForm::btnDashQuickLocs_Click);

        mLblDashTip = gcnew Label();
        mLblDashTip->Text = L"Select any file in the Explorer tree on the left to inspect or preview in 3D / 2D.";
        mLblDashTip->Tag = L"muted";
        mLblDashTip->UseMnemonic = false;
        mLblDashTip->Location = Point(24, 300);
        mLblDashTip->Size = System::Drawing::Size(516, 20);

        mBtnDashSwitchGame = gcnew Button();
        mBtnDashSwitchGame->Name = L"btnDashSwitchGame";
        mBtnDashSwitchGame->Text = L"Switch Game Folder...";
        mBtnDashSwitchGame->Tag = L"accent";
        mBtnDashSwitchGame->Location = Point(24, 328);
        mBtnDashSwitchGame->Size = System::Drawing::Size(190, 36);
        mBtnDashSwitchGame->Click += gcnew EventHandler(this, &MainForm::openGameFolderToolStripMenuItem_Click);

        mBtnDashSwitchVfx = gcnew Button();
        mBtnDashSwitchVfx->Name = L"btnDashSwitchVfx";
        mBtnDashSwitchVfx->Text = L"Open Single VFX...";
        mBtnDashSwitchVfx->Location = Point(222, 328);
        mBtnDashSwitchVfx->Size = System::Drawing::Size(156, 36);
        mBtnDashSwitchVfx->Click += gcnew EventHandler(this, &MainForm::openSingleVFXArchiveToolStripMenuItem_Click);

        mBtnDashClearFilter = gcnew Button();
        mBtnDashClearFilter->Name = L"btnDashClearFilter";
        mBtnDashClearFilter->Text = L"Reset Explorer Tree";
        mBtnDashClearFilter->Location = Point(386, 328);
        mBtnDashClearFilter->Size = System::Drawing::Size(153, 36);
        mBtnDashClearFilter->Click += gcnew EventHandler(this, &MainForm::btnDashClearFilter_Click);

        // Right-column D-6 Field Radio Terminal illustration (auto-shown when archive art loaded & viewport wide enough)
        mDashRadioPanel = gcnew Panel();
        mDashRadioPanel->Name = L"pnlDashRadioArt";
        mDashRadioPanel->Location = Point(558, 46);
        mDashRadioPanel->Size = System::Drawing::Size(272, 326);
        mDashRadioPanel->BackColor = Color::Transparent;
        mDashRadioPanel->Visible = false;
        mDashRadioPanel->Paint += gcnew PaintEventHandler(this, &MainForm::mDashRadioPanel_Paint);

        mDashboardCard->Controls->Add(mDashRibbon);
        mDashboardCard->Controls->Add(mDashGameTitle);
        mDashboardCard->Controls->Add(mDashSourcePath);
        mDashboardCard->Controls->Add(tileFiles);
        mDashboardCard->Controls->Add(tileFolders);
        mDashboardCard->Controls->Add(tileVfx);
        mDashboardCard->Controls->Add(tileConfigs);
        mDashboardCard->Controls->Add(mLblDashQuickHdr);
        mDashboardCard->Controls->Add(mBtnDashQuickModels);
        mDashboardCard->Controls->Add(mBtnDashQuickTextures);
        mDashboardCard->Controls->Add(mBtnDashQuickSounds);
        mDashboardCard->Controls->Add(mBtnDashQuickLocs);
        mDashboardCard->Controls->Add(mLblDashTip);
        mDashboardCard->Controls->Add(mBtnDashSwitchGame);
        mDashboardCard->Controls->Add(mBtnDashSwitchVfx);
        mDashboardCard->Controls->Add(mBtnDashClearFilter);
        mDashboardCard->Controls->Add(mDashRadioPanel);

        cardHost->Controls->Add(mWelcomeCreditsCard);
        cardHost->Controls->Add(mWelcomeEmptyCard);
        cardHost->Controls->Add(mDashboardCard);
        centerGrid->Controls->Add(cardHost, 1, 1);
        mWelcomePanel->Controls->Add(centerGrid);
        this->pnlViewers->Controls->Add(mWelcomePanel);

        // Inspector empty state hint
        mInspectorEmptyLabel = gcnew Label();
        mInspectorEmptyLabel->Dock = DockStyle::Fill;
        mInspectorEmptyLabel->TextAlign = ContentAlignment::MiddleCenter;
        mInspectorEmptyLabel->Tag = L"muted";
        mInspectorEmptyLabel->Name = L"mInspectorEmptyLabel";
        mInspectorEmptyLabel->Text = L"Select a texture or 3D model\r\nto inspect its properties.";
        this->pnlMetaProps->Controls->Add(mInspectorEmptyLabel);
    }

    void MainForm::ApplyStudioTheme() {
        MetroEXControls::MetroTheme::Apply(this);
        if (mDashRibbon) {
            // Attach AFTER MetroTheme::Apply so gold Metro 'M' logo paints on top of the scratched steel header strip
            mDashRibbon->Paint -= gcnew PaintEventHandler(this, &MainForm::mDashRibbon_Paint);
            mDashRibbon->Paint += gcnew PaintEventHandler(this, &MainForm::mDashRibbon_Paint);
        }
        MetroEXControls::MetroTheme::StyleContextMenu(this->ctxMenuExportTexture);
        MetroEXControls::MetroTheme::StyleContextMenu(this->ctxMenuExportModel);
        MetroEXControls::MetroTheme::StyleContextMenu(this->ctxMenuExportSound);
        MetroEXControls::MetroTheme::StyleContextMenu(this->ctxMenuExportRaw);
        MetroEXControls::MetroTheme::StyleContextMenu(this->ctxMenuExportFolder);
        MetroEXControls::MetroTheme::StyleContextMenu(this->ctxMenuExportBin);
        MetroEXControls::MetroTheme::StyleContextMenu(this->ctxMenuExportLocalization);
        StyleCheckableContextMenu(mCtxVpCamera);
        StyleCheckableContextMenu(mCtxVpShading);
        StyleCheckableContextMenu(mCtxVpOverlays);
        StyleCheckableContextMenu(mCtxVpRig);
        this->statusLabelGame->ForeColor = MetroEXControls::MetroTheme::AccentHover;
        if (mLblVpCameraInfo) {
            mLblVpCameraInfo->ForeColor = MetroEXControls::MetroTheme::AccentSteel;
        }
        if (mLblVpModelWarning) {
            mLblVpModelWarning->BackColor = MetroEXControls::MetroTheme::SurfaceStatusWarn;
            mLblVpModelWarning->ForeColor = MetroEXControls::MetroTheme::StatusWarn;
        }
        if (mModelInfoPanel) {
            mModelInfoPanel->ApplyDarkSubStyling();
        }
    }

    void MainForm::RestoreLayoutFromSettings() {
        const MEXSettings& s = MEXSettings::Get();
        if (s.ui.windowWidth >= 900 && s.ui.windowHeight >= 600) {
            this->ClientSize = System::Drawing::Size(s.ui.windowWidth, s.ui.windowHeight);
        }
        if (s.ui.windowMaximized) {
            this->WindowState = FormWindowState::Maximized;
        }

        try {
            int maxLeft = (std::max)(220, this->splitContainer1->Width - 420);
            int leftW = (std::max)(200, (std::min)(s.ui.leftPanelWidth, maxLeft));
            this->splitContainer1->SplitterDistance = leftW;

            int inspW = (std::max)(240, (std::min)(s.ui.inspectorWidth, 480));
            if (this->splitRight->Width > inspW + 250) {
                this->splitRight->SplitterDistance = this->splitRight->Width - inspW;
            }

            int logH = (std::max)(100, (std::min)(s.ui.bottomLogHeight, 400));
            if (this->splitCenter->Height > logH + 180) {
                this->splitCenter->SplitterDistance = this->splitCenter->Height - logH;
            }
            this->splitCenter->Panel2Collapsed = !s.ui.showLogPanel;
            this->toolBtnToggleConsole->Checked = s.ui.showLogPanel;
        } catch (...) {
        }
    }

    void MainForm::SaveLayoutToSettings() {
        MEXSettings& s = MEXSettings::Get();
        s.ui.windowMaximized = (this->WindowState == FormWindowState::Maximized);
        if (this->WindowState == FormWindowState::Normal) {
            s.ui.windowWidth = this->ClientSize.Width;
            s.ui.windowHeight = this->ClientSize.Height;
        }
        s.ui.leftPanelWidth = this->splitContainer1->SplitterDistance;
        if (this->splitRight->Width > this->splitRight->SplitterDistance) {
            s.ui.inspectorWidth = this->splitRight->Width - this->splitRight->SplitterDistance;
        }
        s.ui.showLogPanel = !this->splitCenter->Panel2Collapsed;
        if (!this->splitCenter->Panel2Collapsed && this->splitCenter->Height > this->splitCenter->SplitterDistance) {
            s.ui.bottomLogHeight = this->splitCenter->Height - this->splitCenter->SplitterDistance;
        }
    }

    void MainForm::SetStartupOptions(bool hasMcpOverride, bool mcpEnabled, int mcpPortOverride, String^ startupGamePath, String^ startupVfxPath) {
        mHasMcpOverride = hasMcpOverride;
        mMcpOverrideEnabled = mcpEnabled;
        mMcpPortOverride = mcpPortOverride;
        mStartupGamePath = startupGamePath;
        mStartupVfxPath = startupVfxPath;
    }

    void MainForm::MainForm_Load(System::Object^, System::EventArgs^) {
        // 2D Texture Inspector Host (top HUD bar + zoomable ImagePanel)
        mImageHost = gcnew Panel();
        mImageHost->Dock = DockStyle::Fill;
        mImageHost->Name = L"mImageHost";
        mImageHost->Tag = L"base";

        mImageTopBar = gcnew Panel();
        mImageTopBar->Dock = DockStyle::Top;
        mImageTopBar->Height = 32;
        mImageTopBar->Name = L"mImageTopBar";
        mImageTopBar->Tag = L"elevated";
        mImageTopBar->Paint += gcnew PaintEventHandler(this, &MainForm::mHudBarBottomBorder_Paint);

        FlowLayoutPanel^ imgFlow = gcnew FlowLayoutPanel();
        imgFlow->Dock = DockStyle::Fill;
        imgFlow->FlowDirection = FlowDirection::LeftToRight;
        imgFlow->WrapContents = false;
        imgFlow->Padding = System::Windows::Forms::Padding(6, 4, 4, 1);
        imgFlow->Name = L"imgTopFlow";
        imgFlow->Tag = L"elevated";
        imgFlow->Paint += gcnew PaintEventHandler(this, &MainForm::mHudBarBottomBorder_Paint);

        mBtnImgChRgba = CreateViewportBarButton(L"btnImgChRgba", L"RGBA", 46, 2, false);
        mBtnImgChRgba->Click += gcnew EventHandler(this, &MainForm::btnImgChRgba_Click);
        mBtnImgChRgb  = CreateViewportBarButton(L"btnImgChRgb",  L"RGB",  38, 2, false);
        mBtnImgChRgb->Click  += gcnew EventHandler(this, &MainForm::btnImgChRgb_Click);
        mBtnImgChR    = CreateViewportBarButton(L"btnImgChR",    L"R",    26, 2, false);
        mBtnImgChR->Click    += gcnew EventHandler(this, &MainForm::btnImgChR_Click);
        mBtnImgChG    = CreateViewportBarButton(L"btnImgChG",    L"G",    26, 2, false);
        mBtnImgChG->Click    += gcnew EventHandler(this, &MainForm::btnImgChG_Click);
        mBtnImgChB    = CreateViewportBarButton(L"btnImgChB",    L"B",    26, 2, false);
        mBtnImgChB->Click    += gcnew EventHandler(this, &MainForm::btnImgChB_Click);
        mBtnImgChA    = CreateViewportBarButton(L"btnImgChA",    L"A",    26, 2, false);
        mBtnImgChA->Click    += gcnew EventHandler(this, &MainForm::btnImgChA_Click);

        mBtnImgAlpha  = CreateViewportBarButton(L"btnImgAlpha",  L"Alpha", 64, 2, false);
        StyleViewportIconButton(mBtnImgAlpha, MetroEXControls::MetroIconKind::Alpha, MetroEXControls::MetroTheme::AccentHover, 64);
        mBtnImgAlpha->Click  += gcnew EventHandler(this, &MainForm::btnImgAlpha_Click);
        mToolTip->SetToolTip(mBtnImgAlpha, L"Toggle alpha channel transparency preview");

        mCmbImgMip = gcnew MetroEXControls::DarkComboBox();
        mCmbImgMip->Name = L"cmbImgMip";
        mCmbImgMip->Size = System::Drawing::Size(128, 22);
        mCmbImgMip->Margin = System::Windows::Forms::Padding(0, 1, 2, 0);
        mCmbImgMip->Font = gcnew System::Drawing::Font(L"Segoe UI", 8.0f);
        mCmbImgMip->SelectedIndexChanged += gcnew EventHandler(this, &MainForm::cmbImgMip_SelectedIndexChanged);

        mBtnImgFit = CreateViewportBarButton(L"btnImgFit", L"Fit",  36, 2, false);
        mBtnImgFit->Click += gcnew EventHandler(this, &MainForm::btnImgFit_Click);
        mBtnImg100 = CreateViewportBarButton(L"btnImg100", L"100%", 44, 2, false);
        mBtnImg100->Click += gcnew EventHandler(this, &MainForm::btnImg100_Click);

        mBtnImgSurfAlbedo = CreateViewportBarButton(L"btnImgSurfAlbedo", L"Albedo", 54, 2, false);
        mBtnImgSurfAlbedo->Click += gcnew EventHandler(this, &MainForm::btnImgSurfAlbedo_Click);
        mBtnImgSurfBump   = CreateViewportBarButton(L"btnImgSurfBump",   L"Bump",   48, 2, false);
        mBtnImgSurfBump->Click   += gcnew EventHandler(this, &MainForm::btnImgSurfBump_Click);
        mBtnImgSurfDetail = CreateViewportBarButton(L"btnImgSurfDetail", L"Detail", 48, 4, false);
        mBtnImgSurfDetail->Click += gcnew EventHandler(this, &MainForm::btnImgSurfDetail_Click);

        mLblImgGrpCh = AddHudGroupCaption(imgFlow, L"CH");
        imgFlow->Controls->Add(mBtnImgChRgba);
        imgFlow->Controls->Add(mBtnImgChRgb);
        imgFlow->Controls->Add(mBtnImgChR);
        imgFlow->Controls->Add(mBtnImgChG);
        imgFlow->Controls->Add(mBtnImgChB);
        imgFlow->Controls->Add(mBtnImgChA);
        AddHudDivider(imgFlow);
        imgFlow->Controls->Add(mBtnImgAlpha);
        AddHudDivider(imgFlow);
        imgFlow->Controls->Add(mCmbImgMip);
        AddHudDivider(imgFlow);
        mLblImgGrpView = AddHudGroupCaption(imgFlow, L"VIEW");
        imgFlow->Controls->Add(mBtnImgFit);
        imgFlow->Controls->Add(mBtnImg100);
        AddHudDivider(imgFlow);
        mLblImgGrpSurf = AddHudGroupCaption(imgFlow, L"MAP");
        imgFlow->Controls->Add(mBtnImgSurfAlbedo);
        imgFlow->Controls->Add(mBtnImgSurfBump);
        imgFlow->Controls->Add(mBtnImgSurfDetail);
        mImageTopBar->Controls->Add(imgFlow);

        mImagePanel = gcnew ImagePanel();
        mImagePanel->Dock = DockStyle::Fill;
        mImagePanel->Name = L"mImagePanel";
        mImagePanel->AutoScroll = true;

        mImageHost->Controls->Add(mImagePanel);
        mImageHost->Controls->Add(mImageTopBar);
        this->pnlViewers->Controls->Add(mImageHost);

        mSoundPanel = gcnew SoundPanel();
        this->pnlViewers->Controls->Add(mSoundPanel);
        mSoundPanel->Dock = DockStyle::Fill;
        mSoundPanel->Name = L"mSoundPanel";
        mSoundPanel->ExportRequested += gcnew System::Action(this, &MainForm::mSoundPanel_ExportRequested);

        mLocalizationPanel = gcnew LocalizationPanel();
        this->pnlViewers->Controls->Add(mLocalizationPanel);
        mLocalizationPanel->Dock = DockStyle::Fill;
        mLocalizationPanel->Name = L"mLocalizationPanel";
        mLocalizationPanel->OpenInEditorRequested += gcnew System::Action(this, &MainForm::mLocalizationPanel_OpenInEditorRequested);

        mTextPreviewPanel = gcnew TextPreviewPanel();
        this->pnlViewers->Controls->Add(mTextPreviewPanel);
        mTextPreviewPanel->Dock = DockStyle::Fill;
        mTextPreviewPanel->Name = L"mTextPreviewPanel";
        mTextPreviewPanel->ExportRequested += gcnew System::Action(this, &MainForm::mTextPreviewPanel_ExportRequested);

        // 3D Viewport Host (clean 8-item 3D context bar + collapsible Face/Angles drawer + DX11 canvas + bottom hint strip)
        mViewportHost = gcnew Panel();
        mViewportHost->Dock = DockStyle::Fill;
        mViewportHost->Name = L"mViewportHost";
        mViewportHost->Tag = L"base";

        mViewportTopBar = gcnew Panel();
        mViewportTopBar->Dock = DockStyle::Top;
        mViewportTopBar->Height = 34;
        mViewportTopBar->Name = L"mViewportTopBar";
        mViewportTopBar->Tag = L"elevated";
        mViewportTopBar->Paint += gcnew PaintEventHandler(this, &MainForm::mHudBarBottomBorder_Paint);

        FlowLayoutPanel^ vpLeftFlow = gcnew FlowLayoutPanel();
        vpLeftFlow->Dock = DockStyle::Fill;
        vpLeftFlow->FlowDirection = FlowDirection::LeftToRight;
        vpLeftFlow->WrapContents = false;
        vpLeftFlow->Padding = System::Windows::Forms::Padding(6, 5, 4, 1);
        vpLeftFlow->Name = L"vpLeftFlow";
        vpLeftFlow->Tag = L"elevated";
        vpLeftFlow->Paint += gcnew PaintEventHandler(this, &MainForm::mHudBarBottomBorder_Paint);
        vpLeftFlow->MouseMove += gcnew MouseEventHandler(this, &MainForm::mVpLeftFlow_MouseMove);
        vpLeftFlow->MouseLeave += gcnew EventHandler(this, &MainForm::mVpLeftFlow_MouseLeave);
        mVpLeftFlow = vpLeftFlow;

        FlowLayoutPanel^ vpRightFlow = gcnew FlowLayoutPanel();
        vpRightFlow->Dock = DockStyle::Right;
        vpRightFlow->AutoSize = true;
        vpRightFlow->AutoSizeMode = System::Windows::Forms::AutoSizeMode::GrowAndShrink;
        vpRightFlow->FlowDirection = FlowDirection::LeftToRight;
        vpRightFlow->WrapContents = false;
        vpRightFlow->Padding = System::Windows::Forms::Padding(2, 5, 8, 1);
        vpRightFlow->Name = L"vpRightFlow";
        vpRightFlow->Tag = L"elevated";
        vpRightFlow->Paint += gcnew PaintEventHandler(this, &MainForm::mHudBarBottomBorder_Paint);

        // 8 clean tactical controls on the 3D Context Bar
        mBtnVpFocus = CreateViewportBarButton(L"btnVpFocus", L"Focus", 68, 4, true);
        StyleViewportIconButton(mBtnVpFocus, MetroEXControls::MetroIconKind::Focus, Color::FromArgb(20, 18, 15), 68, false);
        mBtnVpFocus->Click += gcnew EventHandler(this, &MainForm::btnVpFocus_Click);

        mBtnVpCameraMenu = CreateViewportBarButton(L"btnVpCameraMenu", L"Camera \u25BE", 84, 4, false);
        StyleViewportIconButton(mBtnVpCameraMenu, MetroEXControls::MetroIconKind::Camera, MetroEXControls::MetroTheme::TextPrimary, 84);
        mBtnVpCameraMenu->Click += gcnew EventHandler(this, &MainForm::btnVpCameraMenu_Click);

        mBtnVpShadingMenu = CreateViewportBarButton(L"btnVpShadingMenu", L"PBR \u25BE", 72, 4, false);
        StyleViewportIconButton(mBtnVpShadingMenu, MetroEXControls::MetroIconKind::Shading, MetroEXControls::MetroTheme::TextPrimary, 72);
        mBtnVpShadingMenu->Click += gcnew EventHandler(this, &MainForm::btnVpShadingMenu_Click);

        mBtnVpOverlaysMenu = CreateViewportBarButton(L"btnVpOverlaysMenu", L"Overlays (1) \u25BE", 108, 4, false);
        StyleViewportIconButton(mBtnVpOverlaysMenu, MetroEXControls::MetroIconKind::Overlays, MetroEXControls::MetroTheme::TextPrimary, 108);
        mBtnVpOverlaysMenu->Click += gcnew EventHandler(this, &MainForm::btnVpOverlaysMenu_Click);

        mBtnVpRigMenu = CreateViewportBarButton(L"btnVpRigMenu", L"Rig \u25BE", 68, 4, false);
        StyleViewportIconButton(mBtnVpRigMenu, MetroEXControls::MetroIconKind::Rig, MetroEXControls::MetroTheme::TextPrimary, 68);
        mBtnVpRigMenu->Click += gcnew EventHandler(this, &MainForm::btnVpRigMenu_Click);

        mBtnVpAttach = CreateViewportBarButton(L"btnVpAttach", L"Attach", 72, 4, false);
        StyleViewportIconButton(mBtnVpAttach, MetroEXControls::MetroIconKind::Attach, MetroEXControls::MetroTheme::TextPrimary, 72);
        mBtnVpAttach->Click += gcnew EventHandler(this, &MainForm::btnVpAttach_Click);

        mBtnVpAutoAttach = CreateViewportBarButton(L"btnVpAutoAttach", L"Auto-HUD", 86, 4, false);
        StyleViewportIconButton(mBtnVpAutoAttach, MetroEXControls::MetroIconKind::AutoHud, MetroEXControls::MetroTheme::TextPrimary, 86);
        mBtnVpAutoAttach->Click += gcnew EventHandler(this, &MainForm::btnVpAutoAttach_Click);

        mBtnVpHudProps = CreateViewportBarButton(L"btnVpHudProps", L"Props", 70, 0, false);
        StyleViewportIconButton(mBtnVpHudProps, MetroEXControls::MetroIconKind::HudProps, MetroEXControls::MetroTheme::TextPrimary, 70);
        mBtnVpHudProps->Click += gcnew EventHandler(this, &MainForm::btnVpHudProps_Click);

        mBtnVpAlphaFxToggle = CreateViewportBarButton(L"btnVpAlphaFxToggle", L"Alpha / FX \u25BE", 98, 4, false);
        StyleViewportIconButton(mBtnVpAlphaFxToggle, MetroEXControls::MetroIconKind::Alpha, MetroEXControls::MetroTheme::TextSecondary, 98);
        mBtnVpAlphaFxToggle->Click += gcnew EventHandler(this, &MainForm::btnVpAlphaFxToggle_Click);

        mBtnVpPrecisionToggle = CreateViewportBarButton(L"btnVpPrecisionToggle", L"Face / Angles \u25BE", 112, 0, false);
        StyleViewportIconButton(mBtnVpPrecisionToggle, MetroEXControls::MetroIconKind::FaceTarget, MetroEXControls::MetroTheme::TextSecondary, 112);
        mBtnVpPrecisionToggle->Click += gcnew EventHandler(this, &MainForm::btnVpPrecisionToggle_Click);

        // Dropdown 1: Camera Presets + Projection + Reset
        mCtxVpCamera = gcnew System::Windows::Forms::ContextMenuStrip(this->components);
        mCtxVpCamera->Name = L"ctxVpCamera";
        mMiCamReset  = gcnew ToolStripMenuItem(L"Reset Camera [R]");        mMiCamReset->Name  = L"miCamReset";  mMiCamReset->Click  += gcnew EventHandler(this, &MainForm::miCamReset_Click);
        mMiCamIso    = gcnew ToolStripMenuItem(L"Isometric");               mMiCamIso->Name    = L"miCamIso";    mMiCamIso->Click    += gcnew EventHandler(this, &MainForm::miCamIso_Click);
        mMiCamFront  = gcnew ToolStripMenuItem(L"Front [1]");               mMiCamFront->Name  = L"miCamFront";  mMiCamFront->Click  += gcnew EventHandler(this, &MainForm::miCamFront_Click);
        mMiCamBack   = gcnew ToolStripMenuItem(L"Back [2]");                mMiCamBack->Name   = L"miCamBack";   mMiCamBack->Click   += gcnew EventHandler(this, &MainForm::miCamBack_Click);
        mMiCamLeft   = gcnew ToolStripMenuItem(L"Left [7]");                mMiCamLeft->Name   = L"miCamLeft";   mMiCamLeft->Click   += gcnew EventHandler(this, &MainForm::miCamLeft_Click);
        mMiCamRight  = gcnew ToolStripMenuItem(L"Right [3]");               mMiCamRight->Name  = L"miCamRight";  mMiCamRight->Click  += gcnew EventHandler(this, &MainForm::miCamRight_Click);
        mMiCamTop    = gcnew ToolStripMenuItem(L"Top [4]");                 mMiCamTop->Name    = L"miCamTop";    mMiCamTop->Click    += gcnew EventHandler(this, &MainForm::miCamTop_Click);
        mMiCamBottom = gcnew ToolStripMenuItem(L"Bottom [6]");              mMiCamBottom->Name = L"miCamBottom"; mMiCamBottom->Click += gcnew EventHandler(this, &MainForm::miCamBottom_Click);
        mMiCamPersp  = gcnew ToolStripMenuItem(L"Perspective");             mMiCamPersp->Name  = L"miCamPersp";  mMiCamPersp->Click  += gcnew EventHandler(this, &MainForm::miCamPersp_Click);
        mMiCamOrtho  = gcnew ToolStripMenuItem(L"Orthographic [P]");        mMiCamOrtho->Name  = L"miCamOrtho";  mMiCamOrtho->Click  += gcnew EventHandler(this, &MainForm::miCamOrtho_Click);
        mCtxVpCamera->Items->AddRange(gcnew cli::array<ToolStripItem^>{
            mMiCamReset, gcnew ToolStripSeparator(),
            mMiCamIso, mMiCamFront, mMiCamBack, mMiCamLeft, mMiCamRight, mMiCamTop, mMiCamBottom,
            gcnew ToolStripSeparator(), mMiCamPersp, mMiCamOrtho
        });

        // Dropdown 2: Shading Modes + FX Shaders + Alpha A2C + MSAA Anti-Aliasing
        mCtxVpShading = gcnew System::Windows::Forms::ContextMenuStrip(this->components);
        mCtxVpShading->Name = L"ctxVpShading";
        mMiShadePbr          = gcnew ToolStripMenuItem(L"PBR");                                mMiShadePbr->Name          = L"miShadePbr";          mMiShadePbr->Click          += gcnew EventHandler(this, &MainForm::miShadePbr_Click);
        mMiShadeUnlit        = gcnew ToolStripMenuItem(L"Unlit (Albedo)");                     mMiShadeUnlit->Name        = L"miShadeUnlit";        mMiShadeUnlit->Click        += gcnew EventHandler(this, &MainForm::miShadeUnlit_Click);
        mMiShadeNormals      = gcnew ToolStripMenuItem(L"World Normals");                      mMiShadeNormals->Name      = L"miShadeNormals";      mMiShadeNormals->Click      += gcnew EventHandler(this, &MainForm::miShadeNormals_Click);
        mMiShadeClay         = gcnew ToolStripMenuItem(L"Clay");                               mMiShadeClay->Name         = L"miShadeClay";         mMiShadeClay->Click         += gcnew EventHandler(this, &MainForm::miShadeClay_Click);
        mMiShadeUv           = gcnew ToolStripMenuItem(L"UV Grid");                            mMiShadeUv->Name           = L"miShadeUv";           mMiShadeUv->Click           += gcnew EventHandler(this, &MainForm::miShadeUv_Click);
        mMiShadeFxShaders    = gcnew ToolStripMenuItem(L"FX Shaders (lasers, light, dust)");   mMiShadeFxShaders->Name    = L"miShadeFxShaders";    mMiShadeFxShaders->Click    += gcnew EventHandler(this, &MainForm::miShadeFxShaders_Click);
        mMiShadeEmissiveGlow = gcnew ToolStripMenuItem(L"Emissive Glow (reticles, lamps)");    mMiShadeEmissiveGlow->Name = L"miShadeEmissiveGlow"; mMiShadeEmissiveGlow->Click += gcnew EventHandler(this, &MainForm::miShadeEmissiveGlow_Click);
        mMiShadeAlphaA2C     = gcnew ToolStripMenuItem(L"Alpha Edge AA (A2C)");                mMiShadeAlphaA2C->Name     = L"miShadeAlphaA2C";     mMiShadeAlphaA2C->Click     += gcnew EventHandler(this, &MainForm::miShadeAlphaA2C_Click);
        mMiShadeAaMenu       = gcnew ToolStripMenuItem(L"Anti-Aliasing (MSAA)");               mMiShadeAaMenu->Name       = L"miShadeAaMenu";
        mMiShadeAaOff        = gcnew ToolStripMenuItem(L"Off (1x)");                           mMiShadeAaOff->Name        = L"miShadeAaOff";        mMiShadeAaOff->Click        += gcnew EventHandler(this, &MainForm::miShadeAaOff_Click);
        mMiShadeAa2x         = gcnew ToolStripMenuItem(L"2x MSAA");                            mMiShadeAa2x->Name         = L"miShadeAa2x";         mMiShadeAa2x->Click         += gcnew EventHandler(this, &MainForm::miShadeAa2x_Click);
        mMiShadeAa4x         = gcnew ToolStripMenuItem(L"4x MSAA");                            mMiShadeAa4x->Name         = L"miShadeAa4x";         mMiShadeAa4x->Click         += gcnew EventHandler(this, &MainForm::miShadeAa4x_Click);
        mMiShadeAa8x         = gcnew ToolStripMenuItem(L"8x MSAA");                            mMiShadeAa8x->Name         = L"miShadeAa8x";         mMiShadeAa8x->Click         += gcnew EventHandler(this, &MainForm::miShadeAa8x_Click);
        mMiShadeAaMenu->DropDownItems->AddRange(gcnew cli::array<ToolStripItem^>{
            mMiShadeAaOff, mMiShadeAa2x, mMiShadeAa4x, mMiShadeAa8x
        });
        mMiShadeAlphaFxPanel = gcnew ToolStripMenuItem(L"Alpha / FX / AA Panel...");           mMiShadeAlphaFxPanel->Name = L"miShadeAlphaFxPanel"; mMiShadeAlphaFxPanel->Click += gcnew EventHandler(this, &MainForm::miShadeAlphaFxPanel_Click);
        mCtxVpShading->Items->AddRange(gcnew cli::array<ToolStripItem^>{
            mMiShadePbr, mMiShadeUnlit, mMiShadeNormals, mMiShadeClay, mMiShadeUv,
            gcnew ToolStripSeparator(),
            mMiShadeFxShaders, mMiShadeEmissiveGlow, mMiShadeAlphaA2C, mMiShadeAaMenu,
            gcnew ToolStripSeparator(),
            mMiShadeAlphaFxPanel
        });

        // Dropdown 3: Viewport Overlays (multi-toggle: stays open while clicking checkmarks!)
        mCtxVpOverlays = gcnew System::Windows::Forms::ContextMenuStrip(this->components);
        mCtxVpOverlays->Name = L"ctxVpOverlays";
        mCtxVpOverlays->Closing += gcnew ToolStripDropDownClosingEventHandler(this, &MainForm::ctxVpOverlays_Closing);
        mMiOvGrid      = gcnew ToolStripMenuItem(L"Floor Grid & Axes [G]"); mMiOvGrid->Name      = L"miOvGrid";      mMiOvGrid->Click      += gcnew EventHandler(this, &MainForm::miOvGrid_Click);
        mMiOvWireframe = gcnew ToolStripMenuItem(L"Wireframe [W]");         mMiOvWireframe->Name = L"miOvWireframe"; mMiOvWireframe->Click += gcnew EventHandler(this, &MainForm::miOvWireframe_Click);
        mMiOvCollision = gcnew ToolStripMenuItem(L"Collision Geometry");    mMiOvCollision->Name = L"miOvCollision"; mMiOvCollision->Click += gcnew EventHandler(this, &MainForm::miOvCollision_Click);
        mMiOvBones     = gcnew ToolStripMenuItem(L"Skeleton Bones [B]");    mMiOvBones->Name     = L"miOvBones";     mMiOvBones->Click     += gcnew EventHandler(this, &MainForm::miOvBones_Click);
        mMiOvBoneNames = gcnew ToolStripMenuItem(L"Bone Names [N]");        mMiOvBoneNames->Name = L"miOvBoneNames"; mMiOvBoneNames->Click += gcnew EventHandler(this, &MainForm::miOvBoneNames_Click);
        mCtxVpOverlays->Items->AddRange(gcnew cli::array<ToolStripItem^>{
            mMiOvGrid, mMiOvWireframe, mMiOvCollision, gcnew ToolStripSeparator(), mMiOvBones, mMiOvBoneNames
        });

        // Dropdown 4: Rig / Root Motion Mode
        mCtxVpRig = gcnew System::Windows::Forms::ContextMenuStrip(this->components);
        mCtxVpRig->Name = L"ctxVpRig";
        mMiRigRaw      = gcnew ToolStripMenuItem(L"Free (Raw In-Place)");     mMiRigRaw->Name      = L"miRigRaw";      mMiRigRaw->Click      += gcnew EventHandler(this, &MainForm::miRigRaw_Click);
        mMiRigLockFull = gcnew ToolStripMenuItem(L"Lock Root (Pos + Tilt)");  mMiRigLockFull->Name = L"miRigLockFull"; mMiRigLockFull->Click += gcnew EventHandler(this, &MainForm::miRigLockFull_Click);
        mMiRigLockPos  = gcnew ToolStripMenuItem(L"Lock Root (Pos Only)");    mMiRigLockPos->Name  = L"miRigLockPos";  mMiRigLockPos->Click  += gcnew EventHandler(this, &MainForm::miRigLockPos_Click);
        mMiRigXForm    = gcnew ToolStripMenuItem(L"Root Motion (XForm)");     mMiRigXForm->Name    = L"miRigXForm";    mMiRigXForm->Click    += gcnew EventHandler(this, &MainForm::miRigXForm_Click);
        mCtxVpRig->Items->AddRange(gcnew cli::array<ToolStripItem^>{
            mMiRigRaw, mMiRigLockFull, mMiRigLockPos, gcnew ToolStripSeparator(), mMiRigXForm
        });

        StyleCheckableContextMenu(mCtxVpCamera);
        StyleCheckableContextMenu(mCtxVpShading);
        if (mMiShadeAaMenu && mMiShadeAaMenu->DropDown) {
            ToolStripDropDownMenu^ aaDd = dynamic_cast<ToolStripDropDownMenu^>(mMiShadeAaMenu->DropDown);
            if (aaDd) {
                aaDd->Renderer = mCtxVpShading->Renderer;
                aaDd->BackColor = mCtxVpShading->BackColor;
                aaDd->ForeColor = mCtxVpShading->ForeColor;
                aaDd->ShowImageMargin = false;
                aaDd->ShowCheckMargin = true;
            }
        }
        StyleCheckableContextMenu(mCtxVpOverlays);
        StyleCheckableContextMenu(mCtxVpRig);

        mToolTip->SetToolTip(mBtnVpFocus,           L"Frame entire model inside viewport [F]");
        mToolTip->SetToolTip(mBtnVpCameraMenu,      L"Camera presets (Iso/Front/Back/Left/Right/Top/Bottom), Reset [R], Perspective/Ortho [P]");
        mToolTip->SetToolTip(mBtnVpShadingMenu,     L"3D render mode (PBR/Unlit/Normals/Clay/UV), FX Shaders ON/OFF, Emissive Glow, Alpha A2C & MSAA Anti-Aliasing");
        mToolTip->SetToolTip(mBtnVpOverlaysMenu,    L"Toggle 3D overlays: Floor Grid, Wireframe, Collision, Skeleton Bones, Bone Names");
        mToolTip->SetToolTip(mBtnVpRigMenu,         L"Choose root-motion behavior: Free, Lock Root (Pos+Tilt / Pos Only), or XForm world motion");
        mToolTip->SetToolTip(mBtnVpAttach,          L"Attach a secondary .model (HUD Co-Animated Sync, Locator, Aux Bone, or Bone)");
        mToolTip->SetToolTip(mBtnVpAutoAttach,      L"Auto-HUD: automatically pair & sync HUD weapon with HUD hands when switching animations");
        mToolTip->SetToolTip(mBtnVpHudProps,        L"Props / FX: auto-show interacted HUD objects (gasmask, lighter+flame, NVG, watch, grenade, knife) & anomaly FX");
        mToolTip->SetToolTip(mBtnVpAlphaFxToggle,   L"Expand/collapse Alpha, FX Shaders & Anti-Aliasing (A2C / MSAA) live controls");
        mToolTip->SetToolTip(mBtnVpPrecisionToggle, L"Expand/collapse Face Focus & precision angle stepping toolbar");

        vpLeftFlow->Controls->Add(mBtnVpFocus);
        vpLeftFlow->Controls->Add(mBtnVpCameraMenu);
        vpLeftFlow->Controls->Add(mBtnVpShadingMenu);
        vpLeftFlow->Controls->Add(mBtnVpOverlaysMenu);
        AddHudDivider(vpLeftFlow);
        vpLeftFlow->Controls->Add(mBtnVpRigMenu);
        vpLeftFlow->Controls->Add(mBtnVpAttach);
        vpLeftFlow->Controls->Add(mBtnVpAutoAttach);
        vpLeftFlow->Controls->Add(mBtnVpHudProps);

        // Alpha / FX / AA panel is toggled from PBR ▾ dropdown (avoid duplicate button on top bar)
        if (mBtnVpAlphaFxToggle) {
            mBtnVpAlphaFxToggle->Visible = false;
        }
        vpRightFlow->Controls->Add(mBtnVpPrecisionToggle);

        mViewportTopBar->Controls->Add(vpLeftFlow);
        mViewportTopBar->Controls->Add(vpRightFlow);

        // Collapsible Face Focus & Precision Angles drawer (HIDDEN by default; expanded via [Face / Angles ▾])
        mViewportPrecisionBar = gcnew Panel();
        mViewportPrecisionBar->Dock = DockStyle::Top;
        mViewportPrecisionBar->Height = 30;
        mViewportPrecisionBar->Visible = false;
        mViewportPrecisionBar->Name = L"mViewportPrecisionBar";
        mViewportPrecisionBar->Tag = L"panel";

        FlowLayoutPanel^ vpPrecFlow = gcnew FlowLayoutPanel();
        vpPrecFlow->Dock = DockStyle::Fill;
        vpPrecFlow->FlowDirection = FlowDirection::LeftToRight;
        vpPrecFlow->WrapContents = false;
        vpPrecFlow->Padding = System::Windows::Forms::Padding(6, 3, 4, 1);
        vpPrecFlow->Name = L"vpPrecFlow";
        vpPrecFlow->Tag = L"panel";
        vpPrecFlow->Paint += gcnew PaintEventHandler(this, &MainForm::mHudBarBottomBorder_Paint);

        mBtnVpFace = CreateViewportBarButton(L"btnVpFace", L"Face", 46, 2, true);
        mBtnVpFace->Height = 22;
        mBtnVpFace->Click += gcnew EventHandler(this, &MainForm::btnVpFace_Click);
        mToolTip->SetToolTip(mBtnVpFace, L"Auto-detect face/head 3D bounds & focus front [H]");

        mCmbVpFacePreset = gcnew MetroEXControls::DarkComboBox();
        mCmbVpFacePreset->Name = L"cmbVpFacePreset";
        mCmbVpFacePreset->Size = System::Drawing::Size(124, 22);
        mCmbVpFacePreset->Margin = System::Windows::Forms::Padding(0, 0, 2, 0);
        mCmbVpFacePreset->Font = gcnew System::Drawing::Font(L"Segoe UI", 7.8f);
        mCmbVpFacePreset->Items->AddRange(gcnew cli::array<Object^>{
            L"Face: Front",
            L"Face: 3/4 Left",
            L"Face: 3/4 Right",
            L"Face: Left",
            L"Face: Right",
            L"Face: High +28\u00B0",
            L"Face: Low -28\u00B0",
            L"Face: Chin -50\u00B0",
            L"Face: 3/4 L +22\u00B0",
            L"Face: 3/4 R +22\u00B0",
            L"Face: 3/4 L -22\u00B0",
            L"Face: 3/4 R -22\u00B0",
            L"Face: Top +85\u00B0",
            L"Face: Bot -85\u00B0",
            L"Face: Back"
        });
        mCmbVpFacePreset->SelectedIndex = 0;
        mCmbVpFacePreset->SelectedIndexChanged += gcnew EventHandler(this, &MainForm::cmbVpFacePreset_SelectedIndexChanged);
        mToolTip->SetToolTip(mCmbVpFacePreset, L"Snap camera to face-relative inspection angles (tracks live head orientation)");

        mBtnVpFaceBox = CreateViewportBarButton(L"btnVpFaceBox", L"Face Box", 64, 2, false);
        mBtnVpFaceBox->Height = 22;
        mBtnVpFaceBox->Click += gcnew EventHandler(this, &MainForm::btnVpFaceBox_Click);
        mToolTip->SetToolTip(mBtnVpFaceBox, L"Toggle auto-detected 3D face bounding box & forward vector overlay");

        mLblVpStepTitle = gcnew Label();
        mLblVpStepTitle->Name = L"lblVpStepTitle";
        mLblVpStepTitle->Text = L"STEP";
        mLblVpStepTitle->Tag = L"section";
        mLblVpStepTitle->Font = MetroEXControls::MetroTheme::FontSectionHdr;
        mLblVpStepTitle->ForeColor = MetroEXControls::MetroTheme::TextMuted;
        mLblVpStepTitle->AutoSize = true;
        mLblVpStepTitle->Margin = System::Windows::Forms::Padding(1, 4, 3, 0);

        mBtnStep01 = CreateViewportBarButton(L"btnStep01", L"0.1\u00B0", 38, 2, false);
        mBtnStep01->Height = 22;
        mBtnStep01->Click += gcnew EventHandler(this, &MainForm::btnStep01_Click);
        mBtnStep1  = CreateViewportBarButton(L"btnStep1",  L"1\u00B0",   32, 2, false);
        mBtnStep1->Height = 22;
        mBtnStep1->Click  += gcnew EventHandler(this, &MainForm::btnStep1_Click);
        mBtnStep5  = CreateViewportBarButton(L"btnStep5",  L"5\u00B0",   32, 2, false);
        mBtnStep5->Height = 22;
        mBtnStep5->Click  += gcnew EventHandler(this, &MainForm::btnStep5_Click);
        mBtnStep15 = CreateViewportBarButton(L"btnStep15", L"15\u00B0",  36, 2, false);
        mBtnStep15->Height = 22;
        mBtnStep15->Click += gcnew EventHandler(this, &MainForm::btnStep15_Click);
        mToolTip->SetToolTip(mBtnStep01, L"Precision step: 0.1\u00B0 ([ / ] to cycle)");
        mToolTip->SetToolTip(mBtnStep1,  L"Precision step: 1.0\u00B0 ([ / ] to cycle)");
        mToolTip->SetToolTip(mBtnStep5,  L"Precision step: 5.0\u00B0 ([ / ] to cycle)");
        mToolTip->SetToolTip(mBtnStep15, L"Precision step: 15.0\u00B0 ([ / ] to cycle)");

        mLblVpYawTitle = gcnew Label();
        mLblVpYawTitle->Name = L"lblVpYawTitle";
        mLblVpYawTitle->Text = L"YAW";
        mLblVpYawTitle->Tag = L"section";
        mLblVpYawTitle->Font = MetroEXControls::MetroTheme::FontSectionHdr;
        mLblVpYawTitle->ForeColor = MetroEXControls::MetroTheme::TextMuted;
        mLblVpYawTitle->AutoSize = true;
        mLblVpYawTitle->Margin = System::Windows::Forms::Padding(1, 4, 3, 0);

        mBtnYawMinus = CreateViewportBarButton(L"btnYawMinus", L"-Y", 34, 2, false);
        mBtnYawMinus->Height = 22;
        mBtnYawMinus->Click += gcnew EventHandler(this, &MainForm::btnYawMinus_Click);
        mBtnYawPlus  = CreateViewportBarButton(L"btnYawPlus",  L"+Y", 34, 2, false);
        mBtnYawPlus->Height = 22;
        mBtnYawPlus->Click  += gcnew EventHandler(this, &MainForm::btnYawPlus_Click);
        mToolTip->SetToolTip(mBtnYawMinus, L"Step Yaw -step\u00B0 (Pitch locked at 0.0\u00B0 drift, [Left Arrow])");
        mToolTip->SetToolTip(mBtnYawPlus,  L"Step Yaw +step\u00B0 (Pitch locked at 0.0\u00B0 drift, [Right Arrow])");

        mLblVpPitchTitle = gcnew Label();
        mLblVpPitchTitle->Name = L"lblVpPitchTitle";
        mLblVpPitchTitle->Text = L"PITCH";
        mLblVpPitchTitle->Tag = L"section";
        mLblVpPitchTitle->Font = MetroEXControls::MetroTheme::FontSectionHdr;
        mLblVpPitchTitle->ForeColor = MetroEXControls::MetroTheme::TextMuted;
        mLblVpPitchTitle->AutoSize = true;
        mLblVpPitchTitle->Margin = System::Windows::Forms::Padding(1, 4, 3, 0);

        mBtnPitchPlus  = CreateViewportBarButton(L"btnPitchPlus",  L"+P",       34, 2, false);
        mBtnPitchPlus->Height = 22;
        mBtnPitchPlus->Click  += gcnew EventHandler(this, &MainForm::btnPitchPlus_Click);
        mBtnPitchMinus = CreateViewportBarButton(L"btnPitchMinus", L"-P",       34, 2, false);
        mBtnPitchMinus->Height = 22;
        mBtnPitchMinus->Click += gcnew EventHandler(this, &MainForm::btnPitchMinus_Click);
        mBtnPitchZero  = CreateViewportBarButton(L"btnPitchZero",  L"Level 0\u00B0", 60, 0, false);
        mBtnPitchZero->Height = 22;
        mBtnPitchZero->Click  += gcnew EventHandler(this, &MainForm::btnPitchZero_Click);
        mToolTip->SetToolTip(mBtnPitchPlus,  L"Step Pitch +step\u00B0 upward (Yaw locked at 0.0\u00B0 drift, [Up Arrow])");
        mToolTip->SetToolTip(mBtnPitchMinus, L"Step Pitch -step\u00B0 downward (Yaw locked at 0.0\u00B0 drift, [Down Arrow])");
        mToolTip->SetToolTip(mBtnPitchZero,  L"Level Pitch to exact 0.0\u00B0 without changing Yaw");

        mLblHudGrpFace = AddHudGroupCaption(vpPrecFlow, L"FACE");
        vpPrecFlow->Controls->Add(mBtnVpFace);
        vpPrecFlow->Controls->Add(mCmbVpFacePreset);
        vpPrecFlow->Controls->Add(mBtnVpFaceBox);
        AddHudDivider(vpPrecFlow);
        vpPrecFlow->Controls->Add(mLblVpStepTitle);
        vpPrecFlow->Controls->Add(mBtnStep01);
        vpPrecFlow->Controls->Add(mBtnStep1);
        vpPrecFlow->Controls->Add(mBtnStep5);
        vpPrecFlow->Controls->Add(mBtnStep15);
        AddHudDivider(vpPrecFlow);
        vpPrecFlow->Controls->Add(mLblVpYawTitle);
        vpPrecFlow->Controls->Add(mBtnYawMinus);
        vpPrecFlow->Controls->Add(mBtnYawPlus);
        AddHudDivider(vpPrecFlow);
        vpPrecFlow->Controls->Add(mLblVpPitchTitle);
        vpPrecFlow->Controls->Add(mBtnPitchPlus);
        vpPrecFlow->Controls->Add(mBtnPitchMinus);
        vpPrecFlow->Controls->Add(mBtnPitchZero);
        mViewportPrecisionBar->Controls->Add(vpPrecFlow);

        // Collapsible Alpha / FX Shaders / Anti-Aliasing Studio bar (HIDDEN by default; expanded via [Alpha / FX ▾])
        mViewportAlphaFxBar = gcnew Panel();
        mViewportAlphaFxBar->Dock = DockStyle::Top;
        mViewportAlphaFxBar->Height = 32;
        mViewportAlphaFxBar->Visible = false;
        mViewportAlphaFxBar->Name = L"mViewportAlphaFxBar";
        mViewportAlphaFxBar->Tag = L"panel";

        FlowLayoutPanel^ vpAlphaFxFlow = gcnew FlowLayoutPanel();
        vpAlphaFxFlow->Dock = DockStyle::Fill;
        vpAlphaFxFlow->FlowDirection = FlowDirection::LeftToRight;
        vpAlphaFxFlow->WrapContents = true;
        vpAlphaFxFlow->Padding = System::Windows::Forms::Padding(6, 4, 4, 2);
        vpAlphaFxFlow->Name = L"vpAlphaFxFlow";
        vpAlphaFxFlow->Tag = L"panel";
        vpAlphaFxFlow->Paint += gcnew PaintEventHandler(this, &MainForm::mHudBarBottomBorder_Paint);
        vpAlphaFxFlow->Layout += gcnew LayoutEventHandler(this, &MainForm::vpAlphaFxFlow_Layout);

        mBtnVpFxToggle = CreateViewportBarButton(L"btnVpFxToggle", L"FX: ON", 64, 4, false);
        mBtnVpFxToggle->Height = 22;
        mBtnVpFxToggle->Click += gcnew EventHandler(this, &MainForm::btnVpFxToggle_Click);

        mCmbVpAlphaMode = gcnew MetroEXControls::DarkComboBox();
        mCmbVpAlphaMode->Name = L"cmbVpAlphaMode";
        mCmbVpAlphaMode->Size = System::Drawing::Size(102, 22);
        mCmbVpAlphaMode->Margin = System::Windows::Forms::Padding(0, 0, 6, 2);
        mCmbVpAlphaMode->Font = gcnew System::Drawing::Font(L"Segoe UI", 7.8f);
        mCmbVpAlphaMode->Items->AddRange(gcnew cli::array<Object^>{
            L"Alpha: Auto",
            L"Alpha: Opaque",
            L"Alpha: Cutout",
            L"Alpha: Soft"
        });
        mCmbVpAlphaMode->SelectedIndex = 0;
        mCmbVpAlphaMode->SelectedIndexChanged += gcnew EventHandler(this, &MainForm::cmbVpAlphaMode_SelectedIndexChanged);

        mLblVpAlphaCut = gcnew Label();
        mLblVpAlphaCut->Name = L"lblVpAlphaCut";
        mLblVpAlphaCut->Text = L"Cut 35%";
        mLblVpAlphaCut->Tag = L"alpha_lbl";
        mLblVpAlphaCut->Font = gcnew System::Drawing::Font(L"Segoe UI", 8.0f);
        mLblVpAlphaCut->ForeColor = MetroEXControls::MetroTheme::TextSecondary;
        mLblVpAlphaCut->AutoSize = true;
        mLblVpAlphaCut->Margin = System::Windows::Forms::Padding(2, 4, 2, 0);

        mTrkVpAlphaCut = gcnew MetroEXControls::DarkSlider();
        mTrkVpAlphaCut->Name = L"trkVpAlphaCut";
        mTrkVpAlphaCut->Minimum = 0;
        mTrkVpAlphaCut->Maximum = 95;
        mTrkVpAlphaCut->SetValueSilently(35);
        mTrkVpAlphaCut->Size = System::Drawing::Size(64, 20);
        mTrkVpAlphaCut->Margin = System::Windows::Forms::Padding(0, 1, 6, 2);
        mTrkVpAlphaCut->ValueChanged += gcnew EventHandler(this, &MainForm::trkVpAlphaCut_ValueChanged);

        mLblVpAlphaOp = gcnew Label();
        mLblVpAlphaOp->Name = L"lblVpAlphaOp";
        mLblVpAlphaOp->Text = L"Opac 100%";
        mLblVpAlphaOp->Tag = L"alpha_lbl";
        mLblVpAlphaOp->Font = gcnew System::Drawing::Font(L"Segoe UI", 8.0f);
        mLblVpAlphaOp->ForeColor = MetroEXControls::MetroTheme::TextSecondary;
        mLblVpAlphaOp->AutoSize = true;
        mLblVpAlphaOp->Margin = System::Windows::Forms::Padding(2, 4, 2, 0);

        mTrkVpAlphaOp = gcnew MetroEXControls::DarkSlider();
        mTrkVpAlphaOp->Name = L"trkVpAlphaOp";
        mTrkVpAlphaOp->Minimum = 5;
        mTrkVpAlphaOp->Maximum = 100;
        mTrkVpAlphaOp->SetValueSilently(100);
        mTrkVpAlphaOp->Size = System::Drawing::Size(64, 20);
        mTrkVpAlphaOp->Margin = System::Windows::Forms::Padding(0, 1, 6, 2);
        mTrkVpAlphaOp->ValueChanged += gcnew EventHandler(this, &MainForm::trkVpAlphaOp_ValueChanged);

        mLblVpAlphaSmooth = gcnew Label();
        mLblVpAlphaSmooth->Name = L"lblVpAlphaSmooth";
        mLblVpAlphaSmooth->Text = L"Edge 1.0";
        mLblVpAlphaSmooth->Tag = L"alpha_lbl";
        mLblVpAlphaSmooth->Font = gcnew System::Drawing::Font(L"Segoe UI", 8.0f);
        mLblVpAlphaSmooth->ForeColor = MetroEXControls::MetroTheme::TextSecondary;
        mLblVpAlphaSmooth->AutoSize = true;
        mLblVpAlphaSmooth->Margin = System::Windows::Forms::Padding(2, 4, 2, 0);

        mTrkVpAlphaSmooth = gcnew MetroEXControls::DarkSlider();
        mTrkVpAlphaSmooth->Name = L"trkVpAlphaSmooth";
        mTrkVpAlphaSmooth->Minimum = 25;
        mTrkVpAlphaSmooth->Maximum = 200;
        mTrkVpAlphaSmooth->SetValueSilently(100);
        mTrkVpAlphaSmooth->Size = System::Drawing::Size(58, 20);
        mTrkVpAlphaSmooth->Margin = System::Windows::Forms::Padding(0, 1, 6, 2);
        mTrkVpAlphaSmooth->ValueChanged += gcnew EventHandler(this, &MainForm::trkVpAlphaSmooth_ValueChanged);

        mLblVpAlphaAngle = gcnew Label();
        mLblVpAlphaAngle->Name = L"lblVpAlphaAngle";
        mLblVpAlphaAngle->Text = L"Ang 0%";
        mLblVpAlphaAngle->Tag = L"alpha_lbl";
        mLblVpAlphaAngle->Font = gcnew System::Drawing::Font(L"Segoe UI", 8.0f);
        mLblVpAlphaAngle->ForeColor = MetroEXControls::MetroTheme::TextSecondary;
        mLblVpAlphaAngle->AutoSize = true;
        mLblVpAlphaAngle->Margin = System::Windows::Forms::Padding(2, 4, 2, 0);

        mTrkVpAlphaAngle = gcnew MetroEXControls::DarkSlider();
        mTrkVpAlphaAngle->Name = L"trkVpAlphaAngle";
        mTrkVpAlphaAngle->Minimum = 0;
        mTrkVpAlphaAngle->Maximum = 100;
        mTrkVpAlphaAngle->SetValueSilently(0);
        mTrkVpAlphaAngle->Size = System::Drawing::Size(56, 20);
        mTrkVpAlphaAngle->Margin = System::Windows::Forms::Padding(0, 1, 4, 2);
        mTrkVpAlphaAngle->ValueChanged += gcnew EventHandler(this, &MainForm::trkVpAlphaAngle_ValueChanged);

        mBtnVpA2CToggle = CreateViewportBarButton(L"btnVpA2CToggle", L"A2C", 42, 4, false);
        mBtnVpA2CToggle->Height = 22;
        mBtnVpA2CToggle->Click += gcnew EventHandler(this, &MainForm::btnVpA2CToggle_Click);

        mBtnVpAaCycle = CreateViewportBarButton(L"btnVpAaCycle", L"AA: 4x", 56, 4, false);
        mBtnVpAaCycle->Height = 22;
        mBtnVpAaCycle->Click += gcnew EventHandler(this, &MainForm::btnVpAaCycle_Click);

        mBtnVpAlphaReset = CreateViewportBarButton(L"btnVpAlphaReset", L"Reset", 50, 0, false);
        mBtnVpAlphaReset->Height = 22;
        mBtnVpAlphaReset->Click += gcnew EventHandler(this, &MainForm::btnVpAlphaReset_Click);

        vpAlphaFxFlow->Controls->Add(mBtnVpFxToggle);
        AddHudDivider(vpAlphaFxFlow);
        vpAlphaFxFlow->Controls->Add(mCmbVpAlphaMode);
        vpAlphaFxFlow->Controls->Add(mLblVpAlphaCut);
        vpAlphaFxFlow->Controls->Add(mTrkVpAlphaCut);
        vpAlphaFxFlow->Controls->Add(mLblVpAlphaOp);
        vpAlphaFxFlow->Controls->Add(mTrkVpAlphaOp);
        vpAlphaFxFlow->Controls->Add(mLblVpAlphaSmooth);
        vpAlphaFxFlow->Controls->Add(mTrkVpAlphaSmooth);
        vpAlphaFxFlow->Controls->Add(mLblVpAlphaAngle);
        vpAlphaFxFlow->Controls->Add(mTrkVpAlphaAngle);
        AddHudDivider(vpAlphaFxFlow);
        vpAlphaFxFlow->Controls->Add(mBtnVpA2CToggle);
        vpAlphaFxFlow->Controls->Add(mBtnVpAaCycle);
        vpAlphaFxFlow->Controls->Add(mBtnVpAlphaReset);
        mViewportAlphaFxBar->Controls->Add(vpAlphaFxFlow);

        mViewportHintBar = gcnew Panel();
        mViewportHintBar->Dock = DockStyle::Bottom;
        mViewportHintBar->Height = 32;
        mViewportHintBar->Name = L"mViewportHintBar";
        mViewportHintBar->Tag = L"base";

        mLblVpCameraInfo = gcnew Label();
        mLblVpCameraInfo->Name = L"lblVpCameraInfo";
        mLblVpCameraInfo->Dock = DockStyle::Right;
        mLblVpCameraInfo->Width = 440;
        mLblVpCameraInfo->TextAlign = ContentAlignment::MiddleRight;
        mLblVpCameraInfo->Padding = System::Windows::Forms::Padding(0, 1, 10, 0);
        mLblVpCameraInfo->Font = gcnew System::Drawing::Font(L"Consolas", 9.0f);
        mLblVpCameraInfo->ForeColor = MetroEXControls::MetroTheme::AccentSteel;
        mLblVpCameraInfo->UseMnemonic = false;
        mLblVpCameraInfo->Text = L"Persp | Dist 0.00m | Yaw 0.0\u00B0 | Pitch 0.0\u00B0";
        mLblVpCameraInfo->Paint += gcnew PaintEventHandler(this, &MainForm::mLblVpCameraInfo_Paint);

        mLblVpHint = gcnew Label();
        mLblVpHint->Name = L"lblVpHint";
        mLblVpHint->Dock = DockStyle::Fill;
        mLblVpHint->TextAlign = ContentAlignment::MiddleLeft;
        mLblVpHint->Padding = System::Windows::Forms::Padding(10, 0, 8, 0);
        mLblVpHint->Font = gcnew System::Drawing::Font(L"Segoe UI", 9.25f);
        mLblVpHint->Tag = L"muted";
        mLblVpHint->AutoEllipsis = true;
        mLblVpHint->UseMnemonic = false;
        mLblVpHint->Text = L"LMB: Orbit \u2022 RMB+WASD: Fly \u2022 MMB/Alt: Pan \u2022 F: Focus \u2022 H: Face \u2022 Arrows: Step ([/]) \u2022 P: Ortho \u2022 N: Names";
        mLblVpHint->Paint += gcnew PaintEventHandler(this, &MainForm::mLblVpHint_Paint);
        mViewportHintBar->Controls->Add(mLblVpHint);
        mViewportHintBar->Controls->Add(mLblVpCameraInfo);
        mViewportHost->SizeChanged += gcnew EventHandler(this, &MainForm::MainForm_SizeChanged);
        this->SizeChanged += gcnew EventHandler(this, &MainForm::MainForm_SizeChanged);

        mRenderPanel = gcnew RenderPanel();
        mRenderPanel->Dock = DockStyle::Fill;
        mRenderPanel->Name = L"mRenderPanel";
        mRenderPanel->CameraChanged += gcnew System::Action(this, &MainForm::mRenderPanel_CameraChanged);
        mRenderPanel->OverlayStateChanged += gcnew System::Action(this, &MainForm::mRenderPanel_OverlayStateChanged);
        mRenderPanel->AnimationUpdated += gcnew System::Action(this, &MainForm::mRenderPanel_AnimationUpdated);
        mRenderPanel->BoneSelectionChanged += gcnew System::Action<int>(this, &MainForm::mRenderPanel_BoneSelectionChanged);
        mRenderPanel->BoneFollowFocusChanged += gcnew System::Action<bool>(this, &MainForm::mRenderPanel_BoneFollowFocusChanged);

        mLblVpModelWarning = gcnew Label();
        mLblVpModelWarning->Name = L"lblVpModelWarning";
        mLblVpModelWarning->Dock = DockStyle::Top;
        mLblVpModelWarning->Height = 42;
        mLblVpModelWarning->Padding = System::Windows::Forms::Padding(14, 4, 12, 4);
        mLblVpModelWarning->BackColor = MetroEXControls::MetroTheme::SurfaceStatusWarn;
        mLblVpModelWarning->ForeColor = MetroEXControls::MetroTheme::StatusWarn;
        mLblVpModelWarning->Font = gcnew System::Drawing::Font(L"Segoe UI Semibold", 8.5f);
        mLblVpModelWarning->TextAlign = ContentAlignment::MiddleLeft;
        mLblVpModelWarning->UseMnemonic = false;
        mLblVpModelWarning->Visible = false;
        mLblVpModelWarning->Paint += gcnew PaintEventHandler(this, &MainForm::mLblVpModelWarning_Paint);
        mLastModelLoadWarning = String::Empty;

        // WinForms Dock z-order: Fill added first (index 0), Top/Bottom added after so they reserve edges cleanly
        mViewportHost->Controls->Add(mRenderPanel);
        mViewportHost->Controls->Add(mLblVpModelWarning);
        mViewportHost->Controls->Add(mViewportPrecisionBar);
        mViewportHost->Controls->Add(mViewportAlphaFxBar);
        mViewportHost->Controls->Add(mViewportTopBar);
        mViewportHost->Controls->Add(mViewportHintBar);
        this->pnlViewers->Controls->Add(mViewportHost);

        if (!mRenderPanel->InitGraphics()) {
            MetroEX::ShowErrorMessageBox(this, L"Failed to initialize DirectX 11 graphics!\n3D viewer will be unavailable.");
        }

        // Info panels inside right inspector
        mImageInfoPanel = gcnew MetroEXControls::ImageInfoPanel();
        this->pnlMetaProps->Controls->Add(this->mImageInfoPanel);
        mImageInfoPanel->Dock = DockStyle::Fill;
        mImageInfoPanel->Name = L"mImageInfoPanel";
        mImageInfoPanel->ExportTextureClicked += gcnew MetroEXControls::ImageInfoPanel::OnButtonClicked(this, &MainForm::btnImageExport_Click);

        mModelInfoPanel = gcnew MetroEXControls::ModelInfoPanel();
        this->pnlMetaProps->Controls->Add(this->mModelInfoPanel);
        mModelInfoPanel->Dock = DockStyle::Fill;
        mModelInfoPanel->Name = L"mModelInfoPanel";
        mModelInfoPanel->OnMotionsListSelectionChanged += gcnew MetroEXControls::ModelInfoPanel::OnListSelectionChanged(this, &MainForm::lstMdlPropMotions_SelectedIndexChanged);
        mModelInfoPanel->OnPlayButtonClicked += gcnew MetroEXControls::ModelInfoPanel::OnButtonClicked(this, &MainForm::btnMdlPropPlayStopAnim_Click);
        mModelInfoPanel->OnAutoPlayToggled += gcnew System::Action<bool>(this, &MainForm::mModelInfoPanel_AutoPlayToggled);
        mModelInfoPanel->OnAutoHudToggled += gcnew System::Action<bool>(this, &MainForm::mModelInfoPanel_AutoHudToggled);
        mModelInfoPanel->OnAutoAttachModsToggled += gcnew System::Action<bool>(this, &MainForm::mModelInfoPanel_AutoAttachModsToggled);
        mModelInfoPanel->OnWeaponAttachmentToggled += gcnew System::Action<String^, bool>(this, &MainForm::mModelInfoPanel_WeaponAttachmentToggled);
        mModelInfoPanel->OnGasmaskVariantSelected += gcnew System::Action<String^>(this, &MainForm::mModelInfoPanel_GasmaskVariantSelected);
        mModelInfoPanel->OnResetWeaponAttachmentsClicked += gcnew System::Action(this, &MainForm::mModelInfoPanel_ResetWeaponAttachmentsClicked);
        mModelInfoPanel->OnClearWeaponAttachmentsClicked += gcnew System::Action(this, &MainForm::mModelInfoPanel_ClearWeaponAttachmentsClicked);
        mModelInfoPanel->OnGasmaskGlassStateChanged += gcnew System::Action<int>(this, &MainForm::mModelInfoPanel_GasmaskGlassStateChanged);
        mModelInfoPanel->OnTextureMipGlobalChanged += gcnew System::Action<int>(this, &MainForm::mModelInfoPanel_TextureMipGlobalChanged);
        mModelInfoPanel->OnTextureMipFallbackChanged += gcnew System::Action<int>(this, &MainForm::mModelInfoPanel_TextureMipFallbackChanged);
        mModelInfoPanel->OnTextureMipSyncBumpToggled += gcnew System::Action<bool>(this, &MainForm::mModelInfoPanel_TextureMipSyncBumpToggled);
        mModelInfoPanel->OnTextureMipOverrideChanged += gcnew System::Action<String^, int>(this, &MainForm::mModelInfoPanel_TextureMipOverrideChanged);
        mModelInfoPanel->OnTextureVariantChanged += gcnew System::Action<String^, String^>(this, &MainForm::mModelInfoPanel_TextureVariantChanged);
        mModelInfoPanel->OnTextureMipResetOverridesClicked += gcnew System::Action(this, &MainForm::mModelInfoPanel_TextureMipResetOverridesClicked);
        mModelInfoPanel->OnTextureExportMipOptionsChanged += gcnew System::Action<bool, bool, bool>(this, &MainForm::mModelInfoPanel_TextureExportMipOptionsChanged);
        mModelInfoPanel->OnExportModelTexturesClicked += gcnew System::Action(this, &MainForm::mModelInfoPanel_ExportModelTexturesClicked);
        mModelInfoPanel->OnTimelineScrubbed += gcnew System::Action<float>(this, &MainForm::mModelInfoPanel_TimelineScrubbed);
        mModelInfoPanel->OnStepFrameClicked += gcnew System::Action<int>(this, &MainForm::mModelInfoPanel_StepFrameClicked);
        mModelInfoPanel->OnSpeedChanged += gcnew System::Action<float>(this, &MainForm::mModelInfoPanel_SpeedChanged);
        mModelInfoPanel->OnModelExportButtonClicked += gcnew MetroEXControls::ModelInfoPanel::OnButtonClicked(this, &MainForm::btnModelExport_Click);
        mModelInfoPanel->OnSceneExportButtonClicked += gcnew MetroEXControls::ModelInfoPanel::OnButtonClicked(this, &MainForm::btnSceneExport_Click);
        mModelInfoPanel->OnInfoButtonClicked += gcnew MetroEXControls::ModelInfoPanel::OnButtonClicked(this, &MainForm::btnModelInfo_Click);
        mModelInfoPanel->OnMotionExportButtonClicked += gcnew MetroEXControls::ModelInfoPanel::OnButtonClicked(this, &MainForm::btnModelExportMotion_Click);
        mModelInfoPanel->OnSelectMotionsClicked += gcnew System::Action(this, &MainForm::mModelInfoPanel_SelectMotionsClicked);
        mModelInfoPanel->OnFaceFXExportClicked += gcnew System::Action(this, &MainForm::mModelInfoPanel_FaceFXExportClicked);
        mModelInfoPanel->OnLodsListSelectionChanged += gcnew MetroEXControls::ModelInfoPanel::OnListSelectionChanged(this, &MainForm::lstLods_SelectedIndexChanged);
        mModelInfoPanel->OnActiveTabChanged += gcnew System::Action<String^>(this, &MainForm::mModelInfoPanel_ActiveTabChanged);
        mModelInfoPanel->OnPartitionModeChanged += gcnew System::Action<int, int>(this, &MainForm::mModelInfoPanel_PartitionModeChanged);
        mModelInfoPanel->OnFaceBaseModeChanged += gcnew System::Action<int>(this, &MainForm::mModelInfoPanel_FaceBaseModeChanged);
        mModelInfoPanel->OnApplyMotionSubstToggled += gcnew System::Action<bool>(this, &MainForm::mModelInfoPanel_ApplyMotionSubstToggled);
        mModelInfoPanel->OnFaceDeltaToggled += gcnew System::Action<bool>(this, &MainForm::mModelInfoPanel_FaceDeltaToggled);
        mModelInfoPanel->OnPatchOverlayToggled += gcnew System::Action<bool>(this, &MainForm::mModelInfoPanel_PatchOverlayToggled);
        mModelInfoPanel->OnOpenLegacyRepairClicked += gcnew System::Action(this, &MainForm::mModelInfoPanel_OpenLegacyRepairClicked);
        mModelInfoPanel->OnOpenPatchFolderClicked += gcnew System::Action(this, &MainForm::mModelInfoPanel_OpenPatchFolderClicked);
        mModelInfoPanel->OnBoneSectionMaskChanged += gcnew System::Action<uint32_t>(this, &MainForm::mModelInfoPanel_BoneSectionMaskChanged);
        mModelInfoPanel->OnBoneSelected += gcnew System::Action<int>(this, &MainForm::mModelInfoPanel_BoneSelected);
        mModelInfoPanel->OnFocusBoneClicked += gcnew System::Action<int>(this, &MainForm::mModelInfoPanel_FocusBoneClicked);
        mModelInfoPanel->OnShowBoneNamesToggled += gcnew System::Action<bool>(this, &MainForm::mModelInfoPanel_ShowBoneNamesToggled);
        mModelInfoPanel->OnEvalDrivenBonesToggled += gcnew System::Action<bool>(this, &MainForm::mModelInfoPanel_EvalDrivenBonesToggled);
        mModelInfoPanel->OnSparklineScrubbed += gcnew System::Action<float>(this, &MainForm::mModelInfoPanel_SparklineScrubbed);
        mModelInfoPanel->OnFaceFXLanguageChanged += gcnew System::Action<String^>(this, &MainForm::mModelInfoPanel_FaceFXLanguageChanged);
        mModelInfoPanel->OnFaceFXAnimSelected += gcnew System::Action<int>(this, &MainForm::mModelInfoPanel_FaceFXAnimSelected);
        mModelInfoPanel->OnFaceFXPlayStopClicked += gcnew System::Action(this, &MainForm::mModelInfoPanel_FaceFXPlayStopClicked);
        mModelInfoPanel->OnFaceFXWeightChanged += gcnew System::Action<float>(this, &MainForm::mModelInfoPanel_FaceFXWeightChanged);
        mModelInfoPanel->OnFaceFXScrubbed += gcnew System::Action<float>(this, &MainForm::mModelInfoPanel_FaceFXScrubbed);
        mModelInfoPanel->OnFaceFXAudioToggled += gcnew System::Action<bool>(this, &MainForm::mModelInfoPanel_FaceFXAudioToggled);
        mModelInfoPanel->OnFaceFXAudioVolumeChanged += gcnew System::Action<int>(this, &MainForm::mModelInfoPanel_FaceFXAudioVolumeChanged);
        mModelInfoPanel->OnFaceFXAutoPlayToggled += gcnew System::Action<bool>(this, &MainForm::mModelInfoPanel_FaceFXAutoPlayToggled);
        mModelInfoPanel->FaceFXAutoPlay = MEXSettings::Get().ui.faceFxAutoPlay;

        this->ApplyStudioTheme();
        this->RestoreLayoutFromSettings();
        this->UpdateResponsiveChromeScale();
        MetroEXControls::UiStrings::SetLanguage(ToNetString(MEXSettings::Get().ui.uiLanguage));
        this->ApplyLocalization();
        if (mRenderPanel) {
            mRenderPanel->SetLockRootMotion(MEXSettings::Get().ui.lockRootMotion);
            mRenderPanel->CameraInteractionFinished += gcnew System::Action<String^>(this, &MainForm::mRenderPanel_CameraInteractionFinished);
        }
        this->ApplyStudioSettingsRuntime();
        this->UpdateWelcomeDashboard();
        this->RefreshRecentArchivesUi();
        this->UpdateViewportHud();
        this->UpdateExplorerHeaderState();
        this->UpdatePatchOverlayMenuUi();
        if (mModelInfoPanel) {
            mModelInfoPanel->AutoPlayAnimations = MEXSettings::Get().ui.autoPlayAnimations;
        }

        this->SwitchViewPanel(PanelType::Welcome);
        this->SwitchInfoPanel(PanelType::Welcome);

        // Hook TelemetryLog -> UI Console
        MainFormLogListener logListener;
        logListener.form = this;
        mex::TelemetryLog::Get().SetListener(logListener);

        // Replay existing startup logs into console
        auto existingLogs = mex::TelemetryLog::Get().Query(0, 0, 200);
        for (const auto& e : existingLogs) {
            this->AppendConsoleLog(
                ToNetString(mex::TelemetryLog::LevelToString(e.level)),
                ToNetString(e.category),
                ToNetString(e.message));
        }

        // Start embedded Streamable HTTP MCP server if enabled
        const MEXSettings& s = MEXSettings::Get();
        const bool shouldStart = mHasMcpOverride ? mMcpOverrideEnabled : (s.mcp.enabled && s.mcp.autoStart);
        const int port = (mMcpPortOverride > 0) ? mMcpPortOverride : scast<int>(s.mcp.port);
        if (shouldStart) {
            this->StartMcpServer(port);
        } else {
            this->UpdateMcpStatusBadge();
        }
    }

    void MainForm::MainForm_Shown(System::Object^, System::EventArgs^) {
        this->UpdateResponsiveChromeScale();
        if (!String::IsNullOrEmpty(mStartupGamePath)) {
            this->OpenGameFolderPath(mStartupGamePath);
        } else if (!String::IsNullOrEmpty(mStartupVfxPath)) {
            this->OpenSingleVfxPath(mStartupVfxPath);
        }
    }

    void MainForm::MainForm_SizeChanged(System::Object^, System::EventArgs^) {
        this->UpdateResponsiveChromeScale();
        this->UpdateDashboardResponsiveLayout();
    }

    void MainForm::UpdateResponsiveChromeScale() {
        if (!mViewportHintBar || !mLblVpHint || !mLblVpCameraInfo) return;
        int vpW = (mViewportHost && mViewportHost->ClientSize.Width > 200)
            ? mViewportHost->ClientSize.Width
            : (this->ClientSize.Width > 400 ? (this->ClientSize.Width - 610) : 760);
        int screenW = 1920;
        try {
            System::Windows::Forms::Screen^ scr = System::Windows::Forms::Screen::FromControl(this);
            if (scr != nullptr) {
                screenW = scr->WorkingArea.Width;
            }
        } catch (...) {
        }

        // 3 balanced responsive tiers: Compact (<820px vp), Medium (820..1240px vp / 1080p), Large (>=1240px vp / 1440p-4K)
        int bucket = 0;
        if (vpW >= 1240 || (vpW >= 1060 && screenW >= 2200)) {
            bucket = 2;
        } else if (vpW >= 820 || (vpW >= 720 && screenW >= 1800)) {
            bucket = 1;
        }

        // Apply user UI Scale factor (50%..150%) on top of viewport-width tier
        const float uiScale = MetroEXControls::MetroTheme::UiScale;
        const int scaleBucketKey = bucket * 1000 + MetroEXControls::MetroTheme::UiScalePct;
        if (scaleBucketKey == mLastHintScaleBucket && mHintKeyFont != nullptr) {
            return;
        }
        mLastHintScaleBucket = scaleBucketKey;

        int barH = 30;
        int camW = 310;
        float keyPt = 9.25f;
        float lblPt = 9.0f;
        float camPt = 8.75f;
        if (bucket == 1) {
            barH = 34;
            camW = 344;
            keyPt = 10.25f;
            lblPt = 9.75f;
            camPt = 9.5f;
        } else if (bucket == 2) {
            barH = 38;
            camW = 384;
            keyPt = 11.25f;
            lblPt = 10.75f;
            camPt = 10.25f;
        }

        barH = (std::max)(22, scast<int>(std::round(barH * uiScale)));
        const int nixieExtraW = MetroEXControls::MetroGameArtPack::HasNixieDigits ? 124 : 0;
        camW = (std::max)(180, scast<int>(std::round((camW + nixieExtraW) * uiScale)));
        keyPt = Clamp(keyPt * uiScale, 6.25f, 17.5f);
        lblPt = Clamp(lblPt * uiScale, 6.0f, 16.5f);
        camPt = Clamp(camPt * uiScale, 6.0f, 16.0f);

        System::Drawing::Font^ oldKeyFont   = mHintKeyFont;
        System::Drawing::Font^ oldLabelFont = mHintLabelFont;
        System::Drawing::Font^ oldCamFont   = mHintCamFont;

        mHintKeyFont = gcnew System::Drawing::Font(
            MetroEXControls::MetroTheme::FontSectionHdr->FontFamily,
            keyPt,
            MetroEXControls::MetroTheme::FontSectionHdr->Style);
        mHintLabelFont = gcnew System::Drawing::Font(L"Segoe UI", lblPt, FontStyle::Regular);
        mHintCamFont = gcnew System::Drawing::Font(L"Consolas", camPt, FontStyle::Regular);

        mViewportHintBar->Height = barH;
        mLblVpCameraInfo->Width = camW;
        mLblVpCameraInfo->Font = mHintCamFont;
        mLblVpHint->Font = mHintLabelFont;

        if (oldKeyFont   && !oldKeyFont->Equals(mHintKeyFont))     delete oldKeyFont;
        if (oldLabelFont && !oldLabelFont->Equals(mHintLabelFont)) delete oldLabelFont;
        if (oldCamFont   && !oldCamFont->Equals(mHintCamFont))     delete oldCamFont;

        mLblVpHint->Invalidate();
        mViewportHintBar->Invalidate();
    }

    void MainForm::ApplyUiScale(int scalePct) {
        const int norm = MetroEXControls::MetroTheme::NormalizeUiScalePct(scalePct);
        MetroEXControls::MetroTheme::SetUiScale(norm);
        const float sc = MetroEXControls::MetroTheme::UiScale;
        const bool changed = (mLastAppliedUiScalePct != norm);
        mLastAppliedUiScalePct = norm;

        MEXSettings::Get().ui.uiScalePct = norm;

        // Disable WinForms implicit PerformAutoScale() during live scale changes so explicit ApplyUiScale never double-scales!
        this->AutoScaleMode = System::Windows::Forms::AutoScaleMode::None;
        this->Font = MetroEXControls::MetroTheme::FontUi;
        if (this->toolStrip1) {
            this->toolStrip1->Font = MetroEXControls::MetroTheme::FontUi;
            this->toolStrip1->AutoSize = false;
            this->toolStrip1->Height = (std::max)(26, scast<int>(std::round(38.0f * sc)));
        }
        if (this->statusStrip1) {
            this->statusStrip1->Font = MetroEXControls::MetroTheme::FontMono;
            this->statusStrip1->AutoSize = false;
            this->statusStrip1->Height = (std::max)(18, scast<int>(std::round(24.0f * sc)));
        }
        if (this->mViewportTopBar) {
            const int vpBtnH = (std::max)(22, scast<int>(std::round(28.0f * sc)));
            const int vpBarH = (std::max)(28, vpBtnH + (std::max)(8, scast<int>(std::round(12.0f * sc))));
            const int vpPadTop = (std::max)(3, (vpBarH - vpBtnH) / 2);
            this->mViewportTopBar->Height = vpBarH;
            this->mViewportTopBar->Font = MetroEXControls::MetroTheme::FontUi;
            if (mVpLeftFlow) {
                mVpLeftFlow->Padding = System::Windows::Forms::Padding(6, vpPadTop, 4, 1);
                for each (Control^ c in mVpLeftFlow->Controls) {
                    if (dynamic_cast<Button^>(c) != nullptr) {
                        c->Font = MetroEXControls::MetroTheme::FontUi;
                        c->Height = vpBtnH;
                    } else if (dynamic_cast<Panel^>(c) != nullptr && c->Width <= 2) {
                        const int dh = (std::max)(12, vpBtnH - 8);
                        c->Height = dh;
                        c->Margin = System::Windows::Forms::Padding(4, (vpBtnH - dh) / 2, 4, 0);
                    }
                }
            }
            for each (Control^ flowC in this->mViewportTopBar->Controls) {
                FlowLayoutPanel^ fp = dynamic_cast<FlowLayoutPanel^>(flowC);
                if (fp && fp != mVpLeftFlow) {
                    fp->Padding = System::Windows::Forms::Padding(2, vpPadTop, 8, 1);
                }
            }
            if (mBtnVpAlphaFxToggle) {
                mBtnVpAlphaFxToggle->Font = MetroEXControls::MetroTheme::FontUi;
                mBtnVpAlphaFxToggle->Height = vpBtnH;
            }
            if (mBtnVpPrecisionToggle) {
                mBtnVpPrecisionToggle->Font = MetroEXControls::MetroTheme::FontUi;
                mBtnVpPrecisionToggle->Height = vpBtnH;
            }
        }
        const int subBtnH = (std::max)(20, scast<int>(std::round(24.0f * sc)));
        if (this->mViewportPrecisionBar) {
            const int precBarH = (std::max)(26, subBtnH + (std::max)(8, scast<int>(std::round(10.0f * sc))));
            const int precPadTop = (std::max)(3, (precBarH - subBtnH) / 2);
            this->mViewportPrecisionBar->Height = precBarH;
            this->mViewportPrecisionBar->Font = MetroEXControls::MetroTheme::FontUi;
            for each (Control^ fc in this->mViewportPrecisionBar->Controls) {
                FlowLayoutPanel^ fp = dynamic_cast<FlowLayoutPanel^>(fc);
                if (!fp) continue;
                fp->Padding = System::Windows::Forms::Padding(6, precPadTop, 4, 1);
                for each (Control^ c in fp->Controls) {
                    if (Button^ b = dynamic_cast<Button^>(c)) {
                        b->Font = MetroEXControls::MetroTheme::FontUi;
                        b->Height = subBtnH;
                        const int tw = TextRenderer::MeasureText(b->Text, b->Font).Width + scast<int>(std::round(14.0f * sc));
                        b->Width = (std::max)(scast<int>(std::round(32.0f * sc)), tw);
                    } else if (ComboBox^ cb = dynamic_cast<ComboBox^>(c)) {
                        cb->Font = MetroEXControls::MetroTheme::FontUi;
                        int maxW = scast<int>(std::round(124.0f * sc));
                        for (int i = 0; i < cb->Items->Count; ++i) {
                            int tw = TextRenderer::MeasureText(cb->Items[i]->ToString(), cb->Font).Width + scast<int>(std::round(28.0f * sc));
                            if (tw > maxW) maxW = tw;
                        }
                        cb->Size = System::Drawing::Size(maxW, subBtnH);
                    } else if (Label^ l = dynamic_cast<Label^>(c)) {
                        l->Font = MetroEXControls::MetroTheme::FontSectionHdr;
                        l->Margin = System::Windows::Forms::Padding(1, (std::max)(2, (subBtnH - l->Height) / 2), 3, 0);
                    } else if (Panel^ p = dynamic_cast<Panel^>(c)) {
                        if (p->Width <= 2) {
                            const int dh = (std::max)(12, subBtnH - 6);
                            p->Height = dh;
                            p->Margin = System::Windows::Forms::Padding(4, (subBtnH - dh) / 2, 4, 0);
                        }
                    }
                }
            }
        }
        if (this->mViewportAlphaFxBar) {
            this->mViewportAlphaFxBar->Font = MetroEXControls::MetroTheme::FontUi;
            for each (Control^ fc in this->mViewportAlphaFxBar->Controls) {
                FlowLayoutPanel^ fp = dynamic_cast<FlowLayoutPanel^>(fc);
                if (!fp) continue;
                fp->Padding = System::Windows::Forms::Padding(6, (std::max)(3, scast<int>(std::round(4.0f * sc))), 4, 2);
                for each (Control^ c in fp->Controls) {
                    if (Button^ b = dynamic_cast<Button^>(c)) {
                        b->Font = MetroEXControls::MetroTheme::FontUi;
                        b->Height = subBtnH;
                        if (b != mBtnVpFxToggle && b != mBtnVpAlphaReset) {
                            const int tw = TextRenderer::MeasureText(b->Text, b->Font).Width + scast<int>(std::round(14.0f * sc));
                            b->Width = (std::max)(scast<int>(std::round(42.0f * sc)), tw);
                        }
                    } else if (ComboBox^ cb = dynamic_cast<ComboBox^>(c)) {
                        cb->Font = MetroEXControls::MetroTheme::FontUi;
                        int maxW = scast<int>(std::round(104.0f * sc));
                        for (int i = 0; i < cb->Items->Count; ++i) {
                            int tw = TextRenderer::MeasureText(cb->Items[i]->ToString(), cb->Font).Width + scast<int>(std::round(28.0f * sc));
                            if (tw > maxW) maxW = tw;
                        }
                        cb->Size = System::Drawing::Size(maxW, subBtnH);
                    } else if (MetroEXControls::DarkSlider^ sl = dynamic_cast<MetroEXControls::DarkSlider^>(c)) {
                        sl->Size = System::Drawing::Size((std::max)(44, scast<int>(std::round(60.0f * sc))), (std::max)(18, subBtnH - 2));
                    } else if (Label^ l = dynamic_cast<Label^>(c)) {
                        l->Font = MetroEXControls::MetroTheme::FontUi;
                        l->Margin = System::Windows::Forms::Padding(2, (std::max)(2, (subBtnH - l->Height) / 2), 2, 0);
                    } else if (Panel^ p = dynamic_cast<Panel^>(c)) {
                        if (p->Width <= 2) {
                            const int dh = (std::max)(12, subBtnH - 6);
                            p->Height = dh;
                            p->Margin = System::Windows::Forms::Padding(4, (subBtnH - dh) / 2, 4, 0);
                        }
                    }
                }
                this->vpAlphaFxFlow_Layout(fp, nullptr);
            }
            this->mViewportAlphaFxBar->PerformLayout();
        }
        if (this->mImageTopBar) {
            const int imgBarH = (std::max)(26, subBtnH + (std::max)(8, scast<int>(std::round(12.0f * sc))));
            const int imgPadTop = (std::max)(3, (imgBarH - subBtnH) / 2);
            this->mImageTopBar->Height = imgBarH;
            this->mImageTopBar->Font = MetroEXControls::MetroTheme::FontUi;
            for each (Control^ fc in this->mImageTopBar->Controls) {
                FlowLayoutPanel^ fp = dynamic_cast<FlowLayoutPanel^>(fc);
                if (!fp) continue;
                fp->Padding = System::Windows::Forms::Padding(6, imgPadTop, 4, 1);
                for each (Control^ c in fp->Controls) {
                    if (Button^ b = dynamic_cast<Button^>(c)) {
                        b->Font = MetroEXControls::MetroTheme::FontUi;
                        b->Height = subBtnH;
                        if (b != mBtnImgAlpha) {
                            const int tw = TextRenderer::MeasureText(b->Text, b->Font).Width + scast<int>(std::round(14.0f * sc));
                            b->Width = (std::max)(scast<int>(std::round(26.0f * sc)), tw);
                        }
                    } else if (ComboBox^ cb = dynamic_cast<ComboBox^>(c)) {
                        cb->Font = MetroEXControls::MetroTheme::FontUi;
                        cb->Size = System::Drawing::Size((std::max)(96, scast<int>(std::round(132.0f * sc))), subBtnH);
                    } else if (Label^ l = dynamic_cast<Label^>(c)) {
                        l->Font = MetroEXControls::MetroTheme::FontSectionHdr;
                        l->Margin = System::Windows::Forms::Padding(1, (std::max)(2, (subBtnH - l->Height) / 2), 3, 0);
                    } else if (Panel^ p = dynamic_cast<Panel^>(c)) {
                        if (p->Width <= 2) {
                            const int dh = (std::max)(12, subBtnH - 6);
                            p->Height = dh;
                            p->Margin = System::Windows::Forms::Padding(4, (subBtnH - dh) / 2, 4, 0);
                        }
                    }
                }
            }
        }
        const int expBtnH = (std::max)(20, scast<int>(std::round(24.0f * sc)));
        const int hdrBarH = (std::max)(24, expBtnH + (std::max)(6, scast<int>(std::round(8.0f * sc))));
        if (this->pnlExplorerHeader) {
            this->pnlExplorerHeader->Height = hdrBarH;
            if (this->lblExplorerHeader) {
                this->lblExplorerHeader->Font = MetroEXControls::MetroTheme::FontSectionHdr;
                this->lblExplorerHeader->Location = Point(12, (std::max)(2, (hdrBarH - this->lblExplorerHeader->Height) / 2));
            }
            for each (Control^ ec in this->pnlExplorerHeader->Controls) {
                FlowLayoutPanel^ efp = dynamic_cast<FlowLayoutPanel^>(ec);
                if (efp) {
                    efp->Padding = System::Windows::Forms::Padding(0, (std::max)(2, (hdrBarH - expBtnH) / 2), 6, 0);
                }
            }
            if (mBtnExplorerExportFiltered) {
                mBtnExplorerExportFiltered->Font = MetroEXControls::MetroTheme::FontUi;
                mBtnExplorerExportFiltered->Height = expBtnH;
            }
            if (mBtnExplorerDeep) {
                mBtnExplorerDeep->Size = System::Drawing::Size(expBtnH + 2, expBtnH);
            }
            if (mBtnExplorerCollapseAll) {
                mBtnExplorerCollapseAll->Size = System::Drawing::Size(expBtnH + 2, expBtnH);
            }
        }
        if (this->pnlInspectorHeader) {
            this->pnlInspectorHeader->Height = hdrBarH;
            if (this->lblInspectorHeader) {
                this->lblInspectorHeader->Font = MetroEXControls::MetroTheme::FontSectionHdr;
                this->lblInspectorHeader->Location = Point(12, (std::max)(2, (hdrBarH - this->lblInspectorHeader->Height) / 2));
            }
        }
        const bool prevSuppressAfterSelect = mSuppressTreeAfterSelect;
        mSuppressTreeAfterSelect = true;
        try {
            if (this->filterableTreeView) {
                this->filterableTreeView->ApplyUiScale(sc);
            }
            if (this->mModelInfoPanel) {
                this->mModelInfoPanel->ApplyUiScale(sc);
            }
            if (this->mLocalizationPanel) {
                this->mLocalizationPanel->ApplyUiScale(sc);
            }
            if (this->mLogConsolePanel) {
                this->mLogConsolePanel->Font = MetroEXControls::MetroTheme::FontMono;
            }
            // Adjust side panels gently when user changes scale so scaled text fits cleanly
            if (changed && this->ClientSize.Width > 800) {
                try {
                    if (this->splitContainer1) {
                        const int targetLeft = Clamp(scast<int>(std::round(300.0f * sc)), 180, this->ClientSize.Width / 3);
                        if (targetLeft >= this->splitContainer1->Panel1MinSize && targetLeft <= this->splitContainer1->Width - this->splitContainer1->Panel2MinSize) {
                            this->splitContainer1->SplitterDistance = targetLeft;
                        }
                    }
                    if (this->splitRight && this->splitRight->Width > 420) {
                        const int targetInsp = Clamp(scast<int>(std::round(310.0f * sc)), 200, this->splitRight->Width / 2);
                        const int dist = this->splitRight->Width - targetInsp;
                        if (dist >= this->splitRight->Panel1MinSize && targetInsp >= this->splitRight->Panel2MinSize) {
                            this->splitRight->SplitterDistance = dist;
                        }
                    }
                } catch (...) {
                }
            }

            mLastHintScaleBucket = -1;
            this->RefreshAppIcons();
            this->UpdateResponsiveChromeScale();
            this->RebuildWelcomeCreditsCard();
            this->RefreshRecentArchivesUi();
            this->UpdateDashboardResponsiveLayout();
            this->PerformLayout();
            this->Invalidate(true);
        } finally {
            mSuppressTreeAfterSelect = prevSuppressAfterSelect;
        }
    }

    void MainForm::SetAttachDialogUiGuard(bool locked) {
        const bool enabled = !locked;
        if (this->toolStrip1) this->toolStrip1->Enabled = enabled;
        if (this->statusStrip1) this->statusStrip1->Enabled = enabled;
        if (this->splitContainer1 && this->splitContainer1->Panel1) this->splitContainer1->Panel1->Enabled = enabled;
        if (this->splitRight && this->splitRight->Panel2) this->splitRight->Panel2->Enabled = enabled;
        if (this->splitCenter && this->splitCenter->Panel2) this->splitCenter->Panel2->Enabled = enabled;
        if (this->mViewportTopBar) this->mViewportTopBar->Enabled = enabled;
        if (this->mViewportAlphaFxBar) this->mViewportAlphaFxBar->Enabled = enabled;
        if (this->mViewportPrecisionBar) this->mViewportPrecisionBar->Enabled = enabled;
        // Keep mRenderPanel (the 3D viewport) 100% ENABLED so user can orbit/zoom/fly freely while fitting attachments!
        if (this->mRenderPanel && !this->mRenderPanel->IsDisposed) {
            this->mRenderPanel->Enabled = true;
        }
    }

    void MainForm::OnActiveAttachDialogClosed(System::Object^ sender, System::Windows::Forms::FormClosedEventArgs^) {
        DlgAttachModel^ dlg = dynamic_cast<DlgAttachModel^>(sender);
        this->SetAttachDialogUiGuard(false);
        if (mActiveAttachDialog == sender) {
            mActiveAttachDialog = nullptr;
        }
        if (dlg != nullptr && dlg->DialogResult == System::Windows::Forms::DialogResult::OK && mRenderPanel) {
            if (dlg->DetachRequested) {
                mex::TelemetryLog::Get().PushUiAction("ManualDetach", NetToCharStr(mRenderPanel->GetAttachedModelPath()));
                this->DetachViewerModel();
            } else if (!String::IsNullOrEmpty(dlg->SelectedModelPath)) {
                mAttachedWasAutoHud = false;
                mex::TelemetryLog::Get().PushUiAction("ManualAttach",
                    NetToCharStr(dlg->SelectedModelPath) + " kind=" + std::to_string(dlg->SelectedTargetKind) +
                    " idx=" + std::to_string(dlg->SelectedTargetIndex) + " sync=" + (dlg->SyncAnimation ? "1" : "0"));
                this->AttachViewerModelEx(dlg->SelectedModelPath, dlg->SelectedTargetKind, dlg->SelectedTargetIndex, dlg->SyncAnimation);
                mRenderPanel->SetAttachedModelTransform(
                    dlg->AttachedRotXDeg, dlg->AttachedRotYDeg, dlg->AttachedRotZDeg,
                    dlg->AttachedPosX, dlg->AttachedPosY, dlg->AttachedPosZ);
            }
        }
        if (mRenderPanel && !mRenderPanel->IsDisposed) {
            mRenderPanel->Focus();
        }
    }

    void MainForm::mVpLeftFlow_MouseMove(System::Object^, System::Windows::Forms::MouseEventArgs^ e) {
        if (!mVpLeftFlow || !mToolTip) return;
        Control^ child = mVpLeftFlow->GetChildAtPoint(e->Location, GetChildAtPointSkip::Invisible);
        if (child != nullptr && !child->Enabled) {
            String^ tip = mToolTip->GetToolTip(child);
            if (!String::IsNullOrEmpty(tip) && mLastDisabledTipCtrl != child) {
                mLastDisabledTipCtrl = child;
                mToolTip->Show(tip, mVpLeftFlow, child->Left, child->Bottom + 4, 14000);
            }
        } else if (mLastDisabledTipCtrl != nullptr) {
            mToolTip->Hide(mVpLeftFlow);
            mLastDisabledTipCtrl = nullptr;
        }
    }

    void MainForm::mVpLeftFlow_MouseLeave(System::Object^, System::EventArgs^) {
        if (mLastDisabledTipCtrl != nullptr && mVpLeftFlow && mToolTip) {
            mToolTip->Hide(mVpLeftFlow);
            mLastDisabledTipCtrl = nullptr;
        }
    }

    void MainForm::MainForm_FormClosing(System::Object^, System::Windows::Forms::FormClosingEventArgs^) {
        mex::TelemetryLog::Get().SetListener(nullptr);
        this->StopMcpServer();
        this->SaveLayoutToSettings();

        // Hide immediately for snappy UX and prevent desktop WinEvent/DWM stalls during control teardown
        this->Visible = false;

        if (mActiveAttachDialog && !mActiveAttachDialog->IsDisposed) {
            mActiveAttachDialog->Close();
            mActiveAttachDialog = nullptr;
        }
        if (mMcpPreviewDialog && !mMcpPreviewDialog->IsDisposed) {
            mMcpPreviewDialog->Close();
            delete mMcpPreviewDialog;
            mMcpPreviewDialog = nullptr;
        }
        if (mDlgModelInfo && !mDlgModelInfo->IsDisposed) {
            mDlgModelInfo->Close();
            MySafeDelete(mDlgModelInfo);
        }
        if (mRenderPanel) {
            mRenderPanel->ShutdownGraphics();
        }
        if (mSoundPanel) {
            mSoundPanel->ShutdownAudio();
        }
        this->ShutdownFaceFXAudio();
        if (mImagePanel) {
            mImagePanel->ClearTexture();
        }
        if (mLocalizationPanel) {
            mLocalizationPanel->ClearTable();
        }
        if (this->filterableTreeView) {
            this->filterableTreeView->SuppressRedrawAndClear();
        }
        MetroEXControls::MetroGameArtPack::Shutdown();
    }

    void MainForm::AppendConsoleLog(String^ level, String^ category, String^ message) {
        if (mLogConsolePanel && !mLogConsolePanel->IsDisposed) {
            mLogConsolePanel->AppendLog(level, category, message);
        }
    }

    bool MainForm::StartMcpServer(int port) {
        this->StopMcpServer();
        if (port < 1024 || port > 65535) {
            port = 48080;
        }
        mMcpBridge = gcnew McpHostBridge(this);
        mMcpHttpServer = gcnew MetroEXMcp::McpHttpServer(mMcpBridge);
        String^ err = nullptr;
        if (mMcpHttpServer->Start(port, err)) {
            mex::TelemetryLog::Get().Push(LogLevel::Info, "mcp",
                "Streamable HTTP MCP listening on http://127.0.0.1:" + std::to_string(port) + "/mcp");
            this->UpdateMcpStatusBadge();
            return true;
        } else {
            CharString errUtf8 = err ? NetToCharStr(err) : "Unknown error";
            mex::TelemetryLog::Get().Push(LogLevel::Error, "mcp",
                "Failed to start MCP server on port " + std::to_string(port) + ": " + errUtf8);
            mMcpHttpServer = nullptr;
            mMcpBridge = nullptr;
            this->UpdateMcpStatusBadge();
            return false;
        }
    }

    void MainForm::StopMcpServer() {
        if (mMcpHttpServer != nullptr) {
            mMcpHttpServer->Stop();
            delete mMcpHttpServer;
            mMcpHttpServer = nullptr;
            mex::TelemetryLog::Get().Push(LogLevel::Info, "mcp", "MCP server stopped");
        }
        mMcpBridge = nullptr;
        this->UpdateMcpStatusBadge();
    }

    bool MainForm::IsMcpServerRunning() {
        return mMcpHttpServer != nullptr && mMcpHttpServer->IsRunning;
    }

    int MainForm::GetMcpServerPort() {
        return (mMcpHttpServer != nullptr && mMcpHttpServer->IsRunning) ? mMcpHttpServer->Port : 0;
    }

    void MainForm::UpdateMcpStatusBadge() {
        if (!this->statusMcpBadge) return;
        if (this->IsMcpServerRunning()) {
            this->statusMcpBadge->Text = String::Format(L"\u25CF MCP :{0}", mMcpHttpServer->Port);
            this->statusMcpBadge->ForeColor = MetroEXControls::MetroTheme::StatusMcp;
        } else {
            this->statusMcpBadge->Text = L"\u25CB MCP OFF";
            this->statusMcpBadge->ForeColor = MetroEXControls::MetroTheme::TextSecondary;
        }
        if (this->statusStrip1) {
            this->statusStrip1->Invalidate();
        }
    }

    void MainForm::LoadMetroUiArtFromVfs() {
        const MEXSettings& s = MEXSettings::Get();
        MetroEXControls::MetroGameArtPack::Enabled = s.ui.useMetroArchiveIcons;
        MetroEXControls::MetroGameArtPack::NixieTelemetryEnabled = s.ui.useNixieTelemetry;

        if (!mex::AppSession::Get().IsLoaded()) {
            MetroEXControls::MetroGameArtPack::Clear();
            this->RefreshAppIcons();
            MetroEXControls::MetroGameArtPack::DisposeRetired();
            return;
        }

        static const char* kAttPaths[]  = { "content\\textures\\ui\\ui_attachments.1024c",   "content\\textures\\ui\\ui_attachments.1024",   "content\\textures\\ui\\ui_attachments.512c",   "content\\textures\\ui\\ui_attachments.512" };
        static const char* kEq2Paths[]  = { "content\\textures\\ui\\ui_equipment_2.1024c",   "content\\textures\\ui\\ui_equipment_2.1024",   "content\\textures\\ui\\ui_equipment_2.512c",   "content\\textures\\ui\\ui_equipment_2.512" };
        static const char* kEqnPaths[]  = { "content\\textures\\ui\\ui_equipment_new.1024c", "content\\textures\\ui\\ui_equipment_new.1024", "content\\textures\\ui\\ui_equipment_new.512c", "content\\textures\\ui\\ui_equipment_new.512" };
        static const char* kSymPaths[]  = { "content\\textures\\ui\\ui_font_symbols.512c",   "content\\textures\\ui\\ui_font_symbols.512",   "content\\textures\\ui\\ui_font_symbols.1024c", "content\\textures\\ui\\ui_font_symbols.1024" };
        static const char* kInvPaths[]  = { "content\\textures\\ui\\ui_inventory.1024c",     "content\\textures\\ui\\ui_inventory.1024",     "content\\textures\\ui\\ui_inventory.512c",     "content\\textures\\ui\\ui_inventory.512" };
        static const char* kMpPaths[]   = { "content\\textures\\ui\\ui_multiplayer.1024c",   "content\\textures\\ui\\ui_multiplayer.1024",   "content\\textures\\ui\\ui_multiplayer.512c",   "content\\textures\\ui\\ui_multiplayer.512" };
        static const char* kMenuPaths[] = { "content\\textures\\ui\\ui_menu_element.1024c",  "content\\textures\\ui\\ui_menu_element.1024",  "content\\textures\\ui\\ui_menu_element.512c",  "content\\textures\\ui\\ui_menu_element.512" };
        static const char* kLogoPaths[] = { "content\\textures\\ui\\ui_m.1024",              "content\\textures\\ui\\ui_m.1024c",            "content\\textures\\ui\\ui_m.512",              "content\\textures\\ui\\ui_m.512c" };
        static const char* kNixPaths[]  = { "content\\textures\\font\\font_nixie.512c",      "content\\textures\\font\\font_nixie.512",      "content\\textures\\font\\font_nixie.1024c",    "content\\textures\\font\\font_nixie.1024" };
        static const char* kMapPaths[]  = { "content\\textures\\ui\\ui_map.1024c",           "content\\textures\\ui\\ui_map.1024",           "content\\textures\\ui\\ui_map.512c",           "content\\textures\\ui\\ui_map.512", "content\\textures\\ui\\ui_map.dds" };
        static const char* kSavePaths[] = { "content\\textures\\ui\\ui_save.dds",            "content\\textures\\ui\\ui_save.512c",          "content\\textures\\ui\\ui_save.512" };

        System::Drawing::Bitmap^ bAtt  = DecodeVfsTextureToBitmap(kAttPaths,  4);
        System::Drawing::Bitmap^ bEq2  = DecodeVfsTextureToBitmap(kEq2Paths,  4);
        System::Drawing::Bitmap^ bEqn  = DecodeVfsTextureToBitmap(kEqnPaths,  4);
        System::Drawing::Bitmap^ bSym  = DecodeVfsTextureToBitmap(kSymPaths,  4);
        System::Drawing::Bitmap^ bInv  = DecodeVfsTextureToBitmap(kInvPaths,  4);
        System::Drawing::Bitmap^ bMp   = DecodeVfsTextureToBitmap(kMpPaths,   4);
        System::Drawing::Bitmap^ bMenu = DecodeVfsTextureToBitmap(kMenuPaths, 4);
        System::Drawing::Bitmap^ bLogo = DecodeVfsTextureToBitmap(kLogoPaths, 4);
        System::Drawing::Bitmap^ bNix  = DecodeVfsTextureToBitmap(kNixPaths,  4);
        System::Drawing::Bitmap^ bMap  = DecodeVfsTextureToBitmap(kMapPaths,  5);
        System::Drawing::Bitmap^ bSave = DecodeVfsTextureToBitmap(kSavePaths, 3);

        try {
            MetroEXControls::MetroGameArtPack::LoadFromAtlases(bAtt, bEq2, bEqn, bSym, bInv, bMp, bMenu, bLogo, bNix);
            MetroEXControls::MetroGameArtPack::LoadTerminalArt(bMap, bSave);
        } finally {
            if (bAtt)  delete bAtt;
            if (bEq2)  delete bEq2;
            if (bEqn)  delete bEqn;
            if (bSym)  delete bSym;
            if (bInv)  delete bInv;
            if (bMp)   delete bMp;
            if (bMenu) delete bMenu;
            if (bLogo) delete bLogo;
            if (bNix)  delete bNix;
            if (bMap)  delete bMap;
            if (bSave) delete bSave;
        }

        const int loadedCnt = MetroEXControls::MetroGameArtPack::LoadedAtlasCount;
        mex::TelemetryLog::Get().Push(LogLevel::Info, "ui",
            "MetroGameArtPack: loaded " + std::to_string(loadedCnt) + " Metro UI art atlases from VFS (enabled=" +
            (MetroEXControls::MetroGameArtPack::Enabled ? "true" : "false") +
            ", nixie=" + (MetroEXControls::MetroGameArtPack::HasNixieDigits ? "true" : "false") + ")");

        mLastHintScaleBucket = -1;
        this->RefreshAppIcons();
        this->UpdateResponsiveChromeScale();
        MetroEXControls::MetroGameArtPack::DisposeRetired();
    }

    static void StyleDashboardButtonIcon(Button^ btn, MetroEXControls::MetroIconKind kind, Color tint, int icSz, bool shadow = true, bool leftAligned = true) {
        if (!btn) return;
        btn->Image = MetroEXControls::MetroIcons::Get(kind, icSz, tint, shadow);
        btn->ImageAlign = ContentAlignment::MiddleLeft;
        btn->TextAlign = ContentAlignment::MiddleLeft;
        btn->TextImageRelation = TextImageRelation::ImageBeforeText;
        btn->Padding = leftAligned
            ? System::Windows::Forms::Padding(14, 0, 10, 0)
            : System::Windows::Forms::Padding(0);
        MetroEXControls::MetroChrome::EnableCenteredIconButton(btn, leftAligned);
    }

    void MainForm::RefreshAppIcons() {
        const float sc = MetroEXControls::MetroTheme::UiScale;
        const int tbSz = (std::max)(14, (std::min)(28, scast<int>(std::round(20.0f * sc))));
        const Color bone = MetroEXControls::MetroTheme::TextPrimary;
        const Color sec  = MetroEXControls::MetroTheme::TextSecondary;
        const Color amb  = MetroEXControls::MetroTheme::AccentHover;
        const Color dark = Color::FromArgb(20, 18, 15);

        if (this->toolStrip1) {
            this->toolStrip1->ImageScalingSize = System::Drawing::Size(tbSz, tbSz);
        }
        if (this->toolBtnFileOpen) {
            this->toolBtnFileOpen->Image = MetroEXControls::MetroIcons::Get(MetroEXControls::MetroIconKind::FolderOpen, tbSz, bone);
        }
        if (this->toolBtnTexturesDatabase) {
            this->toolBtnTexturesDatabase->Image = MetroEXControls::MetroIcons::Get(MetroEXControls::MetroIconKind::TextureDb, tbSz, bone);
        }
        if (this->toolStripSplitButton1) {
            this->toolStripSplitButton1->Image = MetroEXControls::MetroIcons::Get(MetroEXControls::MetroIconKind::Tools, tbSz, bone);
        }
        if (this->toolBtnSettings) {
            this->toolBtnSettings->Image = MetroEXControls::MetroIcons::Get(MetroEXControls::MetroIconKind::Settings, tbSz, bone);
        }
        if (this->toolBtnAbout) {
            System::Drawing::Bitmap^ logoM = MetroEXControls::MetroGameArtPack::GetLogoM(tbSz);
            if (logoM != nullptr) {
                this->toolBtnAbout->Image = logoM;
            } else {
                this->toolBtnAbout->Image = MetroEXControls::MetroIcons::Get(MetroEXControls::MetroIconKind::Info, tbSz, sec);
            }
        }
        if (this->toolBtnToggleConsole) {
            this->toolBtnToggleConsole->Image = MetroEXControls::MetroIcons::Get(MetroEXControls::MetroIconKind::Console, tbSz, bone);
        }
        if (this->toolBtnLanguage) {
            this->toolBtnLanguage->Image = MetroEXControls::MetroIcons::Get(MetroEXControls::MetroIconKind::Language, tbSz, sec);
        }

        if (mBtnExplorerExportFiltered) {
            this->UpdateExplorerExportFilteredButtonUi();
        }
        if (mBtnVpFocus) {
            StyleViewportIconButton(mBtnVpFocus, MetroEXControls::MetroIconKind::Focus, dark, 68, false);
        }

        // Dashboard unified Metro stencils (scaled cleanly with UI scale)
        const int dashIcSz    = (std::max)(14, (std::min)(28, scast<int>(std::round(20.0f * sc))));
        const int dashBtnIcSz = (std::max)(14, (std::min)(24, scast<int>(std::round(18.0f * sc))));
        StyleDashboardButtonIcon(mBtnDashQuickModels,   MetroEXControls::MetroIconKind::Model3D,    amb,  dashIcSz,    true,  true);
        StyleDashboardButtonIcon(mBtnDashQuickTextures, MetroEXControls::MetroIconKind::TextureDb,  amb,  dashIcSz,    true,  true);
        StyleDashboardButtonIcon(mBtnDashQuickSounds,   MetroEXControls::MetroIconKind::Audio,      amb,  dashIcSz,    true,  true);
        StyleDashboardButtonIcon(mBtnDashQuickLocs,     MetroEXControls::MetroIconKind::Console,    amb,  dashIcSz,    true,  true);
        StyleDashboardButtonIcon(mBtnDashSwitchGame,    MetroEXControls::MetroIconKind::FolderOpen, dark, dashBtnIcSz, false, false);
        StyleDashboardButtonIcon(mBtnDashSwitchVfx,     MetroEXControls::MetroIconKind::FolderOpen, bone, dashBtnIcSz, true,  false);
        StyleDashboardButtonIcon(mBtnDashClearFilter,   MetroEXControls::MetroIconKind::Reset,      bone, dashBtnIcSz, true,  false);
        StyleDashboardButtonIcon(mBtnWelcomeOpenGame,   MetroEXControls::MetroIconKind::FolderOpen, dark, dashBtnIcSz, false, false);
        StyleDashboardButtonIcon(mBtnWelcomeOpenVfx,    MetroEXControls::MetroIconKind::FolderOpen, bone, dashBtnIcSz, true,  false);

        this->UpdateExplorerHeaderState();
        this->UpdateViewportHud();
        this->UpdateImageHud();
        if (mModelInfoPanel && mModelInfoPanel->AttachmentsPanel) {
            mModelInfoPanel->AttachmentsPanel->RefreshArt();
        }

        if (this->toolStrip1)       this->toolStrip1->Invalidate();
        if (this->pnlExplorerHeader) this->pnlExplorerHeader->Invalidate();
        if (this->pnlInspectorHeader) this->pnlInspectorHeader->Invalidate();
        if (mLblVpHint)             mLblVpHint->Invalidate();
        if (mLblVpCameraInfo)       mLblVpCameraInfo->Invalidate();
        if (mDashboardCard)         mDashboardCard->Invalidate(true);
    }

    void MainForm::UpdateDashboardResponsiveLayout() {
        if (!mDashboardCard || !mDashRibbon || !mDashRadioPanel) return;
        const int availW = (mWelcomePanel && mWelcomePanel->ClientSize.Width > 200)
            ? mWelcomePanel->ClientSize.Width
            : (this->ClientSize.Width > 700 ? (this->ClientSize.Width - 620) : 600);

        // Compute DPI-scaled geometry from actual child bounds so Windows 125%/150% DPI never clips the card
        const int padX = (mBtnDashSwitchGame && mBtnDashSwitchGame->Left > 8) ? mBtnDashSwitchGame->Left : 24;
        const double dpiX = padX / 24.0;

        int leftColRight = 539;
        if (mBtnDashClearFilter)   leftColRight = (std::max)(leftColRight, mBtnDashClearFilter->Right);
        if (mBtnDashQuickTextures) leftColRight = (std::max)(leftColRight, mBtnDashQuickTextures->Right);
        if (mBtnDashQuickLocs)     leftColRight = (std::max)(leftColRight, mBtnDashQuickLocs->Right);
        if (mDashGameTitle)        leftColRight = (std::max)(leftColRight, mDashGameTitle->Right);

        int contentBottom = 364;
        if (mBtnDashSwitchGame)    contentBottom = (std::max)(contentBottom, mBtnDashSwitchGame->Bottom);
        if (mBtnDashSwitchVfx)     contentBottom = (std::max)(contentBottom, mBtnDashSwitchVfx->Bottom);
        if (mBtnDashClearFilter)   contentBottom = (std::max)(contentBottom, mBtnDashClearFilter->Bottom);

        const int compactW = leftColRight + padX;
        const int radioGap = (std::max)(14, scast<int>(std::round(18.0 * dpiX)));
        const int radioW = (std::max)(240, scast<int>(std::round(274.0 * dpiX)));
        const int rightPad = (std::max)(14, scast<int>(std::round(16.0 * dpiX)));
        const int fullW = leftColRight + radioGap + radioW + rightPad;
        const int cardH = contentBottom + (std::max)(20, scast<int>(std::round(22.0 * dpiX)));

        const bool showRadio = MetroEXControls::MetroGameArtPack::HasRadioArt && (availW >= fullW + 24);
        const int cardW = showRadio ? fullW : compactW;

        if (mDashboardCard->Width != cardW || mDashboardCard->Height != cardH) {
            mDashboardCard->Size = System::Drawing::Size(cardW, cardH);
        }
        if (mDashRibbon->Width != cardW - 2) {
            mDashRibbon->Width = cardW - 2;
        }
        const bool hasLogo = MetroEXControls::MetroGameArtPack::HasLogoM;
        const int logoSz = (std::max)(20, (std::min)(32, mDashRibbon->Height - 10));
        const int statusX = hasLogo ? (12 + logoSz + 10) : 14;
        if (mDashStatusPill) {
            const int badgeW = (std::max)(240, scast<int>(std::round(300.0 * dpiX)));
            const int badgeX = (std::max)(statusX + 200, mDashRibbon->Width - badgeW - 14);
            mDashStatusPill->Left = statusX;
            mDashStatusPill->Width = (std::max)(180, badgeX - statusX - 10);
            if (mDashTexDbBadge) {
                mDashTexDbBadge->Left = badgeX;
                mDashTexDbBadge->Width = (std::max)(120, mDashRibbon->Width - badgeX - 14);
            }
        }
        if (showRadio) {
            const int radioTop = mDashRibbon->Bottom + (std::max)(8, scast<int>(std::round(10.0 * dpiX)));
            const int radioH = (std::max)(160, cardH - radioTop - (std::max)(12, scast<int>(std::round(14.0 * dpiX))));
            mDashRadioPanel->Location = Point(leftColRight + radioGap, radioTop);
            mDashRadioPanel->Size = System::Drawing::Size(radioW, radioH);
        }
        if (mDashRadioPanel->Visible != showRadio) {
            mDashRadioPanel->Visible = showRadio;
        }
        if (mDashboardCard->Parent != nullptr) {
            mDashboardCard->Parent->PerformLayout();
        }
        if (mWelcomePanel != nullptr) {
            mWelcomePanel->PerformLayout();
        }
        mDashRibbon->Invalidate();
        if (showRadio) {
            mDashRadioPanel->Invalidate();
        }
        mDashboardCard->Invalidate();
    }

    void MainForm::mDashRibbon_Paint(System::Object^ sender, System::Windows::Forms::PaintEventArgs^ e) {
        Panel^ p = dynamic_cast<Panel^>(sender);
        if (!p) return;
        System::Drawing::Bitmap^ logoM = MetroEXControls::MetroGameArtPack::GetLogoM();
        if (logoM != nullptr) {
            const int sz = (std::max)(20, (std::min)(32, p->Height - 10));
            const int y = (p->Height - sz) / 2;
            e->Graphics->InterpolationMode = System::Drawing::Drawing2D::InterpolationMode::HighQualityBicubic;
            e->Graphics->DrawImage(logoM, System::Drawing::Rectangle(12, y, sz, sz));
        }
    }

    void MainForm::mDashRadioPanel_Paint(System::Object^ sender, System::Windows::Forms::PaintEventArgs^ e) {
        Panel^ p = dynamic_cast<Panel^>(sender);
        if (!p) return;
        System::Drawing::Bitmap^ radio = MetroEXControls::MetroGameArtPack::GetRadioTerminalArt();
        if (radio == nullptr || radio->Width <= 0 || radio->Height <= 0) return;

        const int pad = 6;
        const int availW = (std::max)(16, p->ClientSize.Width - pad * 2);
        const int availH = (std::max)(16, p->ClientSize.Height - 36);
        const double scale = (std::min)(availW / scast<double>(radio->Width), availH / scast<double>(radio->Height));
        const int dw = (std::max)(1, scast<int>(std::round(radio->Width * scale)));
        const int dh = (std::max)(1, scast<int>(std::round(radio->Height * scale)));
        const int dx = (p->ClientSize.Width - dw) / 2;
        const int dy = (availH - dh) / 2 + 4;

        e->Graphics->InterpolationMode = System::Drawing::Drawing2D::InterpolationMode::HighQualityBicubic;
        e->Graphics->SmoothingMode = System::Drawing::Drawing2D::SmoothingMode::HighQuality;
        e->Graphics->DrawImage(radio, System::Drawing::Rectangle(dx, dy, dw, dh));

        System::Drawing::Rectangle capRc(0, p->ClientSize.Height - 24, p->ClientSize.Width, 20);
        TextRenderer::DrawText(
            e->Graphics,
            L"v0.6 // METRO DARK STUDIO",
            MetroEXControls::MetroTheme::FontMono,
            capRc,
            MetroEXControls::MetroTheme::TextMuted,
            TextFormatFlags::HorizontalCenter | TextFormatFlags::VerticalCenter | TextFormatFlags::SingleLine | TextFormatFlags::NoPrefix);
    }

    void MainForm::mDashStatValue_Paint(System::Object^ sender, System::Windows::Forms::PaintEventArgs^ e) {
        if (!MetroEXControls::MetroGameArtPack::HasNixieDigits) return;
        Label^ lbl = dynamic_cast<Label^>(sender);
        if (!lbl || String::IsNullOrEmpty(lbl->Text)) return;

        // Normalize localized thousands separator (non-breaking space / comma) to clean ASCII space for Nixie glyphs
        String^ clean = lbl->Text->Replace(L'\u00A0', L' ')->Replace(L',', L' ');
        const int digitH = (std::max)(16, (std::min)(26, lbl->ClientSize.Height - 4));
        System::Drawing::Bitmap^ nixBmp = MetroEXControls::MetroGameArtPack::RenderNixieText(clean, digitH);
        if (nixBmp == nullptr) return;

        // Overpaint default text background with clean tile fill and draw centered glowing Nixie digits
        Color tileBg = (lbl->Parent != nullptr) ? lbl->Parent->BackColor : MetroEXControls::MetroTheme::SurfaceInput;
        SolidBrush bgBr(tileBg);
        e->Graphics->FillRectangle(%bgBr, lbl->ClientRectangle);

        int dw = nixBmp->Width;
        int dh = nixBmp->Height;
        const int maxW = (std::max)(12, lbl->ClientSize.Width - 6);
        if (dw > maxW) {
            const double sc = maxW / scast<double>(dw);
            dw = maxW;
            dh = (std::max)(10, scast<int>(std::round(dh * sc)));
        }
        const int dx = (lbl->ClientSize.Width - dw) / 2;
        const int dy = (lbl->ClientSize.Height - dh) / 2;
        e->Graphics->InterpolationMode = System::Drawing::Drawing2D::InterpolationMode::HighQualityBicubic;
        e->Graphics->DrawImage(nixBmp, System::Drawing::Rectangle(dx, dy, dw, dh));
    }

    void MainForm::mLblVpCameraInfo_Paint(System::Object^ sender, System::Windows::Forms::PaintEventArgs^ e) {
        Label^ lbl = dynamic_cast<Label^>(sender);
        if (!lbl) return;
        if (!MetroEXControls::MetroGameArtPack::HasNixieDigits) return;

        System::Drawing::Rectangle rc = lbl->ClientRectangle;
        SolidBrush bgBr(MetroEXControls::MetroTheme::SurfaceBase);
        Pen topPen(MetroEXControls::MetroTheme::BorderSubtle);
        e->Graphics->FillRectangle(%bgBr, rc);
        e->Graphics->DrawLine(%topPen, 0, 0, rc.Width, 0);

        float tSec = 0.0f;
        if (mRenderPanel) {
            if (mRenderPanel->GetFaceFXDuration() > 0.0f && mRenderPanel->GetFaceFXTime() > 0.0f) {
                tSec = mRenderPanel->GetFaceFXTime();
            } else {
                tSec = mRenderPanel->GetAnimationTime();
            }
        }
        if (tSec < 0.0f || !std::isfinite(tSec)) tSec = 0.0f;
        const int totalSec = scast<int>(std::floor(tSec));
        const int mm = (totalSec / 60) % 100;
        const int ss = totalSec % 60;
        String^ tcText = String::Format(L"{0:D2}:{1:D2}", mm, ss);

        const int nixH = (std::max)(14, (std::min)(22, rc.Height - 10));
        System::Drawing::Bitmap^ nixBmp = MetroEXControls::MetroGameArtPack::RenderNixieText(tcText, nixH);
        const int rightPad = 10;
        int nixW = (nixBmp != nullptr) ? nixBmp->Width : 0;

        int textRight = rc.Width - rightPad;
        if (nixBmp != nullptr && nixW > 0 && rc.Width > nixW + 90) {
            const int nx = rc.Width - rightPad - nixW;
            const int ny = 1 + (rc.Height - 1 - nixBmp->Height) / 2;
            e->Graphics->InterpolationMode = System::Drawing::Drawing2D::InterpolationMode::HighQualityBicubic;
            e->Graphics->DrawImage(nixBmp, System::Drawing::Rectangle(nx, ny, nixBmp->Width, nixBmp->Height));
            Pen sepPen(MetroEXControls::MetroTheme::BorderStrong);
            const int sepX = nx - 8;
            e->Graphics->DrawLine(%sepPen, sepX, 7, sepX, rc.Height - 7);
            textRight = sepX - 8;
        }

        System::Drawing::Rectangle txtRc(4, 1, (std::max)(10, textRight - 4), (std::max)(1, rc.Height - 1));
        TextRenderer::DrawText(
            e->Graphics,
            lbl->Text,
            lbl->Font,
            txtRc,
            lbl->ForeColor,
            TextFormatFlags::Right | TextFormatFlags::VerticalCenter | TextFormatFlags::SingleLine | TextFormatFlags::EndEllipsis | TextFormatFlags::NoPrefix);
    }

    void MainForm::OnWelcomeCreditLinkClicked(System::Object^, System::Windows::Forms::LinkLabelLinkClickedEventArgs^ e) {
        if (!e || !e->Link) return;
        String^ url = dynamic_cast<String^>(e->Link->LinkData);
        if (String::IsNullOrWhiteSpace(url)) return;
        if (!url->StartsWith(L"https://", StringComparison::OrdinalIgnoreCase) &&
            !url->StartsWith(L"mailto:", StringComparison::OrdinalIgnoreCase)) {
            return;
        }
        try {
            System::Diagnostics::ProcessStartInfo^ psi = gcnew System::Diagnostics::ProcessStartInfo(url);
            psi->UseShellExecute = true;
            System::Diagnostics::Process::Start(psi);
        } catch (...) {
        }
    }

    static int WelcomeSc(int px) {
        return MetroEXControls::MetroTheme::S(px);
    }

    static LinkLabel^ CreateWelcomeCreditLink(String^ name,
                                              String^ text,
                                              String^ url,
                                              System::Drawing::Font^ font,
                                              LinkLabelLinkClickedEventHandler^ onClick,
                                              System::Windows::Forms::ToolTip^ tip) {
        LinkLabel^ ll = gcnew LinkLabel();
        ll->Name = name;
        ll->Text = text;
        ll->Font = font;
        ll->AutoSize = true;
        ll->UseMnemonic = false;
        ll->BackColor = Color::Transparent;
        ll->ForeColor = MetroEXControls::MetroTheme::TextPrimary;
        ll->LinkColor = MetroEXControls::MetroTheme::AccentHover;
        ll->ActiveLinkColor = MetroEXControls::MetroTheme::TextPrimary;
        ll->VisitedLinkColor = MetroEXControls::MetroTheme::AccentHover;
        ll->DisabledLinkColor = MetroEXControls::MetroTheme::TextDisabled;
        ll->LinkBehavior = LinkBehavior::HoverUnderline;
        ll->Cursor = Cursors::Hand;
        ll->Padding = System::Windows::Forms::Padding(0);
        ll->Margin = System::Windows::Forms::Padding(0);
        ll->Links->Clear();
        ll->Links->Add(0, text->Length, url);
        if (onClick != nullptr) {
            ll->LinkClicked += onClick;
        }
        if (tip != nullptr) {
            tip->SetToolTip(ll, url);
        }
        return ll;
    }

    static Label^ CreateWelcomeInlineLabel(String^ name, String^ text, System::Drawing::Font^ font, Color color) {
        Label^ l = gcnew Label();
        l->Name = name;
        l->Text = text;
        l->Font = font;
        l->ForeColor = color;
        l->BackColor = Color::Transparent;
        l->AutoSize = true;
        l->UseMnemonic = false;
        l->UseCompatibleTextRendering = false;
        l->TextAlign = ContentAlignment::MiddleLeft;
        l->Padding = System::Windows::Forms::Padding(0);
        l->Margin = System::Windows::Forms::Padding(0);
        return l;
    }

    static int PlaceWelcomeLeftRow(Panel^ parent, cli::array<Control^>^ items, int xStart, int yPos, int maxW) {
        int x = xStart;
        int maxH = 0;
        cli::array<int>^ ws = gcnew cli::array<int>(items->Length);
        cli::array<int>^ hs = gcnew cli::array<int>(items->Length);
        for (int i = 0; i < items->Length; ++i) {
            const bool isLink = (dynamic_cast<LinkLabel^>(items[i]) != nullptr);
            System::Drawing::Size sz = TextRenderer::MeasureText(
                items[i]->Text, items[i]->Font,
                System::Drawing::Size(maxW, 64),
                TextFormatFlags::SingleLine | TextFormatFlags::NoPrefix | TextFormatFlags::NoPadding);
            ws[i] = sz.Width + (isLink ? 2 : 0);
            hs[i] = sz.Height + 2;
            if (hs[i] > maxH) maxH = hs[i];
        }
        for (int i = 0; i < items->Length; ++i) {
            items[i]->AutoSize = false;
            items[i]->Size = System::Drawing::Size(ws[i], hs[i]);
            items[i]->Location = Point(x, yPos + (maxH - hs[i]) / 2);
            parent->Controls->Add(items[i]);
            x += ws[i];
        }
        return maxH;
    }

    void MainForm::RebuildWelcomeCreditsCard() {
        if (!mWelcomeCreditsCard || !mWelcomeEmptyCard) return;

        const float sc = MetroEXControls::MetroTheme::UiScale;
        const int padX = (std::max)(14, WelcomeSc(24));
        const int cardW = (std::max)(420, WelcomeSc(532));
        const int innerW = cardW - padX * 2;
        const int ribbonH = (std::max)(24, WelcomeSc(32));

        System::Drawing::Font^ fHdr   = MetroEXControls::MetroTheme::FontDisplaySmall;
        System::Drawing::Font^ fUi    = MetroEXControls::MetroTheme::FontUi;
        System::Drawing::Font^ fBold  = MetroEXControls::MetroTheme::FontUiSemiBold;
        System::Drawing::Font^ fSmall = gcnew System::Drawing::Font(L"Segoe UI", (float)(8.5 * sc), FontStyle::Regular);
        System::Drawing::Font^ fLink  = gcnew System::Drawing::Font(L"Segoe UI", (float)(9.0 * sc), FontStyle::Bold);
        LinkLabelLinkClickedEventHandler^ onLink = gcnew LinkLabelLinkClickedEventHandler(this, &MainForm::OnWelcomeCreditLinkClicked);

        // --- 1. Build Credits card positioned directly ABOVE the welcome card ---
        mWelcomeCreditsCard->SuspendLayout();
        mWelcomeCreditsCard->Controls->Clear();
        mWelcomeCreditsCard->BackColor = MetroEXControls::MetroTheme::SurfaceElevated;

        Panel^ creditsRibbon = gcnew Panel();
        creditsRibbon->Name = L"pnlWelcomeCreditsRibbon";
        creditsRibbon->Tag = L"header";
        creditsRibbon->Location = Point(1, 2);
        creditsRibbon->Size = System::Drawing::Size(cardW - 2, ribbonH);

        Label^ lblCreditsHdr = gcnew Label();
        lblCreditsHdr->Name = L"lblWelcomeCreditsHeader";
        lblCreditsHdr->Text = MetroEXControls::UiStrings::T(
            L"CREATORS  //  METROEX STUDIO v0.6",
            L"СОЗДАТЕЛИ  //  METROEX STUDIO v0.6");
        lblCreditsHdr->Tag = L"accent";
        lblCreditsHdr->Font = fHdr;
        lblCreditsHdr->ForeColor = MetroEXControls::MetroTheme::AccentPrimary;
        lblCreditsHdr->BackColor = Color::Transparent;
        lblCreditsHdr->UseMnemonic = false;
        lblCreditsHdr->TextAlign = ContentAlignment::MiddleLeft;
        lblCreditsHdr->Location = Point(WelcomeSc(14), 2);
        lblCreditsHdr->Size = System::Drawing::Size(cardW - WelcomeSc(28), ribbonH - 4);
        creditsRibbon->Controls->Add(lblCreditsHdr);
        MetroEXControls::MetroTheme::Apply(creditsRibbon);
        mWelcomeCreditsCard->Controls->Add(creditsRibbon);

        int cy = ribbonH + WelcomeSc(10);

        // Original author: Sergii "iOrange" Kudlai (2019)
        cy += PlaceWelcomeLeftRow(mWelcomeCreditsCard, gcnew cli::array<Control^>{
            CreateWelcomeInlineLabel(L"lblWelOrigPre", MetroEXControls::UiStrings::T(L"Created by Sergii \"", L"Автор оригинала: Sergii \""), fUi, MetroEXControls::MetroTheme::TextPrimary),
            CreateWelcomeCreditLink(L"lnkWelIOrange", L"iOrange", L"https://github.com/iOrange", fLink, onLink, mToolTip),
            CreateWelcomeInlineLabel(L"lblWelOrigPost", MetroEXControls::UiStrings::T(L"\" Kudlai in 2019", L"\" Kudlai (2019)"), fUi, MetroEXControls::MetroTheme::TextPrimary)
        }, padX, cy, innerW) + WelcomeSc(3);

        // Contributors row: abramcumner · slik · SkyLoader · shoker
        cy += PlaceWelcomeLeftRow(mWelcomeCreditsCard, gcnew cli::array<Control^>{
            CreateWelcomeInlineLabel(L"lblWelContribPre", MetroEXControls::UiStrings::T(L"Contributors: ", L"Участники: "), fUi, MetroEXControls::MetroTheme::TextSecondary),
            CreateWelcomeCreditLink(L"lnkWelAbram", L"abramcumner", L"https://github.com/abramcumner", fLink, onLink, mToolTip),
            CreateWelcomeInlineLabel(L"lblWelSep1", L" \u00B7 ", fUi, MetroEXControls::MetroTheme::TextMuted),
            CreateWelcomeCreditLink(L"lnkWelSlik", L"slik", L"https://github.com/slik", fLink, onLink, mToolTip),
            CreateWelcomeInlineLabel(L"lblWelSep2", L" \u00B7 ", fUi, MetroEXControls::MetroTheme::TextMuted),
            CreateWelcomeCreditLink(L"lnkWelSkyLoader", L"SkyLoader", L"https://github.com/SkyLoaderr", fLink, onLink, mToolTip),
            CreateWelcomeInlineLabel(L"lblWelSep3", L" \u00B7 ", fUi, MetroEXControls::MetroTheme::TextMuted),
            CreateWelcomeCreditLink(L"lnkWelShoker", L"shoker", L"https://github.com/ShokerStlk", fLink, onLink, mToolTip)
        }, padX, cy, innerW) + WelcomeSc(3);

        // MetroTools attribution row
        cy += PlaceWelcomeLeftRow(mWelcomeCreditsCard, gcnew cli::array<Control^>{
            CreateWelcomeInlineLabel(L"lblWelMtPre", MetroEXControls::UiStrings::T(L"Some fixes adapted from ", L"Некоторые фиксы взяты из проекта "), fSmall, MetroEXControls::MetroTheme::TextSecondary),
            CreateWelcomeCreditLink(L"lnkWelMetroTools", L"tsnest/MetroTools", L"https://github.com/tsnest/MetroTools", fSmall, onLink, mToolTip)
        }, padX, cy, innerW) + WelcomeSc(8);

        // Subtle separator before AI modification & KarpKarpovich contacts
        Panel^ sep = gcnew Panel();
        sep->Name = L"pnlWelcomeCreditsSep";
        sep->BackColor = MetroEXControls::MetroTheme::BorderSubtle;
        sep->Location = Point(padX, cy);
        sep->Size = System::Drawing::Size(innerW, 1);
        mWelcomeCreditsCard->Controls->Add(sep);
        cy += WelcomeSc(8);

        // Edition credit (AI): Gemini 4 Neon Extra High
        Label^ lblGem = gcnew Label();
        lblGem->Name = L"lblWelcomeGemini";
        lblGem->Text = MetroEXControls::UiStrings::T(
            L"Enhanced MetroEX edition (developed with AI \u2014 Gemini 4 Neon Extra High)",
            L"Доработанная версия MetroEX (через ИИ \u2014 Gemini 4 Neon Extra High)");
        lblGem->Font = fSmall;
        lblGem->ForeColor = MetroEXControls::MetroTheme::TextSecondary;
        lblGem->BackColor = Color::Transparent;
        lblGem->UseMnemonic = false;
        System::Drawing::Size szGem = TextRenderer::MeasureText(
            lblGem->Text, lblGem->Font, System::Drawing::Size(innerW, 120),
            TextFormatFlags::WordBreak | TextFormatFlags::NoPrefix);
        lblGem->Location = Point(padX, cy);
        lblGem->Size = System::Drawing::Size(innerW, szGem.Height + 2);
        mWelcomeCreditsCard->Controls->Add(lblGem);
        cy += lblGem->Height + WelcomeSc(3);

        // Author of AI modification: KarpKarpovich + Discord / Email directly underneath
        cy += PlaceWelcomeLeftRow(mWelcomeCreditsCard, gcnew cli::array<Control^>{
            CreateWelcomeInlineLabel(L"lblWelKarpPre", MetroEXControls::UiStrings::T(L"Maintained & enhanced by: ", L"Автор доработки: "), fUi, MetroEXControls::MetroTheme::TextPrimary),
            CreateWelcomeInlineLabel(L"lblWelKarpNick", L"KarpKarpovich", fBold, MetroEXControls::MetroTheme::AccentHover)
        }, padX, cy, innerW) + WelcomeSc(2);

        cy += PlaceWelcomeLeftRow(mWelcomeCreditsCard, gcnew cli::array<Control^>{
            CreateWelcomeInlineLabel(L"lblWelContacts", MetroEXControls::UiStrings::T(L"Discord: .karpovich  /  Email: ", L"Discord: .karpovich  /  Почта: "), fSmall, MetroEXControls::MetroTheme::TextSecondary),
            CreateWelcomeCreditLink(L"lnkWelEmail", L"beaverd2222@gmail.com", L"mailto:beaverd2222@gmail.com", fSmall, onLink, mToolTip)
        }, padX, cy, innerW) + WelcomeSc(12);

        mWelcomeCreditsCard->Location = Point(0, 0);
        mWelcomeCreditsCard->Size = System::Drawing::Size(cardW, cy);
        mWelcomeCreditsCard->ResumeLayout(false);

        // --- 2. Synchronize mWelcomeEmptyCard right below mWelcomeCreditsCard ---
        const int cardGap = (std::max)(8, WelcomeSc(12));
        mWelcomeEmptyCard->SuspendLayout();
        mWelcomeEmptyCard->Location = Point(0, mWelcomeCreditsCard->Bottom + cardGap);
        mWelcomeEmptyCard->Width = cardW;

        if (mWelcomeEmptyRibbon) {
            mWelcomeEmptyRibbon->Location = Point(1, 2);
            mWelcomeEmptyRibbon->Size = System::Drawing::Size(cardW - 2, ribbonH);
        }
        if (mLblWelcomeHeaderStrip) {
            mLblWelcomeHeaderStrip->Font = fHdr;
            mLblWelcomeHeaderStrip->TextAlign = ContentAlignment::MiddleLeft;
            mLblWelcomeHeaderStrip->Location = Point(WelcomeSc(14), 2);
            mLblWelcomeHeaderStrip->Size = System::Drawing::Size(cardW - WelcomeSc(28), ribbonH - 4);
        }

        int wy = ribbonH + WelcomeSc(12);
        if (mLblWelcomeTitle) {
            mLblWelcomeTitle->Font = MetroEXControls::MetroTheme::FontDisplay;
            mLblWelcomeTitle->Text = L"METROEX STUDIO v0.6";
            System::Drawing::Size szT = TextRenderer::MeasureText(mLblWelcomeTitle->Text, mLblWelcomeTitle->Font);
            mLblWelcomeTitle->Location = Point(padX, wy);
            mLblWelcomeTitle->Size = System::Drawing::Size(innerW, (std::max)(WelcomeSc(26), szT.Height + 2));
            wy += mLblWelcomeTitle->Height + WelcomeSc(4);
        }
        if (mLblWelcomeSub) {
            mLblWelcomeSub->Font = fUi;
            System::Drawing::Size szSub = TextRenderer::MeasureText(
                mLblWelcomeSub->Text, mLblWelcomeSub->Font, System::Drawing::Size(innerW, 200),
                TextFormatFlags::WordBreak | TextFormatFlags::NoPrefix);
            mLblWelcomeSub->Location = Point(padX, wy);
            mLblWelcomeSub->Size = System::Drawing::Size(innerW, (std::max)(WelcomeSc(36), szSub.Height + WelcomeSc(4)));
            wy += mLblWelcomeSub->Height + WelcomeSc(12);
        }

        const int btnGap = (std::max)(8, WelcomeSc(12));
        const int btnW = (innerW - btnGap) / 2;
        const int btnH = (std::max)(28, WelcomeSc(38));
        if (mBtnWelcomeOpenGame) {
            mBtnWelcomeOpenGame->Font = MetroEXControls::MetroTheme::FontUiSemiBold;
            mBtnWelcomeOpenGame->Location = Point(padX, wy);
            mBtnWelcomeOpenGame->Size = System::Drawing::Size(btnW, btnH);
        }
        if (mBtnWelcomeOpenVfx) {
            mBtnWelcomeOpenVfx->Font = fUi;
            mBtnWelcomeOpenVfx->Location = Point(padX + btnW + btnGap, wy);
            mBtnWelcomeOpenVfx->Size = System::Drawing::Size(innerW - btnW - btnGap, btnH);
        }
        wy += btnH + WelcomeSc(14);

        if (mWelcomeRecentPanel) {
            mWelcomeRecentPanel->Location = Point(padX, wy);
            mWelcomeRecentPanel->Width = innerW;
        }
        mWelcomeEmptyCard->ResumeLayout(false);

        if (mWelcomeCreditsCard->Parent != nullptr) {
            mWelcomeCreditsCard->Parent->PerformLayout();
        }
        if (mWelcomePanel != nullptr) {
            mWelcomePanel->PerformLayout();
        }
    }

    void MainForm::UpdateWelcomeDashboard() {
        if (!mWelcomeEmptyCard || !mDashboardCard) return;

        mex::AppSession& session = mex::AppSession::Get();
        const bool loaded = session.IsLoaded();
        if (mWelcomeCreditsCard) {
            mWelcomeCreditsCard->Visible = !loaded;
        }
        mWelcomeEmptyCard->Visible = !loaded;
        mDashboardCard->Visible = loaded;

        if (!loaded) {
            this->RebuildWelcomeCreditsCard();
            this->RefreshRecentArchivesUi();
            return;
        }

        size_t totalFolders = 0, totalFiles = 0;
        session.GetTreeCounts(totalFolders, totalFiles);
        const size_t numVfx = MetroFileSystem::Get().GetNumVFX();
        MetroConfigsDatabase* cfgDb = session.GetConfigsDatabase();
        const size_t numConfigs = cfgDb ? cfgDb->GetNumFiles() : 0;

        mDashStatusPill->Text = session.IsSingleVFX()
            ? MetroEXControls::UiStrings::T(L"\u25CF SINGLE VFX LOADED // D-6 TERMINAL", L"\u25CF VFX ЗАГРУЖЕН // ТЕРМИНАЛ Д-6")
            : MetroEXControls::UiStrings::T(L"\u25CF ARCHIVE LOADED // FIELD TERMINAL", L"\u25CF АРХИВ ЗАГРУЖЕН // ПОЛЕВОЙ ТЕРМИНАЛ");
        mDashStatusPill->ForeColor = MetroEXControls::MetroTheme::StatusOk;

        if (MetroTexturesDatabase::Get().Good()) {
            mDashTexDbBadge->Text = String::Format(
                MetroEXControls::UiStrings::T(L"EXODUS TEXTURE DB ({0:N0})", L"БАЗА ТЕКСТУР EXODUS ({0:N0})"),
                MetroTexturesDatabase::Get().GetNumTextures());
            mDashTexDbBadge->ForeColor = MetroEXControls::MetroTheme::StatusMcp;
        } else if (MetroTexturesDatabase::Get().IsReduxMode()) {
            mDashTexDbBadge->Text = MetroEXControls::UiStrings::T(L"REDUX .BIN TEXTURE DB ACTIVE", L"БАЗА ТЕКСТУР REDUX (.BIN) АКТИВНА");
            mDashTexDbBadge->ForeColor = MetroEXControls::MetroTheme::AccentHover;
        } else {
            mDashTexDbBadge->Text = MetroEXControls::UiStrings::T(L"NO TEXTURE DB", L"НЕТ БАЗЫ ТЕКСТУР");
            mDashTexDbBadge->ForeColor = MetroEXControls::MetroTheme::TextMuted;
        }

        mDashGameTitle->Text = ToNetString(session.GetGameVersionName())->ToUpperInvariant();
        mDashSourcePath->Text = PathToString(session.GetSourcePath());
        mDashStatFiles->Text = String::Format(L"{0:N0}", totalFiles);
        mDashStatFolders->Text = String::Format(L"{0:N0}", totalFolders);
        mDashStatVfx->Text = String::Format(L"{0:N0}", numVfx);
        mDashStatConfigs->Text = String::Format(L"{0:N0}", numConfigs);
        mDashStatFiles->Invalidate();
        mDashStatFolders->Invalidate();
        mDashStatVfx->Invalidate();
        mDashStatConfigs->Invalidate();

        this->UpdateDashboardResponsiveLayout();
    }

    static void StyleViewportToggle(Button^ btn, bool active, bool enabled) {
        if (!btn) return;
        MetroEXControls::MetroTheme::EnableDarkDisabledButton(btn);
        if (btn->Enabled != enabled) btn->Enabled = enabled;
        if (btn->FlatStyle != FlatStyle::Flat) btn->FlatStyle = FlatStyle::Flat;
        if (btn->FlatAppearance->BorderSize != 1) btn->FlatAppearance->BorderSize = 1;
        Color bg, fg, bdr;
        if (!enabled) {
            bg  = MetroEXControls::MetroTheme::SurfaceDisabled;
            fg  = MetroEXControls::MetroTheme::TextDisabled;
            bdr = MetroEXControls::MetroTheme::BorderDisabled;
        } else if (active) {
            bg  = MetroEXControls::MetroTheme::SurfaceSelected;
            fg  = MetroEXControls::MetroTheme::AccentHover;
            bdr = MetroEXControls::MetroTheme::AccentPrimary;
        } else {
            bg  = MetroEXControls::MetroTheme::SurfaceElevated;
            fg  = MetroEXControls::MetroTheme::TextSecondary;
            bdr = MetroEXControls::MetroTheme::BorderStrong;
        }
        if (btn->BackColor != bg) btn->BackColor = bg;
        if (btn->ForeColor != fg) btn->ForeColor = fg;
        if (btn->FlatAppearance->BorderColor != bdr) btn->FlatAppearance->BorderColor = bdr;
    }

    static void StyleViewportStatusToggle(Button^ btn, bool active, bool enabled) {
        if (!btn) return;
        MetroEXControls::MetroTheme::EnableDarkDisabledButton(btn);
        if (btn->Enabled != enabled) btn->Enabled = enabled;
        if (btn->FlatStyle != FlatStyle::Flat) btn->FlatStyle = FlatStyle::Flat;
        if (btn->FlatAppearance->BorderSize != 1) btn->FlatAppearance->BorderSize = 1;
        Color bg, fg, bdr;
        if (!enabled) {
            bg  = MetroEXControls::MetroTheme::SurfaceDisabled;
            fg  = MetroEXControls::MetroTheme::TextDisabled;
            bdr = MetroEXControls::MetroTheme::BorderDisabled;
        } else if (active) {
            bg  = MetroEXControls::MetroTheme::SurfaceStatusOk;
            fg  = MetroEXControls::MetroTheme::StatusOk;
            bdr = MetroEXControls::MetroTheme::StatusOk;
        } else {
            bg  = MetroEXControls::MetroTheme::SurfaceElevated;
            fg  = MetroEXControls::MetroTheme::TextSecondary;
            bdr = MetroEXControls::MetroTheme::BorderStrong;
        }
        if (btn->BackColor != bg) btn->BackColor = bg;
        if (btn->ForeColor != fg) btn->ForeColor = fg;
        if (btn->FlatAppearance->BorderColor != bdr) btn->FlatAppearance->BorderColor = bdr;
    }

    void MainForm::RecordRecentArchive(String^ path) {
        if (String::IsNullOrEmpty(path)) return;
        CharString entry = NetToCharStr(path);
        StringArray& recents = MEXSettings::Get().ui.recentArchives;

        // Remove any case-insensitive duplicate
        String^ normNew = path->TrimEnd(L'\\', L'/');
        StringArray updated;
        updated.push_back(NetToCharStr(normNew));
        for (const CharString& existing : recents) {
            if (updated.size() >= 5) break;
            String^ cur = ToNetString(existing)->TrimEnd(L'\\', L'/');
            if (!String::Equals(cur, normNew, StringComparison::OrdinalIgnoreCase)) {
                updated.push_back(existing);
            }
        }
        recents = updated;
        MEXSettings::Get().Save();
        this->RefreshRecentArchivesUi();
    }

    void MainForm::RefreshRecentArchivesUi() {
        const StringArray& recents = MEXSettings::Get().ui.recentArchives;

        // 1. Update Welcome startup card Recent Archives section (DPI & UI-scale aware!)
        if (mWelcomeEmptyCard && mWelcomeRecentPanel) {
            mWelcomeRecentPanel->SuspendLayout();
            mWelcomeRecentPanel->Controls->Clear();
            const int count = scast<int>((std::min<size_t>)(recents.size(), 5));
            const int padX = (std::max)(14, mWelcomeRecentPanel->Left);
            const int innerW = (std::max)(340, mWelcomeEmptyCard->ClientSize.Width - padX * 2);
            const int topY = mWelcomeRecentPanel->Top;
            const int hdrH = (std::max)(18, WelcomeSc(20));
            const int itemH = (std::max)(24, WelcomeSc(30));
            const int itemStep = itemH + (std::max)(3, WelcomeSc(4));
            if (count > 0) {
                Label^ lblHdr = gcnew Label();
                lblHdr->Text = MetroEXControls::UiStrings::T(L"RECENT ARCHIVES", L"НЕДАВНИЕ АРХИВЫ");
                lblHdr->Tag = L"section";
                lblHdr->Font = MetroEXControls::MetroTheme::FontSectionHdr;
                lblHdr->ForeColor = MetroEXControls::MetroTheme::TextSecondary;
                lblHdr->Location = Point(0, 0);
                lblHdr->Size = System::Drawing::Size(innerW, hdrH);
                mWelcomeRecentPanel->Controls->Add(lblHdr);

                int y = hdrH + (std::max)(3, WelcomeSc(4));
                for (int i = 0; i < count; ++i) {
                    String^ full = ToNetString(recents[i]);
                    String^ leaf = System::IO::Path::GetFileName(full->TrimEnd(L'\\', L'/'));
                    if (String::IsNullOrEmpty(leaf)) leaf = full;

                    Button^ btn = gcnew Button();
                    btn->Name = String::Format(L"btnRecentArchive_{0}", i);
                    btn->Text = String::Format(L"\u25B8  {0}   \u2014   {1}", leaf, full);
                    btn->Tag = full;
                    btn->Location = Point(0, y);
                    btn->Size = System::Drawing::Size(innerW, itemH);
                    btn->FlatStyle = FlatStyle::Flat;
                    btn->FlatAppearance->BorderSize = 1;
                    btn->FlatAppearance->BorderColor = MetroEXControls::MetroTheme::BorderSubtle;
                    btn->FlatAppearance->MouseOverBackColor = MetroEXControls::MetroTheme::SurfaceHover;
                    btn->FlatAppearance->MouseDownBackColor = MetroEXControls::MetroTheme::SurfaceSelected;
                    btn->BackColor = MetroEXControls::MetroTheme::SurfaceBase;
                    btn->ForeColor = MetroEXControls::MetroTheme::TextPrimary;
                    btn->Font = MetroEXControls::MetroTheme::FontUi;
                    btn->TextAlign = ContentAlignment::MiddleLeft;
                    btn->Padding = System::Windows::Forms::Padding(8, 0, 8, 0);
                    btn->AutoEllipsis = true;
                    btn->UseMnemonic = false;
                    btn->Cursor = Cursors::Hand;
                    btn->Click += gcnew EventHandler(this, &MainForm::OnRecentArchiveClicked);
                    mWelcomeRecentPanel->Controls->Add(btn);
                    y += itemStep;
                }
                mWelcomeRecentPanel->Size = System::Drawing::Size(innerW, y);
                mWelcomeRecentPanel->Visible = true;
                mWelcomeEmptyCard->Height = topY + y + padX;
            } else {
                mWelcomeRecentPanel->Visible = false;
                mWelcomeEmptyCard->Height = topY + (std::max)(8, WelcomeSc(12));
            }
            mWelcomeRecentPanel->ResumeLayout();
            if (mWelcomeEmptyCard->Parent != nullptr) {
                mWelcomeEmptyCard->Parent->PerformLayout();
            }
            if (mWelcomePanel != nullptr) {
                mWelcomePanel->PerformLayout();
            }
        }

        // 2. Update Open toolbar split-button dropdown with Recent items
        if (this->toolBtnFileOpen && this->toolBtnFileOpen->DropDownItems) {
            auto items = this->toolBtnFileOpen->DropDownItems;
            for (int i = items->Count - 1; i >= 0; --i) {
                ToolStripItem^ it = items[i];
                if (it->Name != nullptr && it->Name->StartsWith(L"recentArchiveItem_")) {
                    items->RemoveAt(i);
                }
            }
            const int count = scast<int>((std::min<size_t>)(recents.size(), 5));
            if (count > 0) {
                ToolStripSeparator^ sep = gcnew ToolStripSeparator();
                sep->Name = L"recentArchiveItem_sep";
                items->Add(sep);
                for (int i = 0; i < count; ++i) {
                    String^ full = ToNetString(recents[i]);
                    String^ leaf = System::IO::Path::GetFileName(full->TrimEnd(L'\\', L'/'));
                    if (String::IsNullOrEmpty(leaf)) leaf = full;
                    ToolStripMenuItem^ mi = gcnew ToolStripMenuItem();
                    mi->Name = String::Format(L"recentArchiveItem_{0}", i);
                    mi->Text = String::Format(L"Recent: {0}", leaf);
                    mi->ToolTipText = full;
                    mi->Tag = full;
                    mi->Click += gcnew EventHandler(this, &MainForm::OnRecentArchiveClicked);
                    items->Add(mi);
                }
            }
        }
    }

    void MainForm::OnRecentArchiveClicked(System::Object^ sender, System::EventArgs^) {
        String^ path = nullptr;
        if (Button^ b = dynamic_cast<Button^>(sender)) {
            path = dynamic_cast<String^>(b->Tag);
        } else if (ToolStripItem^ ti = dynamic_cast<ToolStripItem^>(sender)) {
            path = dynamic_cast<String^>(ti->Tag);
        }
        if (String::IsNullOrEmpty(path)) return;
        if (path->EndsWith(L".vfx", StringComparison::OrdinalIgnoreCase)) {
            this->OpenSingleVfxPath(path);
        } else {
            this->OpenGameFolderPath(path);
        }
    }

    void MainForm::UpdateExplorerExportFilteredButtonUi() {
        if (!mBtnExplorerExportFiltered) return;
        const size_t cnt = mFilteredFiles ? mFilteredFiles->size() : 0u;
        mBtnExplorerExportFiltered->Visible = (cnt > 0u);
        if (cnt > 0u) {
            mBtnExplorerExportFiltered->Text = String::Format(
                MetroEXControls::UiStrings::T(L"All ({0})", L"Все ({0})"),
                scast<int>(cnt));
            StyleViewportIconButton(mBtnExplorerExportFiltered, MetroEXControls::MetroIconKind::ExportFiltered,
                                    MetroEXControls::MetroTheme::TextPrimary, 74, false);
            if (mToolTip) {
                mToolTip->SetToolTip(mBtnExplorerExportFiltered, String::Format(
                    MetroEXControls::UiStrings::T(
                        L"Batch-export ALL {0} files matching the current search/type filter.\n(To export only ONE selected model, right-click it in the list -> Save as FBX/OBJ.)",
                        L"Пакетный экспорт ВСЕХ {0} файлов из текущего фильтра поиска/типа.\n(Чтобы выгрузить только ОДНУ выбранную модель — ПКМ по ней в списке -> «Сохранить как FBX/OBJ...».)"),
                    scast<int>(cnt)));
            }
        }
    }

    void MainForm::btnExplorerExportFiltered_Click(System::Object^, System::EventArgs^) {
        if (!mFilteredFiles || mFilteredFiles->empty()) return;
        const size_t totalFiltered = mFilteredFiles->size();
        if (totalFiltered > 1u) {
            String^ selName = String::Empty;
            if (mSelectedFileHandle != kInvalidHandle) {
                selName = ToNetString(MetroFileSystem::Get().GetName(mSelectedFileHandle));
            }
            String^ msg = String::IsNullOrEmpty(selName)
                ? String::Format(
                    MetroEXControls::UiStrings::T(
                        L"This button exports ALL {0} files matching the current search/type filter (not a single file).\n\nDo you really want to batch-export all {0} files?",
                        L"Эта кнопка экспортирует ВСЕ {0} файлов из текущего фильтра поиска/типа (а не один выбранный файл).\n\nДействительно запустить пакетный экспорт всех {0} файлов?"),
                    scast<int>(totalFiltered))
                : String::Format(
                    MetroEXControls::UiStrings::T(
                        L"This button exports ALL {0} files matching the current search/type filter!\n\nIf you only want to export the selected file ({1}), click 'No' and right-click it in the Explorer list -> 'Save as FBX / OBJ...'.\n\nContinue batch-exporting all {0} files?",
                        L"Эта кнопка запустит пакетный экспорт ВСЕХ {0} файлов из текущего фильтра поиска/типа!\n\nЕсли вам нужна только выбранная модель ({1}) — нажмите «Нет», затем кликните по ней правой кнопкой мыши в списке -> «Сохранить как FBX / OBJ...».\n\nПродолжить экспорт всех {0} файлов?"),
                    scast<int>(totalFiltered), selName);
            String^ cap = MetroEXControls::UiStrings::T(
                L"Confirm Batch Search Export",
                L"Подтверждение пакетного экспорта поиска");
            const System::Windows::Forms::DialogResult dr = MessageBox::Show(
                this, msg, cap,
                MessageBoxButtons::YesNo,
                MessageBoxIcon::Warning,
                MessageBoxDefaultButton::Button2);
            if (dr != System::Windows::Forms::DialogResult::Yes) {
                return;
            }
        }
        fs::path folderPath = ChooseFolderSafe(this, "Choose output directory for filtered files...");
        if (folderPath.empty()) return;
        if (!this->EnsureExtractionOptions()) return;

        mex::ExtractionOptions opts = *mExtractionCtx;
        opts.batch = true;
        opts.raw = false;
        if (mRenderPanel && mRenderPanel->GetTextureMipPolicy()) {
            opts.txMipPolicy = *mRenderPanel->GetTextureMipPolicy();
        }
        this->PopulateViewportAttachmentSnapshot(opts);
        MyArray<MyHandle> filesCopy = *mFilteredFiles;
        if (!this->ConfirmHugeEmbeddedFbxOrSwitch(opts, filesCopy, true)) {
            return;
        }

        String^ title = MetroEXControls::UiStrings::T(L"EXPORT FILTERED RESULTS", L"ЭКСПОРТ РЕЗУЛЬТАТОВ ПОИСКА");
        String^ route = String::Format(L"{0} items  ->  {1}", scast<int>(filesCopy.size()), PathToString(folderPath));
        this->RunExportInTerminal(title, route, folderPath,
            MakeFileListExportJob(std::move(filesCopy), opts, folderPath));
    }

    int MainForm::ExportFilteredFilesHeadless(String^ dstFolder, bool raw) {
        if (!mFilteredFiles || mFilteredFiles->empty() || String::IsNullOrEmpty(dstFolder)) return 0;
        mex::ExtractionOptions opts = mex::ExtractionOptions::FromSettings(MEXSettings::Get());
        opts.batch = true;
        opts.raw = raw;
        mex::ExtractionResult res = mex::ExtractionService::ExtractFileList(*mFilteredFiles, opts, StringToPath(dstFolder), nullptr);
        return scast<int>(res.filesProcessed);
    }

    void MainForm::UpdateCameraHudLabel() {
        if (!mRenderPanel || !mLblVpCameraInfo) return;
        const bool isOrtho = mRenderPanel->GetProjectionOrtho();
        const float dist = mRenderPanel->GetCameraDistance();
        const float yaw = mRenderPanel->GetCameraYaw();
        const float pitch = mRenderPanel->GetCameraPitch();
        String^ nextText = String::Format(
            System::Globalization::CultureInfo::InvariantCulture,
            L"{0} | Dist {1:F2}m | Yaw {2:F1}\u00B0 | Pitch {3:F1}\u00B0",
            isOrtho ? L"Ortho" : L"Persp", dist, yaw, pitch);
        if (!String::Equals(mLblVpCameraInfo->Text, nextText, StringComparison::Ordinal)) {
            mLblVpCameraInfo->Text = nextText;
        }
    }

    void MainForm::UpdateViewportHud() {
        if (!mRenderPanel) return;

        const bool isOrtho = mRenderPanel->GetProjectionOrtho();
        this->UpdateCameraHudLabel();

        MetroModel* mdl = mRenderPanel->GetModel();
        const bool hasModel = (mdl != nullptr);
        const bool hasSkeleton = (hasModel && mdl->IsAnimated());

        if (mBtnVpFace && mBtnVpFace->Enabled != hasModel) {
            mBtnVpFace->Enabled = hasModel;
        }
        if (mCmbVpFacePreset && mCmbVpFacePreset->Enabled != hasModel) {
            mCmbVpFacePreset->Enabled = hasModel;
        }
        StyleViewportToggle(mBtnVpFaceBox, mRenderPanel->GetShowFaceBounds() && hasModel, hasModel);

        const float stepDeg = mRenderPanel->GetAngleStepDeg();
        StyleViewportToggle(mBtnStep01, std::fabs(stepDeg - 0.1f)  < 0.05f, true);
        StyleViewportToggle(mBtnStep1,  std::fabs(stepDeg - 1.0f)  < 0.25f, true);
        StyleViewportToggle(mBtnStep5,  std::fabs(stepDeg - 5.0f)  < 1.0f,  true);
        StyleViewportToggle(mBtnStep15, std::fabs(stepDeg - 15.0f) < 2.0f,  true);

        if (mBtnYawMinus   && mBtnYawMinus->Enabled   != hasModel) mBtnYawMinus->Enabled   = hasModel;
        if (mBtnYawPlus    && mBtnYawPlus->Enabled    != hasModel) mBtnYawPlus->Enabled    = hasModel;
        if (mBtnPitchPlus  && mBtnPitchPlus->Enabled  != hasModel) mBtnPitchPlus->Enabled  = hasModel;
        if (mBtnPitchMinus && mBtnPitchMinus->Enabled != hasModel) mBtnPitchMinus->Enabled = hasModel;
        if (mBtnPitchZero  && mBtnPitchZero->Enabled  != hasModel) mBtnPitchZero->Enabled  = hasModel;

        // 1. Camera dropdown + Projection state
        if (mMiCamPersp) mMiCamPersp->Checked = !isOrtho;
        if (mMiCamOrtho) mMiCamOrtho->Checked = isOrtho;
        if (mBtnVpCameraMenu) {
            String^ camTxt = isOrtho
                ? MetroEXControls::UiStrings::T(L"Camera: Ortho \u25BE", L"\u041a\u0430\u043c\u0435\u0440\u0430: \u041e\u0440\u0442\u043e \u25BE")
                : MetroEXControls::UiStrings::T(L"Camera \u25BE", L"\u041a\u0430\u043c\u0435\u0440\u0430 \u25BE");
            if (!String::Equals(mBtnVpCameraMenu->Text, camTxt, StringComparison::Ordinal)) {
                mBtnVpCameraMenu->Text = camTxt;
            }
            StyleViewportToggle(mBtnVpCameraMenu, isOrtho && hasModel, hasModel);
            Color camTint = !hasModel ? MetroEXControls::MetroTheme::TextDisabled
                : (isOrtho ? MetroEXControls::MetroTheme::AccentHover : MetroEXControls::MetroTheme::TextPrimary);
            if (!isOrtho && hasModel) mBtnVpCameraMenu->ForeColor = MetroEXControls::MetroTheme::TextPrimary;
            StyleViewportIconButton(mBtnVpCameraMenu, MetroEXControls::MetroIconKind::Camera, camTint, 84);
        }

        // 2. Shading dropdown + FX / A2C / MSAA quick toggles
        {
            static const wchar_t* kShadingLabelsEn[5] = { L"PBR \u25BE", L"Unlit \u25BE", L"Normals \u25BE", L"Clay \u25BE", L"UV Grid \u25BE" };
            static const wchar_t* kShadingLabelsRu[5] = { L"PBR \u25BE", L"\u0411\u0435\u0437 \u0441\u0432\u0435\u0442\u0430 \u25BE", L"\u041d\u043e\u0440\u043c\u0430\u043b\u0438 \u25BE", L"\u0413\u043b\u0438\u043d\u0430 \u25BE", L"UV \u25BE" };
            int sm = mRenderPanel->GetShadingMode();
            if (sm < 0 || sm > 4) sm = 0;
            const bool fxOn = mRenderPanel->GetEnableFxShaders();
            const bool glowOn = mRenderPanel->GetEnableEmissiveGlow();
            const bool a2cOn = mRenderPanel->GetEnableAlphaToCoverage();
            const int curMsaa = mRenderPanel->GetMsaaSampleCount();
            const int maxMsaa = mRenderPanel->GetMaxSupportedMsaaSamples();
            if (mMiShadePbr)          mMiShadePbr->Checked          = (sm == 0);
            if (mMiShadeUnlit)        mMiShadeUnlit->Checked        = (sm == 1);
            if (mMiShadeNormals)      mMiShadeNormals->Checked      = (sm == 2);
            if (mMiShadeClay)         mMiShadeClay->Checked         = (sm == 3);
            if (mMiShadeUv)           mMiShadeUv->Checked           = (sm == 4);
            if (mMiShadeFxShaders)    mMiShadeFxShaders->Checked    = fxOn;
            if (mMiShadeEmissiveGlow) mMiShadeEmissiveGlow->Checked = glowOn;
            if (mMiShadeAlphaA2C)     mMiShadeAlphaA2C->Checked     = a2cOn;
            if (mMiShadeAaOff)        mMiShadeAaOff->Checked        = (curMsaa <= 1);
            if (mMiShadeAa2x)       { mMiShadeAa2x->Checked = (curMsaa == 2); mMiShadeAa2x->Enabled = (maxMsaa >= 2); }
            if (mMiShadeAa4x)       { mMiShadeAa4x->Checked = (curMsaa == 4); mMiShadeAa4x->Enabled = (maxMsaa >= 4); }
            if (mMiShadeAa8x)       { mMiShadeAa8x->Checked = (curMsaa >= 8); mMiShadeAa8x->Enabled = (maxMsaa >= 8); }
            if (mMiShadeAlphaFxPanel) mMiShadeAlphaFxPanel->Checked = (mViewportAlphaFxBar != nullptr && mViewportAlphaFxBar->Visible);
            if (mBtnVpShadingMenu) {
                String^ smTxt = gcnew String(MetroEXControls::UiStrings::IsRussian ? kShadingLabelsRu[sm] : kShadingLabelsEn[sm]);
                if (!String::Equals(mBtnVpShadingMenu->Text, smTxt, StringComparison::Ordinal)) {
                    mBtnVpShadingMenu->Text = smTxt;
                }
                const bool shadingCustom = (sm != 0) || !fxOn;
                StyleViewportToggle(mBtnVpShadingMenu, shadingCustom && hasModel, hasModel);
                Color smTint = !hasModel ? MetroEXControls::MetroTheme::TextDisabled
                    : (shadingCustom ? MetroEXControls::MetroTheme::AccentHover : MetroEXControls::MetroTheme::TextPrimary);
                if (!shadingCustom && hasModel) mBtnVpShadingMenu->ForeColor = MetroEXControls::MetroTheme::TextPrimary;
                StyleViewportIconButton(mBtnVpShadingMenu, MetroEXControls::MetroIconKind::Shading, smTint, 72);
            }
        }

        // 3. Overlays multi-toggle dropdown + live active badge count
        {
            const bool showGrid = mRenderPanel->GetShowGrid();
            const bool showWf   = mRenderPanel->GetShowWireframe();
            const bool showCol  = mRenderPanel->GetShowCollision();
            const bool showBn   = mRenderPanel->GetShowBones() && hasSkeleton;
            const bool showNm   = mRenderPanel->GetShowBoneNames() && hasSkeleton;
            if (mMiOvGrid)      mMiOvGrid->Checked      = showGrid;
            if (mMiOvWireframe) mMiOvWireframe->Checked = showWf;
            if (mMiOvCollision) mMiOvCollision->Checked = showCol;
            if (mMiOvBones)     { mMiOvBones->Enabled = hasSkeleton;     mMiOvBones->Checked = showBn; }
            if (mMiOvBoneNames) { mMiOvBoneNames->Enabled = hasSkeleton; mMiOvBoneNames->Checked = showNm; }

            const int ovCount = (showGrid ? 1 : 0) + (showWf ? 1 : 0) + (showCol ? 1 : 0) + (showBn ? 1 : 0) + (showNm ? 1 : 0);
            if (mBtnVpOverlaysMenu) {
                String^ ovTxt = (ovCount > 0)
                    ? String::Format(MetroEXControls::UiStrings::T(L"Overlays ({0}) \u25BE", L"\u041e\u0432\u0435\u0440\u043b\u0435\u0438 ({0}) \u25BE"), ovCount)
                    : MetroEXControls::UiStrings::T(L"Overlays \u25BE", L"\u041e\u0432\u0435\u0440\u043b\u0435\u0438 \u25BE");
                if (!String::Equals(mBtnVpOverlaysMenu->Text, ovTxt, StringComparison::Ordinal)) {
                    mBtnVpOverlaysMenu->Text = ovTxt;
                }
                const bool ovAccent = (showWf || showCol || showBn || showNm);
                StyleViewportToggle(mBtnVpOverlaysMenu, ovAccent, true);
                if (!ovAccent) mBtnVpOverlaysMenu->ForeColor = MetroEXControls::MetroTheme::TextPrimary;
                Color ovTint = ovAccent ? MetroEXControls::MetroTheme::AccentHover : MetroEXControls::MetroTheme::TextPrimary;
                StyleViewportIconButton(mBtnVpOverlaysMenu, MetroEXControls::MetroIconKind::Overlays, ovTint, 96);
            }
        }

        // 4. Rig / Root Motion dropdown (Option A: XForm always clickable on animated models)
        {
            const int rootMode = mRenderPanel->GetRootMotionMode();
            const bool hasXf = hasSkeleton && mRenderPanel->HasCurrentMotionXForm();
            const bool isRaw = (rootMode == scast<int>(RootMotionMode::RawInPlace));
            const bool isLockFull = (rootMode == scast<int>(RootMotionMode::LockPosAndTilt));
            const bool isLockPos = (rootMode == scast<int>(RootMotionMode::LockPosOnly));
            const bool isXf = (rootMode == scast<int>(RootMotionMode::ApplyXForm));

            if (mMiRigRaw)      { mMiRigRaw->Enabled = hasSkeleton;      mMiRigRaw->Checked = isRaw; }
            if (mMiRigLockFull) { mMiRigLockFull->Enabled = hasSkeleton; mMiRigLockFull->Checked = isLockFull; }
            if (mMiRigLockPos)  { mMiRigLockPos->Enabled = hasSkeleton;  mMiRigLockPos->Checked = isLockPos; }
            if (mMiRigXForm) {
                mMiRigXForm->Enabled = hasSkeleton;
                mMiRigXForm->Checked = isXf;
                mMiRigXForm->Text = hasXf
                    ? MetroEXControls::UiStrings::T(L"Root Motion (XForm)", L"\u0414\u0432\u0438\u0436\u0435\u043d\u0438\u0435 \u043a\u043e\u0440\u043d\u044f (XForm)")
                    : MetroEXControls::UiStrings::T(L"Root Motion (XForm \u2014 no curve on clip)", L"\u0414\u0432\u0438\u0436\u0435\u043d\u0438\u0435 \u043a\u043e\u0440\u043d\u044f (XForm \u2014 \u043d\u0435\u0442 \u043a\u0440\u0438\u0432\u043e\u0439)");
            }
            if (mBtnVpRigMenu) {
                String^ rigTxt = MetroEXControls::UiStrings::T(L"Rig \u25BE", L"\u0420\u0438\u0433 \u25BE");
                if (hasSkeleton && isLockFull) {
                    rigTxt = MetroEXControls::UiStrings::T(L"Rig: Lock \u25BE", L"\u0420\u0438\u0433: \u0424\u0438\u043a\u0441 \u25BE");
                } else if (hasSkeleton && isLockPos) {
                    rigTxt = MetroEXControls::UiStrings::T(L"Rig: Pos \u25BE", L"\u0420\u0438\u0433: \u041f\u043e\u0437. \u25BE");
                } else if (hasSkeleton && isXf) {
                    rigTxt = MetroEXControls::UiStrings::T(L"Rig: XForm \u25BE", L"\u0420\u0438\u0433: XForm \u25BE");
                }
                if (!String::Equals(mBtnVpRigMenu->Text, rigTxt, StringComparison::Ordinal)) {
                    mBtnVpRigMenu->Text = rigTxt;
                }
                const bool rigActive = hasSkeleton && !isRaw;
                StyleViewportToggle(mBtnVpRigMenu, rigActive, hasSkeleton);
                if (!rigActive && hasSkeleton) mBtnVpRigMenu->ForeColor = MetroEXControls::MetroTheme::TextPrimary;
                Color rigTint = !hasSkeleton ? MetroEXControls::MetroTheme::TextDisabled
                    : (rigActive ? MetroEXControls::MetroTheme::AccentHover : MetroEXControls::MetroTheme::TextPrimary);
                StyleViewportIconButton(mBtnVpRigMenu, MetroEXControls::MetroIconKind::Rig, rigTint, 68);
                if (mToolTip) {
                    String^ rigTip = !hasSkeleton
                        ? MetroEXControls::UiStrings::T(
                            L"Rig / Root Motion (Disabled on static models)\nThis model has no skeleton. Open any animated .model with bones to switch Free / Lock Root / XForm root motion.",
                            L"Риг / Движение корня (недоступно для статики)\nУ этой модели нет скелета. Откройте анимированную .model с костями для выбора фиксации или XForm-движения корня.")
                        : MetroEXControls::UiStrings::T(
                            L"Choose root-motion behavior: Free, Lock Root (Pos+Tilt / Pos Only), or XForm world motion",
                            L"Поведение корня скелета: Свободно, Фиксация корня или Движение корня (XForm)");
                    if (!String::Equals(mToolTip->GetToolTip(mBtnVpRigMenu), rigTip, StringComparison::Ordinal)) {
                        mToolTip->SetToolTip(mBtnVpRigMenu, rigTip);
                    }
                }
            }
        }

        // 5. Attach / Auto-HUD / Props status pills
        if (mBtnVpAttach) {
            const bool hasAtt = mRenderPanel->HasAttachedModel();
            String^ attTxt = hasAtt
                ? MetroEXControls::UiStrings::T(L"Attached", L"\u0410\u0442\u0442\u0430\u0447 \u2713")
                : MetroEXControls::UiStrings::T(L"Attach", L"\u0410\u0442\u0442\u0430\u0447");
            if (!String::Equals(mBtnVpAttach->Text, attTxt, StringComparison::Ordinal)) {
                mBtnVpAttach->Text = attTxt;
            }
            StyleViewportStatusToggle(mBtnVpAttach, hasAtt, hasModel);
            if (!hasAtt && hasModel && mBtnVpAttach->ForeColor != MetroEXControls::MetroTheme::TextPrimary) {
                mBtnVpAttach->ForeColor = MetroEXControls::MetroTheme::TextPrimary;
            }
            Color attTint = !hasModel ? MetroEXControls::MetroTheme::TextDisabled
                : (hasAtt ? MetroEXControls::MetroTheme::StatusOk : MetroEXControls::MetroTheme::TextPrimary);
            StyleViewportIconButton(mBtnVpAttach, MetroEXControls::MetroIconKind::Attach, attTint, 72);
            if (mToolTip) {
                String^ tip = MetroEXControls::UiStrings::T(
                    L"Attach a secondary .model (HUD Co-Animated Sync, Locator, Aux Bone, or Bone)",
                    L"Прикрепить вторую .model (синхронизация HUD, локатор, Aux-кость или кость)");
                if (hasAtt) {
                    String^ attPath = mRenderPanel->GetAttachedModelPath();
                    String^ attTgt  = mRenderPanel->GetAttachedTargetLabel();
                    String^ attMot  = mRenderPanel->GetAttachedMotionName();
                    if (!String::IsNullOrEmpty(attMot)) {
                        tip = String::Format(
                            MetroEXControls::UiStrings::T(
                                L"Attached: {0}\nTarget: {1}\nSynced Anim: {2}",
                                L"Прикреплено: {0}\nТочка: {1}\nСинхр. аним.: {2}"),
                            attPath, attTgt, attMot);
                    } else {
                        tip = String::Format(
                            MetroEXControls::UiStrings::T(
                                L"Attached: {0}\nTarget: {1}",
                                L"Прикреплено: {0}\nТочка: {1}"),
                            attPath, attTgt);
                    }
                }
                if (!String::Equals(mToolTip->GetToolTip(mBtnVpAttach), tip, StringComparison::Ordinal)) {
                    mToolTip->SetToolTip(mBtnVpAttach, tip);
                }
            }
        }
        if (mBtnVpAutoAttach) {
            String^ pathLow = mSelectedFilePath ? mSelectedFilePath->ToLowerInvariant()->Replace(L'/', L'\\') : String::Empty;
            const bool isHudPairable = hasSkeleton &&
                (pathLow->Contains(L"\\hud\\hand\\") ||
                 (pathLow->Contains(L"\\hud\\weapon\\") && !pathLow->Contains(L"\\hud\\weapon\\att\\")));
            const bool ahActive = mAutoAttachHud && isHudPairable;
            StyleViewportStatusToggle(mBtnVpAutoAttach, ahActive, isHudPairable);
            Color ahTint = !isHudPairable ? MetroEXControls::MetroTheme::TextDisabled
                : (ahActive ? MetroEXControls::MetroTheme::StatusOk : MetroEXControls::MetroTheme::TextSecondary);
            StyleViewportIconButton(mBtnVpAutoAttach, MetroEXControls::MetroIconKind::AutoHud, ahTint, 84);
            if (mModelInfoPanel) {
                mModelInfoPanel->AutoHudVisible = false;
                mModelInfoPanel->AutoHudEnabled = mAutoAttachHud;
            }
            if (mToolTip) {
                String^ tip = !isHudPairable
                    ? MetroEXControls::UiStrings::T(
                        L"Auto-HUD (Inactive on this model)\nOnly enabled on 1st-person HUD hands (meshes\\dynamic\\hud\\hand\\*) and HUD weapons (meshes\\dynamic\\hud\\weapon\\*) to auto-pair hands & weapon animations.",
                        L"Авто-HUD (недоступно для этой модели)\nВключается только на моделях рук от 1-го лица (meshes\\dynamic\\hud\\hand\\*) и HUD-оружия (meshes\\dynamic\\hud\\weapon\\*) для автоподхвата пары и синхронизации анимаций.")
                    : (mAutoAttachHud
                        ? MetroEXControls::UiStrings::T(
                            L"Auto-HUD: ON — automatically attaches & syncs matching HUD weapon/hands when selecting weapon animations. Click to turn OFF.",
                            L"Авто-HUD: ВКЛ — автоматически подхватывает и синхронизирует HUD-оружие/руки при выборе анимации. Нажмите, чтобы выключить.")
                        : MetroEXControls::UiStrings::T(
                            L"Auto-HUD: OFF — click to automatically pair & sync matching HUD weapon/hands for the active animation.",
                            L"Авто-HUD: ВЫКЛ — нажмите, чтобы включить автоподхват HUD-оружия/рук для текущей анимации."));
                if (!String::Equals(mToolTip->GetToolTip(mBtnVpAutoAttach), tip, StringComparison::Ordinal)) {
                    mToolTip->SetToolTip(mBtnVpAutoAttach, tip);
                }
            }
        }
        if (mBtnVpHudProps) {
            String^ pathLow = mSelectedFilePath ? mSelectedFilePath->ToLowerInvariant()->Replace(L'/', L'\\') : String::Empty;
            const bool isHudHands = hasSkeleton && pathLow->Contains(L"\\hud\\hand\\");
            const bool isAnomaly = mRenderPanel && mRenderPanel->IsAnomalyModel();
            const bool canUseProps = isHudHands || isAnomaly;
            const bool hpActive = mEnableHudGadgetProps && canUseProps;
            StyleViewportStatusToggle(mBtnVpHudProps, hpActive, canUseProps);
            Color hpTint = !canUseProps ? MetroEXControls::MetroTheme::TextDisabled
                : (hpActive ? MetroEXControls::MetroTheme::StatusOk : MetroEXControls::MetroTheme::TextSecondary);
            StyleViewportIconButton(mBtnVpHudProps, MetroEXControls::MetroIconKind::HudProps, hpTint, 70);
            if (mToolTip) {
                String^ tip = isAnomaly
                    ? (mEnableHudGadgetProps
                        ? MetroEXControls::UiStrings::T(
                            L"Anomaly FX: ON — rendering official Electric Ball Anomaly particle sprites & arcs. Click to turn OFF.",
                            L"Эффект аномалии: ВКЛ — отображаются официальные спрайты и разряды шаровой молнии. Нажмите, чтобы выключить.")
                        : MetroEXControls::UiStrings::T(
                            L"Anomaly FX: OFF — particle FX hidden (showing raw anchor only). Click to turn ON.",
                            L"Эффект аномалии: ВЫКЛ — спрайты частиц скрыты. Нажмите, чтобы включить."))
                    : (!isHudHands
                        ? MetroEXControls::UiStrings::T(
                            L"Props / FX (Inactive on this model)\nOnly enabled on HUD hands (e.g. basic_suit.model — gasmask, lighter+flame, NVG, watch, grenade, knife) or electric ball anomaly (anomaly.model).",
                            L"Предметы / FX (недоступно для этой модели)\nВключается только на HUD-руках (например, basic_suit.model — маска, зажигалка+огонь, ПНВ, часы, граната, нож) и на аномалии (anomaly.model).")
                        : (mEnableHudGadgetProps
                            ? MetroEXControls::UiStrings::T(
                                L"Props: ON — auto-shows interacted objects (worn gasmask, lighter+flame, NVG, watch, grenade, knife). Click to turn OFF.",
                                L"Предметы: ВКЛ — автоматически показывает предметы взаимодействия (маску, зажигалку+огонь, ПНВ, часы, гранату, нож). Нажмите, чтобы выключить.")
                            : MetroEXControls::UiStrings::T(
                                L"Props: OFF — interactive HUD gadgets hidden. Click to turn ON.",
                                L"Предметы: ВЫКЛ — интерактивные HUD-предметы скрыты. Нажмите, чтобы включить.")));
                if (!String::Equals(mToolTip->GetToolTip(mBtnVpHudProps), tip, StringComparison::Ordinal)) {
                    mToolTip->SetToolTip(mBtnVpHudProps, tip);
                }
            }
        }

        // 6a. Right-aligned collapsible Alpha / FX / AA Studio bar toggle & live strip sync
        {
            const bool afxOpen = (mViewportAlphaFxBar != nullptr && mViewportAlphaFxBar->Visible);
            const bool fxOn = mRenderPanel->GetEnableFxShaders();
            const int alphaMode = mRenderPanel->GetAlphaOverrideMode();
            const int cutPct = scast<int>(std::round(mRenderPanel->GetAlphaCutoff() * 100.0f));
            const int opPct  = scast<int>(std::round(mRenderPanel->GetAlphaOpacityScale() * 100.0f));
            const int smPct  = scast<int>(std::round(mRenderPanel->GetAlphaEdgeSoftness() * 100.0f));
            const int angPct = scast<int>(std::round(mRenderPanel->GetAlphaAngleFade() * 100.0f));
            const bool a2cOn = mRenderPanel->GetEnableAlphaToCoverage();
            const int curMsaa = mRenderPanel->GetMsaaSampleCount();
            const bool customAlphaFx = (!fxOn) || (alphaMode != 0) || (opPct != 100) || (angPct != 0);

            if (mBtnVpAlphaFxToggle) {
                String^ afxTxt = afxOpen
                    ? MetroEXControls::UiStrings::T(L"Alpha / FX \u25B4", L"\u0410\u043b\u044c\u0444\u0430 / FX \u25B4")
                    : MetroEXControls::UiStrings::T(L"Alpha / FX \u25BE", L"\u0410\u043b\u044c\u0444\u0430 / FX \u25BE");
                if (!String::Equals(mBtnVpAlphaFxToggle->Text, afxTxt, StringComparison::Ordinal)) {
                    mBtnVpAlphaFxToggle->Text = afxTxt;
                }
                const bool btnHighlight = afxOpen || customAlphaFx;
                StyleViewportToggle(mBtnVpAlphaFxToggle, btnHighlight, true);
                if (!btnHighlight) mBtnVpAlphaFxToggle->ForeColor = MetroEXControls::MetroTheme::TextPrimary;
                Color afxTint = btnHighlight ? MetroEXControls::MetroTheme::AccentHover : MetroEXControls::MetroTheme::TextPrimary;
                StyleViewportIconButton(mBtnVpAlphaFxToggle, MetroEXControls::MetroIconKind::Alpha, afxTint, 96);
            }

            mUpdatingVpHud = true;
            if (mBtnVpFxToggle) {
                String^ fxTxt = fxOn
                    ? MetroEXControls::UiStrings::T(L"FX: ON", L"FX: \u0412\u041a\u041b")
                    : MetroEXControls::UiStrings::T(L"FX: OFF", L"FX: \u0412\u042b\u041a\u041b");
                if (!String::Equals(mBtnVpFxToggle->Text, fxTxt, StringComparison::Ordinal)) {
                    mBtnVpFxToggle->Text = fxTxt;
                }
                StyleViewportStatusToggle(mBtnVpFxToggle, fxOn, true);
                Color fxTint = fxOn ? MetroEXControls::MetroTheme::StatusOk : MetroEXControls::MetroTheme::TextSecondary;
                StyleViewportIconButton(mBtnVpFxToggle, MetroEXControls::MetroIconKind::FxFlame, fxTint, 74);
            }
            if (mCmbVpAlphaMode && mCmbVpAlphaMode->Items->Count > alphaMode && mCmbVpAlphaMode->SelectedIndex != alphaMode) {
                mCmbVpAlphaMode->SelectedIndex = alphaMode;
            }
            if (mTrkVpAlphaCut && !mTrkVpAlphaCut->IsDragging) {
                mTrkVpAlphaCut->SetValueSilently(cutPct);
            }
            if (mLblVpAlphaCut) {
                String^ s = String::Format(MetroEXControls::UiStrings::T(L"Cut {0}%", L"\u041f\u043e\u0440\u043e\u0433 {0}%"), cutPct);
                if (!String::Equals(mLblVpAlphaCut->Text, s, StringComparison::Ordinal)) mLblVpAlphaCut->Text = s;
            }
            if (mTrkVpAlphaOp && !mTrkVpAlphaOp->IsDragging) {
                mTrkVpAlphaOp->SetValueSilently(opPct);
            }
            if (mLblVpAlphaOp) {
                String^ s = String::Format(MetroEXControls::UiStrings::T(L"Opac {0}%", L"\u041f\u0440\u043e\u0437\u0440 {0}%"), opPct);
                if (!String::Equals(mLblVpAlphaOp->Text, s, StringComparison::Ordinal)) mLblVpAlphaOp->Text = s;
            }
            if (mTrkVpAlphaSmooth && !mTrkVpAlphaSmooth->IsDragging) {
                mTrkVpAlphaSmooth->SetValueSilently(smPct);
            }
            if (mLblVpAlphaSmooth) {
                String^ s = String::Format(
                    System::Globalization::CultureInfo::InvariantCulture,
                    MetroEXControls::UiStrings::T(L"Edge {0:F1}", L"\u041a\u0440\u0430\u0439 {0:F1}"),
                    scast<float>(smPct) / 100.0f);
                if (!String::Equals(mLblVpAlphaSmooth->Text, s, StringComparison::Ordinal)) mLblVpAlphaSmooth->Text = s;
            }
            if (mTrkVpAlphaAngle && !mTrkVpAlphaAngle->IsDragging) {
                mTrkVpAlphaAngle->SetValueSilently(angPct);
            }
            if (mLblVpAlphaAngle) {
                String^ s = String::Format(MetroEXControls::UiStrings::T(L"Ang {0}%", L"\u0423\u0433\u043e\u043b {0}%"), angPct);
                if (!String::Equals(mLblVpAlphaAngle->Text, s, StringComparison::Ordinal)) mLblVpAlphaAngle->Text = s;
            }
            if (mBtnVpA2CToggle) {
                const bool a2cEffective = a2cOn && (curMsaa > 1);
                StyleViewportStatusToggle(mBtnVpA2CToggle, a2cEffective, true);
                if (!a2cEffective) mBtnVpA2CToggle->ForeColor = a2cOn ? MetroEXControls::MetroTheme::StatusWarn : MetroEXControls::MetroTheme::TextSecondary;
            }
            if (mBtnVpAaCycle) {
                String^ aaTxt = (curMsaa <= 1)
                    ? MetroEXControls::UiStrings::T(L"AA: Off", L"AA: \u0412\u044b\u043a\u043b")
                    : String::Format(L"AA: {0}x", curMsaa);
                if (!String::Equals(mBtnVpAaCycle->Text, aaTxt, StringComparison::Ordinal)) {
                    mBtnVpAaCycle->Text = aaTxt;
                }
                StyleViewportToggle(mBtnVpAaCycle, curMsaa > 1, true);
            }
            if (mBtnVpAlphaReset) {
                StyleViewportToggle(mBtnVpAlphaReset, false, true);
                mBtnVpAlphaReset->ForeColor = MetroEXControls::MetroTheme::TextPrimary;
                StyleViewportIconButton(mBtnVpAlphaReset, MetroEXControls::MetroIconKind::Reset, MetroEXControls::MetroTheme::TextPrimary, 66);
            }
            mUpdatingVpHud = false;
        }

        // 6b. Right-aligned collapsible Face / Angles drawer toggle
        if (mBtnVpPrecisionToggle) {
            const bool precOpen = (mViewportPrecisionBar != nullptr && mViewportPrecisionBar->Visible);
            String^ ptTxt = precOpen
                ? MetroEXControls::UiStrings::T(L"Face / Angles \u25B4", L"\u041b\u0438\u0446\u043e / \u0423\u0433\u043b\u044b \u25B4")
                : MetroEXControls::UiStrings::T(L"Face / Angles \u25BE", L"\u041b\u0438\u0446\u043e / \u0423\u0433\u043b\u044b \u25BE");
            if (!String::Equals(mBtnVpPrecisionToggle->Text, ptTxt, StringComparison::Ordinal)) {
                mBtnVpPrecisionToggle->Text = ptTxt;
            }
            StyleViewportToggle(mBtnVpPrecisionToggle, precOpen, true);
            if (!precOpen) mBtnVpPrecisionToggle->ForeColor = MetroEXControls::MetroTheme::TextPrimary;
            Color ptTint = precOpen ? MetroEXControls::MetroTheme::AccentHover : MetroEXControls::MetroTheme::TextPrimary;
            StyleViewportIconButton(mBtnVpPrecisionToggle, MetroEXControls::MetroIconKind::FaceTarget, ptTint, 108);
        }

        if (mModelInfoPanel) {
            String^ playTxt = mRenderPanel->IsPlayingAnim()
                ? MetroEXControls::UiStrings::T(L"Stop", L"Стоп")
                : MetroEXControls::UiStrings::T(L"Play", L"Старт");
            mModelInfoPanel->MdlPropPlayStopAnimBtnText = playTxt;
            mModelInfoPanel->SetShowBoneNames(mRenderPanel->GetShowBoneNames());
            mModelInfoPanel->SetSectionMask(mRenderPanel->GetBoneSectionMask());
            mModelInfoPanel->SetEvalDrivenBones(mRenderPanel->GetEvalDrivenBones());
            mModelInfoPanel->SetPartitionSelection(mRenderPanel->GetPartitionMode(), mRenderPanel->GetExplicitPartitionIndex());
            mModelInfoPanel->SetFaceLayerState(
                mRenderPanel->GetFaceBaseMode(),
                mRenderPanel->GetModelDefaultFaceName(),
                mRenderPanel->GetApplyMotionSubst(),
                mRenderPanel->HasFaceDeltaMotion(),
                mRenderPanel->GetEnableFaceDelta());
            this->UpdateMotionSubstBannerUi();
            mModelInfoPanel->UpdateFaceFXTimeline(mRenderPanel->GetFaceFXTime(), mRenderPanel->GetFaceFXDuration(), mRenderPanel->IsPlayingFaceFX());
        }
    }

    void MainForm::UpdateExplorerHeaderState() {
        const float sc = MetroEXControls::MetroTheme::UiScale;
        const int expBtnH = (std::max)(20, scast<int>(std::round(24.0f * sc)));
        const int expIcSz = (std::max)(12, (std::min)(22, scast<int>(std::round(15.0f * sc))));
        const bool deep = MEXSettings::Get().ui.deepCollapseTree;
        StyleViewportToggle(mBtnExplorerDeep, deep, true);
        if (mBtnExplorerDeep) {
            mBtnExplorerDeep->Size = System::Drawing::Size(expBtnH + 2, expBtnH);
            mBtnExplorerDeep->Image = MetroEXControls::MetroIcons::Get(
                MetroEXControls::MetroIconKind::DeepCollapse, expIcSz,
                deep ? MetroEXControls::MetroTheme::AccentHover : MetroEXControls::MetroTheme::TextSecondary);
            MetroEXControls::MetroChrome::EnableCenteredIconButton(mBtnExplorerDeep, false);
        }
        if (mBtnExplorerCollapseAll) {
            StyleViewportToggle(mBtnExplorerCollapseAll, false, true);
            mBtnExplorerCollapseAll->Size = System::Drawing::Size(expBtnH + 2, expBtnH);
            mBtnExplorerCollapseAll->ForeColor = MetroEXControls::MetroTheme::TextPrimary;
            mBtnExplorerCollapseAll->Image = MetroEXControls::MetroIcons::Get(
                MetroEXControls::MetroIconKind::CollapseAll, expIcSz, MetroEXControls::MetroTheme::TextPrimary);
            MetroEXControls::MetroChrome::EnableCenteredIconButton(mBtnExplorerCollapseAll, false);
        }
    }

    void MainForm::CollapseNodeRecursively(TreeNode^ node, bool collapseSelf) {
        if (node == nullptr) return;
        for (int i = 0; i < node->Nodes->Count; ++i) {
            TreeNode^ child = node->Nodes[i];
            if (child->Nodes->Count > 0) {
                this->CollapseNodeRecursively(child, true);
            }
        }
        if (collapseSelf) {
            if (node->IsExpanded) {
                node->Collapse(true);
            }
            if (node->Tag != nullptr) {
                UpdateNodeIcon(node, eNodeEventType::Close);
            }
        }
    }

    void MainForm::CollapseAllExplorerNodes() {
        TreeView^ tv = this->filterableTreeView ? this->filterableTreeView->TreeView : nullptr;
        if (!tv || tv->Nodes->Count == 0) return;

        mIsDeepCollapsing = true;
        tv->BeginUpdate();
        for (int i = 0; i < tv->Nodes->Count; ++i) {
            TreeNode^ root = tv->Nodes[i];
            // Keep root open so top-level folder (e.g. 'content') stays visible, collapse all subfolders recursively
            this->CollapseNodeRecursively(root, false);
            if (!root->IsExpanded) {
                root->Expand();
            }
        }
        tv->EndUpdate();
        mIsDeepCollapsing = false;
    }

    void MainForm::ExpandNodeSubfolders(TreeNode^ node) {
        TreeView^ tv = this->filterableTreeView ? this->filterableTreeView->TreeView : nullptr;
        if (!tv || node == nullptr) return;
        tv->BeginUpdate();
        this->EnsureNodePopulated(node);
        node->Expand();
        for (int i = 0; i < node->Nodes->Count; ++i) {
            TreeNode^ child = node->Nodes[i];
            if (child->Nodes->Count > 0) {
                this->EnsureNodePopulated(child);
                child->Expand();
            }
        }
        tv->EndUpdate();
    }

    void MainForm::btnExplorerCollapseAll_Click(System::Object^, System::EventArgs^) {
        this->CollapseAllExplorerNodes();
    }

    void MainForm::btnExplorerDeep_Click(System::Object^, System::EventArgs^) {
        this->SetDeepCollapseTree(!this->GetDeepCollapseTree());
    }

    void MainForm::collapseSubfoldersToolStripMenuItem_Click(System::Object^, System::EventArgs^) {
        TreeView^ tv = this->filterableTreeView ? this->filterableTreeView->TreeView : nullptr;
        TreeNode^ target = (mContextMenuNode != nullptr) ? mContextMenuNode : (tv ? tv->SelectedNode : nullptr);
        if (!tv || !target) return;

        mIsDeepCollapsing = true;
        tv->BeginUpdate();
        this->CollapseNodeRecursively(target, false);
        tv->EndUpdate();
        mIsDeepCollapsing = false;
    }

    void MainForm::expandSubfoldersToolStripMenuItem_Click(System::Object^, System::EventArgs^) {
        TreeView^ tv = this->filterableTreeView ? this->filterableTreeView->TreeView : nullptr;
        TreeNode^ target = (mContextMenuNode != nullptr) ? mContextMenuNode : (tv ? tv->SelectedNode : nullptr);
        if (target != nullptr) {
            this->ExpandNodeSubfolders(target);
        }
    }

    bool MainForm::GetDeepCollapseTree() {
        return MEXSettings::Get().ui.deepCollapseTree;
    }

    void MainForm::SetDeepCollapseTree(bool enable) {
        MEXSettings::Get().ui.deepCollapseTree = enable;
        this->UpdateExplorerHeaderState();
    }

    bool MainForm::GetAutoPlayAnimations() {
        return MEXSettings::Get().ui.autoPlayAnimations;
    }

    void MainForm::SetAutoPlayAnimations(bool enable) {
        MEXSettings::Get().ui.autoPlayAnimations = enable;
        if (mModelInfoPanel) {
            mModelInfoPanel->AutoPlayAnimations = enable;
        }
    }

    void MainForm::QuickFilterExplorer(String^ filterText) {
        if (MetroFileSystem::Get().Empty()) return;
        if (String::Equals(filterText, L".model", StringComparison::OrdinalIgnoreCase) ||
            String::Equals(filterText, L"type:texture", StringComparison::OrdinalIgnoreCase) ||
            String::Equals(filterText, L".vba", StringComparison::OrdinalIgnoreCase) ||
            String::Equals(filterText, L".lng", StringComparison::OrdinalIgnoreCase)) {
            this->filterableTreeView->SetFilterTextSilently(String::Empty);
            this->filterableTreeView->SetTypeFilter(filterText, true);
        } else {
            this->filterableTreeView->SetTypeFilter(String::Empty, false);
            this->filterableTreeView->SetFilterTextSilently(filterText);
            this->ApplyVfsFilter(filterText);
        }
        this->filterableTreeView->TreeView->Focus();
    }

    void MainForm::btnDashQuickModels_Click(System::Object^, System::EventArgs^) {
        this->QuickFilterExplorer(L".model");
    }

    void MainForm::btnDashQuickTextures_Click(System::Object^, System::EventArgs^) {
        this->QuickFilterExplorer(L"type:texture");
    }

    void MainForm::btnDashQuickSounds_Click(System::Object^, System::EventArgs^) {
        this->QuickFilterExplorer(L".vba");
    }

    void MainForm::btnDashQuickLocs_Click(System::Object^, System::EventArgs^) {
        this->QuickFilterExplorer(L".lng");
    }

    void MainForm::btnDashClearFilter_Click(System::Object^, System::EventArgs^) {
        this->ResetTreeView();
        this->filterableTreeView->TreeView->Focus();
    }

    void MainForm::btnVpFocus_Click(System::Object^, System::EventArgs^) {
        this->FocusViewerModel();
        if (mRenderPanel) mRenderPanel->Focus();
    }

    static void ShowViewportDropdownBelow(System::Windows::Forms::Button^ anchor, System::Windows::Forms::ContextMenuStrip^ menu) {
        if (!anchor || !menu) return;
        if (menu->Visible) {
            menu->Close();
            return;
        }
        menu->Show(anchor, Point(0, anchor->Height));
    }

    void MainForm::btnVpCameraMenu_Click(System::Object^, System::EventArgs^) {
        ShowViewportDropdownBelow(mBtnVpCameraMenu, mCtxVpCamera);
    }

    void MainForm::btnVpShadingMenu_Click(System::Object^, System::EventArgs^) {
        ShowViewportDropdownBelow(mBtnVpShadingMenu, mCtxVpShading);
    }

    void MainForm::btnVpOverlaysMenu_Click(System::Object^, System::EventArgs^) {
        ShowViewportDropdownBelow(mBtnVpOverlaysMenu, mCtxVpOverlays);
    }

    void MainForm::btnVpRigMenu_Click(System::Object^, System::EventArgs^) {
        ShowViewportDropdownBelow(mBtnVpRigMenu, mCtxVpRig);
    }

    void MainForm::btnVpPrecisionToggle_Click(System::Object^, System::EventArgs^) {
        if (mViewportPrecisionBar) {
            mViewportPrecisionBar->Visible = !mViewportPrecisionBar->Visible;
            this->UpdateViewportHud();
            if (mRenderPanel) mRenderPanel->Focus();
        }
    }

    void MainForm::btnVpAlphaFxToggle_Click(System::Object^, System::EventArgs^) {
        this->SetAlphaFxBarVisible(!this->IsAlphaFxBarVisible());
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::vpAlphaFxFlow_Layout(System::Object^ sender, System::Windows::Forms::LayoutEventArgs^) {
        FlowLayoutPanel^ fp = dynamic_cast<FlowLayoutPanel^>(sender);
        if (!fp || !mViewportAlphaFxBar) return;
        int maxBottom = 26;
        for each (Control^ c in fp->Controls) {
            if (c && c->Visible) {
                int b = c->Bottom + c->Margin.Bottom;
                if (b > maxBottom) maxBottom = b;
            }
        }
        const int targetH = (std::max)(30, maxBottom + fp->Padding.Bottom + 2);
        if (mViewportAlphaFxBar->Height != targetH) {
            mViewportAlphaFxBar->Height = targetH;
        }
    }

    void MainForm::miShadeFxShaders_Click(System::Object^, System::EventArgs^) {
        this->SetViewerEnableFxShaders(!this->GetViewerEnableFxShaders());
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::miShadeEmissiveGlow_Click(System::Object^, System::EventArgs^) {
        this->SetViewerEnableEmissiveGlow(!this->GetViewerEnableEmissiveGlow());
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::miShadeAlphaA2C_Click(System::Object^, System::EventArgs^) {
        this->SetViewerEnableAlphaToCoverage(!this->GetViewerEnableAlphaToCoverage());
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::miShadeAaOff_Click(System::Object^, System::EventArgs^) {
        this->SetViewerMsaaSamples(1);
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::miShadeAa2x_Click(System::Object^, System::EventArgs^) {
        this->SetViewerMsaaSamples(2);
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::miShadeAa4x_Click(System::Object^, System::EventArgs^) {
        this->SetViewerMsaaSamples(4);
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::miShadeAa8x_Click(System::Object^, System::EventArgs^) {
        this->SetViewerMsaaSamples(8);
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::miShadeAlphaFxPanel_Click(System::Object^, System::EventArgs^) {
        this->SetAlphaFxBarVisible(!this->IsAlphaFxBarVisible());
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::btnVpFxToggle_Click(System::Object^, System::EventArgs^) {
        this->SetViewerEnableFxShaders(!this->GetViewerEnableFxShaders());
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::cmbVpAlphaMode_SelectedIndexChanged(System::Object^, System::EventArgs^) {
        if (mUpdatingVpHud || !mCmbVpAlphaMode || mCmbVpAlphaMode->SelectedIndex < 0) return;
        this->SetViewerAlphaOverrideMode(mCmbVpAlphaMode->SelectedIndex);
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::trkVpAlphaCut_ValueChanged(System::Object^, System::EventArgs^) {
        if (mUpdatingVpHud || !mTrkVpAlphaCut) return;
        this->SetViewerAlphaCutoff(scast<float>(mTrkVpAlphaCut->Value) / 100.0f);
    }

    void MainForm::trkVpAlphaOp_ValueChanged(System::Object^, System::EventArgs^) {
        if (mUpdatingVpHud || !mTrkVpAlphaOp) return;
        this->SetViewerAlphaOpacityScale(scast<float>(mTrkVpAlphaOp->Value) / 100.0f);
    }

    void MainForm::trkVpAlphaSmooth_ValueChanged(System::Object^, System::EventArgs^) {
        if (mUpdatingVpHud || !mTrkVpAlphaSmooth) return;
        this->SetViewerAlphaEdgeSoftness(scast<float>(mTrkVpAlphaSmooth->Value) / 100.0f);
    }

    void MainForm::trkVpAlphaAngle_ValueChanged(System::Object^, System::EventArgs^) {
        if (mUpdatingVpHud || !mTrkVpAlphaAngle) return;
        this->SetViewerAlphaAngleFade(scast<float>(mTrkVpAlphaAngle->Value) / 100.0f);
    }

    void MainForm::btnVpA2CToggle_Click(System::Object^, System::EventArgs^) {
        this->SetViewerEnableAlphaToCoverage(!this->GetViewerEnableAlphaToCoverage());
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::btnVpAaCycle_Click(System::Object^, System::EventArgs^) {
        if (!mRenderPanel) return;
        const int cur = mRenderPanel->GetMsaaSampleCount();
        const int maxS = mRenderPanel->GetMaxSupportedMsaaSamples();
        int next = 1;
        if (cur <= 1)      next = (maxS >= 2) ? 2 : 1;
        else if (cur == 2) next = (maxS >= 4) ? 4 : 1;
        else if (cur == 4) next = (maxS >= 8) ? 8 : 1;
        else               next = 1;
        this->SetViewerMsaaSamples(next);
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::btnVpAlphaReset_Click(System::Object^, System::EventArgs^) {
        this->ResetViewerAlphaFxDefaults();
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::ctxVpOverlays_Closing(System::Object^, System::Windows::Forms::ToolStripDropDownClosingEventArgs^ e) {
        // Keep the Overlays checklist open while toggling checkboxes so users can enable Grid + Wireframe + Bones in one flow!
        if (e && e->CloseReason == ToolStripDropDownCloseReason::ItemClicked) {
            e->Cancel = true;
        }
    }

    void MainForm::miCamReset_Click(System::Object^, System::EventArgs^) {
        this->ResetViewerCamera();
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::miCamIso_Click(System::Object^, System::EventArgs^) {
        this->SetViewerCameraPreset(L"iso");
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::miCamFront_Click(System::Object^, System::EventArgs^) {
        this->SetViewerCameraPreset(L"front");
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::miCamBack_Click(System::Object^, System::EventArgs^) {
        this->SetViewerCameraPreset(L"back");
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::miCamLeft_Click(System::Object^, System::EventArgs^) {
        this->SetViewerCameraPreset(L"left");
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::miCamRight_Click(System::Object^, System::EventArgs^) {
        this->SetViewerCameraPreset(L"right");
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::miCamTop_Click(System::Object^, System::EventArgs^) {
        this->SetViewerCameraPreset(L"top");
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::miCamBottom_Click(System::Object^, System::EventArgs^) {
        this->SetViewerCameraPreset(L"bottom");
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::miCamPersp_Click(System::Object^, System::EventArgs^) {
        mex::TelemetryLog::Get().PushUiAction("ToggleProjection", "Persp");
        this->SetViewerProjectionOrtho(false);
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::miCamOrtho_Click(System::Object^, System::EventArgs^) {
        mex::TelemetryLog::Get().PushUiAction("ToggleProjection", "Ortho");
        this->SetViewerProjectionOrtho(true);
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::miShadePbr_Click(System::Object^, System::EventArgs^) {
        mex::TelemetryLog::Get().PushUiAction("ShadingMode", "PBR");
        this->SetViewerShadingMode(0);
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::miShadeUnlit_Click(System::Object^, System::EventArgs^) {
        mex::TelemetryLog::Get().PushUiAction("ShadingMode", "Unlit");
        this->SetViewerShadingMode(1);
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::miShadeNormals_Click(System::Object^, System::EventArgs^) {
        mex::TelemetryLog::Get().PushUiAction("ShadingMode", "Normals");
        this->SetViewerShadingMode(2);
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::miShadeClay_Click(System::Object^, System::EventArgs^) {
        mex::TelemetryLog::Get().PushUiAction("ShadingMode", "Clay");
        this->SetViewerShadingMode(3);
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::miShadeUv_Click(System::Object^, System::EventArgs^) {
        mex::TelemetryLog::Get().PushUiAction("ShadingMode", "UV Grid");
        this->SetViewerShadingMode(4);
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::miOvGrid_Click(System::Object^, System::EventArgs^) {
        if (mRenderPanel) {
            const bool next = !mRenderPanel->GetShowGrid();
            mex::TelemetryLog::Get().PushUiAction("ToggleGrid", next ? "ON" : "OFF");
            this->SetViewerGrid(next);
        }
    }

    void MainForm::miOvWireframe_Click(System::Object^, System::EventArgs^) {
        if (mRenderPanel) {
            const bool next = !mRenderPanel->GetShowWireframe();
            mex::TelemetryLog::Get().PushUiAction("ToggleWireframe", next ? "ON" : "OFF");
            this->SetViewerWireframe(next);
        }
    }

    void MainForm::miOvCollision_Click(System::Object^, System::EventArgs^) {
        if (mRenderPanel) {
            const bool next = !mRenderPanel->GetShowCollision();
            mex::TelemetryLog::Get().PushUiAction("ToggleCollision", next ? "ON" : "OFF");
            this->SetViewerCollision(next);
        }
    }

    void MainForm::miOvBones_Click(System::Object^, System::EventArgs^) {
        if (mRenderPanel) {
            const bool next = !mRenderPanel->GetShowBones();
            mex::TelemetryLog::Get().PushUiAction("ToggleBones", next ? "ON" : "OFF");
            this->SetViewerBones(next);
        }
    }

    void MainForm::miOvBoneNames_Click(System::Object^, System::EventArgs^) {
        if (mRenderPanel) {
            const bool next = !mRenderPanel->GetShowBoneNames();
            mex::TelemetryLog::Get().PushUiAction("ToggleBoneNames", next ? "ON" : "OFF");
            this->SetViewerBoneNames(next);
        }
    }

    void MainForm::miRigRaw_Click(System::Object^, System::EventArgs^) {
        mex::TelemetryLog::Get().PushUiAction("RootMotionMode", "raw");
        this->SetViewerRootMotionMode(L"raw");
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::miRigLockFull_Click(System::Object^, System::EventArgs^) {
        mex::TelemetryLog::Get().PushUiAction("RootMotionMode", "lock_full");
        this->SetViewerRootMotionMode(L"lock_full");
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::miRigLockPos_Click(System::Object^, System::EventArgs^) {
        mex::TelemetryLog::Get().PushUiAction("RootMotionMode", "lock_pos");
        this->SetViewerRootMotionMode(L"lock_pos");
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::miRigXForm_Click(System::Object^, System::EventArgs^) {
        if (mRenderPanel) {
            const bool isXf = (mRenderPanel->GetRootMotionMode() == scast<int>(RootMotionMode::ApplyXForm));
            String^ nextMode = isXf ? L"raw" : L"xform";
            mex::TelemetryLog::Get().PushUiAction("ToggleXForm", NetToCharStr(nextMode));
            this->SetViewerRootMotionMode(nextMode);
            mRenderPanel->Focus();
        }
    }

    static String^ DefaultAttachFilterForHost(String^ hostVfsPath) {
        if (String::IsNullOrEmpty(hostVfsPath)) return L"meshes\\dynamic\\";
        String^ lo = hostVfsPath->ToLowerInvariant()->Replace(L'/', L'\\');
        if (lo->Contains(L"\\hud\\hand\\")) {
            return L"hud\\weapon";
        }
        if (lo->Contains(L"\\hud\\weapon\\") && !lo->Contains(L"\\hud\\weapon\\att\\")) {
            return L"hud\\weapon\\att";
        }
        return L"meshes\\dynamic\\";
    }

    void MainForm::btnVpAttach_Click(System::Object^, System::EventArgs^) {
        if (!mRenderPanel || !mRenderPanel->GetModel()) return;
        if (mActiveAttachDialog && !mActiveAttachDialog->IsDisposed && mActiveAttachDialog->Visible) {
            mActiveAttachDialog->BringToFront();
            mActiveAttachDialog->Activate();
            return;
        }
        String^ activeMot = mRenderPanel->GetCurrentMotion() ? ToNetString(mRenderPanel->GetCurrentMotion()->GetName()) : String::Empty;
        String^ suggested = this->ResolveAutoHudCounterpart(mSelectedFilePath, activeMot);
        String^ defFilter = DefaultAttachFilterForHost(mSelectedFilePath);
        DlgAttachModel^ dlg = gcnew DlgAttachModel(
            mRenderPanel->GetModel(),
            mRenderPanel->GetAttachedModelPath(),
            mRenderPanel->GetAttachedTargetKind(),
            mRenderPanel->GetAttachedTargetIndex(),
            mRenderPanel->GetSyncAttachedAnim(),
            suggested,
            defFilter,
            mRenderPanel);
        dlg->Icon = this->Icon;
        dlg->FormClosed += gcnew System::Windows::Forms::FormClosedEventHandler(this, &MainForm::OnActiveAttachDialogClosed);
        mActiveAttachDialog = dlg;
        this->SetAttachDialogUiGuard(true);
        dlg->Show(this);
    }

    void MainForm::btnVpAutoAttach_Click(System::Object^, System::EventArgs^) {
        this->SetViewerAutoAttachHud(!mAutoAttachHud);
        if (mRenderPanel) {
            mRenderPanel->Focus();
        }
    }

    void MainForm::btnVpHudProps_Click(System::Object^, System::EventArgs^) {
        this->SetViewerEnableHudGadgetProps(!mEnableHudGadgetProps);
        if (mRenderPanel) {
            mRenderPanel->Focus();
        }
    }

    static String^ FacePresetKeyFromComboIndex(int idx) {
        switch (idx) {
            case 0:  return L"front";
            case 1:  return L"34_left";
            case 2:  return L"34_right";
            case 3:  return L"left";
            case 4:  return L"right";
            case 5:  return L"up";
            case 6:  return L"down";
            case 7:  return L"chin_steep";
            case 8:  return L"34_left_up";
            case 9:  return L"34_right_up";
            case 10: return L"34_left_down";
            case 11: return L"34_right_down";
            case 12: return L"top";
            case 13: return L"bottom";
            case 14: return L"back";
            default: return L"front";
        }
    }

    void MainForm::btnVpFace_Click(System::Object^, System::EventArgs^) {
        mUpdatingVpHud = true;
        if (mCmbVpFacePreset && mCmbVpFacePreset->Items->Count > 0) {
            mCmbVpFacePreset->SelectedIndex = 0;
        }
        mUpdatingVpHud = false;
        this->FocusViewerFace(L"front");
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::cmbVpFacePreset_SelectedIndexChanged(System::Object^, System::EventArgs^) {
        if (mUpdatingVpHud || !mCmbVpFacePreset || mCmbVpFacePreset->SelectedIndex < 0) return;
        this->FocusViewerFace(FacePresetKeyFromComboIndex(mCmbVpFacePreset->SelectedIndex));
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::btnVpFaceBox_Click(System::Object^, System::EventArgs^) {
        if (mRenderPanel) {
            this->SetViewerShowFaceBounds(!mRenderPanel->GetShowFaceBounds());
            mRenderPanel->Focus();
        }
    }

    void MainForm::btnStep01_Click(System::Object^, System::EventArgs^) {
        this->SetViewerAngleStepDeg(0.1f);
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::btnStep1_Click(System::Object^, System::EventArgs^) {
        this->SetViewerAngleStepDeg(1.0f);
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::btnStep5_Click(System::Object^, System::EventArgs^) {
        this->SetViewerAngleStepDeg(5.0f);
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::btnStep15_Click(System::Object^, System::EventArgs^) {
        this->SetViewerAngleStepDeg(15.0f);
        if (mRenderPanel) mRenderPanel->Focus();
    }

    void MainForm::btnYawMinus_Click(System::Object^, System::EventArgs^) {
        if (mRenderPanel) {
            this->StepViewerCameraAngles(-mRenderPanel->GetAngleStepDeg(), 0.0f);
            mRenderPanel->Focus();
        }
    }

    void MainForm::btnYawPlus_Click(System::Object^, System::EventArgs^) {
        if (mRenderPanel) {
            this->StepViewerCameraAngles(mRenderPanel->GetAngleStepDeg(), 0.0f);
            mRenderPanel->Focus();
        }
    }

    void MainForm::btnPitchPlus_Click(System::Object^, System::EventArgs^) {
        if (mRenderPanel) {
            this->StepViewerCameraAngles(0.0f, mRenderPanel->GetAngleStepDeg());
            mRenderPanel->Focus();
        }
    }

    void MainForm::btnPitchMinus_Click(System::Object^, System::EventArgs^) {
        if (mRenderPanel) {
            this->StepViewerCameraAngles(0.0f, -mRenderPanel->GetAngleStepDeg());
            mRenderPanel->Focus();
        }
    }

    void MainForm::btnPitchZero_Click(System::Object^, System::EventArgs^) {
        if (mRenderPanel) {
            this->SetViewerCameraAngles(mRenderPanel->GetCameraYaw(), 0.0f);
            mRenderPanel->Focus();
        }
    }

    void MainForm::mRenderPanel_CameraChanged() {
        // Hot path (60Hz+ during RMB look / WASD fly / LMB orbit): ONLY refresh the camera HUD text!
        // Never touch Inspector ComboBoxes or toolbar buttons here (that causes Win32 white-flash & WM_TIMER starvation).
        this->UpdateCameraHudLabel();
    }

    void MainForm::mRenderPanel_OverlayStateChanged() {
        this->UpdateViewportHud();
        this->UpdateViewportSceneFooterUi();
    }

    void MainForm::UpdateViewportSceneFooterUi() {
        if (!mModelInfoPanel || !mRenderPanel) return;
        const bool hasScene = mRenderPanel->HasViewportSceneComposition();
        if (!hasScene) {
            mModelInfoPanel->SetViewportSceneState(false, 0, 0, false, String::Empty);
            return;
        }
        const bool hasAtt = mRenderPanel->HasAttachedModel();
        const int subCnt = mRenderPanel->GetSubAttachmentCount();
        const int extraParts = (hasAtt ? 1 : 0) + subCnt;
        const int hiddenCnt = mRenderPanel->GetHiddenBoneCountForHost(true) + mRenderPanel->GetHiddenBoneCountForHost(false);

        System::Text::StringBuilder^ sb = gcnew System::Text::StringBuilder();
        sb->AppendLine(MetroEXControls::UiStrings::T(L"Viewport Scene Export Composition:", L"Состав сцены вьюпорта для экспорта:"));
        if (!String::IsNullOrEmpty(mSelectedFilePath)) {
            sb->Append(MetroEXControls::UiStrings::T(L"• Base: ", L"• База: "));
            sb->AppendLine(System::IO::Path::GetFileName(mSelectedFilePath));
        }
        if (hasAtt) {
            String^ ap = mRenderPanel->GetAttachedModelPath();
            sb->Append(MetroEXControls::UiStrings::T(L"• Attached: ", L"• Привязано: "));
            sb->Append(String::IsNullOrEmpty(ap) ? L"model" : System::IO::Path::GetFileName(ap));
            String^ lbl = mRenderPanel->GetAttachedTargetLabel();
            if (!String::IsNullOrEmpty(lbl)) {
                sb->Append(L" -> ");
                sb->Append(lbl);
            }
            sb->AppendLine();
        }
        array<String^>^ subLabels = mRenderPanel->GetSubAttachmentLabels();
        if (subLabels != nullptr) {
            const int maxShow = (std::min)(subLabels->Length, 8);
            for (int i = 0; i < maxShow; ++i) {
                sb->Append(MetroEXControls::UiStrings::T(L"• Module: ", L"• Модуль: "));
                sb->AppendLine(subLabels[i]);
            }
            if (subLabels->Length > maxShow) {
                sb->Append(L"• +");
                sb->Append((subLabels->Length - maxShow).ToString());
                sb->AppendLine(MetroEXControls::UiStrings::T(L" more...", L" ещё..."));
            }
        }
        if (hiddenCnt > 0) {
            sb->Append(MetroEXControls::UiStrings::T(L"• Hidden bones: ", L"• Скрытые кости: "));
            sb->AppendLine(hiddenCnt.ToString());
        }
        mModelInfoPanel->SetViewportSceneState(true, extraParts, hiddenCnt, hasAtt, sb->ToString()->TrimEnd());
    }

    void MainForm::mRenderPanel_AnimationUpdated() {
        if (mRenderPanel && mModelInfoPanel) {
            const float animTime = mRenderPanel->GetAnimationTime();
            mModelInfoPanel->UpdateTimeline(
                mRenderPanel->GetAnimationFrame(),
                mRenderPanel->GetAnimationTotalFrames(),
                animTime,
                mRenderPanel->GetAnimationDuration());
            mModelInfoPanel->SetCurrentPlayheadTime(animTime);
            mModelInfoPanel->UpdateFaceFXTimeline(
                mRenderPanel->GetFaceFXTime(),
                mRenderPanel->GetFaceFXDuration(),
                mRenderPanel->IsPlayingFaceFX());
            this->SyncFaceFXAudioPlayback(false);
            this->UpdateSelectedBoneMetricsUi();
            if (mLblVpCameraInfo && MetroEXControls::MetroGameArtPack::HasNixieDigits) {
                static int sLastNixieSec = -1;
                const float activeT = (mRenderPanel->GetFaceFXDuration() > 0.0f && mRenderPanel->GetFaceFXTime() > 0.0f)
                    ? mRenderPanel->GetFaceFXTime()
                    : animTime;
                const int curSec = scast<int>(std::floor((activeT > 0.0f && std::isfinite(activeT)) ? activeT : 0.0f));
                if (curSec != sLastNixieSec) {
                    sLastNixieSec = curSec;
                    mLblVpCameraInfo->Invalidate();
                }
            }
        }
    }

    void MainForm::mRenderPanel_BoneSelectionChanged(int boneIdx) {
        if (mModelInfoPanel) {
            mModelInfoPanel->SelectBoneSilently(boneIdx);
        }
        this->RebuildSelectedBoneTimelineSeries();
        this->UpdateSelectedBoneMetricsUi();
    }

    void MainForm::mRenderPanel_BoneFollowFocusChanged(bool active) {
        if (mModelInfoPanel) {
            mModelInfoPanel->SetBoneFocusLockActive(active);
        }
        this->UpdateViewportHud();
    }

    bool MainForm::OpenGameFolderPath(String^ folderPath) {
        if (String::IsNullOrEmpty(folderPath)) return false;
        System::Windows::Forms::Cursor::Current = Cursors::WaitCursor;
        const bool ok = mex::AppSession::Get().OpenGameFolder(StringToPath(folderPath));
        if (ok) {
            this->RecordRecentArchive(folderPath);
            this->LoadMetroUiArtFromVfs();
            this->UpdateFilesList();
            this->toolBtnTexturesDatabase->Enabled = MetroTexturesDatabase::Get().Good() || MetroTexturesDatabase::Get().IsReduxMode();
            this->statusLabelGame->Text = ToNetString(mex::AppSession::Get().GetGameVersionName());
            this->UpdateWelcomeDashboard();
            this->SwitchViewPanel(PanelType::Welcome);
            this->SwitchInfoPanel(PanelType::Welcome);
        }
        System::Windows::Forms::Cursor::Current = Cursors::Arrow;
        return ok;
    }

    bool MainForm::OpenSingleVfxPath(String^ vfxPath) {
        if (String::IsNullOrEmpty(vfxPath)) return false;
        System::Windows::Forms::Cursor::Current = Cursors::WaitCursor;
        const bool ok = mex::AppSession::Get().OpenSingleVFX(StringToPath(vfxPath));
        if (ok) {
            this->RecordRecentArchive(vfxPath);
            this->LoadMetroUiArtFromVfs();
            this->UpdateFilesList();
            this->toolBtnTexturesDatabase->Enabled = MetroTexturesDatabase::Get().Good() || MetroTexturesDatabase::Get().IsReduxMode();
            this->statusLabelGame->Text = ToNetString(mex::AppSession::Get().GetGameVersionName());
            this->UpdateWelcomeDashboard();
            this->SwitchViewPanel(PanelType::Welcome);
            this->SwitchInfoPanel(PanelType::Welcome);
        }
        System::Windows::Forms::Cursor::Current = Cursors::Arrow;
        return ok;
    }

    bool MainForm::SelectFileByVfsPath(String^ vfsPath) {
        if (String::IsNullOrEmpty(vfsPath)) return false;
        CharString nativePath = NetToCharStr(vfsPath);
        MyHandle handle = mex::AppSession::Get().ResolvePath(nativePath);
        if (handle == kInvalidHandle) {
            return false;
        }

        // Also select in TreeView (lazily expanding only the target path)
        this->ResetTreeView();
        this->FindAndSelect(ToNetString(MetroFileSystem::Get().GetFullPath(handle)), nullptr);

        // Guarantee viewer update even if already selected
        mSelectedFileHandle = handle;
        mSelectedFilePath = ToNetString(MetroFileSystem::Get().GetFullPath(handle));
        if (!MetroFileSystem::Get().IsFolder(handle)) {
            this->statusLabel1->Text = mSelectedFilePath;
            this->statusLabel2->Text = String::Empty;
            this->statusLabel3->Text = String::Format(L"Packed: {0:N0} B", MetroFileSystem::Get().GetCompressedSize(handle));
            this->statusLabel4->Text = String::Format(L"Size: {0:N0} B", MetroFileSystem::Get().GetUncompressedSize(handle));
            this->DetectFileAndShow(handle);
        }
        return true;
    }

    String^ MainForm::GetActivePanelName() {
        switch (mActivePanel) {
            case PanelType::Welcome:      return L"Welcome";
            case PanelType::Texture:      return L"Texture";
            case PanelType::Model:        return L"Model";
            case PanelType::Sound:        return L"Sound";
            case PanelType::Localization: return L"Localization";
            case PanelType::Text:         return L"Text";
            default:                      return L"Unknown";
        }
    }

    // toolstrip buttons
    void MainForm::openGameFolderToolStripMenuItem_Click(System::Object^, System::EventArgs^) {
        fs::path folderPath = ChooseFolderSafe(this, "Choose game directory...");
        if (!folderPath.empty()) {
            this->OpenGameFolderPath(PathToString(folderPath));
        }
    }

    void MainForm::openSingleVFXArchiveToolStripMenuItem_Click(System::Object^, System::EventArgs^) {
        OpenFileDialog ofd;
        ofd.Title = L"Open Metro Exodus vfx file...";
        ofd.Filter = L"VFX files (*.vfx)|*.vfx";
        ofd.FilterIndex = 0;
        ofd.RestoreDirectory = true;
        if (ShowSafeOpenFileDialog(this, %ofd) == System::Windows::Forms::DialogResult::OK) {
            this->OpenSingleVfxPath(ofd.FileName);
        }
    }

    void MainForm::toolBtnAbout_Click(System::Object^, System::EventArgs^) {
        AboutDlg dlg;
        dlg.Icon = this->Icon;
        dlg.Text = this->Text;
        dlg.ShowDialog(this);
    }

    void MainForm::SetViewerAlpha(bool enable) {
        mImgAlphaEnabled = enable;
        if (mImagePanel) {
            mImagePanel->EnableTransparency(enable);
            this->UpdateImageHud();
        }
    }

    void MainForm::SetViewerImageZoom(float zoom) {
        if (mImagePanel) {
            if (zoom <= 0.0f) {
                mImagePanel->FitToView();
            } else {
                mImagePanel->SetZoom(zoom);
            }
        }
    }

    void MainForm::SetViewerImageChannel(int mode) {
        if (mImagePanel) {
            mImagePanel->SetChannelMode(mode);
            this->UpdateImageHud();
        }
    }

    void MainForm::SetViewerImageMip(int mip) {
        if (mImagePanel) {
            mImagePanel->SetMipLevel(mip);
            this->UpdateImageHud();
        }
    }

    static bool SameTextureBasePath(String^ a, String^ b) {
        if (String::IsNullOrEmpty(a) || String::IsNullOrEmpty(b)) return false;
        int da = a->LastIndexOf(L'.');
        int db = b->LastIndexOf(L'.');
        String^ ba = (da > 0) ? a->Substring(0, da) : a;
        String^ bb = (db > 0) ? b->Substring(0, db) : b;
        return String::Equals(ba, bb, StringComparison::OrdinalIgnoreCase);
    }

    void MainForm::UpdateImageHud() {
        if (!mImagePanel) return;
        const int ch = mImagePanel->GetChannelMode();
        StyleViewportToggle(mBtnImgChRgba, ch == ImagePanel::kChannelRGBA, true);
        StyleViewportToggle(mBtnImgChRgb,  ch == ImagePanel::kChannelRGB,  true);
        StyleViewportToggle(mBtnImgChR,    ch == ImagePanel::kChannelR,    true);
        StyleViewportToggle(mBtnImgChG,    ch == ImagePanel::kChannelG,    true);
        StyleViewportToggle(mBtnImgChB,    ch == ImagePanel::kChannelB,    true);
        StyleViewportToggle(mBtnImgChA,    ch == ImagePanel::kChannelA,    true);
        if (mBtnImgAlpha) {
            StyleViewportToggle(mBtnImgAlpha, mImgAlphaEnabled, true);
            Color aTint = mImgAlphaEnabled ? MetroEXControls::MetroTheme::AccentHover : MetroEXControls::MetroTheme::TextSecondary;
            StyleViewportIconButton(mBtnImgAlpha, MetroEXControls::MetroIconKind::Alpha, aTint, 64);
        }

        if (mCmbImgMip) {
            mUpdatingImgHud = true;
            const int curMip = mImagePanel->GetMipLevel();
            if (curMip >= 0 && curMip < mCmbImgMip->Items->Count) {
                mCmbImgMip->SelectedIndex = curMip;
            }
            mCmbImgMip->Enabled = (mCmbImgMip->Items->Count > 1);
            mUpdatingImgHud = false;
        }

        const bool hasAlb = !String::IsNullOrEmpty(mImgSurfAlbedoPath);
        const bool hasBmp = !String::IsNullOrEmpty(mImgSurfBumpPath);
        const bool hasDet = !String::IsNullOrEmpty(mImgSurfDetailPath);
        StyleViewportToggle(mBtnImgSurfAlbedo, hasAlb && SameTextureBasePath(mSelectedFilePath, mImgSurfAlbedoPath), hasAlb);
        StyleViewportToggle(mBtnImgSurfBump,   hasBmp && SameTextureBasePath(mSelectedFilePath, mImgSurfBumpPath),   hasBmp);
        StyleViewportToggle(mBtnImgSurfDetail, hasDet && SameTextureBasePath(mSelectedFilePath, mImgSurfDetailPath), hasDet);
    }

    void MainForm::PopulateImageMips(int numMips, int baseW, int baseH) {
        if (!mCmbImgMip) return;
        mUpdatingImgHud = true;
        mCmbImgMip->BeginUpdate();
        mCmbImgMip->Items->Clear();
        int count = (std::max)(1, numMips);
        int mw = (std::max)(1, baseW);
        int mh = (std::max)(1, baseH);
        for (int i = 0; i < count; ++i) {
            mCmbImgMip->Items->Add(String::Format(L"Mip {0} ({1}\u00D7{2})", i, mw, mh));
            mw = (std::max)(1, mw >> 1);
            mh = (std::max)(1, mh >> 1);
        }
        if (mCmbImgMip->Items->Count > 0) {
            mCmbImgMip->SelectedIndex = 0;
        }
        mCmbImgMip->Enabled = (mCmbImgMip->Items->Count > 1);
        mCmbImgMip->EndUpdate();
        mUpdatingImgHud = false;
    }

    void MainForm::btnImgChRgba_Click(System::Object^, System::EventArgs^) { this->SetViewerImageChannel(ImagePanel::kChannelRGBA); }
    void MainForm::btnImgChRgb_Click(System::Object^, System::EventArgs^)  { this->SetViewerImageChannel(ImagePanel::kChannelRGB); }
    void MainForm::btnImgChR_Click(System::Object^, System::EventArgs^)    { this->SetViewerImageChannel(ImagePanel::kChannelR); }
    void MainForm::btnImgChG_Click(System::Object^, System::EventArgs^)    { this->SetViewerImageChannel(ImagePanel::kChannelG); }
    void MainForm::btnImgChB_Click(System::Object^, System::EventArgs^)    { this->SetViewerImageChannel(ImagePanel::kChannelB); }
    void MainForm::btnImgChA_Click(System::Object^, System::EventArgs^)    { this->SetViewerImageChannel(ImagePanel::kChannelA); }
    void MainForm::btnImgAlpha_Click(System::Object^, System::EventArgs^)  { this->SetViewerAlpha(!mImgAlphaEnabled); }

    void MainForm::cmbImgMip_SelectedIndexChanged(System::Object^, System::EventArgs^) {
        if (mUpdatingImgHud || !mCmbImgMip || mCmbImgMip->SelectedIndex < 0) return;
        this->SetViewerImageMip(mCmbImgMip->SelectedIndex);
    }

    void MainForm::btnImgFit_Click(System::Object^, System::EventArgs^) {
        if (mImagePanel) mImagePanel->FitToView();
    }

    void MainForm::btnImg100_Click(System::Object^, System::EventArgs^) {
        if (mImagePanel) mImagePanel->SetZoom(1.0f);
    }

    void MainForm::btnImgSurfAlbedo_Click(System::Object^, System::EventArgs^) {
        if (!String::IsNullOrEmpty(mImgSurfAlbedoPath)) {
            this->SelectFileByVfsPath(mImgSurfAlbedoPath);
        }
    }

    void MainForm::btnImgSurfBump_Click(System::Object^, System::EventArgs^) {
        if (!String::IsNullOrEmpty(mImgSurfBumpPath)) {
            this->SelectFileByVfsPath(mImgSurfBumpPath);
        }
    }

    void MainForm::btnImgSurfDetail_Click(System::Object^, System::EventArgs^) {
        if (!String::IsNullOrEmpty(mImgSurfDetailPath)) {
            this->SelectFileByVfsPath(mImgSurfDetailPath);
        }
    }

    void MainForm::btnImageExport_Click(System::Object^) {
        if (mSelectedFileHandle == kInvalidHandle) return;
        *mExtractionCtx = mex::ExtractionOptions::FromSettings(MEXSettings::Get());
        if (mRenderPanel && mRenderPanel->GetTextureMipPolicy()) {
            mExtractionCtx->txMipPolicy = *mRenderPanel->GetTextureMipPolicy();
        }
        mExtractionCtx->file = mSelectedFileHandle;
        mExtractionCtx->type = FileType::Texture;
        if (!this->EnsureExtractionOptions()) return;
        if (mRenderPanel && mRenderPanel->GetTextureMipPolicy()) {
            mExtractionCtx->txMipPolicy = *mRenderPanel->GetTextureMipPolicy();
        }
        this->ExtractTextureInteractive(*mExtractionCtx);
    }

    void MainForm::SetViewerWireframe(bool enable) {
        if (mRenderPanel) {
            mRenderPanel->SetShowWireframe(enable);
            this->UpdateViewportHud();
        }
    }

    void MainForm::SetViewerCollision(bool enable) {
        if (mRenderPanel) {
            mRenderPanel->SetShowCollision(enable);
            this->UpdateViewportHud();
        }
    }

    void MainForm::SetViewerGrid(bool enable) {
        if (mRenderPanel) {
            mRenderPanel->SetShowGrid(enable);
            this->UpdateViewportHud();
        }
    }

    void MainForm::SetViewerBones(bool enable) {
        if (mRenderPanel) {
            mRenderPanel->SetShowBones(enable);
            this->UpdateViewportHud();
        }
    }

    void MainForm::SetViewerLockRoot(bool enable) {
        this->SetViewerRootMotionMode(enable ? L"lock_full" : L"raw");
    }

    void MainForm::SetViewerRootMotionMode(String^ mode) {
        String^ lo = String::IsNullOrWhiteSpace(mode) ? L"raw" : mode->Trim()->ToLowerInvariant();
        int m = scast<int>(RootMotionMode::RawInPlace);
        if (lo == L"lock_full" || lo == L"lock_pos_tilt" || lo == L"lock_pos_and_tilt" || lo == L"lock" || lo == L"full" || lo == L"stable" || lo == L"1") {
            m = scast<int>(RootMotionMode::LockPosAndTilt);
        } else if (lo == L"lock_pos" || lo == L"lock_pos_only" || lo == L"pos" || lo == L"legacy" || lo == L"2") {
            m = scast<int>(RootMotionMode::LockPosOnly);
        } else if (lo == L"xform" || lo == L"apply_xform" || lo == L"world" || lo == L"walk" || lo == L"3") {
            m = scast<int>(RootMotionMode::ApplyXForm);
        }
        MEXSettings::Get().ui.lockRootMotion = (m == scast<int>(RootMotionMode::LockPosAndTilt) ||
                                                m == scast<int>(RootMotionMode::LockPosOnly));
        if (mRenderPanel) {
            mRenderPanel->SetRootMotionMode(m);
            this->UpdateViewportHud();
            this->RebuildSelectedBoneTimelineSeries();
            this->UpdateSelectedBoneMetricsUi();
        }
    }

    String^ MainForm::GetViewerRootMotionModeName() {
        if (!mRenderPanel) return L"raw";
        switch (scast<RootMotionMode>(mRenderPanel->GetRootMotionMode())) {
            case RootMotionMode::LockPosAndTilt: return L"lock_full";
            case RootMotionMode::LockPosOnly:    return L"lock_pos";
            case RootMotionMode::ApplyXForm:     return L"xform";
            default:                             return L"raw";
        }
    }

    void MainForm::SetViewerShadingMode(int mode) {
        if (mRenderPanel) {
            mRenderPanel->SetShadingMode(mode);
            this->UpdateViewportHud();
        }
    }

    static inline float QuatAbsDot(const quat& a, const quat& b) {
        return Clamp(std::fabs(a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z), 0.0f, 1.0f);
    }

    static CharString FormatCurveTag(const AttributeCurve* c) {
        if (!c || c->IsEmpty()) {
            return "-";
        }
        return "c" + std::to_string(scast<unsigned>(c->type)) +
               "d" + std::to_string(scast<unsigned>(c->degree)) +
               "/" + std::to_string(c->points.size());
    }

    static String^ ExtractFaceFXLangFromPath(const CharString& srcPath) {
        if (srcPath.empty()) return String::Empty;
        CharString lo = srcPath;
        for (char& c : lo) {
            if (c == '/') c = '\\';
            else c = scast<char>(std::tolower(scast<unsigned char>(c)));
        }
        const size_t pos = lo.find("facefx.");
        if (pos != CharString::npos) {
            const size_t start = pos + 7;
            const size_t end = lo.find('\\', start);
            const CharString lang = (end != CharString::npos) ? lo.substr(start, end - start) : lo.substr(start);
            if (!lang.empty()) {
                return ToNetString(lang);
            }
        }
        if (lo.find("facefx\\") != CharString::npos) {
            return L"default";
        }
        return String::Empty;
    }

    int MainForm::ResolveViewerBoneIndex(String^ boneNameOrIdx) {
        if (!mRenderPanel || String::IsNullOrWhiteSpace(boneNameOrIdx)) return -1;
        MetroModel* mdl = mRenderPanel->GetModel();
        if (!mdl || !mdl->IsAnimated() || !mdl->GetSkeleton()) return -1;
        const MetroSkeleton* skel = mdl->GetSkeleton();
        const size_t numBones = skel->GetNumBones();
        if (numBones == 0) return -1;

        String^ trimmed = boneNameOrIdx->Trim();
        int parsedIdx = -1;
        if (System::Int32::TryParse(trimmed, parsedIdx)) {
            return (parsedIdx >= 0 && scast<size_t>(parsedIdx) < numBones) ? parsedIdx : -1;
        }

        CharString nameUtf8 = NetToCharStr(trimmed);
        size_t found = skel->FindBone(nameUtf8);
        if (found != kInvalidValue && found < numBones) {
            return scast<int>(found);
        }

        // Case-insensitive substring fallback
        CharString queryLower = nameUtf8;
        for (char& c : queryLower) c = scast<char>(std::tolower(scast<unsigned char>(c)));
        for (size_t i = 0; i < numBones; ++i) {
            CharString bn = skel->GetBoneName(i);
            for (char& c : bn) c = scast<char>(std::tolower(scast<unsigned char>(c)));
            if (bn.find(queryLower) != CharString::npos) {
                return scast<int>(i);
            }
        }
        return -1;
    }

    void MainForm::PopulateBonesListUi() {
        if (!mModelInfoPanel || !mRenderPanel) return;
        MetroModel* mdl = mRenderPanel->GetModel();
        if (!mdl || !mdl->IsAnimated() || !mdl->GetSkeleton()) {
            mModelInfoPanel->SetBonesList(nullptr);
            return;
        }

        const MetroSkeleton* skel = mdl->GetSkeleton();
        const size_t numBones = skel->GetNumBones();
        const EvaluatedPose* pose = mRenderPanel->GetCurrentEvaluatedPose();
        const MetroMotion* motion = mRenderPanel->GetCurrentMotion();
        const bool isBodyClip = (motion != nullptr && pose != nullptr &&
                                 mRenderPanel->GetPartitionMode() == scast<int>(AnimPartitionMode::AllRaw));

        array<MetroEXControls::BoneListEntry^>^ entries = gcnew array<MetroEXControls::BoneListEntry^>(scast<int>(numBones));
        for (size_t i = 0; i < numBones; ++i) {
            MetroEXControls::BoneListEntry^ e = gcnew MetroEXControls::BoneListEntry();
            e->Index = scast<int>(i);
            e->Name = ToNetString(skel->GetBoneName(i));
            const BoneSection sec = skel->GetBoneSection(i);
            e->Section = scast<int>(sec);
            e->HasAnomaly = false;
            e->AnomalyTag = String::Empty;

            if (pose && i < pose->numBones) {
                const vec3& lp = pose->localPos[i];
                const vec3 wp = vec3(pose->worldPose[i][3]);
                if (!std::isfinite(lp.x) || !std::isfinite(lp.y) || !std::isfinite(lp.z) ||
                    !std::isfinite(wp.x) || !std::isfinite(wp.y) || !std::isfinite(wp.z)) {
                    e->HasAnomaly = true;
                    e->AnomalyTag = L"ERR_NAN";
                } else if (isBodyClip && sec == BoneSection::Face && !pose->boneDrivenByFaceFX[i]) {
                    const float deltaMm = Length(lp - skel->GetBonePosition(i)) * 1000.0f;
                    if (deltaMm > 5.0f) {
                        e->HasAnomaly = true;
                        e->AnomalyTag = L"WARN_FACE_OFFSET";
                    }
                }
            }
            entries[scast<int>(i)] = e;
        }

        mModelInfoPanel->SetBonesList(entries);
    }

    void MainForm::RebuildSelectedBoneTimelineSeries() {
        mSelectedBonePeakStepM = 0.0f;
        if (!mModelInfoPanel || !mRenderPanel) return;

        MetroModel* mdl = mRenderPanel->GetModel();
        const MetroMotion* motion = mRenderPanel->GetCurrentMotion();
        const int boneIdx = mRenderPanel->GetSelectedBoneIndex();

        if (!mdl || !mdl->IsAnimated() || !mdl->GetSkeleton() || !motion || boneIdx < 0) {
            mModelInfoPanel->SetBoneTimelineSeries(nullptr);
            return;
        }

        const MetroSkeleton* skel = mdl->GetSkeleton();
        if (scast<size_t>(boneIdx) >= skel->GetNumBones()) {
            mModelInfoPanel->SetBoneTimelineSeries(nullptr);
            return;
        }

        const float dur = motion->GetMotionTimeInSeconds();
        const size_t numFrames = motion->GetNumFrames();
        if (dur <= 1e-5f || numFrames < 2) {
            mModelInfoPanel->SetBoneTimelineSeries(nullptr);
            return;
        }

        const size_t numSamples = (numFrames > 240) ? 240 : numFrames;
        const float stepDt = dur / scast<float>(numSamples - 1);

        PoseEvalOptions opts;
        opts.partitionMode = scast<AnimPartitionMode>(mRenderPanel->GetPartitionMode());
        opts.explicitPartitionIdx = mRenderPanel->GetExplicitPartitionIndex();
        opts.lockRootMotion = mRenderPanel->GetLockRootMotion();
        opts.rootMotionMode = scast<RootMotionMode>(mRenderPanel->GetRootMotionMode());
        opts.evalDrivenBones = mRenderPanel->GetEvalDrivenBones();
        opts.baseFaceMotion = mRenderPanel->GetActiveBaseFaceMotion();
        opts.baseFaceTimeSec = 0.0f;
        opts.faceDeltaMotion = mRenderPanel->GetActiveFaceDeltaMotion();
        opts.faceDeltaTimeSec = mRenderPanel->GetFaceDeltaTime();
        const MetroFaceFX* fx = mRenderPanel->GetFaceFX();
        const int fxAnimIdx = mRenderPanel->GetFaceFXAnimIndex();
        if (fx && fx->IsLoaded() && fxAnimIdx >= 0 && scast<size_t>(fxAnimIdx) < fx->GetNumAnims()) {
            const FaceFXAnimInfo& fxInfo = fx->GetAnimInfo(scast<size_t>(fxAnimIdx));
            opts.faceFX = fx;
            opts.faceFxAnimIdx = fxAnimIdx;
            opts.faceFxTimeSec = fxInfo.startTime + mRenderPanel->GetFaceFXTime();
            opts.faceFxWeight = mRenderPanel->GetFaceFXWeight();
        }

        std::unique_ptr<EvaluatedPose> bindPose(new EvaluatedPose());
        std::unique_ptr<EvaluatedPose> curPose(new EvaluatedPose());
        MetroPoseEvaluator::EvaluateBindPose(skel, *bindPose);

        MetroEXControls::BoneTimelineSeries^ series = gcnew MetroEXControls::BoneTimelineSeries();
        series->DurationSec = dur;
        series->Times       = gcnew array<float>(scast<int>(numSamples));
        series->SpeedMps    = gcnew array<float>(scast<int>(numSamples));
        series->BindDeltaMm = gcnew array<float>(scast<int>(numSamples));
        series->PosX        = gcnew array<float>(scast<int>(numSamples));
        series->PosY        = gcnew array<float>(scast<int>(numSamples));
        series->PosZ        = gcnew array<float>(scast<int>(numSamples));
        series->AngVelDps   = gcnew array<float>(scast<int>(numSamples));
        series->AccelMps2   = gcnew array<float>(scast<int>(numSamples));

        const bool isRoot = (skel->GetBoneParentIdx(scast<size_t>(boneIdx)) == MetroBone::InvalidIdx);
        series->WarnThresholdSpeed = isRoot ? (0.18f * 30.0f) : (0.25f * 30.0f);
        series->WarnThresholdBindMm = (skel->GetBoneSection(scast<size_t>(boneIdx)) == BoneSection::Face) ? 5.0f : 0.0f;
        series->WarnThresholdAccel = isRoot ? 8.0f : 0.0f;

        vec3 prevWPos(0.0f);
        vec3 prevVel(0.0f);
        quat prevLRot(1.0f, 0.0f, 0.0f, 0.0f);
        float peakStep = 0.0f;

        for (size_t s = 0; s < numSamples; ++s) {
            const float t = (s == numSamples - 1) ? dur : (scast<float>(s) * stepDt);
            MetroPoseEvaluator::EvaluatePose(skel, motion, t, opts, *curPose);

            const vec3 wPos = vec3(curPose->worldPose[boneIdx][3]);
            const vec3 lPos = curPose->localPos[boneIdx];
            const quat lRot = curPose->localRot[boneIdx];

            const float bindDeltaMm = Length(lPos - bindPose->localPos[boneIdx]) * 1000.0f;
            float speedMps = 0.0f;
            float angVelDps = 0.0f;
            float accelMps2 = 0.0f;

            if (s > 0) {
                const vec3 dPos = wPos - prevWPos;
                const float stepM = Length(dPos);
                if (std::isfinite(stepM) && stepM > peakStep) {
                    peakStep = stepM;
                }
                if (stepDt > 1e-6f) {
                    const vec3 curVel = dPos / stepDt;
                    speedMps = stepM / stepDt;
                    const float dotQ = QuatAbsDot(prevLRot, lRot);
                    const float angDeg = Rad2Deg(2.0f * std::acosf(dotQ));
                    angVelDps = angDeg / stepDt;
                    if (s >= 2) {
                        accelMps2 = Length(curVel - prevVel) / stepDt;
                    }
                    prevVel = curVel;
                }
            }

            const int si = scast<int>(s);
            series->Times[si]       = t;
            series->SpeedMps[si]    = std::isfinite(speedMps) ? speedMps : 0.0f;
            series->BindDeltaMm[si] = std::isfinite(bindDeltaMm) ? bindDeltaMm : 0.0f;
            series->PosX[si]        = std::isfinite(wPos.x) ? wPos.x : 0.0f;
            series->PosY[si]        = std::isfinite(wPos.y) ? wPos.y : 0.0f;
            series->PosZ[si]        = std::isfinite(wPos.z) ? wPos.z : 0.0f;
            series->AngVelDps[si]   = std::isfinite(angVelDps) ? angVelDps : 0.0f;
            series->AccelMps2[si]   = std::isfinite(accelMps2) ? accelMps2 : 0.0f;

            prevWPos = wPos;
            prevLRot = lRot;
        }

        mSelectedBonePeakStepM = peakStep;
        mModelInfoPanel->SetBoneTimelineSeries(series);
        mModelInfoPanel->SetCurrentPlayheadTime(mRenderPanel->GetAnimationTime());
    }

    void MainForm::UpdateSelectedBoneMetricsUi() {
        if (!mModelInfoPanel || !mRenderPanel) return;
        const int boneIdx = mRenderPanel->GetSelectedBoneIndex();
        if (boneIdx < 0) {
            return;
        }

        MetroModel* mdl = mRenderPanel->GetModel();
        const EvaluatedPose* pose = mRenderPanel->GetCurrentEvaluatedPose();
        if (!mdl || !mdl->IsAnimated() || !mdl->GetSkeleton() || !pose || scast<size_t>(boneIdx) >= pose->numBones) {
            mModelInfoPanel->UpdateBoneMetrics(nullptr);
            return;
        }

        const MetroSkeleton* skel = mdl->GetSkeleton();
        const size_t bIdx = scast<size_t>(boneIdx);
        const MetroMotion* motion = mRenderPanel->GetCurrentMotion();

        MetroEXControls::BoneMetricsSnapshot^ snap = gcnew MetroEXControls::BoneMetricsSnapshot();
        snap->BoneIndex = boneIdx;
        snap->BoneName = ToNetString(skel->GetBoneName(bIdx));

        const size_t pIdx = skel->GetBoneParentIdx(bIdx);
        snap->ParentName = (pIdx != MetroBone::InvalidIdx && pIdx < skel->GetNumBones())
            ? ToNetString(skel->GetBoneName(pIdx))
            : L"(root)";
        snap->SectionName = ToNetString(MetroSkeleton::BoneSectionToName(skel->GetBoneSection(bIdx)));

        CharString partSummary;
        const auto& parts = skel->GetPartitions();
        for (size_t pi = 0; pi < parts.size(); ++pi) {
            if (bIdx < parts[pi].infl.size() && parts[pi].infl[bIdx] > 0) {
                if (!partSummary.empty()) partSummary += " ";
                partSummary += parts[pi].name + ":" + std::to_string(scast<unsigned>(parts[pi].infl[bIdx]));
            }
        }
        if (partSummary.empty()) partSummary = "-";
        if (pose->boneMaskedByPartition[bIdx])  partSummary += " [masked]";
        if (pose->boneDrivenByBaseFace[bIdx])   partSummary += " [base_face]";
        if (pose->boneDrivenByFaceDelta[bIdx])  partSummary += " [face_delta]";
        if (pose->boneDrivenByProcedural[bIdx]) partSummary += " [driven]";
        if (pose->boneDrivenByFaceFX[bIdx])     partSummary += " [FX]";
        snap->PartitionSummary = ToNetString(partSummary);

        if (motion != nullptr) {
            CharString curves = "Q:" + FormatCurveTag(motion->GetRotationCurve(bIdx)) +
                                " T:" + FormatCurveTag(motion->GetPositionCurve(bIdx)) +
                                " S:" + FormatCurveTag(motion->GetScaleCurve(bIdx));
            snap->CurveSummary = ToNetString(curves);
        } else {
            snap->CurveSummary = L"Bind pose";
        }

        const vec3& lp = pose->localPos[bIdx];
        const vec3 wp = vec3(pose->worldPose[bIdx][3]);
        const quat& lq = pose->localRot[bIdx];
        const vec3 eulerRad = QuatToEuler(lq);

        snap->LocalX = lp.x; snap->LocalY = lp.y; snap->LocalZ = lp.z;
        snap->WorldX = wp.x; snap->WorldY = wp.y; snap->WorldZ = wp.z;
        snap->QuatX = lq.x; snap->QuatY = lq.y; snap->QuatZ = lq.z; snap->QuatW = lq.w;
        snap->EulerX = std::isfinite(eulerRad.x) ? Rad2Deg(eulerRad.x) : 0.0f;
        snap->EulerY = std::isfinite(eulerRad.y) ? Rad2Deg(eulerRad.y) : 0.0f;
        snap->EulerZ = std::isfinite(eulerRad.z) ? Rad2Deg(eulerRad.z) : 0.0f;

        const vec3& bindP = skel->GetBonePosition(bIdx);
        const quat& bindQ = skel->GetBoneRotation(bIdx);
        snap->BindDeltaMm = Length(lp - bindP) * 1000.0f;
        const float dotBind = QuatAbsDot(lq, bindQ);
        snap->BindDeltaDeg = Rad2Deg(2.0f * std::acosf(dotBind));

        float linVel = 0.0f;
        float angVel = 0.0f;
        float linAccel = 0.0f;
        const EvaluatedPose* prevPose = mRenderPanel->GetPreviousEvaluatedPose();
        const EvaluatedPose* prev2Pose = mRenderPanel->GetPrevious2EvaluatedPose();
        const float dt = mRenderPanel->GetLastAnimDeltaTime();
        const float prevDt = mRenderPanel->GetLastPrevAnimDeltaTime();
        if (prevPose && bIdx < prevPose->numBones && dt > 1e-5f) {
            const vec3 prevWp = vec3(prevPose->worldPose[bIdx][3]);
            const vec3 curVelVec = (wp - prevWp) / dt;
            linVel = Length(curVelVec);
            const float dotPrev = QuatAbsDot(lq, prevPose->localRot[bIdx]);
            angVel = Rad2Deg(2.0f * std::acosf(dotPrev)) / dt;
            if (prev2Pose && bIdx < prev2Pose->numBones && prevDt > 1e-5f) {
                const vec3 prev2Wp = vec3(prev2Pose->worldPose[bIdx][3]);
                const vec3 prevVelVec = (prevWp - prev2Wp) / prevDt;
                const float avgDt = 0.5f * (dt + prevDt);
                if (avgDt > 1e-5f) {
                    linAccel = Length(curVelVec - prevVelVec) / avgDt;
                }
            }
        }
        snap->LinVelMps = std::isfinite(linVel) ? linVel : 0.0f;
        snap->AngVelDps = std::isfinite(angVel) ? angVel : 0.0f;
        snap->LinAccelMps2 = std::isfinite(linAccel) ? linAccel : 0.0f;
        snap->PeakStepM = mSelectedBonePeakStepM;

        mModelInfoPanel->UpdateBoneMetrics(snap);
    }

    void MainForm::RefreshFaceFXUi() {
        if (!mModelInfoPanel || !mRenderPanel) return;

        MetroModel* mdl = mRenderPanel->GetModel();
        const MetroSkeleton* skel = (mdl && mdl->IsAnimated()) ? mdl->GetSkeleton() : nullptr;
        const MetroFaceFX* fx = mRenderPanel->GetFaceFX();

        StringArray langs = skel ? MetroFaceFX::DiscoverAvailableLanguages(skel) : StringArray();
        array<String^>^ langArr = gcnew array<String^>(scast<int>(langs.size()));
        for (size_t i = 0; i < langs.size(); ++i) {
            langArr[scast<int>(i)] = ToNetString(langs[i]);
        }

        if (fx && fx->IsLoaded()) {
            mCurrentFaceFXLang = ExtractFaceFXLangFromPath(fx->GetSourcePath());
            String^ actorPath = ToNetString(fx->GetSourcePath());
            if (String::IsNullOrEmpty(actorPath)) {
                actorPath = ToNetString(fx->GetActorName());
            }

            mModelInfoPanel->SetFaceFXInfo(
                actorPath,
                langArr,
                mCurrentFaceFXLang,
                scast<int>(fx->GetMatchedBoneCount()),
                scast<int>(fx->GetNumMasterBones()));

            const size_t numAnims = fx->GetNumAnims();
            String^ uiKey = String::Concat(
                actorPath, L"|", mCurrentFaceFXLang, L"|",
                numAnims.ToString(), L"|",
                MetroFileSystem::Get().GetContentRevision().ToString());
            if (!String::Equals(mLastFaceFXUiKey, uiKey, StringComparison::Ordinal)) {
                const CharString activeLangStd = String::IsNullOrEmpty(mCurrentFaceFXLang) ? CharString() : NetToCharStr(mCurrentFaceFXLang);
                MyArray<bool> hasAudioFlags;
                MetroFaceFX::BatchQueryAudioInLang(*fx, activeLangStd, hasAudioFlags);
                int voicedCnt = 0;
                array<MetroEXControls::FaceFXAnimEntry^>^ animArr = gcnew array<MetroEXControls::FaceFXAnimEntry^>(scast<int>(numAnims));
                for (size_t i = 0; i < numAnims; ++i) {
                    const FaceFXAnimInfo& info = fx->GetAnimInfo(i);
                    MetroEXControls::FaceFXAnimEntry^ entry = gcnew MetroEXControls::FaceFXAnimEntry();
                    entry->Index = scast<int>(i);
                    entry->GroupName = ToNetString(info.groupName);
                    entry->AnimName = ToNetString(info.animName);
                    const float dur = info.endTime - info.startTime;
                    entry->DurationSec = (std::isfinite(dur) && dur > 0.0f) ? dur : 0.0f;
                    entry->HasAudio = (i < hasAudioFlags.size()) && hasAudioFlags[i];
                    if (entry->HasAudio) {
                        ++voicedCnt;
                    }
                    animArr[scast<int>(i)] = entry;
                }
                mFaceFXVoicedCount = voicedCnt;
                mModelInfoPanel->SetFaceFXAnims(animArr);
                mLastFaceFXUiKey = uiKey;
            }
            mModelInfoPanel->SelectFaceFXAnimSilently(mRenderPanel->GetFaceFXAnimIndex());
            mModelInfoPanel->SetFaceFXWeight(mRenderPanel->GetFaceFXWeight());
            mModelInfoPanel->UpdateFaceFXTimeline(mRenderPanel->GetFaceFXTime(), mRenderPanel->GetFaceFXDuration(), mRenderPanel->IsPlayingFaceFX());
        } else {
            mCurrentFaceFXLang = String::Empty;
            mLastFaceFXUiKey = String::Empty;
            mFaceFXVoicedCount = 0;
            mModelInfoPanel->SetFaceFXInfo(String::Empty, langArr, String::Empty, 0, 0);
            mModelInfoPanel->SetFaceFXAnims(nullptr);
            mModelInfoPanel->SetFaceFXWeight(mRenderPanel->GetFaceFXWeight());
            mModelInfoPanel->UpdateFaceFXTimeline(0.0f, 0.0f, false);
        }
        this->LoadFaceFXAudioForSelectedAnim();
    }

    void MainForm::ShutdownFaceFXAudio() {
        if (mFaceFXAudioEngine) {
            mFaceFXAudioEngine->Unload();
            delete mFaceFXAudioEngine;
            mFaceFXAudioEngine = nullptr;
        }
        mFaceFXAudioLoaded = false;
        mFaceFXAudioPath = String::Empty;
        mLastFaceFXSyncTime = 0.0f;
    }

    void MainForm::StopFaceFXAudio() {
        if (mFaceFXAudioEngine) {
            mFaceFXAudioEngine->Stop();
        }
        mLastFaceFXSyncTime = 0.0f;
    }

    static String^ ExtractSoundLangTagFromVfsPath(String^ vfsPath) {
        if (String::IsNullOrEmpty(vfsPath)) return String::Empty;
        String^ lo = vfsPath->ToLowerInvariant()->Replace(L'/', L'\\');
        int idx = lo->IndexOf(L"sounds.");
        if (idx >= 0) {
            int start = idx + 7;
            int slash = lo->IndexOf(L'\\', start);
            if (slash > start) {
                return lo->Substring(start, slash - start);
            }
        }
        return String::Empty;
    }

    void MainForm::LoadFaceFXAudioForSelectedAnim() {
        if (!mFaceFXAudioEngine) {
            mFaceFXAudioEngine = new WaveOutAudioEngine();
        }
        mFaceFXAudioEngine->Unload();
        mFaceFXAudioLoaded = false;
        mFaceFXAudioPath = String::Empty;
        mLastFaceFXSyncTime = 0.0f;

        if (!mRenderPanel) return;
        const MetroFaceFX* fx = mRenderPanel->GetFaceFX();
        const int animIdx = mRenderPanel->GetFaceFXAnimIndex();
        if (!fx || !fx->IsLoaded() || animIdx < 0 || scast<size_t>(animIdx) >= fx->GetNumAnims()) {
            if (mModelInfoPanel) {
                mModelInfoPanel->SetFaceFXAudioState(
                    mFaceFXAudioEnabled,
                    mFaceFXAudioVolume,
                    MetroEXControls::UiStrings::T(L"Voice: select a FaceFX clip", L"Озвучка: выберите реплику FaceFX"),
                    false);
            }
            return;
        }

        const FaceFXAnimInfo& info = fx->GetAnimInfo(scast<size_t>(animIdx));
        CharString prefLang = String::IsNullOrEmpty(mCurrentFaceFXLang) ? CharString() : NetToCharStr(mCurrentFaceFXLang);
        CharString resolvedPath;
        const MyHandle h = MetroFaceFX::ResolveAudioHandle(info.groupName, info.animName, prefLang, &resolvedPath);
        if (h != kInvalidHandle) {
            MemStream stream = MetroFileSystem::Get().OpenFileStream(h);
            if (stream) {
                MetroSound snd;
                BytesArray wav;
                if (snd.LoadFromData(stream) && snd.GetWAVE(wav) && mFaceFXAudioEngine->LoadWavBuffer(wav)) {
                    mFaceFXAudioEngine->SetVolume(scast<float>(mFaceFXAudioVolume) / 100.0f);
                    mFaceFXAudioEngine->SetMuted(!mFaceFXAudioEnabled);
                    mFaceFXAudioLoaded = true;
                    mFaceFXAudioPath = ToNetString(resolvedPath);
                }
            }
        }

        if (mModelInfoPanel) {
            if (mFaceFXAudioLoaded) {
                String^ fileName = System::IO::Path::GetFileName(mFaceFXAudioPath);
                String^ langTag = ExtractSoundLangTagFromVfsPath(mFaceFXAudioPath);
                double dur = mFaceFXAudioEngine->GetDurationSeconds();
                String^ status = String::IsNullOrEmpty(langTag)
                    ? String::Format(System::Globalization::CultureInfo::InvariantCulture, L"\u266A {0} ({1:F1}s)", fileName, dur)
                    : String::Format(System::Globalization::CultureInfo::InvariantCulture, L"\u266A [{0}] {1} ({2:F1}s)", langTag, fileName, dur);
                mModelInfoPanel->SetFaceFXAudioState(mFaceFXAudioEnabled, mFaceFXAudioVolume, status, true);
            } else {
                String^ noAudMsg = String::IsNullOrEmpty(mCurrentFaceFXLang)
                    ? MetroEXControls::UiStrings::T(L"No voice audio for this clip", L"Нет озвучки для этой реплики")
                    : String::Format(
                        MetroEXControls::UiStrings::T(L"No [{0}] voice audio for this clip", L"Нет озвучки [{0}] для этой реплики"),
                        mCurrentFaceFXLang);
                mModelInfoPanel->SetFaceFXAudioState(
                    mFaceFXAudioEnabled,
                    mFaceFXAudioVolume,
                    noAudMsg,
                    false);
            }
        }
    }

    void MainForm::SyncFaceFXAudioPlayback(bool forceSeek) {
        if (!mFaceFXAudioEngine || !mRenderPanel) return;
        mFaceFXAudioEngine->PollPlaybackEnd();

        const bool playing = mRenderPanel->IsPlayingFaceFX();
        if (!playing || !mFaceFXAudioEnabled || !mFaceFXAudioLoaded) {
            if (mFaceFXAudioEngine->IsPlaying() || mFaceFXAudioEngine->IsPaused()) {
                mFaceFXAudioEngine->Stop();
            }
            mLastFaceFXSyncTime = mRenderPanel->GetFaceFXTime();
            return;
        }

        const float fxTime = mRenderPanel->GetFaceFXTime();
        const bool looped = (fxTime + 0.12f < mLastFaceFXSyncTime);
        mLastFaceFXSyncTime = fxTime;

        const double audioDur = mFaceFXAudioEngine->GetDurationSeconds();
        if (forceSeek || looped) {
            if (fxTime < scast<float>(audioDur) - 0.03f) {
                mFaceFXAudioEngine->SetVolume(scast<float>(mFaceFXAudioVolume) / 100.0f);
                mFaceFXAudioEngine->SetMuted(false);
                mFaceFXAudioEngine->SeekSeconds(scast<double>(fxTime));
                mFaceFXAudioEngine->Play();
            } else {
                mFaceFXAudioEngine->Stop();
            }
        }
    }

    void MainForm::SetViewerFaceFXAudioEnabled(bool enable) {
        mFaceFXAudioEnabled = enable;
        MEXSettings::Get().ui.faceFxAudioEnabled = enable;
        MEXSettings::Get().Save();
        mex::TelemetryLog::Get().PushUiAction("FaceFXAudio", enable ? "ON" : "OFF");
        if (mFaceFXAudioEngine) {
            mFaceFXAudioEngine->SetMuted(!enable);
        }
        if (mModelInfoPanel) {
            String^ status = String::Empty;
            if (mFaceFXAudioLoaded) {
                String^ fileName = System::IO::Path::GetFileName(mFaceFXAudioPath);
                String^ langTag = ExtractSoundLangTagFromVfsPath(mFaceFXAudioPath);
                double dur = mFaceFXAudioEngine ? mFaceFXAudioEngine->GetDurationSeconds() : 0.0;
                status = String::IsNullOrEmpty(langTag)
                    ? String::Format(System::Globalization::CultureInfo::InvariantCulture, L"\u266A {0} ({1:F1}s)", fileName, dur)
                    : String::Format(System::Globalization::CultureInfo::InvariantCulture, L"\u266A [{0}] {1} ({2:F1}s)", langTag, fileName, dur);
            } else if (mRenderPanel && mRenderPanel->GetFaceFXAnimIndex() >= 0) {
                status = MetroEXControls::UiStrings::T(L"No matching voice audio in VFS", L"Нет озвучки для этой реплики");
            }
            mModelInfoPanel->SetFaceFXAudioState(mFaceFXAudioEnabled, mFaceFXAudioVolume, status, mFaceFXAudioLoaded);
        }
        this->SyncFaceFXAudioPlayback(true);
    }

    void MainForm::SetViewerFaceFXAudioVolume(int volumePct) {
        if (volumePct < 0) volumePct = 0;
        if (volumePct > 100) volumePct = 100;
        mFaceFXAudioVolume = volumePct;
        MEXSettings::Get().ui.faceFxAudioVolume = volumePct;
        MEXSettings::Get().Save();
        if (mFaceFXAudioEngine) {
            mFaceFXAudioEngine->SetVolume(scast<float>(volumePct) / 100.0f);
        }
        if (mModelInfoPanel) {
            String^ status = String::Empty;
            if (mFaceFXAudioLoaded) {
                String^ fileName = System::IO::Path::GetFileName(mFaceFXAudioPath);
                String^ langTag = ExtractSoundLangTagFromVfsPath(mFaceFXAudioPath);
                double dur = mFaceFXAudioEngine ? mFaceFXAudioEngine->GetDurationSeconds() : 0.0;
                status = String::IsNullOrEmpty(langTag)
                    ? String::Format(System::Globalization::CultureInfo::InvariantCulture, L"\u266A {0} ({1:F1}s)", fileName, dur)
                    : String::Format(System::Globalization::CultureInfo::InvariantCulture, L"\u266A [{0}] {1} ({2:F1}s)", langTag, fileName, dur);
            } else if (mRenderPanel && mRenderPanel->GetFaceFXAnimIndex() >= 0) {
                status = MetroEXControls::UiStrings::T(L"No matching voice audio in VFS", L"Нет озвучки для этой реплики");
            }
            mModelInfoPanel->SetFaceFXAudioState(mFaceFXAudioEnabled, mFaceFXAudioVolume, status, mFaceFXAudioLoaded);
        }
    }

    void MainForm::SetViewerFaceFXAutoPlay(bool enable) {
        MEXSettings::Get().ui.faceFxAutoPlay = enable;
        MEXSettings::Get().Save();
        if (mModelInfoPanel) {
            mModelInfoPanel->FaceFXAutoPlay = enable;
        }
        mex::TelemetryLog::Get().PushUiAction("FaceFXAutoPlay", enable ? "ON" : "OFF");
    }

    bool MainForm::GetViewerFaceFXAutoPlay() {
        return MEXSettings::Get().ui.faceFxAutoPlay;
    }

    bool MainForm::SetViewerBoneFollowFocus(bool enable, String^ boneNameOrIdx) {
        if (!mRenderPanel) return false;
        if (!enable) {
            mRenderPanel->ClearBoneFollowFocus();
            this->UpdateViewportHud();
            return true;
        }
        int idx = mRenderPanel->GetSelectedBoneIndex();
        if (!String::IsNullOrWhiteSpace(boneNameOrIdx)) {
            const int resolved = this->ResolveViewerBoneIndex(boneNameOrIdx);
            if (resolved >= 0) idx = resolved;
        }
        const bool ok = mRenderPanel->SetBoneFollowFocus(true, idx);
        if (ok) {
            if (mModelInfoPanel) {
                mModelInfoPanel->SelectBoneSilently(idx);
                mModelInfoPanel->SetBoneFocusLockActive(true);
            }
            this->RebuildSelectedBoneTimelineSeries();
            this->UpdateSelectedBoneMetricsUi();
            this->UpdateViewportHud();
        }
        return ok;
    }

    bool MainForm::GetViewerBoneFollowFocus() {
        return mRenderPanel != nullptr && mRenderPanel->IsBoneFollowFocusActive();
    }

    void MainForm::SetViewerAutoSwitchObjectsToTextures(bool enable) {
        MEXSettings::Get().ui.autoSwitchObjectsToTextures = enable;
        MEXSettings::Get().Save();
    }

    bool MainForm::GetViewerAutoSwitchObjectsToTextures() {
        return MEXSettings::Get().ui.autoSwitchObjectsToTextures;
    }

    void MainForm::SetViewerProjectionOrtho(bool ortho) {
        if (mRenderPanel) {
            mRenderPanel->SetProjectionOrtho(ortho);
            this->UpdateViewportHud();
        }
    }

    void MainForm::SetViewerBoneNames(bool show) {
        if (mRenderPanel) {
            mRenderPanel->SetShowBoneNames(show);
            if (mModelInfoPanel) {
                mModelInfoPanel->SetShowBoneNames(mRenderPanel->GetShowBoneNames());
            }
            this->UpdateViewportHud();
        }
    }

    void MainForm::SetViewerBoneSectionMask(uint32_t mask) {
        if (mRenderPanel) {
            mRenderPanel->SetBoneSectionMask(mask);
            if (mModelInfoPanel) {
                mModelInfoPanel->SetSectionMask(mRenderPanel->GetBoneSectionMask());
            }
            this->UpdateViewportHud();
        }
    }

    bool MainForm::SetViewerSelectedBone(String^ boneNameOrIdx) {
        if (!mRenderPanel) return false;
        if (String::IsNullOrWhiteSpace(boneNameOrIdx) ||
            String::Equals(boneNameOrIdx->Trim(), L"-1", StringComparison::Ordinal) ||
            String::Equals(boneNameOrIdx->Trim(), L"none", StringComparison::OrdinalIgnoreCase)) {
            mRenderPanel->SetSelectedBoneIndex(-1);
            if (mModelInfoPanel) {
                mModelInfoPanel->SelectBoneSilently(-1);
                mModelInfoPanel->UpdateBoneMetrics(nullptr);
                mModelInfoPanel->SetBoneTimelineSeries(nullptr);
            }
            return true;
        }
        const int idx = this->ResolveViewerBoneIndex(boneNameOrIdx);
        if (idx < 0) return false;
        const bool wasSame = (mRenderPanel->GetSelectedBoneIndex() == idx);
        mRenderPanel->SetSelectedBoneIndex(idx);
        if (wasSame) {
            this->mRenderPanel_BoneSelectionChanged(idx);
        }
        return true;
    }

    bool MainForm::FocusViewerBone(String^ boneNameOrIdx) {
        if (!mRenderPanel) return false;
        const int idx = this->ResolveViewerBoneIndex(boneNameOrIdx);
        if (idx < 0) return false;
        const bool ok = mRenderPanel->FocusBone(idx);
        if (ok) {
            if (mModelInfoPanel) {
                mModelInfoPanel->SelectBoneSilently(idx);
            }
            this->RebuildSelectedBoneTimelineSeries();
            this->UpdateSelectedBoneMetricsUi();
            this->UpdateViewportHud();
        }
        return ok;
    }

    void MainForm::SetViewerPartitionMode(String^ modeOrPartName) {
        if (!mRenderPanel) return;
        int mode = 0;
        int explicitPartIdx = -1;

        String^ s = String::IsNullOrWhiteSpace(modeOrPartName) ? L"auto" : modeOrPartName->Trim();
        String^ lo = s->ToLowerInvariant();

        if (lo == L"auto" || lo == L"autoengine" || lo == L"auto_engine" || lo == L"auto (engine)" || lo == L"0") {
            mode = 0;
        } else if (lo == L"raw" || lo == L"all" || lo == L"allraw" || lo == L"all_raw" || lo == L"all raw" || lo == L"1") {
            mode = 1;
        } else if (lo == L"delta" || lo == L"delta_face" || lo == L"deltaretargetface" || lo == L"delta_retarget_face" || lo == L"delta-retarget face" || lo == L"2") {
            mode = 2;
        } else {
            String^ partQuery = s;
            if (lo->StartsWith(L"part:")) {
                partQuery = s->Substring(5)->Trim();
            }
            MetroModel* mdl = mRenderPanel->GetModel();
            const MetroSkeleton* skel = (mdl && mdl->IsAnimated()) ? mdl->GetSkeleton() : nullptr;
            if (skel) {
                int pIdx = skel->FindPartition(NetToCharStr(partQuery));
                if (pIdx < 0) {
                    int parsed = -1;
                    if (System::Int32::TryParse(partQuery, parsed) && parsed >= 0 && scast<size_t>(parsed) < skel->GetNumPartitions()) {
                        pIdx = parsed;
                    }
                }
                if (pIdx >= 0) {
                    mode = 3;
                    explicitPartIdx = pIdx;
                }
            }
        }

        mRenderPanel->SetPartitionMode(mode, explicitPartIdx);
        if (mModelInfoPanel) {
            mModelInfoPanel->SetPartitionSelection(mode, explicitPartIdx);
        }
        this->PopulateBonesListUi();
        this->RebuildSelectedBoneTimelineSeries();
        this->UpdateSelectedBoneMetricsUi();
        this->UpdateViewportHud();
    }

    void MainForm::SetViewerEvalDrivenBones(bool eval) {
        if (mRenderPanel) {
            mRenderPanel->SetEvalDrivenBones(eval);
            if (mModelInfoPanel) {
                mModelInfoPanel->SetEvalDrivenBones(eval);
            }
            this->RebuildSelectedBoneTimelineSeries();
            this->UpdateSelectedBoneMetricsUi();
            this->UpdateViewportHud();
        }
    }

    void MainForm::SetViewerFaceBaseMode(String^ mode) {
        if (!mRenderPanel) return;
        String^ lo = String::IsNullOrWhiteSpace(mode) ? L"auto" : mode->Trim()->ToLowerInvariant();
        int m = 0;
        if (lo == L"off" || lo == L"bind" || lo == L"raw" || lo == L"raw_bind" || lo == L"off (raw bind)" || lo == L"1" || lo == L"false") {
            m = 1;
        }
        mRenderPanel->SetFaceBaseMode(m);
        this->PopulateBonesListUi();
        this->RebuildSelectedBoneTimelineSeries();
        this->UpdateSelectedBoneMetricsUi();
        this->UpdateViewportHud();
    }

    void MainForm::SetViewerApplyMotionSubst(bool apply) {
        if (!mRenderPanel) return;
        mRenderPanel->SetApplyMotionSubst(apply);
        this->UpdateMotionSubstBannerUi();
        this->PopulateBonesListUi();
        this->RebuildSelectedBoneTimelineSeries();
        this->UpdateSelectedBoneMetricsUi();
        this->UpdateViewportHud();
    }

    void MainForm::SetViewerEnableFaceDelta(bool enable) {
        if (!mRenderPanel) return;
        mRenderPanel->SetEnableFaceDelta(enable);
        this->PopulateBonesListUi();
        this->RebuildSelectedBoneTimelineSeries();
        this->UpdateSelectedBoneMetricsUi();
        this->UpdateViewportHud();
    }

    void MainForm::SetViewerFaceDeltaTime(float seconds) {
        if (!mRenderPanel) return;
        mRenderPanel->SetFaceDeltaTime(seconds);
        this->UpdateSelectedBoneMetricsUi();
    }

    void MainForm::SetViewerMotionCategory(String^ category) {
        if (mModelInfoPanel) {
            mModelInfoPanel->MotionCategoryFilter = category ? category : L"all";
        }
    }

    void MainForm::SetViewerMotionGeneration(String^ generation) {
        if (mModelInfoPanel) {
            mModelInfoPanel->MotionGenerationFilter = generation ? generation : L"all";
        }
    }

    void MainForm::SetViewerUsePatchedMotions(bool enable) {
        MetroFileSystem& mfs = MetroFileSystem::Get();
        if (mfs.GetPatchedFileCount() == 0) {
            const fs::path defaultDir = mex::LegacyMotionPatchManager::GetDefaultPatchDir(mex::LegacyMotionPatchManager::GetExecutableDir());
            mex::LegacyMotionPatchManager::ActivateExistingPatchOverlay(defaultDir, enable);
        } else {
            mfs.SetPatchOverlayEnabled(enable);
        }
        MEXSettings::Get().legacyPatch.usePatchedMotions = enable;
        this->RefreshLegacyPatchOverlayUi();
    }

    bool MainForm::GetViewerUsePatchedMotions() {
        return MetroFileSystem::Get().IsPatchOverlayEnabled();
    }

    void MainForm::UpdatePatchOverlayMenuUi() {
        const MetroFileSystem& mfs = MetroFileSystem::Get();
        const size_t patchCount = mfs.GetPatchedFileCount();
        const bool enabled = mfs.IsPatchOverlayEnabled();
        if (this->usePatchedMotionsToolStripMenuItem) {
            this->usePatchedMotionsToolStripMenuItem->Checked = (patchCount > 0 && enabled);
            this->usePatchedMotionsToolStripMenuItem->Enabled = (patchCount > 0);
            if (patchCount > 0) {
                this->usePatchedMotionsToolStripMenuItem->Text = String::Format(
                    MetroEXControls::UiStrings::T(
                        L"Use Patched Legacy Motions ({0} files, Local Overlay)",
                        L"Использовать патч Legacy-анимаций ({0} файлов, оверлей)"),
                    patchCount);
            } else {
                this->usePatchedMotionsToolStripMenuItem->Text = MetroEXControls::UiStrings::T(
                    L"Use Patched Legacy Motions (No local patch cache)",
                    L"Использовать патч Legacy-анимаций (нет локального кэша)");
            }
        }
    }

    void MainForm::UpdateLegacyMotionBannerUi() {
        if (!mModelInfoPanel) return;
        const MetroFileSystem& mfs = MetroFileSystem::Get();
        const size_t patchCount = mfs.GetPatchedFileCount();
        const bool hasCache = (patchCount > 0);
        const bool overlayOn = mfs.IsPatchOverlayEnabled();

        MetroModel* mdl = mRenderPanel ? mRenderPanel->GetModel() : nullptr;
        const MetroMotion* mot = mRenderPanel ? mRenderPanel->GetCurrentMotion() : nullptr;

        if (!mdl || !mdl->IsAnimated() || mdl->GetNumMotions() == 0) {
            mModelInfoPanel->SetLegacyBannerState(false, 0, String::Empty, String::Empty, hasCache, overlayOn);
            return;
        }

        if (mot != nullptr) {
            int activeIdx = mRenderPanel->GetResolvedMotionIndex();
            if (activeIdx < 0) activeIdx = mRenderPanel->GetCurrentMotionIndex();
            const MyHandle h = (activeIdx >= 0 && scast<size_t>(activeIdx) < mdl->GetNumMotions())
                ? mdl->GetMotionFileHandle(scast<size_t>(activeIdx))
                : kInvalidHandle;
            const bool hasPatchForClip = (h != kInvalidHandle) && mfs.HasPatchedFile(h);
            const bool loadedFromOverlay = mot->IsLoadedFromPatchOverlay();
            const bool isLegacy = mot->IsLegacy30Fps();
            const fs::path patchDiskPath = hasPatchForClip ? mfs.GetPatchedDiskPath(h) : mfs.GetPatchOverlayRoot();

            if (loadedFromOverlay) {
                String^ tip = L"Overlaid from local folder (original Metro 2033 Redux VFX is NOT modified):\r\n" + PathToString(patchDiskPath);
                mModelInfoPanel->SetLegacyBannerState(true, 2, L"LOCAL PATCH OVERLAY (not original VFX)", tip, hasCache, overlayOn);
                return;
            }
            if (hasPatchForClip && !overlayOn) {
                String^ tip = L"Viewing original unmodified Redux VFX. Click 'Patch: OFF (View Patched)' to compare against local patch:\r\n" + PathToString(patchDiskPath);
                mModelInfoPanel->SetLegacyBannerState(true, 1, L"ORIGINAL GAME VFX (local patch paused)", tip, hasCache, overlayOn);
                return;
            }
            if (isLegacy) {
                const mex::LegacyMotionDeadzoneDiag dz = mex::AnalyzeLegacyMotionDeadzone(*mot, mdl->GetSkeleton());
                if (dz.hasDeadzone) {
                    String^ title = String::Format(
                        System::Globalization::CultureInfo::InvariantCulture,
                        L"Legacy 30fps (2010): w~=0 on {0} (~{1:F1}mm)",
                        ToNetString(dz.worstBoneName),
                        dz.estimatedFootWobbleMm);
                    String^ tip = L"Metro 2033 (2010) 30 FPS dropped-w quantization artifact detected.\r\n"
                                  L"Click 'Fix...' to repair locally into patches\\m33_legacy_motions\\ (original game files untouched).";
                    mModelInfoPanel->SetLegacyBannerState(true, 1, title, tip, hasCache, overlayOn);
                    return;
                }
                String^ tip = L"Legacy 30 FPS motion ported from Metro 2033 (2010). Currently reading original Redux VFX.";
                mModelInfoPanel->SetLegacyBannerState(true, 0, L"Legacy 30fps (2010) - original game VFX", tip, hasCache, overlayOn);
                return;
            }
            mModelInfoPanel->SetLegacyBannerState(false, 0, String::Empty, String::Empty, hasCache, overlayOn);
            return;
        }

        if (hasCache) {
            String^ title = overlayOn
                ? L"LOCAL PATCH OVERLAY ON (patches\\m33_legacy_motions\\)"
                : L"ORIGINAL GAME VFX (local patch cache paused)";
            String^ tip = L"Non-destructive local patch cache (" + patchCount.ToString() + L" files):\r\n" +
                          PathToString(mfs.GetPatchOverlayRoot());
            mModelInfoPanel->SetLegacyBannerState(true, overlayOn ? 2 : 0, title, tip, hasCache, overlayOn);
        } else {
            mModelInfoPanel->SetLegacyBannerState(false, 0, String::Empty, String::Empty, false, overlayOn);
        }
    }

    void MainForm::RefreshLegacyPatchOverlayUi() {
        this->UpdatePatchOverlayMenuUi();

        const MetroFileSystem& mfs = MetroFileSystem::Get();
        const bool overlayOn = mfs.IsPatchOverlayEnabled();

        if (mRenderPanel) {
            MetroModel* mdl = mRenderPanel->GetModel();
            if (mdl && mdl->IsAnimated()) {
                mRenderPanel->ReloadActiveMotionPreservingTime();
                if (mModelInfoPanel) {
                    const size_t n = mdl->GetNumMotions();
                    array<bool>^ flags = gcnew array<bool>(scast<int>(n));
                    for (size_t i = 0; i < n; ++i) {
                        flags[scast<int>(i)] = mdl->IsMotionPatched(i);
                    }
                    mModelInfoPanel->UpdateMotionPatchStates(flags, overlayOn);
                }
                this->PopulateBonesListUi();
                this->RebuildSelectedBoneTimelineSeries();
                this->UpdateSelectedBoneMetricsUi();
            }
        }
        this->UpdateMotionSubstBannerUi();
        this->UpdateLegacyMotionBannerUi();
        this->UpdateViewportHud();
    }

    void MainForm::OpenLegacyMotionRepairDialog() {
        DlgRepairLegacyMotions dlg;
        dlg.Icon = this->Icon;
        dlg.PatchOverlayUpdated += gcnew System::Action(this, &MainForm::OnRepairDialogOverlayUpdated);
        dlg.ShowDialog(this);
        if (dlg.PatchStateChanged) {
            this->RefreshLegacyPatchOverlayUi();
        }
    }

    void MainForm::OnRepairDialogOverlayUpdated() {
        this->RefreshLegacyPatchOverlayUi();
    }

    String^ MainForm::GetViewerFaceBaseModeName() {
        if (!mRenderPanel) return L"auto";
        return (mRenderPanel->GetFaceBaseMode() == 1) ? L"off" : L"auto";
    }

    String^ MainForm::GetViewerMotionCategoryName() {
        return mModelInfoPanel ? mModelInfoPanel->MotionCategoryFilter : L"all";
    }

    String^ MainForm::GetViewerMotionGenerationName() {
        return mModelInfoPanel ? mModelInfoPanel->MotionGenerationFilter : L"all";
    }

    void MainForm::UpdateMotionSubstBannerUi() {
        if (!mModelInfoPanel || !mRenderPanel) return;
        MetroModel* mdl = mRenderPanel->GetModel();
        const int selIdx = mRenderPanel->GetCurrentMotionIndex();
        const int resIdx = mRenderPanel->GetResolvedMotionIndex();
        if (mdl && mdl->IsAnimated() && selIdx >= 0 && resIdx >= 0 && selIdx != resIdx &&
            scast<size_t>(selIdx) < mdl->GetNumMotions() && scast<size_t>(resIdx) < mdl->GetNumMotions()) {
            mModelInfoPanel->SetActiveSubstInfo(
                ToNetString(mdl->GetMotionName(scast<size_t>(selIdx))),
                ToNetString(mdl->GetMotionName(scast<size_t>(resIdx))));
        } else {
            mModelInfoPanel->SetActiveSubstInfo(String::Empty, String::Empty);
        }
    }

    bool MainForm::SetViewerFaceFXActor(String^ langOrVfsPath) {
        if (!mRenderPanel) return false;
        const bool ok = mRenderPanel->LoadFaceFXActor(langOrVfsPath);
        this->RefreshFaceFXUi();
        this->RebuildSelectedBoneTimelineSeries();
        this->UpdateSelectedBoneMetricsUi();
        return ok;
    }

    bool MainForm::SetViewerFaceFXAnim(String^ animNameOrIdx) {
        if (!mRenderPanel) return false;
        const MetroFaceFX* fx = mRenderPanel->GetFaceFX();
        if (!fx || !fx->IsLoaded()) return false;

        if (String::IsNullOrWhiteSpace(animNameOrIdx) ||
            String::Equals(animNameOrIdx->Trim(), L"-1", StringComparison::Ordinal) ||
            String::Equals(animNameOrIdx->Trim(), L"none", StringComparison::OrdinalIgnoreCase)) {
            mRenderPanel->SelectFaceFXAnim(-1);
            this->LoadFaceFXAudioForSelectedAnim();
            if (mModelInfoPanel) {
                mModelInfoPanel->SelectFaceFXAnimSilently(-1);
                mModelInfoPanel->UpdateFaceFXTimeline(0.0f, 0.0f, false);
            }
            this->UpdateSelectedBoneMetricsUi();
            return true;
        }

        String^ trimmed = animNameOrIdx->Trim();
        int idx = -1;
        int parsed = -1;
        if (System::Int32::TryParse(trimmed, parsed)) {
            if (parsed >= 0 && scast<size_t>(parsed) < fx->GetNumAnims()) {
                idx = parsed;
            }
        } else {
            String^ normQuery = trimmed->Replace(L" / ", L"\\")->Replace(L"/", L"\\");
            idx = fx->FindAnim(NetToCharStr(normQuery));
            if (idx < 0) {
                // Case-insensitive substring fallback over group/anim
                CharString qLo = NetToCharStr(trimmed);
                for (char& c : qLo) c = scast<char>(std::tolower(scast<unsigned char>(c)));
                const size_t numAnims = fx->GetNumAnims();
                for (size_t i = 0; i < numAnims; ++i) {
                    const FaceFXAnimInfo& info = fx->GetAnimInfo(i);
                    CharString full = info.groupName + "/" + info.animName;
                    for (char& c : full) c = scast<char>(std::tolower(scast<unsigned char>(c)));
                    if (full.find(qLo) != CharString::npos) {
                        idx = scast<int>(i);
                        break;
                    }
                }
            }
        }

        if (idx < 0) return false;
        const bool ok = mRenderPanel->SelectFaceFXAnim(idx);
        if (ok) {
            this->LoadFaceFXAudioForSelectedAnim();
            if (mModelInfoPanel) {
                mModelInfoPanel->SelectFaceFXAnimSilently(idx);
                mModelInfoPanel->UpdateFaceFXTimeline(
                    mRenderPanel->GetFaceFXTime(),
                    mRenderPanel->GetFaceFXDuration(),
                    mRenderPanel->IsPlayingFaceFX());
            }
            this->SyncFaceFXAudioPlayback(true);
        }
        this->RebuildSelectedBoneTimelineSeries();
        this->UpdateSelectedBoneMetricsUi();
        return ok;
    }

    void MainForm::SetViewerFaceFXPlay(bool play) {
        if (!mRenderPanel) return;
        if (play && mRenderPanel->GetFaceFXAnimIndex() < 0) {
            const MetroFaceFX* fx = mRenderPanel->GetFaceFX();
            if (fx && fx->IsLoaded() && fx->GetNumAnims() > 0) {
                mRenderPanel->SelectFaceFXAnim(0);
                this->LoadFaceFXAudioForSelectedAnim();
                if (mModelInfoPanel) {
                    mModelInfoPanel->SelectFaceFXAnimSilently(0);
                }
            }
        }
        mRenderPanel->PlayFaceFX(play);
        this->SyncFaceFXAudioPlayback(true);
        if (mModelInfoPanel) {
            mModelInfoPanel->UpdateFaceFXTimeline(
                mRenderPanel->GetFaceFXTime(),
                mRenderPanel->GetFaceFXDuration(),
                mRenderPanel->IsPlayingFaceFX());
        }
    }

    void MainForm::SetViewerFaceFXTime(float seconds) {
        if (!mRenderPanel) return;
        mRenderPanel->SetFaceFXTime(seconds);
        this->SyncFaceFXAudioPlayback(true);
        if (mModelInfoPanel) {
            mModelInfoPanel->UpdateFaceFXTimeline(
                mRenderPanel->GetFaceFXTime(),
                mRenderPanel->GetFaceFXDuration(),
                mRenderPanel->IsPlayingFaceFX());
        }
        this->UpdateSelectedBoneMetricsUi();
    }

    void MainForm::SetViewerFaceFXWeight(float weight01) {
        if (!mRenderPanel) return;
        mRenderPanel->SetFaceFXWeight(weight01);
        if (mModelInfoPanel) {
            mModelInfoPanel->SetFaceFXWeight(mRenderPanel->GetFaceFXWeight());
        }
        this->UpdateSelectedBoneMetricsUi();
    }

    void MainForm::SetViewerInspectorTab(String^ tabName) {
        if (mModelInfoPanel && !String::IsNullOrWhiteSpace(tabName)) {
            mModelInfoPanel->SetActiveTab(tabName);
        }
    }

    String^ MainForm::GetViewerInspectorTab() {
        return mModelInfoPanel ? mModelInfoPanel->ActiveInspectorTab : L"motions";
    }

    String^ MainForm::GetViewerPartitionModeName() {
        if (!mRenderPanel) return L"auto";
        const int mode = mRenderPanel->GetPartitionMode();
        if (mode == 1) return L"raw";
        if (mode == 2) return L"delta_face";
        if (mode == 3) {
            const int partIdx = mRenderPanel->GetExplicitPartitionIndex();
            MetroModel* mdl = mRenderPanel->GetModel();
            const MetroSkeleton* skel = (mdl && mdl->IsAnimated()) ? mdl->GetSkeleton() : nullptr;
            if (skel && partIdx >= 0 && scast<size_t>(partIdx) < skel->GetNumPartitions()) {
                return ToNetString(skel->GetPartition(scast<size_t>(partIdx)).name);
            }
        }
        return L"auto";
    }

    void MainForm::SetViewerAnimSpeed(float speed) {
        if (mRenderPanel) {
            mRenderPanel->SetAnimationSpeed(speed);
        }
        if (mModelInfoPanel) {
            mModelInfoPanel->AnimationSpeed = speed;
        }
    }

    void MainForm::StepViewerAnimFrame(int delta) {
        if (mRenderPanel) {
            mRenderPanel->StepAnimationFrame(delta);
            this->UpdateViewportHud();
        }
    }

    static CharString TryResolveWeaponAliasOrFolder(const MetroFileSystem& mfs, const CharString& tok) {
        if (tok.empty()) return kEmptyString;

        auto tryExact = [&](const CharString& rel) -> CharString {
            const CharString full = "content\\meshes\\dynamic\\hud\\weapon\\" + rel;
            const MyHandle h = mfs.FindFile(full);
            if (h != kInvalidHandle && !mfs.IsFolder(h)) {
                return mfs.GetFullPath(h);
            }
            return kEmptyString;
        };

        auto tryFolder = [&](const CharString& folder) -> CharString {
            CharString p = tryExact(folder + "\\" + folder + ".model");
            if (!p.empty()) return p;
            const MyArray<MyHandle> models = mfs.FindFilesInFolder("content\\meshes\\dynamic\\hud\\weapon\\" + folder + "\\", ".model", false);
            if (!models.empty()) {
                return mfs.GetFullPath(models.front());
            }
            return kEmptyString;
        };

        // Exact 4A aliases where folder or filename differs from motion token
        if (tok == "revolver") {
            CharString p = tryExact("revolver\\a_revolver.model");
            return !p.empty() ? p : tryFolder("revolver");
        }
        if (tok == "railgun")      return tryFolder("railgun_hand");
        if (tok == "dynamo")       return tryFolder("dynamo_hand");
        if (tok == "med")          return tryFolder("med_kit");
        if (tok == "medved")       return tryExact("medved\\medved.model");
        if (tok == "flamethrower") {
            CharString p = tryExact("ognemet_mini\\ognemet_dlc.model");
            if (!p.empty()) return p;
            p = tryExact("ognemet_mini\\ognemet_mini.model");
            if (!p.empty()) return p;
            return tryFolder("ognemet");
        }
        if (tok == "dshk")         return tryExact("ognemet\\ognemet.model");
        if (tok == "nightvision")  return tryFolder("nightvision");
        if (tok == "bomb") {
            CharString p = tryExact("bomb\\predohranitel\\bomb_adhesive.model");
            return !p.empty() ? p : tryFolder("bomb");
        }
        if (tok == "knives") {
            CharString p = tryExact("knives\\att_knife.model");
            return !p.empty() ? p : tryFolder("knives");
        }
        if (tok == "bigun")        return tryExact("bigun\\bigun.model");
        if (tok == "quad")         return tryFolder("duplet");
        if (tok == "att_filtr" || tok == "filtr") return tryExact("att\\att_filtr.model");
        if (tok == "zazigalko" || tok == "zazigalka") return tryFolder("zazigalko");
        if (tok == "planshet")     return tryFolder("planshet");
        if (tok == "radio")        return tryFolder("radio_bomb");

        // Never treat generic action/wrapper tokens as weapon folder names
        if (tok == "dlc1" || tok == "dlc2" || tok == "dlc3" || tok == "att" ||
            tok == "clear" || tok == "down" || tok == "up" || tok == "draw" ||
            tok == "holster" || tok == "idle" || tok == "attack" || tok == "delta" || tok == "z" || tok == "hud") {
            return kEmptyString;
        }

        // Standard direct 4A convention: content\meshes\dynamic\hud\weapon\<tok>\<tok>.model
        return tryFolder(tok);
    }

    static CharString ResolveHudWeaponFromMotion(const MetroFileSystem& mfs, const CharString& motLow) {
        if (motLow.empty()) return kEmptyString;

        MyArray<CharString> toks;
        size_t pos = 0;
        while (pos < motLow.size()) {
            const size_t next = motLow.find('_', pos);
            if (next == CharString::npos) {
                toks.push_back(motLow.substr(pos));
                break;
            }
            if (next > pos) {
                toks.push_back(motLow.substr(pos, next - pos));
            }
            pos = next + 1;
        }
        if (toks.empty()) return kEmptyString;

        size_t idx = 0;
        // Strip leading z_dlc1_ / z_dlc2_ / z_dlc3_ DLC pack prefixes cleanly (NEVER fall back to bigun!)
        if (toks[idx] == "z" && idx + 2 < toks.size() &&
            (toks[idx + 1] == "dlc1" || toks[idx + 1] == "dlc2" || toks[idx + 1] == "dlc3")) {
            idx += 2;
        }
        // Strip leading delta_ additive overlay prefix
        if (idx < toks.size() && toks[idx] == "delta") {
            ++idx;
        }
        if (idx >= toks.size()) return kEmptyString;

        const CharString& t0 = toks[idx];
        // anim_quad_reload_* / anim_reload_begin_0 -> Duplet shotgun!
        if (t0 == "anim" && idx + 1 < toks.size() && (toks[idx + 1] == "quad" || toks[idx + 1] == "reload")) {
            return TryResolveWeaponAliasOrFolder(mfs, "duplet");
        }
        // hud_macheta_* clips are hand-only melee swings (macheta.model has no hud_macheta_* clip),
        // so SyncHudHandsGadgetSubAttachments grips macheta.model directly inside bip01_r_hand!
        if (t0 == "hud" && idx + 1 < toks.size() && toks[idx + 1] == "macheta") {
            return kEmptyString;
        }
        // gasmask_clear_<weapon> -> weapon (+ worn gasmask prop in SyncHudHandsGadgetSubAttachments);
        // gasmask_change_filtr* -> co-animated att_filtr.model (+ worn gasmask prop with static filtr hidden);
        // standalone gasmask_draw / holster / timer -> gasmask.model
        if (t0 == "gasmask") {
            if (idx + 2 < toks.size() && toks[idx + 1] == "clear") {
                return TryResolveWeaponAliasOrFolder(mfs, toks[idx + 2]);
            }
            if (idx + 2 < toks.size() && toks[idx + 1] == "change" && toks[idx + 2].rfind("filtr", 0) == 0) {
                CharString f = TryResolveWeaponAliasOrFolder(mfs, "att_filtr");
                if (!f.empty()) return f;
            }
            return TryResolveWeaponAliasOrFolder(mfs, "gasmask");
        }
        // night_<weapon>_up/down OR night_down/up_<weapon> -> weapon; standalone nightvision -> nightvision.model
        if (t0 == "night") {
            if (idx + 1 < toks.size()) {
                if ((toks[idx + 1] == "down" || toks[idx + 1] == "up") && idx + 2 < toks.size()) {
                    CharString w = TryResolveWeaponAliasOrFolder(mfs, toks[idx + 2]);
                    if (!w.empty()) return w;
                } else {
                    CharString w = TryResolveWeaponAliasOrFolder(mfs, toks[idx + 1]);
                    if (!w.empty()) return w;
                }
            }
            return TryResolveWeaponAliasOrFolder(mfs, "nightvision");
        }

        // Standard primary weapon token (returns empty if this game VFS doesn't have the weapon — clean detach!)
        // For knives_1_* (idle/walk/run/sprint), att_knife.model has NO knives_1_* clip so SyncHudHandsGadgetSubAttachments
        // grips att_knife.model cleanly inside bip01_r_hand palm instead of leaving it floating at world origin (0,0,0)!
        if (t0 == "knives" && idx + 1 < toks.size() && toks[idx + 1] == "1") {
            return kEmptyString;
        }
        return TryResolveWeaponAliasOrFolder(mfs, t0);
    }

    String^ MainForm::ResolveAutoHudCounterpart(String^ hostVfsPath, String^ motionName) {
        if (String::IsNullOrEmpty(hostVfsPath)) return String::Empty;
        const MetroFileSystem& mfs = MetroFileSystem::Get();
        if (mfs.Empty()) return String::Empty;

        String^ pathLow = hostVfsPath->ToLowerInvariant()->Replace(L'/', L'\\');
        if (pathLow->Contains(L"\\hud\\hand\\")) {
            if (String::IsNullOrEmpty(motionName)) {
                return String::Empty;
            }
            const CharString motLow = NetToCharStr(motionName->ToLowerInvariant());
            // Only bomb_predohranitel_mili exists on att_bomb_low/hard/flame.model; all other 12 bomb_predohranitel_*
            // animations (prepare_attack, attack_0/1, draw, idle, run, etc.) belong to bomb_adhesive.model!
            if (motLow == "bomb_predohranitel_mili" && mSelectedHudGrenadeId) {
                const CharString gPath = mex::WeaponAttachmentCatalog::ResolveHudGrenadeVfsPath(mfs, *mSelectedHudGrenadeId);
                if (!gPath.empty()) {
                    return ToNetString(gPath);
                }
            }
            const CharString resolved = ResolveHudWeaponFromMotion(mfs, motLow);
            return resolved.empty() ? String::Empty : ToNetString(resolved);
        }

        if (pathLow->Contains(L"\\hud\\weapon\\") && !pathLow->Contains(L"\\hud\\weapon\\att\\")) {
            static const char* kDefaultHands[] = {
                "content\\meshes\\dynamic\\hud\\hand\\basic_suit.model",
                "content\\meshes\\dynamic\\hud\\hand\\hand_sviter.model"
            };
            for (const char* cand : kDefaultHands) {
                const MyHandle h = mfs.FindFile(cand);
                if (h != kInvalidHandle && !mfs.IsFolder(h)) {
                    return ToNetString(mfs.GetFullPath(h));
                }
            }
            const MyArray<MyHandle> hands = mfs.FindFilesInFolder("content\\meshes\\dynamic\\hud\\hand\\", ".model", false);
            if (!hands.empty()) {
                return ToNetString(mfs.GetFullPath(hands.front()));
            }
        }

        return String::Empty;
    }

    static bool ContainsStrCaseInsensitive(const MyArray<CharString>& arr, const CharString& val) {
        for (const auto& s : arr) {
            if (s.size() == val.size() && _stricmp(s.c_str(), val.c_str()) == 0) {
                return true;
            }
        }
        return false;
    }

    static bool IsHudHandsVfsPath(String^ vfsPath) {
        if (String::IsNullOrEmpty(vfsPath)) return false;
        String^ pathLow = vfsPath->ToLowerInvariant()->Replace(L'/', L'\\');
        return pathLow->Contains(L"\\hud\\hand\\");
    }

    static bool IsHudWeaponVfsPath(String^ vfsPath) {
        if (String::IsNullOrEmpty(vfsPath)) return false;
        String^ pathLow = vfsPath->ToLowerInvariant()->Replace(L'/', L'\\');
        return pathLow->Contains(L"\\hud\\weapon\\") && !pathLow->Contains(L"\\hud\\weapon\\att\\");
    }

    static CharString ExtractExpectedHudWeaponToken(const CharString& motLow) {
        if (motLow.empty()) return kEmptyString;
        MyArray<CharString> toks;
        size_t pos = 0;
        while (pos < motLow.size()) {
            size_t next = motLow.find('_', pos);
            if (next == CharString::npos) next = motLow.size();
            if (next > pos) toks.push_back(motLow.substr(pos, next - pos));
            pos = next + 1;
        }
        if (toks.empty()) return kEmptyString;
        size_t idx = 0;
        if (toks[idx] == "z" && idx + 2 < toks.size() &&
            (toks[idx + 1] == "dlc1" || toks[idx + 1] == "dlc2" || toks[idx + 1] == "dlc3")) {
            idx += 2;
        }
        if (idx < toks.size() && toks[idx] == "delta") {
            ++idx;
        }
        if (idx >= toks.size()) return kEmptyString;

        CharString cand;
        const CharString& t0 = toks[idx];
        if (t0 == "gasmask" && idx + 2 < toks.size() && toks[idx + 1] == "clear") {
            cand = toks[idx + 2];
        } else if (t0 == "night" && idx + 1 < toks.size()) {
            if ((toks[idx + 1] == "down" || toks[idx + 1] == "up") && idx + 2 < toks.size()) {
                cand = toks[idx + 2];
            } else if (toks[idx + 1] != "down" && toks[idx + 1] != "up") {
                cand = toks[idx + 1];
            }
        } else if (t0 == "hud" && idx + 1 < toks.size() && toks[idx + 1] == "macheta") {
            return kEmptyString;
        } else if (t0 == "knives" && idx + 1 < toks.size() && toks[idx + 1] == "1") {
            return kEmptyString;
        } else {
            cand = t0;
        }

        static const char* kKnownWeapons[] = {
            "medved", "railgun", "flamethrower", "ognemet", "gatling", "preved", "saiga",
            "vyhlop", "ventil", "bigun", "rpk", "ak", "aksu", "2012", "vsv", "ashot",
            "duplet", "uboynicheg", "revolver", "padonacheg", "podonok", "tihar",
            "helsing", "hellsing", "shot", "abzats", "bastard", "ubludok", "kalash",
            "macheta", "shield", "minigun"
        };
        for (const char* kw : kKnownWeapons) {
            if (cand == kw) {
                return cand;
            }
        }
        return kEmptyString;
    }

    void MainForm::SetViewportModelWarning(String^ text) {
        mLastModelLoadWarning = text ? text : String::Empty;
        if (mLblVpModelWarning) {
            if (String::IsNullOrEmpty(mLastModelLoadWarning)) {
                mLblVpModelWarning->Text = String::Empty;
                mLblVpModelWarning->Visible = false;
            } else {
                mLblVpModelWarning->Text = mLastModelLoadWarning;
                mLblVpModelWarning->Visible = true;
            }
        }
    }

    void MainForm::UpdateViewportModelInfoBanner() {
        if (!mRenderPanel || !mRenderPanel->GetModel()) {
            return;
        }
        // 1. Missing HUD weapon in current archive (e.g. z_dlc1_medved_* opened in Metro 2033 Redux)
        if (mAutoAttachHud && IsHudHandsVfsPath(mSelectedFilePath) && !mRenderPanel->HasAttachedModel()) {
            const MetroMotion* cm = mRenderPanel->GetCurrentMotion();
            if (cm) {
                String^ motName = ToNetString(cm->GetName());
                if (!String::IsNullOrEmpty(motName)) {
                    String^ target = this->ResolveAutoHudCounterpart(mSelectedFilePath, motName);
                    if (String::IsNullOrEmpty(target)) {
                        const CharString motLow = NetToCharStr(motName->ToLowerInvariant());
                        const CharString missingWpn = ExtractExpectedHudWeaponToken(motLow);
                        if (!missingWpn.empty()) {
                            String^ msg = String::Format(
                                MetroEXControls::UiStrings::T(
                                    L"\u2139  Weapon '{0}' is absent from this game archive (motion '{1}' is from another Metro game / DLC).",
                                    L"\u2139  Оружие «{0}» отсутствует в архиве текущей игры (анимация «{1}» из другой части / DLC — например, Last Light Redux)."),
                                ToNetString(missingWpn), motName);
                            this->SetViewportModelWarning(msg);
                            return;
                        }
                    }
                }
            }
        }
        // 1.5. Missing external .mesh sub-parts referenced by this .model (e.g. chr_soldier_sparta_light.model -> chr_miller_sparta_arms.mesh absent in 2033 Redux)
        const StringArray& missMeshes = mRenderPanel->GetModel()->GetMissingMeshLinks();
        if (!missMeshes.empty()) {
            System::Text::StringBuilder^ sb = gcnew System::Text::StringBuilder();
            const size_t showCount = (std::min<size_t>)(missMeshes.size(), 3);
            for (size_t i = 0; i < showCount; ++i) {
                if (i > 0) sb->Append(L", ");
                sb->Append(ToNetString(missMeshes[i]));
            }
            if (missMeshes.size() > showCount) {
                sb->Append(String::Format(L" (+{0})", missMeshes.size() - showCount));
            }
            String^ msg = String::Format(
                MetroEXControls::UiStrings::T(
                    L"\u26A0  Incomplete model in this archive — missing external mesh(es): {0}",
                    L"\u26A0  Неполная модель в архиве игры — отсутствуют внешние .mesh: {0}"),
                sb->ToString());
            this->SetViewportModelWarning(msg);
            return;
        }
        // 2. Missing primary textures in current archive (e.g. goo01..19.model -> act34\act34_goo2 absent in Metro 2033 Redux)
        array<String^>^ missTex = mRenderPanel->GetPrimaryMissingTextures();
        if (missTex && missTex->Length > 0) {
            System::Text::StringBuilder^ sb = gcnew System::Text::StringBuilder();
            const int showCount = std::min<int>(missTex->Length, 4);
            for (int i = 0; i < showCount; ++i) {
                if (i > 0) sb->Append(L", ");
                sb->Append(missTex[i]);
            }
            if (missTex->Length > showCount) {
                sb->Append(L" ...");
            }
            String^ msg = String::Format(
                MetroEXControls::UiStrings::T(
                    L"\u2139  Texture(s) missing in this game archive: {0} (model left over from another game / DLC).",
                    L"\u2139  Текстура отсутствует в архиве текущей игры: {0} (модель-наследие из другой части / DLC)."),
                sb->ToString());
            this->SetViewportModelWarning(msg);
            return;
        }
        // 3. Model uses only special\invisible shader (e.g. dark.model -> act34_aura telepathic preview)
        if (mRenderPanel->IsModelAllInvisibleShader()) {
            this->SetViewportModelWarning(MetroEXControls::UiStrings::T(
                L"\u2139  Model uses special\\invisible shader — rendered in telepathic aura preview mode.",
                L"\u2139  Модель использует шейдер special\\invisible — показана в режиме предпросмотра телепатической ауры."));
            return;
        }
        // 4. Electric Ball Anomaly particle FX preview
        if (mRenderPanel->IsAnomalyModel()) {
            this->SetViewportModelWarning(MetroEXControls::UiStrings::T(
                L"\u2139  Electric Ball Anomaly (particle entity): official sprites & arcs preview (toggle via 'HUD Props').",
                L"\u2139  Электрическая аномалия (шаровая молния): предпросмотр официальных спрайтов и разрядов (вкл/выкл — «HUD-предм.»)."));
            return;
        }
        // 5. Additive fl_delta motion indicator in 3D viewport
        if (const MetroMotion* cm = mRenderPanel->GetCurrentMotion()) {
            if (cm->IsDeltaMotion()) {
                String^ deltaBase = mRenderPanel->GetActiveDeltaBaseName();
                const int curIdx = mRenderPanel->GetCurrentMotionIndex();
                const bool isFaceDelta = (curIdx >= 0) &&
                    (mRenderPanel->GetModel()->GetMotionCategory(scast<size_t>(curIdx)) == MetroMotionCategory::FaceDelta);
                if (!String::IsNullOrEmpty(deltaBase)) {
                    this->SetViewportModelWarning(String::Format(
                        MetroEXControls::UiStrings::T(
                            L"[DELTA]  Additive overlay motion (fl_delta) · base pose: {0}",
                            L"[DELTA]  Аддитивная анимация (fl_delta) · базовая поза: {0}"),
                        deltaBase));
                } else if (isFaceDelta) {
                    this->SetViewportModelWarning(MetroEXControls::UiStrings::T(
                        L"[DELTA]  Facial additive overlay motion (fl_delta) — layered over base face pose.",
                        L"[DELTA]  Лицевая аддитивная анимация (fl_delta) — накладывается поверх базового лица."));
                } else {
                    this->SetViewportModelWarning(MetroEXControls::UiStrings::T(
                        L"[DELTA]  Additive overlay motion (fl_delta) — plays over a base stance in-game (on bare T-pose motion looks shifted/jerky).",
                        L"[DELTA]  Аддитивная анимация (fl_delta) — в игре накладывается поверх базовой стойки (на голой T-позе движения смещены)."));
                }
                return;
            }
        }
        this->SetViewportModelWarning(String::Empty);
    }

    static bool IsModularAttachHostPath(String^ vfsPath) {
        if (String::IsNullOrEmpty(vfsPath)) return false;
        return IsHudWeaponVfsPath(vfsPath) || mex::WeaponAttachmentCatalog::IsMutantArmorModel(NetToCharStr(vfsPath));
    }

    bool MainForm::GetCurrentHudWeaponContext(String^% outVfsPath, const MetroModel*& outModel, bool& outOnPrimary) {
        outVfsPath = String::Empty;
        outModel = nullptr;
        outOnPrimary = false;
        if (!mRenderPanel) return false;

        if (mRenderPanel->GetModel() && IsModularAttachHostPath(mSelectedFilePath)) {
            outVfsPath = mSelectedFilePath;
            outModel = mRenderPanel->GetModel();
            outOnPrimary = true;
            return true;
        }
        if (mRenderPanel->HasAttachedModel() && mRenderPanel->GetAttachedTargetKind() == 0 &&
            mRenderPanel->GetAttachedModel() && IsModularAttachHostPath(mRenderPanel->GetAttachedModelPath())) {
            outVfsPath = mRenderPanel->GetAttachedModelPath();
            outModel = mRenderPanel->GetAttachedModel();
            outOnPrimary = false;
            return true;
        }
        return false;
    }

    bool MainForm::GetCurrentHumanCharacterContext(String^% outVfsPath, const MetroModel*& outModel) {
        outVfsPath = String::Empty;
        outModel = nullptr;
        if (!mRenderPanel || String::IsNullOrEmpty(mSelectedFilePath)) return false;
        const MetroModel* mdl = mRenderPanel->GetModel();
        if (!mdl || !mdl->IsAnimated() || !mdl->GetSkeleton()) return false;
        if (mex::WeaponAttachmentCatalog::IsHumanCharacterModel(NetToCharStr(mSelectedFilePath))) {
            outVfsPath = mSelectedFilePath;
            outModel = mdl;
            return true;
        }
        return false;
    }

    void MainForm::AttachDefaultSubModelsForWeapon(String^, const MetroModel*, bool) {
        this->SyncWeaponAttachmentsForCurrentMotion(false);
    }

    void MainForm::SyncWeaponAttachmentsForCurrentMotion(bool forceAutoResolve) {
        if (!mRenderPanel || !mActiveWeaponAttachKey || !mActiveWeaponAttachIds || !mAutoRecommendedAttachIds ||
            !mActiveCharModuleKey || !mActiveCharModuleIds || !mAutoCharModuleIds) {
            return;
        }

        const MetroFileSystem& mfs = MetroFileSystem::Get();

        // 1. Dynamic Human NPC Character Modules (Option A: clean bare model on open; 1-click "Kit" equips canonical SDK kit)
        String^ charPath = String::Empty;
        const MetroModel* charMdl = nullptr;
        const bool hasChar = this->GetCurrentHumanCharacterContext(charPath, charMdl);
        if (hasChar) {
            const CharString charKey = mex::WeaponAttachmentCatalog::NormalizeRelativeModelKey(NetToCharStr(charPath));
            const MyArray<mex::WeaponAttachOption> charAvail =
                mex::WeaponAttachmentCatalog::GetOptionsForCharacter(charKey, &mfs, charMdl->GetSkeleton());
            *mAutoCharModuleIds = mex::WeaponAttachmentCatalog::GetCanonicalDefaultIds(charAvail);

            const bool charChanged = (*mActiveCharModuleKey != charKey);
            if (forceAutoResolve) {
                *mActiveCharModuleKey = charKey;
                *mActiveCharModuleIds = *mAutoCharModuleIds;
            } else if (charChanged) {
                *mActiveCharModuleKey = charKey;
                mActiveCharModuleIds->clear();
            }
        } else {
            mActiveCharModuleKey->clear();
            mActiveCharModuleIds->clear();
            mAutoCharModuleIds->clear();
        }

        // 2. HUD Weapon & Armored Mutant Modules (canonical defaults ON when Auto-Modules enabled)
        String^ wpnPath = String::Empty;
        const MetroModel* wpnMdl = nullptr;
        bool onPrimary = false;
        const bool hasWpn = this->GetCurrentHudWeaponContext(wpnPath, wpnMdl, onPrimary) &&
                            wpnMdl != nullptr && wpnMdl->IsAnimated() && wpnMdl->GetSkeleton() != nullptr;

        if (!hasWpn) {
            mActiveWeaponAttachKey->clear();
            mActiveWeaponAttachIds->clear();
            mAutoRecommendedAttachIds->clear();
            if (!hasChar) {
                mRenderPanel->ClearSubAttachmentsForHost(false);
                if (!IsHudHandsVfsPath(mSelectedFilePath)) {
                    mRenderPanel->ClearSubAttachmentsForHost(true);
                }
                this->RefreshWeaponAttachmentsPanelUi();
                return;
            }
        } else {
            const CharString weaponKey = mex::WeaponAttachmentCatalog::NormalizeWeaponKey(NetToCharStr(wpnPath));
            const MyArray<mex::WeaponAttachOption> avail = mex::WeaponAttachmentCatalog::GetOptionsForWeapon(weaponKey, &mfs, wpnMdl->GetSkeleton());

            CharString motNameStd;
            if (const MetroMotion* cm = mRenderPanel->GetCurrentMotion()) {
                motNameStd = cm->GetName();
            }
            if (motNameStd.empty()) {
                String^ attMot = mRenderPanel->GetAttachedMotionName();
                if (!String::IsNullOrEmpty(attMot)) {
                    motNameStd = NetToCharStr(attMot);
                }
            }

            const mex::WeaponAutoResolveResult autoRes = mex::WeaponAttachmentCatalog::ResolveForMotion(weaponKey, motNameStd, avail);
            *mAutoRecommendedAttachIds = autoRes.enabledIds;

            const bool weaponChanged = (*mActiveWeaponAttachKey != weaponKey || mActiveWeaponAttachOnPrimary != onPrimary);
            if (forceAutoResolve || mAutoAttachWeaponMagazines) {
                *mActiveWeaponAttachKey = weaponKey;
                mActiveWeaponAttachOnPrimary = onPrimary;
                *mActiveWeaponAttachIds = autoRes.enabledIds;
            } else if (weaponChanged) {
                *mActiveWeaponAttachKey = weaponKey;
                mActiveWeaponAttachOnPrimary = onPrimary;
                mActiveWeaponAttachIds->clear();
            }
        }

        this->RebuildRenderedWeaponSubAttachments();
        this->RefreshWeaponAttachmentsPanelUi();
    }

    void MainForm::RebuildRenderedWeaponSubAttachments() {
        if (!mRenderPanel) return;

        const MetroFileSystem& mfs = MetroFileSystem::Get();

        String^ charPath = String::Empty;
        const MetroModel* charMdl = nullptr;
        const bool hasChar = this->GetCurrentHumanCharacterContext(charPath, charMdl) && mActiveCharModuleIds != nullptr;

        String^ wpnPath = String::Empty;
        const MetroModel* wpnMdl = nullptr;
        bool onPrimary = false;
        const bool hasWpn = this->GetCurrentHudWeaponContext(wpnPath, wpnMdl, onPrimary) &&
                            wpnMdl != nullptr && wpnMdl->IsAnimated() && wpnMdl->GetSkeleton() != nullptr &&
                            mActiveWeaponAttachIds != nullptr;

        if (!hasChar && !hasWpn) {
            mRenderPanel->ClearSubAttachmentsForHost(false);
            if (!IsHudHandsVfsPath(mSelectedFilePath)) {
                mRenderPanel->ClearSubAttachmentsForHost(true);
            }
            return;
        }

        // Preserve HUD hands gadgets (lighter/grenade/watch) when HUD hands are primary and weapon is attached
        if (hasChar || (hasWpn && onPrimary)) {
            mRenderPanel->ClearSubAttachmentsForHost(true);
        }
        if ((hasWpn && !onPrimary) || !hasWpn) {
            mRenderPanel->ClearSubAttachmentsForHost(false);
        }

        // A. Mount active SDK modules for Dynamic Human NPC (always onPrimary == true)
        if (hasChar && !mActiveCharModuleIds->empty()) {
            const MetroSkeleton* skel = charMdl->GetSkeleton();
            const CharString charKey = mex::WeaponAttachmentCatalog::NormalizeRelativeModelKey(NetToCharStr(charPath));
            const MyArray<mex::WeaponAttachOption> charAvail =
                mex::WeaponAttachmentCatalog::GetOptionsForCharacter(charKey, &mfs, skel);

            CharString summary;
            for (const CharString& activeId : *mActiveCharModuleIds) {
                for (const auto& opt : charAvail) {
                    if (opt.id != activeId) continue;
                    for (const auto& part : opt.parts) {
                        bool isBoneAnchor = false;
                        CharString anchorName;
                        const size_t anchorIdx = mex::WeaponAttachmentCatalog::ResolvePartAnchor(*skel, part, &isBoneAnchor, &anchorName);
                        if (anchorIdx == kInvalidValue) continue;
                        const CharString vfsPath = mex::WeaponAttachmentCatalog::ResolvePartVfsPath(mfs, part);
                        if (vfsPath.empty()) continue;
                        const MyHandle h = mfs.FindFile(vfsPath);
                        if (h == kInvalidHandle || mfs.IsFolder(h)) continue;
                        MemStream st = mfs.OpenFileStream(h);
                        if (!st) continue;
                        MetroModel* subMdl = new MetroModel();
                        if (!subMdl->LoadFromData(st, h)) {
                            MySafeDelete(subMdl);
                            continue;
                        }
                        String^ subFull = ToNetString(vfsPath);
                        const float* matPtr = part.hasLocalMatrix ? (&part.localMatrix[0][0]) : nullptr;
                        const bool added = mRenderPanel->AddMatrixSubAttachment(
                            subMdl, subFull, isBoneAnchor, scast<int>(anchorIdx), ToNetString(anchorName),
                            true, part.useBoneBindInverse, matPtr,
                            String::Empty, -1.0f,
                            false, 0.25f, 0.0f, 0.0f, 0.0f);
                        if (added) {
                            if (!summary.empty()) summary += ", ";
                            summary += NetToCharStr(System::IO::Path::GetFileName(subFull)) + "@" + anchorName;
                        }
                    }
                    break;
                }
            }
            if (!summary.empty()) {
                mex::TelemetryLog::Get().PushUiAction("CharacterModules", charKey + " + " + summary);
            }
        }

        // B. Mount active Weapon or Armored Mutant modules
        if (hasWpn) {
            const MetroSkeleton* skel = wpnMdl->GetSkeleton();
            const CharString weaponKey = mex::WeaponAttachmentCatalog::NormalizeWeaponKey(NetToCharStr(wpnPath));
            const MyArray<mex::WeaponAttachOption> avail = mex::WeaponAttachmentCatalog::GetOptionsForWeapon(weaponKey, &mfs, skel);

            CharString activeMotName;
            if (const MetroMotion* cm = mRenderPanel->GetCurrentMotion()) {
                activeMotName = cm->GetName();
            }
            if (activeMotName.empty()) {
                String^ attMot = mRenderPanel->GetAttachedMotionName();
                if (!String::IsNullOrEmpty(attMot)) {
                    activeMotName = NetToCharStr(attMot);
                }
            }
            const bool isMutantArmor = mex::WeaponAttachmentCatalog::IsMutantArmorModel(weaponKey);
            const bool isDamageMot = isMutantArmor && mex::WeaponAttachmentCatalog::IsDamageOrCritMotion(activeMotName);

            CharString summary;
            for (const CharString& activeId : *mActiveWeaponAttachIds) {
                for (const auto& opt : avail) {
                    if (opt.id != activeId) continue;
                    for (const auto& part : opt.parts) {
                        bool isBoneAnchor = false;
                        CharString anchorName;
                        const size_t anchorIdx = mex::WeaponAttachmentCatalog::ResolvePartAnchor(*skel, part, &isBoneAnchor, &anchorName);
                        if (anchorIdx == kInvalidValue) continue;
                        const CharString vfsPath = mex::WeaponAttachmentCatalog::ResolvePartVfsPath(mfs, part);
                        if (vfsPath.empty()) continue;
                        const MyHandle h = mfs.FindFile(vfsPath);
                        if (h == kInvalidHandle || mfs.IsFolder(h)) continue;
                        MemStream st = mfs.OpenFileStream(h);
                        if (!st) continue;
                        MetroModel* subMdl = new MetroModel();
                        if (!subMdl->LoadFromData(st, h)) {
                            MySafeDelete(subMdl);
                            continue;
                        }
                        String^ subFull = ToNetString(vfsPath);
                        bool added = false;
                        if (isBoneAnchor || part.hasLocalMatrix || !part.idleMotionName.empty() || !part.damageMotionName.empty() || part.breakOnDamage) {
                            String^ forcedMot = String::Empty;
                            if (isDamageMot && !part.damageMotionName.empty()) {
                                forcedMot = ToNetString(part.damageMotionName);
                            } else if (!part.idleMotionName.empty()) {
                                forcedMot = ToNetString(part.idleMotionName);
                            }
                            const bool doBreak = mBreakMutantArmorOnHit && isDamageMot && part.breakOnDamage;
                            const float* matPtr = part.hasLocalMatrix ? (&part.localMatrix[0][0]) : nullptr;
                            added = mRenderPanel->AddMatrixSubAttachment(
                                subMdl, subFull, isBoneAnchor, scast<int>(anchorIdx), ToNetString(anchorName),
                                onPrimary, part.useBoneBindInverse, matPtr,
                                forcedMot, -1.0f,
                                doBreak, part.breakReleaseNorm,
                                part.breakImpulse.x, part.breakImpulse.y, part.breakImpulse.z);
                        } else {
                            added = mRenderPanel->AddSubAttachment(subMdl, subFull, scast<int>(anchorIdx), ToNetString(anchorName), onPrimary);
                        }
                        if (added) {
                            if (!summary.empty()) summary += ", ";
                            summary += NetToCharStr(System::IO::Path::GetFileName(subFull)) + "@" + anchorName;
                        }
                    }
                    break;
                }
            }

            if (!summary.empty()) {
                mex::TelemetryLog::Get().PushUiAction(
                    isMutantArmor ? "MutantArmor" : (mAutoAttachWeaponMagazines ? "Auto-Mags" : "WeaponMods"),
                    weaponKey + " + " + summary);
            }

            // Apply upgrade-dependent bone hiding & optional empty reload chamber simulation
            const MyArray<CharString> hiddenBones = mex::WeaponAttachmentCatalog::GetHiddenBonesForWeapon(
                weaponKey, *mActiveWeaponAttachIds, activeMotName, mHideReloadChamberShells);
            array<String^>^ hiddenArr = gcnew array<String^>(scast<int>(hiddenBones.size()));
            for (size_t hi = 0; hi < hiddenBones.size(); ++hi) {
                hiddenArr[scast<int>(hi)] = ToNetString(hiddenBones[hi]);
            }
            mRenderPanel->SetHiddenBonesForHost(onPrimary, hiddenArr);
        }

        mRenderPanel->RefreshGasmaskGlassState();
        mRenderPanel->ForceRender();
    }

    void MainForm::RefreshWeaponAttachmentsPanelUi() {
        if (!mModelInfoPanel) return;

        const MetroFileSystem& mfs = MetroFileSystem::Get();
        const bool isHudHands = IsHudHandsVfsPath(mSelectedFilePath);
        const bool isRu = MetroEXControls::UiStrings::IsRussian;

        String^ charPath = String::Empty;
        const MetroModel* charMdl = nullptr;
        const bool hasChar = this->GetCurrentHumanCharacterContext(charPath, charMdl);

        String^ wpnPath = String::Empty;
        const MetroModel* wpnMdl = nullptr;
        bool onPrimary = false;
        const bool hasWeapon = this->GetCurrentHudWeaponContext(wpnPath, wpnMdl, onPrimary) &&
                               wpnMdl != nullptr && wpnMdl->IsAnimated() && wpnMdl->GetSkeleton() != nullptr;

        const bool hasActiveGlass = (mRenderPanel != nullptr) && mRenderPanel->HasActiveGasmaskGlass();

        if (!hasChar && !hasWeapon && !isHudHands) {
            if (hasActiveGlass && !String::IsNullOrEmpty(mSelectedFilePath)) {
                auto soloEntries = gcnew System::Collections::Generic::List<MetroEXControls::WeaponAttachItemEntry^>();
                auto solo = gcnew MetroEXControls::WeaponAttachItemEntry();
                solo->Id = L"standalone_gasmask";
                solo->CategoryId = scast<int>(mex::WeaponAttachCategory::HumanFaceMask);
                solo->CategoryLabel = ToNetString(mex::WeaponAttachmentCatalog::GetCategoryName(mex::WeaponAttachCategory::HumanFaceMask, isRu));
                solo->DisplayName = isRu ? L"Противогаз" : L"Gasmask";
                solo->ModelVfsPath = mSelectedFilePath;
                solo->AnchorName = L"o1bone..o5bone";
                solo->LocatorHint = mSelectedFilePath;
                solo->Enabled = true;
                solo->AutoRecommended = false;
                solo->ExclusiveInCategory = true;
                solo->IsStandaloneReadOnly = true;
                solo->SupportsGasmaskGlass = true;
                solo->IconGroup = MetroEXControls::ModuleIconGroup::HumanArmor;
                solo->IconKind = MetroEXControls::ModuleIconKind::Gasmask;
                soloEntries->Add(solo);

                String^ soloTitle = System::IO::Path::GetFileName(mSelectedFilePath);
                String^ soloHint = MetroEXControls::UiStrings::T(
                    L"Standalone gasmask model • configure visor glass state below",
                    L"Отдельная модель противогаза • выберите состояние стекла ниже");
                mModelInfoPanel->SetGasmaskGlassState(true, mRenderPanel->GetGasmaskGlassState());
                mModelInfoPanel->SetWeaponAttachmentsState(
                    soloTitle, soloHint, mAutoAttachWeaponMagazines, soloEntries,
                    MetroEXControls::ModuleContextKind::HumanCharacter);
            } else {
                mModelInfoPanel->SetWeaponAttachmentsState(
                    String::Empty, String::Empty, mAutoAttachWeaponMagazines, nullptr,
                    MetroEXControls::ModuleContextKind::None);
            }
            this->RefreshGasmaskGlassStateUi();
            this->RefreshModelTexturesPanelUi();
            return;
        }

        const CharString weaponKey = hasWeapon
            ? mex::WeaponAttachmentCatalog::NormalizeWeaponKey(NetToCharStr(wpnPath))
            : CharString();
        const bool isMutant = hasWeapon && mex::WeaponAttachmentCatalog::IsMutantArmorModel(weaponKey);

        auto entries = gcnew System::Collections::Generic::List<MetroEXControls::WeaponAttachItemEntry^>();
        bool emittedGlassCard = false;

        // 1. Dynamic Human NPC Character Modules (30 unified subgroup icons + consolidated inline gasmask card)
        if (hasChar) {
            const CharString charKey = mex::WeaponAttachmentCatalog::NormalizeRelativeModelKey(NetToCharStr(charPath));
            const MyArray<mex::WeaponAttachOption> charAvail =
                mex::WeaponAttachmentCatalog::GetOptionsForCharacter(charKey, &mfs, charMdl->GetSkeleton());

            // Pre-scan all gasmask options in HumanFaceMask so they consolidate cleanly into 1 Gasmask card
            MyArray<size_t> gasmaskIndices;
            for (size_t gi = 0; gi < charAvail.size(); ++gi) {
                const auto& opt = charAvail[gi];
                String^ idNet = ToNetString(opt.id);
                String^ vfsNet = opt.parts.empty() ? String::Empty : ToNetString(opt.parts.front().modelRelPath);
                if (MetroEXControls::ModuleIconClassifier::IsGasmaskOption(scast<int>(opt.category), idNet, vfsNet)) {
                    gasmaskIndices.push_back(gi);
                }
            }
            bool gasmaskCardEmitted = false;

            // Detect duplicate gasmask stems on different anchors (rare belt+head NPCs) for clean disambiguation
            auto stemCounts = gcnew System::Collections::Generic::Dictionary<String^, int>(System::StringComparer::OrdinalIgnoreCase);
            for (size_t gIdx : gasmaskIndices) {
                const auto& gOpt = charAvail[gIdx];
                String^ gVfs = gOpt.parts.empty() ? String::Empty : ToNetString(gOpt.parts.front().modelRelPath);
                String^ gStem = String::IsNullOrEmpty(gVfs) ? ToNetString(gOpt.id) : System::IO::Path::GetFileNameWithoutExtension(gVfs);
                int prevCnt = 0;
                stemCounts->TryGetValue(gStem, prevCnt);
                stemCounts[gStem] = prevCnt + 1;
            }

            for (size_t oi = 0; oi < charAvail.size(); ++oi) {
                const auto& opt = charAvail[oi];
                String^ idNet = ToNetString(opt.id);
                String^ rawVfs = String::Empty;
                String^ anchorNet = String::Empty;
                if (!opt.parts.empty()) {
                    CharString resolved = mex::WeaponAttachmentCatalog::ResolvePartVfsPath(mfs, opt.parts.front());
                    rawVfs = ToNetString(!resolved.empty() ? resolved : opt.parts.front().modelRelPath);
                    anchorNet = ToNetString(opt.parts.front().locatorName);
                }

                if (MetroEXControls::ModuleIconClassifier::IsGasmaskOption(scast<int>(opt.category), idNet, rawVfs)) {
                    if (gasmaskCardEmitted) continue;
                    gasmaskCardEmitted = true;

                    // Pick active variant -> remembered variant -> canonical default -> first available
                    size_t repIdx = gasmaskIndices[0];
                    bool isAnyOn = false;
                    bool isAnyAuto = false;
                    for (size_t gIdx : gasmaskIndices) {
                        const auto& gOpt = charAvail[gIdx];
                        if (mAutoCharModuleIds != nullptr && ContainsStrCaseInsensitive(*mAutoCharModuleIds, gOpt.id)) {
                            if (!isAnyAuto) repIdx = gIdx;
                            isAnyAuto = true;
                        }
                    }
                    String^ rememberedId = nullptr;
                    if (mLastGasmaskVariantByChar != nullptr && !charKey.empty()) {
                        mLastGasmaskVariantByChar->TryGetValue(ToNetString(charKey), rememberedId);
                    }
                    if (!String::IsNullOrEmpty(rememberedId)) {
                        for (size_t gIdx : gasmaskIndices) {
                            if (String::Equals(ToNetString(charAvail[gIdx].id), rememberedId, StringComparison::OrdinalIgnoreCase)) {
                                repIdx = gIdx;
                                break;
                            }
                        }
                    }
                    for (size_t gIdx : gasmaskIndices) {
                        if (mActiveCharModuleIds != nullptr && ContainsStrCaseInsensitive(*mActiveCharModuleIds, charAvail[gIdx].id)) {
                            repIdx = gIdx;
                            isAnyOn = true;
                            break;
                        }
                    }

                    const auto& repOpt = charAvail[repIdx];
                    String^ repVfs = String::Empty;
                    String^ repAnchor = String::Empty;
                    if (!repOpt.parts.empty()) {
                        CharString resRep = mex::WeaponAttachmentCatalog::ResolvePartVfsPath(mfs, repOpt.parts.front());
                        repVfs = ToNetString(!resRep.empty() ? resRep : repOpt.parts.front().modelRelPath);
                        repAnchor = ToNetString(repOpt.parts.front().locatorName);
                    }

                    auto entry = gcnew MetroEXControls::WeaponAttachItemEntry();
                    entry->Id = ToNetString(repOpt.id);
                    entry->ActiveVariantId = entry->Id;
                    entry->CategoryId = scast<int>(repOpt.category);
                    entry->CategoryLabel = ToNetString(mex::WeaponAttachmentCatalog::GetCategoryName(repOpt.category, isRu));
                    entry->DisplayName = (gasmaskIndices.size() >= 2)
                        ? (isRu ? L"Противогаз" : L"Gasmask")
                        : ToNetString(isRu ? repOpt.nameRu : repOpt.nameEn);
                    entry->ModelVfsPath = repVfs;
                    entry->AnchorName = repAnchor;
                    entry->LocatorHint = String::IsNullOrEmpty(repVfs) ? String::Empty : (repAnchor + L"  •  " + System::IO::Path::GetFileName(repVfs));
                    entry->Enabled = isAnyOn;
                    entry->AutoRecommended = isAnyAuto;
                    entry->ExclusiveInCategory = repOpt.exclusiveInCategory;
                    entry->IconGroup = MetroEXControls::ModuleIconGroup::HumanArmor;
                    entry->IconKind = MetroEXControls::ModuleIconKind::Gasmask;
                    entry->SupportsGasmaskGlass = isAnyOn && hasActiveGlass;
                    if (entry->SupportsGasmaskGlass) {
                        emittedGlassCard = true;
                    }

                    auto subVars = gcnew System::Collections::Generic::List<MetroEXControls::WeaponAttachSubVariant^>();
                    for (size_t gIdx : gasmaskIndices) {
                        const auto& gOpt = charAvail[gIdx];
                        auto sv = gcnew MetroEXControls::WeaponAttachSubVariant();
                        sv->OptionId = ToNetString(gOpt.id);
                        String^ gVfs = String::Empty;
                        String^ gAnc = String::Empty;
                        if (!gOpt.parts.empty()) {
                            CharString gRes = mex::WeaponAttachmentCatalog::ResolvePartVfsPath(mfs, gOpt.parts.front());
                            gVfs = ToNetString(!gRes.empty() ? gRes : gOpt.parts.front().modelRelPath);
                            gAnc = ToNetString(gOpt.parts.front().locatorName);
                        }
                        sv->ModelVfsPath = gVfs;
                        sv->AnchorName = gAnc;
                        sv->AutoRecommended = (mAutoCharModuleIds != nullptr) && ContainsStrCaseInsensitive(*mAutoCharModuleIds, gOpt.id);

                        String^ stem = String::IsNullOrEmpty(gVfs) ? sv->OptionId : System::IO::Path::GetFileNameWithoutExtension(gVfs);
                        String^ stemLow = stem->ToLowerInvariant();
                        String^ lbl;
                        if (stemLow == L"att_gasmask_01") {
                            lbl = isRu ? (L"С фильтром (" + stem + L")") : (L"With Filter (" + stem + L")");
                        } else if (stemLow == L"att_gasmask_01_mustdie") {
                            lbl = isRu ? (L"Без фильтра (" + stem + L")") : (L"No Filter (" + stem + L")");
                        } else {
                            lbl = ToNetString(isRu ? gOpt.nameRu : gOpt.nameEn) + L" (" + stem + L")";
                        }
                        int dupCnt = 0;
                        if (stemCounts->TryGetValue(stem, dupCnt) && dupCnt > 1 && !String::IsNullOrEmpty(gAnc)) {
                            lbl += L" [" + gAnc + L"]";
                        }
                        sv->DisplayLabel = lbl;
                        subVars->Add(sv);
                    }
                    entry->SubVariants = subVars;
                    entries->Add(entry);
                    continue;
                }

                MetroEXControls::WeaponAttachItemEntry^ entry = gcnew MetroEXControls::WeaponAttachItemEntry();
                entry->Id = idNet;
                entry->CategoryId = scast<int>(opt.category);
                entry->CategoryLabel = ToNetString(mex::WeaponAttachmentCatalog::GetCategoryName(opt.category, isRu));
                entry->DisplayName = ToNetString(isRu ? opt.nameRu : opt.nameEn);
                entry->ModelVfsPath = rawVfs;
                entry->AnchorName = anchorNet;
                if (!String::IsNullOrEmpty(rawVfs)) {
                    String^ meshLeaf = System::IO::Path::GetFileName(rawVfs);
                    entry->LocatorHint = anchorNet + L"  •  " + meshLeaf;
                } else {
                    entry->LocatorHint = String::Empty;
                }
                entry->Enabled = (mActiveCharModuleIds != nullptr) && ContainsStrCaseInsensitive(*mActiveCharModuleIds, opt.id);
                entry->AutoRecommended = (mAutoCharModuleIds != nullptr) && ContainsStrCaseInsensitive(*mAutoCharModuleIds, opt.id);
                entry->ExclusiveInCategory = opt.exclusiveInCategory;
                entry->IconGroup = MetroEXControls::ModuleIconGroup::HumanArmor;
                entry->IconKind = MetroEXControls::ModuleIconClassifier::Classify(
                    entry->CategoryId, entry->Id, entry->ModelVfsPath, entry->IconGroup);
                entries->Add(entry);
            }
        }

        // 2. HUD Weapon or Armored Mutant Modules (weapon silhouettes or unified subgroup icons)
        if (hasWeapon) {
            const MyArray<mex::WeaponAttachOption> avail = mex::WeaponAttachmentCatalog::GetOptionsForWeapon(weaponKey, &mfs, wpnMdl->GetSkeleton());
            bool hasBreakableParts = false;
            for (const auto& opt : avail) {
                MetroEXControls::WeaponAttachItemEntry^ entry = gcnew MetroEXControls::WeaponAttachItemEntry();
                entry->Id = ToNetString(opt.id);
                entry->CategoryId = scast<int>(opt.category);
                entry->CategoryLabel = ToNetString(mex::WeaponAttachmentCatalog::GetCategoryName(opt.category, isRu));
                entry->DisplayName = ToNetString(isRu ? opt.nameRu : opt.nameEn);
                if (!opt.parts.empty()) {
                    CharString resolved = mex::WeaponAttachmentCatalog::ResolvePartVfsPath(mfs, opt.parts.front());
                    entry->ModelVfsPath = ToNetString(!resolved.empty() ? resolved : opt.parts.front().modelRelPath);
                    entry->AnchorName = ToNetString(opt.parts.front().locatorName);
                    entry->LocatorHint = entry->AnchorName + L"  •  " + System::IO::Path::GetFileName(entry->ModelVfsPath);
                } else {
                    entry->ModelVfsPath = String::Empty;
                    entry->AnchorName = String::Empty;
                    entry->LocatorHint = String::Empty;
                }
                entry->Enabled = (mActiveWeaponAttachIds != nullptr) && ContainsStrCaseInsensitive(*mActiveWeaponAttachIds, opt.id);
                entry->AutoRecommended = (mAutoRecommendedAttachIds != nullptr) && ContainsStrCaseInsensitive(*mAutoRecommendedAttachIds, opt.id);
                entry->ExclusiveInCategory = opt.exclusiveInCategory;
                entry->IconGroup = isMutant
                    ? MetroEXControls::ModuleIconGroup::MutantArmor
                    : MetroEXControls::ModuleIconGroup::Weapon;
                entry->IconKind = MetroEXControls::ModuleIconClassifier::Classify(
                    entry->CategoryId, entry->Id, entry->ModelVfsPath, entry->IconGroup);
                entries->Add(entry);
                for (const auto& p : opt.parts) {
                    if (p.breakOnDamage || !p.damageMotionName.empty()) {
                        hasBreakableParts = true;
                        break;
                    }
                }
            }
            if (mex::WeaponAttachmentCatalog::WeaponSupportsReloadChamberHiding(weaponKey)) {
                MetroEXControls::WeaponAttachItemEntry^ entry = gcnew MetroEXControls::WeaponAttachItemEntry();
                entry->Id = L"sim_empty_reload";
                entry->CategoryId = scast<int>(mex::WeaponAttachCategory::ReloadSim);
                entry->CategoryLabel = ToNetString(mex::WeaponAttachmentCatalog::GetCategoryName(mex::WeaponAttachCategory::ReloadSim, isRu));
                entry->DisplayName = ToNetString(isRu ? "Пустая камора при перезарядке" : "Simulate Empty Reload Chamber");
                entry->ModelVfsPath = String::Empty;
                entry->AnchorName = L"reload";
                entry->LocatorHint = L"reload";
                entry->Enabled = mHideReloadChamberShells;
                entry->AutoRecommended = false;
                entry->ExclusiveInCategory = false;
                entry->IconGroup = MetroEXControls::ModuleIconGroup::Weapon;
                entry->IconKind = MetroEXControls::ModuleIconKind::AmmoBandolier;
                entries->Add(entry);
            }
            if (isMutant && hasBreakableParts) {
                MetroEXControls::WeaponAttachItemEntry^ entry = gcnew MetroEXControls::WeaponAttachItemEntry();
                entry->Id = L"sim_break_armor";
                entry->CategoryId = scast<int>(mex::WeaponAttachCategory::ArmorBreakSim);
                entry->CategoryLabel = ToNetString(mex::WeaponAttachmentCatalog::GetCategoryName(mex::WeaponAttachCategory::ArmorBreakSim, isRu));
                entry->DisplayName = ToNetString(isRu ? "Отлёт брони при уроне (крит/смерть)" : "Break Armor on Hit / Crit / Death");
                entry->ModelVfsPath = String::Empty;
                entry->AnchorName = L"hit/crit/death";
                entry->LocatorHint = L"hit/crit/death";
                entry->Enabled = mBreakMutantArmorOnHit;
                entry->AutoRecommended = false;
                entry->ExclusiveInCategory = false;
                entry->IconGroup = MetroEXControls::ModuleIconGroup::MutantArmor;
                entry->IconKind = MetroEXControls::ModuleIconKind::MutantCarapace;
                entries->Add(entry);
            }
        }

        // 3. HUD Hands selectable grenade variants (Pipe / Sticky / Incendiary)
        if (isHudHands && !mfs.Empty()) {
            const MyArray<mex::WeaponAttachOption> grenades = mex::WeaponAttachmentCatalog::GetHudGrenadeOptions(&mfs);
            const CharString activeGrenade = (mSelectedHudGrenadeId && !mSelectedHudGrenadeId->empty())
                ? *mSelectedHudGrenadeId : CharString("hud_grenade_low");
            for (const auto& opt : grenades) {
                MetroEXControls::WeaponAttachItemEntry^ entry = gcnew MetroEXControls::WeaponAttachItemEntry();
                entry->Id = ToNetString(opt.id);
                entry->CategoryId = scast<int>(opt.category);
                entry->CategoryLabel = ToNetString(mex::WeaponAttachmentCatalog::GetCategoryName(opt.category, isRu));
                entry->DisplayName = ToNetString(isRu ? opt.nameRu : opt.nameEn);
                if (!opt.parts.empty()) {
                    CharString resolved = mex::WeaponAttachmentCatalog::ResolvePartVfsPath(mfs, opt.parts.front());
                    entry->ModelVfsPath = ToNetString(!resolved.empty() ? resolved : opt.parts.front().modelRelPath);
                    entry->AnchorName = ToNetString(opt.parts.front().locatorName);
                    entry->LocatorHint = entry->ModelVfsPath;
                } else {
                    entry->ModelVfsPath = String::Empty;
                    entry->AnchorName = String::Empty;
                    entry->LocatorHint = String::Empty;
                }
                entry->Enabled = (opt.id == activeGrenade);
                entry->AutoRecommended = false;
                entry->ExclusiveInCategory = true;
                entry->IconGroup = MetroEXControls::ModuleIconGroup::Weapon;
                entry->IconKind = MetroEXControls::ModuleIconKind::GrenadeBelt;
                entries->Add(entry);
            }
        }

        // 4. Active HUD / attached gasmask glass card (e.g. wpn_hand playing gasmask_holster_0 wipe clip)
        if (hasActiveGlass && !emittedGlassCard) {
            String^ attPath = mRenderPanel ? mRenderPanel->GetAttachedModelPath() : String::Empty;
            auto gmHud = gcnew MetroEXControls::WeaponAttachItemEntry();
            gmHud->Id = L"hud_active_gasmask";
            gmHud->CategoryId = scast<int>(mex::WeaponAttachCategory::HumanFaceMask);
            gmHud->CategoryLabel = ToNetString(mex::WeaponAttachmentCatalog::GetCategoryName(mex::WeaponAttachCategory::HumanFaceMask, isRu));
            gmHud->DisplayName = isRu ? L"Противогаз (HUD)" : L"Gasmask (HUD)";
            gmHud->ModelVfsPath = !String::IsNullOrEmpty(attPath)
                ? attPath
                : L"content\\meshes\\dynamic\\objects\\equipment\\attaches\\att_gasmask_01.model";
            gmHud->AnchorName = L"o1bone..o5bone";
            gmHud->LocatorHint = gmHud->ModelVfsPath;
            gmHud->Enabled = true;
            gmHud->AutoRecommended = true;
            gmHud->ExclusiveInCategory = true;
            gmHud->IsStandaloneReadOnly = true;
            gmHud->SupportsGasmaskGlass = true;
            gmHud->IconGroup = MetroEXControls::ModuleIconGroup::HumanArmor;
            gmHud->IconKind = MetroEXControls::ModuleIconKind::Gasmask;
            entries->Add(gmHud);
        }

        // Context classification (Weapon / HumanCharacter / MutantCharacter / Combined)
        MetroEXControls::ModuleContextKind ctxKind = MetroEXControls::ModuleContextKind::None;
        if (entries->Count > 0) {
            if (hasChar && hasWeapon) {
                ctxKind = MetroEXControls::ModuleContextKind::Combined;
            } else if (hasChar) {
                ctxKind = MetroEXControls::ModuleContextKind::HumanCharacter;
            } else if (isMutant) {
                ctxKind = MetroEXControls::ModuleContextKind::MutantCharacter;
            } else if (hasWeapon && isHudHands) {
                ctxKind = MetroEXControls::ModuleContextKind::Combined;
            } else {
                ctxKind = MetroEXControls::ModuleContextKind::Weapon;
            }
        }

        String^ motName = String::Empty;
        if (mRenderPanel && mRenderPanel->GetCurrentMotion()) {
            motName = ToNetString(mRenderPanel->GetCurrentMotion()->GetName());
        } else if (mRenderPanel && !String::IsNullOrEmpty(mRenderPanel->GetAttachedMotionName())) {
            motName = mRenderPanel->GetAttachedMotionName();
        }

        String^ motionHint = String::Empty;
        if (ctxKind == MetroEXControls::ModuleContextKind::HumanCharacter) {
            const bool anyEquipped = (mActiveCharModuleIds != nullptr && !mActiveCharModuleIds->empty());
            motionHint = anyEquipped
                ? MetroEXControls::UiStrings::T(
                    L"SDK character kit (preserved across animations)",
                    L"Модули персонажа из SDK (сохраняются на анимациях)")
                : MetroEXControls::UiStrings::T(
                    L"Clean base NPC • click 'Kit' to equip SDK gear",
                    L"Чистая модель • нажмите «Комплект» для экипировки");
        } else if (mAutoAttachWeaponMagazines) {
            motionHint = String::IsNullOrEmpty(motName)
                ? MetroEXControls::UiStrings::T(L"Auto-match: stock defaults", L"Автоподбор: базовые модули")
                : String::Format(MetroEXControls::UiStrings::T(L"Auto-match: {0}", L"Автоподбор: {0}"), motName);
        } else {
            motionHint = MetroEXControls::UiStrings::T(
                L"Manual mode (preserved across animations)",
                L"Ручной режим (сохраняется при смене анимаций)");
        }

        String^ title = String::Empty;
        if (hasChar && hasWeapon) {
            title = System::IO::Path::GetFileName(charPath) + L" + " + System::IO::Path::GetFileName(wpnPath);
        } else if (hasChar) {
            title = System::IO::Path::GetFileName(charPath);
        } else if (hasWeapon) {
            title = System::IO::Path::GetFileName(wpnPath);
        } else {
            title = System::IO::Path::GetFileName(mSelectedFilePath);
        }
        if (mRenderPanel) {
            mModelInfoPanel->SetGasmaskGlassState(hasActiveGlass, mRenderPanel->GetGasmaskGlassState());
        }
        mModelInfoPanel->SetWeaponAttachmentsState(title, motionHint, mAutoAttachWeaponMagazines, entries, ctxKind);
        this->RefreshGasmaskGlassStateUi();
        this->RefreshModelTexturesPanelUi();
    }

    void MainForm::RefreshGasmaskGlassStateUi() {
        if (!mModelInfoPanel || !mRenderPanel) return;
        const bool hasGlass = mRenderPanel->HasActiveGasmaskGlass();
        mModelInfoPanel->SetGasmaskGlassState(hasGlass, mRenderPanel->GetGasmaskGlassState());
    }

    bool MainForm::SetViewerWeaponAttachment(String^ optionId, bool enable) {
        if (String::IsNullOrWhiteSpace(optionId) || !mActiveWeaponAttachIds) return false;
        const CharString idStd = NetToCharStr(optionId->Trim());

        // Handle empty reload chamber simulation checkbox directly inside Modules tab
        if (idStd == "sim_empty_reload") {
            this->SetViewerHideReloadChamberShells(enable);
            return true;
        }
        // Handle mutant armor break simulation checkbox directly inside Modules tab
        if (idStd == "sim_break_armor") {
            this->SetViewerBreakMutantArmorOnHit(enable);
            return true;
        }

        // Handle HUD Grenade variant selector (exclusive Pipe / Sticky / Incendiary)
        if (idStd.rfind("hud_grenade_", 0) == 0) {
            if (!mSelectedHudGrenadeId) return false;
            const CharString nextId = enable ? idStd : CharString("hud_grenade_low");
            *mSelectedHudGrenadeId = nextId;
            mex::TelemetryLog::Get().PushUiAction("HudGrenade", nextId);
            if (mRenderPanel && IsHudHandsVfsPath(mSelectedFilePath)) {
                // Only bomb_predohranitel_mili uses att_bomb_low/hard/flame as primary attached model
                const MetroMotion* cm = mRenderPanel->GetCurrentMotion();
                if (cm && mAutoAttachHud) {
                    CharString motLow = cm->GetName();
                    for (char& c : motLow) c = scast<char>(std::tolower(scast<unsigned char>(c)));
                    if (motLow == "bomb_predohranitel_mili") {
                        const CharString gPath = mex::WeaponAttachmentCatalog::ResolveHudGrenadeVfsPath(MetroFileSystem::Get(), nextId);
                        if (!gPath.empty()) {
                            if (this->AttachViewerModelEx(ToNetString(gPath), 0, -1, true)) {
                                mAttachedWasAutoHud = true;
                            }
                        }
                    }
                }
                this->SyncHudHandsGadgetSubAttachments();
                mRenderPanel->ForceRender();
            }
            this->RefreshWeaponAttachmentsPanelUi();
            this->UpdateViewportHud();
            return true;
        }

        const MetroFileSystem& mfs = MetroFileSystem::Get();

        // Check Dynamic Human NPC character modules first when a character is loaded
        String^ charPath = String::Empty;
        const MetroModel* charMdl = nullptr;
        if (mActiveCharModuleIds && this->GetCurrentHumanCharacterContext(charPath, charMdl)) {
            const CharString charKey = mex::WeaponAttachmentCatalog::NormalizeRelativeModelKey(NetToCharStr(charPath));
            const MyArray<mex::WeaponAttachOption> charAvail =
                mex::WeaponAttachmentCatalog::GetOptionsForCharacter(charKey, &mfs, charMdl->GetSkeleton());
            bool existsInChar = false;
            bool isGasmaskCharOpt = false;
            for (const auto& opt : charAvail) {
                if (opt.id == idStd) {
                    existsInChar = true;
                    String^ vfsNet = opt.parts.empty() ? String::Empty : ToNetString(opt.parts.front().modelRelPath);
                    isGasmaskCharOpt = MetroEXControls::ModuleIconClassifier::IsGasmaskOption(
                        scast<int>(opt.category), optionId, vfsNet);
                    break;
                }
            }
            if (existsInChar) {
                if (enable && isGasmaskCharOpt && mLastGasmaskVariantByChar != nullptr && !charKey.empty()) {
                    mLastGasmaskVariantByChar[ToNetString(charKey)] = optionId;
                }
                mex::WeaponAttachmentCatalog::ApplyToggle(idStd, enable, charAvail, *mActiveCharModuleIds);
                mex::TelemetryLog::Get().PushUiAction("CharacterModule", charKey + " " + idStd + "=" + (enable ? "ON" : "OFF"));
                this->RebuildRenderedWeaponSubAttachments();
                this->RefreshWeaponAttachmentsPanelUi();
                this->UpdateViewportHud();
                return true;
            }
        }

        String^ wpnPath = String::Empty;
        const MetroModel* wpnMdl = nullptr;
        bool onPrimary = false;
        if (!this->GetCurrentHudWeaponContext(wpnPath, wpnMdl, onPrimary) ||
            !wpnMdl || !wpnMdl->IsAnimated() || !wpnMdl->GetSkeleton()) {
            return false;
        }
        const CharString weaponKey = mex::WeaponAttachmentCatalog::NormalizeWeaponKey(NetToCharStr(wpnPath));
        const MyArray<mex::WeaponAttachOption> avail = mex::WeaponAttachmentCatalog::GetOptionsForWeapon(weaponKey, &mfs, wpnMdl->GetSkeleton());

        bool exists = false;
        for (const auto& opt : avail) {
            if (opt.id == idStd) { exists = true; break; }
        }
        if (!exists) return false;

        mex::WeaponAttachmentCatalog::ApplyToggle(idStd, enable, avail, *mActiveWeaponAttachIds);
        mex::TelemetryLog::Get().PushUiAction("WeaponMod", weaponKey + " " + idStd + "=" + (enable ? "ON" : "OFF"));
        this->RebuildRenderedWeaponSubAttachments();
        this->RefreshWeaponAttachmentsPanelUi();
        this->UpdateViewportHud();
        return true;
    }

    void MainForm::ResetViewerWeaponAttachments() {
        CharString keyLog = (mActiveCharModuleKey && !mActiveCharModuleKey->empty())
            ? *mActiveCharModuleKey
            : (mActiveWeaponAttachKey ? *mActiveWeaponAttachKey : "");
        mex::TelemetryLog::Get().PushUiAction("ModulesReset", keyLog);
        this->SyncWeaponAttachmentsForCurrentMotion(true);
        this->UpdateViewportHud();
    }

    void MainForm::ClearViewerWeaponAttachments() {
        if (mActiveWeaponAttachIds) {
            mActiveWeaponAttachIds->clear();
        }
        if (mActiveCharModuleIds) {
            mActiveCharModuleIds->clear();
        }
        CharString keyLog = (mActiveCharModuleKey && !mActiveCharModuleKey->empty())
            ? *mActiveCharModuleKey
            : (mActiveWeaponAttachKey ? *mActiveWeaponAttachKey : "");
        mex::TelemetryLog::Get().PushUiAction("ModulesClear", keyLog);
        this->RebuildRenderedWeaponSubAttachments();
        this->RefreshWeaponAttachmentsPanelUi();
        this->UpdateViewportHud();
    }

    String^ MainForm::GetActiveWeaponAttachKey() {
        if (mActiveCharModuleKey && !mActiveCharModuleKey->empty()) {
            if (mActiveWeaponAttachKey && !mActiveWeaponAttachKey->empty()) {
                return ToNetString(*mActiveCharModuleKey + "+" + *mActiveWeaponAttachKey);
            }
            return ToNetString(*mActiveCharModuleKey);
        }
        return (mActiveWeaponAttachKey && !mActiveWeaponAttachKey->empty()) ? ToNetString(*mActiveWeaponAttachKey) : String::Empty;
    }

    array<String^>^ MainForm::GetActiveWeaponAttachmentIds() {
        auto list = gcnew System::Collections::Generic::List<String^>();
        if (mActiveCharModuleIds) {
            for (const auto& id : *mActiveCharModuleIds) list->Add(ToNetString(id));
        }
        if (mActiveWeaponAttachIds) {
            for (const auto& id : *mActiveWeaponAttachIds) list->Add(ToNetString(id));
        }
        return list->ToArray();
    }

    void MainForm::PopulateViewportAttachmentSnapshot(mex::ExtractionOptions& opts) {
        opts.hasViewportAttachmentSnapshot = false;
        opts.viewportAttachmentHostHandle = kInvalidHandle;
        opts.viewportActiveAttachmentIds.clear();
        if (!mRenderPanel || !mRenderPanel->GetModel() || mSelectedFileHandle == kInvalidHandle) {
            return;
        }
        const CharString openFullPath = MetroFileSystem::Get().GetFullPath(mSelectedFileHandle);
        if (openFullPath.empty()) {
            return;
        }
        const CharString charKey = mex::WeaponAttachmentCatalog::NormalizeRelativeModelKey(openFullPath);
        const CharString wpnKey  = mex::WeaponAttachmentCatalog::NormalizeWeaponKey(openFullPath);
        if (mActiveCharModuleKey && !mActiveCharModuleKey->empty() && *mActiveCharModuleKey == charKey) {
            opts.hasViewportAttachmentSnapshot = true;
            opts.viewportAttachmentHostHandle = mSelectedFileHandle;
            if (mActiveCharModuleIds) {
                opts.viewportActiveAttachmentIds = *mActiveCharModuleIds;
            }
        } else if (mActiveWeaponAttachKey && !mActiveWeaponAttachKey->empty() &&
                   mActiveWeaponAttachOnPrimary && *mActiveWeaponAttachKey == wpnKey) {
            opts.hasViewportAttachmentSnapshot = true;
            opts.viewportAttachmentHostHandle = mSelectedFileHandle;
            if (mActiveWeaponAttachIds) {
                opts.viewportActiveAttachmentIds = *mActiveWeaponAttachIds;
            }
        }
    }

    array<String^>^ MainForm::GetAutoRecommendedWeaponAttachmentIds() {
        auto list = gcnew System::Collections::Generic::List<String^>();
        if (mAutoCharModuleIds) {
            for (const auto& id : *mAutoCharModuleIds) list->Add(ToNetString(id));
        }
        if (mAutoRecommendedAttachIds) {
            for (const auto& id : *mAutoRecommendedAttachIds) list->Add(ToNetString(id));
        }
        return list->ToArray();
    }

    array<String^>^ MainForm::GetAvailableWeaponAttachmentIds() {
        auto list = gcnew System::Collections::Generic::List<String^>();
        const MetroFileSystem& mfs = MetroFileSystem::Get();

        String^ charPath = String::Empty;
        const MetroModel* charMdl = nullptr;
        if (this->GetCurrentHumanCharacterContext(charPath, charMdl)) {
            const MyArray<mex::WeaponAttachOption> charAvail =
                mex::WeaponAttachmentCatalog::GetOptionsForCharacter(NetToCharStr(charPath), &mfs, charMdl->GetSkeleton());
            for (const auto& o : charAvail) list->Add(ToNetString(o.id));
        }

        String^ wpnPath = String::Empty;
        const MetroModel* wpnMdl = nullptr;
        bool onPrimary = false;
        if (this->GetCurrentHudWeaponContext(wpnPath, wpnMdl, onPrimary) &&
            wpnMdl != nullptr && wpnMdl->IsAnimated() && wpnMdl->GetSkeleton() != nullptr) {
            const MyArray<mex::WeaponAttachOption> avail = mex::WeaponAttachmentCatalog::GetOptionsForWeapon(
                NetToCharStr(wpnPath), &mfs, wpnMdl->GetSkeleton());
            for (const auto& o : avail) list->Add(ToNetString(o.id));
        }
        return list->ToArray();
    }

    static size_t FindLocatorByNames(const MetroSkeleton* skel, const char* const* names, size_t count, CharString* outName) {
        if (!skel) return kInvalidValue;
        const auto& locs = skel->GetLocators();
        for (size_t ni = 0; ni < count; ++ni) {
            if (!names[ni] || !names[ni][0]) continue;
            for (size_t li = 0; li < locs.size(); ++li) {
                if (_stricmp(locs[li].name.c_str(), names[ni]) == 0) {
                    if (outName) *outName = locs[li].name;
                    return li;
                }
            }
        }
        return kInvalidValue;
    }

    static bool IsHudTimeMotionName(const CharString& motLow) {
        auto endsWith = [&](const char* suf) -> bool {
            const size_t n = std::strlen(suf);
            return motLow.size() >= n && motLow.compare(motLow.size() - n, n, suf) == 0;
        };
        return endsWith("_time") || endsWith("_time_in") || endsWith("_time_out") ||
               motLow.find("_time_in_") != CharString::npos ||
               motLow.find("_time_out_") != CharString::npos ||
               motLow.find("_watch_") != CharString::npos ||
               motLow.find("_timer_") != CharString::npos;
    }

    static bool AttachHudHandsGadgetHelper(RenderPanel^ renderPanel,
                                           const MetroSkeleton* skel,
                                           const MetroFileSystem& mfs,
                                           const char* const* modelPaths,
                                           size_t numModelPaths,
                                           const char* const* locNames,
                                           size_t numLocNames,
                                           bool syncAnim,
                                           bool enableFlame) {
        if (!renderPanel || !skel) return false;
        CharString locName;
        const size_t locIdx = FindLocatorByNames(skel, locNames, numLocNames, &locName);
        if (locIdx == kInvalidValue) {
            return false;
        }
        for (size_t i = 0; i < numModelPaths; ++i) {
            if (!modelPaths[i] || !modelPaths[i][0]) continue;
            const MyHandle h = mfs.FindFile(modelPaths[i]);
            if (h == kInvalidHandle || mfs.IsFolder(h)) continue;
            MemStream st = mfs.OpenFileStream(h);
            if (!st) continue;
            MetroModel* gMdl = new MetroModel();
            if (!gMdl->LoadFromData(st, h)) {
                MySafeDelete(gMdl);
                continue;
            }
            const CharString fullPath = mfs.GetFullPath(h);
            if (renderPanel->AddSubAttachmentEx(gMdl, ToNetString(fullPath), scast<int>(locIdx), ToNetString(locName), true, syncAnim, enableFlame)) {
                CharString detail = NetToCharStr(System::IO::Path::GetFileName(ToNetString(fullPath))) + "@" + locName;
                if (enableFlame) detail += " (flame=ON)";
                mex::TelemetryLog::Get().PushUiAction("Auto-HUD-Gadget", detail);
                return true;
            }
            return false;
        }
        return false;
    }

    static bool AttachHudHandsBoneGadgetHelper(RenderPanel^ renderPanel,
                                               const MetroSkeleton* skel,
                                               const MetroFileSystem& mfs,
                                               const char* const* modelPaths,
                                               size_t numModelPaths,
                                               const char* const* boneNames,
                                               size_t numBoneNames,
                                               bool syncAnim,
                                               bool enableFlame,
                                               float offPosX, float offPosY, float offPosZ,
                                               float offRotXDeg, float offRotYDeg, float offRotZDeg) {
        if (!renderPanel || !skel) return false;
        size_t boneIdx = kInvalidValue;
        CharString boneName;
        for (size_t ni = 0; ni < numBoneNames; ++ni) {
            if (!boneNames[ni] || !boneNames[ni][0]) continue;
            const size_t bi = skel->FindBone(boneNames[ni]);
            if (bi != kInvalidValue) {
                boneIdx = bi;
                boneName = skel->GetBoneName(bi);
                break;
            }
        }
        if (boneIdx == kInvalidValue) {
            return false;
        }
        for (size_t i = 0; i < numModelPaths; ++i) {
            if (!modelPaths[i] || !modelPaths[i][0]) continue;
            const MyHandle h = mfs.FindFile(modelPaths[i]);
            if (h == kInvalidHandle || mfs.IsFolder(h)) continue;
            MemStream st = mfs.OpenFileStream(h);
            if (!st) continue;
            MetroModel* gMdl = new MetroModel();
            if (!gMdl->LoadFromData(st, h)) {
                MySafeDelete(gMdl);
                continue;
            }
            const CharString fullPath = mfs.GetFullPath(h);
            if (renderPanel->AddBoneSubAttachment(gMdl, ToNetString(fullPath), scast<int>(boneIdx), ToNetString(boneName), true, syncAnim, enableFlame,
                                                  offPosX, offPosY, offPosZ, offRotXDeg, offRotYDeg, offRotZDeg)) {
                CharString detail = NetToCharStr(System::IO::Path::GetFileName(ToNetString(fullPath))) + "@" + boneName;
                if (enableFlame) detail += " (flame=ON)";
                mex::TelemetryLog::Get().PushUiAction("Auto-HUD-Gadget", detail);
                return true;
            }
            return false;
        }
        return false;
    }

    static bool AttachHudHandsThrowableBoneGadgetHelper(RenderPanel^ renderPanel,
                                                        const MetroSkeleton* skel,
                                                        const MetroFileSystem& mfs,
                                                        const CharString& modelPath,
                                                        const char* const* boneNames,
                                                        size_t numBoneNames,
                                                        float offPosX, float offPosY, float offPosZ,
                                                        float offRotXDeg, float offRotYDeg, float offRotZDeg,
                                                        float releaseNorm, float speedMps, float gravityMps2, float spinDps) {
        if (!renderPanel || !skel || modelPath.empty()) return false;
        size_t boneIdx = kInvalidValue;
        CharString boneName;
        for (size_t ni = 0; ni < numBoneNames; ++ni) {
            if (!boneNames[ni] || !boneNames[ni][0]) continue;
            const size_t bi = skel->FindBone(boneNames[ni]);
            if (bi != kInvalidValue) {
                boneIdx = bi;
                boneName = skel->GetBoneName(bi);
                break;
            }
        }
        if (boneIdx == kInvalidValue) return false;
        const MyHandle h = mfs.FindFile(modelPath);
        if (h == kInvalidHandle || mfs.IsFolder(h)) return false;
        MemStream st = mfs.OpenFileStream(h);
        if (!st) return false;
        MetroModel* gMdl = new MetroModel();
        if (!gMdl->LoadFromData(st, h)) {
            MySafeDelete(gMdl);
            return false;
        }
        const CharString fullPath = mfs.GetFullPath(h);
        if (renderPanel->AddThrowableBoneSubAttachment(gMdl, ToNetString(fullPath), scast<int>(boneIdx), ToNetString(boneName), true,
                                                       offPosX, offPosY, offPosZ, offRotXDeg, offRotYDeg, offRotZDeg,
                                                       releaseNorm, speedMps, gravityMps2, spinDps)) {
            CharString detail = NetToCharStr(System::IO::Path::GetFileName(ToNetString(fullPath))) + "@" + boneName + " (throw)";
            mex::TelemetryLog::Get().PushUiAction("Auto-HUD-Gadget", detail);
            return true;
        }
        return false;
    }

    static bool AttachHudHandsWorldGadgetHelper(RenderPanel^ renderPanel,
                                                const MetroFileSystem& mfs,
                                                const char* modelPath,
                                                const char* label,
                                                const char* forcedMotionName = nullptr,
                                                float forcedTimeSec = -1.0f,
                                                array<String^>^ hiddenBones = nullptr) {
        if (!renderPanel || !modelPath || !modelPath[0]) return false;
        const MyHandle h = mfs.FindFile(modelPath);
        if (h == kInvalidHandle || mfs.IsFolder(h)) return false;
        MemStream st = mfs.OpenFileStream(h);
        if (!st) return false;
        MetroModel* gMdl = new MetroModel();
        if (!gMdl->LoadFromData(st, h)) {
            MySafeDelete(gMdl);
            return false;
        }
        const CharString fullPath = mfs.GetFullPath(h);
        String^ forcedNet = (forcedMotionName && forcedMotionName[0]) ? ToNetString(forcedMotionName) : String::Empty;
        if (renderPanel->AddWorldSubAttachmentEx(gMdl, ToNetString(fullPath), ToNetString(label), true, true, forcedNet, forcedTimeSec, hiddenBones)) {
            CharString detail = NetToCharStr(System::IO::Path::GetFileName(ToNetString(fullPath))) + "@" + CharString(label);
            mex::TelemetryLog::Get().PushUiAction("Auto-HUD-Gadget", detail);
            return true;
        }
        return false;
    }

    void MainForm::SyncHudHandsGadgetSubAttachments() {
        if (!mRenderPanel || !IsHudHandsVfsPath(mSelectedFilePath)) {
            return;
        }
        const MetroModel* handsMdl = mRenderPanel->GetModel();
        mRenderPanel->ClearSubAttachmentsForHost(true);
        if (!mAutoAttachHud || !mEnableHudGadgetProps || !handsMdl || !handsMdl->IsAnimated() || !handsMdl->GetSkeleton()) {
            return;
        }

        const MetroMotion* curMot = mRenderPanel->GetCurrentMotion();
        if (!curMot) {
            return;
        }
        CharString motLow = curMot->GetName();
        for (char& c : motLow) {
            c = scast<char>(std::tolower(scast<unsigned char>(c)));
        }
        if (motLow.empty()) {
            return;
        }

        const MetroSkeleton* skel = handsMdl->GetSkeleton();
        const MetroFileSystem& mfs = MetroFileSystem::Get();
        static const char* kRightPalmBones[]  = { "bip01_r_hand", "bone_hand_right" };

        // 1. HUD Lighter (zazigalko.model) gripped upright in left palm (bone_hand_left) + frame-synced lid & 2D flame sprite
        const bool isLighterMot =
            (motLow.find("zazigalka") != CharString::npos) ||
            (motLow.find("zazigaka") != CharString::npos) ||
            (motLow.rfind("lighter_", 0) == 0);
        if (isLighterMot) {
            static const char* kLighterModels[] = {
                "content\\meshes\\dynamic\\hud\\weapon\\zazigalko\\zazigalko.model"
            };
            static const char* kLeftPalmBones[] = { "bone_hand_left", "bip01_l_hand" };
            // Seated inside the curled left fist cavity: bullet casing centered between pinky & thumb, wick+flame rising out top
            AttachHudHandsBoneGadgetHelper(mRenderPanel, skel, mfs, kLighterModels, 1, kLeftPalmBones, 2, true, true,
                                           -0.012f, -0.078f, 0.012f, 0.0f, 0.0f, 0.0f);
        }

        // 2. HUD Quick-Throw Grenade (*_bomb_attack_* / *_attack_bomb_*): uses user-selected Pipe / Sticky / Incendiary grenade
        //    seated inside bip01_r_hand curled-finger cavity (not thumb-parented bone_hand_right!) and released at ~62% clip time!
        const bool isQuickGrenadeMot =
            (motLow.find("bomb_attack") != CharString::npos || motLow.find("attack_bomb") != CharString::npos) &&
            (motLow.rfind("bomb_", 0) != 0);
        if (isQuickGrenadeMot) {
            const CharString selGrenadeId = (mSelectedHudGrenadeId && !mSelectedHudGrenadeId->empty())
                ? *mSelectedHudGrenadeId : CharString("hud_grenade_low");
            const CharString gPath = mex::WeaponAttachmentCatalog::ResolveHudGrenadeVfsPath(mfs, selGrenadeId);
            if (!gPath.empty()) {
                AttachHudHandsThrowableBoneGadgetHelper(mRenderPanel, skel, mfs, gPath, kRightPalmBones, 2,
                                                        0.042f, -0.015f, 0.112f, -90.0f, 0.0f, 0.0f,
                                                        0.62f, 5.2f, 4.6f, 360.0f);
            }
        }

        // 3. HUD Quick Throwing Knife (*_knife_attack_* / *_attack_knife_*): gripped inside bip01_r_hand fingers & launched on throw release!
        const bool isQuickKnifeMot =
            (motLow.find("knife_attack") != CharString::npos || motLow.find("attack_knife") != CharString::npos) &&
            (motLow.rfind("knives_", 0) != 0);
        if (isQuickKnifeMot) {
            const CharString kPath = "content\\meshes\\dynamic\\hud\\weapon\\knives\\att_knife.model";
            AttachHudHandsThrowableBoneGadgetHelper(mRenderPanel, skel, mfs, kPath, kRightPalmBones, 2,
                                                    0.036f, 0.002f, 0.115f, -90.0f, 0.0f, 0.0f,
                                                    0.62f, 7.2f, 1.6f, 720.0f);
        }

        // 4. Held Throwing Knife (knives_1_idle_*, knives_1_walk_*, knives_1_run_*, knives_1_sprint_*):
        //    Attach to bip01_r_hand PALM (never thumb-parented bone_hand_right, which flips up through knuckles on knives_1_idle_1!)
        const bool isHeldKnives1Mot = (motLow.rfind("knives_1_", 0) == 0);
        if (isHeldKnives1Mot) {
            static const char* kKnifeModels[] = {
                "content\\meshes\\dynamic\\hud\\weapon\\knives\\att_knife.model"
            };
            AttachHudHandsBoneGadgetHelper(mRenderPanel, skel, mfs, kKnifeModels, 1, kRightPalmBones, 2, false, false,
                                           0.028f, 0.008f, 0.098f, -90.0f, 0.0f, 0.0f);
        }

        // 4b. Held Machete melee swing (hud_macheta_*): macheta.model has no hud_macheta_* clip, so grip inside bip01_r_hand palm
        const bool isHudMachetaMot = (motLow.rfind("hud_macheta_", 0) == 0);
        if (isHudMachetaMot) {
            static const char* kMachetaModels[] = {
                "content\\meshes\\dynamic\\hud\\weapon\\macheta\\macheta.model"
            };
            // Exact relative transform between bip01_r_hand and root_macheta measured from official macheta_idle_0
            AttachHudHandsBoneGadgetHelper(mRenderPanel, skel, mfs, kMachetaModels, 1, kRightPalmBones, 2, false, false,
                                           0.0337f, 0.0767f, 0.1058f, -179.78f, 67.51f, 80.32f);
        }

        // 5. HUD Worn Gas Mask prop on filter-change (gasmask_change_filtr*) & visor-wipe (*gasmask_clear*, *zazigalka_to_clear*)
        //    gasmask_holster_0 @ t=0.15s places the mask squarely on Artyom's face (visor o1bone at [+0.171, +0.004, -0.011],
        //    filter socket at [+0.137, -0.132, -0.010]); hide crack meshes o2bone..o5bone (and static filtr during filter change!)
        const bool isGasmaskChangeFilter =
            (motLow.find("gasmask_change_filtr") != CharString::npos) ||
            (motLow.find("change_filtr") != CharString::npos);
        const bool isGasmaskClear =
            (motLow.find("gasmask_clear") != CharString::npos) ||
            (motLow.find("zazigalka_to_clear") != CharString::npos);
        if (isGasmaskChangeFilter || isGasmaskClear) {
            String^ attPath = mRenderPanel->GetAttachedModelPath();
            const bool alreadyAttachedGasmask = !String::IsNullOrEmpty(attPath) &&
                attPath->ToLowerInvariant()->Contains(L"gasmask.model");
            if (!alreadyAttachedGasmask) {
                array<String^>^ maskHidden = isGasmaskChangeFilter
                    ? gcnew array<String^>{ L"filtr", L"o2bone", L"o3bone", L"o4bone", L"o5bone" }
                    : gcnew array<String^>{ L"o2bone", L"o3bone", L"o4bone", L"o5bone" };
                AttachHudHandsWorldGadgetHelper(mRenderPanel, mfs,
                    "content\\meshes\\dynamic\\hud\\weapon\\gasmask\\gasmask.model",
                    "gasmask_worn",
                    "gasmask_draw_0", 1.90f, maskHidden);
            }
        }

        // 6. HUD Night Vision Goggles (night_<weapon>_down/up_0, z_dlc*_night_*): world-root co-animated nightvision.model
        const bool isNightToggleMot =
            (motLow.rfind("night_", 0) == 0) ||
            (motLow.find("_night_") != CharString::npos);
        if (isNightToggleMot) {
            String^ attPath = mRenderPanel->GetAttachedModelPath();
            const bool alreadyAttachedNvg = !String::IsNullOrEmpty(attPath) &&
                attPath->ToLowerInvariant()->Contains(L"nightvision.model");
            if (!alreadyAttachedNvg) {
                AttachHudHandsWorldGadgetHelper(mRenderPanel, mfs,
                    "content\\meshes\\dynamic\\hud\\weapon\\nightvision\\nightvision.model",
                    "nightvision");
            }
        }

        // 7. HUD Wristwatch (*_time, *_time_in, *_time_out, *_watch_*, *_timer_*) on per-suit loc_device_<suit> (suits.lua)
        if (IsHudTimeMotionName(motLow)) {
            CharString suitPathLow = NetToCharStr(mSelectedFilePath->ToLowerInvariant());
            const char* suitLoc = "loc_device_basic";
            if (suitPathLow.find("heavy") != CharString::npos)        suitLoc = "loc_device_heavy";
            else if (suitPathLow.find("stealth") != CharString::npos) suitLoc = "loc_device_stealth";
            else if (suitPathLow.find("soldier") != CharString::npos) suitLoc = "loc_device_soldier";
            else if (suitPathLow.find("ranger") != CharString::npos)  suitLoc = "loc_device_ranger";
            else if (suitPathLow.find("sniper") != CharString::npos)  suitLoc = "loc_device_sniper";
            else if (suitPathLow.find("khan") != CharString::npos)    suitLoc = "loc_device_khan";
            else if (suitPathLow.find("pavel") != CharString::npos)   suitLoc = "loc_device_pavel";
            const char* watchLocs[2] = { suitLoc, "loc_device" };

            // Prefer classic 2033 analog watch in Metro 2033 Redux and Nixie watch in Last Light Redux
            CharString gameHint = mex::AppSession::Get().GetSourcePath().u8string();
            for (char& c : gameHint) {
                c = scast<char>(std::tolower(scast<unsigned char>(c)));
            }
            const bool preferLL = (gameHint.find("last light") != CharString::npos ||
                                   gameHint.find("last_light") != CharString::npos ||
                                   gameHint.find("metro ll") != CharString::npos);
            static const char* kWatch2033First[] = {
                "content\\meshes\\dynamic\\hud\\weapon\\timer_detector\\timer_detector_2033.model",
                "content\\meshes\\dynamic\\hud\\weapon\\timer_detector\\timer_detector.model"
            };
            static const char* kWatchLLFirst[] = {
                "content\\meshes\\dynamic\\hud\\weapon\\timer_detector\\timer_detector.model",
                "content\\meshes\\dynamic\\hud\\weapon\\timer_detector\\timer_detector_2033.model"
            };
            AttachHudHandsGadgetHelper(mRenderPanel, skel, mfs, preferLL ? kWatchLLFirst : kWatch2033First, 2, watchLocs, 2, false, false);
        }
    }

    void MainForm::TryAutoAttachHudForCurrentMotion() {
        if (!mRenderPanel || !mRenderPanel->GetModel()) {
            return;
        }
        if (!mAutoAttachHud) {
            this->SyncWeaponAttachmentsForCurrentMotion(false);
            this->SyncHudHandsGadgetSubAttachments();
            this->UpdateViewportModelInfoBanner();
            return;
        }
        // Preserve manual attachments (e.g., weapon silencer on loc_glushak or user-picked weapon)
        if (mRenderPanel->HasAttachedModel() && !mAttachedWasAutoHud) {
            this->SyncWeaponAttachmentsForCurrentMotion(false);
            this->SyncHudHandsGadgetSubAttachments();
            this->UpdateViewportModelInfoBanner();
            return;
        }

        const MetroMotion* curMot = mRenderPanel->GetCurrentMotion();
        String^ motName = curMot ? ToNetString(curMot->GetName()) : String::Empty;
        if (String::IsNullOrEmpty(motName)) {
            if (mAttachedWasAutoHud) {
                this->DetachViewerModel();
            } else {
                this->SyncWeaponAttachmentsForCurrentMotion(false);
            }
            this->SyncHudHandsGadgetSubAttachments();
            this->UpdateViewportModelInfoBanner();
            return;
        }

        String^ targetPath = this->ResolveAutoHudCounterpart(mSelectedFilePath, motName);
        if (String::IsNullOrEmpty(targetPath)) {
            if (mAttachedWasAutoHud) {
                mex::TelemetryLog::Get().PushUiAction("Auto-HUD",
                    "no counterpart in VFS for '" + NetToCharStr(motName) + "' -> detached");
                this->DetachViewerModel();
            } else {
                this->SyncWeaponAttachmentsForCurrentMotion(false);
            }
            this->SyncHudHandsGadgetSubAttachments();
            this->UpdateViewportModelInfoBanner();
            return;
        }

        // Skip reload if the exact counterpart is already attached in co-animated Root mode,
        // BUT still sync modular weapon attachments and HUD hands gadgets for the newly selected animation!
        if (mRenderPanel->HasAttachedModel() &&
            String::Equals(mRenderPanel->GetAttachedModelPath(), targetPath, StringComparison::OrdinalIgnoreCase) &&
            mRenderPanel->GetAttachedTargetKind() == 0 &&
            mRenderPanel->GetSyncAttachedAnim()) {
            this->SyncWeaponAttachmentsForCurrentMotion(false);
            this->SyncHudHandsGadgetSubAttachments();
            this->UpdateViewportModelInfoBanner();
            return;
        }

        if (this->AttachViewerModelEx(targetPath, 0, -1, true)) {
            mAttachedWasAutoHud = true;
            CharString attMotStr = NetToCharStr(mRenderPanel->GetAttachedMotionName());
            CharString attDeltaBase = NetToCharStr(mRenderPanel->GetAttachedDeltaBaseName());
            CharString detail = NetToCharStr(motName) + " -> " + NetToCharStr(System::IO::Path::GetFileName(targetPath));
            if (!attMotStr.empty()) {
                detail += " (sync: " + attMotStr;
                if (!attDeltaBase.empty()) detail += ", base: " + attDeltaBase;
                detail += ")";
            } else {
                detail += " (no matching clip -> bind)";
            }
            mex::TelemetryLog::Get().PushUiAction("Auto-HUD", detail);
        }
        this->SyncHudHandsGadgetSubAttachments();
        this->UpdateViewportModelInfoBanner();
    }

    bool MainForm::AttachViewerModel(String^ vfsPath, int boneIdx) {
        const int kind = (boneIdx >= 0) ? 1 : 0;
        return this->AttachViewerModelEx(vfsPath, kind, boneIdx, true);
    }

    bool MainForm::AttachViewerModelEx(String^ vfsPath, int targetKind, int targetIdx, bool syncAnim) {
        if (!mRenderPanel || String::IsNullOrEmpty(vfsPath)) return false;
        MyHandle h = mex::AppSession::Get().ResolvePath(NetToCharStr(vfsPath));
        if (h == kInvalidHandle) return false;
        MemStream stream = MetroFileSystem::Get().OpenFileStream(h);
        if (!stream) return false;
        MetroModel* mdl = new MetroModel();
        if (!mdl->LoadFromData(stream, h)) {
            MySafeDelete(mdl);
            return false;
        }
        const bool ok = mRenderPanel->AttachModelEx(mdl, vfsPath, targetKind, targetIdx, syncAnim);
        if (ok) {
            this->SyncWeaponAttachmentsForCurrentMotion(false);
        }
        this->UpdateViewportHud();
        return ok;
    }

    bool MainForm::AttachViewerModelByTargetSpec(String^ vfsPath, String^ targetSpec, bool syncAnim) {
        if (!mRenderPanel || String::IsNullOrEmpty(vfsPath)) return false;
        int kind = 0;
        int idx = -1;
        String^ spec = targetSpec ? targetSpec->Trim() : String::Empty;
        const MetroModel* host = mRenderPanel->GetModel();
        const MetroSkeleton* skel = (host && host->IsAnimated()) ? host->GetSkeleton() : nullptr;

        if (!String::IsNullOrEmpty(spec) && !String::Equals(spec, L"root", StringComparison::OrdinalIgnoreCase)) {
            String^ prefix = L"bone";
            String^ key = spec;
            int colon = spec->IndexOf(L':');
            if (colon > 0) {
                prefix = spec->Substring(0, colon)->Trim()->ToLowerInvariant();
                key = spec->Substring(colon + 1)->Trim();
            }
            CharString keyStd = NetToCharStr(key);
            int parsedIdx = -1;
            const bool isNum = Int32::TryParse(key, parsedIdx);

            if (prefix == L"locator" || prefix == L"loc") {
                kind = 2;
                if (skel) {
                    if (isNum && parsedIdx >= 0 && scast<size_t>(parsedIdx) < skel->GetLocators().size()) {
                        idx = parsedIdx;
                    } else {
                        const size_t li = skel->FindLocator(keyStd);
                        idx = (li != kInvalidValue) ? scast<int>(li) : -1;
                    }
                }
            } else if (prefix == L"aux" || prefix == L"aux_bone") {
                kind = 3;
                if (skel) {
                    if (isNum && parsedIdx >= 0 && scast<size_t>(parsedIdx) < skel->GetAuxBones().size()) {
                        idx = parsedIdx;
                    } else {
                        const size_t ai = skel->FindAuxBone(keyStd);
                        idx = (ai != kInvalidValue) ? scast<int>(ai) : -1;
                    }
                }
            } else {
                kind = 1;
                if (skel) {
                    if (isNum && parsedIdx >= 0 && scast<size_t>(parsedIdx) < skel->GetNumBones()) {
                        idx = parsedIdx;
                    } else {
                        const size_t bi = skel->FindBone(keyStd);
                        idx = (bi != kInvalidValue) ? scast<int>(bi) : -1;
                    }
                }
            }
            if (idx < 0) {
                kind = 0;
            }
        }
        mAttachedWasAutoHud = false;
        return this->AttachViewerModelEx(vfsPath, kind, idx, syncAnim);
    }

    void MainForm::DetachViewerModel() {
        mAttachedWasAutoHud = false;
        if (mRenderPanel) {
            mRenderPanel->DetachModel();
            this->SyncWeaponAttachmentsForCurrentMotion(false);
            this->UpdateViewportHud();
        }
    }

    void MainForm::SetViewerSyncAttachedAnim(bool sync) {
        if (mRenderPanel) {
            mRenderPanel->SetSyncAttachedAnim(sync);
            this->UpdateViewportHud();
        }
    }

    bool MainForm::GetViewerAutoAttachHud() {
        return mAutoAttachHud;
    }

    void MainForm::SetViewerAutoAttachHud(bool enable) {
        mAutoAttachHud = enable;
        MEXSettings& s = MEXSettings::Get();
        if (s.ui.autoAttachHud != enable) {
            s.ui.autoAttachHud = enable;
            s.Save();
        }
        mex::TelemetryLog::Get().PushUiAction("Auto-HUD", enable ? "ON" : "OFF");
        if (mAutoAttachHud) {
            if (mRenderPanel && mRenderPanel->GetModel()) {
                if (mRenderPanel->GetCurrentMotion()) {
                    this->TryAutoAttachHudForCurrentMotion();
                } else {
                    // For a HUD weapon on bind pose, clicking Auto-HUD ON immediately attaches HUD hands
                    String^ cand = this->ResolveAutoHudCounterpart(mSelectedFilePath, String::Empty);
                    if (!String::IsNullOrEmpty(cand)) {
                        if (this->AttachViewerModelEx(cand, 0, -1, true)) {
                            mAttachedWasAutoHud = true;
                        }
                    }
                }
            }
        } else if (mAttachedWasAutoHud) {
            this->DetachViewerModel();
        }
        this->SyncHudHandsGadgetSubAttachments();
        this->UpdateViewportModelInfoBanner();
        this->UpdateViewportHud();
    }

    bool MainForm::GetViewerEnableHudGadgetProps() {
        return mEnableHudGadgetProps;
    }

    void MainForm::SetViewerEnableHudGadgetProps(bool enable) {
        mEnableHudGadgetProps = enable;
        MEXSettings& s = MEXSettings::Get();
        if (s.ui.enableHudGadgetProps != enable) {
            s.ui.enableHudGadgetProps = enable;
            s.Save();
        }
        mex::TelemetryLog::Get().PushUiAction("HudProps", enable ? "ON" : "OFF");
        this->SyncHudHandsGadgetSubAttachments();
        if (mRenderPanel) {
            mRenderPanel->SetEnableAnomalyFx(enable);
            mRenderPanel->ForceRender();
        }
        this->UpdateViewportHud();
    }

    bool MainForm::GetViewerAutoAttachMags() {
        return mAutoAttachWeaponMagazines;
    }

    void MainForm::SetViewerAutoAttachMags(bool enable) {
        mAutoAttachWeaponMagazines = enable;
        MEXSettings& s = MEXSettings::Get();
        if (s.ui.autoAttachWeaponMagazines != enable) {
            s.ui.autoAttachWeaponMagazines = enable;
            s.Save();
        }
        mex::TelemetryLog::Get().PushUiAction("Auto-Mags", enable ? "ON" : "OFF");
        if (mRenderPanel) {
            if (enable) {
                this->SyncWeaponAttachmentsForCurrentMotion(true);
            } else {
                // Keep currently active manual attachments so user can tweak them, only switching mode label to Manual
                this->RefreshWeaponAttachmentsPanelUi();
            }
            this->UpdateViewportHud();
        }
    }

    bool MainForm::GetViewerHideReloadChamberShells() {
        return mHideReloadChamberShells;
    }

    void MainForm::SetViewerHideReloadChamberShells(bool enable) {
        mHideReloadChamberShells = enable;
        MEXSettings& s = MEXSettings::Get();
        if (s.ui.hideReloadChamberShells != enable) {
            s.ui.hideReloadChamberShells = enable;
            s.Save();
        }
        mex::TelemetryLog::Get().PushUiAction("SimEmptyReload", enable ? "ON" : "OFF");
        this->RebuildRenderedWeaponSubAttachments();
        this->RefreshWeaponAttachmentsPanelUi();
        this->UpdateViewportHud();
    }

    bool MainForm::GetViewerBreakMutantArmorOnHit() {
        return mBreakMutantArmorOnHit;
    }

    void MainForm::SetViewerBreakMutantArmorOnHit(bool enable) {
        mBreakMutantArmorOnHit = enable;
        MEXSettings& s = MEXSettings::Get();
        if (s.ui.breakMutantArmorOnHit != enable) {
            s.ui.breakMutantArmorOnHit = enable;
            s.Save();
        }
        mex::TelemetryLog::Get().PushUiAction("SimBreakArmor", enable ? "ON" : "OFF");
        this->RebuildRenderedWeaponSubAttachments();
        this->RefreshWeaponAttachmentsPanelUi();
        this->UpdateViewportHud();
    }

    bool MainForm::GetViewerHudDeltaAutoBase() {
        return mRenderPanel ? mRenderPanel->GetHudDeltaAutoBase() : MEXSettings::Get().ui.hudDeltaAutoBase;
    }

    void MainForm::SetViewerHudDeltaAutoBase(bool enable) {
        MEXSettings& s = MEXSettings::Get();
        if (s.ui.hudDeltaAutoBase != enable) {
            s.ui.hudDeltaAutoBase = enable;
            s.Save();
        }
        mex::TelemetryLog::Get().PushUiAction("HudDeltaAutoBase", enable ? "ON" : "OFF");
        if (mRenderPanel) {
            mRenderPanel->SetHudDeltaAutoBase(enable);
            this->UpdateViewportHud();
        }
    }

    bool MainForm::GetViewerEnableEmissiveGlow() {
        return mRenderPanel ? mRenderPanel->GetEnableEmissiveGlow() : MEXSettings::Get().ui.enableEmissiveGlow;
    }

    void MainForm::SetViewerEnableEmissiveGlow(bool enable) {
        MEXSettings& s = MEXSettings::Get();
        if (s.ui.enableEmissiveGlow != enable) {
            s.ui.enableEmissiveGlow = enable;
            s.Save();
        }
        mex::TelemetryLog::Get().PushUiAction("EmissiveGlow", enable ? "ON" : "OFF");
        if (mRenderPanel) {
            mRenderPanel->SetEnableEmissiveGlow(enable);
            this->UpdateViewportHud();
        }
    }

    bool MainForm::GetViewerEnableFxShaders() {
        return mRenderPanel ? mRenderPanel->GetEnableFxShaders() : MEXSettings::Get().ui.enableFxShaders;
    }

    void MainForm::SetViewerEnableFxShaders(bool enable) {
        MEXSettings& s = MEXSettings::Get();
        if (s.ui.enableFxShaders != enable) {
            s.ui.enableFxShaders = enable;
            s.Save();
        }
        mex::TelemetryLog::Get().PushUiAction("FxShaders", enable ? "ON" : "OFF");
        if (mRenderPanel) {
            mRenderPanel->SetEnableFxShaders(enable);
            this->UpdateViewportHud();
        }
    }

    bool MainForm::GetViewerEnableAlphaToCoverage() {
        return mRenderPanel ? mRenderPanel->GetEnableAlphaToCoverage() : MEXSettings::Get().ui.enableAlphaToCoverage;
    }

    void MainForm::SetViewerEnableAlphaToCoverage(bool enable) {
        MEXSettings& s = MEXSettings::Get();
        if (s.ui.enableAlphaToCoverage != enable) {
            s.ui.enableAlphaToCoverage = enable;
            s.Save();
        }
        mex::TelemetryLog::Get().PushUiAction("AlphaA2C", enable ? "ON" : "OFF");
        if (mRenderPanel) {
            mRenderPanel->SetEnableAlphaToCoverage(enable);
            this->UpdateViewportHud();
        }
    }

    int MainForm::GetViewerAlphaOverrideMode() {
        return mRenderPanel ? mRenderPanel->GetAlphaOverrideMode() : 0;
    }

    void MainForm::SetViewerAlphaOverrideMode(int mode) {
        if (mode < 0) mode = 0;
        if (mode > 3) mode = 3;
        mex::TelemetryLog::Get().PushUiAction("AlphaMode", std::to_string(mode));
        if (mRenderPanel) {
            mRenderPanel->SetAlphaOverrideMode(mode);
            this->UpdateViewportHud();
        }
    }

    float MainForm::GetViewerAlphaCutoff() {
        return mRenderPanel ? mRenderPanel->GetAlphaCutoff() : (scast<float>(MEXSettings::Get().ui.alphaCutoffPct) / 100.0f);
    }

    void MainForm::SetViewerAlphaCutoff(float cutoff01) {
        cutoff01 = Clamp(cutoff01, 0.0f, 0.95f);
        MEXSettings& s = MEXSettings::Get();
        const int pct = scast<int>(std::round(cutoff01 * 100.0f));
        if (s.ui.alphaCutoffPct != pct) {
            s.ui.alphaCutoffPct = pct;
            s.Save();
        }
        if (mRenderPanel) {
            mRenderPanel->SetAlphaCutoff(cutoff01);
            this->UpdateViewportHud();
        }
    }

    float MainForm::GetViewerAlphaOpacityScale() {
        return mRenderPanel ? mRenderPanel->GetAlphaOpacityScale() : (scast<float>(MEXSettings::Get().ui.alphaOpacityPct) / 100.0f);
    }

    void MainForm::SetViewerAlphaOpacityScale(float opacity01) {
        opacity01 = Clamp(opacity01, 0.05f, 1.0f);
        MEXSettings& s = MEXSettings::Get();
        const int pct = scast<int>(std::round(opacity01 * 100.0f));
        if (s.ui.alphaOpacityPct != pct) {
            s.ui.alphaOpacityPct = pct;
            s.Save();
        }
        if (mRenderPanel) {
            mRenderPanel->SetAlphaOpacityScale(opacity01);
            this->UpdateViewportHud();
        }
    }

    float MainForm::GetViewerAlphaEdgeSoftness() {
        return mRenderPanel ? mRenderPanel->GetAlphaEdgeSoftness() : (scast<float>(MEXSettings::Get().ui.alphaEdgeSmoothPct) / 100.0f);
    }

    void MainForm::SetViewerAlphaEdgeSoftness(float softness) {
        softness = Clamp(softness, 0.25f, 2.0f);
        MEXSettings& s = MEXSettings::Get();
        const int pct = scast<int>(std::round(softness * 100.0f));
        if (s.ui.alphaEdgeSmoothPct != pct) {
            s.ui.alphaEdgeSmoothPct = pct;
            s.Save();
        }
        if (mRenderPanel) {
            mRenderPanel->SetAlphaEdgeSoftness(softness);
            this->UpdateViewportHud();
        }
    }

    float MainForm::GetViewerAlphaAngleFade() {
        return mRenderPanel ? mRenderPanel->GetAlphaAngleFade() : (scast<float>(MEXSettings::Get().ui.alphaAngleFadePct) / 100.0f);
    }

    void MainForm::SetViewerAlphaAngleFade(float fade01) {
        fade01 = Clamp(fade01, 0.0f, 1.0f);
        MEXSettings& s = MEXSettings::Get();
        const int pct = scast<int>(std::round(fade01 * 100.0f));
        if (s.ui.alphaAngleFadePct != pct) {
            s.ui.alphaAngleFadePct = pct;
            s.Save();
        }
        if (mRenderPanel) {
            mRenderPanel->SetAlphaAngleFade(fade01);
            this->UpdateViewportHud();
        }
    }

    int MainForm::GetViewerMsaaSamples() {
        return mRenderPanel ? mRenderPanel->GetMsaaSampleCount() : MEXSettings::Get().ui.aaMsaaSamples;
    }

    void MainForm::SetViewerMsaaSamples(int samples) {
        int norm = 1;
        if (samples >= 8)      norm = 8;
        else if (samples >= 4) norm = 4;
        else if (samples >= 2) norm = 2;
        MEXSettings& s = MEXSettings::Get();
        if (s.ui.aaMsaaSamples != norm) {
            s.ui.aaMsaaSamples = norm;
            s.Save();
        }
        mex::TelemetryLog::Get().PushUiAction("MSAA", std::to_string(norm) + "x");
        if (mRenderPanel) {
            mRenderPanel->SetMsaaSamples(norm);
            this->UpdateViewportHud();
        }
    }

    void MainForm::ResetViewerAlphaFxDefaults() {
        MEXSettings& s = MEXSettings::Get();
        s.ui.enableFxShaders = true;
        s.ui.enableAlphaToCoverage = true;
        s.ui.aaMsaaSamples = 4;
        s.ui.alphaCutoffPct = 35;
        s.ui.alphaOpacityPct = 100;
        s.ui.alphaEdgeSmoothPct = 100;
        s.ui.alphaAngleFadePct = 0;
        s.Save();
        mex::TelemetryLog::Get().PushUiAction("AlphaFxReset", "defaults");
        if (mRenderPanel) {
            mRenderPanel->ResetAlphaFxDefaults();
            this->UpdateViewportHud();
        }
    }

    void MainForm::SetAlphaFxBarVisible(bool visible) {
        if (mViewportAlphaFxBar) {
            mViewportAlphaFxBar->Visible = visible;
            if (visible) {
                mViewportAlphaFxBar->PerformLayout();
            }
            this->UpdateViewportHud();
        }
    }

    String^ MainForm::GetSelectedHudGrenadeId() {
        return (mSelectedHudGrenadeId && !mSelectedHudGrenadeId->empty())
            ? ToNetString(*mSelectedHudGrenadeId)
            : L"hud_grenade_low";
    }

    void MainForm::ApplyStudioSettingsRuntime() {
        const MEXSettings& s = MEXSettings::Get();
        mex::TelemetryLog::Get().SetUiActionLoggingEnabled(s.ui.logUserActions);
        const fs::path logsDir = mex::LegacyMotionPatchManager::GetExecutableDir() / "logs";
        mex::TelemetryLog::Get().EnableSessionFileLogging(logsDir, s.ui.writeSessionLogFile);
        static bool sLoggedUiProfile = false;
        if (!sLoggedUiProfile) {
            sLoggedUiProfile = true;
            char uiBuf[256] = {};
            std::snprintf(uiBuf, sizeof(uiBuf),
                          "UI Config: lang=%s | uiScale=%d%% | archiveIcons=%s | nixie=%s | threads=%d",
                          s.ui.uiLanguage.empty() ? "ru" : s.ui.uiLanguage.c_str(),
                          s.ui.uiScalePct,
                          s.ui.useMetroArchiveIcons ? "on" : "off",
                          s.ui.useNixieTelemetry ? "on" : "off",
                          s.extraction.exportMaxThreads);
            mex::TelemetryLog::Get().Push(LogLevel::Info, "sys", uiBuf);
        }

        const bool prevHud = mAutoAttachHud;
        const bool prevHudProps = mEnableHudGadgetProps;
        const bool prevMags = mAutoAttachWeaponMagazines;
        const bool prevReloadHide = mHideReloadChamberShells;
        const bool prevBreakArmor = mBreakMutantArmorOnHit;
        mAutoAttachHud = s.ui.autoAttachHud;
        mEnableHudGadgetProps = s.ui.enableHudGadgetProps;
        mAutoAttachWeaponMagazines = s.ui.autoAttachWeaponMagazines;
        mHideReloadChamberShells = s.ui.hideReloadChamberShells;
        mBreakMutantArmorOnHit = s.ui.breakMutantArmorOnHit;
        mFaceFXAudioEnabled = s.ui.faceFxAudioEnabled;
        mFaceFXAudioVolume = s.ui.faceFxAudioVolume;
        if (mModelInfoPanel) {
            mModelInfoPanel->FaceFXAutoPlay = s.ui.faceFxAutoPlay;
        }
        if (mFaceFXAudioEngine) {
            mFaceFXAudioEngine->SetVolume(scast<float>(mFaceFXAudioVolume) / 100.0f);
            mFaceFXAudioEngine->SetMuted(!mFaceFXAudioEnabled);
        }
        if (s.ui.uiScalePct != mLastAppliedUiScalePct) {
            this->ApplyUiScale(s.ui.uiScalePct);
        }

        const bool artChanged =
            (MetroEXControls::MetroGameArtPack::Enabled != s.ui.useMetroArchiveIcons) ||
            (MetroEXControls::MetroGameArtPack::NixieTelemetryEnabled != s.ui.useNixieTelemetry);
        MetroEXControls::MetroGameArtPack::Enabled = s.ui.useMetroArchiveIcons;
        MetroEXControls::MetroGameArtPack::NixieTelemetryEnabled = s.ui.useNixieTelemetry;
        if (artChanged) {
            mLastHintScaleBucket = -1;
            this->RefreshAppIcons();
            this->UpdateResponsiveChromeScale();
            this->UpdateWelcomeDashboard();
        }

        if (mRenderPanel) {
            mRenderPanel->SetHudDeltaAutoBase(s.ui.hudDeltaAutoBase);
            mRenderPanel->SetEnableEmissiveGlow(s.ui.enableEmissiveGlow);
            mRenderPanel->SetEnableFxShaders(s.ui.enableFxShaders);
            mRenderPanel->SetEnableAlphaToCoverage(s.ui.enableAlphaToCoverage);
            mRenderPanel->SetAlphaCutoff(scast<float>(s.ui.alphaCutoffPct) / 100.0f);
            mRenderPanel->SetAlphaOpacityScale(scast<float>(s.ui.alphaOpacityPct) / 100.0f);
            mRenderPanel->SetAlphaEdgeSoftness(scast<float>(s.ui.alphaEdgeSmoothPct) / 100.0f);
            mRenderPanel->SetAlphaAngleFade(scast<float>(s.ui.alphaAngleFadePct) / 100.0f);
            if (mRenderPanel->GetRequestedMsaaSamples() != s.ui.aaMsaaSamples) {
                mRenderPanel->SetMsaaSamples(s.ui.aaMsaaSamples);
            }
            mRenderPanel->SetEnableAnomalyFx(s.ui.enableHudGadgetProps);
            const bool mipChanged =
                (mRenderPanel->GetTextureMipGlobalTarget() != scast<int>(s.ui.textureMipGlobalTarget)) ||
                (mRenderPanel->GetTextureMipMissingFallback() != scast<int>(s.ui.textureMipMissingFallback)) ||
                (mRenderPanel->GetTextureMipSyncBump() != s.ui.textureMipSyncBump);
            if (mipChanged) {
                mRenderPanel->SetTextureMipGlobalTarget(scast<int>(s.ui.textureMipGlobalTarget));
                mRenderPanel->SetTextureMipMissingFallback(scast<int>(s.ui.textureMipMissingFallback));
                mRenderPanel->SetTextureMipSyncBump(s.ui.textureMipSyncBump);
            }
            if (prevHud && !mAutoAttachHud && mAttachedWasAutoHud) {
                this->DetachViewerModel();
            } else if (!prevHud && mAutoAttachHud && mRenderPanel->GetModel() && mRenderPanel->GetCurrentMotion()) {
                this->TryAutoAttachHudForCurrentMotion();
            }
            if (prevHud != mAutoAttachHud || prevHudProps != mEnableHudGadgetProps) {
                this->SyncHudHandsGadgetSubAttachments();
            }
            if (prevMags != mAutoAttachWeaponMagazines) {
                if (mAutoAttachWeaponMagazines) {
                    this->SyncWeaponAttachmentsForCurrentMotion(true);
                } else {
                    this->RefreshWeaponAttachmentsPanelUi();
                }
            } else if (prevReloadHide != mHideReloadChamberShells || prevBreakArmor != mBreakMutantArmorOnHit) {
                this->RebuildRenderedWeaponSubAttachments();
                this->RefreshWeaponAttachmentsPanelUi();
            }
        }
        if (MetroEXControls::UiStrings::SetLanguage(ToNetString(s.ui.uiLanguage))) {
            this->ApplyLocalization();
        }
        if (mModelInfoPanel) {
            mModelInfoPanel->AutoHudEnabled = mAutoAttachHud;
            mModelInfoPanel->SetTextureExportMipOptions(
                s.extraction.textureExportAllMips,
                s.extraction.textureExportSelectedMipOnly,
                s.extraction.textureExportFallbackLowerMip);
        }
        if (mRenderPanel && mRenderPanel->GetModel()) {
            this->RefreshModelTexturesPanelUi();
        }
        this->UpdateViewportHud();
    }

    void MainForm::LogMotionSelectionAudit(int selection) {
        if (!mRenderPanel) return;
        const MetroMotion* mot = mRenderPanel->GetCurrentMotion();
        if (!mot) {
            mex::TelemetryLog::Get().PushUiAction("SelectMotion", "idx=-1 (bind pose)");
            return;
        }
        CharString flagsTag;
        if (mot->IsDeltaMotion()) flagsTag += "DELTA ";
        if (mot->IsLoopedMotion()) flagsTag += "LOOP ";
        if (mot->IsXFormMotion()) flagsTag += "XFORM ";
        if (mot->IsLegacy30Fps()) flagsTag += "30fps ";
        if (mot->IsLoadedFromPatchOverlay()) flagsTag += "PATCHED ";
        if (!flagsTag.empty() && flagsTag.back() == ' ') flagsTag.pop_back();
        char buf[512] = {};
        std::snprintf(buf, sizeof(buf), "[%d] %s (flags=0x%04zx%s%s, dur=%.2fs)",
                      selection, mot->GetName().c_str(), mot->GetFlags(),
                      flagsTag.empty() ? "" : " ", flagsTag.c_str(),
                      mot->GetLoopCycleDurationInSeconds());
        CharString detail(buf);
        String^ deltaBase = mRenderPanel->GetActiveDeltaBaseName();
        if (!String::IsNullOrEmpty(deltaBase)) {
            detail += " deltaBase=" + NetToCharStr(deltaBase);
        }
        mex::TelemetryLog::Get().PushUiAction("SelectMotion", detail);
    }

    String^ MainForm::BuildDiagnosticReportText() {
        System::Text::StringBuilder^ sb = gcnew System::Text::StringBuilder();
        sb->AppendLine(L"=== MetroEX Studio Diagnostic Snapshot ===");
        sb->AppendFormat(L"Timestamp: {0}\r\n", System::DateTime::Now.ToString(L"yyyy-MM-dd HH:mm:ss.fff"));
        const mex::AppSession& sess = mex::AppSession::Get();
        sb->AppendFormat(L"Archive / Game: {0}\r\n", ToNetString(sess.GetSourcePath().u8string()));
        sb->AppendFormat(L"Active Panel: {0} | Selected File: {1}\r\n", this->GetActivePanelName(), mSelectedFilePath ? mSelectedFilePath : L"(none)");
        if (mRenderPanel && mRenderPanel->GetModel()) {
            const MetroModel* mdl = mRenderPanel->GetModel();
            const MetroSkeleton* skel = mdl->GetSkeleton();
            const MetroMotion* mot = mRenderPanel->GetCurrentMotion();
            sb->AppendFormat(L"Model: meshes={0}, bones={1}, motions={2}, lod={3}\r\n",
                scast<int>(mdl->GetNumMeshes()),
                skel ? scast<int>(skel->GetNumBones()) : 0,
                scast<int>(mdl->GetNumMotions()),
                mRenderPanel->GetCurrentLod());
            if (mot) {
                sb->AppendFormat(L"Motion: [{0}] {1} | flags=0x{2:X4} | delta={3} | loop={4} | xform={5} | patched={6} | t={7:F3}s/{8:F3}s\r\n",
                    mRenderPanel->GetCurrentMotionIndex(),
                    ToNetString(mot->GetName()),
                    scast<unsigned int>(mot->GetFlags()),
                    mot->IsDeltaMotion(), mot->IsLoopedMotion(), mot->IsXFormMotion(),
                    mot->IsLoadedFromPatchOverlay(),
                    mRenderPanel->GetAnimationTime(), mRenderPanel->GetAnimationDuration());
                if (!String::IsNullOrEmpty(mRenderPanel->GetActiveDeltaBaseName())) {
                    sb->AppendFormat(L"HUD Delta Base: host={0} | attached={1}\r\n",
                        mRenderPanel->GetActiveDeltaBaseName(), mRenderPanel->GetAttachedDeltaBaseName());
                }
            } else {
                sb->AppendLine(L"Motion: (bind pose)");
            }
            sb->AppendFormat(L"Attached: {0} | target={1} | sync={2} | attMotion={3}\r\n",
                mRenderPanel->HasAttachedModel() ? mRenderPanel->GetAttachedModelPath() : L"(none)",
                mRenderPanel->GetAttachedTargetLabel(),
                mRenderPanel->GetSyncAttachedAnim(),
                mRenderPanel->GetAttachedMotionName());
            array<String^>^ subs = mRenderPanel->GetSubAttachmentLabels();
            if (subs && subs->Length > 0) {
                sb->AppendFormat(L"Sub-Attachments: {0}\r\n", String::Join(L", ", subs));
            }
            sb->AppendFormat(L"Camera: {0} | Yaw={1:F1} deg | Pitch={2:F1} deg | Dist={3:F2}m\r\n",
                mRenderPanel->GetProjectionOrtho() ? L"Ortho" : L"Persp",
                mRenderPanel->GetCameraYaw(), mRenderPanel->GetCameraPitch(), mRenderPanel->GetCameraDistance());
            sb->AppendFormat(L"Viewer Flags: AutoHUD={0} AutoMags={1} DeltaBase={2} Grid={3} Bones={4} RootMode={5} Shading={6}\r\n",
                mAutoAttachHud, mAutoAttachWeaponMagazines, mRenderPanel->GetHudDeltaAutoBase(),
                mRenderPanel->GetShowGrid(), mRenderPanel->GetShowBones(),
                this->GetViewerRootMotionModeName(), mRenderPanel->GetShadingMode());
        }
        const fs::path slog = mex::TelemetryLog::Get().GetSessionLogPath();
        if (!slog.empty()) {
            sb->AppendFormat(L"Session Log File: {0}\r\n", ToNetString(slog.u8string()));
        }
        sb->AppendLine(L"\r\n--- Last 60 Telemetry / User Action Entries ---");
        auto recent = mex::TelemetryLog::Get().Query(0, 0, 60);
        for (const auto& e : recent) {
            sb->AppendFormat(L"[{0}] [{1}:{2}] {3}\r\n",
                ToNetString(mex::TelemetryLog::FormatTimestampMs(e.timestampMs)),
                ToNetString(e.category),
                ToNetString(mex::TelemetryLog::LevelToString(e.level)),
                ToNetString(e.message));
        }
        return sb->ToString();
    }

    void MainForm::mModelInfoPanel_AutoHudToggled(bool enabled) {
        this->SetViewerAutoAttachHud(enabled);
    }

    void MainForm::mModelInfoPanel_AutoAttachModsToggled(bool enabled) {
        this->SetViewerAutoAttachMags(enabled);
    }

    void MainForm::mModelInfoPanel_WeaponAttachmentToggled(String^ optId, bool enabled) {
        this->SetViewerWeaponAttachment(optId, enabled);
    }

    void MainForm::mModelInfoPanel_ResetWeaponAttachmentsClicked() {
        this->ResetViewerWeaponAttachments();
    }

    void MainForm::mModelInfoPanel_ClearWeaponAttachmentsClicked() {
        this->ClearViewerWeaponAttachments();
    }

    void MainForm::mLogConsolePanel_CopyReportClicked(System::Object^, System::EventArgs^) {
        try {
            String^ report = this->BuildDiagnosticReportText();
            System::Windows::Forms::Clipboard::SetText(report);
            mex::TelemetryLog::Get().PushUiAction("CopyReport",
                "copied diagnostic snapshot (" + std::to_string(report->Length) + " chars)");
        } catch (...) {
        }
    }

    void MainForm::mRenderPanel_CameraInteractionFinished(String^ mode) {
        if (!mRenderPanel) return;
        char buf[160] = {};
        std::snprintf(buf, sizeof(buf), "%s | %s Yaw=%.1f Pitch=%.1f Dist=%.2fm",
                      NetToCharStr(mode).c_str(),
                      mRenderPanel->GetProjectionOrtho() ? "Ortho" : "Persp",
                      mRenderPanel->GetCameraYaw(),
                      mRenderPanel->GetCameraPitch(),
                      mRenderPanel->GetCameraDistance());
        mex::TelemetryLog::Get().PushUiAction("Camera", buf);
    }

    void MainForm::SetViewerLod(int lodId) {
        if (!mRenderPanel) return;
        mRenderPanel->SetLod(lodId);
        if (mModelInfoPanel) {
            mModelInfoPanel->SelectLodSilently(mRenderPanel->GetCurrentLod());
        }
        this->UpdateActiveLodStatsUi();
    }

    namespace {
        struct CollectedModelTexInfo {
            CharString logicalName;
            CharString rawName;
            CharString hostLabel;
            int        meshCount = 0;
            bool       isBumpRow = false;
            CharString parentAlbedoKey;
        };

        static bool IsMeshFullyHiddenByBones(const MetroMesh* mesh, const bool* hiddenBonesMask) {
            if (!mesh || !hiddenBonesMask || !mesh->skinned || mesh->vertices.empty()) {
                return false;
            }
            for (const MetroVertex& v : mesh->vertices) {
                bool anyVisibleBone = false;
                bool anyWeight = false;
                for (int k = 0; k < 4; ++k) {
                    if (v.weights[k] > 0) {
                        anyWeight = true;
                        const size_t b = scast<size_t>(v.bones[k]);
                        if (b >= 256 || !hiddenBonesMask[b]) {
                            anyVisibleBone = true;
                            break;
                        }
                    }
                }
                if (!anyWeight) {
                    const size_t b0 = scast<size_t>(v.bones[0]);
                    if (b0 >= 256 || !hiddenBonesMask[b0]) {
                        anyVisibleBone = true;
                    }
                }
                if (anyVisibleBone) {
                    return false;
                }
            }
            return true;
        }

        static void CollectUniqueModelTextures(const MetroModel* mdl,
                                               const char* hostLabel,
                                               const bool* hiddenBonesMask,
                                               MyArray<CollectedModelTexInfo>& outList,
                                               MyDict<CharString, size_t>& indexByKey) {
            if (!mdl) return;
            for (size_t i = 0; i < mdl->GetNumMeshes(); ++i) {
                const MetroMesh* mesh = mdl->GetMesh(i);
                if (!mesh || mesh->materials.empty()) continue;
                if (IsMeshFullyHiddenByBones(mesh, hiddenBonesMask)) continue;
                const CharString& matTex = mesh->materials[0];
                if (matTex.empty()) continue;
                const CharString key = mex::TextureMipResolver::NormalizeTextureKey(matTex);
                if (key.empty()) continue;
                auto it = indexByKey.find(key);
                if (it != indexByKey.end()) {
                    outList[it->second].meshCount++;
                } else {
                    CollectedModelTexInfo info;
                    info.logicalName = key;
                    info.rawName = matTex;
                    info.hostLabel = hostLabel ? hostLabel : "";
                    info.meshCount = 1;
                    info.isBumpRow = false;
                    indexByKey[key] = outList.size();
                    outList.push_back(info);
                }
            }
        }

        static CharString ShortTextureDisplayName(const CharString& logicalName) {
            size_t slash = logicalName.find_last_of("\\/");
            return (slash != CharString::npos && slash + 1 < logicalName.size())
                ? logicalName.substr(slash + 1)
                : logicalName;
        }

        struct ModelTexRowData {
            CharString               logicalName;
            CharString               rawMaterialTex;
            CharString               activeVariant;
            MyArray<CharString>      availableVariants;
            CharString               displayName;
            CharString               hostLabel;
            int                      meshCount = 0;
            bool                     isBumpRow = false;
            mex::TextureTierInventory inv;
            mex::ResolvedTextureMip  resolved;
            size_t                   overrideDim = 0;
        };

        struct SubModelTexSource {
            const MetroModel* model = nullptr;
            const bool*       hiddenMask = nullptr;
        };

        static void BuildModelTextureRows(const MetroModel* primaryLod,
                                          const bool* primaryHiddenMask,
                                          const MetroModel* attachedModel,
                                          const bool* attachedHiddenMask,
                                          const MyArray<SubModelTexSource>& subModels,
                                          const mex::TextureMipPolicy& policy,
                                          MyArray<ModelTexRowData>& outRows) {
            outRows.clear();
            const MetroFileSystem& mfs = MetroFileSystem::Get();
            MyArray<CollectedModelTexInfo> rawList;
            MyDict<CharString, size_t> indexByKey;
            CollectUniqueModelTextures(primaryLod, "Primary", primaryHiddenMask, rawList, indexByKey);
            CollectUniqueModelTextures(attachedModel, "Attached", attachedHiddenMask, rawList, indexByKey);
            for (const auto& sm : subModels) {
                CollectUniqueModelTextures(sm.model, "Module", sm.hiddenMask, rawList, indexByKey);
            }

            // Optionally collect separate bump rows when syncBumpWithAlbedo == false
            MyDict<CharString, bool> seenBumpKeys;
            for (const auto& item : rawList) {
                const CharString activeVar = policy.GetTextureVariant(item.rawName);
                const CharString effTex = activeVar.empty() ? item.rawName : activeVar;
                const CharString effKey = mex::TextureMipResolver::NormalizeTextureKey(effTex);

                ModelTexRowData row;
                row.logicalName = effKey;
                row.rawMaterialTex = item.rawName;
                row.activeVariant = activeVar;
                row.availableVariants = mex::TextureMipResolver::DiscoverTextureVariants(mfs, item.rawName);
                row.displayName = ShortTextureDisplayName(effKey);
                row.hostLabel = item.hostLabel;
                row.meshCount = item.meshCount;
                row.isBumpRow = false;
                row.inv = mex::TextureMipResolver::ProbeInventory(mfs, effTex);
                row.overrideDim = policy.GetOverride(effKey);
                row.resolved = mex::TextureMipResolver::Resolve(row.inv, policy, 0);
                outRows.push_back(row);

                if (!policy.syncBumpWithAlbedo && !row.inv.bumpName.empty()) {
                    const CharString bumpKey = mex::TextureMipResolver::NormalizeTextureKey(row.inv.bumpName);
                    if (!bumpKey.empty() && seenBumpKeys.find(bumpKey) == seenBumpKeys.end()) {
                        seenBumpKeys[bumpKey] = true;
                        ModelTexRowData bRow;
                        bRow.logicalName = bumpKey;
                        bRow.displayName = ShortTextureDisplayName(bumpKey);
                        bRow.hostLabel = item.hostLabel;
                        bRow.meshCount = item.meshCount;
                        bRow.isBumpRow = true;
                        bRow.inv = mex::TextureMipResolver::ProbeInventory(mfs, row.inv.bumpName);
                        bRow.overrideDim = policy.GetOverride(bumpKey);
                        bRow.resolved = mex::TextureMipResolver::Resolve(bRow.inv, policy, 0);
                        outRows.push_back(bRow);
                    }
                }
            }
        }
    } // anonymous namespace

    void MainForm::UpdateActiveLodStatsUi() {
        if (!mRenderPanel || !mModelInfoPanel) return;
        const int verts = mRenderPanel->GetActiveLodVertexCount();
        const int tris = mRenderPanel->GetActiveLodTriangleCount();
        mModelInfoPanel->MdlPropVerticesText = verts.ToString();
        mModelInfoPanel->MdlPropTrianglesText = tris.ToString();
        this->RefreshModelTexturesPanelUi();
        char buf[160] = {};
        std::snprintf(buf, sizeof(buf), "LOD %d (verts=%d tris=%d)", mRenderPanel->GetCurrentLod(), verts, tris);
        mex::TelemetryLog::Get().PushUiAction("SelectLod", buf);
    }

    void MainForm::RefreshModelTexturesPanelUi() {
        if (!mModelInfoPanel || !mRenderPanel) return;
        const mex::TextureMipPolicy* policy = mRenderPanel->GetTextureMipPolicy();
        mex::TextureMipPolicy fallbackPolicy;
        if (!policy) policy = &fallbackPolicy;

        const MetroModel* activeLod = mRenderPanel->GetActiveLodModel();
        const MetroModel* attached = mRenderPanel->GetAttachedModel();
        MyArray<SubModelTexSource> subModels;
        const int subCnt = mRenderPanel->GetSubAttachmentCount();
        for (int si = 0; si < subCnt; ++si) {
            const MetroModel* sm = mRenderPanel->GetSubAttachmentModel(si);
            if (sm) {
                SubModelTexSource src;
                src.model = sm;
                src.hiddenMask = mRenderPanel->GetSubAttachmentHiddenBonesMask(si);
                subModels.push_back(src);
            }
        }

        MyArray<ModelTexRowData> rows;
        BuildModelTextureRows(
            activeLod, mRenderPanel->GetHiddenBonesMaskForHost(true),
            attached, mRenderPanel->GetHiddenBonesMaskForHost(false),
            subModels, *policy, rows);

        auto uiList = gcnew System::Collections::Generic::List<MetroEXControls::ModelTextureItemEntry^>(scast<int>(rows.size()));
        for (const auto& r : rows) {
            auto entry = gcnew MetroEXControls::ModelTextureItemEntry();
            entry->LogicalName = ToNetString(r.logicalName);
            entry->DisplayName = ToNetString(r.displayName);
            entry->SourceName = ToNetString(r.inv.sourceName);
            entry->BumpName = ToNetString(r.inv.bumpName);
            entry->NativeTiersLabel = ToNetString(r.inv.FormatNativeTiersLabel());
            entry->EffectiveDim = scast<int>(r.resolved.effectiveDim);
            entry->OverrideDim = scast<int>(r.overrideDim);
            entry->ResolveSource = scast<int>(r.resolved.source);
            entry->IsBumpRow = r.isBumpRow;
            entry->MeshCount = r.meshCount;
            entry->HostLabel = ToNetString(r.hostLabel);
            entry->RawMaterialTex = ToNetString(r.rawMaterialTex);
            entry->ActiveVariant = ToNetString(r.activeVariant);
            if (!r.availableVariants.empty()) {
                entry->AvailableVariants = gcnew array<String^>(scast<int>(r.availableVariants.size()));
                for (size_t vi = 0; vi < r.availableVariants.size(); ++vi) {
                    entry->AvailableVariants[scast<int>(vi)] = ToNetString(r.availableVariants[vi]);
                }
            }

            MyArray<int> availDims;
            MyArray<int> nativeDims;
            for (const auto& t : r.inv.tiers) {
                availDims.push_back(scast<int>(t.dim));
                if (t.isNativeVfsFile) {
                    nativeDims.push_back(scast<int>(t.dim));
                }
            }
            entry->AvailableDims = gcnew array<int>(scast<int>(availDims.size()));
            for (size_t i = 0; i < availDims.size(); ++i) entry->AvailableDims[scast<int>(i)] = availDims[i];
            entry->NativeVfsDims = gcnew array<int>(scast<int>(nativeDims.size()));
            for (size_t i = 0; i < nativeDims.size(); ++i) entry->NativeVfsDims[scast<int>(i)] = nativeDims[i];

            uiList->Add(entry);
        }

        mModelInfoPanel->SetModelTexturesState(
            scast<int>(policy->globalTargetDim),
            scast<int>(policy->missingTierFallbackDim),
            policy->syncBumpWithAlbedo,
            uiList);
        const MEXSettings& s = MEXSettings::Get();
        mModelInfoPanel->SetTextureExportMipOptions(
            s.extraction.textureExportAllMips,
            s.extraction.textureExportSelectedMipOnly,
            s.extraction.textureExportFallbackLowerMip);
    }

    String^ MainForm::BuildModelTexturesJson() {
        mex::JsonBuilder jb;
        jb.BeginArray();
        if (mRenderPanel) {
            const mex::TextureMipPolicy* policy = mRenderPanel->GetTextureMipPolicy();
            mex::TextureMipPolicy fallbackPolicy;
            if (!policy) policy = &fallbackPolicy;

            MyArray<SubModelTexSource> subModels;
            const int subCnt = mRenderPanel->GetSubAttachmentCount();
            for (int si = 0; si < subCnt; ++si) {
                const MetroModel* sm = mRenderPanel->GetSubAttachmentModel(si);
                if (sm) {
                    SubModelTexSource src;
                    src.model = sm;
                    src.hiddenMask = mRenderPanel->GetSubAttachmentHiddenBonesMask(si);
                    subModels.push_back(src);
                }
            }

            MyArray<ModelTexRowData> rows;
            BuildModelTextureRows(
                mRenderPanel->GetActiveLodModel(), mRenderPanel->GetHiddenBonesMaskForHost(true),
                mRenderPanel->GetAttachedModel(), mRenderPanel->GetHiddenBonesMaskForHost(false),
                subModels, *policy, rows);
            for (const auto& r : rows) {
                jb.BeginObject();
                jb.KVString("logicalName", r.logicalName);
                jb.KVString("rawMaterialTex", r.rawMaterialTex);
                jb.KVString("activeVariant", r.activeVariant);
                jb.KVInt("variantCount", scast<int>(r.availableVariants.size()));
                jb.KVString("displayName", r.displayName);
                jb.KVString("sourceName", r.inv.sourceName);
                jb.KVString("bumpName", r.inv.bumpName);
                jb.KVString("nativeTiersLabel", r.inv.FormatNativeTiersLabel());
                jb.KVInt("effectiveDim", scast<int>(r.resolved.effectiveDim));
                jb.KVInt("overrideDim", scast<int>(r.overrideDim));
                jb.KVInt("resolveSource", scast<int>(r.resolved.source));
                jb.KVBool("lackedGlobalTarget", r.resolved.lackedGlobalTarget);
                jb.KVBool("isBumpRow", r.isBumpRow);
                jb.KVInt("meshCount", r.meshCount);
                jb.KVString("host", r.hostLabel);
                jb.Key("availableDims");
                jb.BeginArray();
                for (const auto& t : r.inv.tiers) jb.ValueInt(scast<int>(t.dim));
                jb.EndArray();
                jb.Key("nativeVfsDims");
                jb.BeginArray();
                for (const auto& t : r.inv.tiers) {
                    if (t.isNativeVfsFile) jb.ValueInt(scast<int>(t.dim));
                }
                jb.EndArray();
                jb.EndObject();
            }
        }
        jb.EndArray();
        return ToNetString(jb.Str());
    }

    void MainForm::SetViewerTextureMipGlobal(int dim) {
        if (dim < 0) dim = 0;
        MEXSettings::Get().ui.textureMipGlobalTarget = dim;
        MEXSettings::Get().Save();
        if (mRenderPanel) {
            mRenderPanel->SetTextureMipGlobalTarget(dim);
        }
        this->RefreshModelTexturesPanelUi();
        mex::TelemetryLog::Get().PushUiAction("TextureMipGlobal", dim == 0 ? "Auto (Max)" : (std::to_string(dim) + "px"));
    }

    void MainForm::SetViewerTextureMipFallback(int dim) {
        if (dim < 0) dim = 0;
        MEXSettings::Get().ui.textureMipMissingFallback = dim;
        MEXSettings::Get().Save();
        if (mRenderPanel) {
            mRenderPanel->SetTextureMipMissingFallback(dim);
        }
        this->RefreshModelTexturesPanelUi();
        mex::TelemetryLog::Get().PushUiAction("TextureMipFallback", dim == 0 ? "Max Available" : (std::to_string(dim) + "px"));
    }

    void MainForm::SetViewerTextureMipSyncBump(bool sync) {
        MEXSettings::Get().ui.textureMipSyncBump = sync;
        MEXSettings::Get().Save();
        if (mRenderPanel) {
            mRenderPanel->SetTextureMipSyncBump(sync);
        }
        this->RefreshModelTexturesPanelUi();
        mex::TelemetryLog::Get().PushUiAction("TextureMipSyncBump", sync ? "Synced" : "Separate");
    }

    void MainForm::SetViewerTextureMipOverride(String^ texName, int dim) {
        if (String::IsNullOrWhiteSpace(texName)) return;
        if (mRenderPanel) {
            mRenderPanel->SetTextureMipOverride(texName, dim);
        }
        this->RefreshModelTexturesPanelUi();
        mex::TelemetryLog::Get().PushUiAction("TextureMipOverride",
            NetToCharStr(texName) + " -> " + (dim <= 0 ? "Inherit" : (std::to_string(dim) + "px")));
    }

    void MainForm::SetViewerTextureVariantOverride(String^ rawTexName, String^ overrideTexStem) {
        if (String::IsNullOrWhiteSpace(rawTexName)) return;
        if (mRenderPanel) {
            mRenderPanel->SetTextureVariantOverride(rawTexName, overrideTexStem);
        }
        this->RefreshModelTexturesPanelUi();
        mex::TelemetryLog::Get().PushUiAction("TextureVariantOverride",
            NetToCharStr(rawTexName) + " -> " + (String::IsNullOrWhiteSpace(overrideTexStem) ? CharString("(default)") : NetToCharStr(overrideTexStem)));
    }

    void MainForm::SetViewerGasmaskGlassState(int stateIndex) {
        if (mRenderPanel) {
            mRenderPanel->SetGasmaskGlassState(stateIndex);
        }
        this->RefreshGasmaskGlassStateUi();
        this->RefreshModelTexturesPanelUi();
        this->UpdateViewportSceneFooterUi();
        mex::TelemetryLog::Get().PushUiAction("GasmaskGlassState", "state=" + std::to_string(stateIndex));
    }

    void MainForm::ResetViewerTextureMipOverrides() {
        if (mRenderPanel) {
            mRenderPanel->ClearTextureMipOverrides();
        }
        this->RefreshModelTexturesPanelUi();
        mex::TelemetryLog::Get().PushUiAction("TextureMipReset", "cleared all per-texture overrides");
    }

    void MainForm::SetViewerTextureExportMipOptions(bool allMips, bool selectedOnly, bool fallbackLower) {
        if (allMips && selectedOnly) selectedOnly = false;
        MEXSettings& s = MEXSettings::Get();
        s.extraction.textureExportAllMips = allMips;
        s.extraction.textureExportSelectedMipOnly = selectedOnly;
        s.extraction.textureExportFallbackLowerMip = fallbackLower;
        s.Save();
        if (mModelInfoPanel) {
            mModelInfoPanel->SetTextureExportMipOptions(allMips, selectedOnly, fallbackLower);
        }
        mex::TelemetryLog::Get().PushUiAction("TextureExportMipOpts",
            CharString("all=") + (allMips ? "1" : "0") +
            " selOnly=" + (selectedOnly ? "1" : "0") +
            " fallbackLower=" + (fallbackLower ? "1" : "0"));
    }

    void MainForm::mModelInfoPanel_TextureMipGlobalChanged(int dim) {
        this->SetViewerTextureMipGlobal(dim);
    }

    void MainForm::mModelInfoPanel_TextureMipFallbackChanged(int dim) {
        this->SetViewerTextureMipFallback(dim);
    }

    void MainForm::mModelInfoPanel_TextureMipSyncBumpToggled(bool sync) {
        this->SetViewerTextureMipSyncBump(sync);
    }

    void MainForm::mModelInfoPanel_TextureMipOverrideChanged(String^ texName, int dim) {
        this->SetViewerTextureMipOverride(texName, dim);
    }

    void MainForm::mModelInfoPanel_TextureVariantChanged(String^ rawTexName, String^ overrideTexStem) {
        this->SetViewerTextureVariantOverride(rawTexName, overrideTexStem);
    }

    void MainForm::mModelInfoPanel_GasmaskGlassStateChanged(int stateIndex) {
        this->SetViewerGasmaskGlassState(stateIndex);
    }

    void MainForm::mModelInfoPanel_GasmaskVariantSelected(String^ variantId) {
        if (String::IsNullOrWhiteSpace(variantId)) return;
        String^ charPath = String::Empty;
        const MetroModel* charMdl = nullptr;
        if (this->GetCurrentHumanCharacterContext(charPath, charMdl) && mLastGasmaskVariantByChar != nullptr) {
            const CharString charKey = mex::WeaponAttachmentCatalog::NormalizeRelativeModelKey(NetToCharStr(charPath));
            if (!charKey.empty()) {
                mLastGasmaskVariantByChar[ToNetString(charKey)] = variantId;
            }
        }
        this->SetViewerWeaponAttachment(variantId, true);
    }

    void MainForm::mModelInfoPanel_TextureMipResetOverridesClicked() {
        this->ResetViewerTextureMipOverrides();
    }

    void MainForm::mModelInfoPanel_TextureExportMipOptionsChanged(bool allMips, bool selectedOnly, bool fallbackLower) {
        this->SetViewerTextureExportMipOptions(allMips, selectedOnly, fallbackLower);
    }

    void MainForm::mModelInfoPanel_ExportModelTexturesClicked() {
        this->ExportModelTexturesInteractive();
    }

    bool MainForm::ExportModelTexturesInteractive() {
        if (!mRenderPanel) return false;
        const MetroModel* activeLod = mRenderPanel->GetActiveLodModel();
        if (!activeLod) return false;

        fs::path folderPath = ChooseFolderSafe(this, "Choose output directory for model textures...");
        if (folderPath.empty()) return true;

        mex::ExtractionOptions opts = mex::ExtractionOptions::FromSettings(MEXSettings::Get());
        if (const mex::TextureMipPolicy* pol = mRenderPanel->GetTextureMipPolicy()) {
            opts.txMipPolicy = *pol;
        }

        String^ srcName = (mSelectedFileHandle != kInvalidHandle)
            ? ToNetString(MetroFileSystem::Get().GetName(mSelectedFileHandle))
            : MetroEXControls::UiStrings::T(L"model", L"модель");
        String^ title = MetroEXControls::UiStrings::T(L"EXPORT MODEL TEXTURES", L"ЭКСПОРТ ТЕКСТУР МОДЕЛИ");
        String^ route = srcName + L"  ->  " + PathToString(folderPath);
        return this->RunExportInTerminal(title, route, folderPath,
            MakeModelTexturesExportJob(activeLod, opts, folderPath));
    }

    void MainForm::SetViewerMotion(int motionIdx) {
        if (motionIdx < 0) {
            if (mModelInfoPanel) {
                mModelInfoPanel->SelectMotionSilently(-1);
                mModelInfoPanel->MdlPropPlayStopAnimBtnText = MetroEXControls::UiStrings::T(L"Play", L"Старт");
            }
            if (mRenderPanel) {
                mRenderPanel->ClearMotion();
                this->SyncWeaponAttachmentsForCurrentMotion(false);
                this->UpdateViewportModelInfoBanner();
                this->UpdateMotionSubstBannerUi();
                this->UpdateLegacyMotionBannerUi();
                this->PopulateBonesListUi();
                this->RebuildSelectedBoneTimelineSeries();
                this->UpdateSelectedBoneMetricsUi();
                this->UpdateViewportHud();
            }
            return;
        }
        if (mModelInfoPanel && motionIdx < mModelInfoPanel->MotionsCount) {
            mModelInfoPanel->SelectMotionSilently(motionIdx);
        }
        if (mRenderPanel) {
            mRenderPanel->SwitchMotion(scast<size_t>(motionIdx));
            this->LogMotionSelectionAudit(motionIdx);
            this->TryAutoAttachHudForCurrentMotion();
            if (mModelInfoPanel) {
                mModelInfoPanel->MdlPropPlayStopAnimBtnText = mRenderPanel->IsPlayingAnim()
                    ? MetroEXControls::UiStrings::T(L"Stop", L"Стоп")
                    : MetroEXControls::UiStrings::T(L"Play", L"Старт");
            }
            this->UpdateMotionSubstBannerUi();
            this->UpdateLegacyMotionBannerUi();
            this->PopulateBonesListUi();
            this->RebuildSelectedBoneTimelineSeries();
            this->UpdateSelectedBoneMetricsUi();
            this->UpdateViewportHud();
        }
    }

    void MainForm::SetViewerPlayAnim(bool play) {
        if (mRenderPanel) {
            mRenderPanel->PlayAnim(play);
            if (mModelInfoPanel) {
                mModelInfoPanel->MdlPropPlayStopAnimBtnText = mRenderPanel->IsPlayingAnim()
                    ? MetroEXControls::UiStrings::T(L"Stop", L"Стоп")
                    : MetroEXControls::UiStrings::T(L"Play", L"Старт");
            }
        }
    }

    void MainForm::SetViewerAnimTime(float seconds) {
        if (mRenderPanel) {
            mRenderPanel->SetAnimationTime(seconds);
        }
    }

    void MainForm::ResetViewerCamera() {
        if (mRenderPanel) {
            mRenderPanel->ResetCamera(true);
            this->UpdateViewportHud();
        }
    }

    void MainForm::FocusViewerModel() {
        if (mRenderPanel) {
            mRenderPanel->FocusModel(true);
            this->UpdateViewportHud();
        }
    }

    bool MainForm::FocusViewerFace(String^ facePresetName) {
        if (!mRenderPanel) return false;
        const bool ok = mRenderPanel->FocusFace(facePresetName);
        this->UpdateViewportHud();
        return ok;
    }

    void MainForm::SetViewerShowFaceBounds(bool show) {
        if (mRenderPanel) {
            mRenderPanel->SetShowFaceBounds(show);
            this->UpdateViewportHud();
        }
    }

    void MainForm::SetViewerCameraPreset(String^ presetName) {
        if (mRenderPanel) {
            mRenderPanel->SetCameraPreset(presetName);
            this->UpdateViewportHud();
        }
    }

    void MainForm::SetViewerCameraAngles(float yawDeg, float pitchDeg) {
        if (mRenderPanel) {
            mRenderPanel->SetCameraAngles(yawDeg, pitchDeg);
            this->UpdateCameraHudLabel();
        }
    }

    void MainForm::StepViewerCameraAngles(float deltaYawDeg, float deltaPitchDeg) {
        if (mRenderPanel) {
            mRenderPanel->StepCameraAngles(deltaYawDeg, deltaPitchDeg);
            this->UpdateCameraHudLabel();
        }
    }

    void MainForm::SetViewerCameraDistance(float distance) {
        if (mRenderPanel) {
            mRenderPanel->SetCameraDistance(distance);
            this->UpdateCameraHudLabel();
        }
    }

    void MainForm::SetViewerAngleStepDeg(float stepDeg) {
        if (mRenderPanel) {
            mRenderPanel->SetAngleStepDeg(stepDeg);
            this->UpdateViewportHud();
        }
    }

    void MainForm::OrbitViewerCamera(float dx, float dy, float zoomDelta) {
        if (mRenderPanel) {
            mRenderPanel->OrbitCamera(dx, dy, zoomDelta);
            this->UpdateCameraHudLabel();
        }
    }

    void MainForm::PanViewerCamera(float dx, float dy) {
        if (mRenderPanel) {
            mRenderPanel->PanCamera(dx, dy);
            this->UpdateCameraHudLabel();
        }
    }

    void MainForm::FlyViewerCamera(float rightUnits, float upUnits, float forwardUnits) {
        if (mRenderPanel) {
            mRenderPanel->FlyCamera(rightUnits, upUnits, forwardUnits);
            this->UpdateCameraHudLabel();
        }
    }

    bool MainForm::IsArchiveDashboardVisible() {
        return (mWelcomePanel != nullptr && mWelcomePanel->Visible && mDashboardCard != nullptr && mDashboardCard->Visible);
    }

    static void CompositeControlIfVisible(Control^ ctrl, Form^ baseForm, Bitmap^ destBmp) {
        if (ctrl == nullptr || ctrl->IsDisposed || !ctrl->Visible || ctrl->Width <= 0 || ctrl->Height <= 0) {
            return;
        }
        try {
            Bitmap^ popBmp = gcnew Bitmap(ctrl->Width, ctrl->Height, Imaging::PixelFormat::Format32bppArgb);
            ctrl->DrawToBitmap(popBmp, System::Drawing::Rectangle(0, 0, ctrl->Width, ctrl->Height));
            Point screenPt = ctrl->PointToScreen(Point(0, 0));
            Point formPt = Point(screenPt.X - baseForm->Left, screenPt.Y - baseForm->Top);
            Graphics^ g = Graphics::FromImage(destBmp);
            g->DrawImageUnscaled(popBmp, formPt);
            delete g;
            delete popBmp;
        } catch (...) {
        }
    }

    static void CompositeChildRenderPanelsRecursive(Control^ root, Form^ baseForm, Bitmap^ destBmp) {
        if (root == nullptr || root->IsDisposed || !root->Visible) {
            return;
        }
        RenderPanel^ rp = dynamic_cast<RenderPanel^>(root);
        if (rp != nullptr && rp->IsInitialized() && rp->Width > 0 && rp->Height > 0) {
            try {
                rp->ForceRender();
                Bitmap^ dxBmp = rp->CaptureFramebufferBitmap();
                if (dxBmp != nullptr) {
                    Point screenPt = rp->PointToScreen(Point(0, 0));
                    Point formPt = Point(screenPt.X - baseForm->Left, screenPt.Y - baseForm->Top);
                    Graphics^ g = Graphics::FromImage(destBmp);
                    g->DrawImageUnscaled(dxBmp, formPt);
                    delete g;
                    delete dxBmp;
                }
            } catch (...) {
            }
            return;
        }
        for each (Control^ ch in root->Controls) {
            CompositeChildRenderPanelsRecursive(ch, baseForm, destBmp);
        }
    }

    static void CompositeOpenComboBoxesRecursive(Control^ root, Form^ baseForm, Bitmap^ destBmp) {
        if (root == nullptr || root->IsDisposed || !root->Visible) {
            return;
        }
        ComboBox^ cb = dynamic_cast<ComboBox^>(root);
        if (cb != nullptr && cb->IsHandleCreated && cb->DroppedDown) {
            try {
                COMBOBOXINFO cbi = {};
                cbi.cbSize = sizeof(COMBOBOXINFO);
                HWND cbHwnd = scast<HWND>(cb->Handle.ToPointer());
                if (::GetComboBoxInfo(cbHwnd, &cbi) && cbi.hwndList != nullptr && ::IsWindowVisible(cbi.hwndList)) {
                    ::UpdateWindow(cbi.hwndList);
                    RECT rc = {};
                    if (::GetWindowRect(cbi.hwndList, &rc)) {
                        const int pw = rc.right - rc.left;
                        const int ph = rc.bottom - rc.top;
                        if (pw > 0 && ph > 0) {
                            // Use Format32bppRgb (opaque, ignores GDI alpha=0) so PrintWindow output is never invisible
                            Bitmap^ listBmp = gcnew Bitmap(pw, ph, Imaging::PixelFormat::Format32bppRgb);
                            Graphics^ listG = Graphics::FromImage(listBmp);
                            IntPtr hdcPtr = listG->GetHdc();
                            HDC hdc = scast<HDC>(hdcPtr.ToPointer());
                            BOOL ok = ::PrintWindow(cbi.hwndList, hdc, 0x00000002u); // PW_RENDERFULLCONTENT
                            if (!ok) {
                                ok = ::PrintWindow(cbi.hwndList, hdc, 0u);
                            }
                            if (!ok) {
                                ::SendMessageW(cbi.hwndList, WM_PRINT, rcast<WPARAM>(hdc),
                                               PRF_CLIENT | PRF_NONCLIENT | PRF_ERASEBKGND | PRF_CHILDREN);
                            }
                            listG->ReleaseHdc(hdcPtr);
                            delete listG;

                            Point formPt(rc.left - baseForm->Left, rc.top - baseForm->Top);
                            Graphics^ dstG = Graphics::FromImage(destBmp);
                            dstG->DrawImageUnscaled(listBmp, formPt);
                            delete dstG;
                            delete listBmp;
                        }
                    }
                }
            } catch (...) {
            }
            return;
        }
        for each (Control^ ch in root->Controls) {
            CompositeOpenComboBoxesRecursive(ch, baseForm, destBmp);
        }
    }

    static Control^ FindControlRecursive(Control^ root, String^ name) {
        if (root == nullptr || String::IsNullOrEmpty(name)) return nullptr;
        if (String::Equals(root->Name, name, StringComparison::OrdinalIgnoreCase)) {
            return root;
        }
        for each (Control^ ch in root->Controls) {
            Control^ found = FindControlRecursive(ch, name);
            if (found != nullptr) return found;
        }
        return nullptr;
    }

    static ToolStripItem^ FindToolStripItemRecursive(ToolStripItemCollection^ items, String^ name) {
        if (items == nullptr || String::IsNullOrEmpty(name)) return nullptr;
        for each (ToolStripItem^ it in items) {
            if (String::Equals(it->Name, name, StringComparison::OrdinalIgnoreCase)) {
                return it;
            }
            ToolStripDropDownItem^ ddi = dynamic_cast<ToolStripDropDownItem^>(it);
            if (ddi != nullptr && ddi->DropDownItems->Count > 0) {
                ToolStripItem^ sub = FindToolStripItemRecursive(ddi->DropDownItems, name);
                if (sub != nullptr) return sub;
            }
        }
        return nullptr;
    }

    static TreeNode^ FindTreeNodeByNameOrPath(TreeNodeCollection^ nodes, String^ query) {
        if (nodes == nullptr || String::IsNullOrEmpty(query)) return nullptr;
        for (int i = 0; i < nodes->Count; ++i) {
            TreeNode^ n = nodes[i];
            if (String::Equals(n->Text, query, StringComparison::OrdinalIgnoreCase) ||
                String::Equals(n->FullPath, query, StringComparison::OrdinalIgnoreCase) ||
                n->FullPath->EndsWith(L"\\" + query, StringComparison::OrdinalIgnoreCase)) {
                return n;
            }
            TreeNode^ sub = FindTreeNodeByNameOrPath(n->Nodes, query);
            if (sub != nullptr) return sub;
        }
        return nullptr;
    }

    static int CountExpandedDescendants(TreeNode^ node) {
        if (node == nullptr) return 0;
        int cnt = 0;
        for (int i = 0; i < node->Nodes->Count; ++i) {
            TreeNode^ ch = node->Nodes[i];
            if (ch->IsExpanded) ++cnt;
            cnt += CountExpandedDescendants(ch);
        }
        return cnt;
    }

    static bool IsPrecisionDrawerTarget(String^ target) {
        if (String::IsNullOrEmpty(target)) return false;
        return String::Equals(target, L"btnVpFace", StringComparison::OrdinalIgnoreCase) ||
               String::Equals(target, L"cmbVpFacePreset", StringComparison::OrdinalIgnoreCase) ||
               String::Equals(target, L"btnVpFaceBox", StringComparison::OrdinalIgnoreCase) ||
               String::Equals(target, L"btnStep01", StringComparison::OrdinalIgnoreCase) ||
               String::Equals(target, L"btnStep1", StringComparison::OrdinalIgnoreCase) ||
               String::Equals(target, L"btnStep5", StringComparison::OrdinalIgnoreCase) ||
               String::Equals(target, L"btnStep15", StringComparison::OrdinalIgnoreCase) ||
               String::Equals(target, L"btnYawMinus", StringComparison::OrdinalIgnoreCase) ||
               String::Equals(target, L"btnYawPlus", StringComparison::OrdinalIgnoreCase) ||
               String::Equals(target, L"btnPitchPlus", StringComparison::OrdinalIgnoreCase) ||
               String::Equals(target, L"btnPitchMinus", StringComparison::OrdinalIgnoreCase) ||
               String::Equals(target, L"btnPitchZero", StringComparison::OrdinalIgnoreCase);
    }

    static bool IsAlphaFxDrawerTarget(String^ target) {
        if (String::IsNullOrEmpty(target)) return false;
        return String::Equals(target, L"btnVpFxToggle", StringComparison::OrdinalIgnoreCase) ||
               String::Equals(target, L"cmbVpAlphaMode", StringComparison::OrdinalIgnoreCase) ||
               String::Equals(target, L"trkVpAlphaCut", StringComparison::OrdinalIgnoreCase) ||
               String::Equals(target, L"trkVpAlphaOp", StringComparison::OrdinalIgnoreCase) ||
               String::Equals(target, L"trkVpAlphaSmooth", StringComparison::OrdinalIgnoreCase) ||
               String::Equals(target, L"trkVpAlphaAngle", StringComparison::OrdinalIgnoreCase) ||
               String::Equals(target, L"btnVpA2CToggle", StringComparison::OrdinalIgnoreCase) ||
               String::Equals(target, L"btnVpAaCycle", StringComparison::OrdinalIgnoreCase) ||
               String::Equals(target, L"btnVpAlphaReset", StringComparison::OrdinalIgnoreCase);
    }

    static bool IsRigLayersDrawerTarget(String^ target) {
        if (String::IsNullOrEmpty(target)) return false;
        return String::Equals(target, L"cmbPartitionMode", StringComparison::OrdinalIgnoreCase) ||
               String::Equals(target, L"cmbFaceBase", StringComparison::OrdinalIgnoreCase) ||
               String::Equals(target, L"btnFaceDelta", StringComparison::OrdinalIgnoreCase) ||
               String::Equals(target, L"btnMotionSubst", StringComparison::OrdinalIgnoreCase);
    }

    String^ MainForm::PerformUiActionJson(String^ action, String^ target, String^ value) {
        String^ act = (action == nullptr) ? L"" : action->ToLowerInvariant();
        mex::JsonBuilder jb;
        jb.BeginObject();

        if (act == L"click") {
            if (IsPrecisionDrawerTarget(target) && mViewportPrecisionBar && !mViewportPrecisionBar->Visible) {
                mViewportPrecisionBar->Visible = true;
                this->UpdateViewportHud();
            }
            if (IsAlphaFxDrawerTarget(target) && mViewportAlphaFxBar && !mViewportAlphaFxBar->Visible) {
                mViewportAlphaFxBar->Visible = true;
                this->UpdateViewportHud();
            }
            if (IsRigLayersDrawerTarget(target) && mModelInfoPanel && !mModelInfoPanel->RigLayersExpanded) {
                mModelInfoPanel->RigLayersExpanded = true;
            }

            Control^ ctrl = nullptr;
            if (mActiveAttachDialog && !mActiveAttachDialog->IsDisposed) {
                ctrl = FindControlRecursive(mActiveAttachDialog, target);
            }
            if (ctrl == nullptr && mMcpPreviewDialog && !mMcpPreviewDialog->IsDisposed) {
                ctrl = FindControlRecursive(mMcpPreviewDialog, target);
            }
            if (ctrl == nullptr && mDlgLocalizationEditor && !mDlgLocalizationEditor->IsDisposed) {
                ctrl = FindControlRecursive(mDlgLocalizationEditor, target);
            }
            if (ctrl == nullptr && mDlgModelInfo && !mDlgModelInfo->IsDisposed) {
                ctrl = FindControlRecursive(mDlgModelInfo, target);
            }
            if (ctrl == nullptr) {
                ctrl = FindControlRecursive(this, target);
            }

            if (ctrl != nullptr) {
                Button^ btn = dynamic_cast<Button^>(ctrl);
                CheckBox^ chk = dynamic_cast<CheckBox^>(ctrl);
                RadioButton^ rb = dynamic_cast<RadioButton^>(ctrl);
                TabPage^ tp = dynamic_cast<TabPage^>(ctrl);
                if (btn != nullptr) {
                    btn->PerformClick();
                } else if (chk != nullptr) {
                    chk->Checked = !chk->Checked;
                } else if (rb != nullptr) {
                    rb->Checked = true;
                } else if (tp != nullptr && dynamic_cast<TabControl^>(tp->Parent) != nullptr) {
                    safe_cast<TabControl^>(tp->Parent)->SelectedTab = tp;
                } else if (dynamic_cast<Label^>(ctrl) != nullptr) {
                    this->InvokeOnClick(ctrl, EventArgs::Empty);
                } else {
                    ctrl->Focus();
                }
                Application::DoEvents();
                jb.KVBool("ok", true);
                jb.KVString("action", "click");
                jb.KVString("target", NetToCharStr(ctrl->Name));
                jb.KVString("controlType", NetToCharStr(ctrl->GetType()->Name));
                jb.KVBool("deepCollapseTree", this->GetDeepCollapseTree());
                jb.KVBool("autoPlayAnimations", this->GetAutoPlayAnimations());
                jb.KVBool("playingAnim", mRenderPanel != nullptr && mRenderPanel->IsPlayingAnim());
                jb.KVBool("projectionOrtho", mRenderPanel != nullptr && mRenderPanel->GetProjectionOrtho());
                jb.KVBool("showBoneNames", mRenderPanel != nullptr && mRenderPanel->GetShowBoneNames());
                jb.KVUInt("boneSectionMask", mRenderPanel != nullptr ? mRenderPanel->GetBoneSectionMask() : 0u);
                jb.KVString("activeInspectorTab", NetToCharStr(this->GetViewerInspectorTab()));
                jb.KVBool("faceFxPlaying", mRenderPanel != nullptr && mRenderPanel->IsPlayingFaceFX());
                jb.KVBool("precisionBarVisible", mViewportPrecisionBar != nullptr && mViewportPrecisionBar->Visible);
                jb.KVBool("alphaFxBarVisible", mViewportAlphaFxBar != nullptr && mViewportAlphaFxBar->Visible);
                if (mRenderPanel != nullptr) {
                    jb.KVBool("enableFxShaders", mRenderPanel->GetEnableFxShaders());
                    jb.KVBool("enableAlphaToCoverage", mRenderPanel->GetEnableAlphaToCoverage());
                    jb.KVInt("alphaOverrideMode", mRenderPanel->GetAlphaOverrideMode());
                    jb.KVInt("msaaSamples", mRenderPanel->GetMsaaSampleCount());
                    jb.KVDouble("cameraYaw", mRenderPanel->GetCameraYaw());
                    jb.KVDouble("cameraPitch", mRenderPanel->GetCameraPitch());
                    jb.KVDouble("cameraDistance", mRenderPanel->GetCameraDistance());
                    jb.KVDouble("angleStepDeg", mRenderPanel->GetAngleStepDeg());
                    jb.KVBool("showFaceBounds", mRenderPanel->GetShowFaceBounds());
                    jb.KVString("faceBaseMode", NetToCharStr(this->GetViewerFaceBaseModeName()));
                    jb.KVString("activeBaseFaceName", NetToCharStr(mRenderPanel->GetActiveBaseFaceName()));
                    jb.KVBool("applyMotionSubst", mRenderPanel->GetApplyMotionSubst());
                    jb.KVBool("enableFaceDelta", mRenderPanel->GetEnableFaceDelta());
                    jb.KVString("resolvedMotionName", NetToCharStr(mRenderPanel->GetResolvedMotionName()));
                    jb.KVBool("lockRootMotion", mRenderPanel->GetLockRootMotion());
                    jb.KVString("rootMotionMode", NetToCharStr(this->GetViewerRootMotionModeName()));
                    jb.KVBool("hasMotionXForm", mRenderPanel->HasCurrentMotionXForm());
                    jb.KVInt("shadingMode", mRenderPanel->GetShadingMode());
                    jb.KVBool("grid", mRenderPanel->GetShowGrid());
                    jb.KVBool("bones", mRenderPanel->GetShowBones());
                    jb.KVBool("wireframe", mRenderPanel->GetShowWireframe());
                    jb.KVBool("collision", mRenderPanel->GetShowCollision());
                    const MetroMotion* cm = mRenderPanel->GetCurrentMotion();
                    jb.KVBool("currentMotionLoadedFromPatchOverlay", cm != nullptr && cm->IsLoadedFromPatchOverlay());
                }
                jb.KVBool("usePatchedMotions", this->GetViewerUsePatchedMotions());
                jb.KVString("motionGenerationFilter", NetToCharStr(this->GetViewerMotionGenerationName()));
                if (mModelInfoPanel != nullptr) {
                    jb.KVBool("rigLayersExpanded", mModelInfoPanel->RigLayersExpanded);
                    jb.KVBool("legacyBannerVisible", mModelInfoPanel->LegacyBannerVisible);
                    jb.KVString("legacyBannerTitle", NetToCharStr(mModelInfoPanel->LegacyBannerTitleText));
                    jb.KVString("patchToggleButtonText", NetToCharStr(mModelInfoPanel->PatchToggleButtonText));
                }
                jb.EndObject();
                return ToNetString(jb.Str());
            }

            ToolStripItem^ tsItem = FindToolStripItemRecursive(this->toolStrip1->Items, target);
            if (tsItem == nullptr && this->statusStrip1 != nullptr) {
                tsItem = FindToolStripItemRecursive(this->statusStrip1->Items, target);
            }
            cli::array<System::Windows::Forms::ContextMenuStrip^>^ ctxMenus = gcnew cli::array<System::Windows::Forms::ContextMenuStrip^>(11) {
                ctxMenuExportTexture, ctxMenuExportModel, ctxMenuExportSound,
                ctxMenuExportRaw, ctxMenuExportFolder, ctxMenuExportBin, ctxMenuExportLocalization,
                mCtxVpCamera, mCtxVpShading, mCtxVpOverlays, mCtxVpRig
            };
            if (tsItem == nullptr) {
                for each (System::Windows::Forms::ContextMenuStrip^ cm in ctxMenus) {
                    if (cm == nullptr) continue;
                    tsItem = FindToolStripItemRecursive(cm->Items, target);
                    if (tsItem != nullptr) break;
                }
            }
            if (tsItem == nullptr) {
                DlgAttachModel^ attDlg = dynamic_cast<DlgAttachModel^>(mActiveAttachDialog);
                if (attDlg == nullptr || attDlg->IsDisposed) {
                    attDlg = dynamic_cast<DlgAttachModel^>(mMcpPreviewDialog);
                }
                if (attDlg != nullptr && !attDlg->IsDisposed && attDlg->GetLayersMenu() != nullptr) {
                    tsItem = FindToolStripItemRecursive(attDlg->GetLayersMenu()->Items, target);
                }
            }
            if (tsItem == nullptr) {
                DlgLocalizationEditor^ locDlg = dynamic_cast<DlgLocalizationEditor^>(mMcpPreviewDialog);
                if (locDlg == nullptr || locDlg->IsDisposed) {
                    locDlg = mDlgLocalizationEditor;
                }
                if (locDlg != nullptr && !locDlg->IsDisposed) {
                    if (locDlg->GetOpenMenu() != nullptr) tsItem = FindToolStripItemRecursive(locDlg->GetOpenMenu()->Items, target);
                    if (tsItem == nullptr && locDlg->GetSourceMenu() != nullptr) tsItem = FindToolStripItemRecursive(locDlg->GetSourceMenu()->Items, target);
                    if (tsItem == nullptr && locDlg->GetGridMenu() != nullptr) tsItem = FindToolStripItemRecursive(locDlg->GetGridMenu()->Items, target);
                }
            }
            if (tsItem != nullptr) {
                tsItem->PerformClick();
                Application::DoEvents();
                jb.KVBool("ok", true);
                jb.KVString("action", "click");
                jb.KVString("target", NetToCharStr(tsItem->Name));
                jb.KVString("controlType", NetToCharStr(tsItem->GetType()->Name));
                jb.KVBool("projectionOrtho", mRenderPanel != nullptr && mRenderPanel->GetProjectionOrtho());
                jb.KVBool("showBoneNames", mRenderPanel != nullptr && mRenderPanel->GetShowBoneNames());
                if (mRenderPanel != nullptr) {
                    jb.KVDouble("cameraYaw", mRenderPanel->GetCameraYaw());
                    jb.KVDouble("cameraPitch", mRenderPanel->GetCameraPitch());
                    jb.KVDouble("cameraDistance", mRenderPanel->GetCameraDistance());
                    jb.KVBool("lockRootMotion", mRenderPanel->GetLockRootMotion());
                    jb.KVString("rootMotionMode", NetToCharStr(this->GetViewerRootMotionModeName()));
                    jb.KVInt("shadingMode", mRenderPanel->GetShadingMode());
                    jb.KVBool("grid", mRenderPanel->GetShowGrid());
                    jb.KVBool("bones", mRenderPanel->GetShowBones());
                    jb.KVBool("wireframe", mRenderPanel->GetShowWireframe());
                    jb.KVBool("collision", mRenderPanel->GetShowCollision());
                }
                jb.EndObject();
                return ToNetString(jb.Str());
            }

            // Backward-compatible aliases for legacy flat-bar / toolbar click targets
            bool handledAlias = false;
            if (String::Equals(target, L"toolBtnMcpStatus", StringComparison::OrdinalIgnoreCase)) {
                this->toolBtnMcpStatus_Click(nullptr, nullptr);
                handledAlias = true;
            } else if (String::Equals(target, L"btnVpGrid", StringComparison::OrdinalIgnoreCase)) {
                this->miOvGrid_Click(nullptr, nullptr);
                handledAlias = true;
            } else if (String::Equals(target, L"btnVpBones", StringComparison::OrdinalIgnoreCase)) {
                this->miOvBones_Click(nullptr, nullptr);
                handledAlias = true;
            } else if (String::Equals(target, L"btnVpBoneNames", StringComparison::OrdinalIgnoreCase)) {
                this->miOvBoneNames_Click(nullptr, nullptr);
                handledAlias = true;
            } else if (String::Equals(target, L"btnVpProj", StringComparison::OrdinalIgnoreCase) && mRenderPanel) {
                this->SetViewerProjectionOrtho(!mRenderPanel->GetProjectionOrtho());
                handledAlias = true;
            } else if (String::Equals(target, L"btnVpLockRoot", StringComparison::OrdinalIgnoreCase) && mRenderPanel) {
                const int cur = mRenderPanel->GetRootMotionMode();
                String^ nextMode = (cur == scast<int>(RootMotionMode::LockPosAndTilt)) ? L"lock_pos"
                    : ((cur == scast<int>(RootMotionMode::LockPosOnly)) ? L"raw" : L"lock_full");
                this->SetViewerRootMotionMode(nextMode);
                handledAlias = true;
            } else if (String::Equals(target, L"btnVpXForm", StringComparison::OrdinalIgnoreCase)) {
                this->miRigXForm_Click(nullptr, nullptr);
                handledAlias = true;
            } else if (String::Equals(target, L"btnVpShading", StringComparison::OrdinalIgnoreCase) && mRenderPanel) {
                this->SetViewerShadingMode((mRenderPanel->GetShadingMode() + 1) % 5);
                handledAlias = true;
            } else if (String::Equals(target, L"btnVpLeft", StringComparison::OrdinalIgnoreCase)) {
                this->miCamLeft_Click(nullptr, nullptr);
                handledAlias = true;
            } else if (String::Equals(target, L"btnVpBottom", StringComparison::OrdinalIgnoreCase)) {
                this->miCamBottom_Click(nullptr, nullptr);
                handledAlias = true;
            }
            if (handledAlias) {
                Application::DoEvents();
                jb.KVBool("ok", true);
                jb.KVString("action", "click");
                jb.KVString("target", NetToCharStr(target));
                jb.KVString("controlType", "ViewportDropdownAlias");
                jb.KVBool("projectionOrtho", mRenderPanel != nullptr && mRenderPanel->GetProjectionOrtho());
                jb.KVBool("showBoneNames", mRenderPanel != nullptr && mRenderPanel->GetShowBoneNames());
                if (mRenderPanel != nullptr) {
                    jb.KVDouble("cameraYaw", mRenderPanel->GetCameraYaw());
                    jb.KVDouble("cameraPitch", mRenderPanel->GetCameraPitch());
                    jb.KVDouble("cameraDistance", mRenderPanel->GetCameraDistance());
                    jb.KVBool("lockRootMotion", mRenderPanel->GetLockRootMotion());
                    jb.KVString("rootMotionMode", NetToCharStr(this->GetViewerRootMotionModeName()));
                    jb.KVInt("shadingMode", mRenderPanel->GetShadingMode());
                    jb.KVBool("grid", mRenderPanel->GetShowGrid());
                    jb.KVBool("bones", mRenderPanel->GetShowBones());
                    jb.KVBool("wireframe", mRenderPanel->GetShowWireframe());
                    jb.KVBool("collision", mRenderPanel->GetShowCollision());
                }
                jb.EndObject();
                return ToNetString(jb.Str());
            }

            jb.KVBool("ok", false);
            jb.KVString("error", "Control or ToolStripItem not found: " + NetToCharStr(target));
            jb.EndObject();
            return ToNetString(jb.Str());
        }

        if (act == L"filter_motions") {
            if (!mModelInfoPanel) {
                jb.KVBool("ok", false);
                jb.KVString("error", "ModelInfoPanel unavailable");
                jb.EndObject();
                return ToNetString(jb.Str());
            }
            mModelInfoPanel->SetMotionFilter(value ? value : L"");
            Application::DoEvents();
            jb.KVBool("ok", true);
            jb.KVString("action", "filter_motions");
            jb.KVString("filter", NetToCharStr(mModelInfoPanel->MotionFilterText));
            jb.KVInt("totalMotions", mModelInfoPanel->MotionsCount);
            jb.KVInt("filteredMotions", mModelInfoPanel->FilteredMotionsCount);
            jb.EndObject();
            return ToNetString(jb.Str());
        }

        if (act == L"select_index") {
            Control^ found = FindControlRecursive(this, target);
            ListBox^ lb = dynamic_cast<ListBox^>(found);
            int idx = -1;
            if (lb == nullptr || !System::Int32::TryParse(value ? value->Trim() : L"", idx) || idx < 0 || idx >= lb->Items->Count) {
                jb.KVBool("ok", false);
                jb.KVString("error", "ListBox target not found or index out of range");
                jb.EndObject();
                return ToNetString(jb.Str());
            }
            lb->SelectedIndex = idx;
            Application::DoEvents();
            jb.KVBool("ok", true);
            jb.KVString("action", "select_index");
            jb.KVString("target", NetToCharStr(lb->Name));
            jb.KVInt("selectedIndex", lb->SelectedIndex);
            jb.EndObject();
            return ToNetString(jb.Str());
        }

        if (act == L"select_motion") {
            int idx = 0;
            if (!String::IsNullOrEmpty(value)) {
                System::Int32::TryParse(value, idx);
            } else if (!String::IsNullOrEmpty(target)) {
                System::Int32::TryParse(target, idx);
            }
            if (!mModelInfoPanel || idx < 0 || idx >= mModelInfoPanel->MotionsCount) {
                jb.KVBool("ok", false);
                jb.KVString("error", "Motion index out of range");
                jb.EndObject();
                return ToNetString(jb.Str());
            }
            // Select directly in UI ListBox to trigger the exact real user SelectedIndexChanged path
            mModelInfoPanel->SelectMotion(idx);
            Application::DoEvents();
            jb.KVBool("ok", true);
            jb.KVString("action", "select_motion");
            jb.KVInt("motionIndex", mModelInfoPanel->SelectedMotionIdx);
            jb.KVInt("resolvedMotionIndex", mRenderPanel != nullptr ? mRenderPanel->GetResolvedMotionIndex() : -1);
            jb.KVString("resolvedMotionName", mRenderPanel != nullptr ? NetToCharStr(mRenderPanel->GetResolvedMotionName()) : "");
            jb.KVBool("autoPlayAnimations", this->GetAutoPlayAnimations());
            jb.KVBool("playingAnim", mRenderPanel != nullptr && mRenderPanel->IsPlayingAnim());
            jb.EndObject();
            return ToNetString(jb.Str());
        }

        if (act == L"select_dropdown") {
            if (IsPrecisionDrawerTarget(target) && mViewportPrecisionBar && !mViewportPrecisionBar->Visible) {
                mViewportPrecisionBar->Visible = true;
                this->UpdateViewportHud();
            }
            if (IsAlphaFxDrawerTarget(target) && mViewportAlphaFxBar && !mViewportAlphaFxBar->Visible) {
                mViewportAlphaFxBar->Visible = true;
                this->UpdateViewportHud();
            }
            if (IsRigLayersDrawerTarget(target) && mModelInfoPanel && !mModelInfoPanel->RigLayersExpanded) {
                mModelInfoPanel->RigLayersExpanded = true;
            }
            Control^ ctrl = nullptr;
            if (mActiveAttachDialog && !mActiveAttachDialog->IsDisposed) {
                ctrl = FindControlRecursive(mActiveAttachDialog, target);
            }
            if (ctrl == nullptr && mMcpPreviewDialog && !mMcpPreviewDialog->IsDisposed) {
                ctrl = FindControlRecursive(mMcpPreviewDialog, target);
            }
            if (ctrl == nullptr && mDlgLocalizationEditor && !mDlgLocalizationEditor->IsDisposed) {
                ctrl = FindControlRecursive(mDlgLocalizationEditor, target);
            }
            if (ctrl == nullptr && mDlgModelInfo && !mDlgModelInfo->IsDisposed) {
                ctrl = FindControlRecursive(mDlgModelInfo, target);
            }
            if (ctrl == nullptr) {
                ctrl = FindControlRecursive(this, target);
            }
            ComboBox^ cb = dynamic_cast<ComboBox^>(ctrl);
            if (cb == nullptr) {
                jb.KVBool("ok", false);
                jb.KVString("error", "ComboBox not found: " + NetToCharStr(target));
                jb.EndObject();
                return ToNetString(jb.Str());
            }

            String^ val = (value == nullptr) ? L"" : value->Trim();
            int matchIdx = -1;
            // 1. Exact case-insensitive label match
            for (int i = 0; i < cb->Items->Count; ++i) {
                String^ itemStr = cb->Items[i] ? cb->Items[i]->ToString() : L"";
                if (String::Equals(itemStr, val, StringComparison::OrdinalIgnoreCase)) {
                    matchIdx = i;
                    break;
                }
            }
            // 2. Exact numeric index match (must run BEFORE substring match so "0" or "2" don't match "120fps" or "512x512"!)
            if (matchIdx < 0 && !String::IsNullOrEmpty(val)) {
                int parsedIdx = -1;
                if (System::Int32::TryParse(val, parsedIdx) && parsedIdx >= 0 && parsedIdx < cb->Items->Count) {
                    matchIdx = parsedIdx;
                }
            }
            // 3. Substring case-insensitive label match
            if (matchIdx < 0 && !String::IsNullOrEmpty(val)) {
                for (int i = 0; i < cb->Items->Count; ++i) {
                    String^ itemStr = cb->Items[i] ? cb->Items[i]->ToString() : L"";
                    if (itemStr->IndexOf(val, StringComparison::OrdinalIgnoreCase) >= 0) {
                        matchIdx = i;
                        break;
                    }
                }
            }

            if (matchIdx < 0) {
                jb.KVBool("ok", false);
                jb.KVString("error", "Dropdown item not found: " + NetToCharStr(val));
                jb.KVInt("itemCount", cb->Items->Count);
                jb.EndObject();
                return ToNetString(jb.Str());
            }

            cb->SelectedIndex = matchIdx;
            Application::DoEvents();

            String^ selText = (cb->SelectedItem != nullptr) ? cb->SelectedItem->ToString() : L"";
            jb.KVBool("ok", true);
            jb.KVString("action", "select_dropdown");
            jb.KVString("target", NetToCharStr(cb->Name));
            jb.KVInt("selectedIndex", cb->SelectedIndex);
            jb.KVString("selectedText", NetToCharStr(selText));
            jb.KVInt("itemCount", cb->Items->Count);
            jb.KVString("partitionMode", NetToCharStr(this->GetViewerPartitionModeName()));
            jb.KVString("faceBaseMode", NetToCharStr(this->GetViewerFaceBaseModeName()));
            jb.KVString("motionCategoryFilter", NetToCharStr(this->GetViewerMotionCategoryName()));
            if (mModelInfoPanel != nullptr) {
                jb.KVInt("filteredMotions", mModelInfoPanel->FilteredMotionsCount);
            }
            if (mRenderPanel != nullptr) {
                jb.KVString("activeBaseFaceName", NetToCharStr(mRenderPanel->GetActiveBaseFaceName()));
                jb.KVDouble("cameraYaw", mRenderPanel->GetCameraYaw());
                jb.KVDouble("cameraPitch", mRenderPanel->GetCameraPitch());
                jb.KVDouble("cameraDistance", mRenderPanel->GetCameraDistance());
            }
            jb.EndObject();
            return ToNetString(jb.Str());
        }

        if (act == L"type_filter") {
            String^ q = (value == nullptr) ? L"" : value;
            String^ tgt = (target == nullptr) ? L"" : target->Trim();

            if (String::Equals(tgt, L"txtBoneFilter", StringComparison::OrdinalIgnoreCase) ||
                String::Equals(tgt, L"bones", StringComparison::OrdinalIgnoreCase)) {
                TextBox^ tb = dynamic_cast<TextBox^>(FindControlRecursive(mModelInfoPanel, L"txtBoneFilter"));
                ListBox^ lb = dynamic_cast<ListBox^>(FindControlRecursive(mModelInfoPanel, L"lstBones"));
                if (tb == nullptr) {
                    jb.KVBool("ok", false);
                    jb.KVString("error", "txtBoneFilter not found");
                    jb.EndObject();
                    return ToNetString(jb.Str());
                }
                tb->Text = q;
                Application::DoEvents();
                jb.KVBool("ok", true);
                jb.KVString("action", "type_filter");
                jb.KVString("target", "txtBoneFilter");
                jb.KVString("filterText", NetToCharStr(tb->Text));
                jb.KVInt("filteredCount", lb != nullptr ? lb->Items->Count : 0);
                jb.EndObject();
                return ToNetString(jb.Str());
            }

            if (String::Equals(tgt, L"txtFaceFXFilter", StringComparison::OrdinalIgnoreCase) ||
                String::Equals(tgt, L"facefx", StringComparison::OrdinalIgnoreCase)) {
                TextBox^ tb = dynamic_cast<TextBox^>(FindControlRecursive(mModelInfoPanel, L"txtFaceFXFilter"));
                ListBox^ lb = dynamic_cast<ListBox^>(FindControlRecursive(mModelInfoPanel, L"lstFaceFXAnims"));
                if (tb == nullptr) {
                    jb.KVBool("ok", false);
                    jb.KVString("error", "txtFaceFXFilter not found");
                    jb.EndObject();
                    return ToNetString(jb.Str());
                }
                tb->Text = q;
                Application::DoEvents();
                jb.KVBool("ok", true);
                jb.KVString("action", "type_filter");
                jb.KVString("target", "txtFaceFXFilter");
                jb.KVString("filterText", NetToCharStr(tb->Text));
                jb.KVInt("filteredCount", lb != nullptr ? lb->Items->Count : 0);
                jb.EndObject();
                return ToNetString(jb.Str());
            }

            if (String::Equals(tgt, L"txtLocSearch", StringComparison::OrdinalIgnoreCase) ||
                String::Equals(tgt, L"localization", StringComparison::OrdinalIgnoreCase)) {
                if (!mLocalizationPanel) {
                    jb.KVBool("ok", false);
                    jb.KVString("error", "LocalizationPanel unavailable");
                    jb.EndObject();
                    return ToNetString(jb.Str());
                }
                mLocalizationPanel->SetSearchQuery(q);
                Application::DoEvents();
                jb.KVBool("ok", true);
                jb.KVString("action", "type_filter");
                jb.KVString("target", "txtLocSearch");
                jb.KVString("filterText", NetToCharStr(mLocalizationPanel->SearchQuery));
                jb.KVInt("totalCount", mLocalizationPanel->TotalCount);
                jb.KVInt("filteredCount", mLocalizationPanel->FilteredCount);
                jb.KVInt("sortMode", mLocalizationPanel->SortMode);
                jb.KVInt("searchScope", mLocalizationPanel->SearchScope);
                jb.Key("topRows");
                jb.ValueRawJson(NetToCharStr(mLocalizationPanel->GetTopRowsJson(10)));
                jb.EndObject();
                return ToNetString(jb.Str());
            }

            if (String::Equals(tgt, L"txtMotionFilter", StringComparison::OrdinalIgnoreCase) ||
                String::Equals(tgt, L"motions", StringComparison::OrdinalIgnoreCase)) {
                if (!mModelInfoPanel) {
                    jb.KVBool("ok", false);
                    jb.KVString("error", "ModelInfoPanel unavailable");
                    jb.EndObject();
                    return ToNetString(jb.Str());
                }
                mModelInfoPanel->SetMotionFilter(q);
                Application::DoEvents();
                jb.KVBool("ok", true);
                jb.KVString("action", "type_filter");
                jb.KVString("target", "txtMotionFilter");
                jb.KVString("filterText", NetToCharStr(mModelInfoPanel->MotionFilterText));
                jb.KVInt("filteredCount", mModelInfoPanel->FilteredMotionsCount);
                jb.EndObject();
                return ToNetString(jb.Str());
            }

            this->filterableTreeView->FilterTextBox->Text = q;
            this->filterableTreeView->TriggerFilterImmediate();
            Application::DoEvents();

            Control^ clearBtn = FindControlRecursive(this->filterableTreeView, L"btnClearFilter");
            TreeView^ tv = this->filterableTreeView->TreeView;
            int expandedCount = 0;
            for (int i = 0; i < tv->Nodes->Count; ++i) {
                if (tv->Nodes[i]->IsExpanded) ++expandedCount;
                expandedCount += CountExpandedDescendants(tv->Nodes[i]);
            }

            jb.KVBool("ok", true);
            jb.KVString("action", "type_filter");
            jb.KVString("filterText", NetToCharStr(this->filterableTreeView->FilterTextBox->Text));
            jb.KVBool("clearButtonVisible", clearBtn != nullptr && clearBtn->Visible);
            jb.KVInt("rootNodes", tv->Nodes->Count);
            jb.KVInt("totalExpandedNodes", expandedCount);
            jb.EndObject();
            return ToNetString(jb.Str());
        }

        if (act == L"tree_collapse" || act == L"tree_expand") {
            TreeView^ tv = this->filterableTreeView->TreeView;
            TreeNode^ node = String::IsNullOrEmpty(target)
                ? tv->SelectedNode
                : FindTreeNodeByNameOrPath(tv->Nodes, target);
            if (node == nullptr) {
                jb.KVBool("ok", false);
                jb.KVString("error", "TreeNode not found: " + NetToCharStr(target));
                jb.EndObject();
                return ToNetString(jb.Str());
            }

            if (act == L"tree_collapse") {
                // Match real Win32 chevron click (shallow collapse -> AfterCollapse applies Deep Collapse if enabled)
                node->Collapse(true);
            } else {
                this->EnsureNodePopulated(node);
                node->Expand();
            }
            Application::DoEvents();

            int directExpanded = 0;
            for (int i = 0; i < node->Nodes->Count; ++i) {
                if (node->Nodes[i]->IsExpanded) ++directExpanded;
            }
            const int totalDescExpanded = CountExpandedDescendants(node);

            jb.KVBool("ok", true);
            jb.KVString("action", NetToCharStr(act));
            jb.KVString("nodeText", NetToCharStr(node->Text));
            jb.KVString("fullPath", NetToCharStr(node->FullPath));
            jb.KVBool("isExpanded", node->IsExpanded);
            jb.KVInt("childCount", node->Nodes->Count);
            jb.KVInt("directChildrenExpanded", directExpanded);
            jb.KVInt("totalDescendantsExpanded", totalDescExpanded);
            jb.KVBool("deepCollapseTree", this->GetDeepCollapseTree());
            jb.EndObject();
            return ToNetString(jb.Str());
        }

        if (act == L"open_dropdown") {
            String^ tgt = (target == nullptr) ? L"" : target;
            if (IsPrecisionDrawerTarget(tgt) && mViewportPrecisionBar && !mViewportPrecisionBar->Visible) {
                mViewportPrecisionBar->Visible = true;
                this->UpdateViewportHud();
            }
            if (IsAlphaFxDrawerTarget(tgt) && mViewportAlphaFxBar && !mViewportAlphaFxBar->Visible) {
                mViewportAlphaFxBar->Visible = true;
                this->UpdateViewportHud();
            }
            if (IsRigLayersDrawerTarget(tgt) && mModelInfoPanel && !mModelInfoPanel->RigLayersExpanded) {
                mModelInfoPanel->RigLayersExpanded = true;
            }
            if (String::Equals(tgt, L"btnSkelLayers", StringComparison::OrdinalIgnoreCase) ||
                String::Equals(tgt, L"ctxAttachSkelLayers", StringComparison::OrdinalIgnoreCase)) {
                DlgAttachModel^ attDlg = dynamic_cast<DlgAttachModel^>(mActiveAttachDialog);
                if (attDlg == nullptr || attDlg->IsDisposed) {
                    attDlg = dynamic_cast<DlgAttachModel^>(mMcpPreviewDialog);
                }
                if (attDlg != nullptr && !attDlg->IsDisposed) {
                    Button^ layBtn = dynamic_cast<Button^>(FindControlRecursive(attDlg, L"btnSkelLayers"));
                    if (layBtn != nullptr) {
                        layBtn->PerformClick();
                        Application::DoEvents();
                        System::Windows::Forms::ContextMenuStrip^ lm = attDlg->GetLayersMenu();
                        jb.KVBool("ok", lm != nullptr && lm->Visible);
                        jb.KVString("opened", "ctxAttachSkelLayers");
                        jb.KVBool("visible", lm != nullptr && lm->Visible);
                        jb.KVInt("itemCount", lm != nullptr ? lm->Items->Count : 0);
                        jb.KVUInt("visibleLayerMask", attDlg->GetVisibleLayerMask());
                        jb.EndObject();
                        return ToNetString(jb.Str());
                    }
                }
            }
            if (String::Equals(tgt, L"btnVpCameraMenu", StringComparison::OrdinalIgnoreCase) ||
                String::Equals(tgt, L"ctxVpCamera", StringComparison::OrdinalIgnoreCase)) {
                if (mBtnVpCameraMenu && mCtxVpCamera) {
                    mCtxVpCamera->Show(mBtnVpCameraMenu, Point(0, mBtnVpCameraMenu->Height));
                    Application::DoEvents();
                    jb.KVBool("ok", true);
                    jb.KVString("opened", "ctxVpCamera");
                    jb.KVBool("visible", mCtxVpCamera->Visible);
                    jb.KVInt("itemCount", mCtxVpCamera->Items->Count);
                    jb.EndObject();
                    return ToNetString(jb.Str());
                }
            }
            if (String::Equals(tgt, L"btnVpShadingMenu", StringComparison::OrdinalIgnoreCase) ||
                String::Equals(tgt, L"ctxVpShading", StringComparison::OrdinalIgnoreCase)) {
                if (mBtnVpShadingMenu && mCtxVpShading) {
                    mCtxVpShading->Show(mBtnVpShadingMenu, Point(0, mBtnVpShadingMenu->Height));
                    Application::DoEvents();
                    jb.KVBool("ok", true);
                    jb.KVString("opened", "ctxVpShading");
                    jb.KVBool("visible", mCtxVpShading->Visible);
                    jb.KVInt("itemCount", mCtxVpShading->Items->Count);
                    jb.EndObject();
                    return ToNetString(jb.Str());
                }
            }
            if (String::Equals(tgt, L"btnVpOverlaysMenu", StringComparison::OrdinalIgnoreCase) ||
                String::Equals(tgt, L"ctxVpOverlays", StringComparison::OrdinalIgnoreCase)) {
                if (mBtnVpOverlaysMenu && mCtxVpOverlays) {
                    mCtxVpOverlays->Show(mBtnVpOverlaysMenu, Point(0, mBtnVpOverlaysMenu->Height));
                    Application::DoEvents();
                    jb.KVBool("ok", true);
                    jb.KVString("opened", "ctxVpOverlays");
                    jb.KVBool("visible", mCtxVpOverlays->Visible);
                    jb.KVInt("itemCount", mCtxVpOverlays->Items->Count);
                    jb.EndObject();
                    return ToNetString(jb.Str());
                }
            }
            if (String::Equals(tgt, L"btnVpRigMenu", StringComparison::OrdinalIgnoreCase) ||
                String::Equals(tgt, L"ctxVpRig", StringComparison::OrdinalIgnoreCase)) {
                if (mBtnVpRigMenu && mCtxVpRig) {
                    mCtxVpRig->Show(mBtnVpRigMenu, Point(0, mBtnVpRigMenu->Height));
                    Application::DoEvents();
                    jb.KVBool("ok", true);
                    jb.KVString("opened", "ctxVpRig");
                    jb.KVBool("visible", mCtxVpRig->Visible);
                    jb.KVInt("itemCount", mCtxVpRig->Items->Count);
                    jb.EndObject();
                    return ToNetString(jb.Str());
                }
            }
            if (String::Equals(tgt, L"toolBtnFileOpen", StringComparison::OrdinalIgnoreCase)) {
                this->toolBtnFileOpen->ShowDropDown();
                Application::DoEvents();
                jb.KVBool("ok", true);
                jb.KVString("opened", "toolBtnFileOpen");
                jb.KVBool("visible", this->toolBtnFileOpen->DropDown->Visible);
                jb.KVInt("itemCount", this->toolBtnFileOpen->DropDownItems->Count);
                jb.EndObject();
                return ToNetString(jb.Str());
            }
            if (String::Equals(tgt, L"toolStripSplitButton1", StringComparison::OrdinalIgnoreCase)) {
                this->toolStripSplitButton1->ShowDropDown();
                Application::DoEvents();
                jb.KVBool("ok", true);
                jb.KVString("opened", "toolStripSplitButton1");
                jb.KVBool("visible", this->toolStripSplitButton1->DropDown->Visible);
                jb.KVInt("itemCount", this->toolStripSplitButton1->DropDownItems->Count);
                jb.EndObject();
                return ToNetString(jb.Str());
            }
            if (String::Equals(tgt, L"toolBtnLanguage", StringComparison::OrdinalIgnoreCase)) {
                this->toolBtnLanguage->ShowDropDown();
                Application::DoEvents();
                jb.KVBool("ok", true);
                jb.KVString("opened", "toolBtnLanguage");
                jb.KVBool("visible", this->toolBtnLanguage->DropDown->Visible);
                jb.KVInt("itemCount", this->toolBtnLanguage->DropDownItems->Count);
                jb.EndObject();
                return ToNetString(jb.Str());
            }
            // Generic ComboBox dropdown open (covers lstLods, cmbPartitionMode, cmbFaceFXLang, cmbSparklineMetric, cmbImgMip, etc.)
            ComboBox^ cb = dynamic_cast<ComboBox^>(FindControlRecursive(this, tgt));
            if (cb != nullptr) {
                cb->Focus();
                cb->DroppedDown = true;
                Application::DoEvents();
                jb.KVBool("ok", true);
                jb.KVString("opened", NetToCharStr(cb->Name));
                jb.KVBool("droppedDown", cb->DroppedDown);
                jb.KVInt("itemCount", cb->Items->Count);
                jb.EndObject();
                return ToNetString(jb.Str());
            }

            // Context menus on TreeView node
            TreeView^ tv = this->filterableTreeView->TreeView;
            TreeNode^ node = !String::IsNullOrEmpty(value)
                ? FindTreeNodeByNameOrPath(tv->Nodes, value)
                : (tv->SelectedNode != nullptr ? tv->SelectedNode : (tv->Nodes->Count > 0 ? tv->Nodes[0] : nullptr));
            Point showPt(80, 80);
            if (node != nullptr) {
                node->EnsureVisible();
                tv->SelectedNode = node;
                mContextMenuNode = node;
                Drawing::Rectangle rc = node->Bounds;
                if (rc.Width > 0 && rc.Height > 0) {
                    showPt = Point(rc.Left + 36, rc.Top + rc.Height / 2);
                }
            }

            System::Windows::Forms::ContextMenuStrip^ cm = nullptr;
            if (String::Equals(tgt, L"ctxMenuExportFolder", StringComparison::OrdinalIgnoreCase)) {
                cm = this->ctxMenuExportFolder;
            } else if (String::Equals(tgt, L"ctxMenuExportTexture", StringComparison::OrdinalIgnoreCase)) {
                cm = this->ctxMenuExportTexture;
                if (node != nullptr && node->Tag != nullptr) {
                    FileTagData^ fd = safe_cast<FileTagData^>(node->Tag);
                    MyHandle fh = fd->fileHandle & kFileHandleMask;
                    const bool hasTexDb = MetroTexturesDatabase::Get().Good() || MetroTexturesDatabase::Get().IsReduxMode();
                    this->saveSurfaceSetToolStripMenuItem->Enabled = hasTexDb && MetroTexturesDatabase::Get().IsAlbedo(fh);
                }
            } else if (String::Equals(tgt, L"ctxMenuExportModel", StringComparison::OrdinalIgnoreCase)) {
                cm = this->ctxMenuExportModel;
            }

            if (cm != nullptr) {
                cm->Show(tv, showPt);
                Application::DoEvents();
                jb.KVBool("ok", true);
                jb.KVString("opened", NetToCharStr(cm->Name));
                jb.KVBool("visible", cm->Visible);
                jb.KVInt("itemCount", cm->Items->Count);
                if (cm == this->ctxMenuExportTexture) {
                    jb.KVBool("saveSurfaceSetEnabled", this->saveSurfaceSetToolStripMenuItem->Enabled);
                }
                jb.EndObject();
                return ToNetString(jb.Str());
            }

            jb.KVBool("ok", false);
            jb.KVString("error", "Unknown dropdown target: " + NetToCharStr(tgt));
            jb.EndObject();
            return ToNetString(jb.Str());
        }

        if (act == L"close_popups") {
            this->toolBtnFileOpen->HideDropDown();
            this->toolStripSplitButton1->HideDropDown();
            if (this->toolBtnLanguage) this->toolBtnLanguage->HideDropDown();
            this->ctxMenuExportTexture->Close();
            this->ctxMenuExportModel->Close();
            this->ctxMenuExportSound->Close();
            this->ctxMenuExportRaw->Close();
            this->ctxMenuExportFolder->Close();
            this->ctxMenuExportBin->Close();
            this->ctxMenuExportLocalization->Close();
            if (mCtxVpCamera)   mCtxVpCamera->Close();
            if (mCtxVpShading)  mCtxVpShading->Close();
            if (mCtxVpOverlays) mCtxVpOverlays->Close();
            if (mCtxVpRig)      mCtxVpRig->Close();
            DlgLocalizationEditor^ locDlgClose = dynamic_cast<DlgLocalizationEditor^>(mMcpPreviewDialog);
            if (locDlgClose == nullptr || locDlgClose->IsDisposed) locDlgClose = mDlgLocalizationEditor;
            if (locDlgClose != nullptr && !locDlgClose->IsDisposed) {
                if (locDlgClose->GetOpenMenu())   locDlgClose->GetOpenMenu()->Close();
                if (locDlgClose->GetSourceMenu()) locDlgClose->GetSourceMenu()->Close();
                if (locDlgClose->GetGridMenu())   locDlgClose->GetGridMenu()->Close();
            }
            cli::array<String^>^ comboNames = gcnew cli::array<String^>(12) {
                L"lstLods", L"cmbPartitionMode", L"cmbFaceBase", L"cmbMotionCategory", L"cmbMotionGen",
                L"cmbFaceFXLang", L"cmbSparklineMetric", L"cmbImgMip", L"cmbVpFacePreset", L"cmbVpAlphaMode",
                L"cmbTexGlobalMip", L"cmbTexFallbackMip"
            };
            for each (String^ cn in comboNames) {
                ComboBox^ cb = dynamic_cast<ComboBox^>(FindControlRecursive(this, cn));
                if (cb != nullptr && cb->DroppedDown) {
                    cb->DroppedDown = false;
                }
            }
            Application::DoEvents();
            jb.KVBool("ok", true);
            jb.KVString("action", "close_popups");
            jb.EndObject();
            return ToNetString(jb.Str());
        }

        if (act == L"open_dialog") {
            if (mActiveAttachDialog && !mActiveAttachDialog->IsDisposed) {
                mActiveAttachDialog->Close();
                mActiveAttachDialog = nullptr;
            }
            if (mMcpPreviewDialog && !mMcpPreviewDialog->IsDisposed) {
                if (DlgLocalizationEditor^ le = dynamic_cast<DlgLocalizationEditor^>(mMcpPreviewDialog)) {
                    le->MarkCleanForClose();
                }
                mMcpPreviewDialog->Close();
                delete mMcpPreviewDialog;
                mMcpPreviewDialog = nullptr;
            }
            if (mDlgLocalizationEditor && !mDlgLocalizationEditor->IsDisposed) {
                mDlgLocalizationEditor->MarkCleanForClose();
                mDlgLocalizationEditor->Close();
                mDlgLocalizationEditor = nullptr;
            }
            String^ dlgName = (target == nullptr) ? L"" : target->ToLowerInvariant();
            if (dlgName == L"settings") {
                DlgSettings^ dlg = gcnew DlgSettings();
                dlg->Icon = this->Icon;
                dlg->Show(this);
                if (!String::IsNullOrWhiteSpace(value)) {
                    dlg->SelectTabByName(value);
                }
                mMcpPreviewDialog = dlg;
            } else if (dlgName == L"motion_selector") {
                DlgMotionSelector^ dlg = nullptr;
                if (!String::IsNullOrWhiteSpace(value) && value->Equals(L"archive", StringComparison::OrdinalIgnoreCase)) {
                    dlg = gcnew DlgMotionSelector(CharString());
                } else if (mRenderPanel && mRenderPanel->GetModel() && mRenderPanel->GetModel()->IsAnimated()) {
                    dlg = gcnew DlgMotionSelector(mRenderPanel->GetModel(), mModelMotionSelMask, nullptr);
                } else {
                    dlg = gcnew DlgMotionSelector(CharString());
                }
                dlg->Icon = this->Icon;
                dlg->Show(this);
                mMcpPreviewDialog = dlg;
            } else if (dlgName == L"export_animation" || dlgName == L"export_facefx") {
                if (mRenderPanel && mRenderPanel->GetModel() && mRenderPanel->GetModel()->IsAnimated()) {
                    const bool fxMode = (dlgName == L"export_facefx");
                    AnimLayerExportConfig layers;
                    mRenderPanel->BuildAnimLayerExportConfig(layers);
                    MyArray<size_t> selIdx;
                    this->GetModelMotionSelectionIndices(selIdx);
                    MyArray<size_t> fltIdx;
                    MyArray<int> selFxIdx;
                    MyArray<int> fltFxIdx;
                    if (mModelInfoPanel) {
                        array<int>^ fArr = mModelInfoPanel->GetFilteredMotionIndices();
                        if (fArr) {
                            for each (int mi in fArr) { if (mi >= 0) fltIdx.push_back(scast<size_t>(mi)); }
                        }
                        if (fxMode) {
                            array<int>^ fxSel = mModelInfoPanel->GetSelectedFaceFXIndices();
                            if (fxSel) {
                                for each (int fi in fxSel) { if (fi >= 0) selFxIdx.push_back(fi); }
                            }
                            array<int>^ fxFlt = mModelInfoPanel->GetFilteredFaceFXIndices();
                            if (fxFlt) {
                                for each (int fi in fxFlt) { if (fi >= 0) fltFxIdx.push_back(fi); }
                            }
                        }
                    }
                    const int curMot = mModelInfoPanel ? mModelInfoPanel->SelectedMotionIdx : -1;
                    DlgExportAnimation^ dlg = gcnew DlgExportAnimation(
                        mRenderPanel->GetModel(), mRenderPanel->GetFaceFX(), fxMode,
                        curMot, selIdx, fltIdx, layers,
                        MEXSettings::Get().extraction.faceFxExportAudio, nullptr,
                        fxMode ? &selFxIdx : nullptr,
                        fxMode ? &fltFxIdx : nullptr);
                    dlg->Icon = this->Icon;
                    dlg->Show(this);
                    mMcpPreviewDialog = dlg;
                }
            } else if (dlgName == L"model_info") {
                this->btnModelInfo_Click(nullptr);
            } else if (dlgName == L"about") {
                AboutDlg^ dlg = gcnew AboutDlg();
                dlg->Icon = this->Icon;
                dlg->Show(this);
                mMcpPreviewDialog = dlg;
            } else if (dlgName == L"attach") {
                String^ activeMot = (mRenderPanel && mRenderPanel->GetCurrentMotion())
                    ? ToNetString(mRenderPanel->GetCurrentMotion()->GetName()) : String::Empty;
                String^ suggested = this->ResolveAutoHudCounterpart(mSelectedFilePath, activeMot);
                String^ defFilter = DefaultAttachFilterForHost(mSelectedFilePath);
                DlgAttachModel^ dlg = gcnew DlgAttachModel(
                    mRenderPanel ? mRenderPanel->GetModel() : nullptr,
                    mRenderPanel ? mRenderPanel->GetAttachedModelPath() : String::Empty,
                    mRenderPanel ? mRenderPanel->GetAttachedTargetKind() : 0,
                    mRenderPanel ? mRenderPanel->GetAttachedTargetIndex() : -1,
                    mRenderPanel ? mRenderPanel->GetSyncAttachedAnim() : true,
                    suggested,
                    defFilter,
                    mRenderPanel);
                dlg->Icon = this->Icon;
                dlg->Show(this);
                mMcpPreviewDialog = dlg;
            } else if (dlgName == L"textures_db") {
                TexturesDatabaseViewer^ dlg = gcnew TexturesDatabaseViewer(this, this->imageListMain);
                dlg->Icon = this->Icon;
                dlg->Show(this);
                mMcpPreviewDialog = dlg;
            } else if (dlgName == L"repair_legacy_motions") {
                DlgRepairLegacyMotions^ dlg = gcnew DlgRepairLegacyMotions();
                dlg->Icon = this->Icon;
                dlg->PatchOverlayUpdated += gcnew System::Action(this, &MainForm::OnRepairDialogOverlayUpdated);
                dlg->Show(this);
                mMcpPreviewDialog = dlg;
            } else if (dlgName == L"localization_editor") {
                DlgLocalizationEditor^ dlg = gcnew DlgLocalizationEditor();
                dlg->Icon = this->Icon;
                dlg->Show(this);
                if (!MetroFileSystem::Get().Empty()) {
                    dlg->LoadFromActiveVfs(nullptr, nullptr, value);
                }
                mMcpPreviewDialog = dlg;
            } else if (dlgName == L"convert_textures") {
                DlgConvertTextures^ dlg = gcnew DlgConvertTextures();
                dlg->Icon = this->Icon;
                dlg->Show(this);
                mMcpPreviewDialog = dlg;
            } else if (dlgName == L"create_archive") {
                DlgCreateArchive^ dlg = gcnew DlgCreateArchive();
                dlg->Icon = this->Icon;
                dlg->Show(this);
                mMcpPreviewDialog = dlg;
            } else if (dlgName == L"export_terminal") {
                const fs::path logsDir = StringToPath(Application::StartupPath) / "logs";
                String^ mode = (value == nullptr) ? L"done" : value;
                String^ title = MetroEXControls::UiStrings::T(L"EXPORT FOLDER · WITH CONVERSION", L"ЭКСПОРТ ПАПКИ · С КОНВЕРТАЦИЕЙ");
                String^ route = L"heavy_nazzi  ->  D:\\Export\\heavy_nazzi";
                fs::path targetOut;
                ExportJobRunnerFn runner;

                if (mode->StartsWith(L"folder:", StringComparison::OrdinalIgnoreCase)) {
                    String^ rest = mode->Substring(7);
                    int sep = rest->IndexOf(L'|');
                    if (sep > 0 && sep + 1 < rest->Length) {
                        CharString vfsFolder = NetToCharStr(rest->Substring(0, sep));
                        targetOut = StringToPath(rest->Substring(sep + 1));
                        MyHandle hDir = MetroFileSystem::Get().FindFile(vfsFolder);
                        mex::ExtractionOptions opts = mex::ExtractionOptions::FromSettings(MEXSettings::Get());
                        opts.file = hDir;
                        opts.batch = true;
                        opts.raw = false;
                        route = ToNetString(fs::path(vfsFolder).filename().u8string()) + L"  ->  " + PathToString(targetOut);
                        runner = MakeFolderExportJob(opts, targetOut);
                    }
                } else if (mode->Equals(L"error", StringComparison::OrdinalIgnoreCase)) {
                    route = L"heavy_nazzi  ->  Z:\\InvalidReadOnly\\heavy_nazzi";
                    runner = MakeMcpDemoExportJob(2);
                } else if (mode->Equals(L"running", StringComparison::OrdinalIgnoreCase)) {
                    runner = MakeMcpDemoExportJob(1);
                } else {
                    runner = MakeMcpDemoExportJob(0);
                }

                DlgExportProgress^ dlg = gcnew DlgExportProgress(title, route, targetOut, logsDir, std::move(runner));
                dlg->Icon = this->Icon;
                dlg->Show(this);
                mMcpPreviewDialog = dlg;
            } else if (dlgName == L"export_scene") {
                if (mRenderPanel && mRenderPanel->GetModel()) {
                    mex::SceneExportSpec spec;
                    if (mRenderPanel->BuildViewportSceneSnapshot(NetToCharStr(mSelectedFilePath), mSelectedFileHandle, spec)) {
                        const MEXSettings& s = MEXSettings::Get();
                        spec.respectHiddenBones = s.extraction.sceneRespectHiddenBones;
                        const bool defObj = (s.extraction.modelFormat == MEXSettings::Extraction::MdlFormat::Obj);
                        DlgExportScene^ dlg = gcnew DlgExportScene(spec, defObj, s.extraction.modelSaveWithTextures);
                        dlg->Icon = this->Icon;
                        dlg->Show(this);
                        mMcpPreviewDialog = dlg;
                    }
                }
            } else {
                jb.KVBool("ok", false);
                jb.KVString("error", "Unknown dialog: " + NetToCharStr(target));
                jb.EndObject();
                return ToNetString(jb.Str());
            }
            Application::DoEvents();
            Form^ activeDlg = (mMcpPreviewDialog && !mMcpPreviewDialog->IsDisposed) ? mMcpPreviewDialog : static_cast<Form^>(mDlgModelInfo);
            jb.KVBool("ok", activeDlg != nullptr && activeDlg->Visible);
            jb.KVString("dialog", NetToCharStr(dlgName));
            if (activeDlg != nullptr) {
                jb.KVInt("width", activeDlg->Width);
                jb.KVInt("height", activeDlg->Height);
                jb.KVString("title", NetToCharStr(activeDlg->Text));
            }
            jb.EndObject();
            return ToNetString(jb.Str());
        }

        if (act == L"loc_editor") {
            DlgLocalizationEditor^ locDlg = dynamic_cast<DlgLocalizationEditor^>(mMcpPreviewDialog);
            if (locDlg == nullptr || locDlg->IsDisposed) {
                locDlg = mDlgLocalizationEditor;
            }
            if (locDlg == nullptr || locDlg->IsDisposed) {
                jb.KVBool("ok", false);
                jb.KVString("error", "Localization Editor dialog is not currently open.");
                jb.EndObject();
                return ToNetString(jb.Str());
            }
            return locDlg->ExecuteAutomationCommandJson(target, value);
        }

        if (act == L"close_dialog") {
            if (mActiveAttachDialog && !mActiveAttachDialog->IsDisposed) {
                mActiveAttachDialog->Close();
                mActiveAttachDialog = nullptr;
            }
            if (mMcpPreviewDialog && !mMcpPreviewDialog->IsDisposed) {
                if (DlgLocalizationEditor^ le = dynamic_cast<DlgLocalizationEditor^>(mMcpPreviewDialog)) {
                    le->MarkCleanForClose();
                }
                mMcpPreviewDialog->Close();
                delete mMcpPreviewDialog;
                mMcpPreviewDialog = nullptr;
            }
            if (mDlgLocalizationEditor && !mDlgLocalizationEditor->IsDisposed) {
                mDlgLocalizationEditor->MarkCleanForClose();
                mDlgLocalizationEditor->Close();
                mDlgLocalizationEditor = nullptr;
            }
            if (mDlgModelInfo && !mDlgModelInfo->IsDisposed) {
                mDlgModelInfo->Close();
                MySafeDelete(mDlgModelInfo);
            }
            Application::DoEvents();
            jb.KVBool("ok", true);
            jb.KVString("action", "close_dialog");
            jb.EndObject();
            return ToNetString(jb.Str());
        }

        jb.KVBool("ok", false);
        jb.KVString("error", "Unsupported ui_interact action: " + NetToCharStr(act));
        jb.EndObject();
        return ToNetString(jb.Str());
    }

    array<Byte>^ MainForm::CaptureScreenshotPng(String^ target) {
        String^ t = (target == nullptr) ? L"window" : target->ToLowerInvariant();
        if (t == L"viewport") {
            return mRenderPanel ? mRenderPanel->CaptureFramebufferPng() : nullptr;
        }
        if (t == L"image_panel") {
            return mImagePanel ? mImagePanel->CaptureImagePng() : nullptr;
        }
        if (t == L"dialog") {
            Form^ dlg = this->GetActiveDialogForm();
            if (dlg == nullptr || dlg->Width <= 0 || dlg->Height <= 0) {
                return nullptr;
            }
            Bitmap^ dlgBmp = gcnew Bitmap(dlg->Width, dlg->Height, Imaging::PixelFormat::Format32bppArgb);
            dlg->DrawToBitmap(dlgBmp, System::Drawing::Rectangle(0, 0, dlg->Width, dlg->Height));
            CompositeChildRenderPanelsRecursive(dlg, dlg, dlgBmp);
            if (DlgAttachModel^ attDlg = dynamic_cast<DlgAttachModel^>(dlg)) {
                CompositeControlIfVisible(attDlg->GetLayersMenu(), dlg, dlgBmp);
            }
            if (DlgSettings^ setDlg = dynamic_cast<DlgSettings^>(dlg)) {
                CompositeControlIfVisible(setDlg->GetTexBumpHelpOverlay(), dlg, dlgBmp);
            }
            if (DlgLocalizationEditor^ locDlg = dynamic_cast<DlgLocalizationEditor^>(dlg)) {
                CompositeControlIfVisible(locDlg->GetOpenMenu(), dlg, dlgBmp);
                CompositeControlIfVisible(locDlg->GetSourceMenu(), dlg, dlgBmp);
                CompositeControlIfVisible(locDlg->GetGridMenu(), dlg, dlgBmp);
            }
            CompositeOpenComboBoxesRecursive(dlg, dlg, dlgBmp);
            System::IO::MemoryStream^ ms = gcnew System::IO::MemoryStream();
            dlgBmp->Save(ms, Imaging::ImageFormat::Png);
            delete dlgBmp;
            array<Byte>^ bytes = ms->ToArray();
            delete ms;
            return bytes;
        }
        if (t == L"screen_window") {
            const int w = this->Width;
            const int h = this->Height;
            if (w <= 0 || h <= 0) return nullptr;
            Bitmap^ bmp = gcnew Bitmap(w, h, Imaging::PixelFormat::Format32bppArgb);
            Graphics^ g = Graphics::FromImage(bmp);
            g->CopyFromScreen(this->Left, this->Top, 0, 0, System::Drawing::Size(w, h));
            delete g;
            System::IO::MemoryStream^ ms = gcnew System::IO::MemoryStream();
            bmp->Save(ms, Imaging::ImageFormat::Png);
            delete bmp;
            array<Byte>^ bytes = ms->ToArray();
            delete ms;
            return bytes;
        }

        // Full window screenshot with DX11 swapchain AND live open popups/dropdowns/dialogs composited accurately
        const int w = this->Width;
        const int h = this->Height;
        if (w <= 0 || h <= 0) return nullptr;

        Bitmap^ fullBmp = gcnew Bitmap(w, h, Imaging::PixelFormat::Format32bppArgb);
        this->DrawToBitmap(fullBmp, System::Drawing::Rectangle(0, 0, w, h));

        if (mViewportHost && mViewportHost->Visible && mRenderPanel && mRenderPanel->Visible && mRenderPanel->IsInitialized()) {
            Bitmap^ dxBmp = mRenderPanel->CaptureFramebufferBitmap();
            if (dxBmp != nullptr) {
                Point screenPt = mRenderPanel->PointToScreen(Point(0, 0));
                Point formPt = Point(screenPt.X - this->Left, screenPt.Y - this->Top);
                Graphics^ g = Graphics::FromImage(fullBmp);
                g->DrawImageUnscaled(dxBmp, formPt);
                delete g;
                delete dxBmp;
            }
        }

        // Composite any currently open live ToolStrip dropdowns, ContextMenuStrips, and owned dialogs!
        if (this->toolBtnFileOpen && this->toolBtnFileOpen->DropDown) {
            CompositeControlIfVisible(this->toolBtnFileOpen->DropDown, this, fullBmp);
        }
        if (this->toolStripSplitButton1 && this->toolStripSplitButton1->DropDown) {
            CompositeControlIfVisible(this->toolStripSplitButton1->DropDown, this, fullBmp);
        }
        if (this->toolBtnLanguage && this->toolBtnLanguage->DropDown) {
            CompositeControlIfVisible(this->toolBtnLanguage->DropDown, this, fullBmp);
        }
        cli::array<System::Windows::Forms::ContextMenuStrip^>^ ctxMenus = gcnew cli::array<System::Windows::Forms::ContextMenuStrip^>(11) {
            ctxMenuExportTexture, ctxMenuExportModel, ctxMenuExportSound,
            ctxMenuExportRaw, ctxMenuExportFolder, ctxMenuExportBin, ctxMenuExportLocalization,
            mCtxVpCamera, mCtxVpShading, mCtxVpOverlays, mCtxVpRig
        };
        for each (System::Windows::Forms::ContextMenuStrip^ cm in ctxMenus) {
            CompositeControlIfVisible(cm, this, fullBmp);
        }
        if (mActiveAttachDialog && !mActiveAttachDialog->IsDisposed) {
            CompositeControlIfVisible(mActiveAttachDialog, this, fullBmp);
            if (mActiveAttachDialog->Visible) {
                CompositeChildRenderPanelsRecursive(mActiveAttachDialog, this, fullBmp);
                if (DlgAttachModel^ attDlg = dynamic_cast<DlgAttachModel^>(mActiveAttachDialog)) {
                    CompositeControlIfVisible(attDlg->GetLayersMenu(), this, fullBmp);
                }
            }
        }
        if (mMcpPreviewDialog && !mMcpPreviewDialog->IsDisposed) {
            CompositeControlIfVisible(mMcpPreviewDialog, this, fullBmp);
            if (mMcpPreviewDialog->Visible) {
                CompositeChildRenderPanelsRecursive(mMcpPreviewDialog, this, fullBmp);
                if (DlgAttachModel^ attDlg = dynamic_cast<DlgAttachModel^>(mMcpPreviewDialog)) {
                    CompositeControlIfVisible(attDlg->GetLayersMenu(), this, fullBmp);
                }
                if (DlgSettings^ setDlg = dynamic_cast<DlgSettings^>(mMcpPreviewDialog)) {
                    CompositeControlIfVisible(setDlg->GetTexBumpHelpOverlay(), this, fullBmp);
                }
            }
        }
        if (mDlgModelInfo && !mDlgModelInfo->IsDisposed) {
            CompositeControlIfVisible(mDlgModelInfo, this, fullBmp);
        }
        // Composite any open Win32 ComboBox (ComboLBox) popup dropdowns (e.g. cmbPartitionMode, cmbFaceFXLang, cmbSparklineMetric, lstLods, cmbImgMip)
        CompositeOpenComboBoxesRecursive(this, this, fullBmp);
        if (mMcpPreviewDialog && !mMcpPreviewDialog->IsDisposed && mMcpPreviewDialog->Visible) {
            CompositeOpenComboBoxesRecursive(mMcpPreviewDialog, this, fullBmp);
        }

        System::IO::MemoryStream^ ms = gcnew System::IO::MemoryStream();
        fullBmp->Save(ms, Imaging::ImageFormat::Png);
        delete fullBmp;
        array<Byte>^ bytes = ms->ToArray();
        delete ms;
        return bytes;
    }

    void MainForm::toolBtnMcpStatus_Click(System::Object^, System::EventArgs^) {
        if (this->IsMcpServerRunning()) {
            this->StopMcpServer();
        } else {
            this->StartMcpServer(scast<int>(MEXSettings::Get().mcp.port));
        }
    }

    void MainForm::toolBtnToggleConsole_Click(System::Object^, System::EventArgs^) {
        this->splitCenter->Panel2Collapsed = !this->splitCenter->Panel2Collapsed;
        this->toolBtnToggleConsole->Checked = !this->splitCenter->Panel2Collapsed;
    }

    void MainForm::langEnglishMenuItem_Click(System::Object^, System::EventArgs^) {
        this->SetUiLanguage(L"en");
    }

    void MainForm::langRussianMenuItem_Click(System::Object^, System::EventArgs^) {
        this->SetUiLanguage(L"ru");
    }

    String^ MainForm::GetUiLanguage() {
        return MetroEXControls::UiStrings::Language;
    }

    void MainForm::SetUiLanguage(String^ lang) {
        String^ norm = (!String::IsNullOrEmpty(lang) && lang->Trim()->StartsWith(L"ru", StringComparison::OrdinalIgnoreCase))
            ? L"ru"
            : L"en";
        MetroEXControls::UiStrings::SetLanguage(norm);
        MEXSettings& s = MEXSettings::Get();
        const CharString normStd = NetToCharStr(norm);
        if (s.ui.uiLanguage != normStd) {
            s.ui.uiLanguage = normStd;
            s.Save();
        }
        mex::TelemetryLog::Get().PushUiAction("Language", normStd);
        this->ApplyLocalization();
    }

    static inline String^ UiT(String^ en, String^ ru) {
        return MetroEXControls::UiStrings::T(en, ru);
    }

    static inline void FitViewportButtonWidth(Button^ btn, int minWidth) {
        if (!btn) return;
        const int measured = TextRenderer::MeasureText(btn->Text, btn->Font).Width + 14;
        btn->Width = (std::max)(minWidth, measured);
    }

    void MainForm::ApplyLocalization() {
        const bool isRu = MetroEXControls::UiStrings::IsRussian;

        this->Text = UiT(L"MetroEX Studio - Metro Resource Explorer", L"MetroEX Studio — Проводник ресурсов Metro");

        // Top toolbar
        if (this->toolBtnLanguage) {
            this->toolBtnLanguage->Text = isRu ? L"\u042f\u0437\u044b\u043a: RU" : L"Language: EN";
            this->toolBtnLanguage->ToolTipText = UiT(
                L"Switch interface language (English / \u0420\u0443\u0441\u0441\u043a\u0438\u0439)",
                L"Переключить язык интерфейса (English / Русский)");
        }
        if (this->langEnglishMenuItem) this->langEnglishMenuItem->Checked = !isRu;
        if (this->langRussianMenuItem) this->langRussianMenuItem->Checked = isRu;

        if (this->toolBtnFileOpen) {
            this->toolBtnFileOpen->Text = UiT(L"Open", L"Открыть");
            this->toolBtnFileOpen->ToolTipText = UiT(L"Open Metro game folder or VFX archive", L"Открыть папку с игрой Metro или VFX-архив");
        }
        if (this->openGameFolderToolStripMenuItem) {
            this->openGameFolderToolStripMenuItem->Text = UiT(L"Open game folder...", L"Открыть папку с игрой...");
        }
        if (this->openSingleVFXArchiveToolStripMenuItem) {
            this->openSingleVFXArchiveToolStripMenuItem->Text = UiT(L"Open single VFX archive...", L"Открыть один VFX-архив...");
        }
        if (this->toolBtnTexturesDatabase) {
            this->toolBtnTexturesDatabase->Text = UiT(L"Textures DB", L"База текстур");
            this->toolBtnTexturesDatabase->ToolTipText = UiT(L"Textures Database Viewer", L"Просмотр базы текстур");
        }
        if (this->toolStripSplitButton1) {
            this->toolStripSplitButton1->Text = UiT(L"Tools", L"Инструменты");
        }
        if (this->texturesConverterToolStripMenuItem) {
            this->texturesConverterToolStripMenuItem->Text = UiT(L"Textures converter (Legacy)...", L"Конвертер текстур (Legacy)...");
        }
        if (this->localizationEditorToolStripMenuItem) {
            this->localizationEditorToolStripMenuItem->Text = UiT(L"Localization Editor (Multi-Lang)...", L"Редактор локализации (Multi-Lang)...");
        }
        if (this->localizationConversionToolStripMenuItem) {
            this->localizationConversionToolStripMenuItem->Text = UiT(L"Localization conversion (Legacy)...", L"Конвертер локализации (Legacy)...");
        }
        if (this->archiveToolToolStripMenuItem) {
            this->archiveToolToolStripMenuItem->Text = UiT(L"Archive tool (Legacy)...", L"Инструмент архивов (Legacy)...");
        }
        if (this->repairLegacyMotionsToolStripMenuItem) {
            this->repairLegacyMotionsToolStripMenuItem->Text = UiT(L"Fix Legacy 2010 Motions...", L"Починить Legacy 2010 анимации...");
        }
        if (this->toolBtnSettings) {
            this->toolBtnSettings->Text = UiT(L"Settings", L"Настройки");
        }
        if (this->toolBtnAbout) {
            this->toolBtnAbout->ToolTipText = UiT(L"About MetroEX", L"О программе MetroEX");
        }
        if (this->toolBtnToggleConsole) {
            this->toolBtnToggleConsole->Text = UiT(L"Console", L"Консоль");
            this->toolBtnToggleConsole->ToolTipText = UiT(L"Toggle Console & MCP Telemetry panel", L"Показать/скрыть консоль и журнал действий");
        }
        if (this->statusMcpBadge) {
            this->statusMcpBadge->ToolTipText = UiT(
                L"Click to start/stop embedded Streamable HTTP MCP server",
                L"Нажмите, чтобы запустить/остановить встроенный MCP-сервер");
        }

        // Explorer & Inspector headers
        if (this->lblExplorerHeader)  this->lblExplorerHeader->Text  = UiT(L"EXPLORER", L"ПРОВОДНИК");
        if (this->lblInspectorHeader) this->lblInspectorHeader->Text = UiT(L"INSPECTOR", L"ИНСПЕКТОР");
        if (mBtnExplorerDeep) {
            mBtnExplorerDeep->Text = L"";
            if (mToolTip) mToolTip->SetToolTip(mBtnExplorerDeep, UiT(
                L"Deep Collapse: auto-collapse all subfolders when closing a parent folder",
                L"Глубокое сворачивание: автоматически сворачивать подпапки при закрытии родительской"));
        }
        if (mBtnExplorerCollapseAll) {
            mBtnExplorerCollapseAll->Text = L"";
            if (mToolTip) mToolTip->SetToolTip(mBtnExplorerCollapseAll, UiT(
                L"Collapse all expanded folders in Explorer",
                L"Свернуть все открытые папки в проводнике"));
        }
        if (mBtnExplorerExportFiltered) {
            this->UpdateExplorerExportFilteredButtonUi();
        }
        if (mInspectorEmptyLabel) {
            mInspectorEmptyLabel->Text = UiT(
                L"Select a texture or 3D model\r\nto inspect its properties.",
                L"Выберите текстуру или 3D-модель\r\nдля просмотра свойств.");
        }
        if (this->statusStrip1) {
            this->statusStrip1->ShowItemToolTips = true;
        }
        if (this->statusLabel3) {
            this->statusLabel3->ToolTipText = UiT(
                L"Packed: compressed size of the selected file inside the .vfx archive on disk",
                L"Packed: сжатый размер выбранного файла внутри .vfx архива на диске");
        }
        if (this->statusLabel4) {
            this->statusLabel4->ToolTipText = UiT(
                L"Size: uncompressed (real) size of the selected file in memory / after extraction",
                L"Size: реальный (распакованный) размер выбранного файла после извлечения");
        }
        if (this->statusLabelGame) {
            this->statusLabelGame->ToolTipText = UiT(
                L"Detected 4A Engine game archive generation (Metro 2033 / Last Light Redux, Arktika.1, Metro Exodus)",
                L"Определённое поколение архива 4A Engine (Redux 2033 / Last Light, Arktika.1, Metro Exodus)");
            if (!mex::AppSession::Get().IsLoaded()) {
                this->statusLabelGame->Text = UiT(L"No archive loaded", L"Архив не открыт");
            }
        }

        // Context menus
        if (this->saveAsDDSToolStripMenuItem)       this->saveAsDDSToolStripMenuItem->Text       = UiT(L"Save as DDS...", L"Сохранить как DDS...");
        if (this->saveAsLegacyDDSToolStripMenuItem) this->saveAsLegacyDDSToolStripMenuItem->Text = UiT(L"Save as legacy DDS...", L"Сохранить как legacy DDS...");
        if (this->saveAsTGAToolStripMenuItem)       this->saveAsTGAToolStripMenuItem->Text       = UiT(L"Save as TGA...", L"Сохранить как TGA...");
        if (this->saveAsPNGToolStripMenuItem)       this->saveAsPNGToolStripMenuItem->Text       = UiT(L"Save as PNG...", L"Сохранить как PNG...");
        if (this->saveSurfaceSetToolStripMenuItem)  this->saveSurfaceSetToolStripMenuItem->Text  = UiT(L"Save surface set...", L"Сохранить набор текстур...");
        if (this->saveAsOBJToolStripMenuItem)       this->saveAsOBJToolStripMenuItem->Text       = UiT(L"Save as OBJ...", L"Сохранить как OBJ...");
        if (this->saveAsFBXToolStripMenuItem)       this->saveAsFBXToolStripMenuItem->Text       = UiT(L"Save as FBX...", L"Сохранить как FBX...");
        if (this->exportViewportSceneToolStripMenuItem) {
            this->exportViewportSceneToolStripMenuItem->Text = UiT(L"Export Viewport Scene...", L"Экспорт сцены вьюпорта...");
        }
        this->UpdateViewportSceneFooterUi();
        if (this->saveAsOGGToolStripMenuItem)       this->saveAsOGGToolStripMenuItem->Text       = UiT(L"Save as OGG...", L"Сохранить как OGG...");
        if (this->saveAsWAVToolStripMenuItem)       this->saveAsWAVToolStripMenuItem->Text       = UiT(L"Save as WAV...", L"Сохранить как WAV...");
        if (this->extractFileToolStripMenuItem)     this->extractFileToolStripMenuItem->Text     = UiT(L"Extract file...", L"Извлечь файл...");
        if (this->extractFolderToolStripMenuItem)   this->extractFolderToolStripMenuItem->Text   = UiT(L"Extract folder...", L"Извлечь папку...");
        if (this->extractFolderWithConversionToolStripMenuItem) {
            this->extractFolderWithConversionToolStripMenuItem->Text = UiT(L"Extract folder with conversion...", L"Извлечь папку с конвертацией...");
        }
        if (this->collapseSubfoldersToolStripMenuItem) this->collapseSubfoldersToolStripMenuItem->Text = UiT(L"Collapse all subfolders", L"Свернуть все подпапки");
        if (this->expandSubfoldersToolStripMenuItem)   this->expandSubfoldersToolStripMenuItem->Text   = UiT(L"Expand subfolders (1 level)", L"Развернуть подпапки (1 уровень)");
        if (this->extractBinRootToolStripMenuItem)     this->extractBinRootToolStripMenuItem->Text     = UiT(L"Extract config.bin...", L"Извлечь config.bin...");
        if (this->extractBinChunkToolStripMenuItem)    this->extractBinChunkToolStripMenuItem->Text    = UiT(L"Extract file...", L"Извлечь файл...");
        if (this->saveAsExcel2003XMLToolStripMenuItem) this->saveAsExcel2003XMLToolStripMenuItem->Text = UiT(L"Save as Excel 2003 XML...", L"Сохранить как Excel 2003 XML...");

        // Welcome & Archive Dashboard
        if (mLblWelcomeHeaderStrip) {
            mLblWelcomeHeaderStrip->Text = UiT(
                L"METROEX STUDIO v0.6  //  4A ENGINE RESOURCE TERMINAL",
                L"METROEX STUDIO v0.6  //  ТЕРМИНАЛ РЕСУРСОВ 4A ENGINE");
        }
        if (mLblWelcomeTitle) {
            mLblWelcomeTitle->Text = L"METROEX STUDIO v0.6";
        }
        if (mLblWelcomeSub) {
            mLblWelcomeSub->Text = UiT(
                L"Metro 2033 / Last Light Redux & Metro Exodus Resource Explorer\r\nOpen a game folder or single .vfx archive to inspect and export assets.",
                L"Проводник ресурсов Metro 2033 / Last Light Redux и Metro Exodus\r\nОткройте папку с игрой или отдельный .vfx архив для просмотра и экспорта.");
        }
        if (mBtnWelcomeOpenGame)     mBtnWelcomeOpenGame->Text     = UiT(L"Open Game Folder...", L"Открыть папку с игрой...");
        if (mBtnWelcomeOpenVfx)      mBtnWelcomeOpenVfx->Text      = UiT(L"Open Single VFX...", L"Открыть один VFX...");
        this->RebuildWelcomeCreditsCard();
        this->RefreshRecentArchivesUi();
        if (mLblDashTileFilesCap)    mLblDashTileFilesCap->Text    = UiT(L"FILES", L"ФАЙЛЫ");
        if (mLblDashTileFoldersCap)  mLblDashTileFoldersCap->Text  = UiT(L"FOLDERS", L"ПАПКИ");
        if (mLblDashTileVfxCap)      mLblDashTileVfxCap->Text      = UiT(L"VFX PACKS", L"VFX-ПАКИ");
        if (mLblDashTileConfigsCap)  mLblDashTileConfigsCap->Text  = UiT(L"CONFIGS", L"КОНФИГИ");
        if (mLblDashQuickHdr)        mLblDashQuickHdr->Text        = UiT(L"QUICK BROWSE", L"БЫСТРЫЙ ПОИСК");
        if (mBtnDashQuickModels)     mBtnDashQuickModels->Text     = UiT(L"Models (.model)", L"Модели (.model)");
        if (mBtnDashQuickTextures)   mBtnDashQuickTextures->Text   = UiT(L"Textures (.512)", L"Текстуры (.512)");
        if (mBtnDashQuickSounds)     mBtnDashQuickSounds->Text     = UiT(L"Sounds (.vba)", L"Звуки (.vba)");
        if (mBtnDashQuickLocs)       mBtnDashQuickLocs->Text       = UiT(L"Strings (.lng)", L"Текст (.lng)");
        if (mLblDashTip) {
            mLblDashTip->Text = UiT(
                L"Select any file in the Explorer tree on the left to inspect or preview in 3D / 2D.",
                L"Выберите любой файл в дереве проводника слева для просмотра в 3D / 2D.");
        }
        if (mBtnDashSwitchGame)    mBtnDashSwitchGame->Text    = UiT(L"Switch Game Folder...", L"Сменить папку игры...");
        if (mBtnDashSwitchVfx)     mBtnDashSwitchVfx->Text     = UiT(L"Open Single VFX...", L"Открыть VFX...");
        if (mBtnDashClearFilter)   mBtnDashClearFilter->Text   = UiT(L"Reset Explorer Tree", L"Сбросить дерево");

        // 3D/2D HUD tactical group captions
        if (mLblHudGrpFace) mLblHudGrpFace->Text = UiT(L"FACE", L"ЛИЦО");
        if (mLblImgGrpCh)   mLblImgGrpCh->Text   = UiT(L"CH",   L"КАН");
        if (mLblImgGrpView) mLblImgGrpView->Text = UiT(L"VIEW", L"ВИД");
        if (mLblImgGrpSurf) mLblImgGrpSurf->Text = UiT(L"MAP",  L"КАРТА");

        // 3D Viewport 8-item context bar + 4 dropdown menus + precision drawer (human-friendly RU/EN labels!)
        if (mBtnVpFocus) {
            mBtnVpFocus->Text = UiT(L"Focus", L"Фокус");
            StyleViewportIconButton(mBtnVpFocus, MetroEXControls::MetroIconKind::Focus, Color::FromArgb(20, 18, 15), 68, false);
        }
        if (mMiCamReset)  mMiCamReset->Text  = UiT(L"Reset Camera [R]", L"Сбросить камеру [R]");
        if (mMiCamIso)    mMiCamIso->Text    = UiT(L"Isometric", L"Изометрия");
        if (mMiCamFront)  mMiCamFront->Text  = UiT(L"Front [1]", L"Спереди [1]");
        if (mMiCamBack)   mMiCamBack->Text   = UiT(L"Back [2]", L"Сзади [2]");
        if (mMiCamLeft)   mMiCamLeft->Text   = UiT(L"Left [7]", L"Слева [7]");
        if (mMiCamRight)  mMiCamRight->Text  = UiT(L"Right [3]", L"Справа [3]");
        if (mMiCamTop)    mMiCamTop->Text    = UiT(L"Top [4]", L"Сверху [4]");
        if (mMiCamBottom) mMiCamBottom->Text = UiT(L"Bottom [6]", L"Снизу [6]");
        if (mMiCamPersp)  mMiCamPersp->Text  = UiT(L"Perspective", L"Перспектива");
        if (mMiCamOrtho)  mMiCamOrtho->Text  = UiT(L"Orthographic [P]", L"Ортография [P]");

        if (mMiShadePbr)          mMiShadePbr->Text          = L"PBR";
        if (mMiShadeUnlit)        mMiShadeUnlit->Text        = UiT(L"Unlit (Albedo)", L"Без освещения (Albedo)");
        if (mMiShadeNormals)      mMiShadeNormals->Text      = UiT(L"World Normals", L"Карта нормалей");
        if (mMiShadeClay)         mMiShadeClay->Text         = UiT(L"Clay", L"Глина (Clay)");
        if (mMiShadeUv)           mMiShadeUv->Text           = UiT(L"UV Grid", L"UV-развёртка");
        if (mMiShadeFxShaders)    mMiShadeFxShaders->Text    = UiT(L"FX Shaders (lasers, light, dust)", L"FX-шейдеры (лазеры, свет, пыль)");
        if (mMiShadeEmissiveGlow) mMiShadeEmissiveGlow->Text = UiT(L"Emissive Glow (reticles, lamps)", L"Свечение / Glow (прицелы, лампы)");
        if (mMiShadeAlphaA2C)     mMiShadeAlphaA2C->Text     = UiT(L"Alpha Edge AA (A2C)", L"Сглаживание альфы (A2C)");
        if (mMiShadeAaMenu)       mMiShadeAaMenu->Text       = UiT(L"Anti-Aliasing (MSAA)", L"Сглаживание (MSAA)");
        if (mMiShadeAaOff)        mMiShadeAaOff->Text        = UiT(L"Off (1x)", L"Выкл (1x)");
        if (mMiShadeAa2x)         mMiShadeAa2x->Text         = L"2x MSAA";
        if (mMiShadeAa4x)         mMiShadeAa4x->Text         = L"4x MSAA";
        if (mMiShadeAa8x)         mMiShadeAa8x->Text         = L"8x MSAA";
        if (mMiShadeAlphaFxPanel) mMiShadeAlphaFxPanel->Text = UiT(L"Alpha / FX / AA Panel...", L"Панель Альфа / FX / AA...");

        if (mCmbVpAlphaMode) {
            mUpdatingVpHud = true;
            int prevAlphaIdx = mCmbVpAlphaMode->SelectedIndex;
            if (prevAlphaIdx < 0 || prevAlphaIdx > 3) prevAlphaIdx = 0;
            mCmbVpAlphaMode->Items->Clear();
            mCmbVpAlphaMode->Items->AddRange(gcnew cli::array<Object^>{
                UiT(L"Alpha: Auto",   L"\u0410\u043b\u044c\u0444\u0430: \u0410\u0432\u0442\u043e"),
                UiT(L"Alpha: Opaque", L"\u0410\u043b\u044c\u0444\u0430: \u0412\u044b\u043a\u043b"),
                UiT(L"Alpha: Cutout", L"\u0410\u043b\u044c\u0444\u0430: \u0412\u044b\u0440\u0435\u0437"),
                UiT(L"Alpha: Soft",   L"\u0410\u043b\u044c\u0444\u0430: \u041f\u043b\u0430\u0432\u043d.")
            });
            mCmbVpAlphaMode->SelectedIndex = prevAlphaIdx;
            mUpdatingVpHud = false;
        }
        if (mBtnVpAlphaReset) {
            mBtnVpAlphaReset->Text = UiT(L"Reset", L"\u0421\u0431\u0440\u043e\u0441");
            StyleViewportIconButton(mBtnVpAlphaReset, MetroEXControls::MetroIconKind::Reset, MetroEXControls::MetroTheme::TextPrimary, 66);
        }

        if (mMiOvGrid)      mMiOvGrid->Text      = UiT(L"Floor Grid & Axes [G]", L"Сетка пола и оси [G]");
        if (mMiOvWireframe) mMiOvWireframe->Text = UiT(L"Wireframe [W]", L"Каркас модели [W]");
        if (mMiOvCollision) mMiOvCollision->Text = UiT(L"Collision Geometry", L"Геометрия коллизии");
        if (mMiOvBones)     mMiOvBones->Text     = UiT(L"Skeleton Bones [B]", L"Скелет костей [B]");
        if (mMiOvBoneNames) mMiOvBoneNames->Text = UiT(L"Bone Names [N]", L"Имена костей [N]");

        if (mMiRigRaw)      mMiRigRaw->Text      = UiT(L"Free (Raw In-Place)", L"Свободно (На месте)");
        if (mMiRigLockFull) mMiRigLockFull->Text = UiT(L"Lock Root (Pos + Tilt)", L"Фиксация корня (Поз. + наклон)");
        if (mMiRigLockPos)  mMiRigLockPos->Text  = UiT(L"Lock Root (Pos Only)", L"Фиксация корня (Только поз.)");

        if (mBtnVpAutoAttach) { mBtnVpAutoAttach->Text = UiT(L"Auto-HUD", L"Авто-HUD"); }
        if (mBtnVpHudProps)   { mBtnVpHudProps->Text   = UiT(L"Props", L"Предметы"); }

        if (mBtnVpFace)       { mBtnVpFace->Text       = UiT(L"Face", L"Лицо"); FitViewportButtonWidth(mBtnVpFace, 46); }
        if (mBtnVpFaceBox)    { mBtnVpFaceBox->Text    = UiT(L"Face Box", L"Рамка лица"); FitViewportButtonWidth(mBtnVpFaceBox, isRu ? 78 : 64); }
        if (mBtnPitchZero)    { mBtnPitchZero->Text    = UiT(L"Level 0\u00B0", L"Уров. 0\u00B0"); FitViewportButtonWidth(mBtnPitchZero, isRu ? 64 : 60); }
        if (mLblVpStepTitle)  { mLblVpStepTitle->Text  = UiT(L"STEP", L"ШАГ"); }
        if (mLblVpYawTitle)   { mLblVpYawTitle->Text   = UiT(L"YAW", L"YAW"); }
        if (mLblVpPitchTitle) { mLblVpPitchTitle->Text = UiT(L"PITCH", L"PITCH"); }
        if (mBtnImgAlpha)     { mBtnImgAlpha->Text     = UiT(L"Alpha", L"Альфа"); }
        if (mBtnImgFit)       { mBtnImgFit->Text       = UiT(L"Fit", L"Впис."); FitViewportButtonWidth(mBtnImgFit, 36); }
        if (mModelInfoPanel && mRenderPanel && mRenderPanel->GetModel()) {
            const bool isAnim = mRenderPanel->GetModel()->IsAnimated();
            mModelInfoPanel->MdlPropTypeText = isAnim ? UiT(L"Animated", L"Анимац.") : UiT(L"Static", L"Статика");
        }
        if (mLblVpHint) {
            mLblVpHint->Text = UiT(
                L"LMB: Orbit \u2022 RMB+WASD: Fly \u2022 MMB/Alt: Pan \u2022 F: Focus \u2022 H: Face \u2022 Arrows: Step ([/]) \u2022 P: Ortho \u2022 N: Names",
                L"ЛКМ: Орбита \u2022 ПКМ+WASD: Полёт \u2022 СКМ/Alt: Сдвиг \u2022 F: Фокус \u2022 H: Лицо \u2022 Стрелки: Шаг ([/]) \u2022 P: Орто \u2022 N: Имена");
            mLblVpHint->Invalidate();
        }
        if (mToolTip) {
            if (mBtnVpFocus)           mToolTip->SetToolTip(mBtnVpFocus,           UiT(L"Frame entire model inside viewport [F]", L"Вписать модель целиком в окно просмотра [F]"));
            if (mBtnVpCameraMenu)      mToolTip->SetToolTip(mBtnVpCameraMenu,      UiT(L"Camera presets (Iso/Front/Back/Left/Right/Top/Bottom), Reset [R], Perspective/Ortho [P]", L"Ракурсы камеры (Изо/Перед/Зад/Лево/Право/Верх/Низ), сброс [R], Перспектива/Орто [P]"));
            if (mBtnVpShadingMenu)     mToolTip->SetToolTip(mBtnVpShadingMenu,     UiT(L"3D render mode (PBR/Unlit/Normals/Clay/UV), FX Shaders ON/OFF, Emissive Glow, Alpha A2C & MSAA Anti-Aliasing", L"Режим 3D-рендера (PBR/Без света/Нормали/Глина/UV), вкл/выкл FX-шейдеров, свечение, сглаживание альфы A2C и MSAA"));
            if (mBtnVpOverlaysMenu)    mToolTip->SetToolTip(mBtnVpOverlaysMenu,    UiT(L"Toggle 3D overlays: Floor Grid, Wireframe, Collision, Skeleton Bones, Bone Names", L"Слои поверх модели: Сетка пола, Каркас модели, Коллизия, Кости, Имена костей"));
            if (mBtnVpRigMenu)         mToolTip->SetToolTip(mBtnVpRigMenu,         UiT(L"Choose root-motion behavior: Free, Lock Root (Pos+Tilt / Pos Only), or XForm world motion", L"Поведение корня скелета: Свободно, Фиксация корня или Движение корня (XForm)"));
            if (mBtnVpAlphaFxToggle)   mToolTip->SetToolTip(mBtnVpAlphaFxToggle,   UiT(L"Expand/collapse Alpha, FX Shaders & Anti-Aliasing (A2C / MSAA) live controls", L"Показать/скрыть панель управления Альфой, FX-шейдерами и сглаживанием (A2C / MSAA)"));
            if (mBtnVpPrecisionToggle) mToolTip->SetToolTip(mBtnVpPrecisionToggle, UiT(L"Expand/collapse Face Focus & precision angle stepping toolbar", L"Показать/скрыть панель фокуса на лице и точного поворота по углам"));
            if (mBtnVpFxToggle)        mToolTip->SetToolTip(mBtnVpFxToggle,        UiT(L"Toggle custom FX shaders (lasers, light cones, trails, sparks, anomaly sprites). Turn OFF to inspect raw packed FX geometry & textures.", L"Вкл/выкл спецшейдеры FX (лазеры, лучи света, искры, шлейфы, аномалия). Выключите, чтобы увидеть сырую геометрию и текстуру."));
            if (mCmbVpAlphaMode)       mToolTip->SetToolTip(mCmbVpAlphaMode,       UiT(L"Override 3D alpha rendering mode:\n• Auto — use model's shader\n• Opaque — disable transparency/cutout\n• Cutout — alpha test with A2C edge AA\n• Soft — smooth alpha blending", L"Режим прозрачности 3D-модели:\n• Авто — как в шейдере модели\n• Выкл — полностью непрозрачно\n• Вырез — альфа-вырез с A2C-сглаживанием\n• Плавн. — плавное альфа-смешивание"));
            if (mTrkVpAlphaCut)        mToolTip->SetToolTip(mTrkVpAlphaCut,        UiT(L"Alpha cutoff threshold (0–95%). Controls where foliage, posters, hair, and grates clip transparent edges (default 35%).", L"Порог отсечения альфы (0–95%). Регулирует границу прозрачности листвы, плакатов, волос и решёток (по умолчанию 35%)."));
            if (mTrkVpAlphaOp)         mToolTip->SetToolTip(mTrkVpAlphaOp,         UiT(L"Master opacity scale (5–100%) for transparent, glass, FX, and soft-blended materials.", L"Общая прозрачность (5–100%) для полупрозрачных материалов, стёкол, FX и плавной альфы."));
            if (mTrkVpAlphaSmooth)     mToolTip->SetToolTip(mTrkVpAlphaSmooth,     UiT(L"Alpha edge smoothing width (0.25–2.0). Controls derivative AA feathering on A2C cutout & soft alpha edges.", L"Смягчение краёв альфы (0.25–2.0). Управляет шириной сглаживания контуров на вырезе A2C и плавной альфе."));
            if (mTrkVpAlphaAngle)      mToolTip->SetToolTip(mTrkVpAlphaAngle,      UiT(L"Grazing-angle fade (0–100%). Softly fades flat cards (foliage, decals, FX) when viewed nearly edge-on.", L"Затухание под острым углом (0–100%). Плавно скрывает плоские альфа-карточки (трава, листья, эффекты) при взгляде с ребра."));
            if (mBtnVpA2CToggle)       mToolTip->SetToolTip(mBtnVpA2CToggle,       UiT(L"Hardware DX11 Alpha-to-Coverage (A2C): smooths jagged 1-bit alpha-cutout edges using MSAA subpixels (requires AA 2x+).", L"Аппаратный DX11 Alpha-to-Coverage (A2C): сглаживает «лесенку» на краях альфа-выреза (листва, волосы, плакаты) через субпиксели MSAA (нужен AA 2x+)."));
            if (mBtnVpAaCycle)         mToolTip->SetToolTip(mBtnVpAaCycle,         UiT(L"Live hardware MSAA Anti-Aliasing (Off / 2x / 4x / 8x). Smooths both geometry edges and A2C alpha edges in real time.", L"Аппаратное сглаживание MSAA (Выкл / 2x / 4x / 8x) на лету. Сглаживает и края геометрии, и края альфы A2C."));
            if (mBtnVpAlphaReset)      mToolTip->SetToolTip(mBtnVpAlphaReset,      UiT(L"Reset FX Shaders, Alpha & Anti-Aliasing controls back to recommended defaults (FX ON, Auto, 35%, 100%, A2C ON, 4x MSAA).", L"Сбросить все настройки Альфы, FX и сглаживания к рекомендуемым (FX ВКЛ, Авто, 35%, 100%, A2C ВКЛ, 4x MSAA)."));
            if (mBtnVpFace)            mToolTip->SetToolTip(mBtnVpFace,            UiT(L"Auto-detect face/head 3D bounds & focus front [H]", L"Автоматически найти голову/лицо и навести камеру [H]"));
            if (mBtnVpFaceBox)         mToolTip->SetToolTip(mBtnVpFaceBox,         UiT(L"Toggle auto-detected 3D face bounding box & forward vector overlay", L"Показать/скрыть 3D-рамку лица и вектор взгляда"));
            if (mBtnImgAlpha)          mToolTip->SetToolTip(mBtnImgAlpha,          UiT(L"Toggle texture alpha channel transparency", L"Показать/скрыть прозрачность текстуры (альфа-канал)"));
        }
        this->UpdateImageHud();

        // Propagate to all child Studio controls
        if (this->filterableTreeView) this->filterableTreeView->ApplyLocalization();
        if (mModelInfoPanel)          mModelInfoPanel->ApplyLocalization();
        if (mImageInfoPanel)          mImageInfoPanel->ApplyLocalization();
        if (mLocalizationPanel)       mLocalizationPanel->ApplyLocalization();
        if (mLogConsolePanel)         mLogConsolePanel->ApplyLocalization();
        if (mDlgModelInfo && !mDlgModelInfo->IsDisposed) {
            mDlgModelInfo->ApplyLocalization();
        }
        if (mDlgLocalizationEditor && !mDlgLocalizationEditor->IsDisposed) {
            mDlgLocalizationEditor->ApplyLocalization();
        }
        this->UpdateWelcomeDashboard();
        this->RefreshRecentArchivesUi();
        this->UpdatePatchOverlayMenuUi();
        this->UpdateLegacyMotionBannerUi();
        this->RefreshWeaponAttachmentsPanelUi();
        this->UpdateViewportModelInfoBanner();
        this->RefreshAppIcons();
        if (mModelInfoPanel && !mFaceFXAudioLoaded) {
            String^ status = (mRenderPanel && mRenderPanel->GetFaceFXAnimIndex() >= 0)
                ? MetroEXControls::UiStrings::T(L"No matching voice audio in VFS", L"Нет озвучки для этой реплики")
                : MetroEXControls::UiStrings::T(L"Voice: select a FaceFX clip", L"Озвучка: выберите реплику FaceFX");
            mModelInfoPanel->SetFaceFXAudioState(mFaceFXAudioEnabled, mFaceFXAudioVolume, status, false);
        }
    }

    void MainForm::mLblVpHint_Paint(System::Object^ sender, System::Windows::Forms::PaintEventArgs^ e) {
        Label^ lbl = dynamic_cast<Label^>(sender);
        if (!lbl) return;
        System::Drawing::Rectangle rc = lbl->ClientRectangle;
        SolidBrush bgBr(MetroEXControls::MetroTheme::SurfaceBase);
        Pen topPen(MetroEXControls::MetroTheme::BorderSubtle);
        e->Graphics->FillRectangle(%bgBr, rc);
        e->Graphics->DrawLine(%topPen, 0, 0, rc.Width, 0);
        System::Drawing::Rectangle contentRc(0, 1, rc.Width, (std::max)(1, rc.Height - 1));
        System::Drawing::Font^ keyFont = (mHintKeyFont != nullptr) ? mHintKeyFont : MetroEXControls::MetroTheme::FontSectionHdr;
        MetroEXControls::MetroChrome::DrawKeybindStrip(
            e->Graphics,
            contentRc,
            lbl->Text,
            keyFont,
            lbl->Font);
    }

    void MainForm::mLblVpModelWarning_Paint(System::Object^ sender, System::Windows::Forms::PaintEventArgs^ e) {
        Label^ lbl = dynamic_cast<Label^>(sender);
        if (!lbl) return;
        System::Drawing::Rectangle rc = lbl->ClientRectangle;
        SolidBrush accentBr(MetroEXControls::MetroTheme::AccentPrimary);
        Pen botPen(MetroEXControls::MetroTheme::BorderStrong);
        e->Graphics->FillRectangle(%accentBr, 0, 0, 3, rc.Height);
        e->Graphics->DrawLine(%botPen, 0, rc.Height - 1, rc.Width, rc.Height - 1);
    }

    void MainForm::mHudBarBottomBorder_Paint(System::Object^ sender, System::Windows::Forms::PaintEventArgs^ e) {
        Control^ c = dynamic_cast<Control^>(sender);
        if (!c) return;
        System::Drawing::Rectangle rc = c->ClientRectangle;
        Pen botPen(MetroEXControls::MetroTheme::BorderSubtle);
        e->Graphics->DrawLine(%botPen, 0, rc.Height - 1, rc.Width, rc.Height - 1);
    }

    void MainForm::toolBtnTexturesDatabase_Click(System::Object^, System::EventArgs^) {
        if (MetroTexturesDatabase::Get().Good() || MetroTexturesDatabase::Get().IsReduxMode()) {
            TexturesDatabaseViewer wnd(this, this->imageListMain);
            wnd.Icon = this->Icon;
            wnd.ShowDialog(this);
        }
    }

    void MainForm::toolBtnSettings_Click(System::Object^, System::EventArgs^) {
        const uint16_t prevPort = MEXSettings::Get().mcp.port;
        const bool prevEnabled = MEXSettings::Get().mcp.enabled;
        DlgSettings dlg;
        dlg.Icon = this->Icon;
        if (dlg.ShowDialog(this) == System::Windows::Forms::DialogResult::OK) {
            this->UpdateExplorerHeaderState();
            this->ApplyStudioSettingsRuntime();
            mex::TelemetryLog::Get().PushUiAction("Settings", "applied");
            const auto& mcp = MEXSettings::Get().mcp;
            if (!mcp.enabled && this->IsMcpServerRunning()) {
                this->StopMcpServer();
            } else if (mcp.enabled && (!prevEnabled || mcp.port != prevPort || !this->IsMcpServerRunning())) {
                if (mcp.autoStart || this->IsMcpServerRunning()) {
                    this->StartMcpServer(scast<int>(mcp.port));
                }
            }
        }
    }

    // treeview
    void MainForm::ResetTreeView() {
        if (this->filterableTreeView->TreeView == nullptr) {
            return;
        }
        if (this->filterableTreeView->IsFiltering ||
            !String::IsNullOrEmpty(this->filterableTreeView->ActiveTypeFilter) ||
            this->filterableTreeView->TreeView->Nodes->Count == 0 ||
            this->filterableTreeView->TreeView->Nodes[0] != this->mOriginalRootNode) {
            if (mFilteredFiles) mFilteredFiles->clear();
            if (mTypeFilteredVisibleFolders) mTypeFilteredVisibleFolders->clear();
            mActiveLazyTypeFilter = String::Empty;
            if (mBtnExplorerExportFiltered) mBtnExplorerExportFiltered->Visible = false;
            this->filterableTreeView->SetTypeFilter(String::Empty, false);
            this->filterableTreeView->SetFilterTextSilently(String::Empty);
            this->filterableTreeView->SetMatchCount(0, 0, false);
            if (this->mOriginalRootNode != nullptr) {
                this->filterableTreeView->TreeView->BeginUpdate();
                this->filterableTreeView->TreeView->Nodes->Clear();
                this->filterableTreeView->TreeView->Nodes->Add(this->mOriginalRootNode);
                this->mOriginalRootNode->Expand();
                this->filterableTreeView->TreeView->EndUpdate();
            } else {
                this->UpdateFilesList();
            }
        }
    }

    static TreeNode^ FindDirectChildNode(TreeNode^ parent, String^ name) {
        if (parent == nullptr || String::IsNullOrEmpty(name)) return nullptr;
        for (int i = 0; i < parent->Nodes->Count; ++i) {
            TreeNode^ child = parent->Nodes[i];
            if (String::Equals(child->Text, name, StringComparison::OrdinalIgnoreCase)) {
                return child;
            }
        }
        return nullptr;
    }

    bool MainForm::FindAndSelect(String^ text, array<String^>^ extensions) {
        if (String::IsNullOrEmpty(text) || this->mOriginalRootNode == nullptr) {
            return false;
        }

        this->ResetTreeView();

        array<wchar_t>^ seps = gcnew array<wchar_t>(2) { L'\\', L'/' };
        array<String^>^ parts = text->Split(seps, StringSplitOptions::RemoveEmptyEntries);
        if (parts->Length == 0) {
            return false;
        }

        this->filterableTreeView->TreeView->BeginUpdate();
        TreeNode^ cur = this->mOriginalRootNode;
        TreeNode^ found = nullptr;

        for (int i = 0; i < parts->Length; ++i) {
            this->EnsureNodePopulated(cur);
            const bool isLast = (i == parts->Length - 1);
            TreeNode^ next = FindDirectChildNode(cur, parts[i]);
            if (next == nullptr && isLast && extensions != nullptr) {
                for (int j = 0; j < extensions->Length; ++j) {
                    next = FindDirectChildNode(cur, parts[i] + extensions[j]);
                    if (next != nullptr) {
                        break;
                    }
                }
            }
            if (next == nullptr) {
                found = nullptr;
                break;
            }
            if (!isLast) {
                this->EnsureNodePopulated(next);
                next->Expand();
            }
            cur = next;
            found = next;
        }

        if (found != nullptr) {
            this->filterableTreeView->TreeView->SelectedNode = found;
            found->EnsureVisible();
        }
        this->filterableTreeView->TreeView->EndUpdate();
        return (found != nullptr);
    }

    void MainForm::filterableTreeView_AfterSelect(System::Object^, System::Windows::Forms::TreeViewEventArgs^ e) {
        if (mSuppressTreeAfterSelect) {
            return;
        }
        if (e->Node == nullptr || e->Node->Tag == nullptr) {
            return;
        }

        FileTagData^ fileData = safe_cast<FileTagData^>(e->Node->Tag);
        MyHandle file = fileData->fileHandle & kFileHandleMask;
        const bool isSubFile = fileData->subFileIdx != kInvalidValue;

        const MetroFileSystem& mfs = MetroFileSystem::Get();
        MetroConfigsDatabase* cfgDb = mex::AppSession::Get().GetConfigsDatabase();
        if (!mfs.Empty()) {
            mSelectedFileHandle = file;
            mSelectedFilePath = ToNetString(mfs.GetFullPath(file));
            if (isSubFile && cfgDb) {
                const MetroConfigsDatabase::ConfigInfo& ci = cfgDb->GetFileByIdx(fileData->subFileIdx);
                this->statusLabel1->Text = L"config.bin";
                this->statusLabel2->Text = String::Format(L"Idx: {0}", fileData->subFileIdx);
                this->statusLabel3->Text = String::Format(L"Offset: 0x{0:X}", ci.offset);
                this->statusLabel4->Text = String::Format(L"Size: {0:N0} B", ci.length);
                this->ShowConfigSubChunk(file, fileData->subFileIdx);
            } else {
                mSelectedSubFileOffset = kInvalidValue;
                mSelectedSubFileLength = kInvalidValue;
                mSelectedSubFileName = String::Empty;
                const bool isFolder = mfs.IsFolder(file);
                if (isFolder) {
                    this->statusLabel1->Text = mSelectedFilePath;
                    this->statusLabel2->Text = String::Empty;
                    this->statusLabel3->Text = String::Empty;
                    this->statusLabel4->Text = String::Empty;
                } else {
                    this->statusLabel1->Text = mSelectedFilePath;
                    this->statusLabel2->Text = String::Empty;
                    this->statusLabel3->Text = String::Format(L"Packed: {0:N0} B", mfs.GetCompressedSize(file));
                    this->statusLabel4->Text = String::Format(L"Size: {0:N0} B", mfs.GetUncompressedSize(file));

                    this->DetectFileAndShow(file);
                }
            }
        }
    }

    void MainForm::filterableTreeView_BeforeExpand(System::Object^, System::Windows::Forms::TreeViewCancelEventArgs^ e) {
        if (e->Node == nullptr) return;
        this->EnsureNodePopulated(e->Node);
    }

    void MainForm::filterableTreeView_AfterCollapse(System::Object^, System::Windows::Forms::TreeViewEventArgs^ e) {
        if (e->Node && e->Node->Tag) {
            UpdateNodeIcon(e->Node, eNodeEventType::Close);
            if (MEXSettings::Get().ui.deepCollapseTree && !mIsDeepCollapsing && e->Node->Nodes->Count > 0) {
                mIsDeepCollapsing = true;
                this->filterableTreeView->TreeView->BeginUpdate();
                this->CollapseNodeRecursively(e->Node, false);
                this->filterableTreeView->TreeView->EndUpdate();
                mIsDeepCollapsing = false;
            }
        }
    }

    void MainForm::filterableTreeView_AfterExpand(System::Object^, System::Windows::Forms::TreeViewEventArgs^ e) {
        TreeNode^ node = e->Node;
        if (node == nullptr || node->Tag == nullptr) return;
        UpdateNodeIcon(node, eNodeEventType::Open);
    }

    void MainForm::filterableTreeView_CustomFilterRequested(String^ query) {
        this->ApplyVfsFilter(query);
    }

    void MainForm::filterableTreeView_NodeMouseClick(System::Object^, System::Windows::Forms::TreeNodeMouseClickEventArgs^ e) {
        if (e->Button == System::Windows::Forms::MouseButtons::Right && e->Node && e->Node->Tag) {
            mContextMenuNode = e->Node;
            FileTagData^ fileData = safe_cast<FileTagData^>(e->Node->Tag);
            const bool isSubFile = fileData->subFileIdx != kInvalidValue;

            MyHandle file = fileData->fileHandle & kFileHandleMask;
            const FileType fileType = isSubFile ? fileData->fileType : mex::AppSession::DetectAssetType(file);

            *mExtractionCtx = mex::ExtractionOptions::FromSettings(MEXSettings::Get());
            if (mRenderPanel && mRenderPanel->GetTextureMipPolicy()) {
                mExtractionCtx->txMipPolicy = *mRenderPanel->GetTextureMipPolicy();
            }
            mExtractionCtx->file = file;
            mExtractionCtx->type = fileType;
            mExtractionCtx->customOffset = kInvalidValue;
            mExtractionCtx->customLength = kInvalidValue;
            mExtractionCtx->customFileName = "";

            const bool isFolder = MetroFileSystem::Get().IsFolder(file);
            if (isFolder) {
                this->ctxMenuExportFolder->Show(this->filterableTreeView->TreeView, e->X, e->Y);
            } else {
                switch (fileType) {
                    case FileType::Texture: {
                        const bool hasTexDb = MetroTexturesDatabase::Get().Good() || MetroTexturesDatabase::Get().IsReduxMode();
                        const bool isAlbedo = hasTexDb && MetroTexturesDatabase::Get().IsAlbedo(file);
                        this->saveSurfaceSetToolStripMenuItem->Enabled = isAlbedo;
                        this->ctxMenuExportTexture->Show(this->filterableTreeView->TreeView, e->X, e->Y);
                    } break;

                    case FileType::Model: {
                        const bool showSceneItem = (file == mSelectedFileHandle && mRenderPanel && mRenderPanel->HasViewportSceneComposition());
                        if (this->sepExportViewportScene) this->sepExportViewportScene->Visible = showSceneItem;
                        if (this->exportViewportSceneToolStripMenuItem) {
                            this->exportViewportSceneToolStripMenuItem->Visible = showSceneItem;
                            if (showSceneItem) {
                                const int extra = (mRenderPanel->HasAttachedModel() ? 1 : 0) + mRenderPanel->GetSubAttachmentCount();
                                this->exportViewportSceneToolStripMenuItem->Text = (extra > 0)
                                    ? MetroEXControls::UiStrings::T(
                                        L"Export Viewport Scene (+" + extra.ToString() + L")...",
                                        L"Экспорт сцены вьюпорта (+" + extra.ToString() + L")...")
                                    : MetroEXControls::UiStrings::T(L"Export Viewport Scene...", L"Экспорт сцены вьюпорта...");
                            }
                        }
                        this->ctxMenuExportModel->Show(this->filterableTreeView->TreeView, e->X, e->Y);
                    } break;

                    case FileType::Sound:
                        this->ctxMenuExportSound->Show(this->filterableTreeView->TreeView, e->X, e->Y);
                        break;

                    case FileType::Localization:
                        this->ctxMenuExportLocalization->Show(this->filterableTreeView->TreeView, e->X, e->Y);
                        break;

                    case FileType::Bin: {
                        MetroConfigsDatabase* cfgDb = mex::AppSession::Get().GetConfigsDatabase();
                        if (isSubFile && cfgDb) {
                            const MetroConfigsDatabase::ConfigInfo& ci = cfgDb->GetFileByIdx(fileData->subFileIdx);
                            mExtractionCtx->customOffset = ci.offset;
                            mExtractionCtx->customLength = ci.length;
                            mExtractionCtx->customFileName = NetToCharStr(e->Node->Text);
                            this->ctxMenuExportBin->Show(this->filterableTreeView->TreeView, e->X, e->Y);
                        } else {
                            this->ctxMenuExportRaw->Show(this->filterableTreeView->TreeView, e->X, e->Y);
                        }
                    } break;

                    case FileType::FolderBin:
                        break;

                    default:
                        this->ctxMenuExportRaw->Show(this->filterableTreeView->TreeView, e->X, e->Y);
                        break;
                }
            }
        }
    }

    // Context menu handlers -> delegate to ExtractionService (via async Metro Terminal dialog)
    void MainForm::extractFileToolStripMenuItem_Click(System::Object^, System::EventArgs^) {
        this->ExtractFileInteractive(*mExtractionCtx);
    }

    void MainForm::saveAsDDSToolStripMenuItem_Click(System::Object^, System::EventArgs^) {
        const MyHandle savedFile = mExtractionCtx->file;
        const FileType savedType = mExtractionCtx->type;
        *mExtractionCtx = mex::ExtractionOptions::FromSettings(MEXSettings::Get());
        mExtractionCtx->file = savedFile;
        mExtractionCtx->type = savedType;
        if (mRenderPanel && mRenderPanel->GetTextureMipPolicy()) mExtractionCtx->txMipPolicy = *mRenderPanel->GetTextureMipPolicy();
        mExtractionCtx->txSaveAsDds = true;
        mExtractionCtx->txUseBC3 = false;
        mExtractionCtx->txSaveAsTga = false;
        mExtractionCtx->txSaveAsPng = false;
        this->ExtractTextureInteractive(*mExtractionCtx);
    }

    void MainForm::saveAsLegacyDDSToolStripMenuItem_Click(System::Object^, System::EventArgs^) {
        const MyHandle savedFile = mExtractionCtx->file;
        const FileType savedType = mExtractionCtx->type;
        *mExtractionCtx = mex::ExtractionOptions::FromSettings(MEXSettings::Get());
        mExtractionCtx->file = savedFile;
        mExtractionCtx->type = savedType;
        if (mRenderPanel && mRenderPanel->GetTextureMipPolicy()) mExtractionCtx->txMipPolicy = *mRenderPanel->GetTextureMipPolicy();
        mExtractionCtx->txSaveAsDds = true;
        mExtractionCtx->txUseBC3 = true;
        mExtractionCtx->txSaveAsTga = false;
        mExtractionCtx->txSaveAsPng = false;
        this->ExtractTextureInteractive(*mExtractionCtx);
    }

    void MainForm::saveAsTGAToolStripMenuItem_Click(System::Object^, System::EventArgs^) {
        const MyHandle savedFile = mExtractionCtx->file;
        const FileType savedType = mExtractionCtx->type;
        *mExtractionCtx = mex::ExtractionOptions::FromSettings(MEXSettings::Get());
        mExtractionCtx->file = savedFile;
        mExtractionCtx->type = savedType;
        if (mRenderPanel && mRenderPanel->GetTextureMipPolicy()) mExtractionCtx->txMipPolicy = *mRenderPanel->GetTextureMipPolicy();
        mExtractionCtx->txSaveAsDds = false;
        mExtractionCtx->txSaveAsTga = true;
        mExtractionCtx->txSaveAsPng = false;
        this->ExtractTextureInteractive(*mExtractionCtx);
    }

    void MainForm::saveAsPNGToolStripMenuItem_Click(System::Object^, System::EventArgs^) {
        const MyHandle savedFile = mExtractionCtx->file;
        const FileType savedType = mExtractionCtx->type;
        *mExtractionCtx = mex::ExtractionOptions::FromSettings(MEXSettings::Get());
        mExtractionCtx->file = savedFile;
        mExtractionCtx->type = savedType;
        if (mRenderPanel && mRenderPanel->GetTextureMipPolicy()) mExtractionCtx->txMipPolicy = *mRenderPanel->GetTextureMipPolicy();
        mExtractionCtx->txSaveAsDds = false;
        mExtractionCtx->txSaveAsTga = false;
        mExtractionCtx->txSaveAsPng = true;
        this->ExtractTextureInteractive(*mExtractionCtx);
    }

    void MainForm::saveSurfaceSetToolStripMenuItem_Click(System::Object^, System::EventArgs^) {
        MetroSurfaceDescription surface = MetroTexturesDatabase::Get().GetSurfaceSet(mExtractionCtx->file);
        if (!this->EnsureExtractionOptions()) return;
        if (mRenderPanel && mRenderPanel->GetTextureMipPolicy()) {
            mExtractionCtx->txMipPolicy = *mRenderPanel->GetTextureMipPolicy();
        }
        mExtractionCtx->batch = false;
        mExtractionCtx->raw = false;
        this->ExtractSurfaceSetInteractive(*mExtractionCtx, surface);
    }

    void MainForm::saveAsOBJToolStripMenuItem_Click(System::Object^, System::EventArgs^) {
        MEXSettings& s = MEXSettings::Get();
        const auto prevFmt = s.extraction.modelFormat;
        if (s.extraction.askEveryTime) {
            // Pre-select OBJ inside DlgSettings so UI matches the clicked menu item,
            // and respect whatever format the user actually confirms on OK!
            s.extraction.modelFormat = MEXSettings::Extraction::MdlFormat::Obj;
            if (!this->EnsureExtractionOptions()) {
                s.extraction.modelFormat = prevFmt;
                return;
            }
        } else {
            if (!this->EnsureExtractionOptions()) return;
            mExtractionCtx->mdlSaveAsObj = true;
            mExtractionCtx->mdlSaveAsFbx = false;
        }
        if (mRenderPanel && mRenderPanel->GetTextureMipPolicy()) {
            mExtractionCtx->txMipPolicy = *mRenderPanel->GetTextureMipPolicy();
        }
        this->ExtractModelInteractive(*mExtractionCtx);
    }

    void MainForm::saveAsFBXToolStripMenuItem_Click(System::Object^, System::EventArgs^) {
        MEXSettings& s = MEXSettings::Get();
        const auto prevFmt = s.extraction.modelFormat;
        if (s.extraction.askEveryTime) {
            s.extraction.modelFormat = MEXSettings::Extraction::MdlFormat::Fbx;
            if (!this->EnsureExtractionOptions()) {
                s.extraction.modelFormat = prevFmt;
                return;
            }
        } else {
            if (!this->EnsureExtractionOptions()) return;
            mExtractionCtx->mdlSaveAsObj = false;
            mExtractionCtx->mdlSaveAsFbx = true;
        }
        if (mRenderPanel && mRenderPanel->GetTextureMipPolicy()) {
            mExtractionCtx->txMipPolicy = *mRenderPanel->GetTextureMipPolicy();
        }
        this->ExtractModelInteractive(*mExtractionCtx);
    }

    void MainForm::exportViewportSceneToolStripMenuItem_Click(System::Object^, System::EventArgs^) {
        this->ExportViewportSceneInteractive();
    }

    void MainForm::saveAsOGGToolStripMenuItem_Click(System::Object^, System::EventArgs^) {
        const MyHandle savedFile = mExtractionCtx->file;
        const FileType savedType = mExtractionCtx->type;
        *mExtractionCtx = mex::ExtractionOptions::FromSettings(MEXSettings::Get());
        mExtractionCtx->file = savedFile;
        mExtractionCtx->type = savedType;
        mExtractionCtx->sndSaveAsOgg = true;
        mExtractionCtx->sndSaveAsWav = false;
        this->ExtractSoundInteractive(*mExtractionCtx);
    }

    void MainForm::saveAsWAVToolStripMenuItem_Click(System::Object^, System::EventArgs^) {
        const MyHandle savedFile = mExtractionCtx->file;
        const FileType savedType = mExtractionCtx->type;
        *mExtractionCtx = mex::ExtractionOptions::FromSettings(MEXSettings::Get());
        mExtractionCtx->file = savedFile;
        mExtractionCtx->type = savedType;
        mExtractionCtx->sndSaveAsOgg = false;
        mExtractionCtx->sndSaveAsWav = true;
        this->ExtractSoundInteractive(*mExtractionCtx);
    }

    void MainForm::saveAsExcel2003XMLToolStripMenuItem_Click(System::Object^, System::EventArgs^) {
        this->ExtractLocalizationInteractive(*mExtractionCtx);
    }

    void MainForm::extractBinRootToolStripMenuItem_Click(System::Object^, System::EventArgs^) {
        mExtractionCtx->customOffset = kInvalidValue;
        mExtractionCtx->customLength = kInvalidValue;
        mExtractionCtx->customFileName = "";
        this->extractFileToolStripMenuItem_Click(nullptr, nullptr);
    }

    void MainForm::extractBinChunkToolStripMenuItem_Click(System::Object^, System::EventArgs^) {
        this->ExtractFileInteractive(*mExtractionCtx);
    }

    void MainForm::extractFolderToolStripMenuItem_Click(System::Object^, System::EventArgs^) {
        fs::path folderPath = ChooseFolderSafe(this, "Choose output directory...");
        if (!folderPath.empty()) {
            // Raw folder extract skips conversion DlgSettings (conversion formats don't apply to raw files)
            mex::ExtractionOptions opts = mex::ExtractionOptions::FromSettings(MEXSettings::Get());
            opts.file = mExtractionCtx->file;
            opts.type = mExtractionCtx->type;
            opts.batch = true;
            opts.raw = true;
            const CharString srcName = MetroFileSystem::Get().GetName(opts.file);
            String^ title = MetroEXControls::UiStrings::T(L"EXPORT FOLDER · RAW", L"ЭКСПОРТ ПАПКИ · БЕЗ КОНВЕРТАЦИИ");
            String^ route = ToNetString(srcName) + L"  ->  " + PathToString(folderPath);
            this->RunExportInTerminal(title, route, folderPath, MakeFolderExportJob(opts, folderPath));
        }
    }

    void MainForm::extractFolderWithConversionToolStripMenuItem_Click(System::Object^, System::EventArgs^) {
        fs::path folderPath = ChooseFolderSafe(this, "Choose output directory...");
        if (!folderPath.empty() && this->EnsureExtractionOptions()) {
            mex::ExtractionOptions opts = *mExtractionCtx;
            opts.batch = true;
            opts.raw = false;
            if (mRenderPanel && mRenderPanel->GetTextureMipPolicy()) {
                opts.txMipPolicy = *mRenderPanel->GetTextureMipPolicy();
            }
            this->PopulateViewportAttachmentSnapshot(opts);
            MyArray<MyHandle> folderRoot;
            folderRoot.push_back(opts.file);
            if (!this->ConfirmHugeEmbeddedFbxOrSwitch(opts, folderRoot, true)) {
                return;
            }
            const CharString srcName = MetroFileSystem::Get().GetName(opts.file);
            String^ title = (opts.folderAttachmentsMode != FolderAttachmentsMode::Off)
                ? MetroEXControls::UiStrings::T(L"EXPORT FOLDER · WITH CONVERSION (+ATT)", L"ЭКСПОРТ ПАПКИ · С КОНВЕРТАЦИЕЙ (+АТТАЧИ)")
                : MetroEXControls::UiStrings::T(L"EXPORT FOLDER · WITH CONVERSION", L"ЭКСПОРТ ПАПКИ · С КОНВЕРТАЦИЕЙ");
            String^ route = ToNetString(srcName) + L"  ->  " + PathToString(folderPath);
            this->RunExportInTerminal(title, route, folderPath, MakeFolderExportJob(opts, folderPath));
        }
    }

    static CharString ToLowerExplorerAscii(const CharString& s) {
        CharString out = s;
        for (char& c : out) {
            c = scast<char>(std::tolower(scast<unsigned char>(c)));
        }
        return out;
    }

    static bool FileMatchesExplorerTypeFilter(const CharString& fileName, const CharString& typeFilterLower) {
        if (typeFilterLower.empty()) return true;
        const CharString nameLo = ToLowerExplorerAscii(fileName);
        if (typeFilterLower == "type:texture") {
            return mex::AppSession::DetectAssetTypeByName(nameLo) == mex::MetroAssetType::Texture;
        }
        if (typeFilterLower == "type:model" || typeFilterLower == ".model") {
            return mex::AppSession::DetectAssetTypeByName(nameLo) == mex::MetroAssetType::Model;
        }
        if (typeFilterLower == "type:sound" || typeFilterLower == ".vba") {
            return mex::AppSession::DetectAssetTypeByName(nameLo) == mex::MetroAssetType::Sound;
        }
        if (typeFilterLower == "type:localization" || typeFilterLower == ".lng") {
            return mex::AppSession::DetectAssetTypeByName(nameLo) == mex::MetroAssetType::Localization;
        }
        return StrEndsWith(nameLo, typeFilterLower);
    }

    static size_t BuildVisibleFoldersForTypeFilter(const MetroFileSystem& mfs,
                                                   MyHandle folder,
                                                   const CharString& typeFilterLower,
                                                   std::unordered_set<MyHandle>& outVisibleFolders,
                                                   MyArray<MyHandle>* outAllFiles) {
        size_t count = 0;
        for (MyHandle child = mfs.GetFirstChild(folder); child != kInvalidHandle; child = mfs.GetNextChild(child)) {
            if (mfs.IsFolder(child)) {
                const size_t sub = BuildVisibleFoldersForTypeFilter(mfs, child, typeFilterLower, outVisibleFolders, outAllFiles);
                if (sub > 0) {
                    outVisibleFolders.insert(child);
                    count += sub;
                }
            } else {
                if (FileMatchesExplorerTypeFilter(mfs.GetName(child), typeFilterLower)) {
                    ++count;
                    if (outAllFiles) {
                        outAllFiles->push_back(child);
                    }
                }
            }
        }
        if (count > 0) {
            outVisibleFolders.insert(folder);
        }
        return count;
    }

    void MainForm::UpdateFilesList() {
        this->filterableTreeView->ResetCache();
        this->filterableTreeView->SetFilterTextSilently(String::Empty);
        if (mTypeFilteredVisibleFolders) mTypeFilteredVisibleFolders->clear();
        mActiveLazyTypeFilter = String::Empty;
        mSelectedFileHandle = kInvalidHandle;
        mSelectedFilePath = String::Empty;
        this->filterableTreeView->TreeView->BeginUpdate();
        this->filterableTreeView->TreeView->Nodes->Clear();
        this->mOriginalRootNode = nullptr;

        MetroFileSystem& mfs = MetroFileSystem::Get();
        if (!mfs.Empty()) {
            const MyHandle configBinFile = mfs.FindFile("content\\config.bin");

            String^ rootName = L"FileSystem";
            if (mfs.IsSingleVFX()) {
                rootName = ToNetString(mfs.GetVFXName(0));
            }
            TreeNode^ rootNode = this->filterableTreeView->TreeView->Nodes->Add(rootName);
            mOriginalRootNode = rootNode;

            const MyHandle rootDir = mfs.GetRootFolder();
            rootNode->Tag = gcnew FileTagData(FileType::Folder, rootDir, kInvalidValue);
            UpdateNodeIcon(rootNode);

            // Populate only top-level entries; subfolders load lazily on expand!
            this->PopulateFolderNode(rootNode, rootDir, configBinFile);
            rootNode->Expand();
            if (rootNode->Nodes->Count == 1) {
                this->EnsureNodePopulated(rootNode->Nodes[0]);
                rootNode->Nodes[0]->Expand();
            }
        }

        this->filterableTreeView->TreeView->EndUpdate();
    }

    void MainForm::EnsureNodePopulated(TreeNode^ node) {
        if (node == nullptr || node->Tag == nullptr) return;
        if (node->Nodes->Count != 1 || node->Nodes[0]->Tag != nullptr) {
            return;
        }

        FileTagData^ tag = safe_cast<FileTagData^>(node->Tag);
        MyHandle handle = tag->fileHandle & kFileHandleMask;

        node->Nodes->Clear();
        if (tag->fileType == FileType::BinArchive) {
            this->PopulateBinaryArchiveNode(node, handle);
        } else if (tag->fileType == FileType::Folder) {
            const MyHandle configBinFile = MetroFileSystem::Get().FindFile("content\\config.bin");
            this->PopulateFolderNode(node, handle, configBinFile);
        }
    }

    void MainForm::PopulateFolderNode(TreeNode^ parentNode, MyHandle folder, const MyHandle configBinFile) {
        const MetroFileSystem& mfs = MetroFileSystem::Get();
        MetroConfigsDatabase* cfgDb = mex::AppSession::Get().GetConfigsDatabase();
        const bool useLazyTypeFilter = !String::IsNullOrEmpty(mActiveLazyTypeFilter) && (mTypeFilteredVisibleFolders != nullptr);
        const CharString lazyTypeLower = useLazyTypeFilter ? ToLowerExplorerAscii(NetToCharStr(mActiveLazyTypeFilter)) : CharString();

        MyArray<VfsChildItem> items;
        for (MyHandle child = mfs.GetFirstChild(folder); child != kInvalidHandle; child = mfs.GetNextChild(child)) {
            const bool isDir = mfs.IsFolder(child);
            const CharString childName = mfs.GetName(child);
            if (useLazyTypeFilter) {
                if (isDir) {
                    if (mTypeFilteredVisibleFolders->find(child) == mTypeFilteredVisibleFolders->end()) {
                        continue;
                    }
                } else {
                    if (!FileMatchesExplorerTypeFilter(childName, lazyTypeLower)) {
                        continue;
                    }
                }
            }
            VfsChildItem item;
            item.handle = child;
            item.isFolder = isDir;
            item.name = childName;
            items.push_back(std::move(item));
        }

        std::sort(items.begin(), items.end(), VfsChildLess());

        for (const VfsChildItem& item : items) {
            if (item.isFolder) {
                TreeNode^ dirNode = parentNode->Nodes->Add(ToNetString(item.name));
                dirNode->Tag = gcnew FileTagData(FileType::Folder, item.handle, kInvalidValue);
                UpdateNodeIcon(dirNode);
                if (mfs.GetFirstChild(item.handle) != kInvalidHandle) {
                    dirNode->Nodes->Add(L"__LAZY__");
                }
            } else if (!useLazyTypeFilter && item.handle == configBinFile && cfgDb != nullptr) {
                TreeNode^ binNode = parentNode->Nodes->Add(ToNetString(item.name));
                binNode->Tag = gcnew FileTagData(FileType::BinArchive, item.handle, kInvalidValue);
                UpdateNodeIcon(binNode);
                if (cfgDb->GetNumFiles() > 0) {
                    binNode->Nodes->Add(L"__LAZY__");
                }
            } else {
                const FileType fileType = mex::AppSession::DetectAssetType(item.handle);
                TreeNode^ fileNode = parentNode->Nodes->Add(ToNetString(item.name));
                fileNode->Tag = gcnew FileTagData(fileType, item.handle, kInvalidValue);
                UpdateNodeIcon(fileNode);
            }
        }
    }

    bool MainForm::RevealPathInCurrentTree(String^ vfsPath) {
        if (String::IsNullOrWhiteSpace(vfsPath) || this->filterableTreeView == nullptr ||
            this->filterableTreeView->TreeView == nullptr || this->filterableTreeView->TreeView->Nodes->Count == 0) {
            return false;
        }
        array<wchar_t>^ seps = gcnew array<wchar_t>(2) { L'\\', L'/' };
        array<String^>^ parts = vfsPath->Split(seps, StringSplitOptions::RemoveEmptyEntries);
        if (parts->Length == 0) {
            return false;
        }

        TreeView^ tv = this->filterableTreeView->TreeView;
        TreeNode^ cur = tv->Nodes[0];
        TreeNode^ found = nullptr;

        tv->BeginUpdate();
        const bool prevSuppress = mSuppressTreeAfterSelect;
        mSuppressTreeAfterSelect = true;
        try {
            cur->Expand();
            for (int i = 0; i < parts->Length; ++i) {
                this->EnsureNodePopulated(cur);
                TreeNode^ next = FindDirectChildNode(cur, parts[i]);
                if (next == nullptr) {
                    found = nullptr;
                    break;
                }
                if (i < parts->Length - 1) {
                    this->EnsureNodePopulated(next);
                    UpdateNodeIcon(next, eNodeEventType::Open);
                    next->Expand();
                }
                cur = next;
                found = next;
            }
            if (found != nullptr) {
                tv->SelectedNode = found;
                found->EnsureVisible();
            }
        } finally {
            mSuppressTreeAfterSelect = prevSuppress;
            tv->EndUpdate();
        }
        return (found != nullptr);
    }

    String^ MainForm::GetSelectedTreeNodeFullPath() {
        if (this->filterableTreeView && this->filterableTreeView->TreeView &&
            this->filterableTreeView->TreeView->SelectedNode != nullptr) {
            return this->filterableTreeView->TreeView->SelectedNode->FullPath;
        }
        return String::Empty;
    }

    String^ MainForm::GetExplorerMeshFoldersSummary() {
        if (!this->filterableTreeView || !this->filterableTreeView->TreeView ||
            this->filterableTreeView->TreeView->Nodes->Count == 0) {
            return String::Empty;
        }
        TreeNode^ root = this->filterableTreeView->TreeView->Nodes[0];
        this->EnsureNodePopulated(root);
        TreeNode^ contentNode = FindDirectChildNode(root, L"content");
        if (!contentNode) return String::Empty;
        this->EnsureNodePopulated(contentNode);
        TreeNode^ meshesNode = FindDirectChildNode(contentNode, L"meshes");
        if (!meshesNode) return String::Empty;
        this->EnsureNodePopulated(meshesNode);
        System::Text::StringBuilder^ sb = gcnew System::Text::StringBuilder();
        for (int i = 0; i < meshesNode->Nodes->Count; ++i) {
            if (sb->Length > 0) sb->Append(L',');
            sb->Append(meshesNode->Nodes[i]->Text);
        }
        return sb->ToString();
    }

    void MainForm::PopulateBinaryArchiveNode(TreeNode^ archiveNode, MyHandle file) {
        MetroConfigsDatabase* cfgDb = mex::AppSession::Get().GetConfigsDatabase();
        if (!cfgDb) return;

        for (size_t idx = 0, numFiles = cfgDb->GetNumFiles(); idx < numFiles; ++idx) {
            const MetroConfigsDatabase::ConfigInfo& ci = cfgDb->GetFileByIdx(idx);
            const bool isNameDecrypted = !ci.nameStr.empty();

            String^ fileName = (isNameDecrypted ?
                ToNetString(ci.nameStr) :
                String::Format(L"unknCRC32_0x{0:X}.bin", ci.nameCRC));

            TreeNode^ lastNode = archiveNode;
            if (isNameDecrypted) {
                array<String^>^ pathArray = fileName->Split('\\');
                fileName = pathArray[pathArray->Length - 1];

                String^ curPath = pathArray[0];
                for (int i = 0; i < (pathArray->Length - 1); ++i) {
                    array<TreeNode^>^ folderNodes = lastNode->Nodes->Find(curPath, false);
                    if (folderNodes->Length == 0) {
                        String^ folderName = pathArray[i];
                        lastNode = lastNode->Nodes->Add(folderName);
                        lastNode->Tag = gcnew FileTagData(FileType::FolderBin, file, 0);
                        lastNode->Name = curPath;
                        UpdateNodeIcon(lastNode);
                    } else {
                        lastNode = folderNodes[0];
                    }
                    curPath += L"\\" + pathArray[i + 1];
                }
            }

            TreeNode^ chunkNode = lastNode->Nodes->Add(fileName);
            chunkNode->Tag = gcnew FileTagData(FileType::Bin, file, idx);
            UpdateNodeIcon(chunkNode);
        }
    }

    void MainForm::ApplyVfsFilter(String^ query) {
        const MetroFileSystem& mfs = MetroFileSystem::Get();
        if (mfs.Empty()) {
            return;
        }

        String^ typeFilter = this->filterableTreeView ? this->filterableTreeView->ActiveTypeFilter : String::Empty;
        const bool hasQuery = !String::IsNullOrWhiteSpace(query);
        const bool hasType = !String::IsNullOrWhiteSpace(typeFilter);

        // Case 1: Unfiltered "All" view (no query, no type chip)
        if (!hasQuery && !hasType) {
            if (mFilteredFiles) mFilteredFiles->clear();
            if (mTypeFilteredVisibleFolders) mTypeFilteredVisibleFolders->clear();
            mActiveLazyTypeFilter = String::Empty;
            if (mBtnExplorerExportFiltered) mBtnExplorerExportFiltered->Visible = false;
            if (this->filterableTreeView) this->filterableTreeView->SetMatchCount(0, 0, false);
            if (this->mOriginalRootNode != nullptr) {
                this->filterableTreeView->TreeView->BeginUpdate();
                this->filterableTreeView->TreeView->Nodes->Clear();
                this->filterableTreeView->TreeView->Nodes->Add(this->mOriginalRootNode);
                this->mOriginalRootNode->Expand();
                this->filterableTreeView->TreeView->EndUpdate();
            } else {
                this->UpdateFilesList();
            }
            // Jump directly to and expand the folder path of the currently selected file!
            if (mSelectedFileHandle != kInvalidHandle && !String::IsNullOrEmpty(mSelectedFilePath)) {
                this->RevealPathInCurrentTree(mSelectedFilePath);
            }
            return;
        }

        // Case 2: Type chip active (3D / Tex / Snd / Loc) with empty search text ->
        // Build a COMPLETE lazy filtered folder tree (no 1500-item truncation, so dynamic, softbodies, static, static34 ALL appear!)
        if (!hasQuery && hasType) {
            System::Windows::Forms::Cursor::Current = Cursors::WaitCursor;
            mActiveLazyTypeFilter = typeFilter;
            if (mTypeFilteredVisibleFolders) mTypeFilteredVisibleFolders->clear();
            if (mFilteredFiles) mFilteredFiles->clear();

            const CharString typeLower = ToLowerExplorerAscii(NetToCharStr(typeFilter));
            const MyHandle rootDir = mfs.GetRootFolder();
            const size_t totalMatched = (mTypeFilteredVisibleFolders != nullptr)
                ? BuildVisibleFoldersForTypeFilter(mfs, rootDir, typeLower, *mTypeFilteredVisibleFolders, mFilteredFiles)
                : 0;

            if (this->filterableTreeView) {
                this->filterableTreeView->SetMatchCount(scast<int>(totalMatched), scast<int>(totalMatched), true);
            }
            this->UpdateExplorerExportFilteredButtonUi();

            String^ chipTag = L"3D";
            if (typeLower == "type:texture") chipTag = MetroEXControls::UiStrings::T(L"Textures", L"Текстуры");
            else if (typeLower == ".vba")    chipTag = MetroEXControls::UiStrings::T(L"Sounds", L"Звуки");
            else if (typeLower == ".lng")    chipTag = MetroEXControls::UiStrings::T(L"Localization", L"Локализация");

            String^ baseRootName = mfs.IsSingleVFX() ? ToNetString(mfs.GetVFXName(0)) : L"FileSystem";
            String^ filteredRootTitle = String::Format(L"{0} [{1}] ({2:N0})", baseRootName, chipTag, totalMatched);

            this->filterableTreeView->TreeView->BeginUpdate();
            this->filterableTreeView->TreeView->Nodes->Clear();

            const MyHandle configBinFile = mfs.FindFile("content\\config.bin");
            TreeNode^ rootNode = this->filterableTreeView->TreeView->Nodes->Add(filteredRootTitle);
            rootNode->Tag = gcnew FileTagData(FileType::Folder, rootDir, kInvalidValue);
            UpdateNodeIcon(rootNode, eNodeEventType::Open);
            this->PopulateFolderNode(rootNode, rootDir, configBinFile);
            rootNode->Expand();

            // Auto-expand single-child top folders (e.g. content -> meshes) so dynamic/softbodies/static/static34 are immediately visible
            TreeNode^ cur = rootNode;
            int depth = 0;
            while (cur->Nodes->Count == 1 && depth < 3) {
                TreeNode^ onlyChild = cur->Nodes[0];
                FileTagData^ ctag = dynamic_cast<FileTagData^>(onlyChild->Tag);
                if (ctag == nullptr || ctag->fileType != FileType::Folder) break;
                this->EnsureNodePopulated(onlyChild);
                UpdateNodeIcon(onlyChild, eNodeEventType::Open);
                onlyChild->Expand();
                cur = onlyChild;
                ++depth;
            }
            // If under content there is a "meshes" folder when 3D filter is active, expand meshes right away too!
            if (typeLower == ".model" || typeLower == "type:model") {
                TreeNode^ contentNode = FindDirectChildNode(rootNode, L"content");
                if (contentNode != nullptr) {
                    this->EnsureNodePopulated(contentNode);
                    UpdateNodeIcon(contentNode, eNodeEventType::Open);
                    contentNode->Expand();
                    TreeNode^ meshesNode = FindDirectChildNode(contentNode, L"meshes");
                    if (meshesNode != nullptr) {
                        this->EnsureNodePopulated(meshesNode);
                        UpdateNodeIcon(meshesNode, eNodeEventType::Open);
                        meshesNode->Expand();
                    }
                }
            }
            this->filterableTreeView->TreeView->EndUpdate();

            // If user just cleared search text after picking a file in this category, jump directly to its folder & select it!
            if (mSelectedFileHandle != kInvalidHandle && !String::IsNullOrEmpty(mSelectedFilePath)) {
                this->RevealPathInCurrentTree(mSelectedFilePath);
            }

            this->statusLabel1->Text = filteredRootTitle;
            System::Windows::Forms::Cursor::Current = Cursors::Arrow;
            return;
        }

        // Case 3: Active text search query (optionally combined with type chip)
        if (mTypeFilteredVisibleFolders) mTypeFilteredVisibleFolders->clear();
        mActiveLazyTypeFilter = String::Empty;
        System::Windows::Forms::Cursor::Current = Cursors::WaitCursor;
        const size_t kMaxDisplayed = 2500;
        size_t totalMatched = 0;
        MyArray<mex::DirEntryInfo> matches = mex::AppSession::Get().SearchFiles(
            NetToCharStr(query), NetToCharStr(typeFilter), kMaxDisplayed, &totalMatched);

        if (this->filterableTreeView) {
            this->filterableTreeView->SetMatchCount(scast<int>(matches.size()), scast<int>(totalMatched), true);
        }

        if (mFilteredFiles) {
            mFilteredFiles->clear();
            mFilteredFiles->reserve(matches.size());
            for (const mex::DirEntryInfo& m : matches) {
                if (!m.isFolder) mFilteredFiles->push_back(m.handle);
            }
        }
        this->UpdateExplorerExportFilteredButtonUi();

        this->filterableTreeView->TreeView->BeginUpdate();
        this->filterableTreeView->TreeView->Nodes->Clear();

        String^ rootTitle = (totalMatched > matches.size())
            ? String::Format(
                MetroEXControls::UiStrings::T(L"Search Results ({0} of {1} matches)", L"Результаты поиска ({0} из {1})"),
                matches.size(), totalMatched)
            : String::Format(
                MetroEXControls::UiStrings::T(L"Search Results ({0} matches)", L"Результаты поиска ({0})"),
                matches.size());
        TreeNode^ resultsRoot = this->filterableTreeView->TreeView->Nodes->Add(rootTitle);
        resultsRoot->Tag = gcnew FileTagData(FileType::Folder, mfs.GetRootFolder(), kInvalidValue);
        UpdateNodeIcon(resultsRoot, eNodeEventType::Open);

        auto folderMap = gcnew System::Collections::Generic::Dictionary<String^, TreeNode^>(System::StringComparer::OrdinalIgnoreCase);
        for (const mex::DirEntryInfo& m : matches) {
            String^ fullPath = ToNetString(m.fullPath);
            array<String^>^ parts = fullPath->Split(L'\\');
            TreeNode^ parent = resultsRoot;
            String^ accPath = String::Empty;
            for (int i = 0; i < parts->Length - 1; ++i) {
                accPath = (i == 0) ? parts[i] : (accPath + L"\\" + parts[i]);
                TreeNode^ dirNode = nullptr;
                if (!folderMap->TryGetValue(accPath, dirNode)) {
                    MyHandle folderHandle = mex::AppSession::Get().ResolvePath(NetToCharStr(accPath));
                    dirNode = parent->Nodes->Add(parts[i]);
                    dirNode->Tag = gcnew FileTagData(FileType::Folder, folderHandle, kInvalidValue);
                    UpdateNodeIcon(dirNode, eNodeEventType::Open);
                    folderMap->Add(accPath, dirNode);
                }
                parent = dirNode;
            }

            TreeNode^ leaf = parent->Nodes->Add(ToNetString(m.name));
            leaf->Tag = gcnew FileTagData(m.type, m.handle, kInvalidValue);
            UpdateNodeIcon(leaf);
        }

        if (folderMap->Count <= 20) {
            resultsRoot->ExpandAll();
        } else {
            // Large result set (e.g. ".model"): keep nested subfolders neatly folded; auto-open only single-child top chain
            for each (TreeNode^ dn in folderMap->Values) {
                UpdateNodeIcon(dn, eNodeEventType::Close);
            }
            TreeNode^ cur = resultsRoot;
            cur->Expand();
            int depth = 0;
            while (cur->Nodes->Count == 1 && depth < 3) {
                cur = cur->Nodes[0];
                cur->Expand();
                ++depth;
            }
        }
        this->filterableTreeView->TreeView->EndUpdate();
        this->statusLabel1->Text = rootTitle;
        System::Windows::Forms::Cursor::Current = Cursors::Arrow;
    }

    void MainForm::DetectFileAndShow(MyHandle file) {
        if (MetroFileSystem::Get().IsFolder(file)) return;

        const FileType fileType = mex::AppSession::DetectAssetType(file);
        switch (fileType) {
            case FileType::Texture:      this->ShowTexture(file); break;
            case FileType::Model:        this->ShowModel(file); break;
            case FileType::Sound:        this->ShowSound(file); break;
            case FileType::Localization: this->ShowLocalization(file); break;
            default:                     this->ShowTextOrBinary(file); break;
        }
    }

    static String^ TextureTypeToString(uint32_t t) {
        switch (scast<MetroTextureInfo::TextureType>(t)) {
            case MetroTextureInfo::TextureType::Diffuse:          return L"Diffuse / Albedo";
            case MetroTextureInfo::TextureType::Detail_diffuse:   return L"Detail Diffuse";
            case MetroTextureInfo::TextureType::Cubemap:          return L"Cubemap";
            case MetroTextureInfo::TextureType::Cubemap_hdr:      return L"HDR Cubemap";
            case MetroTextureInfo::TextureType::Terrain:          return L"Terrain";
            case MetroTextureInfo::TextureType::Bumpmap:          return L"Bump / Spec / Height";
            case MetroTextureInfo::TextureType::Diffuse_va:       return L"Diffuse VA";
            case MetroTextureInfo::TextureType::Normalmap:        return L"Normal Map";
            case MetroTextureInfo::TextureType::Normalmap_alpha:  return L"Normal Map + Alpha";
            case MetroTextureInfo::TextureType::Normalmap_detail: return L"Detail Normal";
            default:                                              return String::Format(L"Type {0}", t);
        }
    }

    static String^ ResolveExistingTextureVfsPath(const CharString& candidateOrRel) {
        if (candidateOrRel.empty()) return String::Empty;
        const MetroFileSystem& mfs = MetroFileSystem::Get();
        if (mfs.FindFile(candidateOrRel) != kInvalidHandle) {
            return ToNetString(candidateOrRel);
        }
        CharString base = candidateOrRel;
        if (base.find("content\\textures\\") != 0) {
            base = "content\\textures\\" + base;
        }
        static const char* kExts[] = { ".2048c", ".2048", ".1024c", ".1024", ".512c", ".512", ".dds" };
        for (const char* ext : kExts) {
            CharString p = base + ext;
            if (mfs.FindFile(p) != kInvalidHandle) {
                return ToNetString(p);
            }
        }
        return String::Empty;
    }

    void MainForm::ShowTexture(MyHandle file) {
        auto t0 = std::chrono::steady_clock::now();
        MemStream stream = MetroFileSystem::Get().OpenFileStream(file);
        if (stream) {
            MetroTexture texture;
            if (texture.LoadFromData(stream, file)) {
                mImgSurfAlbedoPath = String::Empty;
                mImgSurfBumpPath   = String::Empty;
                mImgSurfDetailPath = String::Empty;

                // Resolve TextureDB metadata and Surface Set links (Albedo / Bump / Detail)
                const MetroFileSystem& mfs = MetroFileSystem::Get();
                CharString fullPath = mfs.GetFullPath(file);
                CharString relName;
                const CharString kTexPrefix = "content\\textures\\";
                if (fullPath.size() > kTexPrefix.size() && fullPath.find(kTexPrefix) == 0) {
                    relName = fullPath.substr(kTexPrefix.size());
                    const size_t dot = relName.find_last_of('.');
                    if (dot != CharString::npos) relName = relName.substr(0, dot);
                }

                const MetroTextureInfo* mti = relName.empty() ? nullptr : MetroTexturesDatabase::Get().GetInfoByName(relName);
                MetroSurfaceDescription surf = MetroTexturesDatabase::Get().GetSurfaceSet(file);
                // If user selected a _bump / _nm / _det texture, resolve the parent albedo's surface set so Albedo <-> Bump <-> Detail stay linked!
                if (StrEndsWith(relName, "_bump") && relName.size() > 5) {
                    CharString parentRel = relName.substr(0, relName.size() - 5);
                    MetroSurfaceDescription parentSurf = MetroTexturesDatabase::Get().GetSurfaceSet(parentRel);
                    if (!parentSurf.albedoPath.empty()) {
                        surf = parentSurf;
                    }
                } else if (StrEndsWith(relName, "_nm") && relName.size() > 3) {
                    CharString parentRel = relName.substr(0, relName.size() - 3);
                    MetroSurfaceDescription parentSurf = MetroTexturesDatabase::Get().GetSurfaceSet(parentRel);
                    if (!parentSurf.albedoPath.empty()) {
                        surf = parentSurf;
                    }
                }

                mImgSurfAlbedoPath = ResolveExistingTextureVfsPath(surf.albedoPath);
                mImgSurfBumpPath   = ResolveExistingTextureVfsPath(!surf.bumpPath.empty() ? surf.bumpPath : (!surf.normalmapPath.empty() ? surf.normalmapPath : (mti ? mti->bump_name : "")));
                mImgSurfDetailPath = ResolveExistingTextureVfsPath(!surf.detailPath.empty() ? surf.detailPath : (mti ? mti->det_name : ""));
                if (String::IsNullOrEmpty(mImgSurfAlbedoPath) && mti && mti->type == scast<uint32_t>(MetroTextureInfo::TextureType::Diffuse)) {
                    mImgSurfAlbedoPath = ToNetString(fullPath);
                }

                if (texture.IsCubemap()) {
                    this->SwitchViewPanel(PanelType::Model);
                    mRenderPanel->SetCubemap(&texture);
                } else {
                    this->SwitchViewPanel(PanelType::Texture);
                    mImagePanel->SetTexture(&texture);
                    this->PopulateImageMips(scast<int>(texture.GetNumMips()), scast<int>(texture.GetWidth()), scast<int>(texture.GetHeight()));
                    this->UpdateImageHud();
                }

                this->SwitchInfoPanel(PanelType::Texture);

                mImageInfoPanel->ImgPropCompressionText = TexturePixelFormatToLabel(texture);
                mImageInfoPanel->ImgPropWidthText = texture.GetWidth().ToString();
                mImageInfoPanel->ImgPropHeightText = texture.GetHeight().ToString();
                mImageInfoPanel->ImgPropsMipsText = texture.GetNumMips().ToString();
                mImageInfoPanel->ImgPropTexTypeText = mti ? TextureTypeToString(mti->type) : (texture.IsCubemap() ? L"Cubemap" : L"-");
                mImageInfoPanel->ImgPropStreamableText = mti ? (mti->streamable ? L"Yes" : L"No") : L"-";
                mImageInfoPanel->ImgPropBumpText = (mti && !mti->bump_name.empty()) ? ToNetString(mti->bump_name) : L"-";
                mImageInfoPanel->ImgPropDetailText = (mti && !mti->det_name.empty()) ? ToNetString(mti->det_name) : L"-";
            }
        }
        auto t1 = std::chrono::steady_clock::now();
        mex::TelemetryLog::Get().RecordTextureLoadMs(std::chrono::duration<double, std::milli>(t1 - t0).count());
    }

    void MainForm::ShowModel(MyHandle file) {
        auto t0 = std::chrono::steady_clock::now();
        this->StopFaceFXAudio();
        this->SwitchViewPanel(PanelType::Model);
        this->SwitchInfoPanel(PanelType::Model);

        MemStream stream = MetroFileSystem::Get().OpenFileStream(file);
        if (stream) {
            MetroModel* mdl = new MetroModel();
            if (mdl->LoadFromData(stream, file)) {
                auto tLoaded = std::chrono::steady_clock::now();
                mAttachedWasAutoHud = false;
                mRenderPanel->SetModel(nullptr);

                this->SetViewportModelWarning(String::Empty);
                mRenderPanel->SetModel(mdl);
                auto tRender = std::chrono::steady_clock::now();
                mModelInfoPanel->SetAvailableLods(mRenderPanel->GetAvailableLodIds(), 0);
                mRenderPanel->SetEnableAnomalyFx(mEnableHudGadgetProps);
                this->AttachDefaultSubModelsForWeapon(mSelectedFilePath, mdl, true);
                this->SyncHudHandsGadgetSubAttachments();
                auto tAttach = std::chrono::steady_clock::now();
                this->UpdateViewportModelInfoBanner();
                this->UpdateViewportHud();
                {
                    char buf[256] = {};
                    std::snprintf(buf, sizeof(buf), "%s (meshes=%zu bones=%zu motions=%zu)",
                                  NetToCharStr(mSelectedFilePath).c_str(),
                                  mdl->GetNumMeshes(),
                                  (mdl->IsAnimated() && mdl->GetSkeleton()) ? mdl->GetSkeleton()->GetNumBones() : 0,
                                  mdl->GetNumMotions());
                    mex::TelemetryLog::Get().PushUiAction("SelectModel", buf);
                }

                mModelInfoPanel->ClearMotionsList();
                mSelectedBonePeakStepM = 0.0f;
                auto tMotions = tAttach;
                auto tBones = tAttach;
                auto tFaceFx = tAttach;
                if (mdl->IsAnimated() && mdl->GetSkeleton()) {
                    const MetroSkeleton* skel = mdl->GetSkeleton();
                    const size_t numMotions = mdl->GetNumMotions();
                    const bool overlayOn = MetroFileSystem::Get().IsPatchOverlayEnabled();
                    const bool hasSubsts = !mdl->GetMotionSubsts().empty();
                    const int nInt = scast<int>(numMotions);
                    array<String^>^ namesArr = gcnew array<String^>(nInt);
                    array<int>^ catsArr = gcnew array<int>(nInt);
                    array<String^>^ substsArr = hasSubsts ? gcnew array<String^>(nInt) : nullptr;
                    array<int>^ gensArr = gcnew array<int>(nInt);
                    array<bool>^ patchFlags = gcnew array<bool>(nInt);
                    array<bool>^ deltaFlags = gcnew array<bool>(nInt);
                    for (size_t i = 0; i < numMotions; ++i) {
                        const int ii = scast<int>(i);
                        const CharString motionName = mdl->GetMotionName(i);
                        namesArr[ii] = ToNetString(motionName);
                        catsArr[ii] = scast<int>(mdl->GetMotionCategory(i));
                        if (hasSubsts) {
                            const CharString substTarget = mdl->ResolveMotionSubst(motionName);
                            if (!substTarget.empty()) {
                                substsArr[ii] = ToNetString(substTarget);
                            }
                        }
                        gensArr[ii] = scast<int>(mdl->GetMotionGeneration(i));
                        patchFlags[ii] = mdl->IsMotionPatched(i);
                        deltaFlags[ii] = mdl->IsMotionDelta(i);
                    }
                    mModelInfoPanel->SetMotionsBatch(namesArr, catsArr, substsArr, gensArr, patchFlags, overlayOn, deltaFlags);
                    this->ResetModelMotionSelectionFromProfile(mdl);
                    this->UpdateLegacyMotionBannerUi();
                    this->UpdatePatchOverlayMenuUi();
                    tMotions = std::chrono::steady_clock::now();

                    const size_t numParts = skel->GetNumPartitions();
                    array<String^>^ partNames = gcnew array<String^>(scast<int>(numParts));
                    for (size_t pi = 0; pi < numParts; ++pi) {
                        partNames[scast<int>(pi)] = ToNetString(skel->GetPartition(pi).name);
                    }
                    mModelInfoPanel->SetPartitions(partNames);
                    mModelInfoPanel->SetPartitionSelection(mRenderPanel->GetPartitionMode(), mRenderPanel->GetExplicitPartitionIndex());

                    this->PopulateBonesListUi();
                    mModelInfoPanel->SetBoneTimelineSeries(nullptr);
                    mModelInfoPanel->SetSectionMask(mRenderPanel->GetBoneSectionMask());
                    mModelInfoPanel->SetShowBoneNames(mRenderPanel->GetShowBoneNames());
                    mModelInfoPanel->SetEvalDrivenBones(mRenderPanel->GetEvalDrivenBones());
                    tBones = std::chrono::steady_clock::now();

                    // Auto-discover & load default FaceFX actor for this skeleton
                    mRenderPanel->LoadFaceFXActor(String::Empty);
                    this->RefreshFaceFXUi();
                    tFaceFx = std::chrono::steady_clock::now();

                    mModelInfoPanel->MdlPropTypeText = MetroEXControls::UiStrings::T(L"Animated", L"Анимац.");
                    mModelInfoPanel->MdlPropJointsText = skel->GetNumBones().ToString();
                    mModelInfoPanel->MdlPropNumAnimsText = numMotions.ToString();
                    const bool autoSwitchTex = MEXSettings::Get().ui.autoSwitchObjectsToTextures;
                    String^ pathLo = mSelectedFilePath ? mSelectedFilePath->ToLowerInvariant()->Replace(L'/', L'\\') : String::Empty;
                    const bool isObjectsCategory = pathLo->Contains(L"\\objects\\");
                    if (autoSwitchTex) {
                        if (isObjectsCategory || (numMotions == 0 && String::Equals(mModelInfoPanel->ActiveInspectorTab, L"motions", StringComparison::OrdinalIgnoreCase))) {
                            if (!String::Equals(mModelInfoPanel->ActiveInspectorTab, L"textures", StringComparison::OrdinalIgnoreCase)) {
                                mModelInfoPanel->SetActiveTab(L"textures");
                            }
                            mAutoSwitchedToTexturesTab = true;
                        } else if (mAutoSwitchedToTexturesTab && numMotions > 0 &&
                                   String::Equals(mModelInfoPanel->ActiveInspectorTab, L"textures", StringComparison::OrdinalIgnoreCase)) {
                            mModelInfoPanel->SetActiveTab(L"motions");
                            mAutoSwitchedToTexturesTab = false;
                        }
                    } else {
                        mAutoSwitchedToTexturesTab = false;
                    }
                } else {
                    mModelInfoPanel->SetPartitions(nullptr);
                    mModelInfoPanel->SetBonesList(nullptr);
                    mModelInfoPanel->SetBoneTimelineSeries(nullptr);
                    this->RefreshFaceFXUi();

                    mModelInfoPanel->MdlPropTypeText = MetroEXControls::UiStrings::T(L"Static", L"Статика");
                    mModelInfoPanel->MdlPropJointsText = L"0";
                    mModelInfoPanel->MdlPropNumAnimsText = L"0";
                    const bool autoSwitchTex = MEXSettings::Get().ui.autoSwitchObjectsToTextures;
                    String^ pathLo = mSelectedFilePath ? mSelectedFilePath->ToLowerInvariant()->Replace(L'/', L'\\') : String::Empty;
                    const bool isObjectsCategory = pathLo->Contains(L"\\objects\\");
                    if (autoSwitchTex && (isObjectsCategory || String::Equals(mModelInfoPanel->ActiveInspectorTab, L"motions", StringComparison::OrdinalIgnoreCase))) {
                        mModelInfoPanel->SetActiveTab(L"textures");
                        mAutoSwitchedToTexturesTab = true;
                    }
                }
                this->UpdateViewportHud();

                mModelInfoPanel->MdlPropVerticesText = mRenderPanel->GetActiveLodVertexCount().ToString();
                mModelInfoPanel->MdlPropTrianglesText = mRenderPanel->GetActiveLodTriangleCount().ToString();
                mModelInfoPanel->MdlPropPlayStopAnimBtnText = MetroEXControls::UiStrings::T(L"Play", L"Старт");
                this->RefreshGasmaskGlassStateUi();
                this->RefreshModelTexturesPanelUi();
                this->UpdateViewportSceneFooterUi();
                {
                    auto tDone = std::chrono::steady_clock::now();
                    const double dTotal   = std::chrono::duration<double, std::milli>(tDone - t0).count();
                    const double dLoad    = std::chrono::duration<double, std::milli>(tLoaded - t0).count();
                    const double dRender  = std::chrono::duration<double, std::milli>(tRender - tLoaded).count();
                    const double dAttach  = std::chrono::duration<double, std::milli>(tAttach - tRender).count();
                    const double dMotions = std::chrono::duration<double, std::milli>(tMotions - tAttach).count();
                    const double dBones   = std::chrono::duration<double, std::milli>(tBones - tMotions).count();
                    const double dFaceFx  = std::chrono::duration<double, std::milli>(tFaceFx - tBones).count();
                    const double dTex     = std::chrono::duration<double, std::milli>(tDone - tFaceFx).count();
                    char tbuf[256] = {};
                    std::snprintf(tbuf, sizeof(tbuf),
                        "total=%.1fms (load=%.1f render=%.1f attach=%.1f motionsUi=%.1f bones=%.1f facefx=%.1f tex=%.1f)",
                        dTotal, dLoad, dRender, dAttach, dMotions, dBones, dFaceFx, dTex);
                    mex::TelemetryLog::Get().PushUiAction("SelectModelTiming", tbuf);
                }

                if (mDlgModelInfo) {
                    mDlgModelInfo->SetModel(mdl);
                }
            } else {
                mAttachedWasAutoHud = false;
                mRenderPanel->SetModel(nullptr);
                const StringArray& missing = mdl->GetMissingMeshLinks();
                String^ fileName = System::IO::Path::GetFileName(mSelectedFilePath);
                String^ warnText = String::Empty;
                CharString logMsg;
                if (!missing.empty()) {
                    CharString listStr;
                    for (size_t mi = 0; mi < missing.size(); ++mi) {
                        if (mi > 0) listStr += ", ";
                        listStr += fs::path(missing[mi]).filename().string();
                    }
                    logMsg = "Cannot open " + NetToCharStr(mSelectedFilePath) + ": 0 meshes loaded; missing linked .mesh files in VFS: " + listStr;
                    if (!mdl->GetSkeletonPath().empty()) {
                        logMsg += " (skeleton=" + mdl->GetSkeletonPath() + ")";
                    }
                    warnText = String::Format(
                        MetroEXControls::UiStrings::T(
                            L"\u26A0  {0}: cannot render — {1} linked .mesh file(s) missing in this game archive ({2}). Unused/orphaned stub model.",
                            L"\u26A0  {0}: нет геометрии — в архиве игры отсутствуют связанные .mesh файлы ({1} шт.: {2}). Неиспользуемая заглушка разработчиков."),
                        fileName, missing.size(), ToNetString(listStr));
                } else {
                    logMsg = "Cannot open " + NetToCharStr(mSelectedFilePath) + ": model contains no renderable mesh chunks.";
                    warnText = String::Format(
                        MetroEXControls::UiStrings::T(
                            L"\u26A0  {0}: model contains no renderable mesh geometry.",
                            L"\u26A0  {0}: файл модели не содержит отображаемой геометрии."),
                        fileName);
                }
                mex::TelemetryLog::Get().Push(LogLevel::Warning, "core", logMsg);
                mex::TelemetryLog::Get().PushUiAction("ModelLoadFailed", logMsg);
                this->SetViewportModelWarning(warnText);
                this->statusLabel1->Text = warnText;
                if (mModelInfoPanel) {
                    mModelInfoPanel->ClearLodsList();
                    mModelInfoPanel->ClearMotionsList();
                    mModelInfoPanel->SetPartitions(nullptr);
                    mModelInfoPanel->SetBonesList(nullptr);
                    mModelInfoPanel->SetWeaponAttachmentsState(String::Empty, String::Empty, mAutoAttachWeaponMagazines, nullptr);
                    mModelInfoPanel->SetGasmaskGlassState(false, 0);
                    mModelInfoPanel->SetModelTexturesState(0, 0, true, nullptr);
                    mModelInfoPanel->MdlPropTypeText = MetroEXControls::UiStrings::T(L"Empty / Missing .mesh", L"Пустая / нет .mesh");
                    mModelInfoPanel->MdlPropVerticesText = L"0";
                    mModelInfoPanel->MdlPropTrianglesText = L"0";
                    mModelInfoPanel->MdlPropJointsText = (mdl->GetSkeleton() ? mdl->GetSkeleton()->GetNumBones().ToString() : L"0");
                    mModelInfoPanel->MdlPropNumAnimsText = mdl->GetNumMotions().ToString();
                }
                this->UpdateViewportHud();
                MySafeDelete(mdl);
            }
        }
        auto t1 = std::chrono::steady_clock::now();
        mex::TelemetryLog::Get().RecordModelLoadMs(std::chrono::duration<double, std::milli>(t1 - t0).count());
    }

    void MainForm::ShowSound(MyHandle file) {
        this->SwitchViewPanel(PanelType::Sound);
        this->SwitchInfoPanel(PanelType::Sound);

        MemStream stream = MetroFileSystem::Get().OpenFileStream(file);
        if (stream) {
            MetroSound* snd = new MetroSound();
            if (snd->LoadFromData(stream)) {
                mSoundPanel->SetSoundTitle(ToNetString(MetroFileSystem::Get().GetName(file)));
                mSoundPanel->SetSound(snd);
            } else {
                MySafeDelete(snd);
            }
        }
    }

    void MainForm::ShowLocalization(MyHandle file) {
        this->SwitchViewPanel(PanelType::Localization);
        this->SwitchInfoPanel(PanelType::Localization);

        const MetroFileSystem& mfs = MetroFileSystem::Get();
        mCurrentLocFileName = ToNetString(mfs.GetName(file));

        MemStream stream = mfs.OpenFileStream(file);
        if (stream) {
            MetroLocalization loc;
            if (loc.LoadFromData(stream)) {
                mLocalizationPanel->SetLocalizationTable(&loc);
            }
        }
    }

    void MainForm::ShowTextOrBinary(MyHandle file) {
        this->SwitchViewPanel(PanelType::Text);
        this->SwitchInfoPanel(PanelType::Text);

        mSelectedSubFileOffset = kInvalidValue;
        mSelectedSubFileLength = kInvalidValue;
        mSelectedSubFileName = String::Empty;

        const MetroFileSystem& mfs = MetroFileSystem::Get();
        String^ title = ToNetString(mfs.GetFullPath(file));
        MemStream stream = mfs.OpenFileStream(file);
        if (stream) {
            mTextPreviewPanel->SetData(title, stream.GetDataAtCursor(), stream.Remains(), false);
        } else {
            mTextPreviewPanel->SetData(title, nullptr, 0, false);
        }
    }

    void MainForm::ShowConfigSubChunk(MyHandle file, size_t subFileIdx) {
        MetroConfigsDatabase* cfgDb = mex::AppSession::Get().GetConfigsDatabase();
        if (!cfgDb || subFileIdx >= cfgDb->GetNumFiles()) return;

        this->SwitchViewPanel(PanelType::Text);
        this->SwitchInfoPanel(PanelType::Text);

        const MetroConfigsDatabase::ConfigInfo& ci = cfgDb->GetFileByIdx(subFileIdx);
        String^ chunkName = !ci.nameStr.empty()
            ? ToNetString(ci.nameStr)
            : String::Format(L"unknCRC32_0x{0:X}.bin", ci.nameCRC);
        mSelectedSubFileOffset = ci.offset;
        mSelectedSubFileLength = ci.length;
        mSelectedSubFileName = chunkName;

        MemStream stream = cfgDb->GetFileStream(ci.nameStr.empty() ? CharString() : ci.nameStr);
        if (!stream) {
            MemStream rawStream = MetroFileSystem::Get().OpenFileStream(file);
            if (rawStream && ci.offset + ci.length <= rawStream.Length()) {
                rawStream.SetCursor(ci.offset);
                mTextPreviewPanel->SetData(L"config.bin :: " + chunkName, rawStream.GetDataAtCursor(), ci.length, false);
                return;
            }
        }
        if (stream) {
            mTextPreviewPanel->SetData(L"config.bin :: " + chunkName, stream.GetDataAtCursor(), stream.Remains(), false);
        } else {
            mTextPreviewPanel->SetData(L"config.bin :: " + chunkName, nullptr, 0, true);
        }
    }

    void MainForm::mTextPreviewPanel_ExportRequested() {
        if (mSelectedFileHandle == kInvalidHandle) return;
        *mExtractionCtx = mex::ExtractionOptions::FromSettings(MEXSettings::Get());
        mExtractionCtx->file = mSelectedFileHandle;
        mExtractionCtx->type = FileType::Unknown;
        mExtractionCtx->customOffset = mSelectedSubFileOffset;
        mExtractionCtx->customLength = mSelectedSubFileLength;
        mExtractionCtx->customFileName = String::IsNullOrEmpty(mSelectedSubFileName) ? "" : NetToCharStr(mSelectedSubFileName);
        this->ExtractFileInteractive(*mExtractionCtx);
    }

    void MainForm::mSoundPanel_ExportRequested() {
        if (mSelectedFileHandle == kInvalidHandle) return;
        *mExtractionCtx = mex::ExtractionOptions::FromSettings(MEXSettings::Get());
        mExtractionCtx->file = mSelectedFileHandle;
        mExtractionCtx->type = FileType::Sound;
        if (!this->EnsureExtractionOptions()) return;
        this->ExtractSoundInteractive(*mExtractionCtx);
    }

    void MainForm::SwitchViewPanel(PanelType t) {
        if (t != PanelType::Model) {
            this->StopFaceFXAudio();
            if (mRenderPanel) {
                mRenderPanel->ClearBoneFollowFocus();
            }
        }
        mActivePanel = t;
        mWelcomePanel->Visible      = (t == PanelType::Welcome);
        mImageHost->Visible         = (t == PanelType::Texture);
        mViewportHost->Visible      = (t == PanelType::Model);
        mSoundPanel->Visible        = (t == PanelType::Sound);
        mLocalizationPanel->Visible = (t == PanelType::Localization);
        mTextPreviewPanel->Visible  = (t == PanelType::Text);
        if (t == PanelType::Welcome) {
            this->UpdateWelcomeDashboard();
        } else if (t == PanelType::Model) {
            this->UpdateViewportHud();
        } else if (t == PanelType::Texture) {
            this->UpdateImageHud();
        }
    }

    void MainForm::SwitchInfoPanel(PanelType t) {
        mImageInfoPanel->Visible      = (t == PanelType::Texture);
        mModelInfoPanel->Visible      = (t == PanelType::Model);
        mInspectorEmptyLabel->Visible = (t != PanelType::Texture && t != PanelType::Model);
    }

    // Extraction interactive wrappers
    bool MainForm::EnsureExtractionOptions() {
        MEXSettings& s = MEXSettings::Get();
        if (s.extraction.askEveryTime) {
            DlgSettings dlg;
            dlg.Icon = this->Icon;
            if (dlg.ShowDialog(this) == System::Windows::Forms::DialogResult::Cancel) {
                return false;
            }
            this->ApplyStudioSettingsRuntime();
        }

        const MyHandle savedFile = mExtractionCtx->file;
        const FileType savedType = mExtractionCtx->type;
        const size_t savedOffset = mExtractionCtx->customOffset;
        const size_t savedLen = mExtractionCtx->customLength;
        const CharString savedName = mExtractionCtx->customFileName;

        *mExtractionCtx = mex::ExtractionOptions::FromSettings(s);
        mExtractionCtx->file = savedFile;
        mExtractionCtx->type = savedType;
        mExtractionCtx->customOffset = savedOffset;
        mExtractionCtx->customLength = savedLen;
        mExtractionCtx->customFileName = savedName;
        return true;
    }

    bool MainForm::RunExportInTerminal(String^ operationTitle,
                                       String^ routeSubtitle,
                                       const fs::path& openTargetPath,
                                       ExportJobRunnerFn jobRunner) {
        FormBoundsSnapshot snap = CaptureFormBounds(this);
        const bool wasPlaying = (mRenderPanel != nullptr && mRenderPanel->IsPlayingAnim());
        if (wasPlaying) {
            this->SetViewerPlayAnim(false);
        }

        const fs::path logsDir = StringToPath(Application::StartupPath) / "logs";
        bool okOrCancelled = false;
        String^ finalSummary = L"";
        {
            DlgExportProgress dlg(operationTitle, routeSubtitle, openTargetPath, logsDir, std::move(jobRunner));
            dlg.Icon = this->Icon;
            dlg.ShowDialog(this);
            okOrCancelled = (dlg.ExportSucceeded || dlg.ExportCancelled);
            finalSummary = dlg.SummaryText;
        }

        if (wasPlaying && mRenderPanel != nullptr) {
            this->SetViewerPlayAnim(true);
        }
        RestoreFormBoundsIfShrunk(this, snap);
        if (!String::IsNullOrEmpty(finalSummary) && this->statusLabel1 != nullptr) {
            this->statusLabel1->Text = finalSummary;
        }
        return okOrCancelled;
    }

    bool MainForm::ExtractFileInteractive(const FileExtractionCtx& ctx) {
        const CharString& fileName = MetroFileSystem::Get().GetName(ctx.file);
        String^ name = ctx.customFileName.empty() ? ToNetString(fileName) : ToNetString(ctx.customFileName);

        SaveFileDialog sfd;
        sfd.Title = L"Save file...";
        sfd.Filter = L"All files (*.*)|*.*";
        sfd.FileName = name;
        sfd.RestoreDirectory = true;
        sfd.OverwritePrompt = true;

        if (ShowSafeSaveFileDialog(this, %sfd) != System::Windows::Forms::DialogResult::OK) {
            return true;
        }
        const fs::path outPath = StringToPath(sfd.FileName);
        mex::ExtractionOptions localCtx = ctx;
        String^ title = MetroEXControls::UiStrings::T(L"EXPORT FILE · RAW", L"ЭКСПОРТ ФАЙЛА · БЕЗ КОНВЕРТАЦИИ");
        String^ route = name + L"  ->  " + PathToString(outPath);
        return this->RunExportInTerminal(title, route, outPath, MakeRawFileExportJob(localCtx, outPath));
    }

    bool MainForm::ExtractTextureInteractive(const FileExtractionCtx& ctx) {
        String^ title = ctx.txSaveAsDds ? L"Save DDS texture..." : (ctx.txSaveAsTga ? L"Save TGA texture..." : L"Save PNG texture...");
        String^ filter = ctx.txSaveAsDds ? L"DirectDraw Surface (*.dds)|*.dds" : (ctx.txSaveAsTga ? L"Targa images (*.tga)|*.tga" : L"PNG images (*.png)|*.png");
        CharString nameWithExt = mex::ExtractionService::MakeFileOutputName(ctx.file, ctx);

        SaveFileDialog sfd;
        sfd.Title = title;
        sfd.Filter = filter;
        sfd.FileName = ToNetString(nameWithExt);
        sfd.RestoreDirectory = true;
        sfd.OverwritePrompt = true;

        if (ShowSafeSaveFileDialog(this, %sfd) != System::Windows::Forms::DialogResult::OK) {
            return true;
        }
        const fs::path outPath = StringToPath(sfd.FileName);
        mex::ExtractionOptions localCtx = ctx;
        String^ fmtTag = ctx.txSaveAsDds ? (ctx.txUseBC3 ? L"DDS (BC3)" : L"DDS") : (ctx.txSaveAsTga ? L"TGA" : L"PNG");
        String^ opTitle = MetroEXControls::UiStrings::T(L"EXPORT TEXTURE · ", L"ЭКСПОРТ ТЕКСТУРЫ · ") + fmtTag;
        String^ route = ToNetString(MetroFileSystem::Get().GetName(ctx.file)) + L"  ->  " + PathToString(outPath);
        return this->RunExportInTerminal(opTitle, route, outPath, MakeTextureExportJob(localCtx, outPath));
    }

    bool MainForm::ExtractSurfaceSetInteractive(const FileExtractionCtx& ctx, const MetroSurfaceDescription& surface) {
        fs::path folderPath = ChooseFolderSafe(this, "Choose output directory...");
        if (folderPath.empty()) return true;

        mex::ExtractionOptions localCtx = ctx;
        MetroSurfaceDescription surfCopy = surface;
        String^ srcName = ToNetString(MetroFileSystem::Get().GetName(ctx.file));
        String^ opTitle = MetroEXControls::UiStrings::T(L"EXPORT SURFACE SET", L"ЭКСПОРТ НАБОРА ПОВЕРХНОСТИ");
        String^ route = srcName + L"  ->  " + PathToString(folderPath);
        return this->RunExportInTerminal(opTitle, route, folderPath, MakeSurfaceSetExportJob(localCtx, surfCopy, folderPath));
    }

    bool MainForm::ExtractModelInteractive(const FileExtractionCtx& ctx) {
        mex::ExtractionOptions localCtx = ctx;
        const bool isOpenModel = (mRenderPanel != nullptr && mRenderPanel->GetModel() != nullptr &&
                                  mSelectedFileHandle == localCtx.file);
        if (isOpenModel) {
            this->PopulateViewportAttachmentSnapshot(localCtx);
        }
        if (!localCtx.mdlSaveAsObj && localCtx.mdlSaveWithAnims && isOpenModel) {
            MetroModel* mdl = mRenderPanel->GetModel();
            if (mdl && mdl->IsAnimated() && mdl->GetNumMotions() > 0) {
                if (localCtx.animInheritViewportLayers) {
                    mRenderPanel->BuildAnimLayerExportConfig(localCtx.animLayers);
                    // Multi-clip model export does not bake a single FaceFX speech onto every body clip
                    localCtx.animLayers.enableFaceFX = false;
                    localCtx.animLayers.sampleFps = 30.0;
                }
                localCtx.activeViewportMotionIdx = (mModelInfoPanel && mModelInfoPanel->SelectedMotionIdx >= 0)
                    ? scast<size_t>(mModelInfoPanel->SelectedMotionIdx) : kInvalidValue;
                if (mModelInfoPanel) {
                    array<int>^ flt = mModelInfoPanel->GetFilteredMotionIndices();
                    if (flt) {
                        for each (int mi in flt) {
                            if (mi >= 0) localCtx.inspectorFilteredMotionIndices.push_back(scast<size_t>(mi));
                        }
                    }
                }
                // Check whether user already selected specific clips for this model
                MyArray<size_t> modelSel;
                this->GetModelMotionSelectionIndices(modelSel);
                if (localCtx.animSelectionPolicy == mex::AnimSelectionPolicy::SkeletonProfile && !modelSel.empty()) {
                    localCtx.explicitMotionIndices = modelSel;
                }
                // Prompt DlgMotionSelector when AskEveryTime, OR when SkeletonProfile has no saved profile and > threshold clips
                const mex::SkeletonMotionProfile* savedProf = MEXSettings::Get().FindSkeletonMotionProfile(mdl->GetSkeletonPath());
                const bool needPrompt =
                    (localCtx.animSelectionPolicy == mex::AnimSelectionPolicy::AskEveryTime) ||
                    (localCtx.animSelectionPolicy == mex::AnimSelectionPolicy::SkeletonProfile &&
                     localCtx.explicitMotionIndices.empty() &&
                     (!savedProf || savedProf->IsEmpty()) &&
                     mdl->GetNumMotions() > localCtx.animAutoAllMaxThreshold);
                if (needPrompt) {
                    DlgMotionSelector^ selDlg = gcnew DlgMotionSelector(
                        mdl, mModelMotionSelMask,
                        gcnew System::Action<int>(this, &MainForm::OnMotionSelectorPreview));
                    selDlg->Icon = this->Icon;
                    const FormBoundsSnapshot bSnap = CaptureFormBounds(this);
                    const System::Windows::Forms::DialogResult sdr = selDlg->ShowDialog(this);
                    RestoreFormBoundsIfShrunk(this, bSnap);
                    if (sdr != System::Windows::Forms::DialogResult::OK) {
                        delete selDlg;
                        return true;
                    }
                    if (mModelMotionSelMask) {
                        selDlg->CopySelectedMask(*mModelMotionSelMask);
                    }
                    selDlg->CopySelectedIndices(localCtx.explicitMotionIndices);
                    if (mModelInfoPanel) {
                        mModelInfoPanel->SetSelectedMotionsBadge(scast<int>(localCtx.explicitMotionIndices.size()));
                    }
                    delete selDlg;
                }
            }
        }

        {
            MyArray<MyHandle> singleModelRoot;
            singleModelRoot.push_back(localCtx.file);
            if (!this->ConfirmHugeEmbeddedFbxOrSwitch(localCtx, singleModelRoot, false)) {
                return true;
            }
        }

        fs::path outPath;
        if (localCtx.preserveArchivePaths) {
            const CharString pickTitle = NetToCharStr(MetroEXControls::UiStrings::T(
                L"Choose root export folder (archive paths will be preserved)...",
                L"Выберите корневую папку экспорта (пути архива сохранятся)..."));
            const fs::path exportRoot = ChooseFolderSafe(this, pickTitle);
            if (exportRoot.empty()) {
                return true;
            }
            outPath = mex::ExtractionService::ResolveArchiveRelativeModelPath(exportRoot, localCtx.file, localCtx);
            localCtx.sharedAnimsRootOverride = exportRoot;
        } else {
            String^ title = localCtx.mdlSaveAsObj ? L"Save OBJ model..." : L"Save FBX model...";
            String^ filter = localCtx.mdlSaveAsObj ? L"OBJ model (*.obj)|*.obj" : L"FBX model (*.fbx)|*.fbx";
            CharString nameWithExt = mex::ExtractionService::MakeFileOutputName(localCtx.file, localCtx);

            SaveFileDialog sfd;
            sfd.Title = title;
            sfd.Filter = filter;
            sfd.FileName = ToNetString(nameWithExt);
            sfd.RestoreDirectory = true;
            sfd.OverwritePrompt = true;

            if (ShowSafeSaveFileDialog(this, %sfd) != System::Windows::Forms::DialogResult::OK) {
                return true;
            }
            outPath = StringToPath(sfd.FileName);
        }
        std::shared_ptr<EvaluatedPose> bakedPoseCopy;
        if (localCtx.mdlSaveAsObj && localCtx.mdlBakePoseToObj && isOpenModel) {
            if (const EvaluatedPose* livePose = mRenderPanel->GetCurrentEvaluatedPose()) {
                bakedPoseCopy = std::make_shared<EvaluatedPose>(*livePose);
                localCtx.mdlBakedPose = bakedPoseCopy.get();
            }
        }
        const bool withAtt = (localCtx.folderAttachmentsMode != FolderAttachmentsMode::Off);
        String^ opTitle = localCtx.mdlSaveAsObj
            ? (withAtt ? MetroEXControls::UiStrings::T(L"EXPORT MODEL · OBJ (+ATT)", L"ЭКСПОРТ МОДЕЛИ · OBJ (+АТТАЧИ)")
                       : MetroEXControls::UiStrings::T(L"EXPORT MODEL · OBJ", L"ЭКСПОРТ МОДЕЛИ · OBJ"))
            : (withAtt ? MetroEXControls::UiStrings::T(L"EXPORT MODEL · FBX (+ATT)", L"ЭКСПОРТ МОДЕЛИ · FBX (+АТТАЧИ)")
                       : MetroEXControls::UiStrings::T(L"EXPORT MODEL · FBX", L"ЭКСПОРТ МОДЕЛИ · FBX"));
        String^ route = ToNetString(MetroFileSystem::Get().GetName(localCtx.file)) + L"  ->  " + PathToString(outPath);
        return this->RunExportInTerminal(opTitle, route, outPath, MakeModelExportJob(localCtx, bakedPoseCopy, outPath));
    }

    bool MainForm::ConfirmHugeEmbeddedFbxOrSwitch(mex::ExtractionOptions& opts,
                                                  const MyArray<MyHandle>& rootsOrFiles,
                                                  bool isBatchFolder) {
        const MetroModel* preMdl = (mRenderPanel != nullptr) ? mRenderPanel->GetModel() : nullptr;
        size_t maxClips = 0;
        size_t totalModels = 0;
        CharString sampleModel;
        if (!mex::ExtractionService::EstimateEmbeddedAnimRisk(
                rootsOrFiles, opts, preMdl, mSelectedFileHandle,
                maxClips, totalModels, sampleModel)) {
            return true;
        }

        String^ sampleNet = ToNetString(sampleModel);
        String^ caption = UiT(
            L"Warning — Huge Single-File FBX Export",
            L"Предупреждение — слишком много анимаций в одном FBX");

        String^ body;
        if (isBatchFolder && totalModels > 1) {
            body = String::Format(
                UiT(L"Mode «Embed in model FBX (multi-take)» is selected.\n"
                    L"Folder contains {0} model(s), and at least «{1}» has {2} animations.\n\n"
                    L"Embedding hundreds/thousands of animations into ONE FBX file takes a very long time (tens of minutes to hours), produces a multi-GB file, and cannot run in parallel.\n\n"
                    L"Recommended: switch this export to «Separate subfolder» (tens of times faster across all CPU cores + shared _anims_<skeleton>\\ folder).\n\n"
                    L"• Yes — switch to «Separate subfolder» (recommended)\n"
                    L"• No — embed all {2} clips into one FBX anyway\n"
                    L"• Cancel — abort export",
                    L"Сейчас выбран режим «Встроить в FBX модели (multi-take)».\n"
                    L"В папке {0} модел(ей), и как минимум у «{1}» будет встроено {2} анимаций в ОДИН FBX-файл.\n\n"
                    L"Встраивание сотен/тысяч клипов в один FBX занимает очень много времени (от десятков минут до часов), создаёт гигантский файл и не использует многопоточность.\n\n"
                    L"Рекомендуется переключить этот экспорт на «Отдельная подпапка» (в десятки раз быстрее на всех ядрах + общая папка _anims_<скелет>\\ без дублей).\n\n"
                    L"• Да — переключить на «Отдельная подпапка» (рекомендуется)\n"
                    L"• Нет — всё равно встроить {2} анимаций в один FBX\n"
                    L"• Отмена — отменить экспорт"),
                scast<int>(totalModels), sampleNet, scast<int>(maxClips));
        } else {
            body = String::Format(
                UiT(L"You are about to embed {0} animations into a SINGLE FBX file («{1}»).\n\n"
                    L"Embedding hundreds/thousands of clips into one FBX takes a very long time (tens of minutes to hours), produces a huge file, and cannot run in parallel.\n\n"
                    L"Recommended: switch this export to «Separate subfolder» (tens of times faster across all CPU cores).\n\n"
                    L"• Yes — switch to «Separate subfolder» (recommended)\n"
                    L"• No — embed all {0} clips into one FBX anyway\n"
                    L"• Cancel — abort export",
                    L"Вы собираетесь встроить {0} анимаций в ОДИН FBX-файл («{1}»).\n\n"
                    L"Встраивание сотен/тысяч клипов в один FBX занимает очень много времени (от десятков минут до часов), создаёт гигантский файл и не использует многопоточность.\n\n"
                    L"Рекомендуется переключить этот экспорт на «Отдельная подпапка» (в десятки раз быстрее на всех ядрах).\n\n"
                    L"• Да — переключить на «Отдельная подпапка» (рекомендуется)\n"
                    L"• Нет — всё равно встроить {0} анимаций в один FBX\n"
                    L"• Отмена — отменить экспорт"),
                scast<int>(maxClips), sampleNet);
        }

        const System::Windows::Forms::DialogResult dr = MessageBox::Show(
            this, body, caption,
            MessageBoxButtons::YesNoCancel,
            MessageBoxIcon::Warning,
            MessageBoxDefaultButton::Button1);

        if (dr == System::Windows::Forms::DialogResult::Yes) {
            opts.animPackagingMode = mex::AnimPackagingMode::SeparateSubfolder;
            opts.mdlAnimsSeparate = true;
            return true;
        }
        if (dr == System::Windows::Forms::DialogResult::No) {
            return true;
        }
        return false;
    }

    bool MainForm::ExportViewportSceneInteractive() {
        if (!mRenderPanel || !mRenderPanel->GetModel() || mSelectedFileHandle == kInvalidHandle) {
            return false;
        }
        mex::SceneExportSpec initialSpec;
        if (!mRenderPanel->BuildViewportSceneSnapshot(NetToCharStr(mSelectedFilePath), mSelectedFileHandle, initialSpec)) {
            return false;
        }
        const MEXSettings& s = MEXSettings::Get();
        initialSpec.respectHiddenBones = s.extraction.sceneRespectHiddenBones;
        const bool defaultObj = (s.extraction.modelFormat == MEXSettings::Extraction::MdlFormat::Obj);

        DlgExportScene dlg(initialSpec, defaultObj, s.extraction.modelSaveWithTextures);
        dlg.Icon = this->Icon;
        const FormBoundsSnapshot boundsSnap = CaptureFormBounds(this);
        const System::Windows::Forms::DialogResult dr = dlg.ShowDialog(this);
        RestoreFormBoundsIfShrunk(this, boundsSnap);
        if (dr != System::Windows::Forms::DialogResult::OK) {
            return true;
        }

        auto finalSpec = std::make_shared<mex::SceneExportSpec>();
        dlg.CopyResultSpec(*finalSpec);
        const bool saveAsObj = dlg.SaveAsObj;

        CharString baseStem = fs::u8path(MetroFileSystem::Get().GetName(mSelectedFileHandle)).stem().u8string();
        if (baseStem.empty()) baseStem = "viewport";
        CharString defaultName = baseStem + "_scene" + (saveAsObj ? ".obj" : ".fbx");

        SaveFileDialog sfd;
        sfd.Title = saveAsObj
            ? MetroEXControls::UiStrings::T(L"Save Viewport Scene (OBJ)...", L"Сохранить сцену вьюпорта (OBJ)...")
            : MetroEXControls::UiStrings::T(L"Save Viewport Scene (FBX)...", L"Сохранить сцену вьюпорта (FBX)...");
        sfd.Filter = saveAsObj ? L"OBJ Scene (*.obj)|*.obj" : L"FBX Scene (*.fbx)|*.fbx";
        sfd.FileName = ToNetString(defaultName);
        sfd.RestoreDirectory = true;
        sfd.OverwritePrompt = true;

        if (ShowSafeSaveFileDialog(this, %sfd) != System::Windows::Forms::DialogResult::OK) {
            return true;
        }

        const fs::path outPath = StringToPath(sfd.FileName);
        mex::ExtractionOptions opts = mex::ExtractionOptions::FromSettings(MEXSettings::Get());
        opts.file = mSelectedFileHandle;
        opts.type = FileType::Model;
        opts.mdlSaveAsObj = saveAsObj;
        opts.mdlSaveAsFbx = !saveAsObj;
        opts.mdlSaveWithTextures = dlg.SaveWithTextures;
        if (mRenderPanel->GetTextureMipPolicy()) {
            opts.txMipPolicy = *mRenderPanel->GetTextureMipPolicy();
        }

        size_t enabledParts = 0;
        for (const mex::SceneExportPart& p : finalSpec->parts) {
            if (p.enabled) ++enabledParts;
        }
        String^ partBadge = scast<int>(enabledParts).ToString();
        String^ opTitle = saveAsObj
            ? MetroEXControls::UiStrings::T(L"EXPORT VIEWPORT SCENE · OBJ (" + partBadge + L" PARTS)",
                                            L"ЭКСПОРТ СЦЕНЫ ВЬЮПОРТА · OBJ (" + partBadge + L" ЧАСТ.)")
            : MetroEXControls::UiStrings::T(L"EXPORT VIEWPORT SCENE · FBX (" + partBadge + L" PARTS)",
                                            L"ЭКСПОРТ СЦЕНЫ ВЬЮПОРТА · FBX (" + partBadge + L" ЧАСТ.)");
        String^ route = ToNetString(baseStem + "_scene") + L"  ->  " + PathToString(outPath);
        return this->RunExportInTerminal(opTitle, route, outPath, MakeViewportSceneExportJob(finalSpec, opts, outPath));
    }

    void MainForm::ResetModelMotionSelectionFromProfile(const MetroModel* mdl) {
        if (!mModelMotionSelMask) return;
        mModelMotionSelMask->clear();
        int badgeCount = 0;
        if (mdl && mdl->IsAnimated() && mdl->GetNumMotions() > 0) {
            mModelMotionSelMask->assign(mdl->GetNumMotions(), false);
            const mex::SkeletonMotionProfile* prof = MEXSettings::Get().FindSkeletonMotionProfile(mdl->GetSkeletonPath());
            if (prof && !prof->IsEmpty()) {
                const MyArray<size_t> idxs = prof->ResolveIndices(mdl);
                for (size_t i : idxs) {
                    if (i < mModelMotionSelMask->size()) {
                        (*mModelMotionSelMask)[i] = true;
                        ++badgeCount;
                    }
                }
            }
        }
        if (mModelInfoPanel) {
            mModelInfoPanel->SetSelectedMotionsBadge(badgeCount);
        }
    }

    void MainForm::GetModelMotionSelectionIndices(MyArray<size_t>& outIndices) {
        outIndices.clear();
        if (!mModelMotionSelMask) return;
        for (size_t i = 0; i < mModelMotionSelMask->size(); ++i) {
            if ((*mModelMotionSelMask)[i]) {
                outIndices.push_back(i);
            }
        }
    }

    void MainForm::OnMotionSelectorPreview(int motionIdx) {
        if (motionIdx >= 0) {
            this->SetViewerMotion(motionIdx);
            this->SetViewerPlayAnim(true);
        }
    }

    void MainForm::mModelInfoPanel_SelectMotionsClicked() {
        MetroModel* model = mRenderPanel ? mRenderPanel->GetModel() : nullptr;
        if (!model || !model->IsAnimated() || model->GetNumMotions() == 0) return;

        DlgMotionSelector^ dlg = gcnew DlgMotionSelector(
            model, mModelMotionSelMask,
            gcnew System::Action<int>(this, &MainForm::OnMotionSelectorPreview));
        dlg->Icon = this->Icon;
        const FormBoundsSnapshot bSnap = CaptureFormBounds(this);
        const System::Windows::Forms::DialogResult dr = dlg->ShowDialog(this);
        RestoreFormBoundsIfShrunk(this, bSnap);
        if (dr == System::Windows::Forms::DialogResult::OK) {
            if (mModelMotionSelMask) {
                dlg->CopySelectedMask(*mModelMotionSelMask);
            }
            MyArray<size_t> idxs;
            dlg->CopySelectedIndices(idxs);
            if (mModelInfoPanel) {
                mModelInfoPanel->SetSelectedMotionsBadge(scast<int>(idxs.size()));
            }
        }
        delete dlg;
    }

    void MainForm::mModelInfoPanel_FaceFXExportClicked() {
        this->ExportAnimationsDialogInteractive(true);
    }

    bool MainForm::ExtractMotionInteractive() {
        return this->ExportAnimationsDialogInteractive(false);
    }

    bool MainForm::ExportAnimationsDialogInteractive(bool faceFxMode) {
        MetroModel* model = mRenderPanel ? mRenderPanel->GetModel() : nullptr;
        if (!model || !model->IsAnimated()) return false;

        const MEXSettings& s = MEXSettings::Get();
        AnimLayerExportConfig layers;
        if (s.extraction.animInheritViewportLayers || faceFxMode) {
            mRenderPanel->BuildAnimLayerExportConfig(layers);
        } else {
            layers = s.BuildDefaultAnimLayerConfig();
        }

        const int activeMotIdx = mModelInfoPanel ? mModelInfoPanel->SelectedMotionIdx : -1;
        MyArray<size_t> selectedIdx;
        this->GetModelMotionSelectionIndices(selectedIdx);
        MyArray<size_t> filteredIdx;
        MyArray<int> selectedFxIdx;
        MyArray<int> filteredFxIdx;
        if (mModelInfoPanel) {
            array<int>^ arr = mModelInfoPanel->GetFilteredMotionIndices();
            if (arr) {
                for each (int mi in arr) {
                    if (mi >= 0) filteredIdx.push_back(scast<size_t>(mi));
                }
            }
            if (faceFxMode) {
                array<int>^ fxSel = mModelInfoPanel->GetSelectedFaceFXIndices();
                if (fxSel) {
                    for each (int fi in fxSel) {
                        if (fi >= 0) selectedFxIdx.push_back(fi);
                    }
                }
                array<int>^ fxFlt = mModelInfoPanel->GetFilteredFaceFXIndices();
                if (fxFlt) {
                    for each (int fi in fxFlt) {
                        if (fi >= 0) filteredFxIdx.push_back(fi);
                    }
                }
            }
        }

        DlgExportAnimation dlg(
            model, mRenderPanel->GetFaceFX(), faceFxMode,
            activeMotIdx, selectedIdx, filteredIdx, layers,
            s.extraction.faceFxExportAudio,
            gcnew System::Action<int>(this, &MainForm::OnMotionSelectorPreview),
            faceFxMode ? &selectedFxIdx : nullptr,
            faceFxMode ? &filteredFxIdx : nullptr);
        dlg.Icon = this->Icon;
        const FormBoundsSnapshot bSnap = CaptureFormBounds(this);
        const System::Windows::Forms::DialogResult dr = dlg.ShowDialog(this);
        RestoreFormBoundsIfShrunk(this, bSnap);

        // Sync any selection changes user made inside the embedded selector
        MyArray<size_t> updatedSel;
        dlg.CopyUpdatedSelectedIndices(updatedSel);
        if (mModelMotionSelMask && mModelMotionSelMask->size() == model->GetNumMotions()) {
            std::fill(mModelMotionSelMask->begin(), mModelMotionSelMask->end(), false);
            for (size_t idx : updatedSel) {
                if (idx < mModelMotionSelMask->size()) (*mModelMotionSelMask)[idx] = true;
            }
            if (mModelInfoPanel) {
                mModelInfoPanel->SetSelectedMotionsBadge(scast<int>(updatedSel.size()));
            }
        }

        if (dr != System::Windows::Forms::DialogResult::OK) {
            return true;
        }

        auto spec = std::make_shared<mex::MotionBatchExportSpec>();
        dlg.CopyResultSpec(*spec);
        CharString modelStem = (mSelectedFileHandle != kInvalidHandle)
            ? fs::u8path(MetroFileSystem::Get().GetName(mSelectedFileHandle)).stem().u8string()
            : CharString("model");
        spec->fileNamePrefix = spec->exportAsSharedSkeletonLibrary ? CharString() : modelStem;

        fs::path outPathOrFolder;
        if (dlg.WantsFolderPicker()) {
            const CharString foldTitle = spec->exportAsSharedSkeletonLibrary
                ? NetToCharStr(MetroEXControls::UiStrings::T(
                      L"Choose root folder for shared _anims_<skeleton>\\ library...",
                      L"Выберите корневую папку для общей библиотеки _anims_<скелет>\\..."))
                : (faceFxMode
                      ? NetToCharStr(MetroEXControls::UiStrings::T(
                            L"Choose output folder for FaceFX FBX clips...",
                            L"Выберите папку для экспорта клипов FaceFX FBX..."))
                      : CharString("Choose output folder for FBX animations..."));
            outPathOrFolder = ChooseFolderSafe(this, foldTitle);
            if (outPathOrFolder.empty()) return true;
        } else {
            CharString defaultStem;
            if (faceFxMode && spec->faceFxAnimIndices.size() > 1) {
                defaultStem = modelStem + "_facefx_anims";
            } else if (faceFxMode && !spec->animLayers.faceFxAnimName.empty()) {
                defaultStem = spec->animLayers.faceFxAnimName;
                if (!spec->animLayers.faceFxStandalone && !spec->motionIndices.empty()) {
                    defaultStem = model->GetMotionName(spec->motionIndices[0]) + "_" + defaultStem;
                } else {
                    defaultStem += "_facefx";
                }
            } else if (spec->motionIndices.size() == 1) {
                defaultStem = model->GetMotionName(spec->motionIndices[0]);
            } else {
                defaultStem = modelStem + "_anims";
            }

            SaveFileDialog sfd;
            sfd.Title = faceFxMode
                ? MetroEXControls::UiStrings::T(L"Save FaceFX FBX Animation...", L"Сохранить анимацию FaceFX (FBX)...")
                : MetroEXControls::UiStrings::T(L"Save FBX Animation...", L"Сохранить анимацию FBX...");
            sfd.Filter = L"FBX animation (*.fbx)|*.fbx";
            sfd.FileName = ToNetString(defaultStem) + L".fbx";
            sfd.RestoreDirectory = true;
            sfd.OverwritePrompt = true;

            if (ShowSafeSaveFileDialog(this, %sfd) != System::Windows::Forms::DialogResult::OK) {
                return true;
            }
            outPathOrFolder = StringToPath(sfd.FileName);
        }

        mex::ExtractionOptions opts = mex::ExtractionOptions::FromSettings(MEXSettings::Get());
        opts.file = mSelectedFileHandle;
        if (mRenderPanel->GetTextureMipPolicy()) {
            opts.txMipPolicy = *mRenderPanel->GetTextureMipPolicy();
        }

        String^ opTitle;
        if (faceFxMode) {
            opTitle = (spec->faceFxAnimIndices.size() > 1)
                ? MetroEXControls::UiStrings::T(L"EXPORT FACEFX · FBX (" + scast<int>(spec->faceFxAnimIndices.size()).ToString() + L")",
                                                L"ЭКСПОРТ FACEFX · FBX (" + scast<int>(spec->faceFxAnimIndices.size()).ToString() + L")")
                : MetroEXControls::UiStrings::T(L"EXPORT FACEFX · FBX", L"ЭКСПОРТ FACEFX · FBX");
        } else if (spec->exportAsSharedSkeletonLibrary) {
            opTitle = MetroEXControls::UiStrings::T(L"EXPORT SHARED ANIM LIBRARY · FBX (" + scast<int>(spec->motionIndices.size()).ToString() + L")",
                                                    L"ЭКСПОРТ ОБЩЕЙ БИБЛИОТЕКИ · FBX (" + scast<int>(spec->motionIndices.size()).ToString() + L")");
        } else {
            opTitle = (spec->motionIndices.size() > 1)
                ? MetroEXControls::UiStrings::T(L"EXPORT ANIMATIONS · FBX (" + scast<int>(spec->motionIndices.size()).ToString() + L")",
                                                L"ЭКСПОРТ АНИМАЦИЙ · FBX (" + scast<int>(spec->motionIndices.size()).ToString() + L")")
                : MetroEXControls::UiStrings::T(L"EXPORT ANIMATION · FBX", L"ЭКСПОРТ АНИМАЦИИ · FBX");
        }
        String^ route = ToNetString(modelStem) + L"  ->  " + PathToString(outPathOrFolder);
        return this->RunExportInTerminal(opTitle, route, outPathOrFolder, MakeMotionBatchExportJob(model, spec, opts, outPathOrFolder));
    }

    bool MainForm::ExtractSoundInteractive(const FileExtractionCtx& ctx) {
        String^ title = ctx.sndSaveAsOgg ? L"Save Ogg sound..." : L"Save WAV sound...";
        String^ filter = ctx.sndSaveAsOgg ? L"Ogg Vorbis (*.ogg)|*.ogg" : L"Wave sounds (*.wav)|*.wav";
        CharString nameWithExt = mex::ExtractionService::MakeFileOutputName(ctx.file, ctx);

        SaveFileDialog sfd;
        sfd.Title = title;
        sfd.Filter = filter;
        sfd.FileName = ToNetString(nameWithExt);
        sfd.RestoreDirectory = true;
        sfd.OverwritePrompt = true;

        if (ShowSafeSaveFileDialog(this, %sfd) != System::Windows::Forms::DialogResult::OK) {
            return true;
        }
        const fs::path outPath = StringToPath(sfd.FileName);
        mex::ExtractionOptions localCtx = ctx;
        String^ opTitle = localCtx.sndSaveAsOgg
            ? MetroEXControls::UiStrings::T(L"EXPORT AUDIO · OGG", L"ЭКСПОРТ АУДИО · OGG")
            : MetroEXControls::UiStrings::T(L"EXPORT AUDIO · WAV", L"ЭКСПОРТ АУДИО · WAV");
        String^ route = ToNetString(MetroFileSystem::Get().GetName(ctx.file)) + L"  ->  " + PathToString(outPath);
        return this->RunExportInTerminal(opTitle, route, outPath, MakeSoundExportJob(localCtx, outPath));
    }

    bool MainForm::ExtractLocalizationInteractive(const FileExtractionCtx& ctx) {
        CharString nameWithExt = mex::ExtractionService::MakeFileOutputName(ctx.file, ctx);

        SaveFileDialog sfd;
        sfd.Title = L"Save Excel 2003 XML...";
        sfd.Filter = L"Excel 2003 XML (*.xml)|*.xml";
        sfd.FileName = ToNetString(nameWithExt);
        sfd.RestoreDirectory = true;
        sfd.OverwritePrompt = true;

        if (ShowSafeSaveFileDialog(this, %sfd) != System::Windows::Forms::DialogResult::OK) {
            return true;
        }
        const fs::path outPath = StringToPath(sfd.FileName);
        mex::ExtractionOptions localCtx = ctx;
        String^ opTitle = MetroEXControls::UiStrings::T(L"EXPORT LOCALIZATION · XML", L"ЭКСПОРТ ЛОКАЛИЗАЦИИ · XML");
        String^ route = ToNetString(MetroFileSystem::Get().GetName(ctx.file)) + L"  ->  " + PathToString(outPath);
        return this->RunExportInTerminal(opTitle, route, outPath, MakeLocalizationExportJob(localCtx, outPath));
    }

    // model props
    void MainForm::lstMdlPropMotions_SelectedIndexChanged(int selection) {
        if (selection >= 0) {
            mRenderPanel->SwitchMotion(scast<size_t>(selection));
            this->LogMotionSelectionAudit(selection);
            this->TryAutoAttachHudForCurrentMotion();
            this->UpdateViewportModelInfoBanner();
            this->UpdateMotionSubstBannerUi();
            this->UpdateLegacyMotionBannerUi();
            this->PopulateBonesListUi();
            this->RebuildSelectedBoneTimelineSeries();
            this->UpdateSelectedBoneMetricsUi();
            if (MEXSettings::Get().ui.autoPlayAnimations) {
                this->SetViewerPlayAnim(true);
            } else if (mModelInfoPanel) {
                mModelInfoPanel->MdlPropPlayStopAnimBtnText = mRenderPanel->IsPlayingAnim()
                    ? MetroEXControls::UiStrings::T(L"Stop", L"Стоп")
                    : MetroEXControls::UiStrings::T(L"Play", L"Старт");
            }
        }
    }

    void MainForm::mModelInfoPanel_AutoPlayToggled(bool enabled) {
        MEXSettings::Get().ui.autoPlayAnimations = enabled;
        mex::TelemetryLog::Get().PushUiAction("Auto-Play", enabled ? "ON" : "OFF");
        if (enabled && mRenderPanel && mModelInfoPanel && mModelInfoPanel->SelectedMotionIdx >= 0 && !mRenderPanel->IsPlayingAnim()) {
            this->SetViewerPlayAnim(true);
        }
    }

    void MainForm::mModelInfoPanel_TimelineScrubbed(float norm01) {
        if (mRenderPanel) {
            mRenderPanel->SetAnimationNormalizedTime(norm01);
        }
    }

    void MainForm::mModelInfoPanel_StepFrameClicked(int delta) {
        this->StepViewerAnimFrame(delta);
    }

    void MainForm::mModelInfoPanel_SpeedChanged(float speed) {
        if (mRenderPanel) {
            mRenderPanel->SetAnimationSpeed(speed);
        }
    }

    void MainForm::mModelInfoPanel_ActiveTabChanged(String^ tabName) {
        mAutoSwitchedToTexturesTab = false;
        mex::TelemetryLog::Get().PushUiAction("InspectorTab", NetToCharStr(tabName));
        if (!String::Equals(tabName, L"bones", StringComparison::OrdinalIgnoreCase) && mRenderPanel) {
            mRenderPanel->ClearBoneFollowFocus();
        }
        if (String::Equals(tabName, L"bones", StringComparison::OrdinalIgnoreCase)) {
            this->UpdateSelectedBoneMetricsUi();
        } else if (String::Equals(tabName, L"facefx", StringComparison::OrdinalIgnoreCase) && mRenderPanel && mModelInfoPanel) {
            mModelInfoPanel->UpdateFaceFXTimeline(
                mRenderPanel->GetFaceFXTime(),
                mRenderPanel->GetFaceFXDuration(),
                mRenderPanel->IsPlayingFaceFX());
        } else if (String::Equals(tabName, L"textures", StringComparison::OrdinalIgnoreCase)) {
            this->RefreshModelTexturesPanelUi();
        }
    }

    void MainForm::mModelInfoPanel_PartitionModeChanged(int mode, int explicitPartIdx) {
        if (mRenderPanel) {
            mRenderPanel->SetPartitionMode(mode, explicitPartIdx);
            this->PopulateBonesListUi();
            this->RebuildSelectedBoneTimelineSeries();
            this->UpdateSelectedBoneMetricsUi();
            this->UpdateViewportHud();
        }
    }

    void MainForm::mModelInfoPanel_FaceBaseModeChanged(int mode) {
        if (mRenderPanel) {
            mRenderPanel->SetFaceBaseMode(mode);
            this->PopulateBonesListUi();
            this->RebuildSelectedBoneTimelineSeries();
            this->UpdateSelectedBoneMetricsUi();
            this->UpdateViewportHud();
        }
    }

    void MainForm::mModelInfoPanel_ApplyMotionSubstToggled(bool apply) {
        this->SetViewerApplyMotionSubst(apply);
    }

    void MainForm::mModelInfoPanel_FaceDeltaToggled(bool enable) {
        this->SetViewerEnableFaceDelta(enable);
    }

    void MainForm::mModelInfoPanel_PatchOverlayToggled(bool enable) {
        this->SetViewerUsePatchedMotions(enable);
        MEXSettings::Get().Save();
    }

    void MainForm::mModelInfoPanel_OpenLegacyRepairClicked() {
        this->OpenLegacyMotionRepairDialog();
    }

    void MainForm::mModelInfoPanel_OpenPatchFolderClicked() {
        const fs::path patchDir = MetroFileSystem::Get().GetPatchOverlayRoot().empty()
            ? mex::LegacyMotionPatchManager::GetDefaultPatchDir(mex::LegacyMotionPatchManager::GetExecutableDir())
            : MetroFileSystem::Get().GetPatchOverlayRoot();
        std::error_code ec;
        if (fs::exists(patchDir, ec)) {
            System::Diagnostics::Process::Start(L"explorer.exe", PathToString(patchDir));
        }
    }

    void MainForm::mModelInfoPanel_BoneSectionMaskChanged(uint32_t mask) {
        if (mRenderPanel) {
            mRenderPanel->SetBoneSectionMask(mask);
            this->UpdateViewportHud();
        }
    }

    void MainForm::mModelInfoPanel_BoneSelected(int boneIdx) {
        if (mRenderPanel) {
            const bool wasSame = (mRenderPanel->GetSelectedBoneIndex() == boneIdx);
            mRenderPanel->SetSelectedBoneIndex(boneIdx);
            if (wasSame) {
                this->RebuildSelectedBoneTimelineSeries();
                this->UpdateSelectedBoneMetricsUi();
            }
        }
    }

    void MainForm::mModelInfoPanel_FocusBoneClicked(int boneIdx) {
        if (mRenderPanel) {
            if (mRenderPanel->IsBoneFollowFocusActive() && mRenderPanel->GetBoneFollowBoneIndex() == boneIdx) {
                mRenderPanel->ClearBoneFollowFocus();
            } else {
                mRenderPanel->SetBoneFollowFocus(true, boneIdx);
            }
            this->UpdateViewportHud();
            mRenderPanel->Focus();
        }
    }

    void MainForm::mModelInfoPanel_ShowBoneNamesToggled(bool show) {
        this->SetViewerBoneNames(show);
    }

    void MainForm::mModelInfoPanel_EvalDrivenBonesToggled(bool eval) {
        this->SetViewerEvalDrivenBones(eval);
    }

    void MainForm::mModelInfoPanel_SparklineScrubbed(float norm01) {
        if (mRenderPanel) {
            mRenderPanel->SetAnimationNormalizedTime(norm01);
        }
    }

    void MainForm::mModelInfoPanel_FaceFXLanguageChanged(String^ lang) {
        if (!String::IsNullOrEmpty(lang)) {
            this->SetViewerFaceFXActor(lang);
        }
    }

    void MainForm::mModelInfoPanel_FaceFXAnimSelected(int animIdx) {
        if (mRenderPanel) {
            if (mRenderPanel->SelectFaceFXAnim(animIdx)) {
                this->LoadFaceFXAudioForSelectedAnim();
                if (MEXSettings::Get().ui.faceFxAutoPlay) {
                    mRenderPanel->PlayFaceFX(true);
                    this->SyncFaceFXAudioPlayback(true);
                } else {
                    mRenderPanel->PlayFaceFX(false);
                    this->StopFaceFXAudio();
                }
                if (mModelInfoPanel) {
                    mModelInfoPanel->UpdateFaceFXTimeline(
                        mRenderPanel->GetFaceFXTime(),
                        mRenderPanel->GetFaceFXDuration(),
                        mRenderPanel->IsPlayingFaceFX());
                }
                this->RebuildSelectedBoneTimelineSeries();
                this->UpdateSelectedBoneMetricsUi();
            }
        }
    }

    void MainForm::mModelInfoPanel_FaceFXPlayStopClicked() {
        if (mRenderPanel) {
            this->SetViewerFaceFXPlay(!mRenderPanel->IsPlayingFaceFX());
        }
    }

    void MainForm::mModelInfoPanel_FaceFXWeightChanged(float weight01) {
        if (mRenderPanel) {
            mRenderPanel->SetFaceFXWeight(weight01);
            this->UpdateSelectedBoneMetricsUi();
        }
    }

    void MainForm::mModelInfoPanel_FaceFXScrubbed(float norm01) {
        if (mRenderPanel) {
            const float dur = mRenderPanel->GetFaceFXDuration();
            if (dur > 0.0f) {
                mRenderPanel->SetFaceFXTime(norm01 * dur);
                this->SyncFaceFXAudioPlayback(true);
                if (mModelInfoPanel) {
                    mModelInfoPanel->UpdateFaceFXTimeline(
                        mRenderPanel->GetFaceFXTime(),
                        dur,
                        mRenderPanel->IsPlayingFaceFX());
                }
                this->UpdateSelectedBoneMetricsUi();
            }
        }
    }

    void MainForm::mModelInfoPanel_FaceFXAudioToggled(bool enabled) {
        this->SetViewerFaceFXAudioEnabled(enabled);
    }

    void MainForm::mModelInfoPanel_FaceFXAudioVolumeChanged(int volumePct) {
        this->SetViewerFaceFXAudioVolume(volumePct);
    }

    void MainForm::mModelInfoPanel_FaceFXAutoPlayToggled(bool enabled) {
        this->SetViewerFaceFXAutoPlay(enabled);
    }

    void MainForm::btnModelExport_Click(System::Object^) {
        if (mSelectedFileHandle == kInvalidHandle) return;
        *mExtractionCtx = mex::ExtractionOptions::FromSettings(MEXSettings::Get());
        mExtractionCtx->file = mSelectedFileHandle;
        mExtractionCtx->type = FileType::Model;
        if (!this->EnsureExtractionOptions()) return;
        if (mRenderPanel && mRenderPanel->GetTextureMipPolicy()) {
            mExtractionCtx->txMipPolicy = *mRenderPanel->GetTextureMipPolicy();
        }
        this->ExtractModelInteractive(*mExtractionCtx);
    }

    void MainForm::btnSceneExport_Click(System::Object^) {
        this->ExportViewportSceneInteractive();
    }

    void MainForm::lstLods_SelectedIndexChanged(int selection) {
        if (selection >= 0 && selection <= 2) {
            this->SetViewerLod(selection);
        }
    }

    void MainForm::btnMdlPropPlayStopAnim_Click(System::Object^) {
        this->SetViewerPlayAnim(!mRenderPanel->IsPlayingAnim());
    }

    void MainForm::btnModelInfo_Click(System::Object^) {
        if (!mDlgModelInfo || mDlgModelInfo->IsDisposed) {
            mDlgModelInfo = gcnew MetroEX::DlgModelInfo();
            mDlgModelInfo->Closed += gcnew EventHandler(this, &MetroEX::MainForm::OnDlgModelInfo_Closed);
            mDlgModelInfo->Icon = this->Icon;
            mDlgModelInfo->SetModel(mRenderPanel->GetModel());
            mDlgModelInfo->Show(this);
        } else {
            if (mDlgModelInfo->WindowState == FormWindowState::Minimized) {
                mDlgModelInfo->WindowState = FormWindowState::Normal;
            }
            mDlgModelInfo->BringToFront();
            mDlgModelInfo->Activate();
        }
    }

    void MainForm::btnModelExportMotion_Click(System::Object^) {
        this->ExtractMotionInteractive();
    }

    void MainForm::OnDlgModelInfo_Closed(System::Object^, System::EventArgs^) {
        MySafeDelete(mDlgModelInfo);
    }

    // tools
    void MainForm::archiveToolToolStripMenuItem_Click(System::Object^, System::EventArgs^) {
        DlgCreateArchive dlg;
        dlg.Icon = this->Icon;
        dlg.ShowDialog(this);
    }

    void MainForm::texturesConverterToolStripMenuItem_Click(System::Object^, System::EventArgs^) {
        DlgConvertTextures dlg;
        dlg.Icon = this->Icon;
        dlg.ShowDialog(this);
    }

    void MainForm::repairLegacyMotionsToolStripMenuItem_Click(System::Object^, System::EventArgs^) {
        this->OpenLegacyMotionRepairDialog();
    }

    void MainForm::OpenLocalizationEditorDialog(String^ focusLangCode, String^ focusKey, String^ initialSearch) {
        if (mDlgLocalizationEditor && !mDlgLocalizationEditor->IsDisposed) {
            if (mDlgLocalizationEditor->WindowState == FormWindowState::Minimized) {
                mDlgLocalizationEditor->WindowState = FormWindowState::Normal;
            }
            mDlgLocalizationEditor->BringToFront();
            mDlgLocalizationEditor->Activate();
            if (!String::IsNullOrEmpty(focusLangCode) || !String::IsNullOrEmpty(focusKey)) {
                mDlgLocalizationEditor->FocusLanguageAndKey(focusLangCode, focusKey);
            }
            return;
        }

        mDlgLocalizationEditor = gcnew DlgLocalizationEditor();
        mDlgLocalizationEditor->Icon = this->Icon;
        mDlgLocalizationEditor->FormClosed += gcnew FormClosedEventHandler(this, &MainForm::OnDlgLocalizationEditor_Closed);
        mDlgLocalizationEditor->Show(this);

        if (!MetroFileSystem::Get().Empty()) {
            mDlgLocalizationEditor->LoadFromActiveVfs(focusLangCode, focusKey, initialSearch);
        }
    }

    void MainForm::localizationEditorToolStripMenuItem_Click(System::Object^, System::EventArgs^) {
        this->OpenLocalizationEditorDialog(nullptr, nullptr, nullptr);
    }

    void MainForm::mLocalizationPanel_OpenInEditorRequested() {
        String^ focusLang = nullptr;
        if (!String::IsNullOrEmpty(mCurrentLocFileName)) {
            const CharString code = mex::LocalizationWorkspace::ExtractLanguageCodeFromFileName(NetToCharStr(mCurrentLocFileName));
            if (!code.empty()) {
                focusLang = ToNetString(code);
            }
        }
        String^ selKey = (mLocalizationPanel != nullptr) ? mLocalizationPanel->SelectedKey : nullptr;
        String^ query  = (mLocalizationPanel != nullptr) ? mLocalizationPanel->SearchQuery : nullptr;
        this->OpenLocalizationEditorDialog(focusLang, selKey, query);
    }

    void MainForm::OnDlgLocalizationEditor_Closed(System::Object^, System::Windows::Forms::FormClosedEventArgs^) {
        mDlgLocalizationEditor = nullptr;
    }

    void MainForm::usePatchedMotionsToolStripMenuItem_Click(System::Object^, System::EventArgs^) {
        const bool next = !MetroFileSystem::Get().IsPatchOverlayEnabled();
        this->SetViewerUsePatchedMotions(next);
        MEXSettings::Get().Save();
    }

    void MainForm::localizationConversionToolStripMenuItem_Click(System::Object^, System::EventArgs^) {
        OpenFileDialog ofd;
        ofd.Title = MetroEXControls::UiStrings::T(
            L"Localization Converter — Legacy (Untested): Choose XML file",
            L"Конвертер локализации — Legacy (Не тестировалось): выберите XML-файл");
        ofd.Filter = L"Excel 2003 XML files (*.xml)|*.xml";
        ofd.FilterIndex = 0;
        ofd.CheckFileExists = true;
        ofd.RestoreDirectory = true;
        if (ShowSafeOpenFileDialog(this, %ofd) == System::Windows::Forms::DialogResult::OK) {
            fs::path srcPath = StringToPath(ofd.FileName);
            String^ fileName = PathToString(srcPath.stem().native() + L".lng");

            SaveFileDialog sfd;
            sfd.Title = MetroEXControls::UiStrings::T(
                L"Localization Converter — Legacy (Untested): Save .lng file",
                L"Конвертер локализации — Legacy (Не тестировалось): сохраните .lng-файл");
            sfd.Filter = L"Metro localization (*.lng)|*.lng";
            sfd.FileName = fileName;
            sfd.RestoreDirectory = true;
            sfd.OverwritePrompt = true;
            if (ShowSafeSaveFileDialog(this, %sfd) == System::Windows::Forms::DialogResult::OK) {
                mex::ToolResult res = mex::ToolsService::ConvertLocalizationXmlToLng(srcPath, StringToPath(sfd.FileName));
                if (res.ok) {
                    MetroEX::ShowInfoMessageBox(this, MetroEXControls::UiStrings::T(L"Conversion succeeded!", L"Конвертация успешно завершена!"));
                } else {
                    MetroEX::ShowErrorMessageBox(this, MetroEXControls::UiStrings::T(L"Failed to save ", L"Не удалось сохранить ") + sfd.FileName);
                }
            }
        }
    }
}
