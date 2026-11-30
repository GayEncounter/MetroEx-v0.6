#pragma once
#include "mycommon.h"
#include "metro/MetroTypes.h"
#include <atomic>
#include <functional>

namespace mex {

struct ToolResult {
    bool                ok = false;
    CharString          error;
    size_t              succeededCount = 0;
    size_t              failedCount = 0;
    MyArray<fs::path>   outputFiles;
};

struct ArchiveDirEntry {
    fs::path    path;
    MetroFile   file;
};

using ToolLogFn = std::function<void(const CharString&)>;
using ToolProgressFn = std::function<void(size_t current, size_t total)>;

class ToolsService {
public:
    static ToolResult ConvertTextureFile(const fs::path& srcPath,
                                         const fs::path& outBasePathNoExt = fs::path(),
                                         ToolLogFn logCb = nullptr);

    static ToolResult ConvertTextureFolder(const fs::path& folderPath,
                                           bool includeSubfolders,
                                           std::function<bool()> shouldStopFn = nullptr,
                                           ToolProgressFn progressCb = nullptr,
                                           ToolLogFn logCb = nullptr);

    static ToolResult ConvertLocalizationXmlToLng(const fs::path& xmlPath,
                                                  const fs::path& outLngPath);

    static ToolResult CreateVfxArchive(const fs::path& contentFolder,
                                       const fs::path& outVfxPath);

    static ToolResult ModifyVfxArchive(const fs::path& contentFolder,
                                       const fs::path& targetVfxPath,
                                       const CharString& vfsBlobFileName);

private:
    static void       CollectFilesAndFolders(const fs::path& path, MyArray<ArchiveDirEntry>& result);
    static bool       WriteFilesBlob(const fs::path& path, MyArray<ArchiveDirEntry>& files);
    static bool       WriteArchiveDescriptionFile(const fs::path& path,
                                                  const CharString& vfsName,
                                                  const MyArray<ArchiveDirEntry>& files);
    static bool       ModifyArchiveDescriptionFile(const fs::path& path,
                                                   const CharString& vfsName,
                                                   const MyArray<ArchiveDirEntry>& files);
};

} // namespace mex
