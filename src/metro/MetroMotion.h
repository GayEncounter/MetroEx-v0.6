#pragma once
#include "MetroTypes.h"

enum class AttribCurveType : uint8_t {
    Invalid        = 0,
    Uncompressed   = 1,
    OneValue       = 2,
    Unknown_3      = 3,
    CompressedPos  = 4,
    CompressedQuat = 5,
    Unknown_6      = 6,
    Empty          = 7
};

enum class MotionGeneration : uint8_t {
    Unknown      = 0,
    Static       = 1, // <= 1 frame or only OneValue/Empty curves
    Legacy30Fps  = 2, // Metro 2033 (2010): maxT*30 - (N-1) < 0.375
    Native120Fps = 3  // Last Light / Redux: maxT*30 - (N-1) >= 0.375
};

struct AttributeCurve {
    struct AttribPoint {
        float time;
        vec4  value;
    };

    AttribCurveType      type = AttribCurveType::Empty;
    uint8_t              degree = 0;
    uint8_t              dimension = 0;
    uint8_t              flags = 0;
    uint16_t             rawMinU16[3] = { 0, 0, 0 };
    uint16_t             rawMaxU16[3] = { 0, 0, 0 };
    bool                 hadU16Above32767 = false;
    MyArray<AttribPoint> points;

    bool IsEmpty() const { return type == AttribCurveType::Empty || points.empty(); }
};

class MetroMotion {
public:
    static const size_t kFrameRate = 30;
    static const size_t kMVersionRedux = 0xF;
public:
    MetroMotion(const CharString& name = "");
    ~MetroMotion();

    bool                    LoadHeader(MemStream& stream);
    bool                    LoadFromData(MemStream& stream);

    const CharString&       GetName() const;

    size_t                  GetVersion() const;
    size_t                  GetBonesCRC() const;
    size_t                  GetNumBones() const;
    size_t                  GetNumLocators() const;
    size_t                  GetNumFrames() const;
    float                   GetSpeed() const;
    float                   GetAccrue() const;
    float                   GetFalloff() const;
    size_t                  GetJumpFrame() const;
    size_t                  GetLandFrame() const;
    float                   GetMotionTimeInSeconds() const;
    float                   GetLoopCycleDurationInSeconds() const;
    bool                    HasLoopWrapInterval() const;
    float                   GetHeaderDurationInSeconds() const;
    float                   GetCurveMaxTimeInSeconds() const;

    MotionGeneration        GetGeneration() const;
    bool                    IsLegacy30Fps() const;
    bool                    IsLoadedFromPatchOverlay() const;
    void                    SetLoadedFromPatchOverlay(const bool fromOverlay);
    static MotionGeneration ClassifyGeneration(const size_t version, const size_t numFrames, const float curveMaxTimeSec);
    static const char*      MotionGenerationToName(const MotionGeneration gen);

    const Bitset128&        GetAffectedBonesRedux() const;
    const Bitset128&        GetHighQualityBonesRedux() const;
    const Bitset256&        GetHeaderBonesMask() const;
    uint16_t                GetHeaderNumLocators() const;
    uint16_t                GetHeaderNumXforms() const;

    size_t                  GetFlags() const;
    bool                    IsDeltaMotion() const;
    bool                    IsLoopedMotion() const;
    bool                    IsXFormMotion() const;
    bool                    HasXFormCurve() const;
    bool                    HasXFormRotationCurve() const;
    bool                    HasXFormPositionCurve() const;
    bool                    HasXFormScaleCurve() const;
    bool                    HasAffectedMaskMismatch() const;

    const AttributeCurve*   GetXFormRotationCurve() const;
    const AttributeCurve*   GetXFormPositionCurve() const;
    const AttributeCurve*   GetXFormScaleCurve() const;

    quat                    SampleXFormRotation(const float timeSec, const quat& defaultRot = quat(1.0f, 0.0f, 0.0f, 0.0f)) const;
    vec3                    SampleXFormPosition(const float timeSec, const vec3& defaultPos = vec3(0.0f)) const;
    vec3                    SampleXFormScale(const float timeSec, const vec3& defaultScale = vec3(1.0f)) const;

    bool                    IsBoneAnimated(const size_t boneIdx) const;
    bool                    HasRotationCurve(const size_t boneIdx) const;
    bool                    HasPositionCurve(const size_t boneIdx) const;
    bool                    HasScaleCurve(const size_t boneIdx) const;

    const AttributeCurve*   GetRotationCurve(const size_t boneIdx) const;
    const AttributeCurve*   GetPositionCurve(const size_t boneIdx) const;
    const AttributeCurve*   GetScaleCurve(const size_t boneIdx) const;

    quat                    SampleBoneRotation(const size_t boneIdx, const float timeSec, const quat& defaultRot) const;
    vec3                    SampleBonePosition(const size_t boneIdx, const float timeSec, const vec3& defaultPos) const;
    vec3                    SampleBoneScale(const size_t boneIdx, const float timeSec, const vec3& defaultScale = vec3(1.0f)) const;

    quat                    GetBoneRotation(const size_t boneIdx, const size_t key) const;
    vec3                    GetBonePosition(const size_t boneIdx, const size_t key) const;
    vec3                    GetBoneScale(const size_t boneIdx, const size_t key) const;

//private:
    bool                    LoadInternal();
    void                    ReadAttributeCurve(const uint8_t* curveData, AttributeCurve& curve, const size_t attribSize, bool disableBSwap, size_t maxCurveBytes = kInvalidValue);

//private:
    CharString              mName;

    // header
    size_t                  mVersion;
    size_t                  mBonesCRC;
    size_t                  mNumBones;
    size_t                  mNumLocators;
    // info
    size_t                  mFlags;
    float                   mSpeed;
    float                   mAccrue;
    float                   mFalloff;
    size_t                  mNumFrames;
    size_t                  mJumpFrame;
    size_t                  mLandFrame;
    Bitset256               mAffectedBones;
    Bitset128               mAffectedBones_Redux;
    size_t                  mMotionsDataSize;
    size_t                  mMotionsOffsetsSize;
    Bitset256               mHighQualityBones;
    Bitset128               mHighQualityBones_Redux;
    Bitset256               mHeaderBonesMask;
    uint16_t                mHeaderNumLocators;
    uint16_t                mHeaderNumXforms;
    bool                    mHasAffectedMaskMismatch;
    float                   mCurveMaxTimeSec;
    MotionGeneration        mGeneration;
    bool                    mLoadedFromPatchOverlay;
    // data
    BytesArray              mMotionsData;
    // curves
    MyArray<AttributeCurve> mBonesRotations;
    MyArray<AttributeCurve> mBonesPositions;
    MyArray<AttributeCurve> mBonesScales;
    AttributeCurve          mXFormRotation;
    AttributeCurve          mXFormPosition;
    AttributeCurve          mXFormScale;
};
