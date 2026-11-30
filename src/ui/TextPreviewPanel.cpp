#include "TextPreviewPanel.h"
#include "ui/UIHelpers.h"
#include <algorithm>
#include <cstring>

namespace MetroEX {

    static Button^ MakePreviewBarBtn(String^ name, String^ text, int width, int rightMargin) {
        Button^ b = gcnew Button();
        b->Name = name;
        b->Text = text;
        b->Size = System::Drawing::Size(width, 22);
        b->Margin = System::Windows::Forms::Padding(0, 0, rightMargin, 0);
        b->FlatStyle = FlatStyle::Flat;
        b->FlatAppearance->BorderSize = 1;
        b->Font = gcnew System::Drawing::Font(L"Segoe UI", 8.0f);
        b->TabStop = false;
        return b;
    }

    static bool LooksLikeTextBuffer(String^ title, const uint8_t* data, size_t size) {
        if (title != nullptr) {
            String^ lo = title->ToLowerInvariant();
            cli::array<String^>^ textExts = gcnew cli::array<String^> {
                L".lua", L".hlsl", L".hlsli", L".fx", L".fxh", L".txt", L".ini",
                L".xml", L".json", L".cfg", L".ltx", L".mtl", L".desc", L".script",
                L".bat", L".log", L".md", L".csv", L".ps", L".vs", L".shader", L".h", L".cpp"
            };
            for each (String^ ext in textExts) {
                if (lo->EndsWith(ext)) return true;
            }
        }
        if (data == nullptr || size == 0) return true;

        const size_t probe = (std::min<size_t>)(size, 2048);
        size_t weird = 0;
        for (size_t i = 0; i < probe; ++i) {
            const uint8_t c = data[i];
            if (c == 0) return false;
            if (c < 0x09 || (c > 0x0D && c < 0x20 && c != 0x1B)) {
                ++weird;
            }
        }
        return (weird * 20 < probe); // < 5% control chars
    }

    TextPreviewPanel::TextPreviewPanel()
        : mRawData(nullptr)
        , mTotalSize(0)
        , mTitle(String::Empty)
        , mHexMode(false)
        , mLastFindPos(0)
    {
        this->Dock = DockStyle::Fill;
        this->Name = L"TextPreviewPanel";
        this->Tag = L"base";

        mTopBar = gcnew Panel();
        mTopBar->Dock = DockStyle::Top;
        mTopBar->Height = 32;
        mTopBar->Name = L"mTextTopBar";
        mTopBar->Tag = L"elevated";

        FlowLayoutPanel^ leftFlow = gcnew FlowLayoutPanel();
        leftFlow->Dock = DockStyle::Left;
        leftFlow->AutoSize = true;
        leftFlow->FlowDirection = FlowDirection::LeftToRight;
        leftFlow->WrapContents = false;
        leftFlow->Padding = System::Windows::Forms::Padding(6, 4, 4, 0);
        leftFlow->Tag = L"elevated";

        mBtnText = MakePreviewBarBtn(L"btnTxtModeText", L"Text", 46, 2);
        mBtnText->Click += gcnew EventHandler(this, &TextPreviewPanel::btnModeText_Click);

        mBtnHex = MakePreviewBarBtn(L"btnTxtModeHex", L"Hex", 44, 8);
        mBtnHex->Click += gcnew EventHandler(this, &TextPreviewPanel::btnModeHex_Click);

        mTxtFind = gcnew TextBox();
        mTxtFind->Name = L"txtPreviewFind";
        mTxtFind->Size = System::Drawing::Size(160, 22);
        mTxtFind->Margin = System::Windows::Forms::Padding(0, 1, 3, 0);
        mTxtFind->Font = gcnew System::Drawing::Font(L"Segoe UI", 8.25f);
        mTxtFind->KeyDown += gcnew KeyEventHandler(this, &TextPreviewPanel::txtFind_KeyDown);

        mBtnFindNext = MakePreviewBarBtn(L"btnPreviewFindNext", L"Find", 46, 8);
        mBtnFindNext->Click += gcnew EventHandler(this, &TextPreviewPanel::btnFindNext_Click);

        mBtnCopy = MakePreviewBarBtn(L"btnPreviewCopy", L"Copy", 48, 4);
        mBtnCopy->Click += gcnew EventHandler(this, &TextPreviewPanel::btnCopy_Click);

        mBtnExport = MakePreviewBarBtn(L"btnPreviewExport", L"Export...", 66, 6);
        mBtnExport->Tag = L"accent";
        mBtnExport->Click += gcnew EventHandler(this, &TextPreviewPanel::btnExport_Click);

        leftFlow->Controls->Add(mBtnText);
        leftFlow->Controls->Add(mBtnHex);
        leftFlow->Controls->Add(mTxtFind);
        leftFlow->Controls->Add(mBtnFindNext);
        leftFlow->Controls->Add(mBtnCopy);
        leftFlow->Controls->Add(mBtnExport);

        mLblInfo = gcnew Label();
        mLblInfo->Name = L"lblPreviewInfo";
        mLblInfo->Dock = DockStyle::Fill;
        mLblInfo->TextAlign = ContentAlignment::MiddleRight;
        mLblInfo->Padding = System::Windows::Forms::Padding(8, 0, 10, 0);
        mLblInfo->Font = gcnew System::Drawing::Font(L"Consolas", 8.25f);
        mLblInfo->Tag = L"muted";
        mLblInfo->AutoEllipsis = true;
        mLblInfo->UseMnemonic = false;
        mLblInfo->Text = L"No file loaded";

        mTopBar->Controls->Add(mLblInfo);
        mTopBar->Controls->Add(leftFlow);

        mRichText = gcnew RichTextBox();
        mRichText->Name = L"rtbPreviewContent";
        mRichText->Dock = DockStyle::Fill;
        mRichText->ReadOnly = true;
        mRichText->WordWrap = false;
        mRichText->BorderStyle = System::Windows::Forms::BorderStyle::None;
        mRichText->ScrollBars = RichTextBoxScrollBars::Both;
        mRichText->DetectUrls = false;
        mRichText->Font = gcnew System::Drawing::Font(L"Consolas", 9.5f);
        mRichText->BackColor = MetroEXControls::MetroTheme::SurfaceInput;
        mRichText->ForeColor = MetroEXControls::MetroTheme::TextPrimary;

        this->Controls->Add(mRichText);
        this->Controls->Add(mTopBar);

        MetroEXControls::MetroTheme::Apply(this);
        this->UpdateModeButtons();
    }

    void TextPreviewPanel::ClearData() {
        if (mRawData) {
            delete mRawData;
            mRawData = nullptr;
        }
        mTotalSize = 0;
        mTitle = String::Empty;
        mLastFindPos = 0;
        if (mRichText && !mRichText->IsDisposed) {
            mRichText->Clear();
        }
    }

    void TextPreviewPanel::SetData(String^ title, const uint8_t* data, size_t size, bool forceHex) {
        this->ClearData();

        mTitle = (title != nullptr) ? title : L"Untitled";
        mTotalSize = size;
        mLastFindPos = 0;

        // Keep up to 2 MB buffered in memory for instant Text <-> Hex switching
        const size_t kMaxCached = 2 * 1024 * 1024;
        const size_t copyLen = (data != nullptr) ? (std::min<size_t>)(size, kMaxCached) : 0;
        mRawData = new BytesArray(copyLen);
        if (copyLen > 0) {
            memcpy(mRawData->data(), data, copyLen);
        }

        mHexMode = forceHex || !LooksLikeTextBuffer(mTitle, mRawData->data(), copyLen);
        this->UpdateModeButtons();
        this->RenderContent();
    }

    void TextPreviewPanel::SetHexMode(bool hexMode) {
        if (mHexMode != hexMode) {
            mHexMode = hexMode;
            mLastFindPos = 0;
            this->UpdateModeButtons();
            this->RenderContent();
        }
    }

    static void StyleTextModeBtn(Button^ b, bool active) {
        if (!b) return;
        b->BackColor = active ? MetroEXControls::MetroTheme::SurfaceSelected : MetroEXControls::MetroTheme::SurfaceElevated;
        b->ForeColor = active ? MetroEXControls::MetroTheme::AccentHover : MetroEXControls::MetroTheme::TextSecondary;
        b->FlatAppearance->BorderColor = active ? MetroEXControls::MetroTheme::AccentPrimary : MetroEXControls::MetroTheme::BorderStrong;
    }

    void TextPreviewPanel::UpdateModeButtons() {
        StyleTextModeBtn(mBtnText, !mHexMode);
        StyleTextModeBtn(mBtnHex, mHexMode);
    }

    void TextPreviewPanel::RenderContent() {
        if (!mRichText || mRichText->IsDisposed) return;

        const size_t avail = mRawData ? mRawData->size() : 0;
        const uint8_t* bytes = (avail > 0) ? mRawData->data() : nullptr;

        mLblInfo->Text = String::Format(
            L"{0}  \u2022  {1:N0} B  \u2022  {2}",
            mTitle,
            mTotalSize,
            mHexMode ? L"Hex + ASCII" : L"Text");

        if (avail == 0 || bytes == nullptr) {
            mRichText->Text = L"(empty file)";
            return;
        }

        if (!mHexMode) {
            const size_t kMaxTextBytes = 512 * 1024;
            const size_t showLen = (std::min<size_t>)(avail, kMaxTextBytes);
            cli::array<Byte>^ managed = gcnew cli::array<Byte>(scast<int>(showLen));
            {
                pin_ptr<Byte> p = &managed[0];
                memcpy(p, bytes, showLen);
            }
            // Replace embedded NULs if user forced Text mode on a binary file
            for (int i = 0; i < managed->Length; ++i) {
                if (managed[i] == 0) managed[i] = (Byte)'.';
            }
            String^ text = System::Text::Encoding::UTF8->GetString(managed);
            if (mTotalSize > showLen) {
                text += String::Format(
                    L"\r\n\r\n--- [Truncated at {0:N0} of {1:N0} bytes \u2014 click Export... to save full file] ---",
                    showLen, mTotalSize);
            }
            mRichText->Text = text;
        } else {
            const size_t kMaxHexBytes = 64 * 1024; // 4096 rows of 16 bytes -> instant render!
            const size_t showLen = (std::min<size_t>)(avail, kMaxHexBytes);
            System::Text::StringBuilder^ sb = gcnew System::Text::StringBuilder(scast<int>(showLen * 5 + 256));
            static const wchar_t* kHex = L"0123456789ABCDEF";

            for (size_t off = 0; off < showLen; off += 16) {
                sb->AppendFormat(L"{0:X8}  ", scast<uint32_t>(off));
                for (size_t i = 0; i < 16; ++i) {
                    if (i == 8) sb->Append(L' ');
                    if (off + i < showLen) {
                        const uint8_t b = bytes[off + i];
                        sb->Append(kHex[b >> 4]);
                        sb->Append(kHex[b & 0x0F]);
                        sb->Append(L' ');
                    } else {
                        sb->Append(L"   ");
                    }
                }
                sb->Append(L" |");
                for (size_t i = 0; i < 16 && (off + i) < showLen; ++i) {
                    const uint8_t b = bytes[off + i];
                    sb->Append((b >= 0x20 && b <= 0x7E) ? scast<wchar_t>(b) : L'.');
                }
                sb->Append(L"|\r\n");
            }

            if (mTotalSize > showLen) {
                sb->AppendFormat(
                    L"\r\n--- [Hex preview capped at {0:N0} of {1:N0} bytes \u2014 click Export... to save full file] ---\r\n",
                    showLen, mTotalSize);
            }
            mRichText->Text = sb->ToString();
        }

        mRichText->SelectionStart = 0;
        mRichText->SelectionLength = 0;
        mRichText->ScrollToCaret();
    }

    int TextPreviewPanel::FindTextNext(String^ query) {
        if (String::IsNullOrEmpty(query) || !mRichText || mRichText->TextLength == 0) {
            return -1;
        }
        int start = (mLastFindPos >= 0 && mLastFindPos < mRichText->TextLength) ? mLastFindPos : 0;
        int idx = mRichText->Find(query, start, RichTextBoxFinds::None);
        if (idx < 0 && start > 0) {
            idx = mRichText->Find(query, 0, RichTextBoxFinds::None);
        }
        if (idx >= 0) {
            mRichText->Select(idx, query->Length);
            mRichText->ScrollToCaret();
            mLastFindPos = idx + query->Length;
        }
        return idx;
    }

    String^ TextPreviewPanel::GetPreviewExcerpt(int maxChars) {
        if (!mRichText || String::IsNullOrEmpty(mRichText->Text)) return String::Empty;
        if (mRichText->Text->Length <= maxChars) return mRichText->Text;
        return mRichText->Text->Substring(0, maxChars);
    }

    void TextPreviewPanel::btnModeText_Click(Object^, EventArgs^) { this->SetHexMode(false); }
    void TextPreviewPanel::btnModeHex_Click(Object^, EventArgs^)  { this->SetHexMode(true); }

    void TextPreviewPanel::btnFindNext_Click(Object^, EventArgs^) {
        this->FindTextNext(mTxtFind ? mTxtFind->Text : String::Empty);
    }

    void TextPreviewPanel::txtFind_KeyDown(Object^, KeyEventArgs^ e) {
        if (e->KeyCode == Keys::Enter) {
            e->SuppressKeyPress = true;
            this->FindTextNext(mTxtFind ? mTxtFind->Text : String::Empty);
        }
    }

    void TextPreviewPanel::btnCopy_Click(Object^, EventArgs^) {
        if (!mRichText || mRichText->TextLength == 0) return;
        try {
            String^ toCopy = (mRichText->SelectionLength > 0) ? mRichText->SelectedText : mRichText->Text;
            if (!String::IsNullOrEmpty(toCopy)) {
                Clipboard::SetText(toCopy);
            }
        } catch (...) {}
    }

    void TextPreviewPanel::btnExport_Click(Object^, EventArgs^) {
        ExportRequested();
    }
}
