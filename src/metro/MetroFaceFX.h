#pragma once
#include "MetroTypes.h"

class MetroSkeleton;

struct FaceFXBoneDelta {
    size_t skeletonBoneIdx = kInvalidValue;
    vec3   deltaPos = vec3(0.0f);
    quat   deltaRot = quat(1.0f, 0.0f, 0.0f, 0.0f);
    vec3   deltaScale = vec3(0.0f);
};

struct FaceFXAnimInfo {
    CharString groupName;
    CharString animName;
    float      startTime = 0.0f;
    float      endTime = 0.0f;
    size_t     numCurves = 0;
};

class MetroFaceFX {
public:
    MetroFaceFX();
    ~MetroFaceFX();

    bool LoadFromData(MemStream& stream, const CharString& sourceVfsPath = "");
    static MyHandle ResolveActorHandleForSkeleton(const MetroSkeleton* skeleton, const CharString& preferredLang = "", CharString* outVfsPath = nullptr);
    static bool FindAndLoadForSkeleton(const MetroSkeleton* skeleton, MetroFaceFX& outFaceFX, const CharString& preferredLang = "");
    static StringArray DiscoverAvailableLanguages(const MetroSkeleton* skeleton);
    static MyHandle ResolveAudioHandle(const CharString& groupName,
                                       const CharString& animName,
                                       const CharString& preferredLang,
                                       CharString* outResolvedPath = nullptr);
    static bool HasAudioInLang(const CharString& groupName,
                               const CharString& animName,
                               const CharString& lang);
    static void BatchQueryAudioInLang(const MetroFaceFX& fx,
                                      const CharString& lang,
                                      MyArray<bool>& outHasAudio);
    static void ClearAudioIndexCache();

    bool IsLoaded() const;
    const CharString& GetSourcePath() const;
    const CharString& GetActorName() const;
    size_t GetNumMasterBones() const;
    const CharString& GetMasterBoneName(size_t idx) const;

    size_t BindToSkeleton(const MetroSkeleton* skeleton);
    size_t GetMatchedBoneCount() const;

    size_t GetNumAnims() const;
    const FaceFXAnimInfo& GetAnimInfo(size_t flatAnimIdx) const;
    int FindAnim(const CharString& groupOrName) const;

    bool EvaluateAnim(size_t flatAnimIdx, float timeSec, MyArray<FaceFXBoneDelta>& outDeltas) const;

private:
    struct FxTransform {
        vec3 pos   = vec3(0.0f);
        quat rot   = quat(1.0f, 0.0f, 0.0f, 0.0f); // OC3 native (w, x, y, z)
        vec3 scale = vec3(1.0f);
    };

    struct FxBonePoseLink {
        uint32_t    nodeIndex = 0xFFFFFFFFu;
        FxTransform deltaTransform; // OC3 pre-subtracted delta (deltaRot = qPose * inv(qRef) - identity)
    };

    struct FxMasterBone {
        CharString              name;
        uint32_t                weightNodeIndex = 0xFFFFFFFFu;
        FxTransform             refTransform;
        float                   refWeight = 1.0f;
        MyArray<FxBonePoseLink> links;
        size_t                  skeletonBoneIdx = kInvalidValue;
    };

    struct FxGraphInputLink {
        uint32_t srcNodeIndex = 0;
        float    defaultVal   = 0.0f;
        int32_t  linkFnType   = 0;
        float    params[4]    = { 1.0f, 0.0f, 0.0f, 0.0f };
    };

    struct FxGraphNode {
        int32_t                   nodeType       = 0;
        float                     nodeMin        = 0.0f;
        float                     oneOverNodeMin = 0.0f;
        float                     nodeMax        = 1.0f;
        float                     oneOverNodeMax = 1.0f;
        int32_t                   inputOperation = 0;
        float                     defaultValue   = 0.0f;
        CharString                name;
        MyArray<FxGraphInputLink> inputLinks;
    };

    struct FxAnimKey {
        float time     = 0.0f;
        float value    = 0.0f;
        float slopeIn  = 0.0f;
        float slopeOut = 0.0f;
    };

    struct FxCurveDesc {
        int32_t  targetNodeIdx = -1;
        bool     isCompressed  = false;
        uint32_t dataOffset    = 0; // key index into mUncompressedKeys OR byte offset into mCompressedData
        uint32_t dataCount     = 0; // key count OR byte count
        float    minVal        = 0.0f;
        float    maxVal        = 0.0f;
        int32_t  startFrame    = 0;
    };

    struct FxEventDesc {
        int32_t targetAnimIdx  = -1;
        float   startTime      = 0.0f;
        float   magnitudeScale = 1.0f;
        float   durationScale  = 1.0f;
        float   blendIn        = 0.0f;
        float   blendOut       = 0.0f;
    };

    struct FxAnimData {
        uint32_t firstCurve = 0;
        uint32_t numCurves  = 0;
        uint32_t firstEvent = 0;
        uint32_t numEvents  = 0;
        float    frameRate  = 60.0f;
    };

private:
    void Clear();
    void AccumulateAnimCurves(size_t flatAnimIdx, float timeSec, float weight, int depth, MyArray<float>& nodeChannels) const;
    float EvalCurve(const FxCurveDesc& curve, float timeSec, float frameRate) const;

private:
    bool                    mLoaded;
    CharString              mSourcePath;
    CharString              mActorName;
    size_t                  mMatchedBoneCount;

    MyArray<FxMasterBone>   mMasterBones;
    MyArray<FxGraphNode>    mGraphNodes;
    MyArray<FaceFXAnimInfo> mAnimInfos;
    MyArray<FxAnimData>     mAnimData;

    // Flat arenas for compact storage & fast loading/destruction across 16,000+ clips
    MyArray<FxCurveDesc>    mCurves;
    MyArray<FxEventDesc>    mEvents;
    MyArray<FxAnimKey>      mUncompressedKeys;
    MyArray<uint8_t>        mCompressedData;
};
