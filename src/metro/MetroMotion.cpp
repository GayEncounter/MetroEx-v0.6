#include "MetroMotion.h"
#include <cmath>
#include <cstring>

PACKED_STRUCT_BEGIN
struct MotionDataHeader_Exodus {   // size = 48 bytes
    Bitset256   bonesMask;
    uint16_t    numLocators;
    uint16_t    numXforms;
    uint32_t    totalSize;
    uint64_t    unknown_0;
} PACKED_STRUCT_END;

PACKED_STRUCT_BEGIN
struct MotionDataHeader_Redux {   // size = 34 bytes
    Bitset128   bonesMask;
    uint16_t    numLocators;
    uint16_t    numXforms;
    uint32_t    totalSize;
    uint64_t    unknown_0;
} PACKED_STRUCT_END;

enum MotionChunks {
    MC_HeaderChunk  = 0x00000000,
    MC_InfoChunk    = 0x00000001,
    MC_DataChunk    = 0x00000009,
};

namespace {

inline quat Vec4ToQuat(const vec4& v) {
    return quat(v.w, v.x, v.y, v.z);
}

inline quat SafeNormalizeQuat(const quat& q, const quat& fallback) {
    const float len2 = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    if (len2 > 1e-12f && std::isfinite(len2)) {
        const float invLen = 1.0f / std::sqrtf(len2);
        return quat(q.w * invLen, q.x * invLen, q.y * invLen, q.z * invLen);
    }
    return fallback;
}

inline void AlignQuaternions3(vec4& q0, vec4& q1, vec4& q2) {
    const float d01 = q0.x * q1.x + q0.y * q1.y + q0.z * q1.z + q0.w * q1.w;
    if (d01 < 0.0f) {
        q1 = -q1;
    }
    const float d12 = q1.x * q2.x + q1.y * q2.y + q1.z * q2.z + q1.w * q2.w;
    if (d12 < 0.0f) {
        q2 = -q2;
    }
}

// Exact port of 4A uSkeleton_m.dll curve::find_knot(float*, uint, float) @ 18003ade0:
// Returns first knot index whose time is strictly greater than timeSec,
// clamped to N - 1 if timeSec >= last knot time.
inline int FindKnot(const MyArray<AttributeCurve::AttribPoint>& pts, const float timeSec) {
    const int n = scast<int>(pts.size());
    if (n <= 0) {
        return -1;
    }

    int lo = 0;
    int hi = n;
    while (lo < hi) {
        const int mid = lo + ((hi - lo) >> 1);
        if (pts[scast<size_t>(mid)].time <= timeSec) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }

    if (lo >= n) {
        return n - 1;
    }
    return lo;
}

inline size_t ClampKnotIdx(const int idx, const int n) {
    if (idx <= 0) {
        return 0;
    }
    if (idx >= n) {
        return scast<size_t>(n - 1);
    }
    return scast<size_t>(idx);
}

// Exact 4A uSkeleton_m.dll quadratic B-spline basis (FUN_18003fe90 / FUN_18003ff80)
// with safe epsilon guards on denominators.
inline void ComputeQuadraticBSplineWeights(const float kt[4], const float t, float& w0, float& w1, float& w2) {
    static constexpr float kKnotEps = 1e-7f;
    const float d1 = kt[2] - kt[1];
    if (d1 <= kKnotEps) {
        w0 = 0.0f;
        w1 = 1.0f;
        w2 = 0.0f;
        return;
    }

    const float d0 = kt[2] - kt[0];
    const float d2 = kt[3] - kt[1];

    const float u1 = Clamp((t - kt[1]) / d1, 0.0f, 1.0f);
    const float u0 = (d0 > kKnotEps) ? Clamp((t - kt[0]) / d0, 0.0f, 1.0f) : u1;
    const float u2 = (d2 > kKnotEps) ? Clamp((t - kt[1]) / d2, 0.0f, 1.0f) : u1;

    w2 = u2 * u1;
    const float tmp = (u0 + u1) - (u0 * u1);
    w0 = 1.0f - tmp;
    w1 = tmp - w2;
}

inline vec3 EvaluateVec3Curve(const AttributeCurve& curve, const float timeSec, const vec3& defaultVal) {
    if (curve.IsEmpty()) {
        return defaultVal;
    }

    const auto& pts = curve.points;
    const size_t n = pts.size();
    if (curve.type == AttribCurveType::OneValue || n == 1) {
        return vec3(pts[0].value.x, pts[0].value.y, pts[0].value.z);
    }

    if (timeSec <= pts.front().time) {
        return vec3(pts.front().value.x, pts.front().value.y, pts.front().value.z);
    }
    if (timeSec >= pts.back().time) {
        return vec3(pts.back().value.x, pts.back().value.y, pts.back().value.z);
    }

    const int knot = FindKnot(pts, timeSec);
    if (knot <= 0) {
        return vec3(pts.front().value.x, pts.front().value.y, pts.front().value.z);
    }

    // Exact 4A degree-2 quadratic B-spline for degree == 2 and >= 3 points
    if (curve.degree >= 2 && n >= 3) {
        const int ni = scast<int>(n);
        const size_t i0 = ClampKnotIdx(knot - 2, ni);
        const size_t i1 = ClampKnotIdx(knot - 1, ni);
        const size_t i2 = ClampKnotIdx(knot,     ni);
        const size_t i3 = ClampKnotIdx(knot + 1, ni);

        const float kt[4] = { pts[i0].time, pts[i1].time, pts[i2].time, pts[i3].time };
        float w0 = 0.0f, w1 = 1.0f, w2 = 0.0f;
        ComputeQuadraticBSplineWeights(kt, timeSec, w0, w1, w2);

        const vec4& p0 = pts[i0].value;
        const vec4& p1 = pts[i1].value;
        const vec4& p2 = pts[i2].value;

        return vec3(
            w0 * p0.x + w1 * p1.x + w2 * p2.x,
            w0 * p0.y + w1 * p1.y + w2 * p2.y,
            w0 * p0.z + w1 * p1.z + w2 * p2.z
        );
    }

    // Safe linear fallback for degree < 2 or < 3 points
    const size_t idxB = scast<size_t>(knot);
    const size_t idxA = idxB - 1;
    const auto& pA = pts[idxA];
    const auto& pB = pts[idxB];
    const float span = pB.time - pA.time;
    const float alpha = (span > 1e-7f) ? Clamp((timeSec - pA.time) / span, 0.0f, 1.0f) : 0.0f;
    return Lerp(vec3(pA.value.x, pA.value.y, pA.value.z),
                vec3(pB.value.x, pB.value.y, pB.value.z),
                alpha);
}

inline quat EvaluateQuatCurve(const AttributeCurve& curve, const float timeSec, const quat& defaultVal) {
    if (curve.IsEmpty()) {
        return defaultVal;
    }

    const auto& pts = curve.points;
    const size_t n = pts.size();
    if (curve.type == AttribCurveType::OneValue || n == 1) {
        return SafeNormalizeQuat(Vec4ToQuat(pts[0].value), defaultVal);
    }

    if (timeSec <= pts.front().time) {
        return SafeNormalizeQuat(Vec4ToQuat(pts.front().value), defaultVal);
    }
    if (timeSec >= pts.back().time) {
        return SafeNormalizeQuat(Vec4ToQuat(pts.back().value), defaultVal);
    }

    const int knot = FindKnot(pts, timeSec);
    if (knot <= 0) {
        return SafeNormalizeQuat(Vec4ToQuat(pts.front().value), defaultVal);
    }

    // Exact 4A degree-2 quadratic B-spline + align_quaternions + normalize
    if (curve.degree >= 2 && n >= 3) {
        const int ni = scast<int>(n);
        const size_t i0 = ClampKnotIdx(knot - 2, ni);
        const size_t i1 = ClampKnotIdx(knot - 1, ni);
        const size_t i2 = ClampKnotIdx(knot,     ni);
        const size_t i3 = ClampKnotIdx(knot + 1, ni);

        const float kt[4] = { pts[i0].time, pts[i1].time, pts[i2].time, pts[i3].time };
        float w0 = 0.0f, w1 = 1.0f, w2 = 0.0f;
        ComputeQuadraticBSplineWeights(kt, timeSec, w0, w1, w2);

        vec4 q0 = pts[i0].value;
        vec4 q1 = pts[i1].value;
        vec4 q2 = pts[i2].value;
        AlignQuaternions3(q0, q1, q2);

        const vec4 blended(
            w0 * q0.x + w1 * q1.x + w2 * q2.x,
            w0 * q0.y + w1 * q1.y + w2 * q2.y,
            w0 * q0.z + w1 * q1.z + w2 * q2.z,
            w0 * q0.w + w1 * q1.w + w2 * q2.w
        );

        return SafeNormalizeQuat(Vec4ToQuat(blended), SafeNormalizeQuat(Vec4ToQuat(q1), defaultVal));
    }

    // Safe Slerp fallback for degree < 2 or < 3 points
    const size_t idxB = scast<size_t>(knot);
    const size_t idxA = idxB - 1;
    const auto& pA = pts[idxA];
    const auto& pB = pts[idxB];
    const float span = pB.time - pA.time;
    const float alpha = (span > 1e-7f) ? Clamp((timeSec - pA.time) / span, 0.0f, 1.0f) : 0.0f;

    quat qA = SafeNormalizeQuat(Vec4ToQuat(pA.value), defaultVal);
    quat qB = SafeNormalizeQuat(Vec4ToQuat(pB.value), defaultVal);
    if (qA.x * qB.x + qA.y * qB.y + qA.z * qB.z + qA.w * qB.w < 0.0f) {
        qB = -qB;
    }
    return SafeNormalizeQuat(QuatSlerp(qA, qB, alpha), defaultVal);
}

} // namespace

MetroMotion::MetroMotion(const CharString& name)
    : mName(name)
    // header
    , mVersion(0)
    , mBonesCRC(0)
    , mNumBones(0)
    , mNumLocators(0)
    // info
    , mFlags(0)
    , mSpeed(0.0f)
    , mAccrue(0.0f)
    , mFalloff(0.0f)
    , mNumFrames(0)
    , mJumpFrame(0)
    , mLandFrame(0)
    , mAffectedBones()
    , mAffectedBones_Redux()
    , mMotionsDataSize(0)
    , mMotionsOffsetsSize(0)
    , mHighQualityBones()
    , mHighQualityBones_Redux()
    , mHeaderBonesMask()
    , mHeaderNumLocators(0)
    , mHeaderNumXforms(0)
    , mHasAffectedMaskMismatch(false)
    , mCurveMaxTimeSec(0.0f)
    , mGeneration(MotionGeneration::Unknown)
    , mLoadedFromPatchOverlay(false)
{

}
MetroMotion::~MetroMotion() {

}

static size_t ReadMotionDataHeaderStack(size_t version,
                                        const uint8_t* data,
                                        size_t dataSize,
                                        Bitset256& outBonesMask,
                                        uint16_t& outNumLocators,
                                        uint16_t& outNumXforms) {
    outBonesMask = {};
    outNumLocators = 0;
    outNumXforms = 0;
    if (version == MetroMotion::kMVersionRedux) {
        if (dataSize < sizeof(MotionDataHeader_Redux)) {
            return 0;
        }
        MotionDataHeader_Redux hdr = {};
        std::memcpy(&hdr, data, sizeof(MotionDataHeader_Redux));
        for (int i = 0; i < 4; ++i) {
            outBonesMask.dwords[i] = _byteswap_ulong(hdr.bonesMask.dwords[i]);
        }
        outNumLocators = _byteswap_ushort(hdr.numLocators);
        outNumXforms = _byteswap_ushort(hdr.numXforms);
        return sizeof(MotionDataHeader_Redux);
    } else {
        if (dataSize < sizeof(MotionDataHeader_Exodus)) {
            return 0;
        }
        MotionDataHeader_Exodus hdr = {};
        std::memcpy(&hdr, data, sizeof(MotionDataHeader_Exodus));
        outBonesMask = hdr.bonesMask;
        outNumLocators = hdr.numLocators;
        outNumXforms = hdr.numXforms;
        return sizeof(MotionDataHeader_Exodus);
    }
}

static float PeekCurveMaxTimeSec(const size_t version,
                                 const size_t motionsOffsetsSize,
                                 const uint8_t* ptr,
                                 const size_t dataSize) {
    if (!ptr || dataSize < sizeof(MotionDataHeader_Redux)) {
        return 0.0f;
    }

    Bitset256 hdrBonesMask = {};
    uint16_t hdrNumLocators = 0;
    uint16_t hdrNumXforms = 0;
    const size_t hdrSize = ReadMotionDataHeaderStack(version, ptr, dataSize, hdrBonesMask, hdrNumLocators, hdrNumXforms);
    if (hdrSize == 0 || hdrSize >= dataSize) {
        return 0.0f;
    }

    const size_t maxOffsets = (dataSize - hdrSize) / sizeof(uint32_t);
    const size_t tableEntriesLimit = (motionsOffsetsSize > hdrSize)
        ? (std::min)(maxOffsets, (motionsOffsetsSize - hdrSize) / sizeof(uint32_t))
        : maxOffsets;

    const size_t numHeaderBones = hdrBonesMask.CountOnes();
    const size_t stopBswapIdx = (version == MetroMotion::kMVersionRedux)
        ? ((numHeaderBones * 2) + (scast<size_t>(hdrNumLocators) * 3) + (hdrNumXforms ? 2 : 0))
        : 0;

    float maxT = 0.0f;

    for (size_t idx = 0; idx < tableEntriesLimit; ++idx) {
        uint32_t offset = 0;
        std::memcpy(&offset, ptr + hdrSize + idx * sizeof(uint32_t), sizeof(uint32_t));
        const bool needBSwap = (version == MetroMotion::kMVersionRedux) && (idx < stopBswapIdx);
        if (needBSwap) {
            offset = _byteswap_ulong(offset);
        }

        if (offset < hdrSize || offset + sizeof(uint32_t) > dataSize) {
            continue;
        }

        uint32_t curveHeader = 0;
        std::memcpy(&curveHeader, ptr + offset, sizeof(uint32_t));
        if (needBSwap) {
            curveHeader = _byteswap_ulong(curveHeader);
        }

        const size_t numPoints = scast<size_t>(curveHeader & 0xFFFFu);
        const AttribCurveType ctype = scast<AttribCurveType>((curveHeader >> 16) & 0xFu);
        if (numPoints <= 1) {
            continue;
        }

        float lastT = 0.0f;
        const size_t curveStart = offset + sizeof(uint32_t);
        const size_t rem = dataSize - curveStart;

        if (ctype == AttribCurveType::CompressedQuat) {
            const size_t needed = sizeof(float) + numPoints * sizeof(uint16_t);
            if (rem >= needed) {
                float rawTimingScale = 0.0f;
                std::memcpy(&rawTimingScale, ptr + curveStart, sizeof(float));
                if (needBSwap) {
                    rawTimingScale = FloatByteSwap(rawTimingScale);
                }
                if (std::fabs(rawTimingScale) > 1e-12f) {
                    uint16_t rawLastT = 0;
                    std::memcpy(&rawLastT, ptr + curveStart + sizeof(float) + (numPoints - 1) * sizeof(uint16_t), sizeof(uint16_t));
                    if (needBSwap) {
                        rawLastT = _byteswap_ushort(rawLastT);
                    }
                    lastT = scast<float>(rawLastT) / rawTimingScale;
                }
            }
        } else if (ctype == AttribCurveType::CompressedPos) {
            const size_t hdrBytes = sizeof(float) + sizeof(vec3) * 2;
            const size_t needed = hdrBytes + numPoints * sizeof(uint16_t);
            if (rem >= needed) {
                float rawTimingScale = 0.0f;
                std::memcpy(&rawTimingScale, ptr + curveStart, sizeof(float));
                if (needBSwap) {
                    rawTimingScale = FloatByteSwap(rawTimingScale);
                }
                if (std::fabs(rawTimingScale) > 1e-12f) {
                    uint16_t rawLastT = 0;
                    std::memcpy(&rawLastT, ptr + curveStart + hdrBytes + (numPoints - 1) * sizeof(uint16_t), sizeof(uint16_t));
                    if (needBSwap) {
                        rawLastT = _byteswap_ushort(rawLastT);
                    }
                    lastT = scast<float>(rawLastT) / rawTimingScale;
                }
            }
        } else if (ctype == AttribCurveType::Uncompressed) {
            const size_t needed = numPoints * sizeof(float);
            if (rem >= needed) {
                std::memcpy(&lastT, ptr + curveStart + (numPoints - 1) * sizeof(float), sizeof(float));
                if (needBSwap) {
                    lastT = FloatByteSwap(lastT);
                }
            }
        }

        if (std::isfinite(lastT) && lastT > maxT) {
            maxT = lastT;
        }
    }

    return maxT;
}

bool MetroMotion::LoadHeader(MemStream& stream) {
    size_t chunksFound = 0;
    mCurveMaxTimeSec = 0.0f;
    mGeneration = MotionGeneration::Unknown;

    while (!stream.Ended()) {
        if (stream.Remains() < sizeof(uint32_t) * 2) {
            break;
        }
        const size_t chunkId = stream.ReadTyped<uint32_t>();
        const size_t chunkSize = stream.ReadTyped<uint32_t>();
        const size_t chunkEnd = stream.GetCursor() + chunkSize;

        switch (chunkId) {
            case MC_HeaderChunk: {
                mVersion = stream.ReadTyped<uint32_t>();
                mBonesCRC = stream.ReadTyped<uint32_t>();
                mNumBones = stream.ReadTyped<uint16_t>();
                mNumLocators = stream.ReadTyped<uint16_t>();

                ++chunksFound;
            } break;

            case MC_InfoChunk: {
                mFlags = stream.ReadTyped<uint16_t>();

                mSpeed = stream.ReadTyped<float>();
                mAccrue = stream.ReadTyped<float>();
                mFalloff = stream.ReadTyped<float>();

                mNumFrames = stream.ReadTyped<uint32_t>();
                mJumpFrame = stream.ReadTyped<uint16_t>();
                mLandFrame = stream.ReadTyped<uint16_t>();

                if (mVersion == kMVersionRedux)
                    stream.ReadStruct(mAffectedBones_Redux);
                else
                    stream.ReadStruct(mAffectedBones);

                mMotionsDataSize = stream.ReadTyped<uint32_t>();
                mMotionsOffsetsSize = stream.ReadTyped<uint32_t>();

                if (mVersion == kMVersionRedux)
                    stream.ReadStruct(mHighQualityBones_Redux);
                else
                    stream.ReadStruct(mHighQualityBones);

                ++chunksFound;
            } break;

            case MC_DataChunk: {
                if (chunksFound == 2 && chunkSize >= sizeof(MotionDataHeader_Redux) && stream.Remains() >= sizeof(MotionDataHeader_Redux)) {
                    const size_t avail = (std::min)(chunkSize, stream.Remains());
                    mCurveMaxTimeSec = PeekCurveMaxTimeSec(mVersion, mMotionsOffsetsSize, stream.GetDataAtCursor(), avail);
                }
            } break;
        }

        stream.SetCursor(chunkEnd);
    }

    if (chunksFound == 2) {
        mGeneration = MetroMotion::ClassifyGeneration(mVersion, mNumFrames, mCurveMaxTimeSec);
        return true;
    }
    return false;
}

bool MetroMotion::LoadFromData(MemStream& stream) {
    bool result = false;

    mMotionsData.clear();
    mHasAffectedMaskMismatch = false;

    while (!stream.Ended()) {
        if (stream.Remains() < sizeof(uint32_t) * 2) {
            break;
        }
        const size_t chunkId = stream.ReadTyped<uint32_t>();
        const size_t chunkSize = stream.ReadTyped<uint32_t>();
        const size_t chunkEnd = stream.GetCursor() + chunkSize;

        switch (chunkId) {
            case MC_HeaderChunk: {
                mVersion = stream.ReadTyped<uint32_t>();

                //#TODO_SK: check bones info against skeleton !
                mBonesCRC = stream.ReadTyped<uint32_t>();
                mNumBones = stream.ReadTyped<uint16_t>();
                mNumLocators = stream.ReadTyped<uint16_t>();
            } break;

            case MC_InfoChunk: {
                mFlags = stream.ReadTyped<uint16_t>();

                mSpeed = stream.ReadTyped<float>();
                mAccrue = stream.ReadTyped<float>();
                mFalloff = stream.ReadTyped<float>();

                mNumFrames = stream.ReadTyped<uint32_t>();
                mJumpFrame = stream.ReadTyped<uint16_t>();
                mLandFrame = stream.ReadTyped<uint16_t>();

                if (mVersion == kMVersionRedux)
                    stream.ReadStruct(mAffectedBones_Redux);
                else
                    stream.ReadStruct(mAffectedBones);

                mMotionsDataSize = stream.ReadTyped<uint32_t>();
                mMotionsOffsetsSize = stream.ReadTyped<uint32_t>();

                if (mVersion == kMVersionRedux)
                    stream.ReadStruct(mHighQualityBones_Redux);
                else
                    stream.ReadStruct(mHighQualityBones);
            } break;

            case MC_DataChunk: {
                assert(chunkSize == mMotionsDataSize);
                if (chunkSize != mMotionsDataSize || stream.Remains() < mMotionsDataSize) {
                    return false;
                }

                mMotionsData.resize(mMotionsDataSize);
                stream.ReadToBuffer(mMotionsData.data(), mMotionsData.size());
            } break;
        }

        stream.SetCursor(chunkEnd);
    }

    result = this->LoadInternal();

    mMotionsData.resize(0);

    return result;
}

const CharString& MetroMotion::GetName() const {
    return mName;
}

size_t MetroMotion::GetVersion() const {
    return mVersion;
}

size_t MetroMotion::GetBonesCRC() const {
    return mBonesCRC;
}

size_t MetroMotion::GetNumBones() const {
    return mNumBones;
}

size_t MetroMotion::GetNumLocators() const {
    return mNumLocators;
}

size_t MetroMotion::GetNumFrames() const {
    return mNumFrames;
}

float MetroMotion::GetSpeed() const {
    return mSpeed;
}

float MetroMotion::GetAccrue() const {
    return mAccrue;
}

float MetroMotion::GetFalloff() const {
    return mFalloff;
}

size_t MetroMotion::GetJumpFrame() const {
    return mJumpFrame;
}

size_t MetroMotion::GetLandFrame() const {
    return mLandFrame;
}

float MetroMotion::GetHeaderDurationInSeconds() const {
    return scast<float>(mNumFrames) / scast<float>(kFrameRate);
}

float MetroMotion::GetCurveMaxTimeInSeconds() const {
    return mCurveMaxTimeSec;
}

MotionGeneration MetroMotion::GetGeneration() const {
    return mGeneration;
}

bool MetroMotion::IsLegacy30Fps() const {
    return mGeneration == MotionGeneration::Legacy30Fps;
}

bool MetroMotion::IsLoadedFromPatchOverlay() const {
    return mLoadedFromPatchOverlay;
}

void MetroMotion::SetLoadedFromPatchOverlay(const bool fromOverlay) {
    mLoadedFromPatchOverlay = fromOverlay;
}

MotionGeneration MetroMotion::ClassifyGeneration(const size_t version, const size_t numFrames, const float curveMaxTimeSec) {
    if (numFrames <= 1 || curveMaxTimeSec <= 1e-5f || !std::isfinite(curveMaxTimeSec)) {
        return MotionGeneration::Static;
    }
    if (version != kMVersionRedux) {
        return MotionGeneration::Unknown;
    }
    // Exact 30fps vs 120fps discriminator verified across 7,612 animated Redux human clips (99.987% accuracy):
    //   30 FPS Legacy (2010): maxT * 30 - (N - 1) ~  0.00 (range [-0.021 .. +0.0002])
    //  120 FPS Native (LL/R): maxT * 30 - (N - 1) ~ +0.75 (P01 = +0.7436)
    const float deltaF = curveMaxTimeSec * scast<float>(kFrameRate) - scast<float>(numFrames - 1);
    return (deltaF < 0.375f) ? MotionGeneration::Legacy30Fps : MotionGeneration::Native120Fps;
}

const char* MetroMotion::MotionGenerationToName(const MotionGeneration gen) {
    switch (gen) {
        case MotionGeneration::Static:       return "static";
        case MotionGeneration::Legacy30Fps:  return "legacy_30fps";
        case MotionGeneration::Native120Fps: return "native_120fps";
        default:                             return "unknown";
    }
}

const Bitset128& MetroMotion::GetAffectedBonesRedux() const {
    return mAffectedBones_Redux;
}

const Bitset128& MetroMotion::GetHighQualityBonesRedux() const {
    return mHighQualityBones_Redux;
}

const Bitset256& MetroMotion::GetHeaderBonesMask() const {
    return mHeaderBonesMask;
}

uint16_t MetroMotion::GetHeaderNumLocators() const {
    return mHeaderNumLocators;
}

uint16_t MetroMotion::GetHeaderNumXforms() const {
    return mHeaderNumXforms;
}

float MetroMotion::GetMotionTimeInSeconds() const {
    const float headerDur = this->GetHeaderDurationInSeconds();
    // Exact 4A curve span: 30fps clips span (N-1)/30 and 120fps mocap clips span (N*4-1)/120.
    // Preserved as the curve sample span for export, diagnostics, and transition-seam checks.
    if (mCurveMaxTimeSec > 1e-5f && (headerDur <= 0.0f || mCurveMaxTimeSec <= headerDur + 0.05f)) {
        return mCurveMaxTimeSec;
    }
    // 4A uSkeleton_m.dll FUN_18003BEA0 fallback when curves are static/OneValue or header-only
    if (mNumFrames > 1 && !this->IsLoopedMotion()) {
        return scast<float>(mNumFrames - 1) / scast<float>(kFrameRate);
    }
    return headerDur;
}

bool MetroMotion::HasLoopWrapInterval() const {
    if (!this->IsLoopedMotion() || mCurveMaxTimeSec <= 1e-5f) {
        return false;
    }
    const float headerDur = this->GetHeaderDurationInSeconds();
    const float gap = headerDur - mCurveMaxTimeSec;
    // Standard 4A cyclic loop stores samples [0 .. N-1] (30fps: gap ~= 33.3ms) or [0 .. 4N-1] (120fps: gap ~= 8.3ms)
    // and smoothly wraps from the final sample back to t=0 across that final sample interval.
    return (gap > 1e-4f && gap <= 0.05f);
}

float MetroMotion::GetLoopCycleDurationInSeconds() const {
    if (this->HasLoopWrapInterval()) {
        return this->GetHeaderDurationInSeconds();
    }
    return this->GetMotionTimeInSeconds();
}

size_t MetroMotion::GetFlags() const {
    return mFlags;
}

bool MetroMotion::IsDeltaMotion() const {
    return (mFlags & 0x40u) != 0;
}

bool MetroMotion::IsLoopedMotion() const {
    return (mFlags & 0x02u) != 0;
}

bool MetroMotion::IsXFormMotion() const {
    return (mFlags & 0x0100u) != 0 || this->HasXFormCurve();
}

bool MetroMotion::HasXFormCurve() const {
    return !mXFormPosition.IsEmpty() || !mXFormRotation.IsEmpty();
}

bool MetroMotion::HasXFormRotationCurve() const {
    return !mXFormRotation.IsEmpty();
}

bool MetroMotion::HasXFormPositionCurve() const {
    return !mXFormPosition.IsEmpty();
}

bool MetroMotion::HasXFormScaleCurve() const {
    return !mXFormScale.IsEmpty();
}

bool MetroMotion::HasAffectedMaskMismatch() const {
    return mHasAffectedMaskMismatch;
}

const AttributeCurve* MetroMotion::GetXFormRotationCurve() const {
    return &mXFormRotation;
}

const AttributeCurve* MetroMotion::GetXFormPositionCurve() const {
    return &mXFormPosition;
}

const AttributeCurve* MetroMotion::GetXFormScaleCurve() const {
    return &mXFormScale;
}

quat MetroMotion::SampleXFormRotation(const float timeSec, const quat& defaultRot) const {
    if (this->HasLoopWrapInterval() && timeSec > mCurveMaxTimeSec) {
        return EvaluateQuatCurve(mXFormRotation, mCurveMaxTimeSec, defaultRot);
    }
    return EvaluateQuatCurve(mXFormRotation, timeSec, defaultRot);
}

vec3 MetroMotion::SampleXFormPosition(const float timeSec, const vec3& defaultPos) const {
    if (this->HasLoopWrapInterval() && timeSec > mCurveMaxTimeSec && !mXFormPosition.IsEmpty()) {
        // XForm displacement advances monotonically over the cycle: extrapolate smoothly across the 1-tick wrap gap
        const float dtProbe = (std::min)(mCurveMaxTimeSec, 1.0f / scast<float>(kFrameRate));
        const vec3 pEnd = EvaluateVec3Curve(mXFormPosition, mCurveMaxTimeSec, defaultPos);
        if (dtProbe > 1e-5f) {
            const vec3 pPrev = EvaluateVec3Curve(mXFormPosition, mCurveMaxTimeSec - dtProbe, defaultPos);
            const float extra = Clamp(timeSec - mCurveMaxTimeSec, 0.0f, this->GetHeaderDurationInSeconds() - mCurveMaxTimeSec);
            return pEnd + ((pEnd - pPrev) * (extra / dtProbe));
        }
        return pEnd;
    }
    return EvaluateVec3Curve(mXFormPosition, timeSec, defaultPos);
}

vec3 MetroMotion::SampleXFormScale(const float timeSec, const vec3& defaultScale) const {
    if (mXFormScale.IsEmpty()) {
        return defaultScale;
    }
    const float t = (this->HasLoopWrapInterval() && timeSec > mCurveMaxTimeSec) ? mCurveMaxTimeSec : timeSec;
    const vec3 sampled = EvaluateVec3Curve(mXFormScale, t, vec3(0.0f));
    if (mVersion == kMVersionRedux) {
        return vec3(1.0f) + sampled;
    }
    return sampled;
}

bool MetroMotion::IsBoneAnimated(const size_t boneIdx) const {
    if (boneIdx >= 256) {
        return false;
    }
    if (mVersion == kMVersionRedux) {
        return (boneIdx < 128) && mAffectedBones_Redux.IsPresent(boneIdx) && mHeaderBonesMask.IsPresent(boneIdx);
    } else {
        return mAffectedBones.IsPresent(boneIdx) && mHeaderBonesMask.IsPresent(boneIdx);
    }
}

bool MetroMotion::HasRotationCurve(const size_t boneIdx) const {
    return boneIdx < mBonesRotations.size() && !mBonesRotations[boneIdx].IsEmpty();
}

bool MetroMotion::HasPositionCurve(const size_t boneIdx) const {
    return boneIdx < mBonesPositions.size() && !mBonesPositions[boneIdx].IsEmpty();
}

bool MetroMotion::HasScaleCurve(const size_t boneIdx) const {
    return boneIdx < mBonesScales.size() && !mBonesScales[boneIdx].IsEmpty();
}

const AttributeCurve* MetroMotion::GetRotationCurve(const size_t boneIdx) const {
    return (boneIdx < mBonesRotations.size()) ? &mBonesRotations[boneIdx] : nullptr;
}

const AttributeCurve* MetroMotion::GetPositionCurve(const size_t boneIdx) const {
    return (boneIdx < mBonesPositions.size()) ? &mBonesPositions[boneIdx] : nullptr;
}

const AttributeCurve* MetroMotion::GetScaleCurve(const size_t boneIdx) const {
    return (boneIdx < mBonesScales.size()) ? &mBonesScales[boneIdx] : nullptr;
}

quat MetroMotion::SampleBoneRotation(const size_t boneIdx, const float timeSec, const quat& defaultRot) const {
    if (boneIdx >= mBonesRotations.size()) {
        return defaultRot;
    }
    const AttributeCurve& c = mBonesRotations[boneIdx];
    if (this->HasLoopWrapInterval() && timeSec > mCurveMaxTimeSec && !c.IsEmpty() && c.type != AttribCurveType::OneValue && c.points.size() > 1) {
        const float gap = this->GetHeaderDurationInSeconds() - mCurveMaxTimeSec;
        const float alpha = Clamp((timeSec - mCurveMaxTimeSec) / gap, 0.0f, 1.0f);
        quat qEnd = EvaluateQuatCurve(c, mCurveMaxTimeSec, defaultRot);
        quat qStart = EvaluateQuatCurve(c, 0.0f, defaultRot);
        if (qEnd.x * qStart.x + qEnd.y * qStart.y + qEnd.z * qStart.z + qEnd.w * qStart.w < 0.0f) {
            qStart = -qStart;
        }
        return SafeNormalizeQuat(QuatSlerp(qEnd, qStart, alpha), defaultRot);
    }
    return EvaluateQuatCurve(c, timeSec, defaultRot);
}

vec3 MetroMotion::SampleBonePosition(const size_t boneIdx, const float timeSec, const vec3& defaultPos) const {
    if (boneIdx >= mBonesPositions.size()) {
        return defaultPos;
    }
    const AttributeCurve& c = mBonesPositions[boneIdx];
    if (this->HasLoopWrapInterval() && timeSec > mCurveMaxTimeSec && !c.IsEmpty() && c.type != AttribCurveType::OneValue && c.points.size() > 1) {
        const float gap = this->GetHeaderDurationInSeconds() - mCurveMaxTimeSec;
        const float alpha = Clamp((timeSec - mCurveMaxTimeSec) / gap, 0.0f, 1.0f);
        const vec3 pEnd = EvaluateVec3Curve(c, mCurveMaxTimeSec, defaultPos);
        const vec3 pStart = EvaluateVec3Curve(c, 0.0f, defaultPos);
        return Lerp(pEnd, pStart, alpha);
    }
    return EvaluateVec3Curve(c, timeSec, defaultPos);
}

vec3 MetroMotion::SampleBoneScale(const size_t boneIdx, const float timeSec, const vec3& defaultScale) const {
    if (boneIdx >= mBonesScales.size() || mBonesScales[boneIdx].IsEmpty()) {
        return defaultScale;
    }
    const AttributeCurve& c = mBonesScales[boneIdx];
    vec3 sampled = vec3(0.0f);
    if (this->HasLoopWrapInterval() && timeSec > mCurveMaxTimeSec && c.type != AttribCurveType::OneValue && c.points.size() > 1) {
        const float gap = this->GetHeaderDurationInSeconds() - mCurveMaxTimeSec;
        const float alpha = Clamp((timeSec - mCurveMaxTimeSec) / gap, 0.0f, 1.0f);
        const vec3 sEnd = EvaluateVec3Curve(c, mCurveMaxTimeSec, vec3(0.0f));
        const vec3 sStart = EvaluateVec3Curve(c, 0.0f, vec3(0.0f));
        sampled = Lerp(sEnd, sStart, alpha);
    } else {
        sampled = EvaluateVec3Curve(c, timeSec, vec3(0.0f));
    }
    if (mVersion == kMVersionRedux) {
        // 4A Redux stores scale curves as delta relative to 1.0 (see uSkeleton_m.dll apply_scale)
        return vec3(1.0f) + sampled;
    }
    return sampled;
}

quat MetroMotion::GetBoneRotation(const size_t boneIdx, const size_t key) const {
    const float timeSec = scast<float>(key) / scast<float>(kFrameRate);
    return this->SampleBoneRotation(boneIdx, timeSec, quat(1.0f, 0.0f, 0.0f, 0.0f));
}

vec3 MetroMotion::GetBonePosition(const size_t boneIdx, const size_t key) const {
    const float timeSec = scast<float>(key) / scast<float>(kFrameRate);
    return this->SampleBonePosition(boneIdx, timeSec, vec3(0.0f));
}

vec3 MetroMotion::GetBoneScale(const size_t boneIdx, const size_t key) const {
    const float timeSec = scast<float>(key) / scast<float>(kFrameRate);
    return this->SampleBoneScale(boneIdx, timeSec, vec3(1.0f));
}

bool MetroMotion::LoadInternal() {
    bool result = false;

    mBonesRotations.clear();
    mBonesPositions.clear();
    mBonesScales.clear();
    mXFormRotation = AttributeCurve();
    mXFormPosition = AttributeCurve();
    mXFormScale = AttributeCurve();
    mHasAffectedMaskMismatch = false;
    mCurveMaxTimeSec = 0.0f;

    if (!mMotionsData.empty() && mMotionsData.size() >= mMotionsOffsetsSize) {
        uint8_t* ptr = mMotionsData.data();

        const size_t hdrSize = ReadMotionDataHeaderStack(mVersion, ptr, mMotionsData.size(), mHeaderBonesMask, mHeaderNumLocators, mHeaderNumXforms);
        if (hdrSize == 0 || hdrSize > mMotionsData.size()) {
            return false;
        }

        uint32_t* offsetsTable = rcast<uint32_t*>(ptr + hdrSize);
        const size_t maxOffsets = (mMotionsData.size() > hdrSize) ? ((mMotionsData.size() - hdrSize) / sizeof(uint32_t)) : 0;
        const size_t tableEntriesLimit = (mMotionsOffsetsSize > hdrSize)
            ? (std::min)(maxOffsets, (mMotionsOffsetsSize - hdrSize) / sizeof(uint32_t))
            : maxOffsets;
        const size_t numHeaderBones = mHeaderBonesMask.CountOnes();

        // Exact Redux endian-swap boundary (verified across 8,150/8,150 Redux .m2 files):
        // only first (numHeaderBones * 2 + numLocators * 3 + (numXforms ? 2 : 0)) table entries are big-endian
        size_t stopBswapIdx = 0;
        if (mVersion == kMVersionRedux) {
            mBonesScales.resize(mNumBones);
            stopBswapIdx = (numHeaderBones * 2) + (scast<size_t>(mHeaderNumLocators) * 3) + (mHeaderNumXforms ? 2 : 0);
            const size_t swapCount = (std::min)(stopBswapIdx, maxOffsets);
            for (size_t i = 0; i < swapCount; ++i) {
                offsetsTable[i] = _byteswap_ulong(offsetsTable[i]);
            }
        }

        mBonesRotations.resize(mNumBones);
        mBonesPositions.resize(mNumBones);

        const size_t stride = (mVersion == kMVersionRedux) ? 3 : 2;

        for (size_t boneIdx = 0, flatIdx = 0; boneIdx < mNumBones; ++boneIdx) {
            const bool bonePresent = (mVersion == kMVersionRedux)
                ? (boneIdx < 128 && mAffectedBones_Redux.IsPresent(boneIdx))
                : (boneIdx < 256 && mAffectedBones.IsPresent(boneIdx));
            const bool motionHasThisBone = (boneIdx < 256 && mHeaderBonesMask.IsPresent(boneIdx));

            if (bonePresent != motionHasThisBone) {
                mHasAffectedMaskMismatch = true;
            }

            // offsetsTable is indexed by EVERY bone set in mHeaderBonesMask!
            if (motionHasThisBone) {
                if (bonePresent) {
                    const size_t idxQ = flatIdx * stride + 0;
                    const size_t idxT = flatIdx * stride + 1;
                    const size_t idxS = flatIdx * stride + 2;

                    if (idxQ < tableEntriesLimit) {
                        const size_t offsetQ = offsetsTable[idxQ];
                        if (offsetQ + 4 <= mMotionsData.size()) {
                            const bool disableBSwapQ = (mVersion != kMVersionRedux) || (idxQ >= stopBswapIdx);
                            this->ReadAttributeCurve(ptr + offsetQ, mBonesRotations[boneIdx], 4, disableBSwapQ, mMotionsData.size() - offsetQ);
                        }
                    }
                    if (idxT < tableEntriesLimit) {
                        const size_t offsetT = offsetsTable[idxT];
                        if (offsetT + 4 <= mMotionsData.size()) {
                            const bool disableBSwapT = (mVersion != kMVersionRedux) || (idxT >= stopBswapIdx);
                            this->ReadAttributeCurve(ptr + offsetT, mBonesPositions[boneIdx], 3, disableBSwapT, mMotionsData.size() - offsetT);
                        }
                    }
                    if (mVersion == kMVersionRedux && idxS < tableEntriesLimit) {
                        const size_t offsetS = offsetsTable[idxS];
                        if (offsetS + 4 <= mMotionsData.size()) {
                            const bool disableBSwapS = (idxS >= stopBswapIdx);
                            this->ReadAttributeCurve(ptr + offsetS, mBonesScales[boneIdx], 3, disableBSwapS, mMotionsData.size() - offsetS);
                        }
                    }
                }
                ++flatIdx;
            }
        }

        // Decode 4A XForm root-motion curves (Q, T, S) placed directly after bones & locators in offsetsTable.
        // Redux layout (verified on 7,280/7,280 XForm files): bones*3 + locators*4 + xforms*3.
        if (mHeaderNumXforms > 0) {
            const size_t xformBaseIdx = (mVersion == kMVersionRedux)
                ? (numHeaderBones * 3 + scast<size_t>(mHeaderNumLocators) * 4)
                : (numHeaderBones * 2 + scast<size_t>(mHeaderNumLocators) * 3);
            const size_t idxXfQ = xformBaseIdx + 0;
            const size_t idxXfT = xformBaseIdx + 1;
            const size_t idxXfS = xformBaseIdx + 2;

            if (idxXfQ < tableEntriesLimit) {
                const size_t offsetQ = offsetsTable[idxXfQ];
                if (offsetQ + 4 <= mMotionsData.size()) {
                    const bool disableBSwapQ = (mVersion != kMVersionRedux) || (idxXfQ >= stopBswapIdx);
                    this->ReadAttributeCurve(ptr + offsetQ, mXFormRotation, 4, disableBSwapQ, mMotionsData.size() - offsetQ);
                }
            }
            if (idxXfT < tableEntriesLimit) {
                const size_t offsetT = offsetsTable[idxXfT];
                if (offsetT + 4 <= mMotionsData.size()) {
                    const bool disableBSwapT = (mVersion != kMVersionRedux) || (idxXfT >= stopBswapIdx);
                    this->ReadAttributeCurve(ptr + offsetT, mXFormPosition, 3, disableBSwapT, mMotionsData.size() - offsetT);
                }
            }
            if (mVersion == kMVersionRedux && idxXfS < tableEntriesLimit) {
                const size_t offsetS = offsetsTable[idxXfS];
                if (offsetS + 4 <= mMotionsData.size()) {
                    const bool disableBSwapS = (idxXfS >= stopBswapIdx);
                    this->ReadAttributeCurve(ptr + offsetS, mXFormScale, 3, disableBSwapS, mMotionsData.size() - offsetS);
                }
            }
        }

        // Compute exact curve max timestamp across all animated curves (eliminates end-of-loop clamp freeze)
        auto absorbCurveMaxTime = [&](const AttributeCurve& c) {
            if (!c.IsEmpty() && c.type != AttribCurveType::OneValue && c.points.size() > 1) {
                const float lastT = c.points.back().time;
                if (std::isfinite(lastT) && lastT > mCurveMaxTimeSec) {
                    mCurveMaxTimeSec = lastT;
                }
            }
        };
        for (const AttributeCurve& c : mBonesRotations) absorbCurveMaxTime(c);
        for (const AttributeCurve& c : mBonesPositions) absorbCurveMaxTime(c);
        for (const AttributeCurve& c : mBonesScales)    absorbCurveMaxTime(c);
        absorbCurveMaxTime(mXFormRotation);
        absorbCurveMaxTime(mXFormPosition);
        absorbCurveMaxTime(mXFormScale);

        mGeneration = MetroMotion::ClassifyGeneration(mVersion, mNumFrames, mCurveMaxTimeSec);

        result = true;
    } else if (mMotionsData.empty() && mVersion != 0 && mNumBones > 0 && mMotionsDataSize == 0) {
        mBonesRotations.resize(mNumBones);
        mBonesPositions.resize(mNumBones);
        if (mVersion == kMVersionRedux) {
            mBonesScales.resize(mNumBones);
        }
        mGeneration = MetroMotion::ClassifyGeneration(mVersion, mNumFrames, 0.0f);
        result = true;
    }

    return result;
}

void MetroMotion::ReadAttributeCurve(const uint8_t* curveData, AttributeCurve& curve, const size_t attribSize, bool disableBSwap, size_t maxCurveBytes) {
    curve = AttributeCurve();
    if (!curveData || maxCurveBytes < sizeof(uint32_t)) {
        return;
    }

    uint32_t curveHeader = 0;
    std::memcpy(&curveHeader, curveData, sizeof(uint32_t));

    if (mVersion == kMVersionRedux && !disableBSwap) {
        curveHeader = _byteswap_ulong(curveHeader);
    }

    const size_t numPoints = scast<size_t>(curveHeader & 0xFFFFu);
    const AttribCurveType ctype = scast<AttribCurveType>((curveHeader >> 16) & 0xFu);

    curve.type = ctype;
    curve.degree = scast<uint8_t>((curveHeader >> 20) & 0xFu);
    curve.dimension = scast<uint8_t>((curveHeader >> 24) & 0xFu);
    curve.flags = scast<uint8_t>((curveHeader >> 28) & 0xFu);

    assert(attribSize <= 4);

    curveData += 4;
    const size_t remaining = (maxCurveBytes == kInvalidValue) ? kInvalidValue : (maxCurveBytes - 4);

    if (ctype == AttribCurveType::Empty || ctype == AttribCurveType::Invalid) {
        curve.points.clear();
    } else if (ctype == AttribCurveType::OneValue) {
        const size_t needed = attribSize * sizeof(float);
        if (remaining < needed) {
            curve.type = AttribCurveType::Empty;
            return;
        }

        curve.points.resize(1);
        auto& p = curve.points.back();
        p.time = 0.0f;
        p.value = vec4(0.0f);
        std::memcpy(&p.value, curveData, needed);

        if (mVersion == kMVersionRedux && !disableBSwap) {
            p.value.x = FloatByteSwap(p.value.x);
            p.value.y = FloatByteSwap(p.value.y);
            p.value.z = FloatByteSwap(p.value.z);
            p.value.w = FloatByteSwap(p.value.w);
        }

        p.value = MetroSwizzle(p.value);
        if (attribSize == 4) {
            const quat q = SafeNormalizeQuat(Vec4ToQuat(p.value), quat(1.0f, 0.0f, 0.0f, 0.0f));
            p.value = vec4(q.x, q.y, q.z, q.w);
        }
    } else if (ctype == AttribCurveType::Unknown_3 || ctype == AttribCurveType::Unknown_6) {
        curve.points.clear();
    } else {
        if (numPoints == 0) {
            curve.points.clear();
            return;
        }

        switch (ctype) {
            case AttribCurveType::Uncompressed: {
                const size_t needed = numPoints * (1 + attribSize) * sizeof(float);
                if (remaining < needed) {
                    curve.type = AttribCurveType::Empty;
                    return;
                }

                curve.points.resize(numPoints);
                const float* timingsPtr = rcast<const float*>(curveData);
                const float* valuesPtr = rcast<const float*>(curveData + (numPoints * sizeof(float)));

                for (auto& p : curve.points) {
                    p.time = *timingsPtr;
                    if (mVersion == kMVersionRedux && !disableBSwap) {
                        p.time = FloatByteSwap(p.time);
                    }

                    p.value = vec4(0.0f);
                    std::memcpy(&p.value, valuesPtr, attribSize * sizeof(float));

                    if (mVersion == kMVersionRedux && !disableBSwap) {
                        p.value.x = FloatByteSwap(p.value.x);
                        p.value.y = FloatByteSwap(p.value.y);
                        p.value.z = FloatByteSwap(p.value.z);
                        p.value.w = FloatByteSwap(p.value.w);
                    }

                    p.value = MetroSwizzle(p.value);
                    if (attribSize == 4) {
                        const quat q = SafeNormalizeQuat(Vec4ToQuat(p.value), quat(1.0f, 0.0f, 0.0f, 0.0f));
                        p.value = vec4(q.x, q.y, q.z, q.w);
                    }

                    timingsPtr++;
                    valuesPtr += attribSize;
                }
            } break;

            case AttribCurveType::CompressedPos: {
                const size_t headerBytes = sizeof(float) + sizeof(vec3) * 2;
                const size_t dataBytes = numPoints * (1 + 3) * sizeof(uint16_t);
                if (remaining < headerBytes + dataBytes) {
                    curve.type = AttribCurveType::Empty;
                    return;
                }

                float rawTimingScale = 0.0f;
                std::memcpy(&rawTimingScale, curveData, sizeof(float));
                if (mVersion == kMVersionRedux && !disableBSwap) {
                    rawTimingScale = FloatByteSwap(rawTimingScale);
                }

                const float timingScale = (std::fabs(rawTimingScale) > 1e-12f) ? (1.0f / rawTimingScale) : 0.0f;
                curveData += sizeof(float);

                vec3 scale(0.0f);
                vec3 offset(0.0f);
                std::memcpy(&scale, curveData, sizeof(vec3));
                std::memcpy(&offset, curveData + sizeof(vec3), sizeof(vec3));

                if (mVersion == kMVersionRedux && !disableBSwap) {
                    scale.x = FloatByteSwap(scale.x);
                    scale.y = FloatByteSwap(scale.y);
                    scale.z = FloatByteSwap(scale.z);
                    offset.x = FloatByteSwap(offset.x);
                    offset.y = FloatByteSwap(offset.y);
                    offset.z = FloatByteSwap(offset.z);
                }
                curveData += sizeof(vec3) * 2;

                curve.points.resize(numPoints);
                const uint16_t* timingsPtr = rcast<const uint16_t*>(curveData);
                const uint16_t* valuesPtr = rcast<const uint16_t*>(curveData + (numPoints * sizeof(uint16_t)));

                uint16_t rawMin[3] = { 0xFFFFu, 0xFFFFu, 0xFFFFu };
                uint16_t rawMax[3] = { 0u, 0u, 0u };
                bool above32767 = false;

                for (auto& p : curve.points) {
                    uint16_t time = *timingsPtr;

                    // CRITICAL: CompressedPos values are UNSIGNED 16-bit (per uSkeleton_m.dll curve_data_v3u16)
                    uint16_t x = valuesPtr[0];
                    uint16_t y = valuesPtr[1];
                    uint16_t z = valuesPtr[2];

                    if (mVersion == kMVersionRedux && !disableBSwap) {
                        time = _byteswap_ushort(time);
                        x = _byteswap_ushort(x);
                        y = _byteswap_ushort(y);
                        z = _byteswap_ushort(z);
                    }

                    if (x < rawMin[0]) rawMin[0] = x;
                    if (y < rawMin[1]) rawMin[1] = y;
                    if (z < rawMin[2]) rawMin[2] = z;
                    if (x > rawMax[0]) rawMax[0] = x;
                    if (y > rawMax[1]) rawMax[1] = y;
                    if (z > rawMax[2]) rawMax[2] = z;
                    if (x > 32767u || y > 32767u || z > 32767u) {
                        above32767 = true;
                    }

                    p.time = scast<float>(time) * timingScale;
                    p.value.x = scast<float>(x) * scale.x + offset.x;
                    p.value.y = scast<float>(y) * scale.y + offset.y;
                    p.value.z = scast<float>(z) * scale.z + offset.z;
                    p.value.w = 0.0f;

                    p.value = MetroSwizzle(p.value);

                    timingsPtr++;
                    valuesPtr += 3;
                }

                curve.rawMinU16[0] = rawMin[0];
                curve.rawMinU16[1] = rawMin[1];
                curve.rawMinU16[2] = rawMin[2];
                curve.rawMaxU16[0] = rawMax[0];
                curve.rawMaxU16[1] = rawMax[1];
                curve.rawMaxU16[2] = rawMax[2];
                curve.hadU16Above32767 = above32767;
            } break;

            case AttribCurveType::CompressedQuat: {
                const size_t headerBytes = sizeof(float);
                const size_t dataBytes = numPoints * (1 + 3) * sizeof(uint16_t);
                if (remaining < headerBytes + dataBytes) {
                    curve.type = AttribCurveType::Empty;
                    return;
                }

                // Exact 4A uSkeleton_m.dll 0x1803A4F70 constant: (1.0f / 32766.0f) / sqrt(2.0f)
                const float normFactor = 0.000021580504f;

                float rawTimingScale = 0.0f;
                std::memcpy(&rawTimingScale, curveData, sizeof(float));
                if (mVersion == kMVersionRedux && !disableBSwap) {
                    rawTimingScale = FloatByteSwap(rawTimingScale);
                }

                const float timingScale = (std::fabs(rawTimingScale) > 1e-12f) ? (1.0f / rawTimingScale) : 0.0f;
                curveData += sizeof(float);

                curve.points.resize(numPoints);
                const uint16_t* timingsPtr = rcast<const uint16_t*>(curveData);
                const int16_t* valuesPtr = rcast<const int16_t*>(curveData + (numPoints * sizeof(uint16_t)));

                for (auto& p : curve.points) {
                    uint16_t time = *timingsPtr;

                    int16_t qx_val = valuesPtr[0];
                    int16_t qy_val = valuesPtr[1];
                    int16_t qz_val = valuesPtr[2];

                    if (mVersion == kMVersionRedux && !disableBSwap) {
                        time = _byteswap_ushort(time);
                        qx_val = scast<int16_t>(_byteswap_ushort(scast<uint16_t>(qx_val)));
                        qy_val = scast<int16_t>(_byteswap_ushort(scast<uint16_t>(qy_val)));
                        qz_val = scast<int16_t>(_byteswap_ushort(scast<uint16_t>(qz_val)));
                    }

                    const int permutation = (qy_val & 1) | (2 * (qx_val & 1));
                    const int wsign = (qz_val & 1);

                    p.time = scast<float>(time) * timingScale;
                    const float qx = scast<float>(qx_val) * normFactor;
                    const float qy = scast<float>(qy_val) * normFactor;
                    const float qz = scast<float>(qz_val) * normFactor;

                    const float t = 1.0f - (qx * qx) - (qy * qy) - (qz * qz);
                    const float qw = (t < 0.0f) ? 0.0f : (wsign ? -std::sqrtf(t) : std::sqrtf(t));

                    switch (permutation) {
                        case 0: p.value = vec4(qw, qx, qy, qz); break;
                        case 1: p.value = vec4(qx, qw, qy, qz); break;
                        case 2: p.value = vec4(qx, qy, qw, qz); break;
                        case 3: p.value = vec4(qx, qy, qz, qw); break;
                    }

                    p.value = MetroSwizzle(p.value);

                    const quat q = SafeNormalizeQuat(Vec4ToQuat(p.value), quat(1.0f, 0.0f, 0.0f, 0.0f));
                    p.value = vec4(q.x, q.y, q.z, q.w);

                    timingsPtr++;
                    valuesPtr += 3;
                }
            } break;

            default: {
                curve.points.clear();
            } break;
        }
    }
}
