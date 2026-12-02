#include "mycommon.h"
#include "core/LocalizationWorkspace.h"
#include "core/SimpleJson.h"
#include "metro/MetroFileSystem.h"
#include "metro/MetroLocalization.h"

#include <windows.h>
#include <vcclr.h>
#include <algorithm>
#include <set>
#include <sstream>

#include "DlgLocalizationEditor.h"
#include "ui/UIHelpers.h"

namespace MetroEX {

namespace {

    static inline int S(int px) {
        return MetroEXControls::MetroTheme::S(px);
    }

    static inline String^ T(String^ en, String^ ru) {
        return MetroEXControls::UiStrings::T(en, ru);
    }

    static void SetCueBanner(TextBox^ tb, String^ hint) {
        if (tb == nullptr || !tb->IsHandleCreated || hint == nullptr) {
            return;
        }
        pin_ptr<const wchar_t> pinned = PtrToStringChars(hint);
        ::SendMessageW(static_cast<HWND>(tb->Handle.ToPointer()), 0x1501 /* EM_SETCUEBANNER */, 1, reinterpret_cast<LPARAM>(pinned));
    }

    static WideString NormalizeLineEndingsToLf(const WideString& s) {
        WideString out;
        out.reserve(s.size());
        for (size_t i = 0; i < s.size(); ++i) {
            if (s[i] == L'\r') {
                if (i + 1 < s.size() && s[i + 1] == L'\n') {
                    ++i;
                }
                out.push_back(L'\n');
            } else {
                out.push_back(s[i]);
            }
        }
        return out;
    }

    static WideString NormalizeLineEndingsToCrLf(const WideString& s) {
        WideString out;
        out.reserve(s.size() + 16);
        for (size_t i = 0; i < s.size(); ++i) {
            if (s[i] == L'\r') {
                if (i + 1 < s.size() && s[i + 1] == L'\n') {
                    ++i;
                }
                out.push_back(L'\r');
                out.push_back(L'\n');
            } else if (s[i] == L'\n') {
                out.push_back(L'\r');
                out.push_back(L'\n');
            } else {
                out.push_back(s[i]);
            }
        }
        return out;
    }

    static void EnableDoubleBuffering(Control^ ctrl) {
        if (ctrl == nullptr) return;
        try {
            System::Reflection::PropertyInfo^ pi = Control::typeid->GetProperty(
                L"DoubleBuffered",
                System::Reflection::BindingFlags::Instance | System::Reflection::BindingFlags::NonPublic);
            if (pi != nullptr) {
                pi->SetValue(ctrl, true, nullptr);
            }
        } catch (...) {
        }
    }

    static Button^ MakeToolbarButton(String^ text, bool isAccent) {
        Button^ btn = gcnew Button();
        btn->Text = text;
        btn->AutoSize = true;
        btn->AutoSizeMode = System::Windows::Forms::AutoSizeMode::GrowAndShrink;
        btn->MinimumSize = System::Drawing::Size(S(28), S(28));
        btn->Padding = System::Windows::Forms::Padding(S(8), S(2), S(8), S(2));
        btn->Margin = System::Windows::Forms::Padding(0, S(2), S(5), S(2));
        btn->UseVisualStyleBackColor = false;
        if (isAccent) {
            btn->Tag = L"accent";
        }
        return btn;
    }

    static Panel^ MakeToolbarSeparator() {
        Panel^ sep = gcnew Panel();
        sep->Width = 1;
        sep->Height = S(22);
        sep->Margin = System::Windows::Forms::Padding(S(4), S(5), S(8), S(2));
        sep->BackColor = MetroEXControls::MetroTheme::BorderStrong;
        return sep;
    }

    static void PaintBottomDivider(Object^ sender, PaintEventArgs^ e) {
        Control^ c = dynamic_cast<Control^>(sender);
        if (c == nullptr) return;
        Pen^ pen = gcnew Pen(MetroEXControls::MetroTheme::BorderSubtle);
        e->Graphics->DrawLine(pen, 0, c->Height - 1, c->Width, c->Height - 1);
        delete pen;
    }

    static void PaintTopDivider(Object^ sender, PaintEventArgs^ e) {
        Control^ c = dynamic_cast<Control^>(sender);
        if (c == nullptr) return;
        Pen^ pen = gcnew Pen(MetroEXControls::MetroTheme::BorderSubtle);
        e->Graphics->DrawLine(pen, 0, 0, c->Width, 0);
        delete pen;
    }

    // Helper modal dialogs
    ref class DlgAddLanguageHelper : public Form {
    public:
        TextBox^ txtCode;
        TextBox^ txtFileName;

        DlgAddLanguageHelper() {
            this->FormBorderStyle = System::Windows::Forms::FormBorderStyle::FixedDialog;
            this->MaximizeBox = false;
            this->MinimizeBox = false;
            this->ShowInTaskbar = false;
            this->StartPosition = FormStartPosition::CenterParent;
            this->ClientSize = System::Drawing::Size(S(380), S(168));
            this->Text = T(L"Add Language Column", L"Добавить язык");

            Label^ l1 = gcnew Label();
            l1->Text = T(L"Language code (e.g. ua, jp, tr, kr):", L"Код языка (например: ua, jp, tr, kr):");
            l1->Location = Point(S(14), S(14));
            l1->AutoSize = true;

            txtCode = gcnew TextBox();
            txtCode->Location = Point(S(14), S(36));
            txtCode->Size = System::Drawing::Size(S(352), S(24));
            txtCode->TextChanged += gcnew EventHandler(this, &DlgAddLanguageHelper::OnCodeChanged);

            Label^ l2 = gcnew Label();
            l2->Text = T(L"Output .lng file name:", L"Имя выходного .lng файла:");
            l2->Location = Point(S(14), S(68));
            l2->AutoSize = true;

            txtFileName = gcnew TextBox();
            txtFileName->Location = Point(S(14), S(90));
            txtFileName->Size = System::Drawing::Size(S(352), S(24));
            txtFileName->Text = L"stable_ua.lng";

            Button^ btnOk = gcnew Button();
            btnOk->Text = T(L"Add", L"Добавить");
            btnOk->Tag = L"accent";
            btnOk->DialogResult = System::Windows::Forms::DialogResult::OK;
            btnOk->Size = System::Drawing::Size(S(96), S(28));
            btnOk->Location = Point(S(168), S(128));

            Button^ btnCancel = gcnew Button();
            btnCancel->Text = T(L"Cancel", L"Отмена");
            btnCancel->DialogResult = System::Windows::Forms::DialogResult::Cancel;
            btnCancel->Size = System::Drawing::Size(S(96), S(28));
            btnCancel->Location = Point(S(270), S(128));

            this->Controls->Add(l1);
            this->Controls->Add(txtCode);
            this->Controls->Add(l2);
            this->Controls->Add(txtFileName);
            this->Controls->Add(btnOk);
            this->Controls->Add(btnCancel);
            this->AcceptButton = btnOk;
            this->CancelButton = btnCancel;
            MetroEXControls::MetroTheme::Apply(this);
        }

    private:
        void OnCodeChanged(Object^, EventArgs^) {
            String^ c = txtCode->Text->Trim()->ToLowerInvariant();
            if (!String::IsNullOrEmpty(c)) {
                txtFileName->Text = L"stable_" + c + L".lng";
            }
        }
    };

    ref class DlgCopyColumnHelper : public Form {
    public:
        MetroEXControls::DarkComboBox^ cmbSource;
        MetroEXControls::DarkComboBox^ cmbTarget;
        CheckBox^ chkOnlyEmpty;
        CheckBox^ chkOnlyFiltered;
        TextBox^ txtPrefix;

        DlgCopyColumnHelper(const mex::LocalizationWorkspace* ws, int defaultSrc, int defaultDst) {
            this->FormBorderStyle = System::Windows::Forms::FormBorderStyle::FixedDialog;
            this->MaximizeBox = false;
            this->MinimizeBox = false;
            this->ShowInTaskbar = false;
            this->StartPosition = FormStartPosition::CenterParent;
            this->ClientSize = System::Drawing::Size(S(420), S(240));
            this->Text = T(L"Copy Language Column", L"Копировать колонку языка");

            Label^ l1 = gcnew Label();
            l1->Text = T(L"Source language:", L"Исходный язык:");
            l1->Location = Point(S(14), S(14));
            l1->AutoSize = true;

            cmbSource = gcnew MetroEXControls::DarkComboBox();
            cmbSource->DropDownStyle = ComboBoxStyle::DropDownList;
            cmbSource->Location = Point(S(14), S(36));
            cmbSource->Size = System::Drawing::Size(S(184), S(24));

            Label^ l2 = gcnew Label();
            l2->Text = T(L"Target language:", L"Целевой язык:");
            l2->Location = Point(S(220), S(14));
            l2->AutoSize = true;

            cmbTarget = gcnew MetroEXControls::DarkComboBox();
            cmbTarget->DropDownStyle = ComboBoxStyle::DropDownList;
            cmbTarget->Location = Point(S(220), S(36));
            cmbTarget->Size = System::Drawing::Size(S(184), S(24));

            for (size_t i = 0; i < ws->GetLanguageCount(); ++i) {
                const auto& lang = ws->GetLanguage(i);
                String^ label = ToNetString(lang.displayName + " (" + lang.fileName + ")");
                cmbSource->Items->Add(label);
                cmbTarget->Items->Add(label);
            }
            if (cmbSource->Items->Count > 0) {
                cmbSource->SelectedIndex = (defaultSrc >= 0 && defaultSrc < cmbSource->Items->Count) ? defaultSrc : 0;
                cmbTarget->SelectedIndex = (defaultDst >= 0 && defaultDst < cmbTarget->Items->Count)
                    ? defaultDst
                    : ((cmbTarget->Items->Count > 1) ? 1 : 0);
            }

            chkOnlyEmpty = gcnew CheckBox();
            chkOnlyEmpty->Text = T(L"Fill only empty cells in target language (preserve existing translations)",
                                   L"Заполнять только пустые ячейки (не затирать существующие переводы)");
            chkOnlyEmpty->Checked = true;
            chkOnlyEmpty->AutoSize = true;
            chkOnlyEmpty->Location = Point(S(14), S(74));

            chkOnlyFiltered = gcnew CheckBox();
            chkOnlyFiltered->Text = T(L"Apply only to currently filtered rows",
                                      L"Применить только к отфильтрованным строкам");
            chkOnlyFiltered->Checked = false;
            chkOnlyFiltered->AutoSize = true;
            chkOnlyFiltered->Location = Point(S(14), S(100));

            Label^ l3 = gcnew Label();
            l3->Text = T(L"Optional prefix for copied text (e.g. [TODO] ):",
                         L"Необязательный префикс для скопированных строк (например [TODO] ):");
            l3->Location = Point(S(14), S(130));
            l3->AutoSize = true;

            txtPrefix = gcnew TextBox();
            txtPrefix->Location = Point(S(14), S(152));
            txtPrefix->Size = System::Drawing::Size(S(390), S(24));

            Button^ btnOk = gcnew Button();
            btnOk->Text = T(L"Copy Column", L"Копировать");
            btnOk->Tag = L"accent";
            btnOk->DialogResult = System::Windows::Forms::DialogResult::OK;
            btnOk->Size = System::Drawing::Size(S(112), S(28));
            btnOk->Location = Point(S(190), S(194));

            Button^ btnCancel = gcnew Button();
            btnCancel->Text = T(L"Cancel", L"Отмена");
            btnCancel->DialogResult = System::Windows::Forms::DialogResult::Cancel;
            btnCancel->Size = System::Drawing::Size(S(96), S(28));
            btnCancel->Location = Point(S(308), S(194));

            this->Controls->Add(l1);
            this->Controls->Add(cmbSource);
            this->Controls->Add(l2);
            this->Controls->Add(cmbTarget);
            this->Controls->Add(chkOnlyEmpty);
            this->Controls->Add(chkOnlyFiltered);
            this->Controls->Add(l3);
            this->Controls->Add(txtPrefix);
            this->Controls->Add(btnOk);
            this->Controls->Add(btnCancel);
            this->AcceptButton = btnOk;
            this->CancelButton = btnCancel;
            MetroEXControls::MetroTheme::Apply(this);
        }
    };

    ref class DlgCompileLngHelper : public Form {
    public:
        TextBox^        txtOutDir;
        CheckedListBox^ clbLangs;
        CheckBox^       chkCreateBackup;

        DlgCompileLngHelper(const mex::LocalizationWorkspace* ws, String^ defaultDir) {
            this->FormBorderStyle = System::Windows::Forms::FormBorderStyle::FixedDialog;
            this->MaximizeBox = false;
            this->MinimizeBox = false;
            this->ShowInTaskbar = false;
            this->StartPosition = FormStartPosition::CenterParent;
            this->ClientSize = System::Drawing::Size(S(520), S(410));
            this->Text = T(L"Compile Localization .lng Files", L"Сборка файлов локализации (.lng)");

            Label^ lblDir = gcnew Label();
            lblDir->Text = T(L"Output folder (e.g. <mod>\\content\\localization):",
                             L"Папка вывода (например: <mod>\\content\\localization):");
            lblDir->Location = Point(S(14), S(14));
            lblDir->AutoSize = true;

            txtOutDir = gcnew TextBox();
            txtOutDir->Location = Point(S(14), S(36));
            txtOutDir->Size = System::Drawing::Size(S(402), S(24));
            txtOutDir->Text = defaultDir != nullptr ? defaultDir : String::Empty;

            Button^ btnBrowse = gcnew Button();
            btnBrowse->Text = T(L"Browse...", L"Обзор...");
            btnBrowse->Location = Point(S(422), S(35));
            btnBrowse->Size = System::Drawing::Size(S(84), S(26));
            btnBrowse->Click += gcnew EventHandler(this, &DlgCompileLngHelper::OnBrowse);

            Label^ lblWarn = gcnew Label();
            lblWarn->Location = Point(S(14), S(68));
            lblWarn->Size = System::Drawing::Size(S(492), S(34));
            lblWarn->Padding = System::Windows::Forms::Padding(S(8), S(4), S(8), S(4));
            if (ws->GetErrorCount() > 0) {
                lblWarn->BackColor = Color::FromArgb(68, 28, 26);
                lblWarn->ForeColor = MetroEXControls::MetroTheme::StatusErr;
                lblWarn->Text = String::Format(
                    T(L"Validation: {0} error(s), {1} warning(s). Check duplicate/empty keys before release.",
                      L"Проверка: ошибок {0}, предупреждений {1}. Проверьте дубли/пустые ключи перед релизом."),
                    ws->GetErrorCount(), ws->GetWarningCount());
            } else if (ws->GetWarningCount() > 0) {
                lblWarn->BackColor = MetroEXControls::MetroTheme::SurfaceStatusWarn;
                lblWarn->ForeColor = MetroEXControls::MetroTheme::StatusWarn;
                lblWarn->Text = String::Format(
                    T(L"Validation: 0 errors, {0} warning(s). Charmap (mCharsTable) will be rebuilt automatically.",
                      L"Проверка: 0 ошибок, предупреждений {0}. Таблица символов (mCharsTable) пересоберётся автоматически."),
                    ws->GetWarningCount());
            } else {
                lblWarn->BackColor = MetroEXControls::MetroTheme::SurfaceStatusOk;
                lblWarn->ForeColor = MetroEXControls::MetroTheme::StatusOk;
                lblWarn->Text = T(L"Ready to compile. Full stable_<lang>.lng files with frequency-sorted charmaps will be generated.",
                                  L"Готово к сборке. Будут собраны полные stable_<lang>.lng с частотной таблицей символов.");
            }

            Label^ lblLangs = gcnew Label();
            lblLangs->Text = T(L"Languages to compile:", L"Языки для сборки:");
            lblLangs->Location = Point(S(14), S(110));
            lblLangs->AutoSize = true;

            Button^ btnAll = gcnew Button();
            btnAll->Text = T(L"All", L"Все");
            btnAll->Location = Point(S(294), S(106));
            btnAll->Size = System::Drawing::Size(S(64), S(24));
            btnAll->Click += gcnew EventHandler(this, &DlgCompileLngHelper::OnSelectAll);

            Button^ btnVisible = gcnew Button();
            btnVisible->Text = T(L"Visible", L"Видимые");
            btnVisible->Location = Point(S(364), S(106));
            btnVisible->Size = System::Drawing::Size(S(74), S(24));
            btnVisible->Click += gcnew EventHandler(this, &DlgCompileLngHelper::OnSelectVisible);

            Button^ btnNone = gcnew Button();
            btnNone->Text = T(L"None", L"Снять");
            btnNone->Location = Point(S(444), S(106));
            btnNone->Size = System::Drawing::Size(S(62), S(24));
            btnNone->Click += gcnew EventHandler(this, &DlgCompileLngHelper::OnSelectNone);

            clbLangs = gcnew CheckedListBox();
            clbLangs->CheckOnClick = true;
            clbLangs->Location = Point(S(14), S(134));
            clbLangs->Size = System::Drawing::Size(S(492), S(190));

            mVisibleFlags = gcnew array<bool>(scast<int>(ws->GetLanguageCount()));
            for (size_t i = 0; i < ws->GetLanguageCount(); ++i) {
                const auto& lang = ws->GetLanguage(i);
                size_t modCount = 0;
                for (size_t r = 0; r < ws->GetRowCount(); ++r) {
                    if (ws->IsCellModified(r, scast<int>(i + 1))) {
                        ++modCount;
                    }
                }
                String^ item = ToNetString(lang.displayName + "  —  " + lang.fileName);
                if (modCount > 0) {
                    item += String::Format(T(L"   [{0} modified]", L"   [изменено: {0}]"), modCount);
                }
                clbLangs->Items->Add(item, lang.visible);
                mVisibleFlags[scast<int>(i)] = lang.visible;
            }

            chkCreateBackup = gcnew CheckBox();
            chkCreateBackup->Text = T(L"Backup existing .lng files into _backup_<timestamp> before overwriting",
                                      L"Создавать резервную копию существующих .lng в _backup_<время> перед перезаписью");
            chkCreateBackup->Checked = true;
            chkCreateBackup->AutoSize = true;
            chkCreateBackup->Location = Point(S(14), S(334));

            Button^ btnCompile = gcnew Button();
            btnCompile->Text = T(L"Compile Selected .lng", L"Собрать выбранные .lng");
            btnCompile->Tag = L"accent";
            btnCompile->DialogResult = System::Windows::Forms::DialogResult::OK;
            btnCompile->Size = System::Drawing::Size(S(184), S(30));
            btnCompile->Location = Point(S(216), S(366));

            Button^ btnCancel = gcnew Button();
            btnCancel->Text = T(L"Cancel", L"Отмена");
            btnCancel->DialogResult = System::Windows::Forms::DialogResult::Cancel;
            btnCancel->Size = System::Drawing::Size(S(96), S(30));
            btnCancel->Location = Point(S(410), S(366));

            this->Controls->Add(lblDir);
            this->Controls->Add(txtOutDir);
            this->Controls->Add(btnBrowse);
            this->Controls->Add(lblWarn);
            this->Controls->Add(lblLangs);
            this->Controls->Add(btnAll);
            this->Controls->Add(btnVisible);
            this->Controls->Add(btnNone);
            this->Controls->Add(clbLangs);
            this->Controls->Add(chkCreateBackup);
            this->Controls->Add(btnCompile);
            this->Controls->Add(btnCancel);
            this->AcceptButton = btnCompile;
            this->CancelButton = btnCancel;
            MetroEXControls::MetroTheme::Apply(this);

            // Re-apply explicit status banner tint after generic Apply
            if (ws->GetErrorCount() > 0) {
                lblWarn->BackColor = Color::FromArgb(68, 28, 26);
                lblWarn->ForeColor = MetroEXControls::MetroTheme::StatusErr;
            } else if (ws->GetWarningCount() > 0) {
                lblWarn->BackColor = MetroEXControls::MetroTheme::SurfaceStatusWarn;
                lblWarn->ForeColor = MetroEXControls::MetroTheme::StatusWarn;
            } else {
                lblWarn->BackColor = MetroEXControls::MetroTheme::SurfaceStatusOk;
                lblWarn->ForeColor = MetroEXControls::MetroTheme::StatusOk;
            }
            clbLangs->BackColor = MetroEXControls::MetroTheme::SurfaceInput;
            clbLangs->ForeColor = MetroEXControls::MetroTheme::TextPrimary;
        }

    private:
        array<bool>^ mVisibleFlags;

        void OnBrowse(Object^, EventArgs^) {
            const fs::path chosen = ChooseFolderSafe(this, NetToCharStr(T(L"Select output folder for compiled .lng files",
                                                                          L"Выберите папку для сохранения собранных .lng")));
            if (!chosen.empty()) {
                txtOutDir->Text = PathToString(chosen);
            }
        }
        void OnSelectAll(Object^, EventArgs^) {
            for (int i = 0; i < clbLangs->Items->Count; ++i) clbLangs->SetItemChecked(i, true);
        }
        void OnSelectVisible(Object^, EventArgs^) {
            for (int i = 0; i < clbLangs->Items->Count; ++i) clbLangs->SetItemChecked(i, mVisibleFlags[i]);
        }
        void OnSelectNone(Object^, EventArgs^) {
            for (int i = 0; i < clbLangs->Items->Count; ++i) clbLangs->SetItemChecked(i, false);
        }
    };

} // anonymous namespace


// ============================================================================
// DlgLocalizationEditor
// ============================================================================

DlgLocalizationEditor::DlgLocalizationEditor()
    : mWorkspace(new mex::LocalizationWorkspace())
    , mFilteredRows(new MyArray<size_t>())
    , mGridToWsCol(new MyArray<int>())
    , mDisplayedIssueIndices(new MyArray<size_t>())
    , mSuppressEvents(false)
    , mSuppressInspectorEdit(false)
    , mInspectorDirty(false)
    , mHasInspectorTarget(false)
    , mInspectorRow(0)
    , mInspectorWsCol(-1)
{
    InitializeComponent();
    BuildToolbarMenus();
    ApplyThemeStyles();
    ApplyLocalization();
    RebuildLanguageBar();
    RebuildGridColumns();
    UpdateStatusAndButtons();
}

DlgLocalizationEditor::~DlgLocalizationEditor() {
    if (mSearchTimer != nullptr) {
        mSearchTimer->Stop();
        delete mSearchTimer;
        mSearchTimer = nullptr;
    }
    if (mToolTip != nullptr) {
        delete mToolTip;
        mToolTip = nullptr;
    }
    delete mDisplayedIssueIndices;
    mDisplayedIssueIndices = nullptr;
    delete mGridToWsCol;
    mGridToWsCol = nullptr;
    delete mFilteredRows;
    mFilteredRows = nullptr;
    delete mWorkspace;
    mWorkspace = nullptr;
}

void DlgLocalizationEditor::InitializeComponent() {
    this->SuspendLayout();

    System::Drawing::Rectangle workArea = Screen::FromPoint(System::Windows::Forms::Cursor::Position)->WorkingArea;
    const int initW = (std::min)(S(1340), (std::max)(800, workArea.Width - 48));
    const int initH = (std::min)(S(780),  (std::max)(560, workArea.Height - 48));
    const int minW  = (std::min)(S(960),  initW);
    const int minH  = (std::min)(S(580),  initH);
    this->Name = L"DlgLocalizationEditor";
    this->Size = System::Drawing::Size(initW, initH);
    this->MinimumSize = System::Drawing::Size(minW, minH);
    this->StartPosition = FormStartPosition::CenterParent;
    this->KeyPreview = true;
    this->FormClosing += gcnew FormClosingEventHandler(this, &DlgLocalizationEditor::DlgLocalizationEditor_FormClosing);
    this->Shown += gcnew EventHandler(this, &DlgLocalizationEditor::DlgLocalizationEditor_Shown);

    mSearchTimer = gcnew Timer();
    mSearchTimer->Interval = 120;
    mSearchTimer->Tick += gcnew EventHandler(this, &DlgLocalizationEditor::mSearchTimer_Tick);

    mToolTip = gcnew ToolTip();
    mToolTip->AutoPopDelay = 10000;
    mToolTip->InitialDelay = 350;
    mToolTip->ReshowDelay = 150;

    // 1. Top Actions Bar
    pnlTopActions = gcnew FlowLayoutPanel();
    pnlTopActions->Name = L"pnlTopActions";
    pnlTopActions->Dock = DockStyle::Top;
    pnlTopActions->AutoSize = true;
    pnlTopActions->AutoSizeMode = System::Windows::Forms::AutoSizeMode::GrowAndShrink;
    pnlTopActions->WrapContents = true;
    pnlTopActions->Padding = System::Windows::Forms::Padding(S(8), S(5), S(8), S(5));
    pnlTopActions->Paint += gcnew PaintEventHandler(&PaintBottomDivider);

    btnOpenMenu    = MakeToolbarButton(L"Open ▼", false);       btnOpenMenu->Name    = L"btnOpenMenu";
    btnSourceMenu  = MakeToolbarButton(L"Sources ▼", false);    btnSourceMenu->Name  = L"btnSourceMenu";
    btnCompile     = MakeToolbarButton(L"Compile .lng...", true); btnCompile->Name   = L"btnCompile";
    btnUndo        = MakeToolbarButton(L"↶", false);            btnUndo->Name        = L"btnUndo";
    btnRedo        = MakeToolbarButton(L"↷", false);            btnRedo->Name        = L"btnRedo";
    btnAddRow      = MakeToolbarButton(L"+ Row", false);        btnAddRow->Name      = L"btnAddRow";
    btnDuplicate   = MakeToolbarButton(L"Duplicate", false);    btnDuplicate->Name   = L"btnDuplicate";
    btnDelete      = MakeToolbarButton(L"Delete", false);       btnDelete->Name      = L"btnDelete";
    btnCopyCol     = MakeToolbarButton(L"Copy Column...", false); btnCopyCol->Name   = L"btnCopyCol";
    btnFindReplace = MakeToolbarButton(L"Find / Replace", false); btnFindReplace->Name = L"btnFindReplace";
    btnValidate    = MakeToolbarButton(L"Validate", false);     btnValidate->Name    = L"btnValidate";

    btnOpenMenu->Click    += gcnew EventHandler(this, &DlgLocalizationEditor::btnOpenMenu_Click);
    btnSourceMenu->Click  += gcnew EventHandler(this, &DlgLocalizationEditor::btnSourceMenu_Click);
    btnCompile->Click     += gcnew EventHandler(this, &DlgLocalizationEditor::btnCompile_Click);
    btnUndo->Click        += gcnew EventHandler(this, &DlgLocalizationEditor::btnUndo_Click);
    btnRedo->Click        += gcnew EventHandler(this, &DlgLocalizationEditor::btnRedo_Click);
    btnAddRow->Click      += gcnew EventHandler(this, &DlgLocalizationEditor::btnAddRow_Click);
    btnDuplicate->Click   += gcnew EventHandler(this, &DlgLocalizationEditor::btnDuplicate_Click);
    btnDelete->Click      += gcnew EventHandler(this, &DlgLocalizationEditor::btnDelete_Click);
    btnCopyCol->Click     += gcnew EventHandler(this, &DlgLocalizationEditor::btnCopyCol_Click);
    btnFindReplace->Click += gcnew EventHandler(this, &DlgLocalizationEditor::btnFindReplace_Click);
    btnValidate->Click    += gcnew EventHandler(this, &DlgLocalizationEditor::btnValidate_Click);

    pnlTopActions->Controls->Add(btnOpenMenu);
    pnlTopActions->Controls->Add(btnSourceMenu);
    pnlTopActions->Controls->Add(btnCompile);
    pnlTopActions->Controls->Add(MakeToolbarSeparator());
    pnlTopActions->Controls->Add(btnUndo);
    pnlTopActions->Controls->Add(btnRedo);
    pnlTopActions->Controls->Add(MakeToolbarSeparator());
    pnlTopActions->Controls->Add(btnAddRow);
    pnlTopActions->Controls->Add(btnDuplicate);
    pnlTopActions->Controls->Add(btnDelete);
    pnlTopActions->Controls->Add(MakeToolbarSeparator());
    pnlTopActions->Controls->Add(btnCopyCol);
    pnlTopActions->Controls->Add(btnFindReplace);
    pnlTopActions->Controls->Add(btnValidate);

    // 2. Filter & Language Bar
    pnlFilterBar = gcnew FlowLayoutPanel();
    pnlFilterBar->Name = L"pnlFilterBar";
    pnlFilterBar->Dock = DockStyle::Top;
    pnlFilterBar->AutoSize = true;
    pnlFilterBar->AutoSizeMode = System::Windows::Forms::AutoSizeMode::GrowAndShrink;
    pnlFilterBar->WrapContents = true;
    pnlFilterBar->Padding = System::Windows::Forms::Padding(S(8), S(5), S(8), S(5));
    pnlFilterBar->Paint += gcnew PaintEventHandler(&PaintBottomDivider);

    txtSearch = gcnew TextBox();
    txtSearch->Name = L"txtSearch";
    txtSearch->Size = System::Drawing::Size(S(240), S(24));
    txtSearch->Margin = System::Windows::Forms::Padding(0, S(3), S(2), S(2));
    txtSearch->TextChanged += gcnew EventHandler(this, &DlgLocalizationEditor::txtSearch_TextChanged);

    btnClearSearch = gcnew Button();
    btnClearSearch->Name = L"btnClearSearch";
    btnClearSearch->Text = L"×";
    btnClearSearch->Size = System::Drawing::Size(S(24), S(24));
    btnClearSearch->Margin = System::Windows::Forms::Padding(0, S(2), S(6), S(2));
    btnClearSearch->Click += gcnew EventHandler(this, &DlgLocalizationEditor::btnClearSearch_Click);

    cmbSearchScope = gcnew MetroEXControls::DarkComboBox();
    cmbSearchScope->Name = L"cmbSearchScope";
    cmbSearchScope->DropDownStyle = ComboBoxStyle::DropDownList;
    cmbSearchScope->Size = System::Drawing::Size(S(132), S(24));
    cmbSearchScope->Margin = System::Windows::Forms::Padding(0, S(2), S(6), S(2));
    cmbSearchScope->SelectedIndexChanged += gcnew EventHandler(this, &DlgLocalizationEditor::cmbFilter_SelectedIndexChanged);

    cmbStatusFilter = gcnew MetroEXControls::DarkComboBox();
    cmbStatusFilter->Name = L"cmbStatusFilter";
    cmbStatusFilter->DropDownStyle = ComboBoxStyle::DropDownList;
    cmbStatusFilter->Size = System::Drawing::Size(S(168), S(24));
    cmbStatusFilter->Margin = System::Windows::Forms::Padding(0, S(2), S(10), S(2));
    cmbStatusFilter->SelectedIndexChanged += gcnew EventHandler(this, &DlgLocalizationEditor::cmbFilter_SelectedIndexChanged);

    lblLangsTitle = gcnew Label();
    lblLangsTitle->Name = L"lblLangsTitle";
    lblLangsTitle->AutoSize = true;
    lblLangsTitle->Margin = System::Windows::Forms::Padding(S(2), S(6), S(4), S(2));

    pnlLangChecks = gcnew FlowLayoutPanel();
    pnlLangChecks->Name = L"pnlLangChecks";
    pnlLangChecks->AutoSize = true;
    pnlLangChecks->AutoSizeMode = System::Windows::Forms::AutoSizeMode::GrowAndShrink;
    pnlLangChecks->WrapContents = true;
    pnlLangChecks->Margin = System::Windows::Forms::Padding(0, S(2), S(4), 0);

    btnAddLang = MakeToolbarButton(L"+ Lang", false);
    btnAddLang->Name = L"btnAddLang";
    btnAddLang->MinimumSize = System::Drawing::Size(S(26), S(24));
    btnAddLang->Padding = System::Windows::Forms::Padding(S(6), S(1), S(6), S(1));
    btnAddLang->Click += gcnew EventHandler(this, &DlgLocalizationEditor::btnAddLang_Click);

    pnlFilterBar->Controls->Add(txtSearch);
    pnlFilterBar->Controls->Add(btnClearSearch);
    pnlFilterBar->Controls->Add(cmbSearchScope);
    pnlFilterBar->Controls->Add(cmbStatusFilter);
    pnlFilterBar->Controls->Add(lblLangsTitle);
    pnlFilterBar->Controls->Add(pnlLangChecks);
    pnlFilterBar->Controls->Add(btnAddLang);

    // 3. Inline Find & Replace Bar (hidden by default)
    pnlFindBar = gcnew FlowLayoutPanel();
    pnlFindBar->Name = L"pnlFindBar";
    pnlFindBar->Dock = DockStyle::Top;
    pnlFindBar->AutoSize = true;
    pnlFindBar->AutoSizeMode = System::Windows::Forms::AutoSizeMode::GrowAndShrink;
    pnlFindBar->WrapContents = true;
    pnlFindBar->Visible = false;
    pnlFindBar->Padding = System::Windows::Forms::Padding(S(8), S(5), S(8), S(5));
    pnlFindBar->Paint += gcnew PaintEventHandler(&PaintBottomDivider);

    lblFindTitle = gcnew Label();
    lblFindTitle->Name = L"lblFindTitle";
    lblFindTitle->AutoSize = true;
    lblFindTitle->Margin = System::Windows::Forms::Padding(0, S(6), S(4), S(2));

    txtFind = gcnew TextBox();
    txtFind->Name = L"txtFind";
    txtFind->Size = System::Drawing::Size(S(180), S(24));
    txtFind->Margin = System::Windows::Forms::Padding(0, S(3), S(8), S(2));
    txtFind->KeyDown += gcnew KeyEventHandler(this, &DlgLocalizationEditor::txtFind_KeyDown);

    lblReplaceTitle = gcnew Label();
    lblReplaceTitle->Name = L"lblReplaceTitle";
    lblReplaceTitle->AutoSize = true;
    lblReplaceTitle->Margin = System::Windows::Forms::Padding(0, S(6), S(4), S(2));

    txtReplace = gcnew TextBox();
    txtReplace->Name = L"txtReplace";
    txtReplace->Size = System::Drawing::Size(S(180), S(24));
    txtReplace->Margin = System::Windows::Forms::Padding(0, S(3), S(8), S(2));
    txtReplace->KeyDown += gcnew KeyEventHandler(this, &DlgLocalizationEditor::txtFind_KeyDown);

    cmbFindTarget = gcnew MetroEXControls::DarkComboBox();
    cmbFindTarget->Name = L"cmbFindTarget";
    cmbFindTarget->DropDownStyle = ComboBoxStyle::DropDownList;
    cmbFindTarget->Size = System::Drawing::Size(S(136), S(24));
    cmbFindTarget->Margin = System::Windows::Forms::Padding(0, S(2), S(6), S(2));

    chkFindCase = gcnew CheckBox();
    chkFindCase->Name = L"chkFindCase";
    chkFindCase->AutoSize = true;
    chkFindCase->Margin = System::Windows::Forms::Padding(S(2), S(5), S(6), S(2));

    chkFindWholeWord = gcnew CheckBox();
    chkFindWholeWord->Name = L"chkFindWholeWord";
    chkFindWholeWord->AutoSize = true;
    chkFindWholeWord->Margin = System::Windows::Forms::Padding(0, S(5), S(6), S(2));

    chkFindRegex = gcnew CheckBox();
    chkFindRegex->Name = L"chkFindRegex";
    chkFindRegex->AutoSize = true;
    chkFindRegex->Margin = System::Windows::Forms::Padding(0, S(5), S(8), S(2));

    btnFindPrev   = MakeToolbarButton(L"◀", false);            btnFindPrev->Name   = L"btnFindPrev";
    btnFindNext   = MakeToolbarButton(L"▶", false);            btnFindNext->Name   = L"btnFindNext";
    btnReplaceOne = MakeToolbarButton(L"Replace", false);      btnReplaceOne->Name = L"btnReplaceOne";
    btnReplaceAll = MakeToolbarButton(L"Replace All", false);  btnReplaceAll->Name = L"btnReplaceAll";
    btnCloseFind  = MakeToolbarButton(L"×", false);            btnCloseFind->Name  = L"btnCloseFind";

    btnFindPrev->Click   += gcnew EventHandler(this, &DlgLocalizationEditor::btnFindPrev_Click);
    btnFindNext->Click   += gcnew EventHandler(this, &DlgLocalizationEditor::btnFindNext_Click);
    btnReplaceOne->Click += gcnew EventHandler(this, &DlgLocalizationEditor::btnReplaceOne_Click);
    btnReplaceAll->Click += gcnew EventHandler(this, &DlgLocalizationEditor::btnReplaceAll_Click);
    btnCloseFind->Click  += gcnew EventHandler(this, &DlgLocalizationEditor::btnCloseFind_Click);

    lblFindResult = gcnew Label();
    lblFindResult->Name = L"lblFindResult";
    lblFindResult->AutoSize = true;
    lblFindResult->Margin = System::Windows::Forms::Padding(S(6), S(6), S(4), S(2));

    pnlFindBar->Controls->Add(lblFindTitle);
    pnlFindBar->Controls->Add(txtFind);
    pnlFindBar->Controls->Add(lblReplaceTitle);
    pnlFindBar->Controls->Add(txtReplace);
    pnlFindBar->Controls->Add(cmbFindTarget);
    pnlFindBar->Controls->Add(chkFindCase);
    pnlFindBar->Controls->Add(chkFindWholeWord);
    pnlFindBar->Controls->Add(chkFindRegex);
    pnlFindBar->Controls->Add(btnFindPrev);
    pnlFindBar->Controls->Add(btnFindNext);
    pnlFindBar->Controls->Add(btnReplaceOne);
    pnlFindBar->Controls->Add(btnReplaceAll);
    pnlFindBar->Controls->Add(btnCloseFind);
    pnlFindBar->Controls->Add(lblFindResult);

    // 4. Status Bar (Dock Bottom)
    pnlStatusBar = gcnew Panel();
    pnlStatusBar->Name = L"pnlStatusBar";
    pnlStatusBar->Dock = DockStyle::Bottom;
    pnlStatusBar->Height = S(26);
    pnlStatusBar->Padding = System::Windows::Forms::Padding(S(10), 0, S(10), 0);
    pnlStatusBar->Paint += gcnew PaintEventHandler(&PaintTopDivider);

    lblStatusLeft = gcnew Label();
    lblStatusLeft->Name = L"lblStatusLeft";
    lblStatusLeft->Dock = DockStyle::Left;
    lblStatusLeft->AutoSize = true;
    lblStatusLeft->TextAlign = ContentAlignment::MiddleLeft;
    lblStatusLeft->Padding = System::Windows::Forms::Padding(0, S(4), 0, 0);

    lblStatusRight = gcnew Label();
    lblStatusRight->Name = L"lblStatusRight";
    lblStatusRight->Dock = DockStyle::Right;
    lblStatusRight->AutoSize = true;
    lblStatusRight->TextAlign = ContentAlignment::MiddleRight;
    lblStatusRight->Padding = System::Windows::Forms::Padding(0, S(4), 0, 0);

    pnlStatusBar->Controls->Add(lblStatusLeft);
    pnlStatusBar->Controls->Add(lblStatusRight);

    // 5. Main Split Container (Top: Virtual DataGridView, Bottom: Cell Inspector + Validation List)
    splitMain = gcnew SplitContainer();
    splitMain->Name = L"splitMain";
    splitMain->Size = System::Drawing::Size(S(1200), S(640));
    splitMain->Dock = DockStyle::Fill;
    splitMain->Orientation = Orientation::Horizontal;
    splitMain->SplitterWidth = S(5);
    splitMain->Panel1MinSize = S(120);
    splitMain->Panel2MinSize = S(100);

    dgvTable = gcnew DataGridView();
    dgvTable->Name = L"dgvTable";
    dgvTable->Dock = DockStyle::Fill;
    dgvTable->VirtualMode = true;
    dgvTable->AllowUserToAddRows = false;
    dgvTable->AllowUserToDeleteRows = false;
    dgvTable->AllowUserToOrderColumns = false;
    dgvTable->AllowUserToResizeRows = false;
    dgvTable->AutoGenerateColumns = false;
    dgvTable->BorderStyle = BorderStyle::None;
    dgvTable->CellBorderStyle = DataGridViewCellBorderStyle::Single;
    dgvTable->ColumnHeadersBorderStyle = DataGridViewHeaderBorderStyle::Single;
    dgvTable->RowHeadersBorderStyle = DataGridViewHeaderBorderStyle::Single;
    dgvTable->RowHeadersVisible = true;
    dgvTable->RowHeadersWidth = S(24);
    dgvTable->RowHeadersWidthSizeMode = DataGridViewRowHeadersWidthSizeMode::DisableResizing;
    dgvTable->ColumnHeadersHeight = S(28);
    dgvTable->ColumnHeadersHeightSizeMode = DataGridViewColumnHeadersHeightSizeMode::DisableResizing;
    dgvTable->RowTemplate->Height = S(24);
    dgvTable->SelectionMode = DataGridViewSelectionMode::CellSelect;
    dgvTable->MultiSelect = true;
    dgvTable->ClipboardCopyMode = DataGridViewClipboardCopyMode::Disable;
    dgvTable->EditMode = DataGridViewEditMode::EditOnKeystrokeOrF2;
    dgvTable->EnableHeadersVisualStyles = false;
    EnableDoubleBuffering(dgvTable);

    dgvTable->CellValueNeeded    += gcnew DataGridViewCellValueEventHandler(this, &DlgLocalizationEditor::dgvTable_CellValueNeeded);
    dgvTable->CellValuePushed    += gcnew DataGridViewCellValueEventHandler(this, &DlgLocalizationEditor::dgvTable_CellValuePushed);
    dgvTable->CellFormatting     += gcnew DataGridViewCellFormattingEventHandler(this, &DlgLocalizationEditor::dgvTable_CellFormatting);
    dgvTable->SelectionChanged   += gcnew EventHandler(this, &DlgLocalizationEditor::dgvTable_SelectionChanged);
    dgvTable->CurrentCellChanged += gcnew EventHandler(this, &DlgLocalizationEditor::dgvTable_SelectionChanged);
    dgvTable->CellMouseDown      += gcnew DataGridViewCellMouseEventHandler(this, &DlgLocalizationEditor::dgvTable_CellMouseDown);
    dgvTable->SizeChanged        += gcnew EventHandler(this, &DlgLocalizationEditor::dgvTable_SizeChanged);

    splitMain->Panel1->Controls->Add(dgvTable);

    // Bottom split (Left: Multiline Cell Editor, Right: Validation List)
    splitBottom = gcnew SplitContainer();
    splitBottom->Name = L"splitBottom";
    splitBottom->Size = System::Drawing::Size(S(1200), S(200));
    splitBottom->Dock = DockStyle::Fill;
    splitBottom->Orientation = Orientation::Vertical;
    splitBottom->SplitterWidth = S(5);
    splitBottom->Panel1MinSize = S(160);
    splitBottom->Panel2MinSize = S(160);

    // Bottom-Left: Active Cell Inspector
    pnlCellHeader = gcnew Panel();
    pnlCellHeader->Name = L"pnlCellHeader";
    pnlCellHeader->Dock = DockStyle::Top;
    pnlCellHeader->Height = S(28);
    pnlCellHeader->Padding = System::Windows::Forms::Padding(S(8), S(2), S(6), S(2));

    lblCellHeader = gcnew Label();
    lblCellHeader->Name = L"lblCellHeader";
    lblCellHeader->Dock = DockStyle::Fill;
    lblCellHeader->TextAlign = ContentAlignment::MiddleLeft;
    lblCellHeader->AutoEllipsis = true;

    btnCellRevert = gcnew Button();
    btnCellRevert->Name = L"btnCellRevert";
    btnCellRevert->Dock = DockStyle::Right;
    btnCellRevert->AutoSize = true;
    btnCellRevert->MinimumSize = System::Drawing::Size(S(26), S(22));
    btnCellRevert->Padding = System::Windows::Forms::Padding(S(6), 0, S(6), 0);
    btnCellRevert->Visible = false;
    btnCellRevert->Click += gcnew EventHandler(this, &DlgLocalizationEditor::btnCellRevert_Click);

    btnCellApply = gcnew Button();
    btnCellApply->Name = L"btnCellApply";
    btnCellApply->Dock = DockStyle::Right;
    btnCellApply->AutoSize = true;
    btnCellApply->MinimumSize = System::Drawing::Size(S(26), S(22));
    btnCellApply->Padding = System::Windows::Forms::Padding(S(6), 0, S(6), 0);
    btnCellApply->Enabled = false;
    btnCellApply->Click += gcnew EventHandler(this, &DlgLocalizationEditor::btnCellApply_Click);

    pnlCellHeader->Controls->Add(lblCellHeader);
    pnlCellHeader->Controls->Add(btnCellApply);
    pnlCellHeader->Controls->Add(btnCellRevert);

    txtCellEditor = gcnew TextBox();
    txtCellEditor->Name = L"txtCellEditor";
    txtCellEditor->Dock = DockStyle::Fill;
    txtCellEditor->Multiline = true;
    txtCellEditor->ScrollBars = ScrollBars::Vertical;
    txtCellEditor->AcceptsReturn = true;
    txtCellEditor->WordWrap = true;
    txtCellEditor->BorderStyle = BorderStyle::None;
    txtCellEditor->TextChanged += gcnew EventHandler(this, &DlgLocalizationEditor::txtCellEditor_TextChanged);
    txtCellEditor->Leave       += gcnew EventHandler(this, &DlgLocalizationEditor::txtCellEditor_Leave);
    txtCellEditor->KeyDown     += gcnew KeyEventHandler(this, &DlgLocalizationEditor::txtCellEditor_KeyDown);

    splitBottom->Panel1->Controls->Add(txtCellEditor);
    splitBottom->Panel1->Controls->Add(pnlCellHeader);

    // Bottom-Right: Validation Panel
    pnlIssuesHeader = gcnew Panel();
    pnlIssuesHeader->Name = L"pnlIssuesHeader";
    pnlIssuesHeader->Dock = DockStyle::Top;
    pnlIssuesHeader->Height = S(28);
    pnlIssuesHeader->Padding = System::Windows::Forms::Padding(S(8), S(2), S(6), S(2));

    lblIssuesHeader = gcnew Label();
    lblIssuesHeader->Name = L"lblIssuesHeader";
    lblIssuesHeader->Dock = DockStyle::Fill;
    lblIssuesHeader->TextAlign = ContentAlignment::MiddleLeft;
    lblIssuesHeader->AutoEllipsis = true;

    btnIssuesRefresh = gcnew Button();
    btnIssuesRefresh->Name = L"btnIssuesRefresh";
    btnIssuesRefresh->Dock = DockStyle::Right;
    btnIssuesRefresh->AutoSize = true;
    btnIssuesRefresh->MinimumSize = System::Drawing::Size(S(26), S(22));
    btnIssuesRefresh->Padding = System::Windows::Forms::Padding(S(6), 0, S(6), 0);
    btnIssuesRefresh->Click += gcnew EventHandler(this, &DlgLocalizationEditor::btnValidate_Click);

    pnlIssuesHeader->Controls->Add(lblIssuesHeader);
    pnlIssuesHeader->Controls->Add(btnIssuesRefresh);

    lstIssues = gcnew ListView();
    lstIssues->Name = L"lstIssues";
    lstIssues->Dock = DockStyle::Fill;
    lstIssues->View = System::Windows::Forms::View::Details;
    lstIssues->FullRowSelect = true;
    lstIssues->HideSelection = false;
    lstIssues->BorderStyle = BorderStyle::None;
    lstIssues->HeaderStyle = ColumnHeaderStyle::Nonclickable;
    lstIssues->Columns->Add(L"Type", S(52));
    lstIssues->Columns->Add(L"#", S(54));
    lstIssues->Columns->Add(L"Lang", S(48));
    lstIssues->Columns->Add(L"Details", S(300));
    lstIssues->DoubleClick += gcnew EventHandler(this, &DlgLocalizationEditor::lstIssues_DoubleClick);
    lstIssues->SizeChanged += gcnew EventHandler(this, &DlgLocalizationEditor::lstIssues_SizeChanged);
    EnableDoubleBuffering(lstIssues);

    splitBottom->Panel2->Controls->Add(lstIssues);
    splitBottom->Panel2->Controls->Add(pnlIssuesHeader);

    splitMain->Panel2->Controls->Add(splitBottom);

    // Dock z-order: Fill first (BringToFront at end), then Top/Bottom bars
    this->Controls->Add(splitMain);
    this->Controls->Add(pnlFindBar);
    this->Controls->Add(pnlFilterBar);
    this->Controls->Add(pnlTopActions);
    this->Controls->Add(pnlStatusBar);
    splitMain->BringToFront();

    this->ResumeLayout(false);
    this->PerformLayout();
}

static void AddMenuStripItem(System::Windows::Forms::ContextMenuStrip^ menu, String^ name, String^ text, String^ tag, EventHandler^ handler) {
    ToolStripMenuItem^ mi = gcnew ToolStripMenuItem(text);
    mi->Name = name;
    mi->Tag = tag;
    mi->Click += handler;
    menu->Items->Add(mi);
}

void DlgLocalizationEditor::BuildToolbarMenus() {
    // Open dropdown menu
    ctxOpenMenu = gcnew System::Windows::Forms::ContextMenuStrip();
    ctxOpenMenu->Name = L"ctxOpenMenu";
    EventHandler^ openDispatch = gcnew EventHandler(this, &DlgLocalizationEditor::btnOpenMenu_Click);
    AddMenuStripItem(ctxOpenMenu, L"miLocOpenVfs", T(L"Load from Open Game (VFS)...", L"Загрузить из открытой игры (VFS)..."), L"open_vfs", openDispatch);
    AddMenuStripItem(ctxOpenMenu, L"miLocOpenFolder", T(L"Open Folder with .lng Files...", L"Открыть папку с .lng файлами..."), L"open_folder", openDispatch);
    AddMenuStripItem(ctxOpenMenu, L"miLocOpenSingle", T(L"Open Single .lng File...", L"Открыть один .lng файл..."), L"open_single", openDispatch);
    ctxOpenMenu->Items->Add(gcnew ToolStripSeparator());
    AddMenuStripItem(ctxOpenMenu, L"miLocApplyOverlay", T(L"Apply Mod Overlay Folder (Diff)...", L"Наложить папку мода (Mod Overlay / Diff)..."), L"open_overlay", openDispatch);
    AddMenuStripItem(ctxOpenMenu, L"miLocSetBase", T(L"Set Current State as Base Snapshot", L"Зафиксировать текущее состояние как базу"), L"set_base", openDispatch);

    // Sources dropdown menu
    ctxSourceMenu = gcnew System::Windows::Forms::ContextMenuStrip();
    ctxSourceMenu->Name = L"ctxSourceMenu";
    EventHandler^ srcDispatch = gcnew EventHandler(this, &DlgLocalizationEditor::btnSourceMenu_Click);

    AddMenuStripItem(ctxSourceMenu, L"miLocImportMulti", T(L"Import Multi-Lang Source (TSV / CSV / JSON)...", L"Импорт исходника (TSV / CSV / JSON)..."), L"imp_multi", srcDispatch);
    AddMenuStripItem(ctxSourceMenu, L"miLocImportXml", T(L"Import Excel 2003 XML (into active language)...", L"Импорт Excel 2003 XML (в активный язык)..."), L"imp_xml", srcDispatch);
    ctxSourceMenu->Items->Add(gcnew ToolStripSeparator());
    AddMenuStripItem(ctxSourceMenu, L"miLocExportTsvAll", T(L"Export TSV (All Rows)...", L"Экспорт TSV (вся таблица)..."), L"exp_tsv_all", srcDispatch);
    AddMenuStripItem(ctxSourceMenu, L"miLocExportCsvAll", T(L"Export CSV for Excel UTF-8 BOM (All Rows)...", L"Экспорт CSV для Excel (вся таблица)..."), L"exp_csv_all", srcDispatch);
    AddMenuStripItem(ctxSourceMenu, L"miLocExportJsonAll", T(L"Export JSON (All Rows)...", L"Экспорт JSON (вся таблица)..."), L"exp_json_all", srcDispatch);
    ctxSourceMenu->Items->Add(gcnew ToolStripSeparator());
    AddMenuStripItem(ctxSourceMenu, L"miLocExportTsvMod", T(L"Export TSV (Modified + Added Only)...", L"Экспорт TSV (только правки мода)..."), L"exp_tsv_mod", srcDispatch);
    AddMenuStripItem(ctxSourceMenu, L"miLocExportCsvMod", T(L"Export CSV (Modified + Added Only)...", L"Экспорт CSV (только правки мода)..."), L"exp_csv_mod", srcDispatch);
    AddMenuStripItem(ctxSourceMenu, L"miLocExportJsonMod", T(L"Export JSON (Modified + Added Only)...", L"Экспорт JSON (только правки мода)..."), L"exp_json_mod", srcDispatch);
    ctxSourceMenu->Items->Add(gcnew ToolStripSeparator());
    AddMenuStripItem(ctxSourceMenu, L"miLocExportXml", T(L"Export Excel 2003 XML (active language)...", L"Экспорт Excel 2003 XML (активный язык)..."), L"exp_xml", srcDispatch);

    // Grid context menu
    ctxGridMenu = gcnew System::Windows::Forms::ContextMenuStrip();
    ctxGridMenu->Name = L"ctxGridMenu";
    EventHandler^ gridDispatch = gcnew EventHandler(this, &DlgLocalizationEditor::btnSourceMenu_Click);

    AddMenuStripItem(ctxGridMenu, L"miLocGridCopy", T(L"Copy Selection (TSV)   Ctrl+C", L"Копировать (TSV)   Ctrl+C"), L"grid_copy", gridDispatch);
    AddMenuStripItem(ctxGridMenu, L"miLocGridPaste", T(L"Paste (TSV / Excel)   Ctrl+V", L"Вставить (TSV / Excel)   Ctrl+V"), L"grid_paste", gridDispatch);
    AddMenuStripItem(ctxGridMenu, L"miLocGridClear", T(L"Clear Cells   Del", L"Очистить ячейки   Del"), L"grid_clear", gridDispatch);
    ctxGridMenu->Items->Add(gcnew ToolStripSeparator());
    AddMenuStripItem(ctxGridMenu, L"miLocGridInsAbove", T(L"Insert Row Above", L"Вставить строку выше"), L"grid_ins_above", gridDispatch);
    AddMenuStripItem(ctxGridMenu, L"miLocGridInsBelow", T(L"Insert Row Below", L"Вставить строку ниже"), L"grid_ins_below", gridDispatch);
    AddMenuStripItem(ctxGridMenu, L"miLocGridDup", T(L"Duplicate Selected Rows", L"Дублировать выбранные строки"), L"grid_dup", gridDispatch);
    AddMenuStripItem(ctxGridMenu, L"miLocGridDel", T(L"Delete Selected Rows", L"Удалить выбранные строки"), L"grid_del", gridDispatch);
    ctxGridMenu->Items->Add(gcnew ToolStripSeparator());
    AddMenuStripItem(ctxGridMenu, L"miLocGridRevert", T(L"Revert Selected Cells to Base", L"Вернуть выделенные ячейки к оригиналу"), L"grid_revert", gridDispatch);
    AddMenuStripItem(ctxGridMenu, L"miLocGridCopyKey", T(L"Copy Key Name", L"Копировать имя ключа"), L"grid_copy_key", gridDispatch);

    dgvTable->ContextMenuStrip = ctxGridMenu;
}

void DlgLocalizationEditor::ApplyThemeStyles() {
    MetroEXControls::MetroTheme::Apply(this);

    pnlTopActions->BackColor = MetroEXControls::MetroTheme::SurfacePanel;
    pnlFilterBar->BackColor  = MetroEXControls::MetroTheme::SurfacePanel;
    pnlLangChecks->BackColor = MetroEXControls::MetroTheme::SurfacePanel;
    pnlFindBar->BackColor    = MetroEXControls::MetroTheme::SurfaceElevated;
    pnlStatusBar->BackColor  = MetroEXControls::MetroTheme::SurfacePanel;
    pnlCellHeader->BackColor = MetroEXControls::MetroTheme::SurfaceElevated;
    pnlIssuesHeader->BackColor = MetroEXControls::MetroTheme::SurfaceElevated;

    splitMain->BackColor   = MetroEXControls::MetroTheme::BorderSubtle;
    splitBottom->BackColor = MetroEXControls::MetroTheme::BorderSubtle;

    // Virtual DataGridView dark tactical palette
    dgvTable->BackgroundColor = MetroEXControls::MetroTheme::SurfaceBase;
    dgvTable->GridColor       = MetroEXControls::MetroTheme::BorderSubtle;

    dgvTable->DefaultCellStyle->BackColor          = MetroEXControls::MetroTheme::SurfaceInput;
    dgvTable->DefaultCellStyle->ForeColor          = MetroEXControls::MetroTheme::TextPrimary;
    dgvTable->DefaultCellStyle->SelectionBackColor = MetroEXControls::MetroTheme::SurfaceSelected;
    dgvTable->DefaultCellStyle->SelectionForeColor = MetroEXControls::MetroTheme::TextPrimary;
    dgvTable->DefaultCellStyle->Font               = MetroEXControls::MetroTheme::FontUi;

    dgvTable->AlternatingRowsDefaultCellStyle->BackColor          = Color::FromArgb(20, 19, 16);
    dgvTable->AlternatingRowsDefaultCellStyle->ForeColor          = MetroEXControls::MetroTheme::TextPrimary;
    dgvTable->AlternatingRowsDefaultCellStyle->SelectionBackColor = MetroEXControls::MetroTheme::SurfaceSelected;
    dgvTable->AlternatingRowsDefaultCellStyle->SelectionForeColor = MetroEXControls::MetroTheme::TextPrimary;

    dgvTable->ColumnHeadersDefaultCellStyle->BackColor          = MetroEXControls::MetroTheme::SurfaceElevated;
    dgvTable->ColumnHeadersDefaultCellStyle->ForeColor          = MetroEXControls::MetroTheme::TextPrimary;
    dgvTable->ColumnHeadersDefaultCellStyle->SelectionBackColor = MetroEXControls::MetroTheme::SurfaceElevated;
    dgvTable->ColumnHeadersDefaultCellStyle->SelectionForeColor = MetroEXControls::MetroTheme::TextPrimary;
    dgvTable->ColumnHeadersDefaultCellStyle->Font               = MetroEXControls::MetroTheme::FontUiSemiBold;

    dgvTable->RowHeadersDefaultCellStyle->BackColor          = MetroEXControls::MetroTheme::SurfacePanel;
    dgvTable->RowHeadersDefaultCellStyle->ForeColor          = MetroEXControls::MetroTheme::TextMuted;
    dgvTable->RowHeadersDefaultCellStyle->SelectionBackColor = MetroEXControls::MetroTheme::AccentPrimary;
    dgvTable->RowHeadersDefaultCellStyle->SelectionForeColor = Color::Black;

    txtCellEditor->BackColor = MetroEXControls::MetroTheme::SurfaceInput;
    txtCellEditor->ForeColor = MetroEXControls::MetroTheme::TextPrimary;
    txtCellEditor->Font      = MetroEXControls::MetroTheme::FontUi;

    lstIssues->BackColor = MetroEXControls::MetroTheme::SurfaceInput;
    lstIssues->ForeColor = MetroEXControls::MetroTheme::TextPrimary;
    lstIssues->Font      = MetroEXControls::MetroTheme::FontUi;

    lblCellHeader->Font   = MetroEXControls::MetroTheme::FontUiSemiBold;
    lblIssuesHeader->Font = MetroEXControls::MetroTheme::FontUiSemiBold;
    lblStatusLeft->ForeColor  = MetroEXControls::MetroTheme::TextSecondary;
    lblStatusRight->ForeColor = MetroEXControls::MetroTheme::TextSecondary;
    lblFindResult->ForeColor  = MetroEXControls::MetroTheme::TextSecondary;

    MetroEXControls::MetroTheme::StyleContextMenu(ctxOpenMenu);
    MetroEXControls::MetroTheme::StyleContextMenu(ctxSourceMenu);
    MetroEXControls::MetroTheme::StyleContextMenu(ctxGridMenu);
}

void DlgLocalizationEditor::ApplyLocalization() {
    mSuppressEvents = true;

    UpdateWindowTitle();
    btnOpenMenu->Text    = T(L"Open ▼", L"Открыть ▼");
    btnSourceMenu->Text  = T(L"Sources ▼", L"Исходники ▼");
    btnCompile->Text     = T(L"Compile .lng...", L"Собрать .lng...");
    btnAddRow->Text      = T(L"+ Row", L"+ Строка");
    btnDuplicate->Text   = T(L"Duplicate", L"Дублировать");
    btnDelete->Text      = T(L"Delete", L"Удалить");
    btnCopyCol->Text     = T(L"Copy Column...", L"Копировать колонку...");
    btnFindReplace->Text = T(L"Find / Replace", L"Найти / Заменить");
    btnValidate->Text    = T(L"Validate", L"Проверить");
    lblLangsTitle->Text  = T(L"Languages:", L"Языки:");
    btnAddLang->Text     = T(L"+ Lang", L"+ Язык");

    lblFindTitle->Text    = T(L"Find:", L"Найти:");
    lblReplaceTitle->Text = T(L"Replace:", L"Заменить:");
    chkFindCase->Text     = T(L"Match case", L"Регистр");
    chkFindWholeWord->Text = T(L"Whole word", L"Слово целиком");
    chkFindRegex->Text    = L"Regex";
    btnReplaceOne->Text   = T(L"Replace", L"Заменить");
    btnReplaceAll->Text   = T(L"Replace All", L"Заменить все");

    btnCellApply->Text     = T(L"Apply (Ctrl+Enter)", L"Применить (Ctrl+Enter)");
    btnCellRevert->Text    = T(L"Revert", L"Оригинал");
    btnIssuesRefresh->Text = T(L"Check", L"Проверить");

    lstIssues->Columns[0]->Text = T(L"Type", L"Тип");
    lstIssues->Columns[1]->Text = T(L"Row", L"Строка");
    lstIssues->Columns[2]->Text = T(L"Lang", L"Язык");
    lstIssues->Columns[3]->Text = T(L"Description", L"Описание");

    const int prevScope = cmbSearchScope->SelectedIndex >= 0 ? cmbSearchScope->SelectedIndex : 0;
    cmbSearchScope->Items->Clear();
    cmbSearchScope->Items->Add(T(L"Key + Text", L"Ключ + Текст"));
    cmbSearchScope->Items->Add(T(L"Key only", L"Только ключ"));
    cmbSearchScope->Items->Add(T(L"Text only", L"Только текст"));
    cmbSearchScope->SelectedIndex = prevScope < cmbSearchScope->Items->Count ? prevScope : 0;

    const int prevStatus = cmbStatusFilter->SelectedIndex >= 0 ? cmbStatusFilter->SelectedIndex : 0;
    cmbStatusFilter->Items->Clear();
    cmbStatusFilter->Items->Add(T(L"All rows", L"Все строки"));
    cmbStatusFilter->Items->Add(T(L"Modified + Added", L"Изменённые и новые"));
    cmbStatusFilter->Items->Add(T(L"Modified only", L"Только изменённые"));
    cmbStatusFilter->Items->Add(T(L"Added only", L"Только новые"));
    cmbStatusFilter->Items->Add(T(L"Empty translations", L"Пустые переводы"));
    cmbStatusFilter->Items->Add(T(L"All issues", L"Все проблемы"));
    cmbStatusFilter->Items->Add(T(L"Errors only", L"Только ошибки"));
    cmbStatusFilter->SelectedIndex = prevStatus < cmbStatusFilter->Items->Count ? prevStatus : 0;

    mToolTip->SetToolTip(btnOpenMenu, T(L"Load .lng files from open game VFS, disk folder, or apply a Mod Overlay",
                                        L"Загрузить .lng из VFS игры, папки на диске или наложить папку мода (Mod Overlay)"));
    mToolTip->SetToolTip(btnSourceMenu, T(L"Import or export multi-language source files (TSV, CSV, JSON, Excel 2003 XML)",
                                          L"Импорт и экспорт многоязычных исходников (TSV, CSV, JSON, Excel 2003 XML)"));
    mToolTip->SetToolTip(btnCompile, T(L"Compile selected languages into binary stable_<lang>.lng files (Ctrl+S)",
                                       L"Собрать выбранные языки в бинарные файлы stable_<lang>.lng (Ctrl+S)"));
    mToolTip->SetToolTip(btnCopyCol, T(L"Copy text from one language column to another (e.g. RU -> US for empty cells)",
                                       L"Скопировать текст из одного языка в другой (например RU → US для пустых строк)"));
    mToolTip->SetToolTip(btnFindReplace, T(L"Toggle Find & Replace bar (Ctrl+H)", L"Открыть панель поиска и замены (Ctrl+H)"));
    mToolTip->SetToolTip(btnValidate, T(L"Check duplicate keys, missing translations, placeholders (%s, $action$) and font charset risks",
                                        L"Проверить дубли ключей, пустые переводы, теги (%s, $action$) и риски отсутствия глифов в шрифте"));

    if (txtSearch->IsHandleCreated) {
        SetCueBanner(txtSearch, T(L"Search key or text (Ctrl+F)...", L"Поиск по ключу или тексту (Ctrl+F)..."));
    }

    mSuppressEvents = false;
}

void DlgLocalizationEditor::UpdateWindowTitle() {
    String^ baseTitle = T(L"Localization Editor (Multi-Lang)", L"Редактор локализации (Multi-Lang)");
    if (!mWorkspace->GetSourceLabel().empty()) {
        baseTitle += L" — " + ToNetString(mWorkspace->GetSourceLabel());
    }
    if (mWorkspace->HasModOverlay()) {
        baseTitle += T(L" [Mod Overlay]", L" [Mod Overlay]");
    }
    if (mWorkspace->IsDirty()) {
        baseTitle += L" *";
    }
    this->Text = baseTitle;
}

void DlgLocalizationEditor::DlgLocalizationEditor_Shown(Object^, EventArgs^) {
    MetroEXControls::DarkTitleBar::ApplyToForm(this);
    SetCueBanner(txtSearch, T(L"Search key or text (Ctrl+F)...", L"Поиск по ключу или тексту (Ctrl+F)..."));

    // Safely position splitters once real client dimensions exist
    try {
        if (splitMain->Height > splitMain->Panel1MinSize + splitMain->Panel2MinSize + S(20)) {
            int desired = scast<int>(splitMain->Height * 0.72);
            int maxDist = splitMain->Height - splitMain->Panel2MinSize - splitMain->SplitterWidth;
            if (desired < splitMain->Panel1MinSize) desired = splitMain->Panel1MinSize;
            if (desired > maxDist) desired = maxDist;
            splitMain->SplitterDistance = desired;
        }
        if (splitBottom->Width > splitBottom->Panel1MinSize + splitBottom->Panel2MinSize + S(20)) {
            int desired = scast<int>(splitBottom->Width * 0.54);
            int maxDist = splitBottom->Width - splitBottom->Panel2MinSize - splitBottom->SplitterWidth;
            if (desired < splitBottom->Panel1MinSize) desired = splitBottom->Panel1MinSize;
            if (desired > maxDist) desired = maxDist;
            splitBottom->SplitterDistance = desired;
        }
    } catch (...) {
    }

    // Rebalance visible language column widths in O(K) without clearing columns
    FitVisibleLanguageColumns();
    if (!mFilteredRows->empty() && dgvTable->Columns->Count > 1 && dgvTable->RowCount > 0) {
        size_t curRow = 0;
        int curWsCol = -1;
        if (!GetCurrentWorkspaceCell(curRow, curWsCol) || curWsCol < 0) {
            const int defCol = (dgvTable->Columns->Count > 2) ? 2 : 1;
            dgvTable->ClearSelection();
            dgvTable->CurrentCell = dgvTable[defCol, 0];
            dgvTable[defCol, 0]->Selected = true;
            SyncCellInspectorFromCurrentCell();
        }
    }
    lstIssues_SizeChanged(nullptr, EventArgs::Empty);
}

void DlgLocalizationEditor::DlgLocalizationEditor_FormClosing(Object^, FormClosingEventArgs^ e) {
    CommitCellInspectorIfDirty();
    if (!ConfirmDiscardUnsaved()) {
        e->Cancel = true;
    }
}

bool DlgLocalizationEditor::ConfirmDiscardUnsaved() {
    if (!mWorkspace->IsDirty()) {
        return true;
    }
    System::Windows::Forms::DialogResult dr = MessageBox::Show(
        this,
        T(L"You have unsaved localization edits. Discard changes and continue?",
          L"Есть несохранённые правки локализации. Отменить изменения и продолжить?"),
        T(L"Unsaved Changes", L"Несохранённые изменения"),
        MessageBoxButtons::YesNo,
        MessageBoxIcon::Warning);
    return dr == System::Windows::Forms::DialogResult::Yes;
}

bool DlgLocalizationEditor::LoadFromActiveVfs(String^ focusLangCode, String^ focusKey, String^ initialSearch) {
    const MetroFileSystem& mfs = MetroFileSystem::Get();
    if (mfs.Empty()) {
        return false;
    }

    CharString err;
    if (!mWorkspace->LoadFromVfs(mfs, "content\\localization", &err)) {
        MessageBox::Show(this, ToNetString(err), T(L"Localization Editor", L"Редактор локализации"),
                         MessageBoxButtons::OK, MessageBoxIcon::Warning);
        return false;
    }

    // By default show RU + US + focused language (or first 3 if neither) when there are > 4 languages
    // so the grid is immediately readable without horizontal overwhelm; all other languages remain 1 click away!
    if (mWorkspace->GetLanguageCount() > 4) {
        const CharString focusNorm = !String::IsNullOrEmpty(focusLangCode)
            ? mex::LocalizationWorkspace::NormalizeLanguageCode(NetToCharStr(focusLangCode))
            : CharString();
        bool anyEnabled = false;
        for (size_t i = 0; i < mWorkspace->GetLanguageCount(); ++i) {
            const CharString& code = mWorkspace->GetLanguage(i).code;
            const bool show = (code == "ru" || code == "us" || (!focusNorm.empty() && code == focusNorm));
            mWorkspace->SetLanguageVisible(i, show);
            if (show) anyEnabled = true;
        }
        if (!anyEnabled) {
            for (size_t i = 0; i < (std::min<size_t>)(3, mWorkspace->GetLanguageCount()); ++i) {
                mWorkspace->SetLanguageVisible(i, true);
            }
        }
    }

    mWorkspace->Validate();
    RebuildLanguageBar();
    RebuildGridColumns();

    mSuppressEvents = true;
    txtSearch->Text = (initialSearch != nullptr) ? initialSearch : String::Empty;
    cmbStatusFilter->SelectedIndex = 0;
    mSuppressEvents = false;

    RebuildFilteredRows(false);
    RefreshIssuesList();
    UpdateStatusAndButtons();

    if (!String::IsNullOrEmpty(focusKey) || !String::IsNullOrEmpty(focusLangCode)) {
        FocusLanguageAndKey(focusLangCode, focusKey);
    }
    return true;
}

bool DlgLocalizationEditor::LoadFromDiskFolderPath(String^ folderPath) {
    if (String::IsNullOrEmpty(folderPath)) {
        return false;
    }
    CharString err;
    if (!mWorkspace->LoadFromDiskFolder(StringToPath(folderPath), &err)) {
        MessageBox::Show(this, ToNetString(err), T(L"Localization Editor", L"Редактор локализации"),
                         MessageBoxButtons::OK, MessageBoxIcon::Warning);
        return false;
    }

    mWorkspace->Validate();
    RebuildLanguageBar();
    RebuildGridColumns();
    RebuildFilteredRows(false);
    RefreshIssuesList();
    UpdateStatusAndButtons();
    return true;
}

void DlgLocalizationEditor::FocusLanguageAndKey(String^ langCode, String^ key) {
    int targetWsCol = 0;
    if (!String::IsNullOrEmpty(langCode)) {
        const int li = mWorkspace->FindLanguageByCode(NetToCharStr(langCode));
        if (li >= 0) {
            if (!mWorkspace->GetLanguage(scast<size_t>(li)).visible) {
                mWorkspace->SetLanguageVisible(scast<size_t>(li), true);
                RebuildLanguageBar();
                RebuildGridColumns();
            }
            targetWsCol = li + 1;
        }
    }

    if (!String::IsNullOrEmpty(key)) {
        const CharString targetKey = NetToCharStr(key);
        for (size_t r = 0; r < mWorkspace->GetRowCount(); ++r) {
            if (mWorkspace->GetRow(r).key == targetKey) {
                NavigateToWorkspaceCell(r, targetWsCol);
                return;
            }
        }
    } else if (mFilteredRows->size() > 0 && targetWsCol > 0) {
        NavigateToWorkspaceCell((*mFilteredRows)[0], targetWsCol);
    }
}

void DlgLocalizationEditor::RunValidationNow() {
    CommitCellInspectorIfDirty();
    mWorkspace->Validate();
    RefreshIssuesList();
    RefreshGridVisuals();
    UpdateStatusAndButtons();
}

String^ DlgLocalizationEditor::GetStateSummaryJson() {
    mex::JsonBuilder jb;
    jb.BeginObject();
    jb.KVString("source", mWorkspace->GetSourceLabel());
    jb.KVUInt("totalRows", mWorkspace->GetRowCount());
    jb.KVUInt("filteredRows", mFilteredRows->size());
    jb.KVUInt("languages", mWorkspace->GetLanguageCount());
    jb.KVUInt("modifiedRows", mWorkspace->CountModifiedRows());
    jb.KVUInt("addedRows", mWorkspace->CountAddedRows());
    jb.KVUInt("errors", mWorkspace->GetErrorCount());
    jb.KVUInt("warnings", mWorkspace->GetWarningCount());
    jb.KVBool("dirty", mWorkspace->IsDirty());
    jb.KVBool("hasOverlay", mWorkspace->HasModOverlay());
    jb.KVInt("windowWidth", this->Width);
    jb.KVInt("windowHeight", this->Height);
    jb.KVInt("gridColumns", dgvTable->Columns->Count);
    jb.EndObject();
    return ToNetString(jb.Str());
}

void DlgLocalizationEditor::RebuildLanguageBar() {
    mSuppressEvents = true;
    pnlLangChecks->SuspendLayout();
    pnlLangChecks->Controls->Clear();

    for (size_t i = 0; i < mWorkspace->GetLanguageCount(); ++i) {
        const auto& lang = mWorkspace->GetLanguage(i);
        CheckBox^ chk = gcnew CheckBox();
        chk->Name = L"chkLang_" + ToNetString(lang.code);
        chk->Text = ToNetString(lang.displayName);
        chk->Checked = lang.visible;
        chk->AutoSize = true;
        chk->Tag = scast<int>(i);
        chk->Margin = System::Windows::Forms::Padding(0, S(3), S(10), S(2));
        chk->ForeColor = lang.visible ? MetroEXControls::MetroTheme::TextPrimary : MetroEXControls::MetroTheme::TextMuted;
        chk->BackColor = MetroEXControls::MetroTheme::SurfacePanel;
        chk->CheckedChanged += gcnew EventHandler(this, &DlgLocalizationEditor::chkLang_CheckedChanged);
        mToolTip->SetToolTip(chk, ToNetString(lang.fileName));
        pnlLangChecks->Controls->Add(chk);
    }

    pnlLangChecks->ResumeLayout(true);

    // Refresh Find & Replace target dropdown
    const int prevTarget = cmbFindTarget->SelectedIndex >= 0 ? cmbFindTarget->SelectedIndex : 0;
    cmbFindTarget->Items->Clear();
    cmbFindTarget->Items->Add(T(L"All visible", L"Все видимые"));
    cmbFindTarget->Items->Add(T(L"Key", L"Ключ"));
    for (size_t i = 0; i < mWorkspace->GetLanguageCount(); ++i) {
        cmbFindTarget->Items->Add(ToNetString(mWorkspace->GetLanguage(i).displayName));
    }
    cmbFindTarget->SelectedIndex = prevTarget < cmbFindTarget->Items->Count ? prevTarget : 0;

    mSuppressEvents = false;
}

void DlgLocalizationEditor::RebuildGridColumns() {
    dgvTable->EndEdit();
    dgvTable->SuspendLayout();
    // CRITICAL for WinForms VirtualMode DataGridView: reset RowCount to 0 before Columns->Clear()
    // so WinForms never unshares 27,000+ rows during column rebuild!
    dgvTable->RowCount = 0;
    dgvTable->Columns->Clear();
    mGridToWsCol->clear();

    // Col 0: # (original row index + status marker)
    DataGridViewTextBoxColumn^ colNum = gcnew DataGridViewTextBoxColumn();
    colNum->Name = L"colNum";
    colNum->HeaderText = L"#";
    colNum->ReadOnly = true;
    colNum->Frozen = true;
    colNum->Width = S(60);
    colNum->SortMode = DataGridViewColumnSortMode::NotSortable;
    colNum->DefaultCellStyle->Alignment = DataGridViewContentAlignment::MiddleRight;
    colNum->DefaultCellStyle->ForeColor = MetroEXControls::MetroTheme::TextMuted;
    dgvTable->Columns->Add(colNum);
    mGridToWsCol->push_back(-1);

    // Col 1: Key
    DataGridViewTextBoxColumn^ colKey = gcnew DataGridViewTextBoxColumn();
    colKey->Name = L"colKey";
    colKey->HeaderText = T(L"Key", L"Ключ");
    colKey->Frozen = true;
    colKey->Width = S(240);
    colKey->SortMode = DataGridViewColumnSortMode::NotSortable;
    colKey->DefaultCellStyle->Font = MetroEXControls::MetroTheme::FontMono;
    dgvTable->Columns->Add(colKey);
    mGridToWsCol->push_back(0);

    // Count visible languages to pick generous edge-to-edge column width (no spurious horizontal scrollbar)
    size_t visCount = 0;
    for (size_t i = 0; i < mWorkspace->GetLanguageCount(); ++i) {
        if (mWorkspace->GetLanguage(i).visible) {
            ++visCount;
        }
    }
    const int fixedW = dgvTable->RowHeadersWidth + S(60) + S(240) + SystemInformation::VerticalScrollBarWidth + 4;
    const int availW = (std::max)(S(360), dgvTable->ClientSize.Width - fixedW);
    const int langColW = (visCount > 0 && visCount <= 3)
        ? (std::max)(S(220), availW / scast<int>(visCount))
        : S(280);

    for (size_t i = 0; i < mWorkspace->GetLanguageCount(); ++i) {
        const auto& lang = mWorkspace->GetLanguage(i);
        if (!lang.visible) {
            continue;
        }
        DataGridViewTextBoxColumn^ col = gcnew DataGridViewTextBoxColumn();
        col->Name = L"colLang_" + ToNetString(lang.code);
        col->HeaderText = ToNetString(lang.displayName + " (" + lang.fileName + ")");
        col->Width = langColW;
        col->SortMode = DataGridViewColumnSortMode::NotSortable;
        dgvTable->Columns->Add(col);
        mGridToWsCol->push_back(scast<int>(i + 1));
    }

    dgvTable->ResumeLayout(true);
    if (!mFilteredRows->empty()) {
        dgvTable->RowCount = scast<int>(mFilteredRows->size());
    }
    FitVisibleLanguageColumns();
    dgvTable->Invalidate();
}

void DlgLocalizationEditor::FitVisibleLanguageColumns() {
    if (dgvTable == nullptr || dgvTable->Columns->Count <= 2) {
        return;
    }
    const int visLangCols = dgvTable->Columns->Count - 2;
    if (visLangCols <= 0 || visLangCols > 4) {
        return;
    }
    const int clientW = dgvTable->ClientSize.Width;
    if (clientW < S(300)) {
        return;
    }
    const int fixedW = dgvTable->RowHeadersWidth + dgvTable->Columns[0]->Width + dgvTable->Columns[1]->Width +
                       SystemInformation::VerticalScrollBarWidth + 4;
    const int availW = (std::max)(S(360), clientW - fixedW);
    const int langColW = (std::max)(S(220), availW / visLangCols);
    for (int gc = 2; gc < dgvTable->Columns->Count; ++gc) {
        if (dgvTable->Columns[gc]->Width != langColW) {
            dgvTable->Columns[gc]->Width = langColW;
        }
    }
}

void DlgLocalizationEditor::dgvTable_SizeChanged(Object^, EventArgs^) {
    FitVisibleLanguageColumns();
}

void DlgLocalizationEditor::RebuildFilteredRows(bool preserveFocus) {
    size_t prevRow = 0;
    int prevCol = -1;
    const bool hadFocus = preserveFocus && GetCurrentWorkspaceCell(prevRow, prevCol) && prevCol >= 0;

    mex::LocFilterOptions opts;
    opts.query = NetToWideStr(txtSearch->Text);
    const int scopeIdx = cmbSearchScope->SelectedIndex;
    opts.searchScope = (scopeIdx == 1) ? mex::LocSearchScope::KeyOnly
                     : (scopeIdx == 2) ? mex::LocSearchScope::VisibleTextOnly
                     : mex::LocSearchScope::KeyAndVisibleText;

    const int statusIdx = cmbStatusFilter->SelectedIndex;
    switch (statusIdx) {
        case 1: opts.statusFilter = mex::LocStatusFilter::ModifiedOrAdded; break;
        case 2: opts.statusFilter = mex::LocStatusFilter::ModifiedOnly; break;
        case 3: opts.statusFilter = mex::LocStatusFilter::AddedOnly; break;
        case 4: opts.statusFilter = mex::LocStatusFilter::EmptyInVisible; break;
        case 5: opts.statusFilter = mex::LocStatusFilter::IssuesOnly; break;
        case 6: opts.statusFilter = mex::LocStatusFilter::ErrorsOnly; break;
        default: opts.statusFilter = mex::LocStatusFilter::All; break;
    }

    mWorkspace->BuildFilteredView(opts, *mFilteredRows);

    dgvTable->EndEdit();
    dgvTable->RowCount = scast<int>(mFilteredRows->size());
    dgvTable->Invalidate();

    bool restoredFocus = false;
    if (hadFocus && !mFilteredRows->empty()) {
        for (size_t i = 0; i < mFilteredRows->size(); ++i) {
            if ((*mFilteredRows)[i] == prevRow) {
                int gc = GetGridColForWorkspaceCol(prevCol);
                if (gc <= 0 && dgvTable->Columns->Count > 1) {
                    gc = (dgvTable->Columns->Count > 2) ? 2 : 1;
                }
                if (gc > 0 && gc < dgvTable->Columns->Count) {
                    dgvTable->ClearSelection();
                    dgvTable->CurrentCell = dgvTable[gc, scast<int>(i)];
                    dgvTable[gc, scast<int>(i)]->Selected = true;
                    restoredFocus = true;
                }
                break;
            }
        }
    }
    if (!restoredFocus && !mFilteredRows->empty() && dgvTable->Columns->Count > 1) {
        const int defCol = (dgvTable->Columns->Count > 2) ? 2 : 1;
        dgvTable->ClearSelection();
        dgvTable->CurrentCell = dgvTable[defCol, 0];
        dgvTable[defCol, 0]->Selected = true;
    }

    SyncCellInspectorFromCurrentCell();
    UpdateStatusAndButtons();
}

void DlgLocalizationEditor::RefreshIssuesList() {
    lstIssues->BeginUpdate();
    lstIssues->Items->Clear();
    mDisplayedIssueIndices->clear();

    const auto& issues = mWorkspace->GetValidationIssues();
    const bool isRu = MetroEXControls::UiStrings::IsRussian;
    const size_t kMaxUiIssues = 1500;
    const size_t shown = (std::min)(issues.size(), kMaxUiIssues);

    for (size_t i = 0; i < shown; ++i) {
        const auto& iss = issues[i];
        ListViewItem^ lvi = gcnew ListViewItem(iss.severity == mex::LocValidationSeverity::Error ? L"ERR" : L"WARN");
        lvi->SubItems->Add((iss.rowIdx + 1).ToString());
        lvi->SubItems->Add(iss.langCode.empty() ? L"KEY" : ToNetString(iss.langCode)->ToUpperInvariant());
        lvi->SubItems->Add(ToNetString(isRu ? iss.messageRu : iss.messageEn));
        lvi->ForeColor = (iss.severity == mex::LocValidationSeverity::Error)
            ? MetroEXControls::MetroTheme::StatusErr
            : MetroEXControls::MetroTheme::StatusWarn;
        lstIssues->Items->Add(lvi);
        mDisplayedIssueIndices->push_back(i);
    }

    if (issues.size() > kMaxUiIssues) {
        ListViewItem^ more = gcnew ListViewItem(L"INFO");
        more->SubItems->Add(L"—");
        more->SubItems->Add(L"—");
        more->SubItems->Add(String::Format(
            T(L"...and {0} more issue(s). Use status filter or fix top issues first.",
              L"...и ещё {0} проблем(ы). Используйте фильтр статуса или исправьте верхние."),
            issues.size() - kMaxUiIssues));
        more->ForeColor = MetroEXControls::MetroTheme::TextMuted;
        lstIssues->Items->Add(more);
    }

    lstIssues->EndUpdate();

    lblIssuesHeader->Text = String::Format(
        T(L"Validation: {0} errors, {1} warnings", L"Проверка: {0} ошибок, {1} предупреждений"),
        mWorkspace->GetErrorCount(), mWorkspace->GetWarningCount());
    lblIssuesHeader->ForeColor = (mWorkspace->GetErrorCount() > 0)
        ? MetroEXControls::MetroTheme::StatusErr
        : ((mWorkspace->GetWarningCount() > 0) ? MetroEXControls::MetroTheme::StatusWarn : MetroEXControls::MetroTheme::StatusOk);

    lstIssues_SizeChanged(nullptr, EventArgs::Empty);
}

void DlgLocalizationEditor::UpdateStatusAndButtons() {
    UpdateWindowTitle();

    btnUndo->Enabled = mWorkspace->CanUndo();
    btnRedo->Enabled = mWorkspace->CanRedo();
    mToolTip->SetToolTip(btnUndo, mWorkspace->CanUndo()
        ? (T(L"Undo (Ctrl+Z): ", L"Отменить (Ctrl+Z): ") + ToNetString(mWorkspace->GetUndoDescription()))
        : T(L"Undo (Ctrl+Z)", L"Отменить (Ctrl+Z)"));
    mToolTip->SetToolTip(btnRedo, mWorkspace->CanRedo()
        ? (T(L"Redo (Ctrl+Y): ", L"Повторить (Ctrl+Y): ") + ToNetString(mWorkspace->GetRedoDescription()))
        : T(L"Redo (Ctrl+Y)", L"Повторить (Ctrl+Y)"));

    const bool hasRows = mWorkspace->GetRowCount() > 0;
    const bool hasLangs = mWorkspace->GetLanguageCount() > 0;
    btnCompile->Enabled   = hasRows && hasLangs;
    btnDuplicate->Enabled = hasRows;
    btnDelete->Enabled    = hasRows;
    btnCopyCol->Enabled   = hasRows && mWorkspace->GetLanguageCount() >= 2;

    const size_t modRows = mWorkspace->CountModifiedRows();
    const size_t addRows = mWorkspace->CountAddedRows();

    lblStatusLeft->Text = String::Format(
        T(L"Rows: {0} / {1}  |  Languages: {2}  |  Modified: {3}  |  Added: {4}",
          L"Строк: {0} / {1}  |  Языков: {2}  |  Изменено: {3}  |  Новых: {4}"),
        mFilteredRows->size(), mWorkspace->GetRowCount(), mWorkspace->GetLanguageCount(), modRows, addRows);

    const int selCount = (dgvTable->SelectedCells != nullptr) ? dgvTable->SelectedCells->Count : 0;
    lblStatusRight->Text = String::Format(
        T(L"Errors: {0}  |  Warnings: {1}  |  Selected: {2}",
          L"Ошибок: {0}  |  Предупреждений: {1}  |  Выделено: {2}"),
        mWorkspace->GetErrorCount(), mWorkspace->GetWarningCount(), selCount);
}

int DlgLocalizationEditor::GetWorkspaceColForGridCol(int gridCol) {
    if (gridCol < 0 || gridCol >= scast<int>(mGridToWsCol->size())) {
        return -1;
    }
    return (*mGridToWsCol)[scast<size_t>(gridCol)];
}

int DlgLocalizationEditor::GetGridColForWorkspaceCol(int wsCol) {
    for (size_t i = 0; i < mGridToWsCol->size(); ++i) {
        if ((*mGridToWsCol)[i] == wsCol) {
            return scast<int>(i);
        }
    }
    return -1;
}

bool DlgLocalizationEditor::GetCurrentWorkspaceCell(size_t& outRow, int& outWsCol) {
    if (dgvTable->CurrentCell == nullptr) {
        return false;
    }
    const int gr = dgvTable->CurrentCell->RowIndex;
    const int gc = dgvTable->CurrentCell->ColumnIndex;
    if (gr < 0 || gr >= scast<int>(mFilteredRows->size())) {
        return false;
    }
    outRow = (*mFilteredRows)[scast<size_t>(gr)];
    outWsCol = GetWorkspaceColForGridCol(gc);
    return true;
}

void DlgLocalizationEditor::NavigateToWorkspaceCell(size_t wsRow, int wsCol) {
    if (wsRow >= mWorkspace->GetRowCount()) {
        return;
    }

    // Ensure language column is visible if navigating to a language cell
    if (wsCol >= 1 && scast<size_t>(wsCol - 1) < mWorkspace->GetLanguageCount()) {
        if (!mWorkspace->GetLanguage(scast<size_t>(wsCol - 1)).visible) {
            mWorkspace->SetLanguageVisible(scast<size_t>(wsCol - 1), true);
            RebuildLanguageBar();
            RebuildGridColumns();
        }
    }

    int filteredIdx = -1;
    for (size_t i = 0; i < mFilteredRows->size(); ++i) {
        if ((*mFilteredRows)[i] == wsRow) {
            filteredIdx = scast<int>(i);
            break;
        }
    }

    // If hidden by current filter/search, clear filter so user reaches the target cell
    if (filteredIdx < 0) {
        mSuppressEvents = true;
        txtSearch->Text = String::Empty;
        cmbStatusFilter->SelectedIndex = 0;
        mSuppressEvents = false;
        RebuildFilteredRows(false);
        for (size_t i = 0; i < mFilteredRows->size(); ++i) {
            if ((*mFilteredRows)[i] == wsRow) {
                filteredIdx = scast<int>(i);
                break;
            }
        }
    }

    if (filteredIdx < 0) {
        return;
    }

    int gridCol = GetGridColForWorkspaceCol(wsCol);
    if (gridCol < 0 && dgvTable->Columns->Count > 1) {
        gridCol = 1;
    }
    if (gridCol >= 0 && gridCol < dgvTable->Columns->Count && filteredIdx < dgvTable->RowCount) {
        dgvTable->ClearSelection();
        dgvTable->CurrentCell = dgvTable[gridCol, filteredIdx];
        dgvTable[gridCol, filteredIdx]->Selected = true;
        if (filteredIdx >= 2) {
            try {
                dgvTable->FirstDisplayedScrollingRowIndex = filteredIdx - 2;
            } catch (...) {}
        }
        SyncCellInspectorFromCurrentCell();
        UpdateStatusAndButtons();
    }
}

void DlgLocalizationEditor::SyncCellInspectorFromCurrentCell() {
    CommitCellInspectorIfDirty();

    size_t wsRow = 0;
    int wsCol = -1;
    mSuppressInspectorEdit = true;

    if (!GetCurrentWorkspaceCell(wsRow, wsCol) || wsCol < 0) {
        mHasInspectorTarget = false;
        mInspectorDirty = false;
        lblCellHeader->Text = T(L"Active Cell Inspector (select a Key or Language cell)",
                                L"Инспектор ячейки (выберите ключ или перевод)");
        txtCellEditor->Text = String::Empty;
        txtCellEditor->ReadOnly = true;
        btnCellApply->Enabled = false;
        btnCellRevert->Visible = false;
        mSuppressInspectorEdit = false;
        return;
    }

    mHasInspectorTarget = true;
    mInspectorRow = wsRow;
    mInspectorWsCol = wsCol;
    mInspectorDirty = false;

    const WideString rawVal = mWorkspace->GetCellText(wsRow, wsCol);
    String^ colName = (wsCol == 0)
        ? T(L"KEY", L"КЛЮЧ")
        : ToNetString(mWorkspace->GetLanguage(scast<size_t>(wsCol - 1)).displayName);
    const bool isMod = mWorkspace->IsCellModified(wsRow, wsCol);

    lblCellHeader->Text = String::Format(
        T(L"#{0}  •  {1}  •  [{2}]  •  {3} chars{4}",
          L"#{0}  •  {1}  •  [{2}]  •  {3} симв.{4}"),
        wsRow + 1,
        ToNetString(mWorkspace->GetRow(wsRow).key),
        colName,
        rawVal.size(),
        isMod ? T(L"  •  MODIFIED", L"  •  ИЗМЕНЕНО") : L"");

    txtCellEditor->ReadOnly = false;
    txtCellEditor->Text = ToNetString(NormalizeLineEndingsToCrLf(rawVal));
    btnCellApply->Enabled = false;
    btnCellRevert->Visible = mWorkspace->HasBaseSnapshot() && mWorkspace->GetRow(wsRow).hasBase && isMod;

    mSuppressInspectorEdit = false;
}

void DlgLocalizationEditor::CommitCellInspectorIfDirty() {
    if (!mInspectorDirty || !mHasInspectorTarget || mInspectorWsCol < 0) {
        return;
    }
    mInspectorDirty = false;
    btnCellApply->Enabled = false;

    if (mInspectorRow >= mWorkspace->GetRowCount()) {
        return;
    }
    const WideString newVal = NormalizeLineEndingsToLf(NetToWideStr(txtCellEditor->Text));
    if (mWorkspace->SetCell(mInspectorRow, mInspectorWsCol, newVal)) {
        RefreshGridVisuals();
        UpdateStatusAndButtons();
    }
}

void DlgLocalizationEditor::RefreshGridVisuals() {
    dgvTable->Invalidate();
    SyncCellInspectorFromCurrentCell();
}

// ============================================================================
// Keyboard Shortcuts (Excel-grade clipboard & navigation)
// ============================================================================

bool DlgLocalizationEditor::ProcessCmdKey(Message% msg, Keys keyData) {
    const bool inTextInput = txtSearch->Focused || txtFind->Focused || txtReplace->Focused ||
                             txtCellEditor->Focused || dgvTable->IsCurrentCellInEditMode;

    if (keyData == (Keys::Control | Keys::F)) {
        txtSearch->Focus();
        txtSearch->SelectAll();
        return true;
    }
    if (keyData == (Keys::Control | Keys::H)) {
        ShowFindBar(true);
        return true;
    }
    if (keyData == (Keys::Control | Keys::S)) {
        ShowCompileDialog();
        return true;
    }
    if (keyData == Keys::Escape && pnlFindBar->Visible && !dgvTable->IsCurrentCellInEditMode) {
        HideFindBar();
        return true;
    }

    if (!inTextInput) {
        if (keyData == (Keys::Control | Keys::C)) {
            DoCopySelection();
            return true;
        }
        if (keyData == (Keys::Control | Keys::X)) {
            DoCutSelection();
            return true;
        }
        if (keyData == (Keys::Control | Keys::V)) {
            DoPasteClipboard();
            return true;
        }
        if (keyData == (Keys::Control | Keys::Z)) {
            DoUndo();
            return true;
        }
        if (keyData == (Keys::Control | Keys::Y) || keyData == (Keys::Control | Keys::Shift | Keys::Z)) {
            DoRedo();
            return true;
        }
        if (keyData == Keys::Delete) {
            DoClearSelection();
            return true;
        }
        if (keyData == Keys::Insert) {
            size_t wsRow = mWorkspace->GetRowCount();
            int wsCol = 0;
            if (GetCurrentWorkspaceCell(wsRow, wsCol)) {
                ++wsRow;
            }
            DoInsertRows(wsRow, 1);
            return true;
        }
    }

    return Form::ProcessCmdKey(msg, keyData);
}

// ============================================================================
// Clipboard & Mass Editing Operations
// ============================================================================

void DlgLocalizationEditor::DoCopySelection() {
    CommitCellInspectorIfDirty();
    if (dgvTable->SelectedCells->Count == 0) {
        return;
    }

    std::set<int> gridRows;
    std::set<int> gridCols;
    for each (DataGridViewCell^ cell in dgvTable->SelectedCells) {
        if (cell->RowIndex >= 0 && cell->RowIndex < scast<int>(mFilteredRows->size())) {
            const int wsCol = GetWorkspaceColForGridCol(cell->ColumnIndex);
            if (wsCol >= 0) {
                gridRows.insert(cell->RowIndex);
                gridCols.insert(cell->ColumnIndex);
            }
        }
    }

    if (gridRows.empty() || gridCols.empty()) {
        return;
    }

    MyArray<size_t> wsRows;
    wsRows.reserve(gridRows.size());
    for (int gr : gridRows) {
        wsRows.push_back((*mFilteredRows)[scast<size_t>(gr)]);
    }

    MyArray<int> wsCols;
    wsCols.reserve(gridCols.size());
    for (int gc : gridCols) {
        wsCols.push_back(GetWorkspaceColForGridCol(gc));
    }

    const WideString tsv = mWorkspace->SerializeCellsToTsv(wsRows, wsCols);
    if (!tsv.empty()) {
        try {
            Clipboard::SetText(ToNetString(tsv), TextDataFormat::UnicodeText);
            lblStatusRight->Text = String::Format(
                T(L"Copied {0} row(s) x {1} col(s) (TSV)", L"Скопировано: {0} стр. × {1} кол. (TSV)"),
                wsRows.size(), wsCols.size());
        } catch (...) {
        }
    }
}

void DlgLocalizationEditor::DoCutSelection() {
    DoCopySelection();
    DoClearSelection();
}

void DlgLocalizationEditor::DoPasteClipboard() {
    CommitCellInspectorIfDirty();
    String^ clipText = nullptr;
    try {
        if (Clipboard::ContainsText()) {
            clipText = Clipboard::GetText(TextDataFormat::UnicodeText);
        }
    } catch (...) {
        return;
    }
    if (String::IsNullOrEmpty(clipText)) {
        return;
    }

    // Build ordered list of editable visible workspace columns
    MyArray<int> visibleEditableCols;
    for (size_t gc = 0; gc < mGridToWsCol->size(); ++gc) {
        if ((*mGridToWsCol)[gc] >= 0) {
            visibleEditableCols.push_back((*mGridToWsCol)[gc]);
        }
    }
    if (visibleEditableCols.empty()) {
        return;
    }

    // Determine top-left anchor cell and multi-cell selection
    int minGridRow = INT_MAX;
    int minGridCol = INT_MAX;
    MyArray<mex::LocCellCoord> selectionCoords;

    if (dgvTable->SelectedCells->Count > 0) {
        for each (DataGridViewCell^ cell in dgvTable->SelectedCells) {
            const int wsCol = GetWorkspaceColForGridCol(cell->ColumnIndex);
            if (wsCol < 0 || cell->RowIndex < 0 || cell->RowIndex >= scast<int>(mFilteredRows->size())) {
                continue;
            }
            if (cell->RowIndex < minGridRow) minGridRow = cell->RowIndex;
            if (cell->ColumnIndex < minGridCol) minGridCol = cell->ColumnIndex;
            selectionCoords.push_back(mex::LocCellCoord{ (*mFilteredRows)[scast<size_t>(cell->RowIndex)], wsCol });
        }
    }

    size_t anchorWsRow = mWorkspace->GetRowCount();
    int anchorVisibleColPos = 0;

    if (minGridRow != INT_MAX && minGridCol != INT_MAX) {
        anchorWsRow = (*mFilteredRows)[scast<size_t>(minGridRow)];
        const int anchorWsCol = GetWorkspaceColForGridCol(minGridCol);
        for (size_t i = 0; i < visibleEditableCols.size(); ++i) {
            if (visibleEditableCols[i] == anchorWsCol) {
                anchorVisibleColPos = scast<int>(i);
                break;
            }
        }
    }

    const mex::LocPasteResult res = mWorkspace->ApplyTsvPaste(
        anchorWsRow,
        visibleEditableCols,
        anchorVisibleColPos,
        NetToWideStr(clipText),
        true,
        &selectionCoords);

    if (res.cellsChanged > 0 || res.rowsAdded > 0) {
        RebuildFilteredRows(true);
        lblStatusRight->Text = String::Format(
            T(L"Pasted {0}x{1} ({2} cells changed, +{3} rows)",
              L"Вставлено {0}×{1} (изменено ячеек: {2}, новых строк: +{3})"),
            res.rowsPasted, res.colsPasted, res.cellsChanged, res.rowsAdded);
    }
}

void DlgLocalizationEditor::DoClearSelection() {
    CommitCellInspectorIfDirty();
    if (dgvTable->SelectedCells->Count == 0) {
        return;
    }

    MyArray<mex::LocCellCoord> coords;
    for each (DataGridViewCell^ cell in dgvTable->SelectedCells) {
        const int wsCol = GetWorkspaceColForGridCol(cell->ColumnIndex);
        if (wsCol >= 0 && cell->RowIndex >= 0 && cell->RowIndex < scast<int>(mFilteredRows->size())) {
            coords.push_back(mex::LocCellCoord{ (*mFilteredRows)[scast<size_t>(cell->RowIndex)], wsCol });
        }
    }
    if (mWorkspace->ClearCells(coords) > 0) {
        RefreshGridVisuals();
        UpdateStatusAndButtons();
    }
}

void DlgLocalizationEditor::DoRevertSelection() {
    CommitCellInspectorIfDirty();
    if (dgvTable->SelectedCells->Count == 0) {
        return;
    }

    MyArray<mex::LocCellCoord> coords;
    for each (DataGridViewCell^ cell in dgvTable->SelectedCells) {
        const int wsCol = GetWorkspaceColForGridCol(cell->ColumnIndex);
        if (wsCol >= 0 && cell->RowIndex >= 0 && cell->RowIndex < scast<int>(mFilteredRows->size())) {
            coords.push_back(mex::LocCellCoord{ (*mFilteredRows)[scast<size_t>(cell->RowIndex)], wsCol });
        }
    }
    if (mWorkspace->RevertCellsToBase(coords) > 0) {
        RefreshGridVisuals();
        UpdateStatusAndButtons();
    }
}

void DlgLocalizationEditor::DoInsertRows(size_t atWsRow, size_t count) {
    CommitCellInspectorIfDirty();
    if (mWorkspace->GetLanguageCount() == 0) {
        mWorkspace->AddLanguage("ru");
        mWorkspace->AddLanguage("us");
        RebuildLanguageBar();
        RebuildGridColumns();
    }
    const size_t pos = (std::min)(atWsRow, mWorkspace->GetRowCount());
    if (mWorkspace->InsertRows(pos, count) > 0) {
        RebuildFilteredRows(false);
        NavigateToWorkspaceCell(pos, 0);
    }
}

void DlgLocalizationEditor::DoDuplicateSelectedRows() {
    CommitCellInspectorIfDirty();
    std::set<size_t> wsRows;
    for each (DataGridViewCell^ cell in dgvTable->SelectedCells) {
        if (cell->RowIndex >= 0 && cell->RowIndex < scast<int>(mFilteredRows->size())) {
            wsRows.insert((*mFilteredRows)[scast<size_t>(cell->RowIndex)]);
        }
    }
    if (wsRows.empty()) {
        return;
    }

    MyArray<size_t> arr(wsRows.begin(), wsRows.end());
    MyArray<size_t> added = mWorkspace->DuplicateRows(arr);
    if (!added.empty()) {
        RebuildFilteredRows(false);
        NavigateToWorkspaceCell(added.front(), 0);
    }
}

void DlgLocalizationEditor::DoDeleteSelectedRows() {
    CommitCellInspectorIfDirty();
    std::set<size_t> wsRows;
    for each (DataGridViewCell^ cell in dgvTable->SelectedCells) {
        if (cell->RowIndex >= 0 && cell->RowIndex < scast<int>(mFilteredRows->size())) {
            wsRows.insert((*mFilteredRows)[scast<size_t>(cell->RowIndex)]);
        }
    }
    if (wsRows.empty()) {
        return;
    }

    if (wsRows.size() > 1) {
        System::Windows::Forms::DialogResult dr = MessageBox::Show(
            this,
            String::Format(T(L"Delete {0} selected row(s)? (You can undo with Ctrl+Z)",
                             L"Удалить выбранные строки ({0} шт.)? (Можно отменить через Ctrl+Z)"), wsRows.size()),
            T(L"Delete Rows", L"Удаление строк"),
            MessageBoxButtons::YesNo,
            MessageBoxIcon::Question);
        if (dr != System::Windows::Forms::DialogResult::Yes) {
            return;
        }
    }

    MyArray<size_t> arr(wsRows.begin(), wsRows.end());
    if (mWorkspace->DeleteRows(arr) > 0) {
        RebuildFilteredRows(false);
    }
}

void DlgLocalizationEditor::DoUndo() {
    CommitCellInspectorIfDirty();
    if (mWorkspace->Undo()) {
        RebuildFilteredRows(true);
    }
}

void DlgLocalizationEditor::DoRedo() {
    CommitCellInspectorIfDirty();
    if (mWorkspace->Redo()) {
        RebuildFilteredRows(true);
    }
}

// ============================================================================
// Find & Replace Inline Bar
// ============================================================================

void DlgLocalizationEditor::ShowFindBar(bool showReplace) {
    pnlFindBar->Visible = true;
    lblReplaceTitle->Visible = showReplace;
    txtReplace->Visible = showReplace;
    btnReplaceOne->Visible = showReplace;
    btnReplaceAll->Visible = showReplace;
    txtFind->Focus();
    txtFind->SelectAll();
}

void DlgLocalizationEditor::HideFindBar() {
    pnlFindBar->Visible = false;
    dgvTable->Focus();
}

static mex::LocFindReplaceOptions BuildFindOptionsFromControls(
    TextBox^ txtFind, TextBox^ txtReplace,
    ComboBox^ cmbTarget, CheckBox^ chkCase, CheckBox^ chkWhole, CheckBox^ chkRegex) {
    mex::LocFindReplaceOptions o;
    o.findText    = NetToWideStr(txtFind->Text);
    o.replaceText = NetToWideStr(txtReplace->Text);
    o.matchCase   = chkCase->Checked;
    o.wholeWord   = chkWhole->Checked;
    o.useRegex    = chkRegex->Checked;
    const int idx = cmbTarget->SelectedIndex;
    if (idx <= 0) {
        o.targetCol = -1; // all visible
    } else if (idx == 1) {
        o.targetCol = 0;  // Key
    } else {
        o.targetCol = idx - 1; // langIdx + 1
    }
    o.onlyFilteredRows = true;
    return o;
}

void DlgLocalizationEditor::DoFindNext(bool backwards) {
    CommitCellInspectorIfDirty();
    const mex::LocFindReplaceOptions opts = BuildFindOptionsFromControls(
        txtFind, txtReplace, cmbFindTarget, chkFindCase, chkFindWholeWord, chkFindRegex);
    if (opts.findText.empty()) {
        lblFindResult->Text = String::Empty;
        return;
    }

    const MyArray<mex::LocCellCoord> matches = mWorkspace->FindMatches(opts, mFilteredRows);
    if (matches.empty()) {
        lblFindResult->Text = T(L"No matches", L"Не найдено");
        lblFindResult->ForeColor = MetroEXControls::MetroTheme::StatusWarn;
        return;
    }

    size_t curRow = 0;
    int curCol = -1;
    const bool hasCur = GetCurrentWorkspaceCell(curRow, curCol);

    size_t pickIdx = backwards ? (matches.size() - 1) : 0;
    if (hasCur) {
        if (!backwards) {
            for (size_t i = 0; i < matches.size(); ++i) {
                if (matches[i].row > curRow || (matches[i].row == curRow && matches[i].col > curCol)) {
                    pickIdx = i;
                    break;
                }
            }
        } else {
            for (size_t i = matches.size(); i > 0; --i) {
                const auto& m = matches[i - 1];
                if (m.row < curRow || (m.row == curRow && m.col < curCol)) {
                    pickIdx = i - 1;
                    break;
                }
            }
        }
    }

    NavigateToWorkspaceCell(matches[pickIdx].row, matches[pickIdx].col);
    lblFindResult->Text = String::Format(L"{0} / {1}", pickIdx + 1, matches.size());
    lblFindResult->ForeColor = MetroEXControls::MetroTheme::StatusOk;
}

void DlgLocalizationEditor::DoReplaceCurrent() {
    CommitCellInspectorIfDirty();
    size_t curRow = 0;
    int curCol = -1;
    if (!GetCurrentWorkspaceCell(curRow, curCol) || curCol < 0) {
        DoFindNext(false);
        return;
    }

    const mex::LocFindReplaceOptions opts = BuildFindOptionsFromControls(
        txtFind, txtReplace, cmbFindTarget, chkFindCase, chkFindWholeWord, chkFindRegex);
    mex::LocCellCoord target{ curRow, curCol };
    if (mWorkspace->ReplaceMatches(opts, mFilteredRows, &target) > 0) {
        RefreshGridVisuals();
        UpdateStatusAndButtons();
    }
    DoFindNext(false);
}

void DlgLocalizationEditor::DoReplaceAll() {
    CommitCellInspectorIfDirty();
    const mex::LocFindReplaceOptions opts = BuildFindOptionsFromControls(
        txtFind, txtReplace, cmbFindTarget, chkFindCase, chkFindWholeWord, chkFindRegex);
    const size_t replaced = mWorkspace->ReplaceMatches(opts, mFilteredRows, nullptr);
    if (replaced > 0) {
        RebuildFilteredRows(true);
        lblFindResult->Text = String::Format(T(L"Replaced {0} cell(s)", L"Заменено ячеек: {0}"), replaced);
        lblFindResult->ForeColor = MetroEXControls::MetroTheme::StatusOk;
    } else {
        lblFindResult->Text = T(L"No matches replaced", L"Совпадений не найдено");
        lblFindResult->ForeColor = MetroEXControls::MetroTheme::StatusWarn;
    }
}

// ============================================================================
// Sub-Dialogs (Add Language, Copy Column, Compile .lng)
// ============================================================================

void DlgLocalizationEditor::ShowAddLanguageDialog() {
    CommitCellInspectorIfDirty();
    DlgAddLanguageHelper^ dlg = gcnew DlgAddLanguageHelper();
    if (dlg->ShowDialog(this) == System::Windows::Forms::DialogResult::OK) {
        const CharString code = mex::LocalizationWorkspace::NormalizeLanguageCode(NetToCharStr(dlg->txtCode->Text));
        const CharString fname = NetToCharStr(dlg->txtFileName->Text->Trim());
        if (code.empty()) {
            return;
        }
        const int idx = mWorkspace->AddLanguage(code, fname);
        if (idx >= 0) {
            mWorkspace->SetLanguageVisible(scast<size_t>(idx), true);
            RebuildLanguageBar();
            RebuildGridColumns();
            UpdateStatusAndButtons();
        }
    }
}

void DlgLocalizationEditor::ShowCopyColumnDialog() {
    CommitCellInspectorIfDirty();
    if (mWorkspace->GetLanguageCount() < 2) {
        return;
    }

    int defSrc = mWorkspace->FindLanguageByCode("ru");
    int defDst = mWorkspace->FindLanguageByCode("us");
    if (defSrc < 0) defSrc = 0;
    if (defDst < 0 || defDst == defSrc) defDst = (defSrc == 0) ? 1 : 0;

    DlgCopyColumnHelper^ dlg = gcnew DlgCopyColumnHelper(mWorkspace, defSrc, defDst);
    if (dlg->ShowDialog(this) == System::Windows::Forms::DialogResult::OK) {
        const int src = dlg->cmbSource->SelectedIndex;
        const int dst = dlg->cmbTarget->SelectedIndex;
        if (src < 0 || dst < 0 || src == dst) {
            MessageBox::Show(this,
                             T(L"Source and target languages must be different.", L"Исходный и целевой языки должны отличаться."),
                             T(L"Copy Column", L"Копировать колонку"),
                             MessageBoxButtons::OK, MessageBoxIcon::Warning);
            return;
        }

        const MyArray<size_t>* subset = dlg->chkOnlyFiltered->Checked ? mFilteredRows : nullptr;
        const size_t changed = mWorkspace->CopyColumnValues(
            scast<size_t>(src),
            scast<size_t>(dst),
            dlg->chkOnlyEmpty->Checked,
            NetToWideStr(dlg->txtPrefix->Text),
            subset);

        RebuildFilteredRows(true);
        MessageBox::Show(this,
                         String::Format(T(L"Copied {0} cell(s) from {1} to {2}.",
                                          L"Скопировано ячеек: {0} ({1} → {2})."),
                                        changed,
                                        ToNetString(mWorkspace->GetLanguage(scast<size_t>(src)).displayName),
                                        ToNetString(mWorkspace->GetLanguage(scast<size_t>(dst)).displayName)),
                         T(L"Copy Column", L"Копировать колонку"),
                         MessageBoxButtons::OK, MessageBoxIcon::Information);
    }
}

void DlgLocalizationEditor::ShowCompileDialog() {
    CommitCellInspectorIfDirty();
    if (mWorkspace->GetRowCount() == 0 || mWorkspace->GetLanguageCount() == 0) {
        return;
    }

    mWorkspace->Validate();
    RefreshIssuesList();

    String^ defaultOut = !mWorkspace->GetLastDiskFolder().empty()
        ? PathToString(mWorkspace->GetLastDiskFolder())
        : String::Empty;

    DlgCompileLngHelper^ dlg = gcnew DlgCompileLngHelper(mWorkspace, defaultOut);
    if (dlg->ShowDialog(this) != System::Windows::Forms::DialogResult::OK) {
        return;
    }

    String^ outDirStr = dlg->txtOutDir->Text->Trim();
    if (String::IsNullOrEmpty(outDirStr)) {
        MessageBox::Show(this,
                         T(L"Please choose an output folder.", L"Укажите папку вывода."),
                         T(L"Compile .lng", L"Сборка .lng"),
                         MessageBoxButtons::OK, MessageBoxIcon::Warning);
        return;
    }

    MyArray<size_t> selectedLangs;
    for (int i = 0; i < dlg->clbLangs->Items->Count; ++i) {
        if (dlg->clbLangs->GetItemChecked(i)) {
            selectedLangs.push_back(scast<size_t>(i));
        }
    }
    if (selectedLangs.empty()) {
        MessageBox::Show(this,
                         T(L"Select at least one language to compile.", L"Выберите хотя бы один язык для сборки."),
                         T(L"Compile .lng", L"Сборка .lng"),
                         MessageBoxButtons::OK, MessageBoxIcon::Warning);
        return;
    }

    mex::LocCompileReport report;
    const bool ok = mWorkspace->CompileLanguages(
        StringToPath(outDirStr),
        selectedLangs,
        dlg->chkCreateBackup->Checked,
        report);

    std::ostringstream oss;
    for (const auto& f : report.files) {
        if (f.ok) {
            oss << "[OK] " << f.fileName << " — " << f.stringCount << " strings, charmap="
                << f.charsTableSize << " (2-byte=" << f.twoByteCharCount << "), "
                << (f.fileSizeBytes / 1024) << " KB\n";
        } else {
            oss << "[ERR] " << f.fileName << " — " << f.error << "\n";
        }
    }
    if (report.skippedEmptyKeys > 0) {
        oss << "\nSkipped empty-key rows: " << report.skippedEmptyKeys << "\n";
    }
    if (!report.backupDir.empty()) {
        oss << "\nBackup saved to: " << report.backupDir.u8string() << "\n";
    }

    if (ok) {
        mWorkspace->MarkClean();
        UpdateStatusAndButtons();
    }

    MessageBox::Show(this,
                     ToNetString(oss.str()),
                     ok ? T(L"Compile Complete", L"Сборка завершена") : T(L"Compile Finished with Errors", L"Сборка завершилась с ошибками"),
                     MessageBoxButtons::OK,
                     ok ? MessageBoxIcon::Information : MessageBoxIcon::Warning);
}

// ============================================================================
// Open / Overlay / Source I/O
// ============================================================================

void DlgLocalizationEditor::DoOpenFromVfs() {
    CommitCellInspectorIfDirty();
    if (!ConfirmDiscardUnsaved()) return;
    if (MetroFileSystem::Get().Empty()) {
        MessageBox::Show(this,
                         T(L"Open a game folder or VFX archive in MetroEX first.",
                           L"Сначала откройте папку игры или VFX-архив в главном окне MetroEX."),
                         T(L"Open from VFS", L"Открыть из VFS"),
                         MessageBoxButtons::OK, MessageBoxIcon::Information);
        return;
    }
    LoadFromActiveVfs(nullptr, nullptr, nullptr);
}

void DlgLocalizationEditor::DoOpenDiskFolder() {
    CommitCellInspectorIfDirty();
    if (!ConfirmDiscardUnsaved()) return;

    const fs::path folder = ChooseFolderSafe(this, NetToCharStr(T(L"Select folder containing .lng files",
                                                                  L"Выберите папку с файлами .lng")));
    if (!folder.empty()) {
        LoadFromDiskFolderPath(PathToString(folder));
    }
}

void DlgLocalizationEditor::DoOpenSingleLng() {
    CommitCellInspectorIfDirty();
    if (!ConfirmDiscardUnsaved()) return;

    OpenFileDialog^ ofd = gcnew OpenFileDialog();
    ofd->Title = T(L"Open .lng Localization File", L"Открыть файл локализации .lng");
    ofd->Filter = L"Metro Localization (*.lng)|*.lng|All Files (*.*)|*.*";
    if (ShowSafeOpenFileDialog(this, ofd) == System::Windows::Forms::DialogResult::OK) {
        CharString err;
        if (!mWorkspace->LoadSingleLngFile(StringToPath(ofd->FileName), &err)) {
            MessageBox::Show(this, ToNetString(err), T(L"Open .lng", L"Открытие .lng"),
                             MessageBoxButtons::OK, MessageBoxIcon::Warning);
            return;
        }
        mWorkspace->Validate();
        RebuildLanguageBar();
        RebuildGridColumns();
        RebuildFilteredRows(false);
        RefreshIssuesList();
        UpdateStatusAndButtons();
    }
}

void DlgLocalizationEditor::DoApplyModOverlay() {
    CommitCellInspectorIfDirty();
    const fs::path modDir = ChooseFolderSafe(this, NetToCharStr(T(L"Select mod folder containing modified stable_*.lng files",
                                                                  L"Выберите папку мода с изменёнными stable_*.lng")));
    if (modDir.empty()) {
        return;
    }

    mex::LocOverlayStats stats;
    CharString err;
    if (!mWorkspace->ApplyModOverlayFromDiskFolder(modDir, &stats, &err)) {
        MessageBox::Show(this, ToNetString(err), T(L"Mod Overlay", L"Mod Overlay"),
                         MessageBoxButtons::OK, MessageBoxIcon::Warning);
        return;
    }

    mWorkspace->Validate();
    RebuildLanguageBar();
    RebuildGridColumns();
    RebuildFilteredRows(false);
    RefreshIssuesList();
    UpdateStatusAndButtons();

    MessageBox::Show(this,
                     String::Format(T(L"Mod Overlay applied ({0} file(s)):\nModified rows: {1}\nAdded rows: {2}\nCells updated: {3}",
                                      L"Mod Overlay применён (файлов: {0}):\nИзменено строк: {1}\nДобавлено новых строк: {2}\nОбновлено ячеек: {3}"),
                                    stats.filesLoaded, stats.rowsModified, stats.rowsAdded, stats.cellsUpdated),
                     T(L"Mod Overlay Applied", L"Mod Overlay применён"),
                     MessageBoxButtons::OK, MessageBoxIcon::Information);
}

void DlgLocalizationEditor::DoImportSourceMulti() {
    CommitCellInspectorIfDirty();
    OpenFileDialog^ ofd = gcnew OpenFileDialog();
    ofd->Title = T(L"Import Multi-Language Source (TSV / CSV / JSON)", L"Импорт многоязычного исходника (TSV / CSV / JSON)");
    ofd->Filter = L"Localization Sources (*.tsv;*.csv;*.json)|*.tsv;*.csv;*.json|TSV (*.tsv)|*.tsv|CSV (*.csv)|*.csv|JSON (*.json)|*.json|All Files (*.*)|*.*";
    if (ShowSafeOpenFileDialog(this, ofd) != System::Windows::Forms::DialogResult::OK) {
        return;
    }

    const fs::path p = StringToPath(ofd->FileName);
    String^ ext = System::IO::Path::GetExtension(ofd->FileName)->ToLowerInvariant();
    mex::LocSourceImportResult res;
    if (ext == L".json") {
        res = mWorkspace->ImportJson(p, true, true);
    } else if (ext == L".csv") {
        res = mWorkspace->ImportCsv(p, true, true);
    } else {
        res = mWorkspace->ImportTsv(p, true, true);
    }

    if (!res.ok) {
        MessageBox::Show(this, ToNetString(res.error), T(L"Import Failed", L"Ошибка импорта"),
                         MessageBoxButtons::OK, MessageBoxIcon::Error);
        return;
    }

    mWorkspace->Validate();
    RebuildLanguageBar();
    RebuildGridColumns();
    RebuildFilteredRows(false);
    RefreshIssuesList();
    UpdateStatusAndButtons();

    MessageBox::Show(this,
                     String::Format(T(L"Import complete:\nRows updated: {0}\nRows added: {1}\nCells changed: {2}\nNew languages: {3}",
                                      L"Импорт завершён:\nОбновлено строк: {0}\nДобавлено строк: {1}\nИзменено ячеек: {2}\nНовых языков: {3}"),
                                    res.rowsUpdated, res.rowsAdded, res.cellsChanged, res.languagesAdded),
                     T(L"Import Complete", L"Импорт завершён"),
                     MessageBoxButtons::OK, MessageBoxIcon::Information);
}

void DlgLocalizationEditor::DoImportExcelXml() {
    CommitCellInspectorIfDirty();
    if (mWorkspace->GetLanguageCount() == 0) {
        mWorkspace->AddLanguage("ru");
        RebuildLanguageBar();
        RebuildGridColumns();
    }

    size_t curRow = 0;
    int curWsCol = 1;
    GetCurrentWorkspaceCell(curRow, curWsCol);
    size_t targetLang = (curWsCol >= 1 && scast<size_t>(curWsCol - 1) < mWorkspace->GetLanguageCount())
        ? scast<size_t>(curWsCol - 1) : 0;

    OpenFileDialog^ ofd = gcnew OpenFileDialog();
    ofd->Title = String::Format(T(L"Import Excel 2003 XML into [{0}]", L"Импорт Excel 2003 XML в язык [{0}]"),
                                ToNetString(mWorkspace->GetLanguage(targetLang).displayName));
    ofd->Filter = L"Excel 2003 XML (*.xml)|*.xml|All Files (*.*)|*.*";
    if (ShowSafeOpenFileDialog(this, ofd) != System::Windows::Forms::DialogResult::OK) {
        return;
    }

    const mex::LocSourceImportResult res = mWorkspace->ImportExcel2003Xml(StringToPath(ofd->FileName), targetLang, true);
    if (!res.ok) {
        MessageBox::Show(this, ToNetString(res.error), T(L"Import XML Failed", L"Ошибка импорта XML"),
                         MessageBoxButtons::OK, MessageBoxIcon::Error);
        return;
    }

    mWorkspace->Validate();
    RebuildFilteredRows(false);
    RefreshIssuesList();
    UpdateStatusAndButtons();

    MessageBox::Show(this,
                     String::Format(T(L"Imported into [{0}]: {1} updated, {2} added.",
                                      L"Импортировано в [{0}]: обновлено {1}, добавлено {2}."),
                                    ToNetString(mWorkspace->GetLanguage(targetLang).displayName),
                                    res.rowsUpdated, res.rowsAdded),
                     T(L"Import XML Complete", L"Импорт XML завершён"),
                     MessageBoxButtons::OK, MessageBoxIcon::Information);
}

void DlgLocalizationEditor::DoExportSource(int formatIdx, bool onlyModified) {
    CommitCellInspectorIfDirty();
    SaveFileDialog^ sfd = gcnew SaveFileDialog();
    if (formatIdx == 0) {
        sfd->Filter = L"Tab-Separated Values (*.tsv)|*.tsv";
        sfd->FileName = onlyModified ? L"localization_mod_diff.tsv" : L"localization.tsv";
    } else if (formatIdx == 1) {
        sfd->Filter = L"CSV UTF-8 BOM (*.csv)|*.csv";
        sfd->FileName = onlyModified ? L"localization_mod_diff.csv" : L"localization.csv";
    } else {
        sfd->Filter = L"JSON (*.json)|*.json";
        sfd->FileName = onlyModified ? L"localization_mod_diff.json" : L"localization.json";
    }

    if (ShowSafeSaveFileDialog(this, sfd) != System::Windows::Forms::DialogResult::OK) {
        return;
    }

    const mex::LocExportScope scope = onlyModified ? mex::LocExportScope::OnlyModifiedAndAdded : mex::LocExportScope::AllRows;
    CharString err;
    bool ok = false;
    if (formatIdx == 0) {
        ok = mWorkspace->ExportTsv(StringToPath(sfd->FileName), scope, false, &err);
    } else if (formatIdx == 1) {
        ok = mWorkspace->ExportCsv(StringToPath(sfd->FileName), scope, false, &err);
    } else {
        ok = mWorkspace->ExportJson(StringToPath(sfd->FileName), scope, false, &err);
    }

    if (!ok) {
        MessageBox::Show(this, ToNetString(err), T(L"Export Failed", L"Ошибка экспорта"),
                         MessageBoxButtons::OK, MessageBoxIcon::Error);
    } else {
        lblStatusRight->Text = T(L"Exported: ", L"Экспортировано: ") + System::IO::Path::GetFileName(sfd->FileName);
    }
}

void DlgLocalizationEditor::DoExportExcelXml() {
    CommitCellInspectorIfDirty();
    if (mWorkspace->GetLanguageCount() == 0) {
        return;
    }

    size_t curRow = 0;
    int curWsCol = 1;
    GetCurrentWorkspaceCell(curRow, curWsCol);
    size_t targetLang = (curWsCol >= 1 && scast<size_t>(curWsCol - 1) < mWorkspace->GetLanguageCount())
        ? scast<size_t>(curWsCol - 1) : 0;

    SaveFileDialog^ sfd = gcnew SaveFileDialog();
    sfd->Filter = L"Excel 2003 XML (*.xml)|*.xml";
    sfd->FileName = ToNetString("stable_" + mWorkspace->GetLanguage(targetLang).code + ".xml");
    if (ShowSafeSaveFileDialog(this, sfd) != System::Windows::Forms::DialogResult::OK) {
        return;
    }

    CharString err;
    if (!mWorkspace->ExportExcel2003Xml(StringToPath(sfd->FileName), targetLang, &err)) {
        MessageBox::Show(this, ToNetString(err), T(L"Export XML Failed", L"Ошибка экспорта XML"),
                         MessageBoxButtons::OK, MessageBoxIcon::Error);
    } else {
        lblStatusRight->Text = T(L"Exported XML: ", L"Экспортирован XML: ") + System::IO::Path::GetFileName(sfd->FileName);
    }
}

// ============================================================================
// Event Handlers
// ============================================================================

void DlgLocalizationEditor::btnOpenMenu_Click(Object^ sender, EventArgs^) {
    ToolStripMenuItem^ mi = dynamic_cast<ToolStripMenuItem^>(sender);
    if (mi != nullptr && mi->Tag != nullptr) {
        String^ tag = mi->Tag->ToString();
        if (tag == L"open_vfs") DoOpenFromVfs();
        else if (tag == L"open_folder") DoOpenDiskFolder();
        else if (tag == L"open_single") DoOpenSingleLng();
        else if (tag == L"open_overlay") DoApplyModOverlay();
        else if (tag == L"set_base") {
            CommitCellInspectorIfDirty();
            mWorkspace->MarkCurrentAsBase();
            RefreshGridVisuals();
            UpdateStatusAndButtons();
        }
        return;
    }
    ctxOpenMenu->Show(btnOpenMenu, Point(0, btnOpenMenu->Height));
}

void DlgLocalizationEditor::btnSourceMenu_Click(Object^ sender, EventArgs^) {
    ToolStripMenuItem^ mi = dynamic_cast<ToolStripMenuItem^>(sender);
    if (mi != nullptr && mi->Tag != nullptr) {
        String^ tag = mi->Tag->ToString();
        if (tag == L"imp_multi") DoImportSourceMulti();
        else if (tag == L"imp_xml") DoImportExcelXml();
        else if (tag == L"exp_tsv_all") DoExportSource(0, false);
        else if (tag == L"exp_csv_all") DoExportSource(1, false);
        else if (tag == L"exp_json_all") DoExportSource(2, false);
        else if (tag == L"exp_tsv_mod") DoExportSource(0, true);
        else if (tag == L"exp_csv_mod") DoExportSource(1, true);
        else if (tag == L"exp_json_mod") DoExportSource(2, true);
        else if (tag == L"exp_xml") DoExportExcelXml();
        // Grid context menu items
        else if (tag == L"grid_copy") DoCopySelection();
        else if (tag == L"grid_paste") DoPasteClipboard();
        else if (tag == L"grid_clear") DoClearSelection();
        else if (tag == L"grid_ins_above") {
            size_t r = 0; int c = 0;
            DoInsertRows(GetCurrentWorkspaceCell(r, c) ? r : 0, 1);
        }
        else if (tag == L"grid_ins_below") {
            size_t r = mWorkspace->GetRowCount(); int c = 0;
            DoInsertRows(GetCurrentWorkspaceCell(r, c) ? (r + 1) : mWorkspace->GetRowCount(), 1);
        }
        else if (tag == L"grid_dup") DoDuplicateSelectedRows();
        else if (tag == L"grid_del") DoDeleteSelectedRows();
        else if (tag == L"grid_revert") DoRevertSelection();
        else if (tag == L"grid_copy_key") {
            size_t r = 0; int c = 0;
            if (GetCurrentWorkspaceCell(r, c) && r < mWorkspace->GetRowCount()) {
                try { Clipboard::SetText(ToNetString(mWorkspace->GetRow(r).key)); } catch (...) {}
            }
        }
        return;
    }
    ctxSourceMenu->Show(btnSourceMenu, Point(0, btnSourceMenu->Height));
}

void DlgLocalizationEditor::btnCompile_Click(Object^, EventArgs^) { ShowCompileDialog(); }
void DlgLocalizationEditor::btnUndo_Click(Object^, EventArgs^) { DoUndo(); }
void DlgLocalizationEditor::btnRedo_Click(Object^, EventArgs^) { DoRedo(); }
void DlgLocalizationEditor::btnAddRow_Click(Object^, EventArgs^) {
    size_t r = mWorkspace->GetRowCount(); int c = 0;
    DoInsertRows(GetCurrentWorkspaceCell(r, c) ? (r + 1) : mWorkspace->GetRowCount(), 1);
}
void DlgLocalizationEditor::btnDuplicate_Click(Object^, EventArgs^) { DoDuplicateSelectedRows(); }
void DlgLocalizationEditor::btnDelete_Click(Object^, EventArgs^) { DoDeleteSelectedRows(); }
void DlgLocalizationEditor::btnCopyCol_Click(Object^, EventArgs^) { ShowCopyColumnDialog(); }
void DlgLocalizationEditor::btnFindReplace_Click(Object^, EventArgs^) {
    if (pnlFindBar->Visible) HideFindBar();
    else ShowFindBar(true);
}
void DlgLocalizationEditor::btnValidate_Click(Object^, EventArgs^) { RunValidationNow(); }
void DlgLocalizationEditor::btnAddLang_Click(Object^, EventArgs^) { ShowAddLanguageDialog(); }

void DlgLocalizationEditor::txtSearch_TextChanged(Object^, EventArgs^) {
    if (mSuppressEvents) return;
    mSearchTimer->Stop();
    mSearchTimer->Start();
}

void DlgLocalizationEditor::btnClearSearch_Click(Object^, EventArgs^) {
    txtSearch->Text = String::Empty;
    txtSearch->Focus();
}

void DlgLocalizationEditor::cmbFilter_SelectedIndexChanged(Object^, EventArgs^) {
    if (mSuppressEvents) return;
    RebuildFilteredRows(true);
}

void DlgLocalizationEditor::mSearchTimer_Tick(Object^, EventArgs^) {
    mSearchTimer->Stop();
    RebuildFilteredRows(true);
}

void DlgLocalizationEditor::chkLang_CheckedChanged(Object^ sender, EventArgs^) {
    if (mSuppressEvents) return;
    CheckBox^ chk = dynamic_cast<CheckBox^>(sender);
    if (chk == nullptr || chk->Tag == nullptr) return;
    const int langIdx = safe_cast<int>(chk->Tag);
    if (langIdx < 0 || scast<size_t>(langIdx) >= mWorkspace->GetLanguageCount()) return;

    CommitCellInspectorIfDirty();
    size_t prevRow = 0;
    int prevCol = -1;
    const bool hadCell = GetCurrentWorkspaceCell(prevRow, prevCol) && prevCol >= 0;

    mWorkspace->SetLanguageVisible(scast<size_t>(langIdx), chk->Checked);
    chk->ForeColor = chk->Checked ? MetroEXControls::MetroTheme::TextPrimary : MetroEXControls::MetroTheme::TextMuted;

    // Immediately re-validate visible languages so toggled-off languages never leave stale warnings!
    mWorkspace->Validate();
    RebuildGridColumns();
    RebuildFilteredRows(false);
    RefreshIssuesList();

    if (hadCell && prevRow < mWorkspace->GetRowCount()) {
        int targetCol = prevCol;
        if (GetGridColForWorkspaceCol(targetCol) <= 0) {
            targetCol = (mGridToWsCol->size() > 2) ? (*mGridToWsCol)[2] : 0;
        }
        for (size_t i = 0; i < mFilteredRows->size(); ++i) {
            if ((*mFilteredRows)[i] == prevRow) {
                int gc = GetGridColForWorkspaceCol(targetCol);
                if (gc > 0 && gc < dgvTable->Columns->Count) {
                    dgvTable->ClearSelection();
                    dgvTable->CurrentCell = dgvTable[gc, scast<int>(i)];
                    dgvTable[gc, scast<int>(i)]->Selected = true;
                }
                break;
            }
        }
    }
    SyncCellInspectorFromCurrentCell();
    UpdateStatusAndButtons();
}

void DlgLocalizationEditor::dgvTable_CellValueNeeded(Object^, DataGridViewCellValueEventArgs^ e) {
    if (e->RowIndex < 0 || e->RowIndex >= scast<int>(mFilteredRows->size())) {
        return;
    }
    const size_t wsRow = (*mFilteredRows)[scast<size_t>(e->RowIndex)];
    const int wsCol = GetWorkspaceColForGridCol(e->ColumnIndex);

    if (wsCol < 0) {
        const mex::LocRowStatus st = mWorkspace->GetRowStatus(wsRow);
        String^ marker = (st == mex::LocRowStatus::Added) ? L"+ " : (st == mex::LocRowStatus::Modified ? L"* " : L"");
        e->Value = marker + (wsRow + 1).ToString();
    } else if (wsCol == 0) {
        e->Value = ToNetString(mWorkspace->GetRow(wsRow).key);
    } else {
        e->Value = ToNetString(mWorkspace->GetCellText(wsRow, wsCol));
    }
}

void DlgLocalizationEditor::dgvTable_CellValuePushed(Object^, DataGridViewCellValueEventArgs^ e) {
    if (e->RowIndex < 0 || e->RowIndex >= scast<int>(mFilteredRows->size())) {
        return;
    }
    const size_t wsRow = (*mFilteredRows)[scast<size_t>(e->RowIndex)];
    const int wsCol = GetWorkspaceColForGridCol(e->ColumnIndex);
    if (wsCol < 0) {
        return;
    }

    String^ strVal = (e->Value != nullptr) ? e->Value->ToString() : String::Empty;
    const WideString newVal = NormalizeLineEndingsToLf(NetToWideStr(strVal));
    if (mWorkspace->SetCell(wsRow, wsCol, newVal)) {
        dgvTable->InvalidateRow(e->RowIndex);
        SyncCellInspectorFromCurrentCell();
        UpdateStatusAndButtons();
    }
}

void DlgLocalizationEditor::dgvTable_CellFormatting(Object^, DataGridViewCellFormattingEventArgs^ e) {
    if (e->RowIndex < 0 || e->RowIndex >= scast<int>(mFilteredRows->size())) {
        return;
    }
    const size_t wsRow = (*mFilteredRows)[scast<size_t>(e->RowIndex)];
    const int wsCol = GetWorkspaceColForGridCol(e->ColumnIndex);

    if (wsCol < 0) {
        const mex::LocRowStatus st = mWorkspace->GetRowStatus(wsRow);
        if (st == mex::LocRowStatus::Added) {
            e->CellStyle->ForeColor = MetroEXControls::MetroTheme::StatusOk;
        } else if (st == mex::LocRowStatus::Modified) {
            e->CellStyle->ForeColor = MetroEXControls::MetroTheme::StatusWarn;
        } else {
            e->CellStyle->ForeColor = MetroEXControls::MetroTheme::TextMuted;
        }
        return;
    }

    bool hasIssue = false;
    const mex::LocValidationSeverity sev = mWorkspace->GetCellHighestIssue(wsRow, wsCol, hasIssue);
    if (hasIssue) {
        if (sev == mex::LocValidationSeverity::Error) {
            e->CellStyle->BackColor = Color::FromArgb(68, 28, 26);
            e->CellStyle->ForeColor = Color::FromArgb(255, 210, 206);
        } else {
            e->CellStyle->BackColor = Color::FromArgb(56, 43, 18);
            e->CellStyle->ForeColor = Color::FromArgb(255, 232, 182);
        }
        return;
    }

    const mex::LocRowStatus rowSt = mWorkspace->GetRowStatus(wsRow);
    if (rowSt == mex::LocRowStatus::Added) {
        e->CellStyle->BackColor = Color::FromArgb(22, 40, 24);
    } else if (mWorkspace->IsCellModified(wsRow, wsCol)) {
        e->CellStyle->BackColor = Color::FromArgb(48, 36, 18);
    }

    if (wsCol == 0) {
        e->CellStyle->ForeColor = MetroEXControls::MetroTheme::AccentSteel;
    }
}

void DlgLocalizationEditor::dgvTable_SelectionChanged(Object^, EventArgs^) {
    SyncCellInspectorFromCurrentCell();
    UpdateStatusAndButtons();
}

void DlgLocalizationEditor::dgvTable_CellMouseDown(Object^, DataGridViewCellMouseEventArgs^ e) {
    // Excel-like row header click: select all editable cells in clicked row (or Shift-range)
    if (e->ColumnIndex == -1 && e->RowIndex >= 0 && e->RowIndex < dgvTable->RowCount) {
        const bool shift = (Control::ModifierKeys & Keys::Shift) == Keys::Shift;
        const bool ctrl  = (Control::ModifierKeys & Keys::Control) == Keys::Control;
        int startRow = e->RowIndex;
        int endRow = e->RowIndex;
        if (shift && dgvTable->CurrentCell != nullptr) {
            startRow = (std::min)(dgvTable->CurrentCell->RowIndex, e->RowIndex);
            endRow   = (std::max)(dgvTable->CurrentCell->RowIndex, e->RowIndex);
        }
        if (!ctrl) {
            if (dgvTable->Columns->Count > 1) {
                dgvTable->CurrentCell = dgvTable[1, e->RowIndex];
            }
            dgvTable->ClearSelection();
        }
        for (int r = startRow; r <= endRow; ++r) {
            for (int c = 1; c < dgvTable->Columns->Count; ++c) {
                dgvTable[c, r]->Selected = true;
            }
        }
        return;
    }

    if (e->Button == System::Windows::Forms::MouseButtons::Right && e->RowIndex >= 0 && e->ColumnIndex >= 0) {
        DataGridViewCell^ clicked = dgvTable[e->ColumnIndex, e->RowIndex];
        if (!clicked->Selected) {
            dgvTable->ClearSelection();
            dgvTable->CurrentCell = clicked;
            clicked->Selected = true;
        }
    }
}

void DlgLocalizationEditor::txtCellEditor_TextChanged(Object^, EventArgs^) {
    if (mSuppressInspectorEdit || !mHasInspectorTarget) return;
    mInspectorDirty = true;
    btnCellApply->Enabled = true;
}

void DlgLocalizationEditor::txtCellEditor_Leave(Object^, EventArgs^) {
    CommitCellInspectorIfDirty();
}

void DlgLocalizationEditor::txtCellEditor_KeyDown(Object^, KeyEventArgs^ e) {
    if (e->Control && e->KeyCode == Keys::Enter) {
        CommitCellInspectorIfDirty();
        e->SuppressKeyPress = true;
    }
}

void DlgLocalizationEditor::btnCellApply_Click(Object^, EventArgs^) {
    CommitCellInspectorIfDirty();
}

void DlgLocalizationEditor::btnCellRevert_Click(Object^, EventArgs^) {
    if (!mHasInspectorTarget || mInspectorWsCol < 0) return;
    mInspectorDirty = false;
    MyArray<mex::LocCellCoord> one = { mex::LocCellCoord{ mInspectorRow, mInspectorWsCol } };
    if (mWorkspace->RevertCellsToBase(one) > 0) {
        RefreshGridVisuals();
        UpdateStatusAndButtons();
    }
}

void DlgLocalizationEditor::lstIssues_DoubleClick(Object^, EventArgs^) {
    if (lstIssues->SelectedIndices->Count == 0) return;
    const int idx = lstIssues->SelectedIndices[0];
    if (idx < 0 || idx >= scast<int>(mDisplayedIssueIndices->size())) return;
    const size_t issIdx = (*mDisplayedIssueIndices)[scast<size_t>(idx)];
    const auto& issues = mWorkspace->GetValidationIssues();
    if (issIdx < issues.size()) {
        NavigateToWorkspaceCell(issues[issIdx].rowIdx, issues[issIdx].colIdx);
    }
}

void DlgLocalizationEditor::lstIssues_SizeChanged(Object^, EventArgs^) {
    if (lstIssues->Columns->Count < 4) return;
    int used = lstIssues->Columns[0]->Width + lstIssues->Columns[1]->Width + lstIssues->Columns[2]->Width + 2;
    int rem = lstIssues->ClientSize.Width - used;
    if (rem > S(120)) {
        lstIssues->Columns[3]->Width = rem;
    }
}

void DlgLocalizationEditor::btnFindPrev_Click(Object^, EventArgs^) { DoFindNext(true); }
void DlgLocalizationEditor::btnFindNext_Click(Object^, EventArgs^) { DoFindNext(false); }
void DlgLocalizationEditor::btnReplaceOne_Click(Object^, EventArgs^) { DoReplaceCurrent(); }
void DlgLocalizationEditor::btnReplaceAll_Click(Object^, EventArgs^) { DoReplaceAll(); }
void DlgLocalizationEditor::btnCloseFind_Click(Object^, EventArgs^) { HideFindBar(); }

void DlgLocalizationEditor::txtFind_KeyDown(Object^, KeyEventArgs^ e) {
    if (e->KeyCode == Keys::Enter) {
        DoFindNext(e->Shift);
        e->SuppressKeyPress = true;
    } else if (e->KeyCode == Keys::Escape) {
        HideFindBar();
        e->SuppressKeyPress = true;
    }
}

void DlgLocalizationEditor::MarkCleanForClose() {
    mInspectorDirty = false;
    if (mWorkspace != nullptr) {
        mWorkspace->MarkClean();
    }
}

static void AppendLocStateJson(mex::JsonBuilder& jb,
                               const mex::LocalizationWorkspace* ws,
                               const MyArray<size_t>* filteredRows,
                               DataGridView^ dgv,
                               TextBox^ txtInspector,
                               FlowLayoutPanel^ pnlFindBar,
                               Label^ lblFindResult,
                               ListView^ lstIssues,
                               Form^ frm,
                               bool hasCurCell,
                               size_t curWsRow,
                               int curWsCol) {
    jb.KVString("source", ws->GetSourceLabel());
    jb.KVUInt("totalRows", ws->GetRowCount());
    jb.KVUInt("filteredRows", filteredRows->size());
    jb.KVUInt("languages", ws->GetLanguageCount());
    jb.KVUInt("modifiedRows", ws->CountModifiedRows());
    jb.KVUInt("addedRows", ws->CountAddedRows());
    jb.KVUInt("errors", ws->GetErrorCount());
    jb.KVUInt("warnings", ws->GetWarningCount());
    jb.KVBool("dirty", ws->IsDirty());
    jb.KVBool("hasOverlay", ws->HasModOverlay());
    jb.KVBool("canUndo", ws->CanUndo());
    jb.KVBool("canRedo", ws->CanRedo());
    jb.KVString("undoDesc", ws->GetUndoDescription());
    jb.KVString("redoDesc", ws->GetRedoDescription());
    jb.KVBool("findBarVisible", pnlFindBar != nullptr && pnlFindBar->Visible);
    jb.KVString("findResult", lblFindResult != nullptr ? NetToCharStr(lblFindResult->Text) : "");
    jb.KVString("inspectorText", txtInspector != nullptr ? NetToCharStr(txtInspector->Text) : "");
    jb.KVBool("inspectorReadOnly", txtInspector != nullptr && txtInspector->ReadOnly);
    jb.KVInt("displayedIssues", lstIssues != nullptr ? lstIssues->Items->Count : 0);
    jb.KVInt("windowWidth", frm->Width);
    jb.KVInt("windowHeight", frm->Height);
    jb.KVBool("maximized", frm->WindowState == FormWindowState::Maximized);
    jb.KVInt("dgvClientWidth", dgv != nullptr ? dgv->ClientSize.Width : 0);
    jb.KVInt("gridColumns", dgv != nullptr ? dgv->Columns->Count : 0);

    jb.Key("langCols");
    jb.BeginArray();
    for (size_t i = 0; i < ws->GetLanguageCount(); ++i) {
        const auto& l = ws->GetLanguage(i);
        jb.BeginObject();
        jb.KVString("code", l.code);
        jb.KVString("fileName", l.fileName);
        jb.KVBool("visible", l.visible);
        jb.EndObject();
    }
    jb.EndArray();

    jb.Key("gridColWidths");
    jb.BeginArray();
    if (dgv != nullptr) {
        for (int c = 0; c < dgv->Columns->Count; ++c) {
            jb.BeginObject();
            jb.KVString("name", NetToCharStr(dgv->Columns[c]->Name));
            jb.KVInt("width", dgv->Columns[c]->Width);
            jb.EndObject();
        }
    }
    jb.EndArray();

    jb.Key("activeCell");
    jb.BeginObject();
    jb.KVBool("valid", hasCurCell);
    if (hasCurCell && curWsRow < ws->GetRowCount()) {
        jb.KVUInt("wsRow", curWsRow);
        jb.KVInt("wsCol", curWsCol);
        jb.KVString("key", ws->GetRow(curWsRow).key);
        jb.KVString("value", MetroLocalization::WideToUtf8(ws->GetCellText(curWsRow, curWsCol)));
        jb.KVBool("modified", ws->IsCellModified(curWsRow, curWsCol));
    }
    jb.EndObject();

    // First 8 filtered rows preview for fast E2E assertions
    jb.Key("topRows");
    jb.BeginArray();
    const size_t lim = (std::min<size_t>)(8, filteredRows->size());
    for (size_t i = 0; i < lim; ++i) {
        const size_t r = (*filteredRows)[i];
        jb.BeginObject();
        jb.KVUInt("wsRow", r);
        jb.KVString("key", ws->GetRow(r).key);
        jb.KVInt("status", scast<int>(ws->GetRowStatus(r)));
        for (size_t li = 0; li < ws->GetLanguageCount(); ++li) {
            if (ws->GetLanguage(li).visible) {
                jb.KVString(ws->GetLanguage(li).code, MetroLocalization::WideToUtf8(ws->GetRow(r).values[li]));
            }
        }
        jb.EndObject();
    }
    jb.EndArray();
}

String^ DlgLocalizationEditor::ExecuteAutomationCommandJson(String^ cmd, String^ value) {
    String^ c = (cmd == nullptr) ? L"" : cmd->Trim()->ToLowerInvariant();
    String^ v = (value == nullptr) ? L"" : value;

    mex::JsonBuilder jb;
    jb.BeginObject();
    bool ok = true;
    CharString errMsg;

    if (c == L"get_state") {
        // state appended below
    } else if (c == L"mark_clean") {
        this->MarkCleanForClose();
    } else if (c == L"set_maximized") {
        const bool maxMode = v->Equals(L"true", StringComparison::OrdinalIgnoreCase) || v == L"1";
        this->WindowState = maxMode ? FormWindowState::Maximized : FormWindowState::Normal;
        Application::DoEvents();
        FitVisibleLanguageColumns();
        Application::DoEvents();
    } else if (c == L"select_cell") {
        // format: "filteredRow,gridCol" OR "ws:wsRow,wsCol"
        if (v->StartsWith(L"ws:", StringComparison::OrdinalIgnoreCase)) {
            cli::array<String^>^ parts = v->Substring(3)->Split(L',');
            int wr = 0, wc = 0;
            if (parts->Length >= 2 && Int32::TryParse(parts[0], wr) && Int32::TryParse(parts[1], wc) && wr >= 0) {
                NavigateToWorkspaceCell(scast<size_t>(wr), wc);
            } else {
                ok = false; errMsg = "Invalid ws:row,col argument";
            }
        } else {
            cli::array<String^>^ parts = v->Split(L',');
            int gr = 0, gc = 0;
            if (parts->Length >= 2 && Int32::TryParse(parts[0], gr) && Int32::TryParse(parts[1], gc) &&
                gr >= 0 && gr < dgvTable->RowCount && gc >= 0 && gc < dgvTable->Columns->Count) {
                dgvTable->ClearSelection();
                dgvTable->CurrentCell = dgvTable[gc, gr];
                dgvTable[gc, gr]->Selected = true;
                SyncCellInspectorFromCurrentCell();
            } else {
                ok = false; errMsg = "Cell index out of range";
            }
        }
    } else if (c == L"select_range") {
        // format: "r0,c0,r1,c1" (grid coordinates, inclusive)
        cli::array<String^>^ parts = v->Split(L',');
        int r0 = 0, c0 = 0, r1 = 0, c1 = 0;
        if (parts->Length >= 4 && Int32::TryParse(parts[0], r0) && Int32::TryParse(parts[1], c0) &&
            Int32::TryParse(parts[2], r1) && Int32::TryParse(parts[3], c1)) {
            if (r0 >= 0 && r0 < dgvTable->RowCount && c0 >= 0 && c0 < dgvTable->Columns->Count) {
                dgvTable->CurrentCell = dgvTable[c0, r0];
            }
            dgvTable->ClearSelection();
            for (int r = r0; r <= r1; ++r) {
                if (r < 0 || r >= dgvTable->RowCount) continue;
                for (int col = c0; col <= c1; ++col) {
                    if (col < 0 || col >= dgvTable->Columns->Count) continue;
                    dgvTable[col, r]->Selected = true;
                }
            }
            SyncCellInspectorFromCurrentCell();
        } else {
            ok = false; errMsg = "Invalid r0,c0,r1,c1 range";
        }
    } else if (c == L"edit_cell") {
        // format: "gridRow|gridCol|newValue" -> drives real dgvTable_CellValuePushed path!
        int p1 = v->IndexOf(L'|');
        int p2 = (p1 >= 0) ? v->IndexOf(L'|', p1 + 1) : -1;
        int gr = 0, gc = 0;
        if (p1 > 0 && p2 > p1 && Int32::TryParse(v->Substring(0, p1), gr) &&
            Int32::TryParse(v->Substring(p1 + 1, p2 - p1 - 1), gc) &&
            gr >= 0 && gr < dgvTable->RowCount && gc >= 0 && gc < dgvTable->Columns->Count) {
            String^ newVal = v->Substring(p2 + 1);
            dgvTable->CurrentCell = dgvTable[gc, gr];
            DataGridViewCellValueEventArgs^ ev = gcnew DataGridViewCellValueEventArgs(gc, gr);
            ev->Value = newVal;
            dgvTable_CellValuePushed(dgvTable, ev);
        } else {
            ok = false; errMsg = "Invalid gridRow|gridCol|value";
        }
    } else if (c == L"set_text") {
        // format: "controlName|text"
        int p1 = v->IndexOf(L'|');
        if (p1 > 0) {
            String^ ctrlName = v->Substring(0, p1);
            String^ txt = v->Substring(p1 + 1);
            if (String::Equals(ctrlName, L"txtSearch", StringComparison::OrdinalIgnoreCase)) {
                mSearchTimer->Stop();
                mSuppressEvents = true;
                txtSearch->Text = txt;
                mSuppressEvents = false;
                RebuildFilteredRows(true);
            } else if (String::Equals(ctrlName, L"txtFind", StringComparison::OrdinalIgnoreCase)) {
                txtFind->Text = txt;
            } else if (String::Equals(ctrlName, L"txtReplace", StringComparison::OrdinalIgnoreCase)) {
                txtReplace->Text = txt;
            } else if (String::Equals(ctrlName, L"txtCellEditor", StringComparison::OrdinalIgnoreCase)) {
                txtCellEditor->Text = txt;
            } else {
                ok = false; errMsg = "Unknown text control: " + NetToCharStr(ctrlName);
            }
        } else {
            ok = false; errMsg = "Expected controlName|text";
        }
    } else if (c == L"copy_selection") {
        DoCopySelection();
    } else if (c == L"cut_selection") {
        DoCutSelection();
    } else if (c == L"paste_clipboard") {
        DoPasteClipboard();
    } else if (c == L"clear_selection") {
        DoClearSelection();
    } else if (c == L"revert_selection") {
        DoRevertSelection();
    } else if (c == L"delete_selected_force") {
        CommitCellInspectorIfDirty();
        std::set<size_t> wsRows;
        for each (DataGridViewCell^ cell in dgvTable->SelectedCells) {
            if (cell->RowIndex >= 0 && cell->RowIndex < scast<int>(mFilteredRows->size())) {
                wsRows.insert((*mFilteredRows)[scast<size_t>(cell->RowIndex)]);
            }
        }
        MyArray<size_t> arr(wsRows.begin(), wsRows.end());
        if (mWorkspace->DeleteRows(arr) > 0) {
            RebuildFilteredRows(false);
        }
    } else if (c == L"open_vfs") {
        mWorkspace->MarkClean();
        ok = LoadFromActiveVfs(nullptr, nullptr, nullptr);
    } else if (c == L"open_folder") {
        mWorkspace->MarkClean();
        ok = LoadFromDiskFolderPath(v);
    } else if (c == L"open_single") {
        mWorkspace->MarkClean();
        ok = mWorkspace->LoadSingleLngFile(StringToPath(v), &errMsg);
        if (ok) {
            mWorkspace->Validate();
            RebuildLanguageBar();
            RebuildGridColumns();
            RebuildFilteredRows(false);
            RefreshIssuesList();
            UpdateStatusAndButtons();
        }
    } else if (c == L"apply_overlay") {
        CommitCellInspectorIfDirty();
        mex::LocOverlayStats stats;
        ok = mWorkspace->ApplyModOverlayFromDiskFolder(StringToPath(v), &stats, &errMsg);
        if (ok) {
            mWorkspace->Validate();
            RebuildLanguageBar();
            RebuildGridColumns();
            RebuildFilteredRows(false);
            RefreshIssuesList();
            UpdateStatusAndButtons();
            jb.KVUInt("overlayFiles", stats.filesLoaded);
            jb.KVUInt("overlayRowsModified", stats.rowsModified);
            jb.KVUInt("overlayRowsAdded", stats.rowsAdded);
            jb.KVUInt("overlayLangsAdded", stats.languagesAdded);
        }
    } else if (c == L"set_base") {
        CommitCellInspectorIfDirty();
        mWorkspace->MarkCurrentAsBase();
        RefreshGridVisuals();
        UpdateStatusAndButtons();
    } else if (c == L"add_language") {
        // format: "code|fileName"
        cli::array<String^>^ parts = v->Split(L'|');
        CharString code = parts->Length >= 1 ? mex::LocalizationWorkspace::NormalizeLanguageCode(NetToCharStr(parts[0])) : "";
        CharString fname = parts->Length >= 2 ? NetToCharStr(parts[1]) : "";
        int li = mWorkspace->AddLanguage(code, fname);
        if (li >= 0) {
            mWorkspace->SetLanguageVisible(scast<size_t>(li), true);
            mWorkspace->Validate();
            RebuildLanguageBar();
            RebuildGridColumns();
            RebuildFilteredRows(true);
            RefreshIssuesList();
            UpdateStatusAndButtons();
            jb.KVInt("addedLangIdx", li);
        } else {
            ok = false; errMsg = "Invalid language code";
        }
    } else if (c == L"copy_column") {
        // format: "srcCode|dstCode|onlyEmpty(0/1)|onlyFiltered(0/1)|prefix"
        CommitCellInspectorIfDirty();
        cli::array<String^>^ parts = v->Split(L'|');
        if (parts->Length >= 4) {
            const int src = mWorkspace->FindLanguageByCode(NetToCharStr(parts[0]));
            const int dst = mWorkspace->FindLanguageByCode(NetToCharStr(parts[1]));
            const bool onlyEmpty = (parts[2] == L"1" || parts[2]->Equals(L"true", StringComparison::OrdinalIgnoreCase));
            const bool onlyFlt = (parts[3] == L"1" || parts[3]->Equals(L"true", StringComparison::OrdinalIgnoreCase));
            const WideString prefix = (parts->Length >= 5) ? NetToWideStr(parts[4]) : WideString();
            if (src >= 0 && dst >= 0 && src != dst) {
                const size_t ch = mWorkspace->CopyColumnValues(scast<size_t>(src), scast<size_t>(dst), onlyEmpty, prefix, onlyFlt ? mFilteredRows : nullptr);
                RebuildFilteredRows(true);
                jb.KVUInt("copiedCells", ch);
            } else {
                ok = false; errMsg = "Invalid source/target language code";
            }
        } else {
            ok = false; errMsg = "Expected src|dst|onlyEmpty|onlyFiltered|prefix";
        }
    } else if (c == L"export_source") {
        // format: "format(tsv/csv/json/xml)|onlyModified(0/1)|path|langCodeForXml"
        CommitCellInspectorIfDirty();
        cli::array<String^>^ parts = v->Split(L'|');
        if (parts->Length >= 3) {
            String^ fmt = parts[0]->ToLowerInvariant();
            const bool onlyMod = (parts[1] == L"1" || parts[1]->Equals(L"true", StringComparison::OrdinalIgnoreCase));
            const fs::path outPath = StringToPath(parts[2]);
            const mex::LocExportScope scope = onlyMod ? mex::LocExportScope::OnlyModifiedAndAdded : mex::LocExportScope::AllRows;
            if (fmt == L"tsv") ok = mWorkspace->ExportTsv(outPath, scope, false, &errMsg);
            else if (fmt == L"csv") ok = mWorkspace->ExportCsv(outPath, scope, false, &errMsg);
            else if (fmt == L"json") ok = mWorkspace->ExportJson(outPath, scope, false, &errMsg);
            else if (fmt == L"xml") {
                int li = (parts->Length >= 4 && !String::IsNullOrEmpty(parts[3]))
                    ? mWorkspace->FindLanguageByCode(NetToCharStr(parts[3])) : 0;
                if (li < 0) li = 0;
                ok = mWorkspace->ExportExcel2003Xml(outPath, scast<size_t>(li), &errMsg);
            } else {
                ok = false; errMsg = "Unknown export format";
            }
        } else {
            ok = false; errMsg = "Expected format|onlyModified|path";
        }
    } else if (c == L"import_source") {
        // format: "format(tsv/csv/json/xml)|path|targetLangForXml"
        CommitCellInspectorIfDirty();
        cli::array<String^>^ parts = v->Split(L'|');
        if (parts->Length >= 2) {
            String^ fmt = parts[0]->ToLowerInvariant();
            const fs::path inPath = StringToPath(parts[1]);
            mex::LocSourceImportResult res;
            if (fmt == L"tsv") res = mWorkspace->ImportTsv(inPath, true, true);
            else if (fmt == L"csv") res = mWorkspace->ImportCsv(inPath, true, true);
            else if (fmt == L"json") res = mWorkspace->ImportJson(inPath, true, true);
            else if (fmt == L"xml") {
                int li = (parts->Length >= 3 && !String::IsNullOrEmpty(parts[2]))
                    ? mWorkspace->FindLanguageByCode(NetToCharStr(parts[2])) : 0;
                if (li < 0) li = 0;
                res = mWorkspace->ImportExcel2003Xml(inPath, scast<size_t>(li), true);
            } else {
                res.ok = false; res.error = "Unknown import format";
            }
            ok = res.ok;
            errMsg = res.error;
            if (ok) {
                mWorkspace->Validate();
                RebuildLanguageBar();
                RebuildGridColumns();
                RebuildFilteredRows(false);
                RefreshIssuesList();
                UpdateStatusAndButtons();
                jb.KVUInt("rowsUpdated", res.rowsUpdated);
                jb.KVUInt("rowsAdded", res.rowsAdded);
                jb.KVUInt("cellsChanged", res.cellsChanged);
                jb.KVUInt("languagesAdded", res.languagesAdded);
            }
        } else {
            ok = false; errMsg = "Expected format|path";
        }
    } else if (c == L"compile_lng") {
        // format: "outDir|code1,code2,...(empty=visible)|createBackups(0/1)"
        CommitCellInspectorIfDirty();
        cli::array<String^>^ parts = v->Split(L'|');
        if (parts->Length >= 1 && !String::IsNullOrEmpty(parts[0])) {
            const fs::path outDir = StringToPath(parts[0]);
            MyArray<size_t> langs;
            if (parts->Length >= 2 && !String::IsNullOrWhiteSpace(parts[1])) {
                cli::array<String^>^ codes = parts[1]->Split(L',');
                for each (String^ codeStr in codes) {
                    int li = mWorkspace->FindLanguageByCode(NetToCharStr(codeStr));
                    if (li >= 0) langs.push_back(scast<size_t>(li));
                }
            } else {
                for (size_t i = 0; i < mWorkspace->GetLanguageCount(); ++i) {
                    if (mWorkspace->GetLanguage(i).visible) langs.push_back(i);
                }
            }
            const bool backups = (parts->Length >= 3) && (parts[2] == L"1" || parts[2]->Equals(L"true", StringComparison::OrdinalIgnoreCase));
            mex::LocCompileReport rep;
            ok = mWorkspace->CompileLanguages(outDir, langs, backups, rep);
            errMsg = rep.error;
            if (ok) {
                mWorkspace->MarkClean();
                UpdateStatusAndButtons();
            }
            jb.KVUInt("skippedEmptyKeys", rep.skippedEmptyKeys);
            jb.KVString("backupDir", rep.backupDir.u8string());
            jb.Key("compiledFiles");
            jb.BeginArray();
            for (const auto& f : rep.files) {
                jb.BeginObject();
                jb.KVString("langCode", f.langCode);
                jb.KVString("fileName", f.fileName);
                jb.KVString("outputPath", f.outputPath.u8string());
                jb.KVUInt("stringCount", f.stringCount);
                jb.KVUInt("charsTableSize", f.charsTableSize);
                jb.KVUInt("twoByteCharCount", f.twoByteCharCount);
                jb.KVUInt("fileSizeBytes", f.fileSizeBytes);
                jb.KVBool("ok", f.ok);
                jb.EndObject();
            }
            jb.EndArray();
        } else {
            ok = false; errMsg = "Expected outDir|codes|backups";
        }
    } else if (c == L"dblclick_issue") {
        int idx = 0;
        if (Int32::TryParse(v, idx) && idx >= 0 && idx < lstIssues->Items->Count) {
            lstIssues->SelectedIndices->Clear();
            lstIssues->SelectedIndices->Add(idx);
            lstIssues_DoubleClick(lstIssues, EventArgs::Empty);
        } else {
            ok = false; errMsg = "Issue index out of range";
        }
    } else if (c == L"get_cell_by_key") {
        // format: "key|langCode"
        cli::array<String^>^ parts = v->Split(L'|');
        if (parts->Length >= 2) {
            const CharString k = NetToCharStr(parts[0]);
            const int li = mWorkspace->FindLanguageByCode(NetToCharStr(parts[1]));
            bool found = false;
            if (li >= 0) {
                for (size_t r = 0; r < mWorkspace->GetRowCount(); ++r) {
                    if (mWorkspace->GetRow(r).key == k) {
                        jb.KVBool("found", true);
                        jb.KVUInt("wsRow", r);
                        jb.KVString("value", MetroLocalization::WideToUtf8(mWorkspace->GetRow(r).values[scast<size_t>(li)]));
                        jb.KVInt("status", scast<int>(mWorkspace->GetRowStatus(r)));
                        found = true;
                        break;
                    }
                }
            }
            if (!found) jb.KVBool("found", false);
        } else {
            ok = false; errMsg = "Expected key|langCode";
        }
    } else {
        ok = false;
        errMsg = "Unknown loc_editor command: " + NetToCharStr(c);
    }

    Application::DoEvents();

    size_t curRow = 0;
    int curCol = -1;
    const bool hasCur = GetCurrentWorkspaceCell(curRow, curCol);

    jb.KVBool("ok", ok);
    if (!errMsg.empty()) {
        jb.KVString("error", errMsg);
    }
    AppendLocStateJson(jb, mWorkspace, mFilteredRows, dgvTable, txtCellEditor, pnlFindBar, lblFindResult, lstIssues, this, hasCur, curRow, curCol);
    jb.EndObject();
    return ToNetString(jb.Str());
}

} // namespace MetroEX
