#include "MetroModel.h"
#include "MetroFileSystem.h"
#include "MetroTexturesDatabase.h"
#include "MetroSkeleton.h"
#include "MetroMotion.h"
#include "MetroPoseEvaluator.h"
#include "MetroFaceFX.h"

#define FBXSDK_NEW_API
#define FBXSDK_SHARED
#include "fbxsdk.h"

#pragma comment (lib, "libfbxsdk.lib")

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <locale>
#include <mutex>
#include <sstream>

enum ModelChunks {
    MC_HeaderChunk          = 0x00000001,
    MC_MaterialsChunk       = 0x00000002,
    MC_VerticesChunk        = 0x00000003,
    MC_FacesChunk           = 0x00000004,
    MC_SkinnedVerticesChunk = 0x00000005,

    MC_SubMeshesChunk       = 0x00000009,

    MC_Lod_1_Chunk          = 0x0000000B,   // 11
    MC_Lod_2_Chunk          = 0x0000000C,   // 12

    MC_MeshesInline         = 0x0000000F,   // 15
    MC_MeshesLinks          = 0x00000010,   // 16

    MC_SkeletonLink         = 0x00000014,   // 20
    MC_SkeletonInline       = 0x00000018,   // 24

    MC_MotionSubsts         = 0x00000022,   // 34
    MC_Comment              = 0x00000024,   // 36
};

enum MeshesChunks {
    MC_Lod_0_MeshChunk      = 0x00000000,
    MC_Lod_1_MeshChunk      = 0x00000001,
    MC_Lod_2_MeshChunk      = 0x00000002,
};


static const size_t kModelVersionMinSupported = 21;
static const size_t kModelVersionRedux      = 22;
static const size_t kModelVersionArktika1   = 32;
static const size_t kModelVersionExodus     = 42;

static const size_t kMetroModelMaxMaterials = 4;

PACKED_STRUCT_BEGIN
struct MdlHeader {          // size = 64
    enum : uint32_t {
        Flag_ModelIsDraft = 1
    };

    uint8_t     version;
    uint8_t     type;
    uint16_t    shaderId;
    AABBox      bbox;
    vec4        bsphere;
    uint32_t    checkSum;
    float       invLod;
    uint32_t    flags;
    float       vscale;
    float       texelDensity;
} PACKED_STRUCT_END;

MetroModel::MetroModel()
    : mVersion(0)
    , mSkeleton(nullptr)
    , mDefaultFaceIdleMotionIdx(kInvalidValue)
    , mFaceDeltaMotionIdx(kInvalidValue)
    , mCurrentMesh(nullptr)
    , mThisFileIdx(MetroFile::InvalidFileIdx)
{
    for (size_t i = 0; i < kMetroModelMaxLods; ++i) {
        mLodModels[i] = nullptr;
    }
}
MetroModel::~MetroModel() {
    std::for_each(mMeshes.begin(), mMeshes.end(), [](MetroMesh* mesh) { delete mesh; });
    std::for_each(mMotions.begin(), mMotions.end(), [](MetroModel::MotionInfo& mi) { MySafeDelete(mi.motion); });
    MySafeDelete(mSkeleton);
    for (size_t i = 0; i < kMetroModelMaxLods; ++i) {
        MySafeDelete(mLodModels[i]);
    }
}

bool MetroModel::LoadFromData(MemStream& stream, const size_t fileIdx) {
    bool result = false;

    mThisFileIdx = fileIdx;

    this->ReadSubChunks(stream);

    if (mVersion >= kModelVersionMinSupported) {
        this->LoadMotions();
    }

    result = !mMeshes.empty();

    return result;
}

static vec3 SafeNormalizeVec3(const vec3& v) {
    const float lenSq = v.x * v.x + v.y * v.y + v.z * v.z;
    if (lenSq > 1e-10f) {
        const float invLen = 1.0f / std::sqrt(lenSq);
        return vec3(v.x * invLen, v.y * invLen, v.z * invLen);
    }
    return vec3(0.0f, 1.0f, 0.0f);
}

static size_t ExtractNormalizedVertexWeights(const MetroVertex& v,
                                             const size_t numBones,
                                             size_t outBones[4],
                                             float outWeights[4]) {
    size_t count = 0;
    float weightSum = 0.0f;

    for (size_t k = 0; k < 4; ++k) {
        const uint8_t rawW = v.weights[k];
        if (rawW == 0) {
            continue;
        }
        const size_t boneIdx = scast<size_t>(v.bones[k]);
        if (boneIdx >= numBones) {
            continue;
        }
        const float w = scast<float>(rawW) * (1.0f / 255.0f);

        // Merge duplicate bone indices in the 4 influence slots
        bool merged = false;
        for (size_t m = 0; m < count; ++m) {
            if (outBones[m] == boneIdx) {
                outWeights[m] += w;
                merged = true;
                break;
            }
        }
        if (!merged) {
            outBones[count] = boneIdx;
            outWeights[count] = w;
            ++count;
        }
        weightSum += w;
    }

    if (count > 0 && weightSum > 1e-6f) {
        const float invSum = 1.0f / weightSum;
        for (size_t m = 0; m < count; ++m) {
            outWeights[m] *= invSum;
        }
    } else {
        count = 0;
    }

    return count;
}

static CharString AllocateUniqueMaterialName(const CharString& desiredName, MyDict<CharString, int>& usedNames) {
    auto it = usedNames.find(desiredName);
    if (it == usedNames.end()) {
        usedNames[desiredName] = 1;
        return desiredName;
    }
    int suffix = it->second;
    while (true) {
        CharString candidate = desiredName + "_" + std::to_string(suffix);
        if (usedNames.find(candidate) == usedNames.end()) {
            it->second = suffix + 1;
            usedNames[candidate] = 1;
            return candidate;
        }
        ++suffix;
    }
}

static CharString FormatTexturePathForExport(const fs::path& modelFolder,
                                             const CharString& relFileName,
                                             const bool relativePaths) {
    if (relFileName.empty()) {
        return CharString();
    }
    if (relativePaths || modelFolder.empty()) {
        return relFileName;
    }
    return (modelFolder / fs::u8path(relFileName)).u8string();
}

bool MetroModel::SaveAsOBJ(const fs::path& filePath, const bool excludeCollision) {
    ModelExportOptions opts;
    opts.excludeCollision = excludeCollision;
    return this->SaveAsOBJ(filePath, opts);
}

bool MetroModel::SaveAsOBJ(const fs::path& filePath, const ModelExportOptions& exportOpts) {
    bool result = false;

    std::ofstream file(filePath, std::ofstream::binary);
    if (!file.good()) {
        return false;
    }

    fs::path mtlPath = filePath;
    mtlPath.replace_extension(".mtl");
    const CharString mtlFileName = mtlPath.filename().u8string();
    const fs::path modelFolder = filePath.parent_path();

    const float objScale = mex::GetModelObjScale(exportOpts.scaleMode);
    const MetroSkeleton* effectiveSkeleton = exportOpts.overrideSkeleton ? exportOpts.overrideSkeleton : mSkeleton;

    MyArray<CharString> localSharedKeys;
    ModelExportOptions effOpts = exportOpts;
    if (!effOpts.sharedOpaqueAlphaTexKeys) {
        mex::CollectSharedOpaqueAlphaTextureKeys(this, effOpts.excludeCollision, false, localSharedKeys);
        effOpts.sharedOpaqueAlphaTexKeys = &localSharedKeys;
    }

    EvaluatedPose restFacePose;
    const EvaluatedPose* activePose = nullptr;
    if (exportOpts.bakePoseToObj && exportOpts.bakedPose && exportOpts.bakedPose->numBones > 0) {
        activePose = exportOpts.bakedPose;
    } else if (exportOpts.applyBaseFacePose && effectiveSkeleton) {
        const MetroMotion* baseFaceMot = exportOpts.overrideBaseFaceMotion;
        if (!baseFaceMot) {
            const size_t defFaceIdx = this->GetDefaultFaceIdleMotionIdx();
            if (defFaceIdx != kInvalidValue) {
                baseFaceMot = this->GetMotion(defFaceIdx);
            }
        }
        if (baseFaceMot) {
            PoseEvalOptions faceOpts;
            faceOpts.partitionMode = AnimPartitionMode::AutoEngine;
            faceOpts.evalDrivenBones = false; // Modify ONLY head-partition facial bones; keep all body/twist bones at exact bind pose
            faceOpts.baseFaceMotion = baseFaceMot;
            MetroPoseEvaluator::EvaluatePose(effectiveSkeleton, nullptr, 0.0f, faceOpts, restFacePose);
            if (restFacePose.numBones > 0) {
                activePose = &restFacePose;
            }
        }
    }

    const bool isExplicitBakedPose = (exportOpts.bakePoseToObj && exportOpts.bakedPose && exportOpts.bakedPose->numBones > 0);

    std::ostringstream stringBuilder;
    stringBuilder.imbue(std::locale::classic());
    stringBuilder << std::setprecision(6);
    stringBuilder << "# Generated from Metro model file by MetroEX" << std::endl;
    stringBuilder << "# Scale mode: "
                  << (exportOpts.scaleMode == ModelScaleMode::Centimeters ? "Centimeters (x100)"
                      : (exportOpts.scaleMode == ModelScaleMode::Legacy10x ? "Legacy" : "Meters (1:1)"))
                  << (isExplicitBakedPose ? " | Baked Pose" : (activePose ? " | Base Face Pose (Chunk 34)" : " | Bind Pose"))
                  << std::endl << std::endl;
    stringBuilder << "mtllib " << mtlFileName << std::endl << std::endl;

    struct ObjMatEntry {
        ResolvedModelMaterial resolved;
        CharString uniqueName;
    };
    MyDict<CharString, size_t> matKeyToIdx;
    MyArray<ObjMatEntry> uniqueMaterials;
    MyDict<CharString, int> usedMatNames;

    size_t lastIdx = 0;
    for (size_t i = 0; i < mMeshes.size(); ++i) {
        if (exportOpts.cancelFlag && exportOpts.cancelFlag->load(std::memory_order_relaxed)) {
            if (exportOpts.outCancelled) *exportOpts.outCancelled = true;
            file.close();
            std::error_code rmEc;
            fs::remove(filePath, rmEc);
            return false;
        }
        const MetroMesh* mesh = mMeshes[i];

        if (!mesh || mesh->vertices.empty() || mesh->faces.empty()) {
            continue;
        }
        if (exportOpts.excludeCollision && mesh->isCollision) {
            continue;
        }

        const CharString rawTexName = (!mesh->materials.empty()) ? mesh->materials[0] : CharString();
        const CharString shaderName = (mesh->materials.size() > 1) ? mesh->materials[1] : CharString();

        ResolvedModelMaterial resolved = mex::ResolveModelMaterial(rawTexName, shaderName, effOpts);
        CharString useMtlName;
        auto mit = matKeyToIdx.find(resolved.materialKey);
        if (mit == matKeyToIdx.end()) {
            ObjMatEntry entry;
            entry.resolved = resolved;
            entry.uniqueName = AllocateUniqueMaterialName(resolved.materialName, usedMatNames);
            useMtlName = entry.uniqueName;
            matKeyToIdx[resolved.materialKey] = uniqueMaterials.size();
            uniqueMaterials.push_back(std::move(entry));
        } else {
            useMtlName = uniqueMaterials[mit->second].uniqueName;
        }

        const bool applySkin = (activePose != nullptr && mesh->skinned);

        MyArray<vec3> outPositions;
        MyArray<vec3> outNormals;
        outPositions.reserve(mesh->vertices.size());
        outNormals.reserve(mesh->vertices.size());

        for (const MetroVertex& v : mesh->vertices) {
            vec3 pos = v.pos;
            vec3 nrm(v.normal.x, v.normal.y, v.normal.z);

            if (applySkin) {
                size_t slotBones[4];
                float slotWeights[4];
                const size_t cnt = ExtractNormalizedVertexWeights(v, activePose->numBones, slotBones, slotWeights);
                if (cnt > 0) {
                    vec3 sp(0.0f);
                    vec3 sn(0.0f);
                    for (size_t k = 0; k < cnt; ++k) {
                        const mat4& sm = activePose->skinMatrices[slotBones[k]];
                        sp += vec3(sm * vec4(v.pos, 1.0f)) * slotWeights[k];
                        sn += (mat3(sm) * nrm) * slotWeights[k];
                    }
                    pos = sp;
                    nrm = sn;
                }
            }

            outPositions.push_back(pos * objScale);
            outNormals.push_back(SafeNormalizeVec3(nrm));
        }

        const CharString meshObjName = CharString("mesh_") + std::to_string(i) + "_" +
            mex::SanitizeExportIdentifier(useMtlName, "part");

        stringBuilder << "o " << meshObjName << std::endl;
        for (const vec3& p : outPositions) {
            stringBuilder << "v " << p.x << ' ' << p.y << ' ' << p.z << std::endl;
        }
        stringBuilder << "# " << outPositions.size() << " vertices" << std::endl;

        for (const MetroVertex& v : mesh->vertices) {
            stringBuilder << "vt " << v.uv0.x << ' ' << (1.0f - v.uv0.y) << std::endl;
        }
        stringBuilder << "# " << mesh->vertices.size() << " texcoords" << std::endl;

        for (const vec3& n : outNormals) {
            stringBuilder << "vn " << n.x << ' ' << n.y << ' ' << n.z << std::endl;
        }
        stringBuilder << "# " << outNormals.size() << " normals" << std::endl;

        stringBuilder << "g " << meshObjName << std::endl;
        stringBuilder << "usemtl " << useMtlName << std::endl;

        for (const MetroFace& f : mesh->faces) {
            const size_t a = f.c + lastIdx + 1;
            const size_t b = f.b + lastIdx + 1;
            const size_t c = f.a + lastIdx + 1;

            stringBuilder << "f " << a << '/' << a << '/' << a
                          << ' ' << b << '/' << b << '/' << b
                          << ' ' << c << '/' << c << '/' << c << std::endl;
        }
        stringBuilder << "# " << mesh->faces.size() << " faces" << std::endl << std::endl;

        lastIdx += mesh->vertices.size();
    }

    const CharString str = stringBuilder.str();
    file.write(str.c_str(), str.length());
    file.flush();
    file.close();

    std::ofstream mtlFile(mtlPath, std::ofstream::binary);
    if (mtlFile.good()) {
        std::ostringstream mtlBuilder;
        mtlBuilder.imbue(std::locale::classic());
        mtlBuilder << std::setprecision(4);
        mtlBuilder << "# Material library generated by MetroEX" << std::endl << std::endl;

        for (const ObjMatEntry& entry : uniqueMaterials) {
            const ResolvedModelMaterial& rm = entry.resolved;
            if (rm.isEyeAdd) {
                // Transparent wet cornea specular overlay — never opaque diffuse or white emissive
                mtlBuilder << "newmtl " << entry.uniqueName << std::endl;
                mtlBuilder << "Kd 1.0 1.0 1.0" << std::endl;
                mtlBuilder << "Ks 1.0 1.0 1.0" << std::endl;
                mtlBuilder << "Ns 900" << std::endl;
                mtlBuilder << "Pr 0.02" << std::endl;
                mtlBuilder << "Ni 1.38" << std::endl;
                mtlBuilder << "d 0.08" << std::endl;
                mtlBuilder << "Ke 0 0 0" << std::endl;
                mtlBuilder << "illum 2" << std::endl;
                if (!rm.corneaAlphaFile.empty()) {
                    const CharString corneaRef = FormatTexturePathForExport(modelFolder, rm.corneaAlphaFile, effOpts.relativeTexturePaths);
                    mtlBuilder << "map_Kd " << corneaRef << std::endl;
                    mtlBuilder << "map_d " << corneaRef << std::endl;
                }
                mtlBuilder << std::endl;
                continue;
            }
            const bool isGlass = rm.isGlass;
            const bool isCutoutOrAlpha = rm.usesDiffuseAlpha;
            const bool isEmissive = (rm.alphaMode == 6 || rm.alphaMode == 2 || rm.isFxAdditive || rm.alphaMode == 16);

            mtlBuilder << "newmtl " << entry.uniqueName << std::endl;
            mtlBuilder << "Kd 1.0 1.0 1.0" << std::endl;
            if (isGlass) {
                const float glassOp = std::clamp(rm.opacity, 0.05f, 0.95f);
                mtlBuilder << "Ks 0.9 0.9 0.9" << std::endl;
                mtlBuilder << "Ns 500" << std::endl;
                mtlBuilder << "Pr 0.05" << std::endl;
                mtlBuilder << "Ni 1.5" << std::endl;
                mtlBuilder << "d " << glassOp << std::endl;
            } else {
                mtlBuilder << "Ks 0.25 0.25 0.25" << std::endl;
                mtlBuilder << "Ns 25" << std::endl;
                if (rm.roughnessFile.empty()) {
                    mtlBuilder << "Pr 0.5" << std::endl;
                }
                mtlBuilder << "d 1.0" << std::endl;
            }
            if (isEmissive) {
                const float em = (rm.alphaMode == 11 || rm.alphaMode == 17) ? 2.0f
                               : (rm.isFxAdditive ? 1.5f
                               : ((rm.alphaMode == 6 || rm.alphaMode == 2) ? 1.0f : 0.6f));
                mtlBuilder << "Ke " << em << ' ' << em << ' ' << em << std::endl;
            } else {
                mtlBuilder << "Ke 0 0 0" << std::endl;
            }
            mtlBuilder << "illum 2" << std::endl;

            if (!rm.diffuseFile.empty()) {
                const CharString diffRef = FormatTexturePathForExport(modelFolder, rm.diffuseFile, effOpts.relativeTexturePaths);
                mtlBuilder << "map_Kd " << diffRef << std::endl;
                if (isCutoutOrAlpha) {
                    mtlBuilder << "map_d " << diffRef << std::endl;
                }
                if (isEmissive) {
                    mtlBuilder << "map_Ke " << diffRef << std::endl;
                }
            }

            if (rm.isTangentNormal && !rm.normalFile.empty()) {
                const CharString normRef = FormatTexturePathForExport(modelFolder, rm.normalFile, exportOpts.relativeTexturePaths);
                mtlBuilder << "map_Bump -bm 1.0 " << normRef << std::endl;
                mtlBuilder << "norm " << normRef << std::endl;
            } else if (!rm.rawBumpFile.empty()) {
                const CharString bumpRef = FormatTexturePathForExport(modelFolder, rm.rawBumpFile, exportOpts.relativeTexturePaths);
                mtlBuilder << "map_Bump -bm 1.0 " << bumpRef << std::endl;
            }

            if (!rm.roughnessFile.empty()) {
                const CharString roughRef = FormatTexturePathForExport(modelFolder, rm.roughnessFile, exportOpts.relativeTexturePaths);
                mtlBuilder << "map_Pr " << roughRef << std::endl;
            }
            if (!rm.specularFile.empty()) {
                const CharString specRef = FormatTexturePathForExport(modelFolder, rm.specularFile, exportOpts.relativeTexturePaths);
                mtlBuilder << "map_Ks " << specRef << std::endl;
            }
            if (!rm.heightFile.empty()) {
                const CharString heightRef = FormatTexturePathForExport(modelFolder, rm.heightFile, exportOpts.relativeTexturePaths);
                mtlBuilder << "map_disp " << heightRef << std::endl;
            }

            mtlBuilder << std::endl;
        }

        const CharString mtlStr = mtlBuilder.str();
        mtlFile.write(mtlStr.c_str(), mtlStr.length());
        mtlFile.flush();
    }

    result = true;
    return result;
}

struct ClusterInfo {
    MyArray<int>      vertexIdxs;
    MyArray<double>   weights;
};

static bool CollectClusters(const MetroMesh* mesh, const MetroSkeleton* skeleton, MyArray<ClusterInfo>& clusters) {
    if (!mesh || !skeleton || !mesh->skinned) {
        clusters.clear();
        return false;
    }

    const size_t numBones = skeleton->GetNumBones();
    clusters.assign(numBones, ClusterInfo{});

    bool anyInfluence = false;
    for (size_t j = 0; j < mesh->vertices.size(); ++j) {
        const MetroVertex& v = mesh->vertices[j];
        size_t slotBones[4];
        float slotWeights[4];
        const size_t count = ExtractNormalizedVertexWeights(v, numBones, slotBones, slotWeights);
        for (size_t k = 0; k < count; ++k) {
            ClusterInfo& cluster = clusters[slotBones[k]];
            cluster.vertexIdxs.push_back(scast<int>(j));
            cluster.weights.push_back(scast<double>(slotWeights[k]));
            anyInfluence = true;
        }
    }

    return anyInfluence;
}

static FbxVector4 MetroVecToFbxVec(const vec3& v, const double coordScale) {
    return FbxVector4(scast<double>(v.x) * coordScale,
                      scast<double>(v.y) * coordScale,
                      scast<double>(v.z) * coordScale);
}

static FbxVector4 MetroRotToFbxRot(const quat& q) {
    // Use Autodesk FBX SDK's native XYZ Euler decomposition via FbxAMatrix::SetQ -> GetR().
    // Unlike glm::eulerAngles (which suffers from sign-flipping gimbal lock at Y = +/-90 deg,
    // e.g. helsing_root [0, 90, 90] and ak/basic_suit bones), FbxAMatrix::GetR() is exact in double precision.
    const float lenSq = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    if (lenSq <= 1e-10f) {
        return FbxVector4(0.0, 0.0, 0.0);
    }
    const float invLen = 1.0f / std::sqrt(lenSq);
    FbxQuaternion fq(
        scast<double>(q.x * invLen),
        scast<double>(q.y * invLen),
        scast<double>(q.z * invLen),
        scast<double>(q.w * invLen)
    );
    FbxAMatrix m;
    m.SetQ(fq);
    return m.GetR();
}

static FbxNode* CreateFBXSkeleton(FbxScene* scene,
                                  const MetroSkeleton* skeleton,
                                  const double coordScale,
                                  const bool exportLocatorsAndAux,
                                  const EvaluatedPose* restPoseOverride,
                                  MyArray<FbxNode*>& boneNodes) {
    const size_t numBones = skeleton->GetNumBones();
    boneNodes.clear();
    boneNodes.reserve(numBones);

    // Wrap the skeleton in an identity FbxNull "Armature" container and mark EVERY real Metro bone
    // as eLimbNode. This prevents Blender (io_scene_fbx) from consuming bone 0 (e.g. root_2012 or bip01)
    // as the Armature object itself, which previously stripped Armature modifiers from meshes skinned
    // solely to root_2012 and inflated leaf bones to 1.0m.
    FbxNull* armAttr = FbxNull::Create(scene, "Armature");
    armAttr->Look.Set(FbxNull::eNone);
    FbxNode* armNode = FbxNode::Create(scene, "Armature");
    armNode->SetNodeAttribute(armAttr);
    armNode->LclTranslation.Set(FbxDouble3(0.0, 0.0, 0.0));
    armNode->LclRotation.Set(FbxDouble3(0.0, 0.0, 0.0));
    armNode->LclScaling.Set(FbxDouble3(1.0, 1.0, 1.0));

    MyDict<CharString, FbxNode*> boneNameMap;

    for (size_t i = 0; i < numBones; ++i) {
        const CharString& name = skeleton->GetBoneName(i);

        FbxSkeleton* attribute = FbxSkeleton::Create(scene, name.c_str());
        attribute->SetSkeletonType(FbxSkeleton::eLimbNode);
        attribute->Size.Set(0.05 * coordScale);

        FbxNode* node = FbxNode::Create(scene, name.c_str());
        node->SetNodeAttribute(attribute);

        boneNodes.push_back(node);
        boneNameMap[name] = node;
    }

    for (size_t i = 0; i < numBones; ++i) {
        FbxNode* node = boneNodes[i];
        const size_t parentIdx = skeleton->GetBoneParentIdx(i);

        const bool useOverride = (restPoseOverride != nullptr && i < restPoseOverride->numBones);
        const quat bindQ = useOverride ? restPoseOverride->localRot[i] : skeleton->GetBoneRotation(i);
        const vec3 bindT = useOverride ? restPoseOverride->localPos[i] : skeleton->GetBonePosition(i);

        node->LclTranslation.Set(MetroVecToFbxVec(bindT, coordScale));
        node->LclRotation.Set(MetroRotToFbxRot(bindQ));

        if (MetroBone::InvalidIdx != parentIdx && parentIdx < numBones && parentIdx != i) {
            boneNodes[parentIdx]->AddChild(node);
        } else {
            armNode->AddChild(node);
        }
    }

    if (!exportLocatorsAndAux) {
        return armNode;
    }

    // Export aux_bones as FBX Null (Empty) nodes attached to their parent bone (or identity Armature origin if parent is empty)
    const MyArray<MetroAuxBone>& auxBones = skeleton->GetAuxBones();
    MyDict<CharString, FbxNode*> auxNodeMap;
    MyArray<FbxNode*> auxNodes;
    auxNodes.reserve(auxBones.size());

    for (const MetroAuxBone& aux : auxBones) {
        CharString nodeName = aux.name.empty() ? CharString("aux_bone") : aux.name;
        if (boneNameMap.find(nodeName) != boneNameMap.end()) {
            nodeName += "_aux";
        }
        FbxNull* nullAttr = FbxNull::Create(scene, nodeName.c_str());
        nullAttr->Look.Set(FbxNull::eCross);
        nullAttr->Size.Set(0.03 * coordScale);

        FbxNode* auxNode = FbxNode::Create(scene, nodeName.c_str());
        auxNode->SetNodeAttribute(nullAttr);
        auxNode->LclTranslation.Set(MetroVecToFbxVec(aux.t, coordScale));
        auxNode->LclRotation.Set(MetroRotToFbxRot(aux.q));

        auxNodes.push_back(auxNode);
        if (!aux.name.empty()) {
            auxNodeMap[aux.name] = auxNode;
        }
    }

    for (size_t i = 0; i < auxBones.size(); ++i) {
        const MetroAuxBone& aux = auxBones[i];
        FbxNode* auxNode = auxNodes[i];
        FbxNode* parentNode = nullptr;
        if (!aux.parent.empty()) {
            const size_t pIdx = skeleton->FindBone(aux.parent);
            if (pIdx < boneNodes.size()) {
                parentNode = boneNodes[pIdx];
            } else {
                auto ait = auxNodeMap.find(aux.parent);
                if (ait != auxNodeMap.end() && ait->second != auxNode) {
                    parentNode = ait->second;
                }
            }
        }
        if (parentNode) {
            parentNode->AddChild(auxNode);
        } else {
            // World-space aux_bone (parent == "") -> attach to identity origin, NOT bip01
            armNode->AddChild(auxNode);
        }
    }

    // Export loc_* attachment locators as FBX Null (Empty) cross nodes attached to their parent bone / aux bone
    // (or identity origin for world-space locators like loc_melee_* / loc_look_at_me_* whose parent is empty)
    const MyArray<MetroLocator>& locators = skeleton->GetLocators();
    for (const MetroLocator& loc : locators) {
        CharString nodeName = loc.name.empty() ? CharString("loc_unnamed") : loc.name;
        if (boneNameMap.find(nodeName) != boneNameMap.end()) {
            nodeName += "_loc";
        }
        FbxNull* nullAttr = FbxNull::Create(scene, nodeName.c_str());
        nullAttr->Look.Set(FbxNull::eCross);
        nullAttr->Size.Set(0.05 * coordScale);

        FbxNode* locNode = FbxNode::Create(scene, nodeName.c_str());
        locNode->SetNodeAttribute(nullAttr);
        locNode->LclTranslation.Set(MetroVecToFbxVec(loc.t, coordScale));
        locNode->LclRotation.Set(MetroRotToFbxRot(loc.q));

        FbxNode* parentNode = nullptr;
        if (!loc.parent.empty()) {
            const size_t pIdx = skeleton->FindBone(loc.parent);
            if (pIdx < boneNodes.size()) {
                parentNode = boneNodes[pIdx];
            } else {
                auto ait = auxNodeMap.find(loc.parent);
                if (ait != auxNodeMap.end()) {
                    parentNode = ait->second;
                }
            }
        }
        if (parentNode) {
            parentNode->AddChild(locNode);
        } else {
            // World-space locator (parent == "", e.g. loc_melee_front at (1, 1.9, 0)) -> identity origin, NOT bip01!
            armNode->AddChild(locNode);
        }
    }

    return armNode;
}

// The curve code doesn't differentiate between angles and other data, so an interpolation from 179 to -179
// will cause the bone to rotate all the way around through 0 degrees.  So here we make a second pass over the
// rotation tracks to convert the angles into a more interpolation-friendly format.
static void CorrectAnimTrackInterpolation(MyArray<FbxNode*>& boneNodes, FbxAnimLayer* animLayer) {
    for (FbxNode* bone : boneNodes) {
        FbxAnimCurveNode* rotCurveNode = bone->LclRotation.GetCurveNode(animLayer);
        if (rotCurveNode) {
            //#NOTE_SK: just because fucking FBX doesn't allow us to use quaternions for rotations
            //          we'll get angles "clicking" issues
            //          this is the only way I found to fight this issue
            FbxAnimCurveFilterUnroll unrollFilter;
            unrollFilter.SetForceAutoTangents(true);
            unrollFilter.Apply(*rotCurveNode);
        }
    }
}

static bool AddAnimTrackToScene(FbxScene* scene,
                                MetroModel* ownerModel,
                                const MetroSkeleton* skeleton,
                                const MetroMotion* motion,
                                const CharString& animName,
                                const double coordScale,
                                const MetroMotion* baseFaceMotion,
                                const AnimLayerExportConfig& layerCfg,
                                const MetroFaceFX* faceFX,
                                const EvaluatedPose* restPose,
                                MyArray<FbxNode*>& skelNodes,
                                FbxTime::EMode& outTimeMode,
                                const std::atomic<bool>* cancelFlag = nullptr) {
    const bool hasFaceFX = (layerCfg.enableFaceFX && faceFX != nullptr && faceFX->IsLoaded() &&
                            layerCfg.faceFxAnimIdx >= 0 && scast<size_t>(layerCfg.faceFxAnimIdx) < faceFX->GetNumAnims());
    if (!scene || !skeleton || (!motion && !hasFaceFX) || skelNodes.empty()) {
        return true;
    }
    if (cancelFlag && cancelFlag->load(std::memory_order_relaxed)) {
        return false;
    }

    const double bodyDur = motion ? scast<double>(motion->GetLoopCycleDurationInSeconds()) : 0.0;
    const double bodyRawDur = motion ? scast<double>(motion->GetMotionTimeInSeconds()) : 0.0;
    double fxStart = 0.0;
    double fxDur = 0.0;
    if (hasFaceFX) {
        const FaceFXAnimInfo& fxInfo = faceFX->GetAnimInfo(scast<size_t>(layerCfg.faceFxAnimIdx));
        fxStart = scast<double>(fxInfo.startTime);
        fxDur = (std::max)(1.0 / 30.0, scast<double>(fxInfo.endTime - fxInfo.startTime));
    }

    const double sampleFps = hasFaceFX
        ? ((layerCfg.sampleFps >= 59.0) ? 60.0 : 30.0)
        : scast<double>(MetroMotion::kFrameRate);
    const FbxTime::EMode timeMode = (sampleFps >= 59.0) ? FbxTime::eFrames60 : FbxTime::eFrames30;
    if (timeMode == FbxTime::eFrames60) {
        outTimeMode = FbxTime::eFrames60;
    }

    double animDuration = 0.0;
    size_t numFrames = 1;
    if (motion && !hasFaceFX) {
        animDuration = bodyRawDur;
        numFrames = (std::max)(motion->GetNumFrames(), scast<size_t>(1));
    } else if (motion && hasFaceFX) {
        animDuration = layerCfg.faceFxLoopBodyToSpeech
            ? (std::max)(bodyRawDur, fxDur)
            : ((bodyRawDur > 1e-5) ? bodyRawDur : fxDur);
        numFrames = (std::max)(scast<size_t>(std::ceil(animDuration * sampleFps)) + 1u, scast<size_t>(2));
    } else {
        animDuration = fxDur;
        numFrames = (std::max)(scast<size_t>(std::ceil(animDuration * sampleFps)) + 1u, scast<size_t>(2));
    }

    FbxAnimStack* animStack = FbxAnimStack::Create(scene, animName.c_str());
    FbxAnimLayer* animLayer = FbxAnimLayer::Create(scene, "Base_Layer");
    animStack->AddMember(animLayer);
    scene->SetCurrentAnimationStack(animStack);

    FbxTime startTime, stopTime;
    startTime.SetGlobalTimeMode(timeMode);
    stopTime.SetGlobalTimeMode(timeMode);
    startTime.SetSecondDouble(0.0);
    stopTime.SetSecondDouble(animDuration);

    FbxTimeSpan animTimeSpan;
    animTimeSpan.Set(startTime, stopTime);
    animStack->SetLocalTimeSpan(animTimeSpan);

    PoseEvalOptions evalOpts;
    evalOpts.partitionMode = layerCfg.partitionMode;
    evalOpts.explicitPartitionIdx = layerCfg.explicitPartitionIdx;
    evalOpts.rootMotionMode = layerCfg.rootMotionMode;
    evalOpts.lockRootMotion = (layerCfg.rootMotionMode == RootMotionMode::LockPosAndTilt ||
                               layerCfg.rootMotionMode == RootMotionMode::LockPosOnly);
    evalOpts.evalDrivenBones = layerCfg.evalDrivenBones;
    evalOpts.baseFaceMotion = layerCfg.applyBaseFacePose ? baseFaceMotion : nullptr;
    evalOpts.baseFaceTimeSec = 0.0f;

    if (motion && ownerModel && layerCfg.hudDeltaAutoBase && motion->IsDeltaMotion() &&
        layerCfg.partitionMode != AnimPartitionMode::AllRaw) {
        evalOpts.deltaBaseMotion = MetroPoseEvaluator::ResolveHudDeltaBaseMotion(ownerModel, motion);
        evalOpts.deltaBaseTimeSec = 0.0f;
    }

    if (layerCfg.applyFaceDelta && ownerModel) {
        const size_t fdIdx = ownerModel->GetFaceDeltaMotionIdx();
        if (fdIdx != kInvalidValue) {
            evalOpts.faceDeltaMotion = ownerModel->GetMotion(fdIdx);
        }
    }

    if (hasFaceFX) {
        evalOpts.faceFX = faceFX;
        evalOpts.faceFxAnimIdx = layerCfg.faceFxAnimIdx;
        evalOpts.faceFxWeight = Clamp(layerCfg.faceFxWeight, 0.0f, 1.0f);
        evalOpts.faceFxIncludeHeadBone = layerCfg.faceFxIncludeHeadBone;
    }

    const int headPartIdx = skeleton->FindPartition("head");
    const bool isStandaloneFaceFxTrack = (motion == nullptr && hasFaceFX);
    const bool isDeltaFaceMotionTrack = (motion != nullptr && !hasFaceFX &&
        layerCfg.partitionMode == AnimPartitionMode::DeltaRetargetFace &&
        headPartIdx >= 0 && MetroPoseEvaluator::ResolveAutoPartition(skeleton, motion) == headPartIdx);

    // Pass 1: sample every frame into compact flat buffer & union activeBone across ALL frames
    // (critical for FaceFX speech & face_idle_delta blinks which are often neutral at frame 0!).
    const size_t numBones = (std::min)(skelNodes.size(), skeleton->GetNumBones());
    MyArray<bool> activeBone(numBones, false);
    MyArray<vec3> sampledPos(numFrames * numBones);
    MyArray<quat> sampledRot(numFrames * numBones);
    MyArray<double> frameTimes(numFrames, 0.0);

    EvaluatedPose pose;
    for (size_t frame = 0; frame < numFrames; ++frame) {
        if ((frame & 15u) == 0u && cancelFlag && cancelFlag->load(std::memory_order_relaxed)) {
            return false;
        }
        const double tSec = (frame + 1 == numFrames && numFrames > 1 && hasFaceFX)
            ? animDuration
            : (scast<double>(frame) / sampleFps);
        frameTimes[frame] = tSec;

        float bodySampleT = 0.0f;
        if (motion) {
            if (motion->IsLoopedMotion() && bodyDur > 1e-5) {
                bodySampleT = (frame == 0) ? 0.0f : scast<float>(std::fmod(tSec, bodyDur));
            } else {
                bodySampleT = scast<float>((std::min)(tSec, bodyRawDur));
            }
        }

        evalOpts.faceDeltaTimeSec = scast<float>(tSec);
        if (hasFaceFX) {
            evalOpts.faceFxTimeSec = scast<float>(fxStart + (std::min)(tSec, fxDur));
        }

        MetroPoseEvaluator::EvaluatePose(skeleton, motion, bodySampleT, evalOpts, pose);
        if (motion && ownerModel && layerCfg.applyWeaponAuxOverlay) {
            MetroPoseEvaluator::ApplyWeaponAuxPartitionOverlay(ownerModel, motion, bodySampleT, evalOpts, pose);
        }

        const size_t rowBase = frame * numBones;
        for (size_t i = 0; i < numBones; ++i) {
            sampledPos[rowBase + i] = pose.localPos[i];
            sampledRot[rowBase + i] = pose.localRot[i];

            if (!activeBone[i]) {
                const bool onlyStaticBaseFace = pose.boneDrivenByBaseFace[i] &&
                    !pose.boneDrivenByMotion[i] && !pose.boneDrivenByProcedural[i] &&
                    !pose.boneDrivenByFaceDelta[i] && !pose.boneDrivenByFaceFX[i];
                if (onlyStaticBaseFace) {
                    // Static Chunk 34 base face belongs in skeleton Rest Pose, never as dead animation curves
                } else if (isStandaloneFaceFxTrack) {
                    if (pose.boneDrivenByFaceFX[i] || pose.boneDrivenByFaceDelta[i]) {
                        activeBone[i] = true;
                    }
                } else if (isDeltaFaceMotionTrack) {
                    if (pose.boneDrivenByMotion[i] || pose.boneDrivenByFaceDelta[i]) {
                        const vec3& refP = (restPose && i < restPose->numBones) ? restPose->localPos[i] : skeleton->GetBonePosition(i);
                        const quat& refQ = (restPose && i < restPose->numBones) ? restPose->localRot[i] : skeleton->GetBoneRotation(i);
                        const vec3 dp = pose.localPos[i] - refP;
                        const float qdot = std::fabs(pose.localRot[i].x * refQ.x + pose.localRot[i].y * refQ.y +
                                                     pose.localRot[i].z * refQ.z + pose.localRot[i].w * refQ.w);
                        if (Dot(dp, dp) > 1e-10f || (1.0f - qdot) > 1e-6f) {
                            activeBone[i] = true;
                        }
                    }
                } else if (pose.boneDrivenByMotion[i] || pose.boneDrivenByProcedural[i] ||
                           pose.boneDrivenByFaceDelta[i] || pose.boneDrivenByFaceFX[i]) {
                    activeBone[i] = true;
                } else {
                    const vec3& refP = (restPose && i < restPose->numBones) ? restPose->localPos[i] : skeleton->GetBonePosition(i);
                    const quat& refQ = (restPose && i < restPose->numBones) ? restPose->localRot[i] : skeleton->GetBoneRotation(i);
                    const vec3 dp = pose.localPos[i] - refP;
                    const float qdot = std::fabs(pose.localRot[i].x * refQ.x + pose.localRot[i].y * refQ.y +
                                                 pose.localRot[i].z * refQ.z + pose.localRot[i].w * refQ.w);
                    if (Dot(dp, dp) > 1e-10f || (1.0f - qdot) > 1e-6f) {
                        activeBone[i] = true;
                    }
                }
            }
        }
    }

    // Pass 2: create FBX curves only for genuinely active bones & write all sampled keys
    MyArray<FbxAnimCurve*> posCurves(numBones * 3, nullptr);
    MyArray<FbxAnimCurve*> rotCurves(numBones * 3, nullptr);

    for (size_t i = 0; i < numBones; ++i) {
        if (!activeBone[i]) continue;
        FbxNode* boneNode = skelNodes[i];
        boneNode->LclTranslation.GetCurveNode(animLayer, true);
        boneNode->LclRotation.GetCurveNode(animLayer, true);

        posCurves[i * 3 + 0] = boneNode->LclTranslation.GetCurve(animLayer, FBXSDK_CURVENODE_COMPONENT_X, true);
        posCurves[i * 3 + 1] = boneNode->LclTranslation.GetCurve(animLayer, FBXSDK_CURVENODE_COMPONENT_Y, true);
        posCurves[i * 3 + 2] = boneNode->LclTranslation.GetCurve(animLayer, FBXSDK_CURVENODE_COMPONENT_Z, true);

        rotCurves[i * 3 + 0] = boneNode->LclRotation.GetCurve(animLayer, FBXSDK_CURVENODE_COMPONENT_X, true);
        rotCurves[i * 3 + 1] = boneNode->LclRotation.GetCurve(animLayer, FBXSDK_CURVENODE_COMPONENT_Y, true);
        rotCurves[i * 3 + 2] = boneNode->LclRotation.GetCurve(animLayer, FBXSDK_CURVENODE_COMPONENT_Z, true);

        for (size_t k = 0; k < 3; ++k) {
            posCurves[i * 3 + k]->KeyModifyBegin();
            rotCurves[i * 3 + k]->KeyModifyBegin();
        }
    }

    FbxTime keyTime;
    keyTime.SetGlobalTimeMode(timeMode);

    for (size_t frame = 0; frame < numFrames; ++frame) {
        if ((frame & 15u) == 0u && cancelFlag && cancelFlag->load(std::memory_order_relaxed)) {
            for (size_t i = 0; i < numBones; ++i) {
                if (!activeBone[i]) continue;
                for (size_t k = 0; k < 3; ++k) {
                    posCurves[i * 3 + k]->KeyModifyEnd();
                    rotCurves[i * 3 + k]->KeyModifyEnd();
                }
            }
            return false;
        }
        keyTime.SetSecondDouble(frameTimes[frame]);
        const size_t rowBase = frame * numBones;
        for (size_t i = 0; i < numBones; ++i) {
            if (!activeBone[i]) continue;
            const FbxVector4 posFv = MetroVecToFbxVec(sampledPos[rowBase + i], coordScale);
            const FbxVector4 rotFv = MetroRotToFbxRot(sampledRot[rowBase + i]);

            for (int k = 0; k < 3; ++k) {
                const int pKeyIdx = posCurves[i * 3 + k]->KeyAdd(keyTime);
                posCurves[i * 3 + k]->KeySetValue(pKeyIdx, scast<float>(posFv[k]));
                posCurves[i * 3 + k]->KeySetInterpolation(pKeyIdx, FbxAnimCurveDef::eInterpolationLinear);

                const int rKeyIdx = rotCurves[i * 3 + k]->KeyAdd(keyTime);
                rotCurves[i * 3 + k]->KeySetValue(rKeyIdx, scast<float>(rotFv[k]));
                rotCurves[i * 3 + k]->KeySetInterpolation(rKeyIdx, FbxAnimCurveDef::eInterpolationLinear);
            }
        }
    }

    for (size_t i = 0; i < numBones; ++i) {
        if (!activeBone[i]) continue;
        for (size_t k = 0; k < 3; ++k) {
            posCurves[i * 3 + k]->KeyModifyEnd();
            rotCurves[i * 3 + k]->KeyModifyEnd();
        }
    }

    if (cancelFlag && cancelFlag->load(std::memory_order_relaxed)) {
        return false;
    }
    CorrectAnimTrackInterpolation(skelNodes, animLayer);
    return true;
}

static FbxFileTexture* CreateConfiguredFbxTexture(FbxManager* mgr,
                                                  const CharString& texObjName,
                                                  const fs::path& modelFolder,
                                                  const CharString& relFileName,
                                                  const bool relativePaths,
                                                  const FbxTexture::ETextureUse texUse,
                                                  const FbxTexture::EAlphaSource alphaSource) {
    FbxFileTexture* tex = FbxFileTexture::Create(mgr, texObjName.c_str());
    // FBX SDK requires SetFileName() to hold the target file path in modelFolder so FbxExporter
    // resolves RelativeFilename cleanly to bare "<name>.<ext>" instead of a broken CWD-relative "..\\.." path.
    const CharString absPath = modelFolder.empty()
        ? relFileName
        : (modelFolder / fs::u8path(relFileName)).u8string();
    tex->SetFileName(absPath.c_str());
    if (relativePaths) {
        tex->SetRelativeFileName(relFileName.c_str());
    }
    tex->SetTextureUse(texUse);
    tex->SetMappingType(FbxTexture::eUV);
    tex->SetMaterialUse(FbxFileTexture::eModelMaterial);
    tex->UVSwap = false;
    tex->SetTranslation(0.0, 0.0);
    tex->SetScale(1.0, 1.0);
    tex->SetRotation(0.0, 0.0);
    tex->SetAlphaSource(alphaSource);
    return tex;
}

struct FbxSaveProgressCtx {
    const std::atomic<bool>*                        cancelFlag = nullptr;
    bool*                                           outCancelled = nullptr;
    std::function<bool(float pct, const char* msg)> onProgress;
    bool                                            cancelledLocally = false;
};

static bool FbxExportProgressTrampoline(void* pArgs, float pPercentage, const char* pStatus) {
    FbxSaveProgressCtx* ctx = scast<FbxSaveProgressCtx*>(pArgs);
    if (!ctx) return true;
    if (ctx->cancelFlag && ctx->cancelFlag->load(std::memory_order_relaxed)) {
        ctx->cancelledLocally = true;
        if (ctx->outCancelled) *ctx->outCancelled = true;
        return false;
    }
    if (ctx->onProgress) {
        if (!ctx->onProgress(pPercentage, pStatus)) {
            ctx->cancelledLocally = true;
            if (ctx->outCancelled) *ctx->outCancelled = true;
            return false;
        }
    }
    return true;
}

static bool SaveFBXScene(FbxManager* mgr,
                         FbxScene* scene,
                         FbxIOSettings* ios,
                         const fs::path& path,
                         const bool saveMesh,
                         const bool saveAnim,
                         const ModelScaleMode scaleMode,
                         const FbxTime::EMode timeMode = FbxTime::eFrames30,
                         const std::atomic<bool>* cancelFlag = nullptr,
                         bool* outCancelled = nullptr,
                         const std::function<bool(float pct, const char* msg)>& onWriteProgress = nullptr) {
    if (cancelFlag && cancelFlag->load(std::memory_order_relaxed)) {
        if (outCancelled) *outCancelled = true;
        return false;
    }

    FbxGlobalSettings& settings = scene->GetGlobalSettings();
    settings.SetAxisSystem(FbxAxisSystem(FbxAxisSystem::eOpenGL));
    settings.SetOriginalUpAxis(FbxAxisSystem(FbxAxisSystem::eOpenGL));
    settings.SetTimeMode(timeMode);

    const FbxSystemUnit sysUnit = (scaleMode == ModelScaleMode::Meters)
        ? FbxSystemUnit::m
        : FbxSystemUnit::cm;
    settings.SetSystemUnit(sysUnit);
    settings.SetOriginalSystemUnit(sysUnit);

    FbxExporter* exp = FbxExporter::Create(mgr, "");
    const int format = mgr->GetIOPluginRegistry()->GetNativeWriterFormat();

    // FBX 7.4 (2014) — universal modern binary FBX supported by Blender 2.8-4.x, Unreal 4/5, Unity, Godot, Maya, 3ds Max
    exp->SetFileExportVersion(FBX_2014_00_COMPATIBLE);

    FbxSaveProgressCtx progCtx;
    progCtx.cancelFlag = cancelFlag;
    progCtx.outCancelled = outCancelled;
    progCtx.onProgress = onWriteProgress;
    if (cancelFlag || onWriteProgress) {
        exp->SetProgressCallback(&FbxExportProgressTrampoline, &progCtx);
    }

    ios->SetBoolProp(EXP_FBX_MATERIAL, saveMesh);
    ios->SetBoolProp(EXP_FBX_TEXTURE, saveMesh);
    ios->SetBoolProp(EXP_FBX_EMBEDDED, false);
    ios->SetBoolProp(EXP_FBX_SHAPE, saveMesh);
    ios->SetBoolProp(EXP_FBX_GOBO, saveMesh);
    // Always keep EXP_FBX_MODEL=true: in Autodesk FBX SDK, EXP_FBX_MODEL controls ALL FbxNodeAttribute
    // objects (including FbxSkeleton/LimbNode & FbxNull). Setting it to false on anim-only FBX strips
    // NodeAttribute:LimbNode, causing Blender 4.5+/5.x native C++ FBX importer (ufbx / wm.fbx_import)
    // to import the entire skeleton as Empties + per-bone Object slots instead of an Armature!
    ios->SetBoolProp(EXP_FBX_MODEL, true);
    ios->SetBoolProp(EXP_FBX_ANIMATION, saveAnim);
    ios->SetBoolProp(EXP_FBX_GLOBAL_SETTINGS, true);

    bool ok = false;
    CharString errMsg;
    if (exp->Initialize(path.u8string().c_str(), format, ios)) {
        ok = exp->Export(scene);
        if (!ok) {
            errMsg = exp->GetStatus().GetErrorString();
        }
    } else {
        errMsg = exp->GetStatus().GetErrorString();
    }

    exp->Destroy(true);

    if (progCtx.cancelledLocally || (cancelFlag && cancelFlag->load(std::memory_order_relaxed))) {
        if (outCancelled) *outCancelled = true;
        std::error_code rmEc;
        fs::remove(path, rmEc);
        return false;
    }
    if (!ok && !errMsg.empty()) {
        LogPrint(LogLevel::Error, "SaveFBXScene failed for " + path.u8string() + ": " + errMsg);
    }
    return ok;
}

static bool PopulateFbxSceneGeometryAndSkeleton(FbxManager* mgr,
                                                FbxScene* scene,
                                                const MetroModel* ownerModel,
                                                const MetroSkeleton* effectiveSkeleton,
                                                const bool exportMesh,
                                                const bool exportSkeletonOrAnim,
                                                const bool excludeCollision,
                                                const double coordScale,
                                                const fs::path& modelFolder,
                                                const ModelExportOptions& effOpts,
                                                const EvaluatedPose* activeRestPose,
                                                MyArray<FbxNode*>& outBoneNodes,
                                                const std::atomic<bool>* cancelFlag,
                                                bool* outCancelled,
                                                const std::function<bool(size_t done, const CharString& detail)>& reportStage = nullptr,
                                                const size_t meshWork = 10u) {
    auto isCancelled = [&]() -> bool {
        if (cancelFlag && cancelFlag->load(std::memory_order_relaxed)) {
            if (outCancelled) *outCancelled = true;
            return true;
        }
        return false;
    };

    struct FbxMatEntry {
        FbxSurfacePhong* material = nullptr;
        CharString       uniqueName;
    };
    MyDict<CharString, FbxMatEntry> fbxMaterials;
    MyDict<CharString, int> usedMatNames;

    const size_t numMeshes = ownerModel->GetNumMeshes();
    if (exportMesh) {
        for (size_t i = 0; i < numMeshes; ++i) {
            const MetroMesh* mesh = ownerModel->GetMesh(i);
            if (!mesh || mesh->vertices.empty() || mesh->faces.empty()) {
                continue;
            }
            if (excludeCollision && mesh->isCollision) {
                continue;
            }

            const CharString rawTexName = (!mesh->materials.empty()) ? mesh->materials[0] : CharString();
            const CharString shaderName = (mesh->materials.size() > 1) ? mesh->materials[1] : CharString();
            const ResolvedModelMaterial rm = mex::ResolveModelMaterial(rawTexName, shaderName, effOpts);

            auto it = fbxMaterials.find(rm.materialKey);
            if (it == fbxMaterials.end()) {
                const CharString matName = AllocateUniqueMaterialName(rm.materialName, usedMatNames);
                FbxSurfacePhong* material = FbxSurfacePhong::Create(mgr, matName.c_str());

                if (rm.isEyeAdd) {
                    material->Emissive = FbxDouble3(0.0, 0.0, 0.0);
                    material->EmissiveFactor = 0.0;
                    material->Reflection = FbxDouble3(0.0, 0.0, 0.0);
                    material->ReflectionFactor = 0.0;
                    material->Diffuse = FbxDouble3(1.0, 1.0, 1.0);
                    material->Specular = FbxDouble3(1.0, 1.0, 1.0);
                    material->SpecularFactor = 1.0;
                    material->Shininess = 98.0;
                    material->TransparencyFactor = 0.92;
                    material->TransparentColor = FbxDouble3(1.0, 1.0, 1.0);
                    if (!rm.corneaAlphaFile.empty()) {
                        FbxFileTexture* corneaTex = CreateConfiguredFbxTexture(
                            mgr, matName + "_cornea", modelFolder, rm.corneaAlphaFile,
                            effOpts.relativeTexturePaths, FbxTexture::eStandard, FbxTexture::eBlack
                        );
                        material->Diffuse.ConnectSrcObject(corneaTex);
                        material->TransparentColor.ConnectSrcObject(corneaTex);
                    }
                    fbxMaterials[rm.materialKey] = FbxMatEntry{ material, matName };
                    continue;
                }

                const bool isGlass = rm.isGlass;
                const bool isCutoutOrAlpha = rm.usesDiffuseAlpha;
                const bool isEmissive = (rm.alphaMode == 6 || rm.alphaMode == 2 || rm.isFxAdditive || rm.alphaMode == 16);

                material->Emissive = FbxDouble3(0.0, 0.0, 0.0);
                material->EmissiveFactor = 0.0;
                material->Reflection = FbxDouble3(0.0, 0.0, 0.0);
                material->ReflectionFactor = 0.0;
                material->Diffuse = FbxDouble3(1.0, 1.0, 1.0);
                material->Specular = FbxDouble3(1.0, 1.0, 1.0);

                if (isGlass) {
                    material->SpecularFactor = 0.9;
                    material->Shininess = 90.0;
                    material->TransparencyFactor = 1.0 - std::clamp(scast<double>(rm.opacity), 0.05, 0.95);
                    material->TransparentColor = FbxDouble3(1.0, 1.0, 1.0);
                } else {
                    material->SpecularFactor = rm.specularFile.empty() ? 0.25 : 0.5;
                    material->Shininess = 25.0;
                    material->TransparencyFactor = 0.0;
                }

                if (!rm.diffuseFile.empty()) {
                    const FbxTexture::EAlphaSource diffAlpha = isCutoutOrAlpha
                        ? FbxTexture::eBlack
                        : FbxTexture::eNone;
                    FbxFileTexture* diffuseTex = CreateConfiguredFbxTexture(
                        mgr, matName + "_diffuse", modelFolder, rm.diffuseFile,
                        effOpts.relativeTexturePaths, FbxTexture::eStandard, diffAlpha
                    );
                    material->Diffuse.ConnectSrcObject(diffuseTex);

                    if (isCutoutOrAlpha) {
                        FbxFileTexture* alphaTex = CreateConfiguredFbxTexture(
                            mgr, matName + "_alpha", modelFolder, rm.diffuseFile,
                            effOpts.relativeTexturePaths, FbxTexture::eStandard, FbxTexture::eBlack
                        );
                        material->TransparentColor.ConnectSrcObject(alphaTex);
                    }

                    if (isEmissive) {
                        FbxFileTexture* emissiveTex = CreateConfiguredFbxTexture(
                            mgr, matName + "_emissive", modelFolder, rm.diffuseFile,
                            effOpts.relativeTexturePaths, FbxTexture::eStandard, FbxTexture::eNone
                        );
                        material->Emissive.ConnectSrcObject(emissiveTex);
                        if (rm.alphaMode == 11 || rm.alphaMode == 17) {
                            material->EmissiveFactor = 2.0;
                        } else if (rm.isFxAdditive) {
                            material->EmissiveFactor = 1.5;
                        } else if (rm.alphaMode == 6 || rm.alphaMode == 2) {
                            material->EmissiveFactor = 1.0;
                        } else {
                            material->EmissiveFactor = 0.6;
                        }
                    }
                }

                if (rm.isTangentNormal && !rm.normalFile.empty()) {
                    FbxFileTexture* normalTex = CreateConfiguredFbxTexture(
                        mgr, matName + "_normal", modelFolder, rm.normalFile,
                        effOpts.relativeTexturePaths, FbxTexture::eBumpNormalMap, FbxTexture::eNone
                    );
                    material->NormalMap.ConnectSrcObject(normalTex);
                    material->BumpFactor = 1.0;
                } else if (!rm.rawBumpFile.empty()) {
                    FbxFileTexture* bumpTex = CreateConfiguredFbxTexture(
                        mgr, matName + "_bump", modelFolder, rm.rawBumpFile,
                        effOpts.relativeTexturePaths, FbxTexture::eBumpNormalMap, FbxTexture::eNone
                    );
                    material->Bump.ConnectSrcObject(bumpTex);
                    material->BumpFactor = 1.0;
                }

                if (!rm.specularFile.empty()) {
                    FbxFileTexture* specTex = CreateConfiguredFbxTexture(
                        mgr, matName + "_specular", modelFolder, rm.specularFile,
                        effOpts.relativeTexturePaths, FbxTexture::eStandard, FbxTexture::eNone
                    );
                    material->SpecularFactor.ConnectSrcObject(specTex);
                }

                if (!rm.heightFile.empty()) {
                    FbxFileTexture* heightTex = CreateConfiguredFbxTexture(
                        mgr, matName + "_height", modelFolder, rm.heightFile,
                        effOpts.relativeTexturePaths, FbxTexture::eStandard, FbxTexture::eNone
                    );
                    material->DisplacementColor.ConnectSrcObject(heightTex);
                    material->DisplacementFactor = 1.0;
                }

                if (!rm.roughnessFile.empty()) {
                    FbxFileTexture* roughTex = CreateConfiguredFbxTexture(
                        mgr, matName + "_roughness", modelFolder, rm.roughnessFile,
                        effOpts.relativeTexturePaths, FbxTexture::eStandard, FbxTexture::eNone
                    );
                    material->Shininess.ConnectSrcObject(roughTex);
                }

                fbxMaterials[rm.materialKey] = FbxMatEntry{ material, matName };
            }
        }
    }

    MyArray<FbxNode*> meshNodes;
    MyArray<FbxMesh*> fbxMeshes;
    MyArray<const MetroMesh*> exportedMeshes;
    if (exportMesh) {
        if (reportStage && !reportStage(0, "Геометрия (" + std::to_string(numMeshes) + " меш.)")) {
            return false;
        }
        for (size_t i = 0; i < numMeshes; ++i) {
            if (isCancelled()) return false;
            const MetroMesh* mesh = ownerModel->GetMesh(i);
            if (!mesh || mesh->vertices.empty() || mesh->faces.empty()) {
                continue;
            }
            if (excludeCollision && mesh->isCollision) {
                continue;
            }

            const CharString rawTexName = (!mesh->materials.empty()) ? mesh->materials[0] : CharString();
            const CharString shaderName = (mesh->materials.size() > 1) ? mesh->materials[1] : CharString();
            const ResolvedModelMaterial rm = mex::ResolveModelMaterial(rawTexName, shaderName, effOpts);
            auto matIt = fbxMaterials.find(rm.materialKey);
            const CharString meshSuffix = (matIt != fbxMaterials.end())
                ? mex::SanitizeExportIdentifier(matIt->second.uniqueName, "part")
                : CharString("part");
            const CharString meshName = CharString("mesh_") + std::to_string(i) + "_" + meshSuffix;

            FbxMesh* fbxMesh = FbxMesh::Create(scene, meshName.c_str());
            fbxMesh->InitControlPoints(scast<int>(mesh->vertices.size()));
            FbxVector4* ptrCtrlPoints = fbxMesh->GetControlPoints();

            FbxGeometryElementNormal* normalElement = fbxMesh->CreateElementNormal();
            normalElement->SetMappingMode(FbxGeometryElement::eByControlPoint);
            normalElement->SetReferenceMode(FbxGeometryElement::eDirect);

            FbxGeometryElementUV* uvElement = fbxMesh->CreateElementUV("uv0");
            uvElement->SetMappingMode(FbxGeometryElement::eByControlPoint);
            uvElement->SetReferenceMode(FbxGeometryElement::eDirect);

            FbxGeometryElementVertexColor* vaoElement = nullptr;
            if (effOpts.exportUv1AndVao) {
                vaoElement = fbxMesh->CreateElementVertexColor();
                vaoElement->SetName("VAO");
                vaoElement->SetMappingMode(FbxGeometryElement::eByControlPoint);
                vaoElement->SetReferenceMode(FbxGeometryElement::eDirect);
            }

            FbxGeometryElementMaterial* materialElement = fbxMesh->CreateElementMaterial();
            materialElement->SetMappingMode(FbxGeometryElement::eAllSame);
            materialElement->SetReferenceMode(FbxGeometryElement::eIndexToDirect);
            materialElement->GetIndexArray().Add(0);

            bool hasNonZeroUv1 = false;
            if (effOpts.exportUv1AndVao && mesh->hasUv1) {
                for (const MetroVertex& v : mesh->vertices) {
                    if (std::fabs(v.uv1.x) > 1e-5f || std::fabs(v.uv1.y) > 1e-5f) {
                        hasNonZeroUv1 = true;
                        break;
                    }
                }
            }

            FbxGeometryElementUV* uv1Element = nullptr;
            if (effOpts.exportUv1AndVao && mesh->hasUv1 && hasNonZeroUv1) {
                uv1Element = fbxMesh->CreateElementUV("uv1");
                uv1Element->SetMappingMode(FbxGeometryElement::eByControlPoint);
                uv1Element->SetReferenceMode(FbxGeometryElement::eDirect);
            }

            const bool rebindFaceVerts = (activeRestPose != nullptr && mesh->skinned);
            for (const MetroVertex& v : mesh->vertices) {
                vec3 pos = v.pos;
                vec3 nrm(v.normal.x, v.normal.y, v.normal.z);
                if (rebindFaceVerts) {
                    size_t slotBones[4];
                    float slotWeights[4];
                    const size_t cnt = ExtractNormalizedVertexWeights(v, activeRestPose->numBones, slotBones, slotWeights);
                    if (cnt > 0) {
                        vec3 sp(0.0f);
                        vec3 sn(0.0f);
                        for (size_t k = 0; k < cnt; ++k) {
                            const mat4& sm = activeRestPose->skinMatrices[slotBones[k]];
                            sp += vec3(sm * vec4(v.pos, 1.0f)) * slotWeights[k];
                            sn += (mat3(sm) * nrm) * slotWeights[k];
                        }
                        pos = sp;
                        nrm = sn;
                    }
                }
                *ptrCtrlPoints = MetroVecToFbxVec(pos, coordScale);
                const vec3 n = SafeNormalizeVec3(nrm);
                normalElement->GetDirectArray().Add(FbxVector4(n.x, n.y, n.z));
                uvElement->GetDirectArray().Add(FbxVector2(v.uv0.x, 1.0f - v.uv0.y));
                if (uv1Element) {
                    uv1Element->GetDirectArray().Add(FbxVector2(v.uv1.x, 1.0f - v.uv1.y));
                }
                if (vaoElement) {
                    const double vao = std::clamp(scast<double>(v.normal.w), 0.0, 1.0);
                    const double vxa = mesh->hasUv1 ? 1.0 : std::clamp(scast<double>(v.uv1.x), 0.0, 1.0);
                    vaoElement->GetDirectArray().Add(FbxColor(vao, vao, vao, vxa));
                }
                ++ptrCtrlPoints;
            }

            for (const MetroFace& face : mesh->faces) {
                fbxMesh->BeginPolygon();
                fbxMesh->AddPolygon(scast<int>(face.c));
                fbxMesh->AddPolygon(scast<int>(face.b));
                fbxMesh->AddPolygon(scast<int>(face.a));
                fbxMesh->EndPolygon();
            }

            FbxNode* meshNode = FbxNode::Create(scene, meshName.c_str());
            meshNode->SetNodeAttribute(fbxMesh);
            scene->GetRootNode()->AddChild(meshNode);

            if (matIt != fbxMaterials.end() && matIt->second.material) {
                meshNode->SetShadingMode(FbxNode::eTextureShading);
                meshNode->AddMaterial(matIt->second.material);
            }

            fbxMeshes.push_back(fbxMesh);
            meshNodes.push_back(meshNode);
            exportedMeshes.push_back(mesh);
        }
    }

    if (effectiveSkeleton && exportSkeletonOrAnim) {
        if (reportStage && !reportStage(meshWork, "Скелет (" + std::to_string(effectiveSkeleton->GetNumBones()) + " кост.)")) {
            return false;
        }
        // Only emit static aux_*/loc_* Null empties on mesh/character exports (anim-only clips have no
        // curves on them and would otherwise spam 60+ duplicate .001 Empties on every Blender anim import).
        const bool includeLocators = exportMesh && effOpts.exportLocatorsAndAux;
        FbxNode* armatureNode = CreateFBXSkeleton(
            scene, effectiveSkeleton, coordScale, includeLocators, activeRestPose, outBoneNodes
        );
        if (armatureNode) {
            scene->GetRootNode()->AddChild(armatureNode);
        }

        FbxPose* bindPose = FbxPose::Create(scene, "BindPose");
        bindPose->SetIsBindPose(true);

        for (FbxNode* node : outBoneNodes) {
            bindPose->Add(node, node->EvaluateGlobalTransform());
        }

        for (size_t i = 0; i < fbxMeshes.size(); ++i) {
            if (isCancelled()) return false;
            FbxMesh* fbxMesh = fbxMeshes[i];
            FbxNode* meshNode = meshNodes[i];
            const MetroMesh* mesh = exportedMeshes[i];
            if (!mesh->skinned) continue;

            FbxAMatrix meshXMatrix = meshNode->EvaluateGlobalTransform();
            MyArray<ClusterInfo> clusters;
            if (!CollectClusters(mesh, effectiveSkeleton, clusters)) continue;

            FbxSkin* skin = FbxSkin::Create(scene, "");
            size_t addedClusters = 0;
            for (size_t b = 0; b < clusters.size(); ++b) {
                const ClusterInfo& cluster = clusters[b];
                if (!cluster.vertexIdxs.empty() && b < outBoneNodes.size()) {
                    FbxCluster* fbxCluster = FbxCluster::Create(scene, "");
                    FbxNode* linkNode = outBoneNodes[b];
                    fbxCluster->SetLink(linkNode);
                    fbxCluster->SetLinkMode(FbxCluster::eTotalOne);
                    for (size_t j = 0; j < cluster.vertexIdxs.size(); ++j) {
                        fbxCluster->AddControlPointIndex(cluster.vertexIdxs[j], cluster.weights[j]);
                    }
                    fbxCluster->SetTransformMatrix(meshXMatrix);
                    fbxCluster->SetTransformLinkMatrix(linkNode->EvaluateGlobalTransform());
                    skin->AddCluster(fbxCluster);
                    ++addedClusters;
                }
            }

            if (addedClusters > 0) {
                fbxMesh->AddDeformer(skin);
                bindPose->Add(meshNode, meshXMatrix);
            } else {
                skin->Destroy();
            }
        }

        scene->AddPose(bindPose);
    }

    return !isCancelled();
}

static void ClearAllFbxSceneAnimations(FbxScene* scene, MyArray<FbxNode*>& boneNodes) {
    if (!scene) return;
    // Detach current animation stack & clear evaluator cache BEFORE destroying any anim objects
    scene->SetCurrentAnimationStack(nullptr);
    if (FbxAnimEvaluator* eval = scene->GetAnimationEvaluator()) {
        eval->Reset();
    }

    // 1. Destroy every FbxAnimStack -> FbxAnimLayer -> FbxAnimCurveNode -> FbxAnimCurve
    //    NOTE: In Autodesk FBX SDK, FbxAnimCurveNode::Destroy(true) disconnects but does NOT
    //    destroy child FbxAnimCurve objects! Leaving them alive leaks hundreds of curves per clip
    //    into the serialized FBX (causing 60,000+ orphaned curves / 70 MB files across large batches).
    while (scene->GetSrcObjectCount<FbxAnimStack>() > 0) {
        FbxAnimStack* stack = scene->GetSrcObject<FbxAnimStack>(0);
        if (!stack) break;
        while (stack->GetMemberCount<FbxAnimLayer>() > 0) {
            FbxAnimLayer* layer = stack->GetMember<FbxAnimLayer>(0);
            if (!layer) break;
            while (layer->GetMemberCount<FbxAnimCurveNode>() > 0) {
                FbxAnimCurveNode* cn = layer->GetMember<FbxAnimCurveNode>(0);
                if (!cn) break;
                const unsigned int chCount = cn->GetChannelsCount();
                for (unsigned int ch = 0; ch < chCount; ++ch) {
                    const int cCount = cn->GetCurveCount(ch);
                    for (int ci = cCount - 1; ci >= 0; --ci) {
                        if (FbxAnimCurve* curve = cn->GetCurve(ch, ci)) {
                            scene->DisconnectSrcObject(curve);
                            curve->Destroy(true);
                        }
                    }
                }
                layer->RemoveMember(cn);
                scene->DisconnectSrcObject(cn);
                cn->Destroy(true);
            }
            stack->RemoveMember(layer);
            scene->DisconnectSrcObject(layer);
            layer->Destroy(true);
        }
        scene->DisconnectSrcObject(stack);
        stack->Destroy(true);
    }

    // 2. Defensive sweep: destroy ANY residual FbxAnimCurve / FbxAnimCurveNode / FbxAnimLayer
    //    still owned by the scene so total scene object count stays strictly O(1) across 4000+ clips.
    while (scene->GetSrcObjectCount<FbxAnimCurve>() > 0) {
        FbxAnimCurve* c = scene->GetSrcObject<FbxAnimCurve>(0);
        if (!c) break;
        scene->DisconnectSrcObject(c);
        c->Destroy(true);
    }
    while (scene->GetSrcObjectCount<FbxAnimCurveNode>() > 0) {
        FbxAnimCurveNode* cn = scene->GetSrcObject<FbxAnimCurveNode>(0);
        if (!cn) break;
        scene->DisconnectSrcObject(cn);
        cn->Destroy(true);
    }
    while (scene->GetSrcObjectCount<FbxAnimLayer>() > 0) {
        FbxAnimLayer* layer = scene->GetSrcObject<FbxAnimLayer>(0);
        if (!layer) break;
        scene->DisconnectSrcObject(layer);
        layer->Destroy(true);
    }

    // 3. Ensure no residual curve nodes remain connected to bone properties
    for (FbxNode* bone : boneNodes) {
        if (!bone) continue;
        while (bone->LclTranslation.GetSrcObjectCount<FbxAnimCurveNode>() > 0) {
            FbxAnimCurveNode* cn = bone->LclTranslation.GetSrcObject<FbxAnimCurveNode>(0);
            if (!cn) break;
            bone->LclTranslation.DisconnectSrcObject(cn);
            cn->Destroy(true);
        }
        while (bone->LclRotation.GetSrcObjectCount<FbxAnimCurveNode>() > 0) {
            FbxAnimCurveNode* cn = bone->LclRotation.GetSrcObject<FbxAnimCurveNode>(0);
            if (!cn) break;
            bone->LclRotation.DisconnectSrcObject(cn);
            cn->Destroy(true);
        }
    }

    if (FbxAnimEvaluator* eval = scene->GetAnimationEvaluator()) {
        eval->Reset();
    }
}

bool MetroModel::SaveAsFBX(const fs::path& filePath, const size_t options, const size_t motionIdx) {
    ModelExportOptions opts;
    opts.excludeCollision = TestBit(options, MetroModel::FBX_Export_ExcludeCollision);
    return this->SaveAsFBX(filePath, options, opts, motionIdx);
}

bool MetroModel::SaveAsFBX(const fs::path& filePath,
                           const size_t options,
                           const ModelExportOptions& exportOpts,
                           const size_t motionIdx) {
    auto isCancelled = [&]() -> bool {
        if (exportOpts.cancelFlag && exportOpts.cancelFlag->load(std::memory_order_relaxed)) {
            if (exportOpts.outCancelled) *exportOpts.outCancelled = true;
            return true;
        }
        return false;
    };
    if (isCancelled()) {
        return false;
    }

    FbxManager* mgr = FbxManager::Create();
    if (!mgr) {
        return false;
    }

    const CharString outFileName = filePath.filename().u8string();
    const bool exportMesh = TestBit(options, MetroModel::FBX_Export_Mesh);
    const bool exportSkeleton = TestBit(options, MetroModel::FBX_Export_Skeleton);
    const bool exportAnimation = TestBit(options, MetroModel::FBX_Export_Animation);
    const bool excludeCollision = TestBit(options, MetroModel::FBX_Export_ExcludeCollision) || exportOpts.excludeCollision;

    const MetroSkeleton* effectiveSkeleton = exportOpts.overrideSkeleton ? exportOpts.overrideSkeleton : mSkeleton;
    const double coordScale = mex::GetModelFbxCoordScale(exportOpts.scaleMode);
    const fs::path modelFolder = filePath.parent_path();

    // Estimate inner work units so sub-file progress stays monotonic even with thousands of animations
    size_t plannedClipCount = 0;
    if (exportAnimation && effectiveSkeleton) {
        if (exportOpts.animLayers && exportOpts.animLayers->enableFaceFX && exportOpts.explicitFaceFxIndices && !exportOpts.explicitFaceFxIndices->empty()) {
            plannedClipCount = exportOpts.explicitFaceFxIndices->size();
        } else if (exportOpts.animLayers && exportOpts.animLayers->enableFaceFX && exportOpts.animLayers->faceFxStandalone) {
            plannedClipCount = 1;
        } else if (motionIdx != kInvalidValue) {
            plannedClipCount = 1;
        } else if (exportOpts.explicitMotionIndices != nullptr) {
            plannedClipCount = exportOpts.explicitMotionIndices->size();
        } else {
            plannedClipCount = this->GetNumMotions();
        }
    }
    const size_t meshWork  = exportMesh ? 10u : 0u;
    const size_t skelWork  = (effectiveSkeleton && (exportSkeleton || exportAnimation)) ? 5u : 0u;
    const size_t animWork  = plannedClipCount * 10u;
    const size_t writeWork = (plannedClipCount > 50u) ? (std::max)(scast<size_t>(100u), plannedClipCount * 2u) : 25u;
    const size_t innerTotal = (std::max)(scast<size_t>(1u), meshWork + skelWork + animWork + writeWork);

    auto reportInner = [&](size_t done, const CharString& detail, const CharString& logTag = CharString(), const CharString& logMsg = CharString()) -> bool {
        if (isCancelled()) return false;
        if (exportOpts.progressCb) {
            if (!exportOpts.progressCb((std::min)(done, innerTotal), innerTotal, detail, logTag, logMsg)) {
                if (exportOpts.outCancelled) *exportOpts.outCancelled = true;
                return false;
            }
        }
        return !isCancelled();
    };

    MyArray<CharString> localSharedKeys;
    ModelExportOptions effOpts = exportOpts;
    if (!effOpts.sharedOpaqueAlphaTexKeys) {
        mex::CollectSharedOpaqueAlphaTextureKeys(this, excludeCollision, false, localSharedKeys);
        effOpts.sharedOpaqueAlphaTexKeys = &localSharedKeys;
    }

    // Optional Chunk 34 Base Face Rest Pose re-binding (fixes generic human.skeleton.bin template face on NPCs like Khan).
    // For anim-only FBX, respect animLayers->applyBaseFacePose when provided so shared skeleton libraries stay on pure neutral bind pose.
    const bool wantBaseFaceRest = exportMesh
        ? exportOpts.applyBaseFacePose
        : (exportOpts.animLayers ? exportOpts.animLayers->applyBaseFacePose : exportOpts.applyBaseFacePose);
    const MetroMotion* baseFaceMot = nullptr;
    EvaluatedPose restFacePose;
    const EvaluatedPose* activeRestPose = nullptr;
    if (wantBaseFaceRest && effectiveSkeleton) {
        baseFaceMot = exportOpts.overrideBaseFaceMotion;
        if (!baseFaceMot) {
            const size_t defFaceIdx = this->GetDefaultFaceIdleMotionIdx();
            if (defFaceIdx != kInvalidValue) {
                baseFaceMot = this->GetMotion(defFaceIdx);
            }
        }
        if (baseFaceMot) {
            PoseEvalOptions faceOpts;
            faceOpts.partitionMode = AnimPartitionMode::AutoEngine;
            faceOpts.evalDrivenBones = false; // Modify ONLY head-partition facial bones; keep all body/twist bones at exact bind pose
            faceOpts.baseFaceMotion = baseFaceMot;
            MetroPoseEvaluator::EvaluatePose(effectiveSkeleton, nullptr, 0.0f, faceOpts, restFacePose);
            if (restFacePose.numBones > 0) {
                activeRestPose = &restFacePose;
            }
        }
    }

    FbxIOSettings* ios = FbxIOSettings::Create(mgr, IOSROOT);
    mgr->SetIOSettings(ios);

    FbxScene* scene = FbxScene::Create(mgr, "Metro model");
    FbxDocumentInfo* info = scene->GetSceneInfo();
    if (info) {
        info->Original_ApplicationVendor = FbxString("MetroEX");
        info->Original_ApplicationName = FbxString("MetroEX");
        info->mTitle = FbxString("Metro 4A Engine model");
        info->mComment = FbxString("Exported using MetroEX (FBX 7.4)");
    }

    struct FbxMatEntry {
        FbxSurfacePhong* material = nullptr;
        CharString       uniqueName;
    };
    MyDict<CharString, FbxMatEntry> fbxMaterials;
    MyDict<CharString, int> usedMatNames;

    if (exportMesh) {
        for (size_t i = 0; i < mMeshes.size(); ++i) {
            const MetroMesh* mesh = mMeshes[i];

            if (!mesh || mesh->vertices.empty() || mesh->faces.empty()) {
                continue;
            }
            if (excludeCollision && mesh->isCollision) {
                continue;
            }

            const CharString rawTexName = (!mesh->materials.empty()) ? mesh->materials[0] : CharString();
            const CharString shaderName = (mesh->materials.size() > 1) ? mesh->materials[1] : CharString();
            const ResolvedModelMaterial rm = mex::ResolveModelMaterial(rawTexName, shaderName, effOpts);

            auto it = fbxMaterials.find(rm.materialKey);
            if (it == fbxMaterials.end()) {
                const CharString matName = AllocateUniqueMaterialName(rm.materialName, usedMatNames);
                FbxSurfacePhong* material = FbxSurfacePhong::Create(mgr, matName.c_str());

                if (rm.isEyeAdd) {
                    // geometry\eye_add is a thin wet corneal specular shell sitting 1mm in front of the real eyeball.
                    // Link tiny 4x4 RGBA cornea alpha texture (RGBA=255,255,255,20 -> Alpha=0.08) when exporting textures
                    // so BOTH Blender 5.x C++ wm.fbx_import (which ignores scalar TransparencyFactor on FBX SDK files)
                    // AND Python import_scene.fbx / Unreal / Maya render crystal-clear eyes with crisp wet specular highlights!
                    material->Emissive = FbxDouble3(0.0, 0.0, 0.0);
                    material->EmissiveFactor = 0.0;
                    material->Reflection = FbxDouble3(0.0, 0.0, 0.0);
                    material->ReflectionFactor = 0.0;
                    material->Diffuse = FbxDouble3(1.0, 1.0, 1.0);
                    material->Specular = FbxDouble3(1.0, 1.0, 1.0);
                    material->SpecularFactor = 1.0;
                    material->Shininess = 98.0; // crisp wet cornea highlight (~0.01 roughness in Blender)
                    material->TransparencyFactor = 0.92;
                    material->TransparentColor = FbxDouble3(1.0, 1.0, 1.0);
                    if (!rm.corneaAlphaFile.empty()) {
                        FbxFileTexture* corneaTex = CreateConfiguredFbxTexture(
                            mgr, matName + "_cornea", modelFolder, rm.corneaAlphaFile,
                            effOpts.relativeTexturePaths, FbxTexture::eStandard, FbxTexture::eBlack
                        );
                        material->Diffuse.ConnectSrcObject(corneaTex);
                        material->TransparentColor.ConnectSrcObject(corneaTex);
                    }
                    fbxMaterials[rm.materialKey] = FbxMatEntry{ material, matName };
                    continue;
                }

                const bool isGlass = rm.isGlass;
                const bool isCutoutOrAlpha = rm.usesDiffuseAlpha;
                const bool isEmissive = (rm.alphaMode == 6 || rm.alphaMode == 2 || rm.isFxAdditive || rm.alphaMode == 16);

                material->Emissive = FbxDouble3(0.0, 0.0, 0.0);
                material->EmissiveFactor = 0.0;
                material->Reflection = FbxDouble3(0.0, 0.0, 0.0);
                material->ReflectionFactor = 0.0; // prevents Blender Python import_scene.fbx from setting Principled BSDF Metallic=1.0!
                material->Diffuse = FbxDouble3(1.0, 1.0, 1.0);
                material->Specular = FbxDouble3(1.0, 1.0, 1.0);

                if (isGlass) {
                    material->SpecularFactor = 0.9;
                    material->Shininess = 90.0; // ~0.05 roughness in Blender
                    material->TransparencyFactor = 1.0 - std::clamp(scast<double>(rm.opacity), 0.05, 0.95);
                    material->TransparentColor = FbxDouble3(1.0, 1.0, 1.0);
                } else {
                    material->SpecularFactor = rm.specularFile.empty() ? 0.25 : 0.5;
                    material->Shininess = 25.0; // 0.50 roughness in Blender (1 - sqrt(25)/10)
                    material->TransparencyFactor = 0.0;
                }

                if (!rm.diffuseFile.empty()) {
                    const FbxTexture::EAlphaSource diffAlpha = isCutoutOrAlpha
                        ? FbxTexture::eBlack
                        : FbxTexture::eNone;
                    FbxFileTexture* diffuseTex = CreateConfiguredFbxTexture(
                        mgr, matName + "_diffuse", modelFolder, rm.diffuseFile,
                        effOpts.relativeTexturePaths, FbxTexture::eStandard, diffAlpha
                    );
                    material->Diffuse.ConnectSrcObject(diffuseTex);

                    if (isCutoutOrAlpha) {
                        FbxFileTexture* alphaTex = CreateConfiguredFbxTexture(
                            mgr, matName + "_alpha", modelFolder, rm.diffuseFile,
                            effOpts.relativeTexturePaths, FbxTexture::eStandard, FbxTexture::eBlack
                        );
                        material->TransparentColor.ConnectSrcObject(alphaTex);
                    }

                    if (isEmissive) {
                        FbxFileTexture* emissiveTex = CreateConfiguredFbxTexture(
                            mgr, matName + "_emissive", modelFolder, rm.diffuseFile,
                            effOpts.relativeTexturePaths, FbxTexture::eStandard, FbxTexture::eNone
                        );
                        material->Emissive.ConnectSrcObject(emissiveTex);
                        if (rm.alphaMode == 11 || rm.alphaMode == 17) {
                            material->EmissiveFactor = 2.0;
                        } else if (rm.isFxAdditive) {
                            material->EmissiveFactor = 1.5;
                        } else if (rm.alphaMode == 6 || rm.alphaMode == 2) {
                            material->EmissiveFactor = 1.0;
                        } else {
                            material->EmissiveFactor = 0.6;
                        }
                    }
                }

                if (rm.isTangentNormal && !rm.normalFile.empty()) {
                    FbxFileTexture* normalTex = CreateConfiguredFbxTexture(
                        mgr, matName + "_normal", modelFolder, rm.normalFile,
                        exportOpts.relativeTexturePaths, FbxTexture::eBumpNormalMap, FbxTexture::eNone
                    );
                    material->NormalMap.ConnectSrcObject(normalTex);
                    material->BumpFactor = 1.0;
                } else if (!rm.rawBumpFile.empty()) {
                    FbxFileTexture* bumpTex = CreateConfiguredFbxTexture(
                        mgr, matName + "_bump", modelFolder, rm.rawBumpFile,
                        exportOpts.relativeTexturePaths, FbxTexture::eBumpNormalMap, FbxTexture::eNone
                    );
                    material->Bump.ConnectSrcObject(bumpTex);
                    material->BumpFactor = 1.0;
                }

                if (!rm.specularFile.empty()) {
                    FbxFileTexture* specTex = CreateConfiguredFbxTexture(
                        mgr, matName + "_specular", modelFolder, rm.specularFile,
                        exportOpts.relativeTexturePaths, FbxTexture::eStandard, FbxTexture::eNone
                    );
                    material->SpecularFactor.ConnectSrcObject(specTex);
                }

                if (!rm.heightFile.empty()) {
                    FbxFileTexture* heightTex = CreateConfiguredFbxTexture(
                        mgr, matName + "_height", modelFolder, rm.heightFile,
                        exportOpts.relativeTexturePaths, FbxTexture::eStandard, FbxTexture::eNone
                    );
                    material->DisplacementColor.ConnectSrcObject(heightTex);
                    material->DisplacementFactor = 1.0;
                }

                if (!rm.roughnessFile.empty()) {
                    // Verified in Blender 3.x-5.3 io_scene_fbx/import_fbx.py + node_shader_utils.py:
                    // Shininess (serialized as ShininessExponent) wires directly to Principled BSDF.Roughness (Non-Color, un-inverted).
                    FbxFileTexture* roughTex = CreateConfiguredFbxTexture(
                        mgr, matName + "_roughness", modelFolder, rm.roughnessFile,
                        exportOpts.relativeTexturePaths, FbxTexture::eStandard, FbxTexture::eNone
                    );
                    material->Shininess.ConnectSrcObject(roughTex);
                }

                fbxMaterials[rm.materialKey] = FbxMatEntry{ material, matName };
            }
        }
    }

    MyArray<FbxNode*> meshNodes;
    MyArray<FbxMesh*> fbxMeshes;
    MyArray<const MetroMesh*> exportedMeshes;
    if (exportMesh) {
        if (!reportInner(0, outFileName + " · Геометрия (" + std::to_string(mMeshes.size()) + " меш.)")) {
            mgr->Destroy();
            return false;
        }
        for (size_t i = 0; i < mMeshes.size(); ++i) {
            if (isCancelled()) {
                mgr->Destroy();
                return false;
            }
            const MetroMesh* mesh = this->GetMesh(i);

            if (!mesh || mesh->vertices.empty() || mesh->faces.empty()) {
                continue;
            }
            if (excludeCollision && mesh->isCollision) {
                continue;
            }

            const CharString rawTexName = (!mesh->materials.empty()) ? mesh->materials[0] : CharString();
            const CharString shaderName = (mesh->materials.size() > 1) ? mesh->materials[1] : CharString();
            const ResolvedModelMaterial rm = mex::ResolveModelMaterial(rawTexName, shaderName, effOpts);
            auto matIt = fbxMaterials.find(rm.materialKey);
            const CharString meshSuffix = (matIt != fbxMaterials.end())
                ? mex::SanitizeExportIdentifier(matIt->second.uniqueName, "part")
                : CharString("part");
            const CharString meshName = CharString("mesh_") + std::to_string(i) + "_" + meshSuffix;

            FbxMesh* fbxMesh = FbxMesh::Create(scene, meshName.c_str());

            fbxMesh->InitControlPoints(scast<int>(mesh->vertices.size()));
            FbxVector4* ptrCtrlPoints = fbxMesh->GetControlPoints();

            // Create ALL Layer 0 elements BEFORE uv1 (which spawns Layer 1), preventing FBX SDK
            // from inserting empty NoMappingInformation placeholders for Material & VertexColor on Layer 0.
            FbxGeometryElementNormal* normalElement = fbxMesh->CreateElementNormal();
            normalElement->SetMappingMode(FbxGeometryElement::eByControlPoint);
            normalElement->SetReferenceMode(FbxGeometryElement::eDirect);

            FbxGeometryElementUV* uvElement = fbxMesh->CreateElementUV("uv0");
            uvElement->SetMappingMode(FbxGeometryElement::eByControlPoint);
            uvElement->SetReferenceMode(FbxGeometryElement::eDirect);

            FbxGeometryElementVertexColor* vaoElement = nullptr;
            if (effOpts.exportUv1AndVao) {
                vaoElement = fbxMesh->CreateElementVertexColor();
                vaoElement->SetName("VAO");
                vaoElement->SetMappingMode(FbxGeometryElement::eByControlPoint);
                vaoElement->SetReferenceMode(FbxGeometryElement::eDirect);
            }

            FbxGeometryElementMaterial* materialElement = fbxMesh->CreateElementMaterial();
            materialElement->SetMappingMode(FbxGeometryElement::eAllSame);
            materialElement->SetReferenceMode(FbxGeometryElement::eIndexToDirect);
            materialElement->GetIndexArray().Add(0);

            // Only emit FBX 'uv1' when the mesh actually carries a genuine 2D second UV channel (VertexLevel lightmap UVs).
            // VertexStatic / VertexSkinned reuse MetroVertex::uv1 internally for (vertexAlpha, hemi/VAO), which is already
            // exported cleanly in the 'VAO' Vertex Color attribute — emitting it as uv1 would produce a degenerate 1D line!
            bool hasNonZeroUv1 = false;
            if (effOpts.exportUv1AndVao && mesh->hasUv1) {
                for (const MetroVertex& v : mesh->vertices) {
                    if (std::fabs(v.uv1.x) > 1e-5f || std::fabs(v.uv1.y) > 1e-5f) {
                        hasNonZeroUv1 = true;
                        break;
                    }
                }
            }

            FbxGeometryElementUV* uv1Element = nullptr;
            if (effOpts.exportUv1AndVao && mesh->hasUv1 && hasNonZeroUv1) {
                uv1Element = fbxMesh->CreateElementUV("uv1");
                uv1Element->SetMappingMode(FbxGeometryElement::eByControlPoint);
                uv1Element->SetReferenceMode(FbxGeometryElement::eDirect);
            }

            const bool rebindFaceVerts = (activeRestPose != nullptr && mesh->skinned);
            for (const MetroVertex& v : mesh->vertices) {
                vec3 pos = v.pos;
                vec3 nrm(v.normal.x, v.normal.y, v.normal.z);
                if (rebindFaceVerts) {
                    size_t slotBones[4];
                    float slotWeights[4];
                    const size_t cnt = ExtractNormalizedVertexWeights(v, activeRestPose->numBones, slotBones, slotWeights);
                    if (cnt > 0) {
                        vec3 sp(0.0f);
                        vec3 sn(0.0f);
                        for (size_t k = 0; k < cnt; ++k) {
                            const mat4& sm = activeRestPose->skinMatrices[slotBones[k]];
                            sp += vec3(sm * vec4(v.pos, 1.0f)) * slotWeights[k];
                            sn += (mat3(sm) * nrm) * slotWeights[k];
                        }
                        pos = sp;
                        nrm = sn;
                    }
                }
                *ptrCtrlPoints = MetroVecToFbxVec(pos, coordScale);
                const vec3 n = SafeNormalizeVec3(nrm);
                normalElement->GetDirectArray().Add(FbxVector4(n.x, n.y, n.z));
                uvElement->GetDirectArray().Add(FbxVector2(v.uv0.x, 1.0f - v.uv0.y));
                if (uv1Element) {
                    uv1Element->GetDirectArray().Add(FbxVector2(v.uv1.x, 1.0f - v.uv1.y));
                }
                if (vaoElement) {
                    const double vao = std::clamp(scast<double>(v.normal.w), 0.0, 1.0);
                    const double vxa = mesh->hasUv1 ? 1.0 : std::clamp(scast<double>(v.uv1.x), 0.0, 1.0);
                    vaoElement->GetDirectArray().Add(FbxColor(vao, vao, vao, vxa));
                }
                ++ptrCtrlPoints;
            }

            for (const MetroFace& face : mesh->faces) {
                fbxMesh->BeginPolygon();
                fbxMesh->AddPolygon(scast<int>(face.c));
                fbxMesh->AddPolygon(scast<int>(face.b));
                fbxMesh->AddPolygon(scast<int>(face.a));
                fbxMesh->EndPolygon();
            }

            FbxNode* meshNode = FbxNode::Create(scene, meshName.c_str());
            meshNode->SetNodeAttribute(fbxMesh);
            scene->GetRootNode()->AddChild(meshNode);

            if (matIt != fbxMaterials.end() && matIt->second.material) {
                meshNode->SetShadingMode(FbxNode::eTextureShading);
                meshNode->AddMaterial(matIt->second.material);
            }

            fbxMeshes.push_back(fbxMesh);
            meshNodes.push_back(meshNode);
            exportedMeshes.push_back(mesh);
        }
    }

    MyArray<FbxNode*> boneNodes;
    if (effectiveSkeleton && (exportSkeleton || exportAnimation)) {
        if (!reportInner(meshWork, outFileName + " · Скелет (" + std::to_string(effectiveSkeleton->GetNumBones()) + " кост.)")) {
            mgr->Destroy();
            return false;
        }
        const bool includeLocators = exportMesh && exportOpts.exportLocatorsAndAux;
        FbxNode* armatureNode = CreateFBXSkeleton(
            scene, effectiveSkeleton, coordScale, includeLocators, activeRestPose, boneNodes
        );
        if (armatureNode) {
            scene->GetRootNode()->AddChild(armatureNode);
        }

        FbxPose* bindPose = FbxPose::Create(scene, "BindPose");
        bindPose->SetIsBindPose(true);

        for (FbxNode* node : boneNodes) {
            bindPose->Add(node, node->EvaluateGlobalTransform());
        }

        for (size_t i = 0; i < fbxMeshes.size(); ++i) {
            if (isCancelled()) {
                mgr->Destroy();
                return false;
            }
            FbxMesh* fbxMesh = fbxMeshes[i];
            FbxNode* meshNode = meshNodes[i];
            const MetroMesh* mesh = exportedMeshes[i];

            if (!mesh->skinned) {
                continue;
            }

            FbxAMatrix meshXMatrix = meshNode->EvaluateGlobalTransform();

            MyArray<ClusterInfo> clusters;
            if (!CollectClusters(mesh, effectiveSkeleton, clusters)) {
                continue;
            }

            FbxSkin* skin = FbxSkin::Create(scene, "");
            size_t addedClusters = 0;
            for (size_t b = 0; b < clusters.size(); ++b) {
                const ClusterInfo& cluster = clusters[b];
                if (!cluster.vertexIdxs.empty() && b < boneNodes.size()) {
                    FbxCluster* fbxCluster = FbxCluster::Create(scene, "");
                    FbxNode* linkNode = boneNodes[b];
                    fbxCluster->SetLink(linkNode);
                    fbxCluster->SetLinkMode(FbxCluster::eTotalOne);
                    for (size_t j = 0; j < cluster.vertexIdxs.size(); ++j) {
                        fbxCluster->AddControlPointIndex(cluster.vertexIdxs[j], cluster.weights[j]);
                    }
                    fbxCluster->SetTransformMatrix(meshXMatrix);
                    fbxCluster->SetTransformLinkMatrix(linkNode->EvaluateGlobalTransform());
                    skin->AddCluster(fbxCluster);
                    ++addedClusters;
                }
            }

            if (addedClusters > 0) {
                fbxMesh->AddDeformer(skin);
                bindPose->Add(meshNode, meshXMatrix);
            } else {
                skin->Destroy();
            }
        }

        scene->AddPose(bindPose);
    }

    FbxTime::EMode sceneTimeMode = FbxTime::eFrames30;
    if (exportAnimation && effectiveSkeleton) {
        AnimLayerExportConfig layerCfg;
        if (exportOpts.animLayers) {
            layerCfg = *exportOpts.animLayers;
        } else {
            layerCfg.applyBaseFacePose = exportOpts.applyBaseFacePose;
        }

        // Resolve FaceFX actor on-demand if requested and caller did not pass a pre-loaded pointer
        MetroFaceFX localFaceFX;
        const MetroFaceFX* activeFaceFX = exportOpts.overrideFaceFX;
        if (layerCfg.enableFaceFX) {
            if (!activeFaceFX || !activeFaceFX->IsLoaded()) {
                bool loadedFx = false;
                if (!layerCfg.faceFxActorVfsPath.empty()) {
                    const MyHandle hFx = MetroFileSystem::Get().FindFile(layerCfg.faceFxActorVfsPath);
                    if (hFx != kInvalidHandle) {
                        MemStream stFx = MetroFileSystem::Get().OpenFileStream(hFx);
                        if (stFx && localFaceFX.LoadFromData(stFx, layerCfg.faceFxActorVfsPath)) {
                            localFaceFX.BindToSkeleton(effectiveSkeleton);
                            loadedFx = true;
                        }
                    }
                }
                if (!loadedFx) {
                    loadedFx = MetroFaceFX::FindAndLoadForSkeleton(effectiveSkeleton, localFaceFX, layerCfg.faceFxLang);
                    if (loadedFx) {
                        localFaceFX.BindToSkeleton(effectiveSkeleton);
                    }
                }
                if (loadedFx) {
                    activeFaceFX = &localFaceFX;
                }
            }
            if (activeFaceFX && activeFaceFX->IsLoaded() && layerCfg.faceFxAnimIdx < 0 && !layerCfg.faceFxAnimName.empty()) {
                layerCfg.faceFxAnimIdx = activeFaceFX->FindAnim(layerCfg.faceFxAnimName);
            }
        }

        const size_t animBaseWork = meshWork + skelWork;
        auto lastDetailTime = std::chrono::steady_clock::now() - std::chrono::seconds(1);
        auto lastLogTime = std::chrono::steady_clock::now();

        auto resolveAndAddTrack = [&](size_t reqIdx, size_t ordinal, size_t totalClips) -> bool {
            if (isCancelled()) return false;
            const size_t effIdx = layerCfg.applyChunk34Subst ? this->ResolveMotionSubstIndex(reqIdx) : reqIdx;
            const CharString quickName = this->GetMotionName(effIdx);

            // Emit live clip status & periodic console feed BEFORE evaluating so user always sees the active clip
            const auto now = std::chrono::steady_clock::now();
            const size_t logStride = (totalClips <= 20) ? 1u
                                   : ((totalClips <= 150) ? 10u
                                   : ((totalClips <= 600) ? 25u : 50u));
            const bool isFirstOrLast = (ordinal == 0 || ordinal + 1 == totalClips);
            const bool periodicLog = (totalClips > 1) && (isFirstOrLast || ((ordinal + 1) % logStride == 0) ||
                                     std::chrono::duration_cast<std::chrono::milliseconds>(now - lastLogTime).count() >= 1500);
            const bool emitDetail = periodicLog || isFirstOrLast ||
                                    std::chrono::duration_cast<std::chrono::milliseconds>(now - lastDetailTime).count() >= 60;

            if (emitDetail) {
                lastDetailTime = now;
                CharString detail = (totalClips > 1)
                    ? ("Аним " + std::to_string(ordinal + 1) + "/" + std::to_string(totalClips) + ": " + quickName)
                    : ("Аним: " + quickName);
                CharString lTag;
                CharString lMsg;
                if (periodicLog) {
                    lastLogTime = now;
                    lTag = "ANIM";
                    lMsg = "[" + std::to_string(ordinal + 1) + "/" + std::to_string(totalClips) + "] " + quickName;
                }
                if (!reportInner(animBaseWork + ordinal * 10u, detail, lTag, lMsg)) {
                    return false;
                }
            }

            std::unique_ptr<MetroMotion> transientMotion;
            const MetroMotion* motion = nullptr;
            if (effIdx < mMotions.size() && mMotions[effIdx].motion != nullptr) {
                motion = mMotions[effIdx].motion;
            } else if (totalClips > 8) {
                transientMotion = this->LoadMotionTransient(effIdx);
                motion = transientMotion.get();
            } else {
                motion = this->GetMotion(effIdx);
            }
            if (!motion) return !isCancelled();
            CharString trackName = motion->GetName();
            if (layerCfg.enableFaceFX && activeFaceFX && activeFaceFX->IsLoaded() &&
                layerCfg.faceFxAnimIdx >= 0 && scast<size_t>(layerCfg.faceFxAnimIdx) < activeFaceFX->GetNumAnims()) {
                const FaceFXAnimInfo& fxi = activeFaceFX->GetAnimInfo(scast<size_t>(layerCfg.faceFxAnimIdx));
                if (!fxi.animName.empty()) {
                    trackName += "+" + fxi.animName;
                }
            }
            if (!AddAnimTrackToScene(scene, this, effectiveSkeleton, motion, trackName, coordScale,
                                     baseFaceMot, layerCfg, activeFaceFX, activeRestPose, boneNodes, sceneTimeMode,
                                     exportOpts.cancelFlag)) {
                if (exportOpts.outCancelled) *exportOpts.outCancelled = true;
                return false;
            }
            return !isCancelled();
        };

        if (plannedClipCount > 100 && exportMesh) {
            if (!reportInner(animBaseWork,
                    outFileName + " · Встраивание " + std::to_string(plannedClipCount) + " анимаций...",
                    "WARN",
                    "Встраивание " + std::to_string(plannedClipCount) +
                    " клипов в один FBX (EmbeddedInModelFbx) — тяжёлая операция; для больших скелетов быстрее «Отдельные файлы» или «Профиль скелета»")) {
                mgr->Destroy();
                return false;
            }
        } else if (plannedClipCount > 1) {
            if (!reportInner(animBaseWork,
                    outFileName + " · Анимации: " + std::to_string(plannedClipCount) + " клип(ов)",
                    "ANIM",
                    "Запекание анимаций в " + outFileName + ": " + std::to_string(plannedClipCount) + " клип(ов)")) {
                mgr->Destroy();
                return false;
            }
        }

        if (layerCfg.enableFaceFX && exportOpts.explicitFaceFxIndices && !exportOpts.explicitFaceFxIndices->empty()) {
            if (activeFaceFX && activeFaceFX->IsLoaded()) {
                const MetroMotion* layeredBodyMot = nullptr;
                std::unique_ptr<MetroMotion> transientBodyMot;
                if (!layerCfg.faceFxStandalone && motionIdx != kInvalidValue) {
                    const size_t effBodyIdx = layerCfg.applyChunk34Subst ? this->ResolveMotionSubstIndex(motionIdx) : motionIdx;
                    if (effBodyIdx < mMotions.size() && mMotions[effBodyIdx].motion != nullptr) {
                        layeredBodyMot = mMotions[effBodyIdx].motion;
                    } else {
                        transientBodyMot = this->LoadMotionTransient(effBodyIdx);
                        layeredBodyMot = transientBodyMot.get();
                    }
                }
                const size_t totalFx = exportOpts.explicitFaceFxIndices->size();
                for (size_t fi = 0; fi < totalFx; ++fi) {
                    const int fxIdx = (*exportOpts.explicitFaceFxIndices)[fi];
                    if (fxIdx < 0 || scast<size_t>(fxIdx) >= activeFaceFX->GetNumAnims()) continue;
                    AnimLayerExportConfig perFxCfg = layerCfg;
                    perFxCfg.faceFxAnimIdx = fxIdx;
                    const FaceFXAnimInfo& fxi = activeFaceFX->GetAnimInfo(scast<size_t>(fxIdx));
                    CharString trackName = !fxi.animName.empty() ? fxi.animName : ("FaceFX_" + std::to_string(fxIdx));
                    if (layeredBodyMot) {
                        trackName = layeredBodyMot->GetName() + "+" + trackName;
                    }
                    if (!reportInner(animBaseWork + fi * 10u,
                                     "FaceFX " + std::to_string(fi + 1) + "/" + std::to_string(totalFx) + ": " + trackName,
                                     (fi == 0 || fi + 1 == totalFx || ((fi + 1) % 10 == 0)) ? CharString("ANIM") : CharString(),
                                     (fi == 0 || fi + 1 == totalFx || ((fi + 1) % 10 == 0)) ? ("FaceFX [" + std::to_string(fi + 1) + "/" + std::to_string(totalFx) + "] " + trackName) : CharString()) ||
                        !AddAnimTrackToScene(scene, this, effectiveSkeleton, layeredBodyMot, trackName, coordScale,
                                             baseFaceMot, perFxCfg, activeFaceFX, activeRestPose, boneNodes, sceneTimeMode,
                                             exportOpts.cancelFlag)) {
                        if (exportOpts.outCancelled) *exportOpts.outCancelled = true;
                        mgr->Destroy();
                        return false;
                    }
                }
            }
        } else if (layerCfg.enableFaceFX && layerCfg.faceFxStandalone) {
            if (activeFaceFX && activeFaceFX->IsLoaded() &&
                layerCfg.faceFxAnimIdx >= 0 && scast<size_t>(layerCfg.faceFxAnimIdx) < activeFaceFX->GetNumAnims()) {
                const FaceFXAnimInfo& fxi = activeFaceFX->GetAnimInfo(scast<size_t>(layerCfg.faceFxAnimIdx));
                const CharString trackName = !fxi.animName.empty() ? fxi.animName : CharString("FaceFX_Clip");
                if (!reportInner(animBaseWork, "FaceFX: " + trackName, "ANIM", "FaceFX: " + trackName) ||
                    !AddAnimTrackToScene(scene, this, effectiveSkeleton, nullptr, trackName, coordScale,
                                         baseFaceMot, layerCfg, activeFaceFX, activeRestPose, boneNodes, sceneTimeMode,
                                         exportOpts.cancelFlag)) {
                    if (exportOpts.outCancelled) *exportOpts.outCancelled = true;
                    mgr->Destroy();
                    return false;
                }
            }
        } else if (motionIdx != kInvalidValue) {
            if (!resolveAndAddTrack(motionIdx, 0, 1)) {
                mgr->Destroy();
                return false;
            }
        } else if (exportOpts.explicitMotionIndices != nullptr) {
            const size_t totalExplicit = exportOpts.explicitMotionIndices->size();
            for (size_t ci = 0; ci < totalExplicit; ++ci) {
                const size_t idx = (*exportOpts.explicitMotionIndices)[ci];
                if (idx < this->GetNumMotions()) {
                    if (!resolveAndAddTrack(idx, ci, totalExplicit)) {
                        mgr->Destroy();
                        return false;
                    }
                }
            }
        } else {
            const size_t totalAll = this->GetNumMotions();
            for (size_t i = 0; i < totalAll; ++i) {
                if (!resolveAndAddTrack(i, i, totalAll)) {
                    mgr->Destroy();
                    return false;
                }
            }
        }
    }

    const size_t writeBaseWork = meshWork + skelWork + animWork;
    const auto writeStartTime = std::chrono::steady_clock::now();
    int lastWriteBucket = -1;
    if (!reportInner(writeBaseWork,
            "Запись FBX: " + outFileName,
            (plannedClipCount > 10) ? CharString("FBX") : CharString(),
            (plannedClipCount > 10) ? ("Запись FBX на диск: " + outFileName + " (" + std::to_string(plannedClipCount) + " аним.)...") : CharString())) {
        mgr->Destroy();
        return false;
    }

    auto onFbxWriteProg = [&](float pct, const char*) -> bool {
        const int pctInt = Clamp(scast<int>(std::round(pct)), 0, 100);
        const size_t curDone = writeBaseWork + scast<size_t>((writeWork * pctInt) / 100);
        const int bucket = pctInt / 25;
        CharString lTag;
        CharString lMsg;
        const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - writeStartTime).count();
        if (bucket > lastWriteBucket && bucket > 0 && bucket < 4 && (elapsedMs >= 1200 || plannedClipCount > 25)) {
            lastWriteBucket = bucket;
            lTag = "FBX";
            lMsg = "Запись " + outFileName + ": " + std::to_string(pctInt) + "%";
        }
        return reportInner(curDone, "Запись FBX " + std::to_string(pctInt) + "%: " + outFileName, lTag, lMsg);
    };

    const bool saved = SaveFBXScene(mgr, scene, ios, filePath, exportMesh, exportSkeleton || exportAnimation,
                                    exportOpts.scaleMode, sceneTimeMode,
                                    exportOpts.cancelFlag, exportOpts.outCancelled,
                                    exportOpts.progressCb ? onFbxWriteProg : std::function<bool(float, const char*)>());
    mgr->Destroy();
    return saved;
}

struct FbxSkeletonAnimBatchSession::Impl {
    FbxManager*             mgr = nullptr;
    FbxIOSettings*          ios = nullptr;
    FbxScene*               scene = nullptr;
    MetroModel*             ownerModel = nullptr;
    const MetroSkeleton*    effectiveSkeleton = nullptr;
    MyArray<FbxNode*>       boneNodes;
    MyArray<CharString>     localSharedKeys;

    bool                    exportMesh = false;
    bool                    exportSkeleton = true;
    bool                    exportAnimation = true;
    bool                    excludeCollision = true;
    ModelScaleMode          scaleMode = ModelScaleMode::Meters;
    double                  coordScale = 1.0;

    AnimLayerExportConfig   baseLayerCfg;
    const MetroMotion*      baseFaceMot = nullptr;
    EvaluatedPose           restFacePose;
    const EvaluatedPose*    activeRestPose = nullptr;

    MetroFaceFX             localFaceFX;
    const MetroFaceFX*      activeFaceFX = nullptr;

    ~Impl() {
        Shutdown();
    }

    void Shutdown() {
        boneNodes.clear();
        if (mgr) {
            mgr->Destroy();
            mgr = nullptr;
        }
        ios = nullptr;
        scene = nullptr;
        ownerModel = nullptr;
        effectiveSkeleton = nullptr;
        baseFaceMot = nullptr;
        activeRestPose = nullptr;
        activeFaceFX = nullptr;
    }
};

FbxSkeletonAnimBatchSession::FbxSkeletonAnimBatchSession() = default;
FbxSkeletonAnimBatchSession::~FbxSkeletonAnimBatchSession() = default;

bool FbxSkeletonAnimBatchSession::IsInitialized() const {
    return mImpl != nullptr && mImpl->mgr != nullptr && mImpl->scene != nullptr;
}

size_t FbxSkeletonAnimBatchSession::GetSceneObjectCount() const {
    if (!this->IsInitialized()) return 0;
    return scast<size_t>(mImpl->scene->GetSrcObjectCount());
}

size_t FbxSkeletonAnimBatchSession::GetSceneAnimCurveCount() const {
    if (!this->IsInitialized()) return 0;
    return scast<size_t>(mImpl->scene->GetSrcObjectCount<FbxAnimCurve>());
}

void FbxSkeletonAnimBatchSession::Shutdown() {
    if (mImpl) {
        mImpl->Shutdown();
        mImpl.reset();
    }
}

bool FbxSkeletonAnimBatchSession::Initialize(MetroModel* ownerModel,
                                             const size_t fbxOptions,
                                             const ModelExportOptions& baseOpts,
                                             const fs::path& modelFolderForTextures) {
    this->Shutdown();
    if (!ownerModel) return false;

    const MetroSkeleton* effSkel = baseOpts.overrideSkeleton ? baseOpts.overrideSkeleton : ownerModel->GetSkeleton();
    if (!effSkel) return false;

    auto impl = std::make_unique<Impl>();
    impl->ownerModel = ownerModel;
    impl->effectiveSkeleton = effSkel;
    impl->exportMesh = TestBit(fbxOptions, MetroModel::FBX_Export_Mesh);
    impl->exportSkeleton = TestBit(fbxOptions, MetroModel::FBX_Export_Skeleton);
    impl->exportAnimation = TestBit(fbxOptions, MetroModel::FBX_Export_Animation);
    impl->excludeCollision = TestBit(fbxOptions, MetroModel::FBX_Export_ExcludeCollision) || baseOpts.excludeCollision;
    impl->scaleMode = baseOpts.scaleMode;
    impl->coordScale = mex::GetModelFbxCoordScale(baseOpts.scaleMode);

    if (baseOpts.animLayers) {
        impl->baseLayerCfg = *baseOpts.animLayers;
    } else {
        impl->baseLayerCfg.applyBaseFacePose = baseOpts.applyBaseFacePose;
    }

    ModelExportOptions effOpts = baseOpts;
    if (impl->exportMesh && !effOpts.sharedOpaqueAlphaTexKeys) {
        mex::CollectSharedOpaqueAlphaTextureKeys(ownerModel, impl->excludeCollision, false, impl->localSharedKeys);
        effOpts.sharedOpaqueAlphaTexKeys = &impl->localSharedKeys;
    }

    // Resolve Chunk 34 base face rest pose ONCE for the entire batch
    // (for anim-only batches, respect animLayers->applyBaseFacePose so shared libraries keep pure neutral bind pose)
    const bool wantBatchBaseFaceRest = impl->exportMesh
        ? baseOpts.applyBaseFacePose
        : (baseOpts.animLayers ? baseOpts.animLayers->applyBaseFacePose : baseOpts.applyBaseFacePose);
    if (wantBatchBaseFaceRest && effSkel) {
        impl->baseFaceMot = baseOpts.overrideBaseFaceMotion;
        if (!impl->baseFaceMot) {
            const size_t defFaceIdx = ownerModel->GetDefaultFaceIdleMotionIdx();
            if (defFaceIdx != kInvalidValue) {
                impl->baseFaceMot = ownerModel->GetMotion(defFaceIdx);
            }
        }
        if (impl->baseFaceMot) {
            PoseEvalOptions faceOpts;
            faceOpts.partitionMode = AnimPartitionMode::AutoEngine;
            faceOpts.evalDrivenBones = false;
            faceOpts.baseFaceMotion = impl->baseFaceMot;
            MetroPoseEvaluator::EvaluatePose(effSkel, nullptr, 0.0f, faceOpts, impl->restFacePose);
            if (impl->restFacePose.numBones > 0) {
                impl->activeRestPose = &impl->restFacePose;
            }
        }
    }

    // Resolve FaceFX actor ONCE for the entire batch if enabled
    impl->activeFaceFX = baseOpts.overrideFaceFX;
    if (impl->baseLayerCfg.enableFaceFX) {
        if (!impl->activeFaceFX || !impl->activeFaceFX->IsLoaded()) {
            bool loadedFx = false;
            if (!impl->baseLayerCfg.faceFxActorVfsPath.empty()) {
                const MyHandle hFx = MetroFileSystem::Get().FindFile(impl->baseLayerCfg.faceFxActorVfsPath);
                if (hFx != kInvalidHandle) {
                    MemStream stFx = MetroFileSystem::Get().OpenFileStream(hFx);
                    if (stFx && impl->localFaceFX.LoadFromData(stFx, impl->baseLayerCfg.faceFxActorVfsPath)) {
                        impl->localFaceFX.BindToSkeleton(effSkel);
                        loadedFx = true;
                    }
                }
            }
            if (!loadedFx) {
                loadedFx = MetroFaceFX::FindAndLoadForSkeleton(effSkel, impl->localFaceFX, impl->baseLayerCfg.faceFxLang);
                if (loadedFx) {
                    impl->localFaceFX.BindToSkeleton(effSkel);
                }
            }
            if (loadedFx) {
                impl->activeFaceFX = &impl->localFaceFX;
            }
        }
        if (impl->activeFaceFX && impl->activeFaceFX->IsLoaded() &&
            impl->baseLayerCfg.faceFxAnimIdx < 0 && !impl->baseLayerCfg.faceFxAnimName.empty()) {
            impl->baseLayerCfg.faceFxAnimIdx = impl->activeFaceFX->FindAnim(impl->baseLayerCfg.faceFxAnimName);
        }
    }

    impl->mgr = FbxManager::Create();
    if (!impl->mgr) return false;

    impl->ios = FbxIOSettings::Create(impl->mgr, IOSROOT);
    impl->mgr->SetIOSettings(impl->ios);

    impl->scene = FbxScene::Create(impl->mgr, "Metro model");
    FbxDocumentInfo* info = impl->scene->GetSceneInfo();
    if (info) {
        info->Original_ApplicationVendor = FbxString("MetroEX");
        info->Original_ApplicationName = FbxString("MetroEX");
        info->mTitle = FbxString("Metro 4A Engine model");
        info->mComment = FbxString("Exported using MetroEX (FBX 7.4)");
    }

    if (!PopulateFbxSceneGeometryAndSkeleton(
            impl->mgr, impl->scene, ownerModel, effSkel,
            impl->exportMesh, impl->exportSkeleton || impl->exportAnimation, impl->excludeCollision,
            impl->coordScale, modelFolderForTextures, effOpts, impl->activeRestPose,
            impl->boneNodes, baseOpts.cancelFlag, baseOpts.outCancelled)) {
        return false;
    }

    mImpl = std::move(impl);
    return true;
}

bool FbxSkeletonAnimBatchSession::ExportClip(const fs::path& filePath,
                                             const size_t motionIdx,
                                             const ModelExportOptions& perClipOpts) {
    if (!this->IsInitialized()) return false;
    Impl& im = *mImpl;

    if (perClipOpts.cancelFlag && perClipOpts.cancelFlag->load(std::memory_order_relaxed)) {
        if (perClipOpts.outCancelled) *perClipOpts.outCancelled = true;
        return false;
    }

    AnimLayerExportConfig layerCfg = perClipOpts.animLayers ? *perClipOpts.animLayers : im.baseLayerCfg;
    const MetroFaceFX* activeFaceFX = perClipOpts.overrideFaceFX ? perClipOpts.overrideFaceFX : im.activeFaceFX;
    if (layerCfg.enableFaceFX && activeFaceFX && activeFaceFX->IsLoaded() &&
        layerCfg.faceFxAnimIdx < 0 && !layerCfg.faceFxAnimName.empty()) {
        layerCfg.faceFxAnimIdx = activeFaceFX->FindAnim(layerCfg.faceFxAnimName);
    }

    // RAII sterile animation cleanup so every subsequent clip sees a spotless reusable skeleton/scene
    struct AnimCleanupGuard {
        FbxScene* scene;
        MyArray<FbxNode*>& boneNodes;
        ~AnimCleanupGuard() { ClearAllFbxSceneAnimations(scene, boneNodes); }
    } cleanupGuard{ im.scene, im.boneNodes };

    FbxTime::EMode sceneTimeMode = FbxTime::eFrames30;
    if (im.exportAnimation && im.effectiveSkeleton) {
        if (layerCfg.enableFaceFX && layerCfg.faceFxStandalone) {
            if (activeFaceFX && activeFaceFX->IsLoaded() &&
                layerCfg.faceFxAnimIdx >= 0 && scast<size_t>(layerCfg.faceFxAnimIdx) < activeFaceFX->GetNumAnims()) {
                const FaceFXAnimInfo& fxi = activeFaceFX->GetAnimInfo(scast<size_t>(layerCfg.faceFxAnimIdx));
                const CharString trackName = !fxi.animName.empty() ? fxi.animName : CharString("FaceFX_Clip");
                if (!AddAnimTrackToScene(im.scene, im.ownerModel, im.effectiveSkeleton, nullptr, trackName, im.coordScale,
                                         im.baseFaceMot, layerCfg, activeFaceFX, im.activeRestPose, im.boneNodes,
                                         sceneTimeMode, perClipOpts.cancelFlag)) {
                    if (perClipOpts.outCancelled) *perClipOpts.outCancelled = true;
                    return false;
                }
            }
        } else if (motionIdx != kInvalidValue) {
            const size_t effIdx = layerCfg.applyChunk34Subst ? im.ownerModel->ResolveMotionSubstIndex(motionIdx) : motionIdx;
            // Item 4: transient decoding (zero unbounded RAM growth across 4000+ clips)
            std::unique_ptr<MetroMotion> transientMot = im.ownerModel->LoadMotionTransient(effIdx);
            const MetroMotion* motion = transientMot.get();
            if (!motion) return false;

            CharString trackName = motion->GetName();
            if (layerCfg.enableFaceFX && activeFaceFX && activeFaceFX->IsLoaded() &&
                layerCfg.faceFxAnimIdx >= 0 && scast<size_t>(layerCfg.faceFxAnimIdx) < activeFaceFX->GetNumAnims()) {
                const FaceFXAnimInfo& fxi = activeFaceFX->GetAnimInfo(scast<size_t>(layerCfg.faceFxAnimIdx));
                if (!fxi.animName.empty()) {
                    trackName += "+" + fxi.animName;
                }
            }

            // Item 3 strictly untouched: exact same AddAnimTrackToScene (all 6 channels + FbxAnimCurveFilterUnroll!)
            if (!AddAnimTrackToScene(im.scene, im.ownerModel, im.effectiveSkeleton, motion, trackName, im.coordScale,
                                     im.baseFaceMot, layerCfg, activeFaceFX, im.activeRestPose, im.boneNodes,
                                     sceneTimeMode, perClipOpts.cancelFlag)) {
                if (perClipOpts.outCancelled) *perClipOpts.outCancelled = true;
                return false;
            }
        }
    }

    return SaveFBXScene(im.mgr, im.scene, im.ios, filePath,
                        im.exportMesh, im.exportSkeleton || im.exportAnimation,
                        im.scaleMode, sceneTimeMode,
                        perClipOpts.cancelFlag, perClipOpts.outCancelled);
}

bool MetroModel::IsAnimated() const {
    return mSkeleton != nullptr;
}

bool MetroModel::HasLodModel(const size_t idx) const {
    return idx < kMetroModelMaxLods && mLodModels[idx] != nullptr;
}

const AABBox& MetroModel::GetBBox() const {
    return mBBox;
}

const vec4& MetroModel::GetBSphere() const {
    return mBSphere;
}

size_t MetroModel::GetNumMeshes() const {
    return mMeshes.size();
}

const MetroMesh* MetroModel::GetMesh(const size_t idx) const {
    return mMeshes[idx];
}

bool MetroModel::HasRenderableMeshes(const bool excludeCollision) const {
    for (const MetroMesh* mesh : mMeshes) {
        if (!mesh || mesh->vertices.empty() || mesh->faces.empty()) {
            continue;
        }
        if (excludeCollision && mesh->isCollision) {
            continue;
        }
        return true;
    }
    return false;
}

const CharString& MetroModel::GetSkeletonPath() const {
    return mSkeletonPath;
}

const MetroSkeleton* MetroModel::GetSkeleton() const {
    return mSkeleton;
}

MetroModel* MetroModel::GetLodModel(const size_t idx) const {
    return mLodModels[idx];
}

size_t MetroModel::GetNumMotions() const {
    return mMotions.size();
}

static CharString ToLowerAsciiLocal(const CharString& s) {
    CharString out = s;
    for (char& c : out) {
        c = scast<char>(std::tolower(scast<unsigned char>(c)));
    }
    return out;
}

static bool StartsWithAsciiLocal(const CharString& s, const char* prefix) {
    const size_t n = std::strlen(prefix);
    return s.size() >= n && s.compare(0, n, prefix) == 0;
}

CharString MetroModel::GetMotionName(const size_t idx) const {
    if (idx >= mMotions.size()) {
        return kEmptyString;
    }
    if (!mMotions[idx].name.empty()) {
        return mMotions[idx].name;
    }
    const MyHandle file = mMotions[idx].file;
    const CharString& fileName = MetroFileSystem::Get().GetName(file);
    return (fileName.length() > 3) ? fileName.substr(0, fileName.length() - 3) : fileName;
}

const CharString& MetroModel::GetMotionPath(const size_t idx) const {
    return mMotions[idx].path;
}

MyHandle MetroModel::GetMotionFileHandle(const size_t idx) const {
    return (idx < mMotions.size()) ? mMotions[idx].file : kInvalidHandle;
}

float MetroModel::GetMotionDuration(const size_t idx) const {
    return (idx < mMotions.size()) ? (scast<float>(mMotions[idx].numFrames) / scast<float>(MetroMotion::kFrameRate)) : 0.0f;
}

uint32_t MetroModel::GetMotionFlags(const size_t idx) const {
    return (idx < mMotions.size()) ? mMotions[idx].flags : 0u;
}

bool MetroModel::IsMotionDelta(const size_t idx) const {
    return (idx < mMotions.size()) && ((mMotions[idx].flags & 0x40u) != 0u);
}

MetroMotionCategory MetroModel::GetMotionCategory(const size_t idx) const {
    return (idx < mMotions.size()) ? mMotions[idx].category : MetroMotionCategory::Body;
}

MotionGeneration MetroModel::GetMotionGeneration(const size_t idx) const {
    return (idx < mMotions.size()) ? mMotions[idx].generation : MotionGeneration::Unknown;
}

bool MetroModel::IsMotionPatched(const size_t idx) const {
    return (idx < mMotions.size()) ? mMotions[idx].isPatched : false;
}

bool MetroModel::IsMotionLoadedFromPatchOverlay(const size_t idx) const {
    if (idx >= mMotions.size()) {
        return false;
    }
    if (mMotions[idx].motion) {
        return mMotions[idx].motion->IsLoadedFromPatchOverlay();
    }
    const MetroFileSystem& mfs = MetroFileSystem::Get();
    return mfs.IsPatchOverlayEnabled() && mfs.HasPatchedFile(mMotions[idx].file);
}

const MetroMotion* MetroModel::GetMotion(const size_t idx) {
    if (idx >= mMotions.size()) {
        return nullptr;
    }
    MetroMotion* motion = mMotions[idx].motion;

    if (!motion) {
        const CharString& name = this->GetMotionName(idx);
        const MyHandle file = mMotions[idx].file;
        const MetroFileSystem& mfs = MetroFileSystem::Get();
        const bool hasPatch = mfs.HasPatchedFile(file);
        const bool fromOverlay = mfs.IsPatchOverlayEnabled() && hasPatch;

        motion = new MetroMotion(name);
        MemStream stream = mfs.OpenFileStream(file);
        motion->LoadFromData(stream);
        motion->SetLoadedFromPatchOverlay(fromOverlay);

        mMotions[idx].isPatched = hasPatch;
        mMotions[idx].generation = motion->GetGeneration();
        mMotions[idx].motion = motion;
    }

    return motion;
}

std::unique_ptr<MetroMotion> MetroModel::LoadMotionTransient(const size_t idx) const {
    if (idx >= mMotions.size()) {
        return nullptr;
    }
    const CharString name = this->GetMotionName(idx);
    const MyHandle file = mMotions[idx].file;
    const MetroFileSystem& mfs = MetroFileSystem::Get();
    const bool hasPatch = mfs.HasPatchedFile(file);
    const bool fromOverlay = mfs.IsPatchOverlayEnabled() && hasPatch;

    auto motion = std::make_unique<MetroMotion>(name);
    MemStream stream = mfs.OpenFileStream(file);
    if (!stream || !motion->LoadFromData(stream)) {
        return nullptr;
    }
    motion->SetLoadedFromPatchOverlay(fromOverlay);
    return motion;
}

void MetroModel::RefreshPatchOverlayState() {
    const MetroFileSystem& mfs = MetroFileSystem::Get();
    for (MotionInfo& mi : mMotions) {
        mi.isPatched = mfs.HasPatchedFile(mi.file);
    }
}

void MetroModel::InvalidateMotionCache() {
    const MetroFileSystem& mfs = MetroFileSystem::Get();
    for (MotionInfo& mi : mMotions) {
        MySafeDelete(mi.motion);
        mi.isPatched = mfs.HasPatchedFile(mi.file);
    }
}

const MyArray<MetroMotionSubst>& MetroModel::GetMotionSubsts() const {
    return mMotionSubsts;
}

CharString MetroModel::ResolveMotionSubst(const CharString& sourceName) const {
    if (sourceName.empty() || mMotionSubsts.empty()) {
        return kEmptyString;
    }
    const CharString query = ToLowerAsciiLocal(sourceName);
    for (const MetroMotionSubst& sub : mMotionSubsts) {
        if (ToLowerAsciiLocal(sub.source) == query) {
            return sub.target;
        }
    }
    return kEmptyString;
}

size_t MetroModel::FindMotionByName(const CharString& name) const {
    if (name.empty() || mMotions.empty()) {
        return kInvalidValue;
    }
    const CharString query = ToLowerAsciiLocal(name);
    for (size_t i = 0; i < mMotions.size(); ++i) {
        if (ToLowerAsciiLocal(this->GetMotionName(i)) == query) {
            return i;
        }
    }
    return kInvalidValue;
}

size_t MetroModel::ResolveMotionSubstIndex(const size_t motionIdx) const {
    if (motionIdx >= mMotions.size() || mMotionSubsts.empty()) {
        return motionIdx;
    }
    const CharString targetName = this->ResolveMotionSubst(this->GetMotionName(motionIdx));
    if (targetName.empty()) {
        return motionIdx;
    }
    const size_t targetIdx = this->FindMotionByName(targetName);
    return (targetIdx != kInvalidValue) ? targetIdx : motionIdx;
}

size_t MetroModel::GetDefaultFaceIdleMotionIdx() const {
    return mDefaultFaceIdleMotionIdx;
}

size_t MetroModel::GetFaceDeltaMotionIdx() const {
    return mFaceDeltaMotionIdx;
}

bool MetroModel::IsFacialMotionName(const CharString& name, const CharString& path) {
    const CharString lo = ToLowerAsciiLocal(name);
    if (StartsWithAsciiLocal(lo, "face_") ||
        StartsWithAsciiLocal(lo, "woman_face_") ||
        StartsWithAsciiLocal(lo, "kid_face_") ||
        StartsWithAsciiLocal(lo, "delta_woman_eyes") ||
        StartsWithAsciiLocal(lo, "delta_eyes") ||
        StartsWithAsciiLocal(lo, "delta_face")) {
        return true;
    }
    if (!path.empty()) {
        CharString pLo = ToLowerAsciiLocal(path);
        for (char& c : pLo) {
            if (c == '/') c = '\\';
        }
        if (pLo.find("\\face\\") != CharString::npos) {
            return true;
        }
    }
    return false;
}

const char* MetroModel::MotionCategoryToName(MetroMotionCategory cat) {
    switch (cat) {
        case MetroMotionCategory::Body:               return "body";
        case MetroMotionCategory::FaceModelNative:    return "face_model";
        case MetroMotionCategory::FaceDelta:          return "face_delta";
        case MetroMotionCategory::FaceOtherCharacter: return "face_other";
        default:                                      return "body";
    }
}

bool MetroModel::ParseMotionSubsts(MemStream& stream, MyArray<MetroMotionSubst>& outSubsts) {
    if (stream.Remains() < sizeof(uint16_t)) {
        return false;
    }
    const uint16_t count = stream.ReadTyped<uint16_t>();
    outSubsts.reserve(outSubsts.size() + count);
    for (uint16_t i = 0; i < count && !stream.Ended(); ++i) {
        CharString src = stream.ReadStringZ();
        if (stream.Ended() && src.empty()) {
            break;
        }
        CharString dst = stream.ReadStringZ();
        if (!src.empty() && !dst.empty()) {
            outSubsts.push_back({ src, dst });
        }
    }
    return true;
}

const CharString& MetroModel::GetComment() const {
    return mComment;
}

const StringArray& MetroModel::GetMissingMeshLinks() const {
    return mMissingMeshLinks;
}

bool MetroModel::IsGasmaskPackedGlassTexture(const CharString& textureName) {
    if (textureName.empty()) {
        return false;
    }
    CharString low = textureName;
    for (char& c : low) {
        c = scast<char>(std::tolower(scast<unsigned char>(c)));
    }
    return (low.find("maska_d_") != CharString::npos);
}

MetroShaderMaterialClass MetroModel::ClassifyShaderMaterial(const CharString& shaderName,
                                                            const CharString& textureName) {
    MetroShaderMaterialClass out;
    const bool packedMaskaTex = IsGasmaskPackedGlassTexture(textureName);
    if (shaderName.empty()) {
        if (packedMaskaTex) {
            out.alphaMode      = 3;
            out.blendMode      = 2;
            out.isGasmaskGlass = true;
            out.opacity        = 0.45f;
        }
        return out;
    }

    CharString s = shaderName;
    for (char& c : s) {
        c = scast<char>(std::tolower(scast<unsigned char>(c)));
    }

    auto has = [&](const char* sub) -> bool {
        return s.find(sub) != CharString::npos;
    };
    auto endsWith = [&](const char* suf) -> bool {
        const size_t n = std::strlen(suf);
        return s.size() >= n && s.compare(s.size() - n, n, suf) == 0;
    };

    // 1. Official 4A Engine Redux FX & Special Forward Shaders (ported from ReduxSDK content\scripts\shaders.lua + deffer_fwd_base.h)
    if (has("fx_laser")) {
        out.alphaMode = 11;
        out.blendMode = 1;
        out.opacity   = 1.0f;
        return out;
    }
    if (has("fx_volumetric_dust")) {
        out.alphaMode = 12;
        out.blendMode = 1;
        out.opacity   = 1.0f;
        return out;
    }
    if (has("fx_bullettrail_gold")) {
        out.alphaMode = 14;
        out.blendMode = 1;
        out.opacity   = 1.0f;
        return out;
    }
    if (has("fx_bullettrail")) {
        out.alphaMode = 13;
        out.blendMode = 1;
        out.opacity   = 1.0f;
        return out;
    }
    if (has("add_fade_by_normal") || has("add_fresnel")) {
        out.alphaMode = 15;
        out.blendMode = 1;
        out.opacity   = 1.0f;
        return out;
    }
    if (has("lightplanes")) {
        out.alphaMode = 16;
        out.blendMode = 2;
        out.opacity   = 0.85f;
        return out;
    }
    if (has("thunderbolt")) {
        out.alphaMode = 17;
        out.blendMode = 1;
        out.opacity   = 1.0f;
        return out;
    }
    if (has("spider_web")) {
        out.alphaMode = 18;
        out.blendMode = 2;
        out.opacity   = 0.90f;
        return out;
    }

    // 1b. Special forward-additive invisible/aura/ghost shaders (e.g. dark.model: special\invisible + act34\act34_aura, ghost_black, spectre_a)
    if (has("invisible") || has("ghost_black") || has("spectre") || has("aura_simple") || has("aura_flesh") || has("spectral_city")) {
        out.alphaMode = 9;
        out.blendMode = 2;
        out.opacity   = 0.85f;
        return out;
    }

    // 2. Opaque glow_from_bump (official 4A weapon tritium/emissive shader: deffer_%s/.../glow_from_bump=1)
    if (has("glow_from_bump")) {
        out.alphaMode = 6;
        out.blendMode = 0;
        out.opacity   = 1.0f;
        return out;
    }

    // 2. Additive shaders (eye_add cornea, weapon red-dot reticles geometry\add, glow flares)
    if (has("eye_add")) {
        out.alphaMode = 5;
        out.blendMode = 1;
        out.isEyeAdd  = true;
        out.opacity   = 0.15f;
        return out;
    }
    if (endsWith("\\add") || endsWith("/add") || s == "add" ||
        has("_add") || has("add_") || has("additive") || has("glow")) {
        out.alphaMode = 5;
        out.blendMode = 1;
        out.opacity   = 0.90f;
        return out;
    }

    // 3. Screen-space distortion / optical refraction quads (distort_no_env, distort)
    if (has("distort")) {
        out.alphaMode = 4;
        out.blendMode = 2;
        out.opacity   = 0.22f;
        return out;
    }

    // 3b. Lit environment-mapped alpha-blend without fade (e.g. Khan bandana eyelashes act\act_hair on geometry\blended_env_nofade)
    //     Must precede generic blended_env so eyelashes & alpha-masked glossy overlays keep full diffuse alpha!
    if (has("blended_env_nofade")) {
        out.alphaMode = 19;
        out.blendMode = 2;
        out.opacity   = 1.0f;
        return out;
    }

    // 4. Gasmask damaged glass (ui_maska_d_* / act34_maska_d_* packed 2D refraction normals in R/G, B=0, crack mask in A)
    if (has("gasmask_glass") || packedMaskaTex) {
        out.alphaMode      = 3;
        out.blendMode      = 2;
        out.isGasmaskGlass = true;
        out.opacity        = 0.45f;
        return out;
    }

    // 4b. Reflective / coated optical glass, multiply2x lens tint, cellophane, glass
    //     NOTE: geometry\fresnel_env is an OPAQUE deferred metallic/glossy shader in official shaders.lua
    //     ("deffer_%s/use_fresnel=1/use_env=1/env_from_bump=1") — used by bigun.model, att_filtr.model, envg.model.
    //     It must NOT be classified as transparent glass!
    if (has("blended_env") || has("multiply") ||
        has("cellophane") || has("glass") || has("lens") || has("visor")) {
        out.alphaMode = 3;
        out.blendMode = 2;
        out.opacity   = has("multiply") ? 0.24f : 0.42f;
        return out;
    }

    // 5a. Self-illuminated reticle / watch-dial alpha-blended surfaces (geometry\blended_nofade)
    if (has("blended_nofade")) {
        out.alphaMode = 2;
        out.blendMode = 2;
        out.opacity   = 1.0f;
        return out;
    }

    // 5b. General lit world alpha-blended surfaces (geometry\blended_lit, blended_simple, blended, alpha_blend, wallmark_blend, water)
    //     Must NOT run reticle HDR bloom halo so panoramic skylines (e.g. big_background.model) & wallmark decals stay true-color!
    if (has("blended") || has("alpha_blend") || has("wallmark_blend") ||
        endsWith("_blend") || has("transparent") || has("water")) {
        out.alphaMode = 19;
        out.blendMode = 2;
        out.opacity   = 1.0f;
        return out;
    }

    // 6. Emissive / self-lit opaque & cutout surfaces (geometry\selflight, selflight2h, selflight_aref, watch LEDs, lamps)
    //    Must precede generic 'aref' so selflight_aref / selflight2h_aref keep BOTH alpha cutout (opacity=0.5) AND emissive glow!
    if (has("selflight") || has("emissive")) {
        out.alphaMode = 6;
        out.blendMode = 0;
        out.opacity   = has("aref") ? 0.5f : 1.0f;
        return out;
    }

    // 7. Cutout / alpha-tested surfaces ONLY (aref, hair, eyelashes, foliage, fur, grates, wallmarks, trees)
    if (has("aref") || has("hair") || has("foliage") || has("alphatest") ||
        has("at_") || endsWith("_at") || has("fur") || has("grass") ||
        has("leaf") || has("leaves") || has("branch") || has("bush") ||
        has("fence") || has("cobweb") || has("decal") ||
        has("wallmark") || has("tree\\") || has("tree/")) {
        out.alphaMode = 1;
        out.blendMode = 0;
        out.opacity   = 1.0f;
        return out;
    }

    // 7. Default opaque geometry (geometry\default, weapon, weapon_no_tess, fresnel, fresnel_skin, etc.)
    // NEVER alpha-clipped! Diffuse alpha on opaque Metro textures often stores specular/atlas masks.
    out.alphaMode = 0;
    out.blendMode = 0;
    out.opacity   = 1.0f;
    return out;
}


static void RemapBones(MetroVertex& v, const BytesArray& remap) {
    v.bones[0] = remap[v.bones[0]];
    v.bones[1] = remap[v.bones[1]];
    v.bones[2] = remap[v.bones[2]];
    v.bones[3] = remap[v.bones[3]];
}

void MetroModel::ReadSubChunks(MemStream& stream) {
    while (!stream.Ended()) {
        const size_t chunkId = stream.ReadTyped<uint32_t>();
        const size_t chunkSize = stream.ReadTyped<uint32_t>();
        const size_t chunkEnd = stream.GetCursor() + chunkSize;

        switch (chunkId) {
            case MC_HeaderChunk: {
                MdlHeader hdr;
                stream.ReadStruct(hdr);

                //#NOTE_SK: Metro 2033 Redux includes rare static models at version 21 (identical layout to v22)
                if (hdr.version < kModelVersionMinSupported) {
                    LogPrint(LogLevel::Warning, "Unsupported MetroModel version " + std::to_string(scast<unsigned>(hdr.version)) +
                             " (minimum supported: " + std::to_string(kModelVersionMinSupported) + ")");
                    return;
                }

                if (hdr.vscale <= MM_Epsilon) {
                    hdr.vscale = 1.0f;
                }

                if (mCurrentMesh) {
                    mCurrentMesh->version = hdr.version;
                    mCurrentMesh->flags = hdr.flags;
                    mCurrentMesh->vscale = hdr.vscale;
                    mCurrentMesh->bbox = hdr.bbox;
                    mCurrentMesh->type = hdr.type;
                    mCurrentMesh->shaderId = hdr.shaderId;
                } else {
                    mVersion = hdr.version;
                    mBBox = hdr.bbox;
                    mBSphere = hdr.bsphere;
                }
            } break;

            case MC_MaterialsChunk: {
                if (!mCurrentMesh) {
                    return;
                }

                mCurrentMesh->materials.resize(kMetroModelMaxMaterials);
                for (auto& s : mCurrentMesh->materials) {
                    s = stream.ReadStringZ();
                }

                // Exact 4A Engine material flags (per MetroTools): bit 3 (0x8) marks collision/ignore_model
                if (stream.Remains() >= 4) {
                    const uint16_t matFlags0 = stream.ReadTyped<uint16_t>();
                    const uint16_t matFlags1 = stream.ReadTyped<uint16_t>();
                    (void)matFlags1;
                    if ((matFlags0 & 8u) != 0) {
                        mCurrentMesh->isCollision = true;
                    }
                }

                //#NOTE_SK: also keep legacy string heuristics for collision geometry
                const CharString& textureName = mCurrentMesh->materials[0];
                const CharString& shaderName = mCurrentMesh->materials[1];
                const CharString& srcMatName = mCurrentMesh->materials[3];

                const bool isInvisShader = StrContains(shaderName, "invisible");
                mCurrentMesh->isInvisibleShader = isInvisShader;
                if (StrEndsWith(textureName, "invalid") ||
                    isInvisShader ||
                    StrContains(srcMatName, "collision") ||
                    StrContains(srcMatName, "colision")) {
                    mCurrentMesh->isCollision = true;
                }

            } break;

            case MC_VerticesChunk: {
                if (mCurrentMesh) {
                    mCurrentMesh->skinned = false;

                    const size_t vertexType = stream.ReadTyped<uint32_t>();
                    const size_t numVertices = stream.ReadTyped<uint32_t>();
                    const size_t numShadowVertices = mCurrentMesh->version >= kModelVersionArktika1 ? stream.ReadTyped<uint16_t>() : 0;

                    mCurrentMesh->vertices.resize(numVertices);

                    const VertexStatic* srcVerts = rcast<const VertexStatic*>(stream.GetDataAtCursor());
                    MetroVertex* dstVerts = mCurrentMesh->vertices.data();

                    for (size_t i = 0; i < numVertices; ++i) {
                        *dstVerts = ConvertVertex(*srcVerts);
                        dstVerts->pos *= mCurrentMesh->vscale;
                        ++srcVerts;
                        ++dstVerts;
                    }
                }
            } break;

            case MC_FacesChunk: {
                if (mCurrentMesh) {
                    size_t numFaces = 0, numShadowFaces = 0;

                    if (!mCurrentMesh->skinned) {
                        numFaces = stream.ReadTyped<uint32_t>();
                        if (mCurrentMesh->version >= kModelVersionArktika1) {
                            numShadowFaces = stream.ReadTyped<uint16_t>();
                        } else {
                            numFaces /= 3;  //#NOTE_SK: Redux models store number of indices, not faces
                        }
                    } else {
                        numFaces = stream.ReadTyped<uint16_t>();
                        numShadowFaces = stream.ReadTyped<uint16_t>();
                    }

                    mCurrentMesh->faces.resize(numFaces);
                    stream.ReadToBuffer(mCurrentMesh->faces.data(), numFaces * sizeof(MetroFace));
                }
            } break;

            case MC_SkinnedVerticesChunk: {
                if (mCurrentMesh) {
                    mCurrentMesh->skinned = true;

                    const size_t numBones = stream.ReadTyped<uint8_t>();

                    mCurrentMesh->bonesRemap.resize(numBones);
                    stream.ReadToBuffer(mCurrentMesh->bonesRemap.data(), numBones);

                    //TODO: actually use this
                    mCurrentMesh->obbs.resize(numBones);
                    stream.ReadToBuffer(mCurrentMesh->obbs.data(), numBones * sizeof(MetroOBB));

                    //stream.SkipBytes(numBones * sizeof(MetroOBB));

                    size_t numVertices = 0, numShadowVertices = 0;

                    numVertices = stream.ReadTyped<uint32_t>();
                    if (mCurrentMesh->version >= kModelVersionArktika1) {
                        numShadowVertices = stream.ReadTyped<uint16_t>();
                    } else {
                        mCurrentMesh->vscale = 12.0f;   //#NOTE_SK: Redux versions are scaled down by 12
                    }

                    mCurrentMesh->vertices.resize(numVertices);

                    const VertexSkinned* srcVerts = rcast<const VertexSkinned*>(stream.GetDataAtCursor());
                    MetroVertex* dstVerts = mCurrentMesh->vertices.data();

                    for (size_t i = 0; i < numVertices; ++i) {
                        *dstVerts = ConvertVertex(*srcVerts);
                        dstVerts->pos *= mCurrentMesh->vscale;
                        RemapBones(*dstVerts, mCurrentMesh->bonesRemap);

                        ++srcVerts;
                        ++dstVerts;
                    }
                }
            } break;

            case MC_SubMeshesChunk: {
                MemStream meshesStream = stream.Substream(chunkSize);
                size_t nextMeshId = 0;
                while (!meshesStream.Ended()) {
                    const size_t subMeshId = meshesStream.ReadTyped<uint32_t>();
                    const size_t subMeshSize = meshesStream.ReadTyped<uint32_t>();

                    if (subMeshId == nextMeshId) {
                        mCurrentMesh = new MetroMesh();
                        mMeshes.push_back(mCurrentMesh);

                        MemStream subStream = meshesStream.Substream(subMeshSize);
                        this->ReadSubChunks(subStream);
                        ++nextMeshId;

                        meshesStream.SkipBytes(subMeshSize);
                    } else {
                        break;
                    }
                }
                mCurrentMesh = nullptr;
            } break;

            case MC_Lod_1_Chunk: {
                if (mLodModels[0] != nullptr) {
                    MySafeDelete(mLodModels[0]);
                }
                MemStream lodStream = stream.Substream(chunkSize);
                MetroModel* model = new MetroModel();
                model->mVersion = this->mVersion;
                if (model->LoadFromData(lodStream, mThisFileIdx) && model->GetNumMeshes() > 0) {
                    mLodModels[0] = model;
                } else {
                    MySafeDelete(model);
                }
            } break;

            case MC_Lod_2_Chunk: {
                if (mLodModels[1] != nullptr) {
                    MySafeDelete(mLodModels[1]);
                }
                MemStream lodStream = stream.Substream(chunkSize);
                MetroModel* model = new MetroModel();
                model->mVersion = this->mVersion;
                if (model->LoadFromData(lodStream, mThisFileIdx) && model->GetNumMeshes() > 0) {
                    mLodModels[1] = model;
                } else {
                    MySafeDelete(model);
                }
            } break;

            case MC_MeshesInline: {
                // Official 4A inline mesh container (Metro 2033/LL Redux):
                //   Outer chunks: LOD 0 (id=0), LOD 1 (id=1), LOD 2 (id=2)
                //   Inner chunks per LOD: child mesh hierarchies 0..N-1 (e.g. bigun.model has 25 bone-grouped children!)
                MemStream inlineStream = stream.Substream(chunkSize);
                if (inlineStream.Remains() >= 8) {
                    const uint32_t firstId = *rcast<const uint32_t*>(inlineStream.GetDataAtCursor());
                    if (firstId <= 2) {
                        while (inlineStream.Remains() >= 8) {
                            const uint32_t lodId = inlineStream.ReadTyped<uint32_t>();
                            const uint32_t lodSize = inlineStream.ReadTyped<uint32_t>();
                            if (lodSize > inlineStream.Remains()) {
                                break;
                            }
                            if (lodSize > 0 && lodId <= 2) {
                                MetroModel* targetModel = this;
                                if (lodId > 0) {
                                    const size_t slot = scast<size_t>(lodId - 1);
                                    if (mLodModels[slot] == nullptr) {
                                        mLodModels[slot] = new MetroModel();
                                        mLodModels[slot]->mThisFileIdx = this->mThisFileIdx;
                                        mLodModels[slot]->mVersion = this->mVersion;
                                    }
                                    targetModel = mLodModels[slot];
                                }

                                MemStream lodStream = inlineStream.Substream(lodSize);
                                while (lodStream.Remains() >= 8) {
                                    const uint32_t childId = lodStream.ReadTyped<uint32_t>();
                                    const uint32_t childSize = lodStream.ReadTyped<uint32_t>();
                                    (void)childId;
                                    if (childSize > lodStream.Remains()) {
                                        break;
                                    }
                                    if (childSize > 0) {
                                        MemStream childStream = lodStream.Substream(childSize);
                                        targetModel->mCurrentMesh = nullptr;
                                        targetModel->ReadSubChunks(childStream);
                                        targetModel->mCurrentMesh = nullptr;
                                    }
                                    lodStream.SkipBytes(childSize);
                                }
                                if (lodId > 0) {
                                    const size_t slot = scast<size_t>(lodId - 1);
                                    if (mLodModels[slot] && mLodModels[slot]->GetNumMeshes() == 0) {
                                        MySafeDelete(mLodModels[slot]);
                                    }
                                }
                            }
                            inlineStream.SkipBytes(lodSize);
                        }
                    } else {
                        // Legacy unwrapped fallback
                        mCurrentMesh = nullptr;
                        this->ReadSubChunks(inlineStream);
                        mCurrentMesh = nullptr;
                    }
                }
            } break;

            case MC_MeshesLinks: {
                const size_t numStrings = stream.ReadTyped<uint32_t>();
                StringArray links, linksLod1, linksLod2;
                for (size_t i = 0; i < numStrings; ++i) {
                    CharString linksString = stream.ReadStringZ();
                    if (!linksString.empty()) {
                        StringArray splittedLinks = StrSplit(linksString, ',');
                        if (this->IsAnimated() && numStrings <= 3) { // is it correct to find lods of dynamic models this way?
                            if (i == 1) {
                                linksLod1.insert(linksLod1.end(), splittedLinks.begin(), splittedLinks.end());
                            } else if (i == 2) {
                                linksLod2.insert(linksLod2.end(), splittedLinks.begin(), splittedLinks.end());
                            } else {
                                links.insert(links.end(), splittedLinks.begin(), splittedLinks.end());
                            }
                        } else {
                            links.insert(links.end(), splittedLinks.begin(), splittedLinks.end());
                        }
                    }
                }

                if (!links.empty()) {
                    this->LoadLinkedMeshes(links);
                }
                if (!linksLod1.empty()) {
                    if (mLodModels[0] == nullptr) {
                        mLodModels[0] = new MetroModel();
                        mLodModels[0]->mThisFileIdx = this->mThisFileIdx;
                        mLodModels[0]->mVersion = this->mVersion;
                    }
                    mLodModels[0]->LoadLinkedMeshes(linksLod1);
                    if (mLodModels[0]->GetNumMeshes() == 0) {
                        MySafeDelete(mLodModels[0]);
                    }
                }
                if (!linksLod2.empty()) {
                    if (mLodModels[1] == nullptr) {
                        mLodModels[1] = new MetroModel();
                        mLodModels[1]->mThisFileIdx = this->mThisFileIdx;
                        mLodModels[1]->mVersion = this->mVersion;
                    }
                    mLodModels[1]->LoadLinkedMeshes(linksLod2);
                    if (mLodModels[1]->GetNumMeshes() == 0) {
                        MySafeDelete(mLodModels[1]);
                    }
                }
            } break;

            case MC_SkeletonLink: {
                CharString skeletonRef = stream.ReadStringZ();
                mSkeletonPath = "content\\meshes\\" + skeletonRef + ".skeleton.bin";
                const MyHandle file = MetroFileSystem::Get().FindFile(mSkeletonPath);
                if (kInvalidHandle != file) {
                    MemStream stream = MetroFileSystem::Get().OpenFileStream(file);
                    if (stream) {
                        mSkeleton = new MetroSkeleton();
                        if (!mSkeleton->LoadFromData(stream)) {
                            MySafeDelete(mSkeleton);
                        }
                    }
                }
            } break;

            case MC_SkeletonInline: {
                mSkeleton = new MetroSkeleton();
                if (!mSkeleton->LoadFromData(stream.Substream(chunkSize))) {
                    MySafeDelete(mSkeleton);
                }
            } break;

            case MC_MotionSubsts: {
                MemStream subStream = stream.Substream(chunkSize);
                MetroModel::ParseMotionSubsts(subStream, mMotionSubsts);
            } break;

            case MC_Comment: {
                if (chunkSize > 16) {
                    stream.SkipBytes(16); // wtf ???
                    mComment = stream.ReadStringZ();
                }
            } break;
        }

        stream.SetCursor(chunkEnd);
    }
}

void MetroModel::LoadLinkedMeshes(const StringArray& links) {
    mCurrentMesh = nullptr;

    const MetroFileSystem& mfs = MetroFileSystem::Get();
    for (const CharString& lnk : links) {
        MyHandle file = kInvalidHandle;
        CharString resolvedLabel;

        if (lnk.size() >= 2 && lnk[0] == '.' && lnk[1] == kPathSeparator) { // relative path
            const MyHandle folder = mfs.GetParentFolder(mThisFileIdx);
            resolvedLabel = lnk.substr(2) + ".mesh";
            file = mfs.FindFile(resolvedLabel, folder);
        } else if (!lnk.empty()) {
            resolvedLabel = R"(content\meshes\)" + lnk + ".mesh";
            file = mfs.FindFile(resolvedLabel);
        }
        if (kInvalidHandle != file) {
            MemStream stream = mfs.OpenFileStream(file);
            if (stream) {
                this->ReadSubChunks(stream);
            }

            mCurrentMesh = nullptr;
        } else if (!resolvedLabel.empty()) {
            mMissingMeshLinks.push_back(resolvedLabel);
        }
    }
}

struct CachedMotionHeaderEntry {
    MyHandle        file = kInvalidHandle;
    size_t          numFrames = 0;
    uint32_t        flags = 0;
    MotionGeneration generation = MotionGeneration::Unknown;
    bool            isPatched = false;
    CharString      name;
    CharString      path;
};

struct MotionHeaderCacheBucket {
    uint64_t                            stateRev = 0;
    MyArray<CachedMotionHeaderEntry>    entries;
};

static std::mutex                                   sMotionHeaderCacheMutex;
static MyDict<CharString, MotionHeaderCacheBucket>  sMotionHeaderCache;

void MetroModel::LoadMotions() {
    CharString motionsStr;
    if (mSkeleton) {
        motionsStr = mSkeleton->GetMotionsStr();
    }

    if (motionsStr.empty()) {
        return;
    }

    const MetroFileSystem& mfs = MetroFileSystem::Get();
    const size_t numBones = mSkeleton->GetNumBones();
    const uint64_t stateRev = mfs.GetStateRevision();
    const CharString cacheKey = motionsStr + "#" + std::to_string(numBones);

    // Fast path: reuse parsed read-only .m2 headers for the same skeleton & VFS/patch revision
    {
        std::lock_guard<std::mutex> lock(sMotionHeaderCacheMutex);
        auto it = sMotionHeaderCache.find(cacheKey);
        if (it != sMotionHeaderCache.end() && it->second.stateRev == stateRev) {
            const auto& cached = it->second.entries;
            mMotions.clear();
            mMotions.reserve(cached.size());
            for (const CachedMotionHeaderEntry& e : cached) {
                mMotions.push_back({ e.file, e.numFrames, e.flags, MetroMotionCategory::Body, e.generation, e.isPatched, e.name, e.path, nullptr });
            }
            this->ClassifyMotions();
            return;
        }
    }

    MyArray<MyHandle> motionFiles;
    StringArray motionFolders = StrSplit(motionsStr, ',');
    StringArray motionPaths;
    for (const CharString& f : motionFolders) {
        CharString fullFolderPath = "content\\motions\\" + f + "\\";

        const auto& files = mfs.FindFilesInFolder(fullFolderPath, ".m2");

        for (const MyHandle file : files) {
            motionPaths.push_back(mfs.GetFullPath(file));
        }

        motionFiles.insert(motionFiles.end(), files.begin(), files.end());
    }

    MyArray<bool> patchedFlags;
    mfs.QueryPatchedFlagsBatch(motionFiles, patchedFlags);

    MyArray<CachedMotionHeaderEntry> parsed;
    parsed.reserve(motionFiles.size());
    mMotions.clear();
    mMotions.reserve(motionFiles.size());

    for (size_t i = 0; i < motionFiles.size(); ++i) {
        const MyHandle idx = motionFiles[i];
        MemStream stream = mfs.OpenFileStream(idx);
        if (stream) {
            MetroMotion motion(kEmptyString);
            if (motion.LoadHeader(stream) && motion.GetNumBones() == numBones) {
                const CharString& fileName = mfs.GetName(idx);
                CharString stem = (fileName.length() > 3) ? fileName.substr(0, fileName.length() - 3) : fileName;
                const bool isPatched = (i < patchedFlags.size()) && patchedFlags[i];
                const size_t nFrames = motion.GetNumFrames();
                const uint32_t mFlags = scast<uint32_t>(motion.GetFlags());
                const MotionGeneration mGen = motion.GetGeneration();
                mMotions.push_back({ idx, nFrames, mFlags, MetroMotionCategory::Body, mGen, isPatched, stem, motionPaths[i], nullptr });
                parsed.push_back({ idx, nFrames, mFlags, mGen, isPatched, std::move(stem), motionPaths[i] });
            }
        }
    }

    {
        std::lock_guard<std::mutex> lock(sMotionHeaderCacheMutex);
        if (sMotionHeaderCache.size() > 64) {
            for (auto it = sMotionHeaderCache.begin(); it != sMotionHeaderCache.end(); ) {
                if (it->second.stateRev != stateRev) {
                    it = sMotionHeaderCache.erase(it);
                } else {
                    ++it;
                }
            }
        }
        sMotionHeaderCache[cacheKey] = MotionHeaderCacheBucket{ stateRev, std::move(parsed) };
    }

    this->ClassifyMotions();
}

void MetroModel::ClassifyMotions() {
    mDefaultFaceIdleMotionIdx = kInvalidValue;
    mFaceDeltaMotionIdx = kInvalidValue;

    if (mMotions.empty()) {
        return;
    }

    // 1. Resolve default Base Face Idle strictly from Chunk 34 (MC_MotionSubsts).
    //    Models without Chunk 34 (e.g. melnik, woman_new, kids_new) already match bind pose.
    if (!mMotionSubsts.empty()) {
        static const char* kDefaultFaceKeys[] = {
            "face_idle_0",
            "face_idle_1",
            "woman_face_idle_0",
            "kid_face_0",
            "face_idle_strip_0"
        };
        for (const char* key : kDefaultFaceKeys) {
            const CharString targetName = this->ResolveMotionSubst(key);
            if (!targetName.empty()) {
                const size_t targetIdx = this->FindMotionByName(targetName);
                if (targetIdx != kInvalidValue) {
                    mDefaultFaceIdleMotionIdx = targetIdx;
                    break;
                }
            }
        }
    }

    // 2. Locate skeleton-matched additive face_idle_delta
    mFaceDeltaMotionIdx = this->FindMotionByName("face_idle_delta");

    // 3. Build lowercase lookup sets for this model's Chunk 34 source & target names
    StringArray nativeNames;
    nativeNames.reserve(mMotionSubsts.size() * 2);
    for (const MetroMotionSubst& sub : mMotionSubsts) {
        nativeNames.push_back(ToLowerAsciiLocal(sub.source));
        nativeNames.push_back(ToLowerAsciiLocal(sub.target));
    }

    static const char* kGenericFaceNames[] = {
        "face_idle_0",
        "face_idle_1",
        "face_idle_close_eyes_0",
        "face_death_0",
        "face_death_1",
        "face_death_2",
        "woman_face_idle_0",
        "kid_face_0",
        "face_idle_strip_0"
    };

    const bool hasSubsts = !mMotionSubsts.empty();
    for (MotionInfo& mi : mMotions) {
        if (!MetroModel::IsFacialMotionName(mi.name, mi.path)) {
            mi.category = MetroMotionCategory::Body;
            continue;
        }
        if ((mi.flags & 0x40u) != 0u) {
            mi.category = MetroMotionCategory::FaceDelta;
            continue;
        }

        const CharString lo = ToLowerAsciiLocal(mi.name);
        bool isNative = false;
        if (hasSubsts) {
            for (const CharString& nn : nativeNames) {
                if (lo == nn) {
                    isNative = true;
                    break;
                }
            }
        } else {
            for (const char* gn : kGenericFaceNames) {
                if (lo == gn) {
                    isNative = true;
                    break;
                }
            }
        }
        mi.category = isNative ? MetroMotionCategory::FaceModelNative : MetroMotionCategory::FaceOtherCharacter;
    }
}
