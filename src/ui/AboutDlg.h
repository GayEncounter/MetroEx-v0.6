#pragma once

namespace MetroEX {

    using namespace System;
    using namespace System::ComponentModel;
    using namespace System::Collections;
    using namespace System::Windows::Forms;
    using namespace System::Data;
    using namespace System::Drawing;
    using namespace System::Diagnostics;

    /// <summary>
    /// About MetroEX Studio v0.6 dialog with clickable GitHub contributor links,
    /// MetroTools attribution, KarpKarpovich contacts, and Gemini 4 Neon Extra High credit.
    /// </summary>
    public ref class AboutDlg : public System::Windows::Forms::Form
    {
    public:
        AboutDlg(void)
        {
            InitializeComponent();
            this->button1->Tag = L"accent";
            MetroEXControls::MetroTheme::Apply(this);
            this->Text = MetroEXControls::UiStrings::T(L"About MetroEX Studio v0.6", L"О программе MetroEX Studio v0.6");
            this->BuildAboutContent();
        }

    protected:
        ~AboutDlg()
        {
            if (components)
            {
                delete components;
            }
        }

    private:
        System::Windows::Forms::PictureBox^  pictureBox1;
        System::Windows::Forms::Panel^       pnlAboutContent;
        System::Windows::Forms::Button^      button1;
        System::Windows::Forms::ToolTip^     mToolTip;
        System::ComponentModel::Container^   components;

        static int Sc(int px) {
            return MetroEXControls::MetroTheme::S(px);
        }

        static String^ T(String^ en, String^ ru) {
            return MetroEXControls::UiStrings::T(en, ru);
        }

        static void OpenExternalUrl(String^ url) {
            if (String::IsNullOrWhiteSpace(url)) return;
            if (!url->StartsWith(L"https://", StringComparison::OrdinalIgnoreCase) &&
                !url->StartsWith(L"mailto:", StringComparison::OrdinalIgnoreCase)) {
                return;
            }
            try {
                ProcessStartInfo^ psi = gcnew ProcessStartInfo(url);
                psi->UseShellExecute = true;
                Process::Start(psi);
            } catch (...) {
            }
        }

        System::Void OnCreditLinkClicked(System::Object^, LinkLabelLinkClickedEventArgs^ e) {
            if (e && e->Link) {
                OpenExternalUrl(dynamic_cast<String^>(e->Link->LinkData));
            }
        }

        LinkLabel^ CreateCreditLink(String^ name, String^ text, String^ url, System::Drawing::Font^ font) {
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
            ll->LinkClicked += gcnew LinkLabelLinkClickedEventHandler(this, &AboutDlg::OnCreditLinkClicked);
            if (mToolTip != nullptr) {
                mToolTip->SetToolTip(ll, url);
            }
            return ll;
        }

        Label^ CreateInlineLabel(String^ name, String^ text, System::Drawing::Font^ font, Color color) {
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

        // Places an inline row of Label / LinkLabel controls horizontally centered inside [0..rowW]
        int PlaceCenteredInlineRow(Panel^ parent, cli::array<Control^>^ items, int y, int rowW) {
            int totalW = 0;
            int maxH = 0;
            cli::array<int>^ widths = gcnew cli::array<int>(items->Length);
            cli::array<int>^ heights = gcnew cli::array<int>(items->Length);
            for (int i = 0; i < items->Length; ++i) {
                const bool isLink = (dynamic_cast<LinkLabel^>(items[i]) != nullptr);
                System::Drawing::Size sz = TextRenderer::MeasureText(
                    items[i]->Text, items[i]->Font,
                    System::Drawing::Size(1000, 64),
                    TextFormatFlags::SingleLine | TextFormatFlags::NoPrefix | TextFormatFlags::NoPadding);
                widths[i] = sz.Width + (isLink ? 2 : 0);
                heights[i] = sz.Height + 2;
                totalW += widths[i];
                if (heights[i] > maxH) maxH = heights[i];
            }
            int x = (rowW - totalW) / 2;
            if (x < 0) x = 0;
            for (int i = 0; i < items->Length; ++i) {
                items[i]->AutoSize = false;
                items[i]->Size = System::Drawing::Size(widths[i], heights[i]);
                items[i]->Location = Point(x, y + (maxH - heights[i]) / 2);
                parent->Controls->Add(items[i]);
                x += widths[i];
            }
            return maxH;
        }

        void BuildAboutContent() {
            this->SuspendLayout();
            this->pnlAboutContent->SuspendLayout();
            this->pnlAboutContent->Controls->Clear();
            this->pnlAboutContent->BackColor = MetroEXControls::MetroTheme::SurfacePanel;

            const float sc = MetroEXControls::MetroTheme::UiScale;
            System::Drawing::Font^ fTitle = MetroEXControls::MetroTheme::FontDisplay;
            System::Drawing::Font^ fVer   = gcnew System::Drawing::Font(L"Segoe UI", (float)(11.0 * sc), FontStyle::Bold);
            System::Drawing::Font^ fUi    = MetroEXControls::MetroTheme::FontUi;
            System::Drawing::Font^ fBold  = MetroEXControls::MetroTheme::FontUiSemiBold;
            System::Drawing::Font^ fSmall = gcnew System::Drawing::Font(L"Segoe UI", (float)(8.5 * sc), FontStyle::Regular);
            System::Drawing::Font^ fLink  = gcnew System::Drawing::Font(L"Segoe UI", (float)(9.0 * sc), FontStyle::Bold);

            const int pad = Sc(14);
            const int iconSz = System::Math::Max(84, Sc(120));
            const int contentW = System::Math::Max(430, Sc(490));

            int y = Sc(10);

            // 1. METROEX STUDIO v0.6
            Label^ lblBrand = CreateInlineLabel(L"lblAboutBrand", L"METROEX STUDIO ", fTitle, MetroEXControls::MetroTheme::AccentPrimary);
            Label^ lblVer   = CreateInlineLabel(L"lblAboutVersion", L"v0.6", fVer, MetroEXControls::MetroTheme::TextPrimary);
            y += PlaceCenteredInlineRow(this->pnlAboutContent, gcnew cli::array<Control^>{ lblBrand, lblVer }, y, contentW) + Sc(8);

            // 2. Original author: Sergii "iOrange" Kudlai (2019)
            Label^ lblOrigPre = CreateInlineLabel(
                L"lblAboutOrigPre",
                T(L"Created by Sergii \"", L"Автор оригинала: Sergii \""),
                fUi, MetroEXControls::MetroTheme::TextPrimary);
            LinkLabel^ lnkIOrange = CreateCreditLink(
                L"lnkAboutIOrange", L"iOrange", L"https://github.com/iOrange", fLink);
            Label^ lblOrigPost = CreateInlineLabel(
                L"lblAboutOrigPost",
                T(L"\" Kudlai in 2019", L"\" Kudlai (2019)"),
                fUi, MetroEXControls::MetroTheme::TextPrimary);
            y += PlaceCenteredInlineRow(this->pnlAboutContent, gcnew cli::array<Control^>{ lblOrigPre, lnkIOrange, lblOrigPost }, y, contentW) + Sc(6);

            // 3. Contributors header + 4 clickable GitHub names
            Label^ lblContribHdr = gcnew Label();
            lblContribHdr->Name = L"lblAboutContribHdr";
            lblContribHdr->Text = T(L"Contributors:", L"Участники:");
            lblContribHdr->Font = fSmall;
            lblContribHdr->ForeColor = MetroEXControls::MetroTheme::TextSecondary;
            lblContribHdr->BackColor = Color::Transparent;
            lblContribHdr->UseMnemonic = false;
            lblContribHdr->TextAlign = ContentAlignment::MiddleCenter;
            System::Drawing::Size szCH = TextRenderer::MeasureText(lblContribHdr->Text, lblContribHdr->Font);
            lblContribHdr->Location = Point(0, y);
            lblContribHdr->Size = System::Drawing::Size(contentW, szCH.Height + 2);
            this->pnlAboutContent->Controls->Add(lblContribHdr);
            y += lblContribHdr->Height + Sc(3);

            LinkLabel^ lnkAbram  = CreateCreditLink(L"lnkAboutAbram", L"abramcumner", L"https://github.com/abramcumner", fLink);
            Label^     sep1      = CreateInlineLabel(L"lblAboutSep1", L" \u00B7 ", fUi, MetroEXControls::MetroTheme::TextMuted);
            LinkLabel^ lnkSlik   = CreateCreditLink(L"lnkAboutSlik", L"slik", L"https://github.com/slik", fLink);
            Label^     sep2      = CreateInlineLabel(L"lblAboutSep2", L" \u00B7 ", fUi, MetroEXControls::MetroTheme::TextMuted);
            LinkLabel^ lnkSky    = CreateCreditLink(L"lnkAboutSkyLoader", L"SkyLoader", L"https://github.com/SkyLoaderr", fLink);
            Label^     sep3      = CreateInlineLabel(L"lblAboutSep3", L" \u00B7 ", fUi, MetroEXControls::MetroTheme::TextMuted);
            LinkLabel^ lnkShoker = CreateCreditLink(L"lnkAboutShoker", L"shoker", L"https://github.com/ShokerStlk", fLink);
            y += PlaceCenteredInlineRow(this->pnlAboutContent, gcnew cli::array<Control^>{
                lnkAbram, sep1, lnkSlik, sep2, lnkSky, sep3, lnkShoker
            }, y, contentW) + Sc(6);

            // 4. MetroTools attribution with GitHub link
            Label^ lblMtPre = CreateInlineLabel(
                L"lblAboutMetroToolsPre",
                T(L"Some fixes adapted from ", L"Некоторые фиксы взяты из проекта "),
                fSmall, MetroEXControls::MetroTheme::TextSecondary);
            LinkLabel^ lnkMt = CreateCreditLink(
                L"lnkAboutMetroTools", L"tsnest/MetroTools", L"https://github.com/tsnest/MetroTools", fSmall);
            y += PlaceCenteredInlineRow(this->pnlAboutContent, gcnew cli::array<Control^>{ lblMtPre, lnkMt }, y, contentW) + Sc(10);

            // Subtle divider
            Panel^ div = gcnew Panel();
            div->Name = L"pnlAboutDivider";
            div->BackColor = MetroEXControls::MetroTheme::BorderSubtle;
            div->Location = Point(Sc(24), y);
            div->Size = System::Drawing::Size(contentW - Sc(48), 1);
            this->pnlAboutContent->Controls->Add(div);
            y += Sc(10);

            // 5. Enhanced via AI (Gemini 4 Neon Extra High) + Author KarpKarpovich + contacts directly below
            Label^ lblGemini = gcnew Label();
            lblGemini->Name = L"lblAboutGemini";
            lblGemini->Text = T(
                L"Enhanced MetroEX edition (developed with AI \u2014 Gemini 4 Neon Extra High)",
                L"Доработанная версия MetroEX (через ИИ \u2014 Gemini 4 Neon Extra High)");
            lblGemini->Font = fSmall;
            lblGemini->ForeColor = MetroEXControls::MetroTheme::TextSecondary;
            lblGemini->BackColor = Color::Transparent;
            lblGemini->UseMnemonic = false;
            lblGemini->TextAlign = ContentAlignment::MiddleCenter;
            System::Drawing::Size szGem = TextRenderer::MeasureText(
                lblGemini->Text, lblGemini->Font, System::Drawing::Size(contentW - Sc(12), 200),
                TextFormatFlags::WordBreak | TextFormatFlags::NoPrefix);
            lblGemini->Location = Point(Sc(6), y);
            lblGemini->Size = System::Drawing::Size(contentW - Sc(12), szGem.Height + Sc(3));
            this->pnlAboutContent->Controls->Add(lblGemini);
            y += lblGemini->Height + Sc(4);

            Label^ lblAuthorPre = CreateInlineLabel(
                L"lblAboutKarpPre",
                T(L"Maintained & enhanced by: ", L"Автор доработки: "),
                fUi, MetroEXControls::MetroTheme::TextPrimary);
            Label^ lblForkNick = CreateInlineLabel(
                L"lblAboutKarpNick",
                L"KarpKarpovich",
                fBold, MetroEXControls::MetroTheme::AccentHover);
            y += PlaceCenteredInlineRow(this->pnlAboutContent, gcnew cli::array<Control^>{ lblAuthorPre, lblForkNick }, y, contentW) + Sc(3);

            Label^ lblContactPrefix = CreateInlineLabel(
                L"lblAboutContacts",
                T(L"Discord: .karpovich  /  Email: ", L"Discord: .karpovich  /  Почта: "),
                fSmall, MetroEXControls::MetroTheme::TextSecondary);
            LinkLabel^ lnkEmail = CreateCreditLink(
                L"lnkAboutEmail", L"beaverd2222@gmail.com", L"mailto:beaverd2222@gmail.com", fSmall);
            y += PlaceCenteredInlineRow(this->pnlAboutContent, gcnew cli::array<Control^>{ lblContactPrefix, lnkEmail }, y, contentW) + Sc(10);

            const int panelH = System::Math::Max(iconSz, y);
            this->pnlAboutContent->Location = Point(pad + iconSz + pad, pad);
            this->pnlAboutContent->Size = System::Drawing::Size(contentW, panelH);

            this->pictureBox1->SizeMode = PictureBoxSizeMode::Zoom;
            this->pictureBox1->Size = System::Drawing::Size(iconSz, iconSz);
            this->pictureBox1->Location = Point(pad, pad + System::Math::Max(0, (panelH - iconSz) / 2));

            const int btnW = System::Math::Max(Sc(86), TextRenderer::MeasureText(this->button1->Text, this->button1->Font).Width + Sc(32));
            const int btnH = System::Math::Max(26, Sc(28));
            const int totalW = pad + iconSz + pad + contentW + pad;
            const int btnY = pad + panelH + Sc(10);
            this->button1->Size = System::Drawing::Size(btnW, btnH);
            this->button1->Location = Point(totalW - pad - btnW, btnY);

            this->ClientSize = System::Drawing::Size(totalW, btnY + btnH + pad);
            this->pnlAboutContent->ResumeLayout(false);
            this->ResumeLayout(false);
        }

#pragma region Windows Form Designer generated code
        void InitializeComponent(void)
        {
            this->components = (gcnew System::ComponentModel::Container());
            System::ComponentModel::ComponentResourceManager^  resources = (gcnew System::ComponentModel::ComponentResourceManager(AboutDlg::typeid));
            this->pictureBox1 = (gcnew System::Windows::Forms::PictureBox());
            this->pnlAboutContent = (gcnew System::Windows::Forms::Panel());
            this->button1 = (gcnew System::Windows::Forms::Button());
            this->mToolTip = (gcnew System::Windows::Forms::ToolTip(this->components));
            (cli::safe_cast<System::ComponentModel::ISupportInitialize^>(this->pictureBox1))->BeginInit();
            this->SuspendLayout();
            // 
            // pictureBox1
            // 
            this->pictureBox1->Image = (cli::safe_cast<System::Drawing::Image^>(resources->GetObject(L"pictureBox1.Image")));
            this->pictureBox1->Location = System::Drawing::Point(13, 13);
            this->pictureBox1->Name = L"pictureBox1";
            this->pictureBox1->Size = System::Drawing::Size(128, 128);
            this->pictureBox1->TabIndex = 0;
            this->pictureBox1->TabStop = false;
            // 
            // pnlAboutContent
            // 
            this->pnlAboutContent->Location = System::Drawing::Point(148, 13);
            this->pnlAboutContent->Name = L"pnlAboutContent";
            this->pnlAboutContent->Size = System::Drawing::Size(440, 210);
            this->pnlAboutContent->TabIndex = 1;
            // 
            // button1
            // 
            this->button1->Location = System::Drawing::Point(508, 232);
            this->button1->Name = L"button1";
            this->button1->Size = System::Drawing::Size(80, 26);
            this->button1->TabIndex = 2;
            this->button1->Text = L"OK";
            this->button1->UseVisualStyleBackColor = true;
            this->button1->Click += gcnew System::EventHandler(this, &AboutDlg::button1_Click);
            // 
            // mToolTip
            // 
            this->mToolTip->AutoPopDelay = 12000;
            this->mToolTip->InitialDelay = 250;
            this->mToolTip->ReshowDelay = 100;
            this->mToolTip->ShowAlways = true;
            // 
            // AboutDlg
            // 
            this->AutoScaleMode = System::Windows::Forms::AutoScaleMode::None;
            this->ClientSize = System::Drawing::Size(604, 272);
            this->Controls->Add(this->button1);
            this->Controls->Add(this->pnlAboutContent);
            this->Controls->Add(this->pictureBox1);
            this->FormBorderStyle = System::Windows::Forms::FormBorderStyle::FixedSingle;
            this->MaximizeBox = false;
            this->MinimizeBox = false;
            this->Name = L"AboutDlg";
            this->SizeGripStyle = System::Windows::Forms::SizeGripStyle::Hide;
            this->StartPosition = System::Windows::Forms::FormStartPosition::CenterParent;
            this->Text = L"About MetroEX Studio v0.6";
            (cli::safe_cast<System::ComponentModel::ISupportInitialize^>(this->pictureBox1))->EndInit();
            this->ResumeLayout(false);
        }
#pragma endregion

        private: System::Void button1_Click(System::Object^  sender, System::EventArgs^  e) {
            this->Close();
        }
    };
}
