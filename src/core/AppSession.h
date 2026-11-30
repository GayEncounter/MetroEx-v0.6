#pragma once
#include "mycommon.h"
#include "metro/MetroTypes.h"
#include <mutex>

class MetroConfigsDatabase;

namespace mex {

enum class MetroAssetType : size_t {
    Unknown,
    Folder,
    FolderBin,
    Bin,
    BinArchive,
    BinEditable,
    Texture,
    Model,
    Motion,
    Level,
    Sound,
    Localization
};

struct FileMeta {
    MyHandle        handle = kInvalidHandle;
    MetroAssetType  type = MetroAssetType::Unknown;
    bool            isFolder = false;
    CharString      name;
    CharString      fullPath;
    size_t          compressedSize = 0;
    size_t          uncompressedSize = 0;
    bool            isAlbedo = false;
};

struct DirEntryInfo {
    MyHandle        handle = kInvalidHandle;
    MetroAssetType  type = MetroAssetType::Unknown;
    bool            isFolder = false;
    CharString      name;
    CharString      fullPath;
    size_t          compressedSize = 0;
    size_t          uncompressedSize = 0;
};

class AppSession {
    IMPL_SINGLETON(AppSession)

public:
    AppSession();
    ~AppSession();

    std::recursive_mutex&   Mutex() { return mMutex; }

    bool                    OpenGameFolder(const fs::path& gameFolder);
    bool                    OpenSingleVFX(const fs::path& vfxPath);
    void                    Close();

    bool                    IsLoaded() const;
    bool                    IsSingleVFX() const;
    const fs::path&         GetSourcePath() const;
    size_t                  GetGameVersion() const;
    CharString              GetGameVersionName() const;
    MetroConfigsDatabase*   GetConfigsDatabase() const;
    bool                    HasTexturesDatabase() const;

    static MetroAssetType   DetectAssetType(MyHandle file);
    static MetroAssetType   DetectAssetTypeByName(const CharString& name);
    static const char*      AssetTypeToString(MetroAssetType type);

    MyHandle                ResolvePath(const CharString& vfsPath) const;
    bool                    GetFileMeta(MyHandle handle, FileMeta& outMeta) const;
    MyArray<DirEntryInfo>   ListDirectory(MyHandle folder,
                                          size_t offset = 0,
                                          size_t limit = 500,
                                          size_t* outTotal = nullptr) const;
    MyArray<DirEntryInfo>   SearchFiles(const CharString& query,
                                        const CharString& extension,
                                        size_t limit = 200,
                                        size_t* outTotalMatched = nullptr) const;

    void                    GetTreeCounts(size_t& outFolders, size_t& outFiles) const;

private:
    void                    ReloadDatabases();
    void                    SearchRecursive(MyHandle folder,
                                            const CharString& queryLower,
                                            const CharString& extLower,
                                            size_t limit,
                                            MyArray<DirEntryInfo>& results,
                                            size_t& totalMatched) const;
    void                    CountRecursive(MyHandle folder, size_t& outFolders, size_t& outFiles) const;

private:
    mutable std::recursive_mutex    mMutex;
    fs::path                        mSourcePath;
    bool                            mOpenedSingleVfx = false;
    MetroConfigsDatabase*           mConfigsDatabase = nullptr;
};

} // namespace mex
