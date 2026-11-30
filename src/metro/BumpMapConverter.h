#pragma once
#include "mycommon.h"

struct MetroTextureInfo;

enum class BumpExportMode : uint32_t {
    NormalAndPbr    = 0, // Convert 4A _bump -> _normal + selected PBR maps (_roughness, _specular, _height)
    NormalOnly      = 1, // Convert 4A _bump -> _normal only
    NormalPbrAndRaw = 2, // Convert 4A _bump -> _normal + PBR maps + also keep original raw 4A _bump
    RawOnly         = 3  // Keep raw untouched 4A _bump (R=scurve, G=gloss, B=0, A=height) for 4A SDK
};

enum class NormalMapConvention : uint32_t {
    OpenGL  = 0, // +Y up (Blender, Maya, Unity, Godot)
    DirectX = 1  // -Y down (Unreal Engine, 3ds Max, Substance, 4A Engine)
};

enum class RoughnessFormula : uint32_t {
    PbrCalibrated = 0, // 1 - R * clamp(0.25 + 0.75 * sqrt(G), 0, 1) (matte concrete stays matte even without Specular slot)
    StrictInvertR = 1  // 1 - R (strict lossless single-channel inversion; pair with _specular = G in shader)
};

enum class BumpMapKind : uint32_t {
    None                 = 0,
    Packed4AHeightBump   = 1, // Metro 2033 / LL Redux compiled _bump: R=scurve, G=gloss, B=0, A=height
    AlreadyTangentNormal = 2  // Already tangent-space normal map (_nm / TextureType::Normalmap*)
};

enum class DerivedMapRole : uint32_t {
    RawBump   = 0,
    Normal    = 1,
    Roughness = 2,
    Specular  = 3,
    Height    = 4
};

struct BumpConvertOptions {
    BumpExportMode      mode              = BumpExportMode::NormalAndPbr;
    NormalMapConvention normalConvention  = NormalMapConvention::OpenGL;
    RoughnessFormula    roughnessFormula  = RoughnessFormula::PbrCalibrated;
    float               strengthMultiplier = 1.0f; // 1.0 = authentic 4A Engine bump_height calibration
    bool                exportRoughness   = true;
    bool                exportSpecular    = true;
    bool                exportHeight      = true;
    bool                skipNormal        = false; // True when surface set already has a native _nm (Metro Exodus)
};

struct BumpConvertResult {
    BumpMapKind detectedKind   = BumpMapKind::None;
    float       usedBumpHeight = 0.12f;
    size_t      width          = 0;
    size_t      height         = 0;
    BytesArray  normalRgba;
    BytesArray  roughnessRgba;
    BytesArray  specularRgba;
    BytesArray  heightRgba;
};

class BumpMapConverter {
public:
    // Strip trailing "_bump" (case-insensitive) when present so derived names become <stem>_normal, <stem>_roughness, etc.
    static CharString StripBumpSuffix(const CharString& stem);

    // Build derived output stem for a given map role (e.g. "act_hunter_head_normal", "act_hunter_head_roughness").
    static CharString MakeDerivedStem(const CharString& originalStem, DerivedMapRole role);

    // Quick metadata/name check (before decoding pixels) — used for SaveFileDialog default naming and fast skipping.
    static bool LooksLikeBumpNameOrMetadata(const CharString& normalizedName,
                                            const MetroTextureInfo* mti,
                                            bool referencedAsBump);

    // Full 2-tier classification combining metadata/path and pixel-level safety guard (protects Exodus _nm & normal RGB textures).
    static BumpMapKind Classify(const CharString& normalizedName,
                                const MetroTextureInfo* mti,
                                bool isCubemap,
                                bool referencedAsBump,
                                const uint8_t* rgbaPixels,
                                size_t width,
                                size_t height);

    // Convert a decoded RGBA8 4A _bump texture into requested Tangent-Space Normal Map + PBR maps.
    // Returns true if conversion succeeded and at least one derived map was generated.
    static bool Convert(const uint8_t* srcRgba,
                        size_t width,
                        size_t height,
                        float authoredBumpHeight,
                        const BumpConvertOptions& opts,
                        BumpConvertResult& outResult);

    // Downsample a tangent-space normal map by 2x with unit-vector re-normalization (prevents mip shortening).
    static void DownsampleNormalMap2x(const uint8_t* srcRgba,
                                      size_t srcW,
                                      size_t srcH,
                                      uint8_t* dstRgba,
                                      size_t dstW,
                                      size_t dstH);

    // Downsample a linear scalar/RGBA map by 2x via 2x2 box filter.
    static void DownsampleLinear2x(const uint8_t* srcRgba,
                                   size_t srcW,
                                   size_t srcH,
                                   uint8_t* dstRgba,
                                   size_t dstW,
                                   size_t dstH);

    // Unpack 4A gasmask_glass refraction/crack map (R/G=2D normal around 128, B=0, A=crack mask) into:
    //  - outFrostedRgba: clean translucent frosted-glass RGBA (cracks/scratches visible via A, no olive-green RG smudge)
    //  - outNormalRgba:  tangent-space normal map reconstructed from RG (honoring OpenGL +Y vs DirectX -Y)
    static bool ConvertGasmaskGlassMap(const uint8_t* srcRgba,
                                       size_t width,
                                       size_t height,
                                       NormalMapConvention normalConvention,
                                       BytesArray& outFrostedRgba,
                                       BytesArray& outNormalRgba);

    // Unpack 4A packed FX/additive textures (alphaMode 11=fx_laser, 12=volumetric_dust, 13/14=bullettrail,
    // 5/9/15/17=additive glow/reticle/aura) into ready-to-render 32-bit RGBA with transparent background.
    // Returns true if outRgba was modified/synthesized; false if source RGBA can be saved untouched.
    static bool ConvertFxPackedTexture(const uint8_t* srcRgba,
                                       size_t width,
                                       size_t height,
                                       int alphaMode,
                                       float avgUv1X,
                                       BytesArray& outRgba);

    // For general glass textures (alphaMode 3/4, non-gasmask_glass): if source alpha is uniformly opaque (>=250),
    // writes a translucent RGBA copy scaled by glassOpacity so Blender 5.x C++ wm.fbx_import renders transparent glass.
    // Returns true if outRgba was written; false if source already has authored transparency.
    static bool EnsureGlassTextureAlpha(const uint8_t* srcRgba,
                                        size_t width,
                                        size_t height,
                                        float glassOpacity,
                                        BytesArray& outRgba);

    // Returns true if every pixel in srcRgba has alpha >= 254 (no transparency present).
    static bool HasOpaqueUniformAlpha(const uint8_t* srcRgba, size_t width, size_t height);
};
