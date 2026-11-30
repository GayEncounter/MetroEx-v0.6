#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "AnimationAnalyzer.h"
#include "AppSession.h"
#include "LegacyMotionRepair.h"
#include "SimpleJson.h"
#include "metro/MetroFileSystem.h"
#include "metro/MetroModel.h"
#include "metro/MetroSkeleton.h"
#include "metro/MetroMotion.h"
#include "metro/MetroFaceFX.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <map>
#include <memory>
#include <sstream>

// Compile the entire native analyzer & batch evaluator as pure unmanaged x64 SSE2 machine code
// even when linked into the /clr MetroEX.exe project (10-30x faster than MSIL).
#ifdef _MANAGED
#pragma managed(push, off)
#endif

namespace mex {

namespace {

inline CharString ToLowerAscii(const CharString& s) {
    CharString out = s;
    for (char& c : out) {
        c = scast<char>(std::tolower(scast<unsigned char>(c)));
    }
    return out;
}

inline CharString TrimAscii(const CharString& s) {
    size_t b = 0;
    while (b < s.size() && std::isspace(scast<unsigned char>(s[b]))) {
        ++b;
    }
    size_t e = s.size();
    while (e > b && std::isspace(scast<unsigned char>(s[e - 1]))) {
        --e;
    }
    return s.substr(b, e - b);
}

inline bool TryParseNonNegInt(const CharString& s, int& outVal) {
    if (s.empty()) {
        return false;
    }
    for (char c : s) {
        if (!std::isdigit(scast<unsigned char>(c))) {
            return false;
        }
    }
    char* endPtr = nullptr;
    const long v = std::strtol(s.c_str(), &endPtr, 10);
    if (!endPtr || *endPtr != '\0' || v < 0) {
        return false;
    }
    outVal = scast<int>(v);
    return true;
}

inline bool IsClothOrPropBoneName(const CharString& name) {
    const CharString low = ToLowerAscii(name);
    static const char* const kNeedles[] = {
        "plash", "cloth", "coat", "cloak", "cape", "skirt", "scarf",
        "strap", "bag", "pouch", "holster", "weapon", "knife", "grenade",
        "prop", "item", "attach", "camera", "lamp", "radio", "rope",
        "sling", "belt", "visor", "bandana", "backpack", "sheath",
        "gasmask", "filter", "watch", "equip", "gear", "_mag", "mag_"
    };
    for (const char* needle : kNeedles) {
        if (low.find(needle) != CharString::npos) {
            return true;
        }
    }
    return false;
}

inline bool IsFiniteVec3(const vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

inline bool IsFiniteQuat(const quat& q) {
    return std::isfinite(q.x) && std::isfinite(q.y) && std::isfinite(q.z) && std::isfinite(q.w);
}

inline bool IsFiniteMat4(const mat4& m) {
    const float* p = MatToPtr(m);
    for (size_t i = 0; i < 16; ++i) {
        if (!std::isfinite(p[i])) {
            return false;
        }
    }
    return true;
}

inline quat Vec4ToQuatFast(const vec4& v) {
    return quat(v.w, v.x, v.y, v.z);
}

inline quat SafeNormalizeQuat(const quat& q, const quat& fallback = quat(1.0f, 0.0f, 0.0f, 0.0f)) {
    const float len2 = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    if (len2 > 1e-12f && std::isfinite(len2)) {
        const float invLen = 1.0f / std::sqrtf(len2);
        return quat(q.w * invLen, q.x * invLen, q.y * invLen, q.z * invLen);
    }
    return fallback;
}

inline quat SafeQuatInverse(const quat& q) {
    const float len2 = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    if (len2 <= 1e-12f || !std::isfinite(len2)) {
        return quat(1.0f, 0.0f, 0.0f, 0.0f);
    }
    const float inv = 1.0f / len2;
    return quat(q.w * inv, -q.x * inv, -q.y * inv, -q.z * inv);
}

inline float QuatAngularDiffDeg(const quat& a, const quat& b) {
    auto normD = [](const quat& q, double out[4]) {
        const double len = std::sqrt(double(q.x) * q.x + double(q.y) * q.y + double(q.z) * q.z + double(q.w) * q.w);
        if (len > 1e-15 && std::isfinite(len)) {
            out[0] = q.x / len; out[1] = q.y / len; out[2] = q.z / len; out[3] = q.w / len;
        } else {
            out[0] = 0.0; out[1] = 0.0; out[2] = 0.0; out[3] = 1.0;
        }
    };
    double qa[4], qb[4];
    normD(a, qa);
    normD(b, qb);
    double dm2 = 0.0, dp2 = 0.0;
    for (int i = 0; i < 4; ++i) {
        const double dm = qa[i] - qb[i];
        const double dp = qa[i] + qb[i];
        dm2 += dm * dm;
        dp2 += dp * dp;
    }
    const double nMinus = std::sqrt(dm2);
    const double nPlus = std::sqrt(dp2);
    const double deg = 4.0 * std::atan2((std::min)(nMinus, nPlus), (std::max)(nMinus, nPlus)) * (180.0 / 3.14159265358979323846);
    return std::isfinite(deg) ? scast<float>(deg) : 0.0f;
}

inline vec3 QuatToEulerDeg(const quat& q) {
    const quat qn = SafeNormalizeQuat(q);
    const vec3 e = QuatToEuler(qn);
    return vec3(
        std::isfinite(e.x) ? Rad2Deg(e.x) : 0.0f,
        std::isfinite(e.y) ? Rad2Deg(e.y) : 0.0f,
        std::isfinite(e.z) ? Rad2Deg(e.z) : 0.0f
    );
}

inline vec3 WorldPosOf(const mat4& m) {
    return vec3(m[3].x, m[3].y, m[3].z);
}

inline float DistSqVec3(const vec3& a, const vec3& b) {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    const float dz = a.z - b.z;
    return dx * dx + dy * dy + dz * dz;
}

inline mat4 ComposeLocalTransformFast(const vec3& pos, const quat& rot, const vec3& scale) {
    mat4 m = MatFromQuat(rot);
    if (scale.x != 1.0f || scale.y != 1.0f || scale.z != 1.0f) {
        m[0] *= scale.x;
        m[1] *= scale.y;
        m[2] *= scale.z;
    }
    m[3] = vec4(pos, 1.0f);
    return m;
}

// ---------------------------------------------------------------------------
// Exact native 4A quadratic B-spline evaluator with O(1) monotonic knot cursor
// Bit-for-bit equivalent to MetroMotion.cpp EvaluateVec3Curve / EvaluateQuatCurve
// ---------------------------------------------------------------------------
inline void AlignQuaternions3Fast(vec4& q0, vec4& q1, vec4& q2) {
    const float d01 = q0.x * q1.x + q0.y * q1.y + q0.z * q1.z + q0.w * q1.w;
    if (d01 < 0.0f) {
        q1 = -q1;
    }
    const float d12 = q1.x * q2.x + q1.y * q2.y + q1.z * q2.z + q1.w * q2.w;
    if (d12 < 0.0f) {
        q2 = -q2;
    }
}

inline size_t ClampKnotIdxFast(int idx, int n) {
    if (idx <= 0) return 0;
    if (idx >= n) return scast<size_t>(n - 1);
    return scast<size_t>(idx);
}

inline int AdvanceKnotCursor(const AttributeCurve::AttribPoint* pts, size_t n, float timeSec, size_t& cursor) {
    if (cursor > 0 && cursor <= n && pts[cursor - 1].time > timeSec) {
        cursor = 0;
    }
    while (cursor < n && pts[cursor].time <= timeSec) {
        ++cursor;
    }
    return (cursor >= n) ? scast<int>(n - 1) : scast<int>(cursor);
}

inline void ComputeQuadraticBSplineWeightsFast(const float kt[4], float t, float& w0, float& w1, float& w2) {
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

inline vec3 EvalVec3CurveCursor(const AttributeCurve* curve, float timeSec, const vec3& defaultVal, size_t& cursor) {
    if (!curve || curve->IsEmpty()) {
        return defaultVal;
    }
    const auto& pts = curve->points;
    const size_t n = pts.size();
    if (curve->type == AttribCurveType::OneValue || n == 1) {
        const vec4& v = pts[0].value;
        return vec3(v.x, v.y, v.z);
    }
    const AttributeCurve::AttribPoint* p = pts.data();
    if (timeSec <= p[0].time) {
        return vec3(p[0].value.x, p[0].value.y, p[0].value.z);
    }
    if (timeSec >= p[n - 1].time) {
        return vec3(p[n - 1].value.x, p[n - 1].value.y, p[n - 1].value.z);
    }
    const int knot = AdvanceKnotCursor(p, n, timeSec, cursor);
    if (knot <= 0) {
        return vec3(p[0].value.x, p[0].value.y, p[0].value.z);
    }
    if (curve->degree >= 2 && n >= 3) {
        const int ni = scast<int>(n);
        const size_t i0 = ClampKnotIdxFast(knot - 2, ni);
        const size_t i1 = ClampKnotIdxFast(knot - 1, ni);
        const size_t i2 = ClampKnotIdxFast(knot,     ni);
        const size_t i3 = ClampKnotIdxFast(knot + 1, ni);

        const float kt[4] = { p[i0].time, p[i1].time, p[i2].time, p[i3].time };
        float w0 = 0.0f, w1 = 1.0f, w2 = 0.0f;
        ComputeQuadraticBSplineWeightsFast(kt, timeSec, w0, w1, w2);

        const vec4& p0 = p[i0].value;
        const vec4& p1 = p[i1].value;
        const vec4& p2 = p[i2].value;
        return vec3(
            w0 * p0.x + w1 * p1.x + w2 * p2.x,
            w0 * p0.y + w1 * p1.y + w2 * p2.y,
            w0 * p0.z + w1 * p1.z + w2 * p2.z
        );
    }

    const size_t idxB = scast<size_t>(knot);
    const size_t idxA = idxB - 1;
    const float span = p[idxB].time - p[idxA].time;
    const float alpha = (span > 1e-7f) ? Clamp((timeSec - p[idxA].time) / span, 0.0f, 1.0f) : 0.0f;
    return Lerp(vec3(p[idxA].value.x, p[idxA].value.y, p[idxA].value.z),
                vec3(p[idxB].value.x, p[idxB].value.y, p[idxB].value.z),
                alpha);
}

inline quat EvalQuatCurveCursor(const AttributeCurve* curve, float timeSec, const quat& defaultVal, size_t& cursor) {
    if (!curve || curve->IsEmpty()) {
        return defaultVal;
    }
    const auto& pts = curve->points;
    const size_t n = pts.size();
    if (curve->type == AttribCurveType::OneValue || n == 1) {
        return SafeNormalizeQuat(Vec4ToQuatFast(pts[0].value), defaultVal);
    }
    const AttributeCurve::AttribPoint* p = pts.data();
    if (timeSec <= p[0].time) {
        return SafeNormalizeQuat(Vec4ToQuatFast(p[0].value), defaultVal);
    }
    if (timeSec >= p[n - 1].time) {
        return SafeNormalizeQuat(Vec4ToQuatFast(p[n - 1].value), defaultVal);
    }
    const int knot = AdvanceKnotCursor(p, n, timeSec, cursor);
    if (knot <= 0) {
        return SafeNormalizeQuat(Vec4ToQuatFast(p[0].value), defaultVal);
    }
    if (curve->degree >= 2 && n >= 3) {
        const int ni = scast<int>(n);
        const size_t i0 = ClampKnotIdxFast(knot - 2, ni);
        const size_t i1 = ClampKnotIdxFast(knot - 1, ni);
        const size_t i2 = ClampKnotIdxFast(knot,     ni);
        const size_t i3 = ClampKnotIdxFast(knot + 1, ni);

        const float kt[4] = { p[i0].time, p[i1].time, p[i2].time, p[i3].time };
        float w0 = 0.0f, w1 = 1.0f, w2 = 0.0f;
        ComputeQuadraticBSplineWeightsFast(kt, timeSec, w0, w1, w2);

        vec4 q0 = p[i0].value;
        vec4 q1 = p[i1].value;
        vec4 q2 = p[i2].value;
        AlignQuaternions3Fast(q0, q1, q2);

        const vec4 blended(
            w0 * q0.x + w1 * q1.x + w2 * q2.x,
            w0 * q0.y + w1 * q1.y + w2 * q2.y,
            w0 * q0.z + w1 * q1.z + w2 * q2.z,
            w0 * q0.w + w1 * q1.w + w2 * q2.w
        );
        return SafeNormalizeQuat(Vec4ToQuatFast(blended), SafeNormalizeQuat(Vec4ToQuatFast(q1), defaultVal));
    }

    const size_t idxB = scast<size_t>(knot);
    const size_t idxA = idxB - 1;
    const float span = p[idxB].time - p[idxA].time;
    const float alpha = (span > 1e-7f) ? Clamp((timeSec - p[idxA].time) / span, 0.0f, 1.0f) : 0.0f;
    quat qA = SafeNormalizeQuat(Vec4ToQuatFast(p[idxA].value), defaultVal);
    quat qB = SafeNormalizeQuat(Vec4ToQuatFast(p[idxB].value), defaultVal);
    if (qA.x * qB.x + qA.y * qB.y + qA.z * qB.z + qA.w * qB.w < 0.0f) {
        qB = -qB;
    }
    return SafeNormalizeQuat(QuatSlerp(qA, qB, alpha), defaultVal);
}

inline vec3 EvalScaleCurveCursor(const AttributeCurve* curve, bool isRedux, float timeSec, size_t& cursor) {
    if (!curve || curve->IsEmpty()) {
        return vec3(1.0f);
    }
    const vec3 sampled = EvalVec3CurveCursor(curve, timeSec, vec3(0.0f), cursor);
    return isRedux ? (vec3(1.0f) + sampled) : sampled;
}

inline const char* CurveTypeToName(AttribCurveType t) {
    switch (t) {
        case AttribCurveType::Invalid:        return "Invalid";
        case AttribCurveType::Uncompressed:   return "Uncompressed";
        case AttribCurveType::OneValue:       return "OneValue";
        case AttribCurveType::Unknown_3:      return "Unknown_3";
        case AttribCurveType::CompressedPos:  return "CompressedPos";
        case AttribCurveType::CompressedQuat: return "CompressedQuat";
        case AttribCurveType::Unknown_6:      return "Unknown_6";
        case AttribCurveType::Empty:          return "Empty";
        default:                              return "Unknown";
    }
}

inline const char* PartitionModeToName(AnimPartitionMode mode) {
    switch (mode) {
        case AnimPartitionMode::AutoEngine:        return "auto";
        case AnimPartitionMode::AllRaw:            return "raw";
        case AnimPartitionMode::DeltaRetargetFace: return "delta_face";
        case AnimPartitionMode::ExplicitPartition: return "explicit";
        default:                                   return "auto";
    }
}

inline void WriteVec3(JsonBuilder& jb, const vec3& v) {
    jb.BeginArray();
    jb.ValueDouble(v.x);
    jb.ValueDouble(v.y);
    jb.ValueDouble(v.z);
    jb.EndArray();
}

inline void WriteQuatXYZW(JsonBuilder& jb, const quat& q) {
    jb.BeginArray();
    jb.ValueDouble(q.x);
    jb.ValueDouble(q.y);
    jb.ValueDouble(q.z);
    jb.ValueDouble(q.w);
    jb.EndArray();
}

inline void WriteCurveMeta(JsonBuilder& jb, const AttributeCurve* curve) {
    jb.BeginObject();
    if (!curve) {
        jb.KVString("type", "Empty");
        jb.KVUInt("degree", 0);
        jb.KVUInt("knots", 0);
        jb.KVBool("hadU16Above32767", false);
    } else {
        jb.KVString("type", CurveTypeToName(curve->type));
        jb.KVUInt("degree", curve->degree);
        jb.KVUInt("knots", curve->points.size());
        jb.KVBool("hadU16Above32767", curve->hadU16Above32767);
    }
    jb.EndObject();
}

inline std::ofstream OpenOutputFileSafe(const CharString& utf8Path, bool& outOpened) {
    outOpened = false;
    if (utf8Path.empty()) {
        return std::ofstream();
    }
    std::error_code ec;
    const fs::path p = fs::u8path(utf8Path);
    if (p.has_parent_path()) {
        fs::create_directories(p.parent_path(), ec);
    }
    std::ofstream ofs(p, std::ios::out | std::ios::trunc | std::ios::binary);
    outOpened = ofs.is_open();
    return ofs;
}

inline CharString FormatFloat(double v, int prec = 4) {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(prec) << v;
    return oss.str();
}

enum class SeverityRank : int {
    None     = 0,
    Info     = 1,
    Warn     = 2,
    Critical = 3
};

inline const char* SeverityToString(SeverityRank s) {
    switch (s) {
        case SeverityRank::Critical: return "CRITICAL";
        case SeverityRank::Warn:     return "WARN";
        case SeverityRank::Info:     return "INFO";
        default:                     return "NONE";
    }
}

struct AnomalyRecord {
    CharString   code;
    SeverityRank severity = SeverityRank::Info;
    int          boneIndex = -1;
    CharString   boneName;
    size_t       frame = 0;
    float        timeSec = 0.0f;
    float        value = 0.0f;
    float        threshold = 0.0f;
    CharString   detail;
};

inline void WriteAnomalyJson(JsonBuilder& jb, const AnomalyRecord& a) {
    jb.BeginObject();
    jb.KVString("code", a.code);
    jb.KVString("severity", SeverityToString(a.severity));
    jb.KVInt("boneIndex", a.boneIndex);
    jb.KVString("boneName", a.boneName);
    jb.KVUInt("frame", a.frame);
    jb.KVDouble("timeSec", a.timeSec);
    jb.KVDouble("value", a.value);
    jb.KVDouble("threshold", a.threshold);
    jb.KVString("detail", a.detail);
    jb.EndObject();
}

struct PerBoneStats {
    float  maxStepDistM = 0.0f;
    float  maxStepSq = 0.0f;
    size_t maxStepFrame = 0;
    float  maxStepTimeSec = 0.0f;
    size_t stepExceedCount = 0;

    float  maxLocalStepM = 0.0f;
    float  maxLocalStepSq = 0.0f;
    size_t maxLocalStepFrame = 0;
    float  maxLocalStepTimeSec = 0.0f;

    float  maxLinVelMps = 0.0f;
    float  maxAngVelDps = 0.0f;
    size_t maxAngVelFrame = 0;

    float  maxLinAccelMps2 = 0.0f;
    size_t maxAccelFrame = 0;
    float  maxAccelTimeSec = 0.0f;
    float  maxLinJerkMps3 = 0.0f;

    float  maxBindDeltaMm = 0.0f;
    size_t maxBindDeltaFrame = 0;
    float  maxBindRotDeg = 0.0f;
    double sumBindDeltaMm = 0.0;
    float  meanBindDeltaMm = 0.0f;

    float  maxSegmentStretchRatio = 0.0f;
    size_t maxStretchFrame = 0;
    float  maxStretchTimeSec = 0.0f;
    size_t stretchExceedCount = 0;

    size_t nanCount = 0;
    size_t firstNanFrame = 0;
    float  firstNanTimeSec = 0.0f;

    size_t quatFlipCount = 0;
    size_t firstQuatFlipFrame = 0;
    float  firstQuatFlipTimeSec = 0.0f;
    float  maxQuatSnapDeg = 0.0f;

    bool   animated = false;
    bool   maskedByPartition = false;
    bool   drivenByProcedural = false;
    bool   hadAnyU16Above32767 = false;
};

struct FrameSummaryRecord {
    size_t     frame = 0;
    float      timeSec = 0.0f;
    vec3       rootPos = vec3(0.0f);
    float      rootStepM = 0.0f;
    float      rootAccelMps2 = 0.0f;
    float      maxBoneStepM = 0.0f;
    int        maxBoneIdx = -1;
    CharString maxBoneName;
};

// Precomputed skeleton topology, names, & bind data (immutable across worker threads)
struct SkeletonAuditCache {
    size_t      numBones = 0;
    size_t      topoOrder[EvaluatedPose::kMaxBones] = {};
    size_t      parentIdx[EvaluatedPose::kMaxBones] = {};
    bool        isRoot[EvaluatedPose::kMaxBones] = {};
    bool        isClothOrProp[EvaluatedPose::kMaxBones] = {};
    BoneSection section[EvaluatedPose::kMaxBones] = {};
    CharString  boneNames[EvaluatedPose::kMaxBones];
    vec3        bindPos[EvaluatedPose::kMaxBones];
    quat        bindRot[EvaluatedPose::kMaxBones];
    mat4        bindLocalMat[EvaluatedPose::kMaxBones];
    vec3        bindWorldPos[EvaluatedPose::kMaxBones];
    float       bindSegLen[EvaluatedPose::kMaxBones] = {};
    float       invBindSegLen[EvaluatedPose::kMaxBones] = {};
    size_t      rootBoneIdx = 0;
    size_t      faceBoneCount = 0;
    int         defaultPartIdx = -1;
    int         headPartIdx = -1;
    const MetroPartition* defaultPart = nullptr;
    const MetroPartition* headPart = nullptr;

    void Build(const MetroSkeleton* skel) {
        numBones = skel ? (std::min)(skel->GetNumBones(), EvaluatedPose::kMaxBones) : 0;
        faceBoneCount = 0;
        rootBoneIdx = 0;
        defaultPartIdx = skel ? skel->FindPartition("default") : -1;
        headPartIdx = skel ? skel->FindPartition("head") : -1;
        defaultPart = (skel && defaultPartIdx >= 0) ? &skel->GetPartition(scast<size_t>(defaultPartIdx)) : nullptr;
        headPart = (skel && headPartIdx >= 0) ? &skel->GetPartition(scast<size_t>(headPartIdx)) : nullptr;

        if (!skel || numBones == 0) {
            return;
        }

        EvaluatedPose bindPose;
        MetroPoseEvaluator::EvaluateBindPose(skel, bindPose);

        bool foundRoot = false;
        for (size_t i = 0; i < numBones; ++i) {
            parentIdx[i] = skel->GetBoneParentIdx(i);
            isRoot[i] = (parentIdx[i] == MetroBone::InvalidIdx || parentIdx[i] >= numBones);
            if (isRoot[i] && !foundRoot) {
                rootBoneIdx = i;
                foundRoot = true;
            }
            section[i] = skel->GetBoneSection(i);
            boneNames[i] = skel->GetBoneName(i);
            isClothOrProp[i] = (section[i] == BoneSection::GearCloth ||
                                section[i] == BoneSection::LocatorsAux ||
                                IsClothOrPropBoneName(boneNames[i]));
            if (section[i] == BoneSection::Face) {
                ++faceBoneCount;
            }
            bindPos[i] = skel->GetBonePosition(i);
            bindRot[i] = skel->GetBoneRotation(i);
            bindLocalMat[i] = ComposeLocalTransformFast(bindPos[i], bindRot[i], vec3(1.0f));
            bindWorldPos[i] = WorldPosOf(bindPose.worldPose[i]);
            bindSegLen[i] = 0.0f;
            invBindSegLen[i] = 0.0f;
        }

        for (size_t i = 0; i < numBones; ++i) {
            if (!isRoot[i]) {
                bindSegLen[i] = Length(bindWorldPos[i] - bindWorldPos[parentIdx[i]]);
                invBindSegLen[i] = (bindSegLen[i] > 1e-6f) ? (1.0f / bindSegLen[i]) : 0.0f;
            }
        }

        // Build cycle-safe topological order once
        uint8_t state[EvaluatedPose::kMaxBones] = {};
        size_t outCount = 0;
        for (size_t start = 0; start < numBones; ++start) {
            if (state[start] == 2) {
                continue;
            }
            size_t chain[EvaluatedPose::kMaxBones];
            size_t chainLen = 0;
            size_t cur = start;
            while (cur != MetroBone::InvalidIdx && cur < numBones && state[cur] == 0 && chainLen < EvaluatedPose::kMaxBones) {
                state[cur] = 1;
                chain[chainLen++] = cur;
                cur = parentIdx[cur];
            }
            for (size_t k = chainLen; k > 0; --k) {
                const size_t idx = chain[k - 1];
                topoOrder[outCount++] = idx;
                state[idx] = 2;
            }
        }
    }
};

struct FastEvalBuffers {
    vec3                  localPos[EvaluatedPose::kMaxBones];
    quat                  localRot[EvaluatedPose::kMaxBones];
    vec3                  localScale[EvaluatedPose::kMaxBones];
    mat4                  localMat[EvaluatedPose::kMaxBones];
    mat4                  worldPose[EvaluatedPose::kMaxBones];
    vec3                  worldPos[EvaluatedPose::kMaxBones];
    vec3                  prevWorldPos[EvaluatedPose::kMaxBones];
    vec3                  prevLocalPos[EvaluatedPose::kMaxBones];
    quat                  prevLocalRot[EvaluatedPose::kMaxBones];
    vec3                  t0Cache[EvaluatedPose::kMaxBones];
    quat                  q0Cache[EvaluatedPose::kMaxBones];
    const AttributeCurve* rotCurve[EvaluatedPose::kMaxBones];
    const AttributeCurve* posCurve[EvaluatedPose::kMaxBones];
    const AttributeCurve* scaleCurve[EvaluatedPose::kMaxBones];
    size_t                rotCursor[EvaluatedPose::kMaxBones];
    size_t                posCursor[EvaluatedPose::kMaxBones];
    size_t                scaleCursor[EvaluatedPose::kMaxBones];
    float                 constBindDeltaMm[EvaluatedPose::kMaxBones];
    bool                  boneMasked[EvaluatedPose::kMaxBones];
    bool                  boneHeadDelta[EvaluatedPose::kMaxBones];
    bool                  boneActiveAnim[EvaluatedPose::kMaxBones];
    bool                  boneDynPos[EvaluatedPose::kMaxBones];
    bool                  boneDynRot[EvaluatedPose::kMaxBones];
    bool                  boneDynScale[EvaluatedPose::kMaxBones];
    bool                  boneDynLocal[EvaluatedPose::kMaxBones];
    bool                  boneWorldDynamic[EvaluatedPose::kMaxBones];
    PerBoneStats          stats[EvaluatedPose::kMaxBones];
};

inline bool IsBoneAnimatedFast(const MetroMotion* mot, size_t boneIdx) {
    if (boneIdx >= 256) return false;
    if (mot->mVersion == MetroMotion::kMVersionRedux) {
        return (boneIdx < 128) && mot->mAffectedBones_Redux.IsPresent(boneIdx) && mot->mHeaderBonesMask.IsPresent(boneIdx);
    }
    return mot->mAffectedBones.IsPresent(boneIdx) && mot->mHeaderBonesMask.IsPresent(boneIdx);
}

inline int ResolveAutoPartitionFast(const SkeletonAuditCache& skelCache, const MetroMotion* mot) {
    if (!skelCache.defaultPart || !skelCache.headPart || !mot) {
        return -1;
    }
    if (MetroModel::IsFacialMotionName(mot->GetName())) {
        return skelCache.headPartIdx;
    }
    const MetroPartition& defaultPart = *skelCache.defaultPart;
    const MetroPartition& headPart = *skelCache.headPart;
    const size_t numBones = (std::min)(skelCache.numBones, mot->mNumBones);

    size_t bodyHits = 0;
    size_t headHits = 0;
    for (size_t i = 0; i < numBones; ++i) {
        if (!IsBoneAnimatedFast(mot, i)) {
            continue;
        }
        const bool hasCurve = (i < mot->mBonesRotations.size() && !mot->mBonesRotations[i].IsEmpty()) ||
                              (i < mot->mBonesPositions.size() && !mot->mBonesPositions[i].IsEmpty()) ||
                              (i < mot->mBonesScales.size() && !mot->mBonesScales[i].IsEmpty());
        if (!hasCurve) {
            continue;
        }
        if (i < defaultPart.infl.size() && defaultPart.infl[i] > 0) {
            ++bodyHits;
        }
        if (i < headPart.infl.size() && headPart.infl[i] > 0) {
            ++headHits;
        }
    }
    if (bodyHits > 0) return skelCache.defaultPartIdx;
    if (headHits > 0) return skelCache.headPartIdx;
    return -1;
}

inline void ResolvePartitionForMotionFast(const MetroSkeleton* skel,
                                          const MetroMotion* mot,
                                          const SkeletonAuditCache& skelCache,
                                          AnimPartitionMode partMode,
                                          int explicitPartIdx,
                                          int& outResolvedPartIdx,
                                          CharString& outResolvedPartName,
                                          const MetroPartition*& outActivePart,
                                          const MetroPartition*& outHeadDeltaPart) {
    outResolvedPartIdx = -1;
    outResolvedPartName = "all";
    outActivePart = nullptr;
    outHeadDeltaPart = nullptr;

    const bool isDeltaMotion = (mot->mFlags & 0x40u) != 0;
    switch (partMode) {
        case AnimPartitionMode::AutoEngine: {
            outResolvedPartIdx = ResolveAutoPartitionFast(skelCache, mot);
            if (outResolvedPartIdx == skelCache.defaultPartIdx && skelCache.defaultPart) {
                outActivePart = skelCache.defaultPart;
                outResolvedPartName = outActivePart->name;
            } else if (outResolvedPartIdx == skelCache.headPartIdx && skelCache.headPart) {
                outActivePart = skelCache.headPart;
                outResolvedPartName = outActivePart->name;
            } else {
                outResolvedPartName = "all";
            }
        } break;

        case AnimPartitionMode::AllRaw: {
            outResolvedPartIdx = -1;
            outResolvedPartName = "raw";
        } break;

        case AnimPartitionMode::DeltaRetargetFace: {
            outResolvedPartIdx = ResolveAutoPartitionFast(skelCache, mot);
            outResolvedPartName = "delta_face";
            if (skelCache.headPart && !isDeltaMotion) {
                outHeadDeltaPart = skelCache.headPart;
            }
        } break;

        case AnimPartitionMode::ExplicitPartition: {
            if (explicitPartIdx >= 0 && scast<size_t>(explicitPartIdx) < skel->GetNumPartitions()) {
                outResolvedPartIdx = explicitPartIdx;
                outActivePart = &skel->GetPartition(scast<size_t>(explicitPartIdx));
                outResolvedPartName = outActivePart->name;
            } else {
                outResolvedPartIdx = -1;
                outResolvedPartName = "all";
            }
        } break;
    }
}

// Inspect raw curve control points once per motion for NaN/Inf, unnormalized quats, U16>32767, and Empty fallbacks
inline void PreScanMotionCurves(const MetroMotion* mot,
                                const SkeletonAuditCache& skelCache,
                                const bool* boneMasked,
                                PerBoneStats* stats,
                                size_t& outEmptyFallbackBones,
                                size_t& outEmptyQCount,
                                size_t& outEmptyTCount,
                                bool& outAnyU16Above32767) {
    outEmptyFallbackBones = 0;
    outEmptyQCount = 0;
    outEmptyTCount = 0;
    outAnyU16Above32767 = false;

    const size_t motBones = mot->mNumBones;
    for (size_t b = 0; b < skelCache.numBones; ++b) {
        if (b >= motBones || !IsBoneAnimatedFast(mot, b)) {
            continue;
        }
        stats[b].animated = true;
        stats[b].maskedByPartition = boneMasked[b];

        const AttributeCurve* rc = (b < mot->mBonesRotations.size()) ? &mot->mBonesRotations[b] : nullptr;
        const AttributeCurve* pc = (b < mot->mBonesPositions.size()) ? &mot->mBonesPositions[b] : nullptr;
        const AttributeCurve* sc = (b < mot->mBonesScales.size()) ? &mot->mBonesScales[b] : nullptr;

        if (rc && rc->hadU16Above32767) { stats[b].hadAnyU16Above32767 = true; outAnyU16Above32767 = true; }
        if (pc && pc->hadU16Above32767) { stats[b].hadAnyU16Above32767 = true; outAnyU16Above32767 = true; }
        if (sc && sc->hadU16Above32767) { stats[b].hadAnyU16Above32767 = true; outAnyU16Above32767 = true; }

        if (!boneMasked[b]) {
            const bool emptyQ = (!rc || rc->IsEmpty());
            const bool emptyT = (!pc || pc->IsEmpty());
            if (emptyQ) ++outEmptyQCount;
            if (emptyT) ++outEmptyTCount;
            if (emptyQ || emptyT) ++outEmptyFallbackBones;
        }

        if (rc && !rc->IsEmpty()) {
            for (const auto& pt : rc->points) {
                if (!std::isfinite(pt.time) || !std::isfinite(pt.value.x) || !std::isfinite(pt.value.y) ||
                    !std::isfinite(pt.value.z) || !std::isfinite(pt.value.w)) {
                    if (stats[b].nanCount == 0) {
                        stats[b].firstNanFrame = 0;
                        stats[b].firstNanTimeSec = 0.0f;
                    }
                    ++stats[b].nanCount;
                } else {
                    const float len2 = pt.value.x * pt.value.x + pt.value.y * pt.value.y +
                                       pt.value.z * pt.value.z + pt.value.w * pt.value.w;
                    if (std::fabs(len2 - 1.0f) > 0.05f) {
                        if (stats[b].quatFlipCount == 0) {
                            stats[b].firstQuatFlipFrame = 0;
                            stats[b].firstQuatFlipTimeSec = std::isfinite(pt.time) ? pt.time : 0.0f;
                        }
                        ++stats[b].quatFlipCount;
                    }
                }
            }
        }
        if (pc && !pc->IsEmpty()) {
            for (const auto& pt : pc->points) {
                if (!std::isfinite(pt.time) || !std::isfinite(pt.value.x) || !std::isfinite(pt.value.y) || !std::isfinite(pt.value.z)) {
                    if (stats[b].nanCount == 0) {
                        stats[b].firstNanFrame = 0;
                        stats[b].firstNanTimeSec = 0.0f;
                    }
                    ++stats[b].nanCount;
                }
            }
        }
        if (sc && !sc->IsEmpty()) {
            for (const auto& pt : sc->points) {
                if (!std::isfinite(pt.time) || !std::isfinite(pt.value.x) || !std::isfinite(pt.value.y) || !std::isfinite(pt.value.z)) {
                    if (stats[b].nanCount == 0) {
                        stats[b].firstNanFrame = 0;
                        stats[b].firstNanTimeSec = 0.0f;
                    }
                    ++stats[b].nanCount;
                }
            }
        }
    }
}

struct MotionAnomalySummary {
    MyArray<AnomalyRecord> anomalies;
    size_t criticalCount = 0;
    size_t warnCount = 0;
    size_t infoCount = 0;
    SeverityRank maxSeverity = SeverityRank::None;
    float maxRootStepM = 0.0f;
    float maxBoneStepM = 0.0f;
    float maxRootAccelMps2 = 0.0f;
    size_t maxRootAccelFrame = 0;
    float maxRootAccelTimeSec = 0.0f;
    float maxRootJerkMps3 = 0.0f;
    float maxRootAngVelDps = 0.0f;
    size_t maxRootAngVelFrame = 0;
    float loopSeamPosMm = 0.0f;
    float loopSeamRotDeg = 0.0f;
    float faceMeanBindDeltaMm = 0.0f;
    size_t emptyFallbackBones = 0;
    bool hadAnyU16Above32767 = false;
};

inline void BuildDeterministicAnomalies(const MetroMotion* mot,
                                        const SkeletonAuditCache& skelCache,
                                        const PerBoneStats* stats,
                                        const AnalysisThresholds& thr,
                                        const CharString& resolvedPartName,
                                        size_t emptyFallbackBones,
                                        size_t emptyQCount,
                                        size_t emptyTCount,
                                        bool hadAnyU16,
                                        MotionAnomalySummary& outSummary) {
    outSummary.anomalies.clear();
    outSummary.criticalCount = 0;
    outSummary.warnCount = 0;
    outSummary.infoCount = 0;
    outSummary.maxSeverity = SeverityRank::None;
    outSummary.maxRootStepM = 0.0f;
    outSummary.maxBoneStepM = 0.0f;
    outSummary.maxRootAccelMps2 = 0.0f;
    outSummary.maxRootAccelFrame = 0;
    outSummary.maxRootAccelTimeSec = 0.0f;
    outSummary.maxRootJerkMps3 = 0.0f;
    outSummary.maxRootAngVelDps = 0.0f;
    outSummary.maxRootAngVelFrame = 0;
    outSummary.faceMeanBindDeltaMm = 0.0f;
    outSummary.emptyFallbackBones = emptyFallbackBones;
    outSummary.hadAnyU16Above32767 = hadAnyU16;

    double faceMeanSum = 0.0;
    size_t faceCount = 0;
    int worstFaceBoneIdx = -1;
    float worstFaceBoneDelta = -1.0f;

    bool hasFlatIdxCorruption = false;
    int flatIdxWorstBone = -1;
    size_t flatIdxWorstFrame = 0;
    float flatIdxWorstTime = 0.0f;
    float flatIdxWorstVal = 0.0f;
    CharString flatIdxDetail;

    const bool hasMaskMismatch = mot->mHasAffectedMaskMismatch;
    const bool isDeltaMotion = (mot->mFlags & 0x40u) != 0;

    for (size_t b = 0; b < skelCache.numBones; ++b) {
        const PerBoneStats& st = stats[b];
        const CharString& bName = skelCache.boneNames[b];

        if (skelCache.isRoot[b]) {
            if (st.maxStepDistM > outSummary.maxRootStepM) {
                outSummary.maxRootStepM = st.maxStepDistM;
            }
            if (st.maxLinAccelMps2 > outSummary.maxRootAccelMps2) {
                outSummary.maxRootAccelMps2 = st.maxLinAccelMps2;
                outSummary.maxRootAccelFrame = st.maxAccelFrame;
                outSummary.maxRootAccelTimeSec = st.maxAccelTimeSec;
            }
            if (st.maxLinJerkMps3 > outSummary.maxRootJerkMps3) {
                outSummary.maxRootJerkMps3 = st.maxLinJerkMps3;
            }
            if (st.maxAngVelDps > outSummary.maxRootAngVelDps) {
                outSummary.maxRootAngVelDps = st.maxAngVelDps;
                outSummary.maxRootAngVelFrame = st.maxAngVelFrame;
            }
        } else {
            if (st.maxStepDistM > outSummary.maxBoneStepM) {
                outSummary.maxBoneStepM = st.maxStepDistM;
            }
        }

        if (skelCache.section[b] == BoneSection::Face) {
            faceMeanSum += st.meanBindDeltaMm;
            ++faceCount;
            if (st.meanBindDeltaMm > worstFaceBoneDelta) {
                worstFaceBoneDelta = st.meanBindDeltaMm;
                worstFaceBoneIdx = scast<int>(b);
            }
        }

        // 1. NAN_INF (CRITICAL)
        if (st.nanCount > 0) {
            AnomalyRecord a;
            a.code = "NAN_INF";
            a.severity = SeverityRank::Critical;
            a.boneIndex = scast<int>(b);
            a.boneName = bName;
            a.frame = st.firstNanFrame;
            a.timeSec = st.firstNanTimeSec;
            a.value = scast<float>(st.nanCount);
            a.threshold = 0.0f;
            a.detail = "Non-finite value(s) detected in curve or transform (count=" + std::to_string(st.nanCount) + ")";
            outSummary.anomalies.push_back(std::move(a));
        }

        // 2. ROOT_TELEPORT (CRITICAL) vs BONE_TELEPORT (WARN / CRITICAL)
        if (skelCache.isRoot[b]) {
            if (st.maxStepDistM > thr.rootTeleportMeters) {
                AnomalyRecord a;
                a.code = "ROOT_TELEPORT";
                a.severity = SeverityRank::Critical;
                a.boneIndex = scast<int>(b);
                a.boneName = bName;
                a.frame = st.maxStepFrame;
                a.timeSec = st.maxStepTimeSec;
                a.value = st.maxStepDistM;
                a.threshold = thr.rootTeleportMeters;
                a.detail = "Root single-step " + FormatFloat(st.maxStepDistM, 4) + "m > " +
                           FormatFloat(thr.rootTeleportMeters, 3) + "m (occurrences=" + std::to_string(st.stepExceedCount) + ")";
                outSummary.anomalies.push_back(std::move(a));
            }
        } else {
            const float critLocalThr = thr.boneTeleportMeters * 2.0f;
            const bool localCritical = (!skelCache.isClothOrProp[b] && st.maxLocalStepM > critLocalThr) ||
                                       (st.maxLocalStepM > 1.5f);
            if (st.maxStepDistM > thr.boneTeleportMeters || localCritical) {
                AnomalyRecord a;
                a.code = "BONE_TELEPORT";
                a.severity = localCritical ? SeverityRank::Critical : SeverityRank::Warn;
                a.boneIndex = scast<int>(b);
                a.boneName = bName;
                a.frame = localCritical ? st.maxLocalStepFrame : st.maxStepFrame;
                a.timeSec = localCritical ? st.maxLocalStepTimeSec : st.maxStepTimeSec;
                a.value = localCritical ? st.maxLocalStepM : st.maxStepDistM;
                a.threshold = localCritical ? critLocalThr : thr.boneTeleportMeters;
                a.detail = "Bone step world=" + FormatFloat(st.maxStepDistM, 4) + "m, local=" +
                           FormatFloat(st.maxLocalStepM, 4) + "m (occurrences=" + std::to_string(st.stepExceedCount) + ")";
                outSummary.anomalies.push_back(std::move(a));
            }
        }

        // 3. EXTREME_STRETCH (WARN)
        if (!skelCache.isRoot[b] && skelCache.bindSegLen[b] > 0.02f && st.maxSegmentStretchRatio > thr.stretchRatioWarn) {
            AnomalyRecord a;
            a.code = "EXTREME_STRETCH";
            a.severity = SeverityRank::Warn;
            a.boneIndex = scast<int>(b);
            a.boneName = bName;
            a.frame = st.maxStretchFrame;
            a.timeSec = st.maxStretchTimeSec;
            a.value = st.maxSegmentStretchRatio;
            a.threshold = thr.stretchRatioWarn;
            a.detail = "Segment length deviation " + FormatFloat(st.maxSegmentStretchRatio * 100.0, 1) +
                       "% (bindLen=" + FormatFloat(skelCache.bindSegLen[b], 4) + "m, occurrences=" +
                       std::to_string(st.stretchExceedCount) + ")";
            outSummary.anomalies.push_back(std::move(a));
        }

        // 4. QUAT_FLIP (WARN)
        if (st.quatFlipCount > 0) {
            AnomalyRecord a;
            a.code = "QUAT_FLIP";
            a.severity = SeverityRank::Warn;
            a.boneIndex = scast<int>(b);
            a.boneName = bName;
            a.frame = st.firstQuatFlipFrame;
            a.timeSec = st.firstQuatFlipTimeSec;
            a.value = (st.maxQuatSnapDeg > 0.0f) ? st.maxQuatSnapDeg : scast<float>(st.quatFlipCount);
            a.threshold = 165.0f;
            a.detail = "Unnormalized quaternion or >165 deg single-step snap (count=" + std::to_string(st.quatFlipCount) +
                       (st.maxQuatSnapDeg > 0.0f ? (", maxSnapDeg=" + FormatFloat(st.maxQuatSnapDeg, 1)) : "") + ")";
            outSummary.anomalies.push_back(std::move(a));
        }

        // 5. Check actual curve explosion when HasAffectedMaskMismatch() is true.
        // Exclude smooth GearCloth/LocatorsAux/RootPelvis/cloth bones (e.g. trenchcoat plash_*) from static offset false positives.
        if (hasMaskMismatch && st.animated && !st.maskedByPartition) {
            const BoneSection sec = skelCache.section[b];
            const bool isCloth = skelCache.isClothOrProp[b];
            const bool isCoreLimbOrTorso = !isCloth &&
                (sec == BoneSection::SpineTorso || sec == BoneSection::Head ||
                 sec == BoneSection::LeftArm || sec == BoneSection::RightArm ||
                 sec == BoneSection::Legs);

            const bool faceExplosion = (sec == BoneSection::Face && st.maxBindDeltaMm > 150.0f);
            const bool coreDetached = (isCoreLimbOrTorso && st.maxBindDeltaMm > 500.0f && st.maxSegmentStretchRatio > 3.0f);
            const bool violentLocalJump = (!skelCache.isRoot[b] && !isCloth && st.maxLocalStepM > thr.boneTeleportMeters * 2.0f) ||
                                          (!skelCache.isRoot[b] && st.maxLocalStepM > 1.5f);

            if (st.nanCount > 0 || faceExplosion || coreDetached || violentLocalJump) {
                const float score = (std::max)(st.maxBindDeltaMm * 0.001f, (std::max)(st.maxLocalStepM, st.maxSegmentStretchRatio));
                if (!hasFlatIdxCorruption || score > flatIdxWorstVal) {
                    hasFlatIdxCorruption = true;
                    flatIdxWorstBone = scast<int>(b);
                    flatIdxWorstFrame = violentLocalJump ? st.maxLocalStepFrame : st.maxBindDeltaFrame;
                    flatIdxWorstTime = st.maxLocalStepTimeSec;
                    flatIdxWorstVal = score;
                    flatIdxDetail = "Affected/header bone mask mismatch with curve explosion on " + bName +
                                    " (maxBindDeltaMm=" + FormatFloat(st.maxBindDeltaMm, 1) +
                                    ", maxLocalStepM=" + FormatFloat(st.maxLocalStepM, 3) +
                                    ", stretchRatio=" + FormatFloat(st.maxSegmentStretchRatio, 2) + ")";
                }
            }
        }
    }

    // 5. FLATIDX_DESYNC (CRITICAL only if actual curve corruption/explosion occurred)
    if (hasFlatIdxCorruption) {
        AnomalyRecord a;
        a.code = "FLATIDX_DESYNC";
        a.severity = SeverityRank::Critical;
        a.boneIndex = flatIdxWorstBone;
        a.boneName = (flatIdxWorstBone >= 0 && scast<size_t>(flatIdxWorstBone) < skelCache.numBones)
            ? skelCache.boneNames[scast<size_t>(flatIdxWorstBone)] : "";
        a.frame = flatIdxWorstFrame;
        a.timeSec = flatIdxWorstTime;
        a.value = flatIdxWorstVal;
        a.threshold = 0.5f;
        a.detail = flatIdxDetail;
        outSummary.anomalies.push_back(std::move(a));
    }

    // 6. FACE_OFFSET_MISMATCH (WARN)
    // Pure head-partition facial clips intentionally animate all bn_* bones; only warn on body/raw/unmasked clips
    // (or extreme >50mm mean face rig collapse even on head clips).
    if (faceCount > 0) {
        outSummary.faceMeanBindDeltaMm = scast<float>(faceMeanSum / scast<double>(faceCount));
        const bool isPureHeadClip = (resolvedPartName == "head");
        const float effectiveFaceThr = isPureHeadClip ? (std::max)(50.0f, thr.faceOffsetWarnMm * 10.0f) : thr.faceOffsetWarnMm;
        if (outSummary.faceMeanBindDeltaMm > effectiveFaceThr) {
            AnomalyRecord a;
            a.code = "FACE_OFFSET_MISMATCH";
            a.severity = SeverityRank::Warn;
            a.boneIndex = worstFaceBoneIdx;
            a.boneName = (worstFaceBoneIdx >= 0 && scast<size_t>(worstFaceBoneIdx) < skelCache.numBones)
                ? skelCache.boneNames[scast<size_t>(worstFaceBoneIdx)] : "";
            a.frame = 0;
            a.timeSec = 0.0f;
            a.value = outSummary.faceMeanBindDeltaMm;
            a.threshold = effectiveFaceThr;
            a.detail = "Mean Face section bind delta " + FormatFloat(outSummary.faceMeanBindDeltaMm, 2) +
                       "mm > " + FormatFloat(effectiveFaceThr, 2) + "mm across " + std::to_string(faceCount) +
                       " face bones (peak=" + FormatFloat(worstFaceBoneDelta, 2) + "mm)";
            outSummary.anomalies.push_back(std::move(a));
        }
    }

    // 7. DELTA_MOTION (INFO)
    if (isDeltaMotion) {
        AnomalyRecord a;
        a.code = "DELTA_MOTION";
        a.severity = SeverityRank::Info;
        a.boneIndex = -1;
        a.boneName = "";
        a.frame = 0;
        a.timeSec = 0.0f;
        a.value = 1.0f;
        a.threshold = 0.0f;
        a.detail = "Motion has fl_delta (0x40) additive blending flag";
        outSummary.anomalies.push_back(std::move(a));
    }

    // 8. EMPTY_CURVE_FALLBACK (INFO)
    if (emptyFallbackBones > 0) {
        AnomalyRecord a;
        a.code = "EMPTY_CURVE_FALLBACK";
        a.severity = SeverityRank::Info;
        a.boneIndex = -1;
        a.boneName = "";
        a.frame = 0;
        a.timeSec = 0.0f;
        a.value = scast<float>(emptyFallbackBones);
        a.threshold = 0.0f;
        a.detail = std::to_string(emptyFallbackBones) + " animated bones fall back to bind pose (emptyQ=" +
                   std::to_string(emptyQCount) + ", emptyT=" + std::to_string(emptyTCount) + ")";
        outSummary.anomalies.push_back(std::move(a));
    }

    // 9. ROOT_ACCEL_SPIKE (INFO) — flags raw mocap/curve root acceleration impulses without inflating WARN/CRITICAL
    if (!isDeltaMotion && thr.rootAccelInfoMps2 > 0.0f && outSummary.maxRootAccelMps2 > thr.rootAccelInfoMps2) {
        AnomalyRecord a;
        a.code = "ROOT_ACCEL_SPIKE";
        a.severity = SeverityRank::Info;
        a.boneIndex = (skelCache.rootBoneIdx < skelCache.numBones) ? scast<int>(skelCache.rootBoneIdx) : 0;
        a.boneName = (skelCache.rootBoneIdx < skelCache.numBones) ? skelCache.boneNames[skelCache.rootBoneIdx] : "";
        a.frame = outSummary.maxRootAccelFrame;
        a.timeSec = outSummary.maxRootAccelTimeSec;
        a.value = outSummary.maxRootAccelMps2;
        a.threshold = thr.rootAccelInfoMps2;
        a.detail = "Root linear acceleration spike " + FormatFloat(outSummary.maxRootAccelMps2, 2) +
                   " m/s^2 > " + FormatFloat(thr.rootAccelInfoMps2, 1) +
                   " m/s^2 (jerk=" + FormatFloat(outSummary.maxRootJerkMps3, 1) + " m/s^3)";
        outSummary.anomalies.push_back(std::move(a));
    }

    // Deterministic sort: CRITICAL -> WARN -> INFO, then value desc, then boneIndex asc, then code asc
    std::sort(outSummary.anomalies.begin(), outSummary.anomalies.end(), [](const AnomalyRecord& lhs, const AnomalyRecord& rhs) {
        if (lhs.severity != rhs.severity) {
            return scast<int>(lhs.severity) > scast<int>(rhs.severity);
        }
        if (lhs.value != rhs.value) {
            return lhs.value > rhs.value;
        }
        if (lhs.boneIndex != rhs.boneIndex) {
            return lhs.boneIndex < rhs.boneIndex;
        }
        return lhs.code < rhs.code;
    });

    for (const AnomalyRecord& a : outSummary.anomalies) {
        if (a.severity == SeverityRank::Critical) {
            ++outSummary.criticalCount;
        } else if (a.severity == SeverityRank::Warn) {
            ++outSummary.warnCount;
        } else if (a.severity == SeverityRank::Info) {
            ++outSummary.infoCount;
        }
        if (scast<int>(a.severity) > scast<int>(outSummary.maxSeverity)) {
            outSummary.maxSeverity = a.severity;
        }
    }
}

inline bool LoadTempModelIfNeeded(MetroModel* loadedModel,
                                  MyHandle modelHandle,
                                  std::unique_ptr<MetroModel>& tempModel,
                                  MetroModel*& outMdl) {
    outMdl = loadedModel;
    if (!outMdl && modelHandle != kInvalidHandle) {
        MemStream stream = MetroFileSystem::Get().OpenFileStream(modelHandle);
        if (stream) {
            tempModel = std::make_unique<MetroModel>();
            if (tempModel->LoadFromData(stream, modelHandle)) {
                outMdl = tempModel.get();
            } else {
                tempModel.reset();
            }
        }
    }
    return outMdl != nullptr;
}

inline const MetroMotion* LoadMotionStackOrFallback(MetroModel* mdl,
                                                    size_t motionIdx,
                                                    std::unique_ptr<MetroMotion>& localOwner) {
    if (!mdl || motionIdx >= mdl->GetNumMotions()) {
        return nullptr;
    }
    const MyHandle h = mdl->GetMotionFileHandle(motionIdx);
    if (h != kInvalidHandle) {
        const MetroFileSystem& mfs = MetroFileSystem::Get();
        const bool fromOverlay = mfs.IsPatchOverlayEnabled() && mfs.HasPatchedFile(h);
        MemStream stream = mfs.OpenFileStream(h);
        if (stream) {
            localOwner = std::make_unique<MetroMotion>(mdl->GetMotionName(motionIdx));
            if (localOwner->LoadFromData(stream)) {
                localOwner->SetLoadedFromPatchOverlay(fromOverlay);
                return localOwner.get();
            }
            localOwner.reset();
            return nullptr;
        }
    }
    return mdl->GetMotion(motionIdx);
}

inline bool BoneMatchesFilter(const CharString& filterLower, int filterInt, bool filterIsInt, size_t boneIdx, const CharString& boneName) {
    if (filterLower.empty()) {
        return true;
    }
    if (filterIsInt && scast<int>(boneIdx) == filterInt) {
        return true;
    }
    return ToLowerAscii(boneName).find(filterLower) != CharString::npos;
}

struct AuditedMotionEntry {
    bool                   loaded = false;
    size_t                 motionIndex = 0;
    CharString             motionName;
    CharString             motionPath;
    size_t                 numFrames = 0;
    float                  durationSeconds = 0.0f;
    CharString             resolvedPartition;
    bool                   isDeltaMotion = false;
    bool                   hasAffectedMaskMismatch = false;
    MotionGeneration       generation = MotionGeneration::Unknown;
    bool                   isPatched = false;
    SeverityRank           maxSeverity = SeverityRank::None;
    size_t                 criticalCount = 0;
    size_t                 warnCount = 0;
    size_t                 infoCount = 0;
    float                  maxRootStepM = 0.0f;
    float                  maxBoneStepM = 0.0f;
    float                  faceMeanBindDeltaMm = 0.0f;
    StringArray            anomalyCodes;
    MyArray<AnomalyRecord> allAnomalies;
};

struct BatchAuditSharedCtx {
    MetroModel*                mdl = nullptr;
    const MetroSkeleton*       skel = nullptr;
    const SkeletonAuditCache*  skelCache = nullptr;
    const MetroFileSystem*     mfs = nullptr;
    const BatchAuditOptions*   opts = nullptr;
    const MyArray<size_t>*     matchedIndices = nullptr;
    size_t                     startIdx = 0;
    size_t                     count = 0;
    float                      fps = 30.0f;
    volatile LONG64            nextSlot = 0;
    CRITICAL_SECTION           fallbackMotionCs;
    MyArray<AuditedMotionEntry>* slots = nullptr;
};

static void AuditSingleMotionFast(const BatchAuditSharedCtx& ctx,
                                  size_t motionIdx,
                                  FastEvalBuffers* buf,
                                  AuditedMotionEntry& outEntry) {
    outEntry.motionIndex = motionIdx;
    outEntry.motionName = ctx.mdl->GetMotionName(motionIdx);
    outEntry.motionPath = ctx.mdl->GetMotionPath(motionIdx);

    const MyHandle motHandle = ctx.mdl->GetMotionFileHandle(motionIdx);

    // CRITICAL MEMORY RULE: never call mdl->GetMotion(motionIdx) when VFS handle is available!
    MetroMotion localMot(outEntry.motionName);
    const MetroMotion* mot = nullptr;
    if (motHandle != kInvalidHandle) {
        MemStream stream = ctx.mfs->OpenFileStream(motHandle);
        if (stream && localMot.LoadFromData(stream)) {
            mot = &localMot;
        }
    } else {
        ::EnterCriticalSection(const_cast<CRITICAL_SECTION*>(&ctx.fallbackMotionCs));
        mot = ctx.mdl->GetMotion(motionIdx);
        ::LeaveCriticalSection(const_cast<CRITICAL_SECTION*>(&ctx.fallbackMotionCs));
    }

    if (!mot) {
        outEntry.loaded = false;
        return;
    }
    outEntry.loaded = true;

    const SkeletonAuditCache& skelCache = *ctx.skelCache;
    const BatchAuditOptions& opts = *ctx.opts;
    const size_t numBones = skelCache.numBones;
    const size_t motBones = mot->mNumBones;
    const bool isDeltaMotion = (mot->mFlags & 0x40u) != 0;
    const bool isRedux = (mot->mVersion == MetroMotion::kMVersionRedux);

    int resolvedPartIdx = -1;
    CharString resolvedPartName = "all";
    const MetroPartition* activePart = nullptr;
    const MetroPartition* headDeltaPart = nullptr;
    ResolvePartitionForMotionFast(ctx.skel, mot, skelCache, opts.partitionMode, opts.explicitPartitionIdx,
                                  resolvedPartIdx, resolvedPartName, activePart, headDeltaPart);

    bool hasAnyScaleCurve = false;

    for (size_t ti = 0; ti < numBones; ++ti) {
        const size_t b = skelCache.topoOrder[ti];
        buf->stats[b] = PerBoneStats();
        buf->boneMasked[b] = false;
        buf->boneHeadDelta[b] = false;
        buf->boneActiveAnim[b] = false;
        buf->boneDynPos[b] = false;
        buf->boneDynRot[b] = false;
        buf->boneDynScale[b] = false;
        buf->boneDynLocal[b] = false;
        buf->rotCurve[b] = nullptr;
        buf->posCurve[b] = nullptr;
        buf->scaleCurve[b] = nullptr;
        buf->rotCursor[b] = 0;
        buf->posCursor[b] = 0;
        buf->scaleCursor[b] = 0;
        buf->constBindDeltaMm[b] = 0.0f;

        if (b < motBones && IsBoneAnimatedFast(mot, b)) {
            if (activePart) {
                const bool allowed = (b < activePart->infl.size()) ? (activePart->infl[b] > 0) : true;
                if (!allowed) {
                    buf->boneMasked[b] = true;
                }
            }
            if (!buf->boneMasked[b]) {
                buf->boneActiveAnim[b] = true;
                const AttributeCurve* rc = (b < mot->mBonesRotations.size()) ? &mot->mBonesRotations[b] : nullptr;
                const AttributeCurve* pc = (b < mot->mBonesPositions.size()) ? &mot->mBonesPositions[b] : nullptr;
                const AttributeCurve* sc = (b < mot->mBonesScales.size()) ? &mot->mBonesScales[b] : nullptr;
                buf->rotCurve[b] = (rc && !rc->IsEmpty()) ? rc : nullptr;
                buf->posCurve[b] = (pc && !pc->IsEmpty()) ? pc : nullptr;
                buf->scaleCurve[b] = (sc && !sc->IsEmpty()) ? sc : nullptr;

                if (buf->scaleCurve[b] != nullptr) {
                    hasAnyScaleCurve = true;
                }

                buf->boneDynRot[b] = (buf->rotCurve[b] != nullptr &&
                                      buf->rotCurve[b]->type != AttribCurveType::OneValue &&
                                      buf->rotCurve[b]->points.size() > 1);
                buf->boneDynPos[b] = (buf->posCurve[b] != nullptr &&
                                      buf->posCurve[b]->type != AttribCurveType::OneValue &&
                                      buf->posCurve[b]->points.size() > 1);
                buf->boneDynScale[b] = (buf->scaleCurve[b] != nullptr &&
                                        buf->scaleCurve[b]->type != AttribCurveType::OneValue &&
                                        buf->scaleCurve[b]->points.size() > 1);
                buf->boneDynLocal[b] = buf->boneDynRot[b] || buf->boneDynPos[b] || buf->boneDynScale[b];

                if (headDeltaPart && b < headDeltaPart->infl.size() && headDeltaPart->infl[b] > 0) {
                    buf->boneHeadDelta[b] = true;
                    size_t tmpCurP = 0;
                    size_t tmpCurQ = 0;
                    buf->t0Cache[b] = EvalVec3CurveCursor(buf->posCurve[b], 0.0f, skelCache.bindPos[b], tmpCurP);
                    buf->q0Cache[b] = SafeQuatInverse(EvalQuatCurveCursor(buf->rotCurve[b], 0.0f, skelCache.bindRot[b], tmpCurQ));
                }
            }
        }

        buf->boneWorldDynamic[b] = buf->boneDynLocal[b] ||
                                   (!skelCache.isRoot[b] && buf->boneWorldDynamic[skelCache.parentIdx[b]]);
    }

    size_t emptyFallbackBones = 0;
    size_t emptyQCount = 0;
    size_t emptyTCount = 0;
    bool hadAnyU16 = false;
    PreScanMotionCurves(mot, skelCache, buf->boneMasked, buf->stats, emptyFallbackBones, emptyQCount, emptyTCount, hadAnyU16);

    const float duration = mot->GetMotionTimeInSeconds();
    const size_t numSamples = (duration > 1e-6f)
        ? (std::max)(scast<size_t>(1), scast<size_t>(std::lround(scast<double>(duration) * scast<double>(ctx.fps))))
        : scast<size_t>(0);
    const size_t totalSampledFrames = numSamples + 1;
    const float dt = (numSamples > 0) ? (duration / scast<float>(numSamples)) : (1.0f / ctx.fps);

    const float rootThrSq = opts.thresholds.rootTeleportMeters * opts.thresholds.rootTeleportMeters;
    const float boneThrSq = opts.thresholds.boneTeleportMeters * opts.thresholds.boneTeleportMeters;
    const float critLocalThrSq = (opts.thresholds.boneTeleportMeters * 2.0f) * (opts.thresholds.boneTeleportMeters * 2.0f);

    // Frame 0: evaluate ALL bones, cache static/OneValue local transforms and bind deltas
    for (size_t ti = 0; ti < numBones; ++ti) {
        const size_t b = skelCache.topoOrder[ti];
        if (buf->boneActiveAnim[b]) {
            if (isDeltaMotion) {
                const quat deltaQ = EvalQuatCurveCursor(buf->rotCurve[b], 0.0f, quat(1.0f, 0.0f, 0.0f, 0.0f), buf->rotCursor[b]);
                const vec3 deltaT = EvalVec3CurveCursor(buf->posCurve[b], 0.0f, vec3(0.0f), buf->posCursor[b]);
                const vec3 scale  = EvalScaleCurveCursor(buf->scaleCurve[b], isRedux, 0.0f, buf->scaleCursor[b]);
                buf->localPos[b] = skelCache.bindPos[b] + deltaT;
                buf->localRot[b] = SafeNormalizeQuat(skelCache.bindRot[b] * deltaQ, skelCache.bindRot[b]);
                buf->localScale[b] = scale;
            } else if (buf->boneHeadDelta[b]) {
                // At t=0: (t0 - t0) = 0, inv(q0) * q0 = identity
                buf->localPos[b] = skelCache.bindPos[b];
                buf->localRot[b] = skelCache.bindRot[b];
                buf->localScale[b] = EvalScaleCurveCursor(buf->scaleCurve[b], isRedux, 0.0f, buf->scaleCursor[b]);
            } else {
                buf->localPos[b] = EvalVec3CurveCursor(buf->posCurve[b], 0.0f, skelCache.bindPos[b], buf->posCursor[b]);
                buf->localRot[b] = EvalQuatCurveCursor(buf->rotCurve[b], 0.0f, skelCache.bindRot[b], buf->rotCursor[b]);
                buf->localScale[b] = EvalScaleCurveCursor(buf->scaleCurve[b], isRedux, 0.0f, buf->scaleCursor[b]);
            }
            buf->localMat[b] = ComposeLocalTransformFast(buf->localPos[b], buf->localRot[b], buf->localScale[b]);
        } else {
            buf->localPos[b] = skelCache.bindPos[b];
            buf->localRot[b] = skelCache.bindRot[b];
            buf->localScale[b] = vec3(1.0f);
            buf->localMat[b] = skelCache.bindLocalMat[b];
        }

        if (skelCache.isRoot[b]) {
            buf->worldPose[b] = buf->localMat[b];
        } else {
            buf->worldPose[b] = buf->worldPose[skelCache.parentIdx[b]] * buf->localMat[b];
        }
        buf->worldPos[b] = WorldPosOf(buf->worldPose[b]);

        PerBoneStats& st = buf->stats[b];
        const bool finiteNow = IsFiniteVec3(buf->localPos[b]) &&
                               IsFiniteQuat(buf->localRot[b]) &&
                               IsFiniteVec3(buf->localScale[b]) &&
                               IsFiniteVec3(buf->worldPos[b]);
        if (!finiteNow) {
            if (st.nanCount == 0) {
                st.firstNanFrame = 0;
                st.firstNanTimeSec = 0.0f;
            }
            ++st.nanCount;
        } else {
            const float bdMm = buf->boneActiveAnim[b]
                ? (Length(buf->localPos[b] - skelCache.bindPos[b]) * 1000.0f)
                : 0.0f;
            buf->constBindDeltaMm[b] = bdMm;
            st.maxBindDeltaMm = bdMm;
            st.maxBindDeltaFrame = 0;
            st.sumBindDeltaMm = buf->boneDynPos[b] ? scast<double>(bdMm) : (scast<double>(bdMm) * scast<double>(totalSampledFrames));

            if (!skelCache.isRoot[b] && skelCache.bindSegLen[b] > 0.02f) {
                const float curLen = Length(buf->worldPos[b] - buf->worldPos[skelCache.parentIdx[b]]);
                const float ratio = std::fabs(curLen - skelCache.bindSegLen[b]) * skelCache.invBindSegLen[b];
                if (ratio > st.maxSegmentStretchRatio) {
                    st.maxSegmentStretchRatio = ratio;
                    st.maxStretchFrame = 0;
                    st.maxStretchTimeSec = 0.0f;
                }
                if (ratio > opts.thresholds.stretchRatioWarn) {
                    st.stretchExceedCount = (!buf->boneDynPos[b] && !hasAnyScaleCurve) ? totalSampledFrames : 1;
                }
            }
        }

        buf->prevWorldPos[b] = buf->worldPos[b];
        buf->prevLocalPos[b] = buf->localPos[b];
        buf->prevLocalRot[b] = buf->localRot[b];
    }

    // Frames 1..numSamples: tight native loop touching ONLY dynamic bones!
    for (size_t f = 1; f <= numSamples; ++f) {
        const float timeSec = (std::min)(duration, scast<float>(f) * dt);

        for (size_t ti = 0; ti < numBones; ++ti) {
            const size_t b = skelCache.topoOrder[ti];
            if (!buf->boneWorldDynamic[b]) {
                continue;
            }

            if (buf->boneDynLocal[b]) {
                if (isDeltaMotion) {
                    if (buf->boneDynPos[b]) {
                        buf->localPos[b] = skelCache.bindPos[b] + EvalVec3CurveCursor(buf->posCurve[b], timeSec, vec3(0.0f), buf->posCursor[b]);
                    }
                    if (buf->boneDynRot[b]) {
                        const quat deltaQ = EvalQuatCurveCursor(buf->rotCurve[b], timeSec, quat(1.0f, 0.0f, 0.0f, 0.0f), buf->rotCursor[b]);
                        buf->localRot[b] = SafeNormalizeQuat(skelCache.bindRot[b] * deltaQ, skelCache.bindRot[b]);
                    }
                    if (buf->boneDynScale[b]) {
                        buf->localScale[b] = EvalScaleCurveCursor(buf->scaleCurve[b], isRedux, timeSec, buf->scaleCursor[b]);
                    }
                } else if (buf->boneHeadDelta[b]) {
                    if (buf->boneDynPos[b]) {
                        const vec3 tCur = EvalVec3CurveCursor(buf->posCurve[b], timeSec, skelCache.bindPos[b], buf->posCursor[b]);
                        buf->localPos[b] = skelCache.bindPos[b] + (tCur - buf->t0Cache[b]);
                    }
                    if (buf->boneDynRot[b]) {
                        const quat qCur = EvalQuatCurveCursor(buf->rotCurve[b], timeSec, skelCache.bindRot[b], buf->rotCursor[b]);
                        buf->localRot[b] = SafeNormalizeQuat(skelCache.bindRot[b] * (buf->q0Cache[b] * qCur), skelCache.bindRot[b]);
                    }
                    if (buf->boneDynScale[b]) {
                        buf->localScale[b] = EvalScaleCurveCursor(buf->scaleCurve[b], isRedux, timeSec, buf->scaleCursor[b]);
                    }
                } else {
                    if (buf->boneDynPos[b]) {
                        buf->localPos[b] = EvalVec3CurveCursor(buf->posCurve[b], timeSec, skelCache.bindPos[b], buf->posCursor[b]);
                    }
                    if (buf->boneDynRot[b]) {
                        buf->localRot[b] = EvalQuatCurveCursor(buf->rotCurve[b], timeSec, skelCache.bindRot[b], buf->rotCursor[b]);
                    }
                    if (buf->boneDynScale[b]) {
                        buf->localScale[b] = EvalScaleCurveCursor(buf->scaleCurve[b], isRedux, timeSec, buf->scaleCursor[b]);
                    }
                }
                buf->localMat[b] = ComposeLocalTransformFast(buf->localPos[b], buf->localRot[b], buf->localScale[b]);
            }

            if (skelCache.isRoot[b]) {
                buf->worldPose[b] = buf->localMat[b];
            } else {
                buf->worldPose[b] = buf->worldPose[skelCache.parentIdx[b]] * buf->localMat[b];
            }
            buf->worldPos[b] = WorldPosOf(buf->worldPose[b]);

            PerBoneStats& st = buf->stats[b];
            const bool finiteNow = IsFiniteVec3(buf->worldPos[b]) &&
                                   (!buf->boneDynPos[b] || IsFiniteVec3(buf->localPos[b])) &&
                                   (!buf->boneDynRot[b] || IsFiniteQuat(buf->localRot[b]));
            if (!finiteNow) {
                if (st.nanCount == 0) {
                    st.firstNanFrame = f;
                    st.firstNanTimeSec = timeSec;
                }
                ++st.nanCount;
                continue;
            }

            if (buf->boneDynPos[b]) {
                const float bdMm = Length(buf->localPos[b] - skelCache.bindPos[b]) * 1000.0f;
                st.sumBindDeltaMm += scast<double>(bdMm);
                if (bdMm > st.maxBindDeltaMm) {
                    st.maxBindDeltaMm = bdMm;
                    st.maxBindDeltaFrame = f;
                }

                const float lStepSq = DistSqVec3(buf->localPos[b], buf->prevLocalPos[b]);
                if (lStepSq > st.maxLocalStepSq) {
                    st.maxLocalStepSq = lStepSq;
                    st.maxLocalStepFrame = f;
                    st.maxLocalStepTimeSec = timeSec;
                }
            }

            if ((buf->boneDynPos[b] || hasAnyScaleCurve) && !skelCache.isRoot[b] && skelCache.bindSegLen[b] > 0.02f) {
                const float curLen = Length(buf->worldPos[b] - buf->worldPos[skelCache.parentIdx[b]]);
                const float ratio = std::fabs(curLen - skelCache.bindSegLen[b]) * skelCache.invBindSegLen[b];
                if (ratio > st.maxSegmentStretchRatio) {
                    st.maxSegmentStretchRatio = ratio;
                    st.maxStretchFrame = f;
                    st.maxStretchTimeSec = timeSec;
                }
                if (ratio > opts.thresholds.stretchRatioWarn) {
                    ++st.stretchExceedCount;
                }
            }

            const float stepSq = DistSqVec3(buf->worldPos[b], buf->prevWorldPos[b]);
            if (stepSq > st.maxStepSq) {
                st.maxStepSq = stepSq;
                st.maxStepFrame = f;
                st.maxStepTimeSec = timeSec;
            }
            if (skelCache.isRoot[b]) {
                if (stepSq > rootThrSq) {
                    ++st.stepExceedCount;
                }
            } else if (stepSq > boneThrSq || (buf->boneDynPos[b] && DistSqVec3(buf->localPos[b], buf->prevLocalPos[b]) > critLocalThrSq)) {
                ++st.stepExceedCount;
            }

            if (buf->boneDynRot[b]) {
                const quat& qPrev = buf->prevLocalRot[b];
                const quat& qCur = buf->localRot[b];
                const float absDot = std::fabs(qPrev.x * qCur.x + qPrev.y * qCur.y + qPrev.z * qCur.z + qPrev.w * qCur.w);
                // cos(82.5 deg) = 0.130526 -> fast-path skips 99.99% of acosf calls!
                if (absDot < 0.14f) {
                    const float angDeg = QuatAngularDiffDeg(qPrev, qCur);
                    if (angDeg > 165.0f) {
                        if (st.quatFlipCount == 0) {
                            st.firstQuatFlipFrame = f;
                            st.firstQuatFlipTimeSec = timeSec;
                        }
                        ++st.quatFlipCount;
                        if (angDeg > st.maxQuatSnapDeg) {
                            st.maxQuatSnapDeg = angDeg;
                        }
                    }
                }
                buf->prevLocalRot[b] = qCur;
            }

            buf->prevWorldPos[b] = buf->worldPos[b];
            if (buf->boneDynPos[b]) {
                buf->prevLocalPos[b] = buf->localPos[b];
            }
        }
    }

    const double invTotalFrames = 1.0 / scast<double>(totalSampledFrames);
    for (size_t b = 0; b < numBones; ++b) {
        PerBoneStats& st = buf->stats[b];
        st.maxStepDistM = (st.maxStepSq > 0.0f) ? std::sqrtf(st.maxStepSq) : 0.0f;
        st.maxLocalStepM = (st.maxLocalStepSq > 0.0f) ? std::sqrtf(st.maxLocalStepSq) : 0.0f;
        st.meanBindDeltaMm = scast<float>(st.sumBindDeltaMm * invTotalFrames);
    }

    MotionAnomalySummary summary;
    BuildDeterministicAnomalies(mot, skelCache, buf->stats, opts.thresholds, resolvedPartName,
                                emptyFallbackBones, emptyQCount, emptyTCount, hadAnyU16, summary);

    outEntry.numFrames = mot->mNumFrames;
    outEntry.durationSeconds = duration;
    outEntry.resolvedPartition = resolvedPartName;
    outEntry.isDeltaMotion = isDeltaMotion;
    outEntry.hasAffectedMaskMismatch = mot->mHasAffectedMaskMismatch;
    outEntry.generation = mot->GetGeneration();
    outEntry.isPatched = (motHandle != kInvalidHandle) && ctx.mfs->HasPatchedFile(motHandle);
    outEntry.maxSeverity = summary.maxSeverity;
    outEntry.criticalCount = summary.criticalCount;
    outEntry.warnCount = summary.warnCount;
    outEntry.infoCount = summary.infoCount;
    outEntry.maxRootStepM = summary.maxRootStepM;
    outEntry.maxBoneStepM = summary.maxBoneStepM;
    outEntry.faceMeanBindDeltaMm = summary.faceMeanBindDeltaMm;
    outEntry.anomalyCodes.clear();
    for (const AnomalyRecord& a : summary.anomalies) {
        if (std::find(outEntry.anomalyCodes.begin(), outEntry.anomalyCodes.end(), a.code) == outEntry.anomalyCodes.end()) {
            outEntry.anomalyCodes.push_back(a.code);
        }
    }
    outEntry.allAnomalies = std::move(summary.anomalies);
}

static void RunBatchAuditWorkerLoop(BatchAuditSharedCtx* ctx) {
    auto buf = std::make_unique<FastEvalBuffers>();
    const size_t count = ctx->count;
    while (true) {
        const LONG64 idx = ::InterlockedIncrement64(&ctx->nextSlot) - 1;
        if (idx < 0 || scast<size_t>(idx) >= count) {
            break;
        }
        const size_t localIdx = scast<size_t>(idx);
        const size_t motionIdx = (*ctx->matchedIndices)[ctx->startIdx + localIdx];
        AuditSingleMotionFast(*ctx, motionIdx, buf.get(), (*ctx->slots)[localIdx]);
    }
}

static DWORD WINAPI BatchAuditWorkerProc(LPVOID param) {
    RunBatchAuditWorkerLoop(rcast<BatchAuditSharedCtx*>(param));
    return 0;
}

} // namespace

AnimPartitionMode AnimationAnalyzer::ParsePartitionMode(const CharString& modeStr, const MetroSkeleton* skel, int& outExplicitIdx) {
    outExplicitIdx = -1;
    CharString s = ToLowerAscii(TrimAscii(modeStr));
    if (s.empty() || s == "auto" || s == "auto_engine" || s == "autoengine" || s == "engine") {
        return AnimPartitionMode::AutoEngine;
    }
    if (s == "raw" || s == "all" || s == "all_raw" || s == "allraw") {
        return AnimPartitionMode::AllRaw;
    }
    if (s == "delta_face" || s == "deltaface" || s == "delta_retarget_face" || s == "delta") {
        return AnimPartitionMode::DeltaRetargetFace;
    }

    if (s.compare(0, 10, "partition:") == 0) {
        s = TrimAscii(s.substr(10));
    } else if (s.compare(0, 9, "explicit:") == 0) {
        s = TrimAscii(s.substr(9));
    }

    if (skel != nullptr) {
        const int partIdx = skel->FindPartition(s);
        if (partIdx >= 0) {
            outExplicitIdx = partIdx;
            return AnimPartitionMode::ExplicitPartition;
        }
        int numIdx = -1;
        if (TryParseNonNegInt(s, numIdx) && scast<size_t>(numIdx) < skel->GetNumPartitions()) {
            outExplicitIdx = numIdx;
            return AnimPartitionMode::ExplicitPartition;
        }
    } else {
        int numIdx = -1;
        if (TryParseNonNegInt(s, numIdx)) {
            outExplicitIdx = numIdx;
            return AnimPartitionMode::ExplicitPartition;
        }
    }

    return AnimPartitionMode::AutoEngine;
}

RootMotionMode AnimationAnalyzer::ParseRootMotionMode(const CharString& modeStr) {
    const CharString s = ToLowerAscii(TrimAscii(modeStr));
    if (s.empty() || s == "raw" || s == "off" || s == "inplace" || s == "in_place" || s == "0") {
        return RootMotionMode::RawInPlace;
    }
    if (s == "lock_full" || s == "lock_pos_tilt" || s == "lock_pos_and_tilt" || s == "lock" || s == "full" || s == "stable" || s == "1") {
        return RootMotionMode::LockPosAndTilt;
    }
    if (s == "lock_pos" || s == "lock_pos_only" || s == "pos" || s == "legacy" || s == "2") {
        return RootMotionMode::LockPosOnly;
    }
    if (s == "xform" || s == "apply_xform" || s == "world" || s == "walk" || s == "3") {
        return RootMotionMode::ApplyXForm;
    }
    return RootMotionMode::RawInPlace;
}

const char* AnimationAnalyzer::RootMotionModeToName(RootMotionMode mode) {
    switch (mode) {
        case RootMotionMode::LockPosAndTilt: return "lock_full";
        case RootMotionMode::LockPosOnly:    return "lock_pos";
        case RootMotionMode::ApplyXForm:     return "xform";
        default:                             return "raw";
    }
}

uint32_t AnimationAnalyzer::ParseSectionMask(const CharString& sectionStr) {
    const CharString trimmed = ToLowerAscii(TrimAscii(sectionStr));
    if (trimmed.empty() || trimmed == "all" || trimmed == "*") {
        return kBoneSectionAllMask;
    }
    if (trimmed == "none" || trimmed == "empty") {
        return 0u;
    }

    if (trimmed.size() > 2 && trimmed[0] == '0' && trimmed[1] == 'x') {
        char* endPtr = nullptr;
        const unsigned long bits = std::strtoul(trimmed.c_str(), &endPtr, 16);
        if (endPtr && *endPtr == '\0') {
            return scast<uint32_t>(bits) & kBoneSectionAllMask;
        }
    }

    uint32_t mask = 0u;
    size_t i = 0;
    while (i < trimmed.size()) {
        while (i < trimmed.size() && (trimmed[i] == ',' || trimmed[i] == ';' || trimmed[i] == '|' || std::isspace(scast<unsigned char>(trimmed[i])))) {
            ++i;
        }
        const size_t start = i;
        while (i < trimmed.size() && trimmed[i] != ',' && trimmed[i] != ';' && trimmed[i] != '|' && !std::isspace(scast<unsigned char>(trimmed[i]))) {
            ++i;
        }
        if (i <= start) {
            continue;
        }
        const CharString tok = trimmed.substr(start, i - start);
        if (tok == "all" || tok == "*") {
            mask |= kBoneSectionAllMask;
        } else if (tok == "none") {
            continue;
        } else if (tok == "root" || tok == "rootpelvis" || tok == "root_pelvis" || tok == "pelvis" || tok == "0") {
            mask |= (1u << scast<uint32_t>(BoneSection::RootPelvis));
        } else if (tok == "spine" || tok == "spinetorso" || tok == "spine_torso" || tok == "torso" || tok == "1") {
            mask |= (1u << scast<uint32_t>(BoneSection::SpineTorso));
        } else if (tok == "head" || tok == "2") {
            mask |= (1u << scast<uint32_t>(BoneSection::Head));
        } else if (tok == "face" || tok == "facial" || tok == "3") {
            mask |= (1u << scast<uint32_t>(BoneSection::Face));
        } else if (tok == "l_arm" || tok == "l.arm" || tok == "larm" || tok == "leftarm" || tok == "left_arm" || tok == "4") {
            mask |= (1u << scast<uint32_t>(BoneSection::LeftArm));
        } else if (tok == "r_arm" || tok == "r.arm" || tok == "rarm" || tok == "rightarm" || tok == "right_arm" || tok == "5") {
            mask |= (1u << scast<uint32_t>(BoneSection::RightArm));
        } else if (tok == "legs" || tok == "leg" || tok == "6") {
            mask |= (1u << scast<uint32_t>(BoneSection::Legs));
        } else if (tok == "gear" || tok == "gearcloth" || tok == "gear_cloth" || tok == "cloth" || tok == "7") {
            mask |= (1u << scast<uint32_t>(BoneSection::GearCloth));
        } else if (tok == "loc_aux" || tok == "loc/aux" || tok == "locaux" || tok == "locatorsaux" || tok == "locators_aux" || tok == "locators" || tok == "aux" || tok == "8") {
            mask |= (1u << scast<uint32_t>(BoneSection::LocatorsAux));
        }
    }

    return mask & kBoneSectionAllMask;
}

CharString AnimationAnalyzer::AnalyzeAnimationJson(MetroModel* loadedModel, MyHandle modelHandle, size_t motionIdx, const AnalyzeOptions& opts) {
    AppSession& session = AppSession::Get();
    std::lock_guard<std::recursive_mutex> lock(session.Mutex());

    const auto tStart = std::chrono::steady_clock::now();

    std::unique_ptr<MetroModel> tempModel;
    MetroModel* mdl = nullptr;
    JsonBuilder jb;
    jb.BeginObject();

    if (!LoadTempModelIfNeeded(loadedModel, modelHandle, tempModel, mdl)) {
        jb.KVBool("ok", false);
        jb.KVString("error", "No model loaded or failed to parse model");
        jb.EndObject();
        return jb.Str();
    }

    const MetroSkeleton* skel = mdl->GetSkeleton();
    if (!skel || skel->GetNumBones() == 0) {
        jb.KVBool("ok", false);
        jb.KVString("error", "Model has no skeleton");
        jb.EndObject();
        return jb.Str();
    }

    if (motionIdx >= mdl->GetNumMotions()) {
        jb.KVBool("ok", false);
        jb.KVString("error", "Motion index out of range");
        jb.KVUInt("motionIndex", motionIdx);
        jb.KVUInt("totalMotions", mdl->GetNumMotions());
        jb.EndObject();
        return jb.Str();
    }

    std::unique_ptr<MetroMotion> localMotionOwner;
    const MetroMotion* mot = LoadMotionStackOrFallback(mdl, motionIdx, localMotionOwner);
    if (!mot) {
        jb.KVBool("ok", false);
        jb.KVString("error", "Failed to load motion data");
        jb.KVUInt("motionIndex", motionIdx);
        jb.EndObject();
        return jb.Str();
    }

    auto skelCachePtr = std::make_unique<SkeletonAuditCache>();
    skelCachePtr->Build(skel);
    const SkeletonAuditCache& skelCache = *skelCachePtr;

    const float fps = (std::isfinite(opts.thresholds.sampleFps) && opts.thresholds.sampleFps > 0.1f)
        ? opts.thresholds.sampleFps
        : 30.0f;
    const float duration = mot->GetMotionTimeInSeconds();
    const size_t numSamples = (duration > 1e-6f)
        ? (std::max)(scast<size_t>(1), scast<size_t>(std::lround(scast<double>(duration) * scast<double>(fps))))
        : scast<size_t>(0);
    const size_t totalSampledFrames = numSamples + 1;
    const float dt = (numSamples > 0) ? (duration / scast<float>(numSamples)) : (1.0f / fps);

    PoseEvalOptions evalOpts;
    evalOpts.partitionMode = opts.partitionMode;
    evalOpts.explicitPartitionIdx = opts.explicitPartitionIdx;
    evalOpts.lockRootMotion = opts.lockRootMotion;
    evalOpts.rootMotionMode = opts.rootMotionMode;
    evalOpts.evalDrivenBones = opts.evalDrivenBones;
    const RootMotionMode effRootMode = MetroPoseEvaluator::ResolveEffectiveRootMode(evalOpts);

    int resolvedPartIdx = -1;
    CharString resolvedPartName = "all";
    const MetroPartition* activePart = nullptr;
    const MetroPartition* headDeltaPart = nullptr;
    ResolvePartitionForMotionFast(skel, mot, skelCache, opts.partitionMode, opts.explicitPartitionIdx,
                                  resolvedPartIdx, resolvedPartName, activePart, headDeltaPart);

    bool boneMasked[EvaluatedPose::kMaxBones] = {};
    for (size_t b = 0; b < skelCache.numBones; ++b) {
        if (activePart && b < mot->mNumBones && IsBoneAnimatedFast(mot, b)) {
            const bool allowed = (b < activePart->infl.size()) ? (activePart->infl[b] > 0) : true;
            boneMasked[b] = !allowed;
        }
    }

    auto stats = std::make_unique<std::array<PerBoneStats, EvaluatedPose::kMaxBones>>();
    size_t emptyFallbackBones = 0;
    size_t emptyQCount = 0;
    size_t emptyTCount = 0;
    bool hadAnyU16 = false;
    PreScanMotionCurves(mot, skelCache, boneMasked, stats->data(), emptyFallbackBones, emptyQCount, emptyTCount, hadAnyU16);

    bool jsonlOpened = false;
    std::ofstream jsonlFile = OpenOutputFileSafe(opts.jsonlOutPath, jsonlOpened);

    MyArray<FrameSummaryRecord> frameSummaries;
    if (opts.includeFrames) {
        frameSummaries.reserve(totalSampledFrames);
    }

    auto poseA = std::make_unique<EvaluatedPose>();
    auto poseB = std::make_unique<EvaluatedPose>();
    EvaluatedPose* curPose = poseA.get();
    EvaluatedPose* prevPose = poseB.get();

    vec3 prevWorldPos[EvaluatedPose::kMaxBones];
    vec3 prevLinVel[EvaluatedPose::kMaxBones];
    vec3 prevLinAccel[EvaluatedPose::kMaxBones];
    for (size_t b = 0; b < EvaluatedPose::kMaxBones; ++b) {
        prevWorldPos[b] = vec3(0.0f);
        prevLinVel[b] = vec3(0.0f);
        prevLinAccel[b] = vec3(0.0f);
    }
    vec3 firstRootPos(0.0f);
    quat firstRootRot(1.0f, 0.0f, 0.0f, 0.0f);
    float loopSeamPosMm = 0.0f;
    float loopSeamRotDeg = 0.0f;

    for (size_t f = 0; f <= numSamples; ++f) {
        const float timeSec = (numSamples > 0) ? (std::min)(duration, scast<float>(f) * dt) : 0.0f;
        MetroPoseEvaluator::EvaluatePose(skel, mot, timeSec, evalOpts, *curPose);

        if (f == 0) {
            resolvedPartIdx = curPose->resolvedPartitionIdx;
            resolvedPartName = curPose->resolvedPartitionName;
        }

        vec3 curWorldPos[EvaluatedPose::kMaxBones];
        float frameRootStepM = 0.0f;
        float frameRootAccelMps2 = 0.0f;
        float frameMaxBoneStepM = 0.0f;
        int frameMaxBoneIdx = -1;

        for (size_t b = 0; b < skelCache.numBones; ++b) {
            PerBoneStats& st = (*stats)[b];
            if (curPose->boneMaskedByPartition[b]) {
                st.maskedByPartition = true;
            }
            if (curPose->boneDrivenByProcedural[b]) {
                st.drivenByProcedural = true;
            }

            const bool finiteNow = IsFiniteVec3(curPose->localPos[b]) &&
                                   IsFiniteQuat(curPose->localRot[b]) &&
                                   IsFiniteVec3(curPose->localScale[b]) &&
                                   IsFiniteMat4(curPose->worldPose[b]);
            if (!finiteNow) {
                if (st.nanCount == 0) {
                    st.firstNanFrame = f;
                    st.firstNanTimeSec = timeSec;
                }
                ++st.nanCount;
                curWorldPos[b] = vec3(0.0f);
                continue;
            }

            curWorldPos[b] = WorldPosOf(curPose->worldPose[b]);

            const quat& qCur = curPose->localRot[b];
            const float qLen2 = qCur.x * qCur.x + qCur.y * qCur.y + qCur.z * qCur.z + qCur.w * qCur.w;
            if (std::fabs(qLen2 - 1.0f) > 0.05f) {
                if (st.quatFlipCount == 0) {
                    st.firstQuatFlipFrame = f;
                    st.firstQuatFlipTimeSec = timeSec;
                }
                ++st.quatFlipCount;
            }

            const float bindDeltaMm = Length(curPose->localPos[b] - skelCache.bindPos[b]) * 1000.0f;
            const float bindRotDeg = QuatAngularDiffDeg(qCur, skelCache.bindRot[b]);
            st.sumBindDeltaMm += scast<double>(bindDeltaMm);
            if (bindDeltaMm > st.maxBindDeltaMm) {
                st.maxBindDeltaMm = bindDeltaMm;
                st.maxBindDeltaFrame = f;
            }
            if (bindRotDeg > st.maxBindRotDeg) {
                st.maxBindRotDeg = bindRotDeg;
            }

            if (f > 0) {
                const vec3 deltaW = curWorldPos[b] - prevWorldPos[b];
                const float stepM = Length(deltaW);
                const float localStepM = Length(curPose->localPos[b] - prevPose->localPos[b]);
                const float angDeg = QuatAngularDiffDeg(prevPose->localRot[b], qCur);
                const vec3 curVel = (dt > 1e-6f) ? (deltaW / dt) : vec3(0.0f);
                const float linVel = (dt > 1e-6f) ? (stepM / dt) : 0.0f;
                const float angVel = (dt > 1e-6f) ? (angDeg / dt) : 0.0f;

                if (stepM > st.maxStepDistM) {
                    st.maxStepDistM = stepM;
                    st.maxStepFrame = f;
                    st.maxStepTimeSec = timeSec;
                }
                if (localStepM > st.maxLocalStepM) {
                    st.maxLocalStepM = localStepM;
                    st.maxLocalStepFrame = f;
                    st.maxLocalStepTimeSec = timeSec;
                }
                if (linVel > st.maxLinVelMps) st.maxLinVelMps = linVel;
                if (angVel > st.maxAngVelDps) {
                    st.maxAngVelDps = angVel;
                    st.maxAngVelFrame = f;
                }

                if (f >= 2 && dt > 1e-6f) {
                    const vec3 curAccel = (curVel - prevLinVel[b]) / dt;
                    const float accMag = Length(curAccel);
                    if (std::isfinite(accMag)) {
                        if (accMag > st.maxLinAccelMps2) {
                            st.maxLinAccelMps2 = accMag;
                            st.maxAccelFrame = f;
                            st.maxAccelTimeSec = timeSec;
                        }
                        if (skelCache.isRoot[b] && accMag > frameRootAccelMps2) {
                            frameRootAccelMps2 = accMag;
                        }
                        if (f >= 3) {
                            const float jerkMag = Length(curAccel - prevLinAccel[b]) / dt;
                            if (std::isfinite(jerkMag) && jerkMag > st.maxLinJerkMps3) {
                                st.maxLinJerkMps3 = jerkMag;
                            }
                        }
                        prevLinAccel[b] = curAccel;
                    }
                }
                prevLinVel[b] = curVel;

                if (skelCache.isRoot[b]) {
                    if (stepM > opts.thresholds.rootTeleportMeters) {
                        ++st.stepExceedCount;
                    }
                    if (stepM > frameRootStepM) {
                        frameRootStepM = stepM;
                    }
                } else {
                    if (stepM > opts.thresholds.boneTeleportMeters || localStepM > opts.thresholds.boneTeleportMeters * 2.0f) {
                        ++st.stepExceedCount;
                    }
                    if (stepM > frameMaxBoneStepM) {
                        frameMaxBoneStepM = stepM;
                        frameMaxBoneIdx = scast<int>(b);
                    }
                }

                if (!curPose->boneMaskedByPartition[b] && angDeg > 165.0f) {
                    if (st.quatFlipCount == 0) {
                        st.firstQuatFlipFrame = f;
                        st.firstQuatFlipTimeSec = timeSec;
                    }
                    ++st.quatFlipCount;
                    if (angDeg > st.maxQuatSnapDeg) {
                        st.maxQuatSnapDeg = angDeg;
                    }
                }
            }
        }

        if (skelCache.rootBoneIdx < skelCache.numBones) {
            if (f == 0) {
                firstRootPos = curWorldPos[skelCache.rootBoneIdx];
                firstRootRot = curPose->localRot[skelCache.rootBoneIdx];
            } else if (f == numSamples) {
                loopSeamPosMm = Length(curWorldPos[skelCache.rootBoneIdx] - firstRootPos) * 1000.0f;
                loopSeamRotDeg = QuatAngularDiffDeg(curPose->localRot[skelCache.rootBoneIdx], firstRootRot);
            }
        }

        // Segment stretch check
        for (size_t b = 0; b < skelCache.numBones; ++b) {
            if (skelCache.isRoot[b] || skelCache.bindSegLen[b] <= 0.02f) {
                continue;
            }
            const size_t pIdx = skelCache.parentIdx[b];
            const float curLen = Length(curWorldPos[b] - curWorldPos[pIdx]);
            if (std::isfinite(curLen)) {
                const float ratio = std::fabs(curLen - skelCache.bindSegLen[b]) * skelCache.invBindSegLen[b];
                PerBoneStats& st = (*stats)[b];
                if (ratio > st.maxSegmentStretchRatio) {
                    st.maxSegmentStretchRatio = ratio;
                    st.maxStretchFrame = f;
                    st.maxStretchTimeSec = timeSec;
                }
                if (ratio > opts.thresholds.stretchRatioWarn) {
                    ++st.stretchExceedCount;
                }
            }
        }

        if (opts.includeFrames || jsonlOpened) {
            const vec3 rootPos = (skelCache.rootBoneIdx < skelCache.numBones) ? curWorldPos[skelCache.rootBoneIdx] : vec3(0.0f);
            const CharString maxBoneName = (frameMaxBoneIdx >= 0 && scast<size_t>(frameMaxBoneIdx) < skelCache.numBones)
                ? skelCache.boneNames[scast<size_t>(frameMaxBoneIdx)]
                : "";

            if (opts.includeFrames) {
                FrameSummaryRecord fr;
                fr.frame = f;
                fr.timeSec = timeSec;
                fr.rootPos = rootPos;
                fr.rootStepM = frameRootStepM;
                fr.rootAccelMps2 = frameRootAccelMps2;
                fr.maxBoneStepM = frameMaxBoneStepM;
                fr.maxBoneIdx = frameMaxBoneIdx;
                fr.maxBoneName = maxBoneName;
                frameSummaries.push_back(std::move(fr));
            }

            if (jsonlOpened) {
                JsonBuilder lineJb;
                lineJb.BeginObject();
                lineJb.KVUInt("frame", f);
                lineJb.KVDouble("timeSec", timeSec);
                lineJb.Key("rootPos"); WriteVec3(lineJb, rootPos);
                lineJb.KVDouble("rootStepM", frameRootStepM);
                lineJb.KVDouble("rootAccelMps2", frameRootAccelMps2);
                lineJb.KVDouble("maxBoneStepM", frameMaxBoneStepM);
                lineJb.KVInt("maxBoneIdx", frameMaxBoneIdx);
                lineJb.KVString("maxBoneName", maxBoneName);
                lineJb.EndObject();
                jsonlFile << lineJb.Str() << '\n';
            }
        }

        for (size_t b = 0; b < skelCache.numBones; ++b) {
            prevWorldPos[b] = curWorldPos[b];
        }
        std::swap(curPose, prevPose);
    }

    if (jsonlOpened) {
        jsonlFile.flush();
        jsonlFile.close();
    }

    for (size_t b = 0; b < skelCache.numBones; ++b) {
        (*stats)[b].meanBindDeltaMm = scast<float>((*stats)[b].sumBindDeltaMm / scast<double>(totalSampledFrames));
    }

    MotionAnomalySummary summary;
    BuildDeterministicAnomalies(mot, skelCache, stats->data(), opts.thresholds, resolvedPartName,
                                emptyFallbackBones, emptyQCount, emptyTCount, hadAnyU16, summary);
    summary.loopSeamPosMm = loopSeamPosMm;
    summary.loopSeamRotDeg = loopSeamRotDeg;

    const MetroFileSystem& mfsRef = MetroFileSystem::Get();
    const MyHandle motFileHandle = mdl->GetMotionFileHandle(motionIdx);
    const bool motPatchedInOverlay = (motFileHandle != kInvalidHandle) && mfsRef.HasPatchedFile(motFileHandle);
    const bool motLoadedFromOverlay = mot->IsLoadedFromPatchOverlay();

    LegacyMotionDeadzoneDiag legacyDz = AnalyzeLegacyMotionDeadzone(*mot, skel);
    legacyDz.isPatchedInOverlay = motPatchedInOverlay;
    legacyDz.loadedFromPatchOverlay = motLoadedFromOverlay;

    if (legacyDz.hasDeadzone) {
        AnomalyRecord a;
        a.code = "LEGACY_QUAT_W_DEADZONE";
        a.severity = motLoadedFromOverlay ? SeverityRank::Info : SeverityRank::Warn;
        a.boneIndex = (legacyDz.worstBoneIdx != kInvalidValue) ? scast<int>(legacyDz.worstBoneIdx) : -1;
        a.boneName = legacyDz.worstBoneName;
        a.frame = 0;
        a.timeSec = 0.0f;
        a.value = legacyDz.worstWJumpDeg;
        a.threshold = 0.38f;
        a.detail = "Legacy 2010 30fps dropped-w quantization dead-zone on " + legacyDz.worstBoneName +
                   " (d2w=" + FormatFloat(legacyDz.worstWJumpDeg, 2) + " deg -> " +
                   FormatFloat(legacyDz.repairedWJumpDeg, 2) + " deg, est wobble=" +
                   FormatFloat(legacyDz.estimatedFootWobbleMm, 2) + " mm)";
        if (a.severity == SeverityRank::Warn) ++summary.warnCount;
        else ++summary.infoCount;
        if (scast<int>(a.severity) > scast<int>(summary.maxSeverity)) summary.maxSeverity = a.severity;
        summary.anomalies.push_back(std::move(a));
    }

    std::map<CharString, size_t> countsByCode;
    for (const AnomalyRecord& a : summary.anomalies) {
        countsByCode[a.code] += 1;
    }

    const auto tEnd = std::chrono::steady_clock::now();
    const double elapsedMs = std::chrono::duration<double, std::milli>(tEnd - tStart).count();

    const CharString filterLower = ToLowerAscii(TrimAscii(opts.boneFilter));
    int filterInt = -1;
    const bool filterIsInt = TryParseNonNegInt(filterLower, filterInt);

    jb.KVBool("ok", true);
    jb.KVString("modelPath", modelHandle != kInvalidHandle ? MetroFileSystem::Get().GetFullPath(modelHandle) : "");
    jb.KVUInt("motionIndex", motionIdx);
    jb.KVString("motionName", mot->GetName());
    jb.KVString("motionPath", mdl->GetMotionPath(motionIdx));
    jb.KVUInt("numFrames", mot->GetNumFrames());
    jb.KVDouble("durationSeconds", duration);
    jb.KVDouble("headerDurationSeconds", mot->GetHeaderDurationInSeconds());
    jb.KVDouble("curveMaxTimeSeconds", mot->GetCurveMaxTimeInSeconds());
    jb.KVString("motionGeneration", MetroMotion::MotionGenerationToName(mot->GetGeneration()));
    jb.KVBool("isLegacy30Fps", mot->IsLegacy30Fps());
    jb.KVBool("isPatched", motLoadedFromOverlay);
    jb.KVBool("isPatchedInOverlay", motPatchedInOverlay);
    jb.KVBool("loadedFromPatchOverlay", motLoadedFromOverlay);
    jb.KVString("patchOverlayDir", mfsRef.GetPatchOverlayRoot().u8string());
    jb.Key("legacyQuatDeadzone");
    jb.BeginObject();
    jb.KVBool("detected", legacyDz.hasDeadzone);
    jb.KVInt("worstBoneIndex", legacyDz.worstBoneIdx != kInvalidValue ? scast<int>(legacyDz.worstBoneIdx) : -1);
    jb.KVString("worstBone", legacyDz.worstBoneName);
    jb.KVDouble("worstJumpDeg", legacyDz.worstWJumpDeg);
    jb.KVDouble("repairedJumpDeg", legacyDz.repairedWJumpDeg);
    jb.KVDouble("estimatedFootWobbleMm", legacyDz.estimatedFootWobbleMm);
    jb.Key("affectedBones");
    jb.BeginArray();
    for (const auto& ab : legacyDz.affectedBones) {
        jb.BeginObject();
        jb.KVUInt("boneIndex", ab.boneIdx);
        jb.KVString("boneName", ab.boneName);
        jb.KVDouble("minAbsW", ab.minAbsW);
        jb.KVDouble("origMaxD2Deg", ab.origMaxD2Deg);
        jb.KVDouble("repairedMaxD2Deg", ab.repairedMaxD2Deg);
        jb.KVDouble("maxDeltaDeg", ab.maxDeltaDeg);
        jb.KVDouble("estimatedWobbleMm", ab.estimatedWobbleMm);
        jb.EndObject();
    }
    jb.EndArray();
    jb.EndObject();
    jb.KVDouble("sampleFps", fps);
    jb.KVUInt("sampledFrames", totalSampledFrames);
    jb.KVUInt("flags", mot->GetFlags());
    jb.KVBool("isDeltaMotion", mot->IsDeltaMotion());
    jb.KVBool("isLoopedMotion", mot->IsLoopedMotion());
    jb.KVBool("isXFormMotion", mot->IsXFormMotion());
    jb.KVBool("hasXFormCurve", mot->HasXFormCurve());
    jb.KVBool("hasAffectedMaskMismatch", mot->HasAffectedMaskMismatch());
    jb.KVString("partitionMode", PartitionModeToName(opts.partitionMode));
    jb.KVInt("resolvedPartitionIdx", resolvedPartIdx);
    jb.KVString("resolvedPartitionName", resolvedPartName);
    jb.KVBool("evalDrivenBones", opts.evalDrivenBones);
    jb.KVBool("lockRootMotion", effRootMode == RootMotionMode::LockPosAndTilt || effRootMode == RootMotionMode::LockPosOnly);
    jb.KVString("rootMotionMode", RootMotionModeToName(effRootMode));
    jb.KVDouble("elapsedMs", elapsedMs);

    jb.Key("summary");
    jb.BeginObject();
    jb.KVUInt("criticalCount", summary.criticalCount);
    jb.KVUInt("warnCount", summary.warnCount);
    jb.KVUInt("infoCount", summary.infoCount);
    jb.KVUInt("totalAnomalies", summary.anomalies.size());
    jb.KVString("maxSeverity", SeverityToString(summary.maxSeverity));
    jb.KVDouble("maxRootStepM", summary.maxRootStepM);
    jb.KVDouble("maxBoneStepM", summary.maxBoneStepM);
    jb.KVDouble("maxRootAccelMps2", summary.maxRootAccelMps2);
    jb.KVUInt("maxRootAccelFrame", summary.maxRootAccelFrame);
    jb.KVDouble("maxRootJerkMps3", summary.maxRootJerkMps3);
    jb.KVDouble("maxRootAngVelDps", summary.maxRootAngVelDps);
    jb.KVUInt("maxRootAngVelFrame", summary.maxRootAngVelFrame);
    jb.KVDouble("loopSeamPosMm", summary.loopSeamPosMm);
    jb.KVDouble("loopSeamRotDeg", summary.loopSeamRotDeg);
    jb.KVDouble("faceMeanBindDeltaMm", summary.faceMeanBindDeltaMm);
    jb.KVUInt("emptyFallbackBones", summary.emptyFallbackBones);
    jb.KVBool("hadAnyU16Above32767", summary.hadAnyU16Above32767);
    jb.EndObject();

    jb.Key("anomalyCountsByCode");
    jb.BeginObject();
    for (const auto& kv : countsByCode) {
        jb.KVUInt(kv.first, kv.second);
    }
    jb.EndObject();

    jb.Key("anomalies");
    jb.BeginArray();
    for (const AnomalyRecord& a : summary.anomalies) {
        WriteAnomalyJson(jb, a);
    }
    jb.EndArray();

    jb.Key("bones");
    jb.BeginArray();
    for (size_t b = 0; b < skelCache.numBones; ++b) {
        const CharString& bName = skelCache.boneNames[b];
        if (!BoneMatchesFilter(filterLower, filterInt, filterIsInt, b, bName)) {
            continue;
        }
        const PerBoneStats& st = (*stats)[b];
        jb.BeginObject();
        jb.KVUInt("index", b);
        jb.KVString("name", bName);
        if (skelCache.isRoot[b]) {
            jb.KVInt("parentIndex", -1);
        } else {
            jb.KVUInt("parentIndex", skelCache.parentIdx[b]);
        }
        jb.KVString("section", MetroSkeleton::BoneSectionToName(skelCache.section[b]));
        jb.KVBool("isRoot", skelCache.isRoot[b]);
        jb.KVBool("animated", st.animated);
        jb.KVBool("maskedByPartition", st.maskedByPartition);
        jb.KVBool("drivenByProcedural", st.drivenByProcedural);
        jb.KVDouble("maxStepDistM", st.maxStepDistM);
        jb.KVUInt("maxStepFrame", st.maxStepFrame);
        jb.KVDouble("maxLinVelMps", st.maxLinVelMps);
        jb.KVDouble("maxAngVelDps", st.maxAngVelDps);
        jb.KVDouble("maxLinAccelMps2", st.maxLinAccelMps2);
        jb.KVUInt("maxAccelFrame", st.maxAccelFrame);
        jb.KVDouble("maxLinJerkMps3", st.maxLinJerkMps3);
        jb.KVDouble("maxBindDeltaMm", st.maxBindDeltaMm);
        jb.KVDouble("maxBindRotDeg", st.maxBindRotDeg);
        jb.KVDouble("meanBindDeltaMm", st.meanBindDeltaMm);
        jb.KVDouble("maxSegmentStretchRatio", st.maxSegmentStretchRatio);
        jb.KVUInt("nanCount", st.nanCount);
        jb.KVUInt("quatFlipCount", st.quatFlipCount);
        jb.Key("curveTypes");
        jb.BeginObject();
        jb.Key("Q"); WriteCurveMeta(jb, mot->GetRotationCurve(b));
        jb.Key("T"); WriteCurveMeta(jb, mot->GetPositionCurve(b));
        jb.Key("S"); WriteCurveMeta(jb, mot->GetScaleCurve(b));
        jb.EndObject();
        jb.EndObject();
    }
    jb.EndArray();

    if (opts.includeFrames) {
        jb.Key("frames");
        jb.BeginArray();
        for (const FrameSummaryRecord& fr : frameSummaries) {
            jb.BeginObject();
            jb.KVUInt("frame", fr.frame);
            jb.KVDouble("timeSec", fr.timeSec);
            jb.Key("rootPos"); WriteVec3(jb, fr.rootPos);
            jb.KVDouble("rootStepM", fr.rootStepM);
            jb.KVDouble("rootAccelMps2", fr.rootAccelMps2);
            jb.KVDouble("maxBoneStepM", fr.maxBoneStepM);
            jb.KVInt("maxBoneIdx", fr.maxBoneIdx);
            jb.KVString("maxBoneName", fr.maxBoneName);
            jb.EndObject();
        }
        jb.EndArray();
    }

    if (!opts.jsonlOutPath.empty()) {
        jb.KVString("jsonlOutPath", opts.jsonlOutPath);
        jb.KVBool("jsonlWritten", jsonlOpened);
    }

    jb.EndObject();
    return jb.Str();
}

CharString AnimationAnalyzer::AuditModelAnimationsJson(MetroModel* loadedModel, MyHandle modelHandle, const BatchAuditOptions& opts) {
    AppSession& session = AppSession::Get();
    std::lock_guard<std::recursive_mutex> lock(session.Mutex());

    const auto tStart = std::chrono::steady_clock::now();

    std::unique_ptr<MetroModel> tempModel;
    MetroModel* mdl = nullptr;
    JsonBuilder jb;
    jb.BeginObject();

    if (!LoadTempModelIfNeeded(loadedModel, modelHandle, tempModel, mdl)) {
        jb.KVBool("ok", false);
        jb.KVString("error", "No model loaded or failed to parse model");
        jb.EndObject();
        return jb.Str();
    }

    const MetroSkeleton* skel = mdl->GetSkeleton();
    if (!skel || skel->GetNumBones() == 0) {
        jb.KVBool("ok", false);
        jb.KVString("error", "Model has no skeleton");
        jb.EndObject();
        return jb.Str();
    }

    auto skelCachePtr = std::make_unique<SkeletonAuditCache>();
    skelCachePtr->Build(skel);

    const size_t totalMotions = mdl->GetNumMotions();
    const CharString filterLower = ToLowerAscii(TrimAscii(opts.motionFilter));

    MyArray<size_t> matchedIndices;
    matchedIndices.reserve(totalMotions);
    for (size_t i = 0; i < totalMotions; ++i) {
        if (!filterLower.empty()) {
            const CharString nameLow = ToLowerAscii(mdl->GetMotionName(i));
            const CharString pathLow = ToLowerAscii(mdl->GetMotionPath(i));
            if (nameLow.find(filterLower) == CharString::npos && pathLow.find(filterLower) == CharString::npos) {
                continue;
            }
        }
        matchedIndices.push_back(i);
    }

    const size_t startIdx = (std::min)(opts.offset, matchedIndices.size());
    const size_t endIdx = (opts.limit > 0)
        ? (std::min)(matchedIndices.size(), startIdx + opts.limit)
        : matchedIndices.size();
    const size_t count = endIdx - startIdx;

    const float fps = (std::isfinite(opts.thresholds.sampleFps) && opts.thresholds.sampleFps > 0.1f)
        ? opts.thresholds.sampleFps
        : 30.0f;

    const MetroFileSystem& mfs = MetroFileSystem::Get();

    MyArray<AuditedMotionEntry> slots(count);

    if (count > 0) {
        BatchAuditSharedCtx sharedCtx;
        sharedCtx.mdl = mdl;
        sharedCtx.skel = skel;
        sharedCtx.skelCache = skelCachePtr.get();
        sharedCtx.mfs = &mfs;
        sharedCtx.opts = &opts;
        sharedCtx.matchedIndices = &matchedIndices;
        sharedCtx.startIdx = startIdx;
        sharedCtx.count = count;
        sharedCtx.fps = fps;
        sharedCtx.nextSlot = 0;
        sharedCtx.slots = &slots;
        ::InitializeCriticalSection(&sharedCtx.fallbackMotionCs);

        SYSTEM_INFO sysInfo;
        ::GetSystemInfo(&sysInfo);
        const size_t hwCores = (sysInfo.dwNumberOfProcessors > 0) ? scast<size_t>(sysInfo.dwNumberOfProcessors) : 1;
        const size_t maxThreads = (std::min)(hwCores, scast<size_t>(16));
        const size_t numThreads = (count >= 16 && maxThreads > 1) ? (std::min)(maxThreads, count / 4) : 1;

        MyArray<HANDLE> workerHandles;
        if (numThreads > 1) {
            workerHandles.reserve(numThreads - 1);
            for (size_t t = 1; t < numThreads; ++t) {
                HANDLE h = ::CreateThread(nullptr, 0, &BatchAuditWorkerProc, &sharedCtx, 0, nullptr);
                if (h != nullptr) {
                    workerHandles.push_back(h);
                }
            }
        }

        // Calling thread executes work as worker 0
        RunBatchAuditWorkerLoop(&sharedCtx);

        if (!workerHandles.empty()) {
            ::WaitForMultipleObjects(scast<DWORD>(workerHandles.size()), workerHandles.data(), TRUE, INFINITE);
            for (HANDLE h : workerHandles) {
                ::CloseHandle(h);
            }
        }

        ::DeleteCriticalSection(&sharedCtx.fallbackMotionCs);
    }

    bool jsonlOpened = false;
    std::ofstream jsonlFile = OpenOutputFileSafe(opts.jsonlOutPath, jsonlOpened);

    std::map<CharString, size_t> anomalyMotionsByCode;
    std::map<CharString, size_t> anomalyInstancesByCode;
    size_t auditedCount = 0;
    size_t failedLoadCount = 0;
    size_t criticalMotionsCount = 0;
    size_t warningMotionsCount = 0;
    size_t infoMotionsCount = 0;
    size_t cleanMotionsCount = 0;

    MyArray<size_t> includedSlotIndices;
    includedSlotIndices.reserve(count);

    for (size_t i = 0; i < count; ++i) {
        const AuditedMotionEntry& e = slots[i];
        if (!e.loaded) {
            ++failedLoadCount;
            continue;
        }
        ++auditedCount;

        if (e.criticalCount > 0) ++criticalMotionsCount;
        if (e.warnCount > 0)     ++warningMotionsCount;
        if (e.infoCount > 0)     ++infoMotionsCount;
        if (e.criticalCount == 0 && e.warnCount == 0) ++cleanMotionsCount;

        for (const CharString& c : e.anomalyCodes) {
            anomalyMotionsByCode[c] += 1;
        }
        for (const AnomalyRecord& a : e.allAnomalies) {
            anomalyInstancesByCode[a.code] += 1;
        }

        const bool hasFlag = (e.criticalCount > 0 || e.warnCount > 0);
        const bool includeThis = !opts.onlyAnomalies || hasFlag;

        if (jsonlOpened && includeThis) {
            JsonBuilder lineJb;
            lineJb.BeginObject();
            lineJb.KVUInt("motionIndex", e.motionIndex);
            lineJb.KVString("motionName", e.motionName);
            lineJb.KVString("motionPath", e.motionPath);
            lineJb.KVUInt("numFrames", e.numFrames);
            lineJb.KVDouble("durationSeconds", e.durationSeconds);
            lineJb.KVString("resolvedPartition", e.resolvedPartition);
            lineJb.KVBool("isDeltaMotion", e.isDeltaMotion);
            lineJb.KVBool("hasAffectedMaskMismatch", e.hasAffectedMaskMismatch);
            lineJb.KVString("motionGeneration", MetroMotion::MotionGenerationToName(e.generation));
            lineJb.KVBool("isPatched", e.isPatched);
            lineJb.KVString("maxSeverity", SeverityToString(e.maxSeverity));
            lineJb.KVUInt("criticalCount", e.criticalCount);
            lineJb.KVUInt("warnCount", e.warnCount);
            lineJb.KVUInt("infoCount", e.infoCount);
            lineJb.KVDouble("maxRootStepM", e.maxRootStepM);
            lineJb.KVDouble("maxBoneStepM", e.maxBoneStepM);
            lineJb.KVDouble("faceMeanBindDeltaMm", e.faceMeanBindDeltaMm);
            lineJb.Key("anomalyCodes");
            lineJb.BeginArray();
            for (const CharString& c : e.anomalyCodes) lineJb.ValueString(c);
            lineJb.EndArray();
            lineJb.EndObject();
            jsonlFile << lineJb.Str() << '\n';
        }

        if (includeThis) {
            includedSlotIndices.push_back(i);
        }
    }

    if (jsonlOpened) {
        jsonlFile.flush();
        jsonlFile.close();
    }

    std::sort(includedSlotIndices.begin(), includedSlotIndices.end(), [&slots](size_t ia, size_t ib) {
        const AuditedMotionEntry& a = slots[ia];
        const AuditedMotionEntry& b = slots[ib];
        if (a.maxSeverity != b.maxSeverity) {
            return scast<int>(a.maxSeverity) > scast<int>(b.maxSeverity);
        }
        if (a.criticalCount != b.criticalCount) {
            return a.criticalCount > b.criticalCount;
        }
        if (a.warnCount != b.warnCount) {
            return a.warnCount > b.warnCount;
        }
        const float aMetric = (std::max)(a.maxRootStepM, (std::max)(a.maxBoneStepM, a.faceMeanBindDeltaMm * 0.001f));
        const float bMetric = (std::max)(b.maxRootStepM, (std::max)(b.maxBoneStepM, b.faceMeanBindDeltaMm * 0.001f));
        if (aMetric != bMetric) {
            return aMetric > bMetric;
        }
        return a.motionIndex < b.motionIndex;
    });

    const size_t topCount = (opts.topK > 0) ? (std::min)(opts.topK, includedSlotIndices.size()) : includedSlotIndices.size();

    const auto tEnd = std::chrono::steady_clock::now();
    const double elapsedMs = std::chrono::duration<double, std::milli>(tEnd - tStart).count();

    jb.KVBool("ok", true);
    jb.KVString("modelPath", modelHandle != kInvalidHandle ? mfs.GetFullPath(modelHandle) : "");
    jb.KVUInt("totalMotions", totalMotions);
    jb.KVUInt("matchedMotions", matchedIndices.size());
    jb.KVUInt("auditedMotions", auditedCount);
    jb.KVUInt("failedLoadMotions", failedLoadCount);
    jb.KVDouble("elapsedMs", elapsedMs);
    jb.KVString("partitionMode", PartitionModeToName(opts.partitionMode));
    jb.KVBool("evalDrivenBones", opts.evalDrivenBones);
    jb.KVUInt("criticalMotionsCount", criticalMotionsCount);
    jb.KVUInt("warningMotionsCount", warningMotionsCount);
    jb.KVUInt("infoMotionsCount", infoMotionsCount);
    jb.KVUInt("cleanMotionsCount", cleanMotionsCount);

    jb.Key("anomalyCountsByCode");
    jb.BeginObject();
    for (const auto& kv : anomalyMotionsByCode) {
        jb.KVUInt(kv.first, kv.second);
    }
    jb.EndObject();

    jb.Key("anomalyInstancesByCode");
    jb.BeginObject();
    for (const auto& kv : anomalyInstancesByCode) {
        jb.KVUInt(kv.first, kv.second);
    }
    jb.EndObject();

    jb.Key("topAnomalousMotions");
    jb.BeginArray();
    for (size_t i = 0; i < topCount; ++i) {
        const AuditedMotionEntry& e = slots[includedSlotIndices[i]];
        jb.BeginObject();
        jb.KVUInt("motionIndex", e.motionIndex);
        jb.KVString("motionName", e.motionName);
        jb.KVString("motionPath", e.motionPath);
        jb.KVUInt("numFrames", e.numFrames);
        jb.KVDouble("durationSeconds", e.durationSeconds);
        jb.KVString("resolvedPartition", e.resolvedPartition);
        jb.KVBool("isDeltaMotion", e.isDeltaMotion);
        jb.KVBool("hasAffectedMaskMismatch", e.hasAffectedMaskMismatch);
        jb.KVString("motionGeneration", MetroMotion::MotionGenerationToName(e.generation));
        jb.KVBool("isPatched", e.isPatched);
        jb.KVString("maxSeverity", SeverityToString(e.maxSeverity));
        jb.KVUInt("criticalCount", e.criticalCount);
        jb.KVUInt("warnCount", e.warnCount);
        jb.KVUInt("infoCount", e.infoCount);
        jb.KVDouble("maxRootStepM", e.maxRootStepM);
        jb.KVDouble("maxBoneStepM", e.maxBoneStepM);
        jb.KVDouble("faceMeanBindDeltaMm", e.faceMeanBindDeltaMm);
        jb.Key("anomalyCodes");
        jb.BeginArray();
        for (const CharString& c : e.anomalyCodes) jb.ValueString(c);
        jb.EndArray();
        jb.Key("topAnomalies");
        jb.BeginArray();
        const size_t keepAnoms = (std::min)(e.allAnomalies.size(), scast<size_t>(5));
        for (size_t k = 0; k < keepAnoms; ++k) {
            WriteAnomalyJson(jb, e.allAnomalies[k]);
        }
        jb.EndArray();
        jb.EndObject();
    }
    jb.EndArray();

    if (!opts.jsonlOutPath.empty()) {
        jb.KVString("jsonlOutPath", opts.jsonlOutPath);
        jb.KVBool("jsonlWritten", jsonlOpened);
    }

    jb.EndObject();
    return jb.Str();
}

CharString AnimationAnalyzer::InspectBoneMetricsJson(MetroModel* loadedModel, MyHandle modelHandle,
                                                     const EvaluatedPose* livePose, const EvaluatedPose* prevPose, float liveDt,
                                                     const MetroMotion* activeMotion, int motionIdx, float timeSec,
                                                     const CharString& boneFilter, uint32_t sectionMask,
                                                     AnimPartitionMode partMode, int explicitPartIdx, bool evalDriven,
                                                     const EvaluatedPose* prev2Pose, float livePrevDt,
                                                     RootMotionMode rootMode) {
    AppSession& session = AppSession::Get();
    std::lock_guard<std::recursive_mutex> lock(session.Mutex());

    std::unique_ptr<MetroModel> tempModel;
    MetroModel* mdl = nullptr;
    JsonBuilder jb;
    jb.BeginObject();

    if (!LoadTempModelIfNeeded(loadedModel, modelHandle, tempModel, mdl)) {
        jb.KVBool("ok", false);
        jb.KVString("error", "No model loaded or failed to parse model");
        jb.EndObject();
        return jb.Str();
    }

    const MetroSkeleton* skel = mdl->GetSkeleton();
    if (!skel || skel->GetNumBones() == 0) {
        jb.KVBool("ok", false);
        jb.KVString("error", "Model has no skeleton");
        jb.EndObject();
        return jb.Str();
    }

    auto evalCur = std::make_unique<EvaluatedPose>();
    auto evalPrev = std::make_unique<EvaluatedPose>();
    auto evalPrev2 = std::make_unique<EvaluatedPose>();
    std::unique_ptr<MetroMotion> localMotionOwner;

    const EvaluatedPose* pose = nullptr;
    const EvaluatedPose* prev = nullptr;
    const EvaluatedPose* prev2 = nullptr;
    const MetroMotion* mot = activeMotion;
    float dt = 0.0f;
    float prevDt = 0.0f;
    float usedTimeSec = std::isfinite(timeSec) ? (std::max)(0.0f, timeSec) : 0.0f;
    int usedMotionIdx = motionIdx;
    const bool isLive = (livePose != nullptr);

    if (isLive) {
        pose = livePose;
        if (prevPose != nullptr && prevPose->numBones == livePose->numBones && std::isfinite(liveDt) && liveDt > 1e-6f) {
            prev = prevPose;
            dt = liveDt;
            if (prev2Pose != nullptr && prev2Pose->numBones == livePose->numBones && std::isfinite(livePrevDt) && livePrevDt > 1e-6f) {
                prev2 = prev2Pose;
                prevDt = livePrevDt;
            }
        }
    } else {
        PoseEvalOptions evalOpts;
        evalOpts.partitionMode = partMode;
        evalOpts.explicitPartitionIdx = explicitPartIdx;
        evalOpts.evalDrivenBones = evalDriven;
        evalOpts.lockRootMotion = false;
        evalOpts.rootMotionMode = rootMode;

        if (motionIdx >= 0 && scast<size_t>(motionIdx) < mdl->GetNumMotions()) {
            mot = LoadMotionStackOrFallback(mdl, scast<size_t>(motionIdx), localMotionOwner);
            if (!mot) {
                jb.KVBool("ok", false);
                jb.KVString("error", "Failed to load motion for bone metrics inspection");
                jb.EndObject();
                return jb.Str();
            }
            const float dur = mot->GetLoopCycleDurationInSeconds();
            if (dur > 0.0f && usedTimeSec > dur) {
                usedTimeSec = dur;
            }
            MetroPoseEvaluator::EvaluatePose(skel, mot, usedTimeSec, evalOpts, *evalCur);
            pose = evalCur.get();

            const float stepDt = 1.0f / 30.0f;
            const float prevTime = (std::max)(0.0f, usedTimeSec - stepDt);
            const float actualDt = usedTimeSec - prevTime;
            if (actualDt > 1e-6f) {
                MetroPoseEvaluator::EvaluatePose(skel, mot, prevTime, evalOpts, *evalPrev);
                prev = evalPrev.get();
                dt = actualDt;

                const float prev2Time = (std::max)(0.0f, prevTime - stepDt);
                const float actualPrevDt = prevTime - prev2Time;
                if (actualPrevDt > 1e-6f) {
                    MetroPoseEvaluator::EvaluatePose(skel, mot, prev2Time, evalOpts, *evalPrev2);
                    prev2 = evalPrev2.get();
                    prevDt = actualPrevDt;
                }
            }
        } else {
            usedMotionIdx = -1;
            usedTimeSec = 0.0f;
            mot = nullptr;
            MetroPoseEvaluator::EvaluateBindPose(skel, *evalCur);
            if (evalDriven && !skel->GetDrivenBones().empty()) {
                MetroPoseEvaluator::EvaluateDrivenBones(skel, *evalCur);
            }
            pose = evalCur.get();
        }
    }

    const CharString filterLower = ToLowerAscii(TrimAscii(boneFilter));
    int filterInt = -1;
    const bool filterIsInt = TryParseNonNegInt(filterLower, filterInt);

    const size_t numBones = (std::min)(pose->numBones, skel->GetNumBones());
    const auto& partitions = skel->GetPartitions();

    jb.KVBool("ok", true);
    jb.KVString("source", isLive ? "live" : "headless");
    jb.KVString("modelPath", modelHandle != kInvalidHandle ? MetroFileSystem::Get().GetFullPath(modelHandle) : "");
    jb.KVUInt("numBones", numBones);
    jb.KVInt("motionIndex", usedMotionIdx);
    jb.KVString("motionName", mot ? mot->GetName() : "");
    jb.KVDouble("timeSec", usedTimeSec);
    jb.KVDouble("dt", dt);
    jb.KVString("partitionMode", PartitionModeToName(partMode));
    jb.KVInt("resolvedPartitionIdx", pose->resolvedPartitionIdx);
    jb.KVString("resolvedPartitionName", pose->resolvedPartitionName);
    jb.KVBool("evalDrivenBones", evalDriven);
    jb.KVUInt("sectionMask", sectionMask);

    size_t returnedCount = 0;
    jb.Key("bones");
    jb.BeginArray();
    for (size_t i = 0; i < numBones; ++i) {
        const BoneSection sec = skel->GetBoneSection(i);
        if ((sectionMask & (1u << scast<uint32_t>(sec))) == 0u) {
            continue;
        }
        const CharString& bName = skel->GetBoneName(i);
        if (!BoneMatchesFilter(filterLower, filterInt, filterIsInt, i, bName)) {
            continue;
        }

        ++returnedCount;
        const size_t pIdx = skel->GetBoneParentIdx(i);
        const bool isRoot = (pIdx == MetroBone::InvalidIdx || pIdx >= numBones);
        const vec3 worldPos = WorldPosOf(pose->worldPose[i]);
        const vec3 eulerDeg = QuatToEulerDeg(pose->localRot[i]);
        const float bindDeltaMm = Length(pose->localPos[i] - skel->GetBonePosition(i)) * 1000.0f;
        const float bindDeltaDeg = QuatAngularDiffDeg(pose->localRot[i], skel->GetBoneRotation(i));

        float linVelMps = 0.0f;
        float angVelDps = 0.0f;
        float linAccelMps2 = 0.0f;
        if (prev != nullptr && dt > 1e-6f) {
            const vec3 prevWorld = WorldPosOf(prev->worldPose[i]);
            const vec3 curVel = (worldPos - prevWorld) / dt;
            linVelMps = Length(curVel);
            angVelDps = QuatAngularDiffDeg(prev->localRot[i], pose->localRot[i]) / dt;
            if (prev2 != nullptr && prevDt > 1e-6f) {
                const vec3 prev2World = WorldPosOf(prev2->worldPose[i]);
                const vec3 prevVel = (prevWorld - prev2World) / prevDt;
                const float avgDt = 0.5f * (dt + prevDt);
                if (avgDt > 1e-6f) {
                    linAccelMps2 = Length(curVel - prevVel) / avgDt;
                }
            }
        }

        jb.BeginObject();
        jb.KVUInt("index", i);
        jb.KVString("name", bName);
        if (isRoot) {
            jb.KVInt("parentIndex", -1);
            jb.KVString("parentName", "");
        } else {
            jb.KVUInt("parentIndex", pIdx);
            jb.KVString("parentName", skel->GetBoneName(pIdx));
        }
        jb.KVString("section", MetroSkeleton::BoneSectionToName(sec));
        jb.KVUInt("bodyPart", skel->GetBoneBodyPart(i));
        jb.Key("localPos"); WriteVec3(jb, pose->localPos[i]);
        jb.Key("worldPos"); WriteVec3(jb, worldPos);
        jb.Key("localRotQuat"); WriteQuatXYZW(jb, pose->localRot[i]);
        jb.Key("localEulerDeg"); WriteVec3(jb, eulerDeg);
        jb.KVDouble("bindDeltaMm", bindDeltaMm);
        jb.KVDouble("bindDeltaDeg", bindDeltaDeg);
        jb.KVDouble("linVelMps", linVelMps);
        jb.KVDouble("angVelDps", angVelDps);
        jb.KVDouble("linAccelMps2", linAccelMps2);
        jb.KVBool("drivenByMotion", pose->boneDrivenByMotion[i]);
        jb.KVBool("maskedByPartition", pose->boneMaskedByPartition[i]);
        jb.KVBool("drivenByBaseFace", pose->boneDrivenByBaseFace[i]);
        jb.KVBool("drivenByFaceDelta", pose->boneDrivenByFaceDelta[i]);
        jb.KVBool("drivenByProcedural", pose->boneDrivenByProcedural[i]);
        jb.KVBool("drivenByFaceFX", pose->boneDrivenByFaceFX[i]);

        jb.Key("partitionWeights");
        jb.BeginObject();
        for (const MetroPartition& part : partitions) {
            const uint8_t w = (i < part.infl.size()) ? part.infl[i] : 0u;
            jb.KVUInt(part.name, w);
        }
        jb.EndObject();

        jb.Key("curves");
        if (mot != nullptr) {
            jb.BeginObject();
            jb.Key("rot"); WriteCurveMeta(jb, mot->GetRotationCurve(i));
            jb.Key("pos"); WriteCurveMeta(jb, mot->GetPositionCurve(i));
            jb.Key("scale"); WriteCurveMeta(jb, mot->GetScaleCurve(i));
            jb.EndObject();
        } else {
            jb.ValueNull();
        }

        jb.EndObject();
    }
    jb.EndArray();
    jb.KVUInt("returnedBones", returnedCount);

    jb.EndObject();
    return jb.Str();
}

CharString AnimationAnalyzer::InspectFaceFXJson(MetroModel* loadedModel, MyHandle modelHandle,
                                                const CharString& explicitFaceFxVfsPath, const CharString& lang,
                                                const CharString& animFilter, size_t limit) {
    AppSession& session = AppSession::Get();
    std::lock_guard<std::recursive_mutex> lock(session.Mutex());

    std::unique_ptr<MetroModel> tempModel;
    MetroModel* mdl = nullptr;
    LoadTempModelIfNeeded(loadedModel, modelHandle, tempModel, mdl);
    const MetroSkeleton* skel = mdl ? mdl->GetSkeleton() : nullptr;

    const StringArray availableLanguages = skel ? MetroFaceFX::DiscoverAvailableLanguages(skel) : StringArray();

    MetroFaceFX ffx;
    bool loaded = false;
    CharString loadErr;

    if (!explicitFaceFxVfsPath.empty()) {
        const MyHandle fxHandle = session.ResolvePath(explicitFaceFxVfsPath);
        if (fxHandle == kInvalidHandle) {
            loadErr = "FaceFX file not found in VFS: " + explicitFaceFxVfsPath;
        } else {
            MemStream stream = MetroFileSystem::Get().OpenFileStream(fxHandle);
            if (!stream) {
                loadErr = "Failed to open FaceFX stream: " + explicitFaceFxVfsPath;
            } else {
                loaded = ffx.LoadFromData(stream, MetroFileSystem::Get().GetFullPath(fxHandle));
                if (!loaded) {
                    loadErr = "Failed to parse FaceFX archive: " + explicitFaceFxVfsPath;
                } else if (skel != nullptr) {
                    ffx.BindToSkeleton(skel);
                }
            }
        }
    } else if (skel != nullptr) {
        loaded = MetroFaceFX::FindAndLoadForSkeleton(skel, ffx, lang);
        if (!loaded) {
            loadErr = skel->GetFaceFX().empty()
                ? "Model skeleton has no FaceFX actor reference"
                : ("Failed to find or load FaceFX actor for skeleton ref: " + skel->GetFaceFX());
        }
    } else {
        loadErr = "No model skeleton or explicit FaceFX VFS path provided";
    }

    JsonBuilder jb;
    jb.BeginObject();
    if (!loaded) {
        jb.KVBool("ok", false);
        jb.KVString("error", loadErr);
        jb.KVString("skeletonFaceFXRef", skel ? skel->GetFaceFX() : "");
        jb.Key("availableLanguages");
        jb.BeginArray();
        for (const CharString& l : availableLanguages) jb.ValueString(l);
        jb.EndArray();
        jb.EndObject();
        return jb.Str();
    }

    jb.KVBool("ok", true);
    jb.KVString("actorName", ffx.GetActorName());
    jb.KVString("sourcePath", ffx.GetSourcePath());
    jb.KVString("skeletonFaceFXRef", skel ? skel->GetFaceFX() : "");

    jb.Key("availableLanguages");
    jb.BeginArray();
    for (const CharString& l : availableLanguages) {
        jb.ValueString(l);
    }
    jb.EndArray();

    const size_t numMaster = ffx.GetNumMasterBones();
    jb.KVUInt("numMasterBones", numMaster);
    jb.KVUInt("matchedSkeletonBones", ffx.GetMatchedBoneCount());

    jb.Key("masterBones");
    jb.BeginArray();
    for (size_t i = 0; i < numMaster; ++i) {
        jb.ValueString(ffx.GetMasterBoneName(i));
    }
    jb.EndArray();

    const CharString filterLower = ToLowerAscii(TrimAscii(animFilter));
    const size_t numAnims = ffx.GetNumAnims();
    jb.KVUInt("numAnims", numAnims);

    size_t matchedAnims = 0;
    size_t returnedAnims = 0;
    jb.Key("anims");
    jb.BeginArray();
    for (size_t i = 0; i < numAnims; ++i) {
        const FaceFXAnimInfo& info = ffx.GetAnimInfo(i);
        if (!filterLower.empty()) {
            const CharString fullLow = ToLowerAscii(info.groupName + "\\" + info.animName);
            if (fullLow.find(filterLower) == CharString::npos) {
                continue;
            }
        }
        ++matchedAnims;
        if (limit == 0 || returnedAnims < limit) {
            ++returnedAnims;
            const float dur = (std::max)(0.0f, info.endTime - info.startTime);
            jb.BeginObject();
            jb.KVUInt("index", i);
            jb.KVString("group", info.groupName);
            jb.KVString("name", info.animName);
            jb.KVDouble("startTime", info.startTime);
            jb.KVDouble("endTime", info.endTime);
            jb.KVDouble("duration", dur);
            jb.KVUInt("numCurves", info.numCurves);
            jb.EndObject();
        }
    }
    jb.EndArray();
    jb.KVUInt("matchedAnims", matchedAnims);
    jb.KVUInt("returnedAnims", returnedAnims);

    jb.EndObject();
    return jb.Str();
}

CharString AnimationAnalyzer::CompareMotionSeamJson(MetroModel* loadedModel, MyHandle modelHandle,
                                                    size_t motionIdxA, const CharString& sampleA,
                                                    size_t motionIdxB, const CharString& sampleB,
                                                    AnimPartitionMode partMode, int explicitPartIdx,
                                                    bool evalDriven, bool compareOriginalVsPatched,
                                                    size_t topBones) {
    std::unique_ptr<MetroModel> tempModel;
    MetroModel* mdl = loadedModel;
    if (!mdl && modelHandle != kInvalidHandle) {
        MemStream stream = MetroFileSystem::Get().OpenFileStream(modelHandle);
        if (stream) {
            tempModel = std::make_unique<MetroModel>();
            if (tempModel->LoadFromData(stream, modelHandle)) {
                mdl = tempModel.get();
            } else {
                tempModel.reset();
            }
        }
    }

    auto makeErr = [](const CharString& msg) {
        JsonBuilder ej;
        ej.BeginObject();
        ej.KVBool("ok", false);
        ej.KVString("error", msg);
        ej.EndObject();
        return ej.Str();
    };

    if (!mdl || !mdl->IsAnimated()) {
        return makeErr("No animated model available for compare_motion_seam");
    }
    const MetroSkeleton* skel = mdl->GetSkeleton();
    if (!skel || skel->GetNumBones() == 0) {
        return makeErr("Model has no skeleton");
    }
    const size_t totalMotions = mdl->GetNumMotions();
    if (motionIdxA >= totalMotions || motionIdxB >= totalMotions) {
        return makeErr("Motion index out of range");
    }

    const MetroFileSystem& mfs = MetroFileSystem::Get();
    auto loadMotionBySource = [&](size_t idx, bool forceOriginal, MetroMotion& outMot) -> bool {
        const CharString mpath = mdl->GetMotionPath(idx);
        const MyHandle fh = mfs.FindFile(mpath);
        if (fh == kInvalidHandle) {
            return false;
        }
        const bool fromOverlay = !forceOriginal && mfs.IsPatchOverlayEnabled() && mfs.HasPatchedFile(fh);
        MemStream st = forceOriginal
            ? mfs.OpenOriginalFileStream(fh)
            : mfs.OpenFileStream(fh);
        if (!st) {
            return false;
        }
        outMot = MetroMotion(mdl->GetMotionName(idx));
        if (!outMot.LoadFromData(st)) {
            return false;
        }
        outMot.SetLoadedFromPatchOverlay(fromOverlay);
        return true;
    };

    auto resolveSampleTime = [](const MetroMotion& mot, const CharString& spec, bool defaultEnd) -> float {
        const CharString s = ToLowerAscii(TrimAscii(spec));
        const float endT = (mot.GetCurveMaxTimeInSeconds() > 0.0f)
            ? mot.GetCurveMaxTimeInSeconds()
            : ((mot.GetNumFrames() > 1) ? (scast<float>(mot.GetNumFrames() - 1) / scast<float>(MetroMotion::kFrameRate)) : 0.0f);
        if (s.empty()) {
            return defaultEnd ? endT : 0.0f;
        }
        if (s == "start" || s == "first" || s == "f0") {
            return 0.0f;
        }
        if (s == "end" || s == "last" || s == "fend") {
            return endT;
        }
        char* endPtr = nullptr;
        const double val = std::strtod(s.c_str(), &endPtr);
        if (endPtr && endPtr != s.c_str() && std::isfinite(val)) {
            return Clamp(scast<float>(val), 0.0f, endT);
        }
        return defaultEnd ? endT : 0.0f;
    };

    MetroMotion activeA(mdl->GetMotionName(motionIdxA));
    MetroMotion activeB(mdl->GetMotionName(motionIdxB));
    if (!loadMotionBySource(motionIdxA, false, activeA)) {
        return makeErr("Failed to load motion_a: " + mdl->GetMotionName(motionIdxA));
    }
    if (!loadMotionBySource(motionIdxB, false, activeB)) {
        return makeErr("Failed to load motion_b: " + mdl->GetMotionName(motionIdxB));
    }

    const float timeA = resolveSampleTime(activeA, sampleA, true);
    const float timeB = resolveSampleTime(activeB, sampleB, false);

    PoseEvalOptions evalOpts;
    evalOpts.partitionMode = partMode;
    evalOpts.explicitPartitionIdx = explicitPartIdx;
    evalOpts.evalDrivenBones = evalDriven;
    evalOpts.rootMotionMode = RootMotionMode::RawInPlace;

    auto poseActA = std::make_unique<EvaluatedPose>();
    auto poseActB = std::make_unique<EvaluatedPose>();
    MetroPoseEvaluator::EvaluatePose(skel, &activeA, timeA, evalOpts, *poseActA);
    MetroPoseEvaluator::EvaluatePose(skel, &activeB, timeB, evalOpts, *poseActB);

    struct BoneDiffRow {
        size_t      boneIdx = 0;
        CharString  boneName;
        CharString  section;
        float       posDiffMm = 0.0f;
        float       rotDiffDeg = 0.0f;
    };

    struct SeamSummary {
        float       maxPosDiffMm = 0.0f;
        CharString  worstPosBone;
        float       maxRotDiffDeg = 0.0f;
        CharString  worstRotBone;
        MyArray<BoneDiffRow> topRows;
    };

    const size_t numBones = (std::min)(skel->GetNumBones(), EvaluatedPose::kMaxBones);
    auto computeSeam = [&](const EvaluatedPose& pA, const EvaluatedPose& pB, size_t maxTop) -> SeamSummary {
        SeamSummary sm;
        MyArray<BoneDiffRow> rows;
        rows.reserve(numBones);
        for (size_t b = 0; b < numBones; ++b) {
            const BoneSection sec = skel->GetBoneSection(b);
            if (sec == BoneSection::Face) {
                continue;
            }
            const vec3 wA = WorldPosOf(pA.worldPose[b]);
            const vec3 wB = WorldPosOf(pB.worldPose[b]);
            const float posMm = Length(wA - wB) * 1000.0f;
            const float rotDeg = QuatAngularDiffDeg(pA.localRot[b], pB.localRot[b]);

            if (posMm > sm.maxPosDiffMm) {
                sm.maxPosDiffMm = posMm;
                sm.worstPosBone = skel->GetBoneName(b);
            }
            if (rotDeg > sm.maxRotDiffDeg) {
                sm.maxRotDiffDeg = rotDeg;
                sm.worstRotBone = skel->GetBoneName(b);
            }
            if (maxTop > 0) {
                BoneDiffRow r;
                r.boneIdx = b;
                r.boneName = skel->GetBoneName(b);
                r.section = MetroSkeleton::BoneSectionToName(sec);
                r.posDiffMm = posMm;
                r.rotDiffDeg = rotDeg;
                rows.push_back(std::move(r));
            }
        }
        if (maxTop > 0 && !rows.empty()) {
            std::sort(rows.begin(), rows.end(), [](const BoneDiffRow& x, const BoneDiffRow& y) {
                if (x.posDiffMm != y.posDiffMm) return x.posDiffMm > y.posDiffMm;
                return x.rotDiffDeg > y.rotDiffDeg;
            });
            const size_t keep = (std::min)(maxTop, rows.size());
            sm.topRows.assign(rows.begin(), rows.begin() + keep);
        }
        return sm;
    };

    const SeamSummary activeSeam = computeSeam(*poseActA, *poseActB, topBones);

    auto writeSeamObj = [](JsonBuilder& jb, const SeamSummary& sm, bool includeBones) {
        jb.BeginObject();
        jb.KVDouble("maxPosDiffMm", sm.maxPosDiffMm);
        jb.KVString("worstPosBone", sm.worstPosBone);
        jb.KVDouble("maxRotDiffDeg", sm.maxRotDiffDeg);
        jb.KVString("worstRotBone", sm.worstRotBone);
        if (includeBones) {
            jb.Key("topBones");
            jb.BeginArray();
            for (const auto& r : sm.topRows) {
                jb.BeginObject();
                jb.KVUInt("boneIndex", r.boneIdx);
                jb.KVString("boneName", r.boneName);
                jb.KVString("section", r.section);
                jb.KVDouble("posDiffMm", r.posDiffMm);
                jb.KVDouble("rotDiffDeg", r.rotDiffDeg);
                jb.EndObject();
            }
            jb.EndArray();
        }
        jb.EndObject();
    };

    JsonBuilder jb;
    jb.BeginObject();
    jb.KVBool("ok", true);
    jb.KVBool("overlayEnabled", mfs.IsPatchOverlayEnabled());
    jb.KVUInt("activePatchedFileCount", mfs.GetPatchedFileCount());

    jb.Key("motionA");
    jb.BeginObject();
    jb.KVUInt("index", motionIdxA);
    jb.KVString("name", mdl->GetMotionName(motionIdxA));
    jb.KVString("path", mdl->GetMotionPath(motionIdxA));
    jb.KVString("generation", MetroMotion::MotionGenerationToName(activeA.GetGeneration()));
    jb.KVBool("isLooped", activeA.IsLoopedMotion());
    jb.KVUInt("numFrames", activeA.GetNumFrames());
    jb.KVDouble("curveMaxTimeSeconds", activeA.GetCurveMaxTimeInSeconds());
    jb.KVDouble("sampledTimeSec", timeA);
    jb.KVBool("loadedFromPatchOverlay", activeA.IsLoadedFromPatchOverlay());
    jb.EndObject();

    jb.Key("motionB");
    jb.BeginObject();
    jb.KVUInt("index", motionIdxB);
    jb.KVString("name", mdl->GetMotionName(motionIdxB));
    jb.KVString("path", mdl->GetMotionPath(motionIdxB));
    jb.KVString("generation", MetroMotion::MotionGenerationToName(activeB.GetGeneration()));
    jb.KVBool("isLooped", activeB.IsLoopedMotion());
    jb.KVUInt("numFrames", activeB.GetNumFrames());
    jb.KVDouble("curveMaxTimeSeconds", activeB.GetCurveMaxTimeInSeconds());
    jb.KVDouble("sampledTimeSec", timeB);
    jb.KVBool("loadedFromPatchOverlay", activeB.IsLoadedFromPatchOverlay());
    jb.EndObject();

    jb.Key("activeSeam");
    writeSeamObj(jb, activeSeam, true);

    if (compareOriginalVsPatched) {
        MetroMotion origA(mdl->GetMotionName(motionIdxA));
        MetroMotion origB(mdl->GetMotionName(motionIdxB));
        if (loadMotionBySource(motionIdxA, true, origA) && loadMotionBySource(motionIdxB, true, origB)) {
            const float origTimeA = resolveSampleTime(origA, sampleA, true);
            const float origTimeB = resolveSampleTime(origB, sampleB, false);
            auto poseOrigA = std::make_unique<EvaluatedPose>();
            auto poseOrigB = std::make_unique<EvaluatedPose>();
            MetroPoseEvaluator::EvaluatePose(skel, &origA, origTimeA, evalOpts, *poseOrigA);
            MetroPoseEvaluator::EvaluatePose(skel, &origB, origTimeB, evalOpts, *poseOrigB);

            const SeamSummary origSeam = computeSeam(*poseOrigA, *poseOrigB, 0);
            const SeamSummary driftA = computeSeam(*poseOrigA, *poseActA, 0);
            const SeamSummary driftB = computeSeam(*poseOrigB, *poseActB, 0);

            jb.Key("originalVfxSeam");
            writeSeamObj(jb, origSeam, false);

            jb.Key("seamDeltaVsOriginal");
            jb.BeginObject();
            jb.KVDouble("maxPosDiffMmDelta", activeSeam.maxPosDiffMm - origSeam.maxPosDiffMm);
            jb.KVDouble("maxRotDiffDegDelta", activeSeam.maxRotDiffDeg - origSeam.maxRotDiffDeg);
            jb.EndObject();

            jb.Key("boundaryDriftVsOriginal");
            jb.BeginObject();
            jb.KVDouble("motionAMaxPosMm", driftA.maxPosDiffMm);
            jb.KVDouble("motionAMaxRotDeg", driftA.maxRotDiffDeg);
            jb.KVString("motionAWorstPosBone", driftA.worstPosBone);
            jb.KVString("motionAWorstRotBone", driftA.worstRotBone);
            jb.KVDouble("motionBMaxPosMm", driftB.maxPosDiffMm);
            jb.KVDouble("motionBMaxRotDeg", driftB.maxRotDiffDeg);
            jb.KVString("motionBWorstPosBone", driftB.worstPosBone);
            jb.KVString("motionBWorstRotBone", driftB.worstRotBone);
            jb.EndObject();
        }
    }

    jb.EndObject();
    return jb.Str();
}

} // namespace mex

#ifdef _MANAGED
#pragma managed(pop)
#endif
