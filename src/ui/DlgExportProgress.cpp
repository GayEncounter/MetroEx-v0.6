#include "DlgExportProgress.h"
#include "UIHelpers.h"
#include "mex_settings.h"
#include "core/TelemetryLog.h"
#include "metro/MetroPoseEvaluator.h"

#include <Windows.h>
#include <algorithm>
#include <cmath>
#include <mutex>

namespace MetroEX {

using namespace System;
using namespace System::Drawing;
using namespace System::Drawing::Drawing2D;
using namespace System::Drawing::Imaging;
using namespace System::Windows::Forms;
using namespace System::Threading;
using namespace System::Diagnostics;

struct ExportLogEntry {
    CharString tag;
    CharString message;
    LogLevel   level = LogLevel::Info;
};

struct ExportDialogSharedState {
    std::mutex               mtx;
    std::atomic<bool>        cancelRequested{ false };
    std::atomic<bool>        workerFinished{ false };

    size_t                   current = 0;
    size_t                   total = 1;
    float                    progressOverridePct = -1.0f;
    mex::ExtractionStage     stage = mex::ExtractionStage::Preparing;
    CharString               currentItemLabel;
    MyArray<ExportLogEntry>  pendingLogs;

    mex::ExtractionResult    result;
    ExportJobRunnerFn        jobRunner;
    fs::path                 logsDir;
    fs::path                 openTargetPath;
    CharString               reportTitle;
};

// ============================================================================
// Native C++ job factories & worker runner (safe outside managed ref classes)
// ============================================================================
ExportJobRunnerFn MakeRawFileExportJob(mex::ExtractionOptions opts, fs::path outPath) {
    return [opts, outPath](const mex::ExtractionEventFn& cb, const std::atomic<bool>* cancel) mutable {
        opts.progressEventCb = cb;
        opts.cancelFlag = cancel;
        return mex::ExtractionService::ExtractRawFile(opts, outPath);
    };
}

ExportJobRunnerFn MakeTextureExportJob(mex::ExtractionOptions opts, fs::path outPath) {
    return [opts, outPath](const mex::ExtractionEventFn& cb, const std::atomic<bool>* cancel) mutable {
        opts.progressEventCb = cb;
        opts.cancelFlag = cancel;
        return mex::ExtractionService::ExtractTexture(opts, outPath);
    };
}

ExportJobRunnerFn MakeSurfaceSetExportJob(mex::ExtractionOptions opts, MetroSurfaceDescription surface, fs::path outFolder) {
    return [opts, surface, outFolder](const mex::ExtractionEventFn& cb, const std::atomic<bool>* cancel) mutable {
        opts.progressEventCb = cb;
        opts.cancelFlag = cancel;
        return mex::ExtractionService::ExtractSurfaceSet(opts, surface, outFolder);
    };
}

ExportJobRunnerFn MakeModelExportJob(mex::ExtractionOptions opts, std::shared_ptr<EvaluatedPose> bakedPoseCopy, fs::path outPath) {
    return [opts, bakedPoseCopy, outPath](const mex::ExtractionEventFn& cb, const std::atomic<bool>* cancel) mutable {
        opts.progressEventCb = cb;
        opts.cancelFlag = cancel;
        if (bakedPoseCopy) {
            opts.mdlBakedPose = bakedPoseCopy.get();
        }
        return mex::ExtractionService::ExtractModel(opts, outPath);
    };
}

ExportJobRunnerFn MakeViewportSceneExportJob(std::shared_ptr<mex::SceneExportSpec> sceneSpec, mex::ExtractionOptions opts, fs::path outPath) {
    return [sceneSpec, opts, outPath](const mex::ExtractionEventFn& cb, const std::atomic<bool>* cancel) mutable {
        opts.progressEventCb = cb;
        opts.cancelFlag = cancel;
        if (!sceneSpec) {
            mex::ExtractionResult err;
            err.ok = false;
            err.error = "Empty viewport scene specification";
            return err;
        }
        return mex::ExtractionService::ExtractViewportScene(*sceneSpec, opts, outPath);
    };
}

ExportJobRunnerFn MakeModelTexturesExportJob(const MetroModel* model, mex::ExtractionOptions opts, fs::path outFolder) {
    return [model, opts, outFolder](const mex::ExtractionEventFn& cb, const std::atomic<bool>* cancel) mutable {
        opts.progressEventCb = cb;
        opts.cancelFlag = cancel;
        return mex::ExtractionService::ExtractModelTextures(model, opts, outFolder);
    };
}

ExportJobRunnerFn MakeMotionExportJob(MetroModel* model, size_t motionIdx, fs::path outPath) {
    return [model, motionIdx, outPath](const mex::ExtractionEventFn& cb, const std::atomic<bool>* cancel) {
        return mex::ExtractionService::ExtractMotion(model, motionIdx, outPath, nullptr, cb, cancel);
    };
}

ExportJobRunnerFn MakeMotionBatchExportJob(MetroModel* model,
                                           std::shared_ptr<mex::MotionBatchExportSpec> spec,
                                           mex::ExtractionOptions opts,
                                           fs::path outPathOrFolder) {
    return [model, spec, opts, outPathOrFolder](const mex::ExtractionEventFn& cb, const std::atomic<bool>* cancel) mutable {
        opts.progressEventCb = cb;
        opts.cancelFlag = cancel;
        if (!spec) {
            mex::ExtractionResult err;
            err.ok = false;
            err.error = "Empty animation export specification";
            return err;
        }
        return mex::ExtractionService::ExtractMotionsBatch(model, *spec, opts, outPathOrFolder);
    };
}

ExportJobRunnerFn MakeSoundExportJob(mex::ExtractionOptions opts, fs::path outPath) {
    return [opts, outPath](const mex::ExtractionEventFn& cb, const std::atomic<bool>* cancel) mutable {
        opts.progressEventCb = cb;
        opts.cancelFlag = cancel;
        return mex::ExtractionService::ExtractSound(opts, outPath);
    };
}

ExportJobRunnerFn MakeLocalizationExportJob(mex::ExtractionOptions opts, fs::path outPath) {
    return [opts, outPath](const mex::ExtractionEventFn& cb, const std::atomic<bool>* cancel) mutable {
        opts.progressEventCb = cb;
        opts.cancelFlag = cancel;
        return mex::ExtractionService::ExtractLocalization(opts, outPath);
    };
}

ExportJobRunnerFn MakeFolderExportJob(mex::ExtractionOptions opts, fs::path outFolder) {
    return [opts, outFolder](const mex::ExtractionEventFn& cb, const std::atomic<bool>* cancel) mutable {
        opts.progressEventCb = cb;
        opts.cancelFlag = cancel;
        return mex::ExtractionService::ExtractFolder(opts, outFolder, nullptr);
    };
}

ExportJobRunnerFn MakeFileListExportJob(MyArray<MyHandle> files, mex::ExtractionOptions opts, fs::path outFolder) {
    return [files, opts, outFolder](const mex::ExtractionEventFn& cb, const std::atomic<bool>* cancel) mutable {
        opts.progressEventCb = cb;
        opts.cancelFlag = cancel;
        return mex::ExtractionService::ExtractFileList(files, opts, outFolder, nullptr);
    };
}

ExportJobRunnerFn MakeMcpDemoExportJob(int modeKind) {
    if (modeKind == 2) {
        // Error mode
        return [](const mex::ExtractionEventFn& cb, const std::atomic<bool>*) {
            mex::ExtractionProgressEvent ev;
            ev.current = 1; ev.total = 4; ev.stage = mex::ExtractionStage::Preparing;
            ev.itemLabel = "Scanning heavy_nazzi..."; ev.logTag = "OK"; ev.logMessage = "Folder 'heavy_nazzi': 4 item(s)";
            if (cb) cb(ev);
            ev.current = 2; ev.stage = mex::ExtractionStage::Geometry;
            ev.itemLabel = "chr_heavy_nazzi.fbx"; ev.logTag = "OK"; ev.logMessage = "chr_heavy_nazzi.fbx (113 bones)";
            if (cb) cb(ev);
            ev.current = 2; ev.stage = mex::ExtractionStage::Textures;
            ev.itemLabel = "act34_heavy_head.png"; ev.logTag = "ERR";
            ev.logMessage = "Failed to write file: Z:\\InvalidReadOnly\\heavy_nazzi\\act34_heavy_head.png (Access denied)";
            ev.logLevel = LogLevel::Error;
            if (cb) cb(ev);
            mex::ExtractionResult r;
            r.ok = false;
            r.error = "Completed with 1 error(s). First: Access denied writing act34_heavy_head.png";
            r.errors.push_back("Z:\\InvalidReadOnly\\heavy_nazzi\\act34_heavy_head.png: Access denied");
            return r;
        };
    }
    if (modeKind == 1) {
        // Running mode (stays active ~4.5s so live blink, 60% transparent live console & Cancel can be tested)
        return [](const mex::ExtractionEventFn& cb, const std::atomic<bool>* cancel) {
            mex::ExtractionProgressEvent ev;
            ev.current = 0; ev.total = 20; ev.stage = mex::ExtractionStage::Preparing;
            ev.itemLabel = "Подготовка heavy_nazzi..."; ev.logTag = "CFG";
            ev.logMessage = "FBX (1:1 м) · Аним: ВКЛ (SkeletonProfile / SeparateFiles) · Текстуры: PNG (Normal+PBR R+S+H, SurfaceSet)";
            if (cb) cb(ev);
            ev.current = 0; ev.stage = mex::ExtractionStage::Preparing;
            ev.itemLabel = "Сканирование heavy_nazzi..."; ev.logTag = "OK"; ev.logMessage = "Folder 'heavy_nazzi': 20 item(s)";
            if (cb) cb(ev);
            ev.current = 4; ev.stage = mex::ExtractionStage::Geometry;
            ev.itemLabel = "chr_heavy_nazzi.model · Аним 1/4: free_idle_0"; ev.logTag = "MDL";
            ev.logMessage = "chr_heavy_nazzi.model (6 меш., 113 кост., скелет human, аним: 4/4045 [отдельно], текс: 8)";
            if (cb) cb(ev);
            ev.current = 6; ev.stage = mex::ExtractionStage::Geometry;
            ev.itemLabel = "chr_heavy_nazzi.fbx"; ev.logTag = "OK"; ev.logMessage = "chr_heavy_nazzi.fbx (6 meshes, 113 bones)";
            if (cb) cb(ev);
            ev.current = 9; ev.stage = mex::ExtractionStage::Geometry;
            ev.itemLabel = "chr_heavy_nazzi.model · Аним 4/4: free_walk_slow_fwd_0.fbx"; ev.logTag = "ANIM";
            ev.logMessage = "[4/4] free_walk_slow_fwd_0.fbx";
            if (cb) cb(ev);
            ev.current = 13; ev.stage = mex::ExtractionStage::Textures;
            ev.itemLabel = "chr_heavy_nazzi_att.model · Текстура 3/8: act34_heavy_head";
            ev.logTag = "PBR"; ev.logMessage = "act34_heavy_head -> diffuse, normal, roughness, specular, height (5)";
            if (cb) cb(ev);
            for (int k = 0; k < 45; ++k) {
                if (cancel && cancel->load(std::memory_order_relaxed)) {
                    mex::ExtractionResult cr;
                    cr.cancelled = true;
                    cr.error = "Export cancelled by user";
                    return cr;
                }
                ::Sleep(100);
            }
            mex::ExtractionResult r;
            r.ok = true;
            r.filesProcessed = 20;
            r.writtenFiles.resize(20);
            return r;
        };
    }
    // Done mode
    return [](const mex::ExtractionEventFn& cb, const std::atomic<bool>*) {
        mex::ExtractionProgressEvent ev;
        ev.current = 1; ev.total = 3; ev.stage = mex::ExtractionStage::Geometry;
        ev.itemLabel = "chr_heavy_nazzi.fbx"; ev.logTag = "OK"; ev.logMessage = "chr_heavy_nazzi.fbx (113 bones)";
        if (cb) cb(ev);
        ev.current = 2; ev.stage = mex::ExtractionStage::Textures;
        ev.itemLabel = "act34_heavy_head_bump"; ev.logTag = "PBR"; ev.logMessage = "28 PBR texture maps deduplicated";
        if (cb) cb(ev);
        ev.current = 3; ev.stage = mex::ExtractionStage::Finalizing;
        ev.itemLabel = "act_eyeball_cornea.png"; ev.logTag = "OK"; ev.logMessage = "Generated cornea helper (RGBA)";
        if (cb) cb(ev);
        mex::ExtractionResult r;
        r.ok = true;
        r.filesProcessed = 32;
        r.writtenFiles.resize(32);
        return r;
    };
}

static void RunExportJobNative(ExportDialogSharedState* st) {
    if (!st) return;

    mex::TelemetryLog::Get().Push(LogLevel::Info, "Export",
        "Terminal job started: " + st->reportTitle +
        (st->openTargetPath.empty() ? CharString() : (" -> " + st->openTargetPath.u8string())));

    mex::ExtractionResult res;
    try {
        mex::ExtractionEventFn cb = [st](const mex::ExtractionProgressEvent& ev) -> bool {
            std::lock_guard<std::mutex> lock(st->mtx);
            if (ev.total > 0) {
                st->current = ev.current;
                st->total = ev.total;
                st->progressOverridePct = ev.progressOverridePct;
            } else if (ev.progressOverridePct >= 0.0f) {
                st->progressOverridePct = ev.progressOverridePct;
            }
            st->stage = ev.stage;
            if (!ev.itemLabel.empty()) {
                st->currentItemLabel = ev.itemLabel;
            }
            if (!ev.logMessage.empty()) {
                ExportLogEntry entry;
                entry.tag = ev.logTag.empty()
                    ? (ev.logLevel == LogLevel::Error ? "ERR" : (ev.logLevel == LogLevel::Warning ? "WARN" : "OK"))
                    : ev.logTag;
                entry.message = ev.logMessage;
                entry.level = ev.logLevel;
                st->pendingLogs.push_back(std::move(entry));
            }
            return !st->cancelRequested.load(std::memory_order_relaxed);
        };

        if (st->jobRunner) {
            res = st->jobRunner(cb, &st->cancelRequested);
        } else {
            res.ok = false;
            res.error = "No export job configured";
            res.errors.push_back(res.error);
        }
    } catch (const std::exception& ex) {
        res.ok = false;
        res.error = CharString("Unexpected exception during export: ") + ex.what();
        res.errors.push_back(res.error);
    } catch (...) {
        res.ok = false;
        res.error = "Unknown native exception during export";
        res.errors.push_back(res.error);
    }

    CharString summaryLine;
    MyArray<CharString> details;
    if (res.cancelled) {
        summaryLine = "Cancelled by user (" + std::to_string(res.writtenFiles.size()) + " file(s) written before stop)";
    } else if (res.ok) {
        summaryLine = "OK — " + std::to_string(res.writtenFiles.size()) + " file(s) written";
        if (res.skippedCount > 0) {
            summaryLine += ", " + std::to_string(res.skippedCount) + " skipped";
        }
        if (!res.warnings.empty()) {
            summaryLine += ", " + std::to_string(res.warnings.size()) + " warning(s)";
        }
    } else {
        summaryLine = res.error.empty() ? "Export failed" : res.error;
    }

    if (!res.errors.empty()) {
        details.push_back("--- ERRORS (" + std::to_string(res.errors.size()) + ") ---");
        for (const CharString& errItem : res.errors) {
            details.push_back("ERROR: " + errItem);
        }
    } else if (!res.ok && !res.cancelled && !res.error.empty()) {
        details.push_back("ERROR: " + res.error);
    }
    if (!res.warnings.empty()) {
        details.push_back("--- WARNINGS (" + std::to_string(res.warnings.size()) + ") ---");
        for (const CharString& warnItem : res.warnings) {
            details.push_back("WARN: " + warnItem);
        }
    }
    if (!res.skippedItems.empty()) {
        details.push_back("--- SKIPPED (" + std::to_string(res.skippedItems.size()) + ") ---");
        for (const CharString& skipItem : res.skippedItems) {
            details.push_back("SKIP: " + skipItem);
        }
    }
    if (!details.empty() && !st->openTargetPath.empty()) {
        details.push_back("Destination: " + st->openTargetPath.u8string());
    }

    const bool isErr = (!res.ok && !res.cancelled);
    res.logFilePath = mex::TelemetryLog::Get().PersistExportReport(
        st->logsDir, isErr, st->reportTitle, summaryLine, details);

    {
        std::lock_guard<std::mutex> lock(st->mtx);
        st->result = std::move(res);
        if (st->result.ok) {
            st->current = st->total;
            st->stage = mex::ExtractionStage::Finalizing;
        }
        if (!st->result.logFilePath.empty()) {
            ExportLogEntry logEntry;
            logEntry.tag = "LOG";
            logEntry.message = st->result.logFilePath.u8string();
            logEntry.level = isErr ? LogLevel::Warning : LogLevel::Info;
            st->pendingLogs.push_back(std::move(logEntry));
        }
    }
    st->workerFinished.store(true, std::memory_order_release);
}

static String^ TUi(String^ en, String^ ru) {
    return MetroEXControls::UiStrings::T(en, ru);
}

static Font^ CreateScaledFont(String^ primaryFamily, String^ fallbackFamily, float pt, FontStyle style) {
    try {
        Font^ f = gcnew Font(primaryFamily, pt, style, GraphicsUnit::Point);
        if (f->Name->Equals(primaryFamily, StringComparison::OrdinalIgnoreCase)) {
            return f;
        }
        delete f;
    } catch (...) {
    }
    return gcnew Font(fallbackFamily, pt, style, GraphicsUnit::Point);
}

static void StyleTerminalButton(Button^ btn, Font^ font, bool accent, bool danger) {
    btn->FlatStyle = FlatStyle::Flat;
    btn->Font = font;
    btn->Cursor = Cursors::Hand;
    btn->UseVisualStyleBackColor = false;
    btn->TabStop = true;
    btn->Padding = System::Windows::Forms::Padding(0);
    btn->TextAlign = ContentAlignment::MiddleCenter;

    if (accent) {
        btn->BackColor = MetroEXControls::MetroTheme::AccentPrimary;
        btn->ForeColor = Color::FromArgb(18, 16, 14);
        btn->FlatAppearance->BorderColor = MetroEXControls::MetroTheme::AccentHover;
        btn->FlatAppearance->BorderSize = 1;
        btn->FlatAppearance->MouseOverBackColor = MetroEXControls::MetroTheme::AccentHover;
        btn->FlatAppearance->MouseDownBackColor = MetroEXControls::MetroTheme::AccentPressed;
    } else if (danger) {
        btn->BackColor = Color::FromArgb(56, 26, 24);
        btn->ForeColor = Color::FromArgb(245, 210, 205);
        btn->FlatAppearance->BorderColor = MetroEXControls::MetroTheme::StatusErr;
        btn->FlatAppearance->BorderSize = 1;
        btn->FlatAppearance->MouseOverBackColor = Color::FromArgb(78, 32, 29);
        btn->FlatAppearance->MouseDownBackColor = Color::FromArgb(46, 20, 18);
    } else {
        btn->BackColor = MetroEXControls::MetroTheme::SurfaceElevated;
        btn->ForeColor = MetroEXControls::MetroTheme::TextPrimary;
        btn->FlatAppearance->BorderColor = MetroEXControls::MetroTheme::BorderStrong;
        btn->FlatAppearance->BorderSize = 1;
        btn->FlatAppearance->MouseOverBackColor = MetroEXControls::MetroTheme::SurfaceHover;
        btn->FlatAppearance->MouseDownBackColor = MetroEXControls::MetroTheme::SurfaceSelected;
    }
}

static int MeasureTerminalButtonWidth(Button^ btn, int minWidth, int padX) {
    if (!btn) return minWidth;
    System::Drawing::Size sz = TextRenderer::MeasureText(
        btn->Text,
        btn->Font,
        System::Drawing::Size(1000, 100),
        TextFormatFlags::SingleLine | TextFormatFlags::NoPadding);
    return (std::max)(minWidth, sz.Width + padX * 2);
}

// Evaluates Metro 2033 Redux authentic slow_blinking_alpha keyframe curve (color_anim_lib.lua:80183):
// period = 2000 ms; keys: (0ms -> 1.0), (1000ms -> 0.282353), (1866ms -> 1.0), (2000ms -> 1.0)
static float EvalMetroSaveBlinkAlpha(double elapsedMs) {
    const double t = std::fmod((std::max)(0.0, elapsedMs), 2000.0);
    if (t <= 1000.0) {
        const double u = t / 1000.0;
        return scast<float>(1.0 + (0.282353 - 1.0) * u);
    }
    if (t <= 1866.0) {
        const double u = (t - 1000.0) / 866.0;
        return scast<float>(0.282353 + (1.0 - 0.282353) * u);
    }
    return 1.0f;
}

// ============================================================================
// 60% Semi-Transparent Double-Buffered Live Terminal Console Control
// ============================================================================
public ref class TerminalLogPanel : public System::Windows::Forms::Control {
private:
    ref struct RawEntry {
        String^ Tag;
        String^ Message;
        Color   TagColor;
        Color   MsgColor;
    };

    ref struct VisualRow {
        String^ Tag;
        String^ Text;
        Color   TagColor;
        Color   MsgColor;
    };

    static const int kMaxRawLines = 2500;

    System::Collections::Generic::List<RawEntry^>^  mEntries;
    System::Collections::Generic::List<VisualRow^>^ mRows;
    System::Action<Graphics^, System::Drawing::Rectangle>^ mBackdropPainter;
    System::Windows::Forms::ContextMenuStrip^ mCtxMenu;

    float mScale;
    int   mScrollY;
    int   mRowHeight;
    int   mTagColW;
    int   mCharW;
    int   mLastLayoutW;
    bool  mLayoutDirty;
    bool  mAutoFollow;
    bool  mSbHover;
    bool  mSbDragging;
    int   mSbDragStartY;
    int   mSbDragStartScroll;

    int S(int px) {
        return (std::max)(1, scast<int>(std::round(px * mScale)));
    }

    int GetScrollbarWidth() {
        return S(10);
    }

    void MeasureMetrics() {
        System::Drawing::Font^ f = this->Font;
        if (f == nullptr) return;
        System::Drawing::Size sample = TextRenderer::MeasureText(
            L"0123456789ABCDEF", f, System::Drawing::Size(2000, 100),
            TextFormatFlags::SingleLine | TextFormatFlags::NoPadding);
        mCharW = (std::max)(5, scast<int>(std::round(sample.Width / 16.0)));
        mRowHeight = (std::max)(14, sample.Height + S(3));
        System::Drawing::Size tagSz = TextRenderer::MeasureText(
            L"[ANIM] ", f, System::Drawing::Size(400, 100),
            TextFormatFlags::SingleLine | TextFormatFlags::NoPadding);
        mTagColW = (std::max)(S(50), tagSz.Width + S(4));
    }

    void RebuildLayout() {
        mRows->Clear();
        this->MeasureMetrics();

        const int padX = S(6);
        const int sbReserve = this->GetScrollbarWidth() + S(4);
        const int availW = (std::max)(60, this->ClientSize.Width - padX * 2 - sbReserve);
        const int msgAvailW = (std::max)(40, availW - mTagColW);
        const int charW = (mCharW > 0) ? mCharW : 1;
        const int maxChars = (std::max)(14, msgAvailW / charW);

        for (int i = 0; i < mEntries->Count; ++i) {
            RawEntry^ e = mEntries[i];
            String^ msg = (e->Message != nullptr) ? e->Message->Replace(L"\r", L"") : String::Empty;
            array<wchar_t>^ nlSep = gcnew array<wchar_t>(1) { L'\n' };
            array<String^>^ paras = msg->Split(nlSep);
            bool firstVisual = true;
            for (int p = 0; p < paras->Length; ++p) {
                String^ line = paras[p];
                if (line->Length == 0) {
                    VisualRow^ vr = gcnew VisualRow();
                    vr->Tag = firstVisual ? e->Tag : String::Empty;
                    vr->Text = String::Empty;
                    vr->TagColor = e->TagColor;
                    vr->MsgColor = e->MsgColor;
                    mRows->Add(vr);
                    firstVisual = false;
                    continue;
                }
                int pos = 0;
                while (pos < line->Length) {
                    int take = (std::min)(maxChars, line->Length - pos);
                    if (pos + take < line->Length) {
                        int breakAt = -1;
                        const int minBreak = (std::max)(1, take / 3);
                        for (int k = take; k >= minBreak; --k) {
                            wchar_t ch = line[pos + k - 1];
                            if (ch == L' ' || ch == L'\\' || ch == L'/' || ch == L',' || ch == L'·') {
                                breakAt = k;
                                break;
                            }
                        }
                        if (breakAt > 0) {
                            take = breakAt;
                        }
                    }
                    String^ slice = line->Substring(pos, take)->TrimEnd();
                    VisualRow^ vr = gcnew VisualRow();
                    vr->Tag = firstVisual ? e->Tag : String::Empty;
                    vr->Text = slice;
                    vr->TagColor = e->TagColor;
                    vr->MsgColor = e->MsgColor;
                    mRows->Add(vr);
                    firstVisual = false;
                    pos += take;
                    while (pos < line->Length && line[pos] == L' ') {
                        ++pos;
                    }
                }
            }
        }

        mLastLayoutW = this->ClientSize.Width;
        mLayoutDirty = false;
        const int maxScroll = this->GetMaxScroll();
        if (mAutoFollow) {
            mScrollY = maxScroll;
        } else {
            const int curScroll = mScrollY;
            mScrollY = Clamp(curScroll, 0, maxScroll);
        }
    }

    int GetContentHeight() {
        return mRows->Count * mRowHeight + S(8);
    }

    int GetMaxScroll() {
        return (std::max)(0, this->GetContentHeight() - this->ClientSize.Height);
    }

    System::Drawing::Rectangle GetScrollbarThumbRect() {
        const int contentH = this->GetContentHeight();
        const int viewH = this->ClientSize.Height;
        if (contentH <= viewH || viewH <= S(16)) {
            return System::Drawing::Rectangle::Empty;
        }
        const int sbW = this->GetScrollbarWidth();
        const int pad = S(3);
        const int trackH = (std::max)(16, viewH - pad * 2);
        const int thumbH = (std::max)(S(22), scast<int>(std::round(scast<double>(viewH) * trackH / contentH)));
        const int maxScroll = this->GetMaxScroll();
        const double frac = (maxScroll > 0) ? (scast<double>(mScrollY) / maxScroll) : 0.0;
        const int thumbY = pad + scast<int>(std::round(frac * (trackH - thumbH)));
        return System::Drawing::Rectangle(this->ClientSize.Width - sbW - S(2), thumbY, sbW, thumbH);
    }

    void CopyAllToClipboard() {
        try {
            String^ txt = this->Text;
            if (!String::IsNullOrEmpty(txt)) {
                Clipboard::SetText(txt);
            }
        } catch (...) {
        }
    }

    void OnCopyMenuClick(Object^, EventArgs^) {
        this->CopyAllToClipboard();
    }

public:
    TerminalLogPanel()
        : mEntries(gcnew System::Collections::Generic::List<RawEntry^>())
        , mRows(gcnew System::Collections::Generic::List<VisualRow^>())
        , mBackdropPainter(nullptr)
        , mCtxMenu(nullptr)
        , mScale(1.0f)
        , mScrollY(0)
        , mRowHeight(16)
        , mTagColW(58)
        , mCharW(7)
        , mLastLayoutW(0)
        , mLayoutDirty(true)
        , mAutoFollow(true)
        , mSbHover(false)
        , mSbDragging(false)
        , mSbDragStartY(0)
        , mSbDragStartScroll(0) {
        this->SetStyle(
            ControlStyles::AllPaintingInWmPaint |
            ControlStyles::UserPaint |
            ControlStyles::OptimizedDoubleBuffer |
            ControlStyles::ResizeRedraw |
            ControlStyles::Selectable,
            true);
        this->UpdateStyles();
        this->TabStop = false;
        this->Cursor = Cursors::Default;

        mCtxMenu = gcnew System::Windows::Forms::ContextMenuStrip();
        mCtxMenu->BackColor = MetroEXControls::MetroTheme::SurfacePanel;
        mCtxMenu->ForeColor = MetroEXControls::MetroTheme::TextPrimary;
        ToolStripMenuItem^ miCopy = gcnew ToolStripMenuItem(TUi(L"Copy operation log", L"Копировать журнал операции"));
        miCopy->Click += gcnew EventHandler(this, &TerminalLogPanel::OnCopyMenuClick);
        mCtxMenu->Items->Add(miCopy);
        this->ContextMenuStrip = mCtxMenu;
    }

    void SetBackdropPainter(System::Action<Graphics^, System::Drawing::Rectangle>^ painter) {
        mBackdropPainter = painter;
        this->Invalidate();
    }

    void SetScale(float scale) {
        mScale = (scale >= 0.50f && scale <= 1.75f) ? scale : 1.0f;
        mLayoutDirty = true;
        if (mCtxMenu && mCtxMenu->Items->Count > 0) {
            mCtxMenu->Items[0]->Text = TUi(L"Copy operation log", L"Копировать журнал операции");
        }
        this->Invalidate();
    }

    void AppendLine(String^ tag, String^ message, Color tagColor, Color msgColor) {
        if (mEntries->Count >= kMaxRawLines) {
            mEntries->RemoveRange(0, 400);
        }
        RawEntry^ e = gcnew RawEntry();
        e->Tag = tag ? tag : String::Empty;
        e->Message = message ? message : String::Empty;
        e->TagColor = tagColor;
        e->MsgColor = msgColor;
        mEntries->Add(e);
        mLayoutDirty = true;
        this->Invalidate();
    }

    property String^ Text {
        virtual String^ get() override {
            System::Text::StringBuilder^ sb = gcnew System::Text::StringBuilder();
            for (int i = 0; i < mEntries->Count; ++i) {
                RawEntry^ e = mEntries[i];
                sb->Append(e->Tag->PadRight(7));
                sb->AppendLine(e->Message);
            }
            return sb->ToString();
        }
        virtual void set(String^) override {}
    }

protected:
    virtual void OnFontChanged(EventArgs^ e) override {
        Control::OnFontChanged(e);
        mLayoutDirty = true;
        this->Invalidate();
    }

    virtual void OnResize(EventArgs^ e) override {
        Control::OnResize(e);
        if (this->ClientSize.Width != mLastLayoutW) {
            mLayoutDirty = true;
        } else if (mAutoFollow) {
            mScrollY = this->GetMaxScroll();
        }
        this->Invalidate();
    }

    virtual void OnPaintBackground(PaintEventArgs^) override {
        // Painted atomically inside OnPaint over parent's aligned Metro map backdrop -> zero flicker!
    }

    virtual void OnPaint(PaintEventArgs^ e) override {
        Graphics^ g = e->Graphics;
        const int w = this->ClientSize.Width;
        const int h = this->ClientSize.Height;
        if (w <= 0 || h <= 0) return;

        if (mLayoutDirty || mLastLayoutW != w) {
            this->RebuildLayout();
        }

        // 1. Composite exact aligned slice of parent's brightened Metro map backdrop
        if (mBackdropPainter != nullptr) {
            GraphicsState^ st = g->Save();
            try {
                g->TranslateTransform(scast<float>(-this->Left), scast<float>(-this->Top));
                mBackdropPainter(g, this->Bounds);
            } finally {
                g->Restore(st);
            }
        } else {
            SolidBrush fb(MetroEXControls::MetroTheme::SurfaceBase);
            g->FillRectangle(%fb, 0, 0, w, h);
        }

        // 2. 60% semi-transparent charcoal glass tint (alpha 102/255 = 40% tint, 60% see-through!)
        SolidBrush glassBr(Color::FromArgb(102, 10, 9, 8));
        g->FillRectangle(%glassBr, 0, 0, w, h);

        // 3. Draw visible monospace log rows with subtle 1px shadow for razor-sharp readability over map
        const int padX = S(6);
        const int padTop = S(4);
        const int sbReserve = this->GetScrollbarWidth() + S(4);
        const int msgX = padX + mTagColW;
        const int msgW = (std::max)(20, w - msgX - sbReserve);

        const int rowH = (mRowHeight > 0) ? mRowHeight : 1;
        const int firstRow = (std::max)(0, (mScrollY - padTop) / rowH);
        const int lastRow = (std::min)(mRows->Count - 1, (mScrollY + h) / rowH + 1);
        const Color shadowCol = Color::FromArgb(205, 5, 4, 3);
        const TextFormatFlags tff = TextFormatFlags::Left | TextFormatFlags::VerticalCenter |
                                    TextFormatFlags::SingleLine | TextFormatFlags::NoPrefix |
                                    TextFormatFlags::NoPadding;

        for (int r = firstRow; r <= lastRow; ++r) {
            VisualRow^ vr = mRows[r];
            const int y = padTop + r * mRowHeight - mScrollY;
            if (!String::IsNullOrEmpty(vr->Tag)) {
                System::Drawing::Rectangle tagShRc(padX + 1, y + 1, mTagColW, mRowHeight);
                System::Drawing::Rectangle tagRc(padX, y, mTagColW, mRowHeight);
                TextRenderer::DrawText(g, vr->Tag, this->Font, tagShRc, shadowCol, tff);
                TextRenderer::DrawText(g, vr->Tag, this->Font, tagRc, vr->TagColor, tff);
            }
            if (!String::IsNullOrEmpty(vr->Text)) {
                System::Drawing::Rectangle msgShRc(msgX + 1, y + 1, msgW, mRowHeight);
                System::Drawing::Rectangle msgRc(msgX, y, msgW, mRowHeight);
                TextRenderer::DrawText(g, vr->Text, this->Font, msgShRc, shadowCol, tff);
                TextRenderer::DrawText(g, vr->Text, this->Font, msgRc, vr->MsgColor, tff);
            }
        }

        // 4. Sleek translucent scrollbar when content overflows
        System::Drawing::Rectangle thumb = this->GetScrollbarThumbRect();
        if (!thumb.IsEmpty) {
            const int sbW = this->GetScrollbarWidth();
            SolidBrush trackBr(Color::FromArgb(68, 18, 16, 14));
            g->FillRectangle(%trackBr, w - sbW - S(2), S(2), sbW, h - S(4));

            const int thumbAlpha = mSbDragging ? 225 : (mSbHover ? 190 : 138);
            SolidBrush thumbBr(Color::FromArgb(thumbAlpha, 198, 162, 118));
            g->FillRectangle(%thumbBr, thumb.X + S(1), thumb.Y, (std::max)(3, thumb.Width - S(2)), thumb.Height);
        }
    }

    virtual void OnMouseWheel(MouseEventArgs^ e) override {
        Control::OnMouseWheel(e);
        const int maxScroll = this->GetMaxScroll();
        if (maxScroll <= 0) return;
        const int deltaRows = (e->Delta > 0 ? -3 : 3);
        mScrollY = Clamp(mScrollY + deltaRows * mRowHeight, 0, maxScroll);
        mAutoFollow = (mScrollY >= maxScroll - 2);
        this->Invalidate();
    }

    virtual void OnMouseDown(MouseEventArgs^ e) override {
        Control::OnMouseDown(e);
        this->Focus();
        if (e->Button != System::Windows::Forms::MouseButtons::Left) return;

        System::Drawing::Rectangle thumb = this->GetScrollbarThumbRect();
        if (!thumb.IsEmpty && e->X >= thumb.X - S(4)) {
            if (e->Y >= thumb.Top && e->Y <= thumb.Bottom) {
                mSbDragging = true;
                mSbDragStartY = e->Y;
                mSbDragStartScroll = mScrollY;
                this->Capture = true;
                this->Invalidate();
            } else {
                const int pad = S(3);
                const int trackH = (std::max)(16, this->ClientSize.Height - pad * 2 - thumb.Height);
                const double frac = Clamp(scast<double>(e->Y - pad - thumb.Height / 2) / trackH, 0.0, 1.0);
                const int maxScroll = this->GetMaxScroll();
                mScrollY = scast<int>(std::round(frac * maxScroll));
                mAutoFollow = (mScrollY >= maxScroll - 2);
                this->Invalidate();
            }
        }
    }

    virtual void OnMouseMove(MouseEventArgs^ e) override {
        Control::OnMouseMove(e);
        System::Drawing::Rectangle thumb = this->GetScrollbarThumbRect();
        if (mSbDragging && !thumb.IsEmpty) {
            const int pad = S(3);
            const int trackH = (std::max)(1, this->ClientSize.Height - pad * 2 - thumb.Height);
            const int maxScroll = this->GetMaxScroll();
            const int dy = e->Y - mSbDragStartY;
            const int newScroll = mSbDragStartScroll + scast<int>(std::round(scast<double>(dy) * maxScroll / trackH));
            mScrollY = Clamp(newScroll, 0, maxScroll);
            mAutoFollow = (mScrollY >= maxScroll - 2);
            this->Invalidate();
            return;
        }
        const bool overSb = !thumb.IsEmpty && e->X >= thumb.X - S(4);
        if (overSb != mSbHover) {
            mSbHover = overSb;
            this->Invalidate();
        }
    }

    virtual void OnMouseUp(MouseEventArgs^ e) override {
        Control::OnMouseUp(e);
        if (mSbDragging) {
            mSbDragging = false;
            this->Capture = false;
            this->Invalidate();
        }
    }

    virtual void OnMouseLeave(EventArgs^ e) override {
        Control::OnMouseLeave(e);
        if (mSbHover) {
            mSbHover = false;
            this->Invalidate();
        }
    }

    virtual void OnKeyDown(KeyEventArgs^ e) override {
        if (e->Control && e->KeyCode == Keys::C) {
            this->CopyAllToClipboard();
            e->Handled = true;
            return;
        }
        Control::OnKeyDown(e);
    }
};

DlgExportProgress::DlgExportProgress(String^ operationTitle,
                                     String^ routeSubtitle,
                                     const fs::path& openTargetPath,
                                     const fs::path& logsDir,
                                     ExportJobRunnerFn jobRunner)
    : mShared(new ExportDialogSharedState())
    , mState(ExportTerminalState::Pending)
    , mUiScale(1.0f)
    , mOperationTitle(String::IsNullOrEmpty(operationTitle) ? TUi(L"EXPORT", L"ЭКСПОРТ") : operationTitle)
    , mRouteSubtitle(routeSubtitle ? routeSubtitle : L"")
    , mCurrentItemText(TUi(L"Preparing export...", L"Подготовка экспорта..."))
    , mCounterText(TUi(L"Initializing...", L"Инициализация..."))
    , mSummaryText(L"")
    , mOpenTargetPath(PathToString(openTargetPath))
    , mLogFilePath(L"")
    , mPopupText(L"")
    , mRouteHovered(false)
    , mDisplayPct(0.0f)
    , mTargetPct(0.0f)
    , mActiveStage(0)
    , mWorkerStarted(false)
    , mFinalized(false)
    , mSucceeded(false)
    , mCancelled(false)
    , mWrittenCount(0)
    , mErrorCount(0)
    , mWarningCount(0)
    , mSkippedCount(0)
    , mStopwatch(gcnew Stopwatch())
    , mUiTimer(nullptr)
    , mPopupTimer(nullptr)
    , mWorkerThread(nullptr)
    , mToolTip(nullptr)
    , lblExportRoutePath(nullptr)
    , pnlCopyPopup(nullptr)
    , rtbExportLog(nullptr)
    , btnExportCancel(nullptr)
    , btnExportOk(nullptr)
    , btnExportOpenFolder(nullptr)
    , btnExportOpenLog(nullptr)
    , btnExportCopyError(nullptr)
    , mFontDispLg(nullptr)
    , mFontDispMd(nullptr)
    , mFontDispSm(nullptr)
    , mFontUiBold(nullptr)
    , mFontUiSm(nullptr)
    , mFontMono(nullptr)
    , mFontMonoHover(nullptr)
    , mFontBtn(nullptr) {
    mShared->jobRunner = std::move(jobRunner);
    mShared->logsDir = logsDir;
    mShared->openTargetPath = openTargetPath;
    mShared->reportTitle = NetToCharStr(mOperationTitle);

    const float cfgScale = MetroEXControls::MetroTheme::UiScale;
    mUiScale = (cfgScale >= 0.50f && cfgScale <= 1.75f) ? cfgScale : 1.0f;

    this->InitializeUi();
    this->ApplyUiScale(mUiScale);
}

DlgExportProgress::~DlgExportProgress() {
    if (mUiTimer != nullptr) {
        mUiTimer->Stop();
        delete mUiTimer;
        mUiTimer = nullptr;
    }
    if (mPopupTimer != nullptr) {
        mPopupTimer->Stop();
        delete mPopupTimer;
        mPopupTimer = nullptr;
    }
    if (mToolTip != nullptr) {
        delete mToolTip;
        mToolTip = nullptr;
    }
    if (mShared != nullptr) {
        mShared->cancelRequested.store(true, std::memory_order_relaxed);
    }
    if (mWorkerThread != nullptr && mWorkerThread->IsAlive) {
        mWorkerThread->Join(15000);
    }
    mWorkerThread = nullptr;

    delete mFontDispLg;    mFontDispLg = nullptr;
    delete mFontDispMd;    mFontDispMd = nullptr;
    delete mFontDispSm;    mFontDispSm = nullptr;
    delete mFontUiBold;    mFontUiBold = nullptr;
    delete mFontUiSm;      mFontUiSm = nullptr;
    delete mFontMono;      mFontMono = nullptr;
    delete mFontMonoHover; mFontMonoHover = nullptr;
    delete mFontBtn;       mFontBtn = nullptr;

    this->!DlgExportProgress();
}

DlgExportProgress::!DlgExportProgress() {
    if (mShared != nullptr) {
        delete mShared;
        mShared = nullptr;
    }
}

bool DlgExportProgress::ExportSucceeded::get() { return mSucceeded; }
bool DlgExportProgress::ExportCancelled::get() { return mCancelled; }
int  DlgExportProgress::WrittenFileCount::get() { return mWrittenCount; }
int  DlgExportProgress::ErrorCount::get() { return mErrorCount; }
String^ DlgExportProgress::SummaryText::get() { return mSummaryText; }
String^ DlgExportProgress::LogFilePathText::get() { return mLogFilePath; }

int DlgExportProgress::S(int px) {
    return (std::max)(1, scast<int>(std::round(px * mUiScale)));
}

void DlgExportProgress::InitializeUi() {
    this->Name = L"DlgExportProgress";
    this->Text = TUi(L"MetroEX Studio — Terminal", L"MetroEX Studio — Терминал");
    this->FormBorderStyle = System::Windows::Forms::FormBorderStyle::Sizable;
    this->MaximizeBox = false;
    this->MinimizeBox = false;
    this->ShowInTaskbar = false;
    this->StartPosition = FormStartPosition::CenterParent;
    this->BackColor = MetroEXControls::MetroTheme::SurfaceBase;
    this->ForeColor = MetroEXControls::MetroTheme::TextPrimary;
    this->KeyPreview = true;
    this->AutoScaleMode = System::Windows::Forms::AutoScaleMode::None;

    this->SetStyle(
        ControlStyles::AllPaintingInWmPaint |
        ControlStyles::UserPaint |
        ControlStyles::OptimizedDoubleBuffer |
        ControlStyles::ResizeRedraw,
        true);
    this->UpdateStyles();

    mToolTip = gcnew ToolTip();
    mToolTip->InitialDelay = 250;
    mToolTip->ReshowDelay = 120;

    lblExportRoutePath = gcnew Label();
    lblExportRoutePath->Name = L"lblExportRoutePath";
    lblExportRoutePath->BackColor = Color::Transparent;
    lblExportRoutePath->ForeColor = MetroEXControls::MetroTheme::TextSecondary;
    lblExportRoutePath->Text = mRouteSubtitle;
    lblExportRoutePath->AutoSize = false;
    lblExportRoutePath->AutoEllipsis = true;
    lblExportRoutePath->UseMnemonic = false;
    lblExportRoutePath->TextAlign = ContentAlignment::MiddleLeft;
    lblExportRoutePath->Cursor = Cursors::Hand;
    lblExportRoutePath->Click += gcnew EventHandler(this, &DlgExportProgress::lblRoutePath_Click);
    lblExportRoutePath->MouseEnter += gcnew EventHandler(this, &DlgExportProgress::lblRoutePath_MouseEnter);
    lblExportRoutePath->MouseLeave += gcnew EventHandler(this, &DlgExportProgress::lblRoutePath_MouseLeave);
    this->Controls->Add(lblExportRoutePath);

    rtbExportLog = gcnew TerminalLogPanel();
    rtbExportLog->Name = L"rtbExportLog";
    rtbExportLog->SetBackdropPainter(gcnew System::Action<Graphics^, System::Drawing::Rectangle>(this, &DlgExportProgress::PaintBackdropForChild));
    this->Controls->Add(rtbExportLog);

    btnExportCancel = gcnew Button();
    btnExportCancel->Name = L"btnExportCancel";
    btnExportCancel->Click += gcnew EventHandler(this, &DlgExportProgress::btnCancel_Click);
    this->Controls->Add(btnExportCancel);

    btnExportOk = gcnew Button();
    btnExportOk->Name = L"btnExportOk";
    btnExportOk->Visible = false;
    btnExportOk->Click += gcnew EventHandler(this, &DlgExportProgress::btnOk_Click);
    this->Controls->Add(btnExportOk);

    btnExportOpenFolder = gcnew Button();
    btnExportOpenFolder->Name = L"btnExportOpenFolder";
    btnExportOpenFolder->Visible = false;
    btnExportOpenFolder->Click += gcnew EventHandler(this, &DlgExportProgress::btnOpenFolder_Click);
    this->Controls->Add(btnExportOpenFolder);

    btnExportOpenLog = gcnew Button();
    btnExportOpenLog->Name = L"btnExportOpenLog";
    btnExportOpenLog->Visible = false;
    btnExportOpenLog->Click += gcnew EventHandler(this, &DlgExportProgress::btnOpenLog_Click);
    this->Controls->Add(btnExportOpenLog);

    btnExportCopyError = gcnew Button();
    btnExportCopyError->Name = L"btnExportCopyError";
    btnExportCopyError->Visible = false;
    btnExportCopyError->Click += gcnew EventHandler(this, &DlgExportProgress::btnCopyError_Click);
    this->Controls->Add(btnExportCopyError);

    pnlCopyPopup = gcnew Panel();
    pnlCopyPopup->Name = L"pnlCopyPopup";
    pnlCopyPopup->Visible = false;
    pnlCopyPopup->BackColor = MetroEXControls::MetroTheme::SurfaceStatusOk;
    pnlCopyPopup->Paint += gcnew PaintEventHandler(this, &DlgExportProgress::pnlCopyPopup_Paint);
    this->Controls->Add(pnlCopyPopup);
    pnlCopyPopup->BringToFront();

    mUiTimer = gcnew System::Windows::Forms::Timer();
    mUiTimer->Interval = 33; // ~30 FPS silky smooth ui_save blink/rotation + bar interpolation
    mUiTimer->Tick += gcnew EventHandler(this, &DlgExportProgress::OnUiTick);

    mPopupTimer = gcnew System::Windows::Forms::Timer();
    mPopupTimer->Interval = 1800;
    mPopupTimer->Tick += gcnew EventHandler(this, &DlgExportProgress::OnPopupTimerTick);

    MetroEXControls::DarkTitleBar::ApplyToForm(this);
}

void DlgExportProgress::ApplyUiScale(float scale) {
    mUiScale = (scale >= 0.50f && scale <= 1.75f) ? scale : 1.0f;

    delete mFontDispLg;    mFontDispLg    = CreateScaledFont(L"Bahnschrift Condensed", L"Segoe UI Semibold", 13.5f * mUiScale, FontStyle::Bold);
    delete mFontDispMd;    mFontDispMd    = CreateScaledFont(L"Bahnschrift Condensed", L"Segoe UI Semibold", 11.5f * mUiScale, FontStyle::Bold);
    delete mFontDispSm;    mFontDispSm    = CreateScaledFont(L"Bahnschrift Condensed", L"Segoe UI Semibold", 9.0f  * mUiScale, FontStyle::Bold);
    delete mFontUiBold;    mFontUiBold    = CreateScaledFont(L"Segoe UI Semibold", L"Segoe UI", 9.5f * mUiScale, FontStyle::Bold);
    delete mFontUiSm;      mFontUiSm      = CreateScaledFont(L"Segoe UI", L"Arial", 8.5f * mUiScale, FontStyle::Regular);
    delete mFontMono;      mFontMono      = CreateScaledFont(L"Consolas", L"Courier New", 8.5f * mUiScale, FontStyle::Regular);
    delete mFontMonoHover; mFontMonoHover = CreateScaledFont(L"Consolas", L"Courier New", 8.5f * mUiScale, FontStyle::Underline);
    delete mFontBtn;       mFontBtn       = CreateScaledFont(L"Bahnschrift Condensed", L"Segoe UI Semibold", 9.5f * mUiScale, FontStyle::Bold);

    if (rtbExportLog) {
        rtbExportLog->Font = mFontMono;
        rtbExportLog->SetScale(mUiScale);
    }
    if (lblExportRoutePath) {
        lblExportRoutePath->Font = mRouteHovered ? mFontMonoHover : mFontMono;
        if (mToolTip) {
            String^ copyPath = this->GetCopyableTargetPath();
            String^ tip = String::IsNullOrEmpty(copyPath)
                ? TUi(L"Click to copy path", L"Нажмите, чтобы скопировать путь")
                : (TUi(L"Click to copy path:\n", L"Нажмите, чтобы скопировать путь:\n") + copyPath);
            mToolTip->SetToolTip(lblExportRoutePath, tip);
        }
    }

    StyleTerminalButton(btnExportCancel,     mFontBtn, false, false);
    StyleTerminalButton(btnExportOk,         mFontBtn, true,  false);
    StyleTerminalButton(btnExportOpenFolder, mFontBtn, false, false);
    StyleTerminalButton(btnExportOpenLog,    mFontBtn, false, false);
    StyleTerminalButton(btnExportCopyError,  mFontBtn, false, false);

    btnExportCancel->Text     = TUi(L"[ESC] CANCEL",      L"[ESC] ОТМЕНА");
    btnExportOk->Text         = TUi(L"OK",                L"ОК");
    btnExportOpenFolder->Text = TUi(L"[O] OPEN FOLDER",   L"[O] ОТКРЫТЬ ПАПКУ");
    btnExportOpenLog->Text    = TUi(L"[L] OPEN LOG",      L"[L] ОТКРЫТЬ ЛОГ");
    btnExportCopyError->Text  = TUi(L"[C] COPY ERROR",    L"[C] КОПИРОВАТЬ ОШИБКУ");

    const int targetW = S(620);
    const int targetH = S(434);
    this->MinimumSize = System::Drawing::Size(S(540), S(390));
    this->ClientSize = System::Drawing::Size(targetW, targetH);

    this->LayoutControls();
    this->Invalidate();
}

void DlgExportProgress::LayoutControls() {
    const int w = this->ClientSize.Width;
    const int h = this->ClientSize.Height;
    if (w <= 0 || h <= 0) return;

    const int pad = S(14);
    const int hdrH = S(56);
    const int stepH = S(46);
    const int cardH = S(88);
    const int footH = S(48);
    const int logHdrH = S(22);

    mHeaderRect  = System::Drawing::Rectangle(0, 0, w, hdrH);
    const int saveIconSz = S(36); // 2x enlarged ui_save icon, right-aligned & dead-centered vertically
    const int hdrCenterY = mHeaderRect.Top + mHeaderRect.Height / 2;
    mSaveIconRect = System::Drawing::Rectangle(w - pad - saveIconSz, hdrCenterY - saveIconSz / 2, saveIconSz, saveIconSz);

    const int logoSz = S(28);
    const int titleX = MetroEXControls::MetroGameArtPack::HasLogoM ? (pad + logoSz + S(10)) : pad;
    // Reserve generous room on the right for status text + 2x ui_save icon
    const int statusReserveW = saveIconSz + S(10) + S(112);
    const int routeW = (std::max)(80, w - pad - statusReserveW - titleX - S(10));
    if (lblExportRoutePath) {
        lblExportRoutePath->SetBounds(titleX, mHeaderRect.Top + S(31), routeW, S(19));
    }

    mStepperRect = System::Drawing::Rectangle(pad, hdrH + S(8), w - pad * 2, stepH);
    mCardRect    = System::Drawing::Rectangle(pad, mStepperRect.Bottom + S(6), w - pad * 2, cardH);

    const int logTop = mCardRect.Bottom + S(10);
    const int logBottom = (std::max)(logTop + S(70), h - footH - S(8));
    mLogFrameRect = System::Drawing::Rectangle(pad, logTop, w - pad * 2, logBottom - logTop);
    mFooterRect   = System::Drawing::Rectangle(pad, h - footH, w - pad * 2, footH);

    if (rtbExportLog) {
        rtbExportLog->SetBounds(
            mLogFrameRect.X + 1,
            mLogFrameRect.Y + logHdrH,
            (std::max)(20, mLogFrameRect.Width - 2),
            (std::max)(20, mLogFrameRect.Height - logHdrH - 1));
    }

    this->UpdateFooterButtons();
}

void DlgExportProgress::UpdateFooterButtons() {
    const int btnH = S(30);
    const int btnY = mFooterRect.Y + (mFooterRect.Height - btnH) / 2 + S(2);
    const int gap  = S(8);
    const int padX = S(12);

    const bool running = (mState == ExportTerminalState::Pending ||
                          mState == ExportTerminalState::Running ||
                          mState == ExportTerminalState::Cancelling);
    const bool hasFolder = !String::IsNullOrEmpty(mOpenTargetPath);
    const bool hasLog    = !String::IsNullOrEmpty(mLogFilePath);

    btnExportCancel->Visible = running;
    btnExportCancel->Enabled = (mState == ExportTerminalState::Running || mState == ExportTerminalState::Pending);
    btnExportCancel->Text    = (mState == ExportTerminalState::Cancelling)
        ? TUi(L"STOPPING...", L"ОСТАНОВКА...")
        : TUi(L"[ESC] CANCEL", L"[ESC] ОТМЕНА");

    btnExportOk->Visible = !running;
    btnExportOpenFolder->Visible = !running && hasFolder && (mSucceeded || mWrittenCount > 0);
    btnExportOpenLog->Visible    = !running && hasLog && (!mSucceeded || mErrorCount > 0 || mWarningCount > 0 || mSkippedCount > 0);
    btnExportCopyError->Visible  = !running && (mState == ExportTerminalState::Error);

    // Right-anchored primary button (Cancel while running, OK when finished)
    if (running) {
        const int cw = MeasureTerminalButtonWidth(btnExportCancel, S(116), padX);
        btnExportCancel->SetBounds(mFooterRect.Right - cw, btnY, cw, btnH);
    } else {
        const int ow = MeasureTerminalButtonWidth(btnExportOk, S(116), padX);
        btnExportOk->SetBounds(mFooterRect.Right - ow, btnY, ow, btnH);

        // Left-anchored utility buttons
        int lx = mFooterRect.Left;
        const int maxLeftX = mFooterRect.Right - ow - gap;

        if (btnExportOpenLog->Visible) {
            const int lw = MeasureTerminalButtonWidth(btnExportOpenLog, S(118), padX);
            if (lx + lw <= maxLeftX) {
                btnExportOpenLog->SetBounds(lx, btnY, lw, btnH);
                lx += lw + gap;
            } else {
                btnExportOpenLog->Visible = false;
            }
        }
        if (btnExportCopyError->Visible) {
            const int cw = MeasureTerminalButtonWidth(btnExportCopyError, S(136), padX);
            if (lx + cw <= maxLeftX) {
                btnExportCopyError->SetBounds(lx, btnY, cw, btnH);
                lx += cw + gap;
            } else {
                btnExportCopyError->Visible = false;
            }
        }
        if (btnExportOpenFolder->Visible) {
            const int fw = MeasureTerminalButtonWidth(btnExportOpenFolder, S(132), padX);
            if (lx + fw <= maxLeftX) {
                btnExportOpenFolder->SetBounds(lx, btnY, fw, btnH);
                lx += fw + gap;
            } else {
                btnExportOpenFolder->Visible = false;
            }
        }
    }
}

void DlgExportProgress::OnShown(EventArgs^ e) {
    Form::OnShown(e);
    MetroEXControls::DarkTitleBar::ApplyToForm(this);
    this->LayoutControls();
    if (!mWorkerStarted) {
        this->StartWorker();
    }
}

void DlgExportProgress::OnResize(EventArgs^ e) {
    Form::OnResize(e);
    this->LayoutControls();
    this->Invalidate();
}

void DlgExportProgress::StartWorker() {
    mWorkerStarted = true;
    mState = ExportTerminalState::Running;
    mStopwatch->Restart();
    this->UpdateFooterButtons();
    if (mUiTimer != nullptr) {
        mUiTimer->Start();
    }

    mWorkerThread = gcnew Thread(gcnew ThreadStart(this, &DlgExportProgress::WorkerThreadEntry));
    mWorkerThread->IsBackground = true;
    mWorkerThread->Name = L"MetroEX_ExportWorker";
    mWorkerThread->Start();
}

void DlgExportProgress::WorkerThreadEntry() {
    RunExportJobNative(mShared);
}

void DlgExportProgress::DrainPendingLogs() {
    if (!mShared) return;

    MyArray<ExportLogEntry> batch;
    size_t cur = 0, tot = 1;
    float overridePct = -1.0f;
    mex::ExtractionStage stage = mex::ExtractionStage::Preparing;
    CharString item;
    {
        std::lock_guard<std::mutex> lock(mShared->mtx);
        cur = mShared->current;
        tot = (mShared->total > 0) ? mShared->total : 1;
        overridePct = mShared->progressOverridePct;
        stage = mShared->stage;
        item = mShared->currentItemLabel;
        batch.swap(mShared->pendingLogs);
    }

    if (!mFinalized) {
        const int newStage = scast<int>(stage);
        const float newTargetPct = (overridePct >= 0.0f)
            ? Clamp(overridePct, 0.0f, 100.0f)
            : Clamp(scast<float>(cur) * 100.0f / scast<float>(tot), 0.0f, 100.0f);
        if (newStage != mActiveStage && newTargetPct + 5.0f < mDisplayPct) {
            // Stage transitioned to a new independent 0..100% pass (e.g. Geometry -> deferred Textures/PBR)
            mDisplayPct = newTargetPct;
        }
        mActiveStage = newStage;
        mTargetPct = newTargetPct;
        if (!item.empty()) {
            mCurrentItemText = ToNetString(item);
        }
        if (tot > 1) {
            if (stage == mex::ExtractionStage::Textures) {
                mCounterText = String::Format(
                    TUi(L"{0} / {1} textures", L"{0} / {1} текстур"),
                    scast<int>(cur), scast<int>(tot));
            } else {
                mCounterText = String::Format(
                    TUi(L"{0} / {1} items", L"{0} / {1} файлов"),
                    scast<int>(cur), scast<int>(tot));
            }
        } else {
            mCounterText = TUi(L"Processing asset...", L"Обработка ресурса...");
        }
    }

    for (const ExportLogEntry& e : batch) {
        Color tagCol = MetroEXControls::MetroTheme::TextSecondary;
        Color msgCol = Color::FromArgb(228, 224, 216);
        if (e.tag == "CFG") {
            tagCol = Color::FromArgb(142, 206, 232);
            msgCol = Color::FromArgb(224, 222, 214);
        } else if (e.tag == "MDL") {
            tagCol = Color::FromArgb(242, 232, 212);
            msgCol = Color::FromArgb(238, 232, 220);
        } else if (e.tag == "ANIM") {
            tagCol = Color::FromArgb(245, 178, 76);
        } else if (e.tag == "FBX") {
            tagCol = Color::FromArgb(240, 140, 56);
        } else if (e.tag == "PBR") {
            tagCol = Color::FromArgb(244, 198, 92);
        } else if (e.tag == "TEX") {
            tagCol = Color::FromArgb(128, 214, 180);
        } else if (e.tag == "COPY") {
            tagCol = Color::FromArgb(116, 198, 214);
            msgCol = Color::FromArgb(198, 210, 212);
        } else if (e.tag == "AUDIT") {
            tagCol = Color::FromArgb(245, 190, 82);
            msgCol = Color::FromArgb(248, 236, 206);
        } else if (e.tag == "ATT") {
            tagCol = Color::FromArgb(204, 174, 230);
        } else if (e.tag == "OK") {
            tagCol = MetroEXControls::MetroTheme::StatusOk;
        } else if (e.tag == "SKIP") {
            tagCol = Color::FromArgb(164, 158, 148);
            msgCol = Color::FromArgb(178, 172, 162);
        } else if (e.tag == "WARN" || e.level == LogLevel::Warning) {
            tagCol = MetroEXControls::MetroTheme::StatusWarn;
            msgCol = Color::FromArgb(244, 224, 176);
        } else if (e.tag == "ERR" || e.level == LogLevel::Error) {
            tagCol = MetroEXControls::MetroTheme::StatusErr;
            msgCol = MetroEXControls::MetroTheme::TextPrimary;
        } else if (e.tag == "LOG") {
            tagCol = (e.level == LogLevel::Warning) ? MetroEXControls::MetroTheme::StatusWarn : Color::FromArgb(178, 172, 160);
            msgCol = Color::FromArgb(192, 186, 176);
        }
        this->AppendLogLine(L"[" + ToNetString(e.tag) + L"]", ToNetString(e.message), tagCol, msgCol);
    }
}

void DlgExportProgress::AppendLogLine(String^ tag, String^ message, Color tagColor, Color msgColor) {
    if (!rtbExportLog || rtbExportLog->IsDisposed) return;
    rtbExportLog->AppendLine(tag, message, tagColor, msgColor);
}

void DlgExportProgress::FinalizeUiFromResult() {
    if (mFinalized || !mShared) return;
    mFinalized = true;
    mStopwatch->Stop();

    mex::ExtractionResult resCopy;
    {
        std::lock_guard<std::mutex> lock(mShared->mtx);
        resCopy = mShared->result;
    }

    mSucceeded = resCopy.ok && !resCopy.cancelled;
    mCancelled = resCopy.cancelled;
    mWrittenCount = scast<int>(resCopy.writtenFiles.size());
    mErrorCount = scast<int>(resCopy.errors.size());
    mWarningCount = scast<int>(resCopy.warnings.size());
    mSkippedCount = scast<int>(resCopy.skippedItems.size());
    if (!mSucceeded && !mCancelled && mErrorCount == 0) {
        mErrorCount = 1;
    }
    if (!resCopy.logFilePath.empty()) {
        mLogFilePath = PathToString(resCopy.logFilePath);
    }

    if (mCancelled) {
        mState = ExportTerminalState::Cancelled;
        mDisplayPct = mTargetPct;
        mSummaryText = String::Format(
            TUi(L"Cancelled · {0} file(s) written", L"Отменено пользователем · записано: {0}"),
            mWrittenCount);
        mCurrentItemText = TUi(L"Export cancelled by user", L"Экспорт отменён пользователем");
        mCounterText = mSummaryText;
    } else if (mSucceeded) {
        mState = ExportTerminalState::Done;
        mTargetPct = 100.0f;
        mDisplayPct = 100.0f;
        mActiveStage = 4; // All 4 route stepper nodes green!
        String^ extraNotesEn = L"";
        String^ extraNotesRu = L"";
        if (mWarningCount > 0) {
            extraNotesEn += String::Format(L" · {0} warn", mWarningCount);
            extraNotesRu += String::Format(L" · пред.: {0}", mWarningCount);
        }
        if (mSkippedCount > 0) {
            extraNotesEn += String::Format(L" · {0} skipped", mSkippedCount);
            extraNotesRu += String::Format(L" · пропущ.: {0}", mSkippedCount);
        }
        mSummaryText = String::Format(
            TUi(L"Done · {0} file(s) written · 0 errors{1}", L"Записано: {0} файл(ов) · 0 ошибок{1}"),
            mWrittenCount,
            MetroEXControls::UiStrings::IsRussian ? extraNotesRu : extraNotesEn);
        mCurrentItemText = mSummaryText;
        mCounterText = String::Format(
            TUi(L"{0} file(s) · 0 errors{1}", L"{0} файл(ов) · 0 ошибок{1}"),
            mWrittenCount,
            MetroEXControls::UiStrings::IsRussian ? extraNotesRu : extraNotesEn);
    } else {
        mState = ExportTerminalState::Error;
        mDisplayPct = mTargetPct;
        if (mWrittenCount > 0 && mErrorCount > 0) {
            mSummaryText = String::Format(
                TUi(L"Completed with {0} error(s) · {1} file(s) written", L"Завершено с ошибками ({0}) · записано: {1}"),
                mErrorCount, mWrittenCount);
        } else {
            mSummaryText = String::Format(
                TUi(L"Export failed · {0} error(s)", L"Сбой экспорта · ошибок: {0}"),
                mErrorCount);
        }
        mCurrentItemText = !resCopy.error.empty()
            ? ToNetString(resCopy.error)
            : TUi(L"Export failed (see log for details)", L"Ошибка экспорта (подробности в журнале)");
        mCounterText = mSummaryText;
    }

    // Consolidated end-of-export [AUDIT] block: always summarize errors, warnings, and skipped models with reasons
    const bool hasExplicitErr = !resCopy.errors.empty() || (!mSucceeded && !mCancelled && !resCopy.error.empty());
    if (hasExplicitErr || !resCopy.warnings.empty() || !resCopy.skippedItems.empty()) {
        const size_t nErr  = !resCopy.errors.empty() ? resCopy.errors.size() : (hasExplicitErr ? 1u : 0u);
        const size_t nWarn = resCopy.warnings.size();
        const size_t nSkip = resCopy.skippedItems.size();
        const Color auditTagCol = Color::FromArgb(245, 190, 82);
        const Color auditMsgCol = Color::FromArgb(248, 236, 206);
        const Color warnMsgCol  = Color::FromArgb(244, 224, 176);
        const Color skipTagCol  = Color::FromArgb(164, 158, 148);
        const Color skipMsgCol  = Color::FromArgb(196, 190, 180);

        this->AppendLogLine(
            L"[AUDIT]",
            String::Format(
                TUi(L"=== EXPORT AUDIT: {0} error(s) · {1} warning(s) · {2} skipped ===",
                    L"=== ИТОГИ АУДИТА: ошибок: {0} · предупреждений: {1} · пропущено: {2} ==="),
                scast<int>(nErr), scast<int>(nWarn), scast<int>(nSkip)),
            auditTagCol, auditMsgCol);

        const size_t kMaxUiAuditLines = 40;
        if (!resCopy.errors.empty()) {
            const size_t show = (std::min)(resCopy.errors.size(), kMaxUiAuditLines);
            for (size_t i = 0; i < show; ++i) {
                this->AppendLogLine(L"[ERR]", ToNetString(resCopy.errors[i]),
                    MetroEXControls::MetroTheme::StatusErr,
                    MetroEXControls::MetroTheme::TextPrimary);
            }
            if (resCopy.errors.size() > show) {
                this->AppendLogLine(L"[AUDIT]",
                    String::Format(TUi(L"... and {0} more error(s) (see full session log)",
                                       L"... и ещё {0} ошибок (полный список в файле лога)"),
                                   scast<int>(resCopy.errors.size() - show)),
                    auditTagCol, auditMsgCol);
            }
        } else if (hasExplicitErr && !resCopy.error.empty()) {
            this->AppendLogLine(L"[ERR]", ToNetString(resCopy.error),
                MetroEXControls::MetroTheme::StatusErr,
                MetroEXControls::MetroTheme::TextPrimary);
        }

        if (!resCopy.warnings.empty()) {
            const size_t show = (std::min)(resCopy.warnings.size(), kMaxUiAuditLines);
            for (size_t i = 0; i < show; ++i) {
                this->AppendLogLine(L"[WARN]", ToNetString(resCopy.warnings[i]),
                    MetroEXControls::MetroTheme::StatusWarn, warnMsgCol);
            }
            if (resCopy.warnings.size() > show) {
                this->AppendLogLine(L"[AUDIT]",
                    String::Format(TUi(L"... and {0} more warning(s) (see full session log)",
                                       L"... и ещё {0} предупреждений (полный список в файле лога)"),
                                   scast<int>(resCopy.warnings.size() - show)),
                    auditTagCol, auditMsgCol);
            }
        }

        if (!resCopy.skippedItems.empty()) {
            const size_t show = (std::min)(resCopy.skippedItems.size(), kMaxUiAuditLines);
            for (size_t i = 0; i < show; ++i) {
                this->AppendLogLine(L"[SKIP]", ToNetString(resCopy.skippedItems[i]),
                    skipTagCol, skipMsgCol);
            }
            if (resCopy.skippedItems.size() > show) {
                this->AppendLogLine(L"[AUDIT]",
                    String::Format(TUi(L"... and {0} more skipped item(s) (see full session log)",
                                       L"... и ещё {0} пропущенных (полный список в файле лога)"),
                                   scast<int>(resCopy.skippedItems.size() - show)),
                    auditTagCol, auditMsgCol);
            }
        }
    }

    if (mUiTimer != nullptr) {
        mUiTimer->Stop();
    }
    this->UpdateFooterButtons();
    if (btnExportOk && btnExportOk->Visible) {
        btnExportOk->Focus();
    }
    this->Invalidate();
}

void DlgExportProgress::OnUiTick(Object^, EventArgs^) {
    this->DrainPendingLogs();

    if (!mFinalized) {
        const float diff = mTargetPct - mDisplayPct;
        if (std::fabs(diff) < 0.35f) {
            mDisplayPct = mTargetPct;
        } else {
            mDisplayPct += diff * 0.28f;
        }

        if (mShared && mShared->workerFinished.load(std::memory_order_acquire)) {
            this->DrainPendingLogs();
            this->FinalizeUiFromResult();
            return;
        }
    }

    // Repaint ONLY the animated ui_save icon rect inside header (zero flicker on lblExportRoutePath!) + stepper + card
    this->Invalidate(mSaveIconRect);
    this->Invalidate(mStepperRect);
    this->Invalidate(mCardRect);
}

void DlgExportProgress::RequestCancel() {
    if (mFinalized || !mShared) return;
    if (mState == ExportTerminalState::Cancelling) return;
    mShared->cancelRequested.store(true, std::memory_order_relaxed);
    mState = ExportTerminalState::Cancelling;
    mex::TelemetryLog::Get().Push(LogLevel::Warning, "Export",
        "Cancellation requested by user (active: " + NetToCharStr(mCurrentItemText) + ")");
    this->AppendLogLine(L"[WARN]",
        TUi(L"Cancellation requested — stopping active step...", L"Запрошена отмена — остановка текущего шага..."),
        MetroEXControls::MetroTheme::StatusWarn,
        Color::FromArgb(244, 224, 176));
    this->UpdateFooterButtons();
    this->Invalidate();
}

void DlgExportProgress::OnFormClosing(FormClosingEventArgs^ e) {
    if (!mFinalized && mShared && !mShared->workerFinished.load(std::memory_order_acquire)) {
        this->RequestCancel();
        e->Cancel = true;
        return;
    }
    Form::OnFormClosing(e);
}

void DlgExportProgress::OnKeyDown(KeyEventArgs^ e) {
    if (e->KeyCode == Keys::Escape) {
        if (!mFinalized) {
            this->RequestCancel();
        } else {
            this->DialogResult = System::Windows::Forms::DialogResult::OK;
            this->Close();
        }
        e->Handled = true;
        return;
    }
    if (mFinalized) {
        if (e->KeyCode == Keys::Enter) {
            this->DialogResult = System::Windows::Forms::DialogResult::OK;
            this->Close();
            e->Handled = true;
            return;
        }
        if (e->KeyCode == Keys::O && btnExportOpenFolder && btnExportOpenFolder->Visible) {
            this->btnOpenFolder_Click(nullptr, EventArgs::Empty);
            e->Handled = true;
            return;
        }
        if (e->KeyCode == Keys::L && btnExportOpenLog && btnExportOpenLog->Visible) {
            this->btnOpenLog_Click(nullptr, EventArgs::Empty);
            e->Handled = true;
            return;
        }
        if (e->KeyCode == Keys::C && !e->Control && btnExportCopyError && btnExportCopyError->Visible) {
            this->btnCopyError_Click(nullptr, EventArgs::Empty);
            e->Handled = true;
            return;
        }
    }
    Form::OnKeyDown(e);
}

void DlgExportProgress::btnCancel_Click(Object^, EventArgs^) {
    this->RequestCancel();
}

void DlgExportProgress::btnOk_Click(Object^, EventArgs^) {
    this->DialogResult = System::Windows::Forms::DialogResult::OK;
    this->Close();
}

void DlgExportProgress::btnOpenFolder_Click(Object^, EventArgs^) {
    if (String::IsNullOrEmpty(mOpenTargetPath)) return;
    try {
        if (System::IO::File::Exists(mOpenTargetPath)) {
            Process::Start(L"explorer.exe", L"/select,\"" + mOpenTargetPath + L"\"");
        } else if (System::IO::Directory::Exists(mOpenTargetPath)) {
            Process::Start(L"explorer.exe", L"\"" + mOpenTargetPath + L"\"");
        } else {
            String^ dir = System::IO::Path::GetDirectoryName(mOpenTargetPath);
            if (!String::IsNullOrEmpty(dir) && System::IO::Directory::Exists(dir)) {
                Process::Start(L"explorer.exe", L"\"" + dir + L"\"");
            }
        }
    } catch (...) {
    }
}

void DlgExportProgress::btnOpenLog_Click(Object^, EventArgs^) {
    if (String::IsNullOrEmpty(mLogFilePath)) return;
    try {
        if (System::IO::File::Exists(mLogFilePath)) {
            ProcessStartInfo^ psi = gcnew ProcessStartInfo(mLogFilePath);
            psi->UseShellExecute = true;
            Process::Start(psi);
        }
    } catch (...) {
    }
}

void DlgExportProgress::btnCopyError_Click(Object^, EventArgs^) {
    try {
        System::Text::StringBuilder^ sb = gcnew System::Text::StringBuilder();
        sb->AppendLine(mOperationTitle);
        if (!String::IsNullOrEmpty(mRouteSubtitle)) sb->AppendLine(mRouteSubtitle);
        sb->AppendLine(mSummaryText);
        if (!String::IsNullOrEmpty(mLogFilePath)) {
            sb->AppendLine(L"Log: " + mLogFilePath);
        }
        sb->AppendLine(L"---");
        if (rtbExportLog) {
            sb->Append(rtbExportLog->Text);
        }
        Clipboard::SetText(sb->ToString());
        this->ShowCopiedPopup(TUi(L"Copied to clipboard", L"Скопировано в буфер"));
    } catch (...) {
    }
}

String^ DlgExportProgress::GetCopyableTargetPath() {
    if (!String::IsNullOrEmpty(mOpenTargetPath)) {
        return mOpenTargetPath;
    }
    if (!String::IsNullOrEmpty(mRouteSubtitle)) {
        int arrow = mRouteSubtitle->IndexOf(L"->");
        if (arrow >= 0 && arrow + 2 < mRouteSubtitle->Length) {
            return mRouteSubtitle->Substring(arrow + 2)->Trim();
        }
        return mRouteSubtitle->Trim();
    }
    return String::Empty;
}

void DlgExportProgress::ShowCopiedPopup(String^ text) {
    if (!pnlCopyPopup || String::IsNullOrEmpty(text)) return;
    mPopupText = text;
    System::Drawing::Size tsz = TextRenderer::MeasureText(
        L"✓  " + mPopupText, mFontUiBold, System::Drawing::Size(400, 40),
        TextFormatFlags::SingleLine | TextFormatFlags::NoPadding);
    const int pw = tsz.Width + S(24);
    const int ph = S(28);
    int px = (lblExportRoutePath != nullptr) ? lblExportRoutePath->Left : S(14);
    const int maxX = (std::max)(S(8), this->ClientSize.Width - pw - S(14));
    if (px > maxX) px = maxX;
    const int py = mHeaderRect.Bottom + S(5);
    pnlCopyPopup->SetBounds(px, py, pw, ph);
    pnlCopyPopup->Visible = true;
    pnlCopyPopup->BringToFront();
    pnlCopyPopup->Invalidate();
    if (mPopupTimer != nullptr) {
        mPopupTimer->Stop();
        mPopupTimer->Start();
    }
}

void DlgExportProgress::lblRoutePath_Click(Object^, EventArgs^) {
    String^ pathToCopy = this->GetCopyableTargetPath();
    if (String::IsNullOrEmpty(pathToCopy)) return;
    try {
        Clipboard::SetText(pathToCopy);
        this->ShowCopiedPopup(TUi(L"Copied to clipboard", L"Скопировано в буфер"));
    } catch (...) {
    }
}

void DlgExportProgress::lblRoutePath_MouseEnter(Object^, EventArgs^) {
    mRouteHovered = true;
    if (lblExportRoutePath) {
        lblExportRoutePath->ForeColor = MetroEXControls::MetroTheme::AccentHover;
        lblExportRoutePath->Font = mFontMonoHover;
    }
}

void DlgExportProgress::lblRoutePath_MouseLeave(Object^, EventArgs^) {
    mRouteHovered = false;
    if (lblExportRoutePath) {
        lblExportRoutePath->ForeColor = MetroEXControls::MetroTheme::TextSecondary;
        lblExportRoutePath->Font = mFontMono;
    }
}

void DlgExportProgress::pnlCopyPopup_Paint(Object^, PaintEventArgs^ e) {
    if (!pnlCopyPopup) return;
    Graphics^ g = e->Graphics;
    g->SmoothingMode = SmoothingMode::AntiAlias;
    System::Drawing::Rectangle rc = pnlCopyPopup->ClientRectangle;
    SolidBrush bgBr(MetroEXControls::MetroTheme::SurfaceStatusOk);
    SolidBrush stripeBr(MetroEXControls::MetroTheme::StatusOk);
    Pen bdrPen(MetroEXControls::MetroTheme::StatusOk, 1.0f);
    g->FillRectangle(%bgBr, rc);
    g->FillRectangle(%stripeBr, 0, 0, S(3), rc.Height);
    g->DrawRectangle(%bdrPen, 0, 0, rc.Width - 1, rc.Height - 1);

    System::Drawing::Rectangle txtRc(S(10), 0, (std::max)(10, rc.Width - S(16)), rc.Height);
    TextRenderer::DrawText(g, L"✓  " + mPopupText, mFontUiBold, txtRc, MetroEXControls::MetroTheme::StatusOk,
        TextFormatFlags::Left | TextFormatFlags::VerticalCenter | TextFormatFlags::SingleLine | TextFormatFlags::NoPadding);
}

void DlgExportProgress::OnPopupTimerTick(Object^, EventArgs^) {
    if (mPopupTimer != nullptr) {
        mPopupTimer->Stop();
    }
    if (pnlCopyPopup != nullptr && !pnlCopyPopup->IsDisposed) {
        pnlCopyPopup->Visible = false;
    }
}

void DlgExportProgress::DrawCornerBrackets(Graphics^ g, System::Drawing::Rectangle rc, Color col, int len) {
    Pen pen(col, scast<float>((std::max)(1, S(2))));
    const int x0 = rc.Left, y0 = rc.Top, x1 = rc.Right - 1, y1 = rc.Bottom - 1;
    g->DrawLine(%pen, x0, y0, x0 + len, y0);
    g->DrawLine(%pen, x0, y0, x0, y0 + len);
    g->DrawLine(%pen, x1 - len, y0, x1, y0);
    g->DrawLine(%pen, x1, y0, x1, y0 + len);
    g->DrawLine(%pen, x0, y1, x0 + len, y1);
    g->DrawLine(%pen, x0, y1 - len, x0, y1);
    g->DrawLine(%pen, x1 - len, y1, x1, y1);
    g->DrawLine(%pen, x1, y1 - len, x1, y1);
}

void DlgExportProgress::DrawSaveStatusIcon(Graphics^ g, System::Drawing::Rectangle rc, Color tint, float alpha01, float angleDeg) {
    if (rc.Width <= 2 || rc.Height <= 2) return;
    const float clampedAlpha = Clamp(alpha01, 0.05f, 1.0f);
    const int sz = (std::min)(rc.Width, rc.Height);

    Bitmap^ saveBmp = MetroEXControls::MetroGameArtPack::GetSaveIcon(sz, tint);
    GraphicsState^ prevState = g->Save();
    try {
        g->SmoothingMode = SmoothingMode::HighQuality;
        g->InterpolationMode = InterpolationMode::HighQualityBicubic;

        const float cx = rc.X + rc.Width * 0.5f;
        const float cy = rc.Y + rc.Height * 0.5f;
        if (std::fabs(angleDeg) > 0.01f) {
            g->TranslateTransform(cx, cy);
            g->RotateTransform(angleDeg);
            g->TranslateTransform(-cx, -cy);
        }

        if (saveBmp != nullptr) {
            ImageAttributes ia;
            ColorMatrix cm;
            cm.Matrix00 = 1.0f;
            cm.Matrix11 = 1.0f;
            cm.Matrix22 = 1.0f;
            cm.Matrix33 = clampedAlpha;
            cm.Matrix44 = 1.0f;
            ia.SetColorMatrix(%cm, ColorMatrixFlag::Default, ColorAdjustType::Bitmap);
            System::Drawing::Rectangle dst(rc.X + (rc.Width - sz) / 2, rc.Y + (rc.Height - sz) / 2, sz, sz);
            g->DrawImage(saveBmp, dst, 0, 0, saveBmp->Width, saveBmp->Height, GraphicsUnit::Pixel, %ia);
        } else {
            // Crisp procedural fallback matching Metro ui_save concentric aperture ring
            Color c = Color::FromArgb(scast<int>(std::round(255.0f * clampedAlpha)), scast<int>(tint.R), scast<int>(tint.G), scast<int>(tint.B));
            Pen outerPen(c, (std::max)(1.5f, sz * 0.14f));
            Pen innerPen(c, (std::max)(1.0f, sz * 0.09f));
            SolidBrush dotBr(c);
            const float pad = sz * 0.12f;
            g->DrawEllipse(%outerPen, rc.X + pad, rc.Y + pad, sz - pad * 2.0f, sz - pad * 2.0f);
            const float midPad = sz * 0.30f;
            g->DrawArc(%innerPen, rc.X + midPad, rc.Y + midPad, sz - midPad * 2.0f, sz - midPad * 2.0f, 0.0f, 270.0f);
            const float dotR = sz * 0.13f;
            g->FillEllipse(%dotBr, cx - dotR, cy - dotR, dotR * 2.0f, dotR * 2.0f);
        }
    } finally {
        g->Restore(prevState);
    }
}

void DlgExportProgress::OnPaint(PaintEventArgs^ e) {
    this->DrawTerminalSurface(e->Graphics);
}

void DlgExportProgress::DrawTerminalBackdrop(Graphics^ g, int formW, int formH) {
    if (formW <= 0 || formH <= 0) return;

    // 1. Base charcoal background
    SolidBrush baseBr(MetroEXControls::MetroTheme::SurfaceBase);
    g->FillRectangle(%baseBr, 0, 0, formW, formH);

    // 2. Brightened atmospheric Metro tunnel map (ui_map) spanning the body below the header
    Bitmap^ mapWm = MetroEXControls::MetroGameArtPack::GetMapWatermarkArt();
    if (mapWm != nullptr && mapWm->Width > 0 && mapWm->Height > 0) {
        const int bodyY = mHeaderRect.Bottom;
        const int bodyH = (std::max)(1, formH - bodyY);
        const float scaleX = scast<float>(formW) / scast<float>(mapWm->Width);
        const float scaleY = scast<float>(bodyH) / scast<float>(mapWm->Height);
        const float coverScale = (std::max)(scaleX, scaleY);
        const int drawW = scast<int>(std::round(mapWm->Width * coverScale));
        const int drawH = scast<int>(std::round(mapWm->Height * coverScale));
        const int drawX = (formW - drawW) / 2;
        const int drawY = bodyY + (bodyH - drawH) / 2;

        GraphicsState^ st = g->Save();
        try {
            g->SetClip(System::Drawing::Rectangle(0, bodyY, formW, bodyH), CombineMode::Intersect);
            g->InterpolationMode = InterpolationMode::HighQualityBilinear;
            g->DrawImage(mapWm, System::Drawing::Rectangle(drawX, drawY, drawW, drawH));

            // Subtle warm top/bottom edge grounding while keeping center map bright & visible
            const int edgeH = (std::min)(S(38), bodyH / 3);
            if (edgeH > 4) {
                LinearGradientBrush topVig(
                    System::Drawing::Rectangle(0, bodyY, formW, edgeH),
                    Color::FromArgb(110, 12, 11, 10),
                    Color::FromArgb(0, 12, 11, 10),
                    LinearGradientMode::Vertical);
                g->FillRectangle(%topVig, 0, bodyY, formW, edgeH);

                LinearGradientBrush botVig(
                    System::Drawing::Rectangle(0, formH - edgeH, formW, edgeH),
                    Color::FromArgb(0, 12, 11, 10),
                    Color::FromArgb(135, 12, 11, 10),
                    LinearGradientMode::Vertical);
                g->FillRectangle(%botVig, 0, formH - edgeH, formW, edgeH);
            }
        } finally {
            g->Restore(st);
        }
    }
}

void DlgExportProgress::PaintBackdropForChild(Graphics^ g, System::Drawing::Rectangle) {
    this->DrawTerminalBackdrop(g, this->ClientSize.Width, this->ClientSize.Height);
}

void DlgExportProgress::DrawTerminalSurface(Graphics^ g) {
    const int w = this->ClientSize.Width;
    const int h = this->ClientSize.Height;
    if (w <= 0 || h <= 0) return;

    g->SmoothingMode = SmoothingMode::AntiAlias;
    g->TextRenderingHint = System::Drawing::Text::TextRenderingHint::ClearTypeGridFit;

    this->DrawTerminalBackdrop(g, w, h);

    // Resolve state colors & labels
    Color stCol = MetroEXControls::MetroTheme::AccentPrimary;
    Color stBg  = MetroEXControls::MetroTheme::SurfaceSelected;
    String^ stLabel = TUi(L"IN PROGRESS", L"В РАБОТЕ");
    String^ headerTitle = mOperationTitle;
    Color saveTint = Color::FromArgb(245, 242, 236); // White
    float saveAlpha = 1.0f;
    float saveAngle = 0.0f;

    const double elapsedMs = mStopwatch->Elapsed.TotalMilliseconds;
    switch (mState) {
        case ExportTerminalState::Pending:
            stCol = MetroEXControls::MetroTheme::TextPrimary;
            stBg = Color::FromArgb(30, 28, 24);
            stLabel = TUi(L"PENDING", L"ОЖИДАНИЕ");
            saveTint = Color::FromArgb(245, 242, 236); // Static white before start
            saveAlpha = 1.0f;
            saveAngle = 0.0f;
            break;
        case ExportTerminalState::Running:
            stCol = MetroEXControls::MetroTheme::AccentPrimary;
            stBg = MetroEXControls::MetroTheme::SurfaceSelected;
            stLabel = TUi(L"IN PROGRESS", L"В РАБОТЕ");
            saveTint = Color::White; // White + Metro slow_blinking_alpha + 25 deg/s rotation
            saveAlpha = EvalMetroSaveBlinkAlpha(elapsedMs);
            saveAngle = scast<float>(std::fmod((elapsedMs / 1000.0) * 25.0, 360.0));
            break;
        case ExportTerminalState::Cancelling:
            stCol = MetroEXControls::MetroTheme::StatusWarn;
            stBg = Color::FromArgb(52, 41, 18);
            stLabel = TUi(L"STOPPING", L"ОТМЕНА");
            saveTint = Color::White;
            saveAlpha = EvalMetroSaveBlinkAlpha(elapsedMs * 1.5);
            saveAngle = scast<float>(std::fmod((elapsedMs / 1000.0) * 25.0, 360.0));
            break;
        case ExportTerminalState::Done:
            stCol = MetroEXControls::MetroTheme::StatusOk;
            stBg = Color::FromArgb(26, 43, 24);
            stLabel = TUi(L"DONE", L"ГОТОВО");
            headerTitle = TUi(L"EXPORT COMPLETED", L"ЭКСПОРТ УСПЕШНО ЗАВЕРШЁН");
            saveTint = MetroEXControls::MetroTheme::StatusOk; // Solid green
            saveAlpha = 1.0f;
            saveAngle = 0.0f;
            break;
        case ExportTerminalState::Error:
            stCol = MetroEXControls::MetroTheme::StatusErr;
            stBg = Color::FromArgb(54, 23, 22);
            stLabel = TUi(L"ERROR", L"ОШИБКА");
            headerTitle = (mWrittenCount > 0)
                ? TUi(L"COMPLETED WITH ERRORS", L"ЗАВЕРШЕНО С ОШИБКАМИ")
                : TUi(L"EXPORT FAILED", L"ОШИБКА ЭКСПОРТА");
            saveTint = MetroEXControls::MetroTheme::StatusErr; // Solid red
            saveAlpha = 1.0f;
            saveAngle = 0.0f;
            break;
        case ExportTerminalState::Cancelled:
            stCol = MetroEXControls::MetroTheme::StatusErr;
            stBg = Color::FromArgb(54, 23, 22);
            stLabel = TUi(L"CANCELLED", L"ОТМЕНЕНО");
            headerTitle = TUi(L"EXPORT CANCELLED", L"ЭКСПОРТ ОТМЕНЁН");
            saveTint = MetroEXControls::MetroTheme::StatusErr; // Solid red (not completed)
            saveAlpha = 1.0f;
            saveAngle = 0.0f;
            break;
    }

    // 3. Steel Header Strip (ui_inventory) + left accent bar + Metro (M) + Title + Borderless Status Text (left) + 2x ui_save (right)
    MetroEXControls::MetroGameArtPack::DrawSteelHeader(g, mHeaderRect, MetroEXControls::MetroTheme::SurfacePanel, 0.22f);
    SolidBrush accentStripeBr(stCol);
    g->FillRectangle(%accentStripeBr, 0, mHeaderRect.Top, S(4), mHeaderRect.Height);

    const int pad = S(14);
    const int logoSz = S(28);
    int titleX = pad;
    Bitmap^ logoM = MetroEXControls::MetroGameArtPack::GetLogoM(logoSz);
    if (logoM != nullptr) {
        g->DrawImage(logoM, pad, mHeaderRect.Top + (mHeaderRect.Height - logoSz) / 2, logoSz, logoSz);
        titleX = pad + logoSz + S(10);
    }

    // Right side: NO box/rectangle — pure status label on the LEFT + 2x enlarged ui_save icon on the RIGHT,
    // mathematically centered on the exact same vertical axis (0.0px glyph-center alignment via GraphicsPath bounds!)
    const int saveIconSz = S(36);
    const int hdrCenterY = mHeaderRect.Top + mHeaderRect.Height / 2;
    mSaveIconRect = System::Drawing::Rectangle(w - pad - saveIconSz, hdrCenterY - saveIconSz / 2, saveIconSz, saveIconSz);
    this->DrawSaveStatusIcon(g, mSaveIconRect, saveTint, saveAlpha, saveAngle);

    float statusLeftEdge = scast<float>(mSaveIconRect.Left);
    {
        GraphicsPath gp;
        const float emPx = mFontDispMd->SizeInPoints * g->DpiY / 72.0f;
        gp.AddString(stLabel, mFontDispMd->FontFamily, scast<int>(mFontDispMd->Style), emPx,
                     PointF(0.0f, 0.0f), StringFormat::GenericTypographic);
        RectangleF gb = gp.GetBounds();
        const float iconMidY = mSaveIconRect.Y + mSaveIconRect.Height * 0.5f;
        const float glyphMidY = (gb.Top + gb.Bottom) * 0.5f;
        const float drawX = scast<float>(mSaveIconRect.Left - S(10)) - gb.Right;
        const float drawY = iconMidY - glyphMidY;
        statusLeftEdge = drawX + gb.Left;

        SolidBrush stTxtBr(stCol);
        g->DrawString(stLabel, mFontDispMd, %stTxtBr, PointF(drawX, drawY), StringFormat::GenericTypographic);
    }

    // Header Title (clickable route path is rendered transparently by lblExportRoutePath directly underneath)
    const int titleMaxW = (std::max)(80, scast<int>(std::floor(statusLeftEdge)) - titleX - S(12));
    System::Drawing::Rectangle titleRc(titleX, mHeaderRect.Top + S(7), titleMaxW, S(24));
    TextRenderer::DrawText(g, headerTitle, mFontDispLg, titleRc, MetroEXControls::MetroTheme::TextPrimary,
        TextFormatFlags::Left | TextFormatFlags::VerticalCenter | TextFormatFlags::EndEllipsis | TextFormatFlags::NoPadding);

    // Keep clickable route label width synced tightly so it never reaches the status text
    if (lblExportRoutePath && lblExportRoutePath->Width != titleMaxW) {
        lblExportRoutePath->Width = titleMaxW;
    }

    // Signature Metro 2033 Redux 1px crisp off-white hairline rule under header
    Pen hdrRulePen(Color::FromArgb(215, 210, 200), 1.0f);
    g->DrawLine(%hdrRulePen, pad, mHeaderRect.Bottom - 1, w - pad, mHeaderRect.Bottom - 1);

    // 4. Metro Route Node Stepper (4 stages)
    array<String^>^ stageLabels = gcnew array<String^>(4) {
        TUi(L"PREPARING",     L"ПОДГОТОВКА"),
        TUi(L"GEOMETRY",      L"ГЕОМЕТРИЯ"),
        TUi(L"TEXTURES / PBR",L"ТЕКСТУРЫ / PBR"),
        TUi(L"DONE",          L"ГОТОВО")
    };
    const int nodeY = mStepperRect.Top + S(14);
    const int stepMargin = S(46);
    const int spanW = (std::max)(120, mStepperRect.Width - stepMargin * 2);
    array<int>^ nodeXs = gcnew array<int>(4);
    for (int i = 0; i < 4; ++i) {
        nodeXs[i] = mStepperRect.Left + stepMargin + (spanW * i) / 3;
    }

    const int nodeR = S(7);
    const int innerR = S(3);
    const int rawStage = mActiveStage;
    const int curSt = Clamp(rawStage, 0, 4);

    // Track lines between nodes
    for (int i = 0; i < 3; ++i) {
        Color segCol = MetroEXControls::MetroTheme::BorderStrong;
        if (mState == ExportTerminalState::Done || i < curSt - 1) {
            segCol = MetroEXControls::MetroTheme::StatusOk;
        } else if (i == curSt - 1) {
            segCol = (mState == ExportTerminalState::Error || mState == ExportTerminalState::Cancelled)
                ? MetroEXControls::MetroTheme::StatusErr
                : ((mState == ExportTerminalState::Done) ? MetroEXControls::MetroTheme::StatusOk : MetroEXControls::MetroTheme::AccentPrimary);
        }
        Pen trackPen(segCol, scast<float>((std::max)(1, S(2))));
        g->DrawLine(%trackPen, nodeXs[i] + nodeR + S(2), nodeY, nodeXs[i + 1] - nodeR - S(2), nodeY);
    }

    // Nodes + stage labels
    for (int i = 0; i < 4; ++i) {
        const int nx = nodeXs[i];
        Color lblCol = MetroEXControls::MetroTheme::TextMuted;

        if (mState == ExportTerminalState::Done || i < curSt) {
            SolidBrush fillBr(Color::FromArgb(26, 43, 24));
            Pen ringPen(MetroEXControls::MetroTheme::StatusOk, scast<float>((std::max)(1, S(2))));
            SolidBrush coreBr(MetroEXControls::MetroTheme::StatusOk);
            g->FillEllipse(%fillBr, nx - nodeR, nodeY - nodeR, nodeR * 2, nodeR * 2);
            g->DrawEllipse(%ringPen, nx - nodeR, nodeY - nodeR, nodeR * 2, nodeR * 2);
            g->FillEllipse(%coreBr, nx - innerR, nodeY - innerR, innerR * 2, innerR * 2);
            lblCol = MetroEXControls::MetroTheme::TextPrimary;
        } else if (i == curSt) {
            const int haloR = nodeR + S(3);
            Pen haloPen(Color::FromArgb(115, scast<int>(stCol.R), scast<int>(stCol.G), scast<int>(stCol.B)), 1.0f);
            SolidBrush fillBr(stBg);
            Pen ringPen(stCol, scast<float>((std::max)(1, S(2))));
            SolidBrush coreBr(stCol);
            g->DrawEllipse(%haloPen, nx - haloR, nodeY - haloR, haloR * 2, haloR * 2);
            g->FillEllipse(%fillBr, nx - nodeR, nodeY - nodeR, nodeR * 2, nodeR * 2);
            g->DrawEllipse(%ringPen, nx - nodeR, nodeY - nodeR, nodeR * 2, nodeR * 2);
            g->FillEllipse(%coreBr, nx - innerR, nodeY - innerR, innerR * 2, innerR * 2);
            lblCol = stCol;
        } else {
            SolidBrush fillBr(MetroEXControls::MetroTheme::SurfaceInput);
            Pen ringPen(MetroEXControls::MetroTheme::BorderStrong, 1.0f);
            g->FillEllipse(%fillBr, nx - nodeR + 1, nodeY - nodeR + 1, (nodeR - 1) * 2, (nodeR - 1) * 2);
            g->DrawEllipse(%ringPen, nx - nodeR + 1, nodeY - nodeR + 1, (nodeR - 1) * 2, (nodeR - 1) * 2);
        }

        const int lblW = spanW / 3 + S(12);
        System::Drawing::Rectangle lblRc(nx - lblW / 2, nodeY + nodeR + S(4), lblW, S(18));
        TextRenderer::DrawText(g, stageLabels[i], mFontDispSm, lblRc, lblCol,
            TextFormatFlags::HorizontalCenter | TextFormatFlags::Top | TextFormatFlags::SingleLine | TextFormatFlags::NoPadding);
    }

    // 5. Progress Meter Card (translucent smoked glass with tactical corner brackets)
    SolidBrush cardBgBr(Color::FromArgb(178, 18, 16, 14));
    Pen cardBdrPen(Color::FromArgb(145, 96, 84, 68), 1.0f);
    g->FillRectangle(%cardBgBr, mCardRect);
    g->DrawRectangle(%cardBdrPen, mCardRect.X, mCardRect.Y, mCardRect.Width - 1, mCardRect.Height - 1);
    this->DrawCornerBrackets(g, mCardRect, stCol, S(8));

    const int cardPadX = S(12);
    const int nixColW = S(116);
    const int pctInt = Clamp(scast<int>(std::round(mDisplayPct)), 0, 100);

    // Current file / error summary line
    System::Drawing::Rectangle curItemRc(mCardRect.X + cardPadX, mCardRect.Y + S(9), mCardRect.Width - cardPadX * 2, S(20));
    Color curItemCol = (mState == ExportTerminalState::Error)
        ? MetroEXControls::MetroTheme::StatusErr
        : MetroEXControls::MetroTheme::TextPrimary;
    TextRenderer::DrawText(g, mCurrentItemText, mFontUiBold, curItemRc, curItemCol,
        TextFormatFlags::Left | TextFormatFlags::VerticalCenter | TextFormatFlags::EndEllipsis | TextFormatFlags::NoPadding);

    // Segmented tick bar + white diamond thumb ◆
    const int barX = mCardRect.X + cardPadX;
    const int barY = mCardRect.Y + S(36);
    const int barW = (std::max)(80, mCardRect.Width - cardPadX * 2 - nixColW - S(12));
    const int barH = S(20);
    System::Drawing::Rectangle barRc(barX, barY, barW, barH);

    SolidBrush barTrackBr(MetroEXControls::MetroTheme::SurfaceInput);
    Pen barBdrPen(MetroEXControls::MetroTheme::BorderStrong, 1.0f);
    g->FillRectangle(%barTrackBr, barRc);
    g->DrawRectangle(%barBdrPen, barRc.X, barRc.Y, barRc.Width - 1, barRc.Height - 1);

    const int numTicks = 40;
    const float innerX = scast<float>(barRc.X + S(3));
    const float innerW = scast<float>((std::max)(10, barRc.Width - S(6)));
    const float tickStep = innerW / scast<float>(numTicks);
    const float rawDispPct = mDisplayPct;
    const int litTicks = scast<int>(std::round(numTicks * Clamp(rawDispPct, 0.0f, 100.0f) / 100.0f));

    SolidBrush litBr(stCol);
    SolidBrush dimBr(Color::FromArgb(38, 34, 29));
    for (int t = 0; t < numTicks; ++t) {
        const int tx0 = scast<int>(std::floor(innerX + t * tickStep));
        const int tx1 = (std::max)(tx0 + 2, scast<int>(std::floor(innerX + (t + 1) * tickStep)) - 2);
        g->FillRectangle((t < litTicks) ? %litBr : %dimBr, tx0, barRc.Y + S(3), tx1 - tx0, barRc.Height - S(6));
    }

    if (pctInt > 0 && pctInt < 100) {
        const int dx = scast<int>(std::round(innerX + (litTicks * tickStep)));
        const int dy = barRc.Y + barRc.Height / 2;
        const int dRx = S(5);
        const int dRy = S(7);
        array<Point>^ diamond = gcnew array<Point>(4) {
            Point(dx, dy - dRy), Point(dx + dRx, dy), Point(dx, dy + dRy), Point(dx - dRx, dy)
        };
        SolidBrush diaBr(MetroEXControls::MetroTheme::TextPrimary);
        Pen diaPen(MetroEXControls::MetroTheme::SurfaceBase, 1.0f);
        g->FillPolygon(%diaBr, diamond);
        g->DrawPolygon(%diaPen, diamond);
    }

    // Right column: Nixie Percentage + Elapsed Timer
    const int nixX = mCardRect.Right - nixColW - S(6);
    const int nixDigitH = S(26);
    const int nixY = mCardRect.Y + S(31);
    Color nixTint = Color::Empty; // Default warm Nixie amber while running
    if (mState == ExportTerminalState::Done) {
        nixTint = MetroEXControls::MetroTheme::StatusOk;
    } else if (mState == ExportTerminalState::Error || mState == ExportTerminalState::Cancelled) {
        nixTint = MetroEXControls::MetroTheme::StatusErr;
    }

    String^ pctDigits = pctInt.ToString();
    Bitmap^ nixBmp = MetroEXControls::MetroGameArtPack::RenderNixieTextTinted(pctDigits, nixDigitH, nixTint);
    if (nixBmp != nullptr) {
        g->DrawImage(nixBmp, nixX, nixY, nixBmp->Width, nixBmp->Height);
        System::Drawing::Rectangle pctSymRc(nixX + nixBmp->Width + S(2), nixY + S(5), S(20), S(20));
        TextRenderer::DrawText(g, L"%", mFontDispMd, pctSymRc,
            nixTint.IsEmpty ? MetroEXControls::MetroTheme::AccentHover : nixTint,
            TextFormatFlags::Left | TextFormatFlags::VerticalCenter | TextFormatFlags::NoPadding);
    } else {
        System::Drawing::Rectangle pctTxtRc(nixX, nixY, nixColW - S(6), nixDigitH);
        TextRenderer::DrawText(g, pctDigits + L"%", mFontDispLg, pctTxtRc, stCol,
            TextFormatFlags::Left | TextFormatFlags::VerticalCenter | TextFormatFlags::NoPadding);
    }

    // Bottom metadata inside card: left file counter, right elapsed time
    System::Drawing::Rectangle cntRc(barX, mCardRect.Bottom - S(23), barW, S(18));
    TextRenderer::DrawText(g, mCounterText, mFontMono, cntRc, MetroEXControls::MetroTheme::TextSecondary,
        TextFormatFlags::Left | TextFormatFlags::VerticalCenter | TextFormatFlags::EndEllipsis | TextFormatFlags::NoPadding);

    const int totalSecs = scast<int>(mStopwatch->Elapsed.TotalSeconds);
    const int mm = (totalSecs / 60) % 100;
    const int ss = totalSecs % 60;
    String^ timerStr = String::Format(TUi(L"TIME  {0:D2}:{1:D2}", L"ВРЕМЯ  {0:D2}:{1:D2}"), mm, ss);
    System::Drawing::Rectangle timeRc(nixX, mCardRect.Bottom - S(23), nixColW, S(18));
    TextRenderer::DrawText(g, timerStr, mFontMono, timeRc, MetroEXControls::MetroTheme::TextMuted,
        TextFormatFlags::Left | TextFormatFlags::VerticalCenter | TextFormatFlags::NoPadding);

    // 6. Log Frame Box (translucent smoked header + 60% transparent TerminalLogPanel body)
    const int logHdrH = S(22);
    SolidBrush logHdrBr(Color::FromArgb(148, 22, 19, 16));
    Pen logBdrPen(Color::FromArgb(160, 102, 88, 72), 1.0f);
    Pen logDivPen(Color::FromArgb(135, 96, 84, 68), 1.0f);
    g->FillRectangle(%logHdrBr, mLogFrameRect.X + 1, mLogFrameRect.Y + 1, mLogFrameRect.Width - 2, logHdrH - 1);
    g->DrawLine(%logDivPen, mLogFrameRect.X + 1, mLogFrameRect.Y + logHdrH - 1, mLogFrameRect.Right - 2, mLogFrameRect.Y + logHdrH - 1);
    g->DrawRectangle(%logBdrPen, mLogFrameRect.X, mLogFrameRect.Y, mLogFrameRect.Width - 1, mLogFrameRect.Height - 1);

    String^ logCaption = TUi(L"OPERATION LOG  (SAVED TO _build\\logs\\)", L"ЖУРНАЛ ОПЕРАЦИИ  (СОХРАНЯЕТСЯ В _build\\logs\\)");
    System::Drawing::Rectangle logCapRc(mLogFrameRect.X + S(8), mLogFrameRect.Y + S(2), mLogFrameRect.Width - S(16), logHdrH - S(3));
    TextRenderer::DrawText(g, logCaption, mFontDispSm, logCapRc, Color::FromArgb(212, 202, 186),
        TextFormatFlags::Left | TextFormatFlags::VerticalCenter | TextFormatFlags::EndEllipsis | TextFormatFlags::NoPadding);

    // 7. Footer hairline rule + status hint
    Pen footRulePen(Color::FromArgb(140, 134, 124), 1.0f);
    g->DrawLine(%footRulePen, mFooterRect.Left, mFooterRect.Top + S(2), mFooterRect.Right, mFooterRect.Top + S(2));

    const bool running = (mState == ExportTerminalState::Pending ||
                          mState == ExportTerminalState::Running ||
                          mState == ExportTerminalState::Cancelling);
    if (running) {
        String^ hint = TUi(L"UI stays responsive · window will not freeze", L"Интерфейс активен · окно не блокируется");
        System::Drawing::Rectangle hintRc(mFooterRect.Left, mFooterRect.Top + S(8),
            (std::max)(60, btnExportCancel->Left - mFooterRect.Left - S(10)), mFooterRect.Height - S(10));
        TextRenderer::DrawText(g, hint, mFontUiSm, hintRc, MetroEXControls::MetroTheme::TextMuted,
            TextFormatFlags::Left | TextFormatFlags::VerticalCenter | TextFormatFlags::EndEllipsis | TextFormatFlags::NoPadding);
    }

    // Outer subtle border
    Pen outerPen(MetroEXControls::MetroTheme::BorderStrong, 1.0f);
    g->DrawRectangle(%outerPen, 0, 0, w - 1, h - 1);
}

} // namespace MetroEX
