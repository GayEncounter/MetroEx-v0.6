#include "MetroPoseEvaluator.h"
#include "MetroModel.h"
#include "MetroSkeleton.h"
#include "MetroMotion.h"
#include "MetroFaceFX.h"
#include "MetroFileSystem.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <mutex>
#include <unordered_map>

namespace {

inline CharString ToLowerAscii(const CharString& s) {
    CharString out = s;
    for (char& c : out) {
        c = scast<char>(std::tolower(scast<unsigned char>(c)));
    }
    return out;
}

inline CharString TrimSpaces(const CharString& s) {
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

inline CharString NormalizePathSlashesLower(const CharString& s) {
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

inline quat SafeNormalizeQuat(const quat& q, const quat& fallback) {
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

inline quat ScaleDeltaQuatFromIdentity(quat q, float weight) {
    q = SafeNormalizeQuat(q, quat(1.0f, 0.0f, 0.0f, 0.0f));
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
    const float scale = std::sinf(scaledHalf) / sinHalf;
    return SafeNormalizeQuat(
        quat(std::cosf(scaledHalf), q.x * scale, q.y * scale, q.z * scale),
        quat(1.0f, 0.0f, 0.0f, 0.0f)
    );
}

inline quat ExtractWorldRotationQuat(const mat4& m) {
    vec3 c0(m[0].x, m[0].y, m[0].z);
    vec3 c1(m[1].x, m[1].y, m[1].z);
    vec3 c2(m[2].x, m[2].y, m[2].z);

    const float l0 = Length(c0);
    const float l1 = Length(c1);
    const float l2 = Length(c2);
    if (l0 <= 1e-7f || l1 <= 1e-7f || l2 <= 1e-7f) {
        return quat(1.0f, 0.0f, 0.0f, 0.0f);
    }
    c0 /= l0;
    c1 /= l1;
    c2 /= l2;

    const mat3 rotMat(c0, c1, c2);
    return SafeNormalizeQuat(glm::quat_cast(rotMat), quat(1.0f, 0.0f, 0.0f, 0.0f));
}

inline bool ResolveNodeWorldMatrix(const MetroSkeleton* skeleton,
                                   const EvaluatedPose& pose,
                                   const CharString& name,
                                   mat4& outWorld) {
    if (name.empty()) {
        return false;
    }
    const size_t boneIdx = skeleton->FindBone(name);
    if (boneIdx != kInvalidValue && boneIdx < pose.numBones) {
        outWorld = pose.worldPose[boneIdx];
        return true;
    }
    const size_t auxIdx = skeleton->FindAuxBone(name);
    if (auxIdx != kInvalidValue && auxIdx < pose.auxWorldPose.size()) {
        outWorld = pose.auxWorldPose[auxIdx];
        return true;
    }
    const size_t locIdx = skeleton->FindLocator(name);
    if (locIdx != kInvalidValue && locIdx < pose.locatorWorldPose.size()) {
        outWorld = pose.locatorWorldPose[locIdx];
        return true;
    }
    return false;
}

// Exact port of 4A uSkeleton_m.dll Euler extraction FUN_18003b350 (called by procedural::apply_driven_bones @ 18002a740).
// Operates on 4A-space relative quaternion q4A = (x, y, z, w) = Unswizzle(inv(qParentMex) * qDriverMex).
inline void ExtractEuler4A_FUN_18003b350(const quat& q4A, float& outRx, float& outRy, float& outRz) {
    const float x = q4A.x;
    const float y = q4A.y;
    const float z = q4A.z;
    const float w = q4A.w;
    const float norm2 = x * x + y * y + z * z + w * w;
    if (norm2 <= 1e-12f || !std::isfinite(norm2)) {
        outRx = 0.0f;
        outRy = 0.0f;
        outRz = 0.0f;
        return;
    }

    const float s = x * y + z * w;
    const float pole = 0.499f * norm2;
    if (s > pole) {
        outRx = 0.0f;
        outRy = -2.0f * std::atan2f(x, w);
        outRz = -MM_HalfPi;
    } else if (s < -pole) {
        outRx = 0.0f;
        outRy = 2.0f * std::atan2f(x, w);
        outRz = MM_HalfPi;
    } else {
        outRx = -std::atan2f(2.0f * (x * w - y * z), y * y - x * x - z * z + w * w);
        outRy = -std::atan2f(2.0f * (y * w - x * z), x * x - y * y - z * z + w * w);
        outRz = -std::asinf(Clamp((2.0f * s) / norm2, -1.0f, 1.0f));
    }
}

// Thread-safe small cache for procedural twister .m2 motions (e.g., "twist" -> content\motions\human\test\twist.m2).
std::shared_ptr<MetroMotion> FindOrLoadTwisterMotion(const MetroSkeleton* skeleton, const CharString& twisterName) {
    if (!skeleton || twisterName.empty()) {
        return nullptr;
    }
    const MetroFileSystem& mfs = MetroFileSystem::Get();
    if (mfs.Empty()) {
        return nullptr;
    }

    const CharString twisterNorm = NormalizePathSlashesLower(TrimSpaces(twisterName));
    if (twisterNorm.empty()) {
        return nullptr;
    }
    CharString targetFileName = twisterNorm;
    if (targetFileName.size() < 3 || targetFileName.compare(targetFileName.size() - 3, 3, ".m2") != 0) {
        targetFileName += ".m2";
    }
    const bool hasSlash = (targetFileName.find('\\') != CharString::npos);

    const CharString cacheKey = std::to_string(mfs.GetNumVFX()) + "|" +
                                std::to_string(skeleton->GetCRC()) + "|" +
                                std::to_string(skeleton->GetNumBones()) + "|" +
                                skeleton->GetMotionsStr() + "|" + targetFileName;

    static std::mutex sTwisterCacheMutex;
    static std::unordered_map<CharString, std::shared_ptr<MetroMotion>> sTwisterCache;

    {
        std::lock_guard<std::mutex> lock(sTwisterCacheMutex);
        const auto it = sTwisterCache.find(cacheKey);
        if (it != sTwisterCache.end()) {
            return it->second;
        }
    }

    const size_t expectedBones = skeleton->GetNumBones();
    const uint32_t expectedCrc = skeleton->GetCRC();

    MyHandle bestHandle = kInvalidHandle;
    bool bestMatchedCrc = false;

    auto scanFolder = [&](const CharString& folderPath) {
        const MyArray<MyHandle> files = mfs.FindFilesInFolder(folderPath, ".m2", true);
        for (const MyHandle fh : files) {
            bool nameMatches = false;
            if (hasSlash) {
                const CharString fullLower = NormalizePathSlashesLower(mfs.GetFullPath(fh));
                if (fullLower.size() >= targetFileName.size()) {
                    const size_t pos = fullLower.size() - targetFileName.size();
                    if ((pos == 0 || fullLower[pos - 1] == '\\') &&
                        fullLower.compare(pos, targetFileName.size(), targetFileName) == 0) {
                        nameMatches = true;
                    }
                }
            } else {
                const CharString fileLower = ToLowerAscii(mfs.GetName(fh));
                nameMatches = (fileLower == targetFileName);
            }
            if (!nameMatches) {
                continue;
            }

            MemStream hdrStream = mfs.OpenFileStream(fh);
            if (!hdrStream) {
                continue;
            }
            MetroMotion hdrMotion(kEmptyString);
            if (!hdrMotion.LoadHeader(hdrStream) || hdrMotion.GetNumBones() != expectedBones) {
                continue;
            }

            const bool crcMatch = (expectedCrc != 0 && hdrMotion.GetBonesCRC() == expectedCrc);
            if (bestHandle == kInvalidHandle || (crcMatch && !bestMatchedCrc)) {
                bestHandle = fh;
                bestMatchedCrc = crcMatch;
                if (bestMatchedCrc) {
                    return;
                }
            }
        }
    };

    const StringArray motionFolders = StrSplit(skeleton->GetMotionsStr(), ',');
    for (const CharString& rawFolder : motionFolders) {
        const CharString folder = TrimSpaces(rawFolder);
        if (folder.empty()) {
            continue;
        }
        scanFolder("content\\motions\\" + folder + "\\");
        if (bestMatchedCrc) {
            break;
        }
    }
    if (bestHandle == kInvalidHandle) {
        scanFolder("content\\motions\\");
    }

    std::shared_ptr<MetroMotion> loaded;
    if (bestHandle != kInvalidHandle) {
        MemStream dataStream = mfs.OpenFileStream(bestHandle);
        if (dataStream) {
            auto motion = std::make_shared<MetroMotion>(twisterName);
            if (motion->LoadFromData(dataStream)) {
                loaded = std::move(motion);
            }
        }
    }

    {
        std::lock_guard<std::mutex> lock(sTwisterCacheMutex);
        if (sTwisterCache.size() > 64) {
            sTwisterCache.clear();
        }
        sTwisterCache[cacheKey] = loaded;
    }

    return loaded;
}

inline mat4 ComposeLocalTransform(const vec3& pos, const quat& rot, const vec3& scale) {
    mat4 m = MatFromQuat(rot);
    m[0] *= scale.x;
    m[1] *= scale.y;
    m[2] *= scale.z;
    m[3] = vec4(pos, 1.0f);
    return m;
}

} // namespace

void MetroPoseEvaluator::EvaluateBindPose(const MetroSkeleton* skeleton, EvaluatedPose& outPose) {
    outPose.resolvedPartitionIdx = -1;
    outPose.resolvedPartitionName.clear();
    outPose.xformPos = vec3(0.0f);
    outPose.xformRot = quat(1.0f, 0.0f, 0.0f, 0.0f);
    outPose.xformApplied = false;

    if (!skeleton) {
        outPose.numBones = 0;
        outPose.auxWorldPose.clear();
        outPose.locatorWorldPose.clear();
        return;
    }

    const size_t numBones = (std::min)(skeleton->GetNumBones(), EvaluatedPose::kMaxBones);
    outPose.numBones = numBones;

    for (size_t i = 0; i < numBones; ++i) {
        outPose.localPos[i] = skeleton->GetBonePosition(i);
        outPose.localRot[i] = skeleton->GetBoneRotation(i);
        outPose.localScale[i] = vec3(1.0f);
        outPose.boneDrivenByMotion[i] = false;
        outPose.boneMaskedByPartition[i] = false;
        outPose.boneDrivenByBaseFace[i] = false;
        outPose.boneDrivenByFaceDelta[i] = false;
        outPose.boneDrivenByProcedural[i] = false;
        outPose.boneDrivenByFaceFX[i] = false;
    }

    RebuildWorldAndSkinMatrices(skeleton, outPose);
}

int MetroPoseEvaluator::ResolveAutoPartition(const MetroSkeleton* skeleton, const MetroMotion* motion) {
    if (!skeleton || !motion) {
        return -1;
    }

    const int defaultIdx = skeleton->FindPartition("default");
    const int headIdx = skeleton->FindPartition("head");
    if (defaultIdx < 0 || headIdx < 0) {
        return -1;
    }

    // Facial animations (face_*, woman_face_*, kid_face_*, delta_*eyes*) ALWAYS play on the
    // 'head' partition in 4A Engine, even when 3ds Max left stale 1-frame body curves in the .m2
    // (e.g. face_idle_miller, face_idle_anna_1, face_idle_ulman, face_idle_bandit).
    if (MetroModel::IsFacialMotionName(motion->GetName())) {
        return headIdx;
    }

    const MetroPartition& defaultPart = skeleton->GetPartition(scast<size_t>(defaultIdx));
    const MetroPartition& headPart = skeleton->GetPartition(scast<size_t>(headIdx));
    const size_t numBones = (std::min)(skeleton->GetNumBones(), motion->GetNumBones());

    size_t bodyHits = 0;
    size_t headHits = 0;
    for (size_t i = 0; i < numBones; ++i) {
        if (!motion->IsBoneAnimated(i)) {
            continue;
        }
        const bool hasCurve = motion->HasRotationCurve(i) || motion->HasPositionCurve(i) || motion->HasScaleCurve(i);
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

    if (bodyHits > 0) {
        return defaultIdx;
    }
    if (headHits > 0) {
        return headIdx;
    }
    return -1;
}

RootMotionMode MetroPoseEvaluator::ResolveEffectiveRootMode(const PoseEvalOptions& opts) {
    if (opts.rootMotionMode != RootMotionMode::RawInPlace) {
        return opts.rootMotionMode;
    }
    return opts.lockRootMotion ? RootMotionMode::LockPosAndTilt : RootMotionMode::RawInPlace;
}

void MetroPoseEvaluator::EvaluatePose(const MetroSkeleton* skeleton,
                                      const MetroMotion* motion,
                                      float timeSec,
                                      const PoseEvalOptions& opts,
                                      EvaluatedPose& outPose) {
    EvaluateBindPose(skeleton, outPose);
    if (!skeleton || outPose.numBones == 0) {
        return;
    }

    const int defaultIdx = skeleton->FindPartition("default");
    const int headIdx = skeleton->FindPartition("head");
    const MetroPartition* skelHeadPart = (headIdx >= 0) ? &skeleton->GetPartition(scast<size_t>(headIdx)) : nullptr;
    (void)defaultIdx;

    auto isHeadPartitionBone = [&](size_t boneIdx) -> bool {
        if (skelHeadPart != nullptr) {
            return (boneIdx < skelHeadPart->infl.size()) && (skelHeadPart->infl[boneIdx] > 0);
        }
        return skeleton->GetBoneSection(boneIdx) == BoneSection::Face;
    };

    bool anyLayerModified = false;

    // -------------------------------------------------------------------------
    // Layer 1: Base Face Pose (model's Chunk 34 face_idle_<character> on 'head')
    // -------------------------------------------------------------------------
    if (opts.baseFaceMotion != nullptr) {
        const MetroMotion* baseFace = opts.baseFaceMotion;
        const float baseLen = baseFace->GetMotionTimeInSeconds();
        float baseT = opts.baseFaceTimeSec;
        if (!std::isfinite(baseT) || baseT < 0.0f) {
            baseT = 0.0f;
        } else if (baseLen > 0.0f && baseT > baseLen) {
            baseT = baseLen;
        }

        const bool baseIsDelta = baseFace->IsDeltaMotion();
        const size_t baseBones = baseFace->GetNumBones();
        for (size_t i = 0; i < outPose.numBones; ++i) {
            if (i >= baseBones || !isHeadPartitionBone(i) || !baseFace->IsBoneAnimated(i)) {
                continue;
            }
            const vec3& bindT = skeleton->GetBonePosition(i);
            const quat& bindQ = skeleton->GetBoneRotation(i);
            if (baseIsDelta) {
                const quat dQ = baseFace->SampleBoneRotation(i, baseT, quat(1.0f, 0.0f, 0.0f, 0.0f));
                const vec3 dT = baseFace->SampleBonePosition(i, baseT, vec3(0.0f));
                const vec3 s  = baseFace->SampleBoneScale(i, baseT, vec3(1.0f));
                outPose.localPos[i] = bindT + dT;
                outPose.localRot[i] = SafeNormalizeQuat(bindQ * dQ, bindQ);
                outPose.localScale[i] = s;
            } else {
                outPose.localPos[i] = baseFace->SampleBonePosition(i, baseT, bindT);
                outPose.localRot[i] = baseFace->SampleBoneRotation(i, baseT, bindQ);
                outPose.localScale[i] = baseFace->SampleBoneScale(i, baseT, vec3(1.0f));
            }
            outPose.boneDrivenByBaseFace[i] = true;
            anyLayerModified = true;
        }
    }

    // -------------------------------------------------------------------------
    // Layer 1b: HUD / Additive Delta Base Pose (underneath flags & 0x40 clips)
    // -------------------------------------------------------------------------
    if (motion != nullptr && motion->IsDeltaMotion() && opts.deltaBaseMotion != nullptr &&
        opts.partitionMode != AnimPartitionMode::AllRaw) {
        const MetroMotion* baseMot = opts.deltaBaseMotion;
        const float baseLen = baseMot->GetLoopCycleDurationInSeconds();
        float baseT = opts.deltaBaseTimeSec;
        if (!std::isfinite(baseT) || baseT < 0.0f) {
            baseT = 0.0f;
        } else if (baseLen > 0.0f && baseT > baseLen) {
            baseT = baseLen;
        }
        const size_t baseBones = baseMot->GetNumBones();
        const Bitset256& baseHdrMask = baseMot->GetHeaderBonesMask();
        for (size_t i = 0; i < outPose.numBones; ++i) {
            if (i >= baseBones || !baseMot->IsBoneAnimated(i)) {
                continue;
            }
            const vec3& bindT = skeleton->GetBonePosition(i);
            const quat& bindQ = skeleton->GetBoneRotation(i);
            const size_t parentIdx = skeleton->GetBoneParentIdx(i);
            bool skipOrphanPos = false;
            if (parentIdx != MetroBone::InvalidIdx && parentIdx < outPose.numBones &&
                parentIdx < 256 && baseHdrMask.IsPresent(parentIdx) && !baseMot->IsBoneAnimated(parentIdx)) {
                const AttributeCurve* posC = baseMot->GetPositionCurve(i);
                if (posC && posC->type == AttribCurveType::OneValue && !posC->points.empty()) {
                    const vec3 pSample(posC->points[0].value.x, posC->points[0].value.y, posC->points[0].value.z);
                    if (Length(pSample - bindT) > 0.5f) {
                        skipOrphanPos = true;
                    }
                }
            }
            if (!skipOrphanPos) {
                outPose.localPos[i] = baseMot->SampleBonePosition(i, baseT, bindT);
            }
            outPose.localRot[i] = baseMot->SampleBoneRotation(i, baseT, bindQ);
            outPose.localScale[i] = baseMot->SampleBoneScale(i, baseT, vec3(1.0f));
            outPose.boneDrivenByMotion[i] = true;
            anyLayerModified = true;
        }
    }

    // -------------------------------------------------------------------------
    // Layer 2: Primary Motion (body on 'default', facial on 'head', or delta)
    // -------------------------------------------------------------------------
    if (motion != nullptr) {
        const float animLen = motion->GetLoopCycleDurationInSeconds();
        float evalTime = timeSec;
        if (!std::isfinite(evalTime) || evalTime < 0.0f) {
            evalTime = 0.0f;
        } else if (animLen > 0.0f && evalTime > animLen) {
            evalTime = animLen;
        }

        const bool isDeltaMotion = motion->IsDeltaMotion();

        bool usePartitionMask = false;
        int activePartIdx = -1;
        bool deltaRetargetHead = false;

        switch (opts.partitionMode) {
            case AnimPartitionMode::AutoEngine: {
                activePartIdx = ResolveAutoPartition(skeleton, motion);
                outPose.resolvedPartitionIdx = activePartIdx;
                if (activePartIdx >= 0) {
                    usePartitionMask = true;
                    outPose.resolvedPartitionName = skeleton->GetPartition(scast<size_t>(activePartIdx)).name;
                } else {
                    outPose.resolvedPartitionName = "all";
                }
            } break;

            case AnimPartitionMode::AllRaw: {
                outPose.resolvedPartitionIdx = -1;
                outPose.resolvedPartitionName = "raw";
            } break;

            case AnimPartitionMode::DeltaRetargetFace: {
                const int autoIdx = ResolveAutoPartition(skeleton, motion);
                outPose.resolvedPartitionIdx = autoIdx;
                outPose.resolvedPartitionName = "delta_face";
                if (headIdx >= 0 && autoIdx == headIdx) {
                    // Facial .m2 clip: mask strictly to 'head' partition so stale 1-frame 3ds Max
                    // body curves inside facial motions NEVER bleed onto body bones.
                    activePartIdx = headIdx;
                    usePartitionMask = true;
                }
                if (headIdx >= 0 && !isDeltaMotion) {
                    deltaRetargetHead = true;
                }
            } break;

            case AnimPartitionMode::ExplicitPartition: {
                if (opts.explicitPartitionIdx >= 0 &&
                    scast<size_t>(opts.explicitPartitionIdx) < skeleton->GetNumPartitions()) {
                    activePartIdx = opts.explicitPartitionIdx;
                    usePartitionMask = true;
                    outPose.resolvedPartitionIdx = activePartIdx;
                    outPose.resolvedPartitionName = skeleton->GetPartition(scast<size_t>(activePartIdx)).name;
                } else {
                    outPose.resolvedPartitionIdx = -1;
                    outPose.resolvedPartitionName = "all";
                }
            } break;
        }

        const MetroPartition* activePart = usePartitionMask ? &skeleton->GetPartition(scast<size_t>(activePartIdx)) : nullptr;
        const MetroPartition* headPart = (deltaRetargetHead && skelHeadPart != nullptr) ? skelHeadPart : nullptr;

        const size_t motionBones = motion->GetNumBones();
        const Bitset256& motionHdrMask = motion->GetHeaderBonesMask();
        for (size_t i = 0; i < outPose.numBones; ++i) {
            if (i >= motionBones || !motion->IsBoneAnimated(i)) {
                continue;
            }

            if (activePart) {
                const bool allowed = (i < activePart->infl.size()) ? (activePart->infl[i] > 0) : true;
                if (!allowed) {
                    outPose.boneMaskedByPartition[i] = true;
                    outPose.boneDrivenByMotion[i] = false;
                    continue;
                }
            }

            const vec3& bindT = skeleton->GetBonePosition(i);
            const quat& bindQ = skeleton->GetBoneRotation(i);
            const size_t parentIdx = skeleton->GetBoneParentIdx(i);

            const bool isHeadDeltaBone = (headPart != nullptr) &&
                (i < headPart->infl.size()) &&
                (headPart->infl[i] > 0);

            if (isDeltaMotion) {
                // Layer additive fl_delta motion ON TOP OF current pose (which already holds Base Face on 'head'!)
                const vec3 baseT = outPose.localPos[i];
                const quat baseQ = outPose.localRot[i];
                const quat deltaQ = motion->SampleBoneRotation(i, evalTime, quat(1.0f, 0.0f, 0.0f, 0.0f));
                const vec3 deltaT = motion->SampleBonePosition(i, evalTime, vec3(0.0f));
                const vec3 scale = motion->SampleBoneScale(i, evalTime, vec3(1.0f));

                outPose.localPos[i] = baseT + deltaT;
                outPose.localRot[i] = SafeNormalizeQuat(baseQ * deltaQ, baseQ);
                outPose.localScale[i] *= scale;
                outPose.boneDrivenByMotion[i] = true;
            } else if (isHeadDeltaBone) {
                // Retarget absolute facial clip relative to its frame 0 ON TOP OF current Base Face pose
                const vec3 baseT = outPose.localPos[i];
                const quat baseQ = outPose.localRot[i];
                const vec3 t0 = motion->SampleBonePosition(i, 0.0f, bindT);
                const quat q0 = motion->SampleBoneRotation(i, 0.0f, bindQ);
                const vec3 tCur = motion->SampleBonePosition(i, evalTime, bindT);
                const quat qCur = motion->SampleBoneRotation(i, evalTime, bindQ);
                const vec3 scale = motion->SampleBoneScale(i, evalTime, vec3(1.0f));

                outPose.localPos[i] = baseT + (tCur - t0);
                outPose.localRot[i] = SafeNormalizeQuat(baseQ * (SafeQuatInverse(q0) * qCur), baseQ);
                outPose.localScale[i] = scale;
                outPose.boneDrivenByMotion[i] = true;
            } else {
                // Guard against broken-parent static OneValue offsets in 4A .m2 exports
                // (e.g. padonacheg_idle_long_0 where b_pruzina=-4.618m is masked out in mAffectedBones
                //  while child m_pruzina=+4.715m was left active, stretching the spring 4.72m).
                bool skipOrphanPos = false;
                if (opts.partitionMode != AnimPartitionMode::AllRaw &&
                    parentIdx != MetroBone::InvalidIdx && parentIdx < outPose.numBones &&
                    parentIdx < 256 && motionHdrMask.IsPresent(parentIdx) && !motion->IsBoneAnimated(parentIdx)) {
                    const AttributeCurve* posC = motion->GetPositionCurve(i);
                    if (posC && posC->type == AttribCurveType::OneValue && !posC->points.empty()) {
                        const vec3 pSample(posC->points[0].value.x, posC->points[0].value.y, posC->points[0].value.z);
                        if (Length(pSample - bindT) > 0.5f) {
                            skipOrphanPos = true;
                        }
                    }
                }
                if (!skipOrphanPos) {
                    outPose.localPos[i] = motion->SampleBonePosition(i, evalTime, bindT);
                }
                outPose.localRot[i] = motion->SampleBoneRotation(i, evalTime, bindQ);
                outPose.localScale[i] = motion->SampleBoneScale(i, evalTime, vec3(1.0f));
                outPose.boneDrivenByMotion[i] = true;
                outPose.boneDrivenByBaseFace[i] = false;
            }

            if (parentIdx == MetroBone::InvalidIdx) {
                const RootMotionMode effRootMode = ResolveEffectiveRootMode(opts);
                if (effRootMode == RootMotionMode::LockPosAndTilt) {
                    outPose.localPos[i] = bindT;
                    // Strip world-space pitch/roll tilt while preserving pure world-Y yaw rotation
                    // (swing-twist around +Y). Prevents head-lurch amplification when pelvis translation is locked.
                    const quat deltaWorldQ = SafeNormalizeQuat(
                        outPose.localRot[i] * SafeQuatInverse(bindQ),
                        quat(1.0f, 0.0f, 0.0f, 0.0f));
                    const float twistLen2 = deltaWorldQ.w * deltaWorldQ.w + deltaWorldQ.y * deltaWorldQ.y;
                    const quat twistY = (twistLen2 > 1e-8f && std::isfinite(twistLen2))
                        ? SafeNormalizeQuat(quat(deltaWorldQ.w, 0.0f, deltaWorldQ.y, 0.0f), quat(1.0f, 0.0f, 0.0f, 0.0f))
                        : quat(1.0f, 0.0f, 0.0f, 0.0f);
                    outPose.localRot[i] = SafeNormalizeQuat(twistY * bindQ, bindQ);
                } else if (effRootMode == RootMotionMode::LockPosOnly) {
                    outPose.localPos[i] = bindT;
                } else if (effRootMode == RootMotionMode::ApplyXForm && motion->HasXFormCurve()) {
                    const vec3 xfPos = motion->SampleXFormPosition(evalTime, vec3(0.0f));
                    const quat xfRot = motion->SampleXFormRotation(evalTime, quat(1.0f, 0.0f, 0.0f, 0.0f));
                    const mat4 xfMat = ComposeLocalTransform(xfPos, xfRot, vec3(1.0f));
                    outPose.localPos[i] = vec3(xfMat * vec4(outPose.localPos[i], 1.0f));
                    outPose.localRot[i] = SafeNormalizeQuat(xfRot * outPose.localRot[i], outPose.localRot[i]);
                    outPose.xformPos = xfPos;
                    outPose.xformRot = xfRot;
                    outPose.xformApplied = true;
                }
            }
            anyLayerModified = true;
        }

        // Safety fallback: if a motion carries an XForm root-motion curve but root bone(s) were omitted
        // from mAffectedBones, still apply XForm world displacement/rotation to every root bone!
        if (ResolveEffectiveRootMode(opts) == RootMotionMode::ApplyXForm && motion->HasXFormCurve() && !outPose.xformApplied) {
            const vec3 xfPos = motion->SampleXFormPosition(evalTime, vec3(0.0f));
            const quat xfRot = motion->SampleXFormRotation(evalTime, quat(1.0f, 0.0f, 0.0f, 0.0f));
            const mat4 xfMat = ComposeLocalTransform(xfPos, xfRot, vec3(1.0f));
            for (size_t i = 0; i < outPose.numBones; ++i) {
                if (skeleton->GetBoneParentIdx(i) == MetroBone::InvalidIdx) {
                    outPose.localPos[i] = vec3(xfMat * vec4(outPose.localPos[i], 1.0f));
                    outPose.localRot[i] = SafeNormalizeQuat(xfRot * outPose.localRot[i], outPose.localRot[i]);
                    outPose.boneDrivenByMotion[i] = true;
                }
            }
            outPose.xformPos = xfPos;
            outPose.xformRot = xfRot;
            outPose.xformApplied = true;
            anyLayerModified = true;
        }
    }

    // -------------------------------------------------------------------------
    // Layer 3: Optional Additive Face Delta Idle (face_idle_delta on 'head')
    // -------------------------------------------------------------------------
    if (opts.faceDeltaMotion != nullptr && opts.faceDeltaMotion != motion) {
        const MetroMotion* deltaMot = opts.faceDeltaMotion;
        const float deltaLen = deltaMot->GetMotionTimeInSeconds();
        float deltaTime = opts.faceDeltaTimeSec;
        if (!std::isfinite(deltaTime) || deltaTime < 0.0f) {
            deltaTime = 0.0f;
        } else if (deltaLen > 0.0f && deltaTime >= deltaLen) {
            deltaTime = std::fmodf(deltaTime, deltaLen);
        }

        const bool isDeltaFlag = deltaMot->IsDeltaMotion();
        const size_t deltaBones = deltaMot->GetNumBones();
        for (size_t i = 0; i < outPose.numBones; ++i) {
            if (i >= deltaBones || !isHeadPartitionBone(i) || !deltaMot->IsBoneAnimated(i)) {
                continue;
            }
            if (isDeltaFlag) {
                const quat dQ = deltaMot->SampleBoneRotation(i, deltaTime, quat(1.0f, 0.0f, 0.0f, 0.0f));
                const vec3 dT = deltaMot->SampleBonePosition(i, deltaTime, vec3(0.0f));
                outPose.localPos[i] += dT;
                outPose.localRot[i] = SafeNormalizeQuat(outPose.localRot[i] * dQ, outPose.localRot[i]);
            } else {
                const vec3& bindT = skeleton->GetBonePosition(i);
                const quat& bindQ = skeleton->GetBoneRotation(i);
                const vec3 t0 = deltaMot->SampleBonePosition(i, 0.0f, bindT);
                const quat q0 = deltaMot->SampleBoneRotation(i, 0.0f, bindQ);
                const vec3 tCur = deltaMot->SampleBonePosition(i, deltaTime, bindT);
                const quat qCur = deltaMot->SampleBoneRotation(i, deltaTime, bindQ);
                outPose.localPos[i] += (tCur - t0);
                outPose.localRot[i] = SafeNormalizeQuat(outPose.localRot[i] * (SafeQuatInverse(q0) * qCur), outPose.localRot[i]);
            }
            outPose.boneDrivenByFaceDelta[i] = true;
            anyLayerModified = true;
        }
    }

    if (anyLayerModified) {
        RebuildWorldAndSkinMatrices(skeleton, outPose);
    }

    // -------------------------------------------------------------------------
    // Layer 4: Procedural driven_bones (forearm/upperarm twist)
    // -------------------------------------------------------------------------
    if (opts.evalDrivenBones && !skeleton->GetDrivenBones().empty()) {
        EvaluateDrivenBones(skeleton, outPose);
    }

    // -------------------------------------------------------------------------
    // Layer 5: FaceFX speech & emotion layer (on top of Base Face + Delta)
    // -------------------------------------------------------------------------
    if (opts.faceFX != nullptr && opts.faceFxAnimIdx >= 0 && opts.faceFxWeight > 0.0f) {
        ApplyFaceFXLayer(skeleton, opts, outPose);
    }
}

void MetroPoseEvaluator::EvaluateDrivenBones(const MetroSkeleton* skeleton, EvaluatedPose& pose) {
    if (!skeleton || pose.numBones == 0) {
        return;
    }

    const auto& drivenRules = skeleton->GetDrivenBones();
    if (drivenRules.empty()) {
        return;
    }

    bool anyChanged = false;
    bool pendingRebuild = false;

    for (const MetroDrivenBone& rule : drivenRules) {
        const size_t targetBoneIdx = skeleton->FindBone(rule.bone);
        if (targetBoneIdx == kInvalidValue || targetBoneIdx >= pose.numBones) {
            continue;
        }

        const MetroProceduralComponent comp = scast<MetroProceduralComponent>(rule.component);
        if (comp == MetroProceduralComponent::None) {
            continue;
        }

        mat4 driverWorld = MatIdentity;
        mat4 parentWorld = MatIdentity;
        if (!ResolveNodeWorldMatrix(skeleton, pose, rule.driver, driverWorld)) {
            continue;
        }
        if (!ResolveNodeWorldMatrix(skeleton, pose, rule.driver_parent, parentWorld)) {
            continue;
        }

        // Exact 4A uSkeleton_m.dll procedural::apply_driven_bones (FUN_18002a740):
        //   AxisX/Y/Z -> Euler angle (degrees) of qRel4A = qDriver4A * conj(qParent4A)
        //              = MetroSwizzle(inv(qParentMex) * qDriverMex) via FUN_18003b350.
        //   OffsetX/Y/Z -> world translation delta (driver - driver_parent) in 4A space.
        float driverVal = 0.0f;
        const bool isRotationComp =
            (comp == MetroProceduralComponent::AxisX ||
             comp == MetroProceduralComponent::AxisY ||
             comp == MetroProceduralComponent::AxisZ);

        if (isRotationComp) {
            const quat qDriverMex = ExtractWorldRotationQuat(driverWorld);
            const quat qParentMex = ExtractWorldRotationQuat(parentWorld);
            const quat qRelMex = SafeNormalizeQuat(SafeQuatInverse(qParentMex) * qDriverMex, quat(1.0f, 0.0f, 0.0f, 0.0f));
            const quat qRel4A = SafeNormalizeQuat(MetroSwizzle(qRelMex), quat(1.0f, 0.0f, 0.0f, 0.0f));

            float rx = 0.0f, ry = 0.0f, rz = 0.0f;
            ExtractEuler4A_FUN_18003b350(qRel4A, rx, ry, rz);

            float rad = 0.0f;
            switch (comp) {
                case MetroProceduralComponent::AxisX: rad = rx; break;
                case MetroProceduralComponent::AxisY: rad = ry; break;
                case MetroProceduralComponent::AxisZ: rad = rz; break;
                default: break;
            }
            driverVal = Rad2Deg(rad);
        } else if (comp == MetroProceduralComponent::OffsetX ||
                   comp == MetroProceduralComponent::OffsetY ||
                   comp == MetroProceduralComponent::OffsetZ) {
            const vec3 deltaMex = vec3(driverWorld[3].x, driverWorld[3].y, driverWorld[3].z) -
                                  vec3(parentWorld[3].x, parentWorld[3].y, parentWorld[3].z);
            const vec3 delta4A = MetroSwizzle(deltaMex);
            switch (comp) {
                case MetroProceduralComponent::OffsetX: driverVal = delta4A.x; break;
                case MetroProceduralComponent::OffsetY: driverVal = delta4A.y; break;
                case MetroProceduralComponent::OffsetZ: driverVal = delta4A.z; break;
                default: break;
            }
        } else {
            continue;
        }

        if (!std::isfinite(driverVal)) {
            continue;
        }

        const float minLim = (std::min)(rule.value_min, rule.value_max);
        const float maxLim = (std::max)(rule.value_min, rule.value_max);
        const float clampedVal = (maxLim > minLim + 1e-6f) ? Clamp(driverVal, minLim, maxLim) : driverVal;

        const float span = rule.value_max - rule.value_min;
        const float u = (std::fabs(span) > 1e-6f) ? Clamp((driverVal - rule.value_min) / span, 0.0f, 1.0f) : 0.5f;

        bool ruleApplied = false;

        // Primary path: exact 4A twister .m2 motion lookup via VFS (e.g. twist.m2)
        if (!rule.twister.empty()) {
            const std::shared_ptr<MetroMotion> twisterMotion = FindOrLoadTwisterMotion(skeleton, rule.twister);
            if (twisterMotion && targetBoneIdx < twisterMotion->GetNumBones() && twisterMotion->IsBoneAnimated(targetBoneIdx)) {
                const float sampleTime = u * twisterMotion->GetMotionTimeInSeconds();
                if (twisterMotion->HasRotationCurve(targetBoneIdx)) {
                    pose.localRot[targetBoneIdx] = twisterMotion->SampleBoneRotation(
                        targetBoneIdx, sampleTime, skeleton->GetBoneRotation(targetBoneIdx));
                    ruleApplied = true;
                }
                if (twisterMotion->HasPositionCurve(targetBoneIdx)) {
                    const AttributeCurve* posCurve = twisterMotion->GetPositionCurve(targetBoneIdx);
                    if (posCurve && posCurve->type != AttribCurveType::OneValue) {
                        pose.localPos[targetBoneIdx] = twisterMotion->SampleBonePosition(
                            targetBoneIdx, sampleTime, skeleton->GetBonePosition(targetBoneIdx));
                        ruleApplied = true;
                    }
                }
                if (twisterMotion->HasScaleCurve(targetBoneIdx)) {
                    pose.localScale[targetBoneIdx] = twisterMotion->SampleBoneScale(
                        targetBoneIdx, sampleTime, vec3(1.0f));
                    ruleApplied = true;
                }
            }
        }

        // Analytical swing-twist fallback when VFS is not mounted or twister .m2 is unavailable
        if (!ruleApplied && isRotationComp) {
            // Verified against twist.m2 & FUN_18003b350:
            // +angle hand twist yields driverVal = -angle; twist bone follows by +0.5 * angle = -0.5 * clampedVal
            // around the driven 4A axis (swizzled: 4A X -> MetroEx Z, 4A Y -> Y, 4A Z -> X).
            const float halfTwistRad = -0.5f * Deg2Rad(clampedVal);
            vec3 axis4A(0.0f);
            switch (comp) {
                case MetroProceduralComponent::AxisX: axis4A = vec3(1.0f, 0.0f, 0.0f); break;
                case MetroProceduralComponent::AxisY: axis4A = vec3(0.0f, 1.0f, 0.0f); break;
                case MetroProceduralComponent::AxisZ: axis4A = vec3(0.0f, 0.0f, 1.0f); break;
                default: break;
            }
            const quat qTwist4A = QuatAngleAxis(halfTwistRad, axis4A);
            const quat qTwistMex = SafeNormalizeQuat(MetroSwizzle(qTwist4A), quat(1.0f, 0.0f, 0.0f, 0.0f));
            const quat& bindRot = skeleton->GetBoneRotation(targetBoneIdx);
            pose.localRot[targetBoneIdx] = SafeNormalizeQuat(bindRot * qTwistMex, bindRot);
            ruleApplied = true;
        }

        if (ruleApplied) {
            pose.boneDrivenByProcedural[targetBoneIdx] = true;
            anyChanged = true;
            pendingRebuild = true;
            if (rule.refresh_kids != 0) {
                RebuildWorldAndSkinMatrices(skeleton, pose);
                pendingRebuild = false;
            }
        }
    }

    if (anyChanged && pendingRebuild) {
        RebuildWorldAndSkinMatrices(skeleton, pose);
    }
}

void MetroPoseEvaluator::ApplyFaceFXLayer(const MetroSkeleton* skeleton, const PoseEvalOptions& opts, EvaluatedPose& pose) {
    if (!skeleton || !opts.faceFX || !opts.faceFX->IsLoaded() || opts.faceFxAnimIdx < 0 || opts.faceFxWeight <= 0.0f || pose.numBones == 0) {
        return;
    }

    MyArray<FaceFXBoneDelta> deltas;
    if (!opts.faceFX->EvaluateAnim(scast<size_t>(opts.faceFxAnimIdx), opts.faceFxTimeSec, deltas) || deltas.empty()) {
        return;
    }

    const float globalWeight = Clamp(opts.faceFxWeight, 0.0f, 1.0f);
    if (globalWeight <= 1e-6f) {
        return;
    }

    // Determine optional head partition or facial/head bone scope so body bones are never corrupted
    // if an actor contains unexpected entries, while still allowing Bip01_Head + all bn_* facial bones.
    const int headPartIdx = skeleton->FindPartition("head");
    const MetroPartition* headPart = (headPartIdx >= 0) ? &skeleton->GetPartition(scast<size_t>(headPartIdx)) : nullptr;

    bool anyChanged = false;
    const size_t numMasterBones = opts.faceFX->GetNumMasterBones();

    for (size_t di = 0; di < deltas.size(); ++di) {
        const FaceFXBoneDelta& d = deltas[di];
        size_t boneIdx = d.skeletonBoneIdx;

        // Safe on-the-fly lookup if caller passed an unbound MetroFaceFX instance
        if (boneIdx == kInvalidValue && di < numMasterBones) {
            const CharString& fxName = opts.faceFX->GetMasterBoneName(di);
            boneIdx = skeleton->FindBone(fxName);
            if (boneIdx == kInvalidValue) {
                CharString norm = fxName;
                for (char& c : norm) {
                    c = (c == ' ') ? '_' : scast<char>(std::tolower(scast<unsigned char>(c)));
                }
                boneIdx = skeleton->FindBone(norm);
            }
        }

        if (boneIdx == kInvalidValue || boneIdx >= pose.numBones) {
            continue;
        }

        // Guard against corrupting non-head/non-face body bones.
        // When faceFxIncludeHeadBone is false (clean Blender NLA export default), exclude BoneSection::Head
        // (bip01_head) so FaceFX speech layers cleanly over body animations without overriding body head rotation.
        const BoneSection sec = skeleton->GetBoneSection(boneIdx);
        const bool inHeadPart = (headPart != nullptr && boneIdx < headPart->infl.size() && headPart->infl[boneIdx] > 0);
        const bool allowHeadBone = opts.faceFxIncludeHeadBone;
        const bool isFacialOrHead = (headPart != nullptr)
            ? (sec == BoneSection::Face || inHeadPart || (allowHeadBone && sec == BoneSection::Head))
            : (sec != BoneSection::RootPelvis && sec != BoneSection::LeftArm &&
               sec != BoneSection::RightArm && sec != BoneSection::Legs && sec != BoneSection::GearCloth &&
               (allowHeadBone || sec != BoneSection::Head));
        if (!isFacialOrHead) {
            continue;
        }

        const float posSq = Dot(d.deltaPos, d.deltaPos);
        const float rotDiff = std::fabs(1.0f - (std::min)(1.0f, std::fabs(d.deltaRot.w)));
        if (posSq <= 1e-10f && rotDiff <= 1e-7f) {
            continue;
        }

        // Exact 4A uSkeleton_m.dll bone_apply_fx (1802c5fa0) in MetroEx swizzle space:
        //   4A applies ONLY rotation and position (never scale!):
        //   localRot4A' = Normalize(scaledDelta4A * localRot4A)
        //   MetroSwizzle anti-automorphism: S(A * B) = S(B) * S(A)
        //   => localRotMex' = Normalize(localRotMex * scaledDeltaMex)
        const quat scaledDeltaRot = ScaleDeltaQuatFromIdentity(d.deltaRot, globalWeight);
        pose.localRot[boneIdx] = SafeNormalizeQuat(pose.localRot[boneIdx] * scaledDeltaRot, pose.localRot[boneIdx]);
        pose.localPos[boneIdx] += d.deltaPos * globalWeight;
        pose.boneDrivenByFaceFX[boneIdx] = true;
        anyChanged = true;
    }

    if (anyChanged) {
        RebuildWorldAndSkinMatrices(skeleton, pose);
    }
}

void MetroPoseEvaluator::RebuildWorldAndSkinMatrices(const MetroSkeleton* skeleton, EvaluatedPose& pose) {
    if (!skeleton) {
        pose.numBones = 0;
        pose.auxWorldPose.clear();
        pose.locatorWorldPose.clear();
        return;
    }

    const size_t numBones = (std::min)(pose.numBones, EvaluatedPose::kMaxBones);
    uint8_t state[EvaluatedPose::kMaxBones] = {}; // 0 = unvisited, 1 = visiting, 2 = computed

    for (size_t startIdx = 0; startIdx < numBones; ++startIdx) {
        if (state[startIdx] == 2) {
            continue;
        }

        size_t chain[EvaluatedPose::kMaxBones];
        size_t chainLen = 0;
        size_t cur = startIdx;
        while (cur != MetroBone::InvalidIdx && cur < numBones && state[cur] == 0 && chainLen < EvaluatedPose::kMaxBones) {
            state[cur] = 1;
            chain[chainLen++] = cur;
            cur = skeleton->GetBoneParentIdx(cur);
        }

        for (size_t k = chainLen; k > 0; --k) {
            const size_t idx = chain[k - 1];
            const mat4 local = ComposeLocalTransform(pose.localPos[idx], pose.localRot[idx], pose.localScale[idx]);
            const size_t pIdx = skeleton->GetBoneParentIdx(idx);
            if (pIdx != MetroBone::InvalidIdx && pIdx < numBones && state[pIdx] == 2) {
                pose.worldPose[idx] = pose.worldPose[pIdx] * local;
            } else {
                pose.worldPose[idx] = local;
            }
            pose.skinMatrices[idx] = pose.worldPose[idx] * skeleton->GetBoneFullTransformInv(idx);
            state[idx] = 2;
        }
    }

    // Update aux_bones world transforms
    const auto& auxBones = skeleton->GetAuxBones();
    const size_t numAux = auxBones.size();
    pose.auxWorldPose.assign(numAux, MatIdentity);
    if (numAux > 0) {
        MyArray<uint8_t> auxState(numAux, 0);
        for (size_t startAux = 0; startAux < numAux; ++startAux) {
            if (auxState[startAux] == 2) {
                continue;
            }
            MyArray<size_t> chain;
            size_t cur = startAux;
            while (cur < numAux && auxState[cur] == 0) {
                auxState[cur] = 1;
                chain.push_back(cur);
                const CharString& pName = auxBones[cur].parent;
                const size_t boneParent = skeleton->FindBone(pName);
                if (boneParent != kInvalidValue) {
                    break;
                }
                const size_t auxParent = skeleton->FindAuxBone(pName);
                if (auxParent != kInvalidValue && auxParent != cur) {
                    cur = auxParent;
                } else {
                    break;
                }
            }
            for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
                const size_t aIdx = *it;
                const MetroAuxBone& aux = auxBones[aIdx];
                mat4 local = MatFromQuat(aux.q);
                local[3] = vec4(aux.t, 1.0f);

                const size_t boneParent = skeleton->FindBone(aux.parent);
                if (boneParent != kInvalidValue && boneParent < numBones) {
                    pose.auxWorldPose[aIdx] = pose.worldPose[boneParent] * local;
                } else {
                    const size_t auxParent = skeleton->FindAuxBone(aux.parent);
                    if (auxParent != kInvalidValue && auxParent < numAux && auxState[auxParent] == 2) {
                        pose.auxWorldPose[aIdx] = pose.auxWorldPose[auxParent] * local;
                    } else {
                        pose.auxWorldPose[aIdx] = local;
                    }
                }
                auxState[aIdx] = 2;
            }
        }
    }

    // Update locators world transforms
    const auto& locators = skeleton->GetLocators();
    const size_t numLocs = locators.size();
    pose.locatorWorldPose.assign(numLocs, MatIdentity);
    for (size_t i = 0; i < numLocs; ++i) {
        const MetroLocator& loc = locators[i];
        mat4 local = MatFromQuat(loc.q);
        local[3] = vec4(loc.t, 1.0f);

        const size_t boneParent = skeleton->FindBone(loc.parent);
        if (boneParent != kInvalidValue && boneParent < numBones) {
            pose.locatorWorldPose[i] = pose.worldPose[boneParent] * local;
        } else {
            const size_t auxParent = skeleton->FindAuxBone(loc.parent);
            if (auxParent != kInvalidValue && auxParent < numAux) {
                pose.locatorWorldPose[i] = pose.auxWorldPose[auxParent] * local;
            } else {
                pose.locatorWorldPose[i] = local;
            }
        }
    }
}

const MetroMotion* MetroPoseEvaluator::ResolveHudDeltaBaseMotion(MetroModel* mdl, const MetroMotion* deltaMot) {
    if (!mdl || !mdl->IsAnimated() || !deltaMot || !deltaMot->IsDeltaMotion()) {
        return nullptr;
    }
    const MetroSkeleton* skel = mdl->GetSkeleton();
    if (!skel) {
        return nullptr;
    }
    // Human characters with a 'head' partition use Base Face Pose / Face Delta layers instead
    if (skel->FindPartition("head") >= 0) {
        return nullptr;
    }
    const size_t numMots = mdl->GetNumMotions();
    if (numMots == 0) {
        return nullptr;
    }

    auto findNonDelta = [&](const CharString& targetLow) -> const MetroMotion* {
        for (size_t i = 0; i < numMots; ++i) {
            if (ToLowerAscii(mdl->GetMotionName(i)) == targetLow) {
                const MetroMotion* cand = mdl->GetMotion(i);
                if (cand && cand != deltaMot && !cand->IsDeltaMotion()) {
                    return cand;
                }
            }
        }
        return nullptr;
    };

    auto tryPrefixWithSuffixes = [&](const CharString& pref, const char* suf0, const char* suf1) -> const MetroMotion* {
        if (pref.empty()) return nullptr;
        if (const MetroMotion* m = findNonDelta(pref + suf0)) return m;
        if (suf1) {
            if (const MetroMotion* m = findNonDelta(pref + suf1)) return m;
        }
        if (pref.rfind("z_dlc1_", 0) == 0 || pref.rfind("z_dlc2_", 0) == 0 || pref.rfind("z_dlc3_", 0) == 0) {
            const CharString stripped = pref.substr(7);
            if (!stripped.empty()) {
                if (const MetroMotion* m = findNonDelta(stripped + suf0)) return m;
                if (suf1) {
                    if (const MetroMotion* m = findNonDelta(stripped + suf1)) return m;
                }
                if (pref.rfind("z_dlc3_", 0) == 0) {
                    if (const MetroMotion* m = findNonDelta("z_dlc1_" + stripped + suf0)) return m;
                    if (suf1) {
                        if (const MetroMotion* m = findNonDelta("z_dlc1_" + stripped + suf1)) return m;
                    }
                } else if (pref.rfind("z_dlc1_", 0) == 0) {
                    if (const MetroMotion* m = findNonDelta("z_dlc3_" + stripped + suf0)) return m;
                    if (suf1) {
                        if (const MetroMotion* m = findNonDelta("z_dlc3_" + stripped + suf1)) return m;
                    }
                }
            }
        }
        return nullptr;
    };

    CharString norm = ToLowerAscii(deltaMot->GetName());
    if (norm.rfind("delta_", 0) == 0) {
        norm = norm.substr(6);
    } else {
        const size_t dpos = norm.find("_delta_");
        if (dpos != CharString::npos &&
            (norm.rfind("z_dlc1_", 0) == 0 || norm.rfind("z_dlc2_", 0) == 0 || norm.rfind("z_dlc3_", 0) == 0) &&
            dpos == 6) {
            norm = norm.substr(0, 7) + norm.substr(13);
        }
    }

    size_t pos = norm.find("_zazigalka_");
    if (pos != CharString::npos) {
        if (const MetroMotion* m = tryPrefixWithSuffixes(norm.substr(0, pos), "_zazigalka_idle_0", "_zazigalka_idle")) {
            return m;
        }
    }
    pos = norm.find("_aim_");
    if (pos != CharString::npos) {
        if (const MetroMotion* m = tryPrefixWithSuffixes(norm.substr(0, pos), "_aim_idle_0", "_aim_idle")) {
            return m;
        }
    }
    pos = norm.find("_g_");
    if (pos != CharString::npos) {
        if (const MetroMotion* m = tryPrefixWithSuffixes(norm.substr(0, pos), "_g_idle_0", "_g_idle")) {
            return m;
        }
    }

    MyArray<size_t> underscores;
    for (size_t i = 0; i < norm.size(); ++i) {
        if (norm[i] == '_') underscores.push_back(i);
    }
    for (size_t k = underscores.size(); k > 0; --k) {
        const CharString pref = norm.substr(0, underscores[k - 1]);
        if (const MetroMotion* m = tryPrefixWithSuffixes(pref, "_idle_0", "_idle")) {
            return m;
        }
    }
    return nullptr;
}

void MetroPoseEvaluator::ApplyWeaponAuxPartitionOverlay(MetroModel* mdl,
                                                        const MetroMotion* mainMot,
                                                        float animTime,
                                                        const PoseEvalOptions& baseOpts,
                                                        EvaluatedPose& dstPose) {
    if (!mdl || !mainMot || !mdl->IsAnimated()) return;
    const MetroSkeleton* skel = mdl->GetSkeleton();
    if (!skel || dstPose.numBones == 0) return;

    const CharString motLow = ToLowerAscii(mainMot->GetName());
    if (motLow != "ubludok_reload" && motLow != "ubludok_reload_drive_0") {
        return;
    }
    const size_t magIdx = skel->FindBone("bone_magazin");
    if (magIdx == kInvalidValue || magIdx >= dstPose.numBones || mainMot->IsBoneAnimated(magIdx)) {
        return;
    }
    const size_t auxIdx = mdl->FindMotionByName("ubludok_oboyma_reload_0");
    if (auxIdx == kInvalidValue) {
        return;
    }
    const MetroMotion* auxMot = mdl->GetMotion(auxIdx);
    if (!auxMot) {
        return;
    }

    float auxTime = animTime;
    const float auxDur = auxMot->GetLoopCycleDurationInSeconds();
    if (auxDur > 1e-5f) {
        if (auxMot->IsLoopedMotion()) {
            auxTime = std::fmodf(std::max(0.0f, animTime), auxDur);
        } else {
            auxTime = Clamp(animTime, 0.0f, auxDur);
        }
    } else {
        auxTime = 0.0f;
    }

    PoseEvalOptions auxOpts = baseOpts;
    auxOpts.partitionMode = AnimPartitionMode::AllRaw;
    auxOpts.explicitPartitionIdx = -1;
    auxOpts.deltaBaseMotion = nullptr;
    auxOpts.baseFaceMotion = nullptr;
    auxOpts.faceDeltaMotion = nullptr;
    auxOpts.faceFX = nullptr;
    auxOpts.rootMotionMode = RootMotionMode::RawInPlace;

    EvaluatedPose auxPose;
    EvaluatePose(skel, auxMot, auxTime, auxOpts, auxPose);

    const int obPartIdx = skel->FindPartition("oboyma");
    const MetroPartition* obPart = (obPartIdx >= 0) ? &skel->GetPartition(scast<size_t>(obPartIdx)) : nullptr;
    const size_t numBones = (std::min)(dstPose.numBones, auxPose.numBones);
    bool modified = false;
    for (size_t b = 0; b < numBones; ++b) {
        bool inOboyma = (obPart && b < obPart->infl.size() && obPart->infl[b] > 0);
        if (!inOboyma) {
            const CharString bn = ToLowerAscii(skel->GetBoneName(b));
            inOboyma = (bn == "bone_magazin" || bn.rfind("bone_patron_", 0) == 0);
        }
        if (inOboyma && auxMot->IsBoneAnimated(b)) {
            dstPose.localPos[b]   = auxPose.localPos[b];
            dstPose.localRot[b]   = auxPose.localRot[b];
            dstPose.localScale[b] = auxPose.localScale[b];
            dstPose.boneDrivenByMotion[b] = true;
            modified = true;
        }
    }
    if (modified) {
        RebuildWorldAndSkinMatrices(skel, dstPose);
    }
}
