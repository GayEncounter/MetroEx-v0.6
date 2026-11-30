#pragma once
#include "MetroTypes.h"

class MetroModel;
class MetroSkeleton;
class MetroMotion;
class MetroFaceFX;

enum class AnimPartitionMode : int {
    AutoEngine        = 0,
    AllRaw            = 1,
    DeltaRetargetFace = 2,
    ExplicitPartition = 3
};

enum class RootMotionMode : int {
    RawInPlace     = 0,
    LockPosAndTilt = 1,
    LockPosOnly    = 2,
    ApplyXForm     = 3
};

struct PoseEvalOptions {
    AnimPartitionMode  partitionMode = AnimPartitionMode::AutoEngine;
    int                explicitPartitionIdx = -1;
    bool               lockRootMotion = false;
    RootMotionMode     rootMotionMode = RootMotionMode::RawInPlace;
    bool               evalDrivenBones = true;
    const MetroMotion* baseFaceMotion = nullptr;
    float              baseFaceTimeSec = 0.0f;
    const MetroMotion* deltaBaseMotion = nullptr;
    float              deltaBaseTimeSec = 0.0f;
    const MetroMotion* faceDeltaMotion = nullptr;
    float              faceDeltaTimeSec = 0.0f;
    const MetroFaceFX* faceFX = nullptr;
    int                faceFxAnimIdx = -1;
    float              faceFxTimeSec = 0.0f;
    float              faceFxWeight = 1.0f;
    bool               faceFxIncludeHeadBone = true;
};

struct EvaluatedPose {
    static const size_t kMaxBones = 256;

    size_t numBones = 0;
    vec3   localPos[kMaxBones];
    quat   localRot[kMaxBones];
    vec3   localScale[kMaxBones];
    mat4   worldPose[kMaxBones];
    mat4   skinMatrices[kMaxBones];
    bool   boneDrivenByMotion[kMaxBones];
    bool   boneMaskedByPartition[kMaxBones];
    bool   boneDrivenByBaseFace[kMaxBones];
    bool   boneDrivenByFaceDelta[kMaxBones];
    bool   boneDrivenByProcedural[kMaxBones];
    bool   boneDrivenByFaceFX[kMaxBones];
    int    resolvedPartitionIdx = -1;
    CharString resolvedPartitionName;
    vec3   xformPos = vec3(0.0f);
    quat   xformRot = quat(1.0f, 0.0f, 0.0f, 0.0f);
    bool   xformApplied = false;
    MyArray<mat4> auxWorldPose;
    MyArray<mat4> locatorWorldPose;

    EvaluatedPose() {
        for (size_t i = 0; i < kMaxBones; ++i) {
            localPos[i] = vec3(0.0f);
            localRot[i] = quat(1.0f, 0.0f, 0.0f, 0.0f);
            localScale[i] = vec3(1.0f);
            worldPose[i] = MatIdentity;
            skinMatrices[i] = MatIdentity;
            boneDrivenByMotion[i] = false;
            boneMaskedByPartition[i] = false;
            boneDrivenByBaseFace[i] = false;
            boneDrivenByFaceDelta[i] = false;
            boneDrivenByProcedural[i] = false;
            boneDrivenByFaceFX[i] = false;
        }
    }
};

class MetroPoseEvaluator {
public:
    static void EvaluateBindPose(const MetroSkeleton* skeleton, EvaluatedPose& outPose);
    static void EvaluatePose(const MetroSkeleton* skeleton,
                             const MetroMotion* motion,
                             float timeSec,
                             const PoseEvalOptions& opts,
                             EvaluatedPose& outPose);
    static int  ResolveAutoPartition(const MetroSkeleton* skeleton, const MetroMotion* motion);
    static RootMotionMode ResolveEffectiveRootMode(const PoseEvalOptions& opts);
    static void EvaluateDrivenBones(const MetroSkeleton* skeleton, EvaluatedPose& pose);
    static void ApplyFaceFXLayer(const MetroSkeleton* skeleton, const PoseEvalOptions& opts, EvaluatedPose& pose);
    static void RebuildWorldAndSkinMatrices(const MetroSkeleton* skeleton, EvaluatedPose& pose);

    // Shared 4A Engine gameplay layering helpers (used identically by RenderPanel, MetroModel FBX, and SceneExport)
    static const MetroMotion* ResolveHudDeltaBaseMotion(MetroModel* mdl, const MetroMotion* deltaMot);
    static void ApplyWeaponAuxPartitionOverlay(MetroModel* mdl,
                                               const MetroMotion* mainMot,
                                               float animTime,
                                               const PoseEvalOptions& baseOpts,
                                               EvaluatedPose& dstPose);
};
