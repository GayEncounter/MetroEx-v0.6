#include "ToolsService.h"
#include "metro/MetroTexture.h"
#include "metro/MetroLocalization.h"
#include "metro/MetroCompression.h"
#include "metro/VFXReader.h"

#include <fstream>
#include <queue>
#include <algorithm>
#include <cstdlib>

namespace mex {

namespace {

MyArray<fs::directory_entry> CollectDirectoryContent(const fs::path& dirPath) {
    MyArray<fs::directory_entry> result;
    for (const auto& entry : fs::directory_iterator(dirPath)) {
        result.push_back(entry);
    }
    return result;
}

MyArray<ArchiveDirEntry> CollectDirectoryRecursive(ArchiveDirEntry& entry, size_t& nextIdx) {
    MyArray<ArchiveDirEntry> result;

    MyArray<fs::directory_entry> content = CollectDirectoryContent(entry.path);
    entry.file.numFiles = content.size();
    entry.file.firstFile = nextIdx;

    for (const auto& e : content) {
        if (e.is_regular_file()) {
            ArchiveDirEntry fileEntry;
            fileEntry.path = e.path();
            fileEntry.file = {};
            fileEntry.file.idx = nextIdx++;
            fileEntry.file.name = fileEntry.path.filename().u8string();
            result.emplace_back(std::move(fileEntry));
        }
    }

    size_t startFolder = result.size();
    size_t numFolders = 0;

    for (const auto& e : content) {
        if (e.is_directory()) {
            ArchiveDirEntry dirEntry;
            dirEntry.path = e.path();
            dirEntry.file = {};
            dirEntry.file.flags = MetroFile::Flag_Folder | MetroFile::Flag_Unknown4;
            dirEntry.file.idx = nextIdx++;
            dirEntry.file.name = dirEntry.path.filename().u8string();
            result.emplace_back(std::move(dirEntry));
            ++numFolders;
        }
    }

    for (size_t i = 0; i < numFolders; ++i) {
        MyArray<ArchiveDirEntry> collected = CollectDirectoryRecursive(result[startFolder + i], nextIdx);
        result.insert(result.end(), collected.begin(), collected.end());
    }

    return result;
}

void CopyStreamContent(std::ifstream& src, std::ofstream& dst) {
    const size_t kBufferSize = 64 * 1024;
    char buffer[kBufferSize];
    while (!src.eof()) {
        src.read(buffer, kBufferSize);
        const std::streamsize bytesRead = src.gcount();
        if (bytesRead > 0) {
            dst.write(buffer, bytesRead);
        }
    }
}

void ArchiveWriteStringZ(std::ofstream& stream, const CharString& str) {
    stream.write(str.data(), scast<std::streamsize>(str.length() + 1));
}

void ArchiveWriteStringXored(std::ofstream& stream, const CharString& str) {
    static const char sEmpty[3] = { 1, 0, 0 };
    if (str.empty()) {
        stream.write(sEmpty, sizeof(sEmpty));
    } else {
        BytesArray temp(str.length() + 1);
        memcpy(temp.data(), str.data(), temp.size());

        const uint8_t xorMask = scast<uint8_t>(std::rand() % 235) + 15;
        for (size_t i = 0, end = temp.size() - 1; i < end; ++i) {
            temp[i] ^= xorMask;
        }

        const uint16_t header = (scast<uint16_t>(xorMask) << 8) | scast<uint16_t>(temp.size() & 0xFF);
        stream.write(rcast<const char*>(&header), sizeof(header));
        stream.write(rcast<const char*>(temp.data()), scast<std::streamsize>(temp.size()));
    }
}

void ArchiveWriteU16(std::ofstream& stream, const uint16_t value) {
    stream.write(rcast<const char*>(&value), sizeof(value));
}

void ArchiveWriteU32(std::ofstream& stream, const uint32_t value) {
    stream.write(rcast<const char*>(&value), sizeof(value));
}

} // anonymous namespace

ToolResult ToolsService::ConvertTextureFile(const fs::path& srcPath,
                                            const fs::path& outBasePathNoExt,
                                            ToolLogFn logCb) {
    ToolResult res;
    if (logCb) {
        logCb("Converting " + srcPath.u8string());
    }

    MetroTexture texture;
    if (!texture.LoadFromFile(srcPath)) {
        res.error = "Failed to load file: " + srcPath.u8string();
        res.failedCount = 1;
        if (logCb) logCb("Failed to load file!");
        return res;
    }

    fs::path resultPath = outBasePathNoExt.empty() ? (srcPath.parent_path() / srcPath.stem()) : outBasePathNoExt;
    std::error_code ec;
    if (resultPath.has_parent_path()) {
        fs::create_directories(resultPath.parent_path(), ec);
    }

    if (!texture.SaveAsMetroTexture(resultPath)) {
        res.error = "Failed to convert file: " + srcPath.u8string();
        res.failedCount = 1;
        if (logCb) logCb("Failed to convert file!");
        return res;
    }

    res.ok = true;
    res.succeededCount = 1;
    // Collect created Metro texture output files (.512/.1024/.2048)
    for (const wchar_t* ext : { L".512", L".1024", L".2048" }) {
        fs::path candidate = resultPath.native() + ext;
        if (fs::exists(candidate, ec)) {
            res.outputFiles.push_back(candidate);
        }
    }
    if (logCb) logCb("Succeeded");
    return res;
}

ToolResult ToolsService::ConvertTextureFolder(const fs::path& folderPath,
                                              bool includeSubfolders,
                                              std::function<bool()> shouldStopFn,
                                              ToolProgressFn progressCb,
                                              ToolLogFn logCb) {
    ToolResult res;
    std::error_code err;

    std::queue<fs::directory_entry> folders;
    folders.push(fs::directory_entry(folderPath, err));

    MyArray<fs::directory_entry> files;
    while (!folders.empty()) {
        const fs::directory_entry folder = folders.front();
        folders.pop();

        if (folder.is_directory(err)) {
            for (const fs::directory_entry& subEntry : fs::directory_iterator(folder.path(), err)) {
                if (subEntry.is_regular_file(err)) {
                    const std::wstring extension = subEntry.path().extension().native();
                    if (extension == L".tga" || extension == L".png") {
                        files.push_back(subEntry);
                    }
                } else if (includeSubfolders && subEntry.is_directory(err)) {
                    folders.push(subEntry);
                }
            }
        }
    }

    const size_t total = files.size();
    if (progressCb) {
        progressCb(0, total);
    }

    size_t idx = 0;
    for (const auto& file : files) {
        if (shouldStopFn && shouldStopFn()) {
            break;
        }
        ToolResult one = ConvertTextureFile(file.path(), fs::path(), logCb);
        if (one.ok) {
            res.succeededCount++;
            res.outputFiles.insert(res.outputFiles.end(), one.outputFiles.begin(), one.outputFiles.end());
        } else {
            res.failedCount++;
        }
        idx++;
        if (progressCb) {
            progressCb(idx, total);
        }
    }

    res.ok = (res.failedCount == 0);
    return res;
}

ToolResult ToolsService::ConvertLocalizationXmlToLng(const fs::path& xmlPath, const fs::path& outLngPath) {
    ToolResult res;
    MetroLocalization loc;
    if (!loc.LoadFromExcel2003(xmlPath)) {
        res.error = "Failed to load Excel 2003 XML: " + xmlPath.u8string();
        res.failedCount = 1;
        return res;
    }

    std::error_code ec;
    if (outLngPath.has_parent_path()) {
        fs::create_directories(outLngPath.parent_path(), ec);
    }

    if (!loc.Save(outLngPath)) {
        res.error = "Failed to save Metro localization: " + outLngPath.u8string();
        res.failedCount = 1;
        return res;
    }

    res.ok = true;
    res.succeededCount = 1;
    res.outputFiles.push_back(outLngPath);
    return res;
}

void ToolsService::CollectFilesAndFolders(const fs::path& path, MyArray<ArchiveDirEntry>& result) {
    ArchiveDirEntry content;
    content.path = path;
    content.file = {};
    content.file.flags = MetroFile::Flag_Folder;
    content.file.idx = 0;
    content.file.name = "content";

    size_t nextIdx = 1;
    result = CollectDirectoryRecursive(content, nextIdx);
    if (!result.empty()) {
        result.insert(result.begin(), content);
    }
}

bool ToolsService::WriteFilesBlob(const fs::path& path, MyArray<ArchiveDirEntry>& files) {
    std::ofstream file(path, std::ofstream::binary);
    if (!file.good()) {
        return false;
    }

    size_t vfsOffset = 0;
    for (auto& e : files) {
        if (e.file.IsFile()) {
            e.file.offset = vfsOffset;
            std::ifstream srcFile(e.path, std::ifstream::binary | std::ifstream::ate);
            if (srcFile.good()) {
                const size_t fileSize = scast<size_t>(srcFile.tellg());
                srcFile.seekg(0, std::ios::beg);

                CopyStreamContent(srcFile, file);

                e.file.sizeCompressed = fileSize;
                e.file.sizeUncompressed = fileSize;
                vfsOffset += fileSize;
            }
        }
    }

    file.flush();
    file.close();
    return true;
}

bool ToolsService::WriteArchiveDescriptionFile(const fs::path& path,
                                               const CharString& vfsName,
                                               const MyArray<ArchiveDirEntry>& files) {
    const CharString contentVersion = "492798";
    const MetroGuid guid = { 0x9FE25B12, 0xF276, 0x40F4, 0xEAB8, { 0x0F, 0xE1, 0xA4, 0xC6, 0x9E, 0x7A } };
    const size_t numFiles = files.size();

    std::ofstream vfxFile(path, std::ofstream::binary);
    if (!vfxFile.good()) {
        return false;
    }

    ArchiveWriteU32(vfxFile, scast<uint32_t>(3));
    ArchiveWriteU32(vfxFile, scast<uint32_t>(MetroCompression::Type_LZ4));
    ArchiveWriteStringZ(vfxFile, contentVersion);
    vfxFile.write(rcast<const char*>(&guid), sizeof(guid));
    ArchiveWriteU32(vfxFile, 1);
    ArchiveWriteU32(vfxFile, scast<uint32_t>(numFiles));
    ArchiveWriteU32(vfxFile, 0);

    ArchiveWriteStringZ(vfxFile, vfsName);
    ArchiveWriteU32(vfxFile, 0);
    ArchiveWriteU32(vfxFile, 2);

    for (const auto& e : files) {
        const MetroFile& mf = e.file;
        ArchiveWriteU16(vfxFile, scast<uint16_t>(mf.flags));
        if (mf.IsFile()) {
            ArchiveWriteU16(vfxFile, scast<uint16_t>(mf.pakIdx));
            ArchiveWriteU32(vfxFile, scast<uint32_t>(mf.offset));
            ArchiveWriteU32(vfxFile, scast<uint32_t>(mf.sizeUncompressed));
            ArchiveWriteU32(vfxFile, scast<uint32_t>(mf.sizeCompressed));
        } else {
            ArchiveWriteU16(vfxFile, scast<uint16_t>(mf.numFiles));
            ArchiveWriteU32(vfxFile, scast<uint32_t>(mf.firstFile));
        }
        ArchiveWriteStringXored(vfxFile, mf.name);
    }
    ArchiveWriteU32(vfxFile, 0);
    ArchiveWriteU32(vfxFile, 0);

    vfxFile.flush();
    vfxFile.close();
    return true;
}

bool ToolsService::ModifyArchiveDescriptionFile(const fs::path& path,
                                                const CharString& vfsName,
                                                const MyArray<ArchiveDirEntry>& files) {
    LogPrint(LogLevel::Info, "Trying to modify " + path.u8string());

    VFXReader vfx;
    if (!vfx.LoadFromFile(path)) {
        LogPrint(LogLevel::Error, "Failed to open vfx file");
        return false;
    }

    auto vfxPaks = vfx.GetAllPacks();
    auto vfxFiles = vfx.GetAllFiles();
    const size_t newPakIdx = vfxPaks.size();

    size_t numReplacedFiles = 0;
    for (const ArchiveDirEntry& e : files) {
        if (e.file.IsFile()) {
            auto it = std::find_if(vfxFiles.begin(), vfxFiles.end(), [&](const MetroFile& f) {
                return f.name == e.file.name;
            });
            if (it != vfxFiles.end()) {
                const size_t idx = scast<size_t>(std::distance(vfxFiles.begin(), it));
                MetroFile mf = vfx.GetFile(idx);
                mf.pakIdx = newPakIdx;
                mf.offset = e.file.offset;
                mf.sizeCompressed = e.file.sizeCompressed;
                mf.sizeUncompressed = e.file.sizeUncompressed;
                vfx.ReplaceFileInfo(idx, mf);
                ++numReplacedFiles;
                LogPrintF(LogLevel::Info, "Modifying file %s at offset %zu", mf.name.c_str(), mf.offset);
            }
        }
    }

    if (numReplacedFiles == 0) {
        LogPrint(LogLevel::Error, "Couldn't find any file (none matched), modification failed");
        return false;
    }

    const size_t nextChunk = vfxPaks.empty() ? 0 : (vfxPaks.back().chunk + 1);
    Package newPak;
    newPak.name = vfsName;
    newPak.chunk = nextChunk;
    vfx.AddPackage(newPak);

    if (!vfx.SaveToFile(path)) {
        LogPrint(LogLevel::Error, "Failed to overwrite " + path.u8string());
        return false;
    }

    LogPrintF(LogLevel::Info, "Replaced %zu files", numReplacedFiles);
    LogPrint(LogLevel::Info, "Modification completed succesfully");
    return true;
}

ToolResult ToolsService::CreateVfxArchive(const fs::path& contentFolder, const fs::path& outVfxPath) {
    ToolResult res;
    std::error_code ec;
    if (!fs::exists(contentFolder, ec) || !fs::is_directory(contentFolder, ec)) {
        res.error = "Source content folder does not exist";
        return res;
    }
    if (outVfxPath.has_parent_path()) {
        fs::create_directories(outVfxPath.parent_path(), ec);
    }

    fs::path vfsName = outVfxPath.stem().native() + L".vfs0";
    fs::path vfsPath = outVfxPath.parent_path() / vfsName;

    MyArray<ArchiveDirEntry> allFiles;
    CollectFilesAndFolders(contentFolder, allFiles);
    if (allFiles.empty()) {
        res.error = "Source content folder is empty";
        return res;
    }

    if (!WriteFilesBlob(vfsPath, allFiles)) {
        res.error = "Failed to write VFS blob: " + vfsPath.u8string();
        return res;
    }

    if (!WriteArchiveDescriptionFile(outVfxPath, vfsName.u8string(), allFiles)) {
        res.error = "Failed to write VFX file: " + outVfxPath.u8string();
        return res;
    }

    res.ok = true;
    res.succeededCount = allFiles.size();
    res.outputFiles.push_back(outVfxPath);
    res.outputFiles.push_back(vfsPath);
    return res;
}

ToolResult ToolsService::ModifyVfxArchive(const fs::path& contentFolder,
                                          const fs::path& targetVfxPath,
                                          const CharString& vfsBlobFileName) {
    ToolResult res;
    std::error_code ec;
    if (!fs::exists(contentFolder, ec) || !fs::is_directory(contentFolder, ec)) {
        res.error = "Source content folder does not exist";
        return res;
    }
    if (!fs::exists(targetVfxPath, ec)) {
        res.error = "Target VFX file does not exist";
        return res;
    }
    if (vfsBlobFileName.empty()) {
        res.error = "VFS blob file name is empty";
        return res;
    }

    fs::path vfsPath = targetVfxPath.parent_path() / fs::u8path(vfsBlobFileName);

    MyArray<ArchiveDirEntry> allFiles;
    CollectFilesAndFolders(contentFolder, allFiles);
    if (!WriteFilesBlob(vfsPath, allFiles)) {
        res.error = "Failed to write VFS blob: " + vfsPath.u8string();
        return res;
    }

    if (!ModifyArchiveDescriptionFile(targetVfxPath, vfsBlobFileName, allFiles)) {
        res.error = "Failed to modify VFX file: " + targetVfxPath.u8string();
        return res;
    }

    res.ok = true;
    res.succeededCount = 1;
    res.outputFiles.push_back(targetVfxPath);
    res.outputFiles.push_back(vfsPath);
    return res;
}

} // namespace mex
