#include "DlgExportAnimation.h"
#include "DlgMotionSelector.h"
#include "UIHelpers.h"
#include "mex_settings.h"
#include "core/FbxWorkerPool.h"
#include "metro/MetroModel.h"
#include "metro/MetroFaceFX.h"

#include <algorithm>
#include <cstdio>

using namespace System;
using namespace System::Drawing;
using namespace System::Windows::Forms;
using namespace MetroEXControls;

namespace MetroEX {

namespace {
    static int ASc(int px) {
        return MetroTheme::S(px);
    }

    static String^ TAnim(const wchar_t* en, const wchar_t* ru) {
        return UiStrings::T(gcnew String(en), gcnew String(ru));
    }
}

DlgExportAnimation::DlgExportAnimation(MetroModel* model,
                                       const MetroFaceFX* runtimeFaceFX,
                                       const bool faceFxMode,
                                       const int activeMotionIdx,
                                       const MyArray<size_t>& selectedMotionIndices,
                                       const MyArray<size_t>& filteredMotionIndices,
                                       const AnimLayerExportConfig& initialLayers,
                                       const bool defaultExportFxAudio,
                                       System::Action<int>^ previewCallback,
                                       const MyArray<int>* selectedFaceFxIndices,
                                       const MyArray<int>* filteredFaceFxIndices)
    : mModel(model)
    , mRuntimeFaceFX(runtimeFaceFX)
    , mFaceFxMode(faceFxMode)
    , mActiveMotionIdx(activeMotionIdx)
    , mDefaultExportFxAudio(defaultExportFxAudio)
    , mPreviewCallback(previewCallback)
    , mSelectedIndices(new MyArray<size_t>(selectedMotionIndices))
    , mFilteredIndices(new MyArray<size_t>(filteredMotionIndices))
    , mSelectedFxIndices(new MyArray<int>(selectedFaceFxIndices ? *selectedFaceFxIndices : MyArray<int>()))
    , mFilteredFxIndices(new MyArray<int>(filteredFaceFxIndices ? *filteredFaceFxIndices : MyArray<int>()))
    , mLayers(new AnimLayerExportConfig(initialLayers))
    , mResultSpec(new mex::MotionBatchExportSpec())
    , mToolTip(nullptr)
    , mLblContentFilter(nullptr)
    , mCmbContentFilter(nullptr)
    , mPnlFxSourceGroup(nullptr)
    , mRadFxSrcCurrent(nullptr)
    , mRadFxSrcSelected(nullptr)
    , mRadFxSrcFiltered(nullptr)
    , mPnlFxLayerGroup(nullptr)
    , mRadFxStandalone(nullptr)
    , mRadFxLayered(nullptr)
    , mLblFxFps(nullptr)
    , mCmbFxFps(nullptr)
    , mChkFxIncludeHead(nullptr)
    , mChkFxLoopBody(nullptr)
    , mChkExportFxAudio(nullptr)
    , mLblPackaging(nullptr)
    , mCmbPackaging(nullptr)
    , mChkLayerFaceFx(nullptr)
    , mFontTitle(nullptr)
    , mFontSub(nullptr)
    , mFontMono(nullptr) {
    this->BuildUi();
    this->ApplyLayoutAndScale();
    this->UpdateUiState();
}

DlgExportAnimation::~DlgExportAnimation() {
    this->!DlgExportAnimation();
}

DlgExportAnimation::!DlgExportAnimation() {
    if (mSelectedIndices)   { delete mSelectedIndices;   mSelectedIndices   = nullptr; }
    if (mFilteredIndices)   { delete mFilteredIndices;   mFilteredIndices   = nullptr; }
    if (mSelectedFxIndices) { delete mSelectedFxIndices; mSelectedFxIndices = nullptr; }
    if (mFilteredFxIndices) { delete mFilteredFxIndices; mFilteredFxIndices = nullptr; }
    if (mLayers)            { delete mLayers;            mLayers            = nullptr; }
    if (mResultSpec)        { delete mResultSpec;        mResultSpec        = nullptr; }
    if (mToolTip)           { delete mToolTip;           mToolTip           = nullptr; }
    if (mFontTitle)         { delete mFontTitle;         mFontTitle         = nullptr; }
    if (mFontSub)           { delete mFontSub;           mFontSub           = nullptr; }
    if (mFontMono)          { delete mFontMono;          mFontMono          = nullptr; }
}

void DlgExportAnimation::OnHandleCreated(EventArgs^ e) {
    Form::OnHandleCreated(e);
    DarkTitleBar::ApplyToForm(this);
}

void DlgExportAnimation::CopyResultSpec(mex::MotionBatchExportSpec& outSpec) {
    if (mResultSpec) {
        outSpec = *mResultSpec;
    }
}

void DlgExportAnimation::CopyUpdatedSelectedIndices(MyArray<size_t>& outIndices) {
    if (mSelectedIndices) {
        outIndices = *mSelectedIndices;
    }
}

bool DlgExportAnimation::WantsFolderPicker() {
    if (!mResultSpec) return false;
    if (mResultSpec->exportAsSharedSkeletonLibrary) return true;
    if (!mResultSpec->faceFxAnimIndices.empty()) {
        return (mResultSpec->faceFxAnimIndices.size() > 1 && mResultSpec->separateFiles);
    }
    return !mResultSpec->animLayers.faceFxStandalone &&
           mResultSpec->motionIndices.size() > 1 &&
           mResultSpec->separateFiles;
}

void DlgExportAnimation::CollectFilteredMotionIndices(const MyArray<size_t>& raw, MyArray<size_t>& outFiltered) {
    outFiltered.clear();
    if (!mModel) return;
    const int filterIdx = (mCmbContentFilter != nullptr) ? mCmbContentFilter->SelectedIndex : 0;
    const size_t nM = mModel->GetNumMotions();
    outFiltered.reserve(raw.size());
    for (size_t idx : raw) {
        if (idx >= nM) continue;
        if (filterIdx == 1 || filterIdx == 2) {
            const bool isFace = MetroModel::IsFacialMotionName(mModel->GetMotionName(idx), mModel->GetMotionPath(idx));
            if (filterIdx == 1 && isFace) continue;
            if (filterIdx == 2 && !isFace) continue;
        }
        outFiltered.push_back(idx);
    }
}

size_t DlgExportAnimation::ResolveCurrentClipCount() {
    if (mFaceFxMode) {
        if (!mRuntimeFaceFX || !mRuntimeFaceFX->IsLoaded()) return 0u;
        if (mRadFxSrcSelected && mRadFxSrcSelected->Checked) {
            return mSelectedFxIndices ? mSelectedFxIndices->size() : 0u;
        }
        if (mRadFxSrcFiltered && mRadFxSrcFiltered->Checked) {
            return mFilteredFxIndices ? mFilteredFxIndices->size() : 0u;
        }
        if (mRadFxSrcCurrent && mRadFxSrcCurrent->Checked) {
            return (mLayers->faceFxAnimIdx >= 0 && scast<size_t>(mLayers->faceFxAnimIdx) < mRuntimeFaceFX->GetNumAnims()) ? 1u : 0u;
        }
        return 0u;
    }

    if (!mModel) return 0u;
    MyArray<size_t> raw;
    if (mRadSrcCurrent && mRadSrcCurrent->Checked) {
        if (mActiveMotionIdx >= 0 && scast<size_t>(mActiveMotionIdx) < mModel->GetNumMotions()) {
            raw.push_back(scast<size_t>(mActiveMotionIdx));
        }
    } else if (mRadSrcSelected && mRadSrcSelected->Checked) {
        if (mSelectedIndices) raw = *mSelectedIndices;
    } else if (mRadSrcFiltered && mRadSrcFiltered->Checked) {
        if (mFilteredIndices) raw = *mFilteredIndices;
    } else if (mRadSrcAll && mRadSrcAll->Checked) {
        raw.reserve(mModel->GetNumMotions());
        for (size_t i = 0; i < mModel->GetNumMotions(); ++i) raw.push_back(i);
    }
    MyArray<size_t> flt;
    this->CollectFilteredMotionIndices(raw, flt);
    return flt.size();
}

void DlgExportAnimation::BuildUi() {
    this->Name = L"DlgExportAnimation";
    this->Text = mFaceFxMode
        ? TAnim(L"MetroEX Studio — Export FaceFX Speech", L"MetroEX Studio — Экспорт мимики FaceFX")
        : TAnim(L"MetroEX Studio — Export Animation(s)", L"MetroEX Studio — Экспорт анимаций");
    this->FormBorderStyle = System::Windows::Forms::FormBorderStyle::FixedDialog;
    this->MaximizeBox = false;
    this->MinimizeBox = false;
    this->StartPosition = FormStartPosition::CenterParent;
    this->ShowInTaskbar = false;
    this->BackColor = MetroTheme::SurfaceBase;
    this->ForeColor = MetroTheme::TextPrimary;

    mToolTip = gcnew ToolTip();
    mToolTip->AutoPopDelay = 20000;
    mToolTip->InitialDelay = 280;
    mToolTip->ReshowDelay  = 120;
    mToolTip->ShowAlways   = true;

    mFontTitle = gcnew System::Drawing::Font(L"Bahnschrift Condensed", MetroTheme::SF(13.0f), FontStyle::Bold);
    mFontSub   = gcnew System::Drawing::Font(L"Consolas", MetroTheme::SF(8.4f), FontStyle::Regular);
    mFontMono  = gcnew System::Drawing::Font(L"Consolas", MetroTheme::SF(8.6f), FontStyle::Regular);

    mPnlHeader = gcnew Panel();
    mPnlHeader->Name = L"pnlAnimExpHdr";
    mPnlHeader->BackColor = MetroTheme::SurfacePanel;
    mPnlHeader->Paint += gcnew PaintEventHandler(this, &DlgExportAnimation::OnHeaderPaint);
    this->Controls->Add(mPnlHeader);

    const size_t totalMots = mModel ? mModel->GetNumMotions() : 0;
    const bool hasActiveBody = (mModel != nullptr && mActiveMotionIdx >= 0 && scast<size_t>(mActiveMotionIdx) < totalMots);
    String^ activeBodyName = hasActiveBody ? ToNetString(mModel->GetMotionName(scast<size_t>(mActiveMotionIdx))) : String::Empty;
    const bool hasActiveFx = (mRuntimeFaceFX != nullptr && mRuntimeFaceFX->IsLoaded() &&
                              mLayers->faceFxAnimIdx >= 0 && scast<size_t>(mLayers->faceFxAnimIdx) < mRuntimeFaceFX->GetNumAnims());

    // Source group
    mGrpSource = gcnew GroupBox();
    mGrpSource->Name = L"grpAnimExpSource";
    mGrpSource->Text = mFaceFxMode
        ? TAnim(L"FaceFX Clips & Layering Mode", L"Реплики FaceFX и режим наложения")
        : TAnim(L"Animation Clips to Export", L"Набор клипов для экспорта");
    this->Controls->Add(mGrpSource);

    if (!mFaceFxMode) {
        mRadSrcCurrent = gcnew RadioButton();
        mRadSrcCurrent->Name = L"radAnimSrcCurrent";
        mRadSrcCurrent->UseMnemonic = false;
        mRadSrcCurrent->Enabled = hasActiveBody;
        mRadSrcCurrent->Text = hasActiveBody
            ? (TAnim(L"Current active clip: ", L"Текущий активный клип: ") + activeBodyName)
            : TAnim(L"Current active clip (none selected)", L"Текущий активный клип (не выбран)");
        mRadSrcCurrent->CheckedChanged += gcnew EventHandler(this, &DlgExportAnimation::OnSourceChanged);
        mToolTip->SetToolTip(mRadSrcCurrent, TAnim(
            L"Export only the single animation clip currently selected in the viewport.",
            L"Экспортировать только один текущий клип, выбранный сейчас во вьюпорте."));
        mGrpSource->Controls->Add(mRadSrcCurrent);

        mRadSrcSelected = gcnew RadioButton();
        mRadSrcSelected->Name = L"radAnimSrcSelected";
        mRadSrcSelected->UseMnemonic = false;
        mRadSrcSelected->Text = TAnim(L"Selected clips (", L"Выбранные клипы (") +
                                scast<int>(mSelectedIndices->size()).ToString() + L")";
        mRadSrcSelected->CheckedChanged += gcnew EventHandler(this, &DlgExportAnimation::OnSourceChanged);
        mToolTip->SetToolTip(mRadSrcSelected, TAnim(
            L"Export the exact custom set of clips chosen in the Animation Selector (or from your saved skeleton profile).",
            L"Экспортировать точно выбранный набор клипов из окна выбора (или из сохранённого профиля скелета)."));
        mGrpSource->Controls->Add(mRadSrcSelected);

        mBtnOpenSelector = gcnew Button();
        mBtnOpenSelector->Name = L"btnAnimOpenSelector";
        mBtnOpenSelector->Text = TAnim(L"Select Clips...", L"Выбор клипов...");
        mBtnOpenSelector->UseMnemonic = false;
        mBtnOpenSelector->Click += gcnew EventHandler(this, &DlgExportAnimation::OnOpenSelectorClick);
        mToolTip->SetToolTip(mBtnOpenSelector, TAnim(
            L"Open the 2-pane Animation Selector to pick folders, prefixes, or individual clips for this model.",
            L"Открыть двухпанельное окно выбора анимаций (по папкам VFS, префиксам или свойствам движка)."));
        mGrpSource->Controls->Add(mBtnOpenSelector);

        mRadSrcFiltered = gcnew RadioButton();
        mRadSrcFiltered->Name = L"radAnimSrcFiltered";
        mRadSrcFiltered->UseMnemonic = false;
        mRadSrcFiltered->Enabled = !mFilteredIndices->empty();
        mRadSrcFiltered->Text = TAnim(L"Filtered inspector list (", L"Отфильтрованные в списке инспектора (") +
                                scast<int>(mFilteredIndices->size()).ToString() + L")";
        mRadSrcFiltered->CheckedChanged += gcnew EventHandler(this, &DlgExportAnimation::OnSourceChanged);
        mToolTip->SetToolTip(mRadSrcFiltered, TAnim(
            L"Export every animation currently matching your search box, category, and generation filter on the Motions tab.",
            L"Экспортировать все клипы, которые сейчас отображаются на вкладке «Анимации» с учётом поиска и фильтров."));
        mGrpSource->Controls->Add(mRadSrcFiltered);

        mRadSrcAll = gcnew RadioButton();
        mRadSrcAll->Name = L"radAnimSrcAll";
        mRadSrcAll->UseMnemonic = false;
        mRadSrcAll->Enabled = (totalMots > 0);
        mRadSrcAll->Text = TAnim(L"All skeleton array clips (", L"Весь массив скелета (") +
                           scast<int>(totalMots).ToString() + L")";
        mRadSrcAll->CheckedChanged += gcnew EventHandler(this, &DlgExportAnimation::OnSourceChanged);
        mToolTip->SetToolTip(mRadSrcAll, TAnim(
            L"Export every clip in this skeleton array without restriction (may take several minutes on human.skeleton.bin with 4,045 clips).",
            L"Экспортировать абсолютно все клипы массива скелета (на human.skeleton.bin с 4 045 клипами займёт заметное время)."));
        mGrpSource->Controls->Add(mRadSrcAll);

        mLblContentFilter = gcnew Label();
        mLblContentFilter->Name = L"lblAnimExpContentFilter";
        mLblContentFilter->AutoSize = true;
        mLblContentFilter->UseMnemonic = false;
        mLblContentFilter->Text = TAnim(L"Clip filter:", L"Состав клипов:");
        mGrpSource->Controls->Add(mLblContentFilter);

        mCmbContentFilter = gcnew DarkComboBox();
        mCmbContentFilter->Name = L"cmbAnimExpContentFilter";
        mCmbContentFilter->DropDownStyle = ComboBoxStyle::DropDownList;
        mCmbContentFilter->Items->Add(TAnim(L"All (body + face)", L"Все (тело + лицо)"));
        mCmbContentFilter->Items->Add(TAnim(L"Body only (skip face_* / facial .m2)", L"Только тело (пропускать face_* / лицо)"));
        mCmbContentFilter->Items->Add(TAnim(L"Face only (face_* / blink deltas)", L"Только лицо (face_* / моргание)"));
        {
            int cf = scast<int>(MEXSettings::Get().extraction.animClipContentFilter);
            if (cf < 0 || cf > 2) cf = 0;
            mCmbContentFilter->SelectedIndex = cf;
        }
        mCmbContentFilter->SelectedIndexChanged += gcnew EventHandler(this, &DlgExportAnimation::OnSourceChanged);
        mToolTip->SetToolTip(mCmbContentFilter, TAnim(
            L"Filters which clip types are exported:\n"
            L"• All: exports both body clips (0 facial curves) and facial .m2 clips (into _face/ in Shared Library mode).\n"
            L"• Body only: exports only locomotion/combat/idle body clips (clean Blender NLA body bank).\n"
            L"• Face only: exports only facial .m2 clips (blinks, facial expressions).",
            L"Фильтр состава экспортируемых клипов:\n"
            L"• Все: выгружает клипы тела (0 кривых лица) и лицевые .m2 (в режиме «Общая библиотека» лицо идёт в _face\\ через дельта-ретаргет).\n"
            L"• Только тело: выгружает строго анимации тела (идеальный общий банк для Blender NLA).\n"
            L"• Только лицо: выгружает только лицевые .m2 (моргание, эмоции)."));
        mGrpSource->Controls->Add(mCmbContentFilter);

        mLblSourceWarn = gcnew Label();
        mLblSourceWarn->Name = L"lblAnimSrcWarn";
        mLblSourceWarn->Font = mFontSub;
        mLblSourceWarn->ForeColor = Color::FromArgb(238, 178, 72);
        mLblSourceWarn->UseMnemonic = false;
        mGrpSource->Controls->Add(mLblSourceWarn);

        if (!mSelectedIndices->empty() && !hasActiveBody) {
            mRadSrcSelected->Checked = true;
        } else if (hasActiveBody) {
            mRadSrcCurrent->Checked = true;
        } else if (!mSelectedIndices->empty()) {
            mRadSrcSelected->Checked = true;
        } else if (!mFilteredIndices->empty()) {
            mRadSrcFiltered->Checked = true;
        } else {
            mRadSrcAll->Checked = true;
        }
    } else {
        // Sub-panel 1: FaceFX clip set selection (independent RadioButton group!)
        mPnlFxSourceGroup = gcnew Panel();
        mPnlFxSourceGroup->Name = L"pnlFxSrcGroup";
        mPnlFxSourceGroup->BackColor = Color::Transparent;
        mGrpSource->Controls->Add(mPnlFxSourceGroup);

        String^ fxCurrentTitle = TAnim(L"Current FaceFX clip (none selected)", L"Текущая реплика FaceFX (не выбрана)");
        if (hasActiveFx) {
            const FaceFXAnimInfo& fi = mRuntimeFaceFX->GetAnimInfo(scast<size_t>(mLayers->faceFxAnimIdx));
            const float dur = (std::max)(0.0f, fi.endTime - fi.startTime);
            char buf[64];
            std::snprintf(buf, sizeof(buf), "%.2fs", dur);
            fxCurrentTitle = TAnim(L"Current clip: ", L"Текущая реплика: ") +
                             ToNetString(fi.groupName + " / " + fi.animName) + L"  [" + gcnew String(buf) + L"]";
        }

        mRadFxSrcCurrent = gcnew RadioButton();
        mRadFxSrcCurrent->Name = L"radFxSrcCurrent";
        mRadFxSrcCurrent->UseMnemonic = false;
        mRadFxSrcCurrent->Enabled = hasActiveFx;
        mRadFxSrcCurrent->Text = fxCurrentTitle;
        mRadFxSrcCurrent->CheckedChanged += gcnew EventHandler(this, &DlgExportAnimation::OnSourceChanged);
        mToolTip->SetToolTip(mRadFxSrcCurrent, TAnim(
            L"Export only the single FaceFX speech clip currently active in the inspector.",
            L"Экспортировать только одну текущую реплику FaceFX, выбранную в инспекторе."));
        mPnlFxSourceGroup->Controls->Add(mRadFxSrcCurrent);

        const size_t selFxCnt = mSelectedFxIndices ? mSelectedFxIndices->size() : 0u;
        mRadFxSrcSelected = gcnew RadioButton();
        mRadFxSrcSelected->Name = L"radFxSrcSelected";
        mRadFxSrcSelected->UseMnemonic = false;
        mRadFxSrcSelected->Enabled = (selFxCnt > 0);
        mRadFxSrcSelected->Text = TAnim(L"Selected in FaceFX list (", L"Выделенные в списке FaceFX (") +
                                  scast<int>(selFxCnt).ToString() +
                                  TAnim(L")  [Ctrl/Shift/Ctrl+A]", L")  [Ctrl/Shift/Ctrl+A]");
        mRadFxSrcSelected->CheckedChanged += gcnew EventHandler(this, &DlgExportAnimation::OnSourceChanged);
        mToolTip->SetToolTip(mRadFxSrcSelected, TAnim(
            L"Batch-export all FaceFX lines highlighted in the inspector list (use Ctrl+Click, Shift+Click, or Ctrl+A in the FaceFX tab).",
            L"Пакетно экспортировать все реплики, выделенные в списке FaceFX (используйте Ctrl+Клик, Shift+Клик или Ctrl+A на вкладке FaceFX)."));
        mPnlFxSourceGroup->Controls->Add(mRadFxSrcSelected);

        const size_t fltFxCnt = mFilteredFxIndices ? mFilteredFxIndices->size() : 0u;
        mRadFxSrcFiltered = gcnew RadioButton();
        mRadFxSrcFiltered->Name = L"radFxSrcFiltered";
        mRadFxSrcFiltered->UseMnemonic = false;
        mRadFxSrcFiltered->Enabled = (fltFxCnt > 0);
        mRadFxSrcFiltered->Text = TAnim(L"All filtered in FaceFX list (", L"Все отфильтрованные в списке FaceFX (") +
                                  scast<int>(fltFxCnt).ToString() + L")";
        mRadFxSrcFiltered->CheckedChanged += gcnew EventHandler(this, &DlgExportAnimation::OnSourceChanged);
        mToolTip->SetToolTip(mRadFxSrcFiltered, TAnim(
            L"Batch-export every FaceFX clip matching your current search text and voiced-only (♪) filter (e.g. type 'khan_' + ♪ to export all Khan voice lines in parallel).",
            L"Пакетно экспортировать все реплики FaceFX, подходящие под ваш поиск и фильтр озвучки (♪) (например, введите «khan_» + ♪, чтобы за один клик выгрузить все озвученные реплики Хана)."));
        mPnlFxSourceGroup->Controls->Add(mRadFxSrcFiltered);

        if (selFxCnt > 1) {
            mRadFxSrcSelected->Checked = true;
        } else if (hasActiveFx) {
            mRadFxSrcCurrent->Checked = true;
        } else if (fltFxCnt > 0) {
            mRadFxSrcFiltered->Checked = true;
        } else {
            mRadFxSrcCurrent->Checked = true;
        }

        // Sub-panel 2: FaceFX layering mode (independent RadioButton group!)
        mPnlFxLayerGroup = gcnew Panel();
        mPnlFxLayerGroup->Name = L"pnlFxLayerGroup";
        mPnlFxLayerGroup->BackColor = Color::Transparent;
        mGrpSource->Controls->Add(mPnlFxLayerGroup);

        mRadFxStandalone = gcnew RadioButton();
        mRadFxStandalone->Name = L"radFxStandalone";
        mRadFxStandalone->UseMnemonic = false;
        mRadFxStandalone->Text = TAnim(
            L"FaceFX facial only — clean NLA layer (recommended for Blender/UE)",
            L"Только мимика FaceFX — чистый NLA-слой (рекомендуется для Blender/UE)");
        mRadFxStandalone->CheckedChanged += gcnew EventHandler(this, &DlgExportAnimation::OnSourceChanged);
        mToolTip->SetToolTip(mRadFxStandalone, TAnim(
            L"Writes FBX curves ONLY for facial bones that genuinely move during the speech (0 body bone curves, 0 untouched dead curves).\n"
            L"Drops cleanly onto a Blender NLA track above ANY shared body animation without overwriting body motion.",
            L"Пишет в FBX кривые ТОЛЬКО для реально движущихся лицевых костей (0 кривых тела, 0 мёртвых константных кривых).\n"
            L"Идеально кладётся отдельной дорожкой NLA в Blender поверх ЛЮБОЙ общей анимации тела без конфликтов."));
        mPnlFxLayerGroup->Controls->Add(mRadFxStandalone);

        mRadFxLayered = gcnew RadioButton();
        mRadFxLayered->Name = L"radFxLayered";
        mRadFxLayered->UseMnemonic = false;
        mRadFxLayered->Enabled = hasActiveBody;
        mRadFxLayered->Text = hasActiveBody
            ? (TAnim(L"Bake over active body clip: ", L"Запечь поверх активного клипа тела: ") + activeBodyName)
            : TAnim(L"Bake over active body clip (select a body motion first)", L"Запечь поверх активного клипа тела (сначала выберите клип тела)");
        mRadFxLayered->CheckedChanged += gcnew EventHandler(this, &DlgExportAnimation::OnSourceChanged);
        mToolTip->SetToolTip(mRadFxLayered, TAnim(
            L"Combines the active body animation and FaceFX speech into one ready-to-play FBX file (one-shot render without NLA assembly).",
            L"Склеивает текущую анимацию тела и мимику FaceFX в один готовый FBX-файл (для быстрого рендера без сборки NLA)."));
        mPnlFxLayerGroup->Controls->Add(mRadFxLayered);

        // Default to clean standalone NLA layer in FaceFX mode!
        mRadFxStandalone->Checked = true;

        mLblFxFps = gcnew Label();
        mLblFxFps->Name = L"lblFxExpFps";
        mLblFxFps->AutoSize = true;
        mLblFxFps->UseMnemonic = false;
        mLblFxFps->Text = TAnim(L"Sampling rate:", L"Частота кадров:");
        mGrpSource->Controls->Add(mLblFxFps);

        mCmbFxFps = gcnew DarkComboBox();
        mCmbFxFps->Name = L"cmbFxExpFps";
        mCmbFxFps->DropDownStyle = ComboBoxStyle::DropDownList;
        mCmbFxFps->Items->Add(TAnim(L"60 FPS (native FaceFX speech, recommended)", L"60 FPS (родная частота FaceFX, рекомендуется)"));
        mCmbFxFps->Items->Add(TAnim(L"30 FPS (compact)", L"30 FPS (компактно)"));
        mCmbFxFps->SelectedIndex = (mLayers->sampleFps <= 35.0) ? 1 : 0;
        mToolTip->SetToolTip(mCmbFxFps, TAnim(
            L"60 FPS preserves crisp lip-sync plosives & fast mouth shapes; 30 FPS produces smaller FBX files.\nTip for Blender: set scene FPS to 60 — 30 FPS body clips interpolate smoothly on even frames while 60 FPS lip-sync stays crisp.",
            L"60 FPS точно передаёт быстрые смыкания губ и согласные; 30 FPS даёт меньший размер файла.\nСовет для Blender: ставьте сцену в 60 FPS — клипы тела 30 FPS ложатся на чётные кадры и сглаживаются, а речь 60 FPS не теряет ни одного звука."));
        mGrpSource->Controls->Add(mCmbFxFps);

        mChkFxIncludeHead = gcnew CheckBox();
        mChkFxIncludeHead->Name = L"chkFxExpIncludeHead";
        mChkFxIncludeHead->UseMnemonic = false;
        mChkFxIncludeHead->Checked = mLayers->faceFxIncludeHeadBone;
        mChkFxIncludeHead->Text = TAnim(
            L"Include head nods (bip01_head) in FaceFX curves",
            L"Включать кивки головы (bip01_head) в кривые FaceFX");
        mToolTip->SetToolTip(mChkFxIncludeHead, TAnim(
            L"What it does: controls whether FaceFX exports animation curves for the skull/head bone (bip01_head).\n"
            L"• OFF (default, recommended for Blender NLA): writes ONLY facial bn_* bones so the body animation keeps clean control over head turns without fighting FaceFX.\n"
            L"• ON: includes FaceFX speech head nods on bip01_head (best for solo talking-head shots or Blender NLA Combine mode).",
            L"Что делает: управляет записью кости головы (bip01_head) из реплики FaceFX.\n"
            L"• ВЫКЛ (по умолчанию, рекомендуется для Blender NLA): пишутся ТОЛЬКО лицевые кости bn_* — анимация тела свободно крутит голову без конфликта с речью.\n"
            L"• ВКЛ: добавляет кивки головы bip01_head во время речи (подходит для сольного диалога или NLA-трека в режиме Combine)."));
        mGrpSource->Controls->Add(mChkFxIncludeHead);

        mChkFxLoopBody = gcnew CheckBox();
        mChkFxLoopBody->Name = L"chkFxExpLoopBody";
        mChkFxLoopBody->UseMnemonic = false;
        mChkFxLoopBody->Checked = mLayers->faceFxLoopBodyToSpeech;
        mChkFxLoopBody->Text = TAnim(
            L"Loop body clip seamlessly to full speech length: max(body, FaceFX)",
            L"Зациклить тело на полную длину речи: max(body, FaceFX)");
        mToolTip->SetToolTip(mChkFxLoopBody, TAnim(
            L"Active only in 'Bake over active body clip' mode. When speech is longer than a looped body clip (e.g. idle), repeats the body clip seamlessly until speech finishes.",
            L"Активно только в режиме «Запечь поверх активного клипа тела». Если речь длиннее зацикленного клипа тела (например idle), тело бесшовно повторяется до конца реплики."));
        mGrpSource->Controls->Add(mChkFxLoopBody);

        mChkExportFxAudio = gcnew CheckBox();
        mChkExportFxAudio->Name = L"chkFxExpAudio";
        mChkExportFxAudio->UseMnemonic = false;
        mChkExportFxAudio->Checked = mDefaultExportFxAudio;
        const bool isOgg = (MEXSettings::Get().extraction.soundFormat == MEXSettings::Extraction::SndFormat::Ogg);
        mChkExportFxAudio->Text = TAnim(
            L"Export companion voice audio beside every FBX (", L"Сохранить озвучку рядом с каждым FBX (") +
            (isOgg ? L".ogg)" : L".wav)");
        mToolTip->SetToolTip(mChkExportFxAudio, TAnim(
            L"Extracts matching localized voice audio next to every exported FaceFX FBX (format follows Settings -> Sounds; WAV is recommended for frame-exact Blender/UE sync without OGG codec padding).",
            L"Выгружает парный аудиофайл реплики рядом с каждым FBX (формат из Настройки -> Звуки; для идеальной синхронизации губ в Blender/UE рекомендуется WAV, так как OGG может добавлять 20–50 мс тишины в начале)."));
        mGrpSource->Controls->Add(mChkExportFxAudio);

        mLblSourceWarn = gcnew Label();
        mLblSourceWarn->Name = L"lblAnimSrcWarn";
        mLblSourceWarn->Font = mFontSub;
        mLblSourceWarn->ForeColor = Color::FromArgb(238, 178, 72);
        mLblSourceWarn->UseMnemonic = false;
        mGrpSource->Controls->Add(mLblSourceWarn);
    }

    // Output group
    mGrpOutput = gcnew GroupBox();
    mGrpOutput->Name = L"grpAnimExpOutput";
    mGrpOutput->Text = TAnim(L"FBX Output & Packaging", L"Выходной FBX и упаковка");
    this->Controls->Add(mGrpOutput);

    mLblPackaging = gcnew Label();
    mLblPackaging->Name = L"lblAnimExpPkg";
    mLblPackaging->AutoSize = true;
    mLblPackaging->UseMnemonic = false;
    mLblPackaging->Text = TAnim(L"Packaging:", L"Упаковка:");
    mGrpOutput->Controls->Add(mLblPackaging);

    mCmbPackaging = gcnew DarkComboBox();
    mCmbPackaging->Name = L"cmbAnimExpPkg";
    mCmbPackaging->DropDownStyle = ComboBoxStyle::DropDownList;
    if (!mFaceFxMode) {
        mCmbPackaging->Items->Add(TAnim(L"Separate FBX file per clip (choose folder)", L"Отдельный FBX на каждый клип (выбор папки)"));
        mCmbPackaging->Items->Add(TAnim(L"Shared skeleton library (_anims_<skel>\\ + _face\\, skip existing)", L"Общая библиотека скелета (_anims_<скелет>\\ + _face\\, без дублей)"));
        mCmbPackaging->Items->Add(TAnim(L"Single combined multi-take FBX file", L"Один общий multi-take FBX файл"));
        mCmbPackaging->SelectedIndex = (MEXSettings::Get().extraction.animPackagingMode == mex::AnimPackagingMode::EmbeddedInModelFbx) ? 2 : 0;
        mToolTip->SetToolTip(mCmbPackaging, TAnim(
            L"• Separate FBX per clip: saves one .fbx per clip in the chosen folder (parallelized across CPU cores).\n"
            L"• Shared skeleton library: writes pure-bind-pose body clips (0 facial curves) into <Root>\\_anims_<skel>\\ and DeltaRetargetFace facial clips into _face\\, automatically skipping clips already on disk. Perfect for sharing 1 animation bank across 4+ characters with different faces!\n"
            L"• Single combined multi-take FBX: packs all selected clips into one file (recommended only for <= 150 clips).",
            L"• Отдельный FBX на клип: сохраняет по файлу на клип в выбранную папку (параллельно на всех ядрах).\n"
            L"• Общая библиотека скелета: пишет чистые клипы тела (0 кривых лица, нейтральная Bind Pose) в <Корень>\\_anims_<скелет>\\, а лицевые .m2 в _face\\ через DeltaRetargetFace, пропуская уже существующие на диске файлы. Идеально для 4+ персонажей с разными лицами в Blender!\n"
            L"• Один общий multi-take FBX: пакует все клипы в один файл (рекомендуется до ~150 клипов)."));
    } else {
        mCmbPackaging->Items->Add(TAnim(L"Separate FBX per speech line (choose folder, parallel)", L"Отдельный FBX на каждую реплику (выбор папки, параллельно)"));
        mCmbPackaging->Items->Add(TAnim(L"Single combined multi-take FBX file", L"Один общий multi-take FBX файл"));
        mCmbPackaging->SelectedIndex = 0;
        mToolTip->SetToolTip(mCmbPackaging, TAnim(
            L"Applies when exporting 2+ FaceFX speech lines:\n"
            L"• Separate FBX per speech line: exports each line + its companion .wav/.ogg in parallel across CPU workers.\n"
            L"• Single combined multi-take FBX: packs all FaceFX clips into one FBX file.",
            L"Работает при пакетном экспорте 2+ реплик FaceFX:\n"
            L"• Отдельный FBX на реплику: выгружает каждую реплику и её звук .wav/.ogg параллельно на всех ядрах.\n"
            L"• Один общий multi-take FBX: пакует все реплики в один FBX."));
    }
    mCmbPackaging->SelectedIndexChanged += gcnew EventHandler(this, &DlgExportAnimation::OnSourceChanged);
    mGrpOutput->Controls->Add(mCmbPackaging);

    mChkIncludeMesh = gcnew CheckBox();
    mChkIncludeMesh->Name = L"chkAnimExpMesh";
    mChkIncludeMesh->UseMnemonic = false;
    mChkIncludeMesh->Checked = false;
    mChkIncludeMesh->Text = TAnim(
        L"Include 3D mesh geometry (uncheck for lightweight skeleton + animation only)",
        L"Включить 3D-меш в FBX (иначе только лёгкий скелет + анимация)");
    mChkIncludeMesh->CheckedChanged += gcnew EventHandler(this, &DlgExportAnimation::OnIncludeMeshChanged);
    mToolTip->SetToolTip(mChkIncludeMesh, TAnim(
        L"OFF (default): lightweight skeleton + animation FBX ready to assign onto an existing character in Blender/UE/Unity.\n"
        L"ON: exports full skinned mesh + skeleton + animation together.\n"
        L"(Automatically disabled in 'Shared skeleton library' mode so shared clips stay character-agnostic.)",
        L"ВЫКЛ (по умолчанию): компактный FBX только со скелетом и анимацией (для наложения на уже импортированного персонажа в Blender/UE/Unity).\n"
        L"ВКЛ: полная модель с мешем, скелетом и анимацией в одном файле.\n"
        L"(Отключается в режиме «Общая библиотека скелета», чтобы общие клипы не тащили чужой меш.)"));
    mGrpOutput->Controls->Add(mChkIncludeMesh);

    mChkSaveTextures = gcnew CheckBox();
    mChkSaveTextures->Name = L"chkAnimExpTextures";
    mChkSaveTextures->UseMnemonic = false;
    mChkSaveTextures->Checked = false;
    mChkSaveTextures->Enabled = false;
    mChkSaveTextures->Text = TAnim(
        L"Export model PBR textures alongside FBX",
        L"Экспортировать PBR-текстуры модели рядом с FBX");
    mToolTip->SetToolTip(mChkSaveTextures, TAnim(
        L"Available when 'Include 3D mesh' is ON. Exports model diffuse/normal/PBR maps into the same folder.",
        L"Доступно при включённом 3D-меше. Сохраняет diffuse/normal/PBR текстуры модели в ту же папку."));
    mGrpOutput->Controls->Add(mChkSaveTextures);

    // Pose Layers group
    mGrpLayers = gcnew GroupBox();
    mGrpLayers->Name = L"grpAnimExpLayers";
    mGrpLayers->Text = TAnim(L"Pose Evaluation Layers (Viewport Parity)", L"Слои оценки позы (паритет с вьюпортом)");
    this->Controls->Add(mGrpLayers);

    mLblRootMotion = gcnew Label();
    mLblRootMotion->Name = L"lblAnimExpRootMotion";
    mLblRootMotion->AutoSize = true;
    mLblRootMotion->UseMnemonic = false;
    mLblRootMotion->Text = L"Root Motion:";
    mGrpLayers->Controls->Add(mLblRootMotion);

    mCmbRootMotion = gcnew DarkComboBox();
    mCmbRootMotion->Name = L"cmbAnimExpRootMotion";
    mCmbRootMotion->DropDownStyle = ComboBoxStyle::DropDownList;
    mCmbRootMotion->Items->Add(TAnim(L"RawInPlace (bone channels only)", L"RawInPlace (только каналы костей)"));
    mCmbRootMotion->Items->Add(TAnim(L"LockPosAndTilt (in-place stabilized)", L"LockPosAndTilt (на месте + стабилизация)"));
    mCmbRootMotion->Items->Add(TAnim(L"LockPosOnly (in-place, keep lean)", L"LockPosOnly (на месте, сохранить наклон)"));
    mCmbRootMotion->Items->Add(TAnim(L"ApplyXForm (full 4A world locomotion)", L"ApplyXForm (полное смещение 4A в мире)"));
    {
        int rmIdx = scast<int>(mLayers->rootMotionMode);
        if (rmIdx < 0 || rmIdx > 3) rmIdx = 0;
        mCmbRootMotion->SelectedIndex = rmIdx;
    }
    mToolTip->SetToolTip(mCmbRootMotion, TAnim(
        L"Controls root bone (bip01) movement:\n"
        L"• RawInPlace: raw bone curves from .m2 (natural in-place cycle).\n"
        L"• LockPosAndTilt: pins pelvis in place and cancels unwanted head-bob tilt (best for in-place game loops).\n"
        L"• LockPosOnly: pins pelvis translation but keeps body lean.\n"
        L"• ApplyXForm: applies full 4A Engine XForm world travel (character walks forward across the floor without foot sliding — best for Blender cinematics).",
        L"Управление движением корневой кости (bip01):\n"
        L"• RawInPlace: исходные каналы костей из .m2 (на месте с родным покачиванием таза).\n"
        L"• LockPosAndTilt: фиксирует таз на месте и убирает лишний завал/клевок головы (идеально для циклов в играх).\n"
        L"• LockPosOnly: фиксирует только смещение таза, сохраняя наклоны корпуса.\n"
        L"• ApplyXForm: применяет полное мировое перемещение 4A Engine (персонаж реально шагает вперёд по полу без проскальзывания ног — лучше всего для катсцен в Blender)."));
    mGrpLayers->Controls->Add(mCmbRootMotion);

    mLblPartition = gcnew Label();
    mLblPartition->Name = L"lblAnimExpPartition";
    mLblPartition->AutoSize = true;
    mLblPartition->UseMnemonic = false;
    mLblPartition->Text = TAnim(L"Partitions:", L"Разделы:");
    mGrpLayers->Controls->Add(mLblPartition);

    mCmbPartition = gcnew DarkComboBox();
    mCmbPartition->Name = L"cmbAnimExpPartition";
    mCmbPartition->DropDownStyle = ComboBoxStyle::DropDownList;
    mCmbPartition->Items->Add(TAnim(L"AutoEngine (4A body/head split)", L"AutoEngine (авто-разделение 4A тело/голова)"));
    mCmbPartition->Items->Add(TAnim(L"AllRaw (unfiltered channels)", L"AllRaw (все каналы без масок)"));
    mCmbPartition->Items->Add(TAnim(L"DeltaRetargetFace (additive face retarget)", L"DeltaRetargetFace (дельта-ретаргет лица)"));
    {
        int ptIdx = scast<int>(mLayers->partitionMode);
        if (ptIdx < 0 || ptIdx > 2) ptIdx = 0;
        mCmbPartition->SelectedIndex = ptIdx;
    }
    mCmbPartition->SelectedIndexChanged += gcnew EventHandler(this, &DlgExportAnimation::OnSourceChanged);
    mToolTip->SetToolTip(mCmbPartition, TAnim(
        L"Skeleton partition bone mask:\n"
        L"• AutoEngine (recommended): body clips animate ONLY body bones (0 facial curves!), facial clips animate ONLY head/face bones — clean Blender NLA layers.\n"
        L"• AllRaw: ignores engine partitions and exports raw unfiltered curves (may contain stale 3ds Max offsets; disables HUD Delta Auto-Base).\n"
        L"• DeltaRetargetFace: retargets facial .m2 clips as relative deltas from frame 0 onto the head partition only (0 leaked body curves).",
        L"Маска разделов скелета при сэмплировании:\n"
        L"• AutoEngine (рекомендуется): клипы тела двигают ТОЛЬКО кости тела (0 кривых лица!), лицевые клипы — ТОЛЬКО лицо. Даёт чистые NLA-слои в Blender.\n"
        L"• AllRaw: отключает маски разделов (выгружает сырые каналы как есть; отключает HUD Delta Auto-Base).\n"
        L"• DeltaRetargetFace: переводит лицевые .m2 в относительную дельту от 0-го кадра строго по разделу head (0 мусорных кривых тела) — безопасно переносится между разными лицами."));
    mGrpLayers->Controls->Add(mCmbPartition);

    mChkChunk34 = gcnew CheckBox();
    mChkChunk34->Name = L"chkAnimExpChunk34";
    mChkChunk34->UseMnemonic = false;
    mChkChunk34->Checked = mLayers->applyChunk34Subst;
    mChkChunk34->Text = TAnim(L"Chunk 34 motion substitutions", L"Подмены Chunk 34");
    mToolTip->SetToolTip(mChkChunk34, TAnim(
        L"Resolves model-specific Chunk 34 motion_substs overrides (e.g. Khan/Miller unique idle or walk replacements).\nDisabled in Shared Skeleton Library mode so shared clips stay generic.",
        L"Применяет индивидуальные подмены анимаций модели из Chunk 34 (например, уникальные стойки Хана или Мельника).\nОтключается в режиме «Общая библиотека скелета», чтобы общие клипы оставались универсальными."));
    mGrpLayers->Controls->Add(mChkChunk34);

    mChkBaseFace = gcnew CheckBox();
    mChkBaseFace->Name = L"chkAnimExpBaseFace";
    mChkBaseFace->UseMnemonic = false;
    mChkBaseFace->Checked = mLayers->applyBaseFacePose;
    mChkBaseFace->Text = TAnim(L"Character Base Face Pose", L"Базовая поза лица NPC");
    mToolTip->SetToolTip(mChkBaseFace, TAnim(
        L"Applies the character's Chunk 34 base face_idle_* rest pose to the skeleton (used as reference base for FaceFX / facial clips; static base face never pollutes body clip curves!).\nDisabled in Shared Skeleton Library mode so shared clips stay on neutral bind pose.",
        L"Применяет родную базовую позу лица персонажа (Chunk 34 face_idle_*) к скелету (нужно как база для FaceFX и лицевых клипов; в клипы тела лишние статичные кривые лица НЕ пишутся!).\nОтключается в режиме «Общая библиотека скелета» для нейтральной Bind Pose."));
    mGrpLayers->Controls->Add(mChkBaseFace);

    mChkFaceDelta = gcnew CheckBox();
    mChkFaceDelta->Name = L"chkAnimExpFaceDelta";
    mChkFaceDelta->UseMnemonic = false;
    mChkFaceDelta->Checked = mLayers->applyFaceDelta;
    mChkFaceDelta->Text = TAnim(L"face_idle_delta blinks", L"Моргание face_idle_delta");
    mToolTip->SetToolTip(mChkFaceDelta, TAnim(
        L"Layers additive eyelid blinks and micro-expressions (face_idle_delta) across the clip.\nLeave OFF if you want clean body-only clips and plan to stack blinking on a separate Blender NLA track from _face\\.",
        L"Подмешивает аддитивное моргание век и микро-мимику (face_idle_delta) прямо в клип.\nОставьте ВЫКЛ, если хотите чистые клипы тела и планируете накладывать моргание отдельной дорожкой NLA в Blender из _face\\."));
    mGrpLayers->Controls->Add(mChkFaceDelta);

    mChkDrivenBones = gcnew CheckBox();
    mChkDrivenBones->Name = L"chkAnimExpDriven";
    mChkDrivenBones->UseMnemonic = false;
    mChkDrivenBones->Checked = mLayers->evalDrivenBones;
    mChkDrivenBones->Text = TAnim(L"Procedural Driven Bones (twist)", L"Процедурные кости (Driven Bones)");
    mToolTip->SetToolTip(mChkDrivenBones, TAnim(
        L"What it is: exact 4A Engine (uSkeleton_m.dll / twist.m2) procedural math for twist & dependent bones.\n"
        L"In Metro .m2 files, forearm/upperarm twist bones (bip01_*_foretwist) have NO stored keyframes — the game computes them on the fly from wrist/hand rotation.\n"
        L"• ON (recommended for Blender render, UE, Unity): bakes procedural twist into FBX keyframes so sleeves and wrists never over-twist.\n"
        L"• OFF: skips writing keyframes on twist bones (choose OFF only if you intend to build your own Blender/Maya twist drivers and animate manually from scratch).",
        L"Что это такое: точный расчёт процедурных костей 4A Engine (uSkeleton_m.dll через twist.m2 + аналитический расчёт).\n"
        L"В исходных файлах .m2 на вспомогательных костях скручивания предплечий и плеч (bip01_*_foretwist) НЕТ ключей — движок крутит их на лету по повороту кисти.\n"
        L"• ВКЛ (рекомендуется для Blender-рендера, UE, Unity): запекает скручивание предплечий в ключи FBX — рукава и руки никогда не перекручиваются.\n"
        L"• ВЫКЛ: ключи на foretwist не пишутся (нужно, только если вы хотите повесить свои драйверы в Blender/Maya и анимировать руками с нуля)."));
    mGrpLayers->Controls->Add(mChkDrivenBones);

    mChkHudDelta = gcnew CheckBox();
    mChkHudDelta->Name = L"chkAnimExpHudDelta";
    mChkHudDelta->UseMnemonic = false;
    mChkHudDelta->Checked = mLayers->hudDeltaAutoBase;
    mChkHudDelta->Text = TAnim(L"HUD Delta Auto-Base", L"HUD Delta Auto-Base");
    mToolTip->SetToolTip(mChkHudDelta, TAnim(
        L"For additive HUD weapon/hands delta clips (flags & 0x40: recoil, aim sway, melee attack), automatically finds and layers the matching *_idle_0 base pose underneath so the weapon doesn't collapse to (0,0,0).\nDisabled when Partition = AllRaw.",
        L"Для аддитивных HUD-клипов оружия и рук (flags & 0x40: отдача, покачивание, удар) автоматически находит подходящий базовый *_idle_0 и подкладывает его снизу, чтобы автомат и руки не складывались в точку (0,0,0).\nНеактивно в режиме Разделы = AllRaw."));
    mGrpLayers->Controls->Add(mChkHudDelta);

    mChkAuxOverlay = gcnew CheckBox();
    mChkAuxOverlay->Name = L"chkAnimExpAuxOverlay";
    mChkAuxOverlay->UseMnemonic = false;
    mChkAuxOverlay->Checked = mLayers->applyWeaponAuxOverlay;
    mChkAuxOverlay->Text = TAnim(L"Weapon Aux Partition overlay (ubludok)", L"Оверлей доп. партиций (ubludok)");
    mToolTip->SetToolTip(mChkAuxOverlay, TAnim(
        L"What it is: automatically blends secondary weapon partition clips that 4A Engine plays in parallel with the main reload clip.\n"
        L"Example: on Bastard Gun (ubludok.model), the main 'ubludok_reload' clip leaves the magazine bone ('bone_magazin') frozen — the engine plays 'ubludok_oboyma_reload_0' on the 'oboyma' partition simultaneously.\n"
        L"• ON (recommended): bakes magazine/clip motion cleanly into the exported reload FBX.\n"
        L"• OFF: exports only the raw main clip without secondary partition overlays.",
        L"Что это такое: автоматическое подмешивание параллельного клипа вспомогательной партиции оружия, который движок 4A запускает одновременно с основной перезарядкой.\n"
        L"Пример: у автомата «Ублюдок» (ubludok.model) в основном клипе ubludok_reload кость обоймы (bone_magazin) не двигается — её движение лежит в отдельном клипе ubludok_oboyma_reload_0 (партиция oboyma).\n"
        L"• ВКЛ (рекомендуется): корректно подмешивает движение магазина/обоймы в итоговый FBX перезарядки.\n"
        L"• ВЫКЛ: выгружает только сырой основной клип без параллельной партиции магазина."));
    mGrpLayers->Controls->Add(mChkAuxOverlay);

    if (!mFaceFxMode) {
        mChkLayerFaceFx = gcnew CheckBox();
        mChkLayerFaceFx->Name = L"chkAnimExpLayerFx";
        mChkLayerFaceFx->UseMnemonic = false;
        mChkLayerFaceFx->Enabled = hasActiveFx;
        mChkLayerFaceFx->Checked = hasActiveFx && mLayers->enableFaceFX;
        mChkLayerFaceFx->Text = hasActiveFx
            ? (TAnim(L"Layer active FaceFX speech: ", L"Наложить активный FaceFX: ") + ToNetString(mLayers->faceFxAnimName))
            : TAnim(L"Layer active FaceFX speech (no FaceFX clip selected)", L"Наложить активный FaceFX (клип FaceFX не выбран)");
        mToolTip->SetToolTip(mChkLayerFaceFx, TAnim(
            L"Bake the active FaceFX facial speech track on top of the exported body motion (uses FaceFX FPS & loop settings).\nDisabled in Shared Skeleton Library mode.",
            L"Запечь активную реплику FaceFX поверх экспортируемой анимации тела (с учётом настроек частоты и зацикливания).\nОтключается в режиме «Общая библиотека скелета»."));
        mGrpLayers->Controls->Add(mChkLayerFaceFx);
    }

    // Footer
    mPnlFooter = gcnew Panel();
    mPnlFooter->Name = L"pnlAnimExpFooter";
    mPnlFooter->BackColor = MetroTheme::SurfacePanel;
    this->Controls->Add(mPnlFooter);

    mBtnCancel = gcnew Button();
    mBtnCancel->Name = L"btnAnimExpCancel";
    mBtnCancel->Text = TAnim(L"Cancel", L"Отмена");
    mBtnCancel->UseMnemonic = false;
    mBtnCancel->Click += gcnew EventHandler(this, &DlgExportAnimation::OnCancelClick);
    mPnlFooter->Controls->Add(mBtnCancel);

    mBtnExport = gcnew Button();
    mBtnExport->Name = L"btnAnimExpConfirm";
    mBtnExport->Tag = L"accent";
    mBtnExport->Text = TAnim(L"Export...", L"Экспортировать...");
    mBtnExport->UseMnemonic = false;
    mBtnExport->Click += gcnew EventHandler(this, &DlgExportAnimation::OnExportClick);
    mPnlFooter->Controls->Add(mBtnExport);

    this->AcceptButton = mBtnExport;
    this->CancelButton = mBtnCancel;

    MetroTheme::Apply(this);
    if (mLblSourceWarn != nullptr) mLblSourceWarn->ForeColor = Color::FromArgb(238, 178, 72);
}

void DlgExportAnimation::ApplyLayoutAndScale() {
    const int pad = ASc(14);
    const int hdrH = ASc(46);
    const int dlgW = (std::max)(ASc(600), 540);
    const int innerW = dlgW - pad * 2;
    const int grpTop = ASc(20);
    const int rowH = (std::max)(21, ASc(23));
    const int cmbH = (std::max)(22, ASc(24));

    mPnlHeader->SetBounds(0, 0, dlgW, hdrH);
    int y = hdrH + ASc(8);

    // Source group
    {
        int sy = grpTop;
        if (!mFaceFxMode) {
            mRadSrcCurrent->AutoSize = false;
            mRadSrcCurrent->AutoEllipsis = true;
            mRadSrcCurrent->SetBounds(ASc(12), sy, innerW - ASc(24), rowH);
            sy += rowH + ASc(2);

            const int selBtnW = (std::max)(ASc(126), TextRenderer::MeasureText(mBtnOpenSelector->Text, mBtnOpenSelector->Font).Width + ASc(20));
            mBtnOpenSelector->SetBounds(innerW - ASc(12) - selBtnW, sy, selBtnW, rowH);
            mRadSrcSelected->AutoSize = false;
            mRadSrcSelected->AutoEllipsis = true;
            mRadSrcSelected->SetBounds(ASc(12), sy, innerW - ASc(30) - selBtnW, rowH);
            sy += rowH + ASc(2);

            mRadSrcFiltered->AutoSize = false;
            mRadSrcFiltered->AutoEllipsis = true;
            mRadSrcFiltered->SetBounds(ASc(12), sy, innerW - ASc(24), rowH);
            sy += rowH + ASc(2);

            mRadSrcAll->AutoSize = false;
            mRadSrcAll->AutoEllipsis = true;
            mRadSrcAll->SetBounds(ASc(12), sy, innerW - ASc(24), rowH);
            sy += rowH + ASc(5);

            const int cfLblW = TextRenderer::MeasureText(mLblContentFilter->Text, mLblContentFilter->Font).Width + ASc(10);
            mLblContentFilter->Location = System::Drawing::Point(ASc(12), sy + ASc(4));
            mCmbContentFilter->SetBounds(ASc(12) + cfLblW, sy, innerW - ASc(24) - cfLblW, cmbH);
            sy += cmbH + ASc(5);

            mLblSourceWarn->AutoSize = false;
            mLblSourceWarn->SetBounds(ASc(14), sy, innerW - ASc(28), ASc(18));
            sy += ASc(20);
        } else {
            const int srcPanelH = rowH * 3 + ASc(6);
            mPnlFxSourceGroup->SetBounds(ASc(10), sy, innerW - ASc(20), srcPanelH);
            int p1y = 0;
            mRadFxSrcCurrent->AutoSize = false;
            mRadFxSrcCurrent->AutoEllipsis = true;
            mRadFxSrcCurrent->SetBounds(ASc(2), p1y, mPnlFxSourceGroup->Width - ASc(4), rowH);
            p1y += rowH + ASc(2);
            mRadFxSrcSelected->AutoSize = false;
            mRadFxSrcSelected->AutoEllipsis = true;
            mRadFxSrcSelected->SetBounds(ASc(2), p1y, mPnlFxSourceGroup->Width - ASc(4), rowH);
            p1y += rowH + ASc(2);
            mRadFxSrcFiltered->AutoSize = false;
            mRadFxSrcFiltered->AutoEllipsis = true;
            mRadFxSrcFiltered->SetBounds(ASc(2), p1y, mPnlFxSourceGroup->Width - ASc(4), rowH);
            sy += srcPanelH + ASc(4);

            const int layPanelH = rowH * 2 + ASc(4);
            mPnlFxLayerGroup->SetBounds(ASc(10), sy, innerW - ASc(20), layPanelH);
            int p2y = 0;
            mRadFxStandalone->AutoSize = false;
            mRadFxStandalone->AutoEllipsis = true;
            mRadFxStandalone->SetBounds(ASc(2), p2y, mPnlFxLayerGroup->Width - ASc(4), rowH);
            p2y += rowH + ASc(2);
            mRadFxLayered->AutoSize = false;
            mRadFxLayered->AutoEllipsis = true;
            mRadFxLayered->SetBounds(ASc(2), p2y, mPnlFxLayerGroup->Width - ASc(4), rowH);
            sy += layPanelH + ASc(5);

            const int lblW = TextRenderer::MeasureText(mLblFxFps->Text, mLblFxFps->Font).Width + ASc(10);
            mLblFxFps->Location = System::Drawing::Point(ASc(12), sy + ASc(4));
            mCmbFxFps->SetBounds(ASc(12) + lblW, sy, innerW - ASc(24) - lblW, cmbH);
            sy += cmbH + ASc(5);

            mChkFxIncludeHead->AutoSize = false;
            mChkFxIncludeHead->AutoEllipsis = true;
            mChkFxIncludeHead->SetBounds(ASc(12), sy, innerW - ASc(24), rowH);
            sy += rowH + ASc(2);

            mChkFxLoopBody->AutoSize = false;
            mChkFxLoopBody->AutoEllipsis = true;
            mChkFxLoopBody->SetBounds(ASc(12), sy, innerW - ASc(24), rowH);
            sy += rowH + ASc(2);

            mChkExportFxAudio->AutoSize = false;
            mChkExportFxAudio->AutoEllipsis = true;
            mChkExportFxAudio->SetBounds(ASc(12), sy, innerW - ASc(24), rowH);
            sy += rowH + ASc(4);

            mLblSourceWarn->AutoSize = false;
            mLblSourceWarn->SetBounds(ASc(14), sy, innerW - ASc(28), ASc(18));
            sy += ASc(20);
        }
        mGrpSource->SetBounds(pad, y, innerW, sy + ASc(6));
        y = mGrpSource->Bottom + ASc(8);
    }

    // Output group
    {
        int oy = grpTop;
        if (mLblPackaging != nullptr && mCmbPackaging != nullptr) {
            const int lblW = TextRenderer::MeasureText(mLblPackaging->Text, mLblPackaging->Font).Width + ASc(10);
            mLblPackaging->Location = System::Drawing::Point(ASc(12), oy + ASc(4));
            mCmbPackaging->SetBounds(ASc(12) + lblW, oy, innerW - ASc(24) - lblW, cmbH);
            oy += cmbH + ASc(5);
        }
        mChkIncludeMesh->AutoSize = false;
        mChkIncludeMesh->AutoEllipsis = true;
        mChkIncludeMesh->SetBounds(ASc(12), oy, innerW - ASc(24), rowH);
        oy += rowH + ASc(2);

        mChkSaveTextures->AutoSize = false;
        mChkSaveTextures->AutoEllipsis = true;
        mChkSaveTextures->SetBounds(ASc(28), oy, innerW - ASc(40), rowH);
        oy += rowH + ASc(4);

        mGrpOutput->SetBounds(pad, y, innerW, oy + ASc(6));
        y = mGrpOutput->Bottom + ASc(8);
    }

    // Pose Layers group
    {
        int ly = grpTop;
        const int rmLblW = TextRenderer::MeasureText(mLblRootMotion->Text, mLblRootMotion->Font).Width;
        const int ptLblW = TextRenderer::MeasureText(mLblPartition->Text, mLblPartition->Font).Width;
        const int colLblW = (std::max)(rmLblW, ptLblW) + ASc(10);

        mLblRootMotion->Location = System::Drawing::Point(ASc(12), ly + ASc(4));
        mCmbRootMotion->SetBounds(ASc(12) + colLblW, ly, innerW - ASc(24) - colLblW, cmbH);
        ly += cmbH + ASc(5);

        mLblPartition->Location = System::Drawing::Point(ASc(12), ly + ASc(4));
        mCmbPartition->SetBounds(ASc(12) + colLblW, ly, innerW - ASc(24) - colLblW, cmbH);
        ly += cmbH + ASc(6);

        const int halfW = (innerW - ASc(32)) / 2;
        const int col2X = ASc(12) + halfW + ASc(8);
        mChkChunk34->AutoSize = false;     mChkChunk34->AutoEllipsis = true;     mChkChunk34->SetBounds(ASc(12), ly, halfW, rowH);
        mChkDrivenBones->AutoSize = false; mChkDrivenBones->AutoEllipsis = true; mChkDrivenBones->SetBounds(col2X, ly, halfW, rowH);
        ly += rowH + ASc(2);
        mChkBaseFace->AutoSize = false;    mChkBaseFace->AutoEllipsis = true;    mChkBaseFace->SetBounds(ASc(12), ly, halfW, rowH);
        mChkHudDelta->AutoSize = false;    mChkHudDelta->AutoEllipsis = true;    mChkHudDelta->SetBounds(col2X, ly, halfW, rowH);
        ly += rowH + ASc(2);
        mChkFaceDelta->AutoSize = false;   mChkFaceDelta->AutoEllipsis = true;   mChkFaceDelta->SetBounds(ASc(12), ly, halfW, rowH);
        mChkAuxOverlay->AutoSize = false;  mChkAuxOverlay->AutoEllipsis = true;  mChkAuxOverlay->SetBounds(col2X, ly, halfW, rowH);
        ly += rowH + ASc(4);

        if (!mFaceFxMode && mChkLayerFaceFx != nullptr) {
            mChkLayerFaceFx->AutoSize = false;
            mChkLayerFaceFx->AutoEllipsis = true;
            mChkLayerFaceFx->SetBounds(ASc(12), ly, innerW - ASc(24), rowH);
            ly += rowH + ASc(4);
        }

        mGrpLayers->SetBounds(pad, y, innerW, ly + ASc(6));
        y = mGrpLayers->Bottom + ASc(10);
    }

    // Footer
    const int footH = ASc(46);
    mPnlFooter->SetBounds(0, y, dlgW, footH);
    const int btnH = (std::max)(26, ASc(30));
    const int btnY = (footH - btnH) / 2;
    const int expW = (std::max)(ASc(156), TextRenderer::MeasureText(mBtnExport->Text, mBtnExport->Font).Width + ASc(26));
    const int canW = (std::max)(ASc(88), TextRenderer::MeasureText(mBtnCancel->Text, mBtnCancel->Font).Width + ASc(24));
    mBtnExport->SetBounds(dlgW - pad - expW, btnY, expW, btnH);
    mBtnCancel->SetBounds(mBtnExport->Left - ASc(8) - canW, btnY, canW, btnH);

    // Clamp to screen working area gracefully at high UI scale (150% on 1080p)
    System::Drawing::Rectangle workArea(0, 0, 1920, 1040);
    try {
        System::Windows::Forms::Screen^ scr = System::Windows::Forms::Screen::FromControl(this);
        if (scr != nullptr) workArea = scr->WorkingArea;
    } catch (...) {
    }
    const int totalH = y + footH;
    const int maxClientH = (std::max)(460, workArea.Height - 70);
    if (totalH > maxClientH) {
        this->AutoScroll = true;
        this->ClientSize = System::Drawing::Size(dlgW + SystemInformation::VerticalScrollBarWidth, maxClientH);
    } else {
        this->AutoScroll = false;
        this->ClientSize = System::Drawing::Size(dlgW, totalH);
    }
}

void DlgExportAnimation::UpdateUiState() {
    if (mChkSaveTextures == nullptr || mChkIncludeMesh == nullptr || mBtnExport == nullptr) {
        return;
    }

    const size_t cnt = this->ResolveCurrentClipCount();
    const bool isAllRawPart = (mCmbPartition != nullptr && mCmbPartition->SelectedIndex == 1);

    if (!mFaceFxMode) {
        const bool isSharedLib = (mCmbPackaging != nullptr && mCmbPackaging->SelectedIndex == 1);
        const bool hasActiveFx = (mRuntimeFaceFX != nullptr && mRuntimeFaceFX->IsLoaded() &&
                                  mLayers->faceFxAnimIdx >= 0 && scast<size_t>(mLayers->faceFxAnimIdx) < mRuntimeFaceFX->GetNumAnims());

        mRadSrcSelected->Text = TAnim(L"Selected clips (", L"Выбранные клипы (") +
                                scast<int>(mSelectedIndices->size()).ToString() + L")";
        if (mCmbPackaging != nullptr) {
            mCmbPackaging->Enabled = (cnt >= 1);
        }

        // Smart gating for Shared Skeleton Library mode (must stay lightweight, neutral bind pose, character-agnostic)
        mChkIncludeMesh->Enabled = !isSharedLib;
        if (isSharedLib && mChkIncludeMesh->Checked) {
            mChkIncludeMesh->Checked = false;
        }
        mChkSaveTextures->Enabled = (!isSharedLib && mChkIncludeMesh->Checked);
        if (!mChkSaveTextures->Enabled) {
            mChkSaveTextures->Checked = false;
        }

        mLblRootMotion->Enabled = true;
        mCmbRootMotion->Enabled = true;
        mLblPartition->Enabled = !isSharedLib;
        mCmbPartition->Enabled = !isSharedLib;
        mChkChunk34->Enabled = !isSharedLib;
        mChkBaseFace->Enabled = !isSharedLib;
        mChkFaceDelta->Enabled = !isSharedLib;
        mChkDrivenBones->Enabled = true;
        mChkHudDelta->Enabled = !isAllRawPart;
        mChkAuxOverlay->Enabled = true;
        if (mChkLayerFaceFx != nullptr) {
            mChkLayerFaceFx->Enabled = (!isSharedLib && hasActiveFx);
            if (!mChkLayerFaceFx->Enabled) mChkLayerFaceFx->Checked = false;
        }

        if (cnt == 0) {
            mLblSourceWarn->Text = TAnim(L"Select at least 1 matching clip to export.", L"Выберите хотя бы 1 подходящий клип для экспорта.");
            mBtnExport->Enabled = false;
        } else if (isSharedLib) {
            mLblSourceWarn->Text = TAnim(L"Shared library: ", L"Общая библиотека: ") + scast<int>(cnt).ToString() +
                TAnim(L" clip(s) -> _anims_<skel>\\ (+ _face\\), existing files skipped.",
                      L" клип(ов) -> _anims_<скелет>\\ (+ _face\\), существующие пропускаются.");
            mBtnExport->Enabled = true;
        } else if (cnt > 300) {
            mLblSourceWarn->Text = TAnim(L"Large batch (", L"Большой набор (") + scast<int>(cnt).ToString() +
                TAnim(L" clips) — consider narrowing via 'Select Clips...' or 'Body only'.",
                      L" клипов) — можно сузить через «Выбор клипов...» или «Только тело».");
            mBtnExport->Enabled = true;
        } else {
            mLblSourceWarn->Text = TAnim(L"Ready to export ", L"Готово к экспорту: ") + scast<int>(cnt).ToString() +
                TAnim(L" clip(s) at 30 FPS (0 facial curves on body clips).",
                      L" клип(ов) (30 FPS, 0 лицевых кривых в клипах тела).");
            mBtnExport->Enabled = true;
        }
    } else {
        const bool isLayered = (mRadFxLayered != nullptr && mRadFxLayered->Checked);
        const bool isStandalone = !isLayered;

        mChkIncludeMesh->Enabled = true;
        mChkSaveTextures->Enabled = mChkIncludeMesh->Checked;
        if (!mChkIncludeMesh->Checked) {
            mChkSaveTextures->Checked = false;
        }

        if (mCmbPackaging != nullptr) {
            mCmbPackaging->Enabled = (cnt > 1);
        }
        if (mChkFxLoopBody != nullptr) {
            mChkFxLoopBody->Enabled = isLayered;
        }

        // Smart gating in Pose Layers: disable body-only layer options when exporting pure standalone FaceFX NLA clips
        mLblRootMotion->Enabled = isLayered;
        mCmbRootMotion->Enabled = isLayered;
        mLblPartition->Enabled  = isLayered;
        mCmbPartition->Enabled  = isLayered;
        mChkChunk34->Enabled    = isLayered;
        mChkDrivenBones->Enabled = isLayered;
        mChkHudDelta->Enabled   = (isLayered && !isAllRawPart);
        mChkAuxOverlay->Enabled = isLayered;
        mChkBaseFace->Enabled   = true;
        mChkFaceDelta->Enabled  = true;

        if (cnt == 0) {
            mLblSourceWarn->Text = TAnim(L"Select at least 1 FaceFX clip to export.", L"Выберите хотя бы 1 реплику FaceFX для экспорта.");
            mBtnExport->Enabled = false;
        } else if (cnt == 1) {
            mLblSourceWarn->Text = isStandalone
                ? TAnim(L"Ready: 1 clean FaceFX NLA clip (only moving facial bones).",
                        L"Готово: 1 чистый NLA-клип FaceFX (только движущиеся кости лица).")
                : TAnim(L"Ready: 1 FaceFX clip baked over active body animation.",
                        L"Готово: 1 реплика FaceFX, запечённая поверх анимации тела.");
            mBtnExport->Enabled = true;
        } else {
            mLblSourceWarn->Text = TAnim(L"Batch FaceFX: ", L"Пакет FaceFX: ") + scast<int>(cnt).ToString() +
                TAnim(L" speech clip(s) (parallel FBX workers + optional audio).",
                      L" реплик (параллельные FBX-воркеры + озвучка рядом).");
            mBtnExport->Enabled = true;
        }
    }
}

void DlgExportAnimation::OnHeaderPaint(Object^, PaintEventArgs^ e) {
    Graphics^ g = e->Graphics;
    System::Drawing::Rectangle rc = mPnlHeader->ClientRectangle;
    MetroGameArtPack::DrawSteelHeader(g, rc, MetroTheme::SurfacePanel, 0.35f);
    Pen^ accPen = gcnew Pen(MetroTheme::AccentPrimary, 2.0f);
    g->DrawLine(accPen, 0, rc.Height - 1, rc.Width, rc.Height - 1);
    delete accPen;

    int x = ASc(14);
    Image^ logo = MetroGameArtPack::GetLogoM(ASc(24));
    if (logo != nullptr) {
        g->DrawImage(logo, x, (rc.Height - logo->Height) / 2, logo->Width, logo->Height);
        x += logo->Width + ASc(10);
    }

    String^ hdr = mFaceFxMode
        ? TAnim(L"EXPORT FACEFX SPEECH ANIMATION(S)", L"ЭКСПОРТ МИМИКИ FACEFX")
        : TAnim(L"EXPORT ANIMATION(S) TO FBX", L"ЭКСПОРТ АНИМАЦИЙ В FBX");
    SolidBrush^ br = gcnew SolidBrush(MetroTheme::TextPrimary);
    SizeF sz = g->MeasureString(hdr, mFontTitle);
    g->DrawString(hdr, mFontTitle, br, scast<float>(x), (rc.Height - sz.Height) * 0.5f);
    delete br;
}

void DlgExportAnimation::OnSourceChanged(Object^, EventArgs^) {
    this->UpdateUiState();
}

void DlgExportAnimation::OnOpenSelectorClick(Object^, EventArgs^) {
    if (!mModel) return;
    MyArray<bool> mask(mModel->GetNumMotions(), false);
    for (size_t idx : *mSelectedIndices) {
        if (idx < mask.size()) mask[idx] = true;
    }
    DlgMotionSelector^ sel = gcnew DlgMotionSelector(mModel, &mask, mPreviewCallback);
    if (sel->ShowDialog(this) == System::Windows::Forms::DialogResult::OK) {
        sel->CopySelectedIndices(*mSelectedIndices);
        if (!mSelectedIndices->empty() && mRadSrcSelected != nullptr) {
            mRadSrcSelected->Checked = true;
        }
        this->UpdateUiState();
    }
    delete sel;
}

void DlgExportAnimation::OnIncludeMeshChanged(Object^, EventArgs^) {
    this->UpdateUiState();
}

void DlgExportAnimation::OnExportClick(Object^, EventArgs^) {
    *mResultSpec = mex::MotionBatchExportSpec{};
    AnimLayerExportConfig cfg = *mLayers;

    cfg.rootMotionMode        = scast<RootMotionMode>((std::max)(0, (std::min)(3, mCmbRootMotion->SelectedIndex)));
    cfg.partitionMode         = scast<AnimPartitionMode>((std::max)(0, (std::min)(2, mCmbPartition->SelectedIndex)));
    cfg.applyChunk34Subst     = mChkChunk34->Checked;
    cfg.applyBaseFacePose     = mChkBaseFace->Checked;
    cfg.applyFaceDelta        = mChkFaceDelta->Checked;
    cfg.evalDrivenBones       = mChkDrivenBones->Checked;
    cfg.hudDeltaAutoBase      = mChkHudDelta->Checked;
    cfg.applyWeaponAuxOverlay = mChkAuxOverlay->Checked;

    mResultSpec->runtimeFaceFX = mRuntimeFaceFX;
    mResultSpec->includeMesh   = mChkIncludeMesh->Checked;
    mResultSpec->saveTextures  = mChkIncludeMesh->Checked && mChkSaveTextures->Checked;

    if (mFaceFxMode) {
        cfg.enableFaceFX           = true;
        cfg.sampleFps              = (mCmbFxFps->SelectedIndex == 1) ? 30.0 : 60.0;
        cfg.faceFxIncludeHeadBone  = (mChkFxIncludeHead != nullptr) ? mChkFxIncludeHead->Checked : false;
        cfg.faceFxLoopBodyToSpeech = mChkFxLoopBody->Checked;
        cfg.exportFaceFxAudio      = mChkExportFxAudio->Checked;
        mResultSpec->exportFaceFxAudio = mChkExportFxAudio->Checked;

        if (mRadFxSrcSelected && mRadFxSrcSelected->Checked && mSelectedFxIndices) {
            mResultSpec->faceFxAnimIndices = *mSelectedFxIndices;
        } else if (mRadFxSrcFiltered && mRadFxSrcFiltered->Checked && mFilteredFxIndices) {
            mResultSpec->faceFxAnimIndices = *mFilteredFxIndices;
        } else if (mLayers->faceFxAnimIdx >= 0) {
            mResultSpec->faceFxAnimIndices.push_back(mLayers->faceFxAnimIdx);
        }
        if (!mResultSpec->faceFxAnimIndices.empty()) {
            cfg.faceFxAnimIdx = mResultSpec->faceFxAnimIndices.front();
            if (mRuntimeFaceFX && mRuntimeFaceFX->IsLoaded() &&
                cfg.faceFxAnimIdx >= 0 && scast<size_t>(cfg.faceFxAnimIdx) < mRuntimeFaceFX->GetNumAnims()) {
                const FaceFXAnimInfo& fi = mRuntimeFaceFX->GetAnimInfo(scast<size_t>(cfg.faceFxAnimIdx));
                cfg.faceFxAnimName = fi.animName;
                cfg.faceFxGroupName = fi.groupName;
            }
        }

        mResultSpec->separateFiles = (mResultSpec->faceFxAnimIndices.size() > 1) &&
                                     (mCmbPackaging != nullptr && mCmbPackaging->SelectedIndex == 0);

        if (!mResultSpec->separateFiles && mResultSpec->faceFxAnimIndices.size() > mex::kFbxEmbeddedWarnMinClips) {
            String^ caption = TAnim(
                L"Warning — Huge Single-File FaceFX FBX",
                L"Предупреждение — слишком много реплик в одном FBX");
            String^ body = String::Format(
                TAnim(L"You are about to pack {0} FaceFX clips into a SINGLE multi-take FBX file.\n\n"
                      L"Recommended: switch to «Separate FBX per speech line» (runs in parallel across all CPU cores).\n\n"
                      L"• Yes — switch to «Separate FBX per speech line» (recommended)\n"
                      L"• No — pack all {0} clips into one FBX anyway\n"
                      L"• Cancel — go back",
                      L"Вы собираетесь упаковать {0} реплик FaceFX в ОДИН multi-take FBX-файл.\n\n"
                      L"Рекомендуется переключить на «Отдельный FBX на каждую реплику» (в разы быстрее на всех ядрах).\n\n"
                      L"• Да — переключить на «Отдельный FBX на реплику» (рекомендуется)\n"
                      L"• Нет — всё равно упаковать {0} реплик в один FBX\n"
                      L"• Отмена — вернуться назад"),
                scast<int>(mResultSpec->faceFxAnimIndices.size()));
            const System::Windows::Forms::DialogResult dr = MessageBox::Show(
                this, body, caption, MessageBoxButtons::YesNoCancel, MessageBoxIcon::Warning, MessageBoxDefaultButton::Button1);
            if (dr == System::Windows::Forms::DialogResult::Yes) {
                mResultSpec->separateFiles = true;
                if (mCmbPackaging != nullptr) mCmbPackaging->SelectedIndex = 0;
            } else if (dr != System::Windows::Forms::DialogResult::No) {
                return;
            }
        }

        if (mRadFxLayered->Checked && mModel && mActiveMotionIdx >= 0 && scast<size_t>(mActiveMotionIdx) < mModel->GetNumMotions()) {
            cfg.faceFxStandalone = false;
            mResultSpec->motionIndices.push_back(scast<size_t>(mActiveMotionIdx));
        } else {
            cfg.faceFxStandalone = true;
        }
    } else {
        const bool isSharedLib = (mCmbPackaging != nullptr && mCmbPackaging->SelectedIndex == 1);
        cfg.faceFxStandalone = false;
        const bool layerFx = (!isSharedLib && mChkLayerFaceFx != nullptr && mChkLayerFaceFx->Enabled && mChkLayerFaceFx->Checked);
        cfg.enableFaceFX = layerFx;
        cfg.sampleFps = layerFx ? ((MEXSettings::Get().extraction.faceFxExportFps == 30) ? 30.0 : 60.0) : 30.0;
        mResultSpec->exportFaceFxAudio = layerFx && MEXSettings::Get().extraction.faceFxExportAudio;

        MyArray<size_t> rawMotions;
        if (mRadSrcCurrent->Checked && mModel && mActiveMotionIdx >= 0 && scast<size_t>(mActiveMotionIdx) < mModel->GetNumMotions()) {
            rawMotions.push_back(scast<size_t>(mActiveMotionIdx));
        } else if (mRadSrcSelected->Checked && mSelectedIndices) {
            rawMotions = *mSelectedIndices;
        } else if (mRadSrcFiltered->Checked && mFilteredIndices) {
            rawMotions = *mFilteredIndices;
        } else if (mRadSrcAll->Checked && mModel) {
            rawMotions.reserve(mModel->GetNumMotions());
            for (size_t i = 0; i < mModel->GetNumMotions(); ++i) {
                rawMotions.push_back(i);
            }
        }
        this->CollectFilteredMotionIndices(rawMotions, mResultSpec->motionIndices);

        mResultSpec->exportAsSharedSkeletonLibrary = isSharedLib;
        mResultSpec->skipExistingSharedClips = true;
        mResultSpec->separateFiles = isSharedLib || (mCmbPackaging != nullptr && mCmbPackaging->SelectedIndex == 0);
        if (isSharedLib) {
            mResultSpec->includeMesh = false;
            mResultSpec->saveTextures = false;
            cfg.applyBaseFacePose = false;
            cfg.applyChunk34Subst = false;
            cfg.applyFaceDelta = false;
            cfg.enableFaceFX = false;
        }

        if (!mResultSpec->separateFiles && mResultSpec->motionIndices.size() > mex::kFbxEmbeddedWarnMinClips) {
            String^ caption = TAnim(
                L"Warning — Huge Single-File FBX Export",
                L"Предупреждение — слишком много анимаций в одном FBX");
            String^ body = String::Format(
                TAnim(L"You are about to pack {0} animations into a SINGLE multi-take FBX file.\n\n"
                      L"Packing hundreds/thousands of clips into one FBX takes a very long time (tens of minutes to hours), produces a huge file, and cannot run in parallel.\n\n"
                      L"Recommended: switch to «Separate FBX per clip» (tens of times faster across all CPU cores).\n\n"
                      L"• Yes — switch to «Separate FBX per clip» (recommended)\n"
                      L"• No — pack all {0} clips into one FBX anyway\n"
                      L"• Cancel — go back",
                      L"Вы собираетесь упаковать {0} анимаций в ОДИН multi-take FBX-файл.\n\n"
                      L"Упаковка сотен/тысяч клипов в один FBX занимает очень много времени (от десятков минут до часов), создаёт гигантский файл и не использует многопоточность.\n\n"
                      L"Рекомендуется переключить на «Отдельный FBX на клип» (в десятки раз быстрее на всех ядрах).\n\n"
                      L"• Да — переключить на «Отдельный FBX на клип» (рекомендуется)\n"
                      L"• Нет — всё равно упаковать {0} клипов в один FBX\n"
                      L"• Отмена — вернуться назад"),
                scast<int>(mResultSpec->motionIndices.size()));

            const System::Windows::Forms::DialogResult dr = MessageBox::Show(
                this, body, caption,
                MessageBoxButtons::YesNoCancel,
                MessageBoxIcon::Warning,
                MessageBoxDefaultButton::Button1);
            if (dr == System::Windows::Forms::DialogResult::Yes) {
                mResultSpec->separateFiles = true;
                if (mCmbPackaging != nullptr) {
                    mCmbPackaging->SelectedIndex = 0;
                }
            } else if (dr != System::Windows::Forms::DialogResult::No) {
                return;
            }
        }
    }

    mResultSpec->animLayers = cfg;
    this->DialogResult = System::Windows::Forms::DialogResult::OK;
    this->Close();
}

void DlgExportAnimation::OnCancelClick(Object^, EventArgs^) {
    this->DialogResult = System::Windows::Forms::DialogResult::Cancel;
    this->Close();
}

} // namespace MetroEX
