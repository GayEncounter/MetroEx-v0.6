#include "mex_settings.h"

#include "DlgSettings.h"
#include "DlgMotionSelector.h"
#include "UIHelpers.h"

#include <algorithm>
#include <cmath>

namespace MetroEX {
    namespace {
        static inline int SetSc(int px) {
            return (std::max)(1, scast<int>(std::round(px * MetroEXControls::MetroTheme::UiScale)));
        }

        static System::Drawing::Size MeasureCheckSize(Control^ c, int maxTextW) {
            if (!c) return System::Drawing::Size(100, SetSc(20));
            String^ txt = (c->Text != nullptr) ? c->Text->Replace(L"&&", L"&") : String::Empty;
            System::Drawing::Size ts = TextRenderer::MeasureText(
                txt,
                c->Font,
                System::Drawing::Size((std::max)(80, maxTextW), INT_MAX),
                TextFormatFlags::WordBreak | TextFormatFlags::NoPrefix);
            const int boxW = SetSc(30);
            const int minH = (std::max)(18, SetSc(20));
            return System::Drawing::Size(ts.Width + boxW, (std::max)(minH, ts.Height + SetSc(4)));
        }

        static System::Drawing::Size MeasureLabelSize(Label^ lbl) {
            if (!lbl) return System::Drawing::Size(60, SetSc(18));
            String^ txt = (lbl->Text != nullptr) ? lbl->Text->Replace(L"&&", L"&") : String::Empty;
            System::Drawing::Size ts = TextRenderer::MeasureText(
                txt,
                lbl->Font,
                System::Drawing::Size(INT_MAX, SetSc(40)),
                TextFormatFlags::SingleLine | TextFormatFlags::NoPrefix);
            return System::Drawing::Size(ts.Width + SetSc(4), (std::max)(16, ts.Height + SetSc(2)));
        }

        static int MeasureComboWidth(ComboBox^ cmb, int minW) {
            int w = minW;
            if (!cmb) return w;
            for (int i = 0; i < cmb->Items->Count; ++i) {
                Object^ item = cmb->Items[i];
                if (!item) continue;
                String^ s = item->ToString();
                int tw = TextRenderer::MeasureText(
                    s, cmb->Font, System::Drawing::Size(INT_MAX, SetSc(40)),
                    TextFormatFlags::SingleLine | TextFormatFlags::NoPrefix).Width;
                w = (std::max)(w, tw + SetSc(38));
            }
            return w;
        }

        static int MeasureWrappedLabelHeight(String^ txt, System::Drawing::Font^ font, int maxW) {
            if (String::IsNullOrEmpty(txt) || !font) return SetSc(18);
            String^ clean = txt->Replace(L"&&", L"&");
            System::Drawing::Size ts = TextRenderer::MeasureText(
                clean,
                font,
                System::Drawing::Size((std::max)(120, maxW), INT_MAX),
                TextFormatFlags::WordBreak | TextFormatFlags::NoPrefix);
            return (std::max)(SetSc(18), ts.Height + SetSc(4));
        }

        static const int kNormalStrengthSteps[] = { 50, 75, 100, 125, 150, 200 };

        static int AttachmentsModeToComboIdx(FolderAttachmentsMode m) {
            switch (m) {
                case FolderAttachmentsMode::ViewportOrDefault: return 1;
                case FolderAttachmentsMode::CanonicalDefault:  return 2;
                case FolderAttachmentsMode::AllCompatible:     return 3;
                case FolderAttachmentsMode::Off:
                default:                                       return 0;
            }
        }

        static FolderAttachmentsMode ComboIdxToAttachmentsMode(int idx) {
            switch (idx) {
                case 1:  return FolderAttachmentsMode::ViewportOrDefault;
                case 2:  return FolderAttachmentsMode::CanonicalDefault;
                case 3:  return FolderAttachmentsMode::AllCompatible;
                default: return FolderAttachmentsMode::Off;
            }
        }

        struct SoundPresetDef {
            int  sampleRateIdx; // 0=Original, 1=48k, 2=44.1k, 3=22.05k
            int  channelIdx;    // 0=Original, 1=Mono, 2=Stereo
            int  bitDepthIdx;   // 0=16b, 1=24b, 2=32f
            int  normalizeIdx;  // 0=Off, 1=-1dB, 2=-3dB, 3=-6dB
            bool removeDc;
            bool trimSilence;
        };

        static const SoundPresetDef kSoundPresets[5] = {
            { 0, 0, 0, 0, false, false }, // 0: Original (game native)
            { 1, 1, 0, 2, true,  false }, // 1: Unreal / Unity — 3D SFX (48 kHz, Mono, 16-bit, -3 dB, DC)
            { 1, 0, 0, 1, true,  false }, // 2: Blender / Video / Voice (48 kHz, Orig ch, 16-bit, -1 dB, DC)
            { 2, 1, 0, 2, true,  false }, // 3: Source Engine — 3D SFX (44.1 kHz, Mono, 16-bit, -3 dB, DC)
            { 1, 0, 2, 0, false, false }  // 4: DAW / Mastering (48 kHz, Orig ch, 32-bit Float)
        };
    }

    void DlgSettings::UpdateTexBumpUiState() {
        const int modeIdx = (this->cmbTexBumpMode->SelectedIndex >= 0) ? this->cmbTexBumpMode->SelectedIndex : 0;
        const int convIdx = (this->cmbTexNormalConvention->SelectedIndex >= 0) ? this->cmbTexNormalConvention->SelectedIndex : 0;
        const int roughIdx = (this->cmbTexRoughnessFormula->SelectedIndex >= 0) ? this->cmbTexRoughnessFormula->SelectedIndex : 0;

        const bool isRaw = (modeIdx == 3);
        const bool hasPbr = (modeIdx == 0 || modeIdx == 2);

        this->cmbTexNormalConvention->Enabled = !isRaw;
        this->cmbTexNormalStrength->Enabled = !isRaw;
        this->chkTexPbrRoughness->Enabled = hasPbr;
        this->chkTexPbrSpecular->Enabled = hasPbr;
        this->chkTexPbrHeight->Enabled = hasPbr;
        this->cmbTexRoughnessFormula->Enabled = hasPbr && this->chkTexPbrRoughness->Checked;

        auto T = gcnew System::Func<String^, String^, String^>(&MetroEXControls::UiStrings::T);
        if (isRaw) {
            this->lblTexBumpInfo->Text = T(
                L"Raw 4A _bump (R=scurve, G=gloss, B=0, A=height) exported untouched for 4A SDK / Metro modding.",
                L"Исходный 4A _bump (R=scurve, G=gloss, B=0, A=height) выгружается без изменений — для 4A SDK и моддинга Metro.");
        } else {
            String^ normNote = (convIdx == 0)
                ? T(L"OpenGL (+Y up): green points UP — native for Blender, Maya, Unity & Godot.",
                    L"OpenGL (+Y вверх): зелёный канал направлен вверх — стандарт для Blender, Maya, Unity и Godot.")
                : T(L"DirectX (-Y down): green points DOWN — native for Unreal Engine, 3ds Max, Substance & 4A Engine.",
                    L"DirectX (-Y вниз): зелёный канал направлен вниз — стандарт для Unreal Engine, 3ds Max, Substance и 4A Engine.");
            String^ extraNote = String::Empty;
            if (hasPbr && this->chkTexPbrRoughness->Checked) {
                extraNote = (roughIdx == 0)
                    ? T(L"\nRoughness (PBR R+G): damps matte concrete (low G) so surfaces stay realistic even without wiring _specular.",
                        L"\nRoughness (PBR R+G): учитывает маску блика G — матовый бетон остаётся матовым даже без слота _specular.")
                    : T(L"\nRoughness (Strict 1-R): lossless inversion of R (scurve) ignoring G — wire _specular (G) in your shader.",
                        L"\nRoughness (Строгая 1-R): чистая обратимая инверсия R (scurve) без учёта G — подключайте _specular (G) в шейдере.");
            } else if (modeIdx == 1) {
                extraNote = T(L"\nNormal Map only (_normal) using *_bump.bin bump_height; PBR maps & raw _bump skipped.",
                              L"\nВыгружается только карта нормалей (_normal) с учётом bump_height из *_bump.bin; PBR-карты и сырой _bump не пишутся.");
            }
            if (modeIdx == 2) {
                extraNote = extraNote + T(L" Raw 4A _bump is also saved alongside.", L" Исходный 4A _bump также сохраняется рядом.");
            }
            this->lblTexBumpInfo->Text = normNote + extraNote;
        }
        this->lblTexBumpInfo->Invalidate();
    }

    void DlgSettings::UpdateMdlStage2UiState() {
        const int scaleIdx = (this->cmbMdlScaleMode->SelectedIndex >= 0) ? this->cmbMdlScaleMode->SelectedIndex : 0;
        auto T = gcnew System::Func<String^, String^, String^>(&MetroEXControls::UiStrings::T);
        if (scaleIdx == 1) {
            this->lblMdlScaleInfo->Text = T(
                L"x100 Centimeters (FBX 7.4, Unit=cm): 1.80 m human -> 180.0 cm native in Unreal Engine, Maya & 3ds Max.",
                L"×100 Сантиметры (FBX 7.4, Unit=cm): человек 1.80 м -> ровно 180.0 см в Unreal Engine, Maya и 3ds Max.");
        } else if (scaleIdx == 2) {
            this->lblMdlScaleInfo->Text = T(
                L"x10 Legacy (FBX 7.4, Unit=cm): classic MetroEX scale (0.1x real size) for old scenes & scripts.",
                L"×10 Legacy (FBX 7.4, Unit=cm): старый масштаб MetroEX (в 10 раз меньше нормы) для совместимости со старыми сценами.");
        } else {
            this->lblMdlScaleInfo->Text = T(
                L"1:1 Meters (FBX 7.4, Unit=m): 1.80 m human -> 1.80 m in Blender/Unity/Godot; Unreal auto-converts to 180 cm.",
                L"1:1 Метры (FBX 7.4, Unit=m): человек 1.80 м -> ровно 1.80 м в Blender/Unity/Godot; Unreal пересчитает в 180 см.");
        }
        this->lblMdlScaleInfo->Invalidate();
    }

    void DlgSettings::UpdateAnimTabUiState() {
        auto T = gcnew System::Func<String^, String^, String^>(&MetroEXControls::UiStrings::T);
        const auto& profs = MEXSettings::Get().extraction.skeletonMotionProfiles;
        if (profs.empty()) {
            this->lblSkelProfilesSummary->Text = T(
                L"Saved skeleton profiles: 0 (arrays > 150 clips prompt selector; <= 150 export all)",
                L"Сохранённых профилей скелетов: 0 (при > 150 клипов откроется выбор; <= 150 — все)");
        } else {
            System::Text::StringBuilder^ sb = gcnew System::Text::StringBuilder();
            sb->Append(T(L"Saved skeleton profiles: ", L"Настроено профилей скелетов: "));
            sb->Append(scast<int>(profs.size()).ToString());
            sb->Append(L" (");
            const size_t showN = (std::min)(profs.size(), scast<size_t>(3));
            for (size_t i = 0; i < showN; ++i) {
                if (i > 0) sb->Append(L", ");
                const CharString& sp = profs[i].skeletonPath;
                const size_t sl = sp.find_last_of('\\');
                sb->Append(ToNetString((sl != CharString::npos) ? sp.substr(sl + 1) : sp));
            }
            if (profs.size() > showN) sb->Append(L", ...");
            sb->Append(L")");
            this->lblSkelProfilesSummary->Text = sb->ToString();
        }
        this->UpdateDependentControlStates();
    }

    void DlgSettings::UpdateDependentControlStates() {
        auto T = gcnew System::Func<String^, String^, String^>(&MetroEXControls::UiStrings::T);

        const bool isFbx = this->radioMdlAsFBX->Checked;
        const bool isObj = !isFbx;
        const bool saveAnims = this->chkMdlExportAnims->Checked;
        const bool animsActive = isFbx && saveAnims;
        const bool isSepAnim = (this->cmbAnimPackaging->SelectedIndex > 0);
        const bool saveTex = this->chkMdlSaveWithTextures->Checked;
        const bool mipSelectedOnly = (this->cmbTexMipMode->SelectedIndex == 1);
        const bool mcpOn = this->chkMcpEnabled->Checked;

        // Textures mipmap fallback applies strictly to "Selected mipmap only"
        this->chkTexExportFallbackLower->Enabled = mipSelectedOnly;

        // Models OBJ vs FBX & Textures gating
        this->chkMdlExportAnims->Enabled = isFbx;
        this->btnJumpAnimSettings->Enabled = animsActive;
        this->chkMdlExportLocators->Enabled = isFbx;
        this->chkMdlExportUv1AndVao->Enabled = isFbx;
        this->chkMdlBakePoseToObj->Enabled = isObj;
        this->chkMdlSaveSurfaceTextures->Enabled = saveTex;

        // Folder & archive-path animation deduplication applies only when FBX + Animations + Separate files
        this->chkFolderDedupSkelAnims->Enabled = animsActive && isSepAnim;

        // Tab 2: Selection & Packaging gating + dynamic explanation
        this->lblAnimPolicy->Enabled = animsActive;
        this->cmbAnimPolicy->Enabled = animsActive;
        this->lblAnimPackaging->Enabled = animsActive;
        this->cmbAnimPackaging->Enabled = animsActive;
        this->lblAnimContentFilter->Enabled = animsActive;
        this->cmbAnimContentFilter->Enabled = animsActive;

        // HUD Delta Auto-Base is bypassed by the evaluator when Partition == AllRaw (index 1)
        const bool isAllRawPart = (this->cmbAnimPartition->SelectedIndex == 1);
        this->chkAnimHudDelta->Enabled = !isAllRawPart;

        if (!isFbx) {
            this->lblAnimSelHint->Text = T(
                L"Disabled for model export: OBJ format is selected on the Export tab (animations require FBX).",
                L"Неактивно для экспорта моделей: на 1-й вкладке выбран OBJ (анимации поддерживаются только в FBX).");
        } else if (!saveAnims) {
            this->lblAnimSelHint->Text = T(
                L"Disabled for model export: 'Export animations' is unchecked on the Export tab.",
                L"Неактивно для экспорта моделей: на 1-й вкладке снята галочка «Экспортировать анимации».");
        } else {
            this->lblAnimSelHint->Text = T(
                L"Applied to FBX model and folder exports. Separate 'Export Anims...' uses the layers below directly.",
                L"Применяется при экспорте моделей FBX и папок. Отдельный «Экспорт аним...» использует слои ниже.");
        }

        if (this->chkAnimInheritVp->Checked) {
            this->lblAnimInheritHint->Text = T(
                L"For the currently open model, active 3D viewport layers override the defaults below (used for folders & unopened models).",
                L"Для открытой модели слои ниже перекрываются активными настройками 3D-вьюпорта; значения ниже действуют для папок и других моделей.");
        } else {
            this->lblAnimInheritHint->Text = T(
                L"The defaults below apply to all exports, including the model currently open in the 3D viewport.",
                L"Значения ниже применяются ко всем экспортам, включая модель, открытую сейчас в 3D-вьюпорте.");
        }

        // Tab 3: Sound / WAV DSP gating & live summaries
        this->UpdateSoundTabUiState();

        // Tab 4: MCP server gating
        this->chkMcpAutoStart->Enabled = mcpOn;
        this->lblMcpPort->Enabled = mcpOn;
        this->txtMcpPort->Enabled = mcpOn;
        this->lblMcpEndpointHint->Enabled = mcpOn;

        this->tabPageExport->Invalidate(true);
        this->tabPageAnims->Invalidate(true);
        this->tabPageSound->Invalidate(true);
        this->tabPageMcp->Invalidate(true);
    }

    void DlgSettings::SyncSoundPresetComboFromControls() {
        const int sr = (this->cmbSndSampleRate->SelectedIndex >= 0) ? this->cmbSndSampleRate->SelectedIndex : 0;
        const int ch = (this->cmbSndChannels->SelectedIndex >= 0) ? this->cmbSndChannels->SelectedIndex : 0;
        const int bd = (this->cmbSndBitDepth->SelectedIndex >= 0) ? this->cmbSndBitDepth->SelectedIndex : 0;
        const int nm = (this->cmbSndNormalize->SelectedIndex >= 0) ? this->cmbSndNormalize->SelectedIndex : 0;
        const bool dc = this->chkSndRemoveDc->Checked;
        const bool tr = this->chkSndTrimSilence->Checked;

        int matched = 5; // Custom
        for (int i = 0; i < 5; ++i) {
            const SoundPresetDef& p = kSoundPresets[i];
            if (p.sampleRateIdx == sr && p.channelIdx == ch && p.bitDepthIdx == bd &&
                p.normalizeIdx == nm && p.removeDc == dc && p.trimSilence == tr) {
                matched = i;
                break;
            }
        }
        const bool prevSup = mSuppressTexMipEvents;
        mSuppressTexMipEvents = true;
        if (this->cmbSndPreset->Items->Count > matched) {
            this->cmbSndPreset->SelectedIndex = matched;
        }
        mSuppressTexMipEvents = prevSup;
    }

    void DlgSettings::UpdateSoundTabUiState() {
        auto T = gcnew System::Func<String^, String^, String^>(&MetroEXControls::UiStrings::T);
        const bool isWav = this->radioSndAsWAV->Checked;

        this->btnJumpSoundSettings->Enabled = isWav;
        this->lblSndPreset->Enabled = isWav;
        this->cmbSndPreset->Enabled = isWav;
        this->lblSndSampleRate->Enabled = isWav;
        this->cmbSndSampleRate->Enabled = isWav;
        this->lblSndChannels->Enabled = isWav;
        this->cmbSndChannels->Enabled = isWav;
        this->lblSndBitDepth->Enabled = isWav;
        this->cmbSndBitDepth->Enabled = isWav;
        this->lblSndNormalize->Enabled = isWav;
        this->cmbSndNormalize->Enabled = isWav;
        this->chkSndRemoveDc->Enabled = isWav;
        this->chkSndTrimSilence->Enabled = isWav;

        if (!isWav) {
            this->lblSndSummary->Text = T(
                L"OGG: lossless direct copy from .vba (no re-encoding; switch to WAV for DSP/resampling).",
                L"OGG: прямая выгрузка из .vba без перекодирования (для ресэмплинга/моно выберите WAV).");
            this->lblSndInfo->Text = T(
                L"Disabled: OGG format is selected on the Export tab (raw .vba Vorbis stream exported untouched). Switch Sounds format to WAV to enable resampling, mono downmix, bit depth, and normalization.",
                L"Неактивно: на 1-й вкладке выбран OGG (сырой поток Vorbis из .vba сохраняется без изменений). Выберите «Экспорт в WAV», чтобы включить ресэмплинг, моно, разрядность и нормализацию.");
        } else {
            const int sr = (this->cmbSndSampleRate->SelectedIndex >= 0) ? this->cmbSndSampleRate->SelectedIndex : 0;
            const int ch = (this->cmbSndChannels->SelectedIndex >= 0) ? this->cmbSndChannels->SelectedIndex : 0;
            const int bd = (this->cmbSndBitDepth->SelectedIndex >= 0) ? this->cmbSndBitDepth->SelectedIndex : 0;
            const int nm = (this->cmbSndNormalize->SelectedIndex >= 0) ? this->cmbSndNormalize->SelectedIndex : 0;

            String^ srStr = (sr == 1) ? L"48 kHz" : ((sr == 2) ? L"44.1 kHz" : ((sr == 3) ? L"22.05 kHz" : T(L"Orig Hz", L"Исх. Hz")));
            String^ chStr = (ch == 1) ? T(L"Mono", L"Моно") : ((ch == 2) ? T(L"Stereo", L"Стерео") : T(L"Orig ch", L"Исх. кан."));
            String^ bdStr = (bd == 1) ? L"24-bit" : ((bd == 2) ? L"32-bit Float" : L"16-bit PCM");
            String^ nmStr = (nm == 1) ? L"-1 dB" : ((nm == 2) ? L"-3 dB" : ((nm == 3) ? L"-6 dB" : String::Empty));

            System::Text::StringBuilder^ sb = gcnew System::Text::StringBuilder();
            sb->Append(L"WAV: ");
            sb->Append(srStr);
            sb->Append(L" · ");
            sb->Append(chStr);
            sb->Append(L" · ");
            sb->Append(bdStr);
            if (!String::IsNullOrEmpty(nmStr)) { sb->Append(L" · "); sb->Append(nmStr); }
            if (this->chkSndRemoveDc->Checked) { sb->Append(L" · DC"); }
            if (this->chkSndTrimSilence->Checked) { sb->Append(L" · Trim"); }
            this->lblSndSummary->Text = sb->ToString();

            String^ note = T(
                L"Float32 studio DSP pipeline: applies to standalone sound export, folders, search results, and FaceFX companion voice WAVs.",
                L"Студийный Float32 DSP-пайплайн: применяется к одиночным звукам, папкам, экспорту поиска и озвучке FaceFX.");
            if (this->chkSndTrimSilence->Checked) {
                note = note + T(
                    L"\nNote: Trim silence is automatically skipped for FaceFX voice lines so lip-sync timing at 0.00s never shifts.",
                    L"\nВажно: для сопутствующей озвучки FaceFX обрезка тишины автоматически отключается, чтобы не сдвигать синхронизацию губ.");
            }
            this->lblSndInfo->Text = note;
        }
        this->lblSndSummary->Invalidate();
        this->lblSndInfo->Invalidate();
    }

    void DlgSettings::LayoutForUiScale() {
        this->SuspendLayout();
        this->tabControl1->SuspendLayout();
        this->tabPageExport->SuspendLayout();
        this->tabPageAnims->SuspendLayout();
        this->tabPageSound->SuspendLayout();
        this->tabPageMcp->SuspendLayout();
        this->groupBox1->SuspendLayout();
        this->groupBox2->SuspendLayout();
        this->groupBox3->SuspendLayout();
        this->grpFolderAndGeneral->SuspendLayout();
        this->grpAnimSelection->SuspendLayout();
        this->grpAnimLayers->SuspendLayout();
        this->grpAnimFaceFX->SuspendLayout();
        this->grpSndFormat->SuspendLayout();
        this->grpSndDsp->SuspendLayout();
        this->grpUiAppearance->SuspendLayout();
        this->grpExplorerBehavior->SuspendLayout();
        this->grpMcpServer->SuspendLayout();

        const int padOuter = SetSc(12);
        const int padInX   = SetSc(14);
        const int rowGap   = SetSc(5);
        const int grpGap   = SetSc(10);
        const int grpTopY  = (std::max)(22, SetSc(24));
        const int grpBotP  = SetSc(12);
        const int colGap   = SetSc(12);
        const int texComboH = (std::max)(23, SetSc(25));

        this->tabPageExport->AutoScroll = true;
        this->tabPageAnims->AutoScroll = true;
        this->tabPageSound->AutoScroll = true;
        this->tabPageMcp->AutoScroll = true;
        MetroEXControls::DarkTitleBar::ApplyDarkExplorerTheme(this->tabPageExport);
        MetroEXControls::DarkTitleBar::ApplyDarkExplorerTheme(this->tabPageAnims);
        MetroEXControls::DarkTitleBar::ApplyDarkExplorerTheme(this->tabPageSound);
        MetroEXControls::DarkTitleBar::ApplyDarkExplorerTheme(this->tabPageMcp);

        // =================================================================
        // Measure & compute clean two-column Export tab geometry
        // =================================================================
        cli::array<Control^>^ texLeft = gcnew cli::array<Control^>{
            this->radioTexAsDDS, this->radioTexAsLegacyDDS, this->radioTexAsTGA, this->radioTexAsPNG
        };
        cli::array<Control^>^ mdlLeft = gcnew cli::array<Control^>{
            this->radioMdlAsOBJ, this->radioMdlAsFBX, this->chkMdlExportAnims
        };
        cli::array<Control^>^ mdlRight = gcnew cli::array<Control^>{
            this->chkMdlSaveWithTextures, this->chkMdlSaveSurfaceTextures, this->chkMdlExcludeCollision, this->chkMdlExportLods
        };
        cli::array<Control^>^ mdlStage2Left = gcnew cli::array<Control^>{
            this->chkMdlRelativeTexPaths, this->chkMdlExportLocators
        };
        cli::array<Control^>^ mdlStage2Right = gcnew cli::array<Control^>{
            this->chkMdlExportUv1AndVao, this->chkMdlBakePoseToObj
        };

        int maxCol1W = SetSc(180);
        int maxCol2W = SetSc(210);
        for each (Control^ c in texLeft)       { maxCol1W = (std::max)(maxCol1W, MeasureCheckSize(c, 800).Width); }
        for each (Control^ c in mdlLeft)       { maxCol1W = (std::max)(maxCol1W, MeasureCheckSize(c, 800).Width); }
        for each (Control^ c in mdlStage2Left) { maxCol1W = (std::max)(maxCol1W, MeasureCheckSize(c, 800).Width); }
        for each (Control^ c in mdlRight)      { maxCol2W = (std::max)(maxCol2W, MeasureCheckSize(c, 800).Width); }
        for each (Control^ c in mdlStage2Right){ maxCol2W = (std::max)(maxCol2W, MeasureCheckSize(c, 800).Width); }
        maxCol2W = (std::max)(maxCol2W, MeasureComboWidth(this->cmbTexMipMode, SetSc(210)));
        maxCol2W = (std::max)(maxCol2W, MeasureCheckSize(this->chkTexExportFallbackLower, SetSc(280)).Width);

        const int divX  = padInX + maxCol1W + colGap;
        const int col2X = divX + colGap;
        int reqExportGrpW = col2X + maxCol2W + padInX;

        // Measure Stage 2 Models Scale & Folder/General combo rows
        System::Drawing::Size szMdlScaleLbl = MeasureLabelSize(this->lblMdlScaleMode);
        const int mdlScaleComboW = MeasureComboWidth(this->cmbMdlScaleMode, SetSc(240));
        reqExportGrpW = (std::max)(reqExportGrpW, padInX + szMdlScaleLbl.Width + SetSc(10) + mdlScaleComboW + padInX);

        System::Drawing::Size szMdlAttLbl = MeasureLabelSize(this->lblMdlFolderAttachments);
        System::Drawing::Size szThrLbl    = MeasureLabelSize(this->lblExportThreads);
        const int maxFolderLblW = (std::max)(szMdlAttLbl.Width, szThrLbl.Width);
        const int mdlAttComboW = MeasureComboWidth(this->cmbMdlFolderAttachments, SetSc(220));
        const int thrComboW    = MeasureComboWidth(this->cmbExportThreads, SetSc(220));
        reqExportGrpW = (std::max)(reqExportGrpW, padInX + maxFolderLblW + SetSc(10) + (std::max)(mdlAttComboW, thrComboW) + padInX);

        // Measure 4A _bump conversion sub-section inside groupBox1
        System::Drawing::Size szBumpSecLbl   = MeasureLabelSize(this->lblTexBumpSectionTitle);
        System::Drawing::Size szHowItWorks   = MeasureLabelSize(this->lblTexBumpHowItWorks);
        const int helpBtnSz = (std::max)(20, SetSc(22));
        System::Drawing::Size szBumpModeLbl  = MeasureLabelSize(this->lblTexBumpMode);
        System::Drawing::Size szNormConvLbl  = MeasureLabelSize(this->lblTexNormalConv);
        System::Drawing::Size szNormStrLbl   = MeasureLabelSize(this->lblTexNormalStrength);
        System::Drawing::Size szRoughModeLbl = MeasureLabelSize(this->lblTexRoughnessMode);
        System::Drawing::Size szPbrMapsLbl   = MeasureLabelSize(this->lblTexPbrMaps);
        const int maxBumpLblW = (std::max)({
            szBumpModeLbl.Width, szNormConvLbl.Width, szRoughModeLbl.Width, szPbrMapsLbl.Width
        });
        const int bumpComboW    = MeasureComboWidth(this->cmbTexBumpMode, SetSc(220));
        const int normConvW     = MeasureComboWidth(this->cmbTexNormalConvention, SetSc(200));
        const int normStrW      = MeasureComboWidth(this->cmbTexNormalStrength, SetSc(96));
        const int roughComboW   = MeasureComboWidth(this->cmbTexRoughnessFormula, SetSc(220));
        System::Drawing::Size szChkRough = MeasureCheckSize(this->chkTexPbrRoughness, 300);
        System::Drawing::Size szChkSpec  = MeasureCheckSize(this->chkTexPbrSpecular, 300);
        System::Drawing::Size szChkHgt   = MeasureCheckSize(this->chkTexPbrHeight, 300);

        const int bumpComboStartX = padInX + maxBumpLblW + SetSc(10);
        reqExportGrpW = (std::max)(reqExportGrpW, padInX + szBumpSecLbl.Width + SetSc(14) + szHowItWorks.Width + SetSc(6) + helpBtnSz + padInX);
        reqExportGrpW = (std::max)(reqExportGrpW, bumpComboStartX + bumpComboW + padInX);
        reqExportGrpW = (std::max)(reqExportGrpW, bumpComboStartX + normConvW + SetSc(10) + szNormStrLbl.Width + SetSc(6) + normStrW + padInX);
        reqExportGrpW = (std::max)(reqExportGrpW, bumpComboStartX + roughComboW + padInX);
        reqExportGrpW = (std::max)(reqExportGrpW, bumpComboStartX + szChkRough.Width + SetSc(10) + szChkSpec.Width + SetSc(10) + szChkHgt.Width + padInX);

        // Measure Studio & MCP tab required widths so labels NEVER collide with TextBox/ComboBox!
        System::Drawing::Size szPortLbl  = MeasureLabelSize(this->lblMcpPort);
        System::Drawing::Size szLangLbl  = MeasureLabelSize(this->lblUiLanguage);
        System::Drawing::Size szScaleLbl = MeasureLabelSize(this->lblUiScale);
        System::Drawing::Size szHintLbl  = MeasureLabelSize(this->lblMcpEndpointHint);
        const int maxAppLblW = (std::max)(szLangLbl.Width, szScaleLbl.Width);
        const int portBoxW   = (std::max)(SetSc(96), TextRenderer::MeasureText(L"655350", this->txtMcpPort->Font).Width + SetSc(22));
        const int langBoxW   = MeasureComboWidth(this->cmbUiLanguage, SetSc(148));
        const int scaleBoxW  = (std::max)(langBoxW, TextRenderer::MeasureText(L"150%   ", this->cmbUiScale->Font).Width + SetSc(36));

        int reqMcpGrpW = (std::max)(
            padInX + szPortLbl.Width + SetSc(12) + portBoxW + padInX,
            padInX + szHintLbl.Width + padInX);
        reqMcpGrpW = (std::max)(reqMcpGrpW, padInX + maxAppLblW + SetSc(12) + scaleBoxW + padInX);

        cli::array<CheckBox^>^ studioChecks = gcnew cli::array<CheckBox^>{
            this->chkMcpEnabled, this->chkMcpAutoStart,
            this->chkDeepCollapseTree, this->chkAutoSwitchObjectsToTextures,
            this->chkLogUserActions, this->chkWriteSessionLog,
            this->chkUseMetroArchiveIcons, this->chkUseNixieTelemetry
        };
        for each (CheckBox^ chk in studioChecks) {
            if (!chk) continue;
            reqMcpGrpW = (std::max)(reqMcpGrpW, padInX + MeasureCheckSize(chk, SetSc(640)).Width + padInX);
        }

        // Measure Animations & FaceFX tab required widths
        System::Drawing::Size szAnimPolLbl  = MeasureLabelSize(this->lblAnimPolicy);
        System::Drawing::Size szAnimPkgLbl  = MeasureLabelSize(this->lblAnimPackaging);
        System::Drawing::Size szAnimFiltLbl = MeasureLabelSize(this->lblAnimContentFilter);
        System::Drawing::Size szAnimRmLbl   = MeasureLabelSize(this->lblAnimRootMotion);
        System::Drawing::Size szAnimPartLbl = MeasureLabelSize(this->lblAnimPartition);
        System::Drawing::Size szFxFpsLbl    = MeasureLabelSize(this->lblFaceFxFps);
        const int maxAnimLblW = (std::max)({
            szAnimPolLbl.Width, szAnimPkgLbl.Width, szAnimFiltLbl.Width, szAnimRmLbl.Width, szAnimPartLbl.Width, szFxFpsLbl.Width
        });
        int reqAnimGrpW = SetSc(478);
        reqAnimGrpW = (std::max)(reqAnimGrpW, padInX + maxAnimLblW + SetSc(10) + MeasureComboWidth(this->cmbAnimPolicy, SetSc(260)) + padInX);
        reqAnimGrpW = (std::max)(reqAnimGrpW, padInX + maxAnimLblW + SetSc(10) + MeasureComboWidth(this->cmbAnimPackaging, SetSc(260)) + padInX);
        reqAnimGrpW = (std::max)(reqAnimGrpW, padInX + maxAnimLblW + SetSc(10) + MeasureComboWidth(this->cmbAnimContentFilter, SetSc(260)) + padInX);
        reqAnimGrpW = (std::max)(reqAnimGrpW, padInX + maxAnimLblW + SetSc(10) + MeasureComboWidth(this->cmbAnimRootMotion, SetSc(260)) + padInX);
        reqAnimGrpW = (std::max)(reqAnimGrpW, padInX + maxAnimLblW + SetSc(10) + MeasureComboWidth(this->cmbAnimPartition, SetSc(240)) + padInX);
        reqAnimGrpW = (std::max)(reqAnimGrpW, padInX + maxAnimLblW + SetSc(10) + MeasureComboWidth(this->cmbFaceFxFps, SetSc(240)) + padInX);

        // Measure Sound / Audio tab required widths
        System::Drawing::Size szSndPreLbl  = MeasureLabelSize(this->lblSndPreset);
        System::Drawing::Size szSndSrLbl   = MeasureLabelSize(this->lblSndSampleRate);
        System::Drawing::Size szSndChLbl   = MeasureLabelSize(this->lblSndChannels);
        System::Drawing::Size szSndBdLbl   = MeasureLabelSize(this->lblSndBitDepth);
        System::Drawing::Size szSndNmLbl   = MeasureLabelSize(this->lblSndNormalize);
        System::Drawing::Size szSndHdrLbl  = MeasureLabelSize(this->lblSndHeaderHint);
        System::Drawing::Size szSndHowLbl  = MeasureLabelSize(this->lblSndHowItWorks);
        const int maxSndLblW = (std::max)({
            szSndPreLbl.Width, szSndSrLbl.Width, szSndChLbl.Width, szSndBdLbl.Width, szSndNmLbl.Width
        });
        int reqSndGrpW = SetSc(478);
        reqSndGrpW = (std::max)(reqSndGrpW, padInX + szSndHdrLbl.Width + SetSc(14) + szSndHowLbl.Width + SetSc(6) + helpBtnSz + padInX);
        reqSndGrpW = (std::max)(reqSndGrpW, padInX + maxSndLblW + SetSc(10) + MeasureComboWidth(this->cmbSndPreset, SetSc(260)) + padInX);
        reqSndGrpW = (std::max)(reqSndGrpW, padInX + maxSndLblW + SetSc(10) + MeasureComboWidth(this->cmbSndSampleRate, SetSc(260)) + padInX);
        reqSndGrpW = (std::max)(reqSndGrpW, padInX + maxSndLblW + SetSc(10) + MeasureComboWidth(this->cmbSndChannels, SetSc(260)) + padInX);
        reqSndGrpW = (std::max)(reqSndGrpW, padInX + maxSndLblW + SetSc(10) + MeasureComboWidth(this->cmbSndBitDepth, SetSc(260)) + padInX);
        reqSndGrpW = (std::max)(reqSndGrpW, padInX + maxSndLblW + SetSc(10) + MeasureComboWidth(this->cmbSndNormalize, SetSc(260)) + padInX);

        // Clamp max dialog width cleanly to active screen working area
        System::Drawing::Rectangle workArea(0, 0, 1920, 1040);
        try {
            System::Windows::Forms::Screen^ scr = System::Windows::Forms::Screen::FromControl(this);
            if (scr != nullptr) workArea = scr->WorkingArea;
        } catch (...) {
        }
        const int maxClientW = (std::max)(520, workArea.Width - 120);
        const int maxClientH = (std::max)(480, workArea.Height - 90);
        const int grpW = (std::min)(maxClientW - padOuter * 2 - 14, (std::max)({ SetSc(478), reqExportGrpW, reqMcpGrpW, reqAnimGrpW, reqSndGrpW }));
        const int innerMaxW = (std::max)(180, grpW - padInX * 2);

        // --- Layout Tab 1: Export Options ---
        int ey = padOuter;

        // groupBox1: Textures
        int yL = grpTopY;
        for each (Control^ c in texLeft) {
            System::Drawing::Size sz = MeasureCheckSize(c, maxCol1W);
            c->AutoSize = false;
            c->Location = Point(padInX, yL);
            c->Size = System::Drawing::Size((std::min)(maxCol1W + SetSc(4), sz.Width + SetSc(4)), sz.Height);
            yL += sz.Height + rowGap;
        }
        int yR = grpTopY;
        const int col2AvailW = (std::max)(140, grpW - col2X - padInX);
        {
            System::Drawing::Size szMipLbl = MeasureLabelSize(this->lblTexMipMode);
            this->lblTexMipMode->AutoSize = true;
            this->lblTexMipMode->Location = Point(col2X, yR);
            yR += szMipLbl.Height + SetSc(3);

            this->cmbTexMipMode->Location = Point(col2X, yR);
            this->cmbTexMipMode->Size = System::Drawing::Size(col2AvailW, texComboH);
            yR += (std::max)(texComboH, this->cmbTexMipMode->Height) + SetSc(6);

            System::Drawing::Size szFb = MeasureCheckSize(this->chkTexExportFallbackLower, col2AvailW);
            this->chkTexExportFallbackLower->AutoSize = false;
            this->chkTexExportFallbackLower->Location = Point(col2X, yR);
            this->chkTexExportFallbackLower->Size = System::Drawing::Size(col2AvailW, szFb.Height);
            yR += szFb.Height + rowGap;
        }
        const int gb1TopBot = (std::max)(yL, yR) - rowGap;
        this->lblTexDivider->Location = Point(divX, grpTopY);
        this->lblTexDivider->Size = System::Drawing::Size(1, (std::max)(24, gb1TopBot - grpTopY));

        // 4A _bump -> Normal & PBR sub-section inside groupBox1
        int by = gb1TopBot + SetSc(8);
        this->lblTexBumpHorizDiv->Location = Point(padInX, by);
        this->lblTexBumpHorizDiv->Size = System::Drawing::Size(innerMaxW, 1);
        by += SetSc(6);

        // Sub-header row: left = section title, right = "Как это работает?" + [?] button
        const int helpRowH = (std::max)({ helpBtnSz, szBumpSecLbl.Height, szHowItWorks.Height });
        this->lblTexBumpSectionTitle->AutoSize = true;
        this->lblTexBumpSectionTitle->Location = Point(padInX, by + (std::max)(0, (helpRowH - szBumpSecLbl.Height) / 2));

        const int helpBtnX = grpW - padInX - helpBtnSz;
        this->btnTexBumpHelp->Location = Point(helpBtnX, by + (std::max)(0, (helpRowH - helpBtnSz) / 2));
        this->btnTexBumpHelp->Size = System::Drawing::Size(helpBtnSz, helpBtnSz);
        this->btnTexBumpHelp->Padding = System::Windows::Forms::Padding(0);
        this->btnTexBumpHelp->TextAlign = System::Drawing::ContentAlignment::MiddleCenter;
        this->btnTexBumpHelp->FlatStyle = System::Windows::Forms::FlatStyle::Flat;
        this->btnTexBumpHelp->FlatAppearance->BorderSize = 1;
        this->btnTexBumpHelp->FlatAppearance->BorderColor = MetroEXControls::MetroTheme::AccentPrimary;
        this->btnTexBumpHelp->FlatAppearance->MouseOverBackColor = MetroEXControls::MetroTheme::AccentPrimary;
        this->btnTexBumpHelp->BackColor = MetroEXControls::MetroTheme::SurfaceElevated;
        this->btnTexBumpHelp->ForeColor = MetroEXControls::MetroTheme::AccentPrimary;
        if (this->Font != nullptr) {
            this->btnTexBumpHelp->Font = gcnew System::Drawing::Font(this->Font->FontFamily, (std::max)(7.0f, this->Font->Size), System::Drawing::FontStyle::Bold);
        }

        const int howX = (std::max)(padInX + szBumpSecLbl.Width + SetSc(8), helpBtnX - SetSc(6) - szHowItWorks.Width);
        this->lblTexBumpHowItWorks->AutoSize = true;
        this->lblTexBumpHowItWorks->Location = Point(howX, by + (std::max)(0, (helpRowH - szHowItWorks.Height) / 2));
        this->lblTexBumpHowItWorks->ForeColor = MetroEXControls::MetroTheme::TextSecondary;
        by += helpRowH + SetSc(6);

        const int texComboX = padInX + maxBumpLblW + SetSc(10);
        const int texComboFullW = (std::max)(SetSc(140), grpW - texComboX - padInX);

        // Row 1: 4A _bump conversion mode
        this->lblTexBumpMode->AutoSize = true;
        this->lblTexBumpMode->Location = Point(padInX, by + (std::max)(0, (texComboH - szBumpModeLbl.Height) / 2));
        this->cmbTexBumpMode->Location = Point(texComboX, by);
        this->cmbTexBumpMode->Size = System::Drawing::Size(texComboFullW, texComboH);
        by += (std::max)(texComboH, this->cmbTexBumpMode->Height) + SetSc(6);

        // Row 2: Normal Y convention + Strength
        const int strBlockW = SetSc(10) + szNormStrLbl.Width + SetSc(6) + normStrW;
        const int convActualW = (std::max)(SetSc(120), texComboFullW - strBlockW);
        this->lblTexNormalConv->AutoSize = true;
        this->lblTexNormalConv->Location = Point(padInX, by + (std::max)(0, (texComboH - szNormConvLbl.Height) / 2));
        this->cmbTexNormalConvention->Location = Point(texComboX, by);
        this->cmbTexNormalConvention->Size = System::Drawing::Size(convActualW, texComboH);
        const int strLblX = texComboX + convActualW + SetSc(10);
        this->lblTexNormalStrength->AutoSize = true;
        this->lblTexNormalStrength->Location = Point(strLblX, by + (std::max)(0, (texComboH - szNormStrLbl.Height) / 2));
        const int strCmbX = strLblX + szNormStrLbl.Width + SetSc(6);
        const int strActualW = (std::max)(SetSc(64), grpW - padInX - strCmbX);
        this->cmbTexNormalStrength->Location = Point(strCmbX, by);
        this->cmbTexNormalStrength->Size = System::Drawing::Size(strActualW, texComboH);
        by += (std::max)(texComboH, this->cmbTexNormalConvention->Height) + SetSc(6);

        // Row 3: Roughness formula
        this->lblTexRoughnessMode->AutoSize = true;
        this->lblTexRoughnessMode->Location = Point(padInX, by + (std::max)(0, (texComboH - szRoughModeLbl.Height) / 2));
        this->cmbTexRoughnessFormula->Location = Point(texComboX, by);
        this->cmbTexRoughnessFormula->Size = System::Drawing::Size(texComboFullW, texComboH);
        by += (std::max)(texComboH, this->cmbTexRoughnessFormula->Height) + SetSc(6);

        // Row 4: PBR map checkboxes
        const int pbrRowH = (std::max)({ szPbrMapsLbl.Height, szChkRough.Height, szChkSpec.Height, szChkHgt.Height });
        this->lblTexPbrMaps->AutoSize = true;
        this->lblTexPbrMaps->Location = Point(padInX, by + (std::max)(0, (pbrRowH - szPbrMapsLbl.Height) / 2));
        int pbrX = texComboX;
        int pbrY = by;
        cli::array<CheckBox^>^ pbrChecks = gcnew cli::array<CheckBox^>{
            this->chkTexPbrRoughness, this->chkTexPbrSpecular, this->chkTexPbrHeight
        };
        for each (CheckBox^ chk in pbrChecks) {
            System::Drawing::Size csz = MeasureCheckSize(chk, texComboFullW);
            if (pbrX > texComboX && pbrX + csz.Width > grpW - padInX) {
                pbrX = texComboX;
                pbrY += pbrRowH + SetSc(4);
            }
            chk->AutoSize = false;
            chk->Location = Point(pbrX, pbrY + (std::max)(0, (pbrRowH - csz.Height) / 2));
            chk->Size = System::Drawing::Size(csz.Width + SetSc(2), csz.Height);
            pbrX += csz.Width + SetSc(10);
        }
        by = pbrY + pbrRowH + SetSc(6);

        // Row 5: Live description of active Normal convention & Roughness formula (reserve max height to avoid dialog jitter)
        const int infoCurH = MeasureWrappedLabelHeight(this->lblTexBumpInfo->Text, this->lblTexBumpInfo->Font, innerMaxW);
        String^ worstSample = L"DirectX (-Y вниз): зелёный канал направлен вниз — стандарт для Unreal Engine, 3ds Max, Substance и 4A Engine.\nRoughness (Строгая 1-R): чистая обратимая инверсия R (scurve) без учёта G — подключайте _specular (G) в шейдере. Исходный 4A _bump также сохраняется рядом.";
        const int infoMaxH = (std::max)(infoCurH, MeasureWrappedLabelHeight(worstSample, this->lblTexBumpInfo->Font, innerMaxW));
        this->lblTexBumpInfo->AutoSize = false;
        this->lblTexBumpInfo->Location = Point(padInX, by);
        this->lblTexBumpInfo->Size = System::Drawing::Size(innerMaxW, infoMaxH);
        const int gb1ContentBot = by + infoMaxH;

        this->groupBox1->Location = Point(padOuter, ey);
        this->groupBox1->Size = System::Drawing::Size(grpW, gb1ContentBot + grpBotP);
        ey = this->groupBox1->Bottom + grpGap;

        // groupBox2: Models
        yL = grpTopY;
        for each (Control^ c in mdlLeft) {
            System::Drawing::Size sz = MeasureCheckSize(c, maxCol1W);
            c->AutoSize = false;
            c->Location = Point(padInX, yL);
            c->Size = System::Drawing::Size((std::min)(maxCol1W + SetSc(4), sz.Width + SetSc(4)), sz.Height);
            yL += sz.Height + rowGap;
        }
        {
            const int jmpBtnH = (std::max)(22, SetSc(24));
            const int jmpBtnW = (std::min)(maxCol1W, (std::max)(SetSc(155), TextRenderer::MeasureText(this->btnJumpAnimSettings->Text, this->btnJumpAnimSettings->Font).Width + SetSc(18)));
            this->btnJumpAnimSettings->Location = Point(padInX, yL);
            this->btnJumpAnimSettings->Size = System::Drawing::Size(jmpBtnW, jmpBtnH);
            yL += jmpBtnH + rowGap;
        }
        yR = grpTopY;
        for each (Control^ c in mdlRight) {
            System::Drawing::Size sz = MeasureCheckSize(c, col2AvailW);
            c->AutoSize = false;
            c->Location = Point(col2X, yR);
            c->Size = System::Drawing::Size((std::min)(col2AvailW, sz.Width + SetSc(4)), sz.Height);
            yR += sz.Height + rowGap;
        }
        const int gb2TopBot = (std::max)(yL, yR) - rowGap;
        this->label2->Location = Point(divX, grpTopY);
        this->label2->Size = System::Drawing::Size(1, (std::max)(24, gb2TopBot - grpTopY));

        // Stage 2 OBJ/FBX options sub-section inside groupBox2
        int m2y = gb2TopBot + SetSc(8);
        this->lblMdlStage2Div->Location = Point(padInX, m2y);
        this->lblMdlStage2Div->Size = System::Drawing::Size(innerMaxW, 1);
        m2y += SetSc(7);

        const int mdlScaleX = padInX + szMdlScaleLbl.Width + SetSc(10);
        const int mdlScaleActualW = (std::max)(SetSc(150), grpW - mdlScaleX - padInX);
        this->lblMdlScaleMode->AutoSize = true;
        this->lblMdlScaleMode->Location = Point(padInX, m2y + (std::max)(0, (texComboH - szMdlScaleLbl.Height) / 2));
        this->cmbMdlScaleMode->Location = Point(mdlScaleX, m2y);
        this->cmbMdlScaleMode->Size = System::Drawing::Size(mdlScaleActualW, texComboH);
        m2y += (std::max)(texComboH, this->cmbMdlScaleMode->Height) + SetSc(6);

        int m2yL = m2y;
        for each (Control^ c in mdlStage2Left) {
            System::Drawing::Size sz = MeasureCheckSize(c, maxCol1W);
            c->AutoSize = false;
            c->Location = Point(padInX, m2yL);
            c->Size = System::Drawing::Size((std::min)(maxCol1W + SetSc(4), sz.Width + SetSc(2)), sz.Height);
            m2yL += sz.Height + rowGap;
        }
        int m2yR = m2y;
        for each (Control^ c in mdlStage2Right) {
            System::Drawing::Size sz = MeasureCheckSize(c, col2AvailW);
            c->AutoSize = false;
            c->Location = Point(col2X, m2yR);
            c->Size = System::Drawing::Size((std::min)(col2AvailW, sz.Width + SetSc(2)), sz.Height);
            m2yR += sz.Height + rowGap;
        }
        m2y = (std::max)(m2yL, m2yR) + SetSc(2);

        const int mdlInfoCurH = MeasureWrappedLabelHeight(this->lblMdlScaleInfo->Text, this->lblMdlScaleInfo->Font, innerMaxW);
        String^ mdlWorstSample = L"×10 Legacy (FBX 7.4, Unit=cm): старый масштаб MetroEX (в 10 раз меньше нормы) для совместимости со старыми сценами.";
        const int mdlInfoMaxH = (std::max)(mdlInfoCurH, MeasureWrappedLabelHeight(mdlWorstSample, this->lblMdlScaleInfo->Font, innerMaxW));
        this->lblMdlScaleInfo->AutoSize = false;
        this->lblMdlScaleInfo->Location = Point(padInX, m2y);
        this->lblMdlScaleInfo->Size = System::Drawing::Size(innerMaxW, mdlInfoMaxH);
        const int gb2ContentBot = m2y + mdlInfoMaxH;

        this->groupBox2->Location = Point(padOuter, ey);
        this->groupBox2->Size = System::Drawing::Size(grpW, gb2ContentBot + grpBotP);
        ey = this->groupBox2->Bottom + grpGap;

        // groupBox3: Sounds (compact row: OGG left, WAV mid, [Configure WAV ->] right + 1-line summary)
        {
            const int sndBtnH = (std::max)(22, SetSc(24));
            const int sndBtnW = (std::max)(SetSc(128), TextRenderer::MeasureText(this->btnJumpSoundSettings->Text, this->btnJumpSoundSettings->Font).Width + SetSc(18));
            const int sndBtnX = grpW - padInX - sndBtnW;

            System::Drawing::Size szOgg = MeasureCheckSize(this->radioSndAsOGG, maxCol1W);
            const int wavMaxW = (std::max)(SetSc(100), sndBtnX - col2X - SetSc(8));
            System::Drawing::Size szWav = MeasureCheckSize(this->radioSndAsWAV, wavMaxW);
            const int sndRowH = (std::max)({ szOgg.Height, szWav.Height, sndBtnH });

            this->radioSndAsOGG->AutoSize = false;
            this->radioSndAsOGG->Location = Point(padInX, grpTopY + (std::max)(0, (sndRowH - szOgg.Height) / 2));
            this->radioSndAsOGG->Size = System::Drawing::Size((std::min)(maxCol1W, szOgg.Width + SetSc(4)), szOgg.Height);

            this->radioSndAsWAV->AutoSize = false;
            this->radioSndAsWAV->Location = Point(col2X, grpTopY + (std::max)(0, (sndRowH - szWav.Height) / 2));
            this->radioSndAsWAV->Size = System::Drawing::Size((std::min)(wavMaxW, szWav.Width + SetSc(4)), szWav.Height);

            this->btnJumpSoundSettings->Location = Point(sndBtnX, grpTopY + (std::max)(0, (sndRowH - sndBtnH) / 2));
            this->btnJumpSoundSettings->Size = System::Drawing::Size(sndBtnW, sndBtnH);

            const int sumY = grpTopY + sndRowH + SetSc(4);
            const int sumH = MeasureWrappedLabelHeight(this->lblSndSummary->Text, this->lblSndSummary->Font, innerMaxW);
            this->lblSndSummary->AutoSize = false;
            this->lblSndSummary->Location = Point(padInX, sumY);
            this->lblSndSummary->Size = System::Drawing::Size(innerMaxW, sumH);

            this->groupBox3->Location = Point(padOuter, ey);
            this->groupBox3->Size = System::Drawing::Size(grpW, sumY + sumH + grpBotP);
            ey = this->groupBox3->Bottom + grpGap;
        }

        // grpFolderAndGeneral: Folder export options + Parallelism + Ask every time
        {
            int fy = grpTopY;
            const int folderComboX = padInX + maxFolderLblW + SetSc(10);
            const int folderComboW = (std::max)(SetSc(150), grpW - folderComboX - padInX);

            this->lblMdlFolderAttachments->AutoSize = true;
            this->lblMdlFolderAttachments->Location = Point(padInX, fy + (std::max)(0, (texComboH - szMdlAttLbl.Height) / 2));
            this->cmbMdlFolderAttachments->Location = Point(folderComboX, fy);
            this->cmbMdlFolderAttachments->Size = System::Drawing::Size(folderComboW, texComboH);
            fy += (std::max)(texComboH, this->cmbMdlFolderAttachments->Height) + SetSc(6);

            const int halfFW = (std::max)(140, (innerMaxW - colGap) / 2);
            const int col2FX = padInX + halfFW + colGap;
            const int halfMeasureW = (std::max)(120, halfFW - SetSc(10));
            System::Drawing::Size szSkipM = MeasureCheckSize(this->chkMdlFolderSkipAuxMesh, halfMeasureW);
            System::Drawing::Size szRawTx = MeasureCheckSize(this->chkTexRawFolderInclude, halfMeasureW);
            this->chkMdlFolderSkipAuxMesh->AutoSize = false;
            this->chkMdlFolderSkipAuxMesh->Location = Point(padInX, fy);
            this->chkMdlFolderSkipAuxMesh->Size = System::Drawing::Size(halfFW, szSkipM.Height);
            this->chkTexRawFolderInclude->AutoSize = false;
            this->chkTexRawFolderInclude->Location = Point(col2FX, fy);
            this->chkTexRawFolderInclude->Size = System::Drawing::Size(halfFW, szRawTx.Height);
            fy += (std::max)(szSkipM.Height, szRawTx.Height) + rowGap;

            System::Drawing::Size szPres = MeasureCheckSize(this->chkPreserveArchivePaths, innerMaxW);
            this->chkPreserveArchivePaths->AutoSize = false;
            this->chkPreserveArchivePaths->Location = Point(padInX, fy);
            this->chkPreserveArchivePaths->Size = System::Drawing::Size(innerMaxW, szPres.Height);
            fy += szPres.Height + rowGap;

            System::Drawing::Size szDedup = MeasureCheckSize(this->chkFolderDedupSkelAnims, innerMaxW);
            this->chkFolderDedupSkelAnims->AutoSize = false;
            this->chkFolderDedupSkelAnims->Location = Point(padInX, fy);
            this->chkFolderDedupSkelAnims->Size = System::Drawing::Size(innerMaxW, szDedup.Height);
            fy += szDedup.Height + SetSc(6);

            this->lblExportThreads->AutoSize = true;
            this->lblExportThreads->Location = Point(padInX, fy + (std::max)(0, (texComboH - szThrLbl.Height) / 2));
            this->cmbExportThreads->Location = Point(folderComboX, fy);
            this->cmbExportThreads->Size = System::Drawing::Size(folderComboW, texComboH);
            fy += (std::max)(texComboH, this->cmbExportThreads->Height) + SetSc(6);

            System::Drawing::Size szAsk = MeasureCheckSize(this->chkExportAskEveryTime, innerMaxW);
            this->chkExportAskEveryTime->AutoSize = false;
            this->chkExportAskEveryTime->Location = Point(padInX, fy);
            this->chkExportAskEveryTime->Size = System::Drawing::Size(innerMaxW, szAsk.Height);
            fy += szAsk.Height;

            this->grpFolderAndGeneral->Location = Point(padOuter, ey);
            this->grpFolderAndGeneral->Size = System::Drawing::Size(grpW, fy + grpBotP);
            ey = this->grpFolderAndGeneral->Bottom + padOuter;
        }
        const int exportPageH = ey;

        // --- Layout Tab 2: Animations & FaceFX ---
        int ay = padOuter;
        const int animComboH = (std::max)(23, SetSc(25));
        const int animComboX = padInX + maxAnimLblW + SetSc(10);
        const int animComboW = (std::max)(SetSc(180), grpW - animComboX - padInX);

        // grpAnimSelection
        {
            int sy = grpTopY;
            this->lblAnimPolicy->AutoSize = true;
            this->lblAnimPolicy->Location = Point(padInX, sy + (std::max)(0, (animComboH - szAnimPolLbl.Height) / 2));
            this->cmbAnimPolicy->Location = Point(animComboX, sy);
            this->cmbAnimPolicy->Size = System::Drawing::Size(animComboW, animComboH);
            sy += (std::max)(animComboH, this->cmbAnimPolicy->Height) + SetSc(6);

            this->lblAnimPackaging->AutoSize = true;
            this->lblAnimPackaging->Location = Point(padInX, sy + (std::max)(0, (animComboH - szAnimPkgLbl.Height) / 2));
            this->cmbAnimPackaging->Location = Point(animComboX, sy);
            this->cmbAnimPackaging->Size = System::Drawing::Size(animComboW, animComboH);
            sy += (std::max)(animComboH, this->cmbAnimPackaging->Height) + SetSc(6);

            this->lblAnimContentFilter->AutoSize = true;
            this->lblAnimContentFilter->Location = Point(padInX, sy + (std::max)(0, (animComboH - szAnimFiltLbl.Height) / 2));
            this->cmbAnimContentFilter->Location = Point(animComboX, sy);
            this->cmbAnimContentFilter->Size = System::Drawing::Size(animComboW, animComboH);
            sy += (std::max)(animComboH, this->cmbAnimContentFilter->Height) + SetSc(6);

            String^ selWorstHint = L"Неактивно для экспорта моделей: на 1-й вкладке выбран OBJ (анимации поддерживаются только в FBX).";
            const int selHintH = (std::max)(
                MeasureWrappedLabelHeight(this->lblAnimSelHint->Text, this->lblAnimSelHint->Font, innerMaxW),
                MeasureWrappedLabelHeight(selWorstHint, this->lblAnimSelHint->Font, innerMaxW));
            this->lblAnimSelHint->AutoSize = false;
            this->lblAnimSelHint->Location = Point(padInX, sy);
            this->lblAnimSelHint->Size = System::Drawing::Size(innerMaxW, selHintH);
            sy += selHintH + SetSc(6);

            const int skelBtnH = (std::max)(24, SetSc(26));
            const int skelBtnW = (std::max)(SetSc(152), TextRenderer::MeasureText(this->btnOpenSkelProfiles->Text, this->btnOpenSkelProfiles->Font).Width + SetSc(22));
            const int sumW = (std::max)(SetSc(160), innerMaxW - skelBtnW - SetSc(10));
            const int sumH = (std::max)(skelBtnH, MeasureWrappedLabelHeight(this->lblSkelProfilesSummary->Text, this->lblSkelProfilesSummary->Font, sumW));
            this->lblSkelProfilesSummary->AutoSize = false;
            this->lblSkelProfilesSummary->Location = Point(padInX, sy + (std::max)(0, (skelBtnH - sumH) / 2));
            this->lblSkelProfilesSummary->Size = System::Drawing::Size(sumW, sumH);
            this->btnOpenSkelProfiles->Location = Point(grpW - padInX - skelBtnW, sy);
            this->btnOpenSkelProfiles->Size = System::Drawing::Size(skelBtnW, skelBtnH);
            sy += (std::max)(skelBtnH, sumH);

            this->grpAnimSelection->Location = Point(padOuter, ay);
            this->grpAnimSelection->Size = System::Drawing::Size(grpW, sy + grpBotP);
            ay = this->grpAnimSelection->Bottom + grpGap;
        }

        // grpAnimLayers (Pose layers + BOTH Chunk 34 options together!)
        {
            int ly = grpTopY;
            System::Drawing::Size szInh = MeasureCheckSize(this->chkAnimInheritVp, innerMaxW);
            this->chkAnimInheritVp->AutoSize = false;
            this->chkAnimInheritVp->Location = Point(padInX, ly);
            this->chkAnimInheritVp->Size = System::Drawing::Size(innerMaxW, szInh.Height);
            ly += szInh.Height + SetSc(2);

            String^ inhWorstHint = L"Для открытой модели слои ниже перекрываются активными настройками 3D-вьюпорта; значения ниже действуют для папок и других моделей.";
            const int inhHintH = (std::max)(
                MeasureWrappedLabelHeight(this->lblAnimInheritHint->Text, this->lblAnimInheritHint->Font, innerMaxW),
                MeasureWrappedLabelHeight(inhWorstHint, this->lblAnimInheritHint->Font, innerMaxW));
            this->lblAnimInheritHint->AutoSize = false;
            this->lblAnimInheritHint->Location = Point(padInX, ly);
            this->lblAnimInheritHint->Size = System::Drawing::Size(innerMaxW, inhHintH);
            ly += inhHintH + SetSc(6);

            this->lblAnimRootMotion->AutoSize = true;
            this->lblAnimRootMotion->Location = Point(padInX, ly + (std::max)(0, (animComboH - szAnimRmLbl.Height) / 2));
            this->cmbAnimRootMotion->Location = Point(animComboX, ly);
            this->cmbAnimRootMotion->Size = System::Drawing::Size(animComboW, animComboH);
            ly += (std::max)(animComboH, this->cmbAnimRootMotion->Height) + SetSc(6);

            this->lblAnimPartition->AutoSize = true;
            this->lblAnimPartition->Location = Point(padInX, ly + (std::max)(0, (animComboH - szAnimPartLbl.Height) / 2));
            this->cmbAnimPartition->Location = Point(animComboX, ly);
            this->cmbAnimPartition->Size = System::Drawing::Size(animComboW, animComboH);
            ly += (std::max)(animComboH, this->cmbAnimPartition->Height) + SetSc(8);

            const int halfW = (std::max)(140, (innerMaxW - colGap) / 2);
            const int col2AnimX = padInX + halfW + colGap;
            cli::array<CheckBox^>^ layerLeft = gcnew cli::array<CheckBox^>{
                this->chkMdlApplyBaseFacePose, this->chkAnimFaceDelta, this->chkAnimDrivenBones
            };
            cli::array<CheckBox^>^ layerRight = gcnew cli::array<CheckBox^>{
                this->chkAnimChunk34, this->chkAnimHudDelta, this->chkAnimAuxOverlay
            };
            int lyL = ly;
            for each (CheckBox^ c in layerLeft) {
                System::Drawing::Size sz = MeasureCheckSize(c, halfW);
                c->AutoSize = false;
                c->Location = Point(padInX, lyL);
                c->Size = System::Drawing::Size(halfW, sz.Height);
                lyL += sz.Height + rowGap;
            }
            int lyR = ly;
            for each (CheckBox^ c in layerRight) {
                System::Drawing::Size sz = MeasureCheckSize(c, halfW);
                c->AutoSize = false;
                c->Location = Point(col2AnimX, lyR);
                c->Size = System::Drawing::Size(halfW, sz.Height);
                lyR += sz.Height + rowGap;
            }
            ly = (std::max)(lyL, lyR) - rowGap;

            this->grpAnimLayers->Location = Point(padOuter, ay);
            this->grpAnimLayers->Size = System::Drawing::Size(grpW, ly + grpBotP);
            ay = this->grpAnimLayers->Bottom + grpGap;
        }

        // grpAnimFaceFX
        {
            int fy = grpTopY;
            this->lblFaceFxFps->AutoSize = true;
            this->lblFaceFxFps->Location = Point(padInX, fy + (std::max)(0, (animComboH - szFxFpsLbl.Height) / 2));
            this->cmbFaceFxFps->Location = Point(animComboX, fy);
            this->cmbFaceFxFps->Size = System::Drawing::Size(animComboW, animComboH);
            fy += (std::max)(animComboH, this->cmbFaceFxFps->Height) + SetSc(7);

            System::Drawing::Size szLoop = MeasureCheckSize(this->chkFaceFxLoopBody, innerMaxW);
            this->chkFaceFxLoopBody->AutoSize = false;
            this->chkFaceFxLoopBody->Location = Point(padInX, fy);
            this->chkFaceFxLoopBody->Size = System::Drawing::Size(innerMaxW, szLoop.Height);
            fy += szLoop.Height + rowGap;

            System::Drawing::Size szHead = MeasureCheckSize(this->chkFaceFxIncludeHeadBone, innerMaxW);
            this->chkFaceFxIncludeHeadBone->AutoSize = false;
            this->chkFaceFxIncludeHeadBone->Location = Point(padInX, fy);
            this->chkFaceFxIncludeHeadBone->Size = System::Drawing::Size(innerMaxW, szHead.Height);
            fy += szHead.Height + rowGap;

            System::Drawing::Size szAud = MeasureCheckSize(this->chkFaceFxExportAudio, innerMaxW);
            this->chkFaceFxExportAudio->AutoSize = false;
            this->chkFaceFxExportAudio->Location = Point(padInX, fy);
            this->chkFaceFxExportAudio->Size = System::Drawing::Size(innerMaxW, szAud.Height);
            fy += szAud.Height;

            this->grpAnimFaceFX->Location = Point(padOuter, ay);
            this->grpAnimFaceFX->Size = System::Drawing::Size(grpW, fy + grpBotP);
            ay = this->grpAnimFaceFX->Bottom + padOuter;
        }
        const int animPageH = ay;

        // --- Layout Tab 3: Audio / WAV DSP ---
        int suy = padOuter;
        const int sndComboH = (std::max)(23, SetSc(25));
        const int sndComboX = padInX + maxSndLblW + SetSc(10);
        const int sndComboW = (std::max)(SetSc(180), grpW - sndComboX - padInX);

        // grpSndFormat
        {
            int sy = grpTopY;
            const int sndHelpRowH = (std::max)({ helpBtnSz, szSndHdrLbl.Height, szSndHowLbl.Height });
            this->lblSndHeaderHint->AutoSize = true;
            this->lblSndHeaderHint->Location = Point(padInX, sy + (std::max)(0, (sndHelpRowH - szSndHdrLbl.Height) / 2));

            const int sndHelpBtnX = grpW - padInX - helpBtnSz;
            this->btnSndHelp->Location = Point(sndHelpBtnX, sy + (std::max)(0, (sndHelpRowH - helpBtnSz) / 2));
            this->btnSndHelp->Size = System::Drawing::Size(helpBtnSz, helpBtnSz);
            this->btnSndHelp->Padding = System::Windows::Forms::Padding(0);
            this->btnSndHelp->TextAlign = System::Drawing::ContentAlignment::MiddleCenter;
            this->btnSndHelp->FlatStyle = System::Windows::Forms::FlatStyle::Flat;
            this->btnSndHelp->FlatAppearance->BorderSize = 1;
            this->btnSndHelp->FlatAppearance->BorderColor = MetroEXControls::MetroTheme::AccentPrimary;
            this->btnSndHelp->FlatAppearance->MouseOverBackColor = MetroEXControls::MetroTheme::AccentPrimary;
            this->btnSndHelp->BackColor = MetroEXControls::MetroTheme::SurfaceElevated;
            this->btnSndHelp->ForeColor = MetroEXControls::MetroTheme::AccentPrimary;
            if (this->Font != nullptr) {
                this->btnSndHelp->Font = gcnew System::Drawing::Font(this->Font->FontFamily, (std::max)(7.0f, this->Font->Size), System::Drawing::FontStyle::Bold);
            }
            const int sndHowX = (std::max)(padInX + szSndHdrLbl.Width + SetSc(8), sndHelpBtnX - SetSc(6) - szSndHowLbl.Width);
            this->lblSndHowItWorks->AutoSize = true;
            this->lblSndHowItWorks->Location = Point(sndHowX, sy + (std::max)(0, (sndHelpRowH - szSndHowLbl.Height) / 2));
            this->lblSndHowItWorks->ForeColor = MetroEXControls::MetroTheme::TextSecondary;
            sy += sndHelpRowH + SetSc(8);

            this->lblSndPreset->AutoSize = true;
            this->lblSndPreset->Location = Point(padInX, sy + (std::max)(0, (sndComboH - szSndPreLbl.Height) / 2));
            this->cmbSndPreset->Location = Point(sndComboX, sy);
            this->cmbSndPreset->Size = System::Drawing::Size(sndComboW, sndComboH);
            sy += (std::max)(sndComboH, this->cmbSndPreset->Height) + SetSc(8);

            this->lblSndSampleRate->AutoSize = true;
            this->lblSndSampleRate->Location = Point(padInX, sy + (std::max)(0, (sndComboH - szSndSrLbl.Height) / 2));
            this->cmbSndSampleRate->Location = Point(sndComboX, sy);
            this->cmbSndSampleRate->Size = System::Drawing::Size(sndComboW, sndComboH);
            sy += (std::max)(sndComboH, this->cmbSndSampleRate->Height) + SetSc(6);

            this->lblSndChannels->AutoSize = true;
            this->lblSndChannels->Location = Point(padInX, sy + (std::max)(0, (sndComboH - szSndChLbl.Height) / 2));
            this->cmbSndChannels->Location = Point(sndComboX, sy);
            this->cmbSndChannels->Size = System::Drawing::Size(sndComboW, sndComboH);
            sy += (std::max)(sndComboH, this->cmbSndChannels->Height) + SetSc(6);

            this->lblSndBitDepth->AutoSize = true;
            this->lblSndBitDepth->Location = Point(padInX, sy + (std::max)(0, (sndComboH - szSndBdLbl.Height) / 2));
            this->cmbSndBitDepth->Location = Point(sndComboX, sy);
            this->cmbSndBitDepth->Size = System::Drawing::Size(sndComboW, sndComboH);
            sy += (std::max)(sndComboH, this->cmbSndBitDepth->Height);

            this->grpSndFormat->Location = Point(padOuter, suy);
            this->grpSndFormat->Size = System::Drawing::Size(grpW, sy + grpBotP);
            suy = this->grpSndFormat->Bottom + grpGap;
        }

        // grpSndDsp
        {
            int dy = grpTopY;
            this->lblSndNormalize->AutoSize = true;
            this->lblSndNormalize->Location = Point(padInX, dy + (std::max)(0, (sndComboH - szSndNmLbl.Height) / 2));
            this->cmbSndNormalize->Location = Point(sndComboX, dy);
            this->cmbSndNormalize->Size = System::Drawing::Size(sndComboW, sndComboH);
            dy += (std::max)(sndComboH, this->cmbSndNormalize->Height) + SetSc(8);

            System::Drawing::Size szDc = MeasureCheckSize(this->chkSndRemoveDc, innerMaxW);
            this->chkSndRemoveDc->AutoSize = false;
            this->chkSndRemoveDc->Location = Point(padInX, dy);
            this->chkSndRemoveDc->Size = System::Drawing::Size(innerMaxW, szDc.Height);
            dy += szDc.Height + rowGap;

            System::Drawing::Size szTr = MeasureCheckSize(this->chkSndTrimSilence, innerMaxW);
            this->chkSndTrimSilence->AutoSize = false;
            this->chkSndTrimSilence->Location = Point(padInX, dy);
            this->chkSndTrimSilence->Size = System::Drawing::Size(innerMaxW, szTr.Height);
            dy += szTr.Height + SetSc(8);

            String^ sndWorstHint = L"Неактивно: на 1-й вкладке выбран OGG (сырой поток Vorbis из .vba сохраняется без изменений). Выберите «Экспорт в WAV», чтобы включить ресэмплинг, моно, разрядность и нормализацию.\nВажно: для сопутствующей озвучки FaceFX обрезка тишины автоматически отключается.";
            const int sndInfoH = (std::max)(
                MeasureWrappedLabelHeight(this->lblSndInfo->Text, this->lblSndInfo->Font, innerMaxW),
                MeasureWrappedLabelHeight(sndWorstHint, this->lblSndInfo->Font, innerMaxW));
            this->lblSndInfo->AutoSize = false;
            this->lblSndInfo->Location = Point(padInX, dy);
            this->lblSndInfo->Size = System::Drawing::Size(innerMaxW, sndInfoH);
            dy += sndInfoH;

            this->grpSndDsp->Location = Point(padOuter, suy);
            this->grpSndDsp->Size = System::Drawing::Size(grpW, dy + grpBotP);
            suy = this->grpSndDsp->Bottom + padOuter;
        }
        const int soundPageH = suy;

        // --- Layout Tab 4: Studio & MCP (3 clean thematic groups) ---
        int my = padOuter;
        const int comboH = (std::max)(23, SetSc(25));

        // 1. grpUiAppearance (Language + UI Scale + Metro visual themes)
        {
            int gy = grpTopY;
            const int appCmbX = padInX + maxAppLblW + SetSc(12);
            const int appCmbW = (std::min)(scaleBoxW, (std::max)(SetSc(100), grpW - appCmbX - padInX));

            this->lblUiLanguage->AutoSize = true;
            this->lblUiLanguage->Location = Point(padInX, gy + (std::max)(0, (comboH - szLangLbl.Height) / 2));
            this->cmbUiLanguage->Location = Point(appCmbX, gy);
            this->cmbUiLanguage->Size = System::Drawing::Size(appCmbW, comboH);
            gy += (std::max)(comboH, this->cmbUiLanguage->Height) + SetSc(6);

            this->lblUiScale->AutoSize = true;
            this->lblUiScale->Location = Point(padInX, gy + (std::max)(0, (comboH - szScaleLbl.Height) / 2));
            this->cmbUiScale->Location = Point(appCmbX, gy);
            this->cmbUiScale->Size = System::Drawing::Size(appCmbW, comboH);
            gy += (std::max)(comboH, this->cmbUiScale->Height) + SetSc(8);

            cli::array<CheckBox^>^ appChecks = gcnew cli::array<CheckBox^>{
                this->chkUseMetroArchiveIcons, this->chkUseNixieTelemetry
            };
            for each (CheckBox^ chk in appChecks) {
                System::Drawing::Size csz = MeasureCheckSize(chk, innerMaxW);
                chk->AutoSize = false;
                chk->Location = Point(padInX, gy);
                chk->Size = System::Drawing::Size((std::min)(innerMaxW, csz.Width + SetSc(4)), csz.Height);
                gy += csz.Height + rowGap;
            }
            gy -= rowGap;

            this->grpUiAppearance->Location = Point(padOuter, my);
            this->grpUiAppearance->Size = System::Drawing::Size(grpW, gy + grpBotP);
            my = this->grpUiAppearance->Bottom + grpGap;
        }

        // 2. grpExplorerBehavior (Explorer tree + Session logs)
        {
            int gy = grpTopY;
            cli::array<CheckBox^>^ behaviorChecks = gcnew cli::array<CheckBox^>{
                this->chkDeepCollapseTree,
                this->chkAutoSwitchObjectsToTextures,
                this->chkLogUserActions,
                this->chkWriteSessionLog
            };
            for each (CheckBox^ chk in behaviorChecks) {
                if (!chk) continue;
                System::Drawing::Size csz = MeasureCheckSize(chk, innerMaxW);
                chk->AutoSize = false;
                chk->Location = Point(padInX, gy);
                chk->Size = System::Drawing::Size((std::min)(innerMaxW, csz.Width + SetSc(4)), csz.Height);
                gy += csz.Height + rowGap;
            }
            gy -= rowGap;

            this->grpExplorerBehavior->Location = Point(padOuter, my);
            this->grpExplorerBehavior->Size = System::Drawing::Size(grpW, gy + grpBotP);
            my = this->grpExplorerBehavior->Bottom + grpGap;
        }

        // 3. grpMcpServer (Embedded HTTP MCP server)
        {
            int gy = grpTopY;
            System::Drawing::Size szMcpEn = MeasureCheckSize(this->chkMcpEnabled, innerMaxW);
            this->chkMcpEnabled->AutoSize = false;
            this->chkMcpEnabled->Location = Point(padInX, gy);
            this->chkMcpEnabled->Size = System::Drawing::Size((std::min)(innerMaxW, szMcpEn.Width + SetSc(4)), szMcpEn.Height);
            gy += szMcpEn.Height + rowGap;

            System::Drawing::Size szMcpAuto = MeasureCheckSize(this->chkMcpAutoStart, innerMaxW);
            this->chkMcpAutoStart->AutoSize = false;
            this->chkMcpAutoStart->Location = Point(padInX, gy);
            this->chkMcpAutoStart->Size = System::Drawing::Size((std::min)(innerMaxW, szMcpAuto.Width + SetSc(4)), szMcpAuto.Height);
            gy += szMcpAuto.Height + SetSc(8);

            const int inputH = (std::max)(22, SetSc(24));
            const int portX = padInX + szPortLbl.Width + SetSc(12);
            this->lblMcpPort->AutoSize = true;
            this->lblMcpPort->Location = Point(padInX, gy + (std::max)(0, (inputH - szPortLbl.Height) / 2));
            this->txtMcpPort->Location = Point(portX, gy);
            this->txtMcpPort->Size = System::Drawing::Size((std::min)(portBoxW, (std::max)(SetSc(70), grpW - portX - padInX)), inputH);
            gy += (std::max)(inputH, this->txtMcpPort->Height) + SetSc(10);

            this->lblMcpEndpointHint->AutoSize = true;
            this->lblMcpEndpointHint->Location = Point(padInX, gy);
            gy += szHintLbl.Height;

            this->grpMcpServer->Location = Point(padOuter, my);
            this->grpMcpServer->Size = System::Drawing::Size(grpW, gy + grpBotP);
            my = this->grpMcpServer->Bottom + padOuter;
        }
        const int mcpPageH = my;

        // --- Bottom OK / Cancel Bar + Dialog ClientSize ---
        const int footerH = (std::max)(36, SetSc(42));
        if (this->tableLayoutPanel1->RowStyles->Count >= 2) {
            this->tableLayoutPanel1->RowStyles[1]->Height = scast<float>(footerH);
        }
        this->panel1->Padding = System::Windows::Forms::Padding(SetSc(10), SetSc(5), SetSc(10), SetSc(5));
        const int btnOkW  = (std::max)(SetSc(82), TextRenderer::MeasureText(this->btnOK->Text, this->btnOK->Font).Width + SetSc(28));
        const int btnCanW = (std::max)(SetSc(86), TextRenderer::MeasureText(this->btnCancel->Text, this->btnCancel->Font).Width + SetSc(28));
        this->btnOK->Width = btnOkW;
        this->btnCancel->Width = btnCanW;
        this->label1->Width = SetSc(8);

        // Fit tab item sizes to actual scaled captions so ZERO tab text truncates with "..."
        this->tabControl1->FitTabItemSize();
        const int tabChromeH = this->tabControl1->ItemSize.Height + 12;

        const int contentH = (std::max)({ exportPageH, animPageH, soundPageH, mcpPageH });
        const int targetW = (std::min)(maxClientW, grpW + padOuter * 2 + 12);
        const int targetH = (std::min)(maxClientH, tabChromeH + contentH + footerH + 8);
        this->ClientSize = System::Drawing::Size(targetW, targetH);
        if (this->Bottom > workArea.Bottom) {
            this->Top = (std::max)(workArea.Top + 8, workArea.Bottom - this->Height - 8);
        }
        if (this->Right > workArea.Right) {
            this->Left = (std::max)(workArea.Left + 8, workArea.Right - this->Width - 8);
        }

        // Layout inline help pop-up overlay inside DlgSettings ClientSize (never a separate window)
        {
            const int ovPadX = SetSc(10);
            const int ovTop = tabChromeH + SetSc(2);
            const int ovW = (std::max)(SetSc(280), this->ClientSize.Width - ovPadX * 2);
            const int ovH = (std::max)(SetSc(240), this->ClientSize.Height - footerH - ovTop - SetSc(4));
            this->pnlTexBumpHelpOverlay->Location = Point(ovPadX, ovTop);
            this->pnlTexBumpHelpOverlay->Size = System::Drawing::Size(ovW, ovH);
            this->pnlTexBumpHelpOverlay->BackColor = MetroEXControls::MetroTheme::SurfaceElevated;

            const int ovHdrH = (std::max)(26, SetSc(30));
            this->pnlTexBumpHelpHeader->Location = Point(1, 1);
            this->pnlTexBumpHelpHeader->Size = System::Drawing::Size(ovW - 2, ovHdrH);
            this->pnlTexBumpHelpHeader->BackColor = MetroEXControls::MetroTheme::SurfaceBase;

            const int closeSz = (std::max)(20, SetSc(22));
            this->btnTexBumpHelpClose->Location = Point((ovW - 2) - closeSz - SetSc(6), (ovHdrH - closeSz) / 2);
            this->btnTexBumpHelpClose->Size = System::Drawing::Size(closeSz, closeSz);
            this->btnTexBumpHelpClose->Padding = System::Windows::Forms::Padding(0);
            this->btnTexBumpHelpClose->TextAlign = System::Drawing::ContentAlignment::MiddleCenter;
            this->btnTexBumpHelpClose->FlatStyle = System::Windows::Forms::FlatStyle::Flat;
            this->btnTexBumpHelpClose->FlatAppearance->BorderSize = 1;
            this->btnTexBumpHelpClose->FlatAppearance->BorderColor = MetroEXControls::MetroTheme::BorderSubtle;
            this->btnTexBumpHelpClose->BackColor = MetroEXControls::MetroTheme::SurfaceElevated;
            this->btnTexBumpHelpClose->ForeColor = MetroEXControls::MetroTheme::TextPrimary;

            this->lblTexBumpHelpTitle->Location = Point(SetSc(10), 0);
            this->lblTexBumpHelpTitle->Size = System::Drawing::Size((std::max)(80, this->btnTexBumpHelpClose->Left - SetSc(14)), ovHdrH);
            this->lblTexBumpHelpTitle->ForeColor = MetroEXControls::MetroTheme::AccentPrimary;
            if (this->Font != nullptr) {
                this->lblTexBumpHelpTitle->Font = gcnew System::Drawing::Font(this->Font->FontFamily, (std::max)(7.5f, this->Font->Size + 0.5f), System::Drawing::FontStyle::Bold);
            }

            this->pnlTexBumpHelpScroll->Location = Point(2, ovHdrH + 2);
            this->pnlTexBumpHelpScroll->Size = System::Drawing::Size((std::max)(100, ovW - 4), (std::max)(100, ovH - ovHdrH - 4));
            this->pnlTexBumpHelpScroll->BackColor = MetroEXControls::MetroTheme::SurfaceElevated;
            this->pnlTexBumpHelpScroll->Padding = System::Windows::Forms::Padding(0);
            this->pnlTexBumpHelpContent->BackColor = MetroEXControls::MetroTheme::SurfaceElevated;
            this->LayoutTexBumpHelpContent();
        }

        this->grpMcpServer->ResumeLayout(false);
        this->grpExplorerBehavior->ResumeLayout(false);
        this->grpUiAppearance->ResumeLayout(false);
        this->grpSndDsp->ResumeLayout(false);
        this->grpSndFormat->ResumeLayout(false);
        this->grpAnimFaceFX->ResumeLayout(false);
        this->grpAnimLayers->ResumeLayout(false);
        this->grpAnimSelection->ResumeLayout(false);
        this->grpFolderAndGeneral->ResumeLayout(false);
        this->groupBox3->ResumeLayout(false);
        this->groupBox2->ResumeLayout(false);
        this->groupBox1->ResumeLayout(false);
        this->tabPageMcp->ResumeLayout(false);
        this->tabPageSound->ResumeLayout(false);
        this->tabPageAnims->ResumeLayout(false);
        this->tabPageExport->ResumeLayout(false);
        this->tabControl1->ResumeLayout(false);
        this->ResumeLayout(true);

        // Re-verify tab widths against final ClientSize
        this->tabControl1->FitTabItemSize();
        this->tabControl1->Invalidate();
    }

    void DlgSettings::DlgSettings_Load(System::Object^ sender, System::EventArgs^ e) {
        const MEXSettings& s = MEXSettings::Get();

        // textures
        switch (s.extraction.textureFormat) {
            case MEXSettings::Extraction::TexFormat::Dds: {
                this->radioTexAsDDS->Checked = true;
            } break;
            case MEXSettings::Extraction::TexFormat::LegacyDds: {
                this->radioTexAsLegacyDDS->Checked = true;
            } break;
            case MEXSettings::Extraction::TexFormat::Tga: {
                this->radioTexAsTGA->Checked = true;
            } break;
            case MEXSettings::Extraction::TexFormat::Png: {
                this->radioTexAsPNG->Checked = true;
            } break;
        }

        mSuppressTexMipEvents = true;
        auto T = gcnew System::Func<String^, String^, String^>(&MetroEXControls::UiStrings::T);
        this->lblTexMipMode->Text = T(L"Mipmap mode:", L"Режим mipmap:");
        this->cmbTexMipMode->Items->Clear();
        this->cmbTexMipMode->Items->AddRange(gcnew cli::array<Object^>(3) {
            T(L"Highest mipmap (default)", L"Максимальный (по умолчанию)"),
            T(L"Selected mipmap only", L"Только выбранный mipmap"),
            T(L"All mipmaps (full chain)", L"Все mipmap'ы (цепочка)")
        });
        if (s.extraction.textureExportAllMips) {
            this->cmbTexMipMode->SelectedIndex = 2;
        } else if (s.extraction.textureExportSelectedMipOnly) {
            this->cmbTexMipMode->SelectedIndex = 1;
        } else {
            this->cmbTexMipMode->SelectedIndex = 0;
        }
        this->chkTexExportFallbackLower->Checked = s.extraction.textureExportFallbackLowerMip;
        this->chkTexRawFolderInclude->Checked = s.extraction.rawExportIncludeTextures;

        // models
        switch (s.extraction.modelFormat) {
            case MEXSettings::Extraction::MdlFormat::Obj: {
                this->radioMdlAsOBJ->Checked = true;
            } break;
            case MEXSettings::Extraction::MdlFormat::Fbx: {
                this->radioMdlAsFBX->Checked = true;
            } break;
        }

        this->chkMdlExportAnims->Checked = s.extraction.modelSaveWithAnims;
        this->chkMdlSaveWithTextures->Checked = s.extraction.modelSaveWithTextures;
        this->chkMdlExcludeCollision->Checked = s.extraction.modelExcludeCollision;
        this->chkMdlSaveSurfaceTextures->Checked = s.extraction.modelSaveSurfaceSet;
        this->chkMdlExportLods->Checked = s.extraction.modelSaveLods;

        // sounds
        switch (s.extraction.soundFormat) {
            case MEXSettings::Extraction::SndFormat::Ogg: {
                this->radioSndAsOGG->Checked = true;
            } break;
            case MEXSettings::Extraction::SndFormat::Wav: {
                this->radioSndAsWAV->Checked = true;
            } break;
        }

        // stuff
        this->chkExportAskEveryTime->Checked = s.extraction.askEveryTime;

        // mcp & studio ui
        this->chkMcpEnabled->Checked = s.mcp.enabled;
        this->chkMcpAutoStart->Checked = s.mcp.autoStart;
        this->txtMcpPort->Text = s.mcp.port.ToString();
        this->lblMcpEndpointHint->Text = String::Format(L"Endpoint: http://127.0.0.1:{0}/mcp  (Headless: --mcp-stdio)", s.mcp.port);
        this->chkDeepCollapseTree->Checked = s.ui.deepCollapseTree;
        this->chkLogUserActions->Checked = s.ui.logUserActions;
        this->chkWriteSessionLog->Checked = s.ui.writeSessionLogFile;
        this->chkAutoSwitchObjectsToTextures->Checked = s.ui.autoSwitchObjectsToTextures;
        this->chkUseMetroArchiveIcons->Checked = s.ui.useMetroArchiveIcons;
        this->chkUseNixieTelemetry->Checked = s.ui.useNixieTelemetry;

        // UI Language & Scale combos
        this->cmbUiLanguage->SelectedIndex = (s.ui.uiLanguage == "ru" || s.ui.uiLanguage == "RU") ? 0 : 1;
        {
            int scaleIdx = (s.ui.uiScalePct - 50) / 25;
            if (scaleIdx < 0) scaleIdx = 0;
            if (scaleIdx > 4) scaleIdx = 4;
            this->cmbUiScale->SelectedIndex = scaleIdx;
        }

        // Apply active EN / RU localization
        this->Text = T(L"MetroEX: Settings", L"MetroEX: Настройки");
        this->tabPageExport->Text = T(L"Export options", L"Параметры экспорта");
        this->tabPageAnims->Text = T(L"Animations & FaceFX", L"Анимации и FaceFX");
        this->tabPageSound->Text = T(L"Audio", L"Звук");
        this->tabPageMcp->Text = T(L"Studio & MCP", L"Студия и MCP");
        this->groupBox1->Text = T(L"Textures options:", L"Текстуры:");
        this->radioTexAsDDS->Text = T(L"Export as DDS", L"Экспорт в DDS");
        this->radioTexAsLegacyDDS->Text = T(L"Export as legacy DDS", L"Экспорт в Legacy DDS");
        this->radioTexAsTGA->Text = T(L"Export as TGA", L"Экспорт в TGA");
        this->radioTexAsPNG->Text = T(L"Export as PNG", L"Экспорт в PNG");
        this->chkTexExportFallbackLower->Text = T(L"Fallback to lower if missing", L"Заменять на меньший,\nесли больший отсутствует");
        this->chkTexRawFolderInclude->Text = T(L"Raw folder export: include textures", L"Сырой экспорт: включать текстуры");
        this->grpFolderAndGeneral->Text = T(L"Folder Export & General:", L"Экспорт папок и общее:");

        // 4A _bump conversion labels & localized combo items
        mSuppressTexMipEvents = true;
        this->lblTexBumpSectionTitle->Text = T(L"4A _BUMP -> NORMAL & PBR", L"4A _BUMP -> NORMAL И PBR");
        this->lblTexBumpHowItWorks->Text = T(L"How does this work?", L"Как это работает?");
        this->lblTexBumpHelpTitle->Text = T(
            L"How 4A _bump -> Normal & PBR Conversion Works",
            L"Как работает конвертация 4A _bump -> Normal & PBR");
        this->lblTexBumpMode->Text = T(L"4A _bump:", L"4A _bump:");
        this->cmbTexBumpMode->Items->Clear();
        this->cmbTexBumpMode->Items->AddRange(gcnew cli::array<Object^>(4) {
            T(L"Normal + PBR maps (recommended)", L"Normal + PBR карты (рекомендуется)"),
            T(L"Normal Map only (_normal)", L"Только Normal Map (_normal)"),
            T(L"Normal + PBR + raw 4A _bump", L"Normal + PBR + исходный 4A _bump"),
            T(L"Raw 4A _bump only (no conversion)", L"Только исходный 4A _bump (без конвертации)")
        });
        {
            int bIdx = scast<int>(s.extraction.bumpExportMode);
            if (bIdx < 0 || bIdx > 3) bIdx = 0;
            this->cmbTexBumpMode->SelectedIndex = bIdx;
        }

        this->lblTexNormalConv->Text = T(L"Normal Y:", L"Нормали Y:");
        this->cmbTexNormalConvention->Items->Clear();
        this->cmbTexNormalConvention->Items->AddRange(gcnew cli::array<Object^>(2) {
            T(L"OpenGL (+Y: Blender, Maya, Unity)", L"OpenGL (+Y: Blender, Maya, Unity)"),
            T(L"DirectX (-Y: Unreal, 3ds Max, 4A)", L"DirectX (-Y: Unreal, 3ds Max, 4A)")
        });
        this->cmbTexNormalConvention->SelectedIndex = (s.extraction.normalMapConvention == NormalMapConvention::DirectX) ? 1 : 0;

        this->lblTexNormalStrength->Text = T(L"Strength:", L"Сила:");
        this->cmbTexNormalStrength->Items->Clear();
        this->cmbTexNormalStrength->Items->AddRange(gcnew cli::array<Object^>(6) {
            L"50%", L"75%", T(L"100% (4A)", L"100% (4A)"), L"125%", L"150%", L"200%"
        });
        {
            int bestIdx = 2;
            int bestDiff = INT_MAX;
            for (int i = 0; i < 6; ++i) {
                int diff = std::abs(s.extraction.bumpNormalStrengthPct - kNormalStrengthSteps[i]);
                if (diff < bestDiff) {
                    bestDiff = diff;
                    bestIdx = i;
                }
            }
            this->cmbTexNormalStrength->SelectedIndex = bestIdx;
        }

        this->lblTexRoughnessMode->Text = T(L"Roughness:", L"Roughness:");
        this->cmbTexRoughnessFormula->Items->Clear();
        this->cmbTexRoughnessFormula->Items->AddRange(gcnew cli::array<Object^>(2) {
            T(L"PBR calibrated (R + G — matte-safe)", L"PBR-калиброванная (R + G — матовый бетон)"),
            T(L"Strict channel invert (1 - R, ignore G)", L"Строгая инверсия (1 - R, без учёта G)")
        });
        this->cmbTexRoughnessFormula->SelectedIndex = (s.extraction.roughnessFormula == RoughnessFormula::StrictInvertR) ? 1 : 0;

        this->lblTexPbrMaps->Text = T(L"PBR maps:", L"PBR-карты:");
        this->chkTexPbrRoughness->Text = T(L"Roughness", L"Roughness");
        this->chkTexPbrSpecular->Text = T(L"Specular (G)", L"Specular (G)");
        this->chkTexPbrHeight->Text = T(L"Height (A)", L"Height (A)");
        this->chkTexPbrRoughness->Checked = s.extraction.pbrExportRoughness;
        this->chkTexPbrSpecular->Checked = s.extraction.pbrExportSpecular;
        this->chkTexPbrHeight->Checked = s.extraction.pbrExportHeight;
        mSuppressTexMipEvents = false;
        this->UpdateTexBumpUiState();

        this->groupBox2->Text = T(L"Models options:", L"Модели:");
        this->radioMdlAsOBJ->Text = T(L"Export as OBJ", L"Экспорт в OBJ");
        this->radioMdlAsFBX->Text = T(L"Export as FBX", L"Экспорт в FBX");
        this->chkMdlExportAnims->Text = T(L"Export animations", L"Экспортировать анимации");
        this->btnJumpAnimSettings->Text = T(L"Animations & FaceFX ->", L"Настроить анимации ->");
        this->chkMdlSaveWithTextures->Text = T(L"Save with textures", L"Сохранять текстуры");
        this->chkMdlExcludeCollision->Text = T(L"Exclude collision geometry", L"Исключить коллизию");
        this->chkMdlSaveSurfaceTextures->Text = T(L"Save all surface textures", L"Все карты поверхности");
        this->chkMdlExportLods->Text = T(L"Export lods", L"Экспортировать LOD");

        mSuppressTexMipEvents = true;
        this->lblMdlScaleMode->Text = T(L"Scale:", L"Масштаб:");
        this->cmbMdlScaleMode->Items->Clear();
        this->cmbMdlScaleMode->Items->AddRange(gcnew cli::array<Object^>(3) {
            T(L"1:1 Meters (Blender, Unity, Godot)", L"1:1 Метры (Blender, Unity, Godot)"),
            T(L"x100 Centimeters (Unreal, Maya, 3ds Max)", L"×100 Сантиметры (Unreal, Maya, 3ds Max)"),
            T(L"x10 Legacy (old MetroEX)", L"×10 Legacy (старый MetroEX)")
        });
        {
            int smIdx = scast<int>(s.extraction.modelScaleMode);
            if (smIdx < 0 || smIdx > 2) smIdx = 0;
            this->cmbMdlScaleMode->SelectedIndex = smIdx;
        }
        this->chkMdlRelativeTexPaths->Text = T(L"Relative texture paths", L"Относительные пути текстур");
        this->chkMdlExportLocators->Text = T(L"Locators (loc_*) && aux_bones (FBX)", L"Локаторы (loc_*) и aux-кости (FBX)");
        this->chkMdlApplyBaseFacePose->Text = T(L"Apply character face pose (Chunk 34)", L"Базовая поза лица NPC (Chunk 34)");
        this->chkMdlExportUv1AndVao->Text = T(L"UV1 && Vertex AO (VAO) in FBX", L"UV1 и Vertex AO (VAO) в FBX");
        this->chkMdlBakePoseToObj->Text = T(L"Bake current viewport pose to OBJ", L"Запечь текущую позу в OBJ");
        this->chkMdlFolderSkipAuxMesh->Text = T(L"Skip raw .mesh on folder convert", L"Пропускать сырые .mesh в папках");
        this->chkMdlRelativeTexPaths->Checked = s.extraction.modelRelativeTexPaths;
        this->chkMdlExportLocators->Checked = s.extraction.modelExportLocators;
        this->chkMdlApplyBaseFacePose->Checked = s.extraction.modelApplyBaseFacePose;
        this->chkMdlExportUv1AndVao->Checked = s.extraction.modelExportUv1AndVao;
        this->chkMdlBakePoseToObj->Checked = s.extraction.modelBakePoseToObj;
        this->chkMdlFolderSkipAuxMesh->Checked = s.extraction.folderSkipAuxMeshFiles;
        this->lblMdlFolderAttachments->Text = T(L"Model attachments:", L"Аттачи моделей:");
        this->cmbMdlFolderAttachments->Items->Clear();
        this->cmbMdlFolderAttachments->Items->AddRange(gcnew cli::array<Object^>(4) {
            T(L"Off (models only)", L"Выкл (только модель)"),
            T(L"Viewport active (or default) -> <model>_attachments\\", L"Как во вьюпорте (или штатные) -> <модель>_attachments\\"),
            T(L"Default kit -> <model>_attachments\\", L"Штатные по умолчанию -> <модель>_attachments\\"),
            T(L"All compatible -> <model>_attachments\\", L"Все совместимые -> <модель>_attachments\\")
        });
        this->cmbMdlFolderAttachments->SelectedIndex = AttachmentsModeToComboIdx(s.extraction.folderAttachmentsMode);
        this->lblExportThreads->Text = T(L"Parallel export:", L"Многопоточный экспорт:");
        this->cmbExportThreads->Items->Clear();
        this->cmbExportThreads->Items->AddRange(gcnew cli::array<Object^>(7) {
            T(L"Auto (all cores, recommended)", L"Авто (все ядра, рекомендуется)"),
            T(L"1 thread (single-threaded)",    L"1 поток (без ускорения)"),
            T(L"2 threads / workers",           L"2 потока / воркера"),
            T(L"4 threads / workers",           L"4 потока / воркера"),
            T(L"6 threads / workers",           L"6 потоков / воркеров"),
            T(L"8 threads / workers",           L"8 потоков / воркеров"),
            T(L"12 threads / 8 FBX workers",    L"12 потоков / 8 FBX-воркеров")
        });
        {
            static const int kThreadPresets[] = { 0, 1, 2, 4, 6, 8, 12 };
            int sel = 0;
            for (int pi = 0; pi < 7; ++pi) {
                if (s.extraction.exportMaxThreads == kThreadPresets[pi]) { sel = pi; break; }
            }
            if (sel == 0 && s.extraction.exportMaxThreads > 0) {
                if (s.extraction.exportMaxThreads <= 2) sel = 2;
                else if (s.extraction.exportMaxThreads <= 4) sel = 3;
                else if (s.extraction.exportMaxThreads <= 6) sel = 4;
                else if (s.extraction.exportMaxThreads <= 8) sel = 5;
                else sel = 6;
            }
            this->cmbExportThreads->SelectedIndex = sel;
        }
        mSuppressTexMipEvents = false;
        this->UpdateMdlStage2UiState();

        // Stage 4: Animations & FaceFX tab localization + values
        mSuppressTexMipEvents = true;
        this->grpAnimSelection->Text = T(L"Animation Selection & Packaging:", L"Выбор и упаковка анимаций:");
        this->lblAnimPolicy->Text = T(L"Selection rule:", L"Выбор клипов:");
        this->cmbAnimPolicy->Items->Clear();
        this->cmbAnimPolicy->Items->AddRange(gcnew cli::array<Object^>(5) {
            T(L"Current active clip only", L"Только текущая анимация"),
            T(L"Skeleton array profile (or all if <= 150 clips)", L"Профиль массива скелета (или все при <= 150)"),
            T(L"Filtered inspector list", L"Отфильтрованный список инспектора"),
            T(L"Always ask (open clip selector)", L"Всегда спрашивать (открывать выбор)"),
            T(L"All skeleton clips (unrestricted)", L"Весь массив скелета (все клипы)")
        });
        {
            int pIdx = scast<int>(s.extraction.animSelectionPolicy);
            if (pIdx < 0 || pIdx > 4) pIdx = 1;
            this->cmbAnimPolicy->SelectedIndex = pIdx;
        }

        this->lblAnimPackaging->Text = T(L"Packaging:", L"Упаковка FBX:");
        this->cmbAnimPackaging->Items->Clear();
        this->cmbAnimPackaging->Items->AddRange(gcnew cli::array<Object^>(3) {
            T(L"Embed inside model FBX (multi-take)", L"Встроить в FBX модели (multi-take)"),
            T(L"Separate FBX files next to model (<model>@<clip>.fbx)", L"Отдельные FBX рядом (<модель>@<клип>.fbx)"),
            T(L"Separate subfolder (<model>_anims\\)", L"Отдельная подпапка (<модель>_anims\\)")
        });
        {
            int pkIdx = scast<int>(s.extraction.animPackagingMode);
            if (pkIdx < 0 || pkIdx > 2) pkIdx = 0;
            this->cmbAnimPackaging->SelectedIndex = pkIdx;
        }

        this->chkPreserveArchivePaths->Text = T(
            L"Preserve archive folder paths (single models and folders -> unified root)",
            L"Сохранять пути архива (для одиночных моделей и папок в одну корневую папку)");
        this->chkPreserveArchivePaths->Checked = s.extraction.preserveArchivePaths;

        this->chkFolderDedupSkelAnims->Text = T(
            L"Shared _anims_<skeleton>\\ (+ _face\\) folder — skips clips already on disk",
            L"Общая папка _anims_<скелет>\\ (+ _face\\) — пропускает уже выгруженные клипы");
        this->chkFolderDedupSkelAnims->Checked = s.extraction.folderDeduplicateSkeletonAnims;
        this->btnOpenSkelProfiles->Text = T(L"Skeleton Arrays...", L"Массивы скелетов...");

        this->lblAnimContentFilter->Text = T(L"Clip filter:", L"Состав клипов:");
        this->cmbAnimContentFilter->Items->Clear();
        this->cmbAnimContentFilter->Items->AddRange(gcnew cli::array<Object^>(3) {
            T(L"All clips (body -> _anims_, face -> _face\\)", L"Все клипы (тело -> _anims_, лицо -> _face\\)"),
            T(L"Body clips only (exclude face_* / facial)", L"Только тело (без face_* / мимики)"),
            T(L"Facial clips only (face_* / eye deltas)", L"Только лицо (face_* / мимика и моргания)")
        });
        {
            int cfIdx = scast<int>(s.extraction.animClipContentFilter);
            if (cfIdx < 0 || cfIdx > 2) cfIdx = 0;
            this->cmbAnimContentFilter->SelectedIndex = cfIdx;
        }

        this->grpAnimLayers->Text = T(L"Pose Evaluation Layers & Chunk 34:", L"Слои оценки позы и Chunk 34:");
        this->chkAnimInheritVp->Text = T(
            L"Inherit active 3D viewport pose layers when exporting the currently open model",
            L"Наследовать активные слои 3D-вьюпорта при экспорте открытой модели");
        this->chkAnimInheritVp->Checked = s.extraction.animInheritViewportLayers;

        this->lblAnimRootMotion->Text = T(L"Root Motion:", L"Root Motion:");
        this->cmbAnimRootMotion->Items->Clear();
        this->cmbAnimRootMotion->Items->AddRange(gcnew cli::array<Object^>(4) {
            T(L"RawInPlace (engine bone channels only)", L"RawInPlace (только каналы костей)"),
            T(L"LockPosAndTilt (in-place stabilized)", L"LockPosAndTilt (на месте + стабилизация)"),
            T(L"LockPosOnly (in-place, keep lean/tilt)", L"LockPosOnly (на месте, сохранить наклон)"),
            T(L"ApplyXForm (full 4A world locomotion)", L"ApplyXForm (полное смещение 4A в мире)")
        });
        {
            int rmIdx = scast<int>(s.extraction.animRootMotionMode);
            if (rmIdx < 0 || rmIdx > 3) rmIdx = 0;
            this->cmbAnimRootMotion->SelectedIndex = rmIdx;
        }

        this->lblAnimPartition->Text = T(L"Partitions:", L"Разделы скелета:");
        this->cmbAnimPartition->Items->Clear();
        this->cmbAnimPartition->Items->AddRange(gcnew cli::array<Object^>(3) {
            T(L"AutoEngine (4A body/head split)", L"AutoEngine (авто-разделение 4A тело/голова)"),
            T(L"AllRaw (unfiltered channels)", L"AllRaw (все каналы без масок)"),
            T(L"DeltaRetargetFace (additive face retarget)", L"DeltaRetargetFace (ретаргет лица)")
        });
        {
            int ptIdx = scast<int>(s.extraction.animPartitionMode);
            if (ptIdx < 0 || ptIdx > 2) ptIdx = 0;
            this->cmbAnimPartition->SelectedIndex = ptIdx;
        }

        this->chkAnimChunk34->Text = T(L"Chunk 34 motion substitutions", L"Подстановки Chunk 34 модели");
        this->chkAnimChunk34->Checked = s.extraction.animApplyChunk34Subst;
        this->chkAnimFaceDelta->Text = T(L"Additive face_idle_delta blinks", L"Аддитивное моргание face_idle_delta");
        this->chkAnimFaceDelta->Checked = s.extraction.animApplyFaceDelta;
        this->chkAnimDrivenBones->Text = T(L"Evaluate procedural Driven Bones", L"Процедурные кости (Driven Bones)");
        this->chkAnimDrivenBones->Checked = s.extraction.animEvalDrivenBones;
        this->chkAnimHudDelta->Text = T(L"HUD Delta Auto-Base (idle base)", L"HUD Delta Auto-Base (база под дельту)");
        this->chkAnimHudDelta->Checked = s.extraction.animHudDeltaAutoBase;
        this->chkAnimAuxOverlay->Text = T(L"Weapon Aux Partition overlay (magazines)", L"Оверлей доп. партиций (ubludok)");
        this->chkAnimAuxOverlay->Checked = s.extraction.animApplyWeaponAuxOverlay;

        this->grpAnimFaceFX->Text = T(L"FaceFX Facial Speech & Companion Audio:", L"Мимика FaceFX и озвучка:");
        this->lblFaceFxFps->Text = T(L"FaceFX FPS:", L"Частота FaceFX:");
        this->cmbFaceFxFps->Items->Clear();
        this->cmbFaceFxFps->Items->AddRange(gcnew cli::array<Object^>(2) {
            T(L"60 FPS (native FaceFX speech curves, recommended)", L"60 FPS (родная частота FaceFX, рекомендуется)"),
            T(L"30 FPS (compact, matches .m2 body clips)", L"30 FPS (компактно, как клипы тела .m2)")
        });
        this->cmbFaceFxFps->SelectedIndex = (s.extraction.faceFxExportFps == 30) ? 1 : 0;

        this->chkFaceFxLoopBody->Text = T(
            L"When layering FaceFX over body clip: loop body seamlessly to max(body, speech)",
            L"При наложении на клип тела: зацикливать тело на длину речи max(body, FaceFX)");
        this->chkFaceFxLoopBody->Checked = s.extraction.faceFxLoopBodyToSpeech;
        this->chkFaceFxIncludeHeadBone->Text = T(
            L"Include head nods (bip01_head) in FaceFX export (OFF = clean face-only NLA)",
            L"Включать кивки головы (bip01_head) в экспорт FaceFX (ВЫКЛ = чистый NLA лица)");
        this->chkFaceFxIncludeHeadBone->Checked = s.extraction.faceFxIncludeHeadBone;
        this->chkFaceFxExportAudio->Text = T(
            L"Export companion FaceFX voice audio (.ogg/.wav per Sounds setting) next to FBX",
            L"Экспортировать озвучку FaceFX (.ogg/.wav по формату Звуков) рядом с FBX");
        this->chkFaceFxExportAudio->Checked = s.extraction.faceFxExportAudio;
        mSuppressTexMipEvents = false;
        this->UpdateAnimTabUiState();
        this->groupBox3->Text = T(L"Sounds options:", L"Звуки:");
        this->radioSndAsOGG->Text = T(L"Export as OGG", L"Экспорт в OGG");
        this->radioSndAsWAV->Text = T(L"Export as WAV", L"Экспорт в WAV");
        this->btnJumpSoundSettings->Text = T(L"Configure WAV ->", L"Настроить WAV ->");

        // Sound / Audio tab localization + values
        mSuppressTexMipEvents = true;
        this->grpSndFormat->Text = T(L"WAV Format & Engine Presets:", L"Формат WAV и пресеты движков:");
        this->lblSndHeaderHint->Text = T(L"FLOAT32 STUDIO WAV DSP", L"СТУДИЙНЫЙ FLOAT32 WAV DSP");
        this->lblSndHowItWorks->Text = T(L"How does this work?", L"Как это работает?");
        this->lblSndPreset->Text = T(L"Engine preset:", L"Быстрый пресет:");
        this->cmbSndPreset->Items->Clear();
        this->cmbSndPreset->Items->AddRange(gcnew cli::array<Object^>(6) {
            T(L"Original (game native, untouched)", L"Исходный (как в игре, без изменений)"),
            T(L"Unreal / Unity — 3D SFX (48 kHz, Mono, 16-bit, -3 dB)", L"Unreal / Unity — 3D SFX (48 kHz, Моно, 16-bit, -3 dB)"),
            T(L"Blender / Video / Voice (48 kHz, 16-bit, -1 dB)", L"Blender / Видео / Речь (48 kHz, 16-bit, -1 dB)"),
            T(L"Source Engine — 3D SFX (44.1 kHz, Mono, 16-bit, -3 dB)", L"Source Engine — 3D SFX (44.1 kHz, Моно, 16-bit, -3 dB)"),
            T(L"DAW / Mastering (48 kHz, 32-bit Float, raw dynamics)", L"DAW / Монтаж (48 kHz, 32-bit Float, без компрессии)"),
            T(L"Custom", L"Пользовательский")
        });

        this->lblSndSampleRate->Text = T(L"Sample rate:", L"Частота (Hz):");
        this->cmbSndSampleRate->Items->Clear();
        this->cmbSndSampleRate->Items->AddRange(gcnew cli::array<Object^>(4) {
            T(L"Original (keep native .vba rate)", L"Исходная (родная частота .vba)"),
            T(L"48 000 Hz (Unreal, Unity, Blender, film)", L"48 000 Hz (Unreal, Unity, Blender, кино)"),
            T(L"44 100 Hz (Source Engine, CD, legacy)", L"44 100 Hz (Source Engine, CD, универсальная)"),
            T(L"22 050 Hz (compact retro SFX)", L"22 050 Hz (компактные ретро SFX)")
        });
        {
            int srIdx = scast<int>(s.extraction.soundSampleRateMode);
            if (srIdx < 0 || srIdx > 3) srIdx = 0;
            this->cmbSndSampleRate->SelectedIndex = srIdx;
        }

        this->lblSndChannels->Text = T(L"Channels:", L"Каналы:");
        this->cmbSndChannels->Items->Clear();
        this->cmbSndChannels->Items->AddRange(gcnew cli::array<Object^>(3) {
            T(L"Original (keep mono/stereo from .vba)", L"Исходные (как в .vba: моно или стерео)"),
            T(L"Mono — downmix (required for 3D sound in UE/Unity/Source)", L"Моно — downmix (обязательно для 3D-звука UE/Unity/Source)"),
            T(L"Stereo — 2 channels (duplicate mono for video/DAW)", L"Стерео — 2 канала (дублировать моно для видео/DAW)")
        });
        {
            int chIdx = scast<int>(s.extraction.soundChannelMode);
            if (chIdx < 0 || chIdx > 2) chIdx = 0;
            this->cmbSndChannels->SelectedIndex = chIdx;
        }

        this->lblSndBitDepth->Text = T(L"Bit depth:", L"Разрядность:");
        this->cmbSndBitDepth->Items->Clear();
        this->cmbSndBitDepth->Items->AddRange(gcnew cli::array<Object^>(3) {
            T(L"16-bit PCM (universal game standard: UE, Unity, Source, Blender)", L"16-bit PCM (стандарт игр: UE, Unity, Source, Blender)"),
            T(L"24-bit PCM (studio editing & sound design)", L"24-bit PCM (студийный монтаж и саунд-дизайн)"),
            T(L"32-bit IEEE Float (unclipped DAW mastering)", L"32-bit IEEE Float (без клиппинга для DAW)")
        });
        {
            int bdIdx = scast<int>(s.extraction.soundBitDepth);
            if (bdIdx < 0 || bdIdx > 2) bdIdx = 0;
            this->cmbSndBitDepth->SelectedIndex = bdIdx;
        }

        this->grpSndDsp->Text = T(L"Signal Processing (DSP):", L"Обработка сигнала (DSP):");
        this->lblSndNormalize->Text = T(L"Normalization:", L"Нормализация:");
        this->cmbSndNormalize->Items->Clear();
        this->cmbSndNormalize->Items->AddRange(gcnew cli::array<Object^>(4) {
            T(L"Off (keep original game loudness)", L"Выкл (исходная громкость игры)"),
            T(L"Peak -1 dB (loudest clean voice/music, no clipping)", L"Пик -1 dB (максимум громкости без клиппинга)"),
            T(L"Peak -3 dB (recommended headroom for game SFX)", L"Пик -3 dB (рекомендуемый запас для игровых SFX)"),
            T(L"Peak -6 dB (safe headroom for loud stacked gunshots)", L"Пик -6 dB (большой запас под наложение выстрелов)")
        });
        {
            int nmIdx = scast<int>(s.extraction.soundNormalizeMode);
            if (nmIdx < 0 || nmIdx > 3) nmIdx = 0;
            this->cmbSndNormalize->SelectedIndex = nmIdx;
        }

        this->chkSndRemoveDc->Text = T(
            L"Remove DC offset (eliminates low-frequency clicks on start/end)",
            L"Убрать постоянное смещение (DC-offset — убирает щелчки в начале и конце)");
        this->chkSndRemoveDc->Checked = s.extraction.soundRemoveDcOffset;
        this->chkSndTrimSilence->Text = T(
            L"Trim leading/trailing silence (-55 dB; auto-skipped for FaceFX lip-sync)",
            L"Обрезать тишину по краям (-55 dB; для озвучки FaceFX автоматически отключается)");
        this->chkSndTrimSilence->Checked = s.extraction.soundTrimSilence;
        this->SyncSoundPresetComboFromControls();
        mSuppressTexMipEvents = false;
        this->UpdateSoundTabUiState();
        this->chkExportAskEveryTime->Text = T(L"Show this dialog before export", L"Показывать это окно перед экспортом");
        this->btnOK->Text = L"OK";
        this->btnCancel->Text = T(L"Cancel", L"Отмена");

        this->grpUiAppearance->Text = T(L"Interface & Appearance", L"Интерфейс и внешний вид");
        this->lblUiLanguage->Text = T(L"Interface language:", L"Язык интерфейса:");
        this->lblUiScale->Text = T(L"UI Scale (50% - 150%, step 25%):", L"Масштаб интерфейса (50% - 150%, шаг 25%):");
        this->chkUseMetroArchiveIcons->Text = T(
            L"Use Metro archive stencil icons && D-6 terminal art (auto-fallback to Vector)",
            L"Использовать иконки-трафареты и арт терминала из архива Metro");
        this->chkUseNixieTelemetry->Text = T(
            L"Nixie tube digits (Artyom's watch) on Dashboard && 3D viewport bar",
            L"Никси-цифры (часы Артёма) на Дашборде и в нижней полосе 3D-вьюпорта");

        this->grpExplorerBehavior->Text = T(L"Explorer && Audit Log", L"Проводник и журнал аудита");
        this->chkDeepCollapseTree->Text = T(L"Recursively collapse subfolders when collapsing a parent folder", L"Рекурсивно сворачивать подпапки при закрытии папки");
        this->chkAutoSwitchObjectsToTextures->Text = T(
            L"Auto-switch Inspector to Textures tab for objects && 0-anim models",
            L"Автопереключение на «Текстуры» для категории objects и моделей без анимаций");
        this->chkLogUserActions->Text = T(L"Log all user UI actions && auto-attach decisions to Console", L"Логировать все действия в интерфейсе и автоподборы в консоль");
        this->chkWriteSessionLog->Text = T(L"Save rotating session audit logs to _build\\logs\\session_*.log (last 20)", L"Сохранять логи сессий в _build\\logs\\session_*.log (последние 20)");

        this->grpMcpServer->Text = T(L"Embedded Streamable HTTP MCP (localhost only)", L"Встроенный HTTP MCP-сервер (только localhost)");
        this->chkMcpEnabled->Text = T(L"Enable embedded MCP server", L"Включить встроенный MCP-сервер");
        this->chkMcpAutoStart->Text = T(L"Auto-start MCP server on launch", L"Автозапуск MCP-сервера при старте");
        this->lblMcpPort->Text = T(L"Localhost port (1024 - 65535):", L"Локальный порт (1024 - 65535):");

        // Detailed hover tooltips explaining what each setting does, why it's needed, and ON vs OFF behavior
        if (this->mToolTip) {
            // Export tab: Textures
            this->mToolTip->SetToolTip(this->radioTexAsDDS, T(
                L"Export textures as modern DirectX 10+ DDS (preserves BC1/BC3/BC7 compression & mipmaps without re-encoding).",
                L"Сохранять текстуры в современном формате DX10+ DDS.\nСохраняет исходное сжатие BC1/BC3/BC7 и mip-уровни без потери качества."));
            this->mToolTip->SetToolTip(this->radioTexAsLegacyDDS, T(
                L"Export textures as DX9-compatible DDS header (for older Photoshop plugins, 3ds Max, or legacy modding tools).",
                L"Сохранять текстуры со старым заголовком DX9 DDS.\nНужно для совместимости со старыми плагинами Photoshop, 3ds Max и инструментами моддинга."));
            this->mToolTip->SetToolTip(this->radioTexAsTGA, T(
                L"Export textures as uncompressed 32-bit TGA (lossless RGBA, widely supported by 3D/game engines).",
                L"Сохранять текстуры в несжатом 32-битном TGA (RGBA без потерь).\nУдобно для редактирования и импорта в 3D-редакторы."));
            this->mToolTip->SetToolTip(this->radioTexAsPNG, T(
                L"Export textures as lossless compressed PNG (ideal for quick viewing, Photoshop, and Blender).",
                L"Сохранять текстуры в PNG без потерь.\nКомпактный формат, открывается в любом редакторе (Photoshop, Blender и др.)."));
            String^ mipModeTip = T(
                L"Choose which mipmap resolution tiers are exported:\n"
                L"• Highest mipmap (default): exports the best single native resolution.\n"
                L"• Selected mipmap only: exports strictly the tier selected in the Inspector's Textures tab (e.g. 2048).\n"
                L"• All mipmaps (full chain): exports every available VFS mip tier (512, 1024, 2048) as separate files.",
                L"Выбор режима выгрузки mipmap-уровней текстур:\n"
                L"• Максимальный (по умолчанию) — одно лучшее доступное разрешение.\n"
                L"• Только выбранный mipmap — строго размер, выбранный во вкладке «Текстуры» (например 2048).\n"
                L"• Все mipmap'ы (цепочка) — выгрузить все найденные в архиве тиры (512, 1024, 2048) отдельными файлами.");
            this->mToolTip->SetToolTip(this->lblTexMipMode, mipModeTip);
            this->mToolTip->SetToolTip(this->cmbTexMipMode, mipModeTip);
            this->mToolTip->SetToolTip(this->chkTexExportFallbackLower, T(
                L"Applies when 'Selected mipmap only' is chosen.\nON: If a texture lacks e.g. 2048, automatically export the nearest lower tier (1024/512).\nOFF: Skip textures that do not have the exact selected tier.",
                L"Работает в режиме «Только выбранный mipmap».\nВКЛ: если у текстуры нет, например, 2048, подставит ближайший меньший (1024/512).\nВЫКЛ: пропустит текстуры, у которых отсутствует выбранный размер."));
            this->mToolTip->SetToolTip(this->chkTexRawFolderInclude, T(
                L"Applies to 'Extract folder...' (without conversion).\nON (default): include unconverted raw textures (.512c/.1024c/.2048c/.dds) when extracting texture folders, and copy referenced raw model textures into textures\\ when 'Save with textures' is ON.\nOFF: skip all unconverted raw textures during raw folder export.",
                L"Работает при «Извлечь папку...» (без конвертации).\nВКЛ (по умолчанию): выгружать неконвертированные сырые текстуры (.512c/.1024c/.2048c/.dds) из папок текстур, а при экспорте папок моделей с включённой галочкой «Сохранять текстуры» — подтягивать их сырые текстуры в подпапку textures\\.\nВЫКЛ: пропускать все неконвертированные текстуры при сыром экспорте папок."));

            String^ bumpModeTip = T(
                L"What it is: Metro 2033 / Last Light Redux _bump files are NOT standard normal maps — 4A Engine packs R=scurve (highlight sharpness), G=gloss (specular mask), B=0, A=height.\n"
                L"What it does: automatically converts height (A) + *_bump.bin bump_height into a ready-to-use tangent-space Normal Map (_normal) and unpacks PBR maps (_roughness, _specular, _height).\n"
                L"Why modes exist:\n"
                L"- Normal + PBR (recommended): clean set for Blender / Unreal / 3ds Max / Substance.\n"
                L"- Normal only: lightweight export of _normal without extra PBR maps.\n"
                L"- Normal + PBR + raw _bump: also saves the original untouched 4A _bump alongside.\n"
                L"- Raw 4A _bump only: leaves _bump untouched for 4A SDK / Metro modding.",
                L"Что это: файлы *_bump в Metro 2033 / Last Light Redux — НЕ обычные карты нормалей, а 4A-упаковка (R=scurve/резкость блика, G=gloss/маска блика, B=0, A=карта высот).\n"
                L"Что делает: автоматически переводит высоту (A) с учётом авторского bump_height из *_bump.bin в готовую tangent-space карту нормалей (_normal) и распаковывает PBR-карты (_roughness, _specular, _height).\n"
                L"Зачем нужны режимы:\n"
                L"- Normal + PBR (рекомендуется): готовый набор для Blender / Unreal / 3ds Max / Substance.\n"
                L"- Только Normal Map: выгружает только _normal без лишних PBR-карт.\n"
                L"- Normal + PBR + исходный _bump: дополнительно сохраняет рядом оригинальный 4A _bump.\n"
                L"- Только исходный 4A _bump: без конвертации, для 4A SDK и моддинга Metro.");
            this->mToolTip->SetToolTip(this->lblTexBumpMode, bumpModeTip);
            this->mToolTip->SetToolTip(this->cmbTexBumpMode, bumpModeTip);

            String^ normConvTip = T(
                L"What it is: vertical (green channel Y) axis orientation of generated Tangent-Space Normal Maps.\n"
                L"What it does: flips the green channel (ny = +dH/dV vs -dH/dV) to match your target 3D app.\n"
                L"Why it exists: 3D software disagrees on whether +Green points UP or DOWN; picking the wrong one makes raised rivets/cracks look inverted (carved inward) under lighting:\n"
                L"- OpenGL (+Y, recommended): Blender, Maya, Unity, Godot, Cinema 4D.\n"
                L"- DirectX (-Y): Unreal Engine, 3ds Max, Substance Painter, 4A Engine.",
                L"Что это: направление зелёного канала (оси Y) в генерируемой карте нормалей (Tangent-Space Normal Map).\n"
                L"Что делает: задаёт знак вертикального градиента (зелёный вверх или вниз) под ваш 3D-редактор.\n"
                L"Почему это есть: разные движки по-разному читают зелёный канал; при неверном выборе выпуклые заклёпки и рельеф выглядят вдавленными под светом:\n"
                L"- OpenGL (+Y, рекомендуется): Blender, Maya, Unity, Godot, Cinema 4D.\n"
                L"- DirectX (-Y): Unreal Engine, 3ds Max, Substance Painter, 4A Engine.");
            this->mToolTip->SetToolTip(this->lblTexNormalConv, normConvTip);
            this->mToolTip->SetToolTip(this->cmbTexNormalConvention, normConvTip);

            String^ normStrTip = T(
                L"Multiplier applied on top of each texture's authored bump_height from *_bump.bin (100% = authentic 4A Engine relief depth).",
                L"Множитель глубины рельефа поверх авторского параметра bump_height из *_bump.bin.\n100% (4A) = аутентичная глубина рельефа движка 4A Engine.");
            this->mToolTip->SetToolTip(this->lblTexNormalStrength, normStrTip);
            this->mToolTip->SetToolTip(this->cmbTexNormalStrength, normStrTip);

            String^ roughTip = T(
                L"What it is: formula used to generate the PBR _roughness map from 4A _bump channels R (scurve = specular sharpness) and G (gloss = specular intensity mask).\n"
                L"What it does & why both modes exist:\n"
                L"- PBR calibrated (R + G, recommended): smoothness = R * clamp(0.25 + 0.75 * sqrt(G), 0, 1), roughness = 1 - smoothness. In 4A Engine, matte concrete often keeps mid-gray R while suppressing shine via near-zero G (~12/255). This mode ensures matte materials look naturally matte in Blender/Unreal even if you do NOT connect _specular, while metal/glass stay glossy. Pure G is still saved losslessly to _specular.\n"
                L"- Strict channel invert (1 - R): roughness = 255 - R, completely ignoring G. 100% lossless & reversible for custom pipelines where you ALWAYS wire _specular (G) alongside _roughness (without _specular, matte walls may look too shiny).",
                L"Что это: формула расчёта PBR-карты _roughness из 4A-каналов R (scurve — резкость блика) и G (gloss — маска интенсивности блика).\n"
                L"Что делает и почему есть два варианта:\n"
                L"- PBR-калиброванная (R + G, рекомендуется): smoothness = R * clamp(0.25 + 0.75 * sqrt(G), 0, 1), roughness = 1 - smoothness. В Metro матовый бетон часто имеет ненулевой R, а блик глушится малым G (~12/255). Этот режим делает бетон и ткань естественно матовыми в Blender/Unreal даже без подключения _specular, сохраняя чёткий блик на металле и стекле. Чистый G всё равно сохраняется без потерь в _specular.\n"
                L"- Строгая инверсия (1 - R): roughness = 255 - R, полностью без учёта G. 100% обратимая поканальная выгрузка для пайплайнов, где _specular (G) всегда подключается отдельно (без _specular матовые стены могут выглядеть «пластиковыми»).");
            this->mToolTip->SetToolTip(this->lblTexRoughnessMode, roughTip);
            this->mToolTip->SetToolTip(this->cmbTexRoughnessFormula, roughTip);

            this->mToolTip->SetToolTip(this->chkTexPbrRoughness, T(
                L"Export <name>_roughness.<ext> (grayscale PBR Roughness map computed using the selected Roughness formula).",
                L"Выгружать <имя>_roughness.<ext> — чёрно-белую PBR-карту шероховатости (по выбранной формуле выше)."));
            this->mToolTip->SetToolTip(this->chkTexPbrSpecular, T(
                L"Export <name>_specular.<ext> — lossless direct G (gloss / specular intensity mask) channel from 4A _bump.",
                L"Выгружать <имя>_specular.<ext> — прямой канал G (маска интенсивности блика / gloss) из 4A _bump без потерь."));
            this->mToolTip->SetToolTip(this->chkTexPbrHeight, T(
                L"Export <name>_height.<ext> — lossless direct A (height / displacement) channel from 4A _bump.",
                L"Выгружать <имя>_height.<ext> — прямой канал A (карта высот / displacement) из 4A _bump без потерь."));
            String^ helpBtnTip = T(
                L"Open an inline guide explaining how 4A _bump textures work and what each PBR map does (click again or press Esc to close).",
                L"Открыть встроенную справку простым языком: откуда берутся Normal / Roughness / Specular / Height и какую настройку выбрать (Esc или повторный клик закрывают).");
            this->mToolTip->SetToolTip(this->lblTexBumpHowItWorks, helpBtnTip);
            this->mToolTip->SetToolTip(this->btnTexBumpHelp, helpBtnTip);

            // Export tab: Models
            this->mToolTip->SetToolTip(this->radioMdlAsOBJ, T(
                L"Export models as Wavefront OBJ + MTL (static geometry & UVs only, no skeleton or animations).",
                L"Экспорт 3D-моделей в Wavefront OBJ + MTL.\nПодходит для статики; скелет и анимации в OBJ не сохраняются."));
            this->mToolTip->SetToolTip(this->radioMdlAsFBX, T(
                L"Export models as Autodesk FBX (full support for skeleton, skin weights, and animations for Blender/Maya/Unreal).",
                L"Экспорт 3D-моделей в Autodesk FBX.\nСохраняет скелет, привязку весов и анимации — лучший выбор для Blender, Maya, 3ds Max и Unreal."));
            this->mToolTip->SetToolTip(this->chkMdlExportAnims, T(
                L"ON: Include skeleton animations when exporting FBX models.\nOFF: Export only the rigged mesh in bind pose (much faster).",
                L"Что делает: включает экспорт анимаций при сохранении FBX.\nВКЛ: модель выгружается вместе с анимациями.\nВЫКЛ: только меш и скелет в bind-позе (экспорт намного быстрее)."));
            this->mToolTip->SetToolTip(this->btnJumpAnimSettings, T(
                L"Jump to the 'Animations & FaceFX' tab to configure packaging (embedded vs separate FBX), skeleton array profiles, Root Motion, pose layers, and FaceFX.",
                L"Перейти на вкладку «Анимации и FaceFX» для выбора упаковки FBX (встроенные / отдельные файлы), профилей скелетов, Root Motion, слоёв позы и FaceFX."));

            // Animations & FaceFX tab tooltips
            String^ animPolTip = T(
                L"Determines which animation clips are exported when 'Export animations' is ON during model or folder export:\n"
                L"- Current active clip only: exports only the single clip selected in the 3D viewport.\n"
                L"- Skeleton array profile (recommended): uses your saved Folder/Clip profile for each .skeleton.bin. If no profile exists yet, small skeletons (<= 150 clips) export all automatically, while huge skeletons (> 150 clips, like human.skeleton.bin with 4,045 clips) open the selector dialog.\n"
                L"- Filtered inspector list: exports the exact clips currently visible in the Motions tab.\n"
                L"- Always ask: opens the deterministic Animation Selector before every model export.\n"
                L"- All skeleton clips: exports every clip in the skeleton array unconditionally.",
                L"Определяет, какие именно клипы выгружаются при включённой галочке «Экспортировать анимации» для модели или папки:\n"
                L"• Только текущая анимация — один клип, выбранный во вьюпорте.\n"
                L"• Профиль массива скелета (рекомендуется) — использует ваш сохранённый профиль папок/клипов для данного .skeleton.bin. Если профиля ещё нет: до 150 клипов выгружаются все сразу, а на крупных массивах (> 150, например human.skeleton.bin с 4 045 клипами) открывается окно выбора.\n"
                L"• Отфильтрованный список инспектора — ровно то, что сейчас видно на вкладке «Анимации».\n"
                L"• Всегда спрашивать — открывать окно выбора перед каждым экспортом модели.\n"
                L"• Весь массив скелета — выгрузить абсолютно все клипы скелета без ограничений.");
            this->mToolTip->SetToolTip(this->lblAnimPolicy, animPolTip);
            this->mToolTip->SetToolTip(this->cmbAnimPolicy, animPolTip);

            String^ animPkgTip = T(
                L"How exported animations are packaged on disk:\n"
                L"- Embed inside model FBX: multi-take AnimationStacks inside the model .fbx.\n"
                L"- Separate FBX files next to model: <model>@<clip>.fbx right beside the model.\n"
                L"- Separate subfolder: clean <model>_anims\\<clip>.fbx subfolder.",
                L"Способ упаковки экспортируемых анимаций на диск:\n"
                L"• Встроить в FBX модели — несколько AnimationStack (тейков) внутри одного .fbx.\n"
                L"• Отдельные FBX рядом — файлы <модель>@<клип>.fbx в той же папке.\n"
                L"• Отдельная подпапка — аккуратная папка <модель>_anims\\<клип>.fbx.");
            this->mToolTip->SetToolTip(this->lblAnimPackaging, animPkgTip);
            this->mToolTip->SetToolTip(this->cmbAnimPackaging, animPkgTip);

            this->mToolTip->SetToolTip(this->chkPreserveArchivePaths, T(
                L"Unified archive-mirror export layout for BOTH single models and folders.\n"
                L"ON: Choose ONE root export folder (e.g. D:\\MetroExport) and MetroEX automatically recreates each asset's archive path (e.g. D:\\MetroExport\\meshes\\actors\\characters\\34_han\\34_han.fbx) with its own textures beside it, while placing shared animations once in D:\\MetroExport\\_anims_<skeleton>\\.\n"
                L"Ideal for exporting 4+ individual characters from different folders into one Blender workspace without duplicating shared animations.\n"
                L"OFF (default): classic behavior — Save File dialog for single models; flat subfolder for folder export.",
                L"Единая структура экспорта с сохранением путей архива — работает и для ОДИНОЧНЫХ моделей, и для ПАПОК.\n"
                L"ВКЛ: выбираете ОДНУ корневую папку (например D:\\MetroExport), и MetroEX сам раскладывает каждую модель по её пути в архиве (D:\\MetroExport\\meshes\\actors\\characters\\34_han\\34_han.fbx) с её текстурами рядом, а общие анимации складывает в D:\\MetroExport\\_anims_<скелет>\\.\n"
                L"Идеально, чтобы выгрузить 4 разных персонажей из разных папок в один проект Blender без дублей анимаций.\n"
                L"ВЫКЛ (по умолчанию): классический выбор файла (Save As) для одиночной модели и плоская структура для папки."));

            this->mToolTip->SetToolTip(this->chkFolderDedupSkelAnims, T(
                L"Disk-aware shared animation library (applies to folder exports and single models when 'Preserve archive paths' is ON + Separate FBX packaging).\n"
                L"ON (recommended): models sharing the same .skeleton.bin write shared body clips ONCE into _anims_<skeleton>\\ (0 facial curves!) and shared facial .m2 clips into _anims_<skeleton>\\_face\\ (0 body curves, DeltaRetargetFace, neutral skeleton bind pose). Any clip already present on disk is instantly skipped! Static 1-frame character poses (face_idle_*) are skipped automatically; model-specific Chunk 34 substitutions stay beside each model.",
                L"Умная общая библиотека анимаций с проверкой диска (работает для папок и для одиночных моделей при включённой «Сохранять пути архива» в режиме отдельных FBX).\n"
                L"ВКЛ (рекомендуется): модели на одном .skeleton.bin пишут общие клипы тела ОДИН раз в _anims_<скелет>\\ (0 лишних лицевых кривых!), а общую мимику .m2 — в _anims_<скелет>\\_face\\ (0 кривых тела, режим DeltaRetargetFace, чистая bind-поза). Уже существующие на диске файлы мгновенно пропускаются! Статичные позы лиц чужих NPC (face_idle_*) отфильтровываются автоматически; уникальные подмены Chunk 34 остаются рядом с моделью."));

            String^ contentFilterTip = T(
                L"Filters which clip categories from the skeleton array are exported:\n"
                L"• All clips: body motions + facial .m2 clips (routed cleanly into _face\\ when using shared library).\n"
                L"• Body clips only: excludes all face_* / facial .m2 clips (keeps only body/weapon/HUD animations).\n"
                L"• Facial clips only: exports only facial .m2 clips (blinks, face_death, face_pain, delta eyes).",
                L"Фильтрует категории клипов из массива скелета при экспорте:\n"
                L"• Все клипы — анимации тела + лицевые клипы .m2 (в общей библиотеке мимика уходит в подпапку _face\\).\n"
                L"• Только тело — исключает все face_* / лицевые клипы .m2 (оставляет только тело/оружие/HUD).\n"
                L"• Только лицо — экспортирует только лицевые .m2 (моргания face_idle_delta, face_death, эмоции).");
            this->mToolTip->SetToolTip(this->lblAnimContentFilter, contentFilterTip);
            this->mToolTip->SetToolTip(this->cmbAnimContentFilter, contentFilterTip);
            this->mToolTip->SetToolTip(this->btnOpenSkelProfiles, T(
                L"Open the Archive Skeleton Array Editor to browse all .skeleton.bin arrays in the archive (human, hand_sviter, weapons, mutants) and configure reusable clip selection profiles.",
                L"Открыть редактор массивов скелетов архива: просмотр всех .skeleton.bin (люди, HUD-руки, оружие, мутанты) и настройка сохранённых профилей выбора папок и клипов."));
            this->mToolTip->SetToolTip(this->lblSkelProfilesSummary, T(
                L"Shows how many .skeleton.bin arrays currently have saved clip selection profiles in settings.mex.",
                L"Показывает, для скольких скелетных массивов (.skeleton.bin) сейчас сохранены профили выбора в settings.mex."));

            this->mToolTip->SetToolTip(this->chkAnimInheritVp, T(
                L"ON (recommended): when exporting the model currently open in the 3D viewport, automatically inherit your live viewport Root Motion, Partition, Chunk 34, Face Delta, HUD Auto-Base, and FaceFX toggles so FBX matches the screen 1:1.",
                L"ВКЛ (рекомендуется): при экспорте открытой во вьюпорте модели автоматически подхватывать живые переключатели вьюпорта (Root Motion, разделы, Chunk 34, моргание, HUD Auto-Base, FaceFX), чтобы FBX на 100% совпадал с экраном."));
            String^ rmTip = T(
                L"Controls how 4A Engine XForm root locomotion is baked into the exported root bone:\n"
                L"- RawInPlace: bone channels only (character stays at origin).\n"
                L"- LockPosAndTilt: stabilized in-place walk/run cycle.\n"
                L"- LockPosOnly: stays at origin while keeping body tilt/lean.\n"
                L"- ApplyXForm: full 4A Engine world-space translation & yaw rotation.",
                L"Управляет запеканием XForm-смещения корневой кости (Root Motion) в FBX:\n"
                L"• RawInPlace — только локальные каналы костей (на месте).\n"
                L"• LockPosAndTilt — на месте со стабилизацией наклона.\n"
                L"• LockPosOnly — на месте с сохранением наклона корпуса.\n"
                L"• ApplyXForm — полное перемещение и поворот персонажа в мировом пространстве как в игре.");
            this->mToolTip->SetToolTip(this->lblAnimRootMotion, rmTip);
            this->mToolTip->SetToolTip(this->cmbAnimRootMotion, rmTip);

            String^ partTip = T(
                L"Skeleton partition bone mask used during animation sampling:\n"
                L"• AutoEngine (recommended): authentic 4A body ('default') vs head/face ('head') partition split. Body clips emit ZERO facial curves so every character keeps its own Chunk 34 face and FaceFX NLA tracks stack cleanly.\n"
                L"• AllRaw: evaluate every bone channel in the .m2 file unfiltered (useful for debugging raw exports; disables HUD Delta Auto-Base).\n"
                L"• DeltaRetargetFace: retargets non-delta facial .m2 clips (like face_death_0) relative to frame 0 onto the character's face while masking out stale 3ds Max body channels (0 body curves).",
                L"Маска разделов скелета (Partitions) при расчёте анимации:\n"
                L"• AutoEngine (рекомендуется) — аутентичное разделение движка 4A на тело ('default') и голову/лицо ('head'). В клипах тела НЕ создаётся ни одной кривой лица — у всех персонажей сохраняются родные лица Chunk 34 и чисто накладываются NLA-слои FaceFX.\n"
                L"• AllRaw — выгружать все сырые каналы файла .m2 без масок (для диагностики; отключает HUD Delta Auto-Base).\n"
                L"• DeltaRetargetFace — переносит обычные лицевые .m2 (например face_death_0) как дельту поверх лица персонажа и отсекает мусорные каналы тела (0 кривых тела).");
            this->mToolTip->SetToolTip(this->lblAnimPartition, partTip);
            this->mToolTip->SetToolTip(this->cmbAnimPartition, partTip);

            this->mToolTip->SetToolTip(this->chkAnimChunk34, T(
                L"ON (recommended): resolve per-model Chunk 34 motion_substs overrides (e.g. character-specific idle/face animations) exactly like the 4A Engine.\n"
                L"OFF: always play the generic skeleton array clip without character overrides.",
                L"ВКЛ (рекомендуется): применять индивидуальные подстановки анимаций конкретной модели из Chunk 34 (motion_substs) точно как в движке 4A.\n"
                L"ВЫКЛ: всегда брать базовый клип из общего массива скелета без персональных подмен."));
            this->mToolTip->SetToolTip(this->chkAnimFaceDelta, T(
                L"ON: layer the additive face_idle_delta clip (eyelid blinks and micro-expressions) onto body/speech animations.\n"
                L"OFF (default for clean NLA): keep body clips strictly body-only so you can layer face_idle_delta or FaceFX independently in Blender NLA.",
                L"ВКЛ: сразу подмешивать аддитивный слой face_idle_delta (естественное моргание век и микродвижения лица) поверх клипа.\n"
                L"ВЫКЛ (для чистого NLA): оставляет клипы тела без лицевых кривых, чтобы в Blender можно было независимо накладывать face_idle_delta и FaceFX."));
            this->mToolTip->SetToolTip(this->chkAnimDrivenBones, T(
                L"What it is: procedural 'Driven Bones' (twist bones) from 4A Engine (uSkeleton_m.dll / twist.m2) — mainly forearm & wrist twist bones (bip01_l_foretwist, bip01_r_foretwist, shoulder/thigh followers) that have NO keyframes in .m2 files and are computed mathematically from wrist/upper-arm twist angles.\n"
                L"• ON (recommended for Blender/Unreal rendering): MetroEX computes and bakes authentic forearm twist into every FBX keyframe so sleeves and wrists NEVER pinch.\n"
                L"• OFF (for custom riggers): leaves twist bones unbaked so you can attach your own Blender Copy Rotation constraints or Rigify / Unreal Control Rig drivers.",
                L"Что это: процедурные «ведомые» кости (Driven / Twist Bones) движка 4A Engine (из uSkeleton_m.dll / twist.m2) — прежде всего кости скручивания предплечий (bip01_l_foretwist, bip01_r_foretwist) и вспомогательные кости плеч/бёдер. В самих .m2 файлах для них НЕТ ключей — игра вычисляет их математически по повороту кисти.\n"
                L"• ВКЛ (рекомендуется для рендера и анимации в Blender/Unreal): MetroEX сам считает и запекает правильное скручивание в каждый кадр FBX, чтобы рукава и запястья НЕ перекручивались.\n"
                L"• ВЫКЛ (для ручного риггинга): оставляет твист-кости пустыми — нужно, только если вы навешиваете свои констрейнты Copy Rotation / Rigify / Unreal Control Rig."));
            this->mToolTip->SetToolTip(this->chkAnimHudDelta, T(
                L"What it is: first-person weapon & arm recoil/aim animations (flags & 0x40, e.g. recoil, tamerlan, aim_attack) store only small additive deltas rather than full poses.\n"
                L"• ON (recommended): automatically layers the weapon's neutral idle pose underneath additive HUD delta clips so hands and gun never twist inside-out.\n"
                L"• OFF (or when Partition = AllRaw): exports raw additive offsets directly (for engines doing runtime additive blending).",
                L"Что это: HUD-анимации отдачи, прицеливания и стрельбы от 1-го лица (флаг 0x40: recoil, tamerlan, aim_attack) хранят не полную позу, а лишь маленькую аддитивную дельту.\n"
                L"• ВКЛ (рекомендуется): автоматически подкладывает базовую idle-позу оружия под HUD-дельту, чтобы руки и ствол не выворачивались.\n"
                L"• ВЫКЛ (недоступно при Partition = AllRaw): выгружает сырую дельту без базовой позы (для игровых движков с runtime-аддитивным блендингом)."));
            this->mToolTip->SetToolTip(this->chkAnimAuxOverlay, T(
                L"What it is: some weapons in Metro split reload animations into TWO parallel .m2 files on different skeleton partitions — the main weapon/hands clip + an auxiliary clip for moving magazines/clips (classic example: Bastard gun 'ubludok' plays ubludok_oboyma_reload_0 on bone_magazin in parallel with the reload).\n"
                L"• ON (recommended): automatically finds and composites the auxiliary partition clip so the magazine/strip feeds and ejects in exact sync with the reload.\n"
                L"• OFF: exports only the primary weapon clip (magazine stays frozen unless animated separately).",
                L"Что это: у части оружия в Metro перезарядка разделена в движке на ДВА параллельных .m2 клипа на разных партициях скелета — основной клип оружия/рук и дополнительный клип для движения обоймы/магазина (классический пример — «Ублюдок»: клип ubludok_oboyma_reload_0 двигает кость обоймы bone_magazin параллельно основной перезарядке).\n"
                L"• ВКЛ (рекомендуется): автоматически находит и накладывает клип доп. партиции — обойма/магазин движутся синхронно с руками.\n"
                L"• ВЫКЛ: экспортируется только основной клип (обойма остаётся неподвижной)."));

            String^ fxFpsTip = T(
                L"Keyframe sampling rate for FaceFX facial speech export:\n- 60 FPS (recommended): preserves crisp lip-sync plosives & fast phonemes.\n- 30 FPS: smaller FBX matching standard .m2 motion rate.",
                L"Частота сэмплирования ключей при экспорте мимики FaceFX:\n• 60 FPS (рекомендуется) — точная синхронизация губ и быстрых согласных.\n• 30 FPS — более компактный FBX на частоте обычных клипов .m2.");
            this->mToolTip->SetToolTip(this->lblFaceFxFps, fxFpsTip);
            this->mToolTip->SetToolTip(this->cmbFaceFxFps, fxFpsTip);
            this->mToolTip->SetToolTip(this->chkFaceFxLoopBody, T(
                L"ON (recommended): when exporting FaceFX speech layered over a shorter body clip (e.g. 2s idle + 6s speech), exports full 6s duration looping the body animation seamlessly.",
                L"ВКЛ (рекомендуется): при наложении длинной речи FaceFX поверх короткой позы тела (например idle 2с + речь 6с) итоговый клип будет длиной max(тело, речь) с бесшовным зацикливанием тела."));
            this->mToolTip->SetToolTip(this->chkFaceFxIncludeHeadBone, T(
                L"Controls whether FaceFX procedural head nods (bip01_head) are written into exported FaceFX animations.\n"
                L"• OFF (recommended for Blender NLA): exports ONLY facial bones (bn_*) — zero head/body curves! You can freely stack FaceFX speech over ANY walking, aiming, or dialogue body animation without locking head turns.\n"
                L"• ON: also bakes FaceFX head-nod curves onto bip01_head (overrides the body clip's head rotation in NLA unless blended).",
                L"Определяет, записывать ли процедурные кивки головы FaceFX (кость bip01_head) в экспортируемый FBX мимики.\n"
                L"• ВЫКЛ (рекомендуется для Blender NLA): экспортируются ТОЛЬКО лицевые кости (bn_*) — 0 кривых головы и тела! Речь идеально накладывается поверх любой ходьбы или жестикуляции, не перебивая повороты головы из клипа тела.\n"
                L"• ВКЛ: дополнительно запекает кивки головы на bip01_head (в NLA они будут перекрывать поворот головы из анимации тела)."));
            this->mToolTip->SetToolTip(this->chkFaceFxExportAudio, T(
                L"ON: automatically extract the matching localized voice audio line (.ogg or .wav according to Sounds format) right beside the exported FaceFX FBX for immediate lip-sync timeline alignment in Blender/Unreal.",
                L"ВКЛ: автоматически сохранять рядом с FaceFX FBX соответствующую озвучку реплики (.ogg или .wav по выбранному формату Звуков) для мгновенной синхронизации на таймлайне Blender/Unreal."));
            this->mToolTip->SetToolTip(this->chkMdlSaveWithTextures, T(
                L"ON: Automatically extract all diffuse textures referenced by the exported model.\nOFF: Export geometry only without textures.",
                L"Что делает: автоматически выгружает текстуры вместе с моделью.\nВКЛ: текстуры сохраняются рядом с моделью.\nВЫКЛ: экспортируется только 3D-геометрия."));
            this->mToolTip->SetToolTip(this->chkMdlExcludeCollision, T(
                L"ON: Strip invisible physics collision hulls so only clean visual meshes are exported.\nOFF: Include collision sub-meshes in the exported file.",
                L"Что делает: убирает невидимые физические коллизии из экспортируемой модели.\nВКЛ: в файл попадёт только чистая визуальная геометрия.\nВЫКЛ: коллизионные меши тоже будут включены."));
            this->mToolTip->SetToolTip(this->chkMdlSaveSurfaceTextures, T(
                L"ON: Also export companion surface maps (_normal, _roughness, _specular, _height, or raw _bump per Texture settings above) and link them in FBX/MTL.\nOFF: Export albedo/diffuse texture only.",
                L"Что делает: дополнительно выгружает сопутствующие карты материалов (_normal, _roughness, _specular, _height или сырой _bump по настройкам выше) и привязывает их в FBX/MTL.\nВКЛ: полный набор PBR-текстур.\nВЫКЛ: только основная diffuse/albedo-текстура."));
            this->mToolTip->SetToolTip(this->chkMdlExportLods, T(
                L"ON: Export LOD 1 and LOD 2 simplified meshes alongside LOD 0 (now with full skeleton & normalized skin weights in FBX!).\nOFF: Export only highest-detail LOD 0.",
                L"Что делает: выгружает упрощённые уровни детализации LOD 1 / LOD 2 (в FBX теперь с полным скелетом и весами скиннинга!).\nВКЛ: сохранятся все LOD-уровни.\nВЫКЛ: только максимальная детализация LOD 0."));

            String^ mdlScaleTip = T(
                L"What it is: real-world unit scale written into exported FBX (7.4) and OBJ files (including animations & locators).\n"
                L"- 1:1 Meters (recommended): coordinates in meters with FBX Unit=m. A 1.80m human imports as exact 1.80m in Blender/Unity/Godot; Unreal auto-converts to 180cm.\n"
                L"- x100 Centimeters: coordinates in centimeters with FBX Unit=cm. Native scale for Unreal Engine, Maya & 3ds Max with zero unit conversion.\n"
                L"- x10 Legacy: old MetroEX scale (10x too small in meters) kept only for old scenes/scripts.",
                L"Что это: единицы масштаба координат в экспортируемых FBX (7.4) и OBJ (включая скелет, локаторы и анимации).\n"
                L"- 1:1 Метры (рекомендуется): честные метры и FBX Unit=m. Персонаж 1.80 м открывается ровно как 1.80 м в Blender/Unity/Godot; Unreal сам пересчитает в 180 см.\n"
                L"- ×100 Сантиметры: координаты в сантиметрах и FBX Unit=cm — родной масштаб Unreal Engine, Maya и 3ds Max без пересчёта.\n"
                L"- ×10 Legacy: старый масштаб MetroEX (в 10 раз меньше реального) для совместимости со старыми проектами.");
            this->mToolTip->SetToolTip(this->lblMdlScaleMode, mdlScaleTip);
            this->mToolTip->SetToolTip(this->cmbMdlScaleMode, mdlScaleTip);

            this->mToolTip->SetToolTip(this->chkMdlRelativeTexPaths, T(
                L"ON (recommended): write portable relative texture filenames (e.g. act_hunter_head.png) in FBX & MTL so moving the export folder never breaks texture links.\nOFF: write full absolute drive paths (e.g. D:\\Export\\...).",
                L"Что делает: определяет формат путей к текстурам внутри FBX и .MTL.\nВКЛ (рекомендуется): относительные имена (например act_hunter_head.png) — папку с моделью можно свободно переносить без потери текстур.\nВЫКЛ: полные абсолютные пути с буквой диска (D:\\Export\\...)."));
            this->mToolTip->SetToolTip(this->chkMdlExportLocators, T(
                L"ON (recommended): export 4A skeleton attachment locators (loc_weapon_r, loc_optics, etc.) and aux_bones as FBX Null/Empty nodes parented to their exact skeleton bones.\nOFF: export deform bones only.",
                L"Что делает: экспортирует точки крепления (локаторы loc_weapon_r, loc_optics и др.) и вспомогательные aux_bones в FBX как узлы Null (Empty-крестики в Blender), привязанные к нужным костям скелета.\nВКЛ: удобно крепить оружие, прицелы и обвес в 3D-редакторе.\nВЫКЛ: только основные кости скелета."));
            this->mToolTip->SetToolTip(this->chkMdlApplyBaseFacePose, T(
                L"ON (recommended): apply the character's Chunk 34 default face pose (e.g. face_idle_khan) as the facial rest pose in FBX/OBJ so NPC faces match the in-game look instead of the generic stretched human.skeleton.bin template. Body bones stay in clean bind pose and all animations remain compatible.\nOFF: export raw template skeleton bind pose.",
                L"Что делает: применяет родную базовую позу лица персонажа из Chunk 34 (например face_idle_khan) к лицевым костям и вершинам головы при экспорте FBX/OBJ.\nВКЛ (рекомендуется): лицо в Blender/Unreal/3ds Max совпадает с игрой, а не растянуто под шаблон human.skeleton.bin; кости тела остаются в чистой bind-позе и все анимации работают корректно.\nВЫКЛ: экспорт сырой шаблонной bind-позы скелета."));
            this->mToolTip->SetToolTip(this->chkMdlExportUv1AndVao, T(
                L"ON (recommended): export second UV channel (uv1, when present) and 4A baked Vertex Ambient Occlusion as a 'VAO' vertex color layer in FBX.\nOFF: export uv0 only.",
                L"Что делает: добавляет в FBX второй UV-канал (uv1, если есть) и запечённое 4A-затенение вершин в виде слоя Vertex Color 'VAO' (углубления, складки, швы).\nВКЛ: сохраняет все вершинные данные оригинала.\nВЫКЛ: только базовый uv0."));
            this->mToolTip->SetToolTip(this->chkMdlBakePoseToObj, T(
                L"Applies to OBJ export of the model currently open in the 3D viewport.\nOFF (default): always export clean T/A bind pose.\nON: apply the active viewport animation frame / pose to mesh vertices before saving .OBJ.",
                L"Работает при экспорте в .OBJ модели, открытой в 3D-вьюпорте.\nВЫКЛ (по умолчанию): всегда выгружается исходная bind-поза.\nВКЛ: в .OBJ запекается текущий кадр анимации / поза персонажа из 3D-вьюпорта (удобно для 3D-печати и статики)."));
            this->mToolTip->SetToolTip(this->chkMdlFolderSkipAuxMesh, T(
                L"Applies to 'Extract folder with conversion...' when converting folders containing .model files.\nON (default): skip redundant standalone raw .mesh sub-files (their geometry is already embedded inside the converted .fbx/.obj files).\nOFF: also copy raw .mesh files next to converted models.",
                L"Работает при «Извлечь папку с конвертацией...» для папок с моделями (.model).\nВКЛ (по умолчанию): пропускать вспомогательные сырые .mesh файлы (их геометрия уже вшита в готовые .fbx/.obj).\nВЫКЛ: дополнительно копировать сырые .mesh рядом с конвертированными моделями."));
            String^ attTip = T(
                L"Controls whether compatible weapon modules, character armor/headgear, and mutant carapace plates from the catalog are exported as separate FBX/OBJ files into <model>_attachments\\ alongside the model.\n"
                L"Applies to SINGLE-MODEL export, folder export, and filtered search export!\n"
                L"• Off: export only the main .model file.\n"
                L"• Viewport active (or default): for the model currently open in the 3D viewport, exports the exact modules currently turned ON in the Modules tab; for other models/folders, falls back to the default kit.\n"
                L"• Default kit: export canonical non-overlapping default modules into <model>_attachments\\.\n"
                L"• All compatible: export all compatible catalog attachments for each model into <model>_attachments\\.",
                L"Определяет, нужно ли выгружать совместимые модули оружия, броню/шлемы персонажей и панцири мутантов отдельными файлами FBX/OBJ в подпапку <модель>_attachments\\ (с собственными текстурами рядом).\n"
                L"Работает и для ОДИНОЧНОГО экспорта модели, и для папок, и для результатов поиска!\n"
                L"• Выкл — экспортируется только сама модель.\n"
                L"• Как во вьюпорте (или штатные) — для модели, открытой в 3D-вьюпорте, выгрузит ровно те модули, что сейчас включены во вкладке «Модули»; для остальных моделей и папок возьмёт штатный комплект.\n"
                L"• Штатные по умолчанию — непересекающийся базовый комплект модели.\n"
                L"• Все совместимые — абсолютно все подходящие модули/обвесы модели.");
            this->mToolTip->SetToolTip(this->lblMdlFolderAttachments, attTip);
            this->mToolTip->SetToolTip(this->cmbMdlFolderAttachments, attTip);

            String^ thrTip = T(
                L"Controls CPU parallelism for folder exports, textures/PBR, static/dynamic OBJ, and isolated FBX worker processes (for large FBX model & separate-file animation batches).\n"
                L"• Auto: uses (cores - 1) threads and up to 8 isolated FBX workers while keeping the UI responsive.\n"
                L"• 1 thread: forces classic single-threaded export.",
                L"Управляет многопоточностью экспорта папок, текстур/PBR, статики/динамики OBJ и изолированных FBX-воркеров (для больших папок FBX и пакетов отдельных анимаций).\n"
                L"• Авто: использует (ядра - 1) потоков и до 8 изолированных FBX-воркеров, оставляя интерфейс плавным.\n"
                L"• 1 поток: классический однопоточный экспорт.");
            this->mToolTip->SetToolTip(this->lblExportThreads, thrTip);
            this->mToolTip->SetToolTip(this->cmbExportThreads, thrTip);

            // Export tab: Sounds & Prompt
            this->mToolTip->SetToolTip(this->radioSndAsOGG, T(
                L"Export game .vba audio directly as compressed OGG Vorbis (lossless raw copy, small file size; WAV DSP tab is disabled).",
                L"Экспорт звуков .vba напрямую в OGG Vorbis (оригинальный поток без перекодирования, маленький размер; настройки WAV на вкладке «Звук» неактивны)."));
            this->mToolTip->SetToolTip(this->radioSndAsWAV, T(
                L"Decode .vba audio via float32 studio DSP to uncompressed WAV (supports resampling, Mono/Stereo, 16/24/32-bit Float, peak normalization, DC-offset & silence trim).",
                L"Декодировать звуки .vba через Float32 DSP в несжатый WAV.\nОткрывает настройку частоты (Hz), Моно/Стерео, 16/24/32-bit Float, нормализации и обрезки тишины на вкладке «Звук»."));
            this->mToolTip->SetToolTip(this->btnJumpSoundSettings, T(
                L"Jump to the 'Audio' tab to configure engine presets, sample rate, Mono/Stereo downmix, bit depth, and normalization.",
                L"Перейти на вкладку «Звук» для выбора пресета движка, частоты, Моно/Стерео, разрядности и нормализации WAV."));

            // Audio tab tooltips
            String^ sndPreTip = T(
                L"One-click presets tailored to popular engines and editors:\n"
                L"• Original: keeps native .vba sample rate, channels, and volume (16-bit PCM).\n"
                L"• Unreal / Unity — 3D SFX: 48 kHz, Mono (required for 3D spatialization!), 16-bit PCM, -3 dB peak headroom.\n"
                L"• Blender / Video / Voice: 48 kHz (matches video/animation clocks), original channels, 16-bit PCM, -1 dB.\n"
                L"• Source Engine — 3D SFX: strict 44.1 kHz (required by Source 1!), Mono, 16-bit PCM, -3 dB.\n"
                L"• DAW / Mastering: 48 kHz, 32-bit IEEE Float (zero clipping during editing).",
                L"Быстрые пресеты под популярные движки и редакторы:\n"
                L"• Исходный — родная частота, каналы и громкость игры (16-bit PCM).\n"
                L"• Unreal / Unity — 3D SFX — 48 kHz, Моно (обязательно для 3D-позиционирования!), 16-bit PCM, пик -3 dB.\n"
                L"• Blender / Видео / Речь — 48 kHz (стандарт видеомонтажа и липсинка), исх. каналы, 16-bit PCM, пик -1 dB.\n"
                L"• Source Engine — 3D SFX — строгие 44.1 kHz (иначе Source 1 выдаст ошибку!), Моно, 16-bit PCM, пик -3 dB.\n"
                L"• DAW / Монтаж — 48 kHz, 32-bit IEEE Float (без клиппинга для обработки в Reaper/Audacity/FL).");
            this->mToolTip->SetToolTip(this->lblSndPreset, sndPreTip);
            this->mToolTip->SetToolTip(this->cmbSndPreset, sndPreTip);

            String^ sndSrTip = T(
                L"Target WAV sample rate (uses an anti-aliased 24-tap Blackman-windowed sinc resampler):\n"
                L"• Original: keeps the exact Hz stored inside the .vba file (usually 22.05 / 44.1 / 48 kHz).\n"
                L"• 48 000 Hz: modern standard for Unreal Engine, Unity, Blender VSE, cinema, and voice.\n"
                L"• 44 100 Hz: mandatory for Source Engine (HL2/GMod/CS:S) and CD audio.\n"
                L"• 22 050 Hz: lightweight format for retro engines or small SFX.",
                L"Целевая частота дискретизации WAV (качественный 24-точечный Blackman-sinc ресэмплер с антиалиасингом):\n"
                L"• Исходная — сохраняет родную частоту из .vba (обычно 22.05 / 44.1 / 48 kHz).\n"
                L"• 48 000 Hz — стандарт Unreal Engine, Unity, Blender и видеомонтажа.\n"
                L"• 44 100 Hz — обязательна для Source Engine (HL2 / Garry's Mod / CS:S) и CD.\n"
                L"• 22 050 Hz — компактные эффекты для старых движков.");
            this->mToolTip->SetToolTip(this->lblSndSampleRate, sndSrTip);
            this->mToolTip->SetToolTip(this->cmbSndSampleRate, sndSrTip);

            String^ sndChTip = T(
                L"Controls output channel layout:\n"
                L"• Original: keeps Mono voices/SFX as Mono and Stereo music/ambience as Stereo.\n"
                L"• Mono (downmix): blends Stereo to 1 channel (L+R)/2. REQUIRED by Unreal, Unity, and Source Engine for true 3D positional attenuation & panning!\n"
                L"• Stereo: duplicates Mono into 2 identical channels (useful for some video editors & DAW tracks).",
                L"Режим аудиоканалов:\n"
                L"• Исходные — моно остаётся моно (речь/SFX), стерео остаётся стерео (музыка/амбиент).\n"
                L"• Моно (downmix) — сводит стерео в 1 канал (L+R)/2. ОБЯЗАТЕЛЬНО для 3D-звука в Unreal, Unity и Source Engine — иначе звук не будет позиционироваться в пространстве!\n"
                L"• Стерео — дублирует моно в 2 канала (удобно для видеоредакторов и DAW).");
            this->mToolTip->SetToolTip(this->lblSndChannels, sndChTip);
            this->mToolTip->SetToolTip(this->cmbSndChannels, sndChTip);

            String^ sndBdTip = T(
                L"Output WAV sample precision:\n"
                L"• 16-bit PCM (recommended): universal standard accepted by Unreal, Unity, Source, Godot, Blender, and every player.\n"
                L"• 24-bit PCM: higher dynamic precision for studio editing.\n"
                L"• 32-bit IEEE Float: zero clipping headroom for heavy DAW mixing/effects (writes standard format 3 + fact chunk).",
                L"Разрядность (глубина) сэмплов WAV:\n"
                L"• 16-bit PCM (рекомендуется) — универсальный стандарт Unreal, Unity, Source, Godot, Blender и всех плееров.\n"
                L"• 24-bit PCM — повышенная точность для монтажа и саунд-дизайна.\n"
                L"• 32-bit IEEE Float — без риска клиппинга при обработке в DAW (с корректным заголовком format 3 + fact chunk).");
            this->mToolTip->SetToolTip(this->lblSndBitDepth, sndBdTip);
            this->mToolTip->SetToolTip(this->cmbSndBitDepth, sndBdTip);

            String^ sndNmTip = T(
                L"Peak loudness normalization (applied uniformly across channels to preserve stereo balance):\n"
                L"• Off: leaves original game loudness untouched.\n"
                L"• Peak -1 dB: maximizes quiet voice lines / music safely below 0 dBFS.\n"
                L"• Peak -3 dB: standard game SFX headroom so overlapping sounds don't clip.\n"
                L"• Peak -6 dB: extra headroom for loud gunshots/explosions played simultaneously.",
                L"Пиковая нормализация громкости (сохраняет стереобаланс L/R):\n"
                L"• Выкл — исходная громкость из игры.\n"
                L"• Пик -1 dB — вытягивает тихие реплики и музыку до максимума без искажений.\n"
                L"• Пик -3 dB — рекомендуемый запас для игровых SFX.\n"
                L"• Пик -6 dB — большой запас для громких выстрелов и взрывов при одновременном наложении.");
            this->mToolTip->SetToolTip(this->lblSndNormalize, sndNmTip);
            this->mToolTip->SetToolTip(this->cmbSndNormalize, sndNmTip);

            this->mToolTip->SetToolTip(this->chkSndRemoveDc, T(
                L"ON: Subtracts any constant DC voltage bias per channel before resampling/encoding, preventing audible 'pop/click' artifacts at clip start & end.",
                L"ВКЛ: вычитает постоянное смещение (DC bias) по каждому каналу, убирая щелчки на старте и в конце сэмпла."));
            this->mToolTip->SetToolTip(this->chkSndTrimSilence, T(
                L"ON: Automatically trims dead silence below -55 dB from the start and end of exported sound effects (keeps 5ms pre-roll + 10ms smooth fade tail).\nAutomatically DISABLED for FaceFX companion voice audio so lip-sync timing at 0.00s never shifts!",
                L"ВКЛ: обрезает тишину ниже -55 dB в начале и конце экспортируемых звуков (оставляет 5 мс спереди и 10 мс сзади с мягким фейдом без щелчков).\nДля сопутствующей озвучки FaceFX автоматически ОТКЛЮЧАЕТСЯ, чтобы не сдвигать тайминг липсинка!"));
            String^ sndHelpTip = T(
                L"Open an inline guide explaining Sample Rate, Mono vs Stereo for 3D games, Bit Depth, Normalization, and OGG vs WAV (Esc closes).",
                L"Открыть встроенную справку по звуку: частоты, Моно для 3D-движков, разрядность, нормализация и OGG vs WAV (Esc закрывает).");
            this->mToolTip->SetToolTip(this->lblSndHowItWorks, sndHelpTip);
            this->mToolTip->SetToolTip(this->btnSndHelp, sndHelpTip);
            this->mToolTip->SetToolTip(this->chkExportAskEveryTime, T(
                L"ON: Pop up this Settings dialog before every export so you can tweak options on the fly.\nOFF: Export immediately using saved settings.",
                L"Что делает: показывает это окно настроек перед каждым экспортом.\nВКЛ: удобно, если часто меняете формат выгрузки.\nВЫКЛ: экспорт запускается сразу с сохранёнными параметрами."));

            // Studio & MCP tab: MCP Server
            this->mToolTip->SetToolTip(this->chkMcpEnabled, T(
                L"Enables the local HTTP MCP bridge (127.0.0.1 only) so external automation tools or AI assistants can inspect/control MetroEX.\nON: MCP server can be started and toggled from the toolbar.\nOFF: Completely disables embedded MCP networking.",
                L"Что делает: включает встроенный локальный MCP-сервер (только 127.0.0.1) для управления MetroEX из внешних инструментов и ИИ-ассистентов.\nВКЛ: сервер доступен для запуска.\nВЫКЛ: локальный HTTP-сервер полностью отключён."));
            this->mToolTip->SetToolTip(this->chkMcpAutoStart, T(
                L"ON: Automatically starts the local MCP server every time MetroEX launches.\nOFF: Server stays stopped until started manually.",
                L"Что делает: автоматически запускает локальный MCP-сервер при открытии программы.\nВКЛ: сервер готов к работе сразу после старта.\nВЫКЛ: запускается только вручную."));
            String^ portTip = T(
                L"Local TCP port (1024-65535) for http://127.0.0.1:<port>/mcp. Change only if port 48080 conflicts with another local app.",
                L"Локальный TCP-порт (1024-65535) для адреса http://127.0.0.1:<порт>/mcp.\nМеняйте только если порт 48080 занят другой программой.");
            this->mToolTip->SetToolTip(this->lblMcpPort, portTip);
            this->mToolTip->SetToolTip(this->txtMcpPort, portTip);

            // Studio & MCP tab: UI Language, Scale & Studio Behavior
            String^ langTip = T(
                L"Interface language (Russian / English). Applied immediately after clicking OK (also available on the top toolbar).",
                L"Язык интерфейса программы (Русский / English). Применяется сразу после нажатия OK (также доступен на верхней панели).");
            this->mToolTip->SetToolTip(this->lblUiLanguage, langTip);
            this->mToolTip->SetToolTip(this->cmbUiLanguage, langTip);

            String^ scaleTip = T(
                L"Global interface scaling factor (50% to 150%, step 25%).\nAdjusts toolbar, menus, explorer tree, inspector fonts, buttons, and bottom hint bar live without restarting.",
                L"Что делает: масштабирует шрифты, панели, дерево файлов, инспектор и нижнюю строку подсказок (от 50% до 150% с шагом 25%).\nПрименяется сразу после нажатия OK без перезапуска программы.");
            this->mToolTip->SetToolTip(this->lblUiScale, scaleTip);
            this->mToolTip->SetToolTip(this->cmbUiScale, scaleTip);

            this->mToolTip->SetToolTip(this->chkDeepCollapseTree, T(
                L"ON: Collapsing a folder in the Explorer tree also collapses all its nested subfolders (keeps navigation tidy).\nOFF: Subfolders remember their expanded state when reopened.",
                L"Что делает: управляет сворачиванием папок в дереве проводника.\nВКЛ: закрытие родительской папки сворачивает все вложенные подпапки — дерево остаётся аккуратным.\nВЫКЛ: подпапки остаются раскрытыми при повторном открытии."));
            this->mToolTip->SetToolTip(this->chkLogUserActions, T(
                L"ON: Prints detailed UI clicks, model loads, and auto-attach decisions to the bottom Console panel.\nOFF: Logs only errors and essential events.",
                L"Что делает: выводит в нижнюю консоль подробный журнал ваших действий, загрузок и решений автоподбора.\nВКЛ: удобно для отладки и понимания, какой обвес/анимация подставились.\nВЫКЛ: в консоль пишутся только важные события и ошибки."));
            this->mToolTip->SetToolTip(this->chkWriteSessionLog, T(
                L"ON: Saves rotating session log files into _build\\logs\\session_*.log (keeps last 20 runs for bug reports).\nOFF: Does not write session log files to disk.",
                L"Что делает: сохраняет журнал работы программы на диск в папку _build\\logs\\session_*.log (хранятся последние 20 сессий).\nВКЛ: помогает разбирать редкие ошибки.\nВЫКЛ: логи на диск не пишутся."));
            this->mToolTip->SetToolTip(this->chkAutoSwitchObjectsToTextures, T(
                L"ON: Automatically switches the right Inspector to the 'Textures' tab whenever you open a prop from objects\\ or any model with 0 animations.\nOFF: Always keeps whichever Inspector tab you currently have selected.",
                L"Что делает: при открытии модели из категории objects\\ или любой модели без анимаций (0 аним.) автоматически переводит инспектор на вкладку «Текстуры».\nВКЛ: сразу видны mipmap-настройки объекта.\nВЫКЛ: активная вкладка инспектора никогда не переключается сама."));
            this->mToolTip->SetToolTip(this->chkUseMetroArchiveIcons, T(
                L"ON: Dynamically loads authentic Metro 2033 / Last Light stencil icons, weapon workbench silhouettes, brushed steel headers, and D-6 field radio art directly from your opened VFX archive.\nOFF: Uses clean procedural vector icons without game textures.",
                L"Что делает: динамически подгружает трафаретные иконки, силуэты оружейных обвесов, потёртую сталь шапок и арт полевого радиотерминала прямо из открытого архива Metro.\nВКЛ: аутентичный иммерсивный интерфейс Metro 2033 Redux.\nВЫКЛ: классические процедурные векторные иконки."));
            this->mToolTip->SetToolTip(this->chkUseNixieTelemetry, T(
                L"ON: Renders archive statistics on the Dashboard and live timecode / telemetry on the 3D viewport bar using glowing Nixie tube digits from font_nixie.\nOFF: Renders standard monospace Consolas digits.",
                L"Что делает: отображает счётчики архива на Дашборде и телеметрию в нижней строке 3D-вьюпорта газоразрядными Никси-цифрами (font_nixie).\nВКЛ: свечение как на часах Артёма.\nВЫКЛ: обычный моноширинный шрифт Consolas."));
        }

        this->UpdateDependentControlStates();
        // Dynamically layout all groups, labels, inputs, checkboxes, and tab headers for current UI scale (50%..150%)
        this->LayoutForUiScale();
    }

    void DlgSettings::cmbTexMipMode_SelectedIndexChanged(System::Object^, System::EventArgs^) {
        if (mSuppressTexMipEvents) return;
        this->UpdateDependentControlStates();
    }

    void DlgSettings::TexBumpOptions_Changed(System::Object^, System::EventArgs^) {
        if (mSuppressTexMipEvents) return;
        this->UpdateTexBumpUiState();
    }

    void DlgSettings::MdlStage2Options_Changed(System::Object^, System::EventArgs^) {
        if (mSuppressTexMipEvents) return;
        this->UpdateMdlStage2UiState();
    }

    void DlgSettings::MdlOptions_Changed(System::Object^, System::EventArgs^) {
        if (mSuppressTexMipEvents) return;
        this->UpdateDependentControlStates();
    }

    void DlgSettings::AnimOptions_Changed(System::Object^, System::EventArgs^) {
        if (mSuppressTexMipEvents) return;
        this->UpdateDependentControlStates();
    }

    void DlgSettings::SoundFormat_Changed(System::Object^, System::EventArgs^) {
        if (mSuppressTexMipEvents) return;
        this->UpdateSoundTabUiState();
    }

    void DlgSettings::cmbSndPreset_SelectedIndexChanged(System::Object^, System::EventArgs^) {
        if (mSuppressTexMipEvents) return;
        const int pIdx = this->cmbSndPreset->SelectedIndex;
        if (pIdx >= 0 && pIdx < 5) {
            const SoundPresetDef& p = kSoundPresets[pIdx];
            mSuppressTexMipEvents = true;
            this->cmbSndSampleRate->SelectedIndex = p.sampleRateIdx;
            this->cmbSndChannels->SelectedIndex   = p.channelIdx;
            this->cmbSndBitDepth->SelectedIndex   = p.bitDepthIdx;
            this->cmbSndNormalize->SelectedIndex  = p.normalizeIdx;
            this->chkSndRemoveDc->Checked         = p.removeDc;
            this->chkSndTrimSilence->Checked      = p.trimSilence;
            mSuppressTexMipEvents = false;
            this->UpdateSoundTabUiState();
        }
    }

    void DlgSettings::SoundDspOptions_Changed(System::Object^, System::EventArgs^) {
        if (mSuppressTexMipEvents) return;
        this->SyncSoundPresetComboFromControls();
        this->UpdateSoundTabUiState();
    }

    void DlgSettings::btnJumpSoundSettings_Click(System::Object^, System::EventArgs^) {
        if (this->tabControl1 && this->tabPageSound) {
            this->tabControl1->SelectedTab = this->tabPageSound;
        }
    }

    void DlgSettings::McpOptions_Changed(System::Object^, System::EventArgs^) {
        if (mSuppressTexMipEvents) return;
        this->UpdateDependentControlStates();
    }

    void DlgSettings::cmbAnimPackaging_SelectedIndexChanged(System::Object^, System::EventArgs^) {
        if (mSuppressTexMipEvents) return;
        this->UpdateAnimTabUiState();
    }

    void DlgSettings::btnJumpAnimSettings_Click(System::Object^, System::EventArgs^) {
        if (this->tabControl1 && this->tabControl1->TabCount > 1) {
            this->tabControl1->SelectedIndex = 1;
        }
    }

    void DlgSettings::btnOpenSkelProfiles_Click(System::Object^, System::EventArgs^) {
        DlgMotionSelector^ dlg = gcnew DlgMotionSelector(CharString());
        dlg->ShowDialog(this);
        delete dlg;
        this->UpdateAnimTabUiState();
    }

    int DlgSettings::RenderOrMeasureTexBumpHelp(System::Drawing::Graphics^ g, int contentW) {
        const bool isRu = MetroEXControls::UiStrings::IsRussian;
        const float rawPt = (this->Font != nullptr) ? this->Font->Size : 9.0f;
        const float basePt = (std::max)(6.5f, rawPt - 0.5f);
        System::Drawing::FontFamily^ fam = (this->Font != nullptr) ? this->Font->FontFamily : System::Drawing::FontFamily::GenericSansSerif;
        System::Drawing::Font^ fNorm = gcnew System::Drawing::Font(fam, basePt, System::Drawing::FontStyle::Regular);
        System::Drawing::Font^ fBold = gcnew System::Drawing::Font(fam, basePt, System::Drawing::FontStyle::Bold);
        System::Drawing::Font^ fHead = gcnew System::Drawing::Font(fam, basePt + 0.5f, System::Drawing::FontStyle::Bold);

        const System::Drawing::Color cText   = MetroEXControls::MetroTheme::TextPrimary;
        const System::Drawing::Color cMuted  = MetroEXControls::MetroTheme::TextSecondary;
        const System::Drawing::Color cAccent = MetroEXControls::MetroTheme::AccentPrimary;
        const System::Drawing::Color cDiv    = MetroEXControls::MetroTheme::BorderSubtle;

        const TextFormatFlags flags = TextFormatFlags::WordBreak | TextFormatFlags::NoPrefix | TextFormatFlags::Left;
        const int padX = SetSc(10);
        const int availW = (std::max)(140, contentW - padX * 2);
        const int indent = SetSc(12);
        int y = SetSc(6);

        // Structured items: kind 0=section header, 1=paragraph, 2=bullet (prefix + body), 3=muted note, 4=divider
        cli::array<int>^ kinds;
        cli::array<String^>^ colA;
        cli::array<String^>^ colB;

        if (isRu) {
            kinds = gcnew cli::array<int>{ 0, 1, 2, 2, 2, 2, 3, 4, 0, 2, 2, 2, 2, 2, 4, 0, 2, 2, 2 };
            colA = gcnew cli::array<String^>{
                L"1. Откуда вообще берутся эти карты?",
                L"В Metro 2033 / Last Light Redux у большинства объектов (оружие, персонажи, броня, стены, техника) нет отдельных файлов Roughness, Specular и Height. Чтобы экономить видеопамять, движок 4A Engine «упаковал» три чёрно-белые карты внутрь одного файла *_bump по цветовым каналам (R / G / B / A):",
                L"R (красный)",
                L"G (зелёный)",
                L"B (синий)",
                L"A (прозрачность)",
                L"Из-за такой упаковки сырой *_bump выглядит как странная красно-зелёная текстура, которую Blender, Unreal или 3ds Max не понимают. При экспорте MetroEX автоматически раскладывает его на привычные PBR-карты.",
                L"",
                L"2. Зачем нужна каждая карта в 3D-редакторе?",
                L"Albedo (основная текстура)",
                L"_normal (Normal Map)",
                L"_roughness (шероховатость)",
                L"_specular (сила блеска)",
                L"_height (карта высот)",
                L"",
                L"3. Короткая шпаргалка по настройкам:",
                L"Нормали Y",
                L"Roughness",
                L"Сырой *_bump"
            };
            colB = gcnew cli::array<String^>{
                L"",
                L"",
                L"резкость блика (scurve) → участвует в расчёте _roughness.",
                L"сила блеска (gloss) → распаковывается напрямую в _specular.",
                L"всегда пустой (0).",
                L"карта высот (height) → распаковывается в _height и вычисляет _normal.",
                L"",
                L"",
                L"",
                L"просто цвет материала (дерево, металл, ткань, грязь). Без остальных карт модель выглядит плоской и «пластиковой».",
                L"создаёт визуальный объём мелких деталей (заклёпки, царапины, поры, трещины) без лишних полигонов. Глубина берётся из параметра bump_height файла *_bump.bin.",
                L"управляет матовостью: светлое = матовое (дерево, ткань, бетон — блик размытый), тёмное = гладкое (металл, стекло, влага — блик чёткий).",
                L"показывает, где поверхность вообще отражает свет: чёрное почти не блестит (деревянный приклад, бетон), светлое даёт яркий блик (потёртый металл, линзы, гильзы).",
                L"чистый рельеф (белое = выпуклость, чёрное = впадина) для выдавливания геометрии (Displacement), параллакса или ручной правки.",
                L"",
                L"",
                L"OpenGL (+Y) — для Blender, Maya, Unity, Godot; DirectX (-Y) — для Unreal Engine, 3ds Max, Substance. (Неверная ось «выворачивает» выпуклости во впадины.)",
                L"PBR-калиброванная (R + G) подходит по умолчанию — матовые материалы сразу выглядят естественно без _specular. Строгая инверсия (1 - R) нужна, если вы всегда подключаете _specular вручную.",
                L"если нужен оригинальный файл движка (например, для моддинга в 4A SDK), выберите «Normal + PBR + исходный 4A _bump» или «Только исходный 4A _bump»."
            };
        } else {
            kinds = gcnew cli::array<int>{ 0, 1, 2, 2, 2, 2, 3, 4, 0, 2, 2, 2, 2, 2, 4, 0, 2, 2, 2 };
            colA = gcnew cli::array<String^>{
                L"1. Where do these PBR maps come from?",
                L"In Metro 2033 / Last Light Redux, most assets (weapons, characters, armor, walls, vehicles) do NOT have separate Roughness, Specular, and Height files. To save VRAM, 4A Engine packed three grayscale maps into one *_bump file using its 4 RGBA channels:",
                L"R (Red)",
                L"G (Green)",
                L"B (Blue)",
                L"A (Alpha)",
                L"Because of this packing, raw *_bump files look like strange red-green images that Blender, Unreal, or 3ds Max cannot read directly. MetroEX unpacks them into standard PBR maps on export.",
                L"",
                L"2. What does each map do in a 3D editor?",
                L"Albedo (base color)",
                L"_normal (Normal Map)",
                L"_roughness",
                L"_specular",
                L"_height",
                L"",
                L"3. Quick settings cheat-sheet:",
                L"Normal Y",
                L"Roughness",
                L"Raw *_bump"
            };
            colB = gcnew cli::array<String^>{
                L"",
                L"",
                L"specular tightness (scurve) → used to compute _roughness.",
                L"specular strength (gloss) → unpacked losslessly into _specular.",
                L"always empty (0).",
                L"height map → unpacked into _height and converted into _normal.",
                L"",
                L"",
                L"",
                L"pure surface paint (wood, metal, cloth, dirt). Without the other maps, models look flat and plastic.",
                L"adds crisp micro-relief (rivets, scratches, pores, cracks) without extra polygons, scaled by authored bump_height in *_bump.bin.",
                L"controls matte vs smooth finish: bright = matte (wood, cloth, concrete — wide soft highlight), dark = smooth (metal, glass, wet skin — sharp highlight).",
                L"controls reflection strength: black barely shines (wood stock, concrete), bright shines strongly (worn steel, optics, brass).",
                L"pure elevation map (white = raised, black = recessed) for geometry Displacement, parallax, or manual editing.",
                L"",
                L"",
                L"OpenGL (+Y) for Blender, Maya, Unity, Godot; DirectX (-Y) for Unreal Engine, 3ds Max, Substance. (Wrong axis makes bumps look carved inward.)",
                L"PBR calibrated (R + G) is recommended by default — matte concrete stays matte without wiring _specular. Strict invert (1 - R) is for shaders that always wire _specular separately.",
                L"to keep the untouched original engine file (e.g. for 4A SDK modding), pick \"Normal + PBR + raw 4A _bump\" or \"Raw 4A _bump only\"."
            };
        }

        for (int i = 0; i < kinds->Length; ++i) {
            const int k = kinds[i];
            if (k == 0) {
                System::Drawing::Size sz = TextRenderer::MeasureText(colA[i], fHead, System::Drawing::Size(availW, INT_MAX), flags);
                if (g != nullptr) {
                    TextRenderer::DrawText(g, colA[i], fHead, System::Drawing::Rectangle(padX, y, availW, sz.Height + 2), cAccent, flags);
                }
                y += sz.Height + SetSc(3);
            } else if (k == 1 || k == 3) {
                System::Drawing::Color c = (k == 3) ? cMuted : cText;
                System::Drawing::Size sz = TextRenderer::MeasureText(colA[i], fNorm, System::Drawing::Size(availW, INT_MAX), flags);
                if (g != nullptr) {
                    TextRenderer::DrawText(g, colA[i], fNorm, System::Drawing::Rectangle(padX, y, availW, sz.Height + 2), c, flags);
                }
                y += sz.Height + SetSc(3);
            } else if (k == 2) {
                const int bx = padX + indent;
                const int bw = (std::max)(120, availW - indent);
                String^ bodyText = colA[i] + L" — " + colB[i];
                System::Drawing::Size sz = TextRenderer::MeasureText(bodyText, fNorm, System::Drawing::Size(bw, INT_MAX), flags);
                if (g != nullptr) {
                    TextRenderer::DrawText(g, L"•", fBold, System::Drawing::Rectangle(padX + SetSc(2), y, SetSc(12), sz.Height + 2), cAccent, TextFormatFlags::Left | TextFormatFlags::NoPrefix);
                    TextRenderer::DrawText(g, bodyText, fNorm, System::Drawing::Rectangle(bx, y, bw, sz.Height + 2), cText, flags);
                    // Highlight key term cleanly with warm accent/bright bold text without clipping following dash
                    System::Drawing::Size pSz = TextRenderer::MeasureText(colA[i], fNorm, System::Drawing::Size(bw, INT_MAX), TextFormatFlags::SingleLine | TextFormatFlags::NoPrefix);
                    if (pSz.Width < bw) {
                        System::Drawing::SolidBrush^ eraseBg = gcnew System::Drawing::SolidBrush(MetroEXControls::MetroTheme::SurfaceElevated);
                        g->FillRectangle(eraseBg, bx, y, pSz.Width, pSz.Height);
                        delete eraseBg;
                        TextRenderer::DrawText(g, colA[i], fNorm, System::Drawing::Rectangle(bx, y, pSz.Width + 2, pSz.Height + 2), MetroEXControls::MetroTheme::AccentHover, TextFormatFlags::SingleLine | TextFormatFlags::NoPrefix);
                    }
                }
                y += sz.Height + SetSc(2);
            } else if (k == 4) {
                y += SetSc(2);
                if (g != nullptr) {
                    System::Drawing::Pen^ dp = gcnew System::Drawing::Pen(cDiv, 1.0f);
                    g->DrawLine(dp, padX, y, padX + availW, y);
                    delete dp;
                }
                y += SetSc(5);
            }
        }

        delete fNorm;
        delete fBold;
        delete fHead;
        return y + SetSc(4);
    }

    int DlgSettings::RenderOrMeasureSoundHelp(System::Drawing::Graphics^ g, int contentW) {
        const bool isRu = MetroEXControls::UiStrings::IsRussian;
        const float rawPt = (this->Font != nullptr) ? this->Font->Size : 9.0f;
        const float basePt = (std::max)(6.5f, rawPt - 0.5f);
        System::Drawing::FontFamily^ fam = (this->Font != nullptr) ? this->Font->FontFamily : System::Drawing::FontFamily::GenericSansSerif;
        System::Drawing::Font^ fNorm = gcnew System::Drawing::Font(fam, basePt, System::Drawing::FontStyle::Regular);
        System::Drawing::Font^ fBold = gcnew System::Drawing::Font(fam, basePt, System::Drawing::FontStyle::Bold);
        System::Drawing::Font^ fHead = gcnew System::Drawing::Font(fam, basePt + 0.5f, System::Drawing::FontStyle::Bold);

        const System::Drawing::Color cText   = MetroEXControls::MetroTheme::TextPrimary;
        const System::Drawing::Color cMuted  = MetroEXControls::MetroTheme::TextSecondary;
        const System::Drawing::Color cAccent = MetroEXControls::MetroTheme::AccentPrimary;
        const System::Drawing::Color cDiv    = MetroEXControls::MetroTheme::BorderSubtle;

        const TextFormatFlags flags = TextFormatFlags::WordBreak | TextFormatFlags::NoPrefix | TextFormatFlags::Left;
        const int padX = SetSc(10);
        const int availW = (std::max)(140, contentW - padX * 2);
        const int indent = SetSc(12);
        int y = SetSc(6);

        cli::array<int>^ kinds = gcnew cli::array<int>{ 0, 1, 2, 2, 4, 0, 2, 2, 2, 2, 2, 4, 0, 2, 2, 2 };
        cli::array<String^>^ colA;
        cli::array<String^>^ colB;
        if (isRu) {
            colA = gcnew cli::array<String^>{
                L"1. OGG против WAV — в чём разница?",
                L"Внутри архивов Metro звуки .vba хранятся в формате Ogg Vorbis (часто 22.05 / 44.1 / 48 kHz).",
                L"OGG (без перекодирования)",
                L"WAV (Float32 DSP)",
                L"",
                L"2. Зачем нужны параметры WAV?",
                L"Частота (Hz)",
                L"Моно vs Стерео",
                L"Разрядность (16 / 24 / 32-Float)",
                L"Нормализация (-1 / -3 / -6 dB)",
                L"DC-offset и Обрезка тишины",
                L"",
                L"3. Какой пресет выбрать?",
                L"Unreal / Unity 3D SFX",
                L"Blender / Речь / Видео",
                L"Source Engine (HL2/GMod)"
            };
            colB = gcnew cli::array<String^>{
                L"",
                L"",
                L"сохраняет исходный поток из .vba байт-в-байт (минимальный размер, нулевые потери, но без ресэмплинга и обработки).",
                L"декодирует .vba в 32-bit float, применяет выбранную обработку (частота, каналы, громкость) и сохраняет чистый несжатый WAV.",
                L"",
                L"",
                L"48 000 Hz — стандарт Unreal, Unity, Blender и кино; 44 100 Hz — строгий стандарт Source Engine 1 (иначе будет ошибка воспроизведения).",
                L"для 3D-звуков (шаги, выстрелы, реплики NPC в пространстве) движки Unreal, Unity и Source ТРЕБУЮТ Моно — стерео играет «плоско» в 2D. Музыку и UI оставляйте в Стерео / Исходных.",
                L"16-bit PCM понимают 100% движков и плееров; 24-bit и 32-bit Float нужны для монтажа и обработки в DAW (Reaper, Audacity, Premiere) без клиппинга.",
                L"выравнивает тихие реплики (-1 dB) или оставляет запас для наложения выстрелов (-3 / -6 dB), чтобы микшер движка не хрипел.",
                L"DC-offset убирает щелчки на краях; Обрезка тишины подрезает пустые хвосты SFX (для озвучки FaceFX автоматически отключается, чтобы не сдвигать липсинк!).",
                L"",
                L"",
                L"48 kHz · Моно · 16-bit PCM · Пик -3 dB · DC-offset.",
                L"48 kHz · Исходные каналы · 16-bit PCM · Пик -1 dB.",
                L"44.1 kHz · Моно · 16-bit PCM · Пик -3 dB."
            };
        } else {
            colA = gcnew cli::array<String^>{
                L"1. OGG vs WAV — what's the difference?",
                L"Inside Metro archives, .vba files are native Ogg Vorbis streams (typically 22.05 / 44.1 / 48 kHz).",
                L"OGG (raw copy)",
                L"WAV (Float32 DSP)",
                L"",
                L"2. What does each WAV option do?",
                L"Sample Rate (Hz)",
                L"Mono vs Stereo",
                L"Bit Depth (16 / 24 / 32-Float)",
                L"Normalization (-1 / -3 / -6 dB)",
                L"DC-offset & Trim Silence",
                L"",
                L"3. Quick preset cheat-sheet:",
                L"Unreal / Unity 3D SFX",
                L"Blender / Voice / Video",
                L"Source Engine (HL2/GMod)"
            };
            colB = gcnew cli::array<String^>{
                L"",
                L"",
                L"copies the raw .vba Vorbis stream byte-for-byte (smallest size, zero re-encoding, no DSP).",
                L"decodes .vba into 32-bit float, runs high-quality Blackman-sinc resampling & DSP, and writes standard uncompressed WAV.",
                L"",
                L"",
                L"48,000 Hz is the modern standard for Unreal, Unity, Blender & film; 44,100 Hz is strictly required by Source Engine 1.",
                L"3D spatialized sounds (footsteps, gunfire, NPC voices) MUST be Mono in Unreal, Unity, and Source so distance attenuation and panning work. Keep music/UI Stereo or Original.",
                L"16-bit PCM is universally accepted by all game engines; 24-bit PCM and 32-bit IEEE Float give extra headroom for DAW editing (Reaper, Audacity, Premiere).",
                L"boosts quiet voice lines (-1 dB) or leaves safe headroom (-3 / -6 dB) so stacked gunshots never clip in-engine.",
                L"DC-offset removes start/end pops; Trim Silence cuts dead tails from SFX (automatically skipped for FaceFX voice lines so lip-sync timing stays 100% locked!).",
                L"",
                L"",
                L"48 kHz · Mono · 16-bit PCM · Peak -3 dB · DC-offset.",
                L"48 kHz · Original channels · 16-bit PCM · Peak -1 dB.",
                L"44.1 kHz · Mono · 16-bit PCM · Peak -3 dB."
            };
        }

        for (int i = 0; i < kinds->Length; ++i) {
            const int k = kinds[i];
            if (k == 0) {
                System::Drawing::Size sz = TextRenderer::MeasureText(colA[i], fHead, System::Drawing::Size(availW, INT_MAX), flags);
                if (g != nullptr) {
                    TextRenderer::DrawText(g, colA[i], fHead, System::Drawing::Rectangle(padX, y, availW, sz.Height + 2), cAccent, flags);
                }
                y += sz.Height + SetSc(3);
            } else if (k == 1 || k == 3) {
                System::Drawing::Color c = (k == 3) ? cMuted : cText;
                System::Drawing::Size sz = TextRenderer::MeasureText(colA[i], fNorm, System::Drawing::Size(availW, INT_MAX), flags);
                if (g != nullptr) {
                    TextRenderer::DrawText(g, colA[i], fNorm, System::Drawing::Rectangle(padX, y, availW, sz.Height + 2), c, flags);
                }
                y += sz.Height + SetSc(3);
            } else if (k == 2) {
                const int bx = padX + indent;
                const int bw = (std::max)(120, availW - indent);
                String^ bodyText = colA[i] + L" — " + colB[i];
                System::Drawing::Size sz = TextRenderer::MeasureText(bodyText, fNorm, System::Drawing::Size(bw, INT_MAX), flags);
                if (g != nullptr) {
                    TextRenderer::DrawText(g, L"•", fBold, System::Drawing::Rectangle(padX + SetSc(2), y, SetSc(12), sz.Height + 2), cAccent, TextFormatFlags::Left | TextFormatFlags::NoPrefix);
                    TextRenderer::DrawText(g, bodyText, fNorm, System::Drawing::Rectangle(bx, y, bw, sz.Height + 2), cText, flags);
                    System::Drawing::Size pSz = TextRenderer::MeasureText(colA[i], fNorm, System::Drawing::Size(bw, INT_MAX), TextFormatFlags::SingleLine | TextFormatFlags::NoPrefix);
                    if (pSz.Width < bw) {
                        System::Drawing::SolidBrush^ eraseBg = gcnew System::Drawing::SolidBrush(MetroEXControls::MetroTheme::SurfaceElevated);
                        g->FillRectangle(eraseBg, bx, y, pSz.Width, pSz.Height);
                        delete eraseBg;
                        TextRenderer::DrawText(g, colA[i], fNorm, System::Drawing::Rectangle(bx, y, pSz.Width + 2, pSz.Height + 2), MetroEXControls::MetroTheme::AccentHover, TextFormatFlags::SingleLine | TextFormatFlags::NoPrefix);
                    }
                }
                y += sz.Height + SetSc(2);
            } else if (k == 4) {
                y += SetSc(2);
                if (g != nullptr) {
                    System::Drawing::Pen^ dp = gcnew System::Drawing::Pen(cDiv, 1.0f);
                    g->DrawLine(dp, padX, y, padX + availW, y);
                    delete dp;
                }
                y += SetSc(5);
            }
        }

        delete fNorm;
        delete fBold;
        delete fHead;
        return y + SetSc(4);
    }

    void DlgSettings::LayoutTexBumpHelpContent() {
        if (!this->pnlTexBumpHelpScroll || !this->pnlTexBumpHelpContent) return;
        const int scrollW = (std::max)(140, this->pnlTexBumpHelpScroll->ClientSize.Width);
        const int scrollH = (std::max)(100, this->pnlTexBumpHelpScroll->ClientSize.Height);
        int contentW = scrollW;
        int neededH = (mHelpOverlayKind == 1)
            ? this->RenderOrMeasureSoundHelp(nullptr, contentW)
            : this->RenderOrMeasureTexBumpHelp(nullptr, contentW);
        if (neededH > scrollH) {
            contentW = (std::max)(140, scrollW - SystemInformation::VerticalScrollBarWidth - 2);
            neededH = (mHelpOverlayKind == 1)
                ? this->RenderOrMeasureSoundHelp(nullptr, contentW)
                : this->RenderOrMeasureTexBumpHelp(nullptr, contentW);
        }
        this->pnlTexBumpHelpScroll->AutoScrollPosition = Point(0, 0);
        this->pnlTexBumpHelpContent->Location = Point(0, 0);
        this->pnlTexBumpHelpContent->Size = System::Drawing::Size(contentW, (std::max)(scrollH, neededH));
        this->pnlTexBumpHelpContent->Invalidate();
    }

    void DlgSettings::pnlTexBumpHelpContent_Paint(System::Object^, System::Windows::Forms::PaintEventArgs^ e) {
        if (!this->pnlTexBumpHelpContent || !e) return;
        if (mHelpOverlayKind == 1) {
            this->RenderOrMeasureSoundHelp(e->Graphics, this->pnlTexBumpHelpContent->Width);
        } else {
            this->RenderOrMeasureTexBumpHelp(e->Graphics, this->pnlTexBumpHelpContent->Width);
        }
    }

    void DlgSettings::btnTexBumpHelp_Click(System::Object^, System::EventArgs^) {
        if (!this->pnlTexBumpHelpOverlay) return;
        const bool wasSameOpen = this->pnlTexBumpHelpOverlay->Visible && (mHelpOverlayKind == 0);
        if (!wasSameOpen) {
            mHelpOverlayKind = 0;
            this->lblTexBumpHelpTitle->Text = MetroEXControls::UiStrings::T(
                L"How 4A _bump -> Normal & PBR Conversion Works",
                L"Как работает конвертация 4A _bump -> Normal & PBR");
            this->LayoutTexBumpHelpContent();
            this->pnlTexBumpHelpOverlay->Visible = true;
            this->pnlTexBumpHelpOverlay->BringToFront();
            this->pnlTexBumpHelpOverlay->Invalidate(true);
        } else {
            this->pnlTexBumpHelpOverlay->Visible = false;
        }
    }

    void DlgSettings::btnSndHelp_Click(System::Object^, System::EventArgs^) {
        if (!this->pnlTexBumpHelpOverlay) return;
        const bool wasSameOpen = this->pnlTexBumpHelpOverlay->Visible && (mHelpOverlayKind == 1);
        if (!wasSameOpen) {
            mHelpOverlayKind = 1;
            this->lblTexBumpHelpTitle->Text = MetroEXControls::UiStrings::T(
                L"How Audio Export & WAV DSP Settings Work",
                L"Как работают расширенные настройки звука (WAV DSP)");
            this->LayoutTexBumpHelpContent();
            this->pnlTexBumpHelpOverlay->Visible = true;
            this->pnlTexBumpHelpOverlay->BringToFront();
            this->pnlTexBumpHelpOverlay->Invalidate(true);
        } else {
            this->pnlTexBumpHelpOverlay->Visible = false;
        }
    }

    void DlgSettings::btnTexBumpHelpClose_Click(System::Object^, System::EventArgs^) {
        if (this->pnlTexBumpHelpOverlay) {
            this->pnlTexBumpHelpOverlay->Visible = false;
        }
    }

    void DlgSettings::pnlTexBumpHelpOverlay_Paint(System::Object^, System::Windows::Forms::PaintEventArgs^ e) {
        if (!this->pnlTexBumpHelpOverlay || !e) return;
        System::Drawing::Pen^ pen = gcnew System::Drawing::Pen(MetroEXControls::MetroTheme::AccentPrimary, 1.0f);
        e->Graphics->DrawRectangle(pen, 0, 0, this->pnlTexBumpHelpOverlay->Width - 1, this->pnlTexBumpHelpOverlay->Height - 1);
        delete pen;
    }

    void DlgSettings::tabControl1_SelectedIndexChanged(System::Object^, System::EventArgs^) {
        if (this->pnlTexBumpHelpOverlay && this->pnlTexBumpHelpOverlay->Visible) {
            this->pnlTexBumpHelpOverlay->Visible = false;
        }
    }

    void DlgSettings::DismissTexBumpHelp_MouseDown(System::Object^, System::Windows::Forms::MouseEventArgs^) {
        if (this->pnlTexBumpHelpOverlay && this->pnlTexBumpHelpOverlay->Visible) {
            this->pnlTexBumpHelpOverlay->Visible = false;
        }
    }

    void DlgSettings::btnCancel_Click(System::Object^ sender, System::EventArgs^ e) {
        this->DialogResult = System::Windows::Forms::DialogResult::Cancel;
        this->Close();
    }

    void DlgSettings::btnOK_Click(System::Object^ sender, System::EventArgs^ e) {
        MEXSettings& s = MEXSettings::Get();

        // textures
        if (this->radioTexAsDDS->Checked) {
            s.extraction.textureFormat = MEXSettings::Extraction::TexFormat::Dds;
        } else if (this->radioTexAsLegacyDDS->Checked) {
            s.extraction.textureFormat = MEXSettings::Extraction::TexFormat::LegacyDds;
        } else if (this->radioTexAsTGA->Checked) {
            s.extraction.textureFormat = MEXSettings::Extraction::TexFormat::Tga;
        } else {
            s.extraction.textureFormat = MEXSettings::Extraction::TexFormat::Png;
        }
        const int mipModeIdx = (this->cmbTexMipMode->SelectedIndex >= 0) ? this->cmbTexMipMode->SelectedIndex : 0;
        s.extraction.textureExportAllMips = (mipModeIdx == 2);
        s.extraction.textureExportSelectedMipOnly = (mipModeIdx == 1);
        s.extraction.textureExportFallbackLowerMip = this->chkTexExportFallbackLower->Checked;
        s.extraction.rawExportIncludeTextures = this->chkTexRawFolderInclude->Checked;
        {
            int bIdx = this->cmbTexBumpMode->SelectedIndex;
            if (bIdx < 0 || bIdx > 3) bIdx = 0;
            s.extraction.bumpExportMode = scast<BumpExportMode>(bIdx);
        }
        s.extraction.normalMapConvention = (this->cmbTexNormalConvention->SelectedIndex == 1)
            ? NormalMapConvention::DirectX
            : NormalMapConvention::OpenGL;
        s.extraction.roughnessFormula = (this->cmbTexRoughnessFormula->SelectedIndex == 1)
            ? RoughnessFormula::StrictInvertR
            : RoughnessFormula::PbrCalibrated;
        {
            int sIdx = this->cmbTexNormalStrength->SelectedIndex;
            if (sIdx < 0 || sIdx >= 6) sIdx = 2;
            s.extraction.bumpNormalStrengthPct = kNormalStrengthSteps[sIdx];
        }
        s.extraction.pbrExportRoughness = this->chkTexPbrRoughness->Checked;
        s.extraction.pbrExportSpecular = this->chkTexPbrSpecular->Checked;
        s.extraction.pbrExportHeight = this->chkTexPbrHeight->Checked;

        // models
        if (this->radioMdlAsOBJ->Checked) {
            s.extraction.modelFormat = MEXSettings::Extraction::MdlFormat::Obj;
        } else {
            s.extraction.modelFormat = MEXSettings::Extraction::MdlFormat::Fbx;
        }

        s.extraction.modelSaveWithAnims = this->chkMdlExportAnims->Checked;
        s.extraction.modelSaveWithTextures = this->chkMdlSaveWithTextures->Checked;
        s.extraction.modelExcludeCollision = this->chkMdlExcludeCollision->Checked;
        s.extraction.modelSaveSurfaceSet = this->chkMdlSaveSurfaceTextures->Checked;
        s.extraction.modelSaveLods = this->chkMdlExportLods->Checked;
        {
            int smIdx = this->cmbMdlScaleMode->SelectedIndex;
            if (smIdx < 0 || smIdx > 2) smIdx = 0;
            s.extraction.modelScaleMode = scast<ModelScaleMode>(smIdx);
        }
        s.extraction.modelRelativeTexPaths = this->chkMdlRelativeTexPaths->Checked;
        s.extraction.modelExportLocators = this->chkMdlExportLocators->Checked;
        s.extraction.modelApplyBaseFacePose = this->chkMdlApplyBaseFacePose->Checked;
        s.extraction.modelExportUv1AndVao = this->chkMdlExportUv1AndVao->Checked;
        s.extraction.modelBakePoseToObj = this->chkMdlBakePoseToObj->Checked;
        s.extraction.folderSkipAuxMeshFiles = this->chkMdlFolderSkipAuxMesh->Checked;
        s.extraction.folderAttachmentsMode = ComboIdxToAttachmentsMode(this->cmbMdlFolderAttachments->SelectedIndex);
        {
            static const int kThreadPresets[] = { 0, 1, 2, 4, 6, 8, 12 };
            int tIdx = this->cmbExportThreads->SelectedIndex;
            if (tIdx < 0 || tIdx >= 7) tIdx = 0;
            s.extraction.exportMaxThreads = kThreadPresets[tIdx];
        }

        // animations & FaceFX (Stage 4)
        {
            int pIdx = this->cmbAnimPolicy->SelectedIndex;
            if (pIdx < 0 || pIdx > 4) pIdx = 1;
            s.extraction.animSelectionPolicy = scast<mex::AnimSelectionPolicy>(pIdx);
        }
        {
            int pkIdx = this->cmbAnimPackaging->SelectedIndex;
            if (pkIdx < 0 || pkIdx > 2) pkIdx = 0;
            s.extraction.animPackagingMode = scast<mex::AnimPackagingMode>(pkIdx);
            s.extraction.modelAnimsSeparate = (pkIdx > 0);
        }
        {
            int cfIdx = this->cmbAnimContentFilter->SelectedIndex;
            if (cfIdx < 0 || cfIdx > 2) cfIdx = 0;
            s.extraction.animClipContentFilter = scast<mex::AnimClipContentFilter>(cfIdx);
        }
        s.extraction.preserveArchivePaths           = this->chkPreserveArchivePaths->Checked;
        s.extraction.folderDeduplicateSkeletonAnims = this->chkFolderDedupSkelAnims->Checked;
        s.extraction.animInheritViewportLayers      = this->chkAnimInheritVp->Checked;
        {
            int rmIdx = this->cmbAnimRootMotion->SelectedIndex;
            if (rmIdx < 0 || rmIdx > 3) rmIdx = 0;
            s.extraction.animRootMotionMode = scast<RootMotionMode>(rmIdx);
        }
        {
            int ptIdx = this->cmbAnimPartition->SelectedIndex;
            if (ptIdx < 0 || ptIdx > 2) ptIdx = 0;
            s.extraction.animPartitionMode = scast<AnimPartitionMode>(ptIdx);
        }
        s.extraction.animApplyChunk34Subst     = this->chkAnimChunk34->Checked;
        s.extraction.animApplyFaceDelta        = this->chkAnimFaceDelta->Checked;
        s.extraction.animEvalDrivenBones       = this->chkAnimDrivenBones->Checked;
        s.extraction.animHudDeltaAutoBase      = this->chkAnimHudDelta->Checked;
        s.extraction.animApplyWeaponAuxOverlay = this->chkAnimAuxOverlay->Checked;
        s.extraction.faceFxExportFps           = (this->cmbFaceFxFps->SelectedIndex == 1) ? 30 : 60;
        s.extraction.faceFxLoopBodyToSpeech    = this->chkFaceFxLoopBody->Checked;
        s.extraction.faceFxIncludeHeadBone     = this->chkFaceFxIncludeHeadBone->Checked;
        s.extraction.faceFxExportAudio         = this->chkFaceFxExportAudio->Checked;

        // sounds
        if (this->radioSndAsOGG->Checked) {
            s.extraction.soundFormat = MEXSettings::Extraction::SndFormat::Ogg;
        } else {
            s.extraction.soundFormat = MEXSettings::Extraction::SndFormat::Wav;
        }
        {
            int srIdx = this->cmbSndSampleRate->SelectedIndex;
            if (srIdx < 0 || srIdx > 3) srIdx = 0;
            s.extraction.soundSampleRateMode = scast<SoundSampleRateMode>(srIdx);
        }
        {
            int chIdx = this->cmbSndChannels->SelectedIndex;
            if (chIdx < 0 || chIdx > 2) chIdx = 0;
            s.extraction.soundChannelMode = scast<SoundChannelMode>(chIdx);
        }
        {
            int bdIdx = this->cmbSndBitDepth->SelectedIndex;
            if (bdIdx < 0 || bdIdx > 2) bdIdx = 0;
            s.extraction.soundBitDepth = scast<SoundBitDepth>(bdIdx);
        }
        {
            int nmIdx = this->cmbSndNormalize->SelectedIndex;
            if (nmIdx < 0 || nmIdx > 3) nmIdx = 0;
            s.extraction.soundNormalizeMode = scast<SoundNormalizeMode>(nmIdx);
        }
        s.extraction.soundRemoveDcOffset = this->chkSndRemoveDc->Checked;
        s.extraction.soundTrimSilence    = this->chkSndTrimSilence->Checked;

        // stuff
        s.extraction.askEveryTime = this->chkExportAskEveryTime->Checked;

        // mcp & studio ui
        s.mcp.enabled = this->chkMcpEnabled->Checked;
        s.mcp.autoStart = this->chkMcpAutoStart->Checked;
        int parsedPort = 48080;
        if (System::Int32::TryParse(this->txtMcpPort->Text, parsedPort) && parsedPort >= 1024 && parsedPort <= 65535) {
            s.mcp.port = scast<uint16_t>(parsedPort);
        }
        s.ui.uiLanguage = (this->cmbUiLanguage->SelectedIndex == 0) ? "ru" : "en";
        s.ui.deepCollapseTree = this->chkDeepCollapseTree->Checked;
        s.ui.logUserActions = this->chkLogUserActions->Checked;
        s.ui.writeSessionLogFile = this->chkWriteSessionLog->Checked;
        s.ui.autoSwitchObjectsToTextures = this->chkAutoSwitchObjectsToTextures->Checked;
        s.ui.useMetroArchiveIcons = this->chkUseMetroArchiveIcons->Checked;
        s.ui.useNixieTelemetry = this->chkUseNixieTelemetry->Checked;
        {
            int idx = this->cmbUiScale->SelectedIndex;
            if (idx < 0) idx = 2;
            if (idx > 4) idx = 4;
            s.ui.uiScalePct = 50 + idx * 25;
        }

        s.Save();

        this->DialogResult = System::Windows::Forms::DialogResult::OK;
        this->Close();
    }
}

