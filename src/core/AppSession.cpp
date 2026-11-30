#include "AppSession.h"
#include "TelemetryLog.h"
#include "metro/MetroDatabases.h"
#include "metro/MetroFileSystem.h"
#include "metro/MetroConfigDatabase.h"
#include "metro/MetroTexturesDatabase.h"

#include <chrono>
#include <cctype>
#include <algorithm>

namespace mex {

static CharString ToLowerStr(const CharString& s) {
    CharString out = s;
    for (char& c : out) {
        c = scast<char>(std::tolower(scast<unsigned char>(c)));
    }
    return out;
}

static CharString NormalizeVfsPath(const CharString& input) {
    CharString s = input;
    for (char& c : s) {
        if (c == '/') c = '\\';
    }
    while (!s.empty() && s.front() == '\\') s.erase(s.begin());
    while (!s.empty() && s.back() == '\\') s.pop_back();
    return s;
}

AppSession::AppSession() = default;

AppSession::~AppSession() {
    this->Close();
}

bool AppSession::OpenGameFolder(const fs::path& gameFolder) {
    std::lock_guard<std::recursive_mutex> lock(mMutex);
    auto t0 = std::chrono::steady_clock::now();

    MySafeDelete(mConfigsDatabase);
    mSourcePath.clear();
    mOpenedSingleVfx = false;

    const bool ok = MetroFileSystem::Get().InitFromGameFolder(gameFolder);
    if (ok) {
        mSourcePath = gameFolder;
        mOpenedSingleVfx = false;
        this->ReloadDatabases();
    }

    auto t1 = std::chrono::steady_clock::now();
    double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    TelemetryLog::Get().RecordVfxLoadMs(ms);
    return ok;
}

bool AppSession::OpenSingleVFX(const fs::path& vfxPath) {
    std::lock_guard<std::recursive_mutex> lock(mMutex);
    auto t0 = std::chrono::steady_clock::now();

    MySafeDelete(mConfigsDatabase);
    mSourcePath.clear();
    mOpenedSingleVfx = false;

    const bool ok = MetroFileSystem::Get().InitFromSingleVFX(vfxPath);
    if (ok) {
        mSourcePath = vfxPath;
        mOpenedSingleVfx = true;
        this->ReloadDatabases();
    }

    auto t1 = std::chrono::steady_clock::now();
    double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    TelemetryLog::Get().RecordVfxLoadMs(ms);
    return ok;
}

void AppSession::Close() {
    std::lock_guard<std::recursive_mutex> lock(mMutex);
    MySafeDelete(mConfigsDatabase);
    MetroTexturesDatabase::Get().Clear();
    MetroFileSystem::Get().Shutdown();
    mSourcePath.clear();
    mOpenedSingleVfx = false;
}

void AppSession::ReloadDatabases() {
    MetroConfigsDatabase* cfgDb = nullptr;
    LoadDatabasesFromFile(cfgDb);
    mConfigsDatabase = cfgDb;
}

bool AppSession::IsLoaded() const {
    std::lock_guard<std::recursive_mutex> lock(mMutex);
    return !MetroFileSystem::Get().Empty();
}

bool AppSession::IsSingleVFX() const {
    std::lock_guard<std::recursive_mutex> lock(mMutex);
    return mOpenedSingleVfx;
}

const fs::path& AppSession::GetSourcePath() const {
    return mSourcePath;
}

size_t AppSession::GetGameVersion() const {
    std::lock_guard<std::recursive_mutex> lock(mMutex);
    return MetroFileSystem::Get().GetGameVersion();
}

CharString AppSession::GetGameVersionName() const {
    const size_t v = this->GetGameVersion();
    switch (v) {
        case kVFXVersion2033Redux: return "Redux (2033 / Last Light)";
        case kVFXVersionArktika1:  return "Arktika.1";
        case kVFXVersionExodus:    return "Exodus";
        default:                   return "Unknown";
    }
}

MetroConfigsDatabase* AppSession::GetConfigsDatabase() const {
    return mConfigsDatabase;
}

bool AppSession::HasTexturesDatabase() const {
    return MetroTexturesDatabase::Get().Good();
}

MetroAssetType AppSession::DetectAssetTypeByName(const CharString& name) {
    if (StrEndsWith(name, ".dds") ||
        StrEndsWith(name, ".512") ||
        StrEndsWith(name, ".1024") ||
        StrEndsWith(name, ".2048") ||
        StrEndsWith(name, ".512c") ||
        StrEndsWith(name, ".1024c") ||
        StrEndsWith(name, ".2048c")) {
        return MetroAssetType::Texture;
    } else if (StrEndsWith(name, ".bin")) {
        return MetroAssetType::Bin;
    } else if (StrEndsWith(name, ".model")) {
        return MetroAssetType::Model;
    } else if (StrEndsWith(name, ".m2")) {
        return MetroAssetType::Motion;
    } else if (StrEndsWith(name, ".vba")) {
        return MetroAssetType::Sound;
    } else if (StrEndsWith(name, "lightmaps")) {
        return MetroAssetType::Level;
    } else if (StrEndsWith(name, ".lng")) {
        return MetroAssetType::Localization;
    }
    return MetroAssetType::Unknown;
}

MetroAssetType AppSession::DetectAssetType(MyHandle file) {
    const MetroFileSystem& mfs = MetroFileSystem::Get();
    if (file == kInvalidHandle || mfs.Empty()) {
        return MetroAssetType::Unknown;
    }
    if (mfs.IsFolder(file)) {
        return MetroAssetType::Folder;
    }
    return DetectAssetTypeByName(mfs.GetName(file));
}

const char* AppSession::AssetTypeToString(MetroAssetType type) {
    switch (type) {
        case MetroAssetType::Folder:       return "Folder";
        case MetroAssetType::FolderBin:    return "FolderBin";
        case MetroAssetType::Bin:          return "Bin";
        case MetroAssetType::BinArchive:   return "BinArchive";
        case MetroAssetType::BinEditable:  return "BinEditable";
        case MetroAssetType::Texture:      return "Texture";
        case MetroAssetType::Model:        return "Model";
        case MetroAssetType::Motion:       return "Motion";
        case MetroAssetType::Level:        return "Level";
        case MetroAssetType::Sound:        return "Sound";
        case MetroAssetType::Localization: return "Localization";
        default:                           return "Unknown";
    }
}

MyHandle AppSession::ResolvePath(const CharString& vfsPath) const {
    std::lock_guard<std::recursive_mutex> lock(mMutex);
    const MetroFileSystem& mfs = MetroFileSystem::Get();
    if (mfs.Empty()) {
        return kInvalidHandle;
    }

    const CharString norm = NormalizeVfsPath(vfsPath);
    if (norm.empty()) {
        return mfs.GetRootFolder();
    }

    StringArray parts = StrSplit(norm, '\\');
    MyHandle cur = mfs.GetRootFolder();
    for (const CharString& part : parts) {
        if (part.empty()) continue;

        MyHandle found = kInvalidHandle;
        // Exact match first
        for (MyHandle child = mfs.GetFirstChild(cur); child != kInvalidHandle; child = mfs.GetNextChild(child)) {
            if (mfs.GetName(child) == part) {
                found = child;
                break;
            }
        }
        // Case-insensitive fallback
        if (found == kInvalidHandle) {
            const CharString partLower = ToLowerStr(part);
            for (MyHandle child = mfs.GetFirstChild(cur); child != kInvalidHandle; child = mfs.GetNextChild(child)) {
                if (ToLowerStr(mfs.GetName(child)) == partLower) {
                    found = child;
                    break;
                }
            }
        }
        if (found == kInvalidHandle) {
            return kInvalidHandle;
        }
        cur = found;
    }
    return cur;
}

bool AppSession::GetFileMeta(MyHandle handle, FileMeta& outMeta) const {
    std::lock_guard<std::recursive_mutex> lock(mMutex);
    const MetroFileSystem& mfs = MetroFileSystem::Get();
    if (mfs.Empty() || handle == kInvalidHandle) {
        return false;
    }

    outMeta = {};
    outMeta.handle = handle;
    outMeta.isFolder = mfs.IsFolder(handle);
    outMeta.name = mfs.GetName(handle);
    outMeta.fullPath = mfs.GetFullPath(handle);
    outMeta.type = DetectAssetType(handle);
    if (!outMeta.isFolder) {
        outMeta.compressedSize = mfs.GetCompressedSize(handle);
        outMeta.uncompressedSize = mfs.GetUncompressedSize(handle);
        if (outMeta.type == MetroAssetType::Texture && (MetroTexturesDatabase::Get().Good() || MetroTexturesDatabase::Get().IsReduxMode())) {
            const CharString kTexPrefix = R"(content\textures\)";
            if (outMeta.fullPath.size() > kTexPrefix.size() &&
                outMeta.fullPath.compare(0, kTexPrefix.size(), kTexPrefix) == 0) {
                outMeta.isAlbedo = MetroTexturesDatabase::Get().IsAlbedo(handle);
            }
        }
    }
    return true;
}

MyArray<DirEntryInfo> AppSession::ListDirectory(MyHandle folder,
                                                size_t offset,
                                                size_t limit,
                                                size_t* outTotal) const {
    std::lock_guard<std::recursive_mutex> lock(mMutex);
    MyArray<DirEntryInfo> all;
    const MetroFileSystem& mfs = MetroFileSystem::Get();
    if (mfs.Empty() || folder == kInvalidHandle || !mfs.IsFolder(folder)) {
        if (outTotal) *outTotal = 0;
        return all;
    }

    for (MyHandle child = mfs.GetFirstChild(folder); child != kInvalidHandle; child = mfs.GetNextChild(child)) {
        DirEntryInfo info;
        info.handle = child;
        info.isFolder = mfs.IsFolder(child);
        info.type = DetectAssetType(child);
        info.name = mfs.GetName(child);
        info.fullPath = mfs.GetFullPath(child);
        if (!info.isFolder) {
            info.compressedSize = mfs.GetCompressedSize(child);
            info.uncompressedSize = mfs.GetUncompressedSize(child);
        }
        all.push_back(std::move(info));
    }

    std::sort(all.begin(), all.end(), [](const DirEntryInfo& a, const DirEntryInfo& b) {
        if (a.isFolder != b.isFolder) return a.isFolder > b.isFolder;
        return a.name < b.name;
    });

    if (outTotal) *outTotal = all.size();
    if (offset >= all.size()) {
        return {};
    }
    const size_t end = (limit == 0) ? all.size() : std::min(all.size(), offset + limit);
    return MyArray<DirEntryInfo>(all.begin() + offset, all.begin() + end);
}

void AppSession::SearchRecursive(MyHandle folder,
                                 const CharString& queryLower,
                                 const CharString& extLower,
                                 size_t limit,
                                 MyArray<DirEntryInfo>& results,
                                 size_t& totalMatched) const {
    const MetroFileSystem& mfs = MetroFileSystem::Get();
    for (MyHandle child = mfs.GetFirstChild(folder); child != kInvalidHandle; child = mfs.GetNextChild(child)) {
        if (mfs.IsFolder(child)) {
            this->SearchRecursive(child, queryLower, extLower, limit, results, totalMatched);
        } else {
            const CharString& name = mfs.GetName(child);
            const CharString nameLower = ToLowerStr(name);
            if (!extLower.empty()) {
                if (extLower == "type:texture") {
                    if (DetectAssetTypeByName(nameLower) != MetroAssetType::Texture) {
                        continue;
                    }
                } else if (extLower == "type:model") {
                    if (DetectAssetTypeByName(nameLower) != MetroAssetType::Model) {
                        continue;
                    }
                } else if (extLower == "type:sound") {
                    if (DetectAssetTypeByName(nameLower) != MetroAssetType::Sound) {
                        continue;
                    }
                } else if (extLower == "type:localization") {
                    if (DetectAssetTypeByName(nameLower) != MetroAssetType::Localization) {
                        continue;
                    }
                } else if (!StrEndsWith(nameLower, extLower)) {
                    continue;
                }
            }
            CharString fullPath;
            if (!queryLower.empty()) {
                fullPath = mfs.GetFullPath(child);
                if (ToLowerStr(fullPath).find(queryLower) == CharString::npos) {
                    continue;
                }
            }
            totalMatched++;
            if (limit == 0 || results.size() < limit) {
                if (fullPath.empty()) {
                    fullPath = mfs.GetFullPath(child);
                }
                DirEntryInfo info;
                info.handle = child;
                info.isFolder = false;
                info.type = DetectAssetType(child);
                info.name = name;
                info.fullPath = std::move(fullPath);
                info.compressedSize = mfs.GetCompressedSize(child);
                info.uncompressedSize = mfs.GetUncompressedSize(child);
                results.push_back(std::move(info));
            }
        }
    }
}

MyArray<DirEntryInfo> AppSession::SearchFiles(const CharString& query,
                                              const CharString& extension,
                                              size_t limit,
                                              size_t* outTotalMatched) const {
    std::lock_guard<std::recursive_mutex> lock(mMutex);
    MyArray<DirEntryInfo> results;
    size_t totalMatched = 0;
    const MetroFileSystem& mfs = MetroFileSystem::Get();
    if (!mfs.Empty()) {
        this->SearchRecursive(mfs.GetRootFolder(), ToLowerStr(query), ToLowerStr(extension), limit, results, totalMatched);
    }
    if (outTotalMatched) *outTotalMatched = totalMatched;
    return results;
}

void AppSession::CountRecursive(MyHandle folder, size_t& outFolders, size_t& outFiles) const {
    const MetroFileSystem& mfs = MetroFileSystem::Get();
    for (MyHandle child = mfs.GetFirstChild(folder); child != kInvalidHandle; child = mfs.GetNextChild(child)) {
        if (mfs.IsFolder(child)) {
            outFolders++;
            this->CountRecursive(child, outFolders, outFiles);
        } else {
            outFiles++;
        }
    }
}

void AppSession::GetTreeCounts(size_t& outFolders, size_t& outFiles) const {
    std::lock_guard<std::recursive_mutex> lock(mMutex);
    outFolders = 0;
    outFiles = 0;
    const MetroFileSystem& mfs = MetroFileSystem::Get();
    if (!mfs.Empty()) {
        this->CountRecursive(mfs.GetRootFolder(), outFolders, outFiles);
    }
}

} // namespace mex
