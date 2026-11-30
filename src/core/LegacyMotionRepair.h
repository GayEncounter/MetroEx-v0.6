#pragma once
#include "mycommon.h"
#include "metro/MetroTypes.h"
#include "metro/MetroMotion.h"
#include <functional>
#include <unordered_map>

class MetroSkeleton;

namespace mex {

enum class LegacyRepairMode : uint8_t {
    ReduxSelfRepair     = 0, // Works 100% directly from open Metro 2033 Redux VFX (no 2010 files needed)
    Metro2033GoldMaster = 1  // Reads raw int16 triplets from Metro 2033 (2010) VFI/UPK or unpacked content_33 + fallback
};

struct LegacyBoneDeadzoneInfo {
    size_t      boneIdx = kInvalidValue;
    CharString  boneName;
    float       minAbsW = 1.0f;
    float       origMaxD2Deg = 0.0f;
    float       repairedMaxD2Deg = 0.0f;
    float       maxDeltaDeg = 0.0f;
    float       estimatedWobbleMm = 0.0f;
};

struct LegacyMotionDeadzoneDiag {
    MotionGeneration                generation = MotionGeneration::Unknown;
    bool                            isPatchedInOverlay = false;
    bool                            loadedFromPatchOverlay = false;
    bool                            hasDeadzone = false;
    size_t                          worstBoneIdx = kInvalidValue;
    CharString                      worstBoneName;
    float                           worstWJumpDeg = 0.0f;
    float                           repairedWJumpDeg = 0.0f;
    float                           estimatedFootWobbleMm = 0.0f;
    MyArray<LegacyBoneDeadzoneInfo> affectedBones;
};

struct LegacyVfsScanStats {
    size_t      totalMotions = 0;
    size_t      legacy30FpsCount = 0;
    size_t      native120FpsCount = 0;
    size_t      staticCount = 0;
    size_t      otherVersionCount = 0;
    size_t      deadzoneAffectedCount = 0;
    size_t      currentlyPatchedCount = 0;
    bool        overlayEnabled = false;
    CharString  overlayDir;
};

struct LegacyRepairConfig {
    LegacyRepairMode    mode = LegacyRepairMode::ReduxSelfRepair;
    fs::path            metro2033Path;          // Optional (required for Metro2033GoldMaster)
    fs::path            outputDir;              // Default: <ExeDir>\patches\m33_legacy_motions
    CharString          scopeFolder = "content\\motions\\";
    CharString          nameFilter;             // Optional substring filter (empty = all)
    bool                onlyDeadzoneAffected = true;
    bool                cleanRebuild = true;
    bool                activateOverlayOnSuccess = true;
    size_t              numThreads = 0;         // 0 = auto hardware_concurrency
};

struct LegacyRepairItemSummary {
    CharString  vfsPath;
    CharString  source;             // "m33_2010" or "redux_self_repair"
    size_t      repairedBoneCount = 0;
    CharString  worstBoneName;
    float       maxWobbleBeforeDeg = 0.0f;
    float       maxWobbleAfterDeg = 0.0f;
    float       roundTripMaxErrDeg = 0.0f;
};

struct LegacyRepairReport {
    bool        success = false;
    bool        cancelled = false;
    CharString  errorMessage;
    CharString  modeName;
    fs::path    outputDir;
    fs::path    metro2033Path;
    CharString  timestampUtc;

    size_t      totalMotionsScanned = 0;
    size_t      legacy30FpsFound = 0;
    size_t      native120FpsSkipped = 0;
    size_t      staticSkipped = 0;
    size_t      deadzoneAffectedFound = 0;
    size_t      repairedCount = 0;
    size_t      repairedFrom2010Count = 0;
    size_t      repairedFromReduxCount = 0;
    size_t      skippedCleanCount = 0;
    size_t      failedCount = 0;
    double      elapsedSeconds = 0.0;

    MyArray<LegacyRepairItemSummary> topImprovements;
};

struct LegacyPatchManifest {
    bool        exists = false;
    CharString  solverVersion;
    CharString  timestampUtc;
    CharString  modeName;
    CharString  metro2033Path;
    fs::path    patchDir;
    size_t      repairedCount = 0;
    size_t      repairedFrom2010Count = 0;
    size_t      repairedFromReduxCount = 0;
    size_t      fileCountOnDisk = 0;
};

struct LegacyRepairProgress {
    size_t      processed = 0;
    size_t      total = 0;
    size_t      repaired = 0;
    CharString  currentFile;
    CharString  stage;
};

using LegacyRepairProgressFn = std::function<void(const LegacyRepairProgress&)>;

// Default constants
static constexpr float kLegacy2010HalfLsb = 0.5f / 32767.0f;
static constexpr float kReduxM2HalfLsb    = 0.65f / 32767.0f;

// 1. Dead-zone diagnostic for a single loaded MetroMotion
LegacyMotionDeadzoneDiag AnalyzeLegacyMotionDeadzone(const MetroMotion& motion,
                                                     const MetroSkeleton* skeleton = nullptr);

// 2. Convex Box-Constrained +-h De-Quantization QP Solver (4A space (x,y,z,w))
//    Optional rawXyz4A: exact int16/32767 triplets from Metro 2033 (2010) before unit normalization.
//    Returns max angular change in degrees across all frames.
float RepairBoneQuaternionsBoxQP(const MyArray<vec4>& quats4A,
                                 const bool isLooped,
                                 const float halfLsb,
                                 MyArray<vec4>& outQuats4A,
                                 const MyArray<vec3>* rawXyz4A = nullptr,
                                 float* outOrigMaxD2Deg = nullptr,
                                 float* outFixedMaxD2Deg = nullptr);

// 3. Exact Tridiagonal Quadratic B-Spline Redux .m2 Re-Encoder (preserves all untouched bones, scales, locators, XForm, flags)
bool EncodeRepairedReduxM2(const BytesArray& origReduxM2,
                           const std::unordered_map<size_t, MyArray<vec4>>& repairedRot4AByBone,
                           BytesArray& outM2,
                           CharString& outError,
                           float* outRoundTripMaxErrDeg = nullptr);

// 4. Patch cache & batch orchestrator
class LegacyMotionPatchManager {
public:
    static fs::path     GetDefaultPatchDir(const fs::path& exeDir);
    static fs::path     GetExecutableDir();
    static CharString   RepairModeToName(const LegacyRepairMode mode);

    static bool         LoadManifest(const fs::path& patchDir, LegacyPatchManifest& outManifest);
    static bool         ActivateExistingPatchOverlay(const fs::path& patchDir, const bool enabled);
    static bool         DeletePatchCache(const fs::path& patchDir, CharString& outError);

    static bool         ScanCurrentVfsLegacyStats(LegacyVfsScanStats& outStats,
                                                  const CharString& scopeFolder = "content\\motions\\",
                                                  const bool scanDeadzones = true);

    static bool         RunBatchRepair(const LegacyRepairConfig& cfg,
                                       const LegacyRepairProgressFn& progressFn,
                                       const volatile bool* cancelFlag,
                                       LegacyRepairReport& outReport);

    static CharString   ReportToJson(const LegacyRepairReport& report);
    static CharString   StatusToJson(const LegacyPatchManifest& manifest, const LegacyVfsScanStats* scanStats = nullptr);
};

} // namespace mex
