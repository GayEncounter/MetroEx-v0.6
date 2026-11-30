#pragma once
#include "mycommon.h"
#include "core/ExtractionService.h"
#include <atomic>
#include <functional>
#include <memory>

class MetroModel;
struct EvaluatedPose;

namespace MetroEX {

struct ExportDialogSharedState;

using ExportJobRunnerFn = std::function<mex::ExtractionResult(
    const mex::ExtractionEventFn& progressCb,
    const std::atomic<bool>* cancelFlag)>;

// Native C++ job factories (avoids C++/CLI C3923 lambdas inside managed ref classes)
ExportJobRunnerFn MakeRawFileExportJob(mex::ExtractionOptions opts, fs::path outPath);
ExportJobRunnerFn MakeTextureExportJob(mex::ExtractionOptions opts, fs::path outPath);
ExportJobRunnerFn MakeSurfaceSetExportJob(mex::ExtractionOptions opts, MetroSurfaceDescription surface, fs::path outFolder);
ExportJobRunnerFn MakeModelExportJob(mex::ExtractionOptions opts, std::shared_ptr<EvaluatedPose> bakedPoseCopy, fs::path outPath);
ExportJobRunnerFn MakeViewportSceneExportJob(std::shared_ptr<mex::SceneExportSpec> sceneSpec, mex::ExtractionOptions opts, fs::path outPath);
ExportJobRunnerFn MakeModelTexturesExportJob(const MetroModel* model, mex::ExtractionOptions opts, fs::path outFolder);
ExportJobRunnerFn MakeMotionExportJob(MetroModel* model, size_t motionIdx, fs::path outPath);
ExportJobRunnerFn MakeMotionBatchExportJob(MetroModel* model,
                                           std::shared_ptr<mex::MotionBatchExportSpec> spec,
                                           mex::ExtractionOptions opts,
                                           fs::path outPathOrFolder);
ExportJobRunnerFn MakeSoundExportJob(mex::ExtractionOptions opts, fs::path outPath);
ExportJobRunnerFn MakeLocalizationExportJob(mex::ExtractionOptions opts, fs::path outPath);
ExportJobRunnerFn MakeFolderExportJob(mex::ExtractionOptions opts, fs::path outFolder);
ExportJobRunnerFn MakeFileListExportJob(MyArray<MyHandle> files, mex::ExtractionOptions opts, fs::path outFolder);
ExportJobRunnerFn MakeMcpDemoExportJob(int modeKind); // 0=done, 1=running, 2=error

public enum class ExportTerminalState {
    Pending = 0,
    Running = 1,
    Cancelling = 2,
    Done = 3,
    Error = 4,
    Cancelled = 5
};

ref class TerminalLogPanel;

public ref class DlgExportProgress : public System::Windows::Forms::Form {
public:
    DlgExportProgress(System::String^ operationTitle,
                      System::String^ routeSubtitle,
                      const fs::path& openTargetPath,
                      const fs::path& logsDir,
                      ExportJobRunnerFn jobRunner);

    property bool ExportSucceeded {
        bool get();
    }

    property bool ExportCancelled {
        bool get();
    }

    property int WrittenFileCount {
        int get();
    }

    property int ErrorCount {
        int get();
    }

    property System::String^ SummaryText {
        System::String^ get();
    }

    property System::String^ LogFilePathText {
        System::String^ get();
    }

    property ExportTerminalState TerminalState {
        ExportTerminalState get() { return mState; }
    }

    // Allows automated UI verification to inspect or preview a specific visual state cleanly.
    void ApplyUiScale(float scale);

protected:
    ~DlgExportProgress();
    !DlgExportProgress();

    virtual void OnShown(System::EventArgs^ e) override;
    virtual void OnPaint(System::Windows::Forms::PaintEventArgs^ e) override;
    virtual void OnResize(System::EventArgs^ e) override;
    virtual void OnFormClosing(System::Windows::Forms::FormClosingEventArgs^ e) override;
    virtual void OnKeyDown(System::Windows::Forms::KeyEventArgs^ e) override;

private:
    void InitializeUi();
    void LayoutControls();
    void StartWorker();
    void WorkerThreadEntry();
    void OnUiTick(System::Object^ sender, System::EventArgs^ e);
    void DrainPendingLogs();
    void FinalizeUiFromResult();
    void AppendLogLine(System::String^ tag, System::String^ message, System::Drawing::Color tagColor, System::Drawing::Color msgColor);
    void UpdateFooterButtons();
    void RequestCancel();

    void DrawTerminalBackdrop(System::Drawing::Graphics^ g, int formW, int formH);
    void PaintBackdropForChild(System::Drawing::Graphics^ g, System::Drawing::Rectangle childBounds);
    void DrawTerminalSurface(System::Drawing::Graphics^ g);
    void DrawSaveStatusIcon(System::Drawing::Graphics^ g, System::Drawing::Rectangle rc, System::Drawing::Color tint, float alpha01, float angleDeg);
    void DrawCornerBrackets(System::Drawing::Graphics^ g, System::Drawing::Rectangle rc, System::Drawing::Color col, int len);

    void btnCancel_Click(System::Object^ sender, System::EventArgs^ e);
    void btnOk_Click(System::Object^ sender, System::EventArgs^ e);
    void btnOpenFolder_Click(System::Object^ sender, System::EventArgs^ e);
    void btnOpenLog_Click(System::Object^ sender, System::EventArgs^ e);
    void btnCopyError_Click(System::Object^ sender, System::EventArgs^ e);
    void lblRoutePath_Click(System::Object^ sender, System::EventArgs^ e);
    void lblRoutePath_MouseEnter(System::Object^ sender, System::EventArgs^ e);
    void lblRoutePath_MouseLeave(System::Object^ sender, System::EventArgs^ e);
    void pnlCopyPopup_Paint(System::Object^ sender, System::Windows::Forms::PaintEventArgs^ e);
    void OnPopupTimerTick(System::Object^ sender, System::EventArgs^ e);

    System::String^ GetCopyableTargetPath();
    void ShowCopiedPopup(System::String^ text);
    int S(int px);

private:
    ExportDialogSharedState* mShared;
    ExportTerminalState      mState;
    float                    mUiScale;

    System::String^          mOperationTitle;
    System::String^          mRouteSubtitle;
    System::String^          mCurrentItemText;
    System::String^          mCounterText;
    System::String^          mSummaryText;
    System::String^          mOpenTargetPath;
    System::String^          mLogFilePath;
    System::String^          mPopupText;
    bool                     mRouteHovered;

    float                    mDisplayPct;
    float                    mTargetPct;
    int                      mActiveStage;
    bool                     mWorkerStarted;
    bool                     mFinalized;
    bool                     mSucceeded;
    bool                     mCancelled;
    int                      mWrittenCount;
    int                      mErrorCount;
    int                      mWarningCount;
    int                      mSkippedCount;

    System::Diagnostics::Stopwatch^ mStopwatch;
    System::Windows::Forms::Timer^  mUiTimer;
    System::Windows::Forms::Timer^  mPopupTimer;
    System::Threading::Thread^      mWorkerThread;

    System::Windows::Forms::ToolTip^     mToolTip;
    System::Windows::Forms::Label^       lblExportRoutePath;
    System::Windows::Forms::Panel^       pnlCopyPopup;
    TerminalLogPanel^                    rtbExportLog;
    System::Windows::Forms::Button^      btnExportCancel;
    System::Windows::Forms::Button^      btnExportOk;
    System::Windows::Forms::Button^      btnExportOpenFolder;
    System::Windows::Forms::Button^      btnExportOpenLog;
    System::Windows::Forms::Button^      btnExportCopyError;

    // Layout rects shared between LayoutControls() and OnPaint()
    System::Drawing::Rectangle mHeaderRect;
    System::Drawing::Rectangle mSaveIconRect;
    System::Drawing::Rectangle mStepperRect;
    System::Drawing::Rectangle mCardRect;
    System::Drawing::Rectangle mLogFrameRect;
    System::Drawing::Rectangle mFooterRect;

    // Cached GDI fonts recreated on UiScale change
    System::Drawing::Font^ mFontDispLg;
    System::Drawing::Font^ mFontDispMd;
    System::Drawing::Font^ mFontDispSm;
    System::Drawing::Font^ mFontUiBold;
    System::Drawing::Font^ mFontUiSm;
    System::Drawing::Font^ mFontMono;
    System::Drawing::Font^ mFontMonoHover;
    System::Drawing::Font^ mFontBtn;
};

} // namespace MetroEX
