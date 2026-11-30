#pragma once
#include "MetroTypes.h"
#include <array>
#include <unordered_map>

namespace mex {

struct Legacy2010MotionBone {
    bool                            present = false;
    uint8_t                         flags = 0;          // MF2033_* bits
    bool                            usedDroppedW = false;
    bool                            rotAnimated = false;
    bool                            posAnimated = false;
    MyArray<std::array<int16_t, 3>> rawQuatI16;         // raw int16 triplets in 4A space
    MyArray<vec4>                   quats4A;            // (x, y, z, w) in 4A space (unswizzled)
    MyArray<vec3>                   positions4A;        // (x, y, z) in 4A space (unswizzled)
};

struct Legacy2010MotionData {
    uint32_t                        version = 0;
    uint32_t                        bonesCRC = 0;
    uint16_t                        numBones = 0;
    uint16_t                        flags = 0;
    float                           speed = 1.0f;
    float                           accrue = 1.0f;
    float                           falloff = 1.0f;
    uint32_t                        numFrames = 0;
    uint16_t                        jumpFrame = 0;
    uint16_t                        landFrame = 0;
    Bitset128                       framesBitmask = {};
    Bitset128                       affectedBones = {};
    Bitset128                       highQualityBones = {};
    MyArray<Legacy2010MotionBone>   bones;
};

// Parses Metro 2033 (2010) .motion file (typically version 8) into 4A-space bone curves + raw int16 triplets.
bool LoadLegacy2010Motion(MemStream& stream, Legacy2010MotionData& outMotion);

// Normalizes a VFS/disk path to a canonical lowercase motion key relative to "motions\" without extension:
// e.g. "content\motions\human\ai\free_walk_slow_fwd_0.m2" -> "human\ai\free_walk_slow_fwd_0"
CharString NormalizeMotionKey(const CharString& pathOrRel);

// Read-only index over original Metro 2033 (2010) archives (content.vfi + content.upk*) or unpacked folder (content_33).
class Legacy2010ArchiveIndex {
public:
    struct Entry {
        fs::path    packPath;
        uint64_t    offset = 0;
        uint32_t    sizeUncompressed = 0;
        uint32_t    sizeCompressed = 0;
        bool        isLooseFile = false;
        CharString  originalPath;
    };

public:
    bool        Open(const fs::path& rootDir, CharString& outError);
    void        Clear();

    bool        IsOpen() const { return !mEntries.empty(); }
    bool        IsArchiveMode() const { return mIsArchiveMode; }
    size_t      GetTotalMotionCount() const { return mEntries.size(); }
    size_t      GetHumanMotionCount() const { return mHumanMotionCount; }
    size_t      GetUpkOverrideCount() const { return mUpkOverrideCount; }
    const fs::path& GetRootPath() const { return mRootPath; }

    bool        HasMotion(const CharString& normalizedKey) const;
    bool        ExtractMotionBytes(const CharString& normalizedKey, BytesArray& outBytes) const;
    bool        LoadMotion(const CharString& normalizedKey, Legacy2010MotionData& outMotion) const;

    static bool ValidateSourceFolder(const fs::path& dir, CharString& outSummary, size_t* outMotionCount = nullptr);
    static MyArray<fs::path> FindSteamMetro2033Folders();

private:
    bool        IndexVfiFile(const fs::path& baseDir, const fs::path& vfiPath);
    bool        IndexUpkFile(const fs::path& upkPath);
    bool        IndexLooseFolder(const fs::path& baseDir);
    void        RecomputeStats();

private:
    fs::path                                mRootPath;
    bool                                    mIsArchiveMode = false;
    size_t                                  mHumanMotionCount = 0;
    size_t                                  mUpkOverrideCount = 0;
    std::unordered_map<CharString, Entry>   mEntries;
};

} // namespace mex
