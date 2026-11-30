#include "AssetInspector.h"
#include "AppSession.h"
#include "LegacyMotionRepair.h"
#include "SimpleJson.h"
#include "metro/MetroFileSystem.h"
#include "metro/MetroTexturesDatabase.h"
#include "metro/MetroConfigDatabase.h"
#include "metro/MetroModel.h"
#include "metro/MetroSkeleton.h"
#include "metro/MetroMotion.h"
#include "metro/MetroTexture.h"
#include "metro/MetroLocalization.h"
#include "metro/MetroSound.h"

#include <cmath>
#include <cctype>
#include <memory>

namespace mex {

static CharString ToLowerAsc(const CharString& s) {
    CharString out = s;
    for (char& c : out) {
        c = scast<char>(std::tolower(scast<unsigned char>(c)));
    }
    return out;
}

static const char* PixelFormatToString(MetroTexture::PixelFormat fmt) {
    switch (fmt) {
        case MetroTexture::PixelFormat::BC1:                  return "BC1";
        case MetroTexture::PixelFormat::BC3:                  return "BC3";
        case MetroTexture::PixelFormat::RGBA8_UNORM:          return "RGBA8_UNORM";
        case MetroTexture::PixelFormat::RGBA8_SNORM:          return "RGBA8_SNORM";
        case MetroTexture::PixelFormat::BC6H:                 return "BC6H";
        case MetroTexture::PixelFormat::BC7:                  return "BC7";
        case MetroTexture::PixelFormat::RG8_UNORM:            return "RG8_UNORM";
        case MetroTexture::PixelFormat::RG8_SNORM:            return "RG8_SNORM";
        case MetroTexture::PixelFormat::DEPTH_32F_S8:         return "DEPTH_32F_S8";
        case MetroTexture::PixelFormat::DEPTH_32F:            return "DEPTH_32F";
        case MetroTexture::PixelFormat::R32_F:                return "R32_F";
        case MetroTexture::PixelFormat::RGBA16_F:             return "RGBA16_F";
        case MetroTexture::PixelFormat::RG16_F:               return "RG16_F";
        case MetroTexture::PixelFormat::RGBA16_U:             return "RGBA16_U";
        case MetroTexture::PixelFormat::R8_UNORM:             return "R8_UNORM";
        case MetroTexture::PixelFormat::R8_U:                 return "R8_U";
        case MetroTexture::PixelFormat::RGB10_UNORM_A2_UNORM: return "RGB10_UNORM_A2_UNORM";
        case MetroTexture::PixelFormat::RGB10_SNORM_A2_UNORM: return "RGB10_SNORM_A2_UNORM";
        case MetroTexture::PixelFormat::R11G11B10_F:          return "R11G11B10_F";
        case MetroTexture::PixelFormat::R16_UNORM:            return "R16_UNORM";
        case MetroTexture::PixelFormat::R32_U:                return "R32_U";
        case MetroTexture::PixelFormat::RGBA32_F:             return "RGBA32_F";
        case MetroTexture::PixelFormat::PPS:                  return "PPS";
        case MetroTexture::PixelFormat::BGRA8_UNORM:          return "BGRA8_UNORM";
        default:                                              return "Invalid";
    }
}

static void WriteVec3(JsonBuilder& jb, const vec3& v) {
    jb.BeginArray();
    jb.ValueDouble(v.x);
    jb.ValueDouble(v.y);
    jb.ValueDouble(v.z);
    jb.EndArray();
}

static void WriteVec4(JsonBuilder& jb, const vec4& v) {
    jb.BeginArray();
    jb.ValueDouble(v.x);
    jb.ValueDouble(v.y);
    jb.ValueDouble(v.z);
    jb.ValueDouble(v.w);
    jb.EndArray();
}

CharString AssetInspector::InspectVfxSummaryJson() {
    AppSession& session = AppSession::Get();
    std::lock_guard<std::recursive_mutex> lock(session.Mutex());

    JsonBuilder jb;
    jb.BeginObject();
    jb.KVBool("loaded", session.IsLoaded());
    jb.KVString("sourcePath", session.GetSourcePath().u8string());
    jb.KVBool("singleVfx", session.IsSingleVFX());
    jb.KVUInt("gameVersionCode", session.GetGameVersion());
    jb.KVString("gameVersion", session.GetGameVersionName());

    size_t folders = 0, files = 0;
    session.GetTreeCounts(folders, files);
    jb.KVUInt("totalFolders", folders);
    jb.KVUInt("totalFiles", files);

    jb.KVBool("hasTexturesDatabase", session.HasTexturesDatabase());
    jb.KVUInt("texturesDatabaseCount", MetroTexturesDatabase::Get().Good() ? MetroTexturesDatabase::Get().GetNumTextures() : 0);

    MetroConfigsDatabase* cfgDb = session.GetConfigsDatabase();
    jb.KVBool("hasConfigsDatabase", cfgDb != nullptr);
    jb.KVUInt("configsDatabaseCount", cfgDb ? cfgDb->GetNumFiles() : 0);

    jb.Key("loadedVfxNames");
    jb.BeginArray();
    const MetroFileSystem& mfs = MetroFileSystem::Get();
    for (size_t i = 0; i < 64; ++i) {
        const CharString& vfxName = mfs.GetVFXName(i);
        if (vfxName.empty()) break;
        jb.ValueString(vfxName);
    }
    jb.EndArray();

    {
        const fs::path defaultPatchDir = LegacyMotionPatchManager::GetDefaultPatchDir(LegacyMotionPatchManager::GetExecutableDir());
        const fs::path overlayRoot = mfs.GetPatchOverlayRoot();
        LegacyPatchManifest manifest;
        LegacyMotionPatchManager::LoadManifest(overlayRoot.empty() ? defaultPatchDir : overlayRoot, manifest);

        jb.Key("patchOverlay");
        jb.BeginObject();
        jb.KVBool("exists", manifest.exists);
        jb.KVBool("enabled", mfs.IsPatchOverlayEnabled());
        jb.KVUInt("activePatchedFileCount", mfs.GetPatchedFileCount());
        jb.KVUInt("diskFileCount", manifest.fileCountOnDisk);
        jb.KVString("patchDir", manifest.patchDir.u8string());
        jb.KVString("mode", manifest.modeName);
        jb.KVString("timestampUtc", manifest.timestampUtc);
        jb.EndObject();
    }

    jb.EndObject();
    return jb.Str();
}

CharString AssetInspector::InspectModelJson(MetroModel* loadedModel, MyHandle fileHandle) {
    AppSession& session = AppSession::Get();
    std::lock_guard<std::recursive_mutex> lock(session.Mutex());

    std::unique_ptr<MetroModel> tempModel;
    MetroModel* mdl = loadedModel;
    StringArray missingLinks;
    CharString failedSkelPath;
    if (!mdl && fileHandle != kInvalidHandle) {
        MemStream stream = MetroFileSystem::Get().OpenFileStream(fileHandle);
        if (stream) {
            tempModel = std::make_unique<MetroModel>();
            if (tempModel->LoadFromData(stream, fileHandle)) {
                mdl = tempModel.get();
            } else {
                missingLinks = tempModel->GetMissingMeshLinks();
                failedSkelPath = tempModel->GetSkeletonPath();
                tempModel.reset();
            }
        }
    }

    JsonBuilder jb;
    jb.BeginObject();
    if (!mdl) {
        jb.KVBool("ok", false);
        if (!missingLinks.empty()) {
            CharString err = "Model has 0 meshes because linked .mesh files are missing in VFS: ";
            for (size_t i = 0; i < missingLinks.size(); ++i) {
                if (i > 0) err += ", ";
                err += missingLinks[i];
            }
            jb.KVString("error", err);
            jb.Key("missingMeshLinks");
            jb.BeginArray();
            for (const CharString& ml : missingLinks) {
                jb.ValueString(ml);
            }
            jb.EndArray();
            if (!failedSkelPath.empty()) {
                jb.KVString("skeletonPath", failedSkelPath);
            }
        } else {
            jb.KVString("error", "No model loaded or failed to parse model");
        }
        jb.EndObject();
        return jb.Str();
    }

    jb.KVBool("ok", true);
    if (fileHandle != kInvalidHandle) {
        jb.KVString("path", MetroFileSystem::Get().GetFullPath(fileHandle));
    }

    // Raw subchunks table from stream if fileHandle is available
    uint8_t headerVersion = 0;
    jb.Key("rawSubchunks");
    jb.BeginArray();
    if (fileHandle != kInvalidHandle) {
        MemStream raw = MetroFileSystem::Get().OpenFileStream(fileHandle);
        while (raw.Remains() >= 8) {
            const size_t offset = raw.GetCursor();
            const uint32_t chunkId = raw.ReadTyped<uint32_t>();
            const uint32_t chunkSize = raw.ReadTyped<uint32_t>();
            const size_t chunkEnd = offset + 8 + chunkSize;

            if (chunkId == 1 && raw.Remains() >= 1) {
                headerVersion = raw.ReadTyped<uint8_t>();
            }

            jb.BeginObject();
            jb.KVUInt("chunkId", chunkId);
            jb.KVUInt("offset", offset);
            jb.KVUInt("size", chunkSize);
            jb.EndObject();

            if (chunkEnd > raw.Length()) break;
            raw.SetCursor(chunkEnd);
        }
    }
    jb.EndArray();

    jb.KVUInt("headerVersion", headerVersion);
    jb.KVBool("isAnimated", mdl->IsAnimated());
    jb.KVString("comment", mdl->GetComment());

    jb.Key("bbox");
    jb.BeginObject();
    jb.Key("min"); WriteVec3(jb, mdl->GetBBox().minimum);
    jb.Key("max"); WriteVec3(jb, mdl->GetBBox().maximum);
    jb.EndObject();

    jb.Key("bsphere");
    WriteVec4(jb, mdl->GetBSphere());

    jb.Key("lodsAvailable");
    jb.BeginArray();
    jb.ValueInt(0);
    if (mdl->HasLodModel(0)) jb.ValueInt(1);
    if (mdl->HasLodModel(1)) jb.ValueInt(2);
    jb.EndArray();

    // Meshes
    size_t totalVerts = 0;
    size_t totalTris = 0;
    jb.Key("meshes");
    jb.BeginArray();
    for (size_t i = 0; i < mdl->GetNumMeshes(); ++i) {
        const MetroMesh* mesh = mdl->GetMesh(i);
        if (!mesh) continue;
        totalVerts += mesh->vertices.size();
        totalTris += mesh->faces.size();

        jb.BeginObject();
        jb.KVUInt("index", i);
        jb.KVUInt("version", mesh->version);
        jb.KVBool("skinned", mesh->skinned);
        jb.KVBool("isCollision", mesh->isCollision);
        jb.KVUInt("flags", mesh->flags);
        jb.KVDouble("vscale", mesh->vscale);
        jb.KVUInt("type", mesh->type);
        jb.KVUInt("shaderId", mesh->shaderId);
        jb.KVUInt("numVertices", mesh->vertices.size());
        jb.KVUInt("numTriangles", mesh->faces.size());
        jb.KVUInt("numBonesRemap", mesh->bonesRemap.size());
        jb.Key("materials");
        jb.BeginArray();
        for (const auto& mat : mesh->materials) {
            jb.ValueString(mat);
        }
        jb.EndArray();
        jb.EndObject();
    }
    jb.EndArray();

    jb.KVUInt("totalVertices", totalVerts);
    jb.KVUInt("totalTriangles", totalTris);

    // Skeleton
    const MetroSkeleton* skel = mdl->GetSkeleton();
    jb.Key("skeleton");
    if (skel) {
        jb.BeginObject();
        jb.KVString("path", mdl->GetSkeletonPath().empty() ? "Inline" : mdl->GetSkeletonPath());
        jb.KVUInt("numBones", skel->GetNumBones());
        jb.KVString("motionsStr", skel->GetMotionsStr());
        jb.Key("bones");
        jb.BeginArray();
        for (size_t i = 0; i < skel->GetNumBones(); ++i) {
            jb.BeginObject();
            jb.KVUInt("index", i);
            jb.KVString("name", skel->GetBoneName(i));
            const size_t parentIdx = skel->GetBoneParentIdx(i);
            if (parentIdx == MetroBone::InvalidIdx) {
                jb.Key("parentIndex"); jb.ValueInt(-1);
            } else {
                jb.KVUInt("parentIndex", parentIdx);
            }
            jb.Key("pos"); WriteVec3(jb, skel->GetBonePosition(i));
            const quat& q = skel->GetBoneRotation(i);
            jb.Key("rot"); WriteVec4(jb, vec4(q.x, q.y, q.z, q.w));
            jb.EndObject();
        }
        jb.EndArray();

        const auto& locators = skel->GetLocators();
        jb.KVUInt("numLocators", locators.size());
        jb.Key("locators");
        jb.BeginArray();
        for (size_t l = 0; l < locators.size(); ++l) {
            jb.BeginObject();
            jb.KVUInt("index", l);
            jb.KVString("name", locators[l].name);
            jb.KVString("parent", locators[l].parent);
            jb.Key("pos"); WriteVec3(jb, locators[l].t);
            jb.Key("rot"); WriteVec4(jb, vec4(locators[l].q.x, locators[l].q.y, locators[l].q.z, locators[l].q.w));
            jb.EndObject();
        }
        jb.EndArray();

        const auto& auxBones = skel->GetAuxBones();
        jb.KVUInt("numAuxBones", auxBones.size());
        jb.Key("auxBones");
        jb.BeginArray();
        for (size_t a = 0; a < auxBones.size(); ++a) {
            jb.BeginObject();
            jb.KVUInt("index", a);
            jb.KVString("name", auxBones[a].name);
            jb.KVString("parent", auxBones[a].parent);
            jb.Key("pos"); WriteVec3(jb, auxBones[a].t);
            jb.Key("rot"); WriteVec4(jb, vec4(auxBones[a].q.x, auxBones[a].q.y, auxBones[a].q.z, auxBones[a].q.w));
            jb.EndObject();
        }
        jb.EndArray();

        jb.EndObject();
    } else {
        jb.ValueNull();
    }

    // Chunk 34 motion_substs & default facial idle metadata
    const auto& substs = mdl->GetMotionSubsts();
    jb.Key("motionSubsts");
    jb.BeginArray();
    for (const MetroMotionSubst& sub : substs) {
        jb.BeginObject();
        jb.KVString("source", sub.source);
        jb.KVString("target", sub.target);
        const size_t targetIdx = mdl->FindMotionByName(sub.target);
        if (targetIdx != kInvalidValue) {
            jb.KVUInt("targetIndex", targetIdx);
        } else {
            jb.KVInt("targetIndex", -1);
        }
        jb.EndObject();
    }
    jb.EndArray();

    const size_t defFaceIdx = mdl->GetDefaultFaceIdleMotionIdx();
    if (defFaceIdx != kInvalidValue) {
        jb.KVUInt("defaultFaceIdleIndex", defFaceIdx);
        jb.KVString("defaultFaceIdleName", mdl->GetMotionName(defFaceIdx));
    } else {
        jb.KVInt("defaultFaceIdleIndex", -1);
        jb.KVString("defaultFaceIdleName", "");
    }

    const size_t faceDeltaIdx = mdl->GetFaceDeltaMotionIdx();
    if (faceDeltaIdx != kInvalidValue) {
        jb.KVUInt("faceDeltaIndex", faceDeltaIdx);
        jb.KVString("faceDeltaName", mdl->GetMotionName(faceDeltaIdx));
    } else {
        jb.KVInt("faceDeltaIndex", -1);
        jb.KVString("faceDeltaName", "");
    }

    // Motions summary
    jb.Key("motions");
    jb.BeginArray();
    for (size_t i = 0; i < mdl->GetNumMotions(); ++i) {
        const CharString mName = mdl->GetMotionName(i);
        const CharString substTarget = mdl->ResolveMotionSubst(mName);
        jb.BeginObject();
        jb.KVUInt("index", i);
        jb.KVString("name", mName);
        jb.KVString("path", mdl->GetMotionPath(i));
        jb.KVDouble("duration", mdl->GetMotionDuration(i));
        jb.KVUInt("flags", mdl->GetMotionFlags(i));
        jb.KVBool("isDelta", mdl->IsMotionDelta(i));
        jb.KVString("category", MetroModel::MotionCategoryToName(mdl->GetMotionCategory(i)));
        jb.KVString("generation", MetroMotion::MotionGenerationToName(mdl->GetMotionGeneration(i)));
        jb.KVBool("patched", mdl->IsMotionPatched(i));
        if (!substTarget.empty()) {
            jb.KVString("substTarget", substTarget);
        }
        jb.EndObject();
    }
    jb.EndArray();

    jb.EndObject();
    return jb.Str();
}

CharString AssetInspector::InspectMotionCurvesJson(MetroModel* loadedModel,
                                                   MyHandle modelHandle,
                                                   size_t motionIdx,
                                                   const CharString& boneFilter,
                                                   size_t maxSamplesPerCurve) {
    AppSession& session = AppSession::Get();
    std::lock_guard<std::recursive_mutex> lock(session.Mutex());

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

    JsonBuilder jb;
    jb.BeginObject();
    if (!mdl || motionIdx >= mdl->GetNumMotions()) {
        jb.KVBool("ok", false);
        jb.KVString("error", "Model not loaded or motion index out of range");
        jb.EndObject();
        return jb.Str();
    }

    const MetroMotion* m = mdl->GetMotion(motionIdx);
    if (!m) {
        jb.KVBool("ok", false);
        jb.KVString("error", "Failed to load motion data");
        jb.EndObject();
        return jb.Str();
    }

    const MetroSkeleton* skel = mdl->GetSkeleton();
    const CharString filterLower = ToLowerAsc(boneFilter);

    jb.KVBool("ok", true);
    jb.KVUInt("motionIndex", motionIdx);
    jb.KVString("name", m->GetName());
    jb.KVUInt("version", m->mVersion);
    jb.KVBool("isRedux", m->mVersion == MetroMotion::kMVersionRedux);
    jb.KVUInt("bonesCRC", m->mBonesCRC);
    jb.KVUInt("numBones", m->mNumBones);
    jb.KVUInt("numLocators", m->mNumLocators);
    jb.KVUInt("flags", m->mFlags);
    jb.KVDouble("speed", m->mSpeed);
    jb.KVDouble("accrue", m->mAccrue);
    jb.KVDouble("falloff", m->mFalloff);
    jb.KVUInt("numFrames", m->mNumFrames);
    jb.KVDouble("durationSeconds", m->GetMotionTimeInSeconds());
    jb.KVDouble("headerDurationSeconds", m->GetHeaderDurationInSeconds());
    jb.KVDouble("curveMaxTimeSeconds", m->GetCurveMaxTimeInSeconds());
    jb.KVString("generation", MetroMotion::MotionGenerationToName(m->GetGeneration()));
    jb.KVBool("isLegacy30Fps", m->IsLegacy30Fps());
    jb.KVBool("loadedFromPatchOverlay", m->IsLoadedFromPatchOverlay());
    jb.KVBool("isLoopedMotion", m->IsLoopedMotion());
    jb.KVBool("isXFormMotion", m->IsXFormMotion());
    jb.KVBool("hasXFormCurve", m->HasXFormCurve());
    jb.KVUInt("affectedBonesCount", m->mVersion == MetroMotion::kMVersionRedux
        ? m->mAffectedBones_Redux.CountOnes()
        : m->mAffectedBones.CountOnes());
    jb.KVUInt("highQualityBonesCount", m->mVersion == MetroMotion::kMVersionRedux
        ? m->mHighQualityBones_Redux.CountOnes()
        : m->mHighQualityBones.CountOnes());

    jb.Key("xform");
    jb.BeginObject();
    const AttributeCurve* xfRot = m->GetXFormRotationCurve();
    const AttributeCurve* xfPos = m->GetXFormPositionCurve();
    const AttributeCurve* xfScl = m->GetXFormScaleCurve();
    jb.KVUInt("rotPoints", xfRot ? xfRot->points.size() : 0);
    jb.KVUInt("posPoints", xfPos ? xfPos->points.size() : 0);
    jb.KVUInt("scalePoints", xfScl ? xfScl->points.size() : 0);
    float xfTravelM = 0.0f;
    if (xfPos && xfPos->points.size() >= 2) {
        const vec4& p0 = xfPos->points.front().value;
        const vec4& p1 = xfPos->points.back().value;
        xfTravelM = Length(vec3(p1.x - p0.x, p1.y - p0.y, p1.z - p0.z));
    }
    jb.KVDouble("totalTravelMeters", xfTravelM);
    if (maxSamplesPerCurve > 0) {
        auto writeXfSamples = [&](const char* keyName, const AttributeCurve* curve) {
            if (!curve || curve->points.empty()) return;
            jb.Key(keyName);
            jb.BeginArray();
            const size_t n = std::min(curve->points.size(), maxSamplesPerCurve);
            for (size_t k = 0; k < n; ++k) {
                jb.BeginObject();
                jb.KVDouble("t", curve->points[k].time);
                jb.Key("v"); WriteVec4(jb, curve->points[k].value);
                jb.EndObject();
            }
            jb.EndArray();
        };
        writeXfSamples("rotSamples", xfRot);
        writeXfSamples("posSamples", xfPos);
    }
    jb.EndObject();

    size_t totalNanPoints = 0;
    size_t totalUnnormalizedQuats = 0;
    size_t totalZeroScales = 0;

    jb.Key("bones");
    jb.BeginArray();
    for (size_t b = 0; b < m->mNumBones; ++b) {
        CharString boneName = (skel && b < skel->GetNumBones()) ? skel->GetBoneName(b) : ("bone_" + std::to_string(b));

        const bool hasRot = b < m->mBonesRotations.size();
        const bool hasPos = b < m->mBonesPositions.size();
        const bool hasScale = b < m->mBonesScales.size();

        size_t nanCount = 0;
        size_t badQuatCount = 0;
        size_t zeroScaleCount = 0;

        if (hasRot) {
            for (const auto& pt : m->mBonesRotations[b].points) {
                if (!std::isfinite(pt.time) || !std::isfinite(pt.value.x) || !std::isfinite(pt.value.y) ||
                    !std::isfinite(pt.value.z) || !std::isfinite(pt.value.w)) {
                    nanCount++;
                } else {
                    const float len2 = pt.value.x * pt.value.x + pt.value.y * pt.value.y +
                                       pt.value.z * pt.value.z + pt.value.w * pt.value.w;
                    if (std::fabs(len2 - 1.0f) > 0.05f) {
                        badQuatCount++;
                    }
                }
            }
        }
        if (hasPos) {
            for (const auto& pt : m->mBonesPositions[b].points) {
                if (!std::isfinite(pt.time) || !std::isfinite(pt.value.x) || !std::isfinite(pt.value.y) || !std::isfinite(pt.value.z)) {
                    nanCount++;
                }
            }
        }
        if (hasScale) {
            for (const auto& pt : m->mBonesScales[b].points) {
                if (!std::isfinite(pt.time) || !std::isfinite(pt.value.x) || !std::isfinite(pt.value.y) || !std::isfinite(pt.value.z)) {
                    nanCount++;
                } else if (pt.value.x <= 0.0f || pt.value.y <= 0.0f || pt.value.z <= 0.0f) {
                    zeroScaleCount++;
                }
            }
        }

        totalNanPoints += nanCount;
        totalUnnormalizedQuats += badQuatCount;
        totalZeroScales += zeroScaleCount;

        if (!filterLower.empty() && ToLowerAsc(boneName).find(filterLower) == CharString::npos) {
            continue;
        }

        jb.BeginObject();
        jb.KVUInt("boneIndex", b);
        jb.KVString("boneName", boneName);
        jb.KVBool("animated", m->IsBoneAnimated(b));
        jb.KVUInt("rotPoints", hasRot ? m->mBonesRotations[b].points.size() : 0);
        jb.KVUInt("posPoints", hasPos ? m->mBonesPositions[b].points.size() : 0);
        jb.KVUInt("scalePoints", hasScale ? m->mBonesScales[b].points.size() : 0);
        jb.KVUInt("nanPoints", nanCount);
        jb.KVUInt("unnormalizedQuats", badQuatCount);
        jb.KVUInt("nonPositiveScales", zeroScaleCount);

        auto writeSamples = [&](const char* keyName, const AttributeCurve& curve) {
            jb.Key(keyName);
            jb.BeginArray();
            const size_t n = std::min(curve.points.size(), maxSamplesPerCurve);
            for (size_t k = 0; k < n; ++k) {
                jb.BeginObject();
                jb.KVDouble("t", curve.points[k].time);
                jb.Key("v"); WriteVec4(jb, curve.points[k].value);
                jb.EndObject();
            }
            jb.EndArray();
        };

        if (maxSamplesPerCurve > 0) {
            if (hasRot && !m->mBonesRotations[b].points.empty()) writeSamples("rotSamples", m->mBonesRotations[b]);
            if (hasPos && !m->mBonesPositions[b].points.empty()) writeSamples("posSamples", m->mBonesPositions[b]);
            if (hasScale && !m->mBonesScales[b].points.empty()) writeSamples("scaleSamples", m->mBonesScales[b]);
        }

        jb.EndObject();
    }
    jb.EndArray();

    jb.Key("anomaliesSummary");
    jb.BeginObject();
    jb.KVUInt("totalNanPoints", totalNanPoints);
    jb.KVUInt("totalUnnormalizedQuats", totalUnnormalizedQuats);
    jb.KVUInt("totalNonPositiveScales", totalZeroScales);
    jb.EndObject();

    jb.EndObject();
    return jb.Str();
}

CharString AssetInspector::InspectTextureJson(MyHandle fileHandle) {
    AppSession& session = AppSession::Get();
    std::lock_guard<std::recursive_mutex> lock(session.Mutex());

    JsonBuilder jb;
    jb.BeginObject();
    if (fileHandle == kInvalidHandle) {
        jb.KVBool("ok", false);
        jb.KVString("error", "Invalid texture handle");
        jb.EndObject();
        return jb.Str();
    }

    const MetroFileSystem& mfs = MetroFileSystem::Get();
    const CharString fullPath = mfs.GetFullPath(fileHandle);
    const CharString fileName = mfs.GetName(fileHandle);

    MemStream stream = mfs.OpenFileStream(fileHandle);
    if (!stream) {
        jb.KVBool("ok", false);
        jb.KVString("error", "Failed to open texture stream");
        jb.EndObject();
        return jb.Str();
    }

    MetroTexture tex;
    if (!tex.LoadFromData(stream, fileHandle)) {
        jb.KVBool("ok", false);
        jb.KVString("error", "Failed to decode texture");
        jb.KVString("path", fullPath);
        jb.EndObject();
        return jb.Str();
    }

    jb.KVBool("ok", true);
    jb.KVString("path", fullPath);
    jb.KVString("name", fileName);
    jb.KVUInt("compressedSize", mfs.GetCompressedSize(fileHandle));
    jb.KVUInt("uncompressedSize", mfs.GetUncompressedSize(fileHandle));
    jb.KVUInt("width", tex.GetWidth());
    jb.KVUInt("height", tex.GetHeight());
    jb.KVUInt("depth", tex.GetDepth());
    jb.KVUInt("numMips", tex.GetNumMips());
    jb.KVBool("isCubemap", tex.IsCubemap());
    jb.KVBool("isCrunched", !fileName.empty() && fileName.back() == 'c');
    jb.KVString("pixelFormat", PixelFormatToString(tex.GetFormat()));
    jb.KVUInt("pixelFormatCode", scast<uint32_t>(tex.GetFormat()));

    const bool hasDb = MetroTexturesDatabase::Get().Good() || MetroTexturesDatabase::Get().IsReduxMode();
    const CharString kTexPrefix = R"(content\textures\)";
    bool foundInDb = false;
    if (hasDb && fullPath.size() > kTexPrefix.size() && fullPath.compare(0, kTexPrefix.size(), kTexPrefix) == 0) {
        CharString rel = fullPath.substr(kTexPrefix.size());
        const size_t dot = rel.find_last_of('.');
        if (dot != CharString::npos) rel = rel.substr(0, dot);
        const MetroTextureInfo* mti = MetroTexturesDatabase::Get().GetInfoByName(rel);
        foundInDb = (mti != nullptr);
        jb.KVBool("inTexturesDatabase", foundInDb);
        if (mti) {
            jb.KVUInt("dbWidth", mti->width);
            jb.KVUInt("dbHeight", mti->height);
            jb.KVBool("streamable", mti->streamable);
            jb.KVString("bumpName", mti->bump_name);
            jb.KVString("detName", mti->det_name);
        }
        const bool isAlbedo = MetroTexturesDatabase::Get().IsAlbedo(fileHandle);
        jb.KVBool("isAlbedo", isAlbedo);
        MetroSurfaceDescription surf = MetroTexturesDatabase::Get().GetSurfaceSet(fileHandle);
        jb.Key("surfaceSet");
        jb.BeginObject();
        jb.KVString("albedo", surf.albedoPath);
        jb.KVString("bump", surf.bumpPath);
        jb.KVString("normalmap", surf.normalmapPath);
        jb.KVString("detail", surf.detailPath);
        jb.EndObject();
    } else {
        jb.KVBool("inTexturesDatabase", false);
    }

    jb.EndObject();
    return jb.Str();
}

CharString AssetInspector::InspectConfigBinJson(const CharString& filter, size_t offset, size_t limit) {
    AppSession& session = AppSession::Get();
    std::lock_guard<std::recursive_mutex> lock(session.Mutex());

    JsonBuilder jb;
    jb.BeginObject();
    MetroConfigsDatabase* cfgDb = session.GetConfigsDatabase();
    if (!cfgDb) {
        jb.KVBool("ok", false);
        jb.KVString("error", "config.bin is not loaded");
        jb.EndObject();
        return jb.Str();
    }

    const CharString filterLower = ToLowerAsc(filter);
    const size_t total = cfgDb->GetNumFiles();
    size_t matched = 0;
    size_t decryptedCount = 0;

    jb.KVBool("ok", true);
    jb.KVUInt("totalEntries", total);

    jb.Key("entries");
    jb.BeginArray();
    for (size_t i = 0; i < total; ++i) {
        const auto& ci = cfgDb->GetFileByIdx(i);
        if (!ci.nameStr.empty()) decryptedCount++;

        CharString displayName = ci.nameStr;
        if (displayName.empty()) {
            char buf[64];
            snprintf(buf, sizeof(buf), "unknCRC32_0x%X.bin", ci.nameCRC);
            displayName = buf;
        }

        if (!filterLower.empty() && ToLowerAsc(displayName).find(filterLower) == CharString::npos) {
            continue;
        }

        if (matched >= offset && (limit == 0 || (matched - offset) < limit)) {
            jb.BeginObject();
            jb.KVUInt("index", i);
            jb.KVString("name", displayName);
            jb.KVBool("decrypted", !ci.nameStr.empty());
            jb.KVUInt("nameCRC", ci.nameCRC);
            jb.KVUInt("offset", ci.offset);
            jb.KVUInt("length", ci.length);
            jb.EndObject();
        }
        matched++;
    }
    jb.EndArray();
    jb.KVUInt("decryptedTotal", decryptedCount);
    jb.KVUInt("matchedEntries", matched);
    jb.EndObject();
    return jb.Str();
}

CharString AssetInspector::InspectLocalizationJson(MyHandle fileHandle,
                                                   const CharString& filter,
                                                   size_t offset,
                                                   size_t limit) {
    AppSession& session = AppSession::Get();
    std::lock_guard<std::recursive_mutex> lock(session.Mutex());

    JsonBuilder jb;
    jb.BeginObject();
    if (fileHandle == kInvalidHandle) {
        jb.KVBool("ok", false);
        jb.KVString("error", "Invalid localization handle");
        jb.EndObject();
        return jb.Str();
    }

    MemStream stream = MetroFileSystem::Get().OpenFileStream(fileHandle);
    MetroLocalization loc;
    if (!stream || !loc.LoadFromData(stream)) {
        jb.KVBool("ok", false);
        jb.KVString("error", "Failed to load localization file");
        jb.EndObject();
        return jb.Str();
    }

    const CharString filterLower = ToLowerAsc(filter);
    const size_t total = loc.GetNumStrings();
    size_t matched = 0;

    jb.KVBool("ok", true);
    jb.KVString("path", MetroFileSystem::Get().GetFullPath(fileHandle));
    jb.KVUInt("totalStrings", total);
    jb.Key("entries");
    jb.BeginArray();
    for (size_t i = 0; i < total; ++i) {
        const CharString& key = loc.GetKey(i);
        const CharString val = WideToUtf8(loc.GetValue(i));
        if (!filterLower.empty()) {
            if (ToLowerAsc(key).find(filterLower) == CharString::npos &&
                ToLowerAsc(val).find(filterLower) == CharString::npos) {
                continue;
            }
        }
        if (matched >= offset && (limit == 0 || (matched - offset) < limit)) {
            jb.BeginObject();
            jb.KVUInt("index", i);
            jb.KVString("key", key);
            jb.KVString("value", val);
            jb.EndObject();
        }
        matched++;
    }
    jb.EndArray();
    jb.KVUInt("matchedStrings", matched);
    jb.EndObject();
    return jb.Str();
}

CharString AssetInspector::InspectSoundJson(MyHandle fileHandle) {
    AppSession& session = AppSession::Get();
    std::lock_guard<std::recursive_mutex> lock(session.Mutex());

    JsonBuilder jb;
    jb.BeginObject();
    if (fileHandle == kInvalidHandle) {
        jb.KVBool("ok", false);
        jb.KVString("error", "Invalid sound handle");
        jb.EndObject();
        return jb.Str();
    }

    const MetroFileSystem& mfs = MetroFileSystem::Get();
    MemStream stream = mfs.OpenFileStream(fileHandle);
    MetroSound sound;
    if (!stream || !sound.LoadFromData(stream)) {
        jb.KVBool("ok", false);
        jb.KVString("error", "Failed to load sound");
        jb.EndObject();
        return jb.Str();
    }

    BytesArray wav;
    const bool decoded = sound.GetWAVE(wav);

    jb.KVBool("ok", decoded);
    jb.KVString("path", mfs.GetFullPath(fileHandle));
    jb.KVUInt("rawOggSize", mfs.GetUncompressedSize(fileHandle));
    jb.KVUInt("decodedWavSize", wav.size());

    if (decoded && wav.size() >= 44) {
        const uint16_t channels = *rcast<const uint16_t*>(wav.data() + 22);
        const uint32_t sampleRate = *rcast<const uint32_t*>(wav.data() + 24);
        const uint16_t bitsPerSample = *rcast<const uint16_t*>(wav.data() + 34);
        const uint32_t dataSize = *rcast<const uint32_t*>(wav.data() + 40);
        const double bytesPerSec = scast<double>(sampleRate) * channels * (bitsPerSample / 8.0);
        const double durationSec = (bytesPerSec > 0.0) ? (scast<double>(dataSize) / bytesPerSec) : 0.0;

        jb.KVUInt("channels", channels);
        jb.KVUInt("sampleRate", sampleRate);
        jb.KVUInt("bitsPerSample", bitsPerSample);
        jb.KVUInt("pcmBytes", dataSize);
        jb.KVDouble("durationSeconds", durationSec);
    }

    jb.EndObject();
    return jb.Str();
}

} // namespace mex
