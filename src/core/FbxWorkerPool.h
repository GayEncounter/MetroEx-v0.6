#pragma once
#include "mycommon.h"
#include "core/ExtractionService.h"
#include "metro/ModelExportOptions.h"
#include <atomic>
#include <functional>

class MetroModel;

namespace mex {

struct FbxAnimClipTask {
    size_t     motionIdx = kInvalidValue;
    int        faceFxAnimIdx = -1;          // >= 0: per-clip FaceFX index override (enables parallel FaceFX batches)
    int        partitionModeOverride = -1;  // -1 = inherit; >= 0 = AnimPartitionMode (e.g. DeltaRetargetFace for _face/)
    int        applyBaseFaceOverride = -1;  // -1 = inherit; 0 = force off (pure bind pose for shared library); 1 = force on
    fs::path   outPath;
    CharString displayName;
};

struct FbxModelExportTask {
    MyHandle            fileHandle = kInvalidHandle;
    CharString          vfsPath;
    fs::path            outPath;
    bool                saveLods = false;
    MyArray<CharString> sharedOpaqueAlphaKeys;
    MyArray<size_t>     embeddedMotionIndices;
};

struct FbxWorkerBatchResult {
    bool                ok = false;
    bool                cancelled = false;
    bool                usedOutOfProcessWorkers = false;
    size_t              workerProcessCount = 0;
    MyArray<fs::path>   writtenFiles;
    MyArray<CharString> errors;
    MyArray<CharString> skippedItems;
};

using FbxWorkerProgressFn = std::function<void(size_t done,
                                               size_t total,
                                               const CharString& detail,
                                               const CharString& logTag,
                                               const CharString& logMsg)>;

// Thresholds for automatically spawning isolated MetroEX.exe --export-worker child processes
static constexpr size_t kFbxAnimWorkerMinClips     = 16;
static constexpr size_t kFbxModelWorkerMinModels   = 6;
static constexpr size_t kFbxHeavyEmbeddedMinClips  = 64;
static constexpr size_t kFbxEmbeddedWarnMinClips   = 150;

// Locates MetroEX.exe (from either MetroEX.exe itself or sibling MetroEX.CoreTests.exe).
fs::path ResolveWorkerExecutablePath();

// High-speed separate-file animation batch exporter for ANY Dynamic model/skeleton.
// - Uses isolated multi-process MetroEX.exe --export-worker pool when tasks.size() >= kFbxAnimWorkerMinClips
//   (each worker owns its own libfbxsdk.dll + reusable FbxSkeletonAnimBatchSession + transient LoadMotionTransient).
// - Falls back seamlessly to in-process FbxSkeletonAnimBatchSession for small batches or single-thread mode.
// - Keeps all 6 FBX animation curves (TX/TY/TZ + RX/RY/RZ) and FbxAnimCurveFilterUnroll 100% untouched.
FbxWorkerBatchResult RunParallelFbxAnimBatch(MetroModel* model,
                                             const CharString& modelVfsPath,
                                             const MyArray<FbxAnimClipTask>& tasks,
                                             const size_t fbxOptions,
                                             const ModelExportOptions& baseModelOpts,
                                             const ExtractionOptions& opts,
                                             const FbxWorkerProgressFn& onProgress = nullptr);

// High-speed multi-model FBX exporter (Dynamic & Static models, with optional LODs / embedded animations).
// - Uses isolated multi-process MetroEX.exe --export-worker pool when tasks.size() >= kFbxModelWorkerMinModels.
// - Returns usedOutOfProcessWorkers=false when below threshold or single-thread mode (caller runs in-process).
FbxWorkerBatchResult RunParallelFbxModelBatch(const MyArray<FbxModelExportTask>& tasks,
                                              const ExtractionOptions& opts,
                                              const FbxWorkerProgressFn& onProgress = nullptr);

// Process-isolated exporter for heavy single-file multi-take FBX (>= kFbxHeavyEmbeddedMinClips embedded clips).
// - Runs SaveAsFBX inside a dedicated MetroEX.exe --export-worker child process with live progress streaming.
// - On user Cancel, terminates the child process via JobObject within ~150ms (bypassing Autodesk FBX SDK's
//   multi-minute O(N^2) mgr->Destroy() graph teardown on hundreds of thousands of FbxAnimCurve objects) and
//   removes any partial output .fbx file.
// - Returns usedOutOfProcessWorkers=false if below threshold or worker exe/VFS unavailable (caller runs in-process).
FbxWorkerBatchResult RunIsolatedHeavyEmbeddedFbx(const CharString& modelVfsPath,
                                                 const fs::path& outPath,
                                                 const size_t fbxOptions,
                                                 const ModelExportOptions& modelOpts,
                                                 const MyArray<size_t>& embeddedMotionIndices,
                                                 const ExtractionOptions& opts,
                                                 const FbxWorkerProgressFn& onProgress = nullptr);

// Entrypoint invoked by Application.cpp when launched with:
//   MetroEX.exe --export-worker --job <manifest.xml>
int RunFbxExportWorkerCli(const fs::path& manifestPath);

} // namespace mex
