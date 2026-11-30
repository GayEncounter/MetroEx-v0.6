#pragma once
#include "mycommon.h"
#include "metro/BumpMapConverter.h"
#include "metro/MetroPoseEvaluator.h"
#include <atomic>
#include <functional>

using ModelExportProgressFn = std::function<bool(size_t done,
                                                 size_t total,
                                                 const CharString& detail,
                                                 const CharString& logTag,
                                                 const CharString& logMsg)>;

class MetroModel;
class MetroSkeleton;
class MetroMotion;
class MetroFaceFX;
struct EvaluatedPose;
struct MetroShaderMaterialClass;

enum class ModelScaleMode : uint32_t {
    Meters      = 0, // 1:1 true meters (FbxSystemUnit::m, coords * 1.0) — Blender, Unity, Godot; Unreal auto-converts m -> cm
    Centimeters = 1, // x100 centimeters (FbxSystemUnit::cm, coords * 100.0) — native Unreal, Maya, 3ds Max
    Legacy10x   = 2  // x10 legacy MetroEX (FbxSystemUnit::cm, FBX coords * 10.0, OBJ coords * 1.0)
};

enum class FolderAttachmentsMode : uint32_t {
    Off               = 0, // Do not export catalog attachments alongside models
    CanonicalDefault  = 1, // Export non-overlapping default kit (defaultOn) into <model>_attachments/
    AllCompatible     = 2, // Export all compatible catalog attachments/armor into <model>_attachments/
    ViewportOrDefault = 3  // Export active viewport modules for the open model; fallback to CanonicalDefault for other models/folders
};

struct AnimLayerExportConfig {
    AnimPartitionMode partitionMode         = AnimPartitionMode::AutoEngine;
    int               explicitPartitionIdx  = -1;
    RootMotionMode    rootMotionMode        = RootMotionMode::RawInPlace;
    bool              evalDrivenBones       = true;
    bool              applyChunk34Subst     = true;  // Resolve Chunk 34 motion substitutions
    bool              applyBaseFacePose     = true;  // Apply default Chunk 34 face_idle_* base pose
    bool              applyFaceDelta        = false; // Layer additive face_idle_delta blinks/micro-expressions
    bool              hudDeltaAutoBase      = true;  // Layer non-delta idle base under HUD weapon/hands delta clips
    bool              applyWeaponAuxOverlay = true;  // Layer aux partition clips (e.g. ubludok_oboyma_reload_0)
    double            sampleFps             = 30.0;  // 30.0 for .m2 motions; 60.0 (or 30.0) for FaceFX

    // Optional FaceFX speech & emotion layer
    bool              enableFaceFX          = false;
    CharString        faceFxActorVfsPath;
    int               faceFxAnimIdx         = -1;
    CharString        faceFxAnimName;
    CharString        faceFxGroupName;
    CharString        faceFxLang;
    float             faceFxWeight          = 1.0f;
    bool              faceFxStandalone      = false; // true = export FaceFX clip alone (no body clip)
    bool              faceFxLoopBodyToSpeech = true; // true = duration = max(body, faceFX) looping body seamlessly
    bool              faceFxIncludeHeadBone = false; // false = bn_* facial bones only (clean Blender NLA over body); true = include bip01_head nods
    bool              exportFaceFxAudio     = false; // Also extract companion .ogg/.wav voice line next to FBX
};

struct ModelExportOptions {
    bool                excludeCollision      = true;
    ModelScaleMode      scaleMode             = ModelScaleMode::Meters;
    bool                relativeTexturePaths  = true;
    bool                exportLocatorsAndAux  = true;
    bool                exportUv1AndVao       = true;
    bool                bakePoseToObj         = false;
    bool                applyBaseFacePose     = true;  // Apply Chunk 34 default face_idle_* rest pose (fixes generic template face on NPCs/Khan)

    // Texture link synchronization with Stage 1 texture export settings
    CharString          textureExtension      = ".tga";
    BumpExportMode      bumpExportMode        = BumpExportMode::NormalAndPbr;
    bool                pbrExportRoughness    = true;
    bool                pbrExportSpecular     = true;
    bool                pbrExportHeight       = true;
    bool                linkSurfaceSetMaps    = true;
    bool                linkSynthesizedHelperMaps = true; // Link 4x4 act_eyeball_cornea helper PNG for eye_add (set false when exporting geometry without textures)

    // Non-serialized runtime overrides
    const MetroSkeleton*         overrideSkeleton          = nullptr; // Parent skeleton for LOD1/LOD2 FBX export
    const MetroMotion*           overrideBaseFaceMotion    = nullptr; // Parent Chunk 34 base face motion for LOD1/LOD2 export
    const EvaluatedPose*         bakedPose                 = nullptr; // Active viewport pose for baked-pose OBJ export
    const MyArray<CharString>*   sharedOpaqueAlphaTexKeys  = nullptr; // Normalized texture keys used by BOTH opaque & alpha shaders on this model
    const AnimLayerExportConfig* animLayers                = nullptr; // Full Stage 4 pose layers + FaceFX config
    const MetroFaceFX*           overrideFaceFX            = nullptr; // Optional already-loaded FaceFX actor (avoids reloading 16k clips)
    const MyArray<size_t>*       explicitMotionIndices     = nullptr; // Exact subset of motion indices to bake (when motionIdx == kInvalidValue)
    const MyArray<int>*          explicitFaceFxIndices     = nullptr; // Exact subset of FaceFX indices to bake into one multi-take FBX
    const MyDict<CharString, CharString>* textureVariantOverrides = nullptr; // Optional raw material tex -> override VFS texture stem
    const std::atomic<bool>*     cancelFlag                = nullptr; // Cooperative cancellation flag polled inside SaveAsFBX/SaveAsOBJ
    ModelExportProgressFn        progressCb                = nullptr; // Live inner-step progress & log streaming callback
    bool*                        outCancelled              = nullptr; // Set true if export aborted due to cancelFlag
};

struct ResolvedModelMaterial {
    CharString  materialKey;
    CharString  materialName;
    CharString  diffuseFile;
    CharString  corneaAlphaFile;
    CharString  normalFile;
    CharString  rawBumpFile;
    CharString  roughnessFile;
    CharString  specularFile;
    CharString  heightFile;
    bool        isTangentNormal  = false;
    int         alphaMode        = 0;
    int         blendMode        = 0;
    bool        isEyeAdd         = false;
    bool        isGasmaskGlass   = false;
    bool        isGlass          = false;
    bool        isFxAdditive     = false;
    bool        isFxAlphaBlend   = false;
    bool        usesDiffuseAlpha = false;
    float       opacity          = 1.0f;
};

namespace mex {

float               GetModelObjScale(const ModelScaleMode mode);
double              GetModelFbxCoordScale(const ModelScaleMode mode);
CharString          SanitizeExportIdentifier(const CharString& raw, const CharString& fallback);
bool                ShaderUsesDiffuseAlpha(const MetroShaderMaterialClass& cls);
bool                ShaderIsPureOpaque(const MetroShaderMaterialClass& cls);
bool                ShaderIsFxAdditive(const MetroShaderMaterialClass& cls);
bool                ShaderIsFxAlphaBlend(const MetroShaderMaterialClass& cls);
CharString          MakeEyeCorneaFileName(const CharString& ext);
CharString          MakeAlphaVariantFileName(const CharString& diffuseFile);
void                CollectSharedOpaqueAlphaTextureKeys(const MetroModel* model,
                                                        const bool excludeCollision,
                                                        const bool includeLods,
                                                        MyArray<CharString>& outSharedKeys);
ResolvedModelMaterial ResolveModelMaterial(const CharString& rawTextureName,
                                           const CharString& shaderName,
                                           const ModelExportOptions& opts);

} // namespace mex
