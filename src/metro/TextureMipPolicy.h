#pragma once
#include "mycommon.h"

class MetroFileSystem;
class MetroTexture;

namespace mex {

enum class MipResolveSource : uint8_t {
    AutoMax         = 0,  // Global = Auto (0) -> max available native tier
    ExactGlobal     = 1,  // Texture directly supports GlobalTarget
    MissingFallback = 2,  // Texture lacks GlobalTarget -> resolved via missingTierFallbackDim
    ManualOverride  = 3,  // Per-texture manual override active
    MissingInVfs    = 4   // Texture not found in current VFS archive
};

struct TextureVfsTier {
    size_t      dim = 0;                     // Resolution (e.g. 2048, 1024, 512, 256, 128)
    MyHandle    vfsHandle = kInvalidHandle;  // Valid handle if standalone VFS stream / DDS file
    CharString  vfsExt;                      // ".2048c", ".1024", ".512c", ".dds", or "" for embedded sub-mip
    bool        isNativeVfsFile = false;     // true for actual archive files (.2048/.1024/.512/.dds)
    bool        isCrunched = false;
};

struct TextureTierInventory {
    CharString              logicalName;     // Raw material name from model (e.g. "veh\\veh_ekskavator_01")
    CharString              sourceName;      // Alias-resolved texture name
    CharString              bumpName;        // Companion bump name from TextureDB (if any)
    MyArray<TextureVfsTier> tiers;           // Descending by dim: native VFS tiers + embedded sub-mips (>=128)
    size_t                  maxNativeDim = 0;
    size_t                  minNativeDim = 0;
    bool                    existsInVfs = false;
    bool                    isDds = false;

    bool HasTier(const size_t dim) const;
    bool HasNativeTier(const size_t dim) const;
    const TextureVfsTier* FindTier(const size_t dim) const;
    CharString FormatNativeTiersLabel() const;
};

struct TextureMipPolicy {
    // 0 = Auto (Max available), or explicit 2048 / 1024 / 512 / 256 / 128
    size_t globalTargetDim = 0;
    // Applies ONLY when globalTargetDim > 0 and a texture lacks globalTargetDim:
    // 0 = Nearest Lower / Max Available, or explicit 1024 / 512 / 256 / 128
    size_t missingTierFallbackDim = 0;
    // true = companion bump maps inherit their parent albedo's override/resolved target
    bool   syncBumpWithAlbedo = true;
    // lowercase logicalName -> explicit target dim (0 = inherit)
    MyDict<CharString, size_t> perTextureOverrides;
    // lowercase original material texture -> override VFS texture stem (e.g. "act34\\act34_maska_d_1")
    MyDict<CharString, CharString> textureVariantOverrides;

    void       SetOverride(const CharString& textureName, const size_t dim);
    size_t     GetOverride(const CharString& textureName) const;
    void       SetTextureVariant(const CharString& originalTex, const CharString& overrideTex);
    CharString GetTextureVariant(const CharString& originalTex) const;
    CharString ResolveTextureName(const CharString& originalTex) const;
    void       ClearOverrides();
};

struct ResolvedTextureMip {
    size_t           effectiveDim = 0;        // Target width/height rendered or exported
    size_t           loadFileDim = 0;         // Backing VFS file dimension to decode
    MyHandle         loadFileHandle = kInvalidHandle;
    size_t           mipOffsetInFile = 0;     // Sub-mip index inside loadFile (0 for native tier match)
    MipResolveSource source = MipResolveSource::MissingInVfs;
    bool             lackedGlobalTarget = false;
};

class TextureMipResolver {
public:
    static CharString NormalizeTextureKey(const CharString& textureName);

    // Scans current MetroFileSystem + MetroTexturesDatabase for all available VFS files & embedded sub-mips.
    static TextureTierInventory ProbeInventory(const MetroFileSystem& mfs, const CharString& textureName);

    // Pure policy evaluation against any TextureTierInventory (also unit-testable with synthetic inventories!).
    // If parentOverrideDim > 0 (e.g. bump synced to albedo override), it acts as the inherited override when
    // the texture itself has no explicit override.
    static ResolvedTextureMip Resolve(
        const TextureTierInventory& inv,
        const TextureMipPolicy& policy,
        const size_t inheritedOverrideDim = 0);

    // Decodes the backing VFS texture for `resolved` and stitches all contiguous lower VFS stream files
    // (e.g. .2048[c] -> .1024[c] -> .512[c]) so both viewport rendering and DDS export get a full mip-chain.
    static bool LoadStitchedTexture(
        const MetroFileSystem& mfs,
        const TextureTierInventory& inv,
        const ResolvedTextureMip& resolved,
        MetroTexture& outTexture);

    // Computes integer log2(highDim / lowDim) when highDim >= lowDim > 0; returns 0 otherwise.
    static size_t ComputeMipOffset(const size_t highDim, const size_t lowDim);

    // Discovers alternate VFS texture stems in the same visual family (e.g. gasmask glass stages,
    // alternate skins/camo/states in the same textures subfolder) for per-material texture swapping.
    static MyArray<CharString> DiscoverTextureVariants(const MetroFileSystem& mfs, const CharString& textureName);
};

} // namespace mex
