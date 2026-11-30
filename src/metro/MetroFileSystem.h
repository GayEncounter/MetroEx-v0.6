#pragma once
#include "MetroTypes.h"
#include <mutex>

class VFXReader;

class MetroFileSystem {
    IMPL_SINGLETON(MetroFileSystem)

private:
    struct MetroFSEntry {
        HashString  name;
        size_t      idx;
        MyHandle    parent;
        size_t      firstChild;
        size_t      nextSibling;
        size_t      vfxIdx;
        size_t      fileIdx;
    };

public:
    MetroFileSystem();
    ~MetroFileSystem();

    bool                    InitFromGameFolder(const fs::path& gameFolder);
    bool                    InitFromSingleVFX(const fs::path& vfxPath);
    void                    Shutdown();
    bool                    Empty() const;
    bool                    IsSingleVFX() const;
    size_t                  GetNumVFX() const { return mLoadedVFX.size(); }
    const CharString&       GetVFXName(const size_t idx) const;

    MyHandle                GetRootFolder() const;

    bool                    IsFolder(const MyHandle entry) const;
    bool                    IsFile(const MyHandle entry) const;
    const CharString&       GetName(const MyHandle entry) const;
    const size_t            GetGameVersion() const;
    CharString              GetFullPath(const MyHandle entry) const;
    size_t                  GetCompressedSize(const MyHandle entry) const;
    size_t                  GetUncompressedSize(const MyHandle entry) const;

    size_t                  CountFilesInFolder(const MyHandle entry) const;

    MyHandle                GetParentFolder(const MyHandle entry) const;
    MyHandle                FindFile(const CharString& fileName, const MyHandle inFolder = kInvalidHandle) const;
    MyHandle                FindFolder(const CharString& folderPath, const MyHandle inFolder = kInvalidHandle) const;
    MyArray<MyHandle>       FindFilesInFolder(const CharString& folder, const CharString& extension, const bool withSubfolders = true) const;
    MyArray<MyHandle>       FindFilesInFolder(const MyHandle folder, const CharString& extension, const bool withSubfolders = true) const;

    MyHandle                GetFirstChild(const MyHandle parentEntry) const;
    MyHandle                GetNextChild(const MyHandle currentChild) const;
    MyHandle                FindChild(const MyHandle parentEntry, const HashString& childName) const;

    MemStream               OpenFileStream(const MyHandle entry, const size_t subOffset = kInvalidValue, const size_t subLength = kInvalidValue) const;
    MemStream               OpenOriginalFileStream(const MyHandle entry, const size_t subOffset = kInvalidValue, const size_t subLength = kInvalidValue) const;

    // Non-destructive local patch overlay (e.g. <ExeDir>\patches\m33_legacy_motions\)
    size_t                  SetPatchOverlayRoot(const fs::path& overlayRoot);
    void                    ClearPatchOverlay();
    void                    SetPatchOverlayEnabled(const bool enabled);
    bool                    IsPatchOverlayEnabled() const;
    fs::path                GetPatchOverlayRoot() const;
    size_t                  GetPatchedFileCount() const;
    bool                    HasPatchedFile(const MyHandle entry) const;
    bool                    HasPatchedPath(const CharString& vfsPath) const;
    void                    QueryPatchedFlagsBatch(const MyArray<MyHandle>& entries, MyArray<bool>& outFlags) const;
    fs::path                GetPatchedDiskPath(const MyHandle entry) const;

    // Monotonic revisions for safe cross-model read-only caches (content = VFS archives, state = VFS + patch overlay)
    uint64_t                GetContentRevision() const;
    uint64_t                GetStateRevision() const;

private:
    struct PatchOverlayEntry {
        fs::path    diskPath;
        size_t      fileSize = 0;
    };

    static CharString       NormalizeOverlayKey(const CharString& vfsPath);
    bool                    AddVFX(const fs::path& vfxPath);
    void                    MergeFolderRecursive(MyHandle parentEntry, const MetroFile& folder, const VFXReader& vfxReader);
    MyHandle                AddEntryFolder(const MyHandle parentEntry, const HashString& name);
    MyHandle                AddEntryFile(const MyHandle parentEntry, const MetroFile& file);
    MyHandle                AddEntryCommon(const MyHandle parentEntry, const MetroFSEntry& entry);

private:
    MyArray<VFXReader*>     mLoadedVFX;
    MyArray<MetroFSEntry>   mEntries;
    size_t                  mCurrentVfxIdx;
    size_t                  mGameVersion;

    mutable std::mutex      mOverlayMutex;
    fs::path                mPatchOverlayRoot;
    bool                    mPatchOverlayEnabled;
    MyDict<CharString, PatchOverlayEntry> mPatchOverlayMap;
};
