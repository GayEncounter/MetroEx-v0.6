#include "MetroFaceFX.h"
#include "MetroSkeleton.h"
#include "MetroFileSystem.h"
#include "log.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <functional>
#include <limits>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

namespace {

static const FaceFXAnimInfo kEmptyAnimInfo;
static constexpr int        kMaxAvlDepth = 256;
static constexpr float      kFltMaxVal = 3.402823466e+38f;
static constexpr float      kInv255 = 1.0f / 255.0f;
static constexpr float      kInv65535 = 1.0f / 65535.0f;
static constexpr float      kSlopeRange = 1.999998f;
static constexpr float      kSlopeHalfRange = 0.999999f;

inline CharString ToLowerAscii(const CharString& s) {
    CharString out = s;
    for (char& c : out) {
        c = scast<char>(std::tolower(scast<unsigned char>(c)));
    }
    return out;
}

inline CharString NormalizeBoneNameForSkeleton(const CharString& fxBoneName) {
    // Matches 4A uSkeleton_m.dll fx_value::load (1802cb090):
    // spaces -> underscores, ASCII uppercase -> lowercase.
    CharString out = fxBoneName;
    for (char& c : out) {
        if (c == ' ') {
            c = '_';
        } else {
            c = scast<char>(std::tolower(scast<unsigned char>(c)));
        }
    }
    return out;
}

inline CharString NormalizeSlashPath(const CharString& s) {
    CharString out;
    out.reserve(s.size());
    for (char c : s) {
        out.push_back(c == '/' ? '\\' : c);
    }
    while (!out.empty() && out.front() == '\\') {
        out.erase(out.begin());
    }
    return out;
}

inline bool EqualsIgnoreCaseAscii(const CharString& a, const CharString& b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(scast<unsigned char>(a[i])) != std::tolower(scast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

inline bool StartsWithIgnoreCaseAscii(const CharString& s, const char* prefix) {
    const size_t n = std::strlen(prefix);
    if (s.size() < n) {
        return false;
    }
    for (size_t i = 0; i < n; ++i) {
        if (std::tolower(scast<unsigned char>(s[i])) != std::tolower(scast<unsigned char>(prefix[i]))) {
            return false;
        }
    }
    return true;
}

inline bool EndsWithIgnoreCaseAscii(const CharString& s, const char* suffix) {
    const size_t n = std::strlen(suffix);
    if (s.size() < n) {
        return false;
    }
    const size_t off = s.size() - n;
    for (size_t i = 0; i < n; ++i) {
        if (std::tolower(scast<unsigned char>(s[off + i])) != std::tolower(scast<unsigned char>(suffix[i]))) {
            return false;
        }
    }
    return true;
}

// Standard Hamilton quaternion product in (w, x, y, z) convention
inline quat HamiltonMul(const quat& a, const quat& b) {
    return quat(
        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
        a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w
    );
}

inline quat SafeNormalizeQuat(const quat& q) {
    const float len2 = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    if (len2 > 1e-12f && std::isfinite(len2)) {
        const float invLen = 1.0f / std::sqrtf(len2);
        return quat(q.w * invLen, q.x * invLen, q.y * invLen, q.z * invLen);
    }
    return quat(1.0f, 0.0f, 0.0f, 0.0f);
}

// Exact slerp from identity to unit quaternion q with weight w in [0, 1]
// Matches 4A uSkeleton_m.dll bone_apply_fx (1802c5fa0)
inline quat ScaleDeltaQuat(quat q, float weight) {
    q = SafeNormalizeQuat(q);
    if (q.w < 0.0f) {
        q = quat(-q.w, -q.x, -q.y, -q.z);
    }
    if (weight <= 0.0f) {
        return quat(1.0f, 0.0f, 0.0f, 0.0f);
    }
    if (weight >= 1.0f) {
        return q;
    }

    const float sinHalf2 = q.x * q.x + q.y * q.y + q.z * q.z;
    if (sinHalf2 <= 1e-12f) {
        return quat(1.0f, 0.0f, 0.0f, 0.0f);
    }
    const float sinHalf = std::sqrtf(sinHalf2);
    const float halfAngle = std::atan2f(sinHalf, q.w);
    const float scaledHalf = halfAngle * weight;
    const float newSin = std::sinf(scaledHalf);
    const float newCos = std::cosf(scaledHalf);
    const float scale = newSin / sinHalf;
    return SafeNormalizeQuat(quat(newCos, q.x * scale, q.y * scale, q.z * scale));
}

// OC3 FaceFX archive binary stream reader with full bounds checking and LE/BE support.
// Format reverse-engineered from 4A uSkeleton_m.dll (FxArchive::Open @ 18031ad00,
// FxActor::Serialize @ 18030d200, FxMasterBoneList @ 180331170, FxCompiledFaceGraph @ 180359420,
// FxAnimGroup @ 180300dc0, FxAnim @ 1803425a0).
class FxArchiveReader {
public:
    explicit FxArchiveReader(MemStream& stream)
        : mStream(stream)
        , mBigEndian(false)
        , mSdkVersion(0)
        , mFileFormatVersion(0)
        , mFailed(false)
    {}

    bool Failed() const { return mFailed; }
    void SetFailed() { mFailed = true; }
    uint32_t SdkVersion() const { return mSdkVersion; }
    uint32_t FileFormatVersion() const { return mFileFormatVersion; }

    bool ReadBytes(void* dst, size_t count) {
        if (mFailed || mStream.Remains() < count) {
            mFailed = true;
            return false;
        }
        if (count > 0) {
            mStream.ReadToBuffer(dst, count);
        }
        return true;
    }

    bool SkipBytes(size_t count) {
        if (mFailed || mStream.Remains() < count) {
            mFailed = true;
            return false;
        }
        mStream.SkipBytes(count);
        return true;
    }

    uint8_t ReadU8() {
        uint8_t v = 0;
        ReadBytes(&v, 1);
        return v;
    }

    uint16_t ReadU16() {
        uint16_t v = 0;
        if (!ReadBytes(&v, 2)) {
            return 0;
        }
        if (mBigEndian) {
            v = scast<uint16_t>((v >> 8) | (v << 8));
        }
        return v;
    }

    int16_t ReadI16() {
        return scast<int16_t>(ReadU16());
    }

    uint32_t ReadU32() {
        uint32_t v = 0;
        if (!ReadBytes(&v, 4)) {
            return 0;
        }
        if (mBigEndian) {
            v = ((v & 0x000000FFu) << 24) |
                ((v & 0x0000FF00u) << 8)  |
                ((v & 0x00FF0000u) >> 8)  |
                ((v & 0xFF000000u) >> 24);
        }
        return v;
    }

    int32_t ReadI32() {
        return scast<int32_t>(ReadU32());
    }

    float ReadF32() {
        const uint32_t bits = ReadU32();
        float f = 0.0f;
        std::memcpy(&f, &bits, sizeof(float));
        return std::isfinite(f) ? f : 0.0f;
    }

    bool ReadFxBool() {
        // OC3 FxArchive::operator<<(FxBool&) (FUN_18031d290) serializes a 32-bit integer
        return ReadU32() != 0;
    }

    CharString ReadFxString() {
        const uint32_t len = ReadU32();
        if (mFailed || len > mStream.Remains()) {
            mFailed = true;
            return CharString();
        }
        CharString s(len, '\0');
        if (len > 0) {
            ReadBytes(s.data(), len);
        }
        // Trim trailing NUL if present in licensee/project strings
        while (!s.empty() && s.back() == '\0') {
            s.pop_back();
        }
        return s;
    }

    CharString ReadFxName() {
        if (GetClassVersion("FxName") >= 1 && mSdkVersion >= 1600) {
            const uint32_t nameId = ReadU32();
            if (mFailed) {
                return CharString();
            }
            const auto it = mIdToName.find(nameId);
            if (it != mIdToName.end()) {
                return it->second;
            }
            return CharString();
        }
        return ReadFxString();
    }

    uint16_t GetClassVersion(const char* className) {
        if (mSdkVersion >= 1700) {
            const auto it = mClassVersions.find(className);
            return (it != mClassVersions.end()) ? it->second : 0;
        }
        return ReadU16();
    }

    bool SkipBitset() {
        const uint32_t numBits = ReadU32();
        if (mFailed) {
            return false;
        }
        const uint64_t numWords = (scast<uint64_t>(numBits) + 31ull) / 32ull;
        const uint64_t byteCount = numWords * 4ull;
        if (byteCount > mStream.Remains()) {
            mFailed = true;
            return false;
        }
        return SkipBytes(scast<size_t>(byteCount));
    }

    bool IsPointerSeen(uint32_t objId) const {
        return mSeenPtrs.find(objId) != mSeenPtrs.end();
    }

    void MarkPointerSeen(uint32_t objId) {
        mSeenPtrs.insert(objId);
    }

    // Generic OC3 FxAVLNode recursive reader with cycle/depth protection.
    template <typename ReadKeyFn, typename ReadValFn, typename OnItemFn>
    bool ReadAvlNode(ReadKeyFn&& readKey, ReadValFn&& readVal, OnItemFn&& onItem, int depth) {
        if (mFailed || depth > kMaxAvlDepth) {
            mFailed = true;
            return false;
        }
        const uint32_t objId = ReadU32();
        if (mFailed) {
            return false;
        }
        if (objId == 0xFFFFFFFFu) {
            return true;
        }
        if (IsPointerSeen(objId)) {
            return true;
        }
        MarkPointerSeen(objId);

        auto key = readKey();
        if (mFailed) {
            return false;
        }
        auto val = readVal();
        if (mFailed) {
            return false;
        }
        const uint32_t height = ReadU32();
        (void)height;
        if (mFailed) {
            return false;
        }
        if (!ReadAvlNode(readKey, readVal, onItem, depth + 1)) {
            return false;
        }
        if (!ReadAvlNode(readKey, readVal, onItem, depth + 1)) {
            return false;
        }
        if (!ReadAvlNode(readKey, readVal, onItem, depth + 1)) {
            return false;
        }
        const int16_t balance = ReadI16();
        (void)balance;
        if (mFailed) {
            return false;
        }
        onItem(std::move(key), std::move(val));
        return !mFailed;
    }

    template <typename ReadKeyFn, typename ReadValFn, typename OnItemFn>
    bool ReadAvlTree(ReadKeyFn&& readKey, ReadValFn&& readVal, OnItemFn&& onItem) {
        const uint32_t count = ReadU32();
        if (mFailed) {
            return false;
        }
        uint32_t seen = 0;
        const bool ok = ReadAvlNode(readKey, readVal, [&](auto&& k, auto&& v) {
            ++seen;
            onItem(std::move(k), std::move(v));
        }, 0);
        if (!ok || mFailed || seen != count) {
            mFailed = true;
            return false;
        }
        return true;
    }

    template <typename ReadKeyFn, typename ReadValFn, typename OnItemFn>
    bool ReadHashTable(ReadKeyFn&& readKey, ReadValFn&& readVal, OnItemFn&& onItem) {
        uint32_t totalItems = 0;
        if (mFileFormatVersion > 2) {
            totalItems = ReadU32();
        }
        const uint32_t numBins = ReadU32();
        if (mFailed || numBins > 65536u) {
            mFailed = true;
            return false;
        }
        uint32_t seenTotal = 0;
        for (uint32_t b = 0; b < numBins; ++b) {
            const uint32_t binIdx = ReadU32();
            (void)binIdx;
            if (mFailed) {
                return false;
            }
            if (!ReadAvlTree(readKey, readVal, [&](auto&& k, auto&& v) {
                    ++seenTotal;
                    onItem(std::move(k), std::move(v));
                })) {
                return false;
            }
        }
        if (mFileFormatVersion > 2 && seenTotal != totalItems) {
            mFailed = true;
            return false;
        }
        return !mFailed;
    }

    bool OpenArchive() {
        char magic[4] = {};
        if (!ReadBytes(magic, 4)) {
            return false;
        }
        if (std::memcmp(magic, "FACE", 4) == 0) {
            mBigEndian = false;
        } else if (std::memcmp(magic, "FACB", 4) == 0) {
            mBigEndian = true;
        } else {
            mFailed = true;
            return false;
        }

        mSdkVersion = ReadU32();
        if (mFailed || mSdkVersion < 1600 || mSdkVersion > 4000) {
            mFailed = true;
            return false;
        }

        if (mSdkVersion >= 1720) {
            mFileFormatVersion = ReadU32();
            if (mFailed || mFileFormatVersion >= 11) {
                mFailed = true;
                return false;
            }
        }

        if (mSdkVersion < 1700) {
            // Legacy string version header
            (void)ReadU16();
        }
        const CharString licensee = ReadFxString();
        const CharString project = ReadFxString();
        const uint32_t licenseeVersion = ReadU32();
        (void)licensee;
        (void)project;
        (void)licenseeVersion;
        if (mFailed) {
            return false;
        }

        // FxArchiveDirectory::Serialize (18031d4e0)
        if (mSdkVersion >= 1600) {
            const uint16_t dirVersion = ReadU16();
            if (mFailed) {
                return false;
            }
            if (dirVersion != 0) {
                if (!ReadHashTable(
                        [&]() { return ReadFxString(); },
                        [&]() { return ReadU16(); },
                        [&](CharString&& clsName, uint16_t clsVer) {
                            mClassVersions[std::move(clsName)] = clsVer;
                        })) {
                    return false;
                }

                if (dirVersion == 1) {
                    const uint32_t numNames = ReadU32();
                    if (mFailed || numNames > 1000000u) {
                        mFailed = true;
                        return false;
                    }
                    for (uint32_t i = 0; i < numNames; ++i) {
                        CharString name = ReadFxString();
                        if (mFailed) {
                            return false;
                        }
                        mIdToName[i] = std::move(name);
                    }
                } else {
                    // IdToName AVL tree (u32 -> FxString)
                    if (!ReadAvlTree(
                            [&]() { return ReadU32(); },
                            [&]() { return ReadFxString(); },
                            [&](uint32_t id, CharString&& name) {
                                mIdToName[id] = std::move(name);
                            })) {
                        return false;
                    }
                    // NameToId AVL tree (FxString -> u32) - validate & skip
                    if (!ReadAvlTree(
                            [&]() { return ReadFxString(); },
                            [&]() { return ReadU32(); },
                            [&](CharString&&, uint32_t) {})) {
                        return false;
                    }
                }
            }
        }

        return !mFailed;
    }

private:
    MemStream&                            mStream;
    bool                                  mBigEndian;
    uint32_t                              mSdkVersion;
    uint32_t                              mFileFormatVersion;
    bool                                  mFailed;
    std::unordered_map<CharString, uint16_t> mClassVersions;
    std::unordered_map<uint32_t, CharString> mIdToName;
    std::unordered_set<uint32_t>          mSeenPtrs;
};

// Case-insensitive VFS path helpers (MetroFileSystem::FindFile is case-sensitive)
MyHandle FindChildCaseInsensitive(const MetroFileSystem& mfs, MyHandle folder, const CharString& name) {
    if (folder == kInvalidHandle || !mfs.IsFolder(folder)) {
        return kInvalidHandle;
    }
    for (MyHandle child = mfs.GetFirstChild(folder); child != kInvalidHandle; child = mfs.GetNextChild(child)) {
        if (EqualsIgnoreCaseAscii(mfs.GetName(child), name)) {
            return child;
        }
    }
    return kInvalidHandle;
}

MyHandle FindRelativeFileCaseInsensitive(const MetroFileSystem& mfs, MyHandle startFolder, const CharString& relPath) {
    MyHandle cur = startFolder;
    size_t pos = 0;
    while (pos < relPath.size() && cur != kInvalidHandle) {
        size_t slash = relPath.find('\\', pos);
        const bool isLast = (slash == CharString::npos);
        const CharString segment = isLast ? relPath.substr(pos) : relPath.substr(pos, slash - pos);
        if (!segment.empty()) {
            cur = FindChildCaseInsensitive(mfs, cur, segment);
            if (cur == kInvalidHandle) {
                return kInvalidHandle;
            }
            if (!isLast && !mfs.IsFolder(cur)) {
                return kInvalidHandle;
            }
        }
        if (isLast) {
            break;
        }
        pos = slash + 1;
    }
    if (cur != kInvalidHandle && mfs.IsFile(cur)) {
        return cur;
    }
    return kInvalidHandle;
}

CharString BuildFaceFXRelFilePath(const CharString& skelFaceFxRef) {
    CharString rel = NormalizeSlashPath(skelFaceFxRef);
    if (rel.empty()) {
        return CharString();
    }
    if (!EndsWithIgnoreCaseAscii(rel, ".facefx_ingame")) {
        rel += ".facefx_ingame";
    }
    return rel;
}

MyHandle GetVfsContentRoot(const MetroFileSystem& mfs) {
    const MyHandle root = mfs.GetRootFolder();
    if (root == kInvalidHandle) {
        return kInvalidHandle;
    }
    const MyHandle contentFolder = FindChildCaseInsensitive(mfs, root, "content");
    return (contentFolder != kInvalidHandle && mfs.IsFolder(contentFolder)) ? contentFolder : root;
}

int LanguagePriorityRank(const CharString& langLower) {
    static const char* const kPriority[] = {
        "us", "en", "ru", "uk", "de", "fr", "es", "it", "pl", "cz", "jp"
    };
    for (int i = 0; i < scast<int>(sizeof(kPriority) / sizeof(kPriority[0])); ++i) {
        if (langLower == kPriority[i]) {
            return i;
        }
    }
    return 100;
}

inline float EvalCubicHermite(float t0, float v0, float so0, float t1, float v1, float si1, float t) {
    const float dt = t1 - t0;
    if (dt <= 1e-7f) {
        return v0;
    }
    const float u = (t - t0) / dt;
    const float m0 = so0 * dt;
    const float m1 = si1 * dt;
    return (((2.0f * v0 - 2.0f * v1 + m0 + m1) * u +
             (3.0f * v1 - 3.0f * v0 - 2.0f * m0 - m1)) * u + m0) * u + v0;
}

inline float DecodeCompressedSlope(const uint8_t* ptr, uint32_t sizeCode, size_t bytesLeft, size_t& outAdvance) {
    outAdvance = 0;
    switch (sizeCode) {
        case 0:
            return 0.0f;
        case 1: {
            if (bytesLeft < 1) {
                return 0.0f;
            }
            outAdvance = 1;
            const float y = scast<float>(ptr[0]) * kInv255 * kSlopeRange - kSlopeHalfRange;
            const float denom = std::sqrtf((std::max)(1e-12f, 1.0f - y * y));
            return y / denom;
        }
        case 2: {
            if (bytesLeft < 2) {
                return 0.0f;
            }
            outAdvance = 2;
            uint16_t raw = 0;
            std::memcpy(&raw, ptr, sizeof(uint16_t));
            const float y = scast<float>(raw) * kInv65535 * kSlopeRange - kSlopeHalfRange;
            const float denom = std::sqrtf((std::max)(1e-12f, 1.0f - y * y));
            return y / denom;
        }
        case 3: {
            if (bytesLeft < 4) {
                return 0.0f;
            }
            outAdvance = 4;
            float f = 0.0f;
            std::memcpy(&f, ptr, sizeof(float));
            return std::isfinite(f) ? f : 0.0f;
        }
        default:
            return 0.0f;
    }
}

} // namespace

MetroFaceFX::MetroFaceFX()
    : mLoaded(false)
    , mMatchedBoneCount(0)
{
}

MetroFaceFX::~MetroFaceFX() {
}

void MetroFaceFX::Clear() {
    mLoaded = false;
    mSourcePath.clear();
    mActorName.clear();
    mMatchedBoneCount = 0;
    mMasterBones.clear();
    mGraphNodes.clear();
    mAnimInfos.clear();
    mAnimData.clear();
    mCurves.clear();
    mEvents.clear();
    mUncompressedKeys.clear();
    mCompressedData.clear();
}

bool MetroFaceFX::LoadFromData(MemStream& stream, const CharString& sourceVfsPath) {
    this->Clear();

    if (stream.Remains() < 16) {
        LogPrint(LogLevel::Warning, "MetroFaceFX: stream too small to be a valid FaceFX archive.");
        return false;
    }

    FxArchiveReader ar(stream);
    if (!ar.OpenArchive()) {
        LogPrint(LogLevel::Warning, "MetroFaceFX: failed to open FaceFX archive header (" + sourceVfsPath + ").");
        return false;
    }

    // 1. FxActor header (FxActor::Serialize @ 18030d200)
    mActorName = ar.ReadFxName();
    const uint16_t actorVer = ar.GetClassVersion("FxActor");
    if (actorVer > 4) {
        (void)ar.ReadFxBool(); // isPublished
    }
    if (ar.Failed()) {
        LogPrint(LogLevel::Warning, "MetroFaceFX: failed reading FxActor header (" + sourceVfsPath + ").");
        this->Clear();
        return false;
    }

    auto readFxTransform = [&]() -> FxTransform {
        FxTransform xf;
        xf.pos.x = ar.ReadF32();
        xf.pos.y = ar.ReadF32();
        xf.pos.z = ar.ReadF32();
        // OC3 FxQuat stores (w, x, y, z)
        const float qw = ar.ReadF32();
        const float qx = ar.ReadF32();
        const float qy = ar.ReadF32();
        const float qz = ar.ReadF32();
        xf.rot = quat(qw, qx, qy, qz);
        xf.scale.x = ar.ReadF32();
        xf.scale.y = ar.ReadF32();
        xf.scale.z = ar.ReadF32();
        return xf;
    };

    // 2. FxMasterBoneList (180331170)
    const uint16_t mblVer = ar.GetClassVersion("FxMasterBoneList");
    const uint32_t numMasterBones = ar.ReadU32();
    if (ar.Failed() || numMasterBones > 4096u) {
        LogPrint(LogLevel::Warning, "MetroFaceFX: invalid master bone count (" + sourceVfsPath + ").");
        this->Clear();
        return false;
    }

    mMasterBones.resize(numMasterBones);
    for (uint32_t bi = 0; bi < numMasterBones; ++bi) {
        FxMasterBone& bone = mMasterBones[bi];
        if (mblVer > 5) {
            bone.weightNodeIndex = ar.ReadU32();
        }
        // FxBone::Serialize (18034b940): FxNamedObject + refTransform
        bone.name = ar.ReadFxName();
        (void)ar.GetClassVersion("FxBone");
        bone.refTransform = readFxTransform();
        bone.refTransform.rot = SafeNormalizeQuat(bone.refTransform.rot);
        if (mblVer > 2) {
            (void)readFxTransform(); // defaultTransform
        }
        (void)ar.ReadI32(); // clientIndex
        bone.refWeight = ar.ReadF32();

        const uint32_t numLinks = ar.ReadU32();
        if (ar.Failed() || numLinks > 4096u) {
            LogPrint(LogLevel::Warning, "MetroFaceFX: corrupt master bone pose links (" + sourceVfsPath + ").");
            this->Clear();
            return false;
        }
        bone.links.resize(numLinks);
        for (uint32_t li = 0; li < numLinks; ++li) {
            bone.links[li].nodeIndex = ar.ReadU32();
            bone.links[li].deltaTransform = readFxTransform();
        }
        if (ar.Failed()) {
            LogPrint(LogLevel::Warning, "MetroFaceFX: truncated master bone list (" + sourceVfsPath + ").");
            this->Clear();
            return false;
        }
    }

    // 3. FxCompiledFaceGraph (180359420 for ver 5, 18035a5a0 for ver <= 4)
    const uint16_t cfgVer = ar.GetClassVersion("FxCompiledFaceGraph");
    const uint32_t numNodes = ar.ReadU32();
    if (ar.Failed() || numNodes > 65536u) {
        LogPrint(LogLevel::Warning, "MetroFaceFX: invalid compiled face graph node count (" + sourceVfsPath + ").");
        this->Clear();
        return false;
    }

    auto readUserPropsArray = [&]() -> bool {
        const uint32_t nProps = ar.ReadU32();
        if (ar.Failed() || nProps > 4096u) {
            return false;
        }
        for (uint32_t pi = 0; pi < nProps; ++pi) {
            (void)ar.ReadFxName();
            (void)ar.GetClassVersion("FxFaceGraphNodeUserProperty");
            (void)ar.ReadI32(); // propertyType
            (void)ar.ReadI32(); // intVal
            (void)ar.ReadF32(); // floatVal
            const uint32_t nStrs = ar.ReadU32();
            if (ar.Failed() || nStrs > 4096u) {
                return false;
            }
            for (uint32_t si = 0; si < nStrs; ++si) {
                (void)ar.ReadFxString();
            }
            if (ar.Failed()) {
                return false;
            }
        }
        return !ar.Failed();
    };

    auto readNodeInputLinks = [&](MyArray<FxGraphInputLink>& outLinks) -> bool {
        const uint32_t nLinks = ar.ReadU32();
        if (ar.Failed() || nLinks > 4096u) {
            return false;
        }
        outLinks.resize(nLinks);
        for (uint32_t li = 0; li < nLinks; ++li) {
            FxGraphInputLink& lnk = outLinks[li];
            lnk.srcNodeIndex = ar.ReadU32();
            lnk.defaultVal = ar.ReadF32();
            lnk.linkFnType = ar.ReadI32();
            const uint32_t nParams = ar.ReadU32();
            if (ar.Failed() || nParams > 64u) {
                return false;
            }
            for (uint32_t pi = 0; pi < nParams; ++pi) {
                const float pv = ar.ReadF32();
                if (pi < 4u) {
                    lnk.params[pi] = pv;
                }
            }
            if (ar.Failed()) {
                return false;
            }
        }
        return !ar.Failed();
    };

    mGraphNodes.resize(numNodes);
    if (cfgVer >= 5) {
        for (uint32_t ni = 0; ni < numNodes; ++ni) {
            FxGraphNode& node = mGraphNodes[ni];
            node.nodeType = ar.ReadI32();
            node.nodeMin = ar.ReadF32();
            node.oneOverNodeMin = ar.ReadF32();
            node.nodeMax = ar.ReadF32();
            node.oneOverNodeMax = ar.ReadF32();
            node.inputOperation = ar.ReadI32();
            if (!readNodeInputLinks(node.inputLinks) || ar.Failed()) {
                LogPrint(LogLevel::Warning, "MetroFaceFX: corrupt face graph node links (" + sourceVfsPath + ").");
                this->Clear();
                return false;
            }
        }

        // nodeNames
        const uint32_t numNames = ar.ReadU32();
        if (ar.Failed() || numNames != numNodes) {
            LogPrint(LogLevel::Warning, "MetroFaceFX: face graph node name count mismatch (" + sourceVfsPath + ").");
            this->Clear();
            return false;
        }
        for (uint32_t ni = 0; ni < numNames; ++ni) {
            mGraphNodes[ni].name = ar.ReadFxName();
        }

        // nodeUserProperties
        const uint32_t numPropLists = ar.ReadU32();
        if (ar.Failed() || numPropLists > 65536u) {
            this->Clear();
            return false;
        }
        for (uint32_t ni = 0; ni < numPropLists; ++ni) {
            if (!readUserPropsArray()) {
                this->Clear();
                return false;
            }
        }

        // activeBits + pNodeDependencies
        if (!ar.SkipBitset()) {
            this->Clear();
            return false;
        }
        const uint32_t numDeps = ar.ReadU32();
        if (ar.Failed() || numDeps > 65536u) {
            this->Clear();
            return false;
        }
        for (uint32_t di = 0; di < numDeps; ++di) {
            if (!ar.SkipBitset()) {
                this->Clear();
                return false;
            }
        }

        // defaultValues
        const uint32_t numDefaults = ar.ReadU32();
        if (ar.Failed() || numDefaults > 65536u) {
            this->Clear();
            return false;
        }
        for (uint32_t ni = 0; ni < numDefaults; ++ni) {
            const float dv = ar.ReadF32();
            if (ni < numNodes) {
                mGraphNodes[ni].defaultValue = dv;
            }
        }

        // nodeHash (FxHashTable<FxString, u32>)
        if (!ar.ReadHashTable(
                [&]() { return ar.ReadFxString(); },
                [&]() { return ar.ReadU32(); },
                [&](CharString&&, uint32_t) {})) {
            this->Clear();
            return false;
        }

        (void)ar.ReadFxBool(); // containsCurrentTimeNodes
    } else {
        // Legacy FxCompiledFaceGraph ver <= 4 (FUN_18035a5a0)
        for (uint32_t ni = 0; ni < numNodes; ++ni) {
            FxGraphNode& node = mGraphNodes[ni];
            node.nodeType = ar.ReadI32();
            node.name = ar.ReadFxName();
            node.nodeMin = ar.ReadF32();
            node.oneOverNodeMin = ar.ReadF32();
            node.nodeMax = ar.ReadF32();
            node.oneOverNodeMax = ar.ReadF32();
            node.inputOperation = ar.ReadI32();
            if (!readNodeInputLinks(node.inputLinks) || !readUserPropsArray()) {
                this->Clear();
                return false;
            }
            if (cfgVer >= 1) {
                node.defaultValue = ar.ReadF32();
            }
            if (cfgVer >= 2) {
                const uint32_t numDeps = ar.ReadU32();
                if (ar.Failed() || numDeps > 65536u) {
                    this->Clear();
                    return false;
                }
                for (uint32_t di = 0; di < numDeps; ++di) {
                    if (!ar.SkipBitset()) {
                        this->Clear();
                        return false;
                    }
                }
            }
            if (cfgVer >= 3) {
                if (!ar.SkipBitset()) {
                    this->Clear();
                    return false;
                }
            }
            if (cfgVer >= 4) {
                (void)ar.ReadFxBool();
            }
            if (ar.Failed()) {
                this->Clear();
                return false;
            }
        }
        if (!ar.ReadHashTable(
                [&]() { return ar.ReadFxString(); },
                [&]() { return ar.ReadU32(); },
                [&](CharString&&, uint32_t) {})) {
            this->Clear();
            return false;
        }
    }

    if (ar.Failed()) {
        LogPrint(LogLevel::Warning, "MetroFaceFX: failed parsing compiled face graph (" + sourceVfsPath + ").");
        this->Clear();
        return false;
    }

    // Build fast node name -> index lookup for resolving curve targets during load
    std::unordered_map<CharString, int32_t> nodeNameExact;
    std::unordered_map<CharString, int32_t> nodeNameLower;
    nodeNameExact.reserve(numNodes * 2);
    nodeNameLower.reserve(numNodes * 2);
    for (uint32_t ni = 0; ni < numNodes; ++ni) {
        nodeNameExact[mGraphNodes[ni].name] = scast<int32_t>(ni);
        nodeNameLower[ToLowerAscii(mGraphNodes[ni].name)] = scast<int32_t>(ni);
    }

    auto resolveNodeIdx = [&](const CharString& curveName) -> int32_t {
        const auto it = nodeNameExact.find(curveName);
        if (it != nodeNameExact.end()) {
            return it->second;
        }
        const auto itL = nodeNameLower.find(ToLowerAscii(curveName));
        if (itL != nodeNameLower.end()) {
            return itL->second;
        }
        return -1;
    };

    // Pending unresolved events so we can resolve (groupName, animName) -> flatAnimIdx after loading all groups
    struct PendingEvent {
        uint32_t   eventIdx;
        CharString groupLower;
        CharString animLower;
    };
    MyArray<PendingEvent> pendingEvents;

    // 4. Anim groups & animations (FxAnimGroup::Serialize @ 180300dc0, FxAnim::Serialize @ 1803425a0)
    auto readAnim = [&](const CharString& groupPath) -> bool {
        const CharString animName = ar.ReadFxName();
        const uint16_t animVer = ar.GetClassVersion("FxAnim");
        if (ar.Failed()) {
            return false;
        }
        if (animVer < 4) {
            (void)ar.ReadI32();
        }

        const uint32_t firstCurve = scast<uint32_t>(mCurves.size());

        // Uncompressed FxAnimCurve array (180345fa0 / 180371cc0)
        const uint32_t numUncompCurves = ar.ReadU32();
        if (ar.Failed() || numUncompCurves > 8192u) {
            return false;
        }
        float computedMinT = kFltMaxVal;
        float computedMaxT = -kFltMaxVal;

        for (uint32_t ci = 0; ci < numUncompCurves; ++ci) {
            const CharString cname = ar.ReadFxName();
            const uint16_t cver = ar.GetClassVersion("FxAnimCurve");
            if (ar.Failed()) {
                return false;
            }
            if (cver != 3) {
                (void)ar.ReadI32(); // legacy curve userData/flags
            }
            if (cver == 0) {
                // Unsupported ancient v0 key struct
                return false;
            }
            const uint32_t nKeys = ar.ReadU32();
            if (ar.Failed() || nKeys > 1000000u || scast<uint64_t>(nKeys) * 16ull > stream.Remains()) {
                return false;
            }
            FxCurveDesc desc;
            desc.targetNodeIdx = resolveNodeIdx(cname);
            desc.isCompressed = false;
            desc.dataOffset = scast<uint32_t>(mUncompressedKeys.size());
            desc.dataCount = nKeys;
            mUncompressedKeys.resize(mUncompressedKeys.size() + nKeys);
            for (uint32_t ki = 0; ki < nKeys; ++ki) {
                FxAnimKey& k = mUncompressedKeys[desc.dataOffset + ki];
                k.time = ar.ReadF32();
                k.value = ar.ReadF32();
                k.slopeIn = ar.ReadF32();
                k.slopeOut = ar.ReadF32();
                if (k.time < computedMinT) computedMinT = k.time;
                if (k.time > computedMaxT) computedMaxT = k.time;
            }
            if (ar.Failed()) {
                return false;
            }
            mCurves.push_back(desc);
        }

        // Compressed FxCompressedAnimCurve array (180346120 / 1803745c0), present for animVer >= 10
        if (animVer >= 10) {
            const uint32_t numCompCurves = ar.ReadU32();
            if (ar.Failed() || numCompCurves > 8192u) {
                return false;
            }
            for (uint32_t ci = 0; ci < numCompCurves; ++ci) {
                const CharString cname = ar.ReadFxName();
                (void)ar.GetClassVersion("FxCompressedAnimCurve");
                const float minVal = ar.ReadF32();
                const float maxVal = ar.ReadF32();
                const int32_t startFrame = ar.ReadI32();
                const uint32_t byteCount = ar.ReadU32();
                if (ar.Failed() || byteCount > stream.Remains()) {
                    return false;
                }
                FxCurveDesc desc;
                desc.targetNodeIdx = resolveNodeIdx(cname);
                desc.isCompressed = true;
                desc.dataOffset = scast<uint32_t>(mCompressedData.size());
                desc.dataCount = byteCount;
                desc.minVal = minVal;
                desc.maxVal = maxVal;
                desc.startFrame = startFrame;

                if (byteCount > 0) {
                    mCompressedData.resize(mCompressedData.size() + byteCount);
                    if (!ar.ReadBytes(mCompressedData.data() + desc.dataOffset, byteCount)) {
                        return false;
                    }
                }
                mCurves.push_back(desc);
            }
        }

        // Audio metadata
        if (animVer != 0) {
            (void)ar.ReadFxString(); // audioAssetPath
            (void)ar.ReadFxString(); // audioAssetName
        }
        if (animVer > 2) {
            (void)ar.ReadU32(); // audioAssetIndex / CRC
        }

        // FxEventList eventTake (18033e980)
        const uint32_t firstEvent = scast<uint32_t>(mEvents.size());
        if (animVer > 6) {
            const uint16_t evListVer = ar.GetClassVersion("FxEventList");
            const uint32_t numEvents = ar.ReadU32();
            if (ar.Failed() || numEvents > 8192u) {
                return false;
            }
            for (uint32_t ei = 0; ei < numEvents; ++ei) {
                const uint16_t evVer = ar.GetClassVersion("FxEvent");
                const CharString evAnimName = ar.ReadFxName();
                const CharString evGroupName = ar.ReadFxName();
                const float evStart = ar.ReadF32();
                const float evMag = ar.ReadF32();
                const float evDur = ar.ReadF32();
                const float evBlendIn = ar.ReadF32();
                const float evBlendOut = ar.ReadF32();
                if (evVer > 1) {
                    (void)ar.ReadFxBool(); // shouldPersist
                }
                (void)ar.ReadFxName(); // customPayload
                (void)ar.ReadU32();    // eventId
                (void)ar.ReadU32();    // parentId
                (void)ar.ReadU32();    // templateRevId
                if (evVer != 0) {
                    (void)ar.ReadU32(); // weight
                }
                if (ar.Failed()) {
                    return false;
                }

                FxEventDesc evDesc;
                evDesc.targetAnimIdx = -1;
                evDesc.startTime = evStart;
                evDesc.magnitudeScale = evMag;
                evDesc.durationScale = evDur;
                evDesc.blendIn = evBlendIn;
                evDesc.blendOut = evBlendOut;

                const uint32_t evIdx = scast<uint32_t>(mEvents.size());
                mEvents.push_back(evDesc);
                pendingEvents.push_back({ evIdx, ToLowerAscii(evGroupName), ToLowerAscii(evAnimName) });
            }

            if (evListVer != 0) {
                // FxList<FxTickControlInfo> (180341540)
                const uint32_t numTicks = ar.ReadU32();
                if (ar.Failed() || numTicks > 16384u) {
                    return false;
                }
                for (uint32_t ti = 0; ti < numTicks; ++ti) {
                    (void)ar.GetClassVersion("FxTickControlInfo");
                    (void)ar.ReadU32();
                    (void)ar.ReadF32();
                    (void)ar.ReadFxBool();
                }
                // FxArray<FxName>
                const uint32_t numEvNames = ar.ReadU32();
                if (ar.Failed() || numEvNames > 16384u) {
                    return false;
                }
                for (uint32_t ni = 0; ni < numEvNames; ++ni) {
                    (void)ar.ReadFxName();
                }
            }

            // FxEventTemplate (1803873d0)
            (void)ar.GetClassVersion("FxEventTemplate");
            const uint32_t numChildGroups = ar.ReadU32();
            if (ar.Failed() || numChildGroups > 4096u) {
                return false;
            }
            for (uint32_t gi = 0; gi < numChildGroups; ++gi) {
                const uint32_t numChildEvents = ar.ReadU32();
                if (ar.Failed() || numChildEvents > 4096u) {
                    return false;
                }
                if (numChildEvents > 0) {
                    // Unpublished authoring templates aren't expected in .facefx_ingame; bail safely
                    return false;
                }
                const uint32_t numWeights = ar.ReadU32();
                if (ar.Failed() || numWeights > 4096u) {
                    return false;
                }
                if (!ar.SkipBytes(scast<size_t>(numWeights) * 4u)) {
                    return false;
                }
            }
            (void)ar.ReadU32();
            (void)ar.ReadU32();
        }

        // FxPhonWordList + FxAnimEditorOnlyData* (present for animVer > 8)
        if (animVer > 8) {
            const uint16_t pwVer = ar.GetClassVersion("FxPhonWordList");
            const uint32_t numPhons = ar.ReadU32();
            if (ar.Failed() || numPhons > 65536u) {
                return false;
            }
            for (uint32_t pi = 0; pi < numPhons; ++pi) {
                (void)ar.ReadU32(); // phoneme enum
                (void)ar.ReadF32(); // start
                (void)ar.ReadF32(); // end
                if (pwVer >= 2) {
                    (void)ar.ReadF32(); // confidence
                }
            }
            const uint32_t numWords = ar.ReadU32();
            if (ar.Failed() || numWords > 65536u) {
                return false;
            }
            for (uint32_t wi = 0; wi < numWords; ++wi) {
                if (pwVer > 1) {
                    // UTF-16 wstring + start + end
                    const uint32_t wlen = ar.ReadU32();
                    if (ar.Failed() || scast<uint64_t>(wlen) * 2ull > stream.Remains()) {
                        return false;
                    }
                    if (!ar.SkipBytes(scast<size_t>(wlen) * 2u)) {
                        return false;
                    }
                    (void)ar.ReadU32();
                    (void)ar.ReadU32();
                } else {
                    (void)ar.ReadFxString();
                    (void)ar.ReadU32();
                    (void)ar.ReadU32();
                }
            }
            if (pwVer != 0) {
                (void)ar.ReadF32(); // minPhonemeDuration
            }

            // FxAnimEditorOnlyData* (FUN_180344ec0): always null (0xFFFFFFFF) in published _ingame files
            const uint32_t editorObjId = ar.ReadU32();
            if (ar.Failed() || editorObjId != 0xFFFFFFFFu) {
                return false;
            }
        }

        float startTime = 0.0f;
        float endTime = 0.0f;
        float frameRate = 24.0f;
        if (animVer >= 10) {
            startTime = ar.ReadF32();
            endTime = ar.ReadF32();
            (void)ar.ReadF32(); // curvesStartTime
            (void)ar.ReadF32(); // curvesEndTime
            frameRate = ar.ReadF32();
            if (frameRate <= 1e-4f || !std::isfinite(frameRate)) {
                frameRate = 60.0f;
            }
        } else {
            if (computedMinT <= computedMaxT) {
                startTime = computedMinT;
                endTime = computedMaxT;
            }
            frameRate = 24.0f;
        }

        if (ar.Failed()) {
            return false;
        }

        FaceFXAnimInfo info;
        info.groupName = groupPath;
        info.animName = animName;
        info.startTime = startTime;
        info.endTime = endTime;
        info.numCurves = mCurves.size() - firstCurve;

        FxAnimData adata;
        adata.firstCurve = firstCurve;
        adata.numCurves = scast<uint32_t>(mCurves.size() - firstCurve);
        adata.firstEvent = firstEvent;
        adata.numEvents = scast<uint32_t>(mEvents.size() - firstEvent);
        adata.frameRate = frameRate;

        mAnimInfos.push_back(std::move(info));
        mAnimData.push_back(adata);
        return true;
    };

    std::function<bool(const CharString&, int)> readAnimGroup;
    readAnimGroup = [&](const CharString& parentPrefix, int depth) -> bool {
        if (ar.Failed() || depth > 32) {
            return false;
        }
        const CharString gname = ar.ReadFxName();
        const uint16_t grpVer = ar.GetClassVersion("FxAnimGroup");
        if (ar.Failed()) {
            return false;
        }
        const CharString fullGroup = parentPrefix.empty() ? gname : (parentPrefix + "\\" + gname);

        if (grpVer == 0) {
            const uint32_t nAnims = ar.ReadU32();
            if (ar.Failed() || nAnims > 100000u) {
                return false;
            }
            for (uint32_t i = 0; i < nAnims; ++i) {
                if (!readAnim(fullGroup)) {
                    return false;
                }
            }
            return true;
        }

        // Anims AVL tree (FxName -> FxAnim*)
        const bool animsOk = ar.ReadAvlTree(
            [&]() { return ar.ReadFxName(); },
            [&]() -> bool {
                const uint32_t objId = ar.ReadU32();
                if (ar.Failed()) {
                    return false;
                }
                if (objId == 0xFFFFFFFFu || ar.IsPointerSeen(objId)) {
                    return true;
                }
                ar.MarkPointerSeen(objId);
                const CharString clsName = ar.ReadFxName();
                (void)ar.ReadU32(); // class size
                if (ar.Failed() || clsName != "FxAnim") {
                    ar.SetFailed();
                    return false;
                }
                if (!readAnim(fullGroup)) {
                    ar.SetFailed();
                    return false;
                }
                return true;
            },
            [&](CharString&&, bool ok) {
                if (!ok) {
                    ar.SetFailed();
                }
            }
        );
        if (!animsOk || ar.Failed()) {
            return false;
        }

        // Subgroups AVL tree (FxName -> FxAnimGroup*)
        const bool subOk = ar.ReadAvlTree(
            [&]() { return ar.ReadFxName(); },
            [&]() -> bool {
                const uint32_t objId = ar.ReadU32();
                if (ar.Failed()) {
                    return false;
                }
                if (objId == 0xFFFFFFFFu || ar.IsPointerSeen(objId)) {
                    return true;
                }
                ar.MarkPointerSeen(objId);
                const CharString clsName = ar.ReadFxName();
                (void)ar.ReadU32();
                if (ar.Failed() || clsName != "FxAnimGroup") {
                    ar.SetFailed();
                    return false;
                }
                if (!readAnimGroup(fullGroup, depth + 1)) {
                    ar.SetFailed();
                    return false;
                }
                return true;
            },
            [&](CharString&&, bool ok) {
                if (!ok) {
                    ar.SetFailed();
                }
            }
        );
        return subOk && !ar.Failed();
    };

    // Default FxAnimGroup
    if (!readAnimGroup("", 0)) {
        LogPrint(LogLevel::Warning, "MetroFaceFX: failed reading default FxAnimGroup (" + sourceVfsPath + ").");
        this->Clear();
        return false;
    }

    // Additional FxAnimGroups array (180313270)
    const uint32_t numAdditionalGroups = ar.ReadU32();
    if (ar.Failed() || numAdditionalGroups > 65536u) {
        LogPrint(LogLevel::Warning, "MetroFaceFX: invalid anim group count (" + sourceVfsPath + ").");
        this->Clear();
        return false;
    }
    for (uint32_t gi = 0; gi < numAdditionalGroups; ++gi) {
        if (!readAnimGroup("", 0)) {
            LogPrint(LogLevel::Warning, "MetroFaceFX: failed reading FxAnimGroup #" + std::to_string(gi) + " (" + sourceVfsPath + ").");
            this->Clear();
            return false;
        }
    }

    // 5. FxPhonemeMap (1803643a0)
    const uint16_t pmVer = ar.GetClassVersion("FxPhonemeMap");
    const uint32_t numMapEntries = ar.ReadU32();
    if (ar.Failed() || numMapEntries > 65536u) {
        this->Clear();
        return false;
    }
    for (uint32_t mi = 0; mi < numMapEntries; ++mi) {
        (void)ar.ReadU32();    // phoneme
        (void)ar.ReadFxName(); // targetName
        (void)ar.ReadF32();    // amount
    }
    const uint32_t numTargets = ar.ReadU32();
    if (ar.Failed() || numTargets > 65536u) {
        this->Clear();
        return false;
    }
    for (uint32_t ti = 0; ti < numTargets; ++ti) {
        (void)ar.ReadFxName();
        if (pmVer >= 2) {
            (void)ar.ReadU32(); // targetType
        }
    }

    // 6. Trailing actor byte array (present for actorVer > 3)
    if (actorVer > 3) {
        const uint32_t extraBytes = ar.ReadU32();
        if (ar.Failed() || extraBytes > stream.Remains()) {
            this->Clear();
            return false;
        }
        if (!ar.SkipBytes(extraBytes)) {
            this->Clear();
            return false;
        }
    }

    if (ar.Failed()) {
        LogPrint(LogLevel::Warning, "MetroFaceFX: archive parse failed near EOF (" + sourceVfsPath + ").");
        this->Clear();
        return false;
    }

    // Resolve eventTake (groupName, animName) references to flatAnimIdx once at load time
    if (!pendingEvents.empty() && !mAnimInfos.empty()) {
        std::unordered_map<CharString, int32_t> groupAnimMap;
        groupAnimMap.reserve(mAnimInfos.size() * 2);
        for (size_t i = 0; i < mAnimInfos.size(); ++i) {
            CharString key = ToLowerAscii(mAnimInfos[i].groupName);
            key.push_back('\x1F');
            key += ToLowerAscii(mAnimInfos[i].animName);
            groupAnimMap[key] = scast<int32_t>(i);
        }
        for (const PendingEvent& pe : pendingEvents) {
            CharString key = pe.groupLower;
            key.push_back('\x1F');
            key += pe.animLower;
            const auto it = groupAnimMap.find(key);
            if (it != groupAnimMap.end()) {
                mEvents[pe.eventIdx].targetAnimIdx = it->second;
            }
        }
    }

    mSourcePath = sourceVfsPath;
    mLoaded = true;
    return true;
}

StringArray MetroFaceFX::DiscoverAvailableLanguages(const MetroSkeleton* skeleton) {
    StringArray languages;
    if (!skeleton) {
        return languages;
    }

    const CharString relFile = BuildFaceFXRelFilePath(skeleton->GetFaceFX());
    if (relFile.empty()) {
        return languages;
    }

    const MetroFileSystem& mfs = MetroFileSystem::Get();
    if (mfs.Empty()) {
        return languages;
    }

    const MyHandle contentRoot = GetVfsContentRoot(mfs);
    if (contentRoot == kInvalidHandle) {
        return languages;
    }

    bool hasFallbackNoLang = false;
    for (MyHandle child = mfs.GetFirstChild(contentRoot); child != kInvalidHandle; child = mfs.GetNextChild(child)) {
        if (!mfs.IsFolder(child)) {
            continue;
        }
        const CharString& folderName = mfs.GetName(child);
        if (StartsWithIgnoreCaseAscii(folderName, "facefx.") && folderName.size() > 7) {
            if (FindRelativeFileCaseInsensitive(mfs, child, relFile) != kInvalidHandle) {
                CharString lang = ToLowerAscii(folderName.substr(7));
                if (std::find(languages.begin(), languages.end(), lang) == languages.end()) {
                    languages.push_back(std::move(lang));
                }
            }
        } else if (EqualsIgnoreCaseAscii(folderName, "facefx")) {
            if (FindRelativeFileCaseInsensitive(mfs, child, relFile) != kInvalidHandle) {
                hasFallbackNoLang = true;
            }
        }
    }

    std::sort(languages.begin(), languages.end(), [](const CharString& a, const CharString& b) {
        const int ra = LanguagePriorityRank(a);
        const int rb = LanguagePriorityRank(b);
        if (ra != rb) {
            return ra < rb;
        }
        return a < b;
    });

    if (languages.empty() && hasFallbackNoLang) {
        languages.push_back("default");
    }

    return languages;
}

MyHandle MetroFaceFX::ResolveActorHandleForSkeleton(const MetroSkeleton* skeleton, const CharString& preferredLang, CharString* outVfsPath) {
    if (outVfsPath) {
        outVfsPath->clear();
    }
    if (!skeleton) {
        return kInvalidHandle;
    }

    const CharString relFile = BuildFaceFXRelFilePath(skeleton->GetFaceFX());
    if (relFile.empty()) {
        return kInvalidHandle;
    }

    const MetroFileSystem& mfs = MetroFileSystem::Get();
    if (mfs.Empty()) {
        return kInvalidHandle;
    }

    const MyHandle contentRoot = GetVfsContentRoot(mfs);
    if (contentRoot == kInvalidHandle) {
        return kInvalidHandle;
    }

    StringArray candidateFolders;
    auto pushUniqueFolder = [&](const CharString& folderName) {
        for (const CharString& existing : candidateFolders) {
            if (EqualsIgnoreCaseAscii(existing, folderName)) {
                return;
            }
        }
        candidateFolders.push_back(folderName);
    };

    const CharString prefLower = ToLowerAscii(preferredLang);
    if (!prefLower.empty() && prefLower != "default") {
        pushUniqueFolder("facefx." + prefLower);
    }

    const StringArray discovered = DiscoverAvailableLanguages(skeleton);
    for (const CharString& lang : discovered) {
        if (lang == "default") {
            pushUniqueFolder("facefx");
        } else {
            pushUniqueFolder("facefx." + lang);
        }
    }

    static const char* const kKnownLangs[] = { "us", "en", "ru", "uk", "de", "fr", "es", "it", "pl", "cz" };
    for (const char* lang : kKnownLangs) {
        pushUniqueFolder(CharString("facefx.") + lang);
    }
    pushUniqueFolder("facefx");

    for (const CharString& folderName : candidateFolders) {
        const MyHandle fxFolder = FindChildCaseInsensitive(mfs, contentRoot, folderName);
        if (fxFolder == kInvalidHandle) {
            continue;
        }
        const MyHandle fileHandle = FindRelativeFileCaseInsensitive(mfs, fxFolder, relFile);
        if (fileHandle != kInvalidHandle) {
            if (outVfsPath) {
                *outVfsPath = mfs.GetFullPath(fileHandle);
            }
            return fileHandle;
        }
    }
    return kInvalidHandle;
}

bool MetroFaceFX::FindAndLoadForSkeleton(const MetroSkeleton* skeleton, MetroFaceFX& outFaceFX, const CharString& preferredLang) {
    outFaceFX.Clear();
    CharString vfsPath;
    const MyHandle fileHandle = ResolveActorHandleForSkeleton(skeleton, preferredLang, &vfsPath);
    if (fileHandle == kInvalidHandle) {
        return false;
    }

    MemStream stream = MetroFileSystem::Get().OpenFileStream(fileHandle);
    if (!stream) {
        return false;
    }
    if (outFaceFX.LoadFromData(stream, vfsPath)) {
        outFaceFX.BindToSkeleton(skeleton);
        return true;
    }
    return false;
}

bool MetroFaceFX::IsLoaded() const {
    return mLoaded;
}

const CharString& MetroFaceFX::GetSourcePath() const {
    return mSourcePath;
}

const CharString& MetroFaceFX::GetActorName() const {
    return mActorName;
}

size_t MetroFaceFX::GetNumMasterBones() const {
    return mMasterBones.size();
}

const CharString& MetroFaceFX::GetMasterBoneName(size_t idx) const {
    return (idx < mMasterBones.size()) ? mMasterBones[idx].name : kEmptyString;
}

size_t MetroFaceFX::BindToSkeleton(const MetroSkeleton* skeleton) {
    mMatchedBoneCount = 0;
    for (FxMasterBone& bone : mMasterBones) {
        bone.skeletonBoneIdx = kInvalidValue;
        if (!skeleton) {
            continue;
        }
        // Try exact / case-insensitive match first, then 4A space->underscore normalized match
        size_t skelIdx = skeleton->FindBone(bone.name);
        if (skelIdx == kInvalidValue) {
            skelIdx = skeleton->FindBone(NormalizeBoneNameForSkeleton(bone.name));
        }
        if (skelIdx != kInvalidValue) {
            bone.skeletonBoneIdx = skelIdx;
            ++mMatchedBoneCount;
        }
    }
    return mMatchedBoneCount;
}

size_t MetroFaceFX::GetMatchedBoneCount() const {
    return mMatchedBoneCount;
}

size_t MetroFaceFX::GetNumAnims() const {
    return mAnimInfos.size();
}

const FaceFXAnimInfo& MetroFaceFX::GetAnimInfo(size_t flatAnimIdx) const {
    return (flatAnimIdx < mAnimInfos.size()) ? mAnimInfos[flatAnimIdx] : kEmptyAnimInfo;
}

int MetroFaceFX::FindAnim(const CharString& groupOrName) const {
    if (!mLoaded || groupOrName.empty()) {
        return -1;
    }

    const CharString query = ToLowerAscii(NormalizeSlashPath(groupOrName));
    const bool hasSlash = (query.find('\\') != CharString::npos);

    // Pass 1: exact "group\anim" match (or exact anim name match when no slash)
    int nameOnlyFallback = -1;
    int suffixFallback = -1;

    for (size_t i = 0; i < mAnimInfos.size(); ++i) {
        const FaceFXAnimInfo& info = mAnimInfos[i];
        const CharString animLower = ToLowerAscii(info.animName);

        if (hasSlash) {
            const CharString fullLower = ToLowerAscii(NormalizeSlashPath(info.groupName)) + "\\" + animLower;
            if (fullLower == query) {
                return scast<int>(i);
            }
            if (suffixFallback < 0 && fullLower.size() > query.size()) {
                const size_t pos = fullLower.size() - query.size();
                if (fullLower[pos - 1] == '\\' && fullLower.compare(pos, query.size(), query) == 0) {
                    suffixFallback = scast<int>(i);
                }
            }
        } else {
            if (animLower == query) {
                // Prefer "emotion" group over nested event-wrapper groups when ambiguous (e.g. "smile")
                if (EqualsIgnoreCaseAscii(info.groupName, "emotion")) {
                    return scast<int>(i);
                }
                if (nameOnlyFallback < 0) {
                    nameOnlyFallback = scast<int>(i);
                }
            }
        }
    }

    if (hasSlash) {
        return suffixFallback;
    }
    return nameOnlyFallback;
}

float MetroFaceFX::EvalCurve(const FxCurveDesc& curve, float timeSec, float frameRate) const {
    if (!curve.isCompressed) {
        if (curve.dataCount == 0 || curve.dataOffset + curve.dataCount > mUncompressedKeys.size()) {
            return 0.0f;
        }
        const FxAnimKey* keys = mUncompressedKeys.data() + curve.dataOffset;
        const uint32_t n = curve.dataCount;
        if (n == 1 || timeSec <= keys[0].time) {
            return keys[0].value;
        }
        if (timeSec >= keys[n - 1].time) {
            return keys[n - 1].value;
        }
        uint32_t lo = 0;
        uint32_t hi = n - 1;
        while (lo + 1 < hi) {
            const uint32_t mid = lo + ((hi - lo) >> 1);
            if (keys[mid].time <= timeSec) {
                lo = mid;
            } else {
                hi = mid;
            }
        }
        return EvalCubicHermite(
            keys[lo].time, keys[lo].value, keys[lo].slopeOut,
            keys[hi].time, keys[hi].value, keys[hi].slopeIn,
            timeSec
        );
    }

    // Compressed OC3 FxCompressedAnimCurve single-pass segment scanner (FUN_1803736d0 / FUN_180373fc0)
    if (curve.dataCount == 0 || curve.dataOffset + curve.dataCount > mCompressedData.size()) {
        return 0.0f;
    }
    const uint8_t* const base = mCompressedData.data() + curve.dataOffset;
    const size_t totalBytes = curve.dataCount;
    const float invFps = 1.0f / ((frameRate > 1e-4f) ? frameRate : 60.0f);
    const float valRange = curve.maxVal - curve.minVal;

    static constexpr size_t kSlopeBytes[4] = { 0, 1, 2, 4 };

    size_t pos = 0;
    int32_t curFrame = curve.startFrame;

    bool hasPrev = false;
    float prevTime = 0.0f;
    float prevVal = 0.0f;
    float prevSlopeOut = 0.0f;

    while (pos < totalBytes) {
        const uint8_t ctrl = base[pos];
        if (ctrl == 0xFFu) {
            break;
        }
        if (pos + 2 > totalBytes) {
            break;
        }

        const uint32_t inBits = (ctrl >> 2) & 3u;
        const uint32_t outBits = (ctrl >> 4) & 3u;
        const size_t keyBytes = 2u + scast<size_t>(ctrl & 1u) + kSlopeBytes[inBits] + kSlopeBytes[outBits];
        if (pos + keyBytes > totalBytes) {
            break;
        }

        curFrame += scast<int32_t>(base[pos + 1]);
        const float keyTime = scast<float>(curFrame) * invFps;

        size_t q = pos + 2u;
        float keyVal = 0.0f;
        if ((ctrl & 1u) != 0) {
            keyVal = scast<float>(base[q]) * kInv255 * valRange + curve.minVal;
            ++q;
        }

        size_t advIn = 0;
        const float slopeIn = DecodeCompressedSlope(base + q, inBits, totalBytes - q, advIn);
        q += advIn;

        size_t advOut = 0;
        float slopeOut = DecodeCompressedSlope(base + q, outBits, totalBytes - q, advOut);
        if ((ctrl & 2u) != 0) {
            slopeOut = slopeIn;
        }

        if (!hasPrev) {
            if (timeSec <= keyTime) {
                return keyVal;
            }
            hasPrev = true;
            prevTime = keyTime;
            prevVal = keyVal;
            prevSlopeOut = slopeOut;
        } else {
            if (timeSec <= keyTime) {
                return EvalCubicHermite(prevTime, prevVal, prevSlopeOut, keyTime, keyVal, slopeIn, timeSec);
            }
            prevTime = keyTime;
            prevVal = keyVal;
            prevSlopeOut = slopeOut;
        }

        pos += keyBytes;
    }

    return hasPrev ? prevVal : 0.0f;
}

void MetroFaceFX::AccumulateAnimCurves(size_t flatAnimIdx, float timeSec, float weight, int depth, MyArray<float>& nodeChannels) const {
    if (flatAnimIdx >= mAnimData.size() || std::fabs(weight) <= 1e-7f) {
        return;
    }

    const FxAnimData& ad = mAnimData[flatAnimIdx];
    const size_t numNodes = nodeChannels.size();

    for (uint32_t i = 0; i < ad.numCurves; ++i) {
        const FxCurveDesc& c = mCurves[ad.firstCurve + i];
        if (c.targetNodeIdx >= 0 && scast<size_t>(c.targetNodeIdx) < numNodes) {
            const float v = this->EvalCurve(c, timeSec, ad.frameRate);
            if (std::isfinite(v)) {
                nodeChannels[scast<size_t>(c.targetNodeIdx)] += weight * v;
            }
        }
    }

    // Evaluate child eventTake sub-events (up to depth 2 to avoid cyclic graphs)
    if (depth < 2 && ad.numEvents > 0) {
        for (uint32_t ei = 0; ei < ad.numEvents; ++ei) {
            const FxEventDesc& ev = mEvents[ad.firstEvent + ei];
            if (ev.targetAnimIdx < 0 || scast<size_t>(ev.targetAnimIdx) >= mAnimInfos.size()) {
                continue;
            }
            if (scast<size_t>(ev.targetAnimIdx) == flatAnimIdx) {
                continue;
            }
            const float durScale = (std::fabs(ev.durationScale) > 1e-6f) ? ev.durationScale : 1.0f;
            const float localT = (timeSec - ev.startTime) / durScale;
            const FaceFXAnimInfo& subInfo = mAnimInfos[scast<size_t>(ev.targetAnimIdx)];
            if (localT < subInfo.startTime || localT > subInfo.endTime) {
                continue;
            }
            float w = weight * ev.magnitudeScale;
            if (ev.blendIn > 1e-6f && (localT - subInfo.startTime) < ev.blendIn) {
                w *= Clamp((localT - subInfo.startTime) / ev.blendIn, 0.0f, 1.0f);
            }
            if (ev.blendOut > 1e-6f && (subInfo.endTime - localT) < ev.blendOut) {
                w *= Clamp((subInfo.endTime - localT) / ev.blendOut, 0.0f, 1.0f);
            }
            if (std::fabs(w) > 1e-6f) {
                this->AccumulateAnimCurves(scast<size_t>(ev.targetAnimIdx), localT, w, depth + 1, nodeChannels);
            }
        }
    }
}

bool MetroFaceFX::EvaluateAnim(size_t flatAnimIdx, float timeSec, MyArray<FaceFXBoneDelta>& outDeltas) const {
    outDeltas.clear();
    if (!mLoaded || flatAnimIdx >= mAnimData.size() || mMasterBones.empty()) {
        return false;
    }

    if (!std::isfinite(timeSec)) {
        timeSec = 0.0f;
    }

    const size_t numNodes = mGraphNodes.size();
    MyArray<float> nodeChannels(numNodes, 0.0f);
    this->AccumulateAnimCurves(flatAnimIdx, timeSec, 1.0f, 0, nodeChannels);

    // 1. Evaluate FxCompiledFaceGraph topologically (FUN_180356450)
    static constexpr float kOpInit[4] = { 0.0f, 1.0f, -kFltMaxVal, kFltMaxVal };

    MyArray<float> finalValues(numNodes, 0.0f);
    for (size_t ni = 0; ni < numNodes; ++ni) {
        finalValues[ni] = mGraphNodes[ni].defaultValue;
    }

    for (size_t ni = 0; ni < numNodes; ++ni) {
        const FxGraphNode& node = mGraphNodes[ni];
        if (node.nodeType == 2) { // NT_CurrentTime
            finalValues[ni] = timeSec;
            continue;
        }

        const int32_t op = node.inputOperation;
        float acc = (op >= 0 && op < 4) ? kOpInit[op] : 0.0f;
        bool hasNonCorrective = false;
        float correctiveSum = 0.0f;

        for (const FxGraphInputLink& lnk : node.inputLinks) {
            if (lnk.srcNodeIndex >= numNodes) {
                continue;
            }
            const float x = finalValues[lnk.srcNodeIndex];

            if (lnk.linkFnType == 9) { // LFT_Corrective
                const FxGraphNode& srcNode = mGraphNodes[lnk.srcNodeIndex];
                const float posTerm = x * srcNode.oneOverNodeMax;
                const float negTerm = -(x * srcNode.oneOverNodeMin);
                const float cTerm = (std::max)(0.0f, (std::max)(posTerm, negTerm)) * lnk.params[0];
                correctiveSum = (std::min)(1.0f, correctiveSum + cTerm);
                continue;
            }

            hasNonCorrective = true;
            float y = 0.0f;
            switch (lnk.linkFnType) {
                case 0: // Null
                    y = 0.0f;
                    break;
                case 1: // Linear
                    y = x * lnk.params[0] + lnk.params[1];
                    break;
                case 2: // Quadratic (signed)
                    y = ((x >= 0.0f) ? 1.0f : -1.0f) * x * x * lnk.params[0];
                    break;
                case 3: // Cubic
                    y = x * x * x * lnk.params[0];
                    break;
                case 4: // Sqrt (signed)
                    y = (x == 0.0f) ? 0.0f : (((x >= 0.0f) ? 1.0f : -1.0f) * std::sqrtf(std::fabs(x)) * lnk.params[0]);
                    break;
                case 5: // Negate
                    y = -x;
                    break;
                case 6: // Inverse
                    y = (std::fabs(x) > 1e-7f) ? (1.0f / x) : 0.0f;
                    break;
                case 7: // OneClamp
                    y = (x > 1.0f) ? (1.0f / x) : 1.0f;
                    break;
                case 8: // Constant
                    y = lnk.params[0];
                    break;
                case 10: { // ClampedLinear
                    if ((lnk.params[3] > 0.0f && x <= lnk.params[1]) ||
                        (lnk.params[3] <= 0.0f && x >= lnk.params[1])) {
                        y = lnk.params[2];
                    } else {
                        y = (lnk.params[2] - lnk.params[0] * lnk.params[1]) + lnk.params[0] * x;
                    }
                } break;
                case 11: // TrueQuadratic
                    y = x * x * lnk.params[0];
                    break;
                default:
                    y = x;
                    break;
            }

            switch (op) {
                case 0: acc += y; break;
                case 1: acc *= y; break;
                case 2: if (y > acc) acc = y; break;
                case 3: if (y < acc) acc = y; break;
                default: acc += y; break;
            }
        }

        if (!hasNonCorrective) {
            acc = 0.0f;
        }

        float v = (acc + nodeChannels[ni]) * (1.0f - correctiveSum);
        if (!std::isfinite(v)) {
            v = 0.0f;
        }
        v = Clamp(v, node.nodeMin, node.nodeMax);
        finalValues[ni] = v;
    }

    // 2. Blend FxMasterBoneList (FUN_1803309e0) and convert FaceFX -> 4A -> MetroEx swizzle space
    outDeltas.reserve(mMasterBones.size());
    for (const FxMasterBone& bone : mMasterBones) {
        vec3 pos = bone.refTransform.pos;
        quat rot = bone.refTransform.rot;
        vec3 scale = bone.refTransform.scale;

        for (const FxBonePoseLink& lnk : bone.links) {
            if (lnk.nodeIndex >= numNodes) {
                continue;
            }
            const float w = finalValues[lnk.nodeIndex];
            if (std::fabs(w) <= 1e-7f) {
                continue;
            }
            pos += lnk.deltaTransform.pos * w;
            const quat dq(
                1.0f + w * lnk.deltaTransform.rot.w,
                w * lnk.deltaTransform.rot.x,
                w * lnk.deltaTransform.rot.y,
                w * lnk.deltaTransform.rot.z
            );
            rot = HamiltonMul(rot, dq);
            scale += lnk.deltaTransform.scale * w;
        }

        rot = SafeNormalizeQuat(rot);

        float boneWeight = bone.refWeight;
        if (bone.weightNodeIndex < numNodes) {
            boneWeight = finalValues[bone.weightNodeIndex];
        }
        boneWeight = Clamp(boneWeight, 0.0f, 1.0f);

        // Exact 4A FaceFX-to-4A conversion (uSkeleton_m.dll FUN_1802cb8b0):
        //   pos4A = (fx.x, fx.z, fx.y)
        //   rot4A = (w: fx.w, x: -fx.x, y: -fx.z, z: -fx.y)
        const vec3 refPos4A(bone.refTransform.pos.x, bone.refTransform.pos.z, bone.refTransform.pos.y);
        const vec3 curPos4A(pos.x, pos.z, pos.y);
        const vec3 refScale4A(bone.refTransform.scale.x, bone.refTransform.scale.z, bone.refTransform.scale.y);
        const vec3 curScale4A(scale.x, scale.z, scale.y);

        const quat refRot4A(bone.refTransform.rot.w, -bone.refTransform.rot.x, -bone.refTransform.rot.z, -bone.refTransform.rot.y);
        const quat curRot4A(rot.w, -rot.x, -rot.z, -rot.y);

        // Exact 4A delta (fx_control::do_update @ 1802c6560):
        //   deltaPos4A = curPos4A - refPos4A
        //   deltaRot4A = Normalize(curRot4A * Conjugate(refRot4A))
        const quat refRot4AConj(refRot4A.w, -refRot4A.x, -refRot4A.y, -refRot4A.z);
        const vec3 deltaPos4A = (curPos4A - refPos4A) * boneWeight;
        const vec3 deltaScale4A = (curScale4A - refScale4A) * boneWeight;
        const quat deltaRot4A = ScaleDeltaQuat(HamiltonMul(curRot4A, refRot4AConj), boneWeight);

        // Convert 4A -> MetroEx swizzled coordinate space (MetroSwizzle swaps x <-> z)
        FaceFXBoneDelta out;
        out.skeletonBoneIdx = bone.skeletonBoneIdx;
        out.deltaPos = MetroSwizzle(deltaPos4A);
        out.deltaRot = SafeNormalizeQuat(MetroSwizzle(deltaRot4A));
        out.deltaScale = MetroSwizzle(deltaScale4A);
        outDeltas.push_back(out);
    }

    return true;
}

namespace {

struct FaceFxLangAudioIndex {
    MyHandle rootHandle = kInvalidHandle;
    size_t vfxCount = 0;
    std::unordered_map<CharString, MyArray<MyHandle>> stemToHandles;
};

static std::mutex gFaceFxAudioIndexMutex;
static std::unordered_map<CharString, FaceFxLangAudioIndex> gFaceFxAudioIndexByLang;

static CharString StripAudioExtensionLower(const CharString& filename) {
    CharString lo = ToLowerAscii(filename);
    if (EndsWithIgnoreCaseAscii(lo, ".vba")) {
        lo.resize(lo.size() - 4);
    } else if (EndsWithIgnoreCaseAscii(lo, ".ogg")) {
        lo.resize(lo.size() - 4);
    } else if (EndsWithIgnoreCaseAscii(lo, ".wav")) {
        lo.resize(lo.size() - 4);
    }
    return lo;
}

static MyArray<CharString> SplitGroupTokensLower(const CharString& groupNorm) {
    MyArray<CharString> tokens;
    const CharString lo = ToLowerAscii(groupNorm);
    size_t pos = 0;
    while (pos < lo.size()) {
        size_t sep = lo.find('\\', pos);
        if (sep == CharString::npos) sep = lo.size();
        if (sep > pos) {
            CharString tok = lo.substr(pos, sep - pos);
            if (tok != "voices" && tok != "common" && tok != "motions" && tok != "sounds") {
                tokens.push_back(std::move(tok));
            }
        }
        pos = sep + 1;
    }
    return tokens;
}

static bool IsSilentFaceFxEmotionGroup(const CharString& groupNorm) {
    if (groupNorm.empty()) return false;
    const CharString lo = ToLowerAscii(groupNorm);
    return (lo == "emotion" ||
            lo.rfind("emotion\\", 0) == 0 ||
            lo == "motions\\emotions" ||
            lo.rfind("motions\\emotions\\", 0) == 0 ||
            lo == "emotions" ||
            lo.rfind("emotions\\", 0) == 0);
}

static MyHandle FindSoundsLangFolder(const MetroFileSystem& mfs, const CharString& langLower) {
    const MyHandle contentRoot = GetVfsContentRoot(mfs);
    if (contentRoot == kInvalidHandle) {
        return kInvalidHandle;
    }
    const CharString folderName = langLower.empty() ? CharString("sounds") : ("sounds." + langLower);
    const MyHandle h = FindChildCaseInsensitive(mfs, contentRoot, folderName);
    if (h != kInvalidHandle && mfs.IsFolder(h)) {
        return h;
    }
    return kInvalidHandle;
}

static void EnsureFaceFxAudioIndexLocked(const MetroFileSystem& mfs,
                                         const CharString& langLower,
                                         const MyHandle folderHandle,
                                         FaceFxLangAudioIndex& idx) {
    const MyHandle curRoot = mfs.GetRootFolder();
    const size_t curVfx = mfs.GetNumVFX();
    if (idx.rootHandle == curRoot && idx.vfxCount == curVfx && !idx.stemToHandles.empty()) {
        return;
    }
    idx.stemToHandles.clear();
    idx.rootHandle = curRoot;
    idx.vfxCount = curVfx;
    if (folderHandle == kInvalidHandle) {
        return;
    }
    const MyArray<MyHandle> vbas = mfs.FindFilesInFolder(folderHandle, ".vba", true);
    idx.stemToHandles.reserve(vbas.size() + 64);
    for (MyHandle fh : vbas) {
        const CharString stem = StripAudioExtensionLower(mfs.GetName(fh));
        if (!stem.empty()) {
            idx.stemToHandles[stem].push_back(fh);
        }
    }
    const MyArray<MyHandle> oggs = mfs.FindFilesInFolder(folderHandle, ".ogg", true);
    for (MyHandle fh : oggs) {
        const CharString stem = StripAudioExtensionLower(mfs.GetName(fh));
        if (!stem.empty()) {
            idx.stemToHandles[stem].push_back(fh);
        }
    }
}

static MyHandle LookupAudioInLang(const MetroFileSystem& mfs,
                                  const CharString& lang,
                                  const CharString& groupNorm,
                                  const CharString& animClean,
                                  const CharString& animLow,
                                  const MyArray<CharString>& groupTokens,
                                  CharString* outResolvedPath) {
    const CharString langLower = ToLowerAscii(lang);
    const MyHandle folderHandle = FindSoundsLangFolder(mfs, langLower);
    if (folderHandle == kInvalidHandle) {
        return kInvalidHandle;
    }

    // Phase 1: Exact direct VFS paths inside ONLY this language's sounds.<lang> folder (case-insensitive)
    static const char* kExts[2] = { ".vba", ".ogg" };
    for (int ei = 0; ei < 2; ++ei) {
        const char* ext = kExts[ei];
        if (!groupNorm.empty()) {
            MyHandle h = FindRelativeFileCaseInsensitive(mfs, folderHandle, groupNorm + "\\" + animClean + ext);
            if (h != kInvalidHandle) {
                if (outResolvedPath) *outResolvedPath = mfs.GetFullPath(h);
                return h;
            }
            h = FindRelativeFileCaseInsensitive(mfs, folderHandle, "2033\\" + groupNorm + "\\" + animClean + ext);
            if (h != kInvalidHandle) {
                if (outResolvedPath) *outResolvedPath = mfs.GetFullPath(h);
                return h;
            }
            h = FindRelativeFileCaseInsensitive(mfs, folderHandle, "last_light\\" + groupNorm + "\\" + animClean + ext);
            if (h != kInvalidHandle) {
                if (outResolvedPath) *outResolvedPath = mfs.GetFullPath(h);
                return h;
            }
        }
        MyHandle h = FindRelativeFileCaseInsensitive(mfs, folderHandle, "voices\\" + animClean + ext);
        if (h != kInvalidHandle) {
            if (outResolvedPath) *outResolvedPath = mfs.GetFullPath(h);
            return h;
        }
        h = FindRelativeFileCaseInsensitive(mfs, folderHandle, "2033\\voices\\" + animClean + ext);
        if (h != kInvalidHandle) {
            if (outResolvedPath) *outResolvedPath = mfs.GetFullPath(h);
            return h;
        }
    }

    // Phase 2: Cached per-language stem index restricted STRICTLY to content/sounds.<lang>
    MyArray<MyHandle> candidates;
    {
        std::lock_guard<std::mutex> lock(gFaceFxAudioIndexMutex);
        FaceFxLangAudioIndex& idx = gFaceFxAudioIndexByLang[langLower];
        EnsureFaceFxAudioIndexLocked(mfs, langLower, folderHandle, idx);
        auto it = idx.stemToHandles.find(animLow);
        if (it != idx.stemToHandles.end()) {
            candidates = it->second;
        }
    }

    if (candidates.empty()) {
        return kInvalidHandle;
    }
    if (candidates.size() == 1) {
        if (outResolvedPath) {
            *outResolvedPath = mfs.GetFullPath(candidates[0]);
        }
        return candidates[0];
    }

    MyHandle bestHandle = candidates[0];
    CharString bestPath = mfs.GetFullPath(bestHandle);
    int bestScore = -100000;
    for (MyHandle fh : candidates) {
        const CharString full = mfs.GetFullPath(fh);
        const CharString fullLo = ToLowerAscii(full);
        int score = 0;
        for (const CharString& tok : groupTokens) {
            if (fullLo.find("\\" + tok + "\\") != CharString::npos) {
                score += 12;
            } else if (fullLo.find(tok) != CharString::npos) {
                score += 4;
            }
        }
        if (fullLo.find("\\voices\\") != CharString::npos) score += 3;
        if (fullLo.find("\\2033\\") != CharString::npos) score += 2;
        if (score > bestScore || (score == bestScore && full.size() < bestPath.size())) {
            bestScore = score;
            bestHandle = fh;
            bestPath = full;
        }
    }
    if (outResolvedPath) {
        *outResolvedPath = bestPath;
    }
    return bestHandle;
}

} // namespace

void MetroFaceFX::ClearAudioIndexCache() {
    std::lock_guard<std::mutex> lock(gFaceFxAudioIndexMutex);
    gFaceFxAudioIndexByLang.clear();
}

bool MetroFaceFX::HasAudioInLang(const CharString& groupName,
                                 const CharString& animName,
                                 const CharString& lang) {
    const MetroFileSystem& mfs = MetroFileSystem::Get();
    if (mfs.Empty() || animName.empty()) {
        return false;
    }

    CharString groupNorm = NormalizeSlashPath(groupName);
    while (!groupNorm.empty() && groupNorm.back() == '\\') {
        groupNorm.pop_back();
    }
    if (IsSilentFaceFxEmotionGroup(groupNorm)) {
        return false;
    }

    CharString animClean = NormalizeSlashPath(animName);
    const size_t lastSlash = animClean.find_last_of('\\');
    if (lastSlash != CharString::npos) {
        animClean = animClean.substr(lastSlash + 1);
    }
    const CharString animLow = StripAudioExtensionLower(animClean);
    if (animLow.empty()) {
        return false;
    }

    const CharString langLower = ToLowerAscii(lang);
    const MyHandle folderHandle = FindSoundsLangFolder(mfs, langLower);
    if (folderHandle == kInvalidHandle) {
        return false;
    }

    std::lock_guard<std::mutex> lock(gFaceFxAudioIndexMutex);
    FaceFxLangAudioIndex& idx = gFaceFxAudioIndexByLang[langLower];
    EnsureFaceFxAudioIndexLocked(mfs, langLower, folderHandle, idx);
    return idx.stemToHandles.find(animLow) != idx.stemToHandles.end();
}

void MetroFaceFX::BatchQueryAudioInLang(const MetroFaceFX& fx,
                                        const CharString& lang,
                                        MyArray<bool>& outHasAudio) {
    const size_t n = fx.GetNumAnims();
    outHasAudio.assign(n, false);
    const MetroFileSystem& mfs = MetroFileSystem::Get();
    if (mfs.Empty() || n == 0) {
        return;
    }
    const CharString langLower = ToLowerAscii(lang);
    const MyHandle folderHandle = FindSoundsLangFolder(mfs, langLower);
    if (folderHandle == kInvalidHandle) {
        return;
    }

    std::lock_guard<std::mutex> lock(gFaceFxAudioIndexMutex);
    FaceFxLangAudioIndex& idx = gFaceFxAudioIndexByLang[langLower];
    EnsureFaceFxAudioIndexLocked(mfs, langLower, folderHandle, idx);
    if (idx.stemToHandles.empty()) {
        return;
    }

    for (size_t i = 0; i < n; ++i) {
        const FaceFXAnimInfo& info = fx.GetAnimInfo(i);
        if (info.animName.empty()) continue;
        CharString groupNorm = NormalizeSlashPath(info.groupName);
        while (!groupNorm.empty() && groupNorm.back() == '\\') {
            groupNorm.pop_back();
        }
        if (IsSilentFaceFxEmotionGroup(groupNorm)) continue;

        CharString animClean = NormalizeSlashPath(info.animName);
        const size_t lastSlash = animClean.find_last_of('\\');
        if (lastSlash != CharString::npos) {
            animClean = animClean.substr(lastSlash + 1);
        }
        const CharString animLow = StripAudioExtensionLower(animClean);
        if (!animLow.empty() && idx.stemToHandles.find(animLow) != idx.stemToHandles.end()) {
            outHasAudio[i] = true;
        }
    }
}

MyHandle MetroFaceFX::ResolveAudioHandle(const CharString& groupName,
                                         const CharString& animName,
                                         const CharString& preferredLang,
                                         CharString* outResolvedPath) {
    if (outResolvedPath) {
        outResolvedPath->clear();
    }
    const MetroFileSystem& mfs = MetroFileSystem::Get();
    if (mfs.Empty() || animName.empty()) {
        return kInvalidHandle;
    }

    CharString groupNorm = NormalizeSlashPath(groupName);
    while (!groupNorm.empty() && groupNorm.back() == '\\') {
        groupNorm.pop_back();
    }
    if (IsSilentFaceFxEmotionGroup(groupNorm)) {
        return kInvalidHandle;
    }

    CharString animClean = NormalizeSlashPath(animName);
    const size_t lastSlash = animClean.find_last_of('\\');
    if (lastSlash != CharString::npos) {
        animClean = animClean.substr(lastSlash + 1);
    }
    if (animClean.empty()) {
        return kInvalidHandle;
    }
    const CharString animLow = StripAudioExtensionLower(animClean);
    if (animLow.empty()) {
        return kInvalidHandle;
    }
    const MyArray<CharString> groupTokens = SplitGroupTokensLower(groupNorm);

    // Strictly honor the selected FaceFX language (e.g. "ru" ONLY searches content\sounds.ru\, NEVER falls back to English "us"!)
    const CharString langLower = ToLowerAscii(preferredLang);
    if (!langLower.empty()) {
        return LookupAudioInLang(mfs, langLower, groupNorm, animClean, animLow, groupTokens, outResolvedPath);
    }

    // Language-neutral FaceFX actor without language suffix: check content\sounds\ first
    return LookupAudioInLang(mfs, CharString(), groupNorm, animClean, animLow, groupTokens, outResolvedPath);
}
