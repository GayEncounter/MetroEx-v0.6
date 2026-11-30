#include "MetroMotionLegacy2010.h"
#include "MetroCompression.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <windows.h>

namespace mex {

namespace {

static constexpr uint32_t kMC2033_HeaderChunk      = 0u;
static constexpr uint32_t kMC2033_InfoChunk        = 1u;
static constexpr uint32_t kMC2033_BonesMotionChunk = 2u;

static constexpr uint8_t kMF2033_OffsetsPresent    = 0x01u;
static constexpr uint8_t kMF2033_RotationsPresent  = 0x02u;
static constexpr uint8_t kMF2033_QuatCompressionEx = 0x20u;

static constexpr uint32_t kVFIChunk_Header         = 0xFFFFFFFFu;
static constexpr uint32_t kVFIPackChunk_Header     = 0u;
static constexpr uint32_t kVFIPackChunk_Files      = 1u;

static constexpr uint32_t kUPKChunk_Blob           = 0u;
static constexpr uint32_t kUPKChunk_TOC            = 1u;

inline CharString ToLowerSlashBack(const CharString& s) {
    CharString out;
    out.reserve(s.size());
    for (char c : s) {
        if (c == '/') {
            out.push_back('\\');
        } else {
            out.push_back(scast<char>(std::tolower(scast<unsigned char>(c))));
        }
    }
    return out;
}

inline bool EndsWithAscii(const CharString& s, const char* suffix) {
    const size_t n = std::strlen(suffix);
    return s.size() >= n && s.compare(s.size() - n, n, suffix) == 0;
}

inline vec4 NormalizeVec4Quat(const vec4& q) {
    const float len2 = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    if (len2 > 1e-12f && std::isfinite(len2)) {
        const float inv = 1.0f / std::sqrtf(len2);
        return vec4(q.x * inv, q.y * inv, q.z * inv, q.w * inv);
    }
    return vec4(0.0f, 0.0f, 0.0f, 1.0f);
}

bool ReadBoneCurve2033(MemStream& stream, uint32_t numFrames, Legacy2010MotionBone& outBone) {
    if (stream.Remains() < 9u) {
        return false;
    }

    const uint8_t flags = stream.ReadTyped<uint8_t>();
    stream.SkipBytes(8); // uint32 curveCrc + uint32 unknown

    outBone.present = true;
    outBone.flags = flags;
    outBone.rotAnimated = (flags & kMF2033_RotationsPresent) != 0;
    outBone.posAnimated = (flags & kMF2033_OffsetsPresent) != 0;
    outBone.usedDroppedW = (flags & kMF2033_QuatCompressionEx) == 0;

    const size_t numRots = outBone.rotAnimated ? scast<size_t>(numFrames) : 1u;
    if (numRots == 0 || stream.Remains() < numRots * 6u) {
        return false;
    }

    static constexpr float kNormFactorEx = 0.000021580504f;
    static constexpr float kInv32767 = 1.0f / 32767.0f;

    outBone.rawQuatI16.resize(numRots);
    outBone.quats4A.resize(numRots);

    for (size_t i = 0; i < numRots; ++i) {
        const int16_t i0 = stream.ReadTyped<int16_t>();
        const int16_t i1 = stream.ReadTyped<int16_t>();
        const int16_t i2 = stream.ReadTyped<int16_t>();
        outBone.rawQuatI16[i] = { i0, i1, i2 };

        vec4 q4a(0.0f, 0.0f, 0.0f, 1.0f);
        if ((flags & kMF2033_QuatCompressionEx) != 0) {
            const int perm = (i1 & 1) | (2 * (i0 & 1));
            const float qx = scast<float>(i0) * kNormFactorEx;
            const float qy = scast<float>(i1) * kNormFactorEx;
            const float qz = scast<float>(i2) * kNormFactorEx;
            const float t = 1.0f - (qx * qx) - (qy * qy) - (qz * qz);
            const float qw = (t < 0.0f) ? 0.0f : std::sqrtf(t);
            switch (perm) {
                case 0: q4a = vec4(qw, qx, qy, qz); break;
                case 1: q4a = vec4(qx, qw, qy, qz); break;
                case 2: q4a = vec4(qx, qy, qw, qz); break;
                case 3: q4a = vec4(qx, qy, qz, qw); break;
            }
        } else {
            const float qx = scast<float>(i0) * kInv32767;
            const float qy = scast<float>(i1) * kInv32767;
            const float qz = scast<float>(i2) * kInv32767;
            const float t = 1.0f - (qx * qx) - (qy * qy) - (qz * qz);
            const float qw = (t < 0.0f) ? 0.0f : std::sqrtf(t);
            q4a = vec4(qx, qy, qz, qw);
        }
        outBone.quats4A[i] = NormalizeVec4Quat(q4a);
    }

    if (outBone.posAnimated) {
        const size_t needed = 8u + scast<size_t>(numFrames) * 6u + sizeof(vec3) * 2u;
        if (stream.Remains() < needed) {
            return false;
        }
        stream.SkipBytes(8); // 2x uint32 header

        MyArray<int16_t> elems(scast<size_t>(numFrames) * 3u);
        stream.ReadToBuffer(elems.data(), elems.size() * sizeof(int16_t));

        vec3 scale(0.0f), offset(0.0f);
        stream.ReadStruct(scale);
        stream.ReadStruct(offset);

        outBone.positions4A.resize(numFrames);
        for (size_t i = 0; i < numFrames; ++i) {
            const float px = scast<float>(elems[i * 3 + 0]) * scale.x + offset.x;
            const float py = scast<float>(elems[i * 3 + 1]) * scale.y + offset.y;
            const float pz = scast<float>(elems[i * 3 + 2]) * scale.z + offset.z;
            outBone.positions4A[i] = vec3(px, py, pz);
        }
    } else {
        if (stream.Remains() < sizeof(vec3)) {
            return false;
        }
        outBone.positions4A.resize(1);
        stream.ReadStruct(outBone.positions4A[0]);
    }

    return true;
}

} // namespace

CharString NormalizeMotionKey(const CharString& pathOrRel) {
    CharString s = ToLowerSlashBack(pathOrRel);
    while (!s.empty() && s.front() == '\\') {
        s.erase(s.begin());
    }

    // Strip leading "content\motions\" or "motions\"
    const size_t mPos = s.find("motions\\");
    if (mPos != CharString::npos && (mPos == 0 || s[mPos - 1] == '\\')) {
        s = s.substr(mPos + 8);
    }

    // Strip known motion extensions (.m2.raw, .motion, .m2, .m3)
    if (EndsWithAscii(s, ".m2.raw")) {
        s.resize(s.size() - 7);
    } else if (EndsWithAscii(s, ".motion")) {
        s.resize(s.size() - 7);
    } else if (EndsWithAscii(s, ".m2") || EndsWithAscii(s, ".m3")) {
        s.resize(s.size() - 3);
    }
    return s;
}

bool LoadLegacy2010Motion(MemStream& stream, Legacy2010MotionData& outMotion) {
    outMotion = Legacy2010MotionData{};
    bool gotHeader = false;
    bool gotInfo = false;
    bool gotData = false;

    while (!stream.Ended()) {
        if (stream.Remains() < 8u) {
            break;
        }
        const uint32_t chunkId = stream.ReadTyped<uint32_t>();
        const uint32_t chunkSize = stream.ReadTyped<uint32_t>();
        if (chunkSize > stream.Remains()) {
            return false;
        }
        const size_t chunkEnd = stream.GetCursor() + chunkSize;
        MemStream sub = stream.Substream(chunkSize);

        switch (chunkId) {
            case kMC2033_HeaderChunk: {
                if (sub.Remains() < 10u) {
                    return false;
                }
                outMotion.version = sub.ReadTyped<uint32_t>();
                outMotion.bonesCRC = sub.ReadTyped<uint32_t>();
                outMotion.numBones = sub.ReadTyped<uint16_t>();
                if (outMotion.version > 6u) {
                    if (sub.Remains() < sizeof(Bitset128)) {
                        return false;
                    }
                    sub.ReadStruct(outMotion.framesBitmask);
                } else {
                    for (uint32_t& d : outMotion.framesBitmask.dwords) d = 0xFFFFFFFFu;
                }
                gotHeader = true;
            } break;

            case kMC2033_InfoChunk: {
                if (sub.Remains() < 6u) {
                    return false;
                }
                outMotion.flags = sub.ReadTyped<uint16_t>();
                if (outMotion.version > 6u) {
                    if (sub.Remains() < 16u) return false;
                    outMotion.speed = sub.ReadTyped<float>();
                    outMotion.accrue = sub.ReadTyped<float>();
                    outMotion.falloff = sub.ReadTyped<float>();
                } else if (outMotion.version < 3u) {
                    sub.SkipBytes(2);
                }
                outMotion.numFrames = sub.ReadTyped<uint32_t>();
                if (outMotion.version > 3u) {
                    if (sub.Remains() < 4u) return false;
                    outMotion.jumpFrame = sub.ReadTyped<uint16_t>();
                    outMotion.landFrame = sub.ReadTyped<uint16_t>();
                    if (outMotion.version > 5u) {
                        if (sub.Remains() < sizeof(Bitset128) * 2u) return false;
                        sub.ReadStruct(outMotion.affectedBones);
                        sub.ReadStruct(outMotion.highQualityBones);
                    } else {
                        for (uint32_t& d : outMotion.affectedBones.dwords) d = 0xFFFFFFFFu;
                        for (uint32_t& d : outMotion.highQualityBones.dwords) d = 0xFFFFFFFFu;
                    }
                }
                gotInfo = true;
            } break;

            case kMC2033_BonesMotionChunk: {
                if (!gotHeader || !gotInfo || outMotion.numBones == 0 || outMotion.numBones > 128u || outMotion.numFrames == 0) {
                    return false;
                }
                outMotion.bones.resize(outMotion.numBones);
                for (size_t bi = 0; bi < outMotion.numBones; ++bi) {
                    if (outMotion.framesBitmask.IsPresent(bi) && outMotion.affectedBones.IsPresent(bi)) {
                        if (!ReadBoneCurve2033(sub, outMotion.numFrames, outMotion.bones[bi])) {
                            return false;
                        }
                    }
                }
                gotData = true;
            } break;

            default:
                break;
        }

        stream.SetCursor(chunkEnd);
    }

    return gotHeader && gotInfo && gotData;
}

void Legacy2010ArchiveIndex::Clear() {
    mRootPath.clear();
    mIsArchiveMode = false;
    mHumanMotionCount = 0;
    mUpkOverrideCount = 0;
    mEntries.clear();
}

void Legacy2010ArchiveIndex::RecomputeStats() {
    mHumanMotionCount = 0;
    for (const auto& kv : mEntries) {
        if (kv.first.rfind("human\\", 0) == 0) {
            ++mHumanMotionCount;
        }
    }
}

bool Legacy2010ArchiveIndex::IndexVfiFile(const fs::path& baseDir, const fs::path& vfiPath) {
    std::ifstream f(vfiPath, std::ios::binary | std::ios::ate);
    if (!f.good()) {
        return false;
    }
    const std::streamoff sz = f.tellg();
    if (sz <= 8) {
        return false;
    }
    BytesArray buf(scast<size_t>(sz));
    f.seekg(0, std::ios::beg);
    f.read(rcast<char*>(buf.data()), sz);
    f.close();

    MemStream stream(buf.data(), buf.size());
    bool foundAny = false;

    while (stream.Remains() >= 8u) {
        const uint32_t cid = stream.ReadTyped<uint32_t>();
        const uint32_t csz = stream.ReadTyped<uint32_t>();
        if (csz > stream.Remains()) {
            break;
        }
        MemStream chunk = stream.Substream(csz);
        stream.SkipBytes(csz);

        if (cid == kVFIChunk_Header) {
            continue;
        }

        // Package chunk: subchunk 0 = package header, subchunk 1 = files list
        fs::path packFilePath;
        while (chunk.Remains() >= 8u) {
            const uint32_t scid = chunk.ReadTyped<uint32_t>();
            const uint32_t scsz = chunk.ReadTyped<uint32_t>();
            if (scsz > chunk.Remains()) {
                break;
            }
            MemStream sub = chunk.Substream(scsz);
            chunk.SkipBytes(scsz);

            if (scid == kVFIPackChunk_Header) {
                const CharString packName = sub.ReadStringZ();
                if (!packName.empty()) {
                    packFilePath = baseDir / packName;
                }
            } else if (scid == kVFIPackChunk_Files && !packFilePath.empty()) {
                while (sub.Remains() >= 20u) {
                    const uint32_t hdr = sub.ReadTyped<uint32_t>();
                    const uint32_t offset = sub.ReadTyped<uint32_t>();
                    const uint32_t uSize = sub.ReadTyped<uint32_t>();
                    const uint32_t cSize = sub.ReadTyped<uint32_t>();
                    const uint32_t nameLen = sub.ReadTyped<uint32_t>();
                    if (nameLen == 0 || nameLen > sub.Remains()) {
                        break;
                    }

                    const uint8_t xorMask = scast<uint8_t>(hdr & 0xFFu);
                    CharString fullPath;
                    fullPath.resize(nameLen - 1u);
                    const uint8_t* rawName = sub.GetDataAtCursor();
                    for (uint32_t i = 0; i + 1u < nameLen; ++i) {
                        fullPath[i] = scast<char>(rawName[i] ^ xorMask);
                    }
                    sub.SkipBytes(nameLen);

                    const CharString lower = ToLowerSlashBack(fullPath);
                    if (EndsWithAscii(lower, ".motion")) {
                        const CharString key = NormalizeMotionKey(lower);
                        if (!key.empty()) {
                            Entry e;
                            e.packPath = packFilePath;
                            e.offset = offset;
                            e.sizeUncompressed = uSize;
                            e.sizeCompressed = cSize;
                            e.isLooseFile = false;
                            e.originalPath = fullPath;
                            mEntries[key] = std::move(e);
                            foundAny = true;
                        }
                    }
                }
            }
        }
    }

    return foundAny;
}

bool Legacy2010ArchiveIndex::IndexUpkFile(const fs::path& upkPath) {
    std::ifstream f(upkPath, std::ios::binary | std::ios::ate);
    if (!f.good()) {
        return false;
    }
    const uint64_t fileLen = scast<uint64_t>(f.tellg());
    if (fileLen <= 16u) {
        return false;
    }

    uint64_t pos = 0;
    uint64_t blobOffset = 0;
    bool hasBlob = false;
    BytesArray tocBuf;

    while (pos + 8u <= fileLen) {
        f.seekg(scast<std::streamoff>(pos), std::ios::beg);
        uint32_t hdr[2] = { 0, 0 };
        f.read(rcast<char*>(hdr), 8);
        if (!f.good()) {
            break;
        }
        const uint32_t cid = hdr[0];
        const uint32_t csz = hdr[1];
        if (pos + 8u + csz > fileLen) {
            break;
        }
        if (cid == kUPKChunk_Blob) {
            blobOffset = pos + 8u;
            hasBlob = true;
        } else if (cid == kUPKChunk_TOC) {
            tocBuf.resize(csz);
            f.read(rcast<char*>(tocBuf.data()), csz);
        }
        pos += 8u + csz;
    }

    if (!hasBlob || tocBuf.empty()) {
        return false;
    }

    MemStream sub(tocBuf.data(), tocBuf.size());
    bool foundAny = false;
    while (sub.Remains() >= 20u) {
        const uint32_t crc = sub.ReadTyped<uint32_t>();
        const uint32_t offset = sub.ReadTyped<uint32_t>();
        const uint32_t uSize = sub.ReadTyped<uint32_t>();
        const uint32_t cSize = sub.ReadTyped<uint32_t>();
        const uint32_t nameLen = sub.ReadTyped<uint32_t>();
        if (nameLen == 0 || nameLen > sub.Remains()) {
            break;
        }

        const uint8_t xorMask = scast<uint8_t>(crc & 0xFFu);
        CharString fullPath;
        fullPath.resize(nameLen - 1u);
        const uint8_t* rawName = sub.GetDataAtCursor();
        for (uint32_t i = 0; i + 1u < nameLen; ++i) {
            fullPath[i] = scast<char>(rawName[i] ^ xorMask);
        }
        sub.SkipBytes(nameLen);

        const CharString lower = ToLowerSlashBack(fullPath);
        if (EndsWithAscii(lower, ".motion")) {
            const CharString key = NormalizeMotionKey(lower);
            if (!key.empty()) {
                Entry e;
                e.packPath = upkPath;
                e.offset = blobOffset + offset;
                e.sizeUncompressed = uSize;
                e.sizeCompressed = cSize;
                e.isLooseFile = false;
                e.originalPath = fullPath;
                mEntries[key] = std::move(e);
                ++mUpkOverrideCount;
                foundAny = true;
            }
        }
    }

    return foundAny;
}

bool Legacy2010ArchiveIndex::IndexLooseFolder(const fs::path& baseDir) {
    std::error_code ec;
    fs::path scanRoot = baseDir;
    if (fs::is_directory(baseDir / L"content" / L"motions", ec)) {
        scanRoot = baseDir / L"content" / L"motions";
    } else if (fs::is_directory(baseDir / L"motions", ec)) {
        scanRoot = baseDir / L"motions";
    }

    bool foundAny = false;
    for (fs::recursive_directory_iterator it(scanRoot, fs::directory_options::skip_permission_denied, ec), end;
         it != end && !ec; it.increment(ec)) {
        if (!it->is_regular_file(ec)) {
            continue;
        }
        const fs::path p = it->path();
        const CharString ext = ToLowerSlashBack(p.extension().u8string());
        if (ext != ".motion") {
            continue;
        }
        fs::path rel = fs::relative(p, scanRoot, ec);
        if (ec) {
            ec.clear();
            continue;
        }
        const CharString key = NormalizeMotionKey(rel.u8string());
        if (key.empty()) {
            continue;
        }
        const uint64_t fsz = it->file_size(ec);
        if (ec || fsz == 0 || fsz > 0x10000000u) {
            ec.clear();
            continue;
        }
        Entry e;
        e.packPath = p;
        e.offset = 0;
        e.sizeUncompressed = scast<uint32_t>(fsz);
        e.sizeCompressed = scast<uint32_t>(fsz);
        e.isLooseFile = true;
        e.originalPath = rel.u8string();
        mEntries[key] = std::move(e);
        foundAny = true;
    }

    return foundAny;
}

bool Legacy2010ArchiveIndex::Open(const fs::path& rootDir, CharString& outError) {
    this->Clear();
    outError.clear();

    std::error_code ec;
    if (rootDir.empty() || !fs::exists(rootDir, ec)) {
        outError = "Directory does not exist: " + rootDir.u8string();
        return false;
    }

    mRootPath = rootDir;
    fs::path vfiPath = rootDir / L"content.vfi";
    if (fs::is_regular_file(vfiPath, ec)) {
        mIsArchiveMode = true;
        if (!this->IndexVfiFile(rootDir, vfiPath)) {
            outError = "Failed to index .motion entries from content.vfi";
            return false;
        }

        // Index optional content.upk0..content.upk9 patch overrides in sorted order
        MyArray<fs::path> upks;
        for (const auto& de : fs::directory_iterator(rootDir, ec)) {
            if (!de.is_regular_file(ec)) continue;
            const CharString fn = ToLowerSlashBack(de.path().filename().u8string());
            if (fn.rfind("content.upk", 0) == 0) {
                upks.push_back(de.path());
            }
        }
        std::sort(upks.begin(), upks.end());
        for (const fs::path& upk : upks) {
            this->IndexUpkFile(upk);
        }
    } else {
        mIsArchiveMode = false;
        if (!this->IndexLooseFolder(rootDir)) {
            outError = "No content.vfi and no loose .motion files found in: " + rootDir.u8string();
            return false;
        }
    }

    this->RecomputeStats();
    if (mEntries.empty()) {
        outError = "No Metro 2033 (2010) .motion files found.";
        return false;
    }
    return true;
}

bool Legacy2010ArchiveIndex::HasMotion(const CharString& normalizedKey) const {
    return mEntries.find(normalizedKey) != mEntries.end();
}

bool Legacy2010ArchiveIndex::ExtractMotionBytes(const CharString& normalizedKey, BytesArray& outBytes) const {
    outBytes.clear();
    const auto it = mEntries.find(normalizedKey);
    if (it == mEntries.end()) {
        return false;
    }
    const Entry& e = it->second;
    std::ifstream f(e.packPath, std::ios::binary);
    if (!f.good()) {
        return false;
    }
    if (e.offset > 0) {
        f.seekg(scast<std::streamoff>(e.offset), std::ios::beg);
    }

    if (e.isLooseFile || e.sizeCompressed == e.sizeUncompressed) {
        outBytes.resize(e.sizeUncompressed);
        f.read(rcast<char*>(outBytes.data()), e.sizeUncompressed);
        return f.good() || f.gcount() == scast<std::streamsize>(e.sizeUncompressed);
    }

    BytesArray comp(e.sizeCompressed);
    f.read(rcast<char*>(comp.data()), e.sizeCompressed);
    if (!f.good() && f.gcount() != scast<std::streamsize>(e.sizeCompressed)) {
        return false;
    }

    outBytes.resize(e.sizeUncompressed);
    const size_t dec = MetroCompression::DecompressStreamLegacyQLZ3(comp.data(), comp.size(), outBytes.data(), outBytes.size());
    if (dec != e.sizeUncompressed) {
        outBytes.clear();
        return false;
    }
    return true;
}

bool Legacy2010ArchiveIndex::LoadMotion(const CharString& normalizedKey, Legacy2010MotionData& outMotion) const {
    BytesArray raw;
    if (!this->ExtractMotionBytes(normalizedKey, raw)) {
        return false;
    }
    MemStream stream(raw.data(), raw.size());
    return LoadLegacy2010Motion(stream, outMotion);
}

bool Legacy2010ArchiveIndex::ValidateSourceFolder(const fs::path& dir, CharString& outSummary, size_t* outMotionCount) {
    if (outMotionCount) *outMotionCount = 0;
    Legacy2010ArchiveIndex idx;
    CharString err;
    if (!idx.Open(dir, err)) {
        outSummary = err;
        return false;
    }
    if (outMotionCount) *outMotionCount = idx.GetTotalMotionCount();
    if (idx.IsArchiveMode()) {
        outSummary = "Metro 2033 (2010) VFI/UPK: " + std::to_string(idx.GetTotalMotionCount()) +
                     " .motion (" + std::to_string(idx.GetHumanMotionCount()) + " human, " +
                     std::to_string(idx.GetUpkOverrideCount()) + " UPK patches)";
    } else {
        outSummary = "Loose .motion folder: " + std::to_string(idx.GetTotalMotionCount()) +
                     " .motion (" + std::to_string(idx.GetHumanMotionCount()) + " human)";
    }
    return true;
}

MyArray<fs::path> Legacy2010ArchiveIndex::FindSteamMetro2033Folders() {
    MyArray<fs::path> found;
    auto tryAdd = [&](const fs::path& p) {
        std::error_code ec;
        if (fs::is_regular_file(p / L"content.vfi", ec)) {
            const fs::path canon = fs::weakly_canonical(p, ec);
            for (const fs::path& ex : found) {
                if (ex == canon) return;
            }
            found.push_back(canon);
        }
    };

    // 1. Read SteamPath from Registry HKCU\Software\Valve\Steam
    MyArray<fs::path> steamRoots;
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        wchar_t buf[1024] = {};
        DWORD sz = sizeof(buf);
        if (RegQueryValueExW(hKey, L"SteamPath", nullptr, nullptr, rcast<LPBYTE>(buf), &sz) == ERROR_SUCCESS) {
            steamRoots.push_back(fs::path(buf));
        }
        RegCloseKey(hKey);
    }

    // Add common Steam locations
    steamRoots.push_back(L"C:\\Program Files (x86)\\Steam");
    steamRoots.push_back(L"D:\\Steam");
    steamRoots.push_back(L"D:\\SteamLibrary");
    steamRoots.push_back(L"D:\\Programms\\Steam");
    steamRoots.push_back(L"D:\\Programs\\Steam");
    steamRoots.push_back(L"E:\\Steam");
    steamRoots.push_back(L"E:\\SteamLibrary");

    // Parse steamapps\libraryfolders.vdf to discover all Steam libraries
    MyArray<fs::path> libs = steamRoots;
    for (const fs::path& sr : steamRoots) {
        const fs::path vdf = sr / L"steamapps" / L"libraryfolders.vdf";
        std::ifstream f(vdf);
        if (!f.good()) continue;
        CharString line;
        while (std::getline(f, line)) {
            const size_t pKey = line.find("\"path\"");
            if (pKey == CharString::npos) continue;
            const size_t q1 = line.find('"', pKey + 6);
            if (q1 == CharString::npos) continue;
            const size_t q2 = line.find('"', q1 + 1);
            if (q2 == CharString::npos) continue;
            CharString rawPath = line.substr(q1 + 1, q2 - q1 - 1);
            CharString unesc;
            for (size_t i = 0; i < rawPath.size(); ++i) {
                if (rawPath[i] == '\\' && i + 1 < rawPath.size() && rawPath[i + 1] == '\\') {
                    unesc.push_back('\\');
                    ++i;
                } else {
                    unesc.push_back(rawPath[i]);
                }
            }
            if (!unesc.empty()) {
                libs.push_back(fs::u8path(unesc));
            }
        }
    }

    for (const fs::path& lib : libs) {
        tryAdd(lib / L"steamapps" / L"common" / L"Metro 2033");
    }
    tryAdd(L"D:\\Games\\Metro 2033");
    tryAdd(L"C:\\Games\\Metro 2033");

    return found;
}

} // namespace mex
