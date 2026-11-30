#include "metro/ModelExportOptions.h"
#include "metro/MetroFileSystem.h"
#include "metro/MetroModel.h"
#include "metro/MetroTexturesDatabase.h"
#include "metro/TextureMipPolicy.h"
#include <algorithm>
#include <cctype>

namespace mex {

static CharString ToLowerAsciiLocal(const CharString& s) {
    CharString out = s;
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return scast<char>(std::tolower(c));
    });
    return out;
}

static CharString EnsureLeadingDotExt(const CharString& ext) {
    if (ext.empty()) {
        return ".tga";
    }
    if (ext[0] == '.') {
        return ext;
    }
    return "." + ext;
}

float GetModelObjScale(const ModelScaleMode mode) {
    switch (mode) {
        case ModelScaleMode::Centimeters: return 100.0f;
        case ModelScaleMode::Meters:
        case ModelScaleMode::Legacy10x:
        default:                          return 1.0f;
    }
}

double GetModelFbxCoordScale(const ModelScaleMode mode) {
    switch (mode) {
        case ModelScaleMode::Meters:      return 1.0;
        case ModelScaleMode::Centimeters: return 100.0;
        case ModelScaleMode::Legacy10x:
        default:                          return 10.0;
    }
}

CharString SanitizeExportIdentifier(const CharString& raw, const CharString& fallback) {
    CharString out;
    out.reserve(raw.size());
    bool prevUnderscore = false;
    for (unsigned char ch : raw) {
        if (std::isalnum(ch) || ch == '_') {
            out.push_back(scast<char>(ch));
            prevUnderscore = (ch == '_');
        } else if (ch == '-' || ch == '.') {
            out.push_back(scast<char>(ch));
            prevUnderscore = false;
        } else {
            if (!out.empty() && !prevUnderscore) {
                out.push_back('_');
                prevUnderscore = true;
            }
        }
    }
    while (!out.empty() && out.back() == '_') {
        out.pop_back();
    }
    if (out.empty()) {
        return fallback;
    }
    if (std::isdigit(scast<unsigned char>(out.front()))) {
        out = "_" + out;
    }
    return out;
}

static CharString ResolveCanonicalSourceName(const CharString& texName, bool& outExistsInVfs, bool& outVfsChecked) {
    outExistsInVfs = false;
    outVfsChecked = false;
    if (texName.empty()) {
        return CharString();
    }

    const MetroTexturesDatabase& texDb = MetroTexturesDatabase::Get();
    const MetroFileSystem& mfs = MetroFileSystem::Get();
    if (!mfs.Empty()) {
        outVfsChecked = true;
        const TextureTierInventory inv = TextureMipResolver::ProbeInventory(mfs, texName);
        if (inv.existsInVfs && !inv.sourceName.empty()) {
            outExistsInVfs = true;
            return inv.sourceName;
        }
        return texDb.GetSourceName(texName);
    }

    const CharString src = texDb.GetSourceName(texName);
    return src.empty() ? texName : src;
}

static CharString ExtractStemFromTexturePath(const CharString& texPath) {
    if (texPath.empty()) {
        return CharString();
    }
    CharString norm = texPath;
    std::replace(norm.begin(), norm.end(), '\\', '/');
    return fs::path(norm).filename().u8string();
}

bool ShaderIsFxAdditive(const MetroShaderMaterialClass& cls) {
    if (cls.isEyeAdd) {
        return false;
    }
    return (cls.alphaMode == 5 || cls.alphaMode == 9 ||
            (cls.alphaMode >= 11 && cls.alphaMode <= 15) ||
            cls.alphaMode == 17);
}

bool ShaderIsFxAlphaBlend(const MetroShaderMaterialClass& cls) {
    return (cls.alphaMode == 16 || cls.alphaMode == 18);
}

bool ShaderUsesDiffuseAlpha(const MetroShaderMaterialClass& cls) {
    if (cls.isEyeAdd) {
        return false;
    }
    if (cls.alphaMode == 1 || cls.alphaMode == 2 || cls.alphaMode == 3 ||
        cls.alphaMode == 4 || cls.alphaMode == 19) {
        return true;
    }
    if (cls.alphaMode == 6 && cls.opacity < 0.99f) {
        return true;
    }
    return ShaderIsFxAdditive(cls) || ShaderIsFxAlphaBlend(cls);
}

bool ShaderIsPureOpaque(const MetroShaderMaterialClass& cls) {
    if (cls.isEyeAdd) {
        return false;
    }
    return !ShaderUsesDiffuseAlpha(cls);
}

CharString MakeEyeCorneaFileName(const CharString& ext) {
    return CharString("act_eyeball_cornea") + EnsureLeadingDotExt(ext);
}

CharString MakeAlphaVariantFileName(const CharString& diffuseFile) {
    if (diffuseFile.empty()) {
        return diffuseFile;
    }
    const size_t dotPos = diffuseFile.find_last_of('.');
    if (dotPos == CharString::npos) {
        return diffuseFile + "_alpha";
    }
    return diffuseFile.substr(0, dotPos) + "_alpha" + diffuseFile.substr(dotPos);
}

void CollectSharedOpaqueAlphaTextureKeys(const MetroModel* model,
                                         const bool excludeCollision,
                                         const bool includeLods,
                                         MyArray<CharString>& outSharedKeys) {
    outSharedKeys.clear();
    if (!model) {
        return;
    }

    struct UsageFlags {
        bool opaque = false;
        bool alpha  = false;
    };
    MyDict<CharString, UsageFlags> usageMap;

    auto scanModel = [&](const MetroModel* m) {
        if (!m) return;
        const size_t n = m->GetNumMeshes();
        for (size_t i = 0; i < n; ++i) {
            const MetroMesh* mesh = m->GetMesh(i);
            if (!mesh || mesh->materials.empty()) continue;
            if (excludeCollision && mesh->isCollision) continue;
            const CharString& rawTex = mesh->materials[0];
            if (rawTex.empty()) continue;
            const CharString shader = (mesh->materials.size() > 1) ? mesh->materials[1] : CharString();
            const MetroShaderMaterialClass cls = MetroModel::ClassifyShaderMaterial(shader, rawTex);
            if (cls.isEyeAdd) continue;

            const CharString norm = TextureMipResolver::NormalizeTextureKey(rawTex);
            if (norm.empty()) continue;
            UsageFlags& u = usageMap[norm];
            if (ShaderUsesDiffuseAlpha(cls)) {
                u.alpha = true;
            } else {
                u.opaque = true;
            }
        }
    };

    scanModel(model);
    if (includeLods) {
        if (model->HasLodModel(0)) scanModel(model->GetLodModel(0));
        if (model->HasLodModel(1)) scanModel(model->GetLodModel(1));
    }

    for (const auto& kv : usageMap) {
        if (kv.second.opaque && kv.second.alpha) {
            outSharedKeys.push_back(kv.first);
        }
    }
}

ResolvedModelMaterial ResolveModelMaterial(const CharString& rawTextureName,
                                           const CharString& shaderName,
                                           const ModelExportOptions& opts) {
    ResolvedModelMaterial res;
    const CharString ext = EnsureLeadingDotExt(opts.textureExtension);

    CharString effectiveTexName = rawTextureName;
    if (opts.textureVariantOverrides && !opts.textureVariantOverrides->empty() && !rawTextureName.empty()) {
        const CharString normRaw = TextureMipResolver::NormalizeTextureKey(rawTextureName);
        const auto oit = opts.textureVariantOverrides->find(normRaw);
        if (oit != opts.textureVariantOverrides->end() && !oit->second.empty()) {
            effectiveTexName = oit->second;
        }
    }

    const MetroShaderMaterialClass cls = MetroModel::ClassifyShaderMaterial(shaderName, effectiveTexName);
    res.alphaMode        = cls.alphaMode;
    res.blendMode        = cls.blendMode;
    res.isEyeAdd         = cls.isEyeAdd;
    res.isGasmaskGlass   = cls.isGasmaskGlass;
    res.isGlass          = (cls.alphaMode == 3 || cls.alphaMode == 4);
    res.isFxAdditive     = ShaderIsFxAdditive(cls);
    res.isFxAlphaBlend   = ShaderIsFxAlphaBlend(cls);
    res.usesDiffuseAlpha = ShaderUsesDiffuseAlpha(cls);
    res.opacity          = cls.opacity;

    if (cls.isEyeAdd && opts.linkSynthesizedHelperMaps) {
        res.corneaAlphaFile = MakeEyeCorneaFileName(ext);
    }

    res.materialKey = ToLowerAsciiLocal(effectiveTexName) + "|" + ToLowerAsciiLocal(shaderName);

    const MetroTexturesDatabase& texDb = MetroTexturesDatabase::Get();

    bool diffExists = false;
    bool vfsChecked = false;
    const CharString diffuseSource = ResolveCanonicalSourceName(effectiveTexName, diffExists, vfsChecked);
    CharString diffuseStem = ExtractStemFromTexturePath(diffuseSource.empty() ? effectiveTexName : diffuseSource);
    if (!diffuseStem.empty()) {
        res.diffuseFile = diffuseStem + ext;
        if (res.usesDiffuseAlpha && opts.sharedOpaqueAlphaTexKeys && !opts.sharedOpaqueAlphaTexKeys->empty()) {
            const CharString normKey = TextureMipResolver::NormalizeTextureKey(effectiveTexName);
            if (std::find(opts.sharedOpaqueAlphaTexKeys->begin(), opts.sharedOpaqueAlphaTexKeys->end(), normKey) !=
                opts.sharedOpaqueAlphaTexKeys->end()) {
                res.diffuseFile = MakeAlphaVariantFileName(res.diffuseFile);
            }
        }
    }

    // Build clean, human-readable material name
    CharString shaderLeaf;
    if (!shaderName.empty()) {
        CharString sNorm = shaderName;
        std::replace(sNorm.begin(), sNorm.end(), '\\', '/');
        shaderLeaf = fs::path(sNorm).filename().u8string();
    }
    const CharString cleanDiffStem = SanitizeExportIdentifier(diffuseStem, "material");
    const CharString cleanShaderLeaf = ToLowerAsciiLocal(SanitizeExportIdentifier(shaderLeaf, ""));
    if (!cleanShaderLeaf.empty() && cleanShaderLeaf != "default" && cleanShaderLeaf != "weapon") {
        res.materialName = cleanDiffStem + "__" + cleanShaderLeaf;
    } else {
        res.materialName = cleanDiffStem;
    }

    if (!opts.linkSurfaceSetMaps || effectiveTexName.empty()) {
        return res;
    }

    // 4A gasmask_glass (ui_maska_d_* / act34_maska_d_*) packs 2D crack refraction normals in R/G (B=0) + crack mask in A,
    // without a separate _bump entry in TexturesDatabase. In PBR modes we unpack <stem>_normal.<ext>.
    if (cls.isGasmaskGlass && opts.bumpExportMode != BumpExportMode::RawOnly && !diffuseStem.empty()) {
        res.normalFile = BumpMapConverter::MakeDerivedStem(diffuseStem, DerivedMapRole::Normal) + ext;
        res.isTangentNormal = true;
    }

    if (!texDb.Good() && !texDb.IsReduxMode()) {
        return res;
    }

    const HashString texHash(effectiveTexName);
    const CharString bumpName = texDb.GetBumpName(texHash);
    if (bumpName.empty()) {
        return res;
    }

    bool bumpExists = false;
    bool bumpVfsChecked = false;
    const CharString bumpSource = ResolveCanonicalSourceName(bumpName, bumpExists, bumpVfsChecked);
    const MetroTextureInfo* mtiBump = texDb.GetInfoByName(bumpName);
    if (!mtiBump && !bumpSource.empty() && bumpSource != bumpName) {
        mtiBump = texDb.GetInfoByName(bumpSource);
    }

    // Check native _nm map (Metro Exodus) first
    if (mtiBump && !mtiBump->bump_name.empty()) {
        bool nmExists = false;
        bool nmChecked = false;
        const CharString nmSource = ResolveCanonicalSourceName(mtiBump->bump_name, nmExists, nmChecked);
        if (!nmChecked || nmExists) {
            const CharString nmStem = ExtractStemFromTexturePath(nmSource.empty() ? mtiBump->bump_name : nmSource);
            if (!nmStem.empty()) {
                res.normalFile = nmStem + ext;
                res.isTangentNormal = true;
            }
        }
    }

    // If VFS is loaded and the bump texture itself does not exist, avoid creating dangling links
    if (bumpVfsChecked && !bumpExists) {
        return res;
    }

    const CharString bumpStem = ExtractStemFromTexturePath(bumpSource.empty() ? bumpName : bumpSource);
    if (bumpStem.empty()) {
        return res;
    }

    const bool isPacked4ABump = BumpMapConverter::LooksLikeBumpNameOrMetadata(
        bumpSource.empty() ? bumpName : bumpSource,
        mtiBump,
        true
    );

    if (!isPacked4ABump) {
        // Already a tangent-space normal map (_nm or TextureType::Normalmap*)
        if (res.normalFile.empty()) {
            res.normalFile = bumpStem + ext;
            res.isTangentNormal = true;
        }
        return res;
    }

    // Metro 2033 / LL Redux 4A packed _bump (R=scurve, G=gloss, B=0, A=height)
    if (opts.bumpExportMode == BumpExportMode::RawOnly) {
        if (res.normalFile.empty()) {
            res.rawBumpFile = bumpStem + ext;
            res.isTangentNormal = false;
        }
        return res;
    }

    // Stage 1 converts packed 4A _bump into <cleanStem>_normal + optional PBR maps
    const CharString cleanBase = BumpMapConverter::StripBumpSuffix(bumpStem);
    if (res.normalFile.empty()) {
        res.normalFile = BumpMapConverter::MakeDerivedStem(cleanBase, DerivedMapRole::Normal) + ext;
        res.isTangentNormal = true;
    }

    if (opts.bumpExportMode == BumpExportMode::NormalAndPbr ||
        opts.bumpExportMode == BumpExportMode::NormalPbrAndRaw) {
        if (opts.pbrExportRoughness) {
            res.roughnessFile = BumpMapConverter::MakeDerivedStem(cleanBase, DerivedMapRole::Roughness) + ext;
        }
        if (opts.pbrExportSpecular) {
            res.specularFile = BumpMapConverter::MakeDerivedStem(cleanBase, DerivedMapRole::Specular) + ext;
        }
        if (opts.pbrExportHeight) {
            res.heightFile = BumpMapConverter::MakeDerivedStem(cleanBase, DerivedMapRole::Height) + ext;
        }
    }

    if (opts.bumpExportMode == BumpExportMode::NormalPbrAndRaw) {
        res.rawBumpFile = BumpMapConverter::MakeDerivedStem(cleanBase, DerivedMapRole::RawBump) + ext;
    }

    return res;
}

} // namespace mex
