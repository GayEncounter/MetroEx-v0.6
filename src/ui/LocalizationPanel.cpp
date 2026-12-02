#include "metro/MetroLocalization.h"
#include "core/SimpleJson.h"

#include "LocalizationPanel.h"
#include "UIHelpers.h"

#include <windows.h>
#include <vcclr.h>
#include <algorithm>
#include <cmath>
#include <vector>

namespace MetroEX {

    namespace {
        static inline int LocSc(int px) {
            return (std::max)(1, scast<int>(std::round(px * MetroEXControls::MetroTheme::UiScale)));
        }

        // Natural alphanumeric comparison ("voice_2" < "voice_10", "$credits.24.a" < "$credits.100.a")
        static int NaturalCompareStrings(String^ a, String^ b) {
            if (Object::ReferenceEquals(a, b)) return 0;
            if (a == nullptr) return -1;
            if (b == nullptr) return 1;

            const int lenA = a->Length;
            const int lenB = b->Length;
            int ia = 0, ib = 0;

            while (ia < lenA && ib < lenB) {
                const wchar_t ca = a[ia];
                const wchar_t cb = b[ib];
                const bool da = (ca >= L'0' && ca <= L'9');
                const bool db = (cb >= L'0' && cb <= L'9');

                if (da && db) {
                    // Skip leading zeros while tracking original run lengths for tie-breaking
                    const int startA = ia, startB = ib;
                    while (ia < lenA && a[ia] == L'0') ++ia;
                    while (ib < lenB && b[ib] == L'0') ++ib;

                    const int numStartA = ia, numStartB = ib;
                    while (ia < lenA && a[ia] >= L'0' && a[ia] <= L'9') ++ia;
                    while (ib < lenB && b[ib] >= L'0' && b[ib] <= L'9') ++ib;

                    const int sigLenA = ia - numStartA;
                    const int sigLenB = ib - numStartB;
                    if (sigLenA != sigLenB) {
                        return (sigLenA < sigLenB) ? -1 : 1;
                    }
                    for (int k = 0; k < sigLenA; ++k) {
                        if (a[numStartA + k] != b[numStartB + k]) {
                            return (a[numStartA + k] < b[numStartB + k]) ? -1 : 1;
                        }
                    }
                    // Numeric values equal -> fewer leading zeros first for determinism
                    const int fullLenA = ia - startA;
                    const int fullLenB = ib - startB;
                    if (fullLenA != fullLenB) {
                        return (fullLenA < fullLenB) ? -1 : 1;
                    }
                    continue;
                }

                const wchar_t la = Char::ToLowerInvariant(ca);
                const wchar_t lb = Char::ToLowerInvariant(cb);
                if (la != lb) {
                    return (la < lb) ? -1 : 1;
                }
                ++ia;
                ++ib;
            }
            if (lenA == lenB) return 0;
            return (lenA < lenB) ? -1 : 1;
        }

        static inline bool IsWordBoundaryBefore(String^ text, int pos) {
            if (pos <= 0) return true;
            return !Char::IsLetterOrDigit(text[pos - 1]);
        }

        // Scores a pre-lowercased field against a pre-lowercased query and whitespace tokens.
        // Lower tier is better: 0=exact, 1=prefix, 2=word-boundary phrase, 3=substring phrase, 4=all-tokens-boundary, 5=all-tokens-sub, 99=no match
        static int ScoreFieldMatch(String^ fieldLower, String^ qLower, array<String^>^ tokens, int& outPos) {
            outPos = 0x3FFFFFFF;
            if (String::IsNullOrEmpty(fieldLower)) return 99;

            const int phraseIdx = fieldLower->IndexOf(qLower, StringComparison::Ordinal);
            if (phraseIdx >= 0) {
                if (phraseIdx == 0) {
                    outPos = 0;
                    return (fieldLower->Length == qLower->Length) ? 0 : 1;
                }
                // Check if any occurrence starts on a word boundary
                int scan = phraseIdx;
                while (scan >= 0) {
                    if (IsWordBoundaryBefore(fieldLower, scan)) {
                        outPos = scan;
                        return 2;
                    }
                    if (scan + 1 >= fieldLower->Length) break;
                    scan = fieldLower->IndexOf(qLower, scan + 1, StringComparison::Ordinal);
                }
                outPos = phraseIdx;
                return 3;
            }

            if (tokens == nullptr || tokens->Length <= 1) {
                return 99;
            }

            int minPos = 0x3FFFFFFF;
            int boundaryHits = 0;
            for (int t = 0; t < tokens->Length; ++t) {
                String^ tok = tokens[t];
                const int idx = fieldLower->IndexOf(tok, StringComparison::Ordinal);
                if (idx < 0) return 99;
                if (idx < minPos) minPos = idx;
                if (IsWordBoundaryBefore(fieldLower, idx)) {
                    ++boundaryHits;
                }
            }
            outPos = minPos;
            return (boundaryHits == tokens->Length) ? 4 : 5;
        }

        struct LocMatchEntry {
            int origIdx;
            int tier;
            int fieldPref; // 0 = Value match, 1 = Key match
            int pos;
            int matchLen;
        };

        struct LocSmartLess {
            msclr::gcroot<array<String^>^> keys;
            bool operator()(const LocMatchEntry& a, const LocMatchEntry& b) const {
                if (a.tier != b.tier)           return a.tier < b.tier;
                if (a.fieldPref != b.fieldPref) return a.fieldPref < b.fieldPref;
                if (a.pos != b.pos)             return a.pos < b.pos;
                if (a.matchLen != b.matchLen)   return a.matchLen < b.matchLen;
                array<String^>^ ks = keys;
                const int nc = NaturalCompareStrings(ks[a.origIdx], ks[b.origIdx]);
                if (nc != 0) return nc < 0;
                return a.origIdx < b.origIdx;
            }
        };

        struct LocKeyLess {
            msclr::gcroot<array<String^>^> keys;
            bool asc;
            bool operator()(const LocMatchEntry& a, const LocMatchEntry& b) const {
                array<String^>^ ks = keys;
                const int c = NaturalCompareStrings(ks[a.origIdx], ks[b.origIdx]);
                if (c != 0) return asc ? (c < 0) : (c > 0);
                return asc ? (a.origIdx < b.origIdx) : (a.origIdx > b.origIdx);
            }
        };

        struct LocValLess {
            msclr::gcroot<array<String^>^> keys;
            msclr::gcroot<array<String^>^> vals;
            bool asc;
            bool operator()(const LocMatchEntry& a, const LocMatchEntry& b) const {
                array<String^>^ vs = vals;
                array<String^>^ ks = keys;
                String^ va = vs[a.origIdx];
                String^ vb = vs[b.origIdx];
                const bool ea = String::IsNullOrWhiteSpace(va);
                const bool eb = String::IsNullOrWhiteSpace(vb);
                if (ea != eb) return !ea; // Always keep non-empty strings above blank entries
                const int c = NaturalCompareStrings(va, vb);
                if (c != 0) return asc ? (c < 0) : (c > 0);
                const int kc = NaturalCompareStrings(ks[a.origIdx], ks[b.origIdx]);
                if (kc != 0) return asc ? (kc < 0) : (kc > 0);
                return a.origIdx < b.origIdx;
            }
        };
    }

    LocalizationPanel::LocalizationPanel()
        : mKeys(nullptr)
        , mValues(nullptr)
        , mKeysLower(nullptr)
        , mValuesLower(nullptr)
        , mFilteredIndices(nullptr)
        , mSearchScope(0)
        , mSortMode(0)
        , mSortAscending(true)
        , mSuppressControls(false)
    {
        InitializeComponent();

        mSearchTimer = gcnew System::Windows::Forms::Timer();
        mSearchTimer->Interval = 70;
        mSearchTimer->Tick += gcnew EventHandler(this, &LocalizationPanel::mSearchTimer_Tick);

        mToolTip = gcnew System::Windows::Forms::ToolTip();
        mToolTip->AutoPopDelay = 16000;
        mToolTip->InitialDelay = 300;
        mToolTip->ReshowDelay = 100;
        mToolTip->ShowAlways = true;

        this->lstStringsTable->VirtualMode = true;
        this->lstStringsTable->RetrieveVirtualItem += gcnew RetrieveVirtualItemEventHandler(this, &LocalizationPanel::lstStringsTable_RetrieveVirtualItem);
        this->lstStringsTable->SizeChanged += gcnew EventHandler(this, &LocalizationPanel::lstStringsTable_SizeChanged);
        this->lstStringsTable->ColumnClick += gcnew ColumnClickEventHandler(this, &LocalizationPanel::lstStringsTable_ColumnClick);

        MetroEXControls::MetroTheme::Apply(this);
        this->ApplyLocalization();
        this->ApplyUiScale(MetroEXControls::MetroTheme::UiScale);
    }

    void LocalizationPanel::InitializeComponent(void) {
        this->components = gcnew System::ComponentModel::Container();
        this->pnlLocToolbar = gcnew System::Windows::Forms::Panel();
        this->txtLocSearch = gcnew System::Windows::Forms::TextBox();
        this->btnLocClear = gcnew System::Windows::Forms::Button();
        this->cmbLocScope = gcnew MetroEXControls::DarkComboBox();
        this->cmbLocSort = gcnew MetroEXControls::DarkComboBox();
        this->lblLocCount = gcnew System::Windows::Forms::Label();
        this->btnLocOpenEditor = gcnew System::Windows::Forms::Button();
        this->lstStringsTable = gcnew System::Windows::Forms::ListView();
        this->colIndex = gcnew System::Windows::Forms::ColumnHeader();
        this->colKey = gcnew System::Windows::Forms::ColumnHeader();
        this->colValue = gcnew System::Windows::Forms::ColumnHeader();
        this->SuspendLayout();

        // Top Search & Smart Sort Toolbar
        this->pnlLocToolbar->Dock = DockStyle::Top;
        this->pnlLocToolbar->Height = 36;
        this->pnlLocToolbar->Name = L"pnlLocToolbar";
        this->pnlLocToolbar->Tag = L"elevated";
        this->pnlLocToolbar->Paint += gcnew PaintEventHandler(this, &LocalizationPanel::pnlLocToolbar_Paint);
        this->pnlLocToolbar->SizeChanged += gcnew EventHandler(this, &LocalizationPanel::pnlLocToolbar_SizeChanged);

        this->txtLocSearch->Name = L"txtLocSearch";
        this->txtLocSearch->BorderStyle = System::Windows::Forms::BorderStyle::FixedSingle;
        this->txtLocSearch->TabIndex = 0;
        this->txtLocSearch->HandleCreated += gcnew EventHandler(this, &LocalizationPanel::txtLocSearch_HandleCreated);
        this->txtLocSearch->TextChanged += gcnew EventHandler(this, &LocalizationPanel::txtLocSearch_TextChanged);
        this->txtLocSearch->KeyDown += gcnew KeyEventHandler(this, &LocalizationPanel::txtLocSearch_KeyDown);

        this->btnLocClear->Name = L"btnLocClear";
        this->btnLocClear->Text = L"\u00D7";
        this->btnLocClear->FlatStyle = FlatStyle::Flat;
        this->btnLocClear->FlatAppearance->BorderSize = 1;
        this->btnLocClear->Padding = System::Windows::Forms::Padding(0);
        this->btnLocClear->TextAlign = ContentAlignment::MiddleCenter;
        this->btnLocClear->TabStop = false;
        this->btnLocClear->Enabled = false;
        this->btnLocClear->Click += gcnew EventHandler(this, &LocalizationPanel::btnLocClear_Click);

        this->cmbLocScope->Name = L"cmbLocScope";
        this->cmbLocScope->DropDownStyle = ComboBoxStyle::DropDownList;
        this->cmbLocScope->TabStop = false;
        this->cmbLocScope->SelectedIndexChanged += gcnew EventHandler(this, &LocalizationPanel::cmbLocScope_SelectedIndexChanged);

        this->cmbLocSort->Name = L"cmbLocSort";
        this->cmbLocSort->DropDownStyle = ComboBoxStyle::DropDownList;
        this->cmbLocSort->TabStop = false;
        this->cmbLocSort->SelectedIndexChanged += gcnew EventHandler(this, &LocalizationPanel::cmbLocSort_SelectedIndexChanged);

        this->lblLocCount->Name = L"lblLocCount";
        this->lblLocCount->Tag = L"accent";
        this->lblLocCount->TextAlign = ContentAlignment::MiddleRight;
        this->lblLocCount->AutoEllipsis = true;
        this->lblLocCount->UseMnemonic = false;
        this->lblLocCount->Text = L"0";

        this->btnLocOpenEditor->Name = L"btnLocOpenEditor";
        this->btnLocOpenEditor->Tag = L"accent";
        this->btnLocOpenEditor->Text = L"Edit (Multi-Lang)...";
        this->btnLocOpenEditor->FlatStyle = FlatStyle::Flat;
        this->btnLocOpenEditor->Padding = System::Windows::Forms::Padding(0);
        this->btnLocOpenEditor->TextAlign = ContentAlignment::MiddleCenter;
        this->btnLocOpenEditor->TabStop = false;
        this->btnLocOpenEditor->Click += gcnew EventHandler(this, &LocalizationPanel::btnLocOpenEditor_Click);

        this->pnlLocToolbar->Controls->Add(this->txtLocSearch);
        this->pnlLocToolbar->Controls->Add(this->btnLocClear);
        this->pnlLocToolbar->Controls->Add(this->cmbLocScope);
        this->pnlLocToolbar->Controls->Add(this->cmbLocSort);
        this->pnlLocToolbar->Controls->Add(this->lblLocCount);
        this->pnlLocToolbar->Controls->Add(this->btnLocOpenEditor);

        // Virtual ListView (# | Key | Value)
        this->lstStringsTable->Columns->AddRange(gcnew cli::array<ColumnHeader^>(3) {
            this->colIndex,
            this->colKey,
            this->colValue
        });
        this->lstStringsTable->Dock = DockStyle::Fill;
        this->lstStringsTable->FullRowSelect = true;
        this->lstStringsTable->HideSelection = false;
        this->lstStringsTable->Location = Point(0, 36);
        this->lstStringsTable->Margin = System::Windows::Forms::Padding(0);
        this->lstStringsTable->Name = L"lstStringsTable";
        this->lstStringsTable->TabIndex = 1;
        this->lstStringsTable->UseCompatibleStateImageBehavior = false;
        this->lstStringsTable->View = View::Details;

        this->colIndex->Text = L"#";
        this->colIndex->Width = 64;
        this->colKey->Text = L"Key";
        this->colKey->Width = 300;
        this->colValue->Text = L"Value";
        this->colValue->Width = 500;

        this->AutoScaleDimensions = SizeF(6, 13);
        this->AutoScaleMode = System::Windows::Forms::AutoScaleMode::Font;
        // WinForms Dock z-order: Fill added first, Top added second
        this->Controls->Add(this->lstStringsTable);
        this->Controls->Add(this->pnlLocToolbar);
        this->Name = L"LocalizationPanel";
        this->Size = System::Drawing::Size(852, 599);
        this->ResumeLayout(false);
    }

    void LocalizationPanel::ApplyLocalization() {
        auto T = gcnew System::Func<String^, String^, String^>(&MetroEXControls::UiStrings::T);

        mSuppressControls = true;
        if (this->cmbLocScope) {
            int idx = (mSearchScope >= 0 && mSearchScope <= 2) ? mSearchScope : 0;
            this->cmbLocScope->Items->Clear();
            this->cmbLocScope->Items->AddRange(gcnew cli::array<Object^>(3) {
                T(L"Key + Text", L"Ключ + Текст"),
                T(L"Text only",  L"Только текст"),
                T(L"Key only",   L"Только ключ")
            });
            this->cmbLocScope->SelectedIndex = idx;
        }
        if (this->cmbLocSort) {
            int idx = (mSortMode >= 0 && mSortMode <= 3) ? mSortMode : 0;
            this->cmbLocSort->Items->Clear();
            this->cmbLocSort->Items->AddRange(gcnew cli::array<Object^>(4) {
                T(L"Sort: Smart",     L"Сорт: Умная"),
                T(L"Sort: Index (#)", L"Сорт: Индекс (#)"),
                T(L"Sort: Key (A-Z)", L"Сорт: Ключ (А-Я)"),
                T(L"Sort: Text (A-Z)",L"Сорт: Текст (А-Я)")
            });
            this->cmbLocSort->SelectedIndex = idx;
        }
        mSuppressControls = false;

        if (this->btnLocOpenEditor) {
            this->btnLocOpenEditor->Text = T(L"Edit (Multi-Lang)...", L"Редактор (Multi-Lang)...");
        }
        if (mToolTip) {
            mToolTip->SetToolTip(this->txtLocSearch, T(
                L"Search by text or key (supports multi-word queries).\nWith 'Smart' sort, exact, prefix, and word-boundary matches automatically rank at the top.",
                L"Поиск по тексту и ключам (поддерживает несколько слов через пробел).\nВ режиме «Умная» точные совпадения, начало фразы и целые слова автоматически поднимаются наверх с натуральной индексацией."));
            mToolTip->SetToolTip(this->btnLocClear, T(L"Clear search filter [Esc]", L"Очистить поиск [Esc]"));
            mToolTip->SetToolTip(this->cmbLocScope, T(L"Choose where to search: both keys and text, text values only, or keys only.", L"Область поиска: везде (ключ + текст), только переведённый текст или только ключи."));
            mToolTip->SetToolTip(this->cmbLocSort, T(
                L"Sorting mode:\n• Smart: relevance ranking while searching + natural index order\n• Index (#): original .lng order\n• Key / Text: natural alphanumeric order (2 before 10)",
                L"Режим сортировки:\n• Умная: релевантность при поиске + правильная числовая индексация (2 перед 10)\n• Индекс (#): исходный порядок в .lng\n• Ключ / Текст: натуральная алфавитно-числовая сортировка"));
            if (this->btnLocOpenEditor) {
                mToolTip->SetToolTip(this->btnLocOpenEditor, T(
                    L"Open Multi-Language Localization Editor (edit all languages side-by-side, Excel copy/paste, TSV/CSV/JSON, compile .lng)",
                    L"Открыть многоязычный редактор локализации (все языки в одной таблице, копипаст Excel, TSV/CSV/JSON, сборка .lng)"));
            }
        }

        this->UpdateCueBanner();
        this->UpdateColumnHeaders();
        this->UpdateCountBadge();
        this->LayoutToolbar();
    }

    void LocalizationPanel::ApplyUiScale(float scale) {
        const float sc = (scale < 0.5f) ? 0.5f : ((scale > 1.5f) ? 1.5f : scale);
        this->Font = MetroEXControls::MetroTheme::FontUi;
        if (this->txtLocSearch)    this->txtLocSearch->Font = MetroEXControls::MetroTheme::FontUi;
        if (this->btnLocClear)     this->btnLocClear->Font = MetroEXControls::MetroTheme::FontUi;
        if (this->cmbLocScope)     this->cmbLocScope->Font = MetroEXControls::MetroTheme::FontUi;
        if (this->cmbLocSort)      this->cmbLocSort->Font = MetroEXControls::MetroTheme::FontUi;
        if (this->lblLocCount)     this->lblLocCount->Font = MetroEXControls::MetroTheme::FontMono;
        if (this->btnLocOpenEditor) this->btnLocOpenEditor->Font = MetroEXControls::MetroTheme::FontUiSemiBold;
        if (this->lstStringsTable) this->lstStringsTable->Font = MetroEXControls::MetroTheme::FontUi;

        if (this->pnlLocToolbar) {
            this->pnlLocToolbar->Height = (std::max)(28, scast<int>(std::round(36.0f * sc)));
        }
        if (this->colIndex) {
            this->colIndex->Width = (std::max)(44, scast<int>(std::round(64.0f * sc)));
        }
        if (this->colKey) {
            this->colKey->Width = (std::max)(180, scast<int>(std::round(300.0f * sc)));
        }

        this->LayoutToolbar();
        this->FitLastColumn();
        this->Invalidate(true);
    }

    void LocalizationPanel::LayoutToolbar() {
        if (!this->pnlLocToolbar || !this->txtLocSearch || !this->btnLocClear ||
            !this->cmbLocScope || !this->cmbLocSort || !this->lblLocCount) return;

        const int w = this->pnlLocToolbar->ClientSize.Width;
        const int h = this->pnlLocToolbar->ClientSize.Height;
        if (w < 80 || h < 20) return;

        const int padX = LocSc(8);
        const int gap = LocSc(6);
        const int ctrlH = (std::max)(21, (std::min)(h - LocSc(8), LocSc(24)));
        const int cy = (h - ctrlH) / 2;

        // Measure dynamic widths so combos & counter never clip or overlap at 50%..150% UI scale
        int scopeW = LocSc(112);
        for (int i = 0; i < this->cmbLocScope->Items->Count; ++i) {
            int tw = TextRenderer::MeasureText(this->cmbLocScope->Items[i]->ToString(), this->cmbLocScope->Font).Width + LocSc(30);
            if (tw > scopeW) scopeW = tw;
        }
        int sortW = LocSc(130);
        for (int i = 0; i < this->cmbLocSort->Items->Count; ++i) {
            int tw = TextRenderer::MeasureText(this->cmbLocSort->Items[i]->ToString(), this->cmbLocSort->Font).Width + LocSc(30);
            if (tw > sortW) sortW = tw;
        }
        int countW = (std::max)(LocSc(84), TextRenderer::MeasureText(L"99 999 / 99 999", this->lblLocCount->Font).Width + LocSc(10));
        int editW = 0;
        if (this->btnLocOpenEditor) {
            editW = (std::max)(LocSc(128), TextRenderer::MeasureText(this->btnLocOpenEditor->Text, this->btnLocOpenEditor->Font).Width + LocSc(18));
        }
        const int clearW = (std::max)(22, ctrlH);

        // Anchor right-side controls from right to left so search box always fills clean remaining space
        int rx = w - padX;
        if (this->btnLocOpenEditor) {
            rx -= editW;
            this->btnLocOpenEditor->SetBounds(rx, cy, editW, ctrlH);
            rx -= gap;
        }

        rx -= countW;
        this->lblLocCount->SetBounds(rx, cy, countW, ctrlH);

        rx -= gap + sortW;
        this->cmbLocSort->SetBounds(rx, cy, sortW, ctrlH);

        rx -= gap + scopeW;
        this->cmbLocScope->SetBounds(rx, cy, scopeW, ctrlH);

        rx -= gap + clearW;
        this->btnLocClear->SetBounds(rx, cy, clearW, ctrlH);

        const int searchW = (std::max)(LocSc(100), rx - gap - padX);
        const int txtY = (h - this->txtLocSearch->Height) / 2;
        this->txtLocSearch->SetBounds(padX, (std::max)(2, txtY), searchW, ctrlH);
    }

    void LocalizationPanel::FitLastColumn() {
        if (!this->lstStringsTable || !this->colIndex || !this->colKey || !this->colValue) return;
        const int avail = this->lstStringsTable->ClientSize.Width - this->colIndex->Width - this->colKey->Width - 4;
        const int target = (avail > 240) ? avail : 240;
        if (this->colValue->Width != target) {
            this->colValue->Width = target;
        }
    }

    void LocalizationPanel::UpdateCueBanner() {
        if (!this->txtLocSearch || !this->txtLocSearch->IsHandleCreated) return;
        String^ cue = MetroEXControls::UiStrings::T(
            L"Search text or key (smart relevance sort)...",
            L"Поиск по тексту и ключам (умная сортировка)...");
        pin_ptr<const wchar_t> wcue = PtrToStringChars(cue);
        ::SendMessageW(scast<HWND>(this->txtLocSearch->Handle.ToPointer()), 0x1501u, 1, rcast<LPARAM>(wcue));
    }

    void LocalizationPanel::UpdateColumnHeaders() {
        if (!this->colIndex || !this->colKey || !this->colValue) return;
        auto T = gcnew System::Func<String^, String^, String^>(&MetroEXControls::UiStrings::T);
        String^ arrow = mSortAscending ? L" \u25B2" : L" \u25BC";

        this->colIndex->Text = (mSortMode == 1) ? (L"#" + arrow) : L"#";
        this->colKey->Text   = (mSortMode == 2) ? (T(L"KEY", L"КЛЮЧ") + arrow) : T(L"KEY", L"КЛЮЧ");
        this->colValue->Text = (mSortMode == 3) ? (T(L"TEXT / VALUE", L"ТЕКСТ / ЗНАЧЕНИЕ") + arrow) : T(L"TEXT / VALUE", L"ТЕКСТ / ЗНАЧЕНИЕ");
    }

    void LocalizationPanel::UpdateCountBadge() {
        if (!this->lblLocCount) return;
        const int total = this->TotalCount;
        const int shown = this->FilteredCount;
        const bool hasQuery = (this->txtLocSearch != nullptr && !String::IsNullOrWhiteSpace(this->txtLocSearch->Text));
        if (hasQuery) {
            this->lblLocCount->Text = String::Format(L"{0:N0} / {1:N0}", shown, total);
            this->lblLocCount->ForeColor = (shown > 0) ? MetroEXControls::MetroTheme::AccentHover : MetroEXControls::MetroTheme::StatusErr;
        } else {
            this->lblLocCount->Text = String::Format(L"{0:N0}", total);
            this->lblLocCount->ForeColor = MetroEXControls::MetroTheme::TextSecondary;
        }
        if (this->btnLocClear) {
            this->btnLocClear->Enabled = (this->txtLocSearch != nullptr && this->txtLocSearch->Text->Length > 0);
        }
    }

    void LocalizationPanel::ClearTable() {
        if (mSearchTimer) mSearchTimer->Stop();
        mKeys = nullptr;
        mValues = nullptr;
        mKeysLower = nullptr;
        mValuesLower = nullptr;
        mFilteredIndices = nullptr;
        if (this->lstStringsTable && !this->lstStringsTable->IsDisposed) {
            this->lstStringsTable->VirtualListSize = 0;
        }
        this->UpdateCountBadge();
    }

    void LocalizationPanel::SetLocalizationTable(const MetroLocalization* loc) {
        if (!loc) {
            this->ClearTable();
            return;
        }

        const size_t numStrings = loc->GetNumStrings();
        const int n = scast<int>(numStrings);
        array<String^>^ keys = gcnew array<String^>(n);
        array<String^>^ vals = gcnew array<String^>(n);
        array<String^>^ keysLo = gcnew array<String^>(n);
        array<String^>^ valsLo = gcnew array<String^>(n);

        for (int i = 0; i < n; ++i) {
            String^ k = ToNetString(loc->GetKey(scast<size_t>(i)));
            String^ v = ToNetString(loc->GetValue(scast<size_t>(i)));
            keys[i] = k;
            vals[i] = v;
            keysLo[i] = k ? k->ToLowerInvariant() : String::Empty;
            valsLo[i] = v ? v->ToLowerInvariant() : String::Empty;
        }

        mKeys = keys;
        mValues = vals;
        mKeysLower = keysLo;
        mValuesLower = valsLo;

        // Reset query cleanly on opening a new .lng table so all entries are immediately visible
        mSuppressControls = true;
        if (this->txtLocSearch) {
            this->txtLocSearch->Text = String::Empty;
        }
        mSuppressControls = false;

        this->RebuildViewNow();
    }

    void LocalizationPanel::SetSearchQuery(String^ query) {
        if (mSearchTimer) mSearchTimer->Stop();
        mSuppressControls = true;
        if (this->txtLocSearch) {
            this->txtLocSearch->Text = query ? query : String::Empty;
        }
        mSuppressControls = false;
        this->RebuildViewNow();
    }

    void LocalizationPanel::SetSearchScope(int scopeIdx) {
        if (scopeIdx < 0) scopeIdx = 0;
        if (scopeIdx > 2) scopeIdx = 2;
        mSearchScope = scopeIdx;
        mSuppressControls = true;
        if (this->cmbLocScope && scopeIdx < this->cmbLocScope->Items->Count) {
            this->cmbLocScope->SelectedIndex = scopeIdx;
        }
        mSuppressControls = false;
        this->RebuildViewNow();
    }

    void LocalizationPanel::SetSortMode(int sortIdx, bool ascending) {
        if (sortIdx < 0) sortIdx = 0;
        if (sortIdx > 3) sortIdx = 3;
        mSortMode = sortIdx;
        mSortAscending = ascending;
        mSuppressControls = true;
        if (this->cmbLocSort && sortIdx < this->cmbLocSort->Items->Count) {
            this->cmbLocSort->SelectedIndex = sortIdx;
        }
        mSuppressControls = false;
        this->UpdateColumnHeaders();
        this->RebuildViewNow();
    }

    void LocalizationPanel::RebuildViewNow() {
        if (mSearchTimer) mSearchTimer->Stop();
        const int total = this->TotalCount;
        if (total <= 0) {
            mFilteredIndices = gcnew array<int>(0);
            if (this->lstStringsTable && !this->lstStringsTable->IsDisposed) {
                this->lstStringsTable->VirtualListSize = 0;
                this->lstStringsTable->Invalidate();
            }
            this->UpdateCountBadge();
            return;
        }

        String^ rawQ = (this->txtLocSearch && this->txtLocSearch->Text) ? this->txtLocSearch->Text->Trim() : String::Empty;
        const bool hasQuery = !String::IsNullOrEmpty(rawQ);

        std::vector<LocMatchEntry> rows;
        rows.reserve(scast<size_t>(total));

        if (!hasQuery) {
            for (int i = 0; i < total; ++i) {
                rows.push_back(LocMatchEntry{ i, 0, 0, 0, 0 });
            }
        } else {
            String^ qLower = rawQ->ToLowerInvariant();
            array<wchar_t>^ seps = gcnew array<wchar_t>{ L' ', L'\t', L'\r', L'\n' };
            array<String^>^ tokens = qLower->Split(seps, StringSplitOptions::RemoveEmptyEntries);

            const bool searchKey = (mSearchScope == 0 || mSearchScope == 2);
            const bool searchVal = (mSearchScope == 0 || mSearchScope == 1);

            for (int i = 0; i < total; ++i) {
                int bestTier = 99;
                int bestPref = 1;
                int bestPos  = 0x3FFFFFFF;
                int bestLen  = 0x3FFFFFFF;

                if (searchVal) {
                    int vp = 0;
                    const int vt = ScoreFieldMatch(mValuesLower[i], qLower, tokens, vp);
                    if (vt < bestTier) {
                        bestTier = vt;
                        bestPref = 0;
                        bestPos  = vp;
                        bestLen  = mValuesLower[i] ? mValuesLower[i]->Length : 0;
                    }
                }
                if (searchKey) {
                    int kp = 0;
                    const int kt = ScoreFieldMatch(mKeysLower[i], qLower, tokens, kp);
                    if (kt < bestTier || (kt == bestTier && kt < 99 && kp < bestPos && bestPref == 1)) {
                        bestTier = kt;
                        bestPref = 1;
                        bestPos  = kp;
                        bestLen  = mKeysLower[i] ? mKeysLower[i]->Length : 0;
                    }
                }

                // Cross-field multi-token fallback when scope is Both: each token matches either key or text
                if (bestTier >= 99 && mSearchScope == 0 && tokens->Length > 1) {
                    bool allOk = true;
                    int minP = 0x3FFFFFFF;
                    for (int t = 0; t < tokens->Length; ++t) {
                        String^ tok = tokens[t];
                        int pv = mValuesLower[i] ? mValuesLower[i]->IndexOf(tok, StringComparison::Ordinal) : -1;
                        int pk = mKeysLower[i]   ? mKeysLower[i]->IndexOf(tok, StringComparison::Ordinal)   : -1;
                        if (pv < 0 && pk < 0) {
                            allOk = false;
                            break;
                        }
                        int pBest = (pv >= 0 && pk >= 0) ? (std::min)(pv, pk) : ((pv >= 0) ? pv : pk);
                        if (pBest < minP) minP = pBest;
                    }
                    if (allOk) {
                        bestTier = 6;
                        bestPref = 1;
                        bestPos  = minP;
                        bestLen  = (mValuesLower[i] ? mValuesLower[i]->Length : 0) + (mKeysLower[i] ? mKeysLower[i]->Length : 0);
                    }
                }

                if (bestTier < 99) {
                    rows.push_back(LocMatchEntry{ i, bestTier, bestPref, bestPos, bestLen });
                }
            }
        }

        const int sortMode = mSortMode;
        const bool asc = mSortAscending;

        if (sortMode == 0) {
            if (hasQuery) {
                // Smart relevance sort + natural alphanumeric key indexing
                LocSmartLess cmp;
                cmp.keys = mKeys;
                std::sort(rows.begin(), rows.end(), cmp);
            }
            // When query is empty in Smart mode, rows are already in clean natural original index order 0..N-1
        } else if (sortMode == 1) {
            if (!asc) {
                std::reverse(rows.begin(), rows.end());
            }
        } else if (sortMode == 2) {
            LocKeyLess cmp;
            cmp.keys = mKeys;
            cmp.asc = asc;
            std::sort(rows.begin(), rows.end(), cmp);
        } else if (sortMode == 3) {
            LocValLess cmp;
            cmp.keys = mKeys;
            cmp.vals = mValues;
            cmp.asc = asc;
            std::sort(rows.begin(), rows.end(), cmp);
        }

        const int outCount = scast<int>(rows.size());
        array<int>^ filtered = gcnew array<int>(outCount);
        for (int i = 0; i < outCount; ++i) {
            filtered[i] = rows[scast<size_t>(i)].origIdx;
        }
        mFilteredIndices = filtered;

        if (this->lstStringsTable && !this->lstStringsTable->IsDisposed) {
            this->lstStringsTable->BeginUpdate();
            this->lstStringsTable->SelectedIndices->Clear();
            this->lstStringsTable->VirtualListSize = outCount;
            if (outCount > 0) {
                try {
                    this->lstStringsTable->TopItem = this->lstStringsTable->Items[0];
                } catch (...) {
                }
            }
            this->lstStringsTable->EndUpdate();
            this->lstStringsTable->Invalidate();
        }
        this->UpdateCountBadge();
    }

    String^ LocalizationPanel::GetTopRowsJson(int maxRows) {
        mex::JsonBuilder jb;
        jb.BeginArray();
        if (mFilteredIndices != nullptr && mKeys != nullptr && mValues != nullptr) {
            const int lim = (std::min)(maxRows, mFilteredIndices->Length);
            for (int i = 0; i < lim; ++i) {
                const int idx = mFilteredIndices[i];
                jb.BeginObject();
                jb.KVInt("index", idx + 1);
                jb.KVString("key", NetToCharStr(mKeys[idx]));
                jb.KVString("value", NetToCharStr(mValues[idx]));
                jb.EndObject();
            }
        }
        jb.EndArray();
        return ToNetString(jb.Str());
    }

    void LocalizationPanel::pnlLocToolbar_Paint(System::Object^ sender, System::Windows::Forms::PaintEventArgs^ e) {
        Panel^ p = dynamic_cast<Panel^>(sender);
        if (!p) return;
        Pen borderPen(MetroEXControls::MetroTheme::BorderSubtle);
        e->Graphics->DrawLine(%borderPen, 0, p->Height - 1, p->Width, p->Height - 1);
    }

    void LocalizationPanel::pnlLocToolbar_SizeChanged(System::Object^, System::EventArgs^) {
        this->LayoutToolbar();
    }

    void LocalizationPanel::txtLocSearch_HandleCreated(System::Object^, System::EventArgs^) {
        this->UpdateCueBanner();
    }

    void LocalizationPanel::txtLocSearch_TextChanged(System::Object^, System::EventArgs^) {
        if (mSuppressControls) return;
        if (this->btnLocClear) {
            this->btnLocClear->Enabled = (this->txtLocSearch->Text->Length > 0);
        }
        if (mSearchTimer) {
            mSearchTimer->Stop();
            mSearchTimer->Start();
        } else {
            this->RebuildViewNow();
        }
    }

    void LocalizationPanel::txtLocSearch_KeyDown(System::Object^, System::Windows::Forms::KeyEventArgs^ e) {
        if (e->KeyCode == Keys::Enter) {
            e->SuppressKeyPress = true;
            this->RebuildViewNow();
        } else if (e->KeyCode == Keys::Escape && this->txtLocSearch && this->txtLocSearch->Text->Length > 0) {
            e->SuppressKeyPress = true;
            this->SetSearchQuery(String::Empty);
        }
    }

    void LocalizationPanel::btnLocClear_Click(System::Object^, System::EventArgs^) {
        this->SetSearchQuery(String::Empty);
        if (this->txtLocSearch) this->txtLocSearch->Focus();
    }

    void LocalizationPanel::cmbLocScope_SelectedIndexChanged(System::Object^, System::EventArgs^) {
        if (mSuppressControls || !this->cmbLocScope || this->cmbLocScope->SelectedIndex < 0) return;
        mSearchScope = this->cmbLocScope->SelectedIndex;
        this->RebuildViewNow();
    }

    void LocalizationPanel::cmbLocSort_SelectedIndexChanged(System::Object^, System::EventArgs^) {
        if (mSuppressControls || !this->cmbLocSort || this->cmbLocSort->SelectedIndex < 0) return;
        mSortMode = this->cmbLocSort->SelectedIndex;
        mSortAscending = true;
        this->UpdateColumnHeaders();
        this->RebuildViewNow();
    }

    void LocalizationPanel::mSearchTimer_Tick(System::Object^, System::EventArgs^) {
        if (mSearchTimer) mSearchTimer->Stop();
        this->RebuildViewNow();
    }

    void LocalizationPanel::lstStringsTable_SizeChanged(System::Object^, System::EventArgs^) {
        this->FitLastColumn();
    }

    void LocalizationPanel::lstStringsTable_ColumnClick(System::Object^, System::Windows::Forms::ColumnClickEventArgs^ e) {
        const int targetMode = (e->Column == 0) ? 1 : ((e->Column == 1) ? 2 : 3);
        if (mSortMode == targetMode) {
            mSortAscending = !mSortAscending;
        } else {
            mSortMode = targetMode;
            mSortAscending = true;
        }
        mSuppressControls = true;
        if (this->cmbLocSort && mSortMode < this->cmbLocSort->Items->Count) {
            this->cmbLocSort->SelectedIndex = mSortMode;
        }
        mSuppressControls = false;
        this->UpdateColumnHeaders();
        this->RebuildViewNow();
    }

    void LocalizationPanel::lstStringsTable_RetrieveVirtualItem(System::Object^, System::Windows::Forms::RetrieveVirtualItemEventArgs^ e) {
        if (mFilteredIndices != nullptr && mKeys != nullptr && mValues != nullptr &&
            e->ItemIndex >= 0 && e->ItemIndex < mFilteredIndices->Length) {
            const int origIdx = mFilteredIndices[e->ItemIndex];
            ListViewItem^ item = gcnew ListViewItem((origIdx + 1).ToString());
            item->SubItems->Add(mKeys[origIdx]);
            item->SubItems->Add(mValues[origIdx]);
            e->Item = item;
        } else {
            ListViewItem^ item = gcnew ListViewItem(String::Empty);
            item->SubItems->Add(String::Empty);
            item->SubItems->Add(String::Empty);
            e->Item = item;
        }
    }

    String^ LocalizationPanel::SelectedKey::get() {
        if (this->lstStringsTable != nullptr && this->lstStringsTable->SelectedIndices->Count > 0 &&
            mFilteredIndices != nullptr && mKeys != nullptr) {
            const int sel = this->lstStringsTable->SelectedIndices[0];
            if (sel >= 0 && sel < mFilteredIndices->Length) {
                const int orig = mFilteredIndices[sel];
                if (orig >= 0 && orig < mKeys->Length) {
                    return mKeys[orig];
                }
            }
        }
        return String::Empty;
    }

    void LocalizationPanel::btnLocOpenEditor_Click(System::Object^, System::EventArgs^) {
        OpenInEditorRequested();
    }

} // namespace MetroEX
