#pragma once
#include "mycommon.h"
#include "mymath.h"
#include "metro/MetroPoseEvaluator.h"
#include "metro/ModelExportOptions.h"

namespace mex {

struct ExtractionOptions;
struct ExtractionResult;

enum class ScenePoseMode : uint32_t {
    BindPose          = 0, // Clean bind pose + smart rig (modules parented to host bone/locator)
    CurrentFrameBaked = 1, // Bake active viewport frame (FaceFX, HUD hand-weapon grip, ballistic detach)
    ActiveClipAnim    = 2  // Bind pose + smart rig + active synced animation track(s)
};

enum class ScenePartRole : uint32_t {
    Primary   = 0,
    Attached  = 1,
    SubModule = 2
};

enum class SceneAnchorKind : uint32_t {
    WorldRootCoAnim = 0, // Shares world origin with host (e.g., dual-skeleton HUD hands + weapon)
    Bone            = 1, // Parented to host skeleton bone (anchorIndex)
    Locator         = 2, // Parented to host skeleton locator (anchorIndex)
    AuxBone         = 3, // Parented to host skeleton aux bone (anchorIndex)
    BakedWorld      = 4  // Detached / ballistic world transform (bakedWorldMatrix)
};

struct SceneExportPart {
    ScenePartRole   role               = ScenePartRole::Primary;
    bool            enabled            = true;
    CharString      displayName;
    CharString      vfsPath;
    MyHandle        vfsHandle          = kInvalidHandle;
    int             lodIndex           = 0;
    bool            attachToPrimary    = true;
    SceneAnchorKind anchorKind         = SceneAnchorKind::WorldRootCoAnim;
    int             anchorIndex        = -1;
    CharString      anchorLabel;
    bool            useBoneBindInverse = false;
    bool            hasLocalMatrix     = false;
    mat4            localMatrix        = MatIdentity;
    mat4            bakedWorldMatrix   = MatIdentity;
    bool            hasBakedPose       = false;
    EvaluatedPose   bakedPose;
    CharString      activeMotionName;
    bool            hasHiddenBones     = false;
    bool            hiddenBonesMask[256] = {};
    int             hiddenBoneCount    = 0;
};

struct SceneExportSpec {
    MyArray<SceneExportPart> parts;
    ScenePoseMode            poseMode           = ScenePoseMode::BindPose;
    bool                     respectHiddenBones = true;
    bool                     smartRigSingleBone = true;
    bool                     hasHudCoAnimPair   = false;
    CharString               primaryMotionName;
    float                    animTimeSec        = 0.0f;
    AnimLayerExportConfig    primaryAnimLayers;
    const MetroFaceFX*       runtimePrimaryFaceFX = nullptr; // Optional live UI-thread FaceFX actor (worker falls back to VFS load)

    bool HasExportableActiveClip() const {
        return !primaryMotionName.empty() || primaryAnimLayers.enableFaceFX;
    }

    size_t CountEnabledExtraParts() const {
        size_t n = 0;
        for (size_t i = 1; i < parts.size(); ++i) {
            if (parts[i].enabled) ++n;
        }
        return n;
    }

    size_t CountTotalHiddenBones() const {
        size_t n = 0;
        for (const SceneExportPart& p : parts) {
            if (p.enabled && p.hasHiddenBones && p.hiddenBoneCount > 0) {
                n += scast<size_t>(p.hiddenBoneCount);
            }
        }
        return n;
    }
};

// Builds a unified FBX 7.4 or OBJ file containing all enabled parts of the viewport scene
// (Primary + Attached + SubAttachments) with exact RenderPanel transform parity, smart rig
// attachment parenting, hidden-bone triangle pruning, and unified scene texture references.
bool ExportViewportSceneGeometry(const SceneExportSpec& spec,
                                 const MyArray<MetroModel*>& loadedModels, // 1:1 with spec.parts (nullptr for disabled)
                                 const ModelExportOptions& baseModelOpts,
                                 const bool saveAsObj,
                                 const fs::path& outPath,
                                 CharString& outError);

} // namespace mex
