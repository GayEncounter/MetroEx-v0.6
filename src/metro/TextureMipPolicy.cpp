#include "metro/TextureMipPolicy.h"
#include "metro/MetroFileSystem.h"
#include "metro/MetroTexturesDatabase.h"
#include "metro/MetroTexture.h"

#include <algorithm>
#include <cctype>

namespace mex {

namespace {

static CharString ToLowerSlashNormalized(const CharString& s) {
    CharString out = s;
    for (char& c : out) {
        if (c == '/') c = '\\';
        else c = scast<char>(std::tolower(scast<unsigned char>(c)));
    }
    return out;
}

static void AddUniqueTier(MyArray<TextureVfsTier>& tiers, const TextureVfsTier& t) {
    if (t.dim == 0) return;
    for (auto& existing : tiers) {
        if (existing.dim == t.dim) {
            // Prefer native VFS file over synthetic sub-mip entry
            if (!existing.isNativeVfsFile && t.isNativeVfsFile) {
                existing = t;
            }
            return;
        }
    }
    tiers.push_back(t);
}

static size_t ReadDdsDimensionsQuick(const MetroFileSystem& mfs, const MyHandle file, size_t& outNumMips) {
    outNumMips = 1;
    MemStream st = mfs.OpenFileStream(file);
    if (!st || st.Remains() < 32) {
        return 0;
    }
    const uint8_t* ptr = st.GetDataAtCursor();
    // "DDS " magic = 0x20534444
    if (ptr[0] != 'D' || ptr[1] != 'D' || ptr[2] != 'S' || ptr[3] != ' ') {
        return 0;
    }
    // DDS_HEADER: dwHeight @ +12, dwWidth @ +16, dwMipMapCount @ +28 (after 4-byte magic)
    const uint32_t h = *rcast<const uint32_t*>(ptr + 12);
    const uint32_t w = *rcast<const uint32_t*>(ptr + 16);
    const uint32_t mips = *rcast<const uint32_t*>(ptr + 28);
    outNumMips = (mips > 1) ? scast<size_t>(mips) : 1;
    return (std::max<size_t>)(scast<size_t>(w), scast<size_t>(h));
}

} // namespace

bool TextureTierInventory::HasTier(const size_t dim) const {
    return this->FindTier(dim) != nullptr;
}

bool TextureTierInventory::HasNativeTier(const size_t dim) const {
    const TextureVfsTier* t = this->FindTier(dim);
    return t != nullptr && t->isNativeVfsFile;
}

const TextureVfsTier* TextureTierInventory::FindTier(const size_t dim) const {
    for (const auto& t : tiers) {
        if (t.dim == dim) return &t;
    }
    return nullptr;
}

CharString TextureTierInventory::FormatNativeTiersLabel() const {
    if (!existsInVfs || tiers.empty()) {
        return "-";
    }
    MyArray<size_t> nativeDims;
    for (const auto& t : tiers) {
        if (t.isNativeVfsFile) {
            nativeDims.push_back(t.dim);
        }
    }
    std::sort(nativeDims.begin(), nativeDims.end());
    CharString out;
    for (size_t i = 0; i < nativeDims.size(); ++i) {
        if (i > 0) out += " / ";
        out += std::to_string(nativeDims[i]);
    }
    if (isDds) {
        out += " (DDS)";
    }
    return out;
}

void TextureMipPolicy::SetOverride(const CharString& textureName, const size_t dim) {
    const CharString key = TextureMipResolver::NormalizeTextureKey(textureName);
    if (key.empty()) return;
    if (dim == 0) {
        perTextureOverrides.erase(key);
    } else {
        perTextureOverrides[key] = dim;
    }
}

size_t TextureMipPolicy::GetOverride(const CharString& textureName) const {
    const CharString key = TextureMipResolver::NormalizeTextureKey(textureName);
    auto it = perTextureOverrides.find(key);
    return (it != perTextureOverrides.end()) ? it->second : 0;
}

void TextureMipPolicy::SetTextureVariant(const CharString& originalTex, const CharString& overrideTex) {
    const CharString key = TextureMipResolver::NormalizeTextureKey(originalTex);
    if (key.empty()) return;
    const CharString val = TextureMipResolver::NormalizeTextureKey(overrideTex);
    if (val.empty() || val == key) {
        textureVariantOverrides.erase(key);
    } else {
        textureVariantOverrides[key] = val;
    }
}

CharString TextureMipPolicy::GetTextureVariant(const CharString& originalTex) const {
    const CharString key = TextureMipResolver::NormalizeTextureKey(originalTex);
    auto it = textureVariantOverrides.find(key);
    return (it != textureVariantOverrides.end()) ? it->second : CharString();
}

CharString TextureMipPolicy::ResolveTextureName(const CharString& originalTex) const {
    if (textureVariantOverrides.empty() || originalTex.empty()) {
        return originalTex;
    }
    const CharString key = TextureMipResolver::NormalizeTextureKey(originalTex);
    auto it = textureVariantOverrides.find(key);
    return (it != textureVariantOverrides.end() && !it->second.empty()) ? it->second : originalTex;
}

void TextureMipPolicy::ClearOverrides() {
    perTextureOverrides.clear();
    textureVariantOverrides.clear();
}

CharString TextureMipResolver::NormalizeTextureKey(const CharString& textureName) {
    return ToLowerSlashNormalized(textureName);
}

size_t TextureMipResolver::ComputeMipOffset(const size_t highDim, const size_t lowDim) {
    if (highDim == 0 || lowDim == 0 || lowDim >= highDim) {
        return 0;
    }
    size_t offset = 0;
    size_t d = highDim;
    while (d > lowDim && offset < 14) {
        d >>= 1;
        ++offset;
    }
    return offset;
}

TextureTierInventory TextureMipResolver::ProbeInventory(const MetroFileSystem& mfs, const CharString& textureName) {
    TextureTierInventory inv;
    inv.logicalName = textureName;
    if (textureName.empty() || mfs.Empty()) {
        return inv;
    }

    const CharString resolvedSrc = MetroTexturesDatabase::Get().GetSourceName(textureName);
    inv.sourceName = resolvedSrc.empty() ? textureName : resolvedSrc;
    inv.bumpName = MetroTexturesDatabase::Get().GetBumpName(textureName);
    const MetroTextureInfo* mti = MetroTexturesDatabase::Get().GetInfoByName(textureName);
    const bool preferCrunched = (mti != nullptr && mti->crunched);

    const CharString basePath = CharString("content\\textures\\") + inv.sourceName;

    // 1. Probe streamed Metro resolution tiers (highest to lowest)
    static const size_t kStreamDims[] = { 4096, 2048, 1024, 512, 256, 128 };
    bool has512OrSmallerChain = false;
    size_t smallestStreamDim = 0;

    for (const size_t dim : kStreamDims) {
        const CharString dimStr = std::to_string(dim);
        const CharString extA = CharString(".") + dimStr + (preferCrunched ? "c" : "");
        const CharString extB = CharString(".") + dimStr + (preferCrunched ? "" : "c");

        MyHandle h = mfs.FindFile(basePath + extA);
        CharString usedExt = extA;
        bool isCrn = preferCrunched;
        if (h == kInvalidHandle) {
            h = mfs.FindFile(basePath + extB);
            usedExt = extB;
            isCrn = !preferCrunched;
        }
        if (h != kInvalidHandle && !mfs.IsFolder(h)) {
            TextureVfsTier t;
            t.dim = dim;
            t.vfsHandle = h;
            t.vfsExt = usedExt;
            t.isNativeVfsFile = true;
            t.isCrunched = isCrn;
            AddUniqueTier(inv.tiers, t);
            if (dim == 512) {
                has512OrSmallerChain = true;
            }
            smallestStreamDim = dim;
        }
    }

    // 2. If .512[c] exists, Metro stores ALL 10 mips (512 -> 256 -> 128 -> ... -> 1) inside .512[c]!
    if (has512OrSmallerChain) {
        for (const size_t subDim : { size_t(256), size_t(128) }) {
            TextureVfsTier sub;
            sub.dim = subDim;
            sub.vfsHandle = kInvalidHandle;
            sub.isNativeVfsFile = false;
            AddUniqueTier(inv.tiers, sub);
        }
    }

    // 3. Probe standalone .dds when no streamed tiers exist (or if TextureDB says non-streamable)
    if (inv.tiers.empty() || (mti != nullptr && !mti->streamable)) {
        const MyHandle hDds = mfs.FindFile(basePath + ".dds");
        if (hDds != kInvalidHandle && !mfs.IsFolder(hDds)) {
            size_t ddsMips = 1;
            size_t ddsDim = ReadDdsDimensionsQuick(mfs, hDds, ddsMips);
            if (ddsDim == 0 && mti != nullptr && mti->width > 0) {
                ddsDim = scast<size_t>(mti->width);
            }
            if (ddsDim == 0) {
                ddsDim = 512;
            }
            TextureVfsTier t;
            t.dim = ddsDim;
            t.vfsHandle = hDds;
            t.vfsExt = ".dds";
            t.isNativeVfsFile = true;
            t.isCrunched = false;
            AddUniqueTier(inv.tiers, t);
            inv.isDds = (inv.tiers.size() == 1);

            // Expose embedded DDS sub-mips down to 128
            size_t d = ddsDim >> 1;
            for (size_t m = 1; m < ddsMips && d >= 128; ++m, d >>= 1) {
                TextureVfsTier sub;
                sub.dim = d;
                sub.vfsHandle = kInvalidHandle;
                sub.isNativeVfsFile = false;
                AddUniqueTier(inv.tiers, sub);
            }
        }
    }

    // Sort descending by dim and compute native min/max
    std::sort(inv.tiers.begin(), inv.tiers.end(), [](const TextureVfsTier& a, const TextureVfsTier& b) {
        return a.dim > b.dim;
    });

    for (const auto& t : inv.tiers) {
        if (t.isNativeVfsFile) {
            if (inv.maxNativeDim == 0 || t.dim > inv.maxNativeDim) inv.maxNativeDim = t.dim;
            if (inv.minNativeDim == 0 || t.dim < inv.minNativeDim) inv.minNativeDim = t.dim;
        }
    }
    inv.existsInVfs = !inv.tiers.empty() && inv.maxNativeDim > 0;
    (void)smallestStreamDim;
    return inv;
}

ResolvedTextureMip TextureMipResolver::Resolve(
    const TextureTierInventory& inv,
    const TextureMipPolicy& policy,
    const size_t inheritedOverrideDim)
{
    ResolvedTextureMip out;
    if (!inv.existsInVfs || inv.tiers.empty()) {
        out.source = MipResolveSource::MissingInVfs;
        return out;
    }

    auto pickBestDimLE = [&](const size_t targetDim) -> size_t {
        if (targetDim == 0) {
            return inv.maxNativeDim > 0 ? inv.maxNativeDim : inv.tiers.front().dim;
        }
        // Tiers are sorted descending: first tier <= targetDim is exact match or nearest lower
        for (const auto& t : inv.tiers) {
            if (t.dim <= targetDim) {
                return t.dim;
            }
        }
        return inv.tiers.back().dim;
    };

    const size_t directOverride = policy.GetOverride(inv.logicalName);
    const size_t effectiveOverride = (directOverride > 0) ? directOverride : inheritedOverrideDim;

    if (effectiveOverride > 0) {
        out.effectiveDim = pickBestDimLE(effectiveOverride);
        out.source = MipResolveSource::ManualOverride;
        out.lackedGlobalTarget = (policy.globalTargetDim > 0 && !inv.HasTier(policy.globalTargetDim));
    } else if (policy.globalTargetDim == 0) {
        out.effectiveDim = inv.maxNativeDim > 0 ? inv.maxNativeDim : inv.tiers.front().dim;
        out.source = MipResolveSource::AutoMax;
        out.lackedGlobalTarget = false;
    } else if (inv.HasTier(policy.globalTargetDim)) {
        out.effectiveDim = policy.globalTargetDim;
        out.source = MipResolveSource::ExactGlobal;
        out.lackedGlobalTarget = false;
    } else {
        out.lackedGlobalTarget = true;
        out.source = MipResolveSource::MissingFallback;
        if (policy.missingTierFallbackDim > 0) {
            out.effectiveDim = pickBestDimLE(policy.missingTierFallbackDim);
        } else {
            // Nearest lower / max available
            out.effectiveDim = pickBestDimLE(policy.globalTargetDim);
        }
    }

    // Find backing VFS file: exact native match if present, else smallest native file >= effectiveDim
    const TextureVfsTier* backing = nullptr;
    for (const auto& t : inv.tiers) {
        if (!t.isNativeVfsFile) continue;
        if (t.dim == out.effectiveDim) {
            backing = &t;
            break;
        }
        if (t.dim > out.effectiveDim) {
            // Because tiers are sorted descending, keep updating to find the smallest native tier >= effectiveDim
            backing = &t;
        }
    }
    if (!backing) {
        for (const auto& t : inv.tiers) {
            if (t.isNativeVfsFile) {
                backing = &t;
                break;
            }
        }
    }
    if (backing) {
        out.loadFileHandle = backing->vfsHandle;
        out.loadFileDim = backing->dim;
        out.mipOffsetInFile = ComputeMipOffset(backing->dim, out.effectiveDim);
    }
    return out;
}

bool TextureMipResolver::LoadStitchedTexture(
    const MetroFileSystem& mfs,
    const TextureTierInventory& inv,
    const ResolvedTextureMip& resolved,
    MetroTexture& outTexture)
{
    if (resolved.loadFileHandle == kInvalidHandle) {
        return false;
    }
    MemStream stream = mfs.OpenFileStream(resolved.loadFileHandle);
    if (!stream || !outTexture.LoadFromData(stream, resolved.loadFileHandle)) {
        return false;
    }

    // Stitch contiguous lower VFS stream files (.2048[c] -> .1024[c] -> .512[c]) so GPU & DDS have full mips
    if (!outTexture.IsCubemap() && outTexture.GetNumMips() == 1 &&
        outTexture.GetWidth() >= 1024 && outTexture.GetWidth() == outTexture.GetHeight()) {
        while (outTexture.GetWidth() > 0 && outTexture.GetNumMips() < 14) {
            const size_t nextDim = outTexture.GetWidth() >> outTexture.GetNumMips();
            if (nextDim != 2048 && nextDim != 1024 && nextDim != 512) {
                break;
            }
            const TextureVfsTier* lowerTier = inv.FindTier(nextDim);
            if (!lowerTier || !lowerTier->isNativeVfsFile || lowerTier->vfsHandle == kInvalidHandle) {
                break;
            }
            MemStream lowerStream = mfs.OpenFileStream(lowerTier->vfsHandle);
            if (!lowerStream) {
                break;
            }
            MetroTexture lowerTex;
            if (!lowerTex.LoadFromData(lowerStream, lowerTier->vfsHandle) || !outTexture.AppendLowerMips(lowerTex)) {
                break;
            }
        }
    }
    return true;
}

namespace {

static bool IsTextureFileExtension(const CharString& extLower) {
    return extLower == ".dds" ||
           extLower == ".512" || extLower == ".512c" ||
           extLower == ".1024" || extLower == ".1024c" ||
           extLower == ".2048" || extLower == ".2048c" ||
           extLower == ".4096" || extLower == ".4096c";
}

static bool IsAuxiliaryMapStem(const CharString& stemLower) {
    auto endsWith = [&](const char* suf) -> bool {
        const size_t n = std::strlen(suf);
        return stemLower.size() >= n && stemLower.compare(stemLower.size() - n, n, suf) == 0;
    };
    return endsWith("_bump") || endsWith("_bump#") || endsWith("_nm") ||
           endsWith("_det") || endsWith("_detail") || endsWith("_spec") ||
           endsWith("_glow") || endsWith("_gloss") || endsWith("_rough") ||
           endsWith("_ao") || endsWith("_mask") || endsWith("_normal") ||
           stemLower.find("_bump_") != CharString::npos;
}

static void CollectFolderTextureStems(const MetroFileSystem& mfs,
                                      const CharString& relSubFolder,
                                      MyArray<CharString>& outStems) {
    const CharString dirPath = relSubFolder.empty()
        ? CharString("content\\textures")
        : (CharString("content\\textures\\") + relSubFolder);
    const MyHandle dirH = mfs.FindFile(dirPath);
    if (dirH == kInvalidHandle || !mfs.IsFolder(dirH)) {
        return;
    }
    for (MyHandle child = mfs.GetFirstChild(dirH); child != kInvalidHandle; child = mfs.GetNextChild(child)) {
        if (!mfs.IsFile(child)) continue;
        const CharString& fn = mfs.GetName(child);
        const size_t dot = fn.rfind('.');
        if (dot == CharString::npos || dot == 0) continue;
        CharString extLow = fn.substr(dot);
        for (char& c : extLow) c = scast<char>(std::tolower(scast<unsigned char>(c)));
        if (!IsTextureFileExtension(extLow)) continue;

        CharString stemLow = fn.substr(0, dot);
        for (char& c : stemLow) c = scast<char>(std::tolower(scast<unsigned char>(c)));
        if (stemLow.empty() || IsAuxiliaryMapStem(stemLow)) continue;

        const CharString relStem = relSubFolder.empty() ? stemLow : (relSubFolder + "\\" + stemLow);
        if (std::find(outStems.begin(), outStems.end(), relStem) == outStems.end()) {
            outStems.push_back(relStem);
        }
    }
}

static CharString ComputeTextureFamilyPrefix(const CharString& baseStem) {
    // Strip trailing digits (e.g. "act_stalker_02" -> "act_stalker_", "gmaska_03" -> "gmaska_")
    size_t end = baseStem.size();
    while (end > 0 && std::isdigit(scast<unsigned char>(baseStem[end - 1]))) {
        --end;
    }
    // Strip trailing single variant letter after underscore (e.g. "_a", "_b", "_d")
    if (end >= 2 && baseStem[end - 2] == '_' && std::isalpha(scast<unsigned char>(baseStem[end - 1]))) {
        end -= 1;
    }
    // If no digits were stripped, strip the final "_<variant>" token when there are >= 2 underscores
    if (end == baseStem.size()) {
        const size_t lastUs = baseStem.rfind('_');
        const size_t firstUs = baseStem.find('_');
        if (lastUs != CharString::npos && firstUs != CharString::npos && lastUs > firstUs && lastUs >= 5) {
            end = lastUs + 1;
        }
    }
    // Trim trailing underscore for clean prefix matching
    while (end > 0 && baseStem[end - 1] == '_') {
        --end;
    }
    return (end >= 4) ? baseStem.substr(0, end) : CharString();
}

} // namespace

MyArray<CharString> TextureMipResolver::DiscoverTextureVariants(const MetroFileSystem& mfs, const CharString& textureName) {
    MyArray<CharString> result;
    if (mfs.Empty() || textureName.empty()) {
        return result;
    }
    const CharString norm = NormalizeTextureKey(textureName);
    if (norm.empty()) {
        return result;
    }

    const size_t slash = norm.rfind('\\');
    const CharString subDir = (slash != CharString::npos) ? norm.substr(0, slash) : CharString();
    const CharString baseStem = (slash != CharString::npos) ? norm.substr(slash + 1) : norm;

    // Curated gasmask glass family: unify all Metro gasmask visor textures (act34_maska_d_*, gmaska_*, ui_gmaska_glass_*, ui_maska_d_*)
    const bool isGasmaskVisorTex =
        (baseStem.find("maska_d_") != CharString::npos) ||
        (baseStem.find("gmaska") != CharString::npos) ||
        (baseStem.find("gasmask_glass") != CharString::npos);

    if (isGasmaskVisorTex) {
        MyArray<CharString> pool;
        CollectFolderTextureStems(mfs, "act34", pool);
        CollectFolderTextureStems(mfs, "glass", pool);
        CollectFolderTextureStems(mfs, "ui", pool);
        for (const CharString& cand : pool) {
            if (cand == norm) continue;
            const size_t cs = cand.rfind('\\');
            const CharString cBase = (cs != CharString::npos) ? cand.substr(cs + 1) : cand;
            if (cBase.find("maska_d_") != CharString::npos ||
                cBase.find("gmaska") != CharString::npos ||
                cBase.find("gasmask_glass") != CharString::npos) {
                result.push_back(cand);
            }
        }
        std::sort(result.begin(), result.end());
        return result;
    }

    // Universal sibling variant discovery in the same VFS textures subfolder
    const CharString family = ComputeTextureFamilyPrefix(baseStem);
    if (family.size() < 4) {
        return result;
    }

    MyArray<CharString> folderStems;
    CollectFolderTextureStems(mfs, subDir, folderStems);

    for (const CharString& cand : folderStems) {
        if (cand == norm) continue;
        const size_t cs = cand.rfind('\\');
        const CharString cBase = (cs != CharString::npos) ? cand.substr(cs + 1) : cand;
        if (cBase.size() >= family.size() && cBase.compare(0, family.size(), family) == 0) {
            // Require word boundary after prefix (end, '_', or digit) so "act_han" won't match "act_hand"
            if (cBase.size() == family.size() || cBase[family.size()] == '_' ||
                std::isdigit(scast<unsigned char>(cBase[family.size()]))) {
                result.push_back(cand);
            }
        }
    }

    std::sort(result.begin(), result.end());
    if (result.size() > 24) {
        result.resize(24);
    }
    return result;
}

} // namespace mex
