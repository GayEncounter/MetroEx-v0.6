#pragma once
#include "mycommon.h"
#include "AppSession.h"
#include "mex_settings.h"
#include "metro/MetroTypes.h"
#include "metro/ModelExportOptions.h"
#include "metro/TextureMipPolicy.h"
#include "core/SceneExport.h"
#include <atomic>
#include <functional>

class MetroModel;
class MetroFaceFX;
struct EvaluatedPose;

namespace mex {

enum class ExtractionStage : int {
    Preparing  = 0,
    Geometry   = 1,
    Textures   = 2,
    Finalizing = 3
};

struct ExtractionProgressEvent {
    size_t          current = 0;
    size_t          total = 0;
    float           progressOverridePct = -1.0f; // optional smooth [0..100] progress (preserves integer current/total counters)
    ExtractionStage stage = ExtractionStage::Preparing;
    CharString      itemLabel;
    CharString      logTag;
    CharString      logMessage;
    LogLevel        logLevel = LogLevel::Info;
};

using ExtractionProgressFn = std::function<bool(size_t current, size_t total, const CharString& itemPath)>;
using ExtractionEventFn    = std::function<bool(const ExtractionProgressEvent& ev)>;

struct ExtractionOptions {
    MyHandle        file = kInvalidHandle;
    MetroAssetType  type = MetroAssetType::Unknown;

    size_t          customOffset = kInvalidValue;
    size_t          customLength = kInvalidValue;
    CharString      customFileName;

    // models
    bool                mdlSaveAsObj = false;
    bool                mdlSaveAsFbx = true;
    bool                mdlSaveWithAnims = true;
    bool                mdlAnimsSeparate = false;
    bool                mdlSaveWithTextures = true;
    bool                mdlExcludeCollision = true;
    bool                mdlSaveSurfaceSet = false;
    bool                mdlSaveLods = false;
    ModelScaleMode      mdlScaleMode = ModelScaleMode::Meters;
    bool                mdlRelativeTexPaths = true;
    bool                mdlExportLocators = true;
    bool                mdlExportUv1AndVao = true;
    bool                mdlBakePoseToObj = false;
    bool                mdlApplyBaseFacePose = true;
    const EvaluatedPose* mdlBakedPose = nullptr; // runtime-only, optional active viewport pose for OBJ

    // textures
    bool                txUseBC3 = false;
    bool                txSaveAsDds = false;
    bool                txSaveAsTga = true;
    bool                txSaveAsPng = false;
    bool                txExportAllMips = false;
    bool                txExportSelectedMipOnly = false;
    bool                txExportFallbackLowerMip = true;
    BumpExportMode      txBumpMode = BumpExportMode::NormalAndPbr;
    NormalMapConvention txNormalConvention = NormalMapConvention::OpenGL;
    RoughnessFormula    txRoughnessFormula = RoughnessFormula::PbrCalibrated;
    int                 txNormalStrengthPct = 100;
    bool                txPbrRoughness = true;
    bool                txPbrSpecular = true;
    bool                txPbrHeight = true;
    TextureMipPolicy    txMipPolicy;

    // sounds
    bool               sndSaveAsOgg = true;
    bool               sndSaveAsWav = false;
    SoundExportOptions sndWavOptions;

    // batch & folder extraction
    bool                  batch = false;
    bool                  raw = false;
    bool                  rawExportIncludeTextures = true;
    bool                  folderSkipAuxMeshFiles = true;
    FolderAttachmentsMode folderAttachmentsMode = FolderAttachmentsMode::Off;
    bool                  hasViewportAttachmentSnapshot = false; // runtime-only: true when exporting currently open model with viewport modules
    MyHandle              viewportAttachmentHostHandle = kInvalidHandle; // runtime-only: model handle matching viewportActiveAttachmentIds (or kInvalidHandle for explicit override)
    MyArray<CharString>   viewportActiveAttachmentIds;           // runtime-only: active module IDs from viewport for ViewportOrDefault mode
    bool                  preserveArchivePaths = false;
    int                   exportMaxThreads = 0; // 0 = Auto (cores - 1 in-process, cores/2 FBX workers); 1 = single-threaded

    // animations & FaceFX (Stage 4)
    AnimSelectionPolicy   animSelectionPolicy = AnimSelectionPolicy::SkeletonProfile;
    AnimClipContentFilter animClipContentFilter = AnimClipContentFilter::All;
    AnimPackagingMode     animPackagingMode = AnimPackagingMode::EmbeddedInModelFbx;
    size_t                animAutoAllMaxThreshold = 150;
    bool                  folderDeduplicateSkeletonAnims = true;
    bool                  animInheritViewportLayers = true;
    AnimLayerExportConfig animLayers;
    fs::path              sharedAnimsRootOverride;           // runtime-only: <ExportRoot> for single-model preserveArchivePaths dedup
    MyArray<size_t>       explicitMotionIndices;             // runtime-only explicit per-model selection
    size_t                activeViewportMotionIdx = kInvalidValue; // runtime-only active viewport motion
    MyArray<size_t>       inspectorFilteredMotionIndices;    // runtime-only filtered list from Motions inspector
    const MetroFaceFX*    runtimeFaceFX = nullptr;           // runtime-only already-loaded FaceFX

    // runtime-only rich progress & cooperative cancellation (ignored by settings serialization)
    ExtractionEventFn           progressEventCb = nullptr;
    const std::atomic<bool>*    cancelFlag = nullptr;

    static ExtractionOptions FromSettings(const MEXSettings& s);
};

struct MotionBatchExportSpec {
    MyArray<size_t>       motionIndices;           // 1..N body motions (may be empty if animLayers.faceFxStandalone)
    MyArray<int>          faceFxAnimIndices;       // 1..N FaceFX animation indices (overrides single animLayers.faceFxAnimIdx when non-empty)
    AnimLayerExportConfig animLayers;
    const MetroFaceFX*    runtimeFaceFX = nullptr; // optional pre-loaded FaceFX
    CharString            fileNamePrefix;          // optional "<prefix>@" prefix for multi-file folder export
    bool                  includeMesh = false;     // false = skeleton + anim only; true = mesh + skeleton + anim
    bool                  saveTextures = false;    // export model PBR textures when includeMesh == true
    bool                  separateFiles = true;    // true = one FBX per clip; false = single multi-take FBX
    bool                  exportFaceFxAudio = false; // save companion voice audio (.ogg/.wav) next to FaceFX FBX
    bool                  exportAsSharedSkeletonLibrary = false; // write pure-bind-pose body -> _anims_<skel>/ and DeltaRetargetFace -> _face/
    bool                  skipExistingSharedClips = true;        // skip clips already present on disk in shared library
};

struct ExtractionResult {
    bool                ok = false;
    bool                cancelled = false;
    CharString          error;
    MyArray<CharString> errors;
    MyArray<CharString> warnings;
    MyArray<CharString> skippedItems;
    MyArray<fs::path>   writtenFiles;
    size_t              filesProcessed = 0;
    size_t              skippedCount = 0;
    fs::path            logFilePath;
};

class ExtractionService {
public:
    static CharString       FormatOptionsAuditSummary(const ExtractionOptions& opts);
    static CharString       MakeFileOutputName(MyHandle file, const ExtractionOptions& opts);
    static fs::path         ResolveArchiveRelativeModelPath(const fs::path& rootFolder, MyHandle file, const ExtractionOptions& opts);
    static ExtractionResult ExtractRawFile(const ExtractionOptions& opts, const fs::path& outPath);
    static ExtractionResult ExtractTexture(const ExtractionOptions& opts, const fs::path& outPath);
    static ExtractionResult ExtractSurfaceSet(const ExtractionOptions& opts,
                                              const MetroSurfaceDescription& surface,
                                              const fs::path& outFolder);
    static ExtractionResult ExtractModel(const ExtractionOptions& opts, const fs::path& outPath);
    static ExtractionResult ExtractViewportScene(const SceneExportSpec& spec,
                                                 const ExtractionOptions& opts,
                                                 const fs::path& outPath);
    static ExtractionResult ExtractModelTextures(const MetroModel* model,
                                                 const ExtractionOptions& opts,
                                                 const fs::path& outFolder);
    static ExtractionResult ExtractMotion(MetroModel* model,
                                          size_t motionIdx,
                                          const fs::path& outPath,
                                          const ModelExportOptions* overrideOpts = nullptr,
                                          const ExtractionEventFn& progressEventCb = nullptr,
                                          const std::atomic<bool>* cancelFlag = nullptr);
    static ExtractionResult ExtractMotionsBatch(MetroModel* model,
                                                const MotionBatchExportSpec& spec,
                                                const ExtractionOptions& opts,
                                                const fs::path& outPathOrFolder);
    static MyArray<size_t>  ResolveModelMotionIndices(const MetroModel* mdl,
                                                      const ExtractionOptions& opts,
                                                      bool* outNeedsPromptOrSkipped = nullptr,
                                                      CharString* outReason = nullptr);
    static ExtractionResult ExtractSound(const ExtractionOptions& opts, const fs::path& outPath);
    static ExtractionResult ExtractLocalization(const ExtractionOptions& opts, const fs::path& outPath);
    static ExtractionResult ExtractFolder(const ExtractionOptions& opts,
                                          const fs::path& outFolder,
                                          ExtractionProgressFn progressCb = nullptr);
    static ExtractionResult ExtractFileList(const MyArray<MyHandle>& files,
                                            const ExtractionOptions& opts,
                                            const fs::path& outFolder,
                                            ExtractionProgressFn progressCb = nullptr);

    // Fast pre-flight check (<15ms) for interactive UI guard: returns true if exporting the given
    // model/folder/file-list in EmbeddedInModelFbx mode would bake > kFbxEmbeddedWarnMinClips clips
    // into a single multi-take FBX file.
    static bool             EstimateEmbeddedAnimRisk(const MyArray<MyHandle>& rootsOrFiles,
                                                     const ExtractionOptions& opts,
                                                     const MetroModel* preloadedModel,
                                                     MyHandle preloadedHandle,
                                                     size_t& outMaxClips,
                                                     size_t& outTotalModelCount,
                                                     CharString& outSampleModel);

public:
    struct DiffuseExportIntent {
        bool  usedByOpaque       = false;
        bool  usedByAlpha        = false;
        bool  isGasmaskGlass     = false;
        bool  isGlass            = false;
        bool  isBlendedEnvNofade = false;
        float glassOpacity       = 0.42f;
        int   fxAlphaMode        = 0;
        float fxAvgUv1X          = 0.0f;
    };

private:
    static ExtractionResult ExtractModelInternal(const ExtractionOptions& opts,
                                                 const fs::path& outPath,
                                                 const MyArray<CharString>* extraSharedOpaqueAlphaKeys,
                                                 const MyDict<CharString, DiffuseExportIntent>* folderCombinedIntents,
                                                 MyArray<CharString>* folderDedupKeys,
                                                 MyArray<CharString>* folderExportedSkelKeys = nullptr,
                                                 const fs::path* folderSharedAnimsRoot = nullptr);
    static void             ExportModelAttachmentsSubfolder(MyHandle hostModelHandle,
                                                            const fs::path& hostModelOutPath,
                                                            const ExtractionOptions& baseOpts,
                                                            ExtractionResult& acc);
    static void             TextureSaveHelper(const fs::path& folderPath,
                                              const ExtractionOptions& opts,
                                              const CharString& name,
                                              const bool forceTgaFormat,
                                              const size_t inheritedOverrideDim,
                                              MyArray<fs::path>& writtenFiles,
                                              const bool referencedAsBump = false,
                                              const bool skipSyntheticNormal = false,
                                              const bool stripAlpha = false);
    static bool             ExtractFolderRecursive(const ExtractionOptions& opts,
                                                   MyHandle folder,
                                                   const fs::path& outPath,
                                                   size_t& progress,
                                                   size_t totalFiles,
                                                   ExtractionProgressFn& progressCb,
                                                   ExtractionResult& acc,
                                                   MyArray<CharString>& seenTextureKeys,
                                                   MyArray<CharString>& folderExportedSkelKeys,
                                                   const fs::path& folderSharedAnimsRoot);
};

} // namespace mex
