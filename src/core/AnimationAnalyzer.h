#pragma once
#include "mycommon.h"
#include "metro/MetroTypes.h"
#include "metro/MetroPoseEvaluator.h"

class MetroModel;
class MetroSkeleton;
class MetroMotion;

namespace mex {

struct AnalysisThresholds {
    float rootTeleportMeters  = 0.18f;
    float boneTeleportMeters  = 0.25f;
    float faceOffsetWarnMm    = 5.0f;
    float stretchRatioWarn    = 0.25f;
    float rootAccelInfoMps2   = 8.0f;
    float sampleFps           = 30.0f;
};

struct AnalyzeOptions {
    AnimPartitionMode  partitionMode = AnimPartitionMode::AutoEngine;
    int                explicitPartitionIdx = -1;
    bool               evalDrivenBones = true;
    bool               lockRootMotion = false;
    RootMotionMode     rootMotionMode = RootMotionMode::RawInPlace;
    CharString         boneFilter;
    bool               includeFrames = false;
    CharString         jsonlOutPath;
    AnalysisThresholds thresholds;
};

struct BatchAuditOptions {
    AnimPartitionMode  partitionMode = AnimPartitionMode::AutoEngine;
    int                explicitPartitionIdx = -1;
    bool               evalDrivenBones = true;
    CharString         motionFilter;
    size_t             offset = 0;
    size_t             limit = 0; // 0 = all
    bool               onlyAnomalies = false;
    size_t             topK = 25;
    CharString         jsonlOutPath;
    AnalysisThresholds thresholds;
};

class AnimationAnalyzer {
public:
    static AnimPartitionMode ParsePartitionMode(const CharString& modeStr, const MetroSkeleton* skel, int& outExplicitIdx);
    static RootMotionMode    ParseRootMotionMode(const CharString& modeStr);
    static const char*       RootMotionModeToName(RootMotionMode mode);
    static uint32_t          ParseSectionMask(const CharString& sectionStr);

    static CharString AnalyzeAnimationJson(MetroModel* loadedModel, MyHandle modelHandle, size_t motionIdx, const AnalyzeOptions& opts);
    static CharString AuditModelAnimationsJson(MetroModel* loadedModel, MyHandle modelHandle, const BatchAuditOptions& opts);
    static CharString InspectBoneMetricsJson(MetroModel* loadedModel, MyHandle modelHandle,
                                             const EvaluatedPose* livePose, const EvaluatedPose* prevPose, float liveDt,
                                             const MetroMotion* activeMotion, int motionIdx, float timeSec,
                                             const CharString& boneFilter, uint32_t sectionMask,
                                             AnimPartitionMode partMode, int explicitPartIdx, bool evalDriven,
                                             const EvaluatedPose* prev2Pose = nullptr, float livePrevDt = 0.0f,
                                             RootMotionMode rootMode = RootMotionMode::RawInPlace);
    static CharString InspectFaceFXJson(MetroModel* loadedModel, MyHandle modelHandle,
                                        const CharString& explicitFaceFxVfsPath, const CharString& lang,
                                        const CharString& animFilter, size_t limit);
    static CharString CompareMotionSeamJson(MetroModel* loadedModel, MyHandle modelHandle,
                                            size_t motionIdxA, const CharString& sampleA,
                                            size_t motionIdxB, const CharString& sampleB,
                                            AnimPartitionMode partMode, int explicitPartIdx,
                                            bool evalDriven, bool compareOriginalVsPatched,
                                            size_t topBones = 10);
};

} // namespace mex
