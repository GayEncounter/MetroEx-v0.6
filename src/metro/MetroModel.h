#pragma once
#include "MetroTypes.h"
#include "ModelExportOptions.h"
#include <memory>

class MetroSkeleton;
class MetroMotion;
enum class MotionGeneration : uint8_t;

struct MetroMotionSubst {
    CharString source;
    CharString target;
};

enum class MetroMotionCategory : uint8_t {
    Body               = 0,
    FaceModelNative    = 1,
    FaceDelta          = 2,
    FaceOtherCharacter = 3
};

struct MetroShaderMaterialClass {
    int  alphaMode      = 0;     // 0=Opaque, 1=AlphaTest, 2=AlphaBlend(Reticle), 3=GlassEnv, 4=GlassDistort, 5=Additive, 6=SelfLit, 9=Invisible/Aura, 11..18=FX, 19=LitAlphaBlend
    int  blendMode      = 0;     // 0=OpaquePass, 1=AdditivePass, 2=AlphaBlendPass
    bool isEyeAdd       = false;
    bool isGasmaskGlass = false;
    float opacity       = 1.0f;
};

class MetroModel {
public:
    static const size_t FBX_Export_None             = 0;
    static const size_t FBX_Export_Mesh             = 1;
    static const size_t FBX_Export_Skeleton         = 2;
    static const size_t FBX_Export_Animation        = 4;
    static const size_t FBX_Export_ExcludeCollision = 8;

    static const size_t kMetroModelMaxLods          = 2;

public:
    MetroModel();
    ~MetroModel();

    bool                    LoadFromData(MemStream& stream, const size_t fileIdx);
    bool                    SaveAsOBJ(const fs::path& filePath, const bool excludeCollision);
    bool                    SaveAsOBJ(const fs::path& filePath, const ModelExportOptions& exportOpts);
    bool                    SaveAsFBX(const fs::path& filePath, const size_t options, const size_t motionIdx = kInvalidValue);
    bool                    SaveAsFBX(const fs::path& filePath, const size_t options, const ModelExportOptions& exportOpts, const size_t motionIdx = kInvalidValue);

    bool                    IsAnimated() const;
    bool                    HasLodModel(const size_t lodId) const;
    const AABBox&           GetBBox() const;
    const vec4&             GetBSphere() const;
    size_t                  GetNumMeshes() const;
    const MetroMesh*        GetMesh(const size_t idx) const;
    bool                    HasRenderableMeshes(const bool excludeCollision) const;

    const CharString&       GetSkeletonPath() const;
    const MetroSkeleton*    GetSkeleton() const;
    MetroModel*             GetLodModel(const size_t lodId) const;
    size_t                  GetNumMotions() const;
    CharString              GetMotionName(const size_t idx) const;
    const CharString&       GetMotionPath(const size_t idx) const;
    MyHandle                GetMotionFileHandle(const size_t idx) const;
    float                   GetMotionDuration(const size_t idx) const;
    uint32_t                GetMotionFlags(const size_t idx) const;
    bool                    IsMotionDelta(const size_t idx) const;
    MetroMotionCategory     GetMotionCategory(const size_t idx) const;
    MotionGeneration        GetMotionGeneration(const size_t idx) const;
    bool                    IsMotionPatched(const size_t idx) const;
    bool                    IsMotionLoadedFromPatchOverlay(const size_t idx) const;
    const MetroMotion*      GetMotion(const size_t idx);
    std::unique_ptr<MetroMotion> LoadMotionTransient(const size_t idx) const;
    void                    RefreshPatchOverlayState();
    void                    InvalidateMotionCache();

    const MyArray<MetroMotionSubst>& GetMotionSubsts() const;
    CharString              ResolveMotionSubst(const CharString& sourceName) const;
    size_t                  FindMotionByName(const CharString& name) const;
    size_t                  ResolveMotionSubstIndex(const size_t motionIdx) const;
    size_t                  GetDefaultFaceIdleMotionIdx() const;
    size_t                  GetFaceDeltaMotionIdx() const;

    static bool             IsFacialMotionName(const CharString& name, const CharString& path = kEmptyString);
    static const char*      MotionCategoryToName(MetroMotionCategory cat);
    static bool             ParseMotionSubsts(MemStream& stream, MyArray<MetroMotionSubst>& outSubsts);
    static bool             IsGasmaskPackedGlassTexture(const CharString& textureName);
    static MetroShaderMaterialClass ClassifyShaderMaterial(const CharString& shaderName,
                                                           const CharString& textureName = CharString());

    const CharString&       GetComment() const;
    const StringArray&      GetMissingMeshLinks() const;

private:
    void                    ReadSubChunks(MemStream& stream);
    void                    LoadLinkedMeshes(const StringArray& links);
    void                    LoadMotions();
    void                    ClassifyMotions();

private:
    struct MotionInfo {
        MyHandle            file;
        size_t              numFrames;
        uint32_t            flags;
        MetroMotionCategory category;
        MotionGeneration    generation;
        bool                isPatched;
        CharString          name;
        CharString          path;
        MetroMotion*        motion;
    };

    size_t                  mVersion;
    AABBox                  mBBox;
    vec4                    mBSphere;
    MyArray<MetroMesh*>     mMeshes;
    MetroModel*             mLodModels[kMetroModelMaxLods];
    CharString              mSkeletonPath;
    MetroSkeleton*          mSkeleton;
    MyArray<MetroMotionSubst> mMotionSubsts;
    MyArray<MotionInfo>     mMotions;
    size_t                  mDefaultFaceIdleMotionIdx;
    size_t                  mFaceDeltaMotionIdx;
    CharString              mComment;
    StringArray             mMissingMeshLinks;

    // these are temp pointers, invalid after loading
    MetroMesh*              mCurrentMesh;
    size_t                  mThisFileIdx;
};

// Reusable FBX Manager + Scene + Skeleton (and optional Meshes/Skinning) for high-speed batch
// separate-file animation export across ANY Dynamic model/skeleton (human, mutants, HUD, weapons, props).
// Keeps all 6 animation channels (TX/TY/TZ + RX/RY/RZ) and FbxAnimCurveFilterUnroll 100% identical to SaveAsFBX.
class FbxSkeletonAnimBatchSession {
public:
    FbxSkeletonAnimBatchSession();
    ~FbxSkeletonAnimBatchSession();

    FbxSkeletonAnimBatchSession(const FbxSkeletonAnimBatchSession&) = delete;
    FbxSkeletonAnimBatchSession& operator=(const FbxSkeletonAnimBatchSession&) = delete;

    bool Initialize(MetroModel* ownerModel,
                    const size_t fbxOptions,
                    const ModelExportOptions& baseOpts,
                    const fs::path& modelFolderForTextures = fs::path());

    bool ExportClip(const fs::path& filePath,
                    const size_t motionIdx,
                    const ModelExportOptions& perClipOpts);

    void Shutdown();
    bool IsInitialized() const;
    size_t GetSceneObjectCount() const;
    size_t GetSceneAnimCurveCount() const;

private:
    struct Impl;
    std::unique_ptr<Impl> mImpl;
};
