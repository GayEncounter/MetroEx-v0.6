#include "DlgExportScene.h"
#include "UIHelpers.h"
#include "mex_settings.h"

#include <algorithm>

using namespace System;
using namespace System::Drawing;
using namespace System::Windows::Forms;
using namespace MetroEXControls;

namespace MetroEX {

namespace {
    static int Sc(int px) {
        return MetroTheme::S(px);
    }

    static String^ TScene(const wchar_t* en, const wchar_t* ru) {
        return UiStrings::T(gcnew String(en), gcnew String(ru));
    }

    static String^ Utf8ToNet(const CharString& s) {
        if (s.empty()) return String::Empty;
        cli::array<Byte>^ bytes = gcnew cli::array<Byte>(scast<int>(s.size()));
        System::Runtime::InteropServices::Marshal::Copy(IntPtr(const_cast<char*>(s.data())), bytes, 0, scast<int>(s.size()));
        return System::Text::Encoding::UTF8->GetString(bytes);
    }

    static void WidenDialogForControl(Control^ ctrl, int pad, int& dlgW) {
        if (ctrl == nullptr) return;
        const int cw = TextRenderer::MeasureText(ctrl->Text, ctrl->Font).Width + Sc(44);
        const int need = pad * 2 + Sc(24) + cw;
        if (need > dlgW) {
            dlgW = (std::min)(need, Sc(760));
        }
    }
}

DlgExportScene::DlgExportScene(const mex::SceneExportSpec& initialSpec,
                               const bool defaultSaveAsObj,
                               const bool defaultSaveWithTextures)
    : mSpec(new mex::SceneExportSpec(initialSpec))
    , mSaveAsObj(defaultSaveAsObj)
    , mSaveWithTextures(defaultSaveWithTextures)
    , mToolTip(nullptr)
    , mBtnSelectAll(nullptr)
    , mBtnBaseOnly(nullptr)
    , mChkFxAudio(nullptr)
    , mChkFxHeadBone(nullptr)
    , mPartChecks(gcnew System::Collections::Generic::List<CheckBox^>())
    , mFontTitle(nullptr)
    , mFontSub(nullptr)
    , mFontSec(nullptr)
    , mFontMono(nullptr) {
    this->BuildUi();
    this->ApplyLayoutAndScale();
    this->UpdatePoseModeControls();
    this->UpdateSelectionSummary();
}

DlgExportScene::~DlgExportScene() {
    this->!DlgExportScene();
}

DlgExportScene::!DlgExportScene() {
    if (mSpec) {
        delete mSpec;
        mSpec = nullptr;
    }
    if (mToolTip)   { delete mToolTip;   mToolTip   = nullptr; }
    if (mFontTitle) { delete mFontTitle; mFontTitle = nullptr; }
    if (mFontSub)   { delete mFontSub;   mFontSub   = nullptr; }
    if (mFontSec)   { delete mFontSec;   mFontSec   = nullptr; }
    if (mFontMono)  { delete mFontMono;  mFontMono  = nullptr; }
}

void DlgExportScene::OnHandleCreated(EventArgs^ e) {
    Form::OnHandleCreated(e);
    DarkTitleBar::ApplyToForm(this);
    if (mPnlPartsScroll != nullptr) {
        DarkTitleBar::ApplyDarkExplorerTheme(mPnlPartsScroll);
        mPnlPartsScroll->HorizontalScroll->Enabled = false;
        mPnlPartsScroll->HorizontalScroll->Visible = false;
        mPnlPartsScroll->HorizontalScroll->Maximum = 0;
    }
}

void DlgExportScene::CopyResultSpec(mex::SceneExportSpec& outSpec) {
    if (mSpec) {
        outSpec = *mSpec;
    }
}

bool DlgExportScene::SaveAsObj::get() {
    return mSaveAsObj;
}

bool DlgExportScene::SaveWithTextures::get() {
    return mSaveWithTextures;
}

void DlgExportScene::BuildUi() {
    this->Name = L"DlgExportScene";
    this->Text = TScene(L"MetroEX Studio — Export Viewport Scene", L"MetroEX Studio — Экспорт сцены вьюпорта");
    this->FormBorderStyle = System::Windows::Forms::FormBorderStyle::FixedDialog;
    this->MaximizeBox = false;
    this->MinimizeBox = false;
    this->StartPosition = FormStartPosition::CenterParent;
    this->ShowInTaskbar = false;
    this->BackColor = MetroTheme::SurfaceBase;
    this->ForeColor = MetroTheme::TextPrimary;

    mToolTip = gcnew ToolTip();
    mToolTip->AutoPopDelay = 12000;
    mToolTip->InitialDelay = 350;
    mToolTip->ReshowDelay  = 150;
    mToolTip->ShowAlways   = true;

    mFontTitle = gcnew System::Drawing::Font(L"Bahnschrift Condensed", MetroTheme::SF(13.0f), FontStyle::Bold);
    mFontSub   = gcnew System::Drawing::Font(L"Consolas", MetroTheme::SF(8.5f), FontStyle::Regular);
    mFontSec   = gcnew System::Drawing::Font(L"Bahnschrift Condensed", MetroTheme::SF(10.0f), FontStyle::Bold);
    mFontMono  = gcnew System::Drawing::Font(L"Consolas", MetroTheme::SF(8.6f), FontStyle::Regular);

    mPnlHeader = gcnew Panel();
    mPnlHeader->Name = L"pnlSceneHdr";
    mPnlHeader->BackColor = MetroTheme::SurfacePanel;
    mPnlHeader->Paint += gcnew PaintEventHandler(this, &DlgExportScene::OnHeaderPaint);
    mToolTip->SetToolTip(mPnlHeader, TScene(
        L"Exports the currently assembled 3D viewport scene (base model + attached armor/weapon mods/HUD pair) into one unified file.",
        L"Экспортирует текущую собранную сцену 3D-вьюпорта (базовая модель + все надетые модули, обвесы, броня или связка HUD) в единый файл."));
    this->Controls->Add(mPnlHeader);

    mLblPartsTitle = gcnew Label();
    mLblPartsTitle->Name = L"lblScenePartsTitle";
    mLblPartsTitle->Text = (mSpec && mSpec->parts.size() >= 4)
        ? TScene(L"SCENE COMPOSITION", L"СОСТАВ СЦЕНЫ ВЬЮПОРТА")
        : TScene(L"SCENE COMPOSITION (UNCHECK TO EXCLUDE)", L"СОСТАВ СЦЕНЫ ВЬЮПОРТА (МОЖНО СНЯТЬ ЛИШНЕЕ)");
    mLblPartsTitle->Font = mFontSec;
    mLblPartsTitle->ForeColor = MetroTheme::AccentPrimary;
    mLblPartsTitle->BackColor = Color::Transparent;
    mLblPartsTitle->AutoSize = true;
    mToolTip->SetToolTip(mLblPartsTitle, TScene(
        L"Full list of models currently loaded in the viewport. Uncheck any attachment or armor module to exclude it from the exported scene.",
        L"Полный список моделей, загруженных во вьюпорте. Снимите галочки с ненужных обвесов или модулей брони, чтобы не включать их в итоговый файл."));
    this->Controls->Add(mLblPartsTitle);

    mLblPartsCount = gcnew Label();
    mLblPartsCount->Name = L"lblScenePartsCount";
    mLblPartsCount->Font = mFontMono;
    mLblPartsCount->ForeColor = MetroTheme::TextSecondary;
    mLblPartsCount->BackColor = Color::Transparent;
    mLblPartsCount->TextAlign = ContentAlignment::MiddleRight;
    mToolTip->SetToolTip(mLblPartsCount, TScene(
        L"Number of checked scene parts out of total parts currently active in the viewport.",
        L"Количество отмеченных частей сцены из общего числа активных объектов во вьюпорте."));
    this->Controls->Add(mLblPartsCount);

    if (mSpec && mSpec->parts.size() >= 4) {
        mBtnSelectAll = gcnew Button();
        mBtnSelectAll->Name = L"btnSceneSelectAll";
        mBtnSelectAll->Text = TScene(L"All", L"Все");
        mBtnSelectAll->Font = mFontSub;
        mBtnSelectAll->Click += gcnew EventHandler(this, &DlgExportScene::OnSelectAllPartsClick);
        mToolTip->SetToolTip(mBtnSelectAll, TScene(
            L"Check all attachments and modules in the scene list.",
            L"Отметить все модули и привязки в составе сцены."));
        this->Controls->Add(mBtnSelectAll);

        mBtnBaseOnly = gcnew Button();
        mBtnBaseOnly->Name = L"btnSceneBaseOnly";
        mBtnBaseOnly->Text = TScene(L"Base Only", L"Только база");
        mBtnBaseOnly->Font = mFontSub;
        mBtnBaseOnly->Click += gcnew EventHandler(this, &DlgExportScene::OnBaseOnlyPartsClick);
        mToolTip->SetToolTip(mBtnBaseOnly, TScene(
            L"Uncheck all extra modules and keep only the primary base model.",
            L"Снять галочки со всех обвесов и оставить только базовую модель."));
        this->Controls->Add(mBtnBaseOnly);
    }

    mPnlPartsBorder = gcnew Panel();
    mPnlPartsBorder->Name = L"pnlScenePartsBorder";
    mPnlPartsBorder->BackColor = MetroTheme::BorderSubtle;
    mPnlPartsBorder->Padding = System::Windows::Forms::Padding(1);
    this->Controls->Add(mPnlPartsBorder);

    mPnlPartsScroll = gcnew Panel();
    mPnlPartsScroll->Name = L"pnlScenePartsScroll";
    mPnlPartsScroll->Dock = DockStyle::Fill;
    mPnlPartsScroll->BackColor = Color::FromArgb(14, 13, 12);
    mPnlPartsScroll->AutoScroll = true;
    mPnlPartsScroll->HorizontalScroll->Enabled = false;
    mPnlPartsScroll->HorizontalScroll->Visible = false;
    mPnlPartsScroll->HorizontalScroll->Maximum = 0;
    mPnlPartsBorder->Controls->Add(mPnlPartsScroll);

    if (mSpec) {
        for (size_t i = 0; i < mSpec->parts.size(); ++i) {
            const mex::SceneExportPart& p = mSpec->parts[i];
            CheckBox^ cb = gcnew CheckBox();
            cb->Name = L"chkScenePart_" + scast<int>(i).ToString();
            cb->AutoSize = false;
            cb->AutoEllipsis = true;
            cb->Checked = p.enabled;
            cb->Tag = scast<int>(i);
            cb->Font = mFontMono;
            cb->ForeColor = (i == 0) ? MetroTheme::AccentHover : MetroTheme::TextPrimary;
            cb->BackColor = Color::Transparent;
            cb->UseMnemonic = false;

            String^ roleTag = (p.role == mex::ScenePartRole::Primary)
                ? TScene(L"[BASE]  ", L"[БАЗА]  ")
                : ((p.role == mex::ScenePartRole::Attached)
                    ? TScene(L"[ATTACH]", L"[ПРИВЯЗ]")
                    : TScene(L"[MOD]   ", L"[МОДУЛЬ]"));
            String^ label = roleTag + L" " + Utf8ToNet(p.displayName);
            if (p.role == mex::ScenePartRole::Primary) {
                if (p.lodIndex > 0) {
                    label += L"  (LOD" + p.lodIndex.ToString() + L")";
                }
            } else if (!p.anchorLabel.empty()) {
                label += L"  ->  " + Utf8ToNet(p.anchorLabel);
            } else if (p.anchorKind == mex::SceneAnchorKind::WorldRootCoAnim) {
                label += TScene(L"  ->  HUD sync", L"  ->  HUD синхр.");
            }
            if (p.hasHiddenBones && p.hiddenBoneCount > 0) {
                label += TScene(L"  [hidden: ", L"  [скрыто: ") + p.hiddenBoneCount.ToString() + L"]";
            }
            cb->Text = label;

            String^ partTip = Utf8ToNet(p.vfsPath.empty() ? p.displayName : p.vfsPath);
            if (p.role == mex::ScenePartRole::Primary) {
                partTip += TScene(
                    L"\nRole: Primary base model (always included in the exported scene).",
                    L"\nРоль: Базовая модель сцены (всегда включается в экспорт).");
            } else if (!p.anchorLabel.empty()) {
                partTip += TScene(L"\nAnchor: ", L"\nТочка крепления: ") + Utf8ToNet(p.anchorLabel);
                partTip += TScene(
                    L"\nIn Bind Pose + Smart Rig, single-bone modules bind directly to this parent bone.",
                    L"\nВ режиме «Bind Pose + Умный риг» однокостные модули привязываются напрямую к этой кости родителя.");
            } else if (p.anchorKind == mex::SceneAnchorKind::WorldRootCoAnim) {
                partTip += TScene(
                    L"\nRole: Synchronized HUD / World-Root co-animation companion model.",
                    L"\nРоль: Синхронная парная модель HUD (руки + оружие в единой мировой системе координат).");
            }
            if (p.hasHiddenBones && p.hiddenBoneCount > 0) {
                partTip += TScene(L"\nHidden bones in viewport: ", L"\nСкрыто костей во вьюпорте: ") + p.hiddenBoneCount.ToString();
            }
            mToolTip->SetToolTip(cb, partTip);

            if (i == 0) {
                cb->Enabled = false; // Primary model is always included
            } else {
                cb->CheckedChanged += gcnew EventHandler(this, &DlgExportScene::OnPartCheckChanged);
            }
            mPnlPartsScroll->Controls->Add(cb);
            mPartChecks->Add(cb);
        }
    }

    // Pose & Rig group
    mGrpPose = gcnew GroupBox();
    mGrpPose->Name = L"grpScenePose";
    mGrpPose->Text = TScene(L"Pose & Rig Mode", L"Режим позы и рига");
    mToolTip->SetToolTip(mGrpPose, TScene(
        L"Choose whether the scene is exported in clean T/Bind pose with a Smart Rig, with the active viewport animation/FaceFX, or baked as a static snapshot of the current frame.",
        L"Выбор состояния скелета и поз при экспорте: чистый риг в Bind Pose, активная анимация/FaceFX или запечённый статический кадр."));
    this->Controls->Add(mGrpPose);

    mRadBindPose = gcnew RadioButton();
    mRadBindPose->Name = L"radSceneBindPose";
    mRadBindPose->AutoSize = true;
    mRadBindPose->UseMnemonic = false;
    mRadBindPose->Text = TScene(
        L"Bind Pose + Smart Rig (clean skeleton, 1-bone modules bound to host bone)",
        L"Bind Pose + Умный риг (чистый скелет, модули привязаны к костям родителя)");
    mRadBindPose->CheckedChanged += gcnew EventHandler(this, &DlgExportScene::OnPoseModeChanged);
    mToolTip->SetToolTip(mRadBindPose, TScene(
        L"Exports the clean base skeleton in Bind Pose (with default character face pose). Single-bone armor, pouches and optics are skinned directly to their host bone so Blender receives 1 clean Armature.",
        L"Экспортирует чистый скелет в исходной Bind Pose (с правильным базовым лицом персонажа). Однокостные бронепластины, подсумки и прицелы привязываются напрямую к костям родителя — в Blender получается 1 чистый Armature."));
    mGrpPose->Controls->Add(mRadBindPose);

    const bool hasActiveClip = (mSpec && mSpec->HasExportableActiveClip());
    mRadActiveClip = gcnew RadioButton();
    mRadActiveClip->Name = L"radSceneActiveClip";
    mRadActiveClip->AutoSize = true;
    mRadActiveClip->UseMnemonic = false;
    mRadActiveClip->Enabled = hasActiveClip;
    String^ clipText = TScene(
        L"Active Animation Clip (rig + synchronized clip for primary & HUD hands/weapon)",
        L"Активная анимация (риг + синхронный клип для базы и связки HUD)");
    if (mSpec && !mSpec->primaryMotionName.empty() && mSpec->primaryAnimLayers.enableFaceFX && !mSpec->primaryAnimLayers.faceFxAnimName.empty()) {
        clipText += L": " + Utf8ToNet(mSpec->primaryMotionName) + L" + FaceFX(" + Utf8ToNet(mSpec->primaryAnimLayers.faceFxAnimName) + L")";
    } else if (mSpec && !mSpec->primaryMotionName.empty()) {
        clipText += L": " + Utf8ToNet(mSpec->primaryMotionName);
    } else if (mSpec && mSpec->primaryAnimLayers.enableFaceFX && !mSpec->primaryAnimLayers.faceFxAnimName.empty()) {
        clipText += L": FaceFX(" + Utf8ToNet(mSpec->primaryAnimLayers.faceFxAnimName) + L")";
    }
    mRadActiveClip->Text = clipText;
    mRadActiveClip->CheckedChanged += gcnew EventHandler(this, &DlgExportScene::OnPoseModeChanged);
    mToolTip->SetToolTip(mRadActiveClip, TScene(
        L"Exports the full Smart Rig plus the currently active viewport animation and all active layers (Chunk 34 substitutions, Root Motion, Driven Bones, HUD Delta Auto-Base, Weapon Aux overlay, Face Delta blinks, and FaceFX speech). Available only for FBX when an animation or FaceFX clip is selected.",
        L"Экспортирует риг вместе с текущей активной анимацией вьюпорта и всеми включёнными слоями (подстановки Chunk 34, Root Motion, Driven Bones, авто-база HUD-дельт, оверлей магазина, моргание face_idle_delta и речь FaceFX). Доступно для FBX при выбранной анимации или FaceFX."));
    mGrpPose->Controls->Add(mRadActiveClip);

    mRadBakedFrame = gcnew RadioButton();
    mRadBakedFrame->Name = L"radSceneBakedFrame";
    mRadBakedFrame->AutoSize = true;
    mRadBakedFrame->UseMnemonic = false;
    mRadBakedFrame->Text = TScene(
        L"Current Viewport Frame (baked pose: FaceFX, HUD grip, broken armor positions)",
        L"Текущий кадр вьюпорта (запечённая поза: FaceFX, хват рук, отстрел брони)");
    mRadBakedFrame->CheckedChanged += gcnew EventHandler(this, &DlgExportScene::OnPoseModeChanged);
    mToolTip->SetToolTip(mRadBakedFrame, TScene(
        L"Bakes every mesh vertex into the exact frozen pose visible on screen right now (including facial expression, HUD weapon grip, thrown grenades, or detached broken armor pieces). Works in both FBX and OBJ.",
        L"Запекает вершины всех мешей точно в текущий кадр на экране (включая мимику FaceFX, хват оружия в руках, полёт гранаты или отстреленные куски брони). Работает как для FBX, так и для OBJ."));
    mGrpPose->Controls->Add(mRadBakedFrame);

    mLblPoseHint = gcnew Label();
    mLblPoseHint->Name = L"lblScenePoseHint";
    mLblPoseHint->AutoSize = false;
    mLblPoseHint->Tag = L"muted";
    mLblPoseHint->Font = mFontSub;
    mToolTip->SetToolTip(mLblPoseHint, TScene(
        L"Summary of the selected export pose mode and active viewport pose layers.",
        L"Краткая сводка выбранного режима позы и активных слоёв анимации вьюпорта."));
    mGrpPose->Controls->Add(mLblPoseHint);

    if (mSpec) {
        if (mSpec->poseMode == mex::ScenePoseMode::ActiveClipAnim && hasActiveClip) {
            mRadActiveClip->Checked = true;
        } else if (mSpec->poseMode == mex::ScenePoseMode::CurrentFrameBaked) {
            mRadBakedFrame->Checked = true;
        } else {
            mRadBindPose->Checked = true;
        }
    } else {
        mRadBindPose->Checked = true;
    }

    // Output options group
    mGrpOptions = gcnew GroupBox();
    mGrpOptions->Name = L"grpSceneOptions";
    mGrpOptions->Text = TScene(L"Export Options", L"Параметры экспорта");
    mToolTip->SetToolTip(mGrpOptions, TScene(
        L"Output file format, PBR texture bundle, and viewport visibility rules.",
        L"Формат выходного файла, выгрузка набора PBR-текстур и учёт скрытых костей вьюпорта."));
    this->Controls->Add(mGrpOptions);

    mLblFormat = gcnew Label();
    mLblFormat->Name = L"lblSceneFormat";
    mLblFormat->AutoSize = true;
    mLblFormat->Text = TScene(L"Format:", L"Формат:");
    mToolTip->SetToolTip(mLblFormat, TScene(
        L"Target 3D file format for the assembled viewport scene.",
        L"Целевой формат 3D-файла для собранной сцены вьюпорта."));
    mGrpOptions->Controls->Add(mLblFormat);

    mCmbFormat = gcnew DarkComboBox();
    mCmbFormat->Name = L"cmbSceneFormat";
    mCmbFormat->DropDownStyle = ComboBoxStyle::DropDownList;
    mCmbFormat->Items->Add(L"FBX 7.4 (Binary)");
    mCmbFormat->Items->Add(L"Wavefront OBJ (.obj + .mtl)");
    mCmbFormat->SelectedIndex = mSaveAsObj ? 1 : 0;
    mCmbFormat->SelectedIndexChanged += gcnew EventHandler(this, &DlgExportScene::OnFormatChanged);
    mToolTip->SetToolTip(mCmbFormat, TScene(
        L"FBX 7.4 (Binary): full skeleton, Smart Rig, skinning weights, UV0/UV1, vertex AO, locators, and animations (recommended for Blender / Unreal / Unity).\nWavefront OBJ: static geometry + unified .mtl materials (Bind Pose or baked current frame).",
        L"FBX 7.4 (Binary): полный скелет, Умный риг, веса скининга, UV0/UV1, vertex AO, локаторы и анимации (рекомендуется для Blender / Unreal / Unity).\nWavefront OBJ: статическая геометрия + общий .mtl (Bind Pose или запечённый кадр)."));
    mGrpOptions->Controls->Add(mCmbFormat);

    mChkTextures = gcnew CheckBox();
    mChkTextures->Name = L"chkSceneTextures";
    mChkTextures->AutoSize = true;
    mChkTextures->Checked = mSaveWithTextures;
    mChkTextures->Text = TScene(
        L"Export all scene textures (PBR surface set + deduplicated alpha splits)",
        L"Экспортировать все текстуры сцены (PBR-набор и дедупликация)");
    mToolTip->SetToolTip(mChkTextures, TScene(
        L"Exports albedo, normal, roughness, specular, height, emissive and detail maps for every checked part into the output folder. Shared textures are exported once, and glass/alpha variants are split cleanly.",
        L"Сохраняет рядом с файлом сцены все текстуры отмеченных частей (albedo, normal, roughness, specular, height, emissive). Общие текстуры записываются один раз без дублей, а прозрачные/стеклянные варианты разделяются корректно."));
    mGrpOptions->Controls->Add(mChkTextures);

    const size_t totalHidden = mSpec ? mSpec->CountTotalHiddenBones() : 0;
    mChkHiddenBones = gcnew CheckBox();
    mChkHiddenBones->Name = L"chkSceneHiddenBones";
    mChkHiddenBones->AutoSize = true;
    mChkHiddenBones->Checked = mSpec ? mSpec->respectHiddenBones : true;
    mChkHiddenBones->Text = (totalHidden > 0)
        ? (TScene(L"Respect viewport hidden bones/parts (currently hidden: ",
                  L"Учитывать скрытые кости/части вьюпорта (сейчас скрыто: ") + scast<int>(totalHidden).ToString() + L")")
        : TScene(L"Respect viewport hidden bones/parts (none currently hidden)",
                 L"Учитывать скрытые кости/части вьюпорта (сейчас скрытых нет)");
    mToolTip->SetToolTip(mChkHiddenBones, TScene(
        L"When checked, mesh triangles skinned to bones hidden in the viewport (e.g. removed armor plates, helmets, or ammo parts) are excluded from the exported file so the result matches what you see on screen.",
        L"Если включено, полигоны, привязанные к скрытым во вьюпорте костям (например, снятые пластины брони, шлемы или части магазина), исключаются из экспорта — итог точно совпадает с экраном."));
    mGrpOptions->Controls->Add(mChkHiddenBones);

    const bool sceneHasFaceFx = (mSpec != nullptr && mSpec->primaryAnimLayers.enableFaceFX &&
                                 (mSpec->primaryAnimLayers.faceFxAnimIdx >= 0 || !mSpec->primaryAnimLayers.faceFxAnimName.empty()));
    if (sceneHasFaceFx) {
        const bool isOgg = (MEXSettings::Get().extraction.soundFormat == MEXSettings::Extraction::SndFormat::Ogg);
        mChkFxAudio = gcnew CheckBox();
        mChkFxAudio->Name = L"chkSceneFxAudio";
        mChkFxAudio->AutoSize = true;
        mChkFxAudio->UseMnemonic = false;
        mChkFxAudio->Checked = mSpec->primaryAnimLayers.exportFaceFxAudio;
        mChkFxAudio->Text = TScene(
            L"Export FaceFX voice audio beside FBX (",
            L"Сохранить озвучку FaceFX рядом с FBX (") + (isOgg ? L".ogg)" : L".wav)");
        mToolTip->SetToolTip(mChkFxAudio, TScene(
            L"Extracts the matching localized FaceFX speech audio file alongside the scene FBX (active only in FBX + Active Animation Clip mode; audio format follows Settings -> Sounds; WAV is recommended for frame-accurate Blender/UE sync).",
            L"Выгружает парный аудиофайл реплики FaceFX рядом с FBX сцены (активно только в режиме FBX + «Активная анимация»; формат берётся из Настройки -> Звуки; для идеальной синхронизации в Blender/UE рекомендуется WAV)."));
        mGrpOptions->Controls->Add(mChkFxAudio);

        mChkFxHeadBone = gcnew CheckBox();
        mChkFxHeadBone->Name = L"chkSceneFxHeadBone";
        mChkFxHeadBone->AutoSize = true;
        mChkFxHeadBone->UseMnemonic = false;
        mChkFxHeadBone->Checked = mSpec->primaryAnimLayers.faceFxIncludeHeadBone;
        mChkFxHeadBone->Text = TScene(
            L"Include FaceFX head nods (bip01_head)",
            L"Включать кивки головы FaceFX (bip01_head)");
        mToolTip->SetToolTip(mChkFxHeadBone, TScene(
            L"OFF (default): FaceFX animates only facial bones (bn_*) so body animation stays in full control of bip01_head.\nON: blends FaceFX head nods onto bip01_head (useful for solo dialogue or Combine layers).",
            L"ВЫКЛ (по умолчанию): FaceFX двигает только кости лица (bn_*), не перебивая поворот головы bip01_head из анимации тела.\nВКЛ: добавляет кивки головы bip01_head из FaceFX (полезно для сольных диалогов)."));
        mGrpOptions->Controls->Add(mChkFxHeadBone);
    }

    // Footer
    mPnlFooter = gcnew Panel();
    mPnlFooter->Name = L"pnlSceneFooter";
    mPnlFooter->BackColor = MetroTheme::SurfacePanel;
    this->Controls->Add(mPnlFooter);

    mBtnCancel = gcnew Button();
    mBtnCancel->Name = L"btnSceneCancel";
    mBtnCancel->Text = TScene(L"Cancel", L"Отмена");
    mBtnCancel->Click += gcnew EventHandler(this, &DlgExportScene::OnCancelClick);
    mToolTip->SetToolTip(mBtnCancel, TScene(
        L"Close this dialog without exporting.",
        L"Закрыть окно без выполнения экспорта."));
    mPnlFooter->Controls->Add(mBtnCancel);

    mBtnExport = gcnew Button();
    mBtnExport->Name = L"btnSceneExportConfirm";
    mBtnExport->Tag = L"accent";
    mBtnExport->Text = TScene(L"Export Scene...", L"Экспортировать сцену...");
    mBtnExport->Click += gcnew EventHandler(this, &DlgExportScene::OnExportClick);
    mToolTip->SetToolTip(mBtnExport, TScene(
        L"Choose destination path and start exporting the assembled viewport scene.",
        L"Выбрать путь сохранения файла и запустить экспорт собранной сцены вьюпорта."));
    mPnlFooter->Controls->Add(mBtnExport);

    this->AcceptButton = mBtnExport;
    this->CancelButton = mBtnCancel;

    MetroTheme::Apply(this);
    mLblPartsTitle->ForeColor = MetroTheme::AccentPrimary;
    mPnlPartsScroll->BackColor = Color::FromArgb(14, 13, 12);
    for (int i = 0; i < mPartChecks->Count; ++i) {
        mPartChecks[i]->ForeColor = (i == 0) ? MetroTheme::AccentHover : MetroTheme::TextPrimary;
    }
}

void DlgExportScene::ApplyLayoutAndScale() {
    const int pad = Sc(14);
    const int hdrH = Sc(50);

    // Compute dynamic dialog width so neither the parts header nor any radio/checkbox ever overflows or overlaps
    int dlgW = (std::max)(Sc(620), 560);
    const int countW = (std::max)(Sc(125), TextRenderer::MeasureText(
        TScene(L"Selected: 99 / 99", L"Выбрано: 99 / 99"), mLblPartsCount->Font).Width + Sc(12));
    const int titleW = TextRenderer::MeasureText(mLblPartsTitle->Text, mLblPartsTitle->Font).Width + Sc(12);
    int baseW = 0, allW = 0;
    if (mBtnBaseOnly != nullptr && mBtnSelectAll != nullptr) {
        baseW = (std::max)(Sc(86), TextRenderer::MeasureText(mBtnBaseOnly->Text, mBtnBaseOnly->Font).Width + Sc(18));
        allW  = (std::max)(Sc(48), TextRenderer::MeasureText(mBtnSelectAll->Text, mBtnSelectAll->Font).Width + Sc(18));
        const int needHeaderW = pad * 2 + titleW + Sc(12) + allW + Sc(6) + baseW + Sc(10) + countW;
        dlgW = (std::max)(dlgW, needHeaderW);
    } else {
        const int needHeaderW = pad * 2 + titleW + Sc(12) + countW;
        dlgW = (std::max)(dlgW, needHeaderW);
    }

    WidenDialogForControl(mRadBindPose, pad, dlgW);
    WidenDialogForControl(mRadBakedFrame, pad, dlgW);
    WidenDialogForControl(mChkTextures, pad, dlgW);
    WidenDialogForControl(mChkHiddenBones, pad, dlgW);
    if (mChkFxAudio != nullptr)    WidenDialogForControl(mChkFxAudio, pad, dlgW);
    if (mChkFxHeadBone != nullptr) WidenDialogForControl(mChkFxHeadBone, pad, dlgW);

    const int innerW = dlgW - pad * 2;

    mPnlHeader->SetBounds(0, 0, dlgW, hdrH);

    int y = hdrH + Sc(10);
    const int headerRowH = (std::max)(22, Sc(24));
    mLblPartsTitle->Location = System::Drawing::Point(pad, y + Sc(3));
    int rightEdge = dlgW - pad;
    mLblPartsCount->SetBounds(rightEdge - countW, y + Sc(1), countW, headerRowH);
    rightEdge -= (countW + Sc(8));

    if (mBtnBaseOnly != nullptr && mBtnSelectAll != nullptr) {
        mBtnBaseOnly->SetBounds(rightEdge - baseW, y, baseW, headerRowH);
        rightEdge -= (baseW + Sc(6));
        mBtnSelectAll->SetBounds(rightEdge - allW, y, allW, headerRowH);
    }
    y += headerRowH + Sc(6);

    const int rowH = (std::max)(22, Sc(24));
    const int visibleRows = (std::max)(3, (std::min)(7, mPartChecks->Count));
    const int listH = visibleRows * rowH + Sc(10);
    mPnlPartsBorder->SetBounds(pad, y, innerW, listH);

    // Reserve vertical scrollbar width explicitly so checkboxes NEVER trigger a horizontal scrollbar
    const bool needsVScroll = (mPartChecks->Count > visibleRows);
    const int vScrollReserve = needsVScroll ? (SystemInformation::VerticalScrollBarWidth + Sc(6)) : Sc(4);
    const int checkLeft = Sc(8);
    const int checkW = (std::max)(Sc(200), innerW - 2 - vScrollReserve - checkLeft - Sc(6));

    mPnlPartsScroll->AutoScroll = false;
    int py = Sc(4);
    for (int i = 0; i < mPartChecks->Count; ++i) {
        mPartChecks[i]->SetBounds(checkLeft, py, checkW, rowH);
        py += rowH;
    }
    mPnlPartsScroll->HorizontalScroll->Enabled = false;
    mPnlPartsScroll->HorizontalScroll->Visible = false;
    mPnlPartsScroll->HorizontalScroll->Maximum = 0;
    mPnlPartsScroll->AutoScroll = true;
    mPnlPartsScroll->AutoScrollMinSize = System::Drawing::Size(0, py + Sc(4));
    y += listH + Sc(12);

    // Pose group
    const int grpTop = Sc(22);
    const int radGap = (std::max)(22, Sc(24));
    const int radW   = innerW - Sc(24);
    const int hintH  = Sc(36);
    const int poseH  = grpTop + radGap * 3 + hintH + Sc(10);
    mGrpPose->SetBounds(pad, y, innerW, poseH);
    mRadBindPose->AutoSize = false;
    mRadBindPose->AutoEllipsis = true;
    mRadBindPose->SetBounds(Sc(12), grpTop, radW, radGap);
    mRadActiveClip->AutoSize = false;
    mRadActiveClip->AutoEllipsis = true;
    mRadActiveClip->SetBounds(Sc(12), grpTop + radGap, radW, radGap);
    mRadBakedFrame->AutoSize = false;
    mRadBakedFrame->AutoEllipsis = true;
    mRadBakedFrame->SetBounds(Sc(12), grpTop + radGap * 2, radW, radGap);
    mLblPoseHint->SetBounds(Sc(14), grpTop + radGap * 3 + Sc(2), innerW - Sc(28), hintH);
    y += poseH + Sc(10);

    // Options group
    const int optRowH = (std::max)(24, Sc(26));
    const int optRows = 3 + (mChkFxAudio != nullptr ? 1 : 0) + (mChkFxHeadBone != nullptr ? 1 : 0);
    const int optH = grpTop + optRowH * optRows + Sc(10);
    mGrpOptions->SetBounds(pad, y, innerW, optH);
    mLblFormat->Location = System::Drawing::Point(Sc(12), grpTop + Sc(4));
    mCmbFormat->SetBounds(Sc(90), grpTop, Sc(230), (std::max)(22, Sc(24)));
    mChkTextures->Location = System::Drawing::Point(Sc(12), grpTop + optRowH + Sc(2));
    mChkHiddenBones->Location = System::Drawing::Point(Sc(12), grpTop + optRowH * 2 + Sc(2));
    int nextOptRow = 3;
    if (mChkFxAudio != nullptr) {
        mChkFxAudio->Location = System::Drawing::Point(Sc(12), grpTop + optRowH * nextOptRow + Sc(2));
        ++nextOptRow;
    }
    if (mChkFxHeadBone != nullptr) {
        mChkFxHeadBone->Location = System::Drawing::Point(Sc(12), grpTop + optRowH * nextOptRow + Sc(2));
        ++nextOptRow;
    }
    y += optH + Sc(12);

    // Footer
    const int footH = Sc(48);
    mPnlFooter->SetBounds(0, y, dlgW, footH);
    const int btnH = (std::max)(26, Sc(30));
    const int btnY = (footH - btnH) / 2;
    const int expW = (std::max)(Sc(168), TextRenderer::MeasureText(mBtnExport->Text, mBtnExport->Font).Width + Sc(26));
    const int canW = (std::max)(Sc(90), TextRenderer::MeasureText(mBtnCancel->Text, mBtnCancel->Font).Width + Sc(24));
    mBtnExport->SetBounds(dlgW - pad - expW, btnY, expW, btnH);
    mBtnCancel->SetBounds(mBtnExport->Left - Sc(8) - canW, btnY, canW, btnH);

    this->ClientSize = System::Drawing::Size(dlgW, y + footH);
}

void DlgExportScene::UpdateSelectionSummary() {
    int enabledCnt = 0;
    for (int i = 0; i < mPartChecks->Count; ++i) {
        if (mPartChecks[i]->Checked) ++enabledCnt;
    }
    mLblPartsCount->Text = TScene(L"Selected: ", L"Выбрано: ")
        + enabledCnt.ToString() + L" / " + mPartChecks->Count.ToString();
}

void DlgExportScene::UpdatePoseModeControls() {
    if (mCmbFormat == nullptr || mRadBindPose == nullptr || mRadActiveClip == nullptr ||
        mRadBakedFrame == nullptr || mLblPoseHint == nullptr) {
        return;
    }
    const bool isObj = (mCmbFormat->SelectedIndex == 1);
    const bool hasClip = (mSpec && mSpec->HasExportableActiveClip());
    mRadBindPose->Enabled = true;
    mRadActiveClip->Enabled = (!isObj && hasClip);
    mRadBakedFrame->Enabled = true;

    if (isObj && mRadActiveClip->Checked) {
        mRadBakedFrame->Checked = true;
    }

    const bool animFxActive = (!isObj && mRadActiveClip->Checked);
    if (mChkFxAudio != nullptr) {
        mChkFxAudio->Enabled = animFxActive;
    }
    if (mChkFxHeadBone != nullptr) {
        mChkFxHeadBone->Enabled = animFxActive;
    }

    if (isObj) {
        mLblPoseHint->Text = TScene(
            L"OBJ exports static geometry (Bind Pose or baked current viewport frame + unified .mtl).",
            L"OBJ экспортирует статическую геометрию (Bind Pose или запечённый кадр вьюпорта + общий .mtl).");
    } else if (mRadActiveClip->Checked && mSpec) {
        const AnimLayerExportConfig& L = mSpec->primaryAnimLayers;
        System::Text::StringBuilder^ sb = gcnew System::Text::StringBuilder();
        sb->Append(TScene(L"Active layers: ", L"Активные слои: "));
        sb->Append(scast<int>(L.sampleFps).ToString() + L" FPS");
        if (L.rootMotionMode != RootMotionMode::RawInPlace) {
            sb->Append(L", RootMotion");
        }
        if (L.applyChunk34Subst) {
            sb->Append(L", Chunk34");
        }
        if (L.enableFaceFX && L.faceFxAnimIdx >= 0) {
            sb->Append(L", FaceFX");
        }
        if (L.applyFaceDelta) {
            sb->Append(L", FaceDelta");
        }
        if (L.hudDeltaAutoBase && mSpec->hasHudCoAnimPair) {
            sb->Append(L", HUD Auto-Base");
        }
        if (L.evalDrivenBones) {
            sb->Append(L", DrivenBones");
        }
        mLblPoseHint->Text = sb->ToString();
    } else if (mSpec && mSpec->hasHudCoAnimPair) {
        mLblPoseHint->Text = TScene(
            L"HUD hands + weapon detected: Active Clip or Baked Frame keeps hands gripping the weapon as in viewport.",
            L"Обнаружена связка HUD руки + оружие: режим «Активная анимация» или «Текущий кадр» сохранит точный хват рук.");
    } else {
        mLblPoseHint->Text = TScene(
            L"Smart Rig binds single-bone optics/armor directly to parent bones (1 clean Armature in Blender).",
            L"Умный риг крепит однокостные обвесы/броню прямо к костям родителя (1 чистый Armature в Blender).");
    }
}

void DlgExportScene::OnHeaderPaint(Object^, PaintEventArgs^ e) {
    Graphics^ g = e->Graphics;
    System::Drawing::Rectangle rc = mPnlHeader->ClientRectangle;
    MetroGameArtPack::DrawSteelHeader(g, rc, MetroTheme::SurfacePanel, 0.35f);
    using PenPtr = Pen^;
    PenPtr accPen = gcnew Pen(MetroTheme::AccentPrimary, 2.0f);
    g->DrawLine(accPen, 0, rc.Height - 1, rc.Width, rc.Height - 1);
    delete accPen;

    int x = Sc(14);
    Image^ logo = MetroGameArtPack::GetLogoM(Sc(26));
    if (logo != nullptr) {
        g->DrawImage(logo, x, (rc.Height - logo->Height) / 2, logo->Width, logo->Height);
        x += logo->Width + Sc(10);
    }

    SolidBrush^ txtBr = gcnew SolidBrush(MetroTheme::TextPrimary);
    String^ hdr = TScene(L"EXPORT VIEWPORT SCENE", L"ЭКСПОРТ СЦЕНЫ ВЬЮПОРТА");
    SizeF sz = g->MeasureString(hdr, mFontTitle);
    g->DrawString(hdr, mFontTitle, txtBr, scast<float>(x), (rc.Height - sz.Height) * 0.5f);
    delete txtBr;
}

void DlgExportScene::OnPartCheckChanged(Object^ sender, EventArgs^) {
    CheckBox^ cb = dynamic_cast<CheckBox^>(sender);
    if (cb && mSpec && cb->Tag != nullptr) {
        const int idx = safe_cast<int>(cb->Tag);
        if (idx > 0 && scast<size_t>(idx) < mSpec->parts.size()) {
            mSpec->parts[scast<size_t>(idx)].enabled = cb->Checked;
        }
    }
    this->UpdateSelectionSummary();
}

void DlgExportScene::OnSelectAllPartsClick(Object^, EventArgs^) {
    for (int i = 1; i < mPartChecks->Count; ++i) {
        mPartChecks[i]->Checked = true;
    }
    this->UpdateSelectionSummary();
}

void DlgExportScene::OnBaseOnlyPartsClick(Object^, EventArgs^) {
    for (int i = 1; i < mPartChecks->Count; ++i) {
        mPartChecks[i]->Checked = false;
    }
    this->UpdateSelectionSummary();
}

void DlgExportScene::OnPoseModeChanged(Object^, EventArgs^) {
    this->UpdatePoseModeControls();
}

void DlgExportScene::OnFormatChanged(Object^, EventArgs^) {
    this->UpdatePoseModeControls();
}

void DlgExportScene::OnExportClick(Object^, EventArgs^) {
    mSaveAsObj = (mCmbFormat->SelectedIndex == 1);
    mSaveWithTextures = mChkTextures->Checked;
    if (mSpec) {
        for (int i = 0; i < mPartChecks->Count && scast<size_t>(i) < mSpec->parts.size(); ++i) {
            mSpec->parts[scast<size_t>(i)].enabled = mPartChecks[i]->Checked;
        }
        mSpec->respectHiddenBones = mChkHiddenBones->Checked;
        if (mChkFxAudio != nullptr) {
            mSpec->primaryAnimLayers.exportFaceFxAudio = mChkFxAudio->Checked;
        }
        if (mChkFxHeadBone != nullptr) {
            mSpec->primaryAnimLayers.faceFxIncludeHeadBone = mChkFxHeadBone->Checked;
        }
        if (mRadBakedFrame->Checked) {
            mSpec->poseMode = mex::ScenePoseMode::CurrentFrameBaked;
        } else if (mRadActiveClip->Checked && mRadActiveClip->Enabled) {
            mSpec->poseMode = mex::ScenePoseMode::ActiveClipAnim;
        } else {
            mSpec->poseMode = mex::ScenePoseMode::BindPose;
        }
        MEXSettings::Get().extraction.sceneRespectHiddenBones = mSpec->respectHiddenBones;
        MEXSettings::Get().Save();
    }
    this->DialogResult = System::Windows::Forms::DialogResult::OK;
    this->Close();
}

void DlgExportScene::OnCancelClick(Object^, EventArgs^) {
    this->DialogResult = System::Windows::Forms::DialogResult::Cancel;
    this->Close();
}

} // namespace MetroEX
