#include "core/SceneExport.h"
#include "metro/MetroModel.h"
#include "metro/MetroSkeleton.h"
#include "metro/MetroMotion.h"
#include "metro/MetroPoseEvaluator.h"
#include "metro/MetroFaceFX.h"
#include "metro/MetroFileSystem.h"
#include "metro/ModelExportOptions.h"
#include "metro/TextureMipPolicy.h"

#define FBXSDK_NEW_API
#define FBXSDK_SHARED
#include "fbxsdk.h"

#pragma comment (lib, "libfbxsdk.lib")

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <locale>
#include <sstream>

namespace mex {
namespace {

static vec3 SafeNormalize3(const vec3& v) {
    const float lenSq = v.x * v.x + v.y * v.y + v.z * v.z;
    if (lenSq > 1e-10f) {
        const float inv = 1.0f / std::sqrt(lenSq);
        return vec3(v.x * inv, v.y * inv, v.z * inv);
    }
    return vec3(0.0f, 1.0f, 0.0f);
}

static size_t ExtractNormWeights(const MetroVertex& v,
                                 const size_t numBones,
                                 size_t outBones[4],
                                 float outWeights[4]) {
    size_t count = 0;
    float sum = 0.0f;
    for (size_t k = 0; k < 4; ++k) {
        const uint8_t rawW = v.weights[k];
        if (rawW == 0) continue;
        const size_t bi = scast<size_t>(v.bones[k]);
        if (bi >= numBones) continue;
        const float w = scast<float>(rawW) * (1.0f / 255.0f);
        bool merged = false;
        for (size_t m = 0; m < count; ++m) {
            if (outBones[m] == bi) {
                outWeights[m] += w;
                merged = true;
                break;
            }
        }
        if (!merged) {
            outBones[count] = bi;
            outWeights[count] = w;
            ++count;
        }
        sum += w;
    }
    if (count > 0 && sum > 1e-6f) {
        const float inv = 1.0f / sum;
        for (size_t m = 0; m < count; ++m) {
            outWeights[m] *= inv;
        }
    } else {
        count = 0;
    }
    return count;
}

static CharString AllocUniqueName(const CharString& desired, MyDict<CharString, int>& used) {
    auto it = used.find(desired);
    if (it == used.end()) {
        used[desired] = 1;
        return desired;
    }
    int suffix = it->second;
    while (true) {
        CharString cand = desired + "_" + std::to_string(suffix);
        if (used.find(cand) == used.end()) {
            it->second = suffix + 1;
            used[cand] = 1;
            return cand;
        }
        ++suffix;
    }
}

static CharString FormatTexPath(const fs::path& modelFolder,
                                const CharString& relFile,
                                const bool relativePaths) {
    if (relFile.empty()) return CharString();
    if (relativePaths || modelFolder.empty()) return relFile;
    return (modelFolder / fs::u8path(relFile)).u8string();
}

static FbxVector4 VecToFbx(const vec3& v, const double coordScale) {
    return FbxVector4(scast<double>(v.x) * coordScale,
                      scast<double>(v.y) * coordScale,
                      scast<double>(v.z) * coordScale);
}

static FbxVector4 QuatToFbxEuler(const quat& q) {
    const float lenSq = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    if (lenSq <= 1e-10f) {
        return FbxVector4(0.0, 0.0, 0.0);
    }
    const float invLen = 1.0f / std::sqrt(lenSq);
    FbxQuaternion fq(scast<double>(q.x * invLen),
                     scast<double>(q.y * invLen),
                     scast<double>(q.z * invLen),
                     scast<double>(q.w * invLen));
    FbxAMatrix m;
    m.SetQ(fq);
    return m.GetR();
}

static quat OrthonormalQuatFromMat4(const mat4& m) {
    vec3 c0(m[0][0], m[0][1], m[0][2]);
    vec3 c1(m[1][0], m[1][1], m[1][2]);
    vec3 c2(m[2][0], m[2][1], m[2][2]);
    c0 = SafeNormalize3(c0);
    c1 = SafeNormalize3(c1 - c0 * glm::dot(c0, c1));
    c2 = glm::cross(c0, c1);
    mat3 r(c0, c1, c2);
    return glm::normalize(glm::quat_cast(r));
}

static void DecomposeMat4TR(const mat4& m, vec3& outT, quat& outQ) {
    outT = vec3(m[3][0], m[3][1], m[3][2]);
    outQ = OrthonormalQuatFromMat4(m);
}

struct FilteredMeshData {
    MyArray<MetroVertex> vertices;
    MyArray<MetroFace>   faces;
    bool                 skinned = false;
    bool                 hasUv1  = false;
};

static bool BuildFilteredMesh(const MetroMesh* mesh,
                              const size_t numBones,
                              const bool respectHidden,
                              const bool* hiddenMask,
                              const int hiddenCount,
                              FilteredMeshData& out) {
    out.vertices.clear();
    out.faces.clear();
    if (!mesh || mesh->vertices.empty() || mesh->faces.empty()) {
        return false;
    }
    out.skinned = mesh->skinned;
    out.hasUv1  = mesh->hasUv1;

    const bool doFilter = (respectHidden && hiddenMask != nullptr && hiddenCount > 0 && mesh->skinned && numBones > 0);
    if (!doFilter) {
        out.vertices = mesh->vertices;
        out.faces = mesh->faces;
        return true;
    }

    const size_t vCount = mesh->vertices.size();
    MyArray<uint8_t> vertHidden(vCount, 0);
    for (size_t vi = 0; vi < vCount; ++vi) {
        size_t slotBones[4];
        float slotWeights[4];
        const size_t cnt = ExtractNormWeights(mesh->vertices[vi], numBones, slotBones, slotWeights);
        float hiddenWeight = 0.0f;
        for (size_t k = 0; k < cnt; ++k) {
            if (slotBones[k] < 256u && hiddenMask[slotBones[k]]) {
                hiddenWeight += slotWeights[k];
            }
        }
        if (hiddenWeight >= 0.5f) {
            vertHidden[vi] = 1;
        }
    }

    MyArray<uint32_t> remap(vCount, UINT32_MAX);
    out.faces.reserve(mesh->faces.size());
    out.vertices.reserve(vCount);

    for (const MetroFace& f : mesh->faces) {
        if (f.a >= vCount || f.b >= vCount || f.c >= vCount) continue;
        if (vertHidden[f.a] || vertHidden[f.b] || vertHidden[f.c]) continue;
        auto mapVert = [&](const uint32_t oldIdx) -> uint32_t {
            uint32_t& slot = remap[oldIdx];
            if (slot == UINT32_MAX) {
                slot = scast<uint32_t>(out.vertices.size());
                out.vertices.push_back(mesh->vertices[oldIdx]);
            }
            return slot;
        };
        MetroFace nf;
        nf.a = mapVert(f.a);
        nf.b = mapVert(f.b);
        nf.c = mapVert(f.c);
        out.faces.push_back(nf);
    }

    return !out.faces.empty() && !out.vertices.empty();
}

static CharString MakePartPrefix(const SceneExportPart& part, const size_t partIdx) {
    if (partIdx == 0) {
        return CharString();
    }
    CharString stem = fs::u8path(part.displayName.empty() ? part.vfsPath : part.displayName).stem().u8string();
    stem = SanitizeExportIdentifier(stem, "part" + std::to_string(partIdx));
    return stem;
}

static size_t ResolveAuxParentBoneIdx(const MetroSkeleton* skel, size_t auxIdx) {
    if (!skel) return kInvalidValue;
    const auto& auxBones = skel->GetAuxBones();
    for (int depth = 0; depth < 8 && auxIdx < auxBones.size(); ++depth) {
        const CharString& pname = auxBones[auxIdx].parent;
        if (pname.empty()) return kInvalidValue;
        const size_t bi = skel->FindBone(pname);
        if (bi != kInvalidValue) return bi;
        size_t nextAux = kInvalidValue;
        for (size_t i = 0; i < auxBones.size(); ++i) {
            if (auxBones[i].name == pname) {
                nextAux = i;
                break;
            }
        }
        if (nextAux == kInvalidValue || nextAux == auxIdx) return kInvalidValue;
        auxIdx = nextAux;
    }
    return kInvalidValue;
}

static size_t ResolveLocatorParentBoneIdx(const MetroSkeleton* skel, const size_t locIdx) {
    if (!skel) return kInvalidValue;
    const auto& locs = skel->GetLocators();
    if (locIdx >= locs.size()) return kInvalidValue;
    const CharString& pname = locs[locIdx].parent;
    if (pname.empty()) return kInvalidValue;
    const size_t bi = skel->FindBone(pname);
    if (bi != kInvalidValue) return bi;
    const auto& auxBones = skel->GetAuxBones();
    for (size_t i = 0; i < auxBones.size(); ++i) {
        if (auxBones[i].name == pname) {
            return ResolveAuxParentBoneIdx(skel, i);
        }
    }
    return kInvalidValue;
}

static const MetroModel* SelectModelForLod(MetroModel* baseModel, const int lodIndex) {
    if (!baseModel) return nullptr;
    if (lodIndex == 1 && baseModel->HasLodModel(0)) return baseModel->GetLodModel(0);
    if (lodIndex == 2 && baseModel->HasLodModel(1)) return baseModel->GetLodModel(1);
    return baseModel;
}

static FbxFileTexture* CreateFbxTex(FbxManager* mgr,
                                    const CharString& objName,
                                    const fs::path& modelFolder,
                                    const CharString& relFile,
                                    const bool relativePaths,
                                    const FbxTexture::ETextureUse texUse,
                                    const FbxTexture::EAlphaSource alphaSrc) {
    FbxFileTexture* tex = FbxFileTexture::Create(mgr, objName.c_str());
    const CharString absPath = modelFolder.empty()
        ? relFile
        : (modelFolder / fs::u8path(relFile)).u8string();
    tex->SetFileName(absPath.c_str());
    if (relativePaths) {
        tex->SetRelativeFileName(relFile.c_str());
    }
    tex->SetTextureUse(texUse);
    tex->SetMappingType(FbxTexture::eUV);
    tex->SetMaterialUse(FbxFileTexture::eModelMaterial);
    tex->UVSwap = false;
    tex->SetTranslation(0.0, 0.0);
    tex->SetScale(1.0, 1.0);
    tex->SetRotation(0.0, 0.0);
    tex->SetAlphaSource(alphaSrc);
    return tex;
}

struct FbxMatEntry {
    FbxSurfacePhong* material = nullptr;
    CharString       uniqueName;
};

static FbxMatEntry& GetOrCreateFbxMaterial(FbxManager* mgr,
                                           const fs::path& modelFolder,
                                           const ModelExportOptions& effOpts,
                                           const ResolvedModelMaterial& rm,
                                           MyDict<CharString, FbxMatEntry>& matCache,
                                           MyDict<CharString, int>& usedMatNames) {
    auto it = matCache.find(rm.materialKey);
    if (it != matCache.end()) {
        return it->second;
    }

    const CharString matName = AllocUniqueName(rm.materialName, usedMatNames);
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
            FbxFileTexture* corneaTex = CreateFbxTex(
                mgr, matName + "_cornea", modelFolder, rm.corneaAlphaFile,
                effOpts.relativeTexturePaths, FbxTexture::eStandard, FbxTexture::eBlack);
            material->Diffuse.ConnectSrcObject(corneaTex);
            material->TransparentColor.ConnectSrcObject(corneaTex);
        }
        matCache[rm.materialKey] = FbxMatEntry{ material, matName };
        return matCache[rm.materialKey];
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
        material->Shininess = 90.0;
        material->TransparencyFactor = 1.0 - std::clamp(scast<double>(rm.opacity), 0.05, 0.95);
        material->TransparentColor = FbxDouble3(1.0, 1.0, 1.0);
    } else {
        material->SpecularFactor = rm.specularFile.empty() ? 0.25 : 0.5;
        material->Shininess = 25.0;
        material->TransparencyFactor = 0.0;
    }

    if (!rm.diffuseFile.empty()) {
        const FbxTexture::EAlphaSource diffAlpha = isCutoutOrAlpha ? FbxTexture::eBlack : FbxTexture::eNone;
        FbxFileTexture* diffTex = CreateFbxTex(
            mgr, matName + "_diffuse", modelFolder, rm.diffuseFile,
            effOpts.relativeTexturePaths, FbxTexture::eStandard, diffAlpha);
        material->Diffuse.ConnectSrcObject(diffTex);

        if (isCutoutOrAlpha) {
            FbxFileTexture* alphaTex = CreateFbxTex(
                mgr, matName + "_alpha", modelFolder, rm.diffuseFile,
                effOpts.relativeTexturePaths, FbxTexture::eStandard, FbxTexture::eBlack);
            material->TransparentColor.ConnectSrcObject(alphaTex);
        }
        if (isEmissive) {
            FbxFileTexture* emisTex = CreateFbxTex(
                mgr, matName + "_emissive", modelFolder, rm.diffuseFile,
                effOpts.relativeTexturePaths, FbxTexture::eStandard, FbxTexture::eNone);
            material->Emissive.ConnectSrcObject(emisTex);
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
        FbxFileTexture* normTex = CreateFbxTex(
            mgr, matName + "_normal", modelFolder, rm.normalFile,
            effOpts.relativeTexturePaths, FbxTexture::eBumpNormalMap, FbxTexture::eNone);
        material->NormalMap.ConnectSrcObject(normTex);
        material->BumpFactor = 1.0;
    } else if (!rm.rawBumpFile.empty()) {
        FbxFileTexture* bumpTex = CreateFbxTex(
            mgr, matName + "_bump", modelFolder, rm.rawBumpFile,
            effOpts.relativeTexturePaths, FbxTexture::eBumpNormalMap, FbxTexture::eNone);
        material->Bump.ConnectSrcObject(bumpTex);
        material->BumpFactor = 1.0;
    }

    if (!rm.specularFile.empty()) {
        FbxFileTexture* specTex = CreateFbxTex(
            mgr, matName + "_specular", modelFolder, rm.specularFile,
            effOpts.relativeTexturePaths, FbxTexture::eStandard, FbxTexture::eNone);
        material->SpecularFactor.ConnectSrcObject(specTex);
    }
    if (!rm.heightFile.empty()) {
        FbxFileTexture* heightTex = CreateFbxTex(
            mgr, matName + "_height", modelFolder, rm.heightFile,
            effOpts.relativeTexturePaths, FbxTexture::eStandard, FbxTexture::eNone);
        material->DisplacementColor.ConnectSrcObject(heightTex);
        material->DisplacementFactor = 1.0;
    }
    if (!rm.roughnessFile.empty()) {
        FbxFileTexture* roughTex = CreateFbxTex(
            mgr, matName + "_roughness", modelFolder, rm.roughnessFile,
            effOpts.relativeTexturePaths, FbxTexture::eStandard, FbxTexture::eNone);
        material->Shininess.ConnectSrcObject(roughTex);
    }

    matCache[rm.materialKey] = FbxMatEntry{ material, matName };
    return matCache[rm.materialKey];
}

static FbxNode* CreateArmatureSkeleton(FbxScene* scene,
                                       const CharString& armName,
                                       const MetroSkeleton* skeleton,
                                       const double coordScale,
                                       const bool exportLocatorsAndAux,
                                       const EvaluatedPose* restPoseOverride,
                                       MyDict<CharString, int>& usedNodeNames,
                                       MyArray<FbxNode*>& outBoneNodes) {
    const size_t numBones = skeleton->GetNumBones();
    outBoneNodes.clear();
    outBoneNodes.reserve(numBones);

    const CharString uniqueArm = AllocUniqueName(armName, usedNodeNames);
    FbxNull* armAttr = FbxNull::Create(scene, uniqueArm.c_str());
    armAttr->Look.Set(FbxNull::eNone);
    FbxNode* armNode = FbxNode::Create(scene, uniqueArm.c_str());
    armNode->SetNodeAttribute(armAttr);
    armNode->LclTranslation.Set(FbxDouble3(0.0, 0.0, 0.0));
    armNode->LclRotation.Set(FbxDouble3(0.0, 0.0, 0.0));
    armNode->LclScaling.Set(FbxDouble3(1.0, 1.0, 1.0));

    MyDict<CharString, FbxNode*> boneNameMap;
    for (size_t i = 0; i < numBones; ++i) {
        const CharString& rawName = skeleton->GetBoneName(i);
        const CharString nodeName = AllocUniqueName(rawName.empty() ? ("bone_" + std::to_string(i)) : rawName, usedNodeNames);
        FbxSkeleton* attr = FbxSkeleton::Create(scene, nodeName.c_str());
        attr->SetSkeletonType(FbxSkeleton::eLimbNode);
        attr->Size.Set(0.05 * coordScale);
        FbxNode* node = FbxNode::Create(scene, nodeName.c_str());
        node->SetNodeAttribute(attr);
        outBoneNodes.push_back(node);
        boneNameMap[rawName] = node;
    }

    for (size_t i = 0; i < numBones; ++i) {
        FbxNode* node = outBoneNodes[i];
        const size_t parentIdx = skeleton->GetBoneParentIdx(i);
        const bool useOv = (restPoseOverride != nullptr && i < restPoseOverride->numBones);
        const quat bindQ = useOv ? restPoseOverride->localRot[i] : skeleton->GetBoneRotation(i);
        const vec3 bindT = useOv ? restPoseOverride->localPos[i] : skeleton->GetBonePosition(i);
        node->LclTranslation.Set(VecToFbx(bindT, coordScale));
        node->LclRotation.Set(QuatToFbxEuler(bindQ));
        if (MetroBone::InvalidIdx != parentIdx && parentIdx < numBones && parentIdx != i) {
            outBoneNodes[parentIdx]->AddChild(node);
        } else {
            armNode->AddChild(node);
        }
    }

    if (!exportLocatorsAndAux) {
        return armNode;
    }

    const MyArray<MetroAuxBone>& auxBones = skeleton->GetAuxBones();
    MyDict<CharString, FbxNode*> auxNodeMap;
    MyArray<FbxNode*> auxNodes;
    auxNodes.reserve(auxBones.size());
    for (const MetroAuxBone& aux : auxBones) {
        CharString baseName = aux.name.empty() ? CharString("aux_bone") : aux.name;
        if (boneNameMap.find(baseName) != boneNameMap.end()) baseName += "_aux";
        const CharString nodeName = AllocUniqueName(baseName, usedNodeNames);
        FbxNull* nullAttr = FbxNull::Create(scene, nodeName.c_str());
        nullAttr->Look.Set(FbxNull::eCross);
        nullAttr->Size.Set(0.03 * coordScale);
        FbxNode* auxNode = FbxNode::Create(scene, nodeName.c_str());
        auxNode->SetNodeAttribute(nullAttr);
        auxNode->LclTranslation.Set(VecToFbx(aux.t, coordScale));
        auxNode->LclRotation.Set(QuatToFbxEuler(aux.q));
        auxNodes.push_back(auxNode);
        if (!aux.name.empty()) auxNodeMap[aux.name] = auxNode;
    }
    for (size_t i = 0; i < auxBones.size(); ++i) {
        const MetroAuxBone& aux = auxBones[i];
        FbxNode* parentNode = nullptr;
        if (!aux.parent.empty()) {
            const size_t pIdx = skeleton->FindBone(aux.parent);
            if (pIdx < outBoneNodes.size()) parentNode = outBoneNodes[pIdx];
            else {
                auto ait = auxNodeMap.find(aux.parent);
                if (ait != auxNodeMap.end() && ait->second != auxNodes[i]) parentNode = ait->second;
            }
        }
        (parentNode ? parentNode : armNode)->AddChild(auxNodes[i]);
    }

    const MyArray<MetroLocator>& locators = skeleton->GetLocators();
    for (const MetroLocator& loc : locators) {
        CharString baseName = loc.name.empty() ? CharString("loc_unnamed") : loc.name;
        if (boneNameMap.find(baseName) != boneNameMap.end()) baseName += "_loc";
        const CharString nodeName = AllocUniqueName(baseName, usedNodeNames);
        FbxNull* nullAttr = FbxNull::Create(scene, nodeName.c_str());
        nullAttr->Look.Set(FbxNull::eCross);
        nullAttr->Size.Set(0.05 * coordScale);
        FbxNode* locNode = FbxNode::Create(scene, nodeName.c_str());
        locNode->SetNodeAttribute(nullAttr);
        locNode->LclTranslation.Set(VecToFbx(loc.t, coordScale));
        locNode->LclRotation.Set(QuatToFbxEuler(loc.q));
        FbxNode* parentNode = nullptr;
        if (!loc.parent.empty()) {
            const size_t pIdx = skeleton->FindBone(loc.parent);
            if (pIdx < outBoneNodes.size()) parentNode = outBoneNodes[pIdx];
            else {
                auto ait = auxNodeMap.find(loc.parent);
                if (ait != auxNodeMap.end()) parentNode = ait->second;
            }
        }
        (parentNode ? parentNode : armNode)->AddChild(locNode);
    }

    return armNode;
}

static void AppendAnimCurvesToLayer(FbxAnimLayer* animLayer,
                                    MetroModel* ownerModel,
                                    const MetroSkeleton* skeleton,
                                    const MetroMotion* motion,
                                    const double coordScale,
                                    const MetroMotion* baseFaceMotion,
                                    const AnimLayerExportConfig& layerCfg,
                                    const MetroFaceFX* faceFX,
                                    const EvaluatedPose* restPose,
                                    const MyArray<FbxNode*>& skelNodes,
                                    const double targetDurationSec,
                                    const double sampleFps,
                                    const FbxTime::EMode timeMode) {
    const bool hasFaceFX = (layerCfg.enableFaceFX && faceFX != nullptr && faceFX->IsLoaded() &&
                            layerCfg.faceFxAnimIdx >= 0 && scast<size_t>(layerCfg.faceFxAnimIdx) < faceFX->GetNumAnims());
    if (!animLayer || !skeleton || (!motion && !hasFaceFX) || skelNodes.empty()) return;

    const double ownLoopDur = motion ? scast<double>(motion->GetLoopCycleDurationInSeconds()) : 0.0;
    const double ownRawDur  = motion ? scast<double>(motion->GetMotionTimeInSeconds()) : 0.0;
    double fxStart = 0.0;
    double fxDur = 0.0;
    if (hasFaceFX) {
        const FaceFXAnimInfo& fxi = faceFX->GetAnimInfo(scast<size_t>(layerCfg.faceFxAnimIdx));
        fxStart = scast<double>(fxi.startTime);
        fxDur = (std::max)(1.0 / 30.0, scast<double>(fxi.endTime - fxi.startTime));
    }

    const double useDuration = (targetDurationSec > 0.0) ? targetDurationSec : (std::max)(ownRawDur, fxDur);
    const size_t numFrames = (std::max)(scast<size_t>(std::ceil(useDuration * sampleFps)) + 1u, scast<size_t>(2));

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

    // Pass 1: sample all frames & union active bones across every layer
    const size_t numBones = (std::min)(skelNodes.size(), skeleton->GetNumBones());
    MyArray<bool> activeBone(numBones, false);
    MyArray<vec3> sampledPos(numFrames * numBones);
    MyArray<quat> sampledRot(numFrames * numBones);
    MyArray<double> frameTimes(numFrames, 0.0);

    EvaluatedPose pose;
    for (size_t frame = 0; frame < numFrames; ++frame) {
        const double tSec = (frame + 1 == numFrames && numFrames > 1)
            ? useDuration
            : (scast<double>(frame) / sampleFps);
        frameTimes[frame] = tSec;

        float sampleT = 0.0f;
        if (motion) {
            if (motion->IsLoopedMotion() && ownLoopDur > 1e-5) {
                sampleT = (frame == 0) ? 0.0f : scast<float>(std::fmod(tSec, ownLoopDur));
            } else {
                sampleT = scast<float>((std::min)(tSec, ownRawDur));
            }
        }
        evalOpts.faceDeltaTimeSec = scast<float>(tSec);
        if (hasFaceFX) {
            evalOpts.faceFxTimeSec = scast<float>(fxStart + (std::min)(tSec, fxDur));
        }

        MetroPoseEvaluator::EvaluatePose(skeleton, motion, sampleT, evalOpts, pose);
        if (motion && ownerModel && layerCfg.applyWeaponAuxOverlay) {
            MetroPoseEvaluator::ApplyWeaponAuxPartitionOverlay(ownerModel, motion, sampleT, evalOpts, pose);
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

    // Pass 2: write FBX curves + Euler unroll
    MyArray<FbxAnimCurve*> posCurves(numBones * 3, nullptr);
    MyArray<FbxAnimCurve*> rotCurves(numBones * 3, nullptr);
    for (size_t i = 0; i < numBones; ++i) {
        if (!activeBone[i]) continue;
        FbxNode* bn = skelNodes[i];
        bn->LclTranslation.GetCurveNode(animLayer, true);
        bn->LclRotation.GetCurveNode(animLayer, true);
        posCurves[i * 3 + 0] = bn->LclTranslation.GetCurve(animLayer, FBXSDK_CURVENODE_COMPONENT_X, true);
        posCurves[i * 3 + 1] = bn->LclTranslation.GetCurve(animLayer, FBXSDK_CURVENODE_COMPONENT_Y, true);
        posCurves[i * 3 + 2] = bn->LclTranslation.GetCurve(animLayer, FBXSDK_CURVENODE_COMPONENT_Z, true);
        rotCurves[i * 3 + 0] = bn->LclRotation.GetCurve(animLayer, FBXSDK_CURVENODE_COMPONENT_X, true);
        rotCurves[i * 3 + 1] = bn->LclRotation.GetCurve(animLayer, FBXSDK_CURVENODE_COMPONENT_Y, true);
        rotCurves[i * 3 + 2] = bn->LclRotation.GetCurve(animLayer, FBXSDK_CURVENODE_COMPONENT_Z, true);
        for (size_t k = 0; k < 3; ++k) {
            posCurves[i * 3 + k]->KeyModifyBegin();
            rotCurves[i * 3 + k]->KeyModifyBegin();
        }
    }

    FbxTime keyTime;
    keyTime.SetGlobalTimeMode(timeMode);
    for (size_t frame = 0; frame < numFrames; ++frame) {
        keyTime.SetSecondDouble(frameTimes[frame]);
        const size_t rowBase = frame * numBones;
        for (size_t i = 0; i < numBones; ++i) {
            if (!activeBone[i]) continue;
            const FbxVector4 posFv = VecToFbx(sampledPos[rowBase + i], coordScale);
            const FbxVector4 rotFv = QuatToFbxEuler(sampledRot[rowBase + i]);
            for (int k = 0; k < 3; ++k) {
                const int pIdx = posCurves[i * 3 + k]->KeyAdd(keyTime);
                posCurves[i * 3 + k]->KeySetValue(pIdx, scast<float>(posFv[k]));
                posCurves[i * 3 + k]->KeySetInterpolation(pIdx, FbxAnimCurveDef::eInterpolationLinear);

                const int rIdx = rotCurves[i * 3 + k]->KeyAdd(keyTime);
                rotCurves[i * 3 + k]->KeySetValue(rIdx, scast<float>(rotFv[k]));
                rotCurves[i * 3 + k]->KeySetInterpolation(rIdx, FbxAnimCurveDef::eInterpolationLinear);
            }
        }
    }

    for (size_t i = 0; i < numBones; ++i) {
        if (!activeBone[i]) continue;
        for (size_t k = 0; k < 3; ++k) {
            posCurves[i * 3 + k]->KeyModifyEnd();
            rotCurves[i * 3 + k]->KeyModifyEnd();
        }
        if (FbxAnimCurveNode* rotNode = skelNodes[i]->LclRotation.GetCurveNode(animLayer)) {
            FbxAnimCurveFilterUnroll unroll;
            unroll.SetForceAutoTangents(true);
            unroll.Apply(*rotNode);
        }
    }
}

static bool ExportSceneAsOBJ(const SceneExportSpec& spec,
                             const MyArray<MetroModel*>& loadedModels,
                             const ModelExportOptions& effOpts,
                             const fs::path& filePath,
                             CharString& outError) {
    std::ofstream file(filePath, std::ofstream::binary);
    if (!file.good()) {
        outError = "Cannot open OBJ file for writing: " + filePath.u8string();
        return false;
    }

    fs::path mtlPath = filePath;
    mtlPath.replace_extension(".mtl");
    const CharString mtlFileName = mtlPath.filename().u8string();
    const fs::path modelFolder = filePath.parent_path();
    const float objScale = GetModelObjScale(effOpts.scaleMode);

    // Pre-evaluate bind world poses for hosts (Primary + optional Attached)
    MyArray<EvaluatedPose> bindPoses(spec.parts.size());
    MyArray<mat4> partWorldBind(spec.parts.size(), MatIdentity);
    int attachedIdx = -1;
    for (size_t i = 0; i < spec.parts.size(); ++i) {
        if (spec.parts[i].role == ScenePartRole::Attached && spec.parts[i].enabled) {
            attachedIdx = scast<int>(i);
        }
        MetroModel* mdl = (i < loadedModels.size()) ? loadedModels[i] : nullptr;
        if (!spec.parts[i].enabled || !mdl) continue;
        const MetroSkeleton* skel = mdl->GetSkeleton();
        if (skel) {
            PoseEvalOptions bopts;
            bopts.partitionMode = AnimPartitionMode::AutoEngine;
            bopts.evalDrivenBones = false;
            if (effOpts.applyBaseFacePose) {
                const size_t defFace = mdl->GetDefaultFaceIdleMotionIdx();
                if (defFace != kInvalidValue) {
                    bopts.baseFaceMotion = mdl->GetMotion(defFace);
                }
            }
            MetroPoseEvaluator::EvaluatePose(skel, nullptr, 0.0f, bopts, bindPoses[i]);
        }
    }

    const bool useBakedFrame = (spec.poseMode == ScenePoseMode::CurrentFrameBaked);

    auto resolvePartWorld = [&](const size_t idx) -> mat4 {
        const SceneExportPart& p = spec.parts[idx];
        if (idx == 0) return MatIdentity;
        if (useBakedFrame || p.anchorKind == SceneAnchorKind::BakedWorld) {
            return p.bakedWorldMatrix;
        }
        const size_t hostIdx = (!p.attachToPrimary && attachedIdx >= 0) ? scast<size_t>(attachedIdx) : 0u;
        const EvaluatedPose& hPose = bindPoses[hostIdx];
        mat4 anchorMat = MatIdentity;
        if (p.anchorKind == SceneAnchorKind::Bone && p.anchorIndex >= 0 && scast<size_t>(p.anchorIndex) < hPose.numBones) {
            anchorMat = p.useBoneBindInverse ? MatIdentity : hPose.worldPose[scast<size_t>(p.anchorIndex)];
        } else if (p.anchorKind == SceneAnchorKind::Locator && p.anchorIndex >= 0 && scast<size_t>(p.anchorIndex) < hPose.locatorWorldPose.size()) {
            anchorMat = hPose.locatorWorldPose[scast<size_t>(p.anchorIndex)];
        } else if (p.anchorKind == SceneAnchorKind::AuxBone && p.anchorIndex >= 0 && scast<size_t>(p.anchorIndex) < hPose.auxWorldPose.size()) {
            anchorMat = hPose.auxWorldPose[scast<size_t>(p.anchorIndex)];
        }
        if (p.hasLocalMatrix) {
            anchorMat = anchorMat * p.localMatrix;
        }
        return (hostIdx == 0) ? anchorMat : (partWorldBind[hostIdx] * anchorMat);
    };

    for (size_t i = 0; i < spec.parts.size(); ++i) {
        if (!spec.parts[i].enabled) continue;
        partWorldBind[i] = resolvePartWorld(i);
    }

    std::ostringstream sb;
    sb.imbue(std::locale::classic());
    sb << std::setprecision(6);
    sb << "# Generated from MetroEX Viewport Scene (Stage 3)" << std::endl;
    sb << "mtllib " << mtlFileName << std::endl << std::endl;

    struct ObjMatEntry {
        ResolvedModelMaterial resolved;
        CharString            uniqueName;
    };
    MyDict<CharString, size_t> matKeyToIdx;
    MyArray<ObjMatEntry> uniqueMaterials;
    MyDict<CharString, int> usedMatNames;
    MyDict<CharString, int> usedObjNames;

    size_t lastIdx = 0;
    size_t exportedMeshCount = 0;

    for (size_t pi = 0; pi < spec.parts.size(); ++pi) {
        const SceneExportPart& part = spec.parts[pi];
        if (!part.enabled || pi >= loadedModels.size() || !loadedModels[pi]) continue;

        MetroModel* baseMdl = loadedModels[pi];
        const MetroModel* activeMdl = SelectModelForLod(baseMdl, part.lodIndex);
        if (!activeMdl) continue;
        const MetroSkeleton* skel = baseMdl->GetSkeleton();
        const size_t numBones = skel ? skel->GetNumBones() : 0;

        const EvaluatedPose* activePose = nullptr;
        if (useBakedFrame && part.hasBakedPose && part.bakedPose.numBones > 0) {
            activePose = &part.bakedPose;
        } else if (bindPoses[pi].numBones > 0) {
            activePose = &bindPoses[pi];
        }

        const mat4 worldMat = partWorldBind[pi];
        const mat3 worldRotMat(worldMat);
        const CharString prefix = MakePartPrefix(part, pi);

        for (size_t mi = 0; mi < activeMdl->GetNumMeshes(); ++mi) {
            const MetroMesh* rawMesh = activeMdl->GetMesh(mi);
            if (!rawMesh) continue;
            if (effOpts.excludeCollision && rawMesh->isCollision) continue;

            FilteredMeshData fm;
            if (!BuildFilteredMesh(rawMesh, numBones, spec.respectHiddenBones,
                                   part.hasHiddenBones ? part.hiddenBonesMask : nullptr,
                                   part.hiddenBoneCount, fm)) {
                continue;
            }

            const CharString rawTex = (!rawMesh->materials.empty()) ? rawMesh->materials[0] : CharString();
            const CharString shader = (rawMesh->materials.size() > 1) ? rawMesh->materials[1] : CharString();
            const ResolvedModelMaterial resolved = ResolveModelMaterial(rawTex, shader, effOpts);

            CharString useMtl;
            auto mit = matKeyToIdx.find(resolved.materialKey);
            if (mit == matKeyToIdx.end()) {
                ObjMatEntry entry;
                entry.resolved = resolved;
                entry.uniqueName = AllocUniqueName(resolved.materialName, usedMatNames);
                useMtl = entry.uniqueName;
                matKeyToIdx[resolved.materialKey] = uniqueMaterials.size();
                uniqueMaterials.push_back(std::move(entry));
            } else {
                useMtl = uniqueMaterials[mit->second].uniqueName;
            }

            const bool applySkin = (activePose != nullptr && fm.skinned);
            MyArray<vec3> outPos;
            MyArray<vec3> outNrm;
            outPos.reserve(fm.vertices.size());
            outNrm.reserve(fm.vertices.size());

            for (const MetroVertex& v : fm.vertices) {
                vec3 pos = v.pos;
                vec3 nrm(v.normal.x, v.normal.y, v.normal.z);
                if (applySkin) {
                    size_t sbones[4];
                    float sweights[4];
                    const size_t cnt = ExtractNormWeights(v, activePose->numBones, sbones, sweights);
                    if (cnt > 0) {
                        vec3 sp(0.0f), sn(0.0f);
                        for (size_t k = 0; k < cnt; ++k) {
                            const mat4& sm = activePose->skinMatrices[sbones[k]];
                            sp += vec3(sm * vec4(v.pos, 1.0f)) * sweights[k];
                            sn += (mat3(sm) * nrm) * sweights[k];
                        }
                        pos = sp;
                        nrm = sn;
                    }
                }
                pos = vec3(worldMat * vec4(pos, 1.0f)) * objScale;
                nrm = SafeNormalize3(worldRotMat * nrm);
                outPos.push_back(pos);
                outNrm.push_back(nrm);
            }

            CharString desiredObj = prefix.empty()
                ? (CharString("mesh_") + std::to_string(mi) + "_" + SanitizeExportIdentifier(useMtl, "part"))
                : (prefix + "_mesh_" + std::to_string(mi) + "_" + SanitizeExportIdentifier(useMtl, "part"));
            const CharString objName = AllocUniqueName(desiredObj, usedObjNames);

            sb << "o " << objName << std::endl;
            for (const vec3& p : outPos) {
                sb << "v " << p.x << ' ' << p.y << ' ' << p.z << std::endl;
            }
            for (const MetroVertex& v : fm.vertices) {
                sb << "vt " << v.uv0.x << ' ' << (1.0f - v.uv0.y) << std::endl;
            }
            for (const vec3& n : outNrm) {
                sb << "vn " << n.x << ' ' << n.y << ' ' << n.z << std::endl;
            }
            sb << "g " << objName << std::endl;
            sb << "usemtl " << useMtl << std::endl;
            for (const MetroFace& f : fm.faces) {
                const size_t a = f.c + lastIdx + 1;
                const size_t b = f.b + lastIdx + 1;
                const size_t c = f.a + lastIdx + 1;
                sb << "f " << a << '/' << a << '/' << a
                   << ' ' << b << '/' << b << '/' << b
                   << ' ' << c << '/' << c << '/' << c << std::endl;
            }
            sb << std::endl;
            lastIdx += fm.vertices.size();
            ++exportedMeshCount;
        }
    }

    if (exportedMeshCount == 0) {
        outError = "No visible meshes to export in scene";
        return false;
    }

    const CharString objStr = sb.str();
    file.write(objStr.c_str(), objStr.length());
    file.flush();
    file.close();

    std::ofstream mtlFile(mtlPath, std::ofstream::binary);
    if (mtlFile.good()) {
        std::ostringstream mb;
        mb.imbue(std::locale::classic());
        mb << std::setprecision(4);
        mb << "# Material library generated by MetroEX (Viewport Scene)" << std::endl << std::endl;
        for (const ObjMatEntry& entry : uniqueMaterials) {
            const ResolvedModelMaterial& rm = entry.resolved;
            if (rm.isEyeAdd) {
                mb << "newmtl " << entry.uniqueName << std::endl
                   << "Kd 1.0 1.0 1.0\nKs 1.0 1.0 1.0\nNs 900\nPr 0.02\nNi 1.38\nd 0.08\nKe 0 0 0\nillum 2\n";
                if (!rm.corneaAlphaFile.empty()) {
                    const CharString ref = FormatTexPath(modelFolder, rm.corneaAlphaFile, effOpts.relativeTexturePaths);
                    mb << "map_Kd " << ref << "\nmap_d " << ref << "\n";
                }
                mb << std::endl;
                continue;
            }
            const bool isGlass = rm.isGlass;
            const bool isCutoutOrAlpha = rm.usesDiffuseAlpha;
            const bool isEmissive = (rm.alphaMode == 6 || rm.alphaMode == 2 || rm.isFxAdditive || rm.alphaMode == 16);
            mb << "newmtl " << entry.uniqueName << "\nKd 1.0 1.0 1.0\n";
            if (isGlass) {
                mb << "Ks 0.9 0.9 0.9\nNs 500\nPr 0.05\nNi 1.5\nd " << std::clamp(rm.opacity, 0.05f, 0.95f) << "\n";
            } else {
                mb << "Ks 0.25 0.25 0.25\nNs 25\n";
                if (rm.roughnessFile.empty()) mb << "Pr 0.5\n";
                mb << "d 1.0\n";
            }
            if (isEmissive) {
                const float em = (rm.alphaMode == 11 || rm.alphaMode == 17) ? 2.0f
                               : (rm.isFxAdditive ? 1.5f
                               : ((rm.alphaMode == 6 || rm.alphaMode == 2) ? 1.0f : 0.6f));
                mb << "Ke " << em << ' ' << em << ' ' << em << "\n";
            } else {
                mb << "Ke 0 0 0\n";
            }
            mb << "illum 2\n";
            if (!rm.diffuseFile.empty()) {
                const CharString diffRef = FormatTexPath(modelFolder, rm.diffuseFile, effOpts.relativeTexturePaths);
                mb << "map_Kd " << diffRef << "\n";
                if (isCutoutOrAlpha) mb << "map_d " << diffRef << "\n";
                if (isEmissive) mb << "map_Ke " << diffRef << "\n";
            }
            if (rm.isTangentNormal && !rm.normalFile.empty()) {
                const CharString normRef = FormatTexPath(modelFolder, rm.normalFile, effOpts.relativeTexturePaths);
                mb << "map_Bump -bm 1.0 " << normRef << "\nnorm " << normRef << "\n";
            } else if (!rm.rawBumpFile.empty()) {
                const CharString bumpRef = FormatTexPath(modelFolder, rm.rawBumpFile, effOpts.relativeTexturePaths);
                mb << "map_Bump -bm 1.0 " << bumpRef << "\n";
            }
            if (!rm.roughnessFile.empty()) mb << "map_Pr " << FormatTexPath(modelFolder, rm.roughnessFile, effOpts.relativeTexturePaths) << "\n";
            if (!rm.specularFile.empty())  mb << "map_Ks " << FormatTexPath(modelFolder, rm.specularFile, effOpts.relativeTexturePaths) << "\n";
            if (!rm.heightFile.empty())    mb << "map_disp " << FormatTexPath(modelFolder, rm.heightFile, effOpts.relativeTexturePaths) << "\n";
            mb << std::endl;
        }
        const CharString mtlStr = mb.str();
        mtlFile.write(mtlStr.c_str(), mtlStr.length());
        mtlFile.flush();
    }

    return true;
}

static bool ExportSceneAsFBX(const SceneExportSpec& spec,
                             const MyArray<MetroModel*>& loadedModels,
                             const ModelExportOptions& effOpts,
                             const fs::path& filePath,
                             CharString& outError) {
    FbxManager* mgr = FbxManager::Create();
    if (!mgr) {
        outError = "Failed to initialize FBX SDK manager";
        return false;
    }

    FbxIOSettings* ios = FbxIOSettings::Create(mgr, IOSROOT);
    mgr->SetIOSettings(ios);

    FbxScene* scene = FbxScene::Create(mgr, "MetroEX Viewport Scene");
    if (FbxDocumentInfo* info = scene->GetSceneInfo()) {
        info->Original_ApplicationVendor = FbxString("MetroEX");
        info->Original_ApplicationName = FbxString("MetroEX");
        info->mTitle = FbxString("Metro 4A Engine Viewport Scene");
        info->mComment = FbxString("Exported using MetroEX Stage 3 Viewport Scene Exporter (FBX 7.4)");
    }

    const double coordScale = GetModelFbxCoordScale(effOpts.scaleMode);
    const fs::path modelFolder = filePath.parent_path();
    const bool useBakedFrame = (spec.poseMode == ScenePoseMode::CurrentFrameBaked);
    const bool exportAnimClip = (spec.poseMode == ScenePoseMode::ActiveClipAnim);

    MyDict<CharString, FbxMatEntry> fbxMaterials;
    MyDict<CharString, int> usedMatNames;
    MyDict<CharString, int> usedNodeNames;

    // 1. Evaluate clean bind poses (with optional Chunk 34 base face rest pose) for every enabled part
    struct PartRuntime {
        bool                 active = false;
        MetroModel*          baseModel = nullptr;
        const MetroModel*    lodModel = nullptr;
        const MetroSkeleton* skeleton = nullptr;
        const MetroMotion*   baseFaceMotion = nullptr;
        EvaluatedPose        bindPose;
        mat4                 bindWorldMat = MatIdentity;
        size_t               hostPartIdx = 0;
        size_t               hostBoneIdx = kInvalidValue;
        FbxNode*             armatureNode = nullptr;
        MyArray<FbxNode*>    boneNodes;
        bool                 rigidToHostBone = false;
        bool                 mergedIntoHostArmature = false;
        bool                 ownArmature = false;
    };

    MyArray<PartRuntime> partsRt(spec.parts.size());
    int attachedIdx = -1;
    for (size_t i = 0; i < spec.parts.size(); ++i) {
        const SceneExportPart& p = spec.parts[i];
        if (!p.enabled || i >= loadedModels.size() || !loadedModels[i]) continue;
        PartRuntime& rt = partsRt[i];
        rt.active = true;
        rt.baseModel = loadedModels[i];
        rt.lodModel = SelectModelForLod(rt.baseModel, p.lodIndex);
        rt.skeleton = rt.baseModel->GetSkeleton();
        if (p.role == ScenePartRole::Attached) {
            attachedIdx = scast<int>(i);
        }
        if (rt.skeleton) {
            PoseEvalOptions bopts;
            bopts.partitionMode = AnimPartitionMode::AutoEngine;
            bopts.evalDrivenBones = false;
            if (effOpts.applyBaseFacePose && !useBakedFrame) {
                const size_t defFace = rt.baseModel->GetDefaultFaceIdleMotionIdx();
                if (defFace != kInvalidValue) {
                    rt.baseFaceMotion = rt.baseModel->GetMotion(defFace);
                    bopts.baseFaceMotion = rt.baseFaceMotion;
                }
            }
            MetroPoseEvaluator::EvaluatePose(rt.skeleton, nullptr, 0.0f, bopts, rt.bindPose);
        }
    }

    // 2. Compute bind-pose world matrices & resolve host bones
    for (size_t i = 0; i < spec.parts.size(); ++i) {
        if (!partsRt[i].active) continue;
        const SceneExportPart& p = spec.parts[i];
        PartRuntime& rt = partsRt[i];
        if (i == 0) {
            rt.bindWorldMat = MatIdentity;
            continue;
        }

        rt.hostPartIdx = (!p.attachToPrimary && attachedIdx >= 0 && partsRt[scast<size_t>(attachedIdx)].active)
            ? scast<size_t>(attachedIdx)
            : 0u;
        const PartRuntime& host = partsRt[rt.hostPartIdx];

        if (useBakedFrame || p.anchorKind == SceneAnchorKind::BakedWorld) {
            rt.bindWorldMat = p.bakedWorldMatrix;
            rt.hostBoneIdx = kInvalidValue;
            continue;
        }

        mat4 anchorMat = MatIdentity;
        if (host.active && host.skeleton && host.bindPose.numBones > 0) {
            if (p.anchorKind == SceneAnchorKind::Bone &&
                p.anchorIndex >= 0 && scast<size_t>(p.anchorIndex) < host.bindPose.numBones) {
                rt.hostBoneIdx = scast<size_t>(p.anchorIndex);
                anchorMat = p.useBoneBindInverse ? MatIdentity : host.bindPose.worldPose[rt.hostBoneIdx];
            } else if (p.anchorKind == SceneAnchorKind::Locator &&
                       p.anchorIndex >= 0 && scast<size_t>(p.anchorIndex) < host.bindPose.locatorWorldPose.size()) {
                anchorMat = host.bindPose.locatorWorldPose[scast<size_t>(p.anchorIndex)];
                rt.hostBoneIdx = ResolveLocatorParentBoneIdx(host.skeleton, scast<size_t>(p.anchorIndex));
            } else if (p.anchorKind == SceneAnchorKind::AuxBone &&
                       p.anchorIndex >= 0 && scast<size_t>(p.anchorIndex) < host.bindPose.auxWorldPose.size()) {
                anchorMat = host.bindPose.auxWorldPose[scast<size_t>(p.anchorIndex)];
                rt.hostBoneIdx = ResolveAuxParentBoneIdx(host.skeleton, scast<size_t>(p.anchorIndex));
            }
        }
        if (p.hasLocalMatrix) {
            anchorMat = anchorMat * p.localMatrix;
        }
        rt.bindWorldMat = (rt.hostPartIdx == 0) ? anchorMat : (host.bindWorldMat * anchorMat);
    }

    // 3. Build FBX Skeletons (Smart Rig 3A) when not in CurrentFrameBaked mode
    FbxPose* bindPose = nullptr;
    bool hasAnySkeleton = false;
    if (!useBakedFrame) {
        bindPose = FbxPose::Create(scene, "BindPose");
        bindPose->SetIsBindPose(true);

        for (size_t i = 0; i < spec.parts.size(); ++i) {
            PartRuntime& rt = partsRt[i];
            if (!rt.active) continue;
            const SceneExportPart& p = spec.parts[i];

            if (i == 0) {
                if (rt.skeleton) {
                    const EvaluatedPose* restOv = rt.baseFaceMotion ? &rt.bindPose : nullptr;
                    rt.armatureNode = CreateArmatureSkeleton(
                        scene, "Armature", rt.skeleton, coordScale,
                        effOpts.exportLocatorsAndAux, restOv, usedNodeNames, rt.boneNodes);
                    if (rt.armatureNode) {
                        scene->GetRootNode()->AddChild(rt.armatureNode);
                        rt.ownArmature = true;
                        hasAnySkeleton = true;
                        for (FbxNode* bn : rt.boneNodes) {
                            bindPose->Add(bn, bn->EvaluateGlobalTransform());
                        }
                    }
                }
                continue;
            }

            const PartRuntime& host = partsRt[rt.hostPartIdx];
            FbxNode* hostBoneNode = nullptr;
            if (host.active) {
                if (rt.hostBoneIdx != kInvalidValue && rt.hostBoneIdx < host.boneNodes.size()) {
                    hostBoneNode = host.boneNodes[rt.hostBoneIdx];
                } else if (host.rigidToHostBone) {
                    const PartRuntime& grandHost = partsRt[host.hostPartIdx];
                    if (grandHost.active && host.hostBoneIdx != kInvalidValue && host.hostBoneIdx < grandHost.boneNodes.size()) {
                        hostBoneNode = grandHost.boneNodes[host.hostBoneIdx];
                    }
                }
            }

            const size_t partBoneCount = rt.skeleton ? rt.skeleton->GetNumBones() : 0;

            if (p.anchorKind == SceneAnchorKind::WorldRootCoAnim || hostBoneNode == nullptr) {
                // Independent / Dual-Skeleton HUD companion armature (or un-anchored skinned part)
                if (rt.skeleton && partBoneCount > 0) {
                    const CharString armName = "Armature_" + MakePartPrefix(p, i);
                    const EvaluatedPose* restOv = rt.baseFaceMotion ? &rt.bindPose : nullptr;
                    rt.armatureNode = CreateArmatureSkeleton(
                        scene, armName, rt.skeleton, coordScale,
                        effOpts.exportLocatorsAndAux, restOv, usedNodeNames, rt.boneNodes);
                    if (rt.armatureNode) {
                        vec3 t; quat q;
                        DecomposeMat4TR(rt.bindWorldMat, t, q);
                        rt.armatureNode->LclTranslation.Set(VecToFbx(t, coordScale));
                        rt.armatureNode->LclRotation.Set(QuatToFbxEuler(q));
                        scene->GetRootNode()->AddChild(rt.armatureNode);
                        rt.ownArmature = true;
                        hasAnySkeleton = true;
                        for (FbxNode* bn : rt.boneNodes) {
                            bindPose->Add(bn, bn->EvaluateGlobalTransform());
                        }
                    }
                }
            } else if (spec.smartRigSingleBone && partBoneCount <= 1) {
                // Option 3A Smart Rig: rigid 1-bone/static module binds directly to hostBoneNode -> single clean Armature in Blender!
                rt.rigidToHostBone = true;
            } else if (rt.skeleton && partBoneCount >= 1) {
                // Multi-bone module anchored to hostBoneNode: graft its bone hierarchy under hostBoneNode inside the SAME Armature!
                const CharString prefix = MakePartPrefix(p, i);
                const mat4 hostBoneWorld = host.bindWorldMat * host.bindPose.worldPose[rt.hostBoneIdx];
                const mat4 invHostBoneWorld = glm::inverse(hostBoneWorld);

                rt.boneNodes.reserve(partBoneCount);
                for (size_t b = 0; b < partBoneCount; ++b) {
                    const CharString rawB = rt.skeleton->GetBoneName(b);
                    CharString desired = rawB.empty() ? (prefix + "_bone_" + std::to_string(b)) : rawB;
                    if (usedNodeNames.find(desired) != usedNodeNames.end()) {
                        desired = prefix + "__" + desired;
                    }
                    const CharString uniqueB = AllocUniqueName(desired, usedNodeNames);
                    FbxSkeleton* attr = FbxSkeleton::Create(scene, uniqueB.c_str());
                    attr->SetSkeletonType(FbxSkeleton::eLimbNode);
                    attr->Size.Set(0.03 * coordScale);
                    FbxNode* bn = FbxNode::Create(scene, uniqueB.c_str());
                    bn->SetNodeAttribute(attr);
                    rt.boneNodes.push_back(bn);
                }

                for (size_t b = 0; b < partBoneCount; ++b) {
                    FbxNode* bn = rt.boneNodes[b];
                    const size_t parentIdx = rt.skeleton->GetBoneParentIdx(b);
                    if (parentIdx != MetroBone::InvalidIdx && parentIdx < partBoneCount && parentIdx != b) {
                        bn->LclTranslation.Set(VecToFbx(rt.skeleton->GetBonePosition(b), coordScale));
                        bn->LclRotation.Set(QuatToFbxEuler(rt.skeleton->GetBoneRotation(b)));
                        rt.boneNodes[parentIdx]->AddChild(bn);
                    } else {
                        // Root bone of sub-module: express its bind world transform in hostBoneNode's local space
                        const mat4 modBoneWorld = rt.bindWorldMat * rt.bindPose.worldPose[b];
                        const mat4 relToHost = invHostBoneWorld * modBoneWorld;
                        vec3 t; quat q;
                        DecomposeMat4TR(relToHost, t, q);
                        bn->LclTranslation.Set(VecToFbx(t, coordScale));
                        bn->LclRotation.Set(QuatToFbxEuler(q));
                        hostBoneNode->AddChild(bn);
                    }
                }
                rt.mergedIntoHostArmature = true;
                hasAnySkeleton = true;
                for (FbxNode* bn : rt.boneNodes) {
                    bindPose->Add(bn, bn->EvaluateGlobalTransform());
                }
            }
        }
    }

    // 4. Emit Meshes + Materials + Skin Deformers
    size_t exportedMeshCount = 0;
    for (size_t pi = 0; pi < spec.parts.size(); ++pi) {
        const PartRuntime& rt = partsRt[pi];
        if (!rt.active || !rt.lodModel) continue;
        const SceneExportPart& part = spec.parts[pi];
        const size_t numBones = rt.skeleton ? rt.skeleton->GetNumBones() : 0;
        const CharString prefix = MakePartPrefix(part, pi);

        const EvaluatedPose* bakePose = nullptr;
        if (useBakedFrame && part.hasBakedPose && part.bakedPose.numBones > 0) {
            bakePose = &part.bakedPose;
        } else if (!useBakedFrame && rt.baseFaceMotion && rt.bindPose.numBones > 0) {
            bakePose = &rt.bindPose;
        }

        const mat4 worldMat = rt.bindWorldMat;
        const mat3 worldRotMat(worldMat);

        for (size_t mi = 0; mi < rt.lodModel->GetNumMeshes(); ++mi) {
            const MetroMesh* rawMesh = rt.lodModel->GetMesh(mi);
            if (!rawMesh) continue;
            if (effOpts.excludeCollision && rawMesh->isCollision) continue;

            FilteredMeshData fm;
            if (!BuildFilteredMesh(rawMesh, numBones, spec.respectHiddenBones,
                                   part.hasHiddenBones ? part.hiddenBonesMask : nullptr,
                                   part.hiddenBoneCount, fm)) {
                continue;
            }

            const CharString rawTex = (!rawMesh->materials.empty()) ? rawMesh->materials[0] : CharString();
            const CharString shader = (rawMesh->materials.size() > 1) ? rawMesh->materials[1] : CharString();
            const ResolvedModelMaterial rm = ResolveModelMaterial(rawTex, shader, effOpts);
            FbxMatEntry& matEntry = GetOrCreateFbxMaterial(mgr, modelFolder, effOpts, rm, fbxMaterials, usedMatNames);

            const CharString suffix = SanitizeExportIdentifier(matEntry.uniqueName, "part");
            const CharString desiredMesh = prefix.empty()
                ? (CharString("mesh_") + std::to_string(mi) + "_" + suffix)
                : (prefix + "_mesh_" + std::to_string(mi) + "_" + suffix);
            const CharString meshName = AllocUniqueName(desiredMesh, usedNodeNames);

            FbxMesh* fbxMesh = FbxMesh::Create(scene, meshName.c_str());
            fbxMesh->InitControlPoints(scast<int>(fm.vertices.size()));
            FbxVector4* ptrCtrl = fbxMesh->GetControlPoints();

            FbxGeometryElementNormal* normEl = fbxMesh->CreateElementNormal();
            normEl->SetMappingMode(FbxGeometryElement::eByControlPoint);
            normEl->SetReferenceMode(FbxGeometryElement::eDirect);

            FbxGeometryElementUV* uvEl = fbxMesh->CreateElementUV("uv0");
            uvEl->SetMappingMode(FbxGeometryElement::eByControlPoint);
            uvEl->SetReferenceMode(FbxGeometryElement::eDirect);

            FbxGeometryElementVertexColor* vaoEl = nullptr;
            if (effOpts.exportUv1AndVao) {
                vaoEl = fbxMesh->CreateElementVertexColor();
                vaoEl->SetName("VAO");
                vaoEl->SetMappingMode(FbxGeometryElement::eByControlPoint);
                vaoEl->SetReferenceMode(FbxGeometryElement::eDirect);
            }

            FbxGeometryElementMaterial* matEl = fbxMesh->CreateElementMaterial();
            matEl->SetMappingMode(FbxGeometryElement::eAllSame);
            matEl->SetReferenceMode(FbxGeometryElement::eIndexToDirect);
            matEl->GetIndexArray().Add(0);

            bool hasNonZeroUv1 = false;
            if (effOpts.exportUv1AndVao && fm.hasUv1) {
                for (const MetroVertex& v : fm.vertices) {
                    if (std::fabs(v.uv1.x) > 1e-5f || std::fabs(v.uv1.y) > 1e-5f) {
                        hasNonZeroUv1 = true;
                        break;
                    }
                }
            }
            FbxGeometryElementUV* uv1El = nullptr;
            if (effOpts.exportUv1AndVao && fm.hasUv1 && hasNonZeroUv1) {
                uv1El = fbxMesh->CreateElementUV("uv1");
                uv1El->SetMappingMode(FbxGeometryElement::eByControlPoint);
                uv1El->SetReferenceMode(FbxGeometryElement::eDirect);
            }

            const bool applyBakeSkin = (bakePose != nullptr && fm.skinned);
            for (const MetroVertex& v : fm.vertices) {
                vec3 pos = v.pos;
                vec3 nrm(v.normal.x, v.normal.y, v.normal.z);
                if (applyBakeSkin) {
                    size_t sbones[4];
                    float sweights[4];
                    const size_t cnt = ExtractNormWeights(v, bakePose->numBones, sbones, sweights);
                    if (cnt > 0) {
                        vec3 sp(0.0f), sn(0.0f);
                        for (size_t k = 0; k < cnt; ++k) {
                            const mat4& sm = bakePose->skinMatrices[sbones[k]];
                            sp += vec3(sm * vec4(v.pos, 1.0f)) * sweights[k];
                            sn += (mat3(sm) * nrm) * sweights[k];
                        }
                        pos = sp;
                        nrm = sn;
                    }
                }
                pos = vec3(worldMat * vec4(pos, 1.0f));
                nrm = SafeNormalize3(worldRotMat * nrm);

                *ptrCtrl = VecToFbx(pos, coordScale);
                normEl->GetDirectArray().Add(FbxVector4(nrm.x, nrm.y, nrm.z));
                uvEl->GetDirectArray().Add(FbxVector2(v.uv0.x, 1.0f - v.uv0.y));
                if (uv1El) {
                    uv1El->GetDirectArray().Add(FbxVector2(v.uv1.x, 1.0f - v.uv1.y));
                }
                if (vaoEl) {
                    const double vao = std::clamp(scast<double>(v.normal.w), 0.0, 1.0);
                    const double vxa = fm.hasUv1 ? 1.0 : std::clamp(scast<double>(v.uv1.x), 0.0, 1.0);
                    vaoEl->GetDirectArray().Add(FbxColor(vao, vao, vao, vxa));
                }
                ++ptrCtrl;
            }

            for (const MetroFace& f : fm.faces) {
                fbxMesh->BeginPolygon();
                fbxMesh->AddPolygon(scast<int>(f.c));
                fbxMesh->AddPolygon(scast<int>(f.b));
                fbxMesh->AddPolygon(scast<int>(f.a));
                fbxMesh->EndPolygon();
            }

            FbxNode* meshNode = FbxNode::Create(scene, meshName.c_str());
            meshNode->SetNodeAttribute(fbxMesh);
            scene->GetRootNode()->AddChild(meshNode);
            if (matEntry.material) {
                meshNode->SetShadingMode(FbxNode::eTextureShading);
                meshNode->AddMaterial(matEntry.material);
            }

            // Attach skinning deformer in BindPose / ActiveClipAnim modes
            if (!useBakedFrame && bindPose) {
                FbxAMatrix meshXMat = meshNode->EvaluateGlobalTransform();
                if (rt.rigidToHostBone) {
                    const PartRuntime& host = partsRt[rt.hostPartIdx];
                    FbxNode* hostBoneNode = (rt.hostBoneIdx != kInvalidValue && rt.hostBoneIdx < host.boneNodes.size())
                        ? host.boneNodes[rt.hostBoneIdx]
                        : ((host.rigidToHostBone && host.hostBoneIdx != kInvalidValue && host.hostBoneIdx < partsRt[host.hostPartIdx].boneNodes.size())
                            ? partsRt[host.hostPartIdx].boneNodes[host.hostBoneIdx]
                            : nullptr);
                    if (hostBoneNode) {
                        FbxSkin* skin = FbxSkin::Create(scene, "");
                        FbxCluster* cluster = FbxCluster::Create(scene, "");
                        cluster->SetLink(hostBoneNode);
                        cluster->SetLinkMode(FbxCluster::eTotalOne);
                        for (size_t vi = 0; vi < fm.vertices.size(); ++vi) {
                            cluster->AddControlPointIndex(scast<int>(vi), 1.0);
                        }
                        cluster->SetTransformMatrix(meshXMat);
                        cluster->SetTransformLinkMatrix(hostBoneNode->EvaluateGlobalTransform());
                        skin->AddCluster(cluster);
                        fbxMesh->AddDeformer(skin);
                        bindPose->Add(meshNode, meshXMat);
                    }
                } else if (fm.skinned && !rt.boneNodes.empty()) {
                    struct Cl { MyArray<int> idxs; MyArray<double> wts; };
                    MyArray<Cl> clusters(rt.boneNodes.size());
                    for (size_t vi = 0; vi < fm.vertices.size(); ++vi) {
                        size_t sbones[4];
                        float sweights[4];
                        const size_t cnt = ExtractNormWeights(fm.vertices[vi], rt.boneNodes.size(), sbones, sweights);
                        for (size_t k = 0; k < cnt; ++k) {
                            clusters[sbones[k]].idxs.push_back(scast<int>(vi));
                            clusters[sbones[k]].wts.push_back(scast<double>(sweights[k]));
                        }
                    }
                    FbxSkin* skin = FbxSkin::Create(scene, "");
                    size_t added = 0;
                    for (size_t b = 0; b < clusters.size(); ++b) {
                        if (clusters[b].idxs.empty()) continue;
                        FbxCluster* fc = FbxCluster::Create(scene, "");
                        FbxNode* link = rt.boneNodes[b];
                        fc->SetLink(link);
                        fc->SetLinkMode(FbxCluster::eTotalOne);
                        for (size_t j = 0; j < clusters[b].idxs.size(); ++j) {
                            fc->AddControlPointIndex(clusters[b].idxs[j], clusters[b].wts[j]);
                        }
                        fc->SetTransformMatrix(meshXMat);
                        fc->SetTransformLinkMatrix(link->EvaluateGlobalTransform());
                        skin->AddCluster(fc);
                        ++added;
                    }
                    if (added > 0) {
                        fbxMesh->AddDeformer(skin);
                        bindPose->Add(meshNode, meshXMat);
                    } else {
                        skin->Destroy();
                    }
                }
            }

            ++exportedMeshCount;
        }
    }

    if (exportedMeshCount == 0) {
        mgr->Destroy();
        outError = "No visible meshes to export in scene";
        return false;
    }

    if (bindPose && hasAnySkeleton) {
        scene->AddPose(bindPose);
    }

    // 5. Optional synchronized active clip + Stage 4 pose layers + FaceFX across Primary & Companion Armature(s)
    bool wroteAnimation = false;
    FbxTime::EMode sceneTimeMode = FbxTime::eFrames30;
    if (exportAnimClip && hasAnySkeleton) {
        AnimLayerExportConfig primLayerCfg = spec.primaryAnimLayers;
        MetroFaceFX localPrimFaceFX;
        const MetroFaceFX* activePrimFaceFX = spec.runtimePrimaryFaceFX;
        if (primLayerCfg.enableFaceFX && !partsRt.empty() && partsRt[0].skeleton) {
            if (!activePrimFaceFX || !activePrimFaceFX->IsLoaded()) {
                bool loadedFx = false;
                if (!primLayerCfg.faceFxActorVfsPath.empty()) {
                    const MyHandle hFx = MetroFileSystem::Get().FindFile(primLayerCfg.faceFxActorVfsPath);
                    if (hFx != kInvalidHandle) {
                        MemStream stFx = MetroFileSystem::Get().OpenFileStream(hFx);
                        if (stFx && localPrimFaceFX.LoadFromData(stFx, primLayerCfg.faceFxActorVfsPath)) {
                            localPrimFaceFX.BindToSkeleton(partsRt[0].skeleton);
                            loadedFx = true;
                        }
                    }
                }
                if (!loadedFx) {
                    loadedFx = MetroFaceFX::FindAndLoadForSkeleton(partsRt[0].skeleton, localPrimFaceFX, primLayerCfg.faceFxLang);
                }
                if (loadedFx) {
                    activePrimFaceFX = &localPrimFaceFX;
                }
            }
            if (activePrimFaceFX && activePrimFaceFX->IsLoaded() &&
                primLayerCfg.faceFxAnimIdx < 0 && !primLayerCfg.faceFxAnimName.empty()) {
                primLayerCfg.faceFxAnimIdx = activePrimFaceFX->FindAnim(primLayerCfg.faceFxAnimName);
            }
        }
        const bool primHasFaceFX = (primLayerCfg.enableFaceFX && activePrimFaceFX && activePrimFaceFX->IsLoaded() &&
                                    primLayerCfg.faceFxAnimIdx >= 0 &&
                                    scast<size_t>(primLayerCfg.faceFxAnimIdx) < activePrimFaceFX->GetNumAnims());

        double maxDuration = 0.0;
        if (primHasFaceFX) {
            const FaceFXAnimInfo& fxi = activePrimFaceFX->GetAnimInfo(scast<size_t>(primLayerCfg.faceFxAnimIdx));
            maxDuration = (std::max)(maxDuration, (std::max)(1.0 / 30.0, scast<double>(fxi.endTime - fxi.startTime)));
        }

        MyArray<const MetroMotion*> partMotions(spec.parts.size(), nullptr);
        for (size_t i = 0; i < spec.parts.size(); ++i) {
            PartRuntime& rt = partsRt[i];
            if (!rt.active || !rt.ownArmature || !rt.baseModel || rt.boneNodes.empty()) continue;
            const CharString& mname = (i == 0 && !spec.primaryMotionName.empty())
                ? spec.primaryMotionName
                : spec.parts[i].activeMotionName;
            if (!mname.empty()) {
                const size_t midx = rt.baseModel->FindMotionByName(mname);
                if (midx != kInvalidValue) {
                    const size_t effIdx = (i == 0 && primLayerCfg.applyChunk34Subst)
                        ? rt.baseModel->ResolveMotionSubstIndex(midx)
                        : midx;
                    partMotions[i] = rt.baseModel->GetMotion(effIdx);
                    if (partMotions[i]) {
                        maxDuration = (std::max)(maxDuration, scast<double>(partMotions[i]->GetMotionTimeInSeconds()));
                    }
                }
            }
        }

        if (maxDuration > 0.0) {
            const double sampleFps = primHasFaceFX
                ? ((primLayerCfg.sampleFps >= 59.0) ? 60.0 : 30.0)
                : scast<double>(MetroMotion::kFrameRate);
            sceneTimeMode = (sampleFps >= 59.0) ? FbxTime::eFrames60 : FbxTime::eFrames30;

            CharString stackName = !spec.primaryMotionName.empty() ? spec.primaryMotionName : CharString();
            if (primHasFaceFX) {
                const FaceFXAnimInfo& fxi = activePrimFaceFX->GetAnimInfo(scast<size_t>(primLayerCfg.faceFxAnimIdx));
                if (!fxi.animName.empty()) {
                    stackName = stackName.empty() ? fxi.animName : (stackName + "+" + fxi.animName);
                }
            }
            if (stackName.empty()) stackName = "ViewportSceneClip";

            FbxAnimStack* animStack = FbxAnimStack::Create(scene, stackName.c_str());
            FbxAnimLayer* animLayer = FbxAnimLayer::Create(mgr, "Base_Layer");
            animStack->AddMember(animLayer);

            FbxTime tStart, tStop;
            tStart.SetGlobalTimeMode(sceneTimeMode);
            tStop.SetGlobalTimeMode(sceneTimeMode);
            tStart.SetSecondDouble(0.0);
            tStop.SetSecondDouble(maxDuration);
            FbxTimeSpan span;
            span.Set(tStart, tStop);
            animStack->SetLocalTimeSpan(span);

            for (size_t i = 0; i < spec.parts.size(); ++i) {
                if (!partsRt[i].skeleton || partsRt[i].boneNodes.empty()) continue;
                const bool isPrimary = (i == 0);
                if (!partMotions[i] && !(isPrimary && primHasFaceFX)) continue;

                AnimLayerExportConfig partCfg;
                if (isPrimary) {
                    partCfg = primLayerCfg;
                } else {
                    // Companion HUD/attached armature inherits HUD Delta Auto-Base, Aux Overlay, Driven Bones & Partition
                    partCfg.partitionMode = primLayerCfg.partitionMode;
                    partCfg.explicitPartitionIdx = -1;
                    partCfg.rootMotionMode = RootMotionMode::RawInPlace;
                    partCfg.evalDrivenBones = primLayerCfg.evalDrivenBones;
                    partCfg.applyBaseFacePose = effOpts.applyBaseFacePose;
                    partCfg.hudDeltaAutoBase = primLayerCfg.hudDeltaAutoBase;
                    partCfg.applyWeaponAuxOverlay = primLayerCfg.applyWeaponAuxOverlay;
                    partCfg.enableFaceFX = false;
                }

                AppendAnimCurvesToLayer(animLayer,
                                        partsRt[i].baseModel,
                                        partsRt[i].skeleton,
                                        partMotions[i],
                                        coordScale,
                                        partsRt[i].baseFaceMotion,
                                        partCfg,
                                        isPrimary ? activePrimFaceFX : nullptr,
                                        &partsRt[i].bindPose,
                                        partsRt[i].boneNodes,
                                        maxDuration,
                                        sampleFps,
                                        sceneTimeMode);
                wroteAnimation = true;
            }
        }
    }

    FbxGlobalSettings& gs = scene->GetGlobalSettings();
    gs.SetAxisSystem(FbxAxisSystem(FbxAxisSystem::eOpenGL));
    gs.SetOriginalUpAxis(FbxAxisSystem(FbxAxisSystem::eOpenGL));
    gs.SetTimeMode(sceneTimeMode);
    const FbxSystemUnit sysUnit = (effOpts.scaleMode == ModelScaleMode::Meters) ? FbxSystemUnit::m : FbxSystemUnit::cm;
    gs.SetSystemUnit(sysUnit);
    gs.SetOriginalSystemUnit(sysUnit);

    struct SceneFbxProgCtx {
        const std::atomic<bool>* cancelFlag = nullptr;
        bool*                    outCancelled = nullptr;
        bool                     cancelledLocally = false;
    };
    auto sceneFbxProgCb = [](void* pArgs, float, const char*) -> bool {
        SceneFbxProgCtx* ctx = scast<SceneFbxProgCtx*>(pArgs);
        if (ctx && ctx->cancelFlag && ctx->cancelFlag->load(std::memory_order_relaxed)) {
            ctx->cancelledLocally = true;
            if (ctx->outCancelled) *ctx->outCancelled = true;
            return false;
        }
        return true;
    };
    if (effOpts.cancelFlag && effOpts.cancelFlag->load(std::memory_order_relaxed)) {
        if (effOpts.outCancelled) *effOpts.outCancelled = true;
        mgr->Destroy();
        return false;
    }

    FbxExporter* exp = FbxExporter::Create(mgr, "");
    const int format = mgr->GetIOPluginRegistry()->GetNativeWriterFormat();
    exp->SetFileExportVersion(FBX_2014_00_COMPATIBLE);
    SceneFbxProgCtx progCtx{ effOpts.cancelFlag, effOpts.outCancelled, false };
    if (effOpts.cancelFlag) {
        exp->SetProgressCallback(sceneFbxProgCb, &progCtx);
    }
    ios->SetBoolProp(EXP_FBX_MATERIAL, true);
    ios->SetBoolProp(EXP_FBX_TEXTURE, true);
    ios->SetBoolProp(EXP_FBX_EMBEDDED, false);
    ios->SetBoolProp(EXP_FBX_SHAPE, true);
    ios->SetBoolProp(EXP_FBX_GOBO, true);
    ios->SetBoolProp(EXP_FBX_MODEL, true);
    ios->SetBoolProp(EXP_FBX_ANIMATION, hasAnySkeleton || wroteAnimation);
    ios->SetBoolProp(EXP_FBX_GLOBAL_SETTINGS, true);

    bool ok = false;
    if (exp->Initialize(filePath.u8string().c_str(), format, ios)) {
        ok = exp->Export(scene);
    } else {
        outError = CharString("FBX exporter initialize failed: ") + exp->GetStatus().GetErrorString();
    }
    exp->Destroy(true);
    mgr->Destroy();
    if (progCtx.cancelledLocally || (effOpts.cancelFlag && effOpts.cancelFlag->load(std::memory_order_relaxed))) {
        if (effOpts.outCancelled) *effOpts.outCancelled = true;
        std::error_code rmEc;
        fs::remove(filePath, rmEc);
        return false;
    }
    return ok;
}

} // namespace

bool ExportViewportSceneGeometry(const SceneExportSpec& spec,
                                 const MyArray<MetroModel*>& loadedModels,
                                 const ModelExportOptions& baseModelOpts,
                                 const bool saveAsObj,
                                 const fs::path& outPath,
                                 CharString& outError) {
    if (spec.parts.empty() || loadedModels.size() != spec.parts.size()) {
        outError = "Invalid scene specification or mismatched model array";
        return false;
    }

    // Compute combined sharedOpaqueAlphaKeys across ALL enabled models in the scene if caller didn't supply them
    MyArray<CharString> localSharedKeys;
    ModelExportOptions effOpts = baseModelOpts;
    if (!effOpts.sharedOpaqueAlphaTexKeys) {
        MyArray<CharString> combinedOpaque;
        MyArray<CharString> combinedAlpha;
        for (size_t i = 0; i < spec.parts.size(); ++i) {
            if (!spec.parts[i].enabled || !loadedModels[i]) continue;
            const MetroModel* activeMdl = SelectModelForLod(loadedModels[i], spec.parts[i].lodIndex);
            if (!activeMdl) continue;
            for (size_t m = 0; m < activeMdl->GetNumMeshes(); ++m) {
                const MetroMesh* mesh = activeMdl->GetMesh(m);
                if (!mesh || mesh->materials.empty()) continue;
                if (effOpts.excludeCollision && mesh->isCollision) continue;
                CharString effTex = mesh->materials[0];
                if (effOpts.textureVariantOverrides && !effOpts.textureVariantOverrides->empty()) {
                    const CharString normRaw = TextureMipResolver::NormalizeTextureKey(effTex);
                    const auto oit = effOpts.textureVariantOverrides->find(normRaw);
                    if (oit != effOpts.textureVariantOverrides->end() && !oit->second.empty()) {
                        effTex = oit->second;
                    }
                }
                const CharString shader = (mesh->materials.size() > 1) ? mesh->materials[1] : CharString();
                const MetroShaderMaterialClass cls = MetroModel::ClassifyShaderMaterial(shader, effTex);
                if (cls.isEyeAdd) continue;
                const CharString norm = TextureMipResolver::NormalizeTextureKey(effTex);
                if (norm.empty()) continue;
                if (ShaderUsesDiffuseAlpha(cls)) {
                    if (std::find(combinedAlpha.begin(), combinedAlpha.end(), norm) == combinedAlpha.end())
                        combinedAlpha.push_back(norm);
                } else {
                    if (std::find(combinedOpaque.begin(), combinedOpaque.end(), norm) == combinedOpaque.end())
                        combinedOpaque.push_back(norm);
                }
            }
        }
        for (const CharString& k : combinedOpaque) {
            if (std::find(combinedAlpha.begin(), combinedAlpha.end(), k) != combinedAlpha.end()) {
                localSharedKeys.push_back(k);
            }
        }
        effOpts.sharedOpaqueAlphaTexKeys = &localSharedKeys;
    }

    if (saveAsObj) {
        return ExportSceneAsOBJ(spec, loadedModels, effOpts, outPath, outError);
    }
    return ExportSceneAsFBX(spec, loadedModels, effOpts, outPath, outError);
}

} // namespace mex
