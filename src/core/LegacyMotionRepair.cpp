#include "LegacyMotionRepair.h"
#include "metro/MetroFileSystem.h"
#include "metro/MetroMotionLegacy2010.h"
#include "metro/MetroSkeleton.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif

// Compile the native QP solver, B-spline encoder, and batch pool as pure unmanaged x64 code
#ifdef _MANAGED
#pragma managed(push, off)
#endif

namespace mex {

namespace {

static constexpr const char* kSolverVersion = "1.0.0";
static constexpr float kPiF = 3.14159265358979323846f;
static constexpr float kRadToDegF = 180.0f / kPiF;
static constexpr float kReduxQuatNormFactor = 0.000021580504f; // (1.0 / 32766.0) / sqrt(2.0)

enum MotionChunkIds : uint32_t {
    kMC_HeaderChunk = 0x00000000u,
    kMC_InfoChunk   = 0x00000001u,
    kMC_DataChunk   = 0x00000009u,
};

PACKED_STRUCT_BEGIN
struct ReduxDataHeaderRaw { // 32 bytes
    Bitset128   bonesMask;
    uint16_t    numLocators;
    uint16_t    numXforms;
    uint32_t    totalSize;
    uint64_t    unknown_0;
} PACKED_STRUCT_END;

static_assert(sizeof(ReduxDataHeaderRaw) == 32, "ReduxDataHeaderRaw must be 32 bytes");

inline CharString ToLowerAscii(const CharString& s) {
    CharString out = s;
    for (char& c : out) {
        c = scast<char>(std::tolower(scast<unsigned char>(c)));
    }
    return out;
}

inline CharString EscapeJson(const CharString& s) {
    CharString out;
    out.reserve(s.size() + 8);
    for (const char c : s) {
        switch (c) {
            case '\"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b";  break;
            case '\f': out += "\\f";  break;
            case '\n': out += "\\n";  break;
            case '\r': out += "\\r";  break;
            case '\t': out += "\\t";  break;
            default:
                if (scast<unsigned char>(c) < 0x20u) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", scast<unsigned int>(scast<unsigned char>(c)));
                    out += buf;
                } else {
                    out.push_back(c);
                }
                break;
        }
    }
    return out;
}

inline CharString GetCurrentTimestampUtc() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm utcTm = {};
#ifdef _WIN32
    gmtime_s(&utcTm, &t);
#else
    gmtime_r(&t, &utcTm);
#endif
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02dZ",
                  utcTm.tm_year + 1900, utcTm.tm_mon + 1, utcTm.tm_mday,
                  utcTm.tm_hour, utcTm.tm_min, utcTm.tm_sec);
    return CharString(buf);
}

inline vec4 NormalizeVec4Safe(const vec4& q) {
    const double len2 = scast<double>(q.x) * q.x + scast<double>(q.y) * q.y + scast<double>(q.z) * q.z + scast<double>(q.w) * q.w;
    if (len2 > 1e-18) {
        const double inv = 1.0 / std::sqrt(len2);
        return vec4(scast<float>(q.x * inv), scast<float>(q.y * inv), scast<float>(q.z * inv), scast<float>(q.w * inv));
    }
    return vec4(0.0f, 0.0f, 0.0f, 1.0f);
}

inline float QuatAngleDeg(const vec4& a, const vec4& b) {
    auto normD = [](const vec4& q, double out[4]) {
        const double len = std::sqrt(double(q.x) * q.x + double(q.y) * q.y + double(q.z) * q.z + double(q.w) * q.w);
        if (len > 1e-15) {
            out[0] = q.x / len; out[1] = q.y / len; out[2] = q.z / len; out[3] = q.w / len;
        } else {
            out[0] = 0.0; out[1] = 0.0; out[2] = 0.0; out[3] = 1.0;
        }
    };
    double qa[4], qb[4];
    normD(a, qa);
    normD(b, qb);
    double diff2 = 0.0, sum2 = 0.0;
    for (int i = 0; i < 4; ++i) {
        const double dm = qa[i] - qb[i];
        const double dp = qa[i] + qb[i];
        diff2 += dm * dm;
        sum2 += dp * dp;
    }
    const double nMinus = std::sqrt(diff2);
    const double nPlus = std::sqrt(sum2);
    return scast<float>(4.0 * std::atan2((std::min)(nMinus, nPlus), (std::max)(nMinus, nPlus)) * (180.0 / 3.14159265358979323846));
}

inline CharString NormalizeScopeFolder(const CharString& rawScope) {
    CharString s = rawScope.empty() ? "content\\motions\\" : rawScope;
    CharString out;
    out.reserve(s.size() + 1);
    for (char c : s) {
        if (c == '/') c = '\\';
        if (c == '\\' && !out.empty() && out.back() == '\\') {
            continue;
        }
        out.push_back(c);
    }
    while (!out.empty() && out.front() == '\\') {
        out.erase(out.begin());
    }
    if (!out.empty() && out.back() != '\\') {
        out.push_back('\\');
    }
    return out;
}

// Exact match to MetroMotion.cpp ComputeQuadraticBSplineWeights (uSkeleton_m.dll FUN_18003ff80)
inline void ComputeQuadBSplineWeightsD(const double kt[4], const double t, double& w0, double& w1, double& w2) {
    static constexpr double kEps = 1e-10;
    const double d1 = kt[2] - kt[1];
    if (d1 <= kEps) {
        w0 = 0.0;
        w1 = 1.0;
        w2 = 0.0;
        return;
    }
    const double d0 = kt[2] - kt[0];
    const double d2 = kt[3] - kt[1];
    auto clamp01 = [](double v) -> double { return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v); };
    const double u1 = clamp01((t - kt[1]) / d1);
    const double u0 = (d0 > kEps) ? clamp01((t - kt[0]) / d0) : u1;
    const double u2 = (d2 > kEps) ? clamp01((t - kt[1]) / d2) : u1;

    w2 = u2 * u1;
    const double tmp = (u0 + u1) - (u0 * u1);
    w0 = 1.0 - tmp;
    w1 = tmp - w2;
}

// Solves tridiagonal system a[i]*x[i-1] + b[i]*x[i] + c[i]*x[i+1] = d[i] (0 <= i < m) via Thomas algorithm
bool SolveTridiagonal(const MyArray<double>& a,
                      const MyArray<double>& b,
                      const MyArray<double>& c,
                      const MyArray<double>& d,
                      MyArray<double>& outX) {
    const size_t m = b.size();
    if (m == 0) {
        outX.clear();
        return true;
    }
    MyArray<double> cPrime(m, 0.0);
    MyArray<double> dPrime(m, 0.0);

    if (std::fabs(b[0]) < 1e-15) {
        return false;
    }
    cPrime[0] = (m > 1) ? (c[0] / b[0]) : 0.0;
    dPrime[0] = d[0] / b[0];

    for (size_t i = 1; i < m; ++i) {
        const double denom = b[i] - a[i] * cPrime[i - 1];
        if (std::fabs(denom) < 1e-15) {
            return false;
        }
        cPrime[i] = (i + 1 < m) ? (c[i] / denom) : 0.0;
        dPrime[i] = (d[i] - a[i] * dPrime[i - 1]) / denom;
    }

    outX.resize(m);
    outX[m - 1] = dPrime[m - 1];
    for (size_t i = m - 1; i > 0; --i) {
        outX[i - 1] = dPrime[i - 1] - cPrime[i - 1] * outX[i];
    }
    return true;
}

// Fits N+1 quadratic B-spline control points C[0..N] at midpoint knots K[0..N] to reproduce
// unit 4A quaternions Q[0..N-1] at integer 30fps frames t_f = f / 30.0.
bool FitQuadraticBSplineQuat(const MyArray<vec4>& quats4A,
                             MyArray<float>& outKnots,
                             MyArray<vec4>& outCtrlPts,
                             uint8_t& outDegree) {
    const size_t n = quats4A.size();
    outKnots.clear();
    outCtrlPts.clear();
    if (n == 0) {
        return false;
    }

    // Continuous hemisphere alignment
    MyArray<vec4> q(n);
    q[0] = NormalizeVec4Safe(quats4A[0]);
    for (size_t f = 1; f < n; ++f) {
        vec4 cur = NormalizeVec4Safe(quats4A[f]);
        const float dot = q[f - 1].x * cur.x + q[f - 1].y * cur.y + q[f - 1].z * cur.z + q[f - 1].w * cur.w;
        if (dot < 0.0f) {
            cur = -cur;
        }
        q[f] = cur;
    }

    if (n == 1) {
        outDegree = 0;
        outKnots = { 0.0f };
        outCtrlPts = { q[0] };
        return true;
    }

    if (n == 2) {
        outDegree = 1;
        outKnots = { 0.0f, 1.0f / 30.0f };
        outCtrlPts = { q[0], q[1] };
        return true;
    }

    // M = n + 1 knots matching Redux's ~4.17ms (0.125 frame) lead-in/lead-out knots so looped
    // animations preserve smooth non-zero tangent velocity across f=0..1 instead of braking at t=0.
    const size_t mKnots = n + 1;
    outDegree = 2;
    outKnots.resize(mKnots);
    MyArray<double> K(mKnots);
    K[0] = 0.0;
    for (size_t j = 1; j < n; ++j) {
        K[j] = (scast<double>(j) - 0.5) / 30.0;
    }
    if (n >= 4) {
        K[1] = 0.125 / 30.0;
        K[n - 1] = (scast<double>(n - 1) - 0.125) / 30.0;
    }
    K[n] = scast<double>(n - 1) / 30.0;
    for (size_t j = 0; j < mKnots; ++j) {
        outKnots[j] = scast<float>(K[j]);
    }

    // Unknowns: C[1 .. n-1] (size m = n - 1), with C[0] = q[0] and C[n] = q[n-1]
    const size_t m = n - 1;
    MyArray<double> triA(m, 0.0);
    MyArray<double> triB(m, 0.0);
    MyArray<double> triC(m, 0.0);
    MyArray<double> rhs[4];
    for (int k = 0; k < 4; ++k) {
        rhs[k].assign(m, 0.0);
    }

    auto comp = [](const vec4& v, int k) -> double {
        switch (k) {
            case 0: return scast<double>(v.x);
            case 1: return scast<double>(v.y);
            case 2: return scast<double>(v.z);
            default: return scast<double>(v.w);
        }
    };

    // Equations for integer frames f = 1 .. n - 2 (row r = f - 1 in 0 .. n - 3)
    for (size_t f = 1; f <= n - 2; ++f) {
        const size_t r = f - 1;
        const double tf = scast<double>(f) / 30.0;
        const size_t i0 = f - 1;
        const size_t i1 = f;
        const size_t i2 = f + 1;
        const size_t i3 = (f + 2 < mKnots) ? (f + 2) : (mKnots - 1);
        const double kt[4] = { K[i0], K[i1], K[i2], K[i3] };

        double w0 = 0.0, w1 = 1.0, w2 = 0.0;
        ComputeQuadBSplineWeightsD(kt, tf, w0, w1, w2);

        // C[f-1] * w0 + C[f] * w1 + C[f+1] * w2 = q[f]
        triB[r] = w1;
        triC[r] = w2; // always interior because f+1 <= n-1
        if (f == 1) {
            // C[0] = q[0] is known
            triA[r] = 0.0;
            for (int k = 0; k < 4; ++k) {
                rhs[k][r] = comp(q[f], k) - w0 * comp(q[0], k);
            }
        } else {
            triA[r] = w0;
            for (int k = 0; k < 4; ++k) {
                rhs[k][r] = comp(q[f], k);
            }
        }
    }

    // Final equation (row m - 1 = n - 2) for C[n - 1]: evaluate at knot K[n - 1]
    {
        const size_t r = m - 1;
        const double tMid = K[n - 1];
        const double kt[4] = { K[n - 2], K[n - 1], K[n], K[n] };
        double w0 = 0.0, w1 = 1.0, w2 = 0.0;
        ComputeQuadBSplineWeightsD(kt, tMid, w0, w1, w2);

        triA[r] = w0;
        triB[r] = w1;
        triC[r] = 0.0;
        const float alphaEnd = (n >= 4) ? 0.875f : 0.5f;
        vec4 qMid = NormalizeVec4Safe(vec4(
            (1.0f - alphaEnd) * q[n - 2].x + alphaEnd * q[n - 1].x,
            (1.0f - alphaEnd) * q[n - 2].y + alphaEnd * q[n - 1].y,
            (1.0f - alphaEnd) * q[n - 2].z + alphaEnd * q[n - 1].z,
            (1.0f - alphaEnd) * q[n - 2].w + alphaEnd * q[n - 1].w));
        for (int k = 0; k < 4; ++k) {
            rhs[k][r] = comp(qMid, k) - w2 * comp(q[n - 1], k);
        }
    }

    MyArray<double> sol[4];
    for (int k = 0; k < 4; ++k) {
        if (!SolveTridiagonal(triA, triB, triC, rhs[k], sol[k])) {
            return false;
        }
    }

    outCtrlPts.resize(mKnots);
    outCtrlPts[0] = q[0];
    for (size_t r = 0; r < m; ++r) {
        outCtrlPts[r + 1] = NormalizeVec4Safe(vec4(
            scast<float>(sol[0][r]),
            scast<float>(sol[1][r]),
            scast<float>(sol[2][r]),
            scast<float>(sol[3][r])));
    }
    outCtrlPts[n] = q[n - 1];

    // Verify normalized degree-2 B-spline accuracy at integer frames; if fast rotation or sharp impact
    // causes Euclidean B-spline control points to overshoot S^3 (> 0.10 deg), fall back to exact
    // degree-1 unit-keyframe Slerp (native Redux CompressedQuat ctype=5, degree=1, err < 0.004 deg).
    float maxFitErrDeg = 0.0f;
    for (size_t f = 1; f + 1 < n; ++f) {
        const double tf = scast<double>(f) / 30.0;
        const size_t i0 = f - 1;
        const size_t i1 = f;
        const size_t i2 = f + 1;
        const size_t i3 = (f + 2 < mKnots) ? (f + 2) : (mKnots - 1);
        const double kt[4] = { K[i0], K[i1], K[i2], K[i3] };
        double w0 = 0.0, w1 = 1.0, w2 = 0.0;
        ComputeQuadBSplineWeightsD(kt, tf, w0, w1, w2);

        vec4 q0 = outCtrlPts[i0];
        vec4 q1 = outCtrlPts[i1];
        vec4 q2 = outCtrlPts[i2];
        if (q0.x * q1.x + q0.y * q1.y + q0.z * q1.z + q0.w * q1.w < 0.0f) q1 = -q1;
        if (q1.x * q2.x + q1.y * q2.y + q1.z * q2.z + q1.w * q2.w < 0.0f) q2 = -q2;

        const vec4 evalQ = NormalizeVec4Safe(vec4(
            scast<float>(w0 * q0.x + w1 * q1.x + w2 * q2.x),
            scast<float>(w0 * q0.y + w1 * q1.y + w2 * q2.y),
            scast<float>(w0 * q0.z + w1 * q1.z + w2 * q2.z),
            scast<float>(w0 * q0.w + w1 * q1.w + w2 * q2.w)));
        const float errDeg = QuatAngleDeg(q[f], evalQ);
        if (errDeg > maxFitErrDeg) {
            maxFitErrDeg = errDeg;
        }
    }

    if (maxFitErrDeg > 0.10f) {
        outDegree = 1;
        outKnots.resize(n);
        outCtrlPts.resize(n);
        for (size_t f = 0; f < n; ++f) {
            outKnots[f] = scast<float>(scast<double>(f) / 30.0);
            outCtrlPts[f] = q[f];
        }
    }

    return true;
}

inline int16_t QuantizeQuatCompWithLsb(const float v, const int desiredLsb) {
    const float scaled = v / kReduxQuatNormFactor;
    int q = scast<int>(std::llround((scaled - scast<float>(desiredLsb)) * 0.5f)) * 2 + desiredLsb;
    const int maxVal = desiredLsb ? 32767 : 32766;
    const int minVal = desiredLsb ? -32767 : -32766;
    if (q > maxVal) q = maxVal;
    if (q < minVal) q = minVal;
    return scast<int16_t>(q);
}

void AppendU32(BytesArray& buf, uint32_t v, const bool bswap) {
    if (bswap) v = _byteswap_ulong(v);
    const uint8_t* p = rcast<const uint8_t*>(&v);
    buf.insert(buf.end(), p, p + 4);
}

void AppendU16(BytesArray& buf, uint16_t v, const bool bswap) {
    if (bswap) v = _byteswap_ushort(v);
    const uint8_t* p = rcast<const uint8_t*>(&v);
    buf.insert(buf.end(), p, p + 2);
}

void AppendF32(BytesArray& buf, float v, const bool bswap) {
    uint32_t bits = 0;
    std::memcpy(&bits, &v, 4);
    AppendU32(buf, bits, bswap);
}

// Encodes 4A quaternion control points into exact Redux CompressedQuat (ctype=5, dim=4, flags=1) binary curve
bool EncodeCompressedQuatCurve(const MyArray<float>& knots,
                               const MyArray<vec4>& ctrlPts4A,
                               const uint8_t degree,
                               const bool bswap,
                               BytesArray& outBytes) {
    outBytes.clear();
    const size_t n = knots.size();
    if (n == 0 || n != ctrlPts4A.size() || n > 65535) {
        return false;
    }

    const uint32_t header =
        scast<uint32_t>(n & 0xFFFFu) |
        (scast<uint32_t>(AttribCurveType::CompressedQuat) << 16) |
        (scast<uint32_t>(degree & 0xFu) << 20) |
        (4u << 24) |
        (1u << 28);

    const float maxT = knots.back();
    const float rawTimingScale = (maxT > 1e-6f) ? (65535.0f / maxT) : 1.0f;

    outBytes.reserve(8 + n * 8);
    AppendU32(outBytes, header, bswap);
    AppendF32(outBytes, rawTimingScale, bswap);

    for (size_t i = 0; i < n; ++i) {
        int rawT = scast<int>(std::llround(scast<double>(knots[i]) * scast<double>(rawTimingScale)));
        if (rawT < 0) rawT = 0;
        if (rawT > 65535) rawT = 65535;
        AppendU16(outBytes, scast<uint16_t>(rawT), bswap);
    }

    for (size_t i = 0; i < n; ++i) {
        const vec4 q = NormalizeVec4Safe(ctrlPts4A[i]);
        const float c[4] = { q.x, q.y, q.z, q.w };
        int perm = 0;
        float bestAbs = std::fabs(c[0]);
        for (int k = 1; k < 4; ++k) {
            const float a = std::fabs(c[k]);
            if (a > bestAbs) {
                bestAbs = a;
                perm = k;
            }
        }
        const int wsign = (c[perm] < 0.0f) ? 1 : 0;

        float r[3];
        int ri = 0;
        for (int k = 0; k < 4; ++k) {
            if (k != perm) {
                r[ri++] = c[k];
            }
        }

        const int16_t qx = QuantizeQuatCompWithLsb(r[0], (perm >> 1) & 1);
        const int16_t qy = QuantizeQuatCompWithLsb(r[1], perm & 1);
        const int16_t qz = QuantizeQuatCompWithLsb(r[2], wsign);

        AppendU16(outBytes, scast<uint16_t>(qx), bswap);
        AppendU16(outBytes, scast<uint16_t>(qy), bswap);
        AppendU16(outBytes, scast<uint16_t>(qz), bswap);
    }

    return true;
}

// Encodes 4A quaternion keyframes into native Redux Uncompressed (ctype=4, dim=4, flags=1) binary curve.
// Used only for extreme long/high-RPM machine clips where uint16 knot time quantization would exceed 0.15 deg.
bool EncodeUncompressedQuatCurve(const MyArray<float>& knots,
                                 const MyArray<vec4>& ctrlPts4A,
                                 const uint8_t degree,
                                 const bool bswap,
                                 BytesArray& outBytes) {
    outBytes.clear();
    const size_t n = knots.size();
    if (n == 0 || n != ctrlPts4A.size() || n > 65535) {
        return false;
    }
    const uint32_t header =
        scast<uint32_t>(n & 0xFFFFu) |
        (scast<uint32_t>(AttribCurveType::Uncompressed) << 16) |
        (scast<uint32_t>(degree & 0xFu) << 20) |
        (4u << 24) |
        (1u << 28);

    outBytes.reserve(4 + n * 20);
    AppendU32(outBytes, header, bswap);
    for (size_t i = 0; i < n; ++i) {
        AppendF32(outBytes, knots[i], bswap);
    }
    for (size_t i = 0; i < n; ++i) {
        const vec4 q = NormalizeVec4Safe(ctrlPts4A[i]);
        AppendF32(outBytes, q.x, bswap);
        AppendF32(outBytes, q.y, bswap);
        AppendF32(outBytes, q.z, bswap);
        AppendF32(outBytes, q.w, bswap);
    }
    return true;
}

// Computes exact serialized byte length of a Redux curve from its header
size_t ComputeRawCurveByteSize(const uint8_t* ptr, const size_t maxAvail, const bool bswap, const size_t fallbackDim) {
    if (!ptr || maxAvail < 4) {
        return 0;
    }
    uint32_t hdr = 0;
    std::memcpy(&hdr, ptr, 4);
    if (bswap) {
        hdr = _byteswap_ulong(hdr);
    }

    const size_t numPoints = scast<size_t>(hdr & 0xFFFFu);
    const AttribCurveType ctype = scast<AttribCurveType>((hdr >> 16) & 0xFu);
    size_t dim = scast<size_t>((hdr >> 24) & 0xFu);
    if (dim == 0 || dim > 4) {
        dim = fallbackDim;
    }

    size_t sz = 4;
    switch (ctype) {
        case AttribCurveType::Empty:
        case AttribCurveType::Invalid:
        case AttribCurveType::Unknown_3:
        case AttribCurveType::Unknown_6:
            sz = 4;
            break;
        case AttribCurveType::OneValue:
            sz = 4 + dim * sizeof(float);
            break;
        case AttribCurveType::Uncompressed:
            sz = 4 + numPoints * (1 + dim) * sizeof(float);
            break;
        case AttribCurveType::CompressedPos:
            sz = 4 + sizeof(float) + sizeof(vec3) * 2 + numPoints * 4 * sizeof(uint16_t);
            break;
        case AttribCurveType::CompressedQuat:
            sz = 4 + sizeof(float) + numPoints * 4 * sizeof(uint16_t);
            break;
        default:
            sz = 4;
            break;
    }

    return (sz <= maxAvail) ? sz : maxAvail;
}

float ComputeBoneLeverMeters(const MetroSkeleton* skeleton, const size_t boneIdx) {
    if (!skeleton || boneIdx >= skeleton->GetNumBones()) {
        return 0.85f;
    }
    const size_t numBones = skeleton->GetNumBones();
    MyArray<vec3> worldPos(numBones, vec3(0.0f));
    MyArray<mat4> worldMat(numBones, mat4(1.0f));
    for (size_t i = 0; i < numBones; ++i) {
        const size_t parent = skeleton->GetBoneParentIdx(i);
        mat4 local = MatFromQuat(skeleton->GetBoneRotation(i));
        local[3] = vec4(skeleton->GetBonePosition(i), 1.0f);
        if (parent != kInvalidValue && parent < i) {
            worldMat[i] = worldMat[parent] * local;
        } else {
            worldMat[i] = local;
        }
        worldPos[i] = vec3(worldMat[i][3]);
    }

    // Mark descendants of boneIdx
    MyArray<uint8_t> isDesc(numBones, 0);
    isDesc[boneIdx] = 1;
    float maxDist = 0.25f;
    for (size_t i = boneIdx + 1; i < numBones; ++i) {
        const size_t parent = skeleton->GetBoneParentIdx(i);
        if (parent != kInvalidValue && parent < numBones && isDesc[parent]) {
            isDesc[i] = 1;
            const vec3 d = worldPos[i] - worldPos[boneIdx];
            const float dist = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
            if (dist > maxDist) {
                maxDist = dist;
            }
        }
    }
    return maxDist;
}

bool ExtractReduxRawBytes(const MyHandle handle, BytesArray& outBytes) {
    outBytes.clear();
    MemStream stream = MetroFileSystem::Get().OpenOriginalFileStream(handle);
    if (!stream || stream.Length() == 0) {
        return false;
    }
    outBytes.resize(stream.Length());
    stream.ReadToBuffer(outBytes.data(), outBytes.size());
    return true;
}

CharString ExtractJsonStringField(const CharString& text, const CharString& key) {
    const CharString needle = "\"" + key + "\"";
    const size_t keyPos = text.find(needle);
    if (keyPos == CharString::npos) {
        return kEmptyString;
    }
    const size_t colonPos = text.find(':', keyPos + needle.size());
    if (colonPos == CharString::npos) {
        return kEmptyString;
    }
    const size_t firstQuote = text.find('\"', colonPos + 1);
    if (firstQuote == CharString::npos) {
        return kEmptyString;
    }
    CharString result;
    for (size_t i = firstQuote + 1; i < text.size(); ++i) {
        if (text[i] == '\\' && i + 1 < text.size()) {
            const char nx = text[++i];
            if (nx == '\"' || nx == '\\' || nx == '/') result.push_back(nx);
            else if (nx == 'n') result.push_back('\n');
            else if (nx == 't') result.push_back('\t');
            else result.push_back(nx);
        } else if (text[i] == '\"') {
            break;
        } else {
            result.push_back(text[i]);
        }
    }
    return result;
}

size_t ExtractJsonUintField(const CharString& text, const CharString& key) {
    const CharString needle = "\"" + key + "\"";
    const size_t keyPos = text.find(needle);
    if (keyPos == CharString::npos) {
        return 0;
    }
    const size_t colonPos = text.find(':', keyPos + needle.size());
    if (colonPos == CharString::npos) {
        return 0;
    }
    size_t p = colonPos + 1;
    while (p < text.size() && (text[p] == ' ' || text[p] == '\t' || text[p] == '\r' || text[p] == '\n')) {
        ++p;
    }
    size_t val = 0;
    while (p < text.size() && text[p] >= '0' && text[p] <= '9') {
        val = val * 10 + scast<size_t>(text[p] - '0');
        ++p;
    }
    return val;
}

} // namespace

float RepairBoneQuaternionsBoxQP(const MyArray<vec4>& quats4A,
                                 const bool isLooped,
                                 const float halfLsb,
                                 MyArray<vec4>& outQuats4A,
                                 const MyArray<vec3>* rawXyz4A,
                                 float* outOrigMaxD2Deg,
                                 float* outFixedMaxD2Deg) {
    const size_t n = quats4A.size();
    outQuats4A = quats4A;
    if (outOrigMaxD2Deg) *outOrigMaxD2Deg = 0.0f;
    if (outFixedMaxD2Deg) *outFixedMaxD2Deg = 0.0f;
    if (n < 3) {
        return 0.0f;
    }

    // 1. Continuous hemisphere alignment
    MyArray<vec4> q(n);
    MyArray<double> signs(n, 1.0);
    q[0] = NormalizeVec4Safe(quats4A[0]);
    for (size_t f = 1; f < n; ++f) {
        vec4 cur = NormalizeVec4Safe(quats4A[f]);
        const float d = q[f - 1].x * cur.x + q[f - 1].y * cur.y + q[f - 1].z * cur.z + q[f - 1].w * cur.w;
        if (d < 0.0f) {
            cur = -cur;
            signs[f] = -1.0;
        }
        q[f] = cur;
    }

    // 2. Exact +-h feasible interval for w[f]
    const double h = scast<double>(halfLsb);
    MyArray<double> wOrig(n);
    MyArray<double> wLo(n);
    MyArray<double> wHi(n);
    MyArray<double> w(n);
    bool anyNearSingularity = false;

    for (size_t f = 0; f < n; ++f) {
        double ax = 0.0, ay = 0.0, az = 0.0;
        if (rawXyz4A && rawXyz4A->size() == n) {
            ax = std::fabs(scast<double>((*rawXyz4A)[f].x));
            ay = std::fabs(scast<double>((*rawXyz4A)[f].y));
            az = std::fabs(scast<double>((*rawXyz4A)[f].z));
        } else {
            ax = std::fabs(scast<double>(q[f].x));
            ay = std::fabs(scast<double>(q[f].y));
            az = std::fabs(scast<double>(q[f].z));
        }

        const double dxMin = (ax > h) ? (ax - h) : 0.0;
        const double dyMin = (ay > h) ? (ay - h) : 0.0;
        const double dzMin = (az > h) ? (az - h) : 0.0;
        const double sMin2 = dxMin * dxMin + dyMin * dyMin + dzMin * dzMin;

        const double dxMax = ax + h;
        const double dyMax = ay + h;
        const double dzMax = az + h;
        const double sMax2 = dxMax * dxMax + dyMax * dyMax + dzMax * dzMax;

        const double absWMax = (sMin2 < 1.0) ? std::sqrt(1.0 - sMin2) : 0.0;
        const double absWMin = (sMax2 < 1.0) ? std::sqrt(1.0 - sMax2) : 0.0;

        wOrig[f] = scast<double>(q[f].w);
        if (std::fabs(wOrig[f]) < 0.025 || absWMin == 0.0) {
            anyNearSingularity = true;
        }

        if (absWMin <= 1e-12) {
            // Inside w ~= 0 dead-zone: BOTH magnitude and sign of w are free within [-absWMax, +absWMax]
            wLo[f] = -absWMax;
            wHi[f] = +absWMax;
        } else if (wOrig[f] >= 0.0) {
            wLo[f] = absWMin;
            wHi[f] = absWMax;
        } else {
            wLo[f] = -absWMax;
            wHi[f] = -absWMin;
        }

        if (wLo[f] > wHi[f]) {
            std::swap(wLo[f], wHi[f]);
        }
        w[f] = (wOrig[f] < wLo[f]) ? wLo[f] : ((wOrig[f] > wHi[f]) ? wHi[f] : wOrig[f]);
    }

    // Measure original 2nd-difference w wobble near singularity
    auto measureNearSingularityD2Deg = [&](const MyArray<double>& arr) -> float {
        double maxD2 = 0.0;
        for (size_t f = 1; f + 1 < n; ++f) {
            const double minW = (std::min)(std::fabs(wOrig[f]), (std::min)(std::fabs(wOrig[f - 1]), std::fabs(wOrig[f + 1])));
            if (minW < 0.018) {
                const double d2 = std::fabs(arr[f - 1] - 2.0 * arr[f] + arr[f + 1]);
                if (d2 > maxD2) {
                    maxD2 = d2;
                }
            }
        }
        // Small-angle: dTheta_rad ~= 2 * dW
        return scast<float>(maxD2 * 2.0 * scast<double>(kRadToDegF));
    };

    if (outOrigMaxD2Deg) {
        *outOrigMaxD2Deg = measureNearSingularityD2Deg(wOrig);
    }

    if (!anyNearSingularity) {
        outQuats4A = q;
        if (outFixedMaxD2Deg) *outFixedMaxD2Deg = outOrigMaxD2Deg ? *outOrigMaxD2Deg : 0.0f;
        return 0.0f;
    }

    // 3. Determine periodic ring if looped and endpoints match in hemisphere
    const float loopDot = q[0].x * q[n - 1].x + q[0].y * q[n - 1].y + q[0].z * q[n - 1].z + q[0].w * q[n - 1].w;
    const bool usePeriodic = isLooped && (n >= 5) && (loopDot > 0.995f);

    static constexpr int kIterations = 500;
    static constexpr double kRegEps = 1e-4;

    if (usePeriodic) {
        // Period M = n - 1 (frame n-1 is same instant as frame 0)
        const size_t M = n - 1;
        // Intersect seam boxes if non-empty
        double seamLo = (std::max)(wLo[0], wLo[n - 1]);
        double seamHi = (std::min)(wHi[0], wHi[n - 1]);
        if (seamLo <= seamHi) {
            wLo[0] = seamLo;
            wHi[0] = seamHi;
            if (w[0] < seamLo) w[0] = seamLo;
            if (w[0] > seamHi) w[0] = seamHi;
        }

        for (int iter = 0; iter < kIterations; ++iter) {
            for (size_t f = 0; f < M; ++f) {
                const size_t fm2 = (f + M - 2) % M;
                const size_t fm1 = (f + M - 1) % M;
                const size_t fp1 = (f + 1) % M;
                const size_t fp2 = (f + 2) % M;
                const double rhs = 4.0 * (w[fm1] + w[fp1]) - (w[fm2] + w[fp2]) + kRegEps * wOrig[f];
                double val = rhs / (6.0 + kRegEps);
                if (val < wLo[f]) val = wLo[f];
                if (val > wHi[f]) val = wHi[f];
                w[f] = val;
            }
        }
        w[n - 1] = (w[0] < wLo[n - 1]) ? wLo[n - 1] : ((w[0] > wHi[n - 1]) ? wHi[n - 1] : w[0]);
    } else {
        // Non-looped (transition / one-shot) clips: strictly pin boundary anchors f=0 and f=n-1
        // to wOrig so A.F_end -> B.F_0 transition seams (30->30, 30->120, 120->30) never drift or flip sign!
        w[0] = wOrig[0];
        w[n - 1] = wOrig[n - 1];
        for (int iter = 0; iter < kIterations; ++iter) {
            for (size_t f = 1; f + 1 < n; ++f) {
                double diag = kRegEps;
                double rhs = kRegEps * wOrig[f];

                // Term i = f - 1 (exists if f >= 2): (w[f-2] - 2*w[f-1] + w[f])^2
                if (f >= 2) {
                    diag += 1.0;
                    rhs += 2.0 * w[f - 1] - w[f - 2];
                }
                // Term i = f (exists if 1 <= f <= n - 2): (w[f-1] - 2*w[f] + w[f+1])^2
                if (f >= 1 && f + 1 < n) {
                    diag += 4.0;
                    rhs += 2.0 * (w[f - 1] + w[f + 1]);
                }
                // Term i = f + 1 (exists if f + 2 < n): (w[f] - 2*w[f+1] + w[f+2])^2
                if (f + 2 < n) {
                    diag += 1.0;
                    rhs += 2.0 * w[f + 1] - w[f + 2];
                }

                double val = (diag > 1e-12) ? (rhs / diag) : wOrig[f];
                if (val < wLo[f]) val = wLo[f];
                if (val > wHi[f]) val = wHi[f];
                w[f] = val;
            }
        }
    }

    if (outFixedMaxD2Deg) {
        *outFixedMaxD2Deg = measureNearSingularityD2Deg(w);
    }

    // 4. Reproject onto unit sphere S^3
    float maxDeltaDeg = 0.0f;
    outQuats4A.resize(n);
    for (size_t f = 0; f < n; ++f) {
        const double wf = (w[f] < -1.0) ? -1.0 : ((w[f] > 1.0) ? 1.0 : w[f]);
        const double targetXyz = std::sqrt((std::max)(0.0, 1.0 - wf * wf));
        const double x = scast<double>(q[f].x);
        const double y = scast<double>(q[f].y);
        const double z = scast<double>(q[f].z);
        const double xyzLen = std::sqrt(x * x + y * y + z * z);

        vec4 fixed;
        if (xyzLen > 1e-9) {
            const double scale = targetXyz / xyzLen;
            fixed = NormalizeVec4Safe(vec4(
                scast<float>(x * scale),
                scast<float>(y * scale),
                scast<float>(z * scale),
                scast<float>(wf)));
        } else {
            fixed = vec4(0.0f, 0.0f, 0.0f, wf >= 0.0 ? 1.0f : -1.0f);
        }

        outQuats4A[f] = fixed;
        const float deltaDeg = QuatAngleDeg(q[f], fixed);
        if (deltaDeg > maxDeltaDeg) {
            maxDeltaDeg = deltaDeg;
        }
    }

    return maxDeltaDeg;
}

LegacyMotionDeadzoneDiag AnalyzeLegacyMotionDeadzone(const MetroMotion& motion,
                                                     const MetroSkeleton* skeleton) {
    LegacyMotionDeadzoneDiag diag;
    diag.generation = motion.GetGeneration();
    diag.loadedFromPatchOverlay = motion.IsLoadedFromPatchOverlay();

    const size_t numFrames = motion.GetNumFrames();
    if (diag.generation != MotionGeneration::Legacy30Fps || numFrames < 3) {
        return diag;
    }

    const size_t numBones = motion.GetNumBones();
    const bool isLooped = motion.IsLoopedMotion();
    MyArray<vec4> quats4A(numFrames);
    MyArray<vec4> fixed4A;

    for (size_t b = 0; b < numBones; ++b) {
        if (!motion.HasRotationCurve(b)) {
            continue;
        }
        const AttributeCurve* rc = motion.GetRotationCurve(b);
        if (!rc || rc->type == AttribCurveType::OneValue || rc->points.size() < 3) {
            continue;
        }

        float minAbsW = 1.0f;
        for (size_t f = 0; f < numFrames; ++f) {
            const float t = scast<float>(f) / scast<float>(MetroMotion::kFrameRate);
            const quat qEx = motion.SampleBoneRotation(b, t, quat(1.0f, 0.0f, 0.0f, 0.0f));
            // Unswizzle MetroEX quat -> 4A space vec4(x, y, z, w)
            quats4A[f] = vec4(qEx.z, qEx.y, qEx.x, qEx.w);
            const float aw = std::fabs(qEx.w);
            if (aw < minAbsW) {
                minAbsW = aw;
            }
        }

        // Fast reject bones that never approach the 180-degree dropped-w singularity
        if (minAbsW >= 0.014f) {
            continue;
        }

        float origD2Deg = 0.0f;
        float fixedD2Deg = 0.0f;
        const float maxDeltaDeg = RepairBoneQuaternionsBoxQP(
            quats4A, isLooped, kReduxM2HalfLsb, fixed4A, nullptr, &origD2Deg, &fixedD2Deg);

        // Require genuine dropped-w quantization kink near w ~= 0 (sharp >=0.38 deg 2nd-diff spike
        // that smooths down by at least 40% inside the feasible +-halfLsb quantization box).
        if (origD2Deg >= 0.38f && fixedD2Deg < origD2Deg * 0.60f && maxDeltaDeg >= 0.12f) {
            LegacyBoneDeadzoneInfo binfo;
            binfo.boneIdx = b;
            binfo.boneName = (skeleton && b < skeleton->GetNumBones())
                ? skeleton->GetBoneName(b)
                : ("bone_" + std::to_string(b));
            binfo.minAbsW = minAbsW;
            binfo.origMaxD2Deg = origD2Deg;
            binfo.repairedMaxD2Deg = fixedD2Deg;
            binfo.maxDeltaDeg = maxDeltaDeg;
            const float leverM = ComputeBoneLeverMeters(skeleton, b);
            binfo.estimatedWobbleMm = leverM * (maxDeltaDeg * (kPiF / 180.0f)) * 1000.0f;

            diag.affectedBones.push_back(binfo);
            diag.hasDeadzone = true;

            if (binfo.origMaxD2Deg > diag.worstWJumpDeg) {
                diag.worstWJumpDeg = binfo.origMaxD2Deg;
                diag.repairedWJumpDeg = binfo.repairedMaxD2Deg;
                diag.worstBoneIdx = b;
                diag.worstBoneName = binfo.boneName;
                diag.estimatedFootWobbleMm = binfo.estimatedWobbleMm;
            }
        }
    }

    return diag;
}

bool EncodeRepairedReduxM2(const BytesArray& origReduxM2,
                           const std::unordered_map<size_t, MyArray<vec4>>& repairedRot4AByBone,
                           BytesArray& outM2,
                           CharString& outError,
                           float* outRoundTripMaxErrDeg) {
    outM2.clear();
    outError.clear();
    if (outRoundTripMaxErrDeg) *outRoundTripMaxErrDeg = 0.0f;

    if (origReduxM2.size() < 64) {
        outError = "Original Redux .m2 is too small";
        return false;
    }

    // 1. Parse raw top-level chunks verbatim
    struct RawChunk {
        uint32_t    id = 0;
        size_t      offset = 0;
        size_t      size = 0;
    };
    MyArray<RawChunk> chunks;
    size_t headerChunkIdx = kInvalidValue;
    size_t infoChunkIdx = kInvalidValue;
    size_t dataChunkIdx = kInvalidValue;

    size_t cursor = 0;
    while (cursor + 8 <= origReduxM2.size()) {
        uint32_t cid = 0, csize = 0;
        std::memcpy(&cid, origReduxM2.data() + cursor, 4);
        std::memcpy(&csize, origReduxM2.data() + cursor + 4, 4);
        cursor += 8;
        if (cursor + csize > origReduxM2.size()) {
            outError = "Truncated chunk in original Redux .m2";
            return false;
        }
        const size_t idx = chunks.size();
        chunks.push_back({ cid, cursor, csize });
        if (cid == kMC_HeaderChunk) headerChunkIdx = idx;
        else if (cid == kMC_InfoChunk) infoChunkIdx = idx;
        else if (cid == kMC_DataChunk) dataChunkIdx = idx;
        cursor += csize;
    }

    if (headerChunkIdx == kInvalidValue || infoChunkIdx == kInvalidValue || dataChunkIdx == kInvalidValue) {
        outError = "Missing required chunks (0/1/9) in original Redux .m2";
        return false;
    }

    const RawChunk& hdrChunk = chunks[headerChunkIdx];
    const RawChunk& infoChunk = chunks[infoChunkIdx];
    const RawChunk& dataChunk = chunks[dataChunkIdx];

    if (hdrChunk.size < 12 || infoChunk.size < 62 || dataChunk.size < sizeof(ReduxDataHeaderRaw)) {
        outError = "Unexpected Redux .m2 chunk size";
        return false;
    }

    uint32_t version = 0;
    uint16_t numBones = 0;
    std::memcpy(&version, origReduxM2.data() + hdrChunk.offset, 4);
    std::memcpy(&numBones, origReduxM2.data() + hdrChunk.offset + 8, 2);
    if (version != MetroMotion::kMVersionRedux) {
        outError = "Not a Redux (v15) .m2 motion";
        return false;
    }

    uint32_t numFrames = 0;
    uint32_t origMotionsDataSize = 0;
    uint32_t origMotionsOffsetsSize = 0;
    std::memcpy(&numFrames, origReduxM2.data() + infoChunk.offset + 14, 4);
    std::memcpy(&origMotionsDataSize, origReduxM2.data() + infoChunk.offset + 38, 4);
    std::memcpy(&origMotionsOffsetsSize, origReduxM2.data() + infoChunk.offset + 42, 4);

    if (origMotionsOffsetsSize < sizeof(ReduxDataHeaderRaw) || origMotionsOffsetsSize > dataChunk.size) {
        outError = "Invalid motionsOffsetsSize in original Redux .m2";
        return false;
    }

    const uint8_t* origData = origReduxM2.data() + dataChunk.offset;
    const size_t origDataSize = dataChunk.size;

    ReduxDataHeaderRaw dataHdrRaw = {};
    std::memcpy(&dataHdrRaw, origData, sizeof(ReduxDataHeaderRaw));

    Bitset128 hdrBonesMask = {};
    for (int i = 0; i < 4; ++i) {
        hdrBonesMask.dwords[i] = _byteswap_ulong(dataHdrRaw.bonesMask.dwords[i]);
    }
    const uint16_t numLocators = _byteswap_ushort(dataHdrRaw.numLocators);
    const uint16_t numXforms = _byteswap_ushort(dataHdrRaw.numXforms);
    const size_t numHeaderBones = hdrBonesMask.CountOnes();
    const size_t stopBswapIdx = (numHeaderBones * 2) + (scast<size_t>(numLocators) * 3) + (numXforms ? 2 : 0);

    const size_t tableEntries = (origMotionsOffsetsSize - sizeof(ReduxDataHeaderRaw)) / sizeof(uint32_t);
    MyArray<uint32_t> origOffsets(tableEntries, 0);
    for (size_t i = 0; i < tableEntries; ++i) {
        uint32_t off = 0;
        std::memcpy(&off, origData + sizeof(ReduxDataHeaderRaw) + i * sizeof(uint32_t), sizeof(uint32_t));
        if (i < stopBswapIdx) {
            off = _byteswap_ulong(off);
        }
        origOffsets[i] = off;
    }

    // Map boneIdx -> rotation table slot index (flatIdx * 3 + 0)
    std::unordered_map<size_t, size_t> slotToBoneRot;
    for (size_t boneIdx = 0, flatIdx = 0; boneIdx < numBones && boneIdx < 128; ++boneIdx) {
        if (hdrBonesMask.IsPresent(boneIdx)) {
            const size_t idxQ = flatIdx * 3 + 0;
            if (idxQ < tableEntries && repairedRot4AByBone.find(boneIdx) != repairedRot4AByBone.end()) {
                slotToBoneRot[idxQ] = boneIdx;
            }
            ++flatIdx;
        }
    }

    // 2. Rebuild MC_DataChunk: header (32B) + offsetsTable (tableEntries * 4B) + curves
    BytesArray newDataChunk;
    newDataChunk.reserve(origDataSize + 8192);
    newDataChunk.insert(newDataChunk.end(), origData, origData + origMotionsOffsetsSize);

    MyArray<uint32_t> newOffsets(tableEntries, 0);
    // Deduplicate untouched shared curves by (origOffset, needBSwap)
    std::unordered_map<uint64_t, uint32_t> copiedCurveMap;

    auto align4 = [&]() {
        while ((newDataChunk.size() & 3u) != 0u) {
            newDataChunk.push_back(0u);
        }
    };

    for (size_t idx = 0; idx < tableEntries; ++idx) {
        const bool needBSwap = (idx < stopBswapIdx);

        auto repIt = slotToBoneRot.find(idx);
        if (repIt != slotToBoneRot.end()) {
            const size_t boneIdx = repIt->second;
            const MyArray<vec4>& targetQuats = repairedRot4AByBone.at(boneIdx);

            MyArray<float> knots;
            MyArray<vec4> ctrlPts;
            uint8_t degree = 2;
            if (!FitQuadraticBSplineQuat(targetQuats, knots, ctrlPts, degree)) {
                outError = "Failed to fit quadratic B-spline for bone " + std::to_string(boneIdx);
                return false;
            }

            BytesArray curveBytes;
            bool useUncompressed = false;
            if (targetQuats.size() >= 2) {
                float maxStepDeg = 0.0f;
                for (size_t f = 1; f < targetQuats.size(); ++f) {
                    const float stepDeg = QuatAngleDeg(targetQuats[f - 1], targetQuats[f]);
                    if (stepDeg > maxStepDeg) maxStepDeg = stepDeg;
                }
                const float halfTickFrames = (0.5f / 65535.0f) * scast<float>(targetQuats.size() - 1);
                if (halfTickFrames * maxStepDeg > 0.12f) {
                    useUncompressed = true;
                }
            }
            const bool encodedOk = useUncompressed
                ? EncodeUncompressedQuatCurve(knots, ctrlPts, degree, needBSwap, curveBytes)
                : EncodeCompressedQuatCurve(knots, ctrlPts, degree, needBSwap, curveBytes);
            if (!encodedOk) {
                outError = "Failed to encode quaternion curve for bone " + std::to_string(boneIdx);
                return false;
            }

            align4();
            newOffsets[idx] = scast<uint32_t>(newDataChunk.size());
            newDataChunk.insert(newDataChunk.end(), curveBytes.begin(), curveBytes.end());
        } else {
            const uint32_t origOff = origOffsets[idx];
            if (origOff < sizeof(ReduxDataHeaderRaw) || origOff + 4 > origDataSize) {
                newOffsets[idx] = origOff;
                continue;
            }

            const uint64_t dedupKey = (scast<uint64_t>(origOff) << 1) | (needBSwap ? 1ull : 0ull);
            auto dupIt = copiedCurveMap.find(dedupKey);
            if (dupIt != copiedCurveMap.end()) {
                newOffsets[idx] = dupIt->second;
                continue;
            }

            const size_t fallbackDim = ((idx < numHeaderBones * 3) && (idx % 3 == 0)) ? 4 : 3;
            const size_t curveLen = ComputeRawCurveByteSize(origData + origOff, origDataSize - origOff, needBSwap, fallbackDim);
            if (curveLen < 4) {
                outError = "Invalid untouched curve length at slot " + std::to_string(idx);
                return false;
            }

            align4();
            const uint32_t dstOff = scast<uint32_t>(newDataChunk.size());
            newDataChunk.insert(newDataChunk.end(), origData + origOff, origData + origOff + curveLen);
            newOffsets[idx] = dstOff;
            copiedCurveMap[dedupKey] = dstOff;
        }
    }

    // Write updated offsetsTable into newDataChunk
    for (size_t idx = 0; idx < tableEntries; ++idx) {
        uint32_t v = newOffsets[idx];
        if (idx < stopBswapIdx) {
            v = _byteswap_ulong(v);
        }
        std::memcpy(newDataChunk.data() + sizeof(ReduxDataHeaderRaw) + idx * sizeof(uint32_t), &v, sizeof(uint32_t));
    }

    // Patch MotionDataHeader_Redux.totalSize preserving original byte order convention
    const uint32_t origTotalLE = dataHdrRaw.totalSize;
    const uint32_t origTotalBE = _byteswap_ulong(dataHdrRaw.totalSize);
    const bool totalIsBE = (origTotalBE == scast<uint32_t>(origDataSize) || origTotalBE == origMotionsDataSize);
    const uint32_t newDataSizeU32 = scast<uint32_t>(newDataChunk.size());
    const uint32_t patchedTotal = totalIsBE ? _byteswap_ulong(newDataSizeU32) :
                                  (origTotalLE == scast<uint32_t>(origDataSize) ? newDataSizeU32 : _byteswap_ulong(newDataSizeU32));
    std::memcpy(newDataChunk.data() + offsetof(ReduxDataHeaderRaw, totalSize), &patchedTotal, sizeof(uint32_t));

    // 3. Reassemble full .m2 preserving chunk order and any extra chunks
    outM2.reserve(origReduxM2.size() + 8192);
    for (size_t ci = 0; ci < chunks.size(); ++ci) {
        const RawChunk& ch = chunks[ci];
        if (ci == infoChunkIdx) {
            BytesArray infoBytes(origReduxM2.begin() + ch.offset, origReduxM2.begin() + ch.offset + ch.size);
            std::memcpy(infoBytes.data() + 38, &newDataSizeU32, sizeof(uint32_t));
            std::memcpy(infoBytes.data() + 42, &origMotionsOffsetsSize, sizeof(uint32_t));
            AppendU32(outM2, ch.id, false);
            AppendU32(outM2, scast<uint32_t>(infoBytes.size()), false);
            outM2.insert(outM2.end(), infoBytes.begin(), infoBytes.end());
        } else if (ci == dataChunkIdx) {
            AppendU32(outM2, ch.id, false);
            AppendU32(outM2, newDataSizeU32, false);
            outM2.insert(outM2.end(), newDataChunk.begin(), newDataChunk.end());
        } else {
            AppendU32(outM2, ch.id, false);
            AppendU32(outM2, scast<uint32_t>(ch.size), false);
            outM2.insert(outM2.end(), origReduxM2.begin() + ch.offset, origReduxM2.begin() + ch.offset + ch.size);
        }
    }

    // 4. Built-in round-trip self-verification via MetroMotion::LoadFromData
    MetroMotion verifyMotion("verify");
    MemStream verifyStream(outM2.data(), outM2.size(), false);
    if (!verifyMotion.LoadFromData(verifyStream)) {
        outError = "Round-trip verification failed: MetroMotion::LoadFromData returned false";
        outM2.clear();
        return false;
    }

    float worstErrDeg = 0.0f;
    for (const auto& kv : repairedRot4AByBone) {
        const size_t boneIdx = kv.first;
        const MyArray<vec4>& target = kv.second;
        const size_t checkN = (std::min)(target.size(), verifyMotion.GetNumFrames());
        for (size_t f = 0; f < checkN; ++f) {
            const float t = scast<float>(f) / scast<float>(MetroMotion::kFrameRate);
            const quat qEx = verifyMotion.SampleBoneRotation(boneIdx, t, quat(1.0f, 0.0f, 0.0f, 0.0f));
            const vec4 qBack(qEx.z, qEx.y, qEx.x, qEx.w);
            const float errDeg = QuatAngleDeg(target[f], qBack);
            if (errDeg > worstErrDeg) {
                worstErrDeg = errDeg;
            }
        }
    }

    if (outRoundTripMaxErrDeg) {
        *outRoundTripMaxErrDeg = worstErrDeg;
    }

    if (worstErrDeg > 0.25f) {
        outError = "Round-trip verification error too high: " + std::to_string(worstErrDeg) + " deg";
        outM2.clear();
        return false;
    }

    return true;
}

fs::path LegacyMotionPatchManager::GetExecutableDir() {
#ifdef _WIN32
    wchar_t buf[MAX_PATH] = {};
    const DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        return fs::path(buf).parent_path();
    }
#endif
    std::error_code ec;
    return fs::current_path(ec);
}

fs::path LegacyMotionPatchManager::GetDefaultPatchDir(const fs::path& exeDir) {
    const fs::path base = exeDir.empty() ? GetExecutableDir() : exeDir;
    return base / "patches" / "m33_legacy_motions";
}

CharString LegacyMotionPatchManager::RepairModeToName(const LegacyRepairMode mode) {
    switch (mode) {
        case LegacyRepairMode::Metro2033GoldMaster: return "metro_2033_2010";
        case LegacyRepairMode::ReduxSelfRepair:
        default:                                    return "redux_self_repair";
    }
}

bool LegacyMotionPatchManager::LoadManifest(const fs::path& patchDir, LegacyPatchManifest& outManifest) {
    outManifest = LegacyPatchManifest();
    outManifest.patchDir = patchDir;

    std::error_code ec;
    if (patchDir.empty() || !fs::exists(patchDir, ec) || !fs::is_directory(patchDir, ec)) {
        return false;
    }

    // Count .m2 files on disk
    size_t diskFiles = 0;
    const fs::path contentDir = patchDir / "content";
    if (fs::exists(contentDir, ec) && fs::is_directory(contentDir, ec)) {
        for (auto it = fs::recursive_directory_iterator(contentDir, fs::directory_options::skip_permission_denied, ec);
             !ec && it != fs::recursive_directory_iterator();
             it.increment(ec)) {
            if (it->is_regular_file(ec)) {
                ++diskFiles;
            } else {
                ec.clear();
            }
        }
    }
    outManifest.fileCountOnDisk = diskFiles;

    const fs::path manifestPath = patchDir / "manifest.json";
    if (fs::exists(manifestPath, ec) && fs::is_regular_file(manifestPath, ec)) {
        std::ifstream f(manifestPath, std::ifstream::binary);
        if (f.good()) {
            CharString text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
            outManifest.exists = true;
            outManifest.solverVersion = ExtractJsonStringField(text, "solverVersion");
            outManifest.timestampUtc = ExtractJsonStringField(text, "timestampUtc");
            outManifest.modeName = ExtractJsonStringField(text, "mode");
            outManifest.metro2033Path = ExtractJsonStringField(text, "metro2033Path");
            outManifest.repairedCount = ExtractJsonUintField(text, "repairedCount");
            outManifest.repairedFrom2010Count = ExtractJsonUintField(text, "repairedFrom2010Count");
            outManifest.repairedFromReduxCount = ExtractJsonUintField(text, "repairedFromReduxCount");
            return true;
        }
    }

    if (diskFiles > 0) {
        outManifest.exists = true;
        outManifest.modeName = "unknown";
        outManifest.repairedCount = diskFiles;
        return true;
    }

    return false;
}

bool LegacyMotionPatchManager::ActivateExistingPatchOverlay(const fs::path& patchDir, const bool enabled) {
    MetroFileSystem& mfs = MetroFileSystem::Get();
    LegacyPatchManifest manifest;
    if (LoadManifest(patchDir, manifest) && manifest.exists && manifest.fileCountOnDisk > 0) {
        mfs.SetPatchOverlayRoot(patchDir);
        mfs.SetPatchOverlayEnabled(enabled);
        return true;
    }
    mfs.ClearPatchOverlay();
    mfs.SetPatchOverlayEnabled(enabled);
    return false;
}

bool LegacyMotionPatchManager::DeletePatchCache(const fs::path& patchDir, CharString& outError) {
    outError.clear();
    MetroFileSystem& mfs = MetroFileSystem::Get();
    mfs.ClearPatchOverlay();

    std::error_code ec;
    if (patchDir.empty()) {
        return true;
    }

    if (fs::exists(patchDir, ec)) {
        fs::remove_all(patchDir, ec);
        if (ec) {
            outError = "Failed to delete patch cache directory (" + patchDir.u8string() + "): " + ec.message();
            return false;
        }
    }

    // Also clean any leftover staging folder
    const fs::path stagingDir = fs::path(patchDir.wstring() + L".staging");
    ec.clear();
    if (fs::exists(stagingDir, ec)) {
        fs::remove_all(stagingDir, ec);
    }

    LogPrint(LogLevel::Info, "Deleted legacy motion patch cache: " + patchDir.u8string());
    return true;
}

bool LegacyMotionPatchManager::ScanCurrentVfsLegacyStats(LegacyVfsScanStats& outStats,
                                                         const CharString& scopeFolder,
                                                         const bool scanDeadzones) {
    outStats = LegacyVfsScanStats();
    const MetroFileSystem& mfs = MetroFileSystem::Get();
    outStats.overlayEnabled = mfs.IsPatchOverlayEnabled();
    outStats.overlayDir = mfs.GetPatchOverlayRoot().u8string();
    outStats.currentlyPatchedCount = mfs.GetPatchedFileCount();

    if (mfs.Empty()) {
        return false;
    }

    const CharString normScope = NormalizeScopeFolder(scopeFolder);
    const MyArray<MyHandle> files = mfs.FindFilesInFolder(normScope, ".m2", true);
    outStats.totalMotions = files.size();

    for (const MyHandle h : files) {
        MemStream origStream = mfs.OpenOriginalFileStream(h);
        if (!origStream) {
            continue;
        }

        MetroMotion motion(mfs.GetName(h));
        if (!motion.LoadHeader(origStream)) {
            continue;
        }

        switch (motion.GetGeneration()) {
            case MotionGeneration::Legacy30Fps: {
                ++outStats.legacy30FpsCount;
                if (scanDeadzones) {
                    origStream.SetCursor(0);
                    if (motion.LoadFromData(origStream)) {
                        const LegacyMotionDeadzoneDiag dz = AnalyzeLegacyMotionDeadzone(motion, nullptr);
                        if (dz.hasDeadzone) {
                            ++outStats.deadzoneAffectedCount;
                        }
                    }
                }
            } break;
            case MotionGeneration::Native120Fps:
                ++outStats.native120FpsCount;
                break;
            case MotionGeneration::Static:
                ++outStats.staticCount;
                break;
            default:
                ++outStats.otherVersionCount;
                break;
        }
    }

    return true;
}

bool LegacyMotionPatchManager::RunBatchRepair(const LegacyRepairConfig& cfg,
                                              const LegacyRepairProgressFn& progressFn,
                                              const volatile bool* cancelFlag,
                                              LegacyRepairReport& outReport) {
    const auto tStart = std::chrono::steady_clock::now();
    outReport = LegacyRepairReport();
    outReport.modeName = RepairModeToName(cfg.mode);
    outReport.timestampUtc = GetCurrentTimestampUtc();

    MetroFileSystem& mfs = MetroFileSystem::Get();
    if (mfs.Empty()) {
        outReport.errorMessage = "No Metro VFS archive is currently loaded";
        return false;
    }

    const fs::path targetDir = cfg.outputDir.empty() ? GetDefaultPatchDir(GetExecutableDir()) : cfg.outputDir;
    const fs::path stagingDir = fs::path(targetDir.wstring() + L".staging");
    outReport.outputDir = targetDir;
    outReport.metro2033Path = cfg.metro2033Path;

    // 1. Optional: open original Metro 2033 (2010) archive/folder index
    Legacy2010ArchiveIndex m2010Index;
    if (cfg.mode == LegacyRepairMode::Metro2033GoldMaster) {
        if (cfg.metro2033Path.empty()) {
            outReport.errorMessage = "Metro 2033 (2010) folder path is empty";
            return false;
        }
        CharString idxErr;
        if (!m2010Index.Open(cfg.metro2033Path, idxErr)) {
            outReport.errorMessage = "Failed to open Metro 2033 (2010) source: " + idxErr;
            return false;
        }
        LogPrint(LogLevel::Info, "Opened Metro 2033 (2010) source (" + cfg.metro2033Path.u8string() + "): " +
                 std::to_string(m2010Index.GetTotalMotionCount()) + " motions (" +
                 std::to_string(m2010Index.GetHumanMotionCount()) + " human, " +
                 std::to_string(m2010Index.GetUpkOverrideCount()) + " UPK overrides)");
    }

    // 2. Collect candidate .m2 files from original VFS
    const CharString scope = NormalizeScopeFolder(cfg.scopeFolder);

    MyArray<MyHandle> allFiles = mfs.FindFilesInFolder(scope, ".m2", true);
    const CharString filterLo = ToLowerAscii(cfg.nameFilter);
    MyArray<std::pair<MyHandle, CharString>> candidates;
    candidates.reserve(allFiles.size());
    for (const MyHandle h : allFiles) {
        const CharString fullPath = mfs.GetFullPath(h);
        if (!filterLo.empty() && ToLowerAscii(fullPath).find(filterLo) == CharString::npos) {
            continue;
        }
        candidates.emplace_back(h, fullPath);
    }

    outReport.totalMotionsScanned = candidates.size();
    if (candidates.empty()) {
        outReport.errorMessage = "No .m2 motion files found in " + scope;
        return false;
    }

    // 3. Prepare clean staging directory
    std::error_code ec;
    if (fs::exists(stagingDir, ec)) {
        fs::remove_all(stagingDir, ec);
        ec.clear();
    }
    fs::create_directories(stagingDir, ec);
    if (ec) {
        outReport.errorMessage = "Failed to create staging directory: " + ec.message();
        return false;
    }

    auto cleanupStaging = [&]() {
        std::error_code cec;
        if (fs::exists(stagingDir, cec)) {
            fs::remove_all(stagingDir, cec);
        }
    };

    // 4. Multi-threaded repair worker pool
    const size_t hwThreads = (std::max)(1u, std::thread::hardware_concurrency());
    const size_t numWorkers = (std::min)(
        candidates.size(),
        (cfg.numThreads > 0) ? cfg.numThreads : (std::min)(hwThreads, size_t(8)));

    std::atomic<size_t> nextIdx{ 0 };
    std::atomic<size_t> doneCount{ 0 };
    std::atomic<size_t> legacy30Count{ 0 };
    std::atomic<size_t> native120Count{ 0 };
    std::atomic<size_t> staticCount{ 0 };
    std::atomic<size_t> deadzoneCount{ 0 };
    std::atomic<size_t> repairedCount{ 0 };
    std::atomic<size_t> from2010Count{ 0 };
    std::atomic<size_t> fromReduxCount{ 0 };
    std::atomic<size_t> skippedCleanCount{ 0 };
    std::atomic<size_t> failedCount{ 0 };

    std::mutex resultsMutex;
    std::mutex progressMutex;
    MyArray<LegacyRepairItemSummary> itemSummaries;
    itemSummaries.reserve(700);

    auto reportProgress = [&](const CharString& currentFile, const CharString& stage, bool force) {
        if (!progressFn) {
            return;
        }
        const size_t proc = doneCount.load();
        if (!force && (proc % 32 != 0) && proc != candidates.size()) {
            return;
        }
        std::lock_guard<std::mutex> lock(progressMutex);
        LegacyRepairProgress p;
        p.processed = proc;
        p.total = candidates.size();
        p.repaired = repairedCount.load();
        p.currentFile = currentFile;
        p.stage = stage;
        progressFn(p);
    };

    reportProgress("", "Scanning and repairing legacy 30 FPS motions...", true);

    auto isCancelled = [&]() -> bool {
        return cancelFlag != nullptr && (*cancelFlag);
    };

    auto workerFn = [&]() {
        while (!isCancelled()) {
            const size_t idx = nextIdx.fetch_add(1);
            if (idx >= candidates.size()) {
                break;
            }

            const MyHandle handle = candidates[idx].first;
            const CharString& vfsPath = candidates[idx].second;

            BytesArray origM2Bytes;
            if (!ExtractReduxRawBytes(handle, origM2Bytes)) {
                failedCount.fetch_add(1);
                doneCount.fetch_add(1);
                continue;
            }

            MetroMotion origMotion(vfsPath);
            {
                MemStream hdrStream(origM2Bytes.data(), origM2Bytes.size(), false);
                if (!origMotion.LoadHeader(hdrStream)) {
                    doneCount.fetch_add(1);
                    continue;
                }
            }

            const MotionGeneration gen = origMotion.GetGeneration();
            if (gen == MotionGeneration::Native120Fps) {
                native120Count.fetch_add(1);
                doneCount.fetch_add(1);
                reportProgress(vfsPath, "Scanning", false);
                continue;
            }
            if (gen == MotionGeneration::Static) {
                staticCount.fetch_add(1);
                doneCount.fetch_add(1);
                reportProgress(vfsPath, "Scanning", false);
                continue;
            }
            if (gen != MotionGeneration::Legacy30Fps) {
                doneCount.fetch_add(1);
                continue;
            }

            legacy30Count.fetch_add(1);

            // Full decode of original Redux .m2
            {
                MemStream fullStream(origM2Bytes.data(), origM2Bytes.size(), false);
                if (!origMotion.LoadFromData(fullStream)) {
                    failedCount.fetch_add(1);
                    doneCount.fetch_add(1);
                    continue;
                }
            }

            const size_t numFrames = origMotion.GetNumFrames();
            const size_t numBones = origMotion.GetNumBones();
            const bool isLooped = origMotion.IsLoopedMotion();
            if (numFrames < 3) {
                skippedCleanCount.fetch_add(1);
                doneCount.fetch_add(1);
                continue;
            }

            const LegacyMotionDeadzoneDiag dzDiag = AnalyzeLegacyMotionDeadzone(origMotion, nullptr);
            if (dzDiag.hasDeadzone) {
                deadzoneCount.fetch_add(1);
            }

            // Try matching 2010 Gold Master .motion when in Metro2033GoldMaster mode
            bool has2010Match = false;
            Legacy2010MotionData m2010Data;
            if (cfg.mode == LegacyRepairMode::Metro2033GoldMaster && m2010Index.IsOpen()) {
                const CharString normKey = NormalizeMotionKey(vfsPath);
                if (m2010Index.HasMotion(normKey) && m2010Index.LoadMotion(normKey, m2010Data)) {
                    if (m2010Data.bonesCRC == origMotion.GetBonesCRC() &&
                        m2010Data.numFrames == numFrames &&
                        m2010Data.numBones == numBones) {
                        has2010Match = true;
                    }
                }
            }

            // Decide whether this clip should be rebuilt according to cfg.onlyDeadzoneAffected:
            // - In ReduxSelfRepair: if onlyDeadzoneAffected==true, only rebuild clips with detected w~=0 dead-zone.
            // - In Metro2033GoldMaster: rebuild all 2010-matched clips (removes both w~=0 AND secondary spline error),
            //   plus fallback to ReduxSelfRepair for renamed 30fps clips (respecting onlyDeadzoneAffected).
            const bool shouldRebuild =
                has2010Match ||
                !cfg.onlyDeadzoneAffected ||
                dzDiag.hasDeadzone;

            if (!shouldRebuild) {
                skippedCleanCount.fetch_add(1);
                doneCount.fetch_add(1);
                reportProgress(vfsPath, "Scanning", false);
                continue;
            }

            std::unordered_map<size_t, MyArray<vec4>> repairedRotByBone;
            float worstBeforeDeg = dzDiag.worstWJumpDeg;
            float worstAfterDeg = dzDiag.repairedWJumpDeg;
            CharString worstBoneLabel = dzDiag.worstBoneName;
            bool used2010ForClip = false;

            if (has2010Match) {
                // Rebuild every animated rotation bone from clean 2010 raw int16 triplets + Box-QP,
                // verifying compatibility (< 5 deg max diff against Redux to protect XForm-stripped root bones).
                MyArray<vec4> reduxQuats(numFrames);
                for (size_t b = 0; b < numBones; ++b) {
                    if (!origMotion.HasRotationCurve(b)) {
                        continue;
                    }
                    const AttributeCurve* rc = origMotion.GetRotationCurve(b);
                    if (!rc || rc->type == AttribCurveType::OneValue || rc->points.size() < 2) {
                        continue;
                    }

                    for (size_t f = 0; f < numFrames; ++f) {
                        const float t = scast<float>(f) / scast<float>(MetroMotion::kFrameRate);
                        const quat qEx = origMotion.SampleBoneRotation(b, t, quat(1.0f, 0.0f, 0.0f, 0.0f));
                        reduxQuats[f] = vec4(qEx.z, qEx.y, qEx.x, qEx.w);
                    }

                    bool usedBoneFrom2010 = false;
                    if (b < m2010Data.bones.size() &&
                        m2010Data.bones[b].present &&
                        m2010Data.bones[b].rotAnimated &&
                        m2010Data.bones[b].quats4A.size() == numFrames) {

                        const auto& b2010 = m2010Data.bones[b];
                        // Check alignment with Redux (protects XForm-stripped bip01 or re-authored bones)
                        float maxDiffDeg = 0.0f;
                        for (size_t f = 0; f < numFrames; ++f) {
                            const float ang = QuatAngleDeg(reduxQuats[f], b2010.quats4A[f]);
                            if (ang > maxDiffDeg) {
                                maxDiffDeg = ang;
                            }
                        }

                        // For non-looped transitions, also verify endpoints match Redux closely (< 0.35 deg)
                        // so Redux-reauthored transition anchors are never overwritten by outdated 2010 endpoints.
                        const float end0Diff = QuatAngleDeg(reduxQuats[0], b2010.quats4A[0]);
                        const float end1Diff = QuatAngleDeg(reduxQuats[numFrames - 1], b2010.quats4A[numFrames - 1]);
                        const bool endpointsCompatible = isLooped || (end0Diff < 0.35f && end1Diff < 0.35f);

                        if (maxDiffDeg < 5.0f && endpointsCompatible) {
                            MyArray<vec3> rawXyz;
                            const MyArray<vec3>* rawXyzPtr = nullptr;
                            if (b2010.usedDroppedW && b2010.rawQuatI16.size() == numFrames) {
                                rawXyz.resize(numFrames);
                                for (size_t f = 0; f < numFrames; ++f) {
                                    rawXyz[f] = vec3(
                                        scast<float>(b2010.rawQuatI16[f][0]) / 32767.0f,
                                        scast<float>(b2010.rawQuatI16[f][1]) / 32767.0f,
                                        scast<float>(b2010.rawQuatI16[f][2]) / 32767.0f);
                                }
                                rawXyzPtr = &rawXyz;
                            }

                            MyArray<vec4> fixedQ = b2010.quats4A;
                            float origD2 = 0.0f, fixedD2 = 0.0f;
                            if (b2010.usedDroppedW) {
                                // Only apply Box-QP on bones that actually approach w ~= 0 and exhibit a real kink;
                                // clean bones keep exact raw 2010 keyframes with zero blur or boundary drift.
                                float minAbsW = 1.0f;
                                for (size_t f = 0; f < numFrames; ++f) {
                                    const float aw = std::fabs(b2010.quats4A[f].w);
                                    if (aw < minAbsW) minAbsW = aw;
                                }
                                if (minAbsW < 0.014f) {
                                    MyArray<vec4> candidateQ;
                                    const float maxDelta = RepairBoneQuaternionsBoxQP(
                                        b2010.quats4A, isLooped, kLegacy2010HalfLsb, candidateQ, rawXyzPtr, &origD2, &fixedD2);
                                    if (origD2 >= 0.30f && fixedD2 < origD2 * 0.72f && maxDelta >= 0.05f) {
                                        fixedQ = std::move(candidateQ);
                                    } else {
                                        origD2 = 0.0f;
                                        fixedD2 = 0.0f;
                                    }
                                }
                            }

                            repairedRotByBone[b] = std::move(fixedQ);
                            usedBoneFrom2010 = true;
                            used2010ForClip = true;
                            if (origD2 > worstBeforeDeg) {
                                worstBeforeDeg = origD2;
                                worstAfterDeg = fixedD2;
                                worstBoneLabel = "bone_" + std::to_string(b);
                            }
                        }
                    }

                    // Fallback to Redux Box-QP if this bone wasn't matched from 2010 and has dead-zone
                    if (!usedBoneFrom2010) {
                        for (const auto& ab : dzDiag.affectedBones) {
                            if (ab.boneIdx == b) {
                                MyArray<vec4> fixedQ;
                                float origD2 = 0.0f, fixedD2 = 0.0f;
                                RepairBoneQuaternionsBoxQP(reduxQuats, isLooped, kReduxM2HalfLsb, fixedQ, nullptr, &origD2, &fixedD2);
                                repairedRotByBone[b] = std::move(fixedQ);
                                break;
                            }
                        }
                    }
                }
            } else {
                // Redux Self-Repair: repair dead-zone affected bones (or all near-180 bones if !onlyDeadzoneAffected)
                MyArray<vec4> reduxQuats(numFrames);
                for (size_t b = 0; b < numBones; ++b) {
                    if (!origMotion.HasRotationCurve(b)) {
                        continue;
                    }
                    const AttributeCurve* rc = origMotion.GetRotationCurve(b);
                    if (!rc || rc->type == AttribCurveType::OneValue || rc->points.size() < 3) {
                        continue;
                    }

                    bool isAffected = false;
                    for (const auto& ab : dzDiag.affectedBones) {
                        if (ab.boneIdx == b) {
                            isAffected = true;
                            break;
                        }
                    }

                    if (!isAffected && cfg.onlyDeadzoneAffected) {
                        continue;
                    }

                    float minAbsW = 1.0f;
                    for (size_t f = 0; f < numFrames; ++f) {
                        const float t = scast<float>(f) / scast<float>(MetroMotion::kFrameRate);
                        const quat qEx = origMotion.SampleBoneRotation(b, t, quat(1.0f, 0.0f, 0.0f, 0.0f));
                        reduxQuats[f] = vec4(qEx.z, qEx.y, qEx.x, qEx.w);
                        const float aw = std::fabs(qEx.w);
                        if (aw < minAbsW) minAbsW = aw;
                    }

                    if (!isAffected && minAbsW >= 0.020f) {
                        continue;
                    }

                    MyArray<vec4> fixedQ;
                    float origD2 = 0.0f, fixedD2 = 0.0f;
                    const float maxDelta = RepairBoneQuaternionsBoxQP(
                        reduxQuats, isLooped, kReduxM2HalfLsb, fixedQ, nullptr, &origD2, &fixedD2);

                    if (isAffected || maxDelta >= 0.03f) {
                        repairedRotByBone[b] = std::move(fixedQ);
                        if (origD2 > worstBeforeDeg) {
                            worstBeforeDeg = origD2;
                            worstAfterDeg = fixedD2;
                            worstBoneLabel = "bone_" + std::to_string(b);
                        }
                    }
                }
            }

            if (repairedRotByBone.empty()) {
                skippedCleanCount.fetch_add(1);
                doneCount.fetch_add(1);
                reportProgress(vfsPath, "Repairing", false);
                continue;
            }

            BytesArray patchedM2;
            CharString encErr;
            float rtErrDeg = 0.0f;
            if (!EncodeRepairedReduxM2(origM2Bytes, repairedRotByBone, patchedM2, encErr, &rtErrDeg)) {
                LogPrint(LogLevel::Warning, "LegacyMotionRepair failed for " + vfsPath + ": " + encErr);
                failedCount.fetch_add(1);
                doneCount.fetch_add(1);
                continue;
            }

            // Write patched .m2 into stagingDir/<vfsPath>
            const fs::path dstFile = stagingDir / fs::path(vfsPath);
            std::error_code wec;
            fs::create_directories(dstFile.parent_path(), wec);
            bool wroteOk = false;
            if (!wec) {
                std::ofstream outF(dstFile, std::ofstream::binary | std::ofstream::trunc);
                if (outF.good()) {
                    outF.write(rcast<const char*>(patchedM2.data()), scast<std::streamsize>(patchedM2.size()));
                    wroteOk = outF.good();
                }
            }

            if (!wroteOk) {
                failedCount.fetch_add(1);
                doneCount.fetch_add(1);
                continue;
            }

            repairedCount.fetch_add(1);
            if (used2010ForClip) {
                from2010Count.fetch_add(1);
            } else {
                fromReduxCount.fetch_add(1);
            }

            {
                std::lock_guard<std::mutex> lock(resultsMutex);
                LegacyRepairItemSummary item;
                item.vfsPath = vfsPath;
                item.source = used2010ForClip ? "m33_2010" : "redux_self_repair";
                item.repairedBoneCount = repairedRotByBone.size();
                item.worstBoneName = worstBoneLabel;
                item.maxWobbleBeforeDeg = worstBeforeDeg;
                item.maxWobbleAfterDeg = worstAfterDeg;
                item.roundTripMaxErrDeg = rtErrDeg;
                itemSummaries.push_back(std::move(item));
            }

            doneCount.fetch_add(1);
            reportProgress(vfsPath, "Repairing", false);
        }
    };

    MyArray<std::thread> threads;
    threads.reserve(numWorkers);
    for (size_t t = 0; t < numWorkers; ++t) {
        threads.emplace_back(workerFn);
    }
    for (auto& th : threads) {
        if (th.joinable()) {
            th.join();
        }
    }

    const auto tEnd = std::chrono::steady_clock::now();
    outReport.elapsedSeconds = std::chrono::duration<double>(tEnd - tStart).count();
    outReport.legacy30FpsFound = legacy30Count.load();
    outReport.native120FpsSkipped = native120Count.load();
    outReport.staticSkipped = staticCount.load();
    outReport.deadzoneAffectedFound = deadzoneCount.load();
    outReport.repairedCount = repairedCount.load();
    outReport.repairedFrom2010Count = from2010Count.load();
    outReport.repairedFromReduxCount = fromReduxCount.load();
    outReport.skippedCleanCount = skippedCleanCount.load();
    outReport.failedCount = failedCount.load();

    // Sort top improvements by largest before-wobble reduction
    std::sort(itemSummaries.begin(), itemSummaries.end(), [](const LegacyRepairItemSummary& a, const LegacyRepairItemSummary& b) {
        const float da = a.maxWobbleBeforeDeg - a.maxWobbleAfterDeg;
        const float db = b.maxWobbleBeforeDeg - b.maxWobbleAfterDeg;
        if (da != db) return da > db;
        return a.vfsPath < b.vfsPath;
    });
    const size_t topN = (std::min)(itemSummaries.size(), size_t(25));
    outReport.topImprovements.assign(itemSummaries.begin(), itemSummaries.begin() + topN);

    if (isCancelled()) {
        cleanupStaging();
        outReport.cancelled = true;
        outReport.errorMessage = "Cancelled by user";
        return false;
    }

    // 5. Write manifest.json into stagingDir
    {
        outReport.success = true;
        const CharString manifestJson = ReportToJson(outReport);
        std::ofstream mf(stagingDir / "manifest.json", std::ofstream::binary | std::ofstream::trunc);
        if (!mf.good()) {
            cleanupStaging();
            outReport.success = false;
            outReport.errorMessage = "Failed to write manifest.json to staging directory";
            return false;
        }
        mf.write(manifestJson.data(), scast<std::streamsize>(manifestJson.size()));
    }

    // 6. Atomic swap: clean delete old targetDir -> rename stagingDir -> targetDir
    reportProgress("", "Committing patch cache...", true);
    if (cfg.cleanRebuild || !fs::exists(targetDir, ec)) {
        ec.clear();
        if (fs::exists(targetDir, ec)) {
            // Detach overlay briefly while replacing directory on Windows
            mfs.ClearPatchOverlay();
            fs::remove_all(targetDir, ec);
            if (ec) {
                cleanupStaging();
                outReport.success = false;
                outReport.errorMessage = "Failed to remove previous patch cache: " + ec.message();
                return false;
            }
        }
        ec.clear();
        fs::create_directories(targetDir.parent_path(), ec);
        ec.clear();
        fs::rename(stagingDir, targetDir, ec);
        if (ec) {
            cleanupStaging();
            outReport.success = false;
            outReport.errorMessage = "Failed to commit staging directory: " + ec.message();
            return false;
        }
    } else {
        // Merge mode (not default): copy over existing targetDir then remove staging
        fs::copy(stagingDir, targetDir, fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
        cleanupStaging();
        if (ec) {
            outReport.success = false;
            outReport.errorMessage = "Failed to merge staging directory: " + ec.message();
            return false;
        }
    }

    // 7. Activate Virtual Patch Overlay in MetroFileSystem only when requested (or refreshing active root)
    if (cfg.activateOverlayOnSuccess) {
        mfs.SetPatchOverlayRoot(targetDir);
        mfs.SetPatchOverlayEnabled(true);
    } else if (!mfs.GetPatchOverlayRoot().empty() && mfs.GetPatchOverlayRoot() == targetDir) {
        mfs.SetPatchOverlayRoot(targetDir);
    }

    reportProgress("", "Done", true);
    LogPrint(LogLevel::Info, "Legacy 2010 motion repair complete: repaired=" + std::to_string(outReport.repairedCount) +
             " (2010=" + std::to_string(outReport.repairedFrom2010Count) +
             ", redux=" + std::to_string(outReport.repairedFromReduxCount) +
             ") in " + std::to_string(outReport.elapsedSeconds) + "s -> " + targetDir.u8string());

    return true;
}

CharString LegacyMotionPatchManager::ReportToJson(const LegacyRepairReport& report) {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(4);
    oss << "{\n";
    oss << "  \"solverVersion\": \"" << kSolverVersion << "\",\n";
    oss << "  \"success\": " << (report.success ? "true" : "false") << ",\n";
    oss << "  \"cancelled\": " << (report.cancelled ? "true" : "false") << ",\n";
    if (!report.errorMessage.empty()) {
        oss << "  \"error\": \"" << EscapeJson(report.errorMessage) << "\",\n";
    }
    oss << "  \"mode\": \"" << EscapeJson(report.modeName) << "\",\n";
    oss << "  \"timestampUtc\": \"" << EscapeJson(report.timestampUtc) << "\",\n";
    oss << "  \"outputDir\": \"" << EscapeJson(report.outputDir.u8string()) << "\",\n";
    oss << "  \"metro2033Path\": \"" << EscapeJson(report.metro2033Path.u8string()) << "\",\n";
    oss << "  \"totalMotionsScanned\": " << report.totalMotionsScanned << ",\n";
    oss << "  \"legacy30FpsFound\": " << report.legacy30FpsFound << ",\n";
    oss << "  \"native120FpsSkipped\": " << report.native120FpsSkipped << ",\n";
    oss << "  \"staticSkipped\": " << report.staticSkipped << ",\n";
    oss << "  \"deadzoneAffectedFound\": " << report.deadzoneAffectedFound << ",\n";
    oss << "  \"repairedCount\": " << report.repairedCount << ",\n";
    oss << "  \"repairedFrom2010Count\": " << report.repairedFrom2010Count << ",\n";
    oss << "  \"repairedFromReduxCount\": " << report.repairedFromReduxCount << ",\n";
    oss << "  \"skippedCleanCount\": " << report.skippedCleanCount << ",\n";
    oss << "  \"failedCount\": " << report.failedCount << ",\n";
    oss << "  \"elapsedSeconds\": " << report.elapsedSeconds << ",\n";
    oss << "  \"topImprovements\": [\n";
    for (size_t i = 0; i < report.topImprovements.size(); ++i) {
        const auto& it = report.topImprovements[i];
        oss << "    { \"vfsPath\": \"" << EscapeJson(it.vfsPath)
            << "\", \"source\": \"" << EscapeJson(it.source)
            << "\", \"repairedBoneCount\": " << it.repairedBoneCount
            << ", \"worstBone\": \"" << EscapeJson(it.worstBoneName)
            << "\", \"maxWobbleBeforeDeg\": " << it.maxWobbleBeforeDeg
            << ", \"maxWobbleAfterDeg\": " << it.maxWobbleAfterDeg
            << ", \"roundTripMaxErrDeg\": " << it.roundTripMaxErrDeg
            << " }" << (i + 1 < report.topImprovements.size() ? "," : "") << "\n";
    }
    oss << "  ]\n";
    oss << "}";
    return oss.str();
}

CharString LegacyMotionPatchManager::StatusToJson(const LegacyPatchManifest& manifest,
                                                  const LegacyVfsScanStats* scanStats) {
    const MetroFileSystem& mfs = MetroFileSystem::Get();
    std::ostringstream oss;
    oss << "{\n";
    oss << "  \"patchOverlay\": {\n";
    oss << "    \"exists\": " << (manifest.exists ? "true" : "false") << ",\n";
    oss << "    \"enabled\": " << (mfs.IsPatchOverlayEnabled() ? "true" : "false") << ",\n";
    oss << "    \"activePatchedFileCount\": " << mfs.GetPatchedFileCount() << ",\n";
    oss << "    \"diskFileCount\": " << manifest.fileCountOnDisk << ",\n";
    oss << "    \"patchDir\": \"" << EscapeJson(manifest.patchDir.u8string()) << "\",\n";
    oss << "    \"activeOverlayRoot\": \"" << EscapeJson(mfs.GetPatchOverlayRoot().u8string()) << "\",\n";
    oss << "    \"mode\": \"" << EscapeJson(manifest.modeName) << "\",\n";
    oss << "    \"solverVersion\": \"" << EscapeJson(manifest.solverVersion) << "\",\n";
    oss << "    \"timestampUtc\": \"" << EscapeJson(manifest.timestampUtc) << "\",\n";
    oss << "    \"metro2033Path\": \"" << EscapeJson(manifest.metro2033Path) << "\",\n";
    oss << "    \"repairedCount\": " << manifest.repairedCount << ",\n";
    oss << "    \"repairedFrom2010Count\": " << manifest.repairedFrom2010Count << ",\n";
    oss << "    \"repairedFromReduxCount\": " << manifest.repairedFromReduxCount << "\n";
    oss << "  }";

    if (scanStats) {
        oss << ",\n  \"vfsScan\": {\n";
        oss << "    \"totalMotions\": " << scanStats->totalMotions << ",\n";
        oss << "    \"legacy30FpsCount\": " << scanStats->legacy30FpsCount << ",\n";
        oss << "    \"native120FpsCount\": " << scanStats->native120FpsCount << ",\n";
        oss << "    \"staticCount\": " << scanStats->staticCount << ",\n";
        oss << "    \"otherVersionCount\": " << scanStats->otherVersionCount << ",\n";
        oss << "    \"deadzoneAffectedCount\": " << scanStats->deadzoneAffectedCount << "\n";
        oss << "  }\n";
    } else {
        oss << "\n";
    }
    oss << "}";
    return oss.str();
}

} // namespace mex

#ifdef _MANAGED
#pragma managed(pop)
#endif
