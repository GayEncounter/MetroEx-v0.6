#include "mycommon.h"
#include "mex_settings.h"
#include "core/TelemetryLog.h"
#include "core/AppSession.h"
#include "core/FbxWorkerPool.h"
#include "core/LegacyMotionRepair.h"
#include "mcp/McpHostBridge.h"

#include "ui/MainForm.h"
#include <VersionHelpers.h>

#include "ui/UIHelpers.h"

#ifdef ExtractAssociatedIcon
#undef ExtractAssociatedIcon
#endif

using namespace System;
using namespace System::Drawing;
using namespace System::Windows::Forms;

ref class WheelFilter : public System::Windows::Forms::IMessageFilter {
public:
    virtual bool PreFilterMessage(System::Windows::Forms::Message% m) {
        if (m.Msg == WM_MOUSEWHEEL) {
            POINT pos { m.LParam.ToInt32() & 0xffff, m.LParam.ToInt32() >> 16 };
            HWND hWnd = ::WindowFromPoint(pos);
            if (hWnd && hWnd != m.HWnd.ToPointer()) {
                ::SendMessage(hWnd, m.Msg, rcast<WPARAM>(m.WParam.ToPointer()), rcast<LPARAM>(m.LParam.ToPointer()));
                return true;
            }
        }
        return false;
    }
};

[STAThreadAttribute]
void Main(array<String^>^ args) {
    bool mcpStdioMode = false;
    bool exportWorkerCliMode = false;
    String^ exportWorkerJobPath = nullptr;
    bool repairLegacyCliMode = false;
    bool repairClearPatchesOnly = false;
    bool repairAllLegacy = false;
    bool repairCleanRebuild = true;
    String^ repairReduxPath = nullptr;
    String^ repairM33Path = nullptr;
    String^ repairOutDir = nullptr;
    String^ repairScope = nullptr;
    String^ repairFilter = nullptr;
    bool hasMcpOverride = false;
    bool mcpEnabledOverride = true;
    int mcpPortOverride = 0;
    String^ openGamePath = nullptr;
    String^ openVfxPath = nullptr;

    if (args != nullptr) {
        for (int i = 0; i < args->Length; ++i) {
            String^ a = args[i];
            if (a == L"--mcp-stdio") {
                mcpStdioMode = true;
            } else if (a == L"--export-worker") {
                exportWorkerCliMode = true;
            } else if (a == L"--job" && (i + 1) < args->Length) {
                exportWorkerJobPath = args[++i];
            } else if (a == L"--repair-legacy-motions") {
                repairLegacyCliMode = true;
            } else if (a == L"--clear-patches") {
                repairLegacyCliMode = true;
                repairClearPatchesOnly = true;
            } else if (a == L"--redux" && (i + 1) < args->Length) {
                repairReduxPath = args[++i];
            } else if (a == L"--m33-2010" && (i + 1) < args->Length) {
                repairM33Path = args[++i];
            } else if (a == L"--out" && (i + 1) < args->Length) {
                repairOutDir = args[++i];
            } else if (a == L"--scope" && (i + 1) < args->Length) {
                repairScope = args[++i];
            } else if (a == L"--filter" && (i + 1) < args->Length) {
                repairFilter = args[++i];
            } else if (a == L"--all-legacy") {
                repairAllLegacy = true;
            } else if (a == L"--clean") {
                repairCleanRebuild = true;
            } else if (a == L"--no-clean") {
                repairCleanRebuild = false;
            } else if (a == L"--mcp") {
                hasMcpOverride = true;
                mcpEnabledOverride = true;
            } else if (a == L"--no-mcp") {
                hasMcpOverride = true;
                mcpEnabledOverride = false;
            } else if (a == L"--mcp-port" && (i + 1) < args->Length) {
                int p = 0;
                if (Int32::TryParse(args[++i], p) && p >= 1024 && p <= 65535) {
                    mcpPortOverride = p;
                }
            } else if (a == L"--open-game" && (i + 1) < args->Length) {
                openGamePath = args[++i];
            } else if (a == L"--open-vfx" && (i + 1) < args->Length) {
                openVfxPath = args[++i];
            }
        }
    }

    fs::path folder = MetroEX::StringToPath(Application::StartupPath);
    fs::path defaultPatchDir = mex::LegacyMotionPatchManager::GetDefaultPatchDir(folder);

    if (exportWorkerCliMode) {
        mex::TelemetryLog::Get().SetStdioMode(true);
        if (String::IsNullOrEmpty(exportWorkerJobPath)) {
            Environment::ExitCode = 2;
            return;
        }
        Environment::ExitCode = mex::RunFbxExportWorkerCli(MetroEX::StringToPath(exportWorkerJobPath));
        return;
    }

    if (repairLegacyCliMode) {
        mex::TelemetryLog::Get().SetStdioMode(true);
        MEXSettings::Get().SetFolder(folder);
        if (!MEXSettings::Get().Load()) {
            MEXSettings::Get().InitDefaults();
        }

        const fs::path targetDir = String::IsNullOrEmpty(repairOutDir) ? defaultPatchDir : MetroEX::StringToPath(repairOutDir);

        if (repairClearPatchesOnly) {
            CharString delErr;
            const bool ok = mex::LegacyMotionPatchManager::DeletePatchCache(targetDir, delErr);
            CharString json = CharString("{\"ok\": ") + (ok ? "true" : "false") +
                ", \"action\": \"clear_patches\", \"outputDir\": \"" + targetDir.u8string() + "\"" +
                (delErr.empty() ? "" : (", \"error\": \"" + delErr + "\"")) + "}";
            Console::WriteLine(MetroEX::ToNetString(json));
            Environment::ExitCode = ok ? 0 : 1;
            return;
        }

        String^ reduxDirToOpen = !String::IsNullOrEmpty(repairReduxPath) ? repairReduxPath : openGamePath;
        if (String::IsNullOrEmpty(reduxDirToOpen)) {
            Console::WriteLine(L"{\"success\": false, \"error\": \"Missing --redux <Metro 2033 Redux folder> argument\"}");
            Environment::ExitCode = 1;
            return;
        }

        if (!mex::AppSession::Get().OpenGameFolder(MetroEX::StringToPath(reduxDirToOpen))) {
            Console::WriteLine(L"{\"success\": false, \"error\": \"Failed to open Metro 2033 Redux game folder\"}");
            Environment::ExitCode = 1;
            return;
        }

        mex::LegacyRepairConfig cfg;
        cfg.outputDir = targetDir;
        cfg.cleanRebuild = repairCleanRebuild;
        cfg.onlyDeadzoneAffected = !repairAllLegacy;
        cfg.activateOverlayOnSuccess = false;
        if (!String::IsNullOrEmpty(repairScope)) {
            cfg.scopeFolder = MetroEX::NetToCharStr(repairScope);
        }
        if (!String::IsNullOrEmpty(repairFilter)) {
            cfg.nameFilter = MetroEX::NetToCharStr(repairFilter);
        }
        if (!String::IsNullOrEmpty(repairM33Path)) {
            cfg.mode = mex::LegacyRepairMode::Metro2033GoldMaster;
            cfg.metro2033Path = MetroEX::StringToPath(repairM33Path);
        } else {
            cfg.mode = mex::LegacyRepairMode::ReduxSelfRepair;
        }

        mex::LegacyRepairReport report;
        const bool ok = mex::LegacyMotionPatchManager::RunBatchRepair(cfg, nullptr, nullptr, report);
        Console::WriteLine(MetroEX::ToNetString(mex::LegacyMotionPatchManager::ReportToJson(report)));
        mex::AppSession::Get().Close();
        Environment::ExitCode = ok ? 0 : 1;
        return;
    }

    if (mcpStdioMode) {
        mex::TelemetryLog::Get().SetStdioMode(true);
        mex::TelemetryLog::Get().LogSystemEnvironment(folder);
        MEXSettings::Get().SetFolder(folder);
        if (!MEXSettings::Get().Load()) {
            MEXSettings::Get().InitDefaults();
        }
        mex::LegacyMotionPatchManager::ActivateExistingPatchOverlay(defaultPatchDir, MEXSettings::Get().legacyPatch.usePatchedMotions);
        if (!String::IsNullOrEmpty(openGamePath)) {
            mex::AppSession::Get().OpenGameFolder(MetroEX::StringToPath(openGamePath));
        } else if (!String::IsNullOrEmpty(openVfxPath)) {
            mex::AppSession::Get().OpenSingleVFX(MetroEX::StringToPath(openVfxPath));
        }

        MetroEX::McpHostBridge^ bridge = gcnew MetroEX::McpHostBridge(nullptr);
        MetroEXMcp::McpStdioServer^ stdioServer = gcnew MetroEXMcp::McpStdioServer(bridge);
        stdioServer->Run();

        mex::AppSession::Get().Close();
        return;
    }

    Application::EnableVisualStyles();
    Application::SetCompatibleTextRenderingDefault(false);

    LogOpen(folder);
    mex::TelemetryLog::Get().LogSystemEnvironment(folder);

    MEXSettings::Get().SetFolder(folder);
    if (!MEXSettings::Get().Load()) {
        LogPrint(LogLevel::Error, "Failed to load settings, initializing to defauls");
        MEXSettings::Get().InitDefaults();
    }
    mex::LegacyMotionPatchManager::ActivateExistingPatchOverlay(defaultPatchDir, MEXSettings::Get().legacyPatch.usePatchedMotions);

    Icon^ appIcon = Icon::ExtractAssociatedIcon(System::Reflection::Assembly::GetExecutingAssembly()->Location);

    MetroEX::MainForm form;
    form.Icon = appIcon;
    form.SetStartupOptions(hasMcpOverride, mcpEnabledOverride, mcpPortOverride, openGamePath, openVfxPath);

    if (IsWindows7OrGreater() && !IsWindows8OrGreater()) {
        LogPrint(LogLevel::Info, "Windows 7 detected, adding custom mousewheel filter...");
        Application::AddMessageFilter(gcnew WheelFilter());
    }

    Application::Run(%form);

    mex::AppSession::Get().Close();
    MEXSettings::Get().Save();
    LogClose();
}
