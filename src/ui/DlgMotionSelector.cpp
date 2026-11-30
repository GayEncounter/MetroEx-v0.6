#include "DlgMotionSelector.h"
#include "UIHelpers.h"
#include "mex_settings.h"
#include "metro/MetroFileSystem.h"
#include "metro/MetroModel.h"
#include "metro/MetroMotion.h"

#include <algorithm>
#include <cstdio>

using namespace System;
using namespace System::Drawing;
using namespace System::Windows::Forms;
using namespace MetroEXControls;

namespace MetroEX {

namespace {
    static int MSc(int px) {
        return MetroTheme::S(px);
    }

    static String^ TMs(const wchar_t* en, const wchar_t* ru) {
        return UiStrings::T(gcnew String(en), gcnew String(ru));
    }

    static String^ Utf8Net(const CharString& s) {
        return ToNetString(s);
    }

    static CharString NetUtf8(String^ s) {
        return NetToCharStr(s);
    }

    static CharString SkelShortName(const CharString& skelPath) {
        const CharString norm = mex::NormalizeSkeletonKey(skelPath);
        const size_t pos = norm.find_last_of('\\');
        return (pos != CharString::npos) ? norm.substr(pos + 1) : norm;
    }

    static void AppendFlagToken(System::Text::StringBuilder^ sb, String^ tag) {
        if (sb->Length > 0) sb->Append(L" ");
        sb->Append(tag);
    }

    static String^ BuildFlagsText(const mex::MotionEntryMeta& e) {
        System::Text::StringBuilder^ sb = gcnew System::Text::StringBuilder();
        if (e.IsLooped()) AppendFlagToken(sb, L"Loop");
        if (e.IsXForm())  AppendFlagToken(sb, L"XForm");
        if (e.IsDelta())  AppendFlagToken(sb, L"Delta");
        if (e.category == scast<uint8_t>(MetroMotionCategory::FaceModelNative)) AppendFlagToken(sb, L"Face");
        else if (e.category == scast<uint8_t>(MetroMotionCategory::FaceDelta))  AppendFlagToken(sb, L"FDelta");
        else if (e.category == scast<uint8_t>(MetroMotionCategory::FaceOtherCharacter)) AppendFlagToken(sb, L"OtherFace");
        if (e.generation == scast<uint8_t>(MotionGeneration::Legacy30Fps)) AppendFlagToken(sb, L"30fps");
        if (e.isPatched) AppendFlagToken(sb, L"Patch");
        if (e.hasChunk34Subst) AppendFlagToken(sb, L"C34");
        return sb->ToString();
    }

    static void PlaceBatchButton(Button^ b, int minW, int batchH, int& bx) {
        const int w = (std::max)(MSc(minW), TextRenderer::MeasureText(b->Text, b->Font).Width + MSc(16));
        b->SetBounds(bx, 0, w, batchH - MSc(2));
        bx += w + MSc(4);
    }

    static bool ComparePrefixCountDesc(const std::pair<CharString, size_t>& a, const std::pair<CharString, size_t>& b) {
        if (a.second != b.second) return a.second > b.second;
        return a.first < b.first;
    }

    struct MotionPropBucketDef {
        const char* key;
        const wchar_t* en;
        const wchar_t* ru;
    };

    static const MotionPropBucketDef kMotionPropBuckets[] = {
        { "prop:body",     L"Body Motions",            L"Тело (Body)" },
        { "prop:face_nat", L"Face (This Model)",       L"Лицо модели (Native)" },
        { "prop:face_dlt", L"Face Delta (Blinks)",     L"Лицевые Delta (Моргание)" },
        { "prop:face_oth", L"Face (Other NPCs)",       L"Лицо других NPC" },
        { "prop:xform",    L"Root Motion (XForm)",     L"С Root Motion (XForm)" },
        { "prop:looped",   L"Looped Clips",            L"Зацикленные (Looped)" },
        { "prop:delta",    L"Additive Delta (0x40)",   L"Аддитивные Delta (0x40)" },
        { "prop:chunk34",  L"Chunk 34 Substituted",    L"С подменой Chunk 34" },
        { "prop:legacy",   L"Legacy 2010 (30fps)",     L"Legacy 2010 (30fps)" },
        { "prop:patched",  L"Patched Overlay",         L"Патченные оверлеем" }
    };

    static bool MatchesPropertyBucket(const mex::MotionEntryMeta& e, const CharString& propKey) {
        if (propKey == "prop:body")      return e.category == scast<uint8_t>(MetroMotionCategory::Body);
        if (propKey == "prop:face_nat")  return e.category == scast<uint8_t>(MetroMotionCategory::FaceModelNative);
        if (propKey == "prop:face_dlt")  return e.category == scast<uint8_t>(MetroMotionCategory::FaceDelta);
        if (propKey == "prop:face_oth")  return e.category == scast<uint8_t>(MetroMotionCategory::FaceOtherCharacter);
        if (propKey == "prop:xform")     return e.IsXForm();
        if (propKey == "prop:looped")    return e.IsLooped();
        if (propKey == "prop:delta")     return e.IsDelta();
        if (propKey == "prop:legacy")    return e.generation == scast<uint8_t>(MotionGeneration::Legacy30Fps);
        if (propKey == "prop:patched")   return e.isPatched;
        if (propKey == "prop:chunk34")   return e.hasChunk34Subst;
        return true;
    }
}

DlgMotionSelector::DlgMotionSelector(MetroModel* model,
                                     const MyArray<bool>* initialMask,
                                     System::Action<int>^ previewCallback)
    : mArchiveMode(false)
    , mSavedProfile(false)
    , mSuppressEvents(false)
    , mCurrentArchiveIdx(-1)
    , mGroupMode(0)
    , mActiveNodeKey(String::Empty)
    , mPreviewCallback(previewCallback)
    , mSkeletonPath(new CharString())
    , mEntries(new MyArray<mex::MotionEntryMeta>())
    , mSelectedMask(new MyArray<bool>())
    , mVisibleIndices(new MyArray<size_t>())
    , mArchiveSkeletons(new MyArray<mex::SkeletonCatalogEntry>())
    , mPendingProfiles(new MyDict<CharString, mex::SkeletonMotionProfile>())
    , mToolTip(nullptr)
    , mFontTitle(nullptr)
    , mFontSec(nullptr)
    , mFontMono(nullptr)
    , mFontSmall(nullptr) {
    this->BuildUi();
    this->LoadFromModel(model, initialMask);
    this->ApplyLayoutAndScale();
    this->RebuildTreeAndFilter();
}

DlgMotionSelector::DlgMotionSelector(const CharString& initialSkeletonKey)
    : mArchiveMode(true)
    , mSavedProfile(false)
    , mSuppressEvents(false)
    , mCurrentArchiveIdx(-1)
    , mGroupMode(0)
    , mActiveNodeKey(String::Empty)
    , mPreviewCallback(nullptr)
    , mSkeletonPath(new CharString())
    , mEntries(new MyArray<mex::MotionEntryMeta>())
    , mSelectedMask(new MyArray<bool>())
    , mVisibleIndices(new MyArray<size_t>())
    , mArchiveSkeletons(new MyArray<mex::SkeletonCatalogEntry>())
    , mPendingProfiles(new MyDict<CharString, mex::SkeletonMotionProfile>())
    , mToolTip(nullptr)
    , mFontTitle(nullptr)
    , mFontSec(nullptr)
    , mFontMono(nullptr)
    , mFontSmall(nullptr) {
    // Copy existing saved profiles into editable scratch map
    for (const auto& p : MEXSettings::Get().extraction.skeletonMotionProfiles) {
        (*mPendingProfiles)[mex::NormalizeSkeletonKey(p.skeletonPath)] = p;
    }
    this->BuildUi();
    this->LoadArchiveSkeletonList(initialSkeletonKey);
    this->ApplyLayoutAndScale();
}

DlgMotionSelector::~DlgMotionSelector() {
    this->!DlgMotionSelector();
}

DlgMotionSelector::!DlgMotionSelector() {
    if (mSkeletonPath)     { delete mSkeletonPath;     mSkeletonPath     = nullptr; }
    if (mEntries)          { delete mEntries;          mEntries          = nullptr; }
    if (mSelectedMask)     { delete mSelectedMask;     mSelectedMask     = nullptr; }
    if (mVisibleIndices)   { delete mVisibleIndices;   mVisibleIndices   = nullptr; }
    if (mArchiveSkeletons) { delete mArchiveSkeletons; mArchiveSkeletons = nullptr; }
    if (mPendingProfiles)  { delete mPendingProfiles;  mPendingProfiles  = nullptr; }
    if (mToolTip)          { delete mToolTip;          mToolTip          = nullptr; }
    if (mFontTitle)        { delete mFontTitle;        mFontTitle        = nullptr; }
    if (mFontSec)          { delete mFontSec;          mFontSec          = nullptr; }
    if (mFontMono)         { delete mFontMono;         mFontMono         = nullptr; }
    if (mFontSmall)        { delete mFontSmall;        mFontSmall        = nullptr; }
}

void DlgMotionSelector::OnHandleCreated(EventArgs^ e) {
    Form::OnHandleCreated(e);
    DarkTitleBar::ApplyToForm(this);
    if (mTreeGroups != nullptr) {
        DarkTitleBar::ApplyDarkExplorerTheme(mTreeGroups);
    }
    if (mLvClips != nullptr) {
        DarkTitleBar::ApplyDarkExplorerTheme(mLvClips);
    }
}

void DlgMotionSelector::OnResize(EventArgs^ e) {
    Form::OnResize(e);
    if (mPnlHeader != nullptr && this->ClientSize.Width > 200 && this->ClientSize.Height > 200) {
        this->ApplyLayoutAndScale();
    }
}

void DlgMotionSelector::CopySelectedMask(MyArray<bool>& outMask) {
    if (mSelectedMask) {
        outMask = *mSelectedMask;
    } else {
        outMask.clear();
    }
}

void DlgMotionSelector::CopySelectedIndices(MyArray<size_t>& outIndices) {
    outIndices.clear();
    if (!mEntries || !mSelectedMask) return;
    const size_t n = (std::min)(mEntries->size(), mSelectedMask->size());
    for (size_t i = 0; i < n; ++i) {
        if ((*mSelectedMask)[i]) {
            outIndices.push_back((*mEntries)[i].motionIdx);
        }
    }
}

bool DlgMotionSelector::SavedToSkeletonProfile() {
    return mSavedProfile;
}

void DlgMotionSelector::BuildUi() {
    this->Name = L"DlgMotionSelector";
    this->Text = mArchiveMode
        ? TMs(L"MetroEX Studio — Skeleton Animation Array Profiles", L"MetroEX Studio — Профили массивов анимаций скелетов")
        : TMs(L"MetroEX Studio — Select Animations", L"MetroEX Studio — Выбор анимаций модели");
    this->FormBorderStyle = System::Windows::Forms::FormBorderStyle::Sizable;
    this->StartPosition = FormStartPosition::CenterParent;
    this->ShowInTaskbar = false;
    this->BackColor = MetroTheme::SurfaceBase;
    this->ForeColor = MetroTheme::TextPrimary;

    mToolTip = gcnew ToolTip();
    mToolTip->AutoPopDelay = 15000;
    mToolTip->InitialDelay = 300;
    mToolTip->ReshowDelay  = 120;
    mToolTip->ShowAlways   = true;

    mFontTitle = gcnew System::Drawing::Font(L"Bahnschrift Condensed", MetroTheme::SF(13.0f), FontStyle::Bold);
    mFontSec   = gcnew System::Drawing::Font(L"Bahnschrift Condensed", MetroTheme::SF(9.8f), FontStyle::Bold);
    mFontMono  = gcnew System::Drawing::Font(L"Consolas", MetroTheme::SF(8.6f), FontStyle::Regular);
    mFontSmall = gcnew System::Drawing::Font(L"Segoe UI", MetroTheme::SF(8.5f), FontStyle::Regular);

    // Header
    mPnlHeader = gcnew Panel();
    mPnlHeader->Name = L"pnlMotionSelHdr";
    mPnlHeader->BackColor = MetroTheme::SurfacePanel;
    mPnlHeader->Paint += gcnew PaintEventHandler(this, &DlgMotionSelector::OnHeaderPaint);
    mToolTip->SetToolTip(mPnlHeader, TMs(
        L"Deterministic animation selector: pick exact folders, name prefixes, engine properties, or individual clips — zero black-box auto-guesses.",
        L"Детерминированный выбор анимаций: отмечайте точные папки VFS, префиксы имён, свойства движка или отдельные клипы без скрытых эвристик."));
    this->Controls->Add(mPnlHeader);

    // Archive Skeleton Row (Archive Mode only)
    mPnlArchiveRow = gcnew Panel();
    mPnlArchiveRow->Name = L"pnlMotionSelArchiveRow";
    mPnlArchiveRow->BackColor = MetroTheme::SurfaceElevated;
    mPnlArchiveRow->Visible = mArchiveMode;
    this->Controls->Add(mPnlArchiveRow);

    mLblArchiveSkel = gcnew Label();
    mLblArchiveSkel->Name = L"lblArchiveSkel";
    mLblArchiveSkel->Text = TMs(L"Skeleton array:", L"Массив скелета:");
    mLblArchiveSkel->AutoSize = true;
    mLblArchiveSkel->UseMnemonic = false;
    mLblArchiveSkel->ForeColor = MetroTheme::AccentHover;
    mPnlArchiveRow->Controls->Add(mLblArchiveSkel);

    mCmbArchiveSkel = gcnew DarkComboBox();
    mCmbArchiveSkel->Name = L"cmbArchiveSkel";
    mCmbArchiveSkel->DropDownStyle = ComboBoxStyle::DropDownList;
    mCmbArchiveSkel->SelectedIndexChanged += gcnew EventHandler(this, &DlgMotionSelector::OnArchiveSkeletonChanged);
    mToolTip->SetToolTip(mCmbArchiveSkel, TMs(
        L"Select any .skeleton.bin array discovered in the opened Metro archive to configure its default export clip profile.",
        L"Выберите любой скелетный массив (.skeleton.bin) из открытого архива Metro, чтобы настроить для него профиль выгружаемых анимаций."));
    mPnlArchiveRow->Controls->Add(mCmbArchiveSkel);

    mBtnResetProfile = gcnew Button();
    mBtnResetProfile->Name = L"btnResetSkelProfile";
    mBtnResetProfile->Text = TMs(L"Reset Profile", L"Сбросить профиль");
    mBtnResetProfile->UseMnemonic = false;
    mBtnResetProfile->Click += gcnew EventHandler(this, &DlgMotionSelector::OnResetProfileClick);
    mToolTip->SetToolTip(mBtnResetProfile, TMs(
        L"Clear saved selection rules for this skeleton array (reverts to default threshold behavior).",
        L"Удалить сохранённый профиль выбора для этого скелета (вернётся поведение по умолчанию)."));
    mPnlArchiveRow->Controls->Add(mBtnResetProfile);

    // Toolbar
    mPnlToolbar = gcnew Panel();
    mPnlToolbar->Name = L"pnlMotionSelToolbar";
    mPnlToolbar->BackColor = MetroTheme::SurfaceBase;
    this->Controls->Add(mPnlToolbar);

    mLblGroupMode = gcnew Label();
    mLblGroupMode->Name = L"lblMotionGroupMode";
    mLblGroupMode->Text = TMs(L"Tree view:", L"Дерево:");
    mLblGroupMode->AutoSize = true;
    mLblGroupMode->UseMnemonic = false;
    mPnlToolbar->Controls->Add(mLblGroupMode);

    mCmbGroupMode = gcnew DarkComboBox();
    mCmbGroupMode->Name = L"cmbMotionGroupMode";
    mCmbGroupMode->DropDownStyle = ComboBoxStyle::DropDownList;
    mCmbGroupMode->Items->Add(TMs(L"VFS Folders", L"Папки VFS"));
    mCmbGroupMode->Items->Add(TMs(L"Name Prefixes", L"Префиксы имён"));
    mCmbGroupMode->Items->Add(TMs(L"Engine Properties", L"Свойства движка"));
    mCmbGroupMode->SelectedIndex = 0;
    mCmbGroupMode->SelectedIndexChanged += gcnew EventHandler(this, &DlgMotionSelector::OnGroupModeChanged);
    mToolTip->SetToolTip(mCmbGroupMode, TMs(
        L"Choose how the left tree groups animations:\n- VFS Folders: exact content\\motions\\ subfolders (e.g. human\\ai, human\\face)\n- Name Prefixes: first lexical prefix before '_' (ideal for flat 1,200-clip hud\\hand: ak_*, ashot_*, duplet_*)\n- Engine Properties: Body, Face, XForm Root Motion, Looped, Delta, Legacy 30fps, Patched, Chunk 34.",
        L"Способ группировки дерева слева:\n• Папки VFS — реальная структура папок content\\motions\\ (например human\\ai, human\\face)\n• Префиксы имён — группировка по префиксу до '_' (незаменимо для плоской папки hud\\hand: ak_*, ashot_*, duplet_*)\n• Свойства движка — Тело, Лицо, Root Motion (XForm), Зацикленные, Delta, Legacy 30fps, Патченные, Chunk 34."));
    mPnlToolbar->Controls->Add(mCmbGroupMode);

    mLblSearch = gcnew Label();
    mLblSearch->Name = L"lblMotionSearch";
    mLblSearch->Text = TMs(L"Filter:", L"Поиск:");
    mLblSearch->AutoSize = true;
    mLblSearch->UseMnemonic = false;
    mPnlToolbar->Controls->Add(mLblSearch);

    mTxtSearch = gcnew TextBox();
    mTxtSearch->Name = L"txtMotionSearch";
    mTxtSearch->BorderStyle = BorderStyle::FixedSingle;
    mTxtSearch->TextChanged += gcnew EventHandler(this, &DlgMotionSelector::OnSearchTextChanged);
    mToolTip->SetToolTip(mTxtSearch, TMs(
        L"Filter clips by substring or wildcard masks separated by ';' or ','. Examples: 'reload', '*walk*; *run*', 'ak_*'.",
        L"Фильтр по подстроке или wildcard-маскам через ';' или ','. Примеры: reload, *walk*; *run*, ak_*."));
    mPnlToolbar->Controls->Add(mTxtSearch);

    mBtnClearSearch = gcnew Button();
    mBtnClearSearch->Name = L"btnClearMotionSearch";
    mBtnClearSearch->Text = L"×";
    mBtnClearSearch->UseMnemonic = false;
    mBtnClearSearch->Click += gcnew EventHandler(this, &DlgMotionSelector::OnClearSearchClick);
    mToolTip->SetToolTip(mBtnClearSearch, TMs(L"Clear search filter.", L"Очистить строку поиска."));
    mPnlToolbar->Controls->Add(mBtnClearSearch);

    mChkCheckedOnly = gcnew CheckBox();
    mChkCheckedOnly->Name = L"chkMotionCheckedOnly";
    mChkCheckedOnly->Text = TMs(L"Checked only", L"Только отмеченные");
    mChkCheckedOnly->AutoSize = true;
    mChkCheckedOnly->UseMnemonic = false;
    mChkCheckedOnly->CheckedChanged += gcnew EventHandler(this, &DlgMotionSelector::OnCheckedOnlyChanged);
    mToolTip->SetToolTip(mChkCheckedOnly, TMs(
        L"Show only clips that are currently checked for export.",
        L"Показать в списке справа только те клипы, которые уже отмечены галочкой."));
    mPnlToolbar->Controls->Add(mChkCheckedOnly);

    // Body 2-pane container
    mPnlBody = gcnew Panel();
    mPnlBody->Name = L"pnlMotionSelBody";
    mPnlBody->BackColor = MetroTheme::SurfaceBase;
    this->Controls->Add(mPnlBody);

    mPnlLeftBorder = gcnew Panel();
    mPnlLeftBorder->Name = L"pnlMotionTreeBorder";
    mPnlLeftBorder->BackColor = MetroTheme::BorderSubtle;
    mPnlLeftBorder->Padding = System::Windows::Forms::Padding(1);
    mPnlBody->Controls->Add(mPnlLeftBorder);

    mTreeGroups = gcnew TreeView();
    mTreeGroups->Name = L"tvMotionGroups";
    mTreeGroups->Dock = DockStyle::Fill;
    mTreeGroups->BorderStyle = BorderStyle::None;
    mTreeGroups->CheckBoxes = true;
    mTreeGroups->HideSelection = false;
    mTreeGroups->ShowLines = true;
    mTreeGroups->ShowPlusMinus = true;
    mTreeGroups->Font = mFontMono;
    mTreeGroups->BackColor = Color::FromArgb(14, 13, 12);
    mTreeGroups->ForeColor = MetroTheme::TextPrimary;
    mTreeGroups->AfterSelect += gcnew TreeViewEventHandler(this, &DlgMotionSelector::OnTreeAfterSelect);
    mTreeGroups->AfterCheck  += gcnew TreeViewEventHandler(this, &DlgMotionSelector::OnTreeAfterCheck);
    mToolTip->SetToolTip(mTreeGroups, TMs(
        L"Click a folder/group name to filter the right list. Toggle its checkbox to check/uncheck ALL clips in that group at once.",
        L"Нажмите на папку или группу, чтобы отфильтровать список справа. Поставьте/снимите галочку у ветки, чтобы отметить или снять сразу ВСЕ клипы в этой группе."));
    mPnlLeftBorder->Controls->Add(mTreeGroups);

    mPnlRight = gcnew Panel();
    mPnlRight->Name = L"pnlMotionRight";
    mPnlRight->BackColor = MetroTheme::SurfaceBase;
    mPnlBody->Controls->Add(mPnlRight);

    mPnlBatchBar = gcnew Panel();
    mPnlBatchBar->Name = L"pnlMotionBatchBar";
    mPnlBatchBar->BackColor = MetroTheme::SurfaceBase;
    mPnlRight->Controls->Add(mPnlBatchBar);

    mBtnCheckVis = gcnew Button();
    mBtnCheckVis->Name = L"btnMotionCheckShown";
    mBtnCheckVis->Text = TMs(L"+ Shown", L"+ Показанные");
    mBtnCheckVis->UseMnemonic = false;
    mBtnCheckVis->Font = mFontSmall;
    mBtnCheckVis->Click += gcnew EventHandler(this, &DlgMotionSelector::OnCheckVisibleClick);
    mToolTip->SetToolTip(mBtnCheckVis, TMs(
        L"Check all clips currently visible in the right list (respects active folder and search filter).",
        L"Отметить галочкой все клипы, видимые сейчас в списке справа (с учётом выбранной папки и поиска)."));
    mPnlBatchBar->Controls->Add(mBtnCheckVis);

    mBtnUncheckVis = gcnew Button();
    mBtnUncheckVis->Name = L"btnMotionUncheckShown";
    mBtnUncheckVis->Text = TMs(L"- Shown", L"− Показанные");
    mBtnUncheckVis->UseMnemonic = false;
    mBtnUncheckVis->Font = mFontSmall;
    mBtnUncheckVis->Click += gcnew EventHandler(this, &DlgMotionSelector::OnUncheckVisibleClick);
    mToolTip->SetToolTip(mBtnUncheckVis, TMs(
        L"Uncheck all clips currently visible in the right list.",
        L"Снять галочки со всех клипов, видимых сейчас в списке справа."));
    mPnlBatchBar->Controls->Add(mBtnUncheckVis);

    mBtnInvertVis = gcnew Button();
    mBtnInvertVis->Name = L"btnMotionInvertShown";
    mBtnInvertVis->Text = TMs(L"Invert", L"Инверт.");
    mBtnInvertVis->UseMnemonic = false;
    mBtnInvertVis->Font = mFontSmall;
    mBtnInvertVis->Click += gcnew EventHandler(this, &DlgMotionSelector::OnInvertVisibleClick);
    mToolTip->SetToolTip(mBtnInvertVis, TMs(
        L"Invert selection for all clips currently shown in the right list.",
        L"Инвертировать отметки у всех клипов, показанных в списке справа."));
    mPnlBatchBar->Controls->Add(mBtnInvertVis);

    mBtnClearAll = gcnew Button();
    mBtnClearAll->Name = L"btnMotionClearAll";
    mBtnClearAll->Text = TMs(L"Clear All", L"Сброс");
    mBtnClearAll->UseMnemonic = false;
    mBtnClearAll->Font = mFontSmall;
    mBtnClearAll->Click += gcnew EventHandler(this, &DlgMotionSelector::OnClearAllClick);
    mToolTip->SetToolTip(mBtnClearAll, TMs(
        L"Clear every checked clip across the entire skeleton array.",
        L"Снять отметки со всех клипов всего массива скелета."));
    mPnlBatchBar->Controls->Add(mBtnClearAll);

    mLblVisibleCount = gcnew Label();
    mLblVisibleCount->Name = L"lblMotionVisibleCount";
    mLblVisibleCount->Font = mFontMono;
    mLblVisibleCount->ForeColor = MetroTheme::TextSecondary;
    mLblVisibleCount->TextAlign = ContentAlignment::MiddleRight;
    mLblVisibleCount->UseMnemonic = false;
    mPnlBatchBar->Controls->Add(mLblVisibleCount);

    mPnlListBorder = gcnew Panel();
    mPnlListBorder->Name = L"pnlMotionListBorder";
    mPnlListBorder->BackColor = MetroTheme::BorderSubtle;
    mPnlListBorder->Padding = System::Windows::Forms::Padding(1);
    mPnlRight->Controls->Add(mPnlListBorder);

    mLvClips = gcnew ListView();
    mLvClips->Name = L"lvMotionClips";
    mLvClips->Dock = DockStyle::Fill;
    mLvClips->BorderStyle = BorderStyle::None;
    mLvClips->View = View::Details;
    mLvClips->FullRowSelect = true;
    mLvClips->MultiSelect = false;
    mLvClips->HideSelection = false;
    mLvClips->VirtualMode = true;
    mLvClips->OwnerDraw = true;
    mLvClips->Font = mFontMono;
    mLvClips->BackColor = Color::FromArgb(14, 13, 12);
    mLvClips->ForeColor = MetroTheme::TextPrimary;
    mLvClips->Columns->Add(L"✓", MSc(32));
    mLvClips->Columns->Add(TMs(L"Clip Name", L"Имя клипа"), MSc(220));
    mLvClips->Columns->Add(TMs(L"VFS Folder", L"Папка VFS"), MSc(150));
    mLvClips->Columns->Add(TMs(L"Dur", L"Длит."), MSc(58));
    mLvClips->Columns->Add(TMs(L"Flags", L"Флаги"), MSc(110));
    mLvClips->RetrieveVirtualItem += gcnew RetrieveVirtualItemEventHandler(this, &DlgMotionSelector::OnListRetrieveVirtualItem);
    mLvClips->MouseDown           += gcnew MouseEventHandler(this, &DlgMotionSelector::OnListMouseDown);
    mLvClips->KeyDown             += gcnew KeyEventHandler(this, &DlgMotionSelector::OnListKeyDown);
    mLvClips->SelectedIndexChanged += gcnew EventHandler(this, &DlgMotionSelector::OnListSelectedIndexChanged);
    mToolTip->SetToolTip(mLvClips, mArchiveMode
        ? TMs(L"Click the checkbox column (or press Space) to include/exclude any animation clip.",
              L"Нажмите на столбец галочки (или Пробел), чтобы отметить или снять клип.")
        : TMs(L"Click the checkbox column (or press Space) to include/exclude a clip. Click a clip name to preview it live in the 3D viewport!",
              L"Нажмите на столбец галочки (или Пробел), чтобы отметить клип. Клик по имени клипа сразу проигрывает его в 3D-вьюпорте!"));
    mPnlListBorder->Controls->Add(mLvClips);

    // Footer
    mPnlFooter = gcnew Panel();
    mPnlFooter->Name = L"pnlMotionSelFooter";
    mPnlFooter->BackColor = MetroTheme::SurfacePanel;
    this->Controls->Add(mPnlFooter);

    mLblStats = gcnew Label();
    mLblStats->Name = L"lblMotionSelStats";
    mLblStats->Font = mFontMono;
    mLblStats->ForeColor = MetroTheme::AccentHover;
    mLblStats->AutoSize = true;
    mLblStats->UseMnemonic = false;
    mPnlFooter->Controls->Add(mLblStats);

    mChkSaveProfile = gcnew CheckBox();
    mChkSaveProfile->Name = L"chkSaveSkelProfile";
    mChkSaveProfile->AutoSize = true;
    mChkSaveProfile->UseMnemonic = false;
    mChkSaveProfile->Visible = !mArchiveMode;
    mChkSaveProfile->Checked = false;
    mChkSaveProfile->Text = TMs(L"Save as skeleton array profile", L"Запомнить как профиль массива скелета");
    mToolTip->SetToolTip(mChkSaveProfile, TMs(
        L"Saves this exact selection (compressed into Folder + Include + Exclude rules) to settings.mex for this .skeleton.bin so all models sharing this skeleton automatically reuse it.",
        L"Сохраняет выбранный набор (в компактном виде Папки + Включения + Исключения) в settings.mex для данного .skeleton.bin — все модели на этом скелете будут автоматически использовать этот набор."));
    mPnlFooter->Controls->Add(mChkSaveProfile);

    mBtnCancel = gcnew Button();
    mBtnCancel->Name = L"btnMotionSelCancel";
    mBtnCancel->Text = TMs(L"Cancel", L"Отмена");
    mBtnCancel->UseMnemonic = false;
    mBtnCancel->Click += gcnew EventHandler(this, &DlgMotionSelector::OnCancelClick);
    mToolTip->SetToolTip(mBtnCancel, TMs(L"Close without saving selection changes.", L"Закрыть окно без сохранения изменений."));
    mPnlFooter->Controls->Add(mBtnCancel);

    mBtnApply = gcnew Button();
    mBtnApply->Name = L"btnMotionSelApply";
    mBtnApply->Tag = L"accent";
    mBtnApply->Text = mArchiveMode ? TMs(L"Save Profiles", L"Сохранить профили") : TMs(L"Apply", L"Применить");
    mBtnApply->UseMnemonic = false;
    mBtnApply->Click += gcnew EventHandler(this, &DlgMotionSelector::OnApplyClick);
    mToolTip->SetToolTip(mBtnApply, mArchiveMode
        ? TMs(L"Save all modified skeleton array profiles to settings.mex.",
              L"Сохранить все настроенные профили массивов скелетов в settings.mex.")
        : TMs(L"Apply selected clips for this model (and save skeleton profile if checked).",
              L"Применить выбранный набор клипов для текущей модели (и сохранить профиль скелета, если стоит галочка)."));
    mPnlFooter->Controls->Add(mBtnApply);

    this->AcceptButton = mBtnApply;
    this->CancelButton = mBtnCancel;

    MetroTheme::Apply(this);
    // Attach custom owner-draw AFTER MetroTheme::Apply so our vector checkbox & accent subitem painter runs last
    mLvClips->DrawSubItem += gcnew DrawListViewSubItemEventHandler(this, &DlgMotionSelector::OnListDrawSubItem);
    mTreeGroups->BackColor = Color::FromArgb(14, 13, 12);
    mLvClips->BackColor    = Color::FromArgb(14, 13, 12);
    mLblStats->ForeColor   = MetroTheme::AccentHover;
    mLblArchiveSkel->ForeColor = MetroTheme::AccentHover;

    // Default responsive size clamped cleanly to current screen
    System::Drawing::Rectangle wa(0, 0, 1920, 1040);
    try {
        Screen^ scr = Screen::FromControl(this);
        if (scr != nullptr) wa = scr->WorkingArea;
    } catch (...) {}
    const int initW = (std::min)(wa.Width - 80, (std::max)(MSc(880), 760));
    const int initH = (std::min)(wa.Height - 80, (std::max)(MSc(600), 520));
    this->MinimumSize = System::Drawing::Size(640, 440);
    this->ClientSize = System::Drawing::Size(initW, initH);
}

void DlgMotionSelector::ApplyLayoutAndScale() {
    const int dlgW = this->ClientSize.Width;
    const int dlgH = this->ClientSize.Height;
    const int pad  = MSc(10);
    const int hdrH = MSc(48);

    mPnlHeader->SetBounds(0, 0, dlgW, hdrH);
    int y = hdrH;

    if (mArchiveMode) {
        const int archH = (std::max)(34, MSc(38));
        mPnlArchiveRow->SetBounds(0, y, dlgW, archH);
        const int lblW = TextRenderer::MeasureText(mLblArchiveSkel->Text, mLblArchiveSkel->Font).Width + MSc(8);
        const int rstW = (std::max)(MSc(120), TextRenderer::MeasureText(mBtnResetProfile->Text, mBtnResetProfile->Font).Width + MSc(20));
        const int cmbH = (std::max)(23, MSc(25));
        const int cy   = (archH - cmbH) / 2;
        mLblArchiveSkel->Location = System::Drawing::Point(pad, (archH - mLblArchiveSkel->Height) / 2);
        mBtnResetProfile->SetBounds(dlgW - pad - rstW, cy, rstW, cmbH);
        const int cmbX = pad + lblW + MSc(4);
        const int cmbW = (std::max)(MSc(180), mBtnResetProfile->Left - MSc(8) - cmbX);
        mCmbArchiveSkel->SetBounds(cmbX, cy, cmbW, cmbH);
        y += archH;
    }

    // Toolbar
    const int tbH = (std::max)(34, MSc(38));
    mPnlToolbar->SetBounds(0, y, dlgW, tbH);
    {
        const int ctrlH = (std::max)(23, MSc(25));
        const int cy    = (tbH - ctrlH) / 2;
        int tx = pad;
        mLblGroupMode->Location = System::Drawing::Point(tx, (tbH - mLblGroupMode->Height) / 2);
        tx += TextRenderer::MeasureText(mLblGroupMode->Text, mLblGroupMode->Font).Width + MSc(6);

        const int gmW = (std::max)(MSc(145), MSc(155));
        mCmbGroupMode->SetBounds(tx, cy, gmW, ctrlH);
        tx += gmW + MSc(12);

        mLblSearch->Location = System::Drawing::Point(tx, (tbH - mLblSearch->Height) / 2);
        tx += TextRenderer::MeasureText(mLblSearch->Text, mLblSearch->Font).Width + MSc(6);

        const int chkW = TextRenderer::MeasureText(mChkCheckedOnly->Text, mChkCheckedOnly->Font).Width + MSc(26);
        mChkCheckedOnly->Location = System::Drawing::Point(dlgW - pad - chkW, (tbH - mChkCheckedOnly->Height) / 2);

        const int clrSz = ctrlH;
        const int clrX  = mChkCheckedOnly->Left - MSc(10) - clrSz;
        mBtnClearSearch->SetBounds(clrX, cy, clrSz, ctrlH);

        const int srchW = (std::max)(MSc(100), clrX - MSc(4) - tx);
        mTxtSearch->SetBounds(tx, cy + MSc(1), srchW, ctrlH - MSc(2));
    }
    y += tbH;

    // Footer height
    const int footH = mArchiveMode ? (std::max)(46, MSc(50)) : (std::max)(58, MSc(64));
    mPnlFooter->SetBounds(0, dlgH - footH, dlgW, footH);
    {
        const int btnH = (std::max)(26, MSc(30));
        const int btnY = (footH - btnH) / 2;
        const int appW = (std::max)(MSc(142), TextRenderer::MeasureText(mBtnApply->Text, mBtnApply->Font).Width + MSc(28));
        const int canW = (std::max)(MSc(86), TextRenderer::MeasureText(mBtnCancel->Text, mBtnCancel->Font).Width + MSc(24));
        mBtnApply->SetBounds(dlgW - pad - appW, btnY, appW, btnH);
        mBtnCancel->SetBounds(mBtnApply->Left - MSc(8) - canW, btnY, canW, btnH);

        if (mArchiveMode) {
            mLblStats->Location = System::Drawing::Point(pad, (footH - mLblStats->Height) / 2);
        } else {
            mLblStats->Location = System::Drawing::Point(pad, MSc(8));
            mChkSaveProfile->Location = System::Drawing::Point(pad, mLblStats->Bottom + MSc(4));
        }
    }

    // Body 2-pane layout
    const int bodyH = (std::max)(120, dlgH - footH - y - MSc(6));
    mPnlBody->SetBounds(pad, y, dlgW - pad * 2, bodyH);
    const int bw = mPnlBody->Width;
    const int splitGap = MSc(8);
    const int leftW = (std::max)(MSc(200), scast<int>(bw * 0.30));
    const int rightX = leftW + splitGap;
    const int rightW = (std::max)(MSc(280), bw - rightX);

    mPnlLeftBorder->SetBounds(0, 0, leftW, bodyH);
    mPnlRight->SetBounds(rightX, 0, rightW, bodyH);

    // Batch bar on top of right pane
    const int batchH = (std::max)(26, MSc(28));
    mPnlBatchBar->SetBounds(0, 0, rightW, batchH);
    {
        int bx = 0;
        PlaceBatchButton(mBtnCheckVis, 68, batchH, bx);
        PlaceBatchButton(mBtnUncheckVis, 68, batchH, bx);
        PlaceBatchButton(mBtnInvertVis, 56, batchH, bx);
        PlaceBatchButton(mBtnClearAll, 56, batchH, bx);
        const int lblLeft = bx + MSc(4);
        mLblVisibleCount->SetBounds(lblLeft, 0, (std::max)(MSc(40), rightW - lblLeft), batchH - MSc(2));
    }

    mPnlListBorder->SetBounds(0, batchH + MSc(4), rightW, (std::max)(60, bodyH - batchH - MSc(4)));

    // Proportion columns cleanly inside ListView without horizontal overflow
    const int lvInnerW = (std::max)(200, mPnlListBorder->Width - 2 - SystemInformation::VerticalScrollBarWidth - 4);
    const int c0 = MSc(30);
    const int c3 = MSc(56);
    const int c4 = MSc(134);
    const int rem = (std::max)(120, lvInnerW - c0 - c3 - c4);
    const int c1 = scast<int>(rem * 0.62);
    const int c2 = (std::max)(60, rem - c1);
    if (mLvClips->Columns->Count == 5) {
        mLvClips->Columns[0]->Width = c0;
        mLvClips->Columns[1]->Width = c1;
        mLvClips->Columns[2]->Width = c2;
        mLvClips->Columns[3]->Width = c3;
        mLvClips->Columns[4]->Width = c4;
    }
}

void DlgMotionSelector::LoadFromModel(MetroModel* model, const MyArray<bool>* initialMask) {
    mEntries->clear();
    mSelectedMask->clear();
    mSkeletonPath->clear();
    if (!model) return;

    *mSkeletonPath = mex::NormalizeSkeletonKey(model->GetSkeletonPath());
    *mEntries = mex::BuildMotionCatalogFromModel(model);
    mSelectedMask->assign(mEntries->size(), false);

    if (initialMask && initialMask->size() == mEntries->size()) {
        *mSelectedMask = *initialMask;
    } else if (const mex::SkeletonMotionProfile* prof = MEXSettings::Get().FindSkeletonMotionProfile(*mSkeletonPath)) {
        *mSelectedMask = prof->ResolveMask(*mEntries);
    }

    const CharString shortSkel = SkelShortName(*mSkeletonPath);
    if (!shortSkel.empty()) {
        mChkSaveProfile->Text = TMs(L"Save as skeleton array profile: ", L"Запомнить как профиль массива: ") + Utf8Net(shortSkel);
        mChkSaveProfile->Visible = true;
    } else {
        mChkSaveProfile->Visible = false;
    }
}

void DlgMotionSelector::LoadArchiveSkeletonList(const CharString& initialSkeletonKey) {
    mSuppressEvents = true;
    mArchiveSkeletons->clear();
    mCmbArchiveSkel->Items->Clear();

    *mArchiveSkeletons = mex::DiscoverArchiveSkeletons(MetroFileSystem::Get());
    const CharString targetKey = mex::NormalizeSkeletonKey(initialSkeletonKey);
    int selectIdx = 0;

    for (size_t i = 0; i < mArchiveSkeletons->size(); ++i) {
        const mex::SkeletonCatalogEntry& e = (*mArchiveSkeletons)[i];
        const auto pit = mPendingProfiles->find(e.skeletonPath);
        const bool hasProf = (pit != mPendingProfiles->end() && !pit->second.IsEmpty());
        String^ badge = hasProf ? L"★ " : L"  ";
        String^ item = badge + Utf8Net(e.displayName) + L"  [" +
                       scast<int>(e.estimatedClipCount).ToString() +
                       TMs(L" clips, ", L" клип., ") +
                       scast<int>(e.numFolders).ToString() +
                       TMs(L" fld]", L" пап.]");
        mCmbArchiveSkel->Items->Add(item);
        if (!targetKey.empty() && e.skeletonPath == targetKey) {
            selectIdx = scast<int>(i);
        }
    }

    mSuppressEvents = false;
    if (mCmbArchiveSkel->Items->Count > 0) {
        mCmbArchiveSkel->SelectedIndex = selectIdx;
        this->LoadArchiveSkeletonByIndex(selectIdx);
    } else {
        this->RebuildTreeAndFilter();
    }
}

void DlgMotionSelector::CommitPendingArchiveProfileToMap() {
    if (!mArchiveMode || mSkeletonPath->empty() || !mEntries || !mSelectedMask) return;
    mex::SkeletonMotionProfile compact = mex::SkeletonMotionProfile::BuildCompactFromMask(*mSkeletonPath, *mEntries, *mSelectedMask);
    if (compact.IsEmpty()) {
        mPendingProfiles->erase(*mSkeletonPath);
    } else {
        (*mPendingProfiles)[*mSkeletonPath] = std::move(compact);
    }
    // Update ★ star indicator in combo box item
    if (mCurrentArchiveIdx >= 0 && scast<size_t>(mCurrentArchiveIdx) < mArchiveSkeletons->size() &&
        mCurrentArchiveIdx < mCmbArchiveSkel->Items->Count) {
        const mex::SkeletonCatalogEntry& e = (*mArchiveSkeletons)[scast<size_t>(mCurrentArchiveIdx)];
        const auto pit = mPendingProfiles->find(e.skeletonPath);
        const bool hasProf = (pit != mPendingProfiles->end() && !pit->second.IsEmpty());
        String^ item = (hasProf ? L"★ " : L"  ") + Utf8Net(e.displayName) + L"  [" +
                       scast<int>(e.estimatedClipCount).ToString() +
                       TMs(L" clips, ", L" клип., ") +
                       scast<int>(e.numFolders).ToString() +
                       TMs(L" fld]", L" пап.]");
        mSuppressEvents = true;
        mCmbArchiveSkel->Items[mCurrentArchiveIdx] = item;
        mSuppressEvents = false;
    }
}

void DlgMotionSelector::LoadArchiveSkeletonByIndex(int catalogIdx) {
    if (catalogIdx < 0 || scast<size_t>(catalogIdx) >= mArchiveSkeletons->size()) return;
    if (mCurrentArchiveIdx >= 0) {
        this->CommitPendingArchiveProfileToMap();
    }

    mCurrentArchiveIdx = catalogIdx;
    const mex::SkeletonCatalogEntry& skel = (*mArchiveSkeletons)[scast<size_t>(catalogIdx)];
    *mSkeletonPath = skel.skeletonPath;
    *mEntries = mex::LoadSkeletonMotionCatalog(MetroFileSystem::Get(), skel.skeletonPath);
    mSelectedMask->assign(mEntries->size(), false);

    const auto pit = mPendingProfiles->find(*mSkeletonPath);
    if (pit != mPendingProfiles->end() && !pit->second.IsEmpty()) {
        *mSelectedMask = pit->second.ResolveMask(*mEntries);
    }

    mActiveNodeKey = String::Empty;
    this->RebuildTreeAndFilter();
    mPnlHeader->Invalidate();
}

void DlgMotionSelector::RebuildTreeAndFilter() {
    this->RebuildTree();
    this->RebuildFilteredList();
    this->UpdateStatsAndButtons();
}

void DlgMotionSelector::RebuildTree() {
    mSuppressEvents = true;
    mTreeGroups->BeginUpdate();
    mTreeGroups->Nodes->Clear();

    TreeNode^ root = gcnew TreeNode(TMs(L"All Clips", L"Все клипы"));
    root->Tag = String::Empty;
    mTreeGroups->Nodes->Add(root);

    if (mGroupMode == 0) {
        // Group by VFS folder path (hierarchical tree)
        MyDict<CharString, size_t> folderTotals;
        for (const auto& e : *mEntries) {
            folderTotals[e.folderRel]++;
        }
        MyArray<CharString> folders;
        folders.reserve(folderTotals.size());
        for (const auto& kv : folderTotals) folders.push_back(kv.first);
        std::sort(folders.begin(), folders.end());

        auto nodeMap = gcnew System::Collections::Generic::Dictionary<String^, TreeNode^>(StringComparer::OrdinalIgnoreCase);
        for (const CharString& f : folders) {
            String^ fKey = Utf8Net(f);
            cli::array<wchar_t>^ seps = gcnew cli::array<wchar_t>{ L'\\' };
            cli::array<String^>^ segs = fKey->Split(seps, StringSplitOptions::RemoveEmptyEntries);
            TreeNode^ parent = root;
            String^ acc = String::Empty;
            for (int s = 0; s < segs->Length; ++s) {
                acc = (acc->Length == 0) ? segs[s] : (acc + L"\\" + segs[s]);
                TreeNode^ found = nullptr;
                if (!nodeMap->TryGetValue(acc, found)) {
                    found = gcnew TreeNode(segs[s]);
                    found->Tag = L"dir:" + acc;
                    parent->Nodes->Add(found);
                    nodeMap[acc] = found;
                }
                parent = found;
            }
        }
    } else if (mGroupMode == 1) {
        // Group by lexical name prefix (ak_*, ashot_*, free_*, etc.)
        MyDict<CharString, size_t> prefCounts;
        for (const auto& e : *mEntries) {
            prefCounts[e.prefixGroup]++;
        }
        MyArray<std::pair<CharString, size_t>> sorted(prefCounts.begin(), prefCounts.end());
        std::sort(sorted.begin(), sorted.end(), ComparePrefixCountDesc);
        for (const auto& kv : sorted) {
            TreeNode^ n = gcnew TreeNode(Utf8Net(kv.first) + L"_*");
            n->Tag = L"pref:" + Utf8Net(kv.first);
            root->Nodes->Add(n);
        }
    } else {
        // Group by deterministic engine properties
        for (const MotionPropBucketDef& pd : kMotionPropBuckets) {
            size_t cnt = 0;
            for (const auto& e : *mEntries) {
                if (MatchesPropertyBucket(e, pd.key)) ++cnt;
            }
            if (cnt > 0) {
                TreeNode^ n = gcnew TreeNode(TMs(pd.en, pd.ru));
                n->Tag = Utf8Net(pd.key);
                root->Nodes->Add(n);
            }
        }
    }

    root->Expand();
    if (root->Nodes->Count == 1) {
        root->Nodes[0]->Expand();
    }
    mTreeGroups->SelectedNode = root;
    mActiveNodeKey = String::Empty;
    mTreeGroups->EndUpdate();
    mSuppressEvents = false;
    this->RefreshTreeNodeLabels();
}

bool DlgMotionSelector::EntryMatchesSelectedTreeNode(size_t entryIdx) {
    if (String::IsNullOrEmpty(mActiveNodeKey)) return true;
    const mex::MotionEntryMeta& e = (*mEntries)[entryIdx];
    const CharString key = NetUtf8(mActiveNodeKey);
    if (key.rfind("dir:", 0) == 0) {
        const CharString dir = key.substr(4);
        if (e.folderRel == dir) return true;
        return e.folderRel.size() > dir.size() &&
               e.folderRel.compare(0, dir.size(), dir) == 0 &&
               e.folderRel[dir.size()] == '\\';
    }
    if (key.rfind("pref:", 0) == 0) {
        return e.prefixGroup == key.substr(5);
    }
    if (key.rfind("prop:", 0) == 0) {
        return MatchesPropertyBucket(e, key);
    }
    return true;
}

void DlgMotionSelector::RefreshTreeNodeLabels() {
    mSuppressEvents = true;
    mTreeGroups->BeginUpdate();

    System::Collections::Generic::Stack<TreeNode^>^ stk = gcnew System::Collections::Generic::Stack<TreeNode^>();
    for each (TreeNode^ r in mTreeGroups->Nodes) stk->Push(r);

    while (stk->Count > 0) {
        TreeNode^ n = stk->Pop();
        for each (TreeNode^ c in n->Nodes) stk->Push(c);

        String^ tagStr = dynamic_cast<String^>(n->Tag);
        const CharString key = tagStr ? NetUtf8(tagStr) : CharString();

        size_t total = 0;
        size_t checked = 0;
        for (size_t i = 0; i < mEntries->size(); ++i) {
            const mex::MotionEntryMeta& e = (*mEntries)[i];
            bool match = false;
            if (key.empty()) {
                match = true;
            } else if (key.rfind("dir:", 0) == 0) {
                const CharString dir = key.substr(4);
                match = (e.folderRel == dir) ||
                        (e.folderRel.size() > dir.size() &&
                         e.folderRel.compare(0, dir.size(), dir) == 0 &&
                         e.folderRel[dir.size()] == '\\');
            } else if (key.rfind("pref:", 0) == 0) {
                match = (e.prefixGroup == key.substr(5));
            } else if (key.rfind("prop:", 0) == 0) {
                match = MatchesPropertyBucket(e, key);
            }
            if (match) {
                ++total;
                if (i < mSelectedMask->size() && (*mSelectedMask)[i]) ++checked;
            }
        }

        // Preserve base caption (strip previous " (a/b)" suffix)
        String^ baseText = n->Text;
        const int pIdx = baseText->LastIndexOf(L" (");
        if (pIdx > 0 && baseText->EndsWith(L")")) {
            baseText = baseText->Substring(0, pIdx);
        }
        // Strip partial indicator if any
        if (baseText->StartsWith(L"◐ ")) {
            baseText = baseText->Substring(2);
        }

        const bool allChecked = (total > 0 && checked == total);
        const bool partial = (checked > 0 && checked < total);
        n->Checked = allChecked;
        n->Text = (partial ? L"◐ " : L"") + baseText + L" (" + scast<int>(checked).ToString() + L"/" + scast<int>(total).ToString() + L")";
        if (allChecked) {
            n->ForeColor = MetroTheme::AccentHover;
        } else if (partial) {
            n->ForeColor = Color::FromArgb(228, 178, 92);
        } else {
            n->ForeColor = MetroTheme::TextPrimary;
        }
    }

    mTreeGroups->EndUpdate();
    mSuppressEvents = false;
}

void DlgMotionSelector::RebuildFilteredList() {
    mVisibleIndices->clear();
    const CharString query = NetUtf8(mTxtSearch->Text);
    const bool checkedOnly = mChkCheckedOnly->Checked;

    for (size_t i = 0; i < mEntries->size(); ++i) {
        if (checkedOnly && (i >= mSelectedMask->size() || !(*mSelectedMask)[i])) {
            continue;
        }
        if (!this->EntryMatchesSelectedTreeNode(i)) {
            continue;
        }
        if (!query.empty()) {
            const mex::MotionEntryMeta& e = (*mEntries)[i];
            if (!mex::MatchesWildcardMasks(e.name, query) &&
                !mex::MatchesWildcardMasks(e.folderRel, query)) {
                continue;
            }
        }
        mVisibleIndices->push_back(i);
    }

    mLvClips->VirtualListSize = scast<int>(mVisibleIndices->size());
    mLvClips->Invalidate();
    mLblVisibleCount->Text = TMs(L"Shown: ", L"Показано: ") + scast<int>(mVisibleIndices->size()).ToString();
}

void DlgMotionSelector::UpdateStatsAndButtons() {
    size_t checkedCnt = 0;
    for (bool b : *mSelectedMask) {
        if (b) ++checkedCnt;
    }
    const size_t totalCnt = mEntries->size();
    const mex::SkeletonMotionProfile previewProf =
        mex::SkeletonMotionProfile::BuildCompactFromMask(*mSkeletonPath, *mEntries, *mSelectedMask);

    mLblStats->Text = TMs(L"Selected: ", L"Выбрано: ") +
        scast<int>(checkedCnt).ToString() + L" / " + scast<int>(totalCnt).ToString() +
        TMs(L"  (rules: ", L"  (правил: ") +
        scast<int>(previewProf.selectedFolders.size()).ToString() + TMs(L" fld, +", L" пап., +") +
        scast<int>(previewProf.includedClips.size()).ToString() + L" / -" +
        scast<int>(previewProf.excludedClips.size()).ToString() + L")";

    if (!mArchiveMode) {
        mBtnApply->Text = TMs(L"Apply (", L"Применить (") + scast<int>(checkedCnt).ToString() + L")";
    } else {
        size_t profCount = 0;
        for (const auto& kv : *mPendingProfiles) {
            if (!kv.second.IsEmpty()) ++profCount;
        }
        // Account for currently edited skeleton too
        const bool curHas = !previewProf.IsEmpty();
        const auto curIt = mPendingProfiles->find(*mSkeletonPath);
        const bool mapHad = (curIt != mPendingProfiles->end() && !curIt->second.IsEmpty());
        if (curHas && !mapHad) ++profCount;
        else if (!curHas && mapHad && profCount > 0) --profCount;

        mBtnApply->Text = TMs(L"Save Profiles (", L"Сохранить (") + scast<int>(profCount).ToString() + L")";
    }
    // Re-fit Apply/Cancel button width cleanly
    const int pad = MSc(10);
    const int btnH = mBtnApply->Height;
    const int btnY = mBtnApply->Top;
    const int appW = (std::max)(MSc(142), TextRenderer::MeasureText(mBtnApply->Text, mBtnApply->Font).Width + MSc(28));
    const int canW = mBtnCancel->Width;
    mBtnApply->SetBounds(this->ClientSize.Width - pad - appW, btnY, appW, btnH);
    mBtnCancel->SetBounds(mBtnApply->Left - MSc(8) - canW, btnY, canW, btnH);
}

void DlgMotionSelector::ToggleClipAtVisibleRow(int visibleRow) {
    if (visibleRow < 0 || scast<size_t>(visibleRow) >= mVisibleIndices->size()) return;
    const size_t entryIdx = (*mVisibleIndices)[scast<size_t>(visibleRow)];
    if (entryIdx >= mSelectedMask->size()) return;
    (*mSelectedMask)[entryIdx] = !(*mSelectedMask)[entryIdx];
    mLvClips->RedrawItems(visibleRow, visibleRow, true);
    this->RefreshTreeNodeLabels();
    this->UpdateStatsAndButtons();
    if (mChkCheckedOnly->Checked) {
        this->RebuildFilteredList();
    }
}

void DlgMotionSelector::OnHeaderPaint(Object^, PaintEventArgs^ e) {
    Graphics^ g = e->Graphics;
    System::Drawing::Rectangle rc = mPnlHeader->ClientRectangle;
    MetroGameArtPack::DrawSteelHeader(g, rc, MetroTheme::SurfacePanel, 0.35f);
    Pen^ accPen = gcnew Pen(MetroTheme::AccentPrimary, 2.0f);
    g->DrawLine(accPen, 0, rc.Height - 1, rc.Width, rc.Height - 1);
    delete accPen;

    int x = MSc(12);
    Image^ logo = MetroGameArtPack::GetLogoM(MSc(24));
    if (logo != nullptr) {
        g->DrawImage(logo, x, (rc.Height - logo->Height) / 2, logo->Width, logo->Height);
        x += logo->Width + MSc(10);
    }

    String^ title = mArchiveMode
        ? TMs(L"SKELETON ARRAY PROFILES", L"ПРОФИЛИ МАССИВОВ СКЕЛЕТОВ")
        : TMs(L"ANIMATION CLIP SELECTOR", L"ВЫБОР АНИМАЦИЙ МОДЕЛИ");
    const CharString shortSkel = SkelShortName(*mSkeletonPath);
    if (!shortSkel.empty()) {
        title += L"  —  " + Utf8Net(shortSkel);
    }
    SolidBrush^ br = gcnew SolidBrush(MetroTheme::TextPrimary);
    SizeF sz = g->MeasureString(title, mFontTitle);
    g->DrawString(title, mFontTitle, br, scast<float>(x), (rc.Height - sz.Height) * 0.5f);
    delete br;
}

void DlgMotionSelector::OnArchiveSkeletonChanged(Object^, EventArgs^) {
    if (mSuppressEvents) return;
    if (mCmbArchiveSkel->SelectedIndex >= 0) {
        this->LoadArchiveSkeletonByIndex(mCmbArchiveSkel->SelectedIndex);
    }
}

void DlgMotionSelector::OnResetProfileClick(Object^, EventArgs^) {
    std::fill(mSelectedMask->begin(), mSelectedMask->end(), false);
    this->CommitPendingArchiveProfileToMap();
    this->RefreshTreeNodeLabels();
    this->RebuildFilteredList();
    this->UpdateStatsAndButtons();
}

void DlgMotionSelector::OnGroupModeChanged(Object^, EventArgs^) {
    if (mSuppressEvents) return;
    mGroupMode = (mCmbGroupMode->SelectedIndex >= 0) ? mCmbGroupMode->SelectedIndex : 0;
    this->RebuildTreeAndFilter();
}

void DlgMotionSelector::OnSearchTextChanged(Object^, EventArgs^) {
    if (mSuppressEvents) return;
    this->RebuildFilteredList();
}

void DlgMotionSelector::OnClearSearchClick(Object^, EventArgs^) {
    mTxtSearch->Text = String::Empty;
}

void DlgMotionSelector::OnCheckedOnlyChanged(Object^, EventArgs^) {
    if (mSuppressEvents) return;
    this->RebuildFilteredList();
}

void DlgMotionSelector::OnTreeAfterSelect(Object^, TreeViewEventArgs^ e) {
    if (mSuppressEvents || !e || !e->Node) return;
    String^ tagStr = dynamic_cast<String^>(e->Node->Tag);
    mActiveNodeKey = tagStr ? tagStr : String::Empty;
    this->RebuildFilteredList();
}

void DlgMotionSelector::OnTreeAfterCheck(Object^, TreeViewEventArgs^ e) {
    if (mSuppressEvents || !e || !e->Node) return;
    String^ tagStr = dynamic_cast<String^>(e->Node->Tag);
    const CharString key = tagStr ? NetUtf8(tagStr) : CharString();
    const bool newState = e->Node->Checked;

    for (size_t i = 0; i < mEntries->size(); ++i) {
        const mex::MotionEntryMeta& ent = (*mEntries)[i];
        bool match = false;
        if (key.empty()) {
            match = true;
        } else if (key.rfind("dir:", 0) == 0) {
            const CharString dir = key.substr(4);
            match = (ent.folderRel == dir) ||
                    (ent.folderRel.size() > dir.size() &&
                     ent.folderRel.compare(0, dir.size(), dir) == 0 &&
                     ent.folderRel[dir.size()] == '\\');
        } else if (key.rfind("pref:", 0) == 0) {
            match = (ent.prefixGroup == key.substr(5));
        } else if (key.rfind("prop:", 0) == 0) {
            match = MatchesPropertyBucket(ent, key);
        }
        if (match && i < mSelectedMask->size()) {
            (*mSelectedMask)[i] = newState;
        }
    }

    this->RefreshTreeNodeLabels();
    if (mChkCheckedOnly->Checked) {
        this->RebuildFilteredList();
    } else {
        mLvClips->Invalidate();
    }
    this->UpdateStatsAndButtons();
}

void DlgMotionSelector::OnListRetrieveVirtualItem(Object^, RetrieveVirtualItemEventArgs^ e) {
    if (!e || e->ItemIndex < 0 || scast<size_t>(e->ItemIndex) >= mVisibleIndices->size()) {
        e->Item = gcnew ListViewItem(gcnew cli::array<String^>{ L"", L"", L"", L"", L"" });
        return;
    }
    const size_t entryIdx = (*mVisibleIndices)[scast<size_t>(e->ItemIndex)];
    const mex::MotionEntryMeta& ent = (*mEntries)[entryIdx];

    char durBuf[32];
    std::snprintf(durBuf, sizeof(durBuf), "%.2fs", ent.durationSec);

    e->Item = gcnew ListViewItem(gcnew cli::array<String^>{
        String::Empty,
        Utf8Net(ent.name),
        Utf8Net(ent.folderRel),
        gcnew String(durBuf),
        BuildFlagsText(ent)
    });
}

void DlgMotionSelector::OnListDrawItem(Object^, DrawListViewItemEventArgs^ e) {
    e->DrawDefault = false;
    const int row = e->ItemIndex;
    if (row < 0 || scast<size_t>(row) >= mVisibleIndices->size()) return;
    const size_t entryIdx = (*mVisibleIndices)[scast<size_t>(row)];
    const bool checked = (entryIdx < mSelectedMask->size()) && (*mSelectedMask)[entryIdx];
    const bool selected = (e->State & ListViewItemStates::Selected) != scast<ListViewItemStates>(0);

    const int col0W = (mLvClips->Columns->Count > 0) ? mLvClips->Columns[0]->Width : MSc(30);
    System::Drawing::Rectangle c0Rc(e->Bounds.Left, e->Bounds.Top, col0W, e->Bounds.Height);
    Color bgCol = selected
        ? Color::FromArgb(46, 36, 22)
        : ((row & 1) ? Color::FromArgb(18, 17, 16) : Color::FromArgb(14, 13, 12));
    SolidBrush^ bg = gcnew SolidBrush(bgCol);
    e->Graphics->FillRectangle(bg, c0Rc);
    delete bg;

    const int boxSz = (std::max)(11, MSc(13));
    System::Drawing::Rectangle boxRc(
        c0Rc.Left + (c0Rc.Width - boxSz) / 2,
        c0Rc.Top + (c0Rc.Height - boxSz) / 2,
        boxSz, boxSz);
    SolidBrush^ boxBg = gcnew SolidBrush(checked ? MetroTheme::AccentPrimary : Color::FromArgb(30, 29, 27));
    e->Graphics->FillRectangle(boxBg, boxRc);
    delete boxBg;
    Pen^ boxPen = gcnew Pen(checked ? MetroTheme::AccentHover : Color::FromArgb(132, 126, 118));
    e->Graphics->DrawRectangle(boxPen, boxRc);
    delete boxPen;
    if (checked) {
        Pen^ chkPen = gcnew Pen(Color::FromArgb(14, 13, 12), 2.0f);
        e->Graphics->DrawLine(chkPen, boxRc.Left + 2, boxRc.Top + boxSz / 2, boxRc.Left + boxSz / 2 - 1, boxRc.Bottom - 3);
        e->Graphics->DrawLine(chkPen, boxRc.Left + boxSz / 2 - 1, boxRc.Bottom - 3, boxRc.Right - 2, boxRc.Top + 3);
        delete chkPen;
    }
}

void DlgMotionSelector::OnListDrawColumnHeader(Object^, DrawListViewColumnHeaderEventArgs^ e) {
    SolidBrush^ bg = gcnew SolidBrush(MetroTheme::SurfaceElevated);
    e->Graphics->FillRectangle(bg, e->Bounds);
    delete bg;
    Pen^ sep = gcnew Pen(MetroTheme::BorderSubtle);
    e->Graphics->DrawLine(sep, e->Bounds.Right - 1, e->Bounds.Top, e->Bounds.Right - 1, e->Bounds.Bottom);
    e->Graphics->DrawLine(sep, e->Bounds.Left, e->Bounds.Bottom - 1, e->Bounds.Right, e->Bounds.Bottom - 1);
    delete sep;
    TextRenderer::DrawText(e->Graphics, e->Header->Text, mFontSmall, e->Bounds,
        MetroTheme::TextSecondary, TextFormatFlags::Left | TextFormatFlags::VerticalCenter | TextFormatFlags::NoPrefix | TextFormatFlags::EndEllipsis);
}

void DlgMotionSelector::OnListDrawSubItem(Object^, DrawListViewSubItemEventArgs^ e) {
    const int row = e->ItemIndex;
    if (row < 0 || scast<size_t>(row) >= mVisibleIndices->size()) return;
    const size_t entryIdx = (*mVisibleIndices)[scast<size_t>(row)];
    const bool checked = (entryIdx < mSelectedMask->size()) && (*mSelectedMask)[entryIdx];
    const bool selected = (e->Item != nullptr && e->Item->Selected);

    Color bgCol = selected
        ? Color::FromArgb(46, 36, 22)
        : ((row & 1) ? Color::FromArgb(18, 17, 16) : Color::FromArgb(14, 13, 12));
    SolidBrush^ bg = gcnew SolidBrush(bgCol);
    e->Graphics->FillRectangle(bg, e->Bounds);
    delete bg;

    if (e->ColumnIndex == 0) {
        const int boxSz = MSc(13);
        System::Drawing::Rectangle boxRc(
            e->Bounds.Left + (e->Bounds.Width - boxSz) / 2,
            e->Bounds.Top + (e->Bounds.Height - boxSz) / 2,
            boxSz, boxSz);
        SolidBrush^ boxBg = gcnew SolidBrush(checked ? MetroTheme::AccentPrimary : Color::FromArgb(30, 29, 27));
        e->Graphics->FillRectangle(boxBg, boxRc);
        delete boxBg;
        Pen^ boxPen = gcnew Pen(checked ? MetroTheme::AccentHover : Color::FromArgb(132, 126, 118));
        e->Graphics->DrawRectangle(boxPen, boxRc);
        delete boxPen;
        if (checked) {
            Pen^ chkPen = gcnew Pen(Color::FromArgb(14, 13, 12), 2.0f);
            e->Graphics->DrawLine(chkPen, boxRc.Left + 3, boxRc.Top + boxSz / 2, boxRc.Left + boxSz / 2 - 1, boxRc.Bottom - 3);
            e->Graphics->DrawLine(chkPen, boxRc.Left + boxSz / 2 - 1, boxRc.Bottom - 3, boxRc.Right - 2, boxRc.Top + 3);
            delete chkPen;
        }
        return;
    }

    Color fg = MetroTheme::TextPrimary;
    if (e->ColumnIndex == 1 && checked) fg = MetroTheme::AccentHover;
    else if (e->ColumnIndex == 2 || e->ColumnIndex == 3) fg = MetroTheme::TextSecondary;
    else if (e->ColumnIndex == 4) fg = Color::FromArgb(172, 152, 118);

    System::Drawing::Rectangle textRc = e->Bounds;
    textRc.X += 3;
    textRc.Width = (std::max)(1, textRc.Width - 6);
    TextFormatFlags flags = TextFormatFlags::VerticalCenter | TextFormatFlags::NoPrefix | TextFormatFlags::EndEllipsis;
    flags = flags | ((e->ColumnIndex == 3) ? TextFormatFlags::Right : TextFormatFlags::Left);
    TextRenderer::DrawText(e->Graphics, e->SubItem->Text, mFontMono, textRc, fg, flags);
}

void DlgMotionSelector::OnListMouseDown(Object^, MouseEventArgs^ e) {
    ListViewHitTestInfo^ hit = mLvClips->HitTest(e->Location);
    if (!hit || !hit->Item) return;
    const int row = hit->Item->Index;
    const int col0W = (mLvClips->Columns->Count > 0) ? mLvClips->Columns[0]->Width : MSc(32);
    if (e->X <= col0W + 4 || e->Clicks >= 2) {
        this->ToggleClipAtVisibleRow(row);
    }
}

void DlgMotionSelector::OnListKeyDown(Object^, KeyEventArgs^ e) {
    if (e->KeyCode == Keys::Space && mLvClips->SelectedIndices->Count > 0) {
        this->ToggleClipAtVisibleRow(mLvClips->SelectedIndices[0]);
        e->Handled = true;
        e->SuppressKeyPress = true;
    }
}

void DlgMotionSelector::OnListSelectedIndexChanged(Object^, EventArgs^) {
    if (mSuppressEvents || mArchiveMode || mPreviewCallback == nullptr) return;
    if (mLvClips->SelectedIndices->Count == 0) return;
    const int row = mLvClips->SelectedIndices[0];
    if (row >= 0 && scast<size_t>(row) < mVisibleIndices->size()) {
        const size_t entryIdx = (*mVisibleIndices)[scast<size_t>(row)];
        const size_t motIdx = (*mEntries)[entryIdx].motionIdx;
        if (motIdx != kInvalidValue) {
            mPreviewCallback(scast<int>(motIdx));
        }
    }
}

void DlgMotionSelector::OnCheckVisibleClick(Object^, EventArgs^) {
    for (size_t idx : *mVisibleIndices) {
        if (idx < mSelectedMask->size()) (*mSelectedMask)[idx] = true;
    }
    this->RefreshTreeNodeLabels();
    mLvClips->Invalidate();
    this->UpdateStatsAndButtons();
}

void DlgMotionSelector::OnUncheckVisibleClick(Object^, EventArgs^) {
    for (size_t idx : *mVisibleIndices) {
        if (idx < mSelectedMask->size()) (*mSelectedMask)[idx] = false;
    }
    this->RefreshTreeNodeLabels();
    if (mChkCheckedOnly->Checked) this->RebuildFilteredList();
    else mLvClips->Invalidate();
    this->UpdateStatsAndButtons();
}

void DlgMotionSelector::OnInvertVisibleClick(Object^, EventArgs^) {
    for (size_t idx : *mVisibleIndices) {
        if (idx < mSelectedMask->size()) (*mSelectedMask)[idx] = !(*mSelectedMask)[idx];
    }
    this->RefreshTreeNodeLabels();
    if (mChkCheckedOnly->Checked) this->RebuildFilteredList();
    else mLvClips->Invalidate();
    this->UpdateStatsAndButtons();
}

void DlgMotionSelector::OnClearAllClick(Object^, EventArgs^) {
    std::fill(mSelectedMask->begin(), mSelectedMask->end(), false);
    this->RefreshTreeNodeLabels();
    if (mChkCheckedOnly->Checked) this->RebuildFilteredList();
    else mLvClips->Invalidate();
    this->UpdateStatsAndButtons();
}

void DlgMotionSelector::OnApplyClick(Object^, EventArgs^) {
    MEXSettings& s = MEXSettings::Get();
    if (mArchiveMode) {
        this->CommitPendingArchiveProfileToMap();
        s.extraction.skeletonMotionProfiles.clear();
        for (const auto& kv : *mPendingProfiles) {
            if (!kv.second.IsEmpty()) {
                s.extraction.skeletonMotionProfiles.push_back(kv.second);
            }
        }
        s.Save();
        mSavedProfile = true;
    } else if (mChkSaveProfile->Visible && mChkSaveProfile->Checked && !mSkeletonPath->empty()) {
        mex::SkeletonMotionProfile prof =
            mex::SkeletonMotionProfile::BuildCompactFromMask(*mSkeletonPath, *mEntries, *mSelectedMask);
        if (prof.IsEmpty()) {
            s.RemoveSkeletonMotionProfile(*mSkeletonPath);
        } else {
            s.UpsertSkeletonMotionProfile(prof);
        }
        s.Save();
        mSavedProfile = true;
    }

    this->DialogResult = System::Windows::Forms::DialogResult::OK;
    this->Close();
}

void DlgMotionSelector::OnCancelClick(Object^, EventArgs^) {
    this->DialogResult = System::Windows::Forms::DialogResult::Cancel;
    this->Close();
}

} // namespace MetroEX
