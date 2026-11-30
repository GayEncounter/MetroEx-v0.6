#include "mycommon.h"
#include "mex_settings.h"
#include "core/LegacyMotionRepair.h"
#include "metro/MetroFileSystem.h"
#include "metro/MetroMotionLegacy2010.h"

#include <msclr/gcroot.h>
#include <sstream>
#include <iomanip>

#include "DlgRepairLegacyMotions.h"
#include "ui/ChooseFolderDlg.h"
#include "ui/UIHelpers.h"

namespace MetroEX {

    delegate void RepairProgressUiDelegate(int processed, int total, String^ stageText);
    delegate void RepairFinishedUiDelegate(bool ok, bool cancelled, String^ summaryText);
    delegate void RepairLogUiDelegate(String^ text);

    struct LegacyRepairProgressBridge {
        msclr::gcroot<DlgRepairLegacyMotions^> dlg;
        volatile bool* cancelOut;

        void operator()(const mex::LegacyRepairProgress& p) const {
            DlgRepairLegacyMotions^ d = dlg;
            if (!d || d->IsDisposed) {
                if (cancelOut) *cancelOut = true;
                return;
            }
            if (d->IsStopRequested()) {
                if (cancelOut) *cancelOut = true;
            }
            if (d->IsHandleCreated) {
                String^ st = ToNetString(p.stage + " (" + std::to_string(p.processed) + "/" + std::to_string(p.total) +
                                         ", repaired " + std::to_string(p.repaired) + ")");
                try {
                    d->BeginInvoke(gcnew RepairProgressUiDelegate(d, &DlgRepairLegacyMotions::UiUpdateProgress),
                                   scast<int>(p.processed), scast<int>(p.total), st);
                } catch (...) {}
            }
        }
    };

    DlgRepairLegacyMotions::DlgRepairLegacyMotions()
        : mRepairInProgress(false)
        , mStopRequested(false)
        , mPatchStateChanged(false)
        , mWorkerThread(nullptr)
    {
        InitializeComponent();
        this->btnRepair->Tag = L"accent";
        MetroEXControls::MetroTheme::Apply(this);

        this->lblNotice->BackColor = MetroEXControls::MetroTheme::SurfaceStatusWarn;
        this->lblNotice->ForeColor = MetroEXControls::MetroTheme::StatusWarn;
        this->lblNotice->Padding = System::Windows::Forms::Padding(8, 4, 8, 4);
        this->lblCachePath->ForeColor = MetroEXControls::MetroTheme::TextMuted;
        this->lblCachePath->Font = MetroEXControls::MetroTheme::FontMono;
        System::Drawing::Font^ descFont = gcnew System::Drawing::Font(L"Segoe UI", 8.0F, FontStyle::Regular);
        this->lblModeReduxDesc->ForeColor = MetroEXControls::MetroTheme::TextSecondary;
        this->lblModeReduxDesc->Font = descFont;
        this->lblMode2010Desc->ForeColor = MetroEXControls::MetroTheme::TextSecondary;
        this->lblMode2010Desc->Font = descFont;
        this->lblProgressStatus->Font = MetroEXControls::MetroTheme::FontSectionHdr;
        this->txtLog->Font = gcnew System::Drawing::Font(L"Consolas", 8.25F, FontStyle::Regular);

        // Apply active EN / RU localization
        auto T = gcnew System::Func<String^, String^, String^>(&MetroEXControls::UiStrings::T);
        this->Text = T(L"Fix Legacy 2010 Motions (Local Patch Overlay)", L"Исправление Legacy 2010 анимаций (локальный патч)");
        this->lblNotice->Text = T(
            L"Non-destructive Local Patch Overlay: Original Metro 2033 Redux VFX archives are NEVER modified.\r\n"
            L"Repaired .m2 files are saved next to MetroEX.exe and virtually overlaid when enabled (toggleable live in Inspector).",
            L"Безопасный локальный патч-оверлей: оригинальные VFX-архивы Metro 2033 Redux НИКОГДА не изменяются.\r\n"
            L"Исправленные .m2 сохраняются рядом с MetroEX.exe и подключаются виртуально (можно переключать в Инспекторе).");
        this->rbModeRedux->Text = T(
            L"Mode A: Redux Self-Repair (1-click on Metro 2033 Redux, no 2010 install needed)",
            L"Режим A: Автопочинка Redux (в 1 клик по Metro 2033 Redux, оригинал 2010 не требуется)");
        this->lblModeReduxDesc->Text = T(
            L"Does not require original Metro 2033 (2010) — works directly on the open Metro 2033 Redux archive. "
            L"Detects corrupted 30 FPS clips (bone pops in the w~=0 dead-zone from 4A's Redux port) and mathematically reconstructs smooth curves (+-0.5 LSB De-Quant QP). "
            L"Best 1-click option when you don't have the 2010 game.",
            L"Не требует Metro 2033 (2010) — работает прямо по открытому архиву Metro 2033 Redux. "
            L"Находит повреждённые 30 FPS-клипы (скачки костей в мёртвой зоне w≈0 после порта 4A Games) и математически восстанавливает плавные кривые (±0.5 LSB De-Quant QP). "
            L"Быстрый вариант «в 1 клик», если оригинала 2010 года нет.");
        this->rbMode2010->Text = T(
            L"Mode B: Gold Master from original Metro 2033 (2010) (content.vfi/upk or content_33 + Redux fallback)",
            L"Режим B: Эталон из оригинальной Metro 2033 (2010) (content.vfi/upk или content_33 + резерв Redux)");
        this->lblMode2010Desc->Text = T(
            L"Highest fidelity: reads original uncorrupted 30 FPS animations straight from Metro 2033 (2010) "
            L"(folder with content.vfi/upk or unpacked content_33) and cleanly re-encodes them into Redux format. "
            L"Clips missing from 2010 automatically fall back to Redux Self-Repair. Pick the folder below.",
            L"Максимальная точность: берёт оригинальные неповреждённые 30 FPS-анимации напрямую из Metro 2033 (2010) "
            L"(папка с content.vfi/upk или распакованная content_33) и точно перекодирует их в формат Redux. "
            L"Если клипа нет в файлах 2010 года, автоматически сработает автопочинка Redux. Укажите путь ниже.");
        this->lblM33Caption->Text = T(
            L"Metro 2033 (2010) Game Folder (content.vfi) or unpacked content_33 folder:",
            L"Папка игры Metro 2033 (2010) (content.vfi) или распакованная content_33:");
        this->btnBrowseM33->Text = T(L"Browse...", L"Обзор...");
        this->btnAutoFindSteam->Text = T(L"Find Steam", L"Найти Steam");
        this->chkOnlyDeadzone->Text = T(
            L"Only repair clips with detected w~=0 dead-zone (Redux Self-Repair)",
            L"Чинить только клипы с мёртвой зоной w≈0 (автопочинка Redux)");
        this->chkEnableOverlay->Text = T(L"Enable local patch overlay when done", L"Включить патч-оверлей после завершения");
        this->lblProgressStatus->Text = T(L"Ready.", L"Готово к запуску.");
        this->btnRepair->Text = T(L"Repair / Rebuild (Clean Replace)", L"Починить / Пересобрать");
        this->btnStop->Text = T(L"Stop", L"Стоп");
        this->btnDeleteCache->Text = T(L"Delete Patch Cache", L"Удалить кеш патча");
        this->btnOpenFolder->Text = T(L"Open patches\\", L"Открыть patches\\");

        // Detailed tooltips
        this->mToolTip = gcnew ToolTip();
        this->mToolTip->AutoPopDelay = 12000;
        this->mToolTip->InitialDelay = 350;
        this->mToolTip->ReshowDelay = 200;
        this->mToolTip->SetToolTip(this->chkOnlyDeadzone, T(
            L"When checked (recommended), skips clean 30 FPS clips and only patches clips that actually contain w~=0 quantization jumps.",
            L"Если включено (рекомендуется), исправные 30 FPS-клипы пропускаются, а патчатся только клипы с реальными скачками квантования w≈0."));
        this->mToolTip->SetToolTip(this->chkEnableOverlay, T(
            L"Immediately activates the virtual local patch overlay in the viewport and exporter once rebuilding completes.",
            L"Сразу включает виртуальный локальный патч-оверлей во вьюпорте и при экспорте после завершения сборки."));
        this->mToolTip->SetToolTip(this->btnRepair, T(
            L"Rebuilds the local patch cache cleanly using the selected mode without touching game VFX archives.",
            L"Пересобирает локальный кеш патча в выбранном режиме; оригинальные архивы игры не затрагиваются."));
        this->mToolTip->SetToolTip(this->btnDeleteCache, T(
            L"Removes the local patches\\m33_legacy_motions folder and restores 100% original Redux VFX animation data.",
            L"Удаляет локальную папку patches\\m33_legacy_motions и возвращает 100% исходные анимации из архивов Redux."));

        // Restore saved settings or auto-detect Steam Metro 2033 (2010)
        const MEXSettings& settings = MEXSettings::Get();
        this->chkOnlyDeadzone->Checked = settings.legacyPatch.onlyDeadzoneAffected;
        this->chkEnableOverlay->Checked = true;

        CharString initM33 = settings.legacyPatch.metro2033Path;
        bool autoDetected = false;
        if (initM33.empty()) {
            const MyArray<fs::path> found = mex::Legacy2010ArchiveIndex::FindSteamMetro2033Folders();
            if (!found.empty()) {
                initM33 = found.front().u8string();
                autoDetected = true;
            }
        }

        if (!initM33.empty()) {
            this->txtM33Path->Text = ToNetString(initM33);
            CharString summary;
            if (mex::Legacy2010ArchiveIndex::ValidateSourceFolder(fs::u8path(initM33), summary)) {
                this->rbMode2010->Checked = true;
                if (autoDetected) {
                    UiAppendLog(L"Auto-detected original Metro 2033 (2010): " + ToNetString(initM33));
                }
            } else {
                this->rbModeRedux->Checked = true;
            }
        } else {
            this->rbModeRedux->Checked = true;
        }

        ValidateMetro2033PathUi();
        UpdateModeControlsState();
        RefreshScanAndCacheStatus();
    }

    DlgRepairLegacyMotions::~DlgRepairLegacyMotions() {
        mStopRequested = true;
        if (mToolTip != nullptr) {
            delete mToolTip;
            mToolTip = nullptr;
        }
    }

    void DlgRepairLegacyMotions::InitializeComponent() {
        this->lblNotice = gcnew Label();
        this->lblScanSummary = gcnew Label();
        this->lblCachePath = gcnew Label();
        this->rbModeRedux = gcnew RadioButton();
        this->lblModeReduxDesc = gcnew Label();
        this->rbMode2010 = gcnew RadioButton();
        this->lblMode2010Desc = gcnew Label();
        this->lblM33Caption = gcnew Label();
        this->txtM33Path = gcnew TextBox();
        this->btnBrowseM33 = gcnew Button();
        this->btnAutoFindSteam = gcnew Button();
        this->lblM33Status = gcnew Label();
        this->chkOnlyDeadzone = gcnew CheckBox();
        this->chkEnableOverlay = gcnew CheckBox();
        this->prbProgress = gcnew MetroEXControls::DarkProgressBar();
        this->lblProgressStatus = gcnew Label();
        this->btnRepair = gcnew Button();
        this->btnStop = gcnew Button();
        this->btnDeleteCache = gcnew Button();
        this->btnOpenFolder = gcnew Button();
        this->txtLog = gcnew TextBox();

        this->SuspendLayout();

        // Notice banner: explicitly clarifies local non-destructive overlay
        this->lblNotice->Location = Point(14, 12);
        this->lblNotice->Size = System::Drawing::Size(672, 38);
        this->lblNotice->UseMnemonic = false;
        this->lblNotice->Text = L"Non-destructive Local Patch Overlay: Original Metro 2033 Redux VFX archives are NEVER modified.\r\n"
                                L"Repaired .m2 files are saved next to MetroEX.exe and virtually overlaid when enabled (toggleable live in Inspector).";
        this->lblNotice->Name = L"lblNotice";

        this->lblCachePath->Location = Point(14, 54);
        this->lblCachePath->Size = System::Drawing::Size(672, 18);
        this->lblCachePath->AutoEllipsis = true;
        this->lblCachePath->UseMnemonic = false;
        this->lblCachePath->Name = L"lblCachePath";

        this->lblScanSummary->Location = Point(14, 74);
        this->lblScanSummary->Size = System::Drawing::Size(672, 20);
        this->lblScanSummary->Text = L"Scanning loaded VFS...";
        this->lblScanSummary->UseMnemonic = false;
        this->lblScanSummary->Name = L"lblScanSummary";

        this->rbModeRedux->Location = Point(14, 102);
        this->rbModeRedux->Size = System::Drawing::Size(672, 20);
        this->rbModeRedux->UseMnemonic = false;
        this->rbModeRedux->Text = L"Mode A: Redux Self-Repair (1-click on Metro 2033 Redux, no 2010 install needed)";
        this->rbModeRedux->Name = L"rbModeRedux";
        this->rbModeRedux->CheckedChanged += gcnew EventHandler(this, &DlgRepairLegacyMotions::rbMode_CheckedChanged);

        this->lblModeReduxDesc->Location = Point(32, 123);
        this->lblModeReduxDesc->Size = System::Drawing::Size(654, 48);
        this->lblModeReduxDesc->UseMnemonic = false;
        this->lblModeReduxDesc->Name = L"lblModeReduxDesc";

        this->rbMode2010->Location = Point(14, 178);
        this->rbMode2010->Size = System::Drawing::Size(672, 20);
        this->rbMode2010->UseMnemonic = false;
        this->rbMode2010->Text = L"Mode B: Gold Master from original Metro 2033 (2010) (content.vfi/upk or content_33 + Redux fallback)";
        this->rbMode2010->Name = L"rbMode2010";
        this->rbMode2010->CheckedChanged += gcnew EventHandler(this, &DlgRepairLegacyMotions::rbMode_CheckedChanged);

        this->lblMode2010Desc->Location = Point(32, 199);
        this->lblMode2010Desc->Size = System::Drawing::Size(654, 48);
        this->lblMode2010Desc->UseMnemonic = false;
        this->lblMode2010Desc->Name = L"lblMode2010Desc";

        this->lblM33Caption->Location = Point(32, 255);
        this->lblM33Caption->Size = System::Drawing::Size(654, 16);
        this->lblM33Caption->UseMnemonic = false;
        this->lblM33Caption->Text = L"Metro 2033 (2010) Game Folder (content.vfi) or unpacked content_33 folder:";
        this->lblM33Caption->Tag = L"muted";
        this->lblM33Caption->Name = L"lblM33Caption";

        this->txtM33Path->Location = Point(32, 273);
        this->txtM33Path->Size = System::Drawing::Size(446, 22);
        this->txtM33Path->Name = L"txtM33Path";
        this->txtM33Path->TextChanged += gcnew EventHandler(this, &DlgRepairLegacyMotions::txtM33Path_TextChanged);

        this->btnBrowseM33->Location = Point(484, 272);
        this->btnBrowseM33->Size = System::Drawing::Size(92, 24);
        this->btnBrowseM33->Text = L"Browse...";
        this->btnBrowseM33->Name = L"btnBrowseM33";
        this->btnBrowseM33->Click += gcnew EventHandler(this, &DlgRepairLegacyMotions::btnBrowseM33_Click);

        this->btnAutoFindSteam->Location = Point(582, 272);
        this->btnAutoFindSteam->Size = System::Drawing::Size(104, 24);
        this->btnAutoFindSteam->Text = L"Find Steam";
        this->btnAutoFindSteam->Name = L"btnAutoFindSteam";
        this->btnAutoFindSteam->Click += gcnew EventHandler(this, &DlgRepairLegacyMotions::btnAutoFindSteam_Click);

        this->lblM33Status->Location = Point(32, 300);
        this->lblM33Status->Size = System::Drawing::Size(654, 18);
        this->lblM33Status->UseMnemonic = false;
        this->lblM33Status->Text = L"";
        this->lblM33Status->Name = L"lblM33Status";

        this->chkOnlyDeadzone->Location = Point(14, 326);
        this->chkOnlyDeadzone->Size = System::Drawing::Size(420, 20);
        this->chkOnlyDeadzone->Checked = true;
        this->chkOnlyDeadzone->UseMnemonic = false;
        this->chkOnlyDeadzone->Text = L"Only repair clips with detected w~=0 dead-zone (Redux Self-Repair)";
        this->chkOnlyDeadzone->Name = L"chkOnlyDeadzone";

        this->chkEnableOverlay->Location = Point(440, 326);
        this->chkEnableOverlay->Size = System::Drawing::Size(246, 20);
        this->chkEnableOverlay->Checked = true;
        this->chkEnableOverlay->UseMnemonic = false;
        this->chkEnableOverlay->Text = L"Enable local patch overlay when done";
        this->chkEnableOverlay->Name = L"chkEnableOverlay";

        this->lblProgressStatus->Location = Point(14, 354);
        this->lblProgressStatus->Size = System::Drawing::Size(672, 16);
        this->lblProgressStatus->Tag = L"muted";
        this->lblProgressStatus->Text = L"Ready.";
        this->lblProgressStatus->Name = L"lblProgressStatus";

        this->prbProgress->Location = Point(14, 372);
        this->prbProgress->Size = System::Drawing::Size(672, 20);
        this->prbProgress->Name = L"prbProgress";

        this->btnRepair->Location = Point(14, 402);
        this->btnRepair->Size = System::Drawing::Size(218, 28);
        this->btnRepair->Text = L"Repair / Rebuild (Clean Replace)";
        this->btnRepair->Name = L"btnRepair";
        this->btnRepair->Click += gcnew EventHandler(this, &DlgRepairLegacyMotions::btnRepair_Click);

        this->btnStop->Location = Point(240, 402);
        this->btnStop->Size = System::Drawing::Size(90, 28);
        this->btnStop->Text = L"Stop";
        this->btnStop->Enabled = false;
        this->btnStop->Name = L"btnStop";
        this->btnStop->Click += gcnew EventHandler(this, &DlgRepairLegacyMotions::btnStop_Click);

        this->btnDeleteCache->Location = Point(422, 402);
        this->btnDeleteCache->Size = System::Drawing::Size(134, 28);
        this->btnDeleteCache->Text = L"Delete Patch Cache";
        this->btnDeleteCache->Name = L"btnDeleteCache";
        this->btnDeleteCache->Click += gcnew EventHandler(this, &DlgRepairLegacyMotions::btnDeleteCache_Click);

        this->btnOpenFolder->Location = Point(562, 402);
        this->btnOpenFolder->Size = System::Drawing::Size(124, 28);
        this->btnOpenFolder->Text = L"Open patches\\";
        this->btnOpenFolder->Name = L"btnOpenFolder";
        this->btnOpenFolder->Click += gcnew EventHandler(this, &DlgRepairLegacyMotions::btnOpenFolder_Click);

        this->txtLog->Location = Point(14, 438);
        this->txtLog->Size = System::Drawing::Size(672, 156);
        this->txtLog->Multiline = true;
        this->txtLog->ReadOnly = true;
        this->txtLog->ScrollBars = ScrollBars::Vertical;
        this->txtLog->Name = L"txtLog";

        this->AutoScaleDimensions = System::Drawing::SizeF(6, 13);
        this->AutoScaleMode = System::Windows::Forms::AutoScaleMode::Font;
        this->ClientSize = System::Drawing::Size(700, 608);
        this->FormBorderStyle = System::Windows::Forms::FormBorderStyle::FixedDialog;
        this->MaximizeBox = false;
        this->MinimizeBox = false;
        this->StartPosition = FormStartPosition::CenterParent;
        this->Name = L"DlgRepairLegacyMotions";
        this->Text = L"Fix Legacy 2010 Motions (Local Patch Overlay)";
        this->FormClosing += gcnew FormClosingEventHandler(this, &DlgRepairLegacyMotions::DlgRepairLegacyMotions_FormClosing);

        this->Controls->Add(this->txtLog);
        this->Controls->Add(this->btnOpenFolder);
        this->Controls->Add(this->btnDeleteCache);
        this->Controls->Add(this->btnStop);
        this->Controls->Add(this->btnRepair);
        this->Controls->Add(this->prbProgress);
        this->Controls->Add(this->lblProgressStatus);
        this->Controls->Add(this->chkEnableOverlay);
        this->Controls->Add(this->chkOnlyDeadzone);
        this->Controls->Add(this->lblM33Status);
        this->Controls->Add(this->btnAutoFindSteam);
        this->Controls->Add(this->btnBrowseM33);
        this->Controls->Add(this->txtM33Path);
        this->Controls->Add(this->lblM33Caption);
        this->Controls->Add(this->lblMode2010Desc);
        this->Controls->Add(this->rbMode2010);
        this->Controls->Add(this->lblModeReduxDesc);
        this->Controls->Add(this->rbModeRedux);
        this->Controls->Add(this->lblScanSummary);
        this->Controls->Add(this->lblCachePath);
        this->Controls->Add(this->lblNotice);

        this->ResumeLayout(false);
        this->PerformLayout();
    }

    void DlgRepairLegacyMotions::RefreshScanAndCacheStatus() {
        const fs::path patchDir = mex::LegacyMotionPatchManager::GetDefaultPatchDir(mex::LegacyMotionPatchManager::GetExecutableDir());
        this->lblCachePath->Text = L"Local Patch Folder: " + PathToString(patchDir);

        mex::LegacyPatchManifest manifest;
        mex::LegacyMotionPatchManager::LoadManifest(patchDir, manifest);
        this->btnDeleteCache->Enabled = manifest.exists && !mRepairInProgress;
        this->btnOpenFolder->Enabled = manifest.exists;

        if (MetroFileSystem::Get().Empty()) {
            this->lblScanSummary->Text = L"No Metro 2033 Redux archive loaded. Open Metro 2033 Redux first.";
            this->btnRepair->Enabled = false;
            return;
        }

        mex::LegacyVfsScanStats stats;
        mex::LegacyMotionPatchManager::ScanCurrentVfsLegacyStats(stats, "content\\motions\\", false);

        std::ostringstream oss;
        oss << "Open VFS: " << stats.totalMotions << " motions  |  "
            << "120 FPS New: " << stats.native120FpsCount << "  |  "
            << "30 FPS Legacy (2010): " << stats.legacy30FpsCount << "  |  "
            << "Local Cache: " << (manifest.exists ? (std::to_string(manifest.fileCountOnDisk) + " patched (" + manifest.modeName + ")") : "None");
        this->lblScanSummary->Text = ToNetString(oss.str());
        UpdateModeControlsState();
    }

    void DlgRepairLegacyMotions::ValidateMetro2033PathUi() {
        const fs::path p = StringToPath(this->txtM33Path->Text);
        CharString summary;
        const bool valid = mex::Legacy2010ArchiveIndex::ValidateSourceFolder(p, summary);
        if (p.empty()) {
            this->lblM33Status->Text = MetroEXControls::UiStrings::T(
                L"Optional (only needed for Mode B). Click 'Find Steam' or 'Browse...' to point to original Metro 2033.",
                L"Необязательно (нужно только для Режима B). Нажмите «Найти Steam» или «Обзор...» для указания Metro 2033 (2010).");
            this->lblM33Status->ForeColor = MetroEXControls::MetroTheme::TextMuted;
        } else if (valid) {
            this->lblM33Status->Text = L"OK: " + ToNetString(summary);
            this->lblM33Status->ForeColor = MetroEXControls::MetroTheme::StatusOk;
        } else {
            this->lblM33Status->Text = MetroEXControls::UiStrings::T(L"Invalid path: ", L"Неверный путь: ") + ToNetString(summary);
            this->lblM33Status->ForeColor = System::Drawing::Color::FromArgb(235, 96, 96);
        }
    }

    void DlgRepairLegacyMotions::UpdateModeControlsState() {
        const bool is2010 = this->rbMode2010->Checked;
        this->txtM33Path->Enabled = !mRepairInProgress;
        this->btnBrowseM33->Enabled = !mRepairInProgress;
        this->btnAutoFindSteam->Enabled = !mRepairInProgress;
        this->rbModeRedux->Enabled = !mRepairInProgress;
        this->rbMode2010->Enabled = !mRepairInProgress;
        this->chkOnlyDeadzone->Enabled = !mRepairInProgress;
        this->chkEnableOverlay->Enabled = !mRepairInProgress;

        bool canRepair = !mRepairInProgress && !MetroFileSystem::Get().Empty();
        if (canRepair && is2010) {
            CharString tmp;
            canRepair = mex::Legacy2010ArchiveIndex::ValidateSourceFolder(StringToPath(this->txtM33Path->Text), tmp);
        }
        this->btnRepair->Enabled = canRepair;
        this->btnStop->Enabled = mRepairInProgress;
    }

    void DlgRepairLegacyMotions::rbMode_CheckedChanged(System::Object^, System::EventArgs^) {
        UpdateModeControlsState();
    }

    void DlgRepairLegacyMotions::txtM33Path_TextChanged(System::Object^, System::EventArgs^) {
        ValidateMetro2033PathUi();
        UpdateModeControlsState();
    }

    void DlgRepairLegacyMotions::btnBrowseM33_Click(System::Object^, System::EventArgs^) {
        fs::path folderPath = ChooseFolderDialog::ChooseFolder("Select original Metro 2033 (2010) folder or unpacked content_33...", this->Handle.ToPointer());
        if (!folderPath.empty()) {
            this->txtM33Path->Text = PathToString(folderPath);
            CharString tmp;
            if (mex::Legacy2010ArchiveIndex::ValidateSourceFolder(folderPath, tmp)) {
                this->rbMode2010->Checked = true;
            }
        }
    }

    void DlgRepairLegacyMotions::btnAutoFindSteam_Click(System::Object^, System::EventArgs^) {
        const MyArray<fs::path> found = mex::Legacy2010ArchiveIndex::FindSteamMetro2033Folders();
        if (!found.empty()) {
            this->txtM33Path->Text = PathToString(found.front());
            this->rbMode2010->Checked = true;
            UiAppendLog(L"Steam auto-detect found: " + PathToString(found.front()));
        } else {
            UiAppendLog(L"Could not auto-locate Metro 2033 (2010) in Steam libraries. You can use Mode A (Redux Self-Repair) or Browse manually.");
        }
    }

    void DlgRepairLegacyMotions::btnRepair_Click(System::Object^, System::EventArgs^) {
        if (mRepairInProgress) return;

        MEXSettings& settings = MEXSettings::Get();
        settings.legacyPatch.metro2033Path = NetToCharStr(this->txtM33Path->Text);
        settings.legacyPatch.onlyDeadzoneAffected = this->chkOnlyDeadzone->Checked;
        settings.Save();

        StartRepairThread();
    }

    void DlgRepairLegacyMotions::StartRepairThread() {
        mRepairInProgress = true;
        mStopRequested = false;
        this->txtLog->Clear();
        this->prbProgress->Minimum = 0;
        this->prbProgress->Maximum = 100;
        this->prbProgress->Value = 0;
        this->lblProgressStatus->Text = L"Starting clean rebuild into local staging folder...";
        UpdateModeControlsState();
        this->btnDeleteCache->Enabled = false;

        mWorkerThread = gcnew Thread(gcnew ThreadStart(this, &DlgRepairLegacyMotions::RepairThreadFunc));
        mWorkerThread->IsBackground = true;
        mWorkerThread->Start();
    }

    void DlgRepairLegacyMotions::RepairThreadFunc() {
        mex::LegacyRepairConfig cfg;
        cfg.mode = this->rbMode2010->Checked
            ? mex::LegacyRepairMode::Metro2033GoldMaster
            : mex::LegacyRepairMode::ReduxSelfRepair;
        cfg.metro2033Path = StringToPath(this->txtM33Path->Text);
        cfg.outputDir = mex::LegacyMotionPatchManager::GetDefaultPatchDir(mex::LegacyMotionPatchManager::GetExecutableDir());
        cfg.onlyDeadzoneAffected = this->chkOnlyDeadzone->Checked;
        cfg.cleanRebuild = true;
        cfg.activateOverlayOnSuccess = this->chkEnableOverlay->Checked;

        volatile bool nativeCancel = false;
        LegacyRepairProgressBridge progBridge;
        progBridge.dlg = this;
        progBridge.cancelOut = &nativeCancel;

        mex::LegacyRepairReport report;
        const bool ok = mex::LegacyMotionPatchManager::RunBatchRepair(cfg, progBridge, &nativeCancel, report);

        std::ostringstream oss;
        oss << std::fixed << std::setprecision(2);
        if (ok) {
            oss << "=== Legacy 2010 Motion Repair Complete ===\r\n"
                << "Mode: " << report.modeName << "  |  Time: " << report.elapsedSeconds << " s\r\n"
                << "Scanned: " << report.totalMotionsScanned
                << "  |  Legacy 30 FPS: " << report.legacy30FpsFound
                << "  |  Native 120 FPS skipped: " << report.native120FpsSkipped << "\r\n"
                << "w~=0 dead-zone detected: " << report.deadzoneAffectedFound
                << "  |  Repaired: " << report.repairedCount
                << " (2010 Gold Master: " << report.repairedFrom2010Count
                << ", Redux Self-Repair: " << report.repairedFromReduxCount << ")\r\n"
                << "Saved local overlay to: " << report.outputDir.u8string() << "\r\n"
                << "Original game VFX files: UNTOUCHED.\r\n";
            if (!report.topImprovements.empty()) {
                oss << "\r\nTop improvements (w-sawtooth d2w Before -> After, round-trip err):\r\n";
                const size_t showN = (std::min)(report.topImprovements.size(), size_t(12));
                for (size_t i = 0; i < showN; ++i) {
                    const auto& it = report.topImprovements[i];
                    oss << "  " << it.vfsPath << " [" << it.source << "]  "
                        << it.maxWobbleBeforeDeg << " deg -> " << it.maxWobbleAfterDeg
                        << " deg (rt=" << it.roundTripMaxErrDeg << " deg)\r\n";
                }
            }
        } else {
            oss << (report.cancelled ? "Repair cancelled by user (previous patch cache untouched)."
                                     : ("Repair failed: " + report.errorMessage));
        }

        if (!this->IsDisposed && this->IsHandleCreated) {
            try {
                this->Invoke(gcnew RepairFinishedUiDelegate(this, &DlgRepairLegacyMotions::UiRepairFinished),
                             ok, report.cancelled, ToNetString(oss.str()));
            } catch (...) {}
        }
    }

    void DlgRepairLegacyMotions::UiAppendLog(String^ text) {
        if (!String::IsNullOrEmpty(text)) {
            this->txtLog->AppendText(text + L"\r\n");
        }
    }

    void DlgRepairLegacyMotions::UiUpdateProgress(int processed, int total, String^ stageText) {
        if (total > 0) {
            this->prbProgress->Maximum = total;
            this->prbProgress->Value = (std::min)(processed, total);
        }
        this->lblProgressStatus->Text = stageText;
    }

    void DlgRepairLegacyMotions::UiRepairFinished(bool ok, bool cancelled, String^ summaryText) {
        mRepairInProgress = false;
        UiAppendLog(summaryText);
        if (ok) {
            this->prbProgress->Value = this->prbProgress->Maximum;
            this->lblProgressStatus->Text = L"Done - local patch overlay is ready.";
            mPatchStateChanged = true;
            if (this->chkEnableOverlay->Checked) {
                MEXSettings::Get().legacyPatch.usePatchedMotions = true;
                MEXSettings::Get().Save();
            }
            PatchOverlayUpdated();
        } else {
            this->lblProgressStatus->Text = cancelled ? L"Cancelled." : L"Failed.";
        }
        RefreshScanAndCacheStatus();
        UpdateModeControlsState();
    }

    void DlgRepairLegacyMotions::btnStop_Click(System::Object^, System::EventArgs^) {
        mStopRequested = true;
        this->lblProgressStatus->Text = L"Stopping...";
        this->btnStop->Enabled = false;
    }

    void DlgRepairLegacyMotions::btnDeleteCache_Click(System::Object^, System::EventArgs^) {
        if (mRepairInProgress) return;
        const fs::path patchDir = mex::LegacyMotionPatchManager::GetDefaultPatchDir(mex::LegacyMotionPatchManager::GetExecutableDir());
        CharString err;
        if (mex::LegacyMotionPatchManager::DeletePatchCache(patchDir, err)) {
            mPatchStateChanged = true;
            UiAppendLog(L"Deleted local patch cache: " + PathToString(patchDir) + L" (MetroEX now reads 100% original game VFX).");
            PatchOverlayUpdated();
        } else {
            UiAppendLog(L"Error deleting cache: " + ToNetString(err));
        }
        RefreshScanAndCacheStatus();
    }

    void DlgRepairLegacyMotions::btnOpenFolder_Click(System::Object^, System::EventArgs^) {
        const fs::path patchDir = mex::LegacyMotionPatchManager::GetDefaultPatchDir(mex::LegacyMotionPatchManager::GetExecutableDir());
        std::error_code ec;
        if (fs::exists(patchDir, ec)) {
            System::Diagnostics::Process::Start(L"explorer.exe", PathToString(patchDir));
        }
    }

    void DlgRepairLegacyMotions::DlgRepairLegacyMotions_FormClosing(System::Object^, System::Windows::Forms::FormClosingEventArgs^) {
        mStopRequested = true;
    }

} // namespace MetroEX
