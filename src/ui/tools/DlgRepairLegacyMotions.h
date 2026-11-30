#pragma once

namespace MetroEX {

    using namespace System;
    using namespace System::ComponentModel;
    using namespace System::Collections;
    using namespace System::Windows::Forms;
    using namespace System::Drawing;
    using namespace System::Threading;

    public ref class DlgRepairLegacyMotions : public System::Windows::Forms::Form {
    public:
        DlgRepairLegacyMotions();

        property bool PatchStateChanged {
            bool get() { return mPatchStateChanged; }
        }

        event System::Action^ PatchOverlayUpdated;

    protected:
        ~DlgRepairLegacyMotions();

    private:
        void InitializeComponent();
        void RefreshScanAndCacheStatus();
        void ValidateMetro2033PathUi();
        void UpdateModeControlsState();
        void StartRepairThread();
        void RepairThreadFunc();

        void rbMode_CheckedChanged(System::Object^ sender, System::EventArgs^ e);
        void txtM33Path_TextChanged(System::Object^ sender, System::EventArgs^ e);
        void btnBrowseM33_Click(System::Object^ sender, System::EventArgs^ e);
        void btnAutoFindSteam_Click(System::Object^ sender, System::EventArgs^ e);
        void btnRepair_Click(System::Object^ sender, System::EventArgs^ e);
        void btnStop_Click(System::Object^ sender, System::EventArgs^ e);
        void btnDeleteCache_Click(System::Object^ sender, System::EventArgs^ e);
        void btnOpenFolder_Click(System::Object^ sender, System::EventArgs^ e);
        void DlgRepairLegacyMotions_FormClosing(System::Object^ sender, System::Windows::Forms::FormClosingEventArgs^ e);

    public:
        void UiAppendLog(String^ text);
        void UiUpdateProgress(int processed, int total, String^ stageText);
        void UiRepairFinished(bool ok, bool cancelled, String^ summaryText);
        bool IsStopRequested() { return mStopRequested; }

    private:
        volatile bool       mRepairInProgress;
        volatile bool       mStopRequested;
        bool                mPatchStateChanged;
        Thread^             mWorkerThread;

        Label^              lblNotice;
        Label^              lblScanSummary;
        Label^              lblCachePath;
        RadioButton^        rbModeRedux;
        Label^              lblModeReduxDesc;
        RadioButton^        rbMode2010;
        Label^              lblMode2010Desc;
        Label^              lblM33Caption;
        TextBox^            txtM33Path;
        Button^             btnBrowseM33;
        Button^             btnAutoFindSteam;
        Label^              lblM33Status;
        CheckBox^           chkOnlyDeadzone;
        CheckBox^           chkEnableOverlay;
        MetroEXControls::DarkProgressBar^ prbProgress;
        Label^              lblProgressStatus;
        Button^             btnRepair;
        Button^             btnStop;
        Button^             btnDeleteCache;
        Button^             btnOpenFolder;
        TextBox^            txtLog;
        ToolTip^            mToolTip;
    };

} // namespace MetroEX
