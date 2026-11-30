#pragma once
#include "mycommon.h"
#include "metro/MetroTypes.h"

class MetroFileSystem;
class MetroModel;
class MetroSkeleton;
enum class MetroMotionCategory : uint8_t;
enum class MotionGeneration : uint8_t;

namespace mex {

enum class AnimSelectionPolicy : uint32_t {
    CurrentOnly       = 0, // Only the active motion selected in viewport
    SkeletonProfile   = 1, // Deterministic per-model override or saved .skeleton.bin array profile (default)
    InspectorFiltered = 2, // Exact clips currently visible in the Motions inspector list
    AskEveryTime      = 3, // Always open DlgMotionSelector before exporting animations
    AllSkeletonClips  = 4  // Full skeleton array without restriction
};

enum class AnimPackagingMode : uint32_t {
    EmbeddedInModelFbx       = 0, // Bake selected takes inside the model FBX
    SeparateFilesNextToModel = 1, // Save separate <model>@<clip>.fbx next to the model
    SeparateSubfolder        = 2  // Save separate .fbx files into <model>_anims/ (or _anims_<skel>/)
};

enum class AnimClipContentFilter : uint32_t {
    All      = 0, // Both body and facial .m2 clips (body -> _anims_<skel>/, face -> _anims_<skel>/_face/)
    BodyOnly = 1, // Body animations only (skip facial .m2 clips like face_*, delta_eyes_*)
    FaceOnly = 2  // Facial .m2 clips only (face_*, blink deltas, etc.)
};

struct MotionEntryMeta {
    size_t   motionIdx   = kInvalidValue; // Index in MetroModel (or catalog index in skeleton-only mode)
    MyHandle vfsHandle   = kInvalidHandle;
    CharString name;
    CharString vfsPath;
    CharString folderRel;   // Relative to content\motions\, e.g. "human\ai", "human\mocap_ai\alert"
    CharString prefixGroup; // First lexical token before '_', e.g. "ak", "free", "danger"
    size_t   numFrames   = 0;
    float    durationSec = 0.0f;
    uint32_t flags       = 0;
    uint8_t  category    = 0; // MetroMotionCategory
    uint8_t  generation  = 0; // MotionGeneration
    bool     isPatched   = false;
    bool     hasChunk34Subst = false;
    CharString substTargetName;

    bool IsLooped() const { return (flags & 0x02u) != 0u; }
    bool IsDelta()  const { return (flags & 0x40u) != 0u; }
    bool IsXForm()  const { return (flags & 0x0100u) != 0u; }
};

struct SkeletonCatalogEntry {
    CharString skeletonPath; // Normalized lowercase VFS path, e.g. "content\meshes\dynamic\human\human.skeleton.bin"
    CharString displayName;  // Basename, e.g. "human.skeleton.bin"
    CharString motionsStr;   // Raw skeleton->GetMotionsStr()
    size_t     numBones      = 0;
    size_t     numFolders    = 0;
    size_t     estimatedClipCount = 0;
};

struct SkeletonMotionProfile {
    CharString  skeletonPath;    // Normalized lowercase VFS path to .skeleton.bin
    StringArray selectedFolders; // Folder paths relative to content\motions\ (lowercase), e.g. "human\ai"
    StringArray includedClips;   // Clip names (lowercase) explicitly included outside selectedFolders
    StringArray excludedClips;   // Clip names (lowercase) explicitly excluded inside selectedFolders

    bool IsEmpty() const {
        return selectedFolders.empty() && includedClips.empty();
    }

    bool MatchesEntry(const CharString& folderRel, const CharString& clipName) const;

    // Resolve exact motion indices for a loaded MetroModel deterministically in O(N)
    MyArray<size_t> ResolveIndices(const MetroModel* mdl) const;

    // Resolve selection mask for a metadata catalog (works for both MetroModel & skeleton-only catalog)
    MyArray<bool> ResolveMask(const MyArray<MotionEntryMeta>& entries) const;

    // Compress an arbitrary boolean mask back into minimal Folder + Include + Exclude rules
    static SkeletonMotionProfile BuildCompactFromMask(const CharString& skeletonPath,
                                                      const MyArray<MotionEntryMeta>& entries,
                                                      const MyArray<bool>& selectedMask);
};

// Utility functions
CharString NormalizeSkeletonKey(const CharString& path);
CharString ExtractMotionFolderRel(const CharString& fullVfsPath);
CharString ExtractMotionPrefixGroup(const CharString& clipName);
bool       MatchesWildcardMasks(const CharString& text, const CharString& masksSpec);

// Build metadata array for a loaded MetroModel
MyArray<MotionEntryMeta> BuildMotionCatalogFromModel(const MetroModel* mdl);

// Fast archive discovery of all .skeleton.bin files (without loading meshes)
MyArray<SkeletonCatalogEntry> DiscoverArchiveSkeletons(const MetroFileSystem& mfs);

// Load full clip header catalog directly for a .skeleton.bin (without needing a .model)
MyArray<MotionEntryMeta> LoadSkeletonMotionCatalog(const MetroFileSystem& mfs,
                                                   const CharString& skeletonVfsPath,
                                                   CharString* outMotionsStr = nullptr,
                                                   size_t* outNumBones = nullptr);

} // namespace mex
